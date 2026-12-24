#include "DirectorCamera.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../system/TuningStore.h"

// タイトルの背景のボット戦のディレクターのカメラ(2026-12-14)。設計は DirectorCamera.h の先頭のコメント。

namespace {
	DirectorCamera::Params g_params;
	constexpr float kPi = 3.14159265358979f;
	float Deg(float d) { return d * kPi / 180.0f; }
	float Smooth(float u) { u = std::clamp(u, 0.0f, 1.0f); return u * u * (3.0f - 2.0f * u); }
	float Lerp(float a, float b, float t) { return a + (b - a) * t; }
}

DirectorCamera::Params& DirectorCamera::GetParams() { return g_params; }

void DirectorCamera::DrawTuningUI()
{
	if (Tune::TreeNode("Director")) {
		Tune::SliderFloat("ShotSeconds", &g_params.shotSeconds, 0.5f, 3.0f);
		Tune::SliderFloat("ShotJitter", &g_params.shotJitter, 0.0f, 1.0f);
		Tune::SliderFloat("ShotDistance", &g_params.shotDistance, 1.0f, 8.0f);
		Tune::SliderFloat("ShotSide", &g_params.shotSide, 0.0f, 4.0f);
		Tune::SliderFloat("ShotHeight", &g_params.shotHeight, 0.2f, 4.0f);
		Tune::SliderFloat("ShotFov", &g_params.shotFov, 30.0f, 120.0f);
		Tune::SliderFloat("OverviewSeconds", &g_params.overviewSeconds, 1.0f, 12.0f);
		Tune::SliderFloat("OverviewStartElevation", &g_params.overviewStartElevation, 10.0f, 89.0f);
		Tune::SliderFloat("OverviewEndElevation", &g_params.overviewEndElevation, 5.0f, 89.0f);
		Tune::SliderFloat("OverviewStartDistance", &g_params.overviewStartDistance, 5.0f, 40.0f);
		Tune::SliderFloat("OverviewEndDistance", &g_params.overviewEndDistance, 5.0f, 40.0f);
		Tune::SliderFloat("OverviewFov", &g_params.overviewFov, 40.0f, 120.0f);
		Tune::SliderFloat("MinHoldSeconds", &g_params.minHoldSeconds, 0.0f, 20.0f);
		Tune::SliderFloat("MaxHoldSeconds", &g_params.maxHoldSeconds, 2.0f, 60.0f);
		Tune::SliderFloat("TouchSwitchDelay", &g_params.touchSwitchDelay, 0.0f, 5.0f);
		Tune::SliderFloat("LeaveMargin", &g_params.leaveMargin, 0.0f, 5.0f);
		Tune::TreePop();
	}
}

const char* DirectorCamera::PhaseName(Phase phase)
{
	switch (phase) {
	case Phase::Shots: return "shots";
	case Phase::Overview: return "overview";
	case Phase::Follow: return "follow";
	default: return "none";
	}
}

void DirectorCamera::Reset(uint32_t seed)
{
	const Fault keep = m_fault;
	*this = DirectorCamera{};
	m_fault = keep;
	m_rng.seed(seed);
}

void DirectorCamera::ClampInside(const Input& in, Vector3& p)
{
	p.x = std::clamp(p.x, -in.arenaHalfWidth + kInsideMargin, in.arenaHalfWidth - kInsideMargin);
	p.z = std::clamp(p.z, -in.arenaHalfDepth + kInsideMargin, in.arenaHalfDepth - kInsideMargin);
	p.y = std::clamp(p.y, kInsideMargin, in.arenaCeiling - kInsideMargin);
}

void DirectorCamera::ShotPose(const Params& p, const Input& in, const CarIn& car, float side, Output& out)
{
	Vector3 f(car.forward.x, 0.0f, car.forward.z);
	if (f.LengthSquared() < 1e-6f) f = Vector3(0.0f, 0.0f, 1.0f);
	f.Normalize();
	const Vector3 right(f.z, 0.0f, -f.x);	// 左手系(x 右・y 上・z 前)で前方向の右
	const Vector3 up(0.0f, 1.0f, 0.0f);
	out.poseActive = true;
	out.position = car.position - f * p.shotDistance + right * (side * p.shotSide) + up * p.shotHeight;
	ClampInside(in, out.position);
	out.lookAt = car.position + f * kShotLookAhead + up * kShotLookUp;
	out.up = up;
	out.fovHorizontal = p.shotFov;
}

void DirectorCamera::OverviewPose(const Params& p, const Input& in, const Vector3& focus, float u, Output& out)
{
	const float s = Smooth(u);
	const float e = Deg(Lerp(p.overviewStartElevation, p.overviewEndElevation, s));
	const float r = Lerp(p.overviewStartDistance, p.overviewEndDistance, s);
	const Vector3 h(0.0f, 0.0f, -1.0f);	// 青のゴール側から +z を見る方位
	out.poseActive = true;
	out.position = focus + h * (r * std::cos(e)) + Vector3(0.0f, r * std::sin(e), 0.0f);
	ClampInside(in, out.position);
	out.lookAt = focus;
	Vector3 f = out.lookAt - out.position;
	if (f.LengthSquared() < 1e-6f) f = Vector3(0.0f, -1.0f, 0.0f);
	f.Normalize();
	Vector3 up = f.Cross(Vector3(1.0f, 0.0f, 0.0f));	// 横の軸を世界の x に固定(真上から見ても上方向が決まる)
	if (up.LengthSquared() < 1e-6f) up = Vector3(0.0f, 0.0f, 1.0f);
	up.Normalize();
	out.up = up;
	out.fovHorizontal = Lerp(p.overviewFov, kOverviewEndFov, s);
}

int DirectorCamera::BestCar(const Input& in, int exclude, float& eta) const
{
	int best = -1;
	eta = -1.0f;
	for (int s = 0; s < in.carCount && s < kMaxCars; ++s) {
		const CarIn& c = in.cars[s];
		if (!c.valid || s == exclude || c.eta < 0.0f) continue;
		if (best < 0 || c.eta < eta) { best = s; eta = c.eta; }
	}
	return best;
}

Vector3 DirectorCamera::FocusTarget(const Input& in) const
{
	// ボールと、ボールに近い2台の平均の、さらに平均(ボール寄りの中心)。
	int a = -1, b = -1;
	float da = 1e30f, db = 1e30f;
	for (int s = 0; s < in.carCount && s < kMaxCars; ++s) {
		if (!in.cars[s].valid) continue;
		const float d = (in.cars[s].position - in.ballPosition).LengthSquared();
		if (d < da) { db = da; b = a; da = d; a = s; } else if (d < db) { db = d; b = s; }
	}
	Vector3 cars = in.ballPosition;
	if (a >= 0 && b >= 0) cars = (in.cars[a].position + in.cars[b].position) * 0.5f;
	else if (a >= 0) cars = in.cars[a].position;
	Vector3 f = (in.ballPosition + cars) * 0.5f;
	f.y = std::max(0.0f, f.y);
	return f;
}

void DirectorCamera::BeginShots(const Input& in)
{
	m_phase = Phase::Shots;
	m_orderCount = 0;
	for (int s = 0; s < in.carCount && s < kMaxCars; ++s) {
		if (in.cars[s].valid) m_order[m_orderCount++] = s;
	}
	for (int i = m_orderCount - 1; i > 0; --i) {	// Fisher-Yates(標準ライブラリの shuffle は実装ごとに違うので使わない)
		const int j = static_cast<int>(m_rng() % static_cast<uint32_t>(i + 1));
		std::swap(m_order[i], m_order[j]);
	}
	if (m_orderCount >= 2 && m_order[0] == m_shotCar) {
		std::swap(m_order[0], m_order[1]);	// 前のキックオフの最後の車から始めない
	}
	m_shotIndex = -1;
	NextShot(in);
}

void DirectorCamera::NextShot(const Input& in)
{
	(void)in;
	if (m_orderCount <= 0) return;
	const int prev = m_shotCar;
	++m_shotIndex;
	int car = m_order[m_shotIndex % m_orderCount];
	if (m_orderCount >= 2 && car == prev) {
		++m_shotIndex;
		car = m_order[m_shotIndex % m_orderCount];
	}
	if (m_fault == Fault::ShotRepeat && prev >= 0) car = prev;
	m_shotCar = car;
	m_shotSide = (m_rng() & 1u) ? 1.0f : -1.0f;
	const float r = static_cast<float>(m_rng() % 10001u) / 10000.0f * 2.0f - 1.0f;
	m_shotLength = std::max(0.2f, g_params.shotSeconds + g_params.shotJitter * r);
	m_shotTime = 0.0f;
	++m_shotsStarted;
}

void DirectorCamera::BeginOverview(const Input& in)
{
	m_phase = Phase::Overview;
	m_overviewTime = 0.0f;
	m_overviewFresh = true;
	m_overviewDelayed = false;
	m_focus = FocusTarget(in);
	++m_overviews;
}

void DirectorCamera::BeginFollow(const Input& in, const char* reason)
{
	float eta = -1.0f;
	int best = BestCar(in, -1, eta);
	if (best < 0) best = (m_follow >= 0) ? m_follow : 0;
	m_phase = Phase::Follow;
	m_follow = best;
	m_holdTime = 0.0f;
	m_touchTimer = -1.0f;
	m_leaveTimer = 0.0f;
	++m_switches;
	m_lastReason = reason;
	m_forceCut = true;	// 高い絵の後・最初は、前と同じボットでもカットにする
}

DirectorCamera::Output DirectorCamera::Update(const Input& in)
{
	const float dt = std::max(0.0f, in.dt);
	m_clock += dt;
	const Params& p = g_params;
	Output out;
	const int followBefore = m_follow;

	// 接触: 最新の接触が替わった(新しい車か、同じ車の接触の続き)。追っているボットなら触ってからの時計を0から。
	const bool newTouch = in.lastTouchSlot >= 0 && (in.lastTouchSlot != m_lastTouchSlot || in.lastTouchTick != m_lastTouchTick);
	if (newTouch) {
		m_lastTouchSlot = in.lastTouchSlot;
		m_lastTouchTick = in.lastTouchTick;
		if (in.lastTouchSlot == m_follow) m_touchTimer = 0.0f;
	} else if (m_touchTimer >= 0.0f && !in.celebration && !in.kickoff) {
		m_touchTimer += dt;
	}
	m_best = BestCar(in, -1, m_bestEta);

	const bool kickoffStarted = in.kickoff && (!m_prevKickoff || m_phase == Phase::None);
	if (kickoffStarted) {
		BeginShots(in);
	}
	bool overviewJustEnded = false;
	if (m_phase == Phase::Shots) {
		if (!in.kickoff) {
			// GO: このフレームに高い絵を始める(検査用の fault=overview_late だけ1フレーム遅らせる)
			if (m_fault == Fault::OverviewLate && !m_overviewDelayed) {
				m_overviewDelayed = true;
			} else {
				BeginOverview(in);
			}
		} else if (!kickoffStarted) {
			m_shotTime += dt;
			if (m_shotTime >= m_shotLength) NextShot(in);
		}
	}
	if (m_phase == Phase::Overview && in.celebration) {
		// 高い絵の途中でゴールが入った(キックオフから OverviewSeconds 以内): 得点した(最後に触った)ボットのボールカメラへカットし、演出の間はそのまま。
		BeginFollow(in, "goal");
		if (in.lastTouchSlot >= 0 && in.lastTouchSlot < in.carCount && in.cars[in.lastTouchSlot].valid) m_follow = in.lastTouchSlot;
		overviewJustEnded = true;
	}
	if (m_phase == Phase::Overview) {
		if (m_overviewFresh) {
			m_overviewFresh = false;	// 始まりのフレームは u=0(進めない)
		} else {
			m_overviewTime += dt;
			m_focus += (FocusTarget(in) - m_focus) * (1.0f - std::exp(-kFocusFollowRate * dt));
		}
		const float u = (p.overviewSeconds > 0.0f) ? m_overviewTime / p.overviewSeconds : 1.0f;
		OverviewPose(p, in, m_focus, u, out);
		if (u >= 1.0f) {
			BeginFollow(in, "overview_end");
			overviewJustEnded = true;	// このフレームは高い絵のまま(下の追うカメラはカットして、次のフレームに新しいボットの絵になる)
		}
	}
	if (m_phase == Phase::None && !in.kickoff) {
		BeginFollow(in, "start");
	}
	if (m_phase == Phase::Shots && m_shotCar >= 0 && m_shotCar < in.carCount) {
		ShotPose(p, in, in.cars[m_shotCar], m_shotSide, out);
	}

	if (m_phase == Phase::Follow && !overviewJustEnded && !in.kickoff && !in.celebration && followBefore == m_follow) {
		m_holdTime += dt;
		const float curEta = (m_follow >= 0 && m_follow < in.carCount && in.cars[m_follow].valid) ? in.cars[m_follow].eta : -1.0f;
		if (curEta < 0.0f || (m_bestEta >= 0.0f && curEta - m_bestEta >= p.leaveMargin)) m_leaveTimer += dt;
		else m_leaveTimer = 0.0f;
		const float minHold = (m_fault == Fault::MinHold) ? 0.0f : p.minHoldSeconds;
		const float maxHold = (m_fault == Fault::MaxHold) ? 1e9f : p.maxHoldSeconds;
		const bool canSwitch = m_holdTime >= minHold;
		int target = -1;
		const char* reason = nullptr;
		if (canSwitch && m_touchTimer >= p.touchSwitchDelay) {
			float otherEta = -1.0f;
			const int other = BestCar(in, m_follow, otherEta);
			// ドリブル中など、今のボットがまだ SwitchMargin 以上はっきり先なら替えない(触ってからの時計は捨てる)。
			const bool stillClearlyBest = (m_fault != Fault::NoMargin) && curEta >= 0.0f && otherEta >= 0.0f && otherEta - curEta > kSwitchMargin;
			if (other >= 0 && !stillClearlyBest) { target = other; reason = "touch"; }
			m_touchTimer = -1.0f;
		}
		if (target < 0 && canSwitch && m_leaveTimer >= kLeaveHoldSeconds && m_best >= 0 && m_best != m_follow) {
			target = m_best;
			reason = "leave";
		}
		if (target < 0 && m_holdTime >= maxHold) {
			float otherEta = -1.0f;
			target = BestCar(in, m_follow, otherEta);
			reason = "max_hold";
			if (target < 0) m_holdTime = 0.0f;	// ほかに映せる車がいない(1台だけ): 数え直す
		}
		if (target >= 0 && target != m_follow) {
			m_follow = target;
			m_holdTime = 0.0f;
			m_touchTimer = -1.0f;
			m_leaveTimer = 0.0f;
			++m_switches;
			m_lastReason = reason;
		}
	}

	out.followSlot = m_follow;
	out.cut = (m_follow != followBefore) || m_forceCut;
	m_forceCut = false;
	m_prevKickoff = in.kickoff;
	m_last = out;
	return out;
}

//------------------------------------------------------------------------------
// 自己検査(作った値を渡して規則を確かめる)
//------------------------------------------------------------------------------
int DirectorCamera::SelfTest(std::string& report, Fault fault)
{
	int fails = 0;
	char line[256];
	auto check = [&](bool ok, const char* name, const char* detail) {
		char out[512];
		std::snprintf(out, sizeof(out), "%s %s %s\n", ok ? "[PASS]" : "[FAIL]", name, detail ? detail : "");
		report += out;
		if (!ok) ++fails;
	};
	const Params saved = g_params;
	g_params = Params{};	// 既定値で確かめる
	const Params& p = g_params;
	const float dt = 1.0f / 65.0f;
	DirectorCamera cam;
	cam.SetFault(fault);
	cam.Reset(12345u);
	Input in;
	in.dt = dt;
	in.carCount = 4;
	const Vector3 pos[4] = { Vector3(-20.48f, 0.3f, -25.6f), Vector3(-2.56f, 0.3f, -38.4f), Vector3(20.48f, 0.3f, 25.6f), Vector3(2.56f, 0.3f, 38.4f) };
	for (int s = 0; s < 4; ++s) {
		in.cars[s].valid = true;
		in.cars[s].position = pos[s];
		in.cars[s].forward = Vector3(-pos[s].x, 0.0f, -pos[s].z);
		in.cars[s].forward.Normalize();
		in.cars[s].eta = 2.0f + 0.5f * s;
	}
	in.ballPosition = Vector3(0.0f, 0.93f, 0.0f);

	// 1. カウントダウン(3秒): 寄りの絵。カットの間隔は ShotSeconds±ShotJitter、同じ車が続かない、位置は式どおり。
	in.kickoff = true;
	int lastShot = -1, shotChanges = 0, repeats = 0, badInterval = 0, badPose = 0, notShots = 0;
	float since = 0.0f;
	for (int f = 0; f < 195; ++f) {
		const Output o = cam.Update(in);
		if (cam.GetPhase() != Phase::Shots) ++notShots;
		if (cam.ShotCar() != lastShot) {
			if (lastShot >= 0) {
				++shotChanges;
				if (since < p.shotSeconds - p.shotJitter - dt * 1.5f || since > p.shotSeconds + p.shotJitter + dt * 1.5f) ++badInterval;
				if (cam.ShotCar() == lastShot) ++repeats;
			}
			since = 0.0f;
		} else if (f > 0) {
			since += dt;
		}
		lastShot = cam.ShotCar();
		Output want;
		ShotPose(p, in, in.cars[cam.ShotCar()], cam.m_shotSide, want);
		if (!o.poseActive || (o.position - want.position).Length() > 1e-4f || (o.lookAt - want.lookAt).Length() > 1e-4f) ++badPose;
	}
	std::snprintf(line, sizeof(line), "changes=%d bad_interval=%d bad_pose=%d not_shots=%d shots=%d", shotChanges, badInterval, badPose, notShots, cam.Shots());
	check(shotChanges >= 1 && badInterval == 0 && badPose == 0 && notShots == 0, "shots: countdown close shots, cut every ShotSeconds +- ShotJitter, pose = formula", line);
	// 同じ車が続かない(上の lastShot の比較は「替わったとき」だけなので、Shots の数とカットの数で見る)
	std::snprintf(line, sizeof(line), "shots=%d changes=%d", cam.Shots(), shotChanges);
	check(cam.Shots() == shotChanges + 1, "shots: a new shot always shows another car", line);

	// 2. GO: そのフレームに高い絵。OverviewSeconds で選手のカメラへ。位置は式どおり、天井と壁の内側。
	in.kickoff = false;
	Output o = cam.Update(in);
	check(cam.GetPhase() == Phase::Overview && o.poseActive && cam.OverviewTime() == 0.0f, "overview: starts on the GO frame", PhaseName(cam.GetPhase()));
	int ovFrames = 1, badInside = 0;
	Output ovWant;
	OverviewPose(p, in, cam.m_focus, 0.0f, ovWant);
	const bool firstPoseOk = (o.position - ovWant.position).Length() < 1e-4f && std::fabs(o.fovHorizontal - p.overviewFov) < 1e-3f;
	while (cam.GetPhase() == Phase::Overview && ovFrames < 2000) {
		o = cam.Update(in);
		++ovFrames;
		if (o.position.y > in.arenaCeiling - kInsideMargin + 1e-4f || std::fabs(o.position.x) > in.arenaHalfWidth - kInsideMargin + 1e-4f || std::fabs(o.position.z) > in.arenaHalfDepth - kInsideMargin + 1e-4f) ++badInside;
	}
	const int wantFrames = static_cast<int>(std::ceil(p.overviewSeconds / dt)) + 1;
	std::snprintf(line, sizeof(line), "frames=%d want=%d+-1 inside_bad=%d first_pose=%d", ovFrames, wantFrames, badInside, firstPoseOk ? 1 : 0);
	check(std::abs(ovFrames - wantFrames) <= 1 && badInside == 0 && firstPoseOk, "overview: lasts OverviewSeconds, pose = formula, inside the arena", line);
	check(cam.GetPhase() == Phase::Follow && cam.FollowSlot() == 0 && o.poseActive && o.cut, "overview -> follow: the bot with the shortest arrival time (cut; the high picture stays for that frame)", "");
	o = cam.Update(in);
	check(!o.poseActive && !o.cut, "follow: the ball camera of the bot (no pose override) on the next frame", "");

	// 3. 最低の表示時間: 1秒後に別の車がはっきり近くなる(離れた) → 5秒までは替えない。
	in.cars[0].eta = 4.0f; in.cars[1].eta = 1.0f;
	float t = cam.HoldTime();
	int switchedAt = -1;
	for (int f = 0; f < 650 && switchedAt < 0; ++f) {
		cam.Update(in);
		if (cam.FollowSlot() != 0) switchedAt = f;
	}
	const float holdAtSwitch = t + (switchedAt + 1) * dt;
	std::snprintf(line, sizeof(line), "switched after %.3f s (min hold %.1f) to %d reason=%s", holdAtSwitch, p.minHoldSeconds, cam.FollowSlot(), cam.LastReason());
	check(switchedAt >= 0 && holdAtSwitch >= p.minHoldSeconds - 1e-3f && holdAtSwitch <= p.minHoldSeconds + dt * 2.0f && cam.FollowSlot() == 1, "follow: min hold (a much closer bot waits until MinHoldSeconds; 'leave')", line);

	// 4. 触った1秒後に、ほかで最も近いボットへ(今のボットがはっきり先でなければ)。
	for (int f = 0; f < 400; ++f) cam.Update(in);	// 5秒を過ぎるまで待つ
	in.cars[1].eta = 1.0f; in.cars[2].eta = 1.2f; in.cars[0].eta = 4.0f; in.cars[3].eta = 4.5f;
	in.lastTouchSlot = 1; in.lastTouchTick = 1000;
	cam.Update(in);
	int touchAt = -1;
	for (int f = 0; f < 200 && touchAt < 0; ++f) {
		cam.Update(in);
		if (cam.FollowSlot() != 1) touchAt = f + 1;
	}
	std::snprintf(line, sizeof(line), "switched %.3f s after the touch to %d reason=%s", touchAt * dt, cam.FollowSlot(), cam.LastReason());
	check(touchAt >= 0 && touchAt * dt >= p.touchSwitchDelay - 1e-3f && touchAt * dt <= p.touchSwitchDelay + dt * 2.0f && cam.FollowSlot() == 2, "follow: TouchSwitchDelay after the followed bot's touch -> the closest other bot", line);

	// 5. ドリブル: 今のボットが SwitchMargin 以上はっきり先なら、触っても替えない。
	for (int f = 0; f < 400; ++f) cam.Update(in);
	in.cars[2].eta = 0.4f; in.cars[1].eta = 2.0f; in.cars[0].eta = 4.0f; in.cars[3].eta = 4.5f;
	in.lastTouchSlot = 2; in.lastTouchTick = 2000;
	int dribbleSwitches = cam.Switches();
	for (int f = 0; f < 130; ++f) cam.Update(in);
	std::snprintf(line, sizeof(line), "follow=%d switches +%d", cam.FollowSlot(), cam.Switches() - dribbleSwitches);
	check(cam.FollowSlot() == 2 && cam.Switches() == dribbleSwitches, "follow: no switch after a touch while the followed bot is still clearly the closest (dribble)", line);

	// 6. 演出中は替えない(離れた条件がそろっていても)。
	in.celebration = true;
	in.cars[2].eta = 5.0f; in.cars[0].eta = 0.5f;
	const int celSwitches = cam.Switches();
	for (int f = 0; f < 163; ++f) cam.Update(in);
	check(cam.Switches() == celSwitches, "follow: no switch during the goal celebration", "");
	in.celebration = false;

	// 7. 最長の表示時間: 到達時間が同じで触れない → MaxHoldSeconds で替える。
	in.cars[0].eta = 2.0f; in.cars[1].eta = 2.0f; in.cars[2].eta = 2.0f; in.cars[3].eta = 2.0f;
	in.lastTouchSlot = -1;
	for (int f = 0; f < 200; ++f) cam.Update(in);	// 「離れた」で替わった後に数え直し
	const int f0 = cam.FollowSlot();
	const float h0 = cam.HoldTime();
	int maxAt = -1;
	for (int f = 0; f < 2000 && maxAt < 0; ++f) {
		cam.Update(in);
		if (cam.FollowSlot() != f0) maxAt = f + 1;
	}
	const float maxHeld = h0 + maxAt * dt;
	std::snprintf(line, sizeof(line), "switched after %.3f s (max %.1f) reason=%s", maxHeld, p.maxHoldSeconds, cam.LastReason());
	check(maxAt >= 0 && maxHeld >= p.maxHoldSeconds - dt * 2.0f && maxHeld <= p.maxHoldSeconds + dt * 2.0f, "follow: MaxHoldSeconds switches to another bot", line);

	// 8. 次のキックオフ: 寄りの絵へ戻る。
	in.kickoff = true;
	o = cam.Update(in);
	check(cam.GetPhase() == Phase::Shots && o.poseActive, "kickoff again: back to the close shots", PhaseName(cam.GetPhase()));

	g_params = saved;
	return fails;
}
