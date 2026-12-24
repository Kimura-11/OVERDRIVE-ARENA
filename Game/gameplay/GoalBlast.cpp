#include "GoalBlast.h"
#include <algorithm>
#include <cmath>
#include "../system/TuningStore.h"

namespace GoalBlast {

Params& GetParams()
{
	static Params instance;
	return instance;
}

float& GoalCelebrationSeconds()
{
	static float seconds = 3.4f;	// 2026-11-22: 本家の録画の観察からの目安(公式の値ではない)
	return seconds;
}

void DrawTuningUI()
{
	if (Tune::TreeNode("GoalCelebration")) {
		// 下限1.5秒: 爆発の見た目(約1.45秒、CancelsOnKickoff)より短いと、演出の終わりの KickoffStart で爆発が途中で切れるため。
		Tune::SliderFloat("GoalCelebrationSeconds", &GoalCelebrationSeconds(), 1.5f, 10.0f);
		Tune::TreePop();
	}
	Params& p = GetParams();
	if (Tune::TreeNode("GoalBlast")) {
		Tune::Checkbox("BlastEnabled", &p.enabled);
		Tune::SliderFloat("BlastRadius", &p.radius, 0.0f, 40.0f);
		Tune::SliderFloat("BlastCenterSpeed", &p.centerSpeed, 0.0f, 60.0f);
		Tune::SliderFloat("BlastUpAngleDeg", &p.upAngleDeg, 0.0f, 80.0f);
		Tune::SliderFloat("BlastFalloffPower", &p.falloffPower, 0.2f, 4.0f);
		Tune::Checkbox("BlastLiftOff", &p.liftOff);
		Tune::SliderFloat("BlastCancelInward", &p.cancelInward, 0.0f, 1.0f);
		Tune::SliderFloat("BlastInnerRadius", &p.innerRadius, 0.0f, 40.0f);
		Tune::SliderFloat("BlastPitchUpDeg", &p.pitchUpDeg, 0.0f, 45.0f);
		Tune::SliderFloat("BlastMaxApexHeight", &p.maxApexHeight, 0.0f, 30.0f);
		Tune::TreePop();
	}
}

Vector3 GoalLineCenter(const Vector3& ballPos, const Vector3& ballVel, float planeZ)
{
	// 判定のフレームのボールは線の奥にいるので、速度でさかのぼる時間 t = (z - planeZ) / vz(0〜上限に丸める)。
	float t = 0.0f;
	if (std::fabs(ballVel.z) > 1.0e-3f) {
		t = std::clamp((ballPos.z - planeZ) / ballVel.z, 0.0f, kGoalLineMaxBacktrack);
	}
	return Vector3(ballPos.x - ballVel.x * t, std::max(0.0f, ballPos.y - ballVel.y * t), planeZ);
}

Vector3 AwayFromGoal(bool scoredInPositiveZGoal)
{
	return Vector3(0.0f, 0.0f, scoredInPositiveZGoal ? -1.0f : 1.0f);
}

Vector3 HorizontalDirection(const Vector3& center, const Vector3& carPos, bool scoredInPositiveZGoal)
{
	const Vector3 away = AwayFromGoal(scoredInPositiveZGoal);
	const float dx = carPos.x - center.x;
	const float dz = carPos.z - center.z;
	const float distance = std::sqrt(dx * dx + dz * dz);
	if (distance < 1.0e-4f) {
		return away;
	}
	const Vector3 radial(dx / distance, 0.0f, dz / distance);
	if (distance >= kRadialBlendDistance) {
		return radial;
	}
	// 水平の角度で混ぜる(ベクトルの足し算だと、反対の向き同士で長さ0になり向きが飛ぶため)。
	// s = smoothstep(0, 1, 距離 / kRadialBlendDistance)。0m で反対の向き、kRadialBlendDistance で放射状。
	const float u = distance / kRadialBlendDistance;
	const float s = u * u * (3.0f - 2.0f * u);
	const float awayAngle = std::atan2(away.x, away.z);
	float delta = std::atan2(radial.x, radial.z) - awayAngle;
	const float pi = 3.14159265f;
	while (delta > pi) delta -= 2.0f * pi;
	while (delta < -pi) delta += 2.0f * pi;
	const float angle = awayAngle + delta * s;
	return Vector3(std::sin(angle), 0.0f, std::cos(angle));
}

Vector3 Direction(const Params& params, const Vector3& horizontal)
{
	const float angle = std::clamp(params.upAngleDeg, 0.0f, 89.0f) * 3.14159265f / 180.0f;
	return Vector3(horizontal.x * std::cos(angle), std::sin(angle), horizontal.z * std::cos(angle));
}

float Weight(const Params& params, const Vector3& center, const Vector3& carPos)
{
	if (!params.enabled || params.radius <= 0.0f) {
		return 0.0f;
	}
	const float distance = (carPos - center).Length();
	if (distance >= params.radius) {
		return 0.0f;
	}
	// 内側の半径の中は最大の強さ。外側は 1 - x^指数(x は内側の半径から半径の端までを0〜1にした距離。内側の半径は半径より小さく丸める)。
	const float inner = std::clamp(params.innerRadius, 0.0f, params.radius * 0.999f);
	if (distance <= inner) {
		return 1.0f;
	}
	const float x = std::clamp((distance - inner) / (params.radius - inner), 0.0f, 1.0f);
	return std::clamp(1.0f - std::pow(x, std::max(0.01f, params.falloffPower)), 0.0f, 1.0f);
}

Vector3 TiltAxis(const Vector3& towardCenterHorizontal)
{
	// 中心の側の水平の向き t を上へ持ち上げる回転の軸は cross(t, 上)
	// (2026-11-22の計測: 前が+Zの車で軸 -X の回転が機首上げ。cross(+Z, +Y) = -X)。
	return towardCenterHorizontal.Cross(Vector3(0.0f, 1.0f, 0.0f));
}

Vector3 TiltAngularVelocity(const Params& params, const Vector3& towardCenterHorizontal, float weight,
	const Vector3& carRight, const Vector3& carUp, const Vector3& carForward, const Vector3& dampingPitchYawRoll)
{
	if (weight <= 0.0f || params.pitchUpDeg <= 0.0f) {
		return Vector3::Zero;
	}
	// 目標の傾き(回転のベクトル、ラジアン)を車の軸に分け、各軸の減衰の割合を掛けると、入力が無いときの減衰で止まるまでに
	// 回る角度がちょうど目標になる(角度 = 回転の速さ / 減衰の割合)。
	const Vector3 tilt = TiltAxis(towardCenterHorizontal) * (params.pitchUpDeg * 3.14159265f / 180.0f * weight);
	return carRight * (tilt.Dot(carRight) * dampingPitchYawRoll.x)
		+ carUp * (tilt.Dot(carUp) * dampingPitchYawRoll.y)
		+ carForward * (tilt.Dot(carForward) * dampingPitchYawRoll.z);
}

Result Compute(const Params& params, const Vector3& center, bool scoredInPositiveZGoal, const Vector3& carPos, const Vector3& carVel)
{
	Result r;
	r.velocity = carVel;
	r.horizontal = HorizontalDirection(center, carPos, scoredInPositiveZGoal);
	r.direction = Direction(params, r.horizontal);
	r.weight = Weight(params, center, carPos);
	if (r.weight <= 0.0f) {
		return r;
	}
	r.deltaV = r.direction * (params.centerSpeed * r.weight);

	// 足す前の打ち消し: 中心へ向かう水平の速度(水平の向きと逆の成分)と、下向きの速度を、重み×cancelInward の割合で消す。
	Vector3 v = carVel;
	const float cancel = std::clamp(params.cancelInward, 0.0f, 1.0f) * r.weight;
	const float outward = v.x * r.horizontal.x + v.z * r.horizontal.z;
	if (outward < 0.0f) {
		v.x -= r.horizontal.x * outward * cancel;
		v.z -= r.horizontal.z * outward * cancel;
	}
	if (v.y < 0.0f) {
		v.y -= v.y * cancel;
	}
	r.velocity = v + r.deltaV;
	// 頂点の高さの上限: h + vy²/(2g) が上限を超えるなら、上限に収まるところまで vy だけを小さくする(水平の速度はそのまま)。
	// 打ち上げの判定と傾きは、抑えた後の vy で決める。
	r.upSpeedBeforeCap = r.velocity.y;
	if (params.maxApexHeight > 0.0f && r.velocity.y > 0.0f) {
		const float room = params.maxApexHeight - carPos.y;
		const float allowed = (room > 0.0f) ? std::sqrt(2.0f * kApexGravity * room) : 0.0f;
		if (r.velocity.y > allowed) {
			r.velocity.y = allowed;
			r.apexCapped = true;
		}
	}
	r.launch = params.liftOff && r.velocity.y >= kLiftOffMinUpSpeed;
	return r;
}

}
