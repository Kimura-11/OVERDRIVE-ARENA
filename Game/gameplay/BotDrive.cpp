#include "BotDrive.h"
#include "ArenaGeometry.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace BotDrive {

namespace {

	// 旋回の速さの表。ハンドル最大・パワースライドなし・スロットルで速さを保った(ブーストありは加速しながら)床の上の計測値。
	// 測り方と全表は docs/handoff/08_試合とボット.md の17章(tests/headless/bot_turn_rate.ps1)。
	// 速さ0ではヨー角速度0(車は止まったまま向きを変えられない)。
	const TurnSample kTurnTable[] = {
		// 2026-12-09 計測(Release、スロットルで速さを保ち、0.3〜1.0秒の平均)。ブーストを押し続けて加速しながらでも、同じ速さなら同じ値(差0.02以内)。
		{ 0.0f, 0.000f },
		{ 1.0f, 0.605f },
		{ 2.0f, 1.090f },
		{ 3.0f, 1.459f },
		{ 4.0f, 1.720f },
		{ 5.0f, 1.881f },
		{ 6.0f, 2.043f },
		{ 7.0f, 2.156f },
		{ 8.0f, 2.210f },
		{ 9.0f, 2.205f },
		{ 10.0f, 2.139f },
		{ 11.0f, 2.122f },
		{ 12.0f, 2.111f },
		{ 13.0f, 2.181f },
		{ 14.0f, 2.068f },
		{ 14.9f, 1.935f },
		{ 23.0f, 1.935f },
	};
	constexpr int kTurnCount = static_cast<int>(sizeof(kTurnTable) / sizeof(kTurnTable[0]));

	// 加速のモデル。Car.h の既定値から(保存済みの Car.ini で値を変えた PC では少しずれるが、比較に使うだけなので許す)。
	constexpr float kDriveAccel = 16.0f;		// m_accelPower 2880 / 質量 180
	constexpr float kBoostAccel = 9.917f;		// m_boostAccelPower 1785 / 180
	constexpr float kMaxDriveSpeed = 14.1f;		// m_maxForwardSpeed(アクセルだけで届く速さ)
	constexpr float kMaxSpeed = 23.0f;			// m_boostMaxSpeed(車全体の最高速)
	constexpr float kBoostDrainPerSecond = 33.33f;	// m_boostDrainRate
	constexpr float kYawAccelLimit = 30.0f;		// SteerYawAccel の既定(地上のステア項の角加速度の上限)
	// 操作の段と到達時間の両方で使う判断の値(見積もりが操作と同じ判断をするように1か所に置く)。
	constexpr float kPlanDecel = 20.0f;			// 止まる・減速するときに見込む減速度[m/s^2](全ブレーキ35・惰行5.25の間)
	constexpr float kTurnBrakeDecel = 30.0f;	// 曲がり切るために速さを落とすときの減速度(見積もり用。操作の段は全ブレーキ35で落とす)
	constexpr float kReverseEnterAngle = 2.36f;	// 約135度。これより後ろ寄りで…
	constexpr float kReverseEnterDistance = 8.0f;	// …この距離以内なら後退に入る
	constexpr float kReverseEnterMaxFwd = 2.0f;	// 前進がこれより速いときは後退に入らない(まず曲がる)
	constexpr float kCurveDt = 1.0f / 240.0f;
	constexpr float kCurveSeconds = 12.0f;

	// 駆動力の本家の曲線(Car::ApplyThrottle と同じ形): 0→1.0、(最高速-0.1)→0.1、最高速→0。
	float DriveAccelAt(float v)
	{
		if (v <= 0.0f) return kDriveAccel;
		const float knee = kMaxDriveSpeed - 0.1f;
		if (v < knee) return kDriveAccel * (1.0f + (0.1f - 1.0f) * (v / knee));
		if (v < kMaxDriveSpeed) return kDriveAccel * 0.1f * (kMaxDriveSpeed - v) / 0.1f;
		return 0.0f;
	}

	struct Curve {
		std::vector<float> v;	// 停止から全開で走り始めて i*kCurveDt 秒後の速さ
		std::vector<float> x;	// 同じ時刻までに進んだ距離
	};
	Curve BuildCurve(bool boost)
	{
		Curve c;
		const int n = static_cast<int>(kCurveSeconds / kCurveDt) + 1;
		c.v.resize(n);
		c.x.resize(n);
		float v = 0.0f;
		float x = 0.0f;
		for (int i = 0; i < n; ++i) {
			c.v[i] = v;
			c.x[i] = x;
			float a = DriveAccelAt(v) + (boost ? kBoostAccel : 0.0f);
			float nv = v + a * kCurveDt;
			nv = std::min(nv, boost ? kMaxSpeed : kMaxDriveSpeed);
			x += (v + nv) * 0.5f * kCurveDt;
			v = nv;
		}
		return c;
	}
	const Curve& BoostCurve() { static const Curve c = BuildCurve(true); return c; }
	const Curve& DriveCurve() { static const Curve c = BuildCurve(false); return c; }

	// v0 の速さに最初に届く添字(届かなければ -1)。
	int IndexOfSpeed(const Curve& c, float v0)
	{
		if (v0 <= 0.0f) return 0;
		const auto it = std::lower_bound(c.v.begin(), c.v.end(), v0);
		if (it == c.v.end()) return -1;
		return static_cast<int>(it - c.v.begin());
	}

	// 曲線の添字 i0 から、距離 d を進むまでの時間。maxIndex を超えたら超えた所で止め、進んだ距離を *covered に返す(超えなければ *covered=d)。
	float TimeOnCurve(const Curve& c, int i0, float d, int maxIndex, float* covered)
	{
		const int last = static_cast<int>(c.x.size()) - 1;
		const float x0 = c.x[i0];
		const float goal = x0 + d;
		const int end = std::min(maxIndex, last);
		const auto first = c.x.begin() + i0;
		const auto stop = c.x.begin() + end + 1;
		const auto it = std::lower_bound(first, stop, goal);
		if (it != stop) {
			const int j = static_cast<int>(it - c.x.begin());
			float frac = 0.0f;
			if (j > i0) {
				const float span = c.x[j] - c.x[j - 1];
				frac = (span > 1e-6f) ? (goal - c.x[j - 1]) / span : 0.0f;
				*covered = d;
				return (static_cast<float>(j - 1 - i0) + frac) * kCurveDt;
			}
			*covered = d;
			return 0.0f;
		}
		// 表の終わり(または maxIndex)まで進んでも届かない
		if (maxIndex >= last) {
			// 表の終わりの先は一定の速さとみなす
			const float vEnd = std::max(c.v[last], 0.1f);
			*covered = d;
			return static_cast<float>(last - i0) * kCurveDt + (goal - c.x[last]) / vEnd;
		}
		*covered = c.x[end] - x0;
		return static_cast<float>(end - i0) * kCurveDt;
	}

	Vector3 Flat(const Vector3& v) { return Vector3(v.x, 0.0f, v.z); }
}

int TurnTableSize() { return kTurnCount; }
TurnSample TurnTableAt(int i) { return kTurnTable[std::clamp(i, 0, kTurnCount - 1)]; }

float YawRateAt(float speed)
{
	speed = std::fabs(speed);
	if (speed <= kTurnTable[0].speed) return kTurnTable[0].yawRate;
	for (int i = 1; i < kTurnCount; ++i) {
		if (speed <= kTurnTable[i].speed) {
			const TurnSample& a = kTurnTable[i - 1];
			const TurnSample& b = kTurnTable[i];
			const float t = (speed - a.speed) / std::max(b.speed - a.speed, 1e-4f);
			return a.yawRate + (b.yawRate - a.yawRate) * t;
		}
	}
	return kTurnTable[kTurnCount - 1].yawRate;
}

float TurnRadiusAt(float speed)
{
	speed = std::fabs(speed);
	const float w = YawRateAt(speed);
	return (w > 1e-3f) ? speed / w : 0.0f;
}

float SpeedForRadius(float radius)
{
	// 半径は速さとともに増える(表の範囲で単調。計測値で確認: 1m/sで1.63m 〜 23m/sで11.9m)。表の行の間を直線で逆に引く。
	float prevSpeed = kTurnTable[1].speed;
	float prevRadius = TurnRadiusAt(prevSpeed);
	if (radius <= prevRadius) return prevSpeed;
	for (int i = 2; i < kTurnCount; ++i) {
		const float s = kTurnTable[i].speed;
		const float r = TurnRadiusAt(s);
		if (radius <= r) {
			const float t = (radius - prevRadius) / std::max(r - prevRadius, 1e-4f);
			return prevSpeed + (s - prevSpeed) * t;
		}
		prevSpeed = s;
		prevRadius = r;
	}
	return kMaxSpeed;
}

float StraightSeconds(float startSpeed, float distance, float boostSeconds)
{
	if (distance <= 0.0f) return 0.0f;
	startSpeed = std::max(0.0f, startSpeed);
	float t = 0.0f;
	float d = distance;
	float v = startSpeed;
	if (boostSeconds != 0.0f) {
		const Curve& bc = BoostCurve();
		const int i0 = IndexOfSpeed(bc, v);
		if (i0 < 0) {
			return t + d / std::max(v, 0.1f);	// もう最高速
		}
		const int maxIndex = (boostSeconds < 0.0f) ? static_cast<int>(bc.x.size()) : i0 + static_cast<int>(boostSeconds / kCurveDt);
		float covered = 0.0f;
		const float dt = TimeOnCurve(bc, i0, d, maxIndex, &covered);
		t += dt;
		if (covered >= d - 1e-4f) return t;
		d -= covered;
		const int idx = std::min(maxIndex, static_cast<int>(bc.v.size()) - 1);
		v = bc.v[idx];
	}
	const Curve& dc = DriveCurve();
	if (v >= kMaxDriveSpeed - 0.05f) {
		return t + d / std::max(v, 0.1f);	// アクセルではもう加速しない(速さは保たれる)
	}
	const int i0 = IndexOfSpeed(dc, v);
	if (i0 < 0) return t + d / std::max(v, 0.1f);
	float covered = 0.0f;
	t += TimeOnCurve(dc, i0, d, static_cast<int>(dc.x.size()), &covered);
	return t;
}

ArrivalQuery MakeQuery(const Car& car, const Vector3& target)
{
	ArrivalQuery q;
	q.position = car.GetPosition();
	q.forward = car.GetTrueForward();
	q.velocity = car.GetVelocity();
	q.yawRate = car.GetAngularVelocity().y;	// 床の上を想定(右回り=+Yまわりが正)
	q.boostAmount = car.GetBoostAmount();
	q.unlimitedBoost = car.IsUnlimitedBoost();
	q.target = target;
	return q;
}

ArrivalEstimate EstimateArrival(const ArrivalQuery& q, SpeedModel model)
{
	ArrivalEstimate e;
	Vector3 toTarget = Flat(q.target - q.position);
	e.distance = toTarget.Length();
	if (e.distance < 1e-3f) return e;
	const Vector3 dir = toTarget / e.distance;
	Vector3 fwd = Flat(q.forward);
	if (fwd.LengthSquared() < 1e-6f) fwd = dir;
	fwd.Normalize();
	const Vector3 right(fwd.z, 0.0f, -fwd.x);
	const float cosA = std::clamp(fwd.Dot(dir), -1.0f, 1.0f);
	const float side = dir.Dot(right);
	e.angle = std::acos(cosA);

	const Vector3 flatVel = Flat(q.velocity);
	const float fwdSpeedNow = flatVel.Dot(fwd);
	const float boostSeconds = q.unlimitedBoost ? -1.0f : std::max(0.0f, q.boostAmount) / kBoostDrainPerSecond;

	// 後退: 操作の段と同じ条件(真後ろ寄りで近く、前へ速く動いていない)なら、旋回せずに後退する(ブーストなし、アクセルの曲線で約14m/sまで)。
	if (q.allowReverse && e.angle > kReverseEnterAngle && e.distance < kReverseEnterDistance && fwdSpeedNow < kReverseEnterMaxFwd) {
		e.reverse = true;
		e.turn = 0.0f;
		e.startSpeed = std::max(0.0f, -fwdSpeedNow);
		e.straight = StraightSeconds(e.startSpeed, e.distance, 0.0f);
		e.total = e.straight;
		return e;
	}

	// 旋回: 回りながらスロットル全開(ブーストなし)で加速する。角加速度の上限で回り始める。
	// 操作の段と同じく、曲がり切れない近い目標では、旋回の半径が収まる速さ(今の向きに接して目標を通る円の半径 = 距離 / (2 sin角度)。
	// 90度より後ろは90度とみなす)まで落としてから回る。落とす時間も足す。
	float v = flatVel.Length();
	float t = 0.0f;
	if (e.angle > 0.05f) {
		const float turnSign = (side >= 0.0f) ? 1.0f : -1.0f;
		float w = std::max(0.0f, q.yawRate * turnSign);
		float remaining = e.angle;
		const float dt = 1.0f / 120.0f;
		auto capFor = [&](float angleLeft) {
			const float a = std::min(angleLeft, 1.5708f);
			return (a > 0.1f) ? SpeedForRadius(e.distance / (2.0f * std::sin(a))) : kMaxSpeed;
		};
		const float cap0 = capFor(remaining);
		if (v > cap0) {
			t += (v - cap0) / kTurnBrakeDecel;
			v = cap0;
		}
		while (remaining > 0.0f && t < 5.0f) {
			const float wMax = YawRateAt(v);
			w = std::min(wMax, w + kYawAccelLimit * dt);
			remaining -= w * dt;
			const float cap = capFor(remaining);
			float nv = std::min(kMaxDriveSpeed, v + DriveAccelAt(v) * dt);
			nv = std::max(v, nv);	// 14.1m/s を超えていれば速さを保つ
			v = std::min(nv, std::max(cap, v));	// 上限を超えて加速しない(回るにつれて上限は上がる)
			t += dt;
		}
	}
	e.turn = t;
	e.startSpeed = (model == SpeedModel::Magnitude) ? v : std::max(0.0f, flatVel.Dot(dir));
	e.straight = StraightSeconds(e.startSpeed, e.distance, boostSeconds);
	e.total = e.turn + e.straight;
	return e;
}

float QuickArrival(const ArrivalQuery& q)
{
	const Vector3 toTarget = Flat(q.target - q.position);
	const float dist = toTarget.Length();
	if (dist < 1e-3f) return 0.0f;
	const Vector3 dir = toTarget / dist;
	Vector3 fwd = Flat(q.forward);
	if (fwd.LengthSquared() < 1e-6f) fwd = dir;
	fwd.Normalize();
	const float angle = std::acos(std::clamp(fwd.Dot(dir), -1.0f, 1.0f));
	const Vector3 flatVel = Flat(q.velocity);
	const float fwdSpeedNow = flatVel.Dot(fwd);
	const float boostSeconds = q.unlimitedBoost ? -1.0f : std::max(0.0f, q.boostAmount) / kBoostDrainPerSecond;
	if (q.allowReverse && angle > kReverseEnterAngle && dist < kReverseEnterDistance && fwdSpeedNow < kReverseEnterMaxFwd) {
		return StraightSeconds(std::max(0.0f, -fwdSpeedNow), dist, 0.0f);
	}
	float v = flatVel.Length();
	float t = 0.0f;
	if (angle > 0.05f) {
		const float a = std::min(angle, 1.5708f);
		const float cap = (a > 0.1f) ? SpeedForRadius(dist / (2.0f * std::sin(a))) : kMaxSpeed;
		if (v > cap) { t += (v - cap) / kTurnBrakeDecel; v = cap; }
		const float w = std::max(0.1f, YawRateAt(v));
		const float turn = angle / w + 0.5f * w / kYawAccelLimit;
		t += turn;
		v = std::min(std::max(v, std::min(kMaxDriveSpeed, v + DriveAccelAt(v) * turn)), kMaxSpeed);
	}
	return t + StraightSeconds(v, dist, boostSeconds);
}

CarInput Drive(const Car& car, const DriveRequest& req, DriveMemory& mem, float steerNoise, DriveDebug* dbg)
{
	// 調整は段階Aでは定数(段階Bで調整項目にするかを決める)。
	constexpr float kSteerGain = 2.5f;			// 角度[rad]あたりの「機首を回す量」
	constexpr float kSteerDamp = 0.20f;			// ヨー角速度[rad/s]あたりに引く量(行き過ぎて揺れるのを防ぐ)
	constexpr float kReverseExitAngle = 1.75f;	// 約100度より前寄りになったら抜ける
	constexpr float kReverseExitDistance = 11.0f;
	constexpr float kMaxReverseSpeed = 14.0f;
	constexpr float kBoostAngle = 0.26f;		// 約15度以内なら「まっすぐ向いている」
	constexpr float kBoostSpeedMargin = 3.0f;	// 出したい速さが今より これだけ大きいときだけブースト

	CarInput input{};
	DriveDebug local;
	DriveDebug& d = dbg ? *dbg : local;
	d = DriveDebug{};

	const Vector3 pos = car.GetPosition();
	const bool onSurface = car.CanDrive();
	Vector3 up = onSurface ? car.GetTrueUp() : Vector3(0.0f, 1.0f, 0.0f);
	if (up.LengthSquared() < 1e-6f) up = Vector3(0.0f, 1.0f, 0.0f);
	up.Normalize();
	Vector3 fwd = car.GetTrueForward();
	fwd -= up * fwd.Dot(up);
	if (fwd.LengthSquared() < 1e-6f) return input;
	fwd.Normalize();
	const Vector3 right = up.Cross(fwd);	// 左手系(Y上・Z前・X右)で up×forward = 右
	Vector3 toTarget = req.target - pos;
	toTarget -= up * toTarget.Dot(up);
	const float dist = toTarget.Length();
	d.distance = dist;
	const Vector3 vel = car.GetVelocity();
	const float fwdSpeed = vel.Dot(fwd);
	d.forwardSpeed = fwdSpeed;
	const float yawRate = car.GetAngularVelocity().Dot(up);	// 機首が右へ回る向きが正

	// 着いた(止まって待つ)。入る条件と抜ける条件に差を付ける(止まった位置が境目の近くでも、出たり入ったりしない)。
	if (req.arriveSpeed < 0.5f) {
		if (dist < req.stopRadius) mem.arrived = true;
		else if (dist > req.stopRadius + 1.5f) mem.arrived = false;
	} else {
		mem.arrived = false;
	}
	if (mem.arrived) {
		mem.reversing = false;
		mem.powersliding = false;
		mem.psTime = 0.0f;
		d.arrived = true;
		input.throttle = (fwdSpeed > 1.0f) ? -1.0f : (fwdSpeed < -1.0f ? 1.0f : 0.0f);	// 速ければ逆入力で止める。遅ければ惰行(0.25m/s未満は車が全ブレーキ)
		if (req.hasFacePoint && std::fabs(fwdSpeed) > 0.3f) {
			// 止まる直前にだけ、向きたい点の方へハンドルを切る(動いている間しか向きは変わらない。切り返しはしない)。
			Vector3 toFace = req.facePoint - pos;
			toFace -= up * toFace.Dot(up);
			if (toFace.LengthSquared() > 1e-4f) {
				toFace.Normalize();
				const float faceAngle = std::atan2(toFace.Dot(right), toFace.Dot(fwd));
				input.steering = std::clamp(2.5f * faceAngle, -1.0f, 1.0f) * car.GetSteerDirection();
			}
		}
		d.throttle = input.throttle;
		d.steer = input.steering;
		return input;
	}
	if (dist < 1e-3f) return input;
	const Vector3 dir = toTarget / dist;
	const float fDot = dir.Dot(fwd);
	const float rDot = dir.Dot(right);
	const float angle = std::atan2(rDot, fDot);		// 右が正
	const float absAngle = std::fabs(angle);

	// 後退の判断(入る条件と抜ける条件に差を付ける)
	if (req.allowReverse) {
		if (!mem.reversing) {
			if (absAngle > kReverseEnterAngle && dist < kReverseEnterDistance && fwdSpeed < kReverseEnterMaxFwd) mem.reversing = true;
		} else {
			if (absAngle < kReverseExitAngle || dist > kReverseExitDistance) mem.reversing = false;
		}
	} else {
		mem.reversing = false;
	}
	d.reversing = mem.reversing;

	float desired = 0.0f;
	float steerAngle = 0.0f;	// 「機首を右へ回したい」角度
	if (!mem.reversing) {
		steerAngle = angle;
		// 曲がり切れる速さ: 今の向きに接して目標を通る円の半径 r = 距離 / (2 sin角度)(90度より後ろは90度とみなす)
		const float a = std::min(absAngle, 1.5708f);
		float radiusCap = kMaxSpeed;
		if (a > 0.1f) radiusCap = SpeedForRadius(dist / (2.0f * std::sin(a)));
		d.radiusCap = radiusCap;
		const float brakeCap = std::sqrt(req.arriveSpeed * req.arriveSpeed + 2.0f * kPlanDecel * std::max(0.0f, dist - req.stopRadius));
		desired = std::min({ kMaxSpeed, req.maxSpeed, brakeCap, radiusCap });
		const float e = desired - fwdSpeed;
		if (e < -2.0f && fwdSpeed > 0.6f) input.throttle = -1.0f;	// ブレーキ
		else if (e < 0.0f) input.throttle = 0.0f;					// 惰行
		else input.throttle = std::clamp(e * 0.6f + 0.1f, 0.0f, 1.0f);
		const bool aligned = absAngle < kBoostAngle;
		const bool fuelOk = car.IsUnlimitedBoost() || car.GetBoostAmount() > req.boostReserve;
		if (req.allowBoost && onSurface && aligned && fuelOk && desired > fwdSpeed + kBoostSpeedMargin && fwdSpeed < kMaxSpeed - 1.0f) {
			input.boost = true;
		}
		// 段階E3(2026-12-11): パワースライド。目標が機首から psStartAngle(既定100度)以上、前進の速さ ≧ psMinSpeed で、
		// 曲がり切れる速さ(radiusCap)が今の速さより2m/s 以上低い(このままでは減速して回る)ときに押し始める。
		// 押している間はスロットル1・ブーストなし(パワースライド中は惰行・ブレーキが掛からない)、ハンドルは今までどおり目標の方へ。
		// 少なくとも psMinHold 押し、目標が psStopAngle(既定90度。計測で30度より早く着いた)以内になるか、水平の速さが4m/s 未満で離す。床の上(上向き)だけ。
		// (tests/headless/bot_turn_rate.ps1 -Powerslide: 押すと車体は速さによらず約4.2rad/s で回り(押さないと約1.9〜2.2)、180度まで0.88秒(押さないと1.5〜1.7秒)。
		//  ただし速度の向きは車体より大きく遅れ(横滑り66〜97度)、速さも落ちる)
		const bool onFloor = onSurface && up.y > 0.9f;
		if (mem.powersliding) {
			mem.psTime += req.dt;
			const Vector3 hv = vel - up * vel.Dot(up);
			if (!req.allowPowerslide || !onFloor || (mem.psTime >= req.psMinHold && (absAngle <= req.psStopAngle || hv.Length() < 4.0f))) {
				mem.powersliding = false;
				mem.psTime = 0.0f;
			}
		} else if (req.allowPowerslide && onFloor && absAngle >= req.psStartAngle && fwdSpeed >= req.psMinSpeed && radiusCap < fwdSpeed - 2.0f) {
			mem.powersliding = true;
			mem.psTime = 0.0f;
			d.psStarted = true;
		}
		if (mem.powersliding) {
			input.throttle = 1.0f;
			input.boost = false;
			input.powerslide = true;
		}
	} else {
		mem.powersliding = false;
		mem.psTime = 0.0f;
		// 後退: 車の後ろを目標へ向ける。後ろから見た目標の角度で機首を回す量を決める(機首を右へ回すと後ろも後ろから見て右へ回る)。
		steerAngle = std::atan2(-rDot, -fDot);
		const float brakeCap = std::sqrt(req.arriveSpeed * req.arriveSpeed + 2.0f * kPlanDecel * std::max(0.0f, dist - req.stopRadius));
		desired = std::min(kMaxReverseSpeed, brakeCap);
		const float backSpeed = -fwdSpeed;
		const float e = desired - backSpeed;
		if (e < -2.0f && backSpeed > 0.6f) input.throttle = 1.0f;	// 後退しすぎ: 前への入力でブレーキ
		else if (e < 0.0f) input.throttle = 0.0f;
		else input.throttle = -std::clamp(e * 0.6f + 0.1f, 0.0f, 1.0f);
		d.radiusCap = kMaxReverseSpeed;
	}
	d.angle = steerAngle;
	d.desiredSpeed = desired;

	const float noseTurn = std::clamp(kSteerGain * steerAngle - kSteerDamp * yawRate + steerNoise, -1.0f, 1.0f);
	// 車は後退中にステア入力と逆に回る(Car::UpdateSteerDirection)。前フレームの向きを掛けて打ち消す(今のボットの 0883032 と同じ)。
	input.steering = noseTurn * car.GetSteerDirection();
	d.throttle = input.throttle;
	d.steer = input.steering;
	d.boost = input.boost;
	d.powerslide = input.powerslide;
	return input;
}

// 段階B の予測(放物線+床だけ)。段階D の後は比較用(PredictOptions::floorOnly)にだけ使う。中身は段階B のまま。
static void PredictBallFloorOnly(const Vector3& position, const Vector3& velocity, float ballRadius, float horizonSeconds, float stepSeconds, BallPrediction& out)
{
	constexpr float kHalfWidth = 41.0f;		// アリーナの内側の目安(四隅の面取り・カーブは無視)。この外へ出た点で予測を打ち切る
	constexpr float kHalfDepth = 51.0f;
	stepSeconds = std::clamp(stepSeconds, 0.02f, 1.0f);
	out.step = stepSeconds;
	const int samples = std::min(kMaxPredictSamples, static_cast<int>(horizonSeconds / stepSeconds + 0.5f) + 1);
	Vector3 p = position;
	Vector3 v = velocity;
	const float sub = 1.0f / 120.0f;
	const int subs = std::max(1, static_cast<int>(stepSeconds / sub + 0.5f));
	const float h = stepSeconds / static_cast<float>(subs);
	out.count = 0;
	out.bounceCount = 0;
	out.goalSide = -1;
	out.goalTime = -1.0f;
	out.clearance[0] = 1e9f;
	out.pos[out.count++] = p;
	for (int i = 1; i < samples; ++i) {
		for (int s = 0; s < subs; ++s) {
			v.y += kBallGravity * h;
			p += v * h;
			if (p.y < ballRadius && v.y < 0.0f) {
				// 床で跳ね返る。縦は係数0.60、横は縦の速度変化×0.21だけ減らす(向きは保つ)。縦が小さければ転がる。
				const float vyBefore = v.y;
				float vyAfter = -vyBefore * kBallRestitution;
				if (vyAfter < 1.0f) vyAfter = 0.0f;
				const float dvy = vyAfter - vyBefore;
				Vector3 hv(v.x, 0.0f, v.z);
				const float hs = hv.Length();
				if (hs > 1e-4f) {
					const float ns = std::max(0.0f, hs - kBallBounceFriction * dvy);
					hv *= ns / hs;
				}
				v = Vector3(hv.x, vyAfter, hv.z);
				p.y = ballRadius;
			}
		}
		if (std::fabs(p.x) > kHalfWidth || std::fabs(p.z) > kHalfDepth) break;
		out.clearance[out.count] = 1e9f;	// 段階B は壁を知らない(比較用。迎撃点の判定では使わない)
		out.pos[out.count++] = p;
	}
}

// ---- 段階D: アリーナの形 ----
namespace {
	// ゴールの口(奥の壁の穴)の高さ y での半幅(ArenaGeometry の goalHalfWidthAt と同じ式。上下の角は円弧で丸める)
	float GoalMouthHalfWidthAt(const ArenaShape& a, float y)
	{
		const float hw0 = a.goalHalfWidth, gh = a.goalHeight, tR = a.goalTopRadius, bR = a.goalBottomRadius;
		float hw = hw0;
		if (tR > 0.0f && y > std::max(a.floorRampRadius, gh - tR)) {
			const float dy = std::min(y, gh) - (gh - tR);
			hw = std::min(hw, (hw0 - tR) + std::sqrt(std::max(0.0f, tR * tR - dy * dy)));
		}
		if (bR > 0.0f && y < bR) {
			const float dy = bR - std::max(y, 0.0f);
			hw = std::min(hw, (hw0 - bR) + std::sqrt(std::max(0.0f, bR * bR - dy * dy)));
		}
		return hw;
	}
	// 奥の壁の面の上の点 (x の絶対値 ax, 高さ y) が、ゴールの口(穴)の中か
	bool InsideGoalMouth(const ArenaShape& a, float ax, float y)
	{
		if (a.goalHalfWidth <= 0.0f || y >= a.goalHeight) return false;
		return ax < GoalMouthHalfWidthAt(a, std::max(y, 0.0f));
	}
	// 奥の壁の面の、高さ y での z の絶対値(床→壁・壁→天井のカーブの区間ではカーブのぶん手前)
	float EndWallZAt(const ArenaShape& a, float y)
	{
		float z = a.halfDepth;
		if (y < a.floorRampRadius) z -= ArenaFloorRampOffsetAtHeight(y, a.floorRampRadius);
		const float wallTop = a.height - a.ceilingRampRadius;
		if (y > wallTop) z -= ArenaCeilingRampOffsetAtHeight(y - wallTop, a.ceilingRampRadius);
		return z;
	}
}

void ArenaShape::Prepare()
{
	Vector3 corners[8];
	Vector3 normals[8];
	ArenaOctagonAtOffset(halfWidth * 2.0f, halfDepth * 2.0f, cornerBevel, 0.0f, corners, normals);
	for (int i = 0; i < 8; ++i) {
		edgeNormal[i] = normals[i];
		edgeOffset[i] = normals[i].x * corners[i].x + normals[i].z * corners[i].z;
		goalEdgeSide[i] = -1;
		if (normals[i].z > 0.99f) goalEdgeSide[i] = 1;
		else if (normals[i].z < -0.99f) goalEdgeSide[i] = 0;
	}
	ArenaGoalMouthCornerRadii(height, floorRampRadius, ceilingRampRadius, goalHalfWidth, goalHeight, goalTunnelRadius, &goalTopRadius, &goalBottomRadius);
	// 口の縁の線(右半分): 下の角の円弧(床の高さから)→ 横の辺 → 上の角の円弧 → 上の辺の中央。z は奥の壁の面(カーブを含む)の上。
	rimCount = 0;
	auto add = [&](float ax, float y) { if (rimCount < kMaxRimPoints) rim[rimCount++] = Vector3(ax, y, 0.0f); };
	if (goalHalfWidth > 0.0f) {
		const float hw0 = goalHalfWidth, gh = goalHeight, tR = goalTopRadius, bR = goalBottomRadius;
		constexpr int kArc = 12;
		if (bR > 0.0f) {
			for (int k = 0; k <= kArc; ++k) { const float ang = -1.5707963f + 1.5707963f * static_cast<float>(k) / kArc; add(hw0 - bR + bR * std::cos(ang), bR + bR * std::sin(ang)); }
		} else {
			add(hw0, 0.0f);
		}
		if (tR > 0.0f) {
			for (int k = 0; k <= kArc; ++k) { const float ang = 1.5707963f * static_cast<float>(k) / kArc; add(hw0 - tR + tR * std::cos(ang), gh - tR + tR * std::sin(ang)); }
		} else {
			add(hw0, gh);
		}
		add(0.0f, gh);
		for (int k = 0; k < rimCount; ++k) rim[k].z = EndWallZAt(*this, rim[k].y);
	}
	prepared = true;
}

ArenaShape DefaultArenaShape()
{
	ArenaShape a;
	a.Prepare();
	return a;
}

namespace {
	struct Violation { float depth = 0.0f; Vector3 normal{}; BounceSurface surface = BounceSurface::Floor; };

	// ゴールの口の縁の線までの3次元の距離(側 side のゴール)。一番近い点を (ox, oy, oz) に返す。
	// (Debug ビルドで重かったので、Vector3 の演算を使わずに float で書いている)
	float GoalRimDistance(const ArenaShape& a, int side, float px, float py, float pz, float* ox, float* oy, float* oz)
	{
		const float sx = (px < 0.0f) ? -1.0f : 1.0f;
		const float sz = (side == 1) ? 1.0f : -1.0f;
		const float qx = std::fabs(px), qy = py, qz = pz * sz;	// 右半分・+Z 側の座標へ
		float best2 = 1e18f, bx = 0.0f, by = 0.0f, bz = 0.0f;
		for (int k = 0; k + 1 < a.rimCount; ++k) {
			const float x0 = a.rim[k].x, y0 = a.rim[k].y, z0 = a.rim[k].z;
			const float dx = a.rim[k + 1].x - x0, dy = a.rim[k + 1].y - y0, dz = a.rim[k + 1].z - z0;
			const float len2 = dx * dx + dy * dy + dz * dz;
			float u = 0.0f;
			if (len2 > 1e-8f) { u = ((qx - x0) * dx + (qy - y0) * dy + (qz - z0) * dz) / len2; u = u < 0.0f ? 0.0f : (u > 1.0f ? 1.0f : u); }
			const float cx = x0 + dx * u, cy = y0 + dy * u, cz = z0 + dz * u;
			const float ex = qx - cx, ey = qy - cy, ez = qz - cz;
			const float d2 = ex * ex + ey * ey + ez * ez;
			if (d2 < best2) { best2 = d2; bx = cx; by = cy; bz = cz; }
		}
		*ox = bx * sx; *oy = by; *oz = bz * sz;
		return std::sqrt(best2);
	}

	// ボールの中心 p が動ける範囲を出ている中で、一番深いもの(出ていなければ depth=0)。
	// (Debug ビルドで重かったので、Vector3 の演算を使わずに float で書いている)
	Violation DeepestViolation(const ArenaShape& a, const Vector3& p, float r)
	{
		float bestDepth = 0.0f, bnx = 0.0f, bny = 0.0f, bnz = 0.0f;
		BounceSurface bestSurf = BounceSurface::Floor;
		// 床・天井(どの辺にも共通)
		if (r - p.y > bestDepth) { bestDepth = r - p.y; bnx = 0.0f; bny = 1.0f; bnz = 0.0f; bestSurf = BounceSurface::Floor; }
		if (p.y - (a.height - r) > bestDepth) { bestDepth = p.y - (a.height - r); bnx = 0.0f; bny = -1.0f; bnz = 0.0f; bestSurf = BounceSurface::Ceiling; }
		const float Rf = a.floorRampRadius, Rc = a.ceilingRampRadius;
		const float farU = Rf + Rc + r + 1.0f;
		for (int i = 0; i < 8; ++i) {
			const float nx = a.edgeNormal[i].x, nz = a.edgeNormal[i].z;
			const float u = a.edgeOffset[i] - (nx * p.x + nz * p.z);	// 壁の面からの内向きの距離
			if (u > farU) continue;	// この壁から十分遠い
			// 縮めた形の、この壁の断面(u, y): 床→壁のカーブ(中心 (Rf, Rf)、半径 Rf-r)・壁・壁→天井のカーブ(中心 (Rc, H-Rc)、半径 Rc-r)。
			// contactY は、もとの面の上の接する点の高さ。法線は (内向きの水平) × cu + 上 × cy。
			float depth = 0.0f, contactY = p.y, cu = 1.0f, cy = 0.0f;
			BounceSurface surf = BounceSurface::Wall;
			if (p.y < Rf && u < Rf) {
				const float du = u - Rf, dy = p.y - Rf;
				const float len = std::sqrt(du * du + dy * dy);
				if (len <= Rf - r || len <= 1e-5f) continue;
				depth = len - (Rf - r); cu = -du / len; cy = -dy / len;
				contactY = Rf + Rf * dy / len;
				surf = BounceSurface::FloorCurve;
			} else if (p.y > a.height - Rc && u < Rc) {
				const float du = u - Rc, dy = p.y - (a.height - Rc);
				const float len = std::sqrt(du * du + dy * dy);
				if (len <= Rc - r || len <= 1e-5f) continue;
				depth = len - (Rc - r); cu = -du / len; cy = -dy / len;
				contactY = (a.height - Rc) + Rc * dy / len;
				surf = BounceSurface::CeilingCurve;
			} else {
				depth = r - u;
				if (depth <= 0.0f) continue;
			}
			if (depth <= bestDepth) continue;
			// 奥の壁: 接する点がゴールの口(穴)の中なら、そこに壁は無い(縁は下で見る)
			if (a.goalEdgeSide[i] >= 0) {
				const int side = a.goalEdgeSide[i];
				if (((side == 1 && p.z > 0.0f) || (side == 0 && p.z < 0.0f)) && InsideGoalMouth(a, std::fabs(p.x), contactY)) continue;
			}
			bestDepth = depth; bnx = -nx * cu; bny = cy; bnz = -nz * cu; bestSurf = surf;
		}
		// ゴールの口の縁(ポスト・クロスバー): 縁の線までの3次元の距離が半径より近ければ当たる
		if (a.rimCount >= 2 && std::fabs(p.z) > a.halfDepth - Rf - r - 0.5f && std::fabs(p.x) < a.goalHalfWidth + r + 0.5f && p.y < a.goalHeight + r + 0.5f) {
			const int side = (p.z > 0.0f) ? 1 : 0;
			float rx = 0.0f, ry = 0.0f, rz = 0.0f;
			const float dist = GoalRimDistance(a, side, p.x, p.y, p.z, &rx, &ry, &rz);
			if (dist < r && dist > 1e-5f && r - dist > bestDepth) {
				bestDepth = r - dist; bnx = (p.x - rx) / dist; bny = (p.y - ry) / dist; bnz = (p.z - rz) / dist; bestSurf = BounceSurface::GoalRim;
			}
		}
		Violation v;
		v.depth = bestDepth; v.normal = Vector3(bnx, bny, bnz); v.surface = bestSurf;
		return v;
	}

	// 予測の点の「一番近い壁までの水平の距離」(ゴールの口の正面=床がゴールの中まで続く範囲では、奥の壁を数えない)
	float WallClearance(const ArenaShape& a, const Vector3& p)
	{
		float best = 1e9f;
		const float floorWidthInGoal = a.goalHalfWidth - a.goalBottomRadius;	// 床がゴールの中まで平らに続く x の範囲
		for (int i = 0; i < 8; ++i) {
			if (a.goalEdgeSide[i] >= 0 && std::fabs(p.x) < floorWidthInGoal) continue;
			const Vector3& n = a.edgeNormal[i];
			best = std::min(best, a.edgeOffset[i] - (n.x * p.x + n.z * p.z));
		}
		return best;
	}
}

void PredictBall(const Vector3& position, const Vector3& velocity, float ballRadius, float horizonSeconds, float stepSeconds,
	const ArenaShape& arenaIn, BallPrediction& out, const PredictOptions& opt)
{
	if (opt.floorOnly) { PredictBallFloorOnly(position, velocity, ballRadius, horizonSeconds, stepSeconds, out); return; }
	ArenaShape prepared;
	const ArenaShape* ap = &arenaIn;
	if (!arenaIn.prepared) { prepared = arenaIn; prepared.Prepare(); ap = &prepared; }
	const ArenaShape& a = *ap;
	stepSeconds = std::clamp(stepSeconds, 0.02f, 1.0f);
	out.step = stepSeconds;
	const int samples = std::min(kMaxPredictSamples, static_cast<int>(horizonSeconds / stepSeconds + 0.5f) + 1);
	Vector3 p = position;
	Vector3 v = velocity;
	const float sub = 1.0f / 120.0f;
	const int subs = std::max(1, static_cast<int>(stepSeconds / sub + 0.5f));
	const float h = stepSeconds / static_cast<float>(subs);
	const float r = ballRadius;
	out.count = 0;
	out.bounceCount = 0;
	out.goalSide = -1;
	out.goalTime = -1.0f;
	out.goalPos = Vector3::Zero;
	out.clearance[0] = WallClearance(a, p);
	out.pos[out.count++] = p;
	float t = 0.0f;
	// 押し戻して跳ね返す。面に垂直な速さは係数で反転(小さければ跳ねずに面に沿う)。面に沿う速さは垂直な速さの変化×摩擦だけ減らす(向きは保つ)。
	auto resolve = [&](const Vector3& n, float depth, BounceSurface surface) {
		p += n * depth;
		const float vn = v.Dot(n);
		if (vn >= 0.0f) return;
		float vnAfter = -vn * opt.restitution;
		if (vnAfter < 1.0f) vnAfter = 0.0f;
		const float dvn = vnAfter - vn;
		Vector3 vt = v - n * vn;
		const float ts = vt.Length();
		if (ts > 1e-4f && -vn >= opt.frictionMinApproach) {
			float loss = opt.friction * dvn;
			if (opt.tangentialCapRatio > 0.0f) loss = std::min(loss, ts * opt.tangentialCapRatio);
			const float ns = std::max(0.0f, ts - loss);
			vt *= ns / ts;
		}
		v = vt + n * vnAfter;
		if (-vn >= 1.0f && out.bounceCount < kMaxPredictBounces) {
			PredictBounce& b = out.bounces[out.bounceCount++];
			b.time = t; b.pos = p; b.normal = n; b.surface = surface; b.approach = -vn;
		}
	};
	// 速くするための値(壁から十分遠く、ゴールの口の縁からも遠いときは、床・天井だけを見る。Debug ビルドで重かったため)
	float enx[8], enz[8], eoff[8];
	for (int k = 0; k < 8; ++k) { enx[k] = a.edgeNormal[k].x; enz[k] = a.edgeNormal[k].z; eoff[k] = a.edgeOffset[k]; }
	const float freeWall = std::max(a.floorRampRadius, a.ceilingRampRadius);	// 壁からこれ以上離れていれば、壁・カーブには触れない
	const float rimZ = a.halfDepth - a.floorRampRadius - r - 0.5f;
	const float rimX = a.goalHalfWidth + r + 0.5f;
	const float rimY = a.goalHeight + r + 0.5f;
	for (int i = 1; i < samples; ++i) {
		for (int s = 0; s < subs; ++s) {
			t += h;
			v.y += kBallGravity * h;
			p += v * h;
			float umin = 1e9f;
			for (int k = 0; k < 8; ++k) { const float u = eoff[k] - (enx[k] * p.x + enz[k] * p.z); if (u < umin) umin = u; }
			const bool nearRim = a.rimCount >= 2 && std::fabs(p.z) > rimZ && std::fabs(p.x) < rimX && p.y < rimY;
			if (umin >= freeWall && !nearRim) {
				// 壁から遠い: 床と天井だけ(ゴールラインも越えていない)
				if (p.y < r) resolve(Vector3(0.0f, 1.0f, 0.0f), r - p.y, BounceSurface::Floor);
				else if (p.y > a.height - r) resolve(Vector3(0.0f, -1.0f, 0.0f), p.y - (a.height - r), BounceSurface::Ceiling);
				if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
				continue;
			}
			// 動ける範囲を出ていたら押し戻して跳ね返す。角(2つの面が近い所)では2回まで続けて直す。
			for (int it = 0; it < 3; ++it) {
				const Violation vio = DeepestViolation(a, p, r);
				if (vio.depth <= 0.0f) break;
				resolve(vio.normal, vio.depth, vio.surface);
			}
			// ゴール: ボールの中心が口の中から奥の壁の面(ゴールライン)を越えた
			if (std::fabs(p.z) >= a.halfDepth) {
				if (InsideGoalMouth(a, std::fabs(p.x), p.y)) {
					out.goalSide = (p.z > 0.0f) ? 1 : 0;
					out.goalTime = t;
					out.goalPos = p;
					return;
				}
			}
			if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z)) return;
		}
		out.clearance[out.count] = WallClearance(a, p);
		out.pos[out.count++] = p;
	}
}

float JumpRiseSeconds(float h)
{
	// bot_jump_reach.ps1 の A2(13フレーム押す、止まった車と10m/s で同じ値)。1.40m は地上で届く高さ(0秒)。3.52m が頂点(0.877秒)。間は直線で補う。
	static const float kH[] = { 1.40f, 1.60f, 1.80f, 2.00f, 2.20f, 2.40f, 2.60f, 2.80f, 3.00f, 3.20f, 3.40f, 3.52f };
	static const float kT[] = { 0.000f, 0.092f, 0.154f, 0.200f, 0.246f, 0.292f, 0.354f, 0.415f, 0.477f, 0.569f, 0.692f, 0.877f };
	constexpr int n = static_cast<int>(sizeof(kH) / sizeof(kH[0]));
	if (h <= kH[0]) return 0.0f;
	if (h > kJumpReachHeight) return -1.0f;
	for (int i = 1; i < n; ++i) {
		if (h <= kH[i]) { const float u = (h - kH[i - 1]) / (kH[i] - kH[i - 1]); return kT[i - 1] + (kT[i] - kT[i - 1]) * u; }
	}
	return -1.0f;
}

bool JumpNowMeetsBall(const BallPrediction& prediction, const Vector3& carPosition, const Vector3& carVelocity, float maxHorizontal, float* outTau)
{
	static const float kH[] = { 1.40f, 1.60f, 1.80f, 2.00f, 2.20f, 2.40f, 2.60f, 2.80f, 3.00f, 3.20f, 3.40f, 3.52f };
	static const float kT[] = { 0.000f, 0.092f, 0.154f, 0.200f, 0.246f, 0.292f, 0.354f, 0.415f, 0.477f, 0.569f, 0.692f, 0.877f };
	constexpr int n = static_cast<int>(sizeof(kH) / sizeof(kH[0]));
	if (prediction.count < 2 || prediction.step <= 0.0f) return false;
	const Vector3 v(carVelocity.x, 0.0f, carVelocity.z);
	for (int k = 1; k <= 105; ++k) {
		const float tau = static_cast<float>(k) / 120.0f;
		if (tau > kT[n - 1]) break;
		float reach = kH[n - 1];
		for (int i = 1; i < n; ++i) { if (tau <= kT[i]) { const float u = (tau - kT[i - 1]) / (kT[i] - kT[i - 1]); reach = kH[i - 1] + (kH[i] - kH[i - 1]) * u; break; } }
		const float s = tau / prediction.step;
		const int i0 = static_cast<int>(s);
		if (i0 + 1 >= prediction.count) break;
		const float u = s - static_cast<float>(i0);
		const Vector3 b = prediction.pos[i0] + (prediction.pos[i0 + 1] - prediction.pos[i0]) * u;
		if (reach < b.y) continue;
		if (b.y <= kGroundReachHeight) return false;	// 地上でも届く高さ: 跳ぶ必要がない
		const Vector3 c = carPosition + v * tau;
		const float dx = b.x - c.x, dz = b.z - c.z;
		if (outTau) *outTau = tau;
		return std::sqrt(dx * dx + dz * dz) <= maxHorizontal;
	}
	return false;
}

// 段階「壁」(2026-12-11): the wall points
WallSpot WallSpotOf(const ArenaShape& arenaIn, const Vector3& p)
{
	WallSpot s;
	ArenaShape prepared;
	const ArenaShape* ap = &arenaIn;
	if (!arenaIn.prepared) { prepared = arenaIn; prepared.Prepare(); ap = &prepared; }
	const ArenaShape& a = *ap;
	const float floorWidthInGoal = a.goalHalfWidth - a.goalBottomRadius;
	float best = 1e9f;
	int bi = -1;
	for (int i = 0; i < 8; ++i) {
		if (a.goalEdgeSide[i] >= 0 && std::fabs(p.x) < floorWidthInGoal) continue;
		const float d = a.edgeOffset[i] - (a.edgeNormal[i].x * p.x + a.edgeNormal[i].z * p.z);
		if (d < best) { best = d; bi = i; }
	}
	if (bi < 0) return s;
	const float R = a.floorRampRadius;
	const float rc = R - kCarHover;
	const float perp = best;
	const float y = p.y;
	s.edge = bi;
	s.normal = a.edgeNormal[bi];
	s.perp = perp;
	if (perp >= R) { s.surfaceDist = (y >= R) ? std::min(perp, y) : y; s.unfold = -(perp - R); }
	else if (y >= R) { s.surfaceDist = perp; s.unfold = 1.5707963f * rc + (y - R); }
	else {
		const float dx = R - perp, dy = R - y;
		s.surfaceDist = std::max(0.0f, R - std::sqrt(dx * dx + dy * dy));
		s.unfold = std::atan2(dx, dy) * rc;
	}
	s.floorEdge = Vector3(p.x, 0.0f, p.z) + s.normal * (perp - R);
	s.floorEdge.y = 0.0f;
	s.valid = true;
	return s;
}

Vector3 UnfoldedTarget(const WallSpot& spot, float contactDistance)
{
	return spot.floorEdge + spot.normal * std::max(0.0f, spot.unfold - contactDistance);
}

// 登る高さ 1m あたりに足す秒(重力に逆らう分。tests/headless/bot_wall_reach.ps1 の B に合わせた)
static constexpr float kClimbSecondsPerMeter = 0.01f;
// 壁の点は、この秒数だけ早く着ける点だけを選ぶ(壁の上は道のりの見積もりが粗く、ぎりぎりの点は間に合わない)
static constexpr float kWallArriveMargin = 0.15f;

float EstimateWallArrival(const ArrivalQuery& car, const ArenaShape& arena, const Vector3& point, float contactDistance, WallSpot* outSpot)
{
	const WallSpot ws = WallSpotOf(arena, point);
	if (outSpot) *outSpot = ws;
	if (!ws.valid) return 1e9f;
	ArrivalQuery q = car;
	q.allowReverse = false;
	float climbFrom = 0.0f;
	if (car.position.y > 0.8f) {
		// The car is on a curve or a wall already: when it is the same wall, unfold the car too (position, forward and velocity along the path).
		const WallSpot cs = WallSpotOf(arena, car.position);
		if (cs.valid && cs.edge == ws.edge && cs.unfold > 0.0f) {
			const Vector3 n = ws.normal;
			const Vector3 t(-n.z, 0.0f, n.x);
			const float rc = arena.floorRampRadius - kCarHover;
			const float phi = std::min(1.5707963f, cs.unfold / std::max(0.1f, rc));
			const Vector3 pathDir = n * std::cos(phi) + Vector3(0.0f, std::sin(phi), 0.0f);
			auto unf = [&](const Vector3& v) { return t * v.Dot(t) + n * v.Dot(pathDir); };
			q.position = cs.floorEdge + n * cs.unfold;
			q.forward = unf(car.forward);
			q.velocity = unf(car.velocity);
			q.yawRate = 0.0f;
			climbFrom = car.position.y;
		}
	}
	q.target = UnfoldedTarget(ws, contactDistance);
	const ArrivalEstimate e = EstimateArrival(q, SpeedModel::Magnitude);
	return e.total + kClimbSecondsPerMeter * std::max(0.0f, point.y - std::max(climbFrom, arena.floorRampRadius));
}

Vector3 UnfoldOnWall(const ArenaShape& a, int edge, const Vector3& p)
{
	if (edge < 0 || edge >= 8) return Vector3(p.x, 0.0f, p.z);
	const Vector3 n = a.edgeNormal[edge];
	const float R = a.floorRampRadius;
	const float rc = R - kCarHover;
	const float perp = a.edgeOffset[edge] - (n.x * p.x + n.z * p.z);
	float s;
	if (perp >= R) s = -(perp - R);
	else if (p.y >= R) s = 1.5707963f * rc + (p.y - R);
	else s = std::atan2(R - perp, std::max(0.0f, R - p.y)) * rc;
	const Vector3 base = Vector3(p.x, 0.0f, p.z) + n * (perp - R);
	return Vector3(base.x + n.x * s, 0.0f, base.z + n.z * s);
}

Vector3 FoldOnWall(const ArenaShape& a, int edge, const Vector3& q)
{
	if (edge < 0 || edge >= 8) return Vector3(q.x, kCarHover, q.z);
	const Vector3 n = a.edgeNormal[edge];
	const float R = a.floorRampRadius;
	const float rc = R - kCarHover;
	const float arc = 1.5707963f * rc;
	const float s = (n.x * q.x + n.z * q.z) - (a.edgeOffset[edge] - R);
	if (s <= 0.0f) return Vector3(q.x, kCarHover, q.z);
	const Vector3 base(q.x - n.x * s, 0.0f, q.z - n.z * s);
	if (s < arc) {
		const float phi = s / rc;
		const float out = rc * std::sin(phi);
		return Vector3(base.x + n.x * out, R - rc * std::cos(phi), base.z + n.z * out);
	}
	return Vector3(base.x + n.x * rc, R + (s - arc), base.z + n.z * rc);
}

Vector3 WallDriveTarget(const Car& car, const ArenaShape& arena, const Vector3& wallPoint)
{
	const Vector3 up = car.GetTrueUp();
	if (car.GetPosition().y > 0.8f || up.y < 0.9f) return wallPoint;
	const WallSpot ws = WallSpotOf(arena, wallPoint);
	if (!ws.valid || ws.unfold <= 0.0f) return wallPoint;
	return UnfoldedTarget(ws, 0.0f);
}

namespace {
	Intercept FindInterceptImpl(const ArrivalQuery& car, const BallPrediction& prediction, float contactDistance, const ArenaShape* arena, const WallParams* wallParams);
}

Intercept FindIntercept(const ArrivalQuery& car, const BallPrediction& prediction, float contactDistance)
{
	return FindInterceptImpl(car, prediction, contactDistance, nullptr, nullptr);
}

Intercept FindIntercept(const ArrivalQuery& car, const BallPrediction& prediction, float contactDistance, const ArenaShape& arena, const WallParams& wall)
{
	return FindInterceptImpl(car, prediction, contactDistance, (wall.maxHeight > 0.0f) ? &arena : nullptr, &wall);
}

namespace {
Intercept FindInterceptImpl(const ArrivalQuery& car, const BallPrediction& prediction, float contactDistance, const ArenaShape* arena, const WallParams* wallParams)
{
	Intercept best;
	int lastReachable = -1;
	bool lastJump = false;
	float lastRise = 0.0f;
	// 1点を調べる: 届く高さで、最高速の一直線でも間に合わない点でなく、到達時間 ≦ ボールがそこに来る時刻なら成功。
	bool lastWall = false;
	int lastEdge = -1;
	auto tryPoint = [&](int i, float& outEta) -> bool {
		const Vector3& b = prediction.pos[i];
		lastWall = false;
		// 段階D: 壁から kWallClearance より近い点は届かない点として飛ばす。
		// 段階「壁」: 壁の点を使うとき(arena がある)は、アリーナの面から 1.40m 以内・高さ maxHeight 以下で、自陣の奥の壁でなければ、壁の到達時間で見る。
		if (prediction.clearance[i] < kWallClearance) {
			if (!arena) return false;
			const WallSpot ws = WallSpotOf(*arena, b);
			if (!ws.valid) return false;
			if (ws.unfold > 0.0f) {
				if (ws.surfaceDist > kGroundReachHeight || b.y > wallParams->maxHeight) return false;
				if (wallParams->excludeGoalSide >= 0 && arena->goalEdgeSide[ws.edge] == wallParams->excludeGoalSide) return false;
				lastReachable = std::max(lastReachable, i);
				const float t = static_cast<float>(i) * prediction.step;
				const Vector3 u = UnfoldedTarget(ws, contactDistance);
				const float straight = std::sqrt((u.x - car.position.x) * (u.x - car.position.x) + (u.z - car.position.z) * (u.z - car.position.z));
				if (car.position.y < 0.8f && straight / kMaxSpeed > t + 1e-3f) return false;
				outEta = EstimateWallArrival(car, *arena, b, contactDistance);
				lastWall = true;
				lastEdge = ws.edge;
				return outEta + kWallArriveMargin <= t;
			}
			// (壁の近くでも床の平らな所の上の点は、床の点として見る)
		}
		// 段階C2: 地上で届く高さを超え、ジャンプで届く高さ以下の点は、ボールがそこに来る時刻から上昇の時間を引いた時刻に跳べる(時刻が0以上)ときだけ。
		// 跳ぶ点はボールの真下(車の中心がボールの中心の0.3m 手前)。
		lastJump = b.y > kGroundReachHeight;
		lastRise = lastJump ? JumpRiseSeconds(b.y) : 0.0f;
		if (lastJump && (lastRise < 0.0f || static_cast<float>(i) * prediction.step < lastRise)) return false;
		const float cd = lastJump ? 0.3f : contactDistance;
		lastReachable = std::max(lastReachable, i);
		const float t = static_cast<float>(i) * prediction.step;
		Vector3 to(b.x - car.position.x, 0.0f, b.z - car.position.z);
		const float dist = to.Length();
		const float reach = std::max(0.0f, dist - cd);
		if (reach / kMaxSpeed > t + 1e-3f) return false;	// 最高速で一直線でも間に合わない(到達時間の計算を省く)
		ArrivalQuery q = car;
		q.target = (dist > 1e-3f) ? Vector3(car.position.x + to.x * (reach / dist), 0.0f, car.position.z + to.z * (reach / dist)) : b;
		const ArrivalEstimate e = EstimateArrival(q, SpeedModel::Magnitude);
		outEta = e.total;
		return e.total <= t;
	};
	// 計算を軽くするため、まず kCoarseStride 点おきに調べ、間に合う点が見つかったら、その手前の区間を1点ずつ調べ直して最初の点を取る。
	// (粗い点のあいだだけ間に合う短い区間は見落とすことがある。そのときは次の粗い点か、予測の範囲外の扱いになる)
	constexpr int kCoarseStride = 4;
	int prevCoarse = -1;
	for (int i = 0; i < prediction.count; i += kCoarseStride) {
		float eta = 0.0f;
		if (!tryPoint(i, eta)) { prevCoarse = i; continue; }
		int found = i;
		float foundEta = eta;
		for (int j = prevCoarse + 1; j < i; ++j) {
			float ej = 0.0f;
			if (tryPoint(j, ej)) { found = j; foundEta = ej; break; }
		}
		best.valid = true;
		best.index = found;
		best.ballTime = static_cast<float>(found) * prediction.step;
		best.eta = foundEta;
		best.point = prediction.pos[found];
		// 見つかった点が壁の点かをもう一度調べる(上の調べ直しの途中で lastWall が上書きされるため)
		{ float dummy = 0.0f; tryPoint(found, dummy); }
		best.wall = lastWall;
		best.wallEdge = lastWall ? lastEdge : -1;
		best.jump = !best.wall && best.point.y > kGroundReachHeight;
		best.riseSeconds = best.jump ? JumpRiseSeconds(best.point.y) : 0.0f;
		return best;
	}
	// 粗い点に最後の点が含まれていなければ、最後の点の届く高さだけ記録する(下の予測の範囲外の扱いで使う)。
	for (int i = prediction.count - 1; i > lastReachable && i >= 0; --i) {
		if (prediction.pos[i].y <= kGroundReachHeight && prediction.clearance[i] >= kWallClearance) { lastReachable = i; break; }
	}
	// 予測の範囲では間に合わない: 最後の届く高さの点(無ければ最後の点)へ、予測の長さより後に着くとみなす。
	const int i = (lastReachable >= 0) ? lastReachable : std::max(0, prediction.count - 1);
	const Vector3& b = prediction.pos[i];
	ArrivalQuery q = car;
	q.target = b;
	const ArrivalEstimate e = EstimateArrival(q, SpeedModel::Magnitude);
	best.valid = false;
	best.index = i;
	best.ballTime = static_cast<float>(i) * prediction.step;
	best.eta = std::max(e.total, static_cast<float>(prediction.count) * prediction.step) + 0.5f;
	best.point = b;
	return best;
}
}	// namespace (FindInterceptImpl)

//==============================================================================
// 段階E1(2026-12-11): シュートの狙いとクリア
//==============================================================================
namespace {
	// 当て方の表(tests/headless/bot_hit_table.ps1 の A、2026-12-11、Release)。止まったボールの中心が車の中心線から横へ offset[m] ずれて
	// いると、ボールは車の向きから deg[度] だけその側へ飛ぶ。速さ 10・15・20・23m/s の平均(5m/s もほぼ同じ。1.2m では約64度)。
	struct HitSample { float offset; float deg; };
	const HitSample kHitTable[] = { { 0.0f, 0.0f }, { 0.2f, 5.6f }, { 0.4f, 11.6f }, { 0.6f, 20.0f }, { 0.8f, 30.8f }, { 1.0f, 40.4f } };
	constexpr int kHitCount = static_cast<int>(sizeof(kHitTable) / sizeof(kHitTable[0]));

	Vector3 FlatOf(const Vector3& v) { return Vector3(v.x, 0.0f, v.z); }
	Vector3 SafeNormalFlat(const Vector3& v, const Vector3& fallback)
	{
		Vector3 f = FlatOf(v);
		const float l = f.Length();
		return (l > 1e-4f) ? f / l : fallback;
	}
	// 平らな床の内側か(八角形の各辺から、床→壁のカーブの半径+margin だけ内側)。
	bool OnFlatFloor(const Vector3& p, const ArenaShape& a, float margin)
	{
		if (!a.prepared) return true;
		for (int k = 0; k < 8; ++k) {
			if (a.edgeNormal[k].x * p.x + a.edgeNormal[k].z * p.z > a.edgeOffset[k] - a.floorRampRadius - margin) return false;
		}
		return true;
	}
	// 水平の外積の y(a から b へ右回りなら正。左手系 Y 上、+Z 前で +X が右)。
	float CrossY(const Vector3& a, const Vector3& b) { return a.z * b.x - a.x * b.z; }
}

float HitDeflectionDeg(float offset)
{
	const float s = (offset < 0.0f) ? -1.0f : 1.0f;
	const float o = std::fabs(offset);
	if (o >= kHitTable[kHitCount - 1].offset) return s * kHitTable[kHitCount - 1].deg;
	for (int i = 1; i < kHitCount; ++i) {
		if (o <= kHitTable[i].offset) {
			const float t = (o - kHitTable[i - 1].offset) / (kHitTable[i].offset - kHitTable[i - 1].offset);
			return s * (kHitTable[i - 1].deg + (kHitTable[i].deg - kHitTable[i - 1].deg) * t);
		}
	}
	return s * kHitTable[kHitCount - 1].deg;
}

float HitOffsetForDeflection(float deg)
{
	const float s = (deg < 0.0f) ? -1.0f : 1.0f;
	const float d = std::fabs(deg);
	if (d >= kHitTable[kHitCount - 1].deg) return s * kHitTable[kHitCount - 1].offset;
	for (int i = 1; i < kHitCount; ++i) {
		if (d <= kHitTable[i].deg) {
			const float t = (d - kHitTable[i - 1].deg) / (kHitTable[i].deg - kHitTable[i - 1].deg);
			return s * (kHitTable[i - 1].offset + (kHitTable[i].offset - kHitTable[i - 1].offset) * t);
		}
	}
	return s * kHitTable[kHitCount - 1].offset;
}

float HitOutSpeed(float relSpeed)
{
	// 同じ表の正面(offset 0)の値: 相対速度 5→7.0、15→18.9、20→24.6、23→27.9m/s(10m/s は2回当たって16.5)。直線 1.2v+1 で近似する。
	return std::max(0.0f, 1.2f * std::max(0.0f, relSpeed) + 1.0f);
}

namespace {
	// Approach geometry (E1). The car should reach the contact point heading along pushDir. Take the turning circle that touches the line
	// through the contact point along pushDir, on the car's side (radius = turn radius at the car's speed from the turn table, +10 %).
	// Far from the circle: drive to the tangent point (the one from which the car runs round the circle in the direction that ends at the
	// contact point heading along pushDir). On the circle: aim a little further round it. Near the end of the arc (or already lined up):
	// the final straight point, contact - pushDir x min(6 m, half the distance). A car in front of the ball goes round it at the side.
	struct ApproachGeom { Vector3 target{}; float arc = 0.0f; float radius = 0.0f; bool finalLeg = true; };
	Vector3 RotateFlat(const Vector3& v, float a) { const float c = std::cos(a), s = std::sin(a); return Vector3(v.x * c - v.z * s, 0.0f, v.x * s + v.z * c); }
	ApproachGeom MakeApproach(const Vector3& carPosition, float carSpeed, const Vector3& contact, const Vector3& pushDir, float leadMax, const ArenaShape& arena)
	{
		constexpr float kTwoPi = 6.2831853f;
		constexpr float kFinalArc = 0.30f;			// remaining arc [rad] below which the final straight point is used
		constexpr float kLookAhead = 0.5f;			// on the circle: aim this far round [rad]
		ApproachGeom g;
		const Vector3 c = FlatOf(contact);
		const Vector3 car = FlatOf(carPosition);
		const Vector3 toC = c - car;
		const float dist = toC.Length();
		const float lead = std::min({ std::max(0.0f, leadMax), 6.0f, 0.5f * dist });
		const Vector3 finalPoint = c - pushDir * lead;
		g.target = finalPoint;
		const float r = TurnRadiusAt(std::clamp(carSpeed, 6.0f, kMaxSpeed)) * 1.1f;
		g.radius = r;
		Vector3 side(pushDir.z, 0.0f, -pushDir.x);
		if ((car - c).Dot(side) < 0.0f) side = -side;
		const bool lined = dist > 1e-3f && toC.Dot(pushDir) / dist > 0.97f;	// already lined up with the contact (within ~14 deg)
		if (!lined) {
			// Both circles (left and right of the line); take the one with the shorter path (straight to the tangent point + arc).
			float bestCost = 1e9f;
			for (int sgn = 0; sgn < 2; ++sgn) {
				const Vector3 sd = (sgn == 0) ? side : -side;
				const Vector3 cc = c + sd * r;		// circle centre
				const Vector3 r0 = c - cc;
				const float travel = (CrossY(r0, pushDir) >= 0.0f) ? 1.0f : -1.0f;	// direction of travel round the circle (CrossY sign)
				const Vector3 d = car - cc;
				const float dd = d.Length();
				if (dd <= r * 0.6f) continue;		// well inside this circle: cannot follow it
				if (!OnFlatFloor(cc, arena, r * 0.8f)) continue;	// the circle would run up the walls
				Vector3 t;
				float straight = 0.0f;
				if (dd > r + 0.3f) {
					const float al = std::acos(std::clamp(r / dd, -1.0f, 1.0f));
					const Vector3 dh = d / dd;
					const Vector3 t1 = cc + RotateFlat(dh, al) * r;
					const Vector3 t2 = cc + RotateFlat(dh, -al) * r;
					t = (CrossY(t1 - cc, t1 - car) * travel > 0.0f) ? t1 : t2;
					straight = (t - car).Length();
				} else {
					t = cc + (d / dd) * r;			// on the circle (roughly)
				}
				Vector3 rt = t - cc;
				const float phi = std::atan2(CrossY(rt, r0), rt.Dot(r0));
				float arc = travel * phi;
				if (arc < 0.0f) arc += kTwoPi;
				const float cost = straight + arc * r;
				if (cost >= bestCost) continue;
				bestCost = cost;
				if (dd <= r + 0.3f) {
					// aim kLookAhead further round (not past the contact point)
					const float step = std::min(kLookAhead, arc);
					const Vector3 a1 = RotateFlat(rt, step), a2 = RotateFlat(rt, -step);
					rt = (CrossY(rt, a1) * travel > 0.0f) ? a1 : a2;
					t = cc + rt;
					arc -= step;
				}
				if (arc > kFinalArc) { g.target = t; g.arc = arc; g.finalLeg = false; }
				else { g.target = finalPoint; g.arc = 0.0f; g.finalLeg = true; }
			}
		}
		// A car in front of the ball (pushDir side) would hit the ball on the way: go round it at the side.
		const Vector3 ball = c + pushDir * kHitContactDepth;
		const Vector3 rel = car - ball;
		const float along = rel.Dot(pushDir);
		if (along > -1.3f) {
			const Vector3 seg = g.target - car;
			const float sl2 = seg.LengthSquared();
			const float k = (sl2 > 1e-6f) ? std::clamp(-rel.Dot(seg) / sl2, 0.0f, 1.0f) : 0.0f;
			const float miss = (car + seg * k - ball).Length();
			if (miss < 2.0f) {
				const float u = std::clamp((along + 1.3f) / 1.6f, 0.0f, 1.0f);
				const float w = u * u * (3.0f - 2.0f * u);
				g.target = c - pushDir * std::max(lead, 2.5f * w) + side * (3.0f * w);
				g.arc = 0.0f;
				g.finalLeg = true;
			}
		}
		if (!OnFlatFloor(g.target, arena, 0.5f)) {
			// Off the flat floor: fall back to the final straight point (shrunk if needed).
			Vector3 p = finalPoint;
			float l = lead;
			for (int k = 0; k < 6 && l > 0.05f && !OnFlatFloor(p, arena, 0.5f); ++k) { l *= 0.5f; p = c - pushDir * l; }
			g.target = OnFlatFloor(p, arena, 0.5f) ? p : c;
			g.arc = 0.0f;
			g.finalLeg = true;
		}
		return g;
	}
}

Vector3 ApproachPoint(const Vector3& carPosition, float carSpeed, const Vector3& contact, const Vector3& pushDir, float leadMax, const ArenaShape& arena)
{
	return MakeApproach(carPosition, carSpeed, contact, pushDir, leadMax, arena).target;
}

float AimedArrival(const ArrivalQuery& car, const Vector3& contact, const Vector3& pushDir, float leadMax, const ArenaShape& arena)
{
	const Vector3 c = FlatOf(contact);
	const float speed = FlatOf(car.velocity).Length();
	const ApproachGeom g = MakeApproach(car.position, speed, c, pushDir, leadMax, arena);
	ArrivalQuery q1 = car;
	q1.allowReverse = false;
	q1.target = g.target;
	const ArrivalEstimate e1 = EstimateArrival(q1, SpeedModel::Magnitude);
	if (!g.finalLeg) {
		// Then round the circle to the contact point at the speed the circle was made for.
		const float v = std::clamp(speed, 6.0f, kMaxSpeed);
		return e1.total + g.arc * g.radius / v;
	}
	const float leg = (c - g.target).Length();
	if (leg < 0.05f) return e1.total;
	// 経由点での向き=車→経由点、速さ=その区間の平均の速さ(5〜23m/s)とみなし、そこから当てる点(pushDir の向きにまっすぐ先)までを足す。
	ArrivalQuery q2 = car;
	q2.allowReverse = false;
	q2.position = g.target;
	q2.forward = SafeNormalFlat(g.target - car.position, SafeNormalFlat(car.forward, Vector3(0.0f, 0.0f, 1.0f)));
	const float vAvg = (e1.total > 0.05f) ? e1.distance / e1.total : speed;
	q2.velocity = q2.forward * std::clamp(std::max(vAvg, e1.startSpeed), 5.0f, kMaxSpeed);
	q2.yawRate = 0.0f;
	q2.target = c;
	return e1.total + EstimateArrival(q2, SpeedModel::Magnitude).total;
}

AimedHit PlanAimAt(const ArrivalQuery& car, const BallPrediction& pr, int i, int ownSide, const ArenaShape& arena,
	const AimParams& params, float ballRadius, AimMode want, const AimedHit* prev)
{
	AimedHit h;
	if (i < 0 || i >= pr.count || want == AimMode::None) return h;
	const Vector3 b = pr.pos[i];
	if (b.y > kGroundReachHeight || pr.clearance[i] < kWallClearance) return h;
	const float t = static_cast<float>(i) * pr.step;
	// その点のボールの水平の速度(前後の点の差)。
	const int j0 = std::max(0, i - 1), j1 = std::min(pr.count - 1, i + 1);
	const Vector3 vb = (j1 > j0) ? FlatOf(pr.pos[j1] - pr.pos[j0]) / (static_cast<float>(j1 - j0) * pr.step) : Vector3::Zero;
	const Vector3 carFwd = SafeNormalFlat(car.forward, Vector3(0.0f, 0.0f, 1.0f));
	const Vector3 bf = FlatOf(b);
	const float dist = (bf - FlatOf(car.position)).Length();
	const Vector3 a = SafeNormalFlat(bf - car.position, carFwd);	// そのまま当てたときの車の向き
	const float vCar = std::clamp(std::max(FlatOf(car.velocity).Length(), dist / std::max(t, 0.1f)), 6.0f, kMaxSpeed);
	const Vector3 n = SafeNormalFlat(vb + a * HitOutSpeed(std::max(1.0f, vCar - vb.Dot(a))), a);	// そのまま当てたときに飛ぶ向き(見込み)
	const float zs = (ownSide == 0) ? -1.0f : 1.0f;
	const Vector3 ownGoal(0.0f, 0.0f, zs * arena.halfDepth);
	const float oppZ = -zs * arena.halfDepth;
	Vector3 d;
	Vector3 goalPoint;
	if (want == AimMode::Shot) {
		// 自陣ゴールの中央から clearDistance 以内、または自陣のゴールラインから clearDistance 以内(自陣の深い所=隅を含む)ならクリア。
		if ((bf - ownGoal).Length() < params.clearDistance || std::fabs(ownGoal.z - bf.z) < params.clearDistance) return h;
		if ((oppZ - bf.z) * (-zs) < 2.0f) return h;	// 相手のゴールラインの手前2m より奥(ライン際・ゴールの横)からは狙わない
		const float w = std::max(1.0f, arena.goalHalfWidth - ballRadius - params.postMargin);
		const Vector3 dL = SafeNormalFlat(Vector3(-w, 0.0f, oppZ) - bf, a);
		const Vector3 dR = SafeNormalFlat(Vector3(w, 0.0f, oppZ) - bf, a);
		const float cone = std::acos(std::clamp(dL.Dot(dR), -1.0f, 1.0f));
		if (cone < params.minConeDeg * 3.14159265f / 180.0f) return h;
		const float cLR = CrossY(dL, dR);
		const bool inside = (CrossY(dL, n) * cLR >= 0.0f) && (CrossY(n, dR) * cLR >= 0.0f) && n.Dot(dL + dR) > 0.0f;
		d = inside ? n : ((n.Dot(dL) > n.Dot(dR)) ? dL : dR);
		if (prev && prev->valid && prev->mode == AimMode::Shot && std::fabs(prev->goalPoint.x) <= w + 0.01f) d = SafeNormalFlat(Vector3(prev->goalPoint.x, 0.0f, oppZ) - bf, d);
		const float tz = (std::fabs(d.z) > 1e-4f) ? (oppZ - bf.z) / d.z : 0.0f;
		goalPoint = bf + d * std::max(0.0f, tz);
		h.mode = AimMode::Shot;
	} else {
		const Vector3 away = SafeNormalFlat(bf - ownGoal, Vector3(0.0f, 0.0f, -zs));
		const float m = std::clamp(params.clearMinAway, 0.0f, 0.95f);
		const float dn = n.Dot(away);
		if (prev && prev->valid && prev->mode == AimMode::Clear && prev->shotDir.Dot(away) >= m) {
			d = prev->shotDir;
		} else if (dn >= m) {
			d = n;
		} else {
			Vector3 q = n - away * dn;
			if (q.Length() < 1e-3f) {
				q = Vector3(away.z, 0.0f, -away.x);
				const float sx = (bf.x >= 0.0f) ? 1.0f : -1.0f;	// 近い側の横の壁の方
				if (q.x * sx < 0.0f) q = -q;
			}
			q.Normalize();
			d = away * m + q * std::sqrt(1.0f - m * m);
		}
		goalPoint = bf + d * 20.0f;
		h.mode = AimMode::Clear;
	}
	// 押す向き: ボールが速度 vb を持っているので、飛ぶ速度 ≒ vb + 押した速さ×押す向き(当て方の表の「ボールの速度にほぼ足される」)。
	// vb + S×u が d と同じ向きになる u を求める(S は相対速度から決まるので2回繰り返す)。
	Vector3 u = d;
	for (int it = 0; it < 2; ++it) {
		const float s = HitOutSpeed(std::max(1.0f, vCar - vb.Dot(u)));
		const float db = d.Dot(vb);
		const float disc = db * db - vb.LengthSquared() + s * s;
		const float k = (disc > 0.0f) ? db + std::sqrt(disc) : std::max(db, 0.1f);
		u = SafeNormalFlat(d * k - vb, d);
	}
	if (u.Dot(d) < std::cos(params.maxPushTurnDeg * 3.14159265f / 180.0f)) { h.mode = AimMode::None; return h; }
	const Vector3 contact = bf - u * kHitContactDepth;
	if (!OnFlatFloor(contact, arena, 0.0f)) { h.mode = AimMode::None; return h; }
	// ボールの後ろに向きをそろえる場所があること(押す向きの反対側へ3m の点が、平らな床の端から1m 以上内側)。
	if (!OnFlatFloor(contact - u * 3.0f, arena, 1.0f)) { h.mode = AimMode::None; return h; }
	h.valid = true;
	h.index = i;
	h.ballTime = t;
	h.ballPoint = b;
	h.shotDir = d;
	h.pushDir = u;
	h.contact = contact;
	h.goalPoint = goalPoint;
	return h;
}

AimedHit FindAimedHit(const ArrivalQuery& car, const BallPrediction& pr, int startIndex, int ownSide, const ArenaShape& arena,
	const AimParams& params, float ballRadius, const AimedHit* prev)
{
	AimedHit none;
	if (pr.count <= 0) return none;
	const int start = std::clamp(startIndex, 0, pr.count - 1);
	const int span = static_cast<int>(std::lround(std::max(0.0f, params.searchSeconds) / std::max(1e-3f, pr.step)));
	const int end = std::min(pr.count - 1, start + span);
	// 最初に間に合うシュートと、最初に間に合うクリアを探す。シュートがクリアより shotPatience 秒以内の遅れで打てるならシュートにする
	// (同じ点で先に試すだけだと、少し遅い点なら打てるシュートより、手前で打てるクリアを選んでしまう)。
	const float carSpeed = FlatOf(car.velocity).Length();
	// 予測の点 i で、モード want の狙いが間に合うか(間に合えば eta を入れて返す)。
	// At most kTryBudget full tries per search (each try is up to three arrival estimates), to bound the worst case (nothing reachable).
	constexpr int kTryBudget = 24;
	int tries = 0;
	auto tryPoint = [&](int i, AimMode want) -> AimedHit {
		if (tries >= kTryBudget) return AimedHit{};
		const float t = static_cast<float>(i) * pr.step;
		AimedHit h = PlanAimAt(car, pr, i, ownSide, arena, params, ballRadius, want, prev);
		if (!h.valid) return AimedHit{};
		++tries;
		// 回り込みなしで当てる点まで行く時間(下限)で先に省く。
		ArrivalQuery q = car;
		q.target = h.contact;
		if (EstimateArrival(q, SpeedModel::Magnitude).total > t) return AimedHit{};
		const float eta = AimedArrival(car, h.contact, h.pushDir, params.leadMax, arena);
		if (eta > t) return AimedHit{};
		h.eta = eta;
		return h;
	};
	// 計算を軽くするため(2026-12-11):
	//  ・旋回を数えずに今の速さから無制限のブーストでまっすぐ走っても届かない点は、狙いを計算しない(下限)。
	//  ・点は1つおきに調べ、見つかったら1つ前の点も試して、早いほうを使う(最初に間に合う点を探す結果はほぼ同じ)。
	auto reachable = [&](int i) -> bool {
		const float t = static_cast<float>(i) * pr.step;
		const Vector3& b = pr.pos[i];
		if (b.y > kGroundReachHeight || pr.clearance[i] < kWallClearance) return false;
		const float d = (FlatOf(b) - FlatOf(car.position)).Length() - kHitContactDepth - 0.5f;
		return StraightSeconds(carSpeed, d, -1.0f) <= t + 1e-3f;
	};
	AimedHit found[2];
	for (int i = start; i <= end; i += 2) {
		const float t = static_cast<float>(i) * pr.step;
		if (!reachable(i)) continue;
		for (int w = 0; w < 2; ++w) {
			if (found[w].valid) continue;
			if (w == 1 && found[0].valid) continue;	// シュートが先に見つかったら、それより後のクリアは要らない
			if (w == 0 && found[1].valid && t > found[1].ballTime + params.shotPatience + 1e-4f) continue;
			const AimMode want = (w == 0) ? AimMode::Shot : AimMode::Clear;
			AimedHit h = tryPoint(i, want);
			if (!h.valid) continue;
			if (i - 1 >= start && reachable(i - 1)) {
				AimedHit e = tryPoint(i - 1, want);
				if (e.valid) h = e;
			}
			found[w] = h;
		}
		if (found[0].valid) break;
		if (found[1].valid && t > found[1].ballTime + params.shotPatience + 1e-4f) break;
		if (tries >= kTryBudget) break;
	}
	if (found[0].valid) return found[0];
	if (found[1].valid) return found[1];
	return none;
}

// ---- 段階E2: フリップで打つ ----
// 表(bot_hit_table.ps1 の D、2回目は5フレーム目、1回目は当てる点まで0.45秒の所で押した行。止まった床のボール):
// 速さ[m/s] → 1回目を押してから当たるまでのフレーム(1/65秒)、その間に車が進んだ距離[m]、当たる直前の車の中心とボールの中心の水平の距離[m]。
FlipTiming FlipTimingAt(float speed)
{
	static const float kV[] = { 8.0f, 12.0f, 16.0f, 20.0f, 23.0f };
	static const float kFrames[] = { 23.0f, 24.0f, 25.0f, 27.0f, 30.0f };
	static const float kTravel[] = { 4.03f, 5.65f, 7.32f, 8.96f, 10.31f };
	static const float kReach[] = { 1.16f, 1.34f, 1.46f, 1.63f, 1.62f };
	constexpr int n = static_cast<int>(sizeof(kV) / sizeof(kV[0]));
	const float v = std::clamp(speed, kV[0], kV[n - 1]);
	int i = 1;
	while (i < n - 1 && v > kV[i]) ++i;
	const float u = (v - kV[i - 1]) / (kV[i] - kV[i - 1]);
	FlipTiming t;
	t.contactSeconds = (kFrames[i - 1] + (kFrames[i] - kFrames[i - 1]) * u) / 65.0f;
	t.travel = kTravel[i - 1] + (kTravel[i] - kTravel[i - 1]) * u;
	t.reach = kReach[i - 1] + (kReach[i] - kReach[i - 1]) * u;
	// 表は速さ8m/s から。8m/s より遅いときは、進む距離だけ速さに比例させる(時刻と距離の関係は保つ)
	if (speed < kV[0] && speed > 0.0f) t.travel *= speed / kV[0];
	return t;
}

bool FlipNowMeetsBall(const BallPrediction& prediction, const Vector3& carPosition, const Vector3& carVelocity, const Vector3& carForward,
	float maxHeight, float maxLateral, float maxLate, float dt)
{
	if (prediction.count < 2 || prediction.step <= 0.0f) return false;
	Vector3 fwd(carForward.x, 0.0f, carForward.z);
	const float fl = fwd.Length();
	if (fl < 1e-3f) return false;
	fwd /= fl;
	const Vector3 right(fwd.z, 0.0f, -fwd.x);
	const float speed = carVelocity.x * fwd.x + carVelocity.z * fwd.z;
	if (speed < 1.0f) return false;
	const FlipTiming t = FlipTimingAt(speed);
	const float s = t.contactSeconds / prediction.step;
	const int i0 = static_cast<int>(s);
	if (i0 + 1 >= prediction.count) return false;
	const float u = s - static_cast<float>(i0);
	const Vector3 b = prediction.pos[i0] + (prediction.pos[i0 + 1] - prediction.pos[i0]) * u;
	if (b.y > maxHeight) return false;
	const Vector3 rel(b.x - carPosition.x, 0.0f, b.z - carPosition.z);
	const float lateral = std::fabs(rel.Dot(right));
	if (lateral > maxLateral) return false;
	const float remain = rel.Dot(fwd) - t.travel - t.reach;	// 押すのが遅れるほど小さい(負=行き過ぎ)
	return remain <= 0.5f * speed * dt && remain >= -maxLate;
}

}	// namespace BotDrive
