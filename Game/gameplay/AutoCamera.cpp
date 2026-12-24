#include "AutoCamera.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../system/TuningStore.h"

// VS ボットの観戦の「オートカム」(2026-12-15、段階2)。設計は AutoCamera.h の先頭のコメント。

namespace {
	AutoCamera::Params g_params;
	constexpr float kPi = 3.14159265358979f;
	float RadToDeg(float r) { return r * 180.0f / kPi; }
	float DegToRad(float d) { return d * kPi / 180.0f; }

	// 線分 ab と点 p の距離の2乗
	float SegPointDistSq(const Vector3& a, const Vector3& b, const Vector3& p)
	{
		const Vector3 ab = b - a;
		const float len2 = ab.LengthSquared();
		float t = (len2 > 1e-12f) ? (p - a).Dot(ab) / len2 : 0.0f;
		t = std::clamp(t, 0.0f, 1.0f);
		return (a + ab * t - p).LengthSquared();
	}

	// 2本の線分 p1q1・p2q2 の最も近い点の距離の2乗(Real-Time Collision Detection 5.1.9 の形)
	float SegSegDistSq(const Vector3& p1, const Vector3& q1, const Vector3& p2, const Vector3& q2)
	{
		const Vector3 d1 = q1 - p1, d2 = q2 - p2, r = p1 - p2;
		const float a = d1.Dot(d1), e = d2.Dot(d2), f = d2.Dot(r);
		float s = 0.0f, t = 0.0f;
		if (a <= 1e-12f && e <= 1e-12f) return r.LengthSquared();
		if (a <= 1e-12f) {
			t = std::clamp(f / e, 0.0f, 1.0f);
		} else {
			const float c = d1.Dot(r);
			if (e <= 1e-12f) {
				s = std::clamp(-c / a, 0.0f, 1.0f);
			} else {
				const float b = d1.Dot(d2);
				const float denom = a * e - b * b;
				s = (denom > 1e-12f) ? std::clamp((b * f - c * e) / denom, 0.0f, 1.0f) : 0.0f;
				t = (b * s + f) / e;
				if (t < 0.0f) { t = 0.0f; s = std::clamp(-c / a, 0.0f, 1.0f); }
				else if (t > 1.0f) { t = 1.0f; s = std::clamp((b - c) / a, 0.0f, 1.0f); }
			}
		}
		return ((p1 + d1 * s) - (p2 + d2 * t)).LengthSquared();
	}

	void ClampInside(const DirectorCamera::Input& in, Vector3& p)
	{
		const float m = AutoCamera::kInsideMargin;
		p.x = std::clamp(p.x, -in.arenaHalfWidth + m, in.arenaHalfWidth - m);
		p.z = std::clamp(p.z, -in.arenaHalfDepth + m, in.arenaHalfDepth - m);
		p.y = std::clamp(p.y, m, in.arenaCeiling - m);
	}

	// 臨界減衰の2次の追従(Game Programming Gems 4「Critically Damped Ease-In/Ease-Out Smoothing」の近似。行き過ぎない)。
	Vector3 SmoothDamp(const Vector3& current, const Vector3& target, Vector3& velocity, float smoothTime, float dt)
	{
		smoothTime = std::max(1e-3f, smoothTime);
		const float omega = 2.0f / smoothTime;
		const float x = omega * dt;
		const float ex = 1.0f / (1.0f + x + 0.48f * x * x + 0.235f * x * x * x);
		const Vector3 change = current - target;
		const Vector3 temp = (velocity + change * omega) * dt;
		velocity = (velocity - temp * omega) * ex;
		Vector3 out = target + (change + temp) * ex;
		if ((target - current).Dot(out - target) > 0.0f) {	// 近似の式が目標を越えたら、目標で止める(行き過ぎない)
			out = target;
			velocity = Vector3();
		}
		return out;
	}
}

AutoCamera::Params& AutoCamera::GetParams() { return g_params; }

void AutoCamera::DrawTuningUI()
{
	if (Tune::TreeNode("SpectateAutoCam")) {
		Tune::SliderFloat("SideOutside", &g_params.sideOutside, 0.5f, 7.5f);
		Tune::SliderFloat("SideHeight", &g_params.sideHeight, 2.0f, 19.5f);
		Tune::SliderFloat("SideZ", &g_params.sideZ, 0.0f, 42.0f);
		Tune::SliderFloat("CornerX", &g_params.cornerX, 10.0f, 40.0f);
		Tune::SliderFloat("CornerOutside", &g_params.cornerOutside, 0.5f, 7.5f);
		Tune::SliderFloat("CornerHeight", &g_params.cornerHeight, 2.0f, 19.5f);
		Tune::SliderFloat("IdealDistance", &g_params.idealDistance, 5.0f, 80.0f);
		Tune::SliderFloat("MinDistance", &g_params.minDistance, 0.0f, 40.0f);
		Tune::SliderFloat("MaxDistance", &g_params.maxDistance, 10.0f, 120.0f);
		Tune::SliderFloat("MaxLookDown", &g_params.maxLookDown, 10.0f, 89.0f);
		Tune::SliderFloat("MinHoldSeconds", &g_params.minHoldSeconds, 0.0f, 10.0f);
		Tune::SliderFloat("MaxHoldSeconds", &g_params.maxHoldSeconds, 1.0f, 60.0f);
		Tune::SliderFloat("MinCutAngle", &g_params.minCutAngle, 0.0f, 90.0f);
		Tune::SliderFloat("OcclusionSeconds", &g_params.occlusionSeconds, 0.0f, 3.0f);
		Tune::SliderFloat("PanTime", &g_params.panTime, 0.02f, 2.0f);
		Tune::SliderFloat("LeadSeconds", &g_params.leadSeconds, 0.0f, 1.0f);
		Tune::SliderFloat("IncludeCarRadius", &g_params.includeCarRadius, 0.0f, 40.0f);
		Tune::SliderFloat("FovMin", &g_params.fovMin, 10.0f, 120.0f);
		Tune::SliderFloat("FovMax", &g_params.fovMax, 10.0f, 140.0f);
		Tune::SliderFloat("FovMargin", &g_params.fovMargin, 1.0f, 3.0f);
		Tune::SliderFloat("FovTime", &g_params.fovTime, 0.02f, 5.0f);
		Tune::SliderFloat("RailHalf", &g_params.railHalf, 0.0f, 20.0f);
		Tune::SliderFloat("RailTime", &g_params.railTime, 0.05f, 10.0f);
		Tune::SliderFloat("GoalShotDistance", &g_params.goalShotDistance, 1.0f, 20.0f);
		Tune::SliderFloat("GoalShotHeight", &g_params.goalShotHeight, 0.0f, 10.0f);
		Tune::SliderFloat("GoalShotFov", &g_params.goalShotFov, 20.0f, 120.0f);
		Tune::TreePop();
	}
}

const char* AutoCamera::PhaseName(Phase phase)
{
	switch (phase) {
	case Phase::Kickoff: return "kickoff";
	case Phase::Station: return "station";
	case Phase::GoalShot: return "goal_shot";
	default: return "none";
	}
}

void AutoCamera::Reset(uint32_t seed)
{
	const Fault keep = m_fault;
	*this = AutoCamera{};
	m_fault = keep;
	m_director.Reset(seed);
}

//------------------------------------------------------------------------------
// 式
//------------------------------------------------------------------------------
Vector3 AutoCamera::StationBase(const Params& p, const Input& in, int station)
{
	const float hw = in.base.arenaHalfWidth;
	const float hd = in.base.arenaHalfDepth;
	if (station < kSideStationCount) {
		const float side = (station < 3) ? -1.0f : 1.0f;
		const int k = station % 3;
		return Vector3(side * (hw + p.sideOutside), p.sideHeight, static_cast<float>(k - 1) * p.sideZ);
	}
	const int c = station - kSideStationCount;
	const float x = (c % 2 == 0) ? -p.cornerX : p.cornerX;
	const float z = (c < 2) ? -(hd + p.cornerOutside) : (hd + p.cornerOutside);
	return Vector3(x, p.cornerHeight, z);
}

float AutoCamera::RailTarget(const Params& p, const Input& in, int station)
{
	if (station < 0 || station >= kSideStationCount) return 0.0f;
	const float t = in.base.ballPosition.z - StationBase(p, in, station).z;
	return std::clamp(t, -p.railHalf, p.railHalf);
}

float AutoCamera::RailTargetFor(const Input& in, int station) const
{
	if (m_fault == Fault::Rail && station >= 0 && station < kSideStationCount) {
		return in.base.ballPosition.z - StationBase(g_params, in, station).z;	// 検査用: 切らない
	}
	return RailTarget(g_params, in, station);
}

Vector3 AutoCamera::StationPosition(const Input& in, int station) const
{
	Vector3 pos = StationBase(g_params, in, station);
	if (station >= 0 && station < kSideStationCount) pos.z += m_rail[station];
	return pos;
}

bool AutoCamera::LineVisible(const Input& in, const Vector3& from, const Vector3& to)
{
	Vector3 dir = to - from;
	const float len = dir.Length();
	if (len < 1e-3f) return true;
	dir /= len;
	// ボールの手前の表面まで(ボールに触れている車がボールの向こう側にいても、見通しを切らないように)
	const Vector3 end = (len > in.ballRadius) ? to - dir * in.ballRadius : from;
	const float rc2 = kCarOccluderRadius * kCarOccluderRadius;
	for (int s = 0; s < in.base.carCount && s < kMaxCars; ++s) {
		const DirectorCamera::CarIn& c = in.base.cars[s];
		if (!c.valid) continue;
		if (SegPointDistSq(from, end, c.position) < rc2) return false;
	}
	// ゴールの枠(左右のポストとクロスバー。両方のゴール)
	const float rf2 = kFrameOccluderRadius * kFrameOccluderRadius;
	const float w = in.goalHalfWidth, h = in.goalHeight;
	for (int g = 0; g < 2; ++g) {
		const float z = (g == 0) ? -in.base.arenaHalfDepth : in.base.arenaHalfDepth;
		const Vector3 bl(-w, 0.0f, z), tl(-w, h, z), br(w, 0.0f, z), tr(w, h, z);
		if (SegSegDistSq(from, end, bl, tl) < rf2) return false;
		if (SegSegDistSq(from, end, br, tr) < rf2) return false;
		if (SegSegDistSq(from, end, tl, tr) < rf2) return false;
	}
	return true;
}

AutoCamera::Eval AutoCamera::Evaluate(const Params& p, const Input& in, const Vector3& position)
{
	Eval e;
	e.position = position;
	const Vector3& ball = in.base.ballPosition;
	const float dx = ball.x - position.x, dz = ball.z - position.z;
	e.distance = std::sqrt(dx * dx + dz * dz);
	e.lookDown = RadToDeg(std::atan2(position.y - ball.y, std::max(e.distance, 1e-4f)));
	e.inRange = e.distance >= p.minDistance && e.distance <= p.maxDistance && e.lookDown <= p.maxLookDown;
	e.visible = LineVisible(in, position, ball);
	e.score = std::fabs(e.distance - p.idealDistance);
	return e;
}

float AutoCamera::ViewAngleDegrees(const Vector3& fromA, const Vector3& fromB, const Vector3& target)
{
	Vector3 a(target.x - fromA.x, 0.0f, target.z - fromA.z);
	Vector3 b(target.x - fromB.x, 0.0f, target.z - fromB.z);
	if (a.LengthSquared() < 1e-8f || b.LengthSquared() < 1e-8f) return 0.0f;
	a.Normalize();
	b.Normalize();
	return RadToDeg(std::acos(std::clamp(a.Dot(b), -1.0f, 1.0f)));
}

Vector3 AutoCamera::LookTarget(const Params& p, const Input& in)
{
	const Vector3& ball = in.base.ballPosition;
	Vector3 sum = ball * kBallWeight;
	float w = kBallWeight;
	if (p.includeCarRadius > 0.0f) {
		for (int s = 0; s < in.base.carCount && s < kMaxCars; ++s) {
			const DirectorCamera::CarIn& c = in.base.cars[s];
			if (!c.valid) continue;
			const float d = (c.position - ball).Length();
			if (d >= p.includeCarRadius) continue;
			const float wc = 1.0f - d / p.includeCarRadius;
			sum += c.position * wc;
			w += wc;
		}
	}
	return sum / w + in.ballVelocity * p.leadSeconds;
}

float AutoCamera::RequiredFov(const Params& p, const Input& in, const Vector3& position, const Vector3& lookAt)
{
	Vector3 f = lookAt - position;
	if (f.LengthSquared() < 1e-8f) f = Vector3(0.0f, 0.0f, 1.0f);
	f.Normalize();
	Vector3 right(f.z, 0.0f, -f.x);	// 左手系(x 右・y 上・z 前)で前方向の右
	if (right.LengthSquared() < 1e-8f) right = Vector3(1.0f, 0.0f, 0.0f);
	right.Normalize();
	Vector3 up = f.Cross(right);
	up.Normalize();
	const float aspect = std::max(0.1f, in.aspect);
	float maxTan = 0.0f;
	auto need = [&](const Vector3& point, float radius) {
		const Vector3 v = point - position;
		const float z = v.Dot(f);
		if (z < kMinViewDepth) return;
		const float x = std::fabs(v.Dot(right)) + radius;
		const float y = std::fabs(v.Dot(up)) + radius;
		maxTan = std::max(maxTan, std::max(x, y * aspect) / z);
	};
	need(in.base.ballPosition, in.ballRadius);
	for (int s = 0; s < in.base.carCount && s < kMaxCars; ++s) {
		const DirectorCamera::CarIn& c = in.base.cars[s];
		if (!c.valid) continue;
		if ((c.position - in.base.ballPosition).Length() >= p.includeCarRadius) continue;
		need(c.position, kCarOccluderRadius);
	}
	return RadToDeg(2.0f * std::atan(maxTan)) * p.fovMargin;	// 上下限は呼ぶ側で切る(検査用の fault=fov で切らないため)
}

void AutoCamera::GoalShotPose(const Params& p, const Input& in, int slot, Output& out)
{
	const Vector3 car = in.base.cars[slot].position;
	Vector3 c(-car.x, 0.0f, -car.z);	// 車から場の中央への水平の向き
	if (c.LengthSquared() < 1e-6f) c = Vector3(0.0f, 0.0f, (car.z >= 0.0f) ? -1.0f : 1.0f);
	c.Normalize();
	out.poseActive = true;
	out.position = car + c * p.goalShotDistance + Vector3(0.0f, p.goalShotHeight, 0.0f);
	ClampInside(in.base, out.position);
	out.lookAt = car + Vector3(0.0f, kGoalShotLookUp, 0.0f);
	out.up = Vector3(0.0f, 1.0f, 0.0f);
	out.fovHorizontal = p.goalShotFov;
	out.shownSlot = slot;
}

//------------------------------------------------------------------------------
// 置き場所の選び方と追い方
//------------------------------------------------------------------------------
int AutoCamera::PickStation(const Input& in, bool penalize, int exclude) const
{
	const Params& p = g_params;
	const Vector3& ball = in.base.ballPosition;
	const bool havePrev = penalize && m_station >= 0 && m_fault != Fault::NoAngle;
	const Vector3 prevPos = (m_station >= 0) ? StationPosition(in, m_station) : Vector3();
	int best = -1;
	float bestScore = 1e30f;
	for (int s = 0; s < kStationCount; ++s) {
		if (s == exclude) continue;
		Vector3 pos = StationBase(p, in, s);
		if (s < kSideStationCount) pos.z += RailTargetFor(in, s);	// 替えた瞬間はレールの目標の位置に置く
		const Eval e = Evaluate(p, in, pos);
		const bool inRange = (m_fault == Fault::NoLimits) ? true : e.inRange;
		if (!inRange || !e.visible) continue;
		float score = e.score;
		if (havePrev && ViewAngleDegrees(prevPos, pos, ball) < p.minCutAngle) score += kSameAnglePenalty;
		if (score < bestScore) { bestScore = score; best = s; }
	}
	return best;
}

void AutoCamera::UpdateLook(const Input& in, float dt, bool snap)
{
	const Params& p = g_params;
	const Vector3 target = LookTarget(p, in);
	if (snap || m_fault == Fault::Pan) {
		m_look = target;
		m_lookVel = Vector3();
	} else {
		m_look = SmoothDamp(m_look, target, m_lookVel, p.panTime, dt);
	}
	float req = RequiredFov(p, in, StationPosition(in, m_station), m_look);
	if (m_fault != Fault::Fov) req = std::clamp(req, p.fovMin, std::max(p.fovMin, p.fovMax));
	if (snap) {
		m_fov = req;
	} else {
		m_fov += (req - m_fov) * (1.0f - std::exp(-dt / std::max(1e-3f, p.fovTime)));
	}
}

void AutoCamera::EnterStation(const Input& in, int station, const char* reason)
{
	if (station < 0) {
		// 使える置き場所が無い: 距離が理想にいちばん近い置き場所(見通し・範囲は問わない)
		float best = 1e30f;
		station = 0;
		for (int s = 0; s < kStationCount; ++s) {
			Vector3 pos = StationBase(g_params, in, s);
			if (s < kSideStationCount) pos.z += RailTargetFor(in, s);
			const float score = Evaluate(g_params, in, pos).score;
			if (score < best) { best = score; station = s; }
		}
	}
	m_phase = Phase::Station;
	m_station = station;
	if (station < kSideStationCount) m_rail[station] = RailTargetFor(in, station);
	m_holdTime = 0.0f;
	m_occludedTime = 0.0f;
	m_evalTimer = 0.0f;
	m_curEval = Evaluate(g_params, in, StationPosition(in, station));
	m_lastReason = reason;
	++m_cuts;
	UpdateLook(in, 0.0f, true);
}

void AutoCamera::ForceStationForTest(const Input& in, int station)
{
	EnterStation(in, station, "test");
}

void AutoCamera::UpdateStation(const Input& in, float dt, Output& out)
{
	const Params& p = g_params;
	// レール(今の置き場所だけ。ほかは替えた瞬間に目標の位置へ置く)
	if (m_station < kSideStationCount) {
		const float target = RailTargetFor(in, m_station);
		m_rail[m_station] += (target - m_rail[m_station]) * (1.0f - std::exp(-dt / std::max(1e-3f, p.railTime)));
	}
	m_holdTime += dt;
	m_curEval = Evaluate(p, in, StationPosition(in, m_station));
	if (m_fault == Fault::NoLimits) m_curEval.inRange = true;
	if (!m_curEval.visible && m_fault != Fault::Occlusion) m_occludedTime += dt;
	else m_occludedTime = 0.0f;

	bool cut = false;
	m_evalTimer += dt;
	if (m_evalTimer >= kEvalInterval - 1e-6f) {
		m_evalTimer -= kEvalInterval;
		if (m_evalTimer > kEvalInterval) m_evalTimer = 0.0f;
		++m_evaluations;
		const bool unusable = !m_curEval.inRange || m_occludedTime >= p.occlusionSeconds;
		const float minHold = (m_fault == Fault::MinHold) ? 0.0f : p.minHoldSeconds;
		const char* reason = nullptr;
		if (unusable && m_holdTime >= minHold) reason = !m_curEval.inRange ? "range" : "occluded";
		else if (m_holdTime >= p.maxHoldSeconds) reason = "max_hold";
		if (reason) {
			const int next = PickStation(in, true, m_station);
			if (next >= 0) {
				EnterStation(in, next, reason);
				++m_stationCuts;
				cut = true;
			}
		}
	}
	if (!cut) UpdateLook(in, dt, false);
	out.poseActive = true;
	out.position = StationPosition(in, m_station);
	out.lookAt = m_look;
	out.up = Vector3(0.0f, 1.0f, 0.0f);
	out.fovHorizontal = m_fov;
	out.shownSlot = -1;
	out.cut = out.cut || cut;
}

AutoCamera::Output AutoCamera::Update(const Input& in)
{
	const float dt = std::max(0.0f, in.base.dt);
	const Params& p = g_params;
	Output out;
	const DirectorCamera::Output dout = m_director.Update(in.base);
	const DirectorCamera::Phase dph = m_director.GetPhase();

	// 1. ゴールの瞬間: 得点した車(いなければ最後に触れた車)の寄りの絵へカット。どちらもいなければ今の絵のまま。
	const bool celebrationStarted = in.base.celebration && !m_prevCelebration;
	if (celebrationStarted && m_fault != Fault::GoalShot) {
		int slot = -1;
		auto ok = [&](int s) { return s >= 0 && s < in.base.carCount && s < kMaxCars && in.base.cars[s].valid; };
		if (ok(in.goalScorerSlot)) slot = in.goalScorerSlot;
		else if (ok(in.base.lastTouchSlot)) slot = in.base.lastTouchSlot;
		if (slot >= 0) {
			m_phase = Phase::GoalShot;
			m_goalSlot = slot;
			++m_goalShots;
			++m_cuts;
			m_lastReason = "goal";
			out.cut = true;
		}
	}
	// 2. キックオフ(ディレクターが寄りの絵を始めた): ディレクターの部品に任せる。
	if (dph == DirectorCamera::Phase::Shots && m_phase != Phase::Kickoff) {
		m_phase = Phase::Kickoff;
		++m_cuts;
		m_lastReason = "kickoff";
		out.cut = true;
	}
	bool entered = false;
	if (m_phase == Phase::GoalShot) {
		if (!in.base.celebration && !in.base.kickoff) {
			EnterStation(in, PickStation(in, false, -1), "after_goal");
			entered = true;
			out.cut = true;
		} else {
			GoalShotPose(p, in, m_goalSlot, out);
		}
	}
	if (m_phase == Phase::Kickoff || m_phase == Phase::None) {
		if (dph == DirectorCamera::Phase::Shots || dph == DirectorCamera::Phase::Overview) {
			out.poseActive = dout.poseActive;
			out.position = dout.position;
			out.lookAt = dout.lookAt;
			out.up = dout.up;
			out.fovHorizontal = dout.fovHorizontal;
			out.shownSlot = (dph == DirectorCamera::Phase::Shots) ? m_director.ShotCar() : -1;
			const bool shotChanged = (dph == DirectorCamera::Phase::Shots) && m_director.Shots() != m_prevDirectorShot;
			const bool overviewStarted = (dph == DirectorCamera::Phase::Overview) && m_prevDirectorPhase != DirectorCamera::Phase::Overview;
			if ((shotChanged || overviewStarted) && !out.cut) {
				++m_cuts;
				out.cut = true;
			}
			m_phase = Phase::Kickoff;
		} else {
			// 真上の絵が終わった(またはキックオフの外から始まった): 置き場所の選び方へ
			EnterStation(in, PickStation(in, false, -1), (m_phase == Phase::Kickoff) ? "overview_end" : "start");
			entered = true;
			out.cut = true;
		}
	}
	if (m_phase == Phase::Station) {
		if (entered) {
			out.poseActive = true;
			out.position = StationPosition(in, m_station);
			out.lookAt = m_look;
			out.up = Vector3(0.0f, 1.0f, 0.0f);
			out.fovHorizontal = m_fov;
			out.shownSlot = -1;
		} else {
			UpdateStation(in, dt, out);
		}
	}
	m_prevCelebration = in.base.celebration;
	m_prevDirectorShot = m_director.Shots();
	m_prevDirectorPhase = dph;
	m_last = out;
	return out;
}

//------------------------------------------------------------------------------
// 自己検査(作った値を渡して規則を確かめる)
//------------------------------------------------------------------------------
int AutoCamera::SelfTest(std::string& report, Fault fault)
{
	int fails = 0;
	char line[320];
	auto check = [&](bool ok, const char* name, const char* detail) {
		char out[640];
		std::snprintf(out, sizeof(out), "%s %s %s\n", ok ? "[PASS]" : "[FAIL]", name, detail ? detail : "");
		report += out;
		if (!ok) ++fails;
	};
	const Params saved = g_params;
	const DirectorCamera::Params savedDir = DirectorCamera::GetParams();
	g_params = Params{};	// 既定値で確かめる
	DirectorCamera::GetParams() = DirectorCamera::Params{};
	const Params& p = g_params;
	const float dt = 1.0f / 65.0f;

	AutoCamera cam;
	cam.SetFault(fault);
	cam.Reset(4242u);
	Input in;
	in.base.dt = dt;
	in.base.carCount = 4;
	const Vector3 kick[4] = { Vector3(-20.48f, 0.3f, -25.6f), Vector3(-2.56f, 0.3f, -38.4f), Vector3(20.48f, 0.3f, 25.6f), Vector3(2.56f, 0.3f, 38.4f) };
	for (int s = 0; s < 4; ++s) {
		in.base.cars[s].valid = true;
		in.base.cars[s].position = kick[s];
		in.base.cars[s].forward = Vector3(-kick[s].x, 0.0f, -kick[s].z);
		in.base.cars[s].forward.Normalize();
		in.base.cars[s].eta = 2.0f + 0.5f * s;
	}
	in.base.ballPosition = Vector3(0.0f, 0.93f, 0.0f);
	auto fovOk = [&](float fov) { return fov >= p.fovMin - 1e-3f && fov <= p.fovMax + 1e-3f; };

	// 1. 置き場所: 10か所が式どおり(既定値で x=±45・z=0/±28・高さ12、角寄り x=±30・z=±56・高さ14)。
	{
		const Vector3 want[kStationCount] = {
			Vector3(-45, 12, -28), Vector3(-45, 12, 0), Vector3(-45, 12, 28), Vector3(45, 12, -28), Vector3(45, 12, 0), Vector3(45, 12, 28),
			Vector3(-30, 14, -56), Vector3(30, 14, -56), Vector3(-30, 14, 56), Vector3(30, 14, 56) };
		int bad = 0;
		for (int s = 0; s < kStationCount; ++s) if ((StationBase(p, in, s) - want[s]).Length() > 1e-4f) ++bad;
		std::snprintf(line, sizeof(line), "bad=%d", bad);
		check(bad == 0, "stations: 10 places outside the walls (side x=+-45 z=0/+-28 y=12, corner x=+-30 z=+-56 y=14)", line);
	}

	// 2. キックオフ: カウントダウンの間はディレクターの寄りの絵そのもの。GO で真上の絵、終わったら置き場所へカット。
	{
		in.base.kickoff = true;
		int badPose = 0, notKick = 0, shotCuts = 0, badShown = 0;
		int prevShots = -1;
		for (int f = 0; f < 195; ++f) {
			const Output o = cam.Update(in);
			if (cam.GetPhase() != Phase::Kickoff) ++notKick;
			const DirectorCamera::Output& d = cam.Director().LastOutput();
			if (!o.poseActive || (o.position - d.position).Length() > 1e-5f || (o.lookAt - d.lookAt).Length() > 1e-5f || std::fabs(o.fovHorizontal - d.fovHorizontal) > 1e-4f) ++badPose;
			if (o.shownSlot != cam.Director().ShotCar()) ++badShown;
			if (cam.Director().Shots() != prevShots) { if (!o.cut) ++badPose; ++shotCuts; prevShots = cam.Director().Shots(); }
		}
		std::snprintf(line, sizeof(line), "not_kickoff=%d bad_pose=%d bad_shown=%d shots=%d", notKick, badPose, badShown, shotCuts);
		check(notKick == 0 && badPose == 0 && badShown == 0 && shotCuts >= 2, "kickoff: the countdown uses the director's close shots (same pose, cut on each new shot, shown car)", line);
		in.base.kickoff = false;
		Output o = cam.Update(in);
		const bool goOk = cam.GetPhase() == Phase::Kickoff && cam.Director().GetPhase() == DirectorCamera::Phase::Overview && o.cut && o.shownSlot < 0;
		int frames = 1;
		while (cam.GetPhase() == Phase::Kickoff && frames < 2000) { o = cam.Update(in); ++frames; }
		const int wantFrames = static_cast<int>(std::ceil(DirectorCamera::GetParams().overviewSeconds / dt)) + 1;
		std::snprintf(line, sizeof(line), "go_ok=%d frames=%d want=%d+-1 phase=%s cut=%d station=%d", goOk ? 1 : 0, frames, wantFrames, PhaseName(cam.GetPhase()), o.cut ? 1 : 0, cam.Station());
		check(goOk && std::abs(frames - wantFrames) <= 1 && cam.GetPhase() == Phase::Station && o.cut && o.poseActive, "kickoff: GO -> the director's overview, then a cut to a station", line);
	}

	// 3. 最初の置き場所: 使える中で距離が理想にいちばん近い。位置は置き場所+レール、視野角は範囲内。
	{
		int want = -1;
		float best = 1e30f;
		for (int s = 0; s < kStationCount; ++s) {
			Vector3 pos = StationBase(p, in, s);
			if (s < kSideStationCount) pos.z += RailTarget(p, in, s);
			const Eval e = Evaluate(p, in, pos);
			if (e.usable() && e.score < best) { best = e.score; want = s; }
		}
		const Output& o = cam.LastOutput();
		const bool posOk = (o.position - cam.StationPosition(in, cam.Station())).Length() < 1e-4f;
		std::snprintf(line, sizeof(line), "station=%d want=%d usable=%d dist=%.2f pos_ok=%d fov=%.1f", cam.Station(), want, cam.CurrentEval().usable() ? 1 : 0, cam.CurrentEval().distance, posOk ? 1 : 0, o.fovHorizontal);
		check(cam.Station() == want && want >= 0 && posOk && fovOk(o.fovHorizontal), "station: the first station is the usable one closest to IdealDistance", line);
	}

	// 4. パン: 注視点は行き過ぎずに追う(1フレームで跳ばない)。
	{
		for (int s = 0; s < 4; ++s) in.base.cars[s].valid = false;	// 車なし(注視点=ボールだけ)
		cam.ForceStationForTest(in, 1);	// (-45, 12, 0)
		const float x0 = cam.LookAt().x;
		in.base.ballPosition = Vector3(4.0f, 0.93f, 0.0f);
		const float target = LookTarget(p, in).x;
		float prev = x0, maxX = x0, firstStep = 0.0f;
		bool monotonic = true;
		for (int f = 0; f < 98; ++f) {	// 1.5 秒
			cam.Update(in);
			const float x = cam.LookAt().x;
			if (f == 0) firstStep = (x - x0) / (target - x0);
			if (x < prev - 1e-5f) monotonic = false;
			maxX = std::max(maxX, x);
			prev = x;
		}
		std::snprintf(line, sizeof(line), "first_step=%.3f overshoot=%.4f final_gap=%.3f monotonic=%d", firstStep, maxX - target, target - prev, monotonic ? 1 : 0);
		check(firstStep > 0.0f && firstStep < 0.3f && maxX <= target + 1e-3f && monotonic && std::fabs(target - prev) < 0.2f, "pan: the look point follows with a critically damped curve (no jump, no overshoot)", line);
	}

	// 5. 見通し: 車がボールを隠す → OcclusionSeconds 続けて、MinHoldSeconds 映していれば、見通しのある置き場所へカット。
	{
		in.base.ballPosition = Vector3(0.0f, 0.93f, 0.0f);
		cam.ForceStationForTest(in, 1);	// (-45, 12, 0)、映した時間 0
		in.base.cars[0].valid = true;
		in.base.cars[0].position = (Vector3(-45.0f, 12.0f, 0.0f) + in.base.ballPosition) * 0.5f;	// 線の中ほどに浮かせた車
		const bool hidden = !LineVisible(in, Vector3(-45.0f, 12.0f, 0.0f), in.base.ballPosition);
		float t = 0.0f, cutAt = -1.0f;
		for (int f = 0; f < 325 && cutAt < 0.0f; ++f) {	// 5 秒
			const Output o = cam.Update(in);
			t += dt;
			if (o.cut) cutAt = t;
		}
		const float lo = p.minHoldSeconds - dt * 0.5f, hi = p.minHoldSeconds + kEvalInterval + dt * 2.0f;
		std::snprintf(line, sizeof(line), "hidden=%d cut_at=%.3f s (want %.2f..%.2f) to station %d visible=%d reason=%s", hidden ? 1 : 0, cutAt, lo, hi, cam.Station(), cam.CurrentEval().visible ? 1 : 0, cam.LastReason());
		check(hidden && cutAt >= lo && cutAt <= hi && cam.Station() != 1 && cam.CurrentEval().visible, "occlusion: a car hiding the ball for OcclusionSeconds -> cut after MinHoldSeconds to a station that sees the ball", line);
		in.base.cars[0].valid = false;
	}

	// 6. 距離の範囲: ボールが置き場所に近づきすぎた(MinDistance 未満)→ MinHoldSeconds でカット。
	{
		in.base.ballPosition = Vector3(0.0f, 0.93f, 0.0f);
		cam.ForceStationForTest(in, 4);	// (45, 12, 0)
		in.base.ballPosition = Vector3(38.0f, 0.93f, 0.0f);	// 水平の距離 7m
		float t = 0.0f, cutAt = -1.0f;
		for (int f = 0; f < 325 && cutAt < 0.0f; ++f) {
			const Output o = cam.Update(in);
			t += dt;
			if (o.cut) cutAt = t;
		}
		const float lo = p.minHoldSeconds - dt * 0.5f, hi = p.minHoldSeconds + kEvalInterval + dt * 2.0f;
		const Eval& e = cam.CurrentEval();
		std::snprintf(line, sizeof(line), "cut_at=%.3f s (want %.2f..%.2f) station=%d dist=%.2f lookdown=%.1f reason=%s", cutAt, lo, hi, cam.Station(), e.distance, e.lookDown, cam.LastReason());
		check(cutAt >= lo && cutAt <= hi && cam.Station() != 4 && e.distance >= p.minDistance && e.distance <= p.maxDistance && e.lookDown <= p.maxLookDown,
			"range: the ball too close to the station -> cut after MinHoldSeconds to a station in range", line);
	}

	// 7. 最長の表示時間と向きの差: 使える置き場所のまま MaxHoldSeconds で替え、ほとんど同じ向きの置き場所は避ける。
	{
		// 罰が選び方を変える場面を探す(罰なしの1位が今の向きから MinCutAngle 未満)。
		int curS = -1, wantS = -1, plainS = -1;
		Vector3 ball;
		for (int gx = -36; gx <= 36 && curS < 0; gx += 4) {
			for (int gz = -46; gz <= 46 && curS < 0; gz += 4) {
				in.base.ballPosition = Vector3(static_cast<float>(gx), 0.93f, static_cast<float>(gz));
				for (int s = 0; s < kStationCount && curS < 0; ++s) {
					Vector3 sp = StationBase(p, in, s);
					if (s < kSideStationCount) sp.z += RailTarget(p, in, s);
					if (!Evaluate(p, in, sp).usable()) continue;
					int plain = -1, pen = -1;
					float bp = 1e30f, bq = 1e30f;
					for (int c = 0; c < kStationCount; ++c) {
						if (c == s) continue;
						Vector3 cp = StationBase(p, in, c);
						if (c < kSideStationCount) cp.z += RailTarget(p, in, c);
						const Eval e = Evaluate(p, in, cp);
						if (!e.usable()) continue;
						const float ang = ViewAngleDegrees(sp, cp, in.base.ballPosition);
						const float q = e.score + ((ang < p.minCutAngle) ? kSameAnglePenalty : 0.0f);
						if (e.score < bp) { bp = e.score; plain = c; }
						if (q < bq) { bq = q; pen = c; }
					}
					if (plain >= 0 && pen >= 0 && plain != pen) {
						Vector3 pp = StationBase(p, in, plain);
						if (plain < kSideStationCount) pp.z += RailTarget(p, in, plain);
						if (ViewAngleDegrees(sp, pp, in.base.ballPosition) < p.minCutAngle) { curS = s; wantS = pen; plainS = plain; ball = in.base.ballPosition; }
					}
				}
			}
		}
		if (curS >= 0) {
			in.base.ballPosition = ball;
			cam.ForceStationForTest(in, curS);
			const Vector3 before = cam.StationPosition(in, curS);
			float t = 0.0f, cutAt = -1.0f;
			for (int f = 0; f < 1000 && cutAt < 0.0f; ++f) {
				const Output o = cam.Update(in);
				t += dt;
				if (o.cut) cutAt = t;
			}
			const float ang = ViewAngleDegrees(before, cam.StationPosition(in, cam.Station()), ball);
			const float lo = p.maxHoldSeconds - dt * 0.5f, hi = p.maxHoldSeconds + kEvalInterval + dt * 2.0f;
			std::snprintf(line, sizeof(line), "ball=(%.0f,%.0f) from %d: cut_at=%.3f s (want %.2f..%.2f) to %d (want %d, plain best %d) angle=%.1f reason=%s",
				ball.x, ball.z, curS, cutAt, lo, hi, cam.Station(), wantS, plainS, ang, cam.LastReason());
			check(cutAt >= lo && cutAt <= hi && cam.Station() == wantS && ang >= p.minCutAngle, "max hold: switches after MaxHoldSeconds, avoiding a station within MinCutAngle", line);
		} else {
			check(false, "max hold: switches after MaxHoldSeconds, avoiding a station within MinCutAngle", "no test scene found");
		}
	}

	// 8. 視野角: 近くの車まで入る角度×余白、上限で切る(近い置き場所から横に車がいる)。落ち着いた値は式どおり。
	{
		in.base.ballPosition = Vector3(-33.0f, 6.0f, 0.0f);	// 置き場所 1 から水平 12m
		in.base.cars[2].valid = true;
		in.base.cars[2].position = Vector3(-33.0f, 0.3f, 9.0f);	// ボールから 10.7m(IncludeCarRadius の内側)
		cam.ForceStationForTest(in, 1);	// 車を置いてから入る(入った瞬間の視野角から上限で切られていること)
		float maxFov = 0.0f;
		for (int f = 0; f < 195; ++f) { cam.Update(in); maxFov = std::max(maxFov, cam.Fov()); }
		std::snprintf(line, sizeof(line), "max_fov=%.2f (limit %.1f)", maxFov, p.fovMax);
		check(maxFov <= p.fovMax + 1e-3f && maxFov >= p.fovMax - 0.5f, "fov: a wide view is limited to FovMax", line);
		in.base.cars[2].valid = false;
		in.base.ballPosition = Vector3(-10.0f, 0.93f, 0.0f);
		in.base.cars[1].valid = true;
		in.base.cars[1].position = Vector3(-10.0f, 0.3f, 9.0f);
		cam.ForceStationForTest(in, 1);
		for (int f = 0; f < 260; ++f) cam.Update(in);	// 4 秒
		const float req = std::clamp(RequiredFov(p, in, cam.StationPosition(in, 1), cam.LookAt()), p.fovMin, p.fovMax);
		std::snprintf(line, sizeof(line), "fov=%.2f want=%.2f", cam.Fov(), req);
		check(std::fabs(cam.Fov() - req) < 0.3f && fovOk(cam.Fov()), "fov: settles to the angle that holds the ball and the near car x FovMargin", line);
		in.base.cars[1].valid = false;
	}

	// 9. レール: 横の壁の置き場所はボールの z の方へ最大 RailHalf、RailTime の時定数で滑る。
	{
		in.base.ballPosition = Vector3(0.0f, 0.93f, 0.0f);
		cam.ForceStationForTest(in, 1);
		in.base.ballPosition = Vector3(0.0f, 0.93f, 20.0f);
		float tAt = 0.0f, offAtTime = 0.0f, maxOff = 0.0f;
		for (int f = 0; f < 650; ++f) {	// 10 秒(最長の 12 秒より前)
			cam.Update(in);
			tAt += dt;
			if (std::fabs(tAt - p.railTime) < dt * 0.5f) offAtTime = cam.RailOffset(1);
			maxOff = std::max(maxOff, cam.RailOffset(1));
		}
		const float want = p.railHalf * (1.0f - std::exp(-p.railTime / p.railTime));
		std::snprintf(line, sizeof(line), "offset at RailTime=%.3f (want %.3f) max=%.3f (limit %.1f) final=%.3f station=%d", offAtTime, want, maxOff, p.railHalf, cam.RailOffset(1), cam.Station());
		check(cam.Station() == 1 && std::fabs(offAtTime - want) < 0.1f && maxOff <= p.railHalf + 1e-3f && cam.RailOffset(1) > p.railHalf - 0.2f, "rail: a side station slides toward the ball z, at most RailHalf, with RailTime", line);
	}

	// 10. ゴール: 演出の始まりに得点した車の寄りの絵へカット(車から場の中央の側へ 6m・上 2m、視野角 60)。車が飛んでも追う。演出が終わったら置き場所へ。
	{
		in.base.ballPosition = Vector3(4.0f, 2.0f, 52.0f);
		in.base.cars[2].valid = true;
		in.base.cars[2].position = Vector3(5.0f, 0.3f, 46.0f);
		in.goalScorerSlot = 2;
		in.base.celebration = true;
		Output o = cam.Update(in);
		Output want;
		GoalShotPose(p, in, 2, want);
		const bool startOk = cam.GetPhase() == Phase::GoalShot && o.cut && o.shownSlot == 2 && (o.position - want.position).Length() < 1e-4f && std::fabs(o.fovHorizontal - p.goalShotFov) < 1e-3f;
		int bad = 0;
		for (int f = 0; f < 60; ++f) {
			in.base.cars[2].position += Vector3(-0.1f, 0.25f, -0.2f);	// 爆風で飛ぶ
			o = cam.Update(in);
			GoalShotPose(p, in, 2, want);
			if ((o.position - want.position).Length() > 1e-4f || (o.lookAt - want.lookAt).Length() > 1e-4f || o.cut) ++bad;
			if (o.position.y > in.base.arenaCeiling - kInsideMargin + 1e-4f || std::fabs(o.position.z) > in.base.arenaHalfDepth - kInsideMargin + 1e-4f) ++bad;
		}
		in.base.celebration = false;
		o = cam.Update(in);
		std::snprintf(line, sizeof(line), "start_ok=%d bad=%d after: phase=%s cut=%d", startOk ? 1 : 0, bad, PhaseName(cam.GetPhase()), o.cut ? 1 : 0);
		check(startOk && bad == 0 && cam.GetPhase() == Phase::Station && o.cut, "goal: the scorer's close shot (6 m toward the centre, 2 m up, inside the arena), following the car; then a station", line);
		// 得点者がいない(オウンゴール・接触なし): 最後に触れた車
		in.goalScorerSlot = -1;
		in.base.lastTouchSlot = 2;
		in.base.lastTouchTick = 77;
		in.base.celebration = true;
		o = cam.Update(in);
		std::snprintf(line, sizeof(line), "phase=%s slot=%d", PhaseName(cam.GetPhase()), cam.GoalSlot());
		check(cam.GetPhase() == Phase::GoalShot && cam.GoalSlot() == 2, "goal: no scorer -> the car that touched the ball last", line);
	}

	// 11. 次のキックオフ: ディレクターの寄りの絵へ戻る。
	{
		in.base.celebration = false;
		for (int s = 0; s < 4; ++s) { in.base.cars[s].valid = true; in.base.cars[s].position = kick[s]; }
		in.base.ballPosition = Vector3(0.0f, 0.93f, 0.0f);
		in.base.kickoff = true;
		const Output o = cam.Update(in);
		std::snprintf(line, sizeof(line), "phase=%s cut=%d shown=%d", PhaseName(cam.GetPhase()), o.cut ? 1 : 0, o.shownSlot);
		check(cam.GetPhase() == Phase::Kickoff && o.cut && o.shownSlot >= 0, "kickoff again: back to the director's close shots", line);
	}

	g_params = saved;
	DirectorCamera::GetParams() = savedDir;
	return fails;
}
