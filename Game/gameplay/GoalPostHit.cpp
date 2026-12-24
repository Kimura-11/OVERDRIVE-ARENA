#include "GoalPostHit.h"
#include <algorithm>
#include <cmath>
#include <cstdio>

namespace GoalPostHit {

	namespace {
		constexpr float kPhysicsTicksPerSecond = 120.0f;	// 物理のサブステップ(BulletPhysicsWorld の固定 1/120 秒)
		constexpr float kFloorNormalY = 0.7f;				// これより上向きの法線は床とみなす(BallBounce の面の種類と同じ境目)
		constexpr float kFaultRangeExtra = 1.5f;			// Fault::Range で範囲に足す量[m]
		Fault s_fault = Fault::None;
	}

	void SetFault(Fault f) { s_fault = f; }
	Fault GetFault() { return s_fault; }

	const char* FaultName(Fault f)
	{
		switch (f) {
		case Fault::Range: return "range";
		case Fault::Floor: return "floor";
		case Fault::NoCooldown: return "nocooldown";
		default: return "none";
		}
	}

	bool ParseFault(const std::string& name, Fault& out)
	{
		if (name == "none") { out = Fault::None; return true; }
		if (name == "range") { out = Fault::Range; return true; }
		if (name == "floor") { out = Fault::Floor; return true; }
		if (name == "nocooldown") { out = Fault::NoCooldown; return true; }
		return false;
	}

	void Detector::Reset()
	{
		for (LastHit& l : m_last) l = LastHit{};
		m_stats = Stats{};
	}

	Result Detector::Evaluate(const GoalFrameBandParams& band, const Settings& s, const Vector3& point, const Vector3& normalTowardBody,
		float approach, uint64_t tick, uint32_t sourceKey)
	{
		m_stats.evaluated++;
		Result r;
		r.reason = "none";
		const GoalFrameRimHit rim = MeasureGoalFrameRim(band, point);
		r.goal = rim.goal;
		r.part = rim.part;
		r.distance = rim.distance;
		r.range = std::max(0.0f, band.width) + std::max(0.0f, s.margin);
		if (s_fault == Fault::Range) r.range += kFaultRangeExtra;
		m_stats.nearestDistance = std::min(m_stats.nearestDistance, rim.distance);

		// ① ふちの線から遠い
		if (rim.goal < 0 || !(rim.distance <= r.range)) {
			m_stats.rejectedFar++;
			r.reason = "far";
			return r;
		}
		// ② 床とみなす接触(床のカーブを転がる・弾む所)
		if (s_fault != Fault::Floor && normalTowardBody.y > kFloorNormalY) {
			m_stats.rejectedFloor++;
			r.reason = "floor";
			return r;
		}
		// ③ 遅い
		if (approach < s.minApproach) {
			m_stats.rejectedSlow++;
			r.reason = "slow";
			return r;
		}
		// ④ 同じ相手・同じゴールの間隔
		const uint64_t cooldownTicks = (s_fault == Fault::NoCooldown) ? 0
			: static_cast<uint64_t>(std::max(0.0f, std::round(s.cooldownSeconds * kPhysicsTicksPerSecond)));
		LastHit* slot = nullptr;
		for (LastHit& l : m_last) {
			if (l.used && l.key == sourceKey && l.goal == rim.goal) { slot = &l; break; }
		}
		// 新しい組の置き場所: 空いている所、無ければいちばん古い所。
		LastHit* oldest = nullptr;
		for (LastHit& l : m_last) {
			if (!l.used) { oldest = &l; break; }
			if (!oldest || l.tick < oldest->tick) oldest = &l;
		}
		if (slot && tick >= slot->tick && tick - slot->tick < cooldownTicks) {
			m_stats.suppressed++;
			r.verdict = Verdict::Suppressed;
			r.reason = "cooldown";
			m_stats.last = r;
			return r;
		}
		if (!slot) slot = oldest;
		slot->used = true;
		slot->key = sourceKey;
		slot->goal = rim.goal;
		slot->tick = tick;
		m_stats.hits++;
		r.verdict = Verdict::Hit;
		r.reason = "hit";
		m_stats.last = r;
		return r;
	}

	int SelfTest(std::string& report, int& checks)
	{
		int fail = 0;
		checks = 0;
		report.clear();
		auto check = [&](const char* name, bool ok) {
			++checks;
			if (!ok) ++fail;
			report += " ";
			report += name;
			report += ok ? "=1" : "=0";
		};

		// アリーナの既定の寸法(Arena.h の既定値。角の分割は GoalTunnelSegments=8)。
		GoalFrameBandParams band;
		band.goalTunnelSegments = 8;
		const float hd = band.fieldDepth * 0.5f;
		const float x1 = band.goalHalfWidth;
		const float y1 = band.goalTopY;
		const float r = 2.1f;
		Settings s;
		const Vector3 wallNormalAway(0.0f, 0.0f, -1.0f);	// +Z の壁からフィールドへ
		const Vector3 wallNormalHome(0.0f, 0.0f, 1.0f);

		// 距離と部位(純粋な幾何)
		{
			// 左の縦の辺は、床のカーブの上端(高さ2.56)の点を持つので、その上の区間は壁の面にぴったり乗る(距離0)。
			// 右の縦の辺は、管の中心線と同じ並びで上端の点が無い(i = segs-1 から始まる)ので、上の角から高さ2.24の点まで1本の線になり、
			// 壁の面から最大約0.01m ずれる(帯も同じ線。帯を変えないため、そのままにしている)。
			const GoalFrameRimHit a = MeasureGoalFrameRim(band, Vector3(-x1, 3.5f, hd));
			check("rim_left_post_on_line", a.goal == 1 && a.part == 0 && a.distance < 1e-3f);
			const GoalFrameRimHit a2 = MeasureGoalFrameRim(band, Vector3(x1, 3.5f, hd));
			check("rim_right_post_within_0.02m", a2.goal == 1 && a2.part == 0 && a2.distance < 0.02f);
			const GoalFrameRimHit b = MeasureGoalFrameRim(band, Vector3(0.0f, y1, -hd));
			check("rim_crossbar_on_line", b.goal == 0 && b.part == 2 && b.distance < 1e-3f);
			const float c45 = std::cos(3.14159265f * 0.25f);
			const GoalFrameRimHit c = MeasureGoalFrameRim(band, Vector3(x1 - r + r * c45, (y1 - r) + r * c45, hd));
			check("rim_top_corner_part", c.goal == 1 && c.part == 1 && c.distance < 0.02f);
			const GoalFrameRimHit d = MeasureGoalFrameRim(band, Vector3(x1 + 1.0f, 3.5f, hd));
			check("rim_wall_1m_outside_distance_1m", std::fabs(d.distance - 1.0f) < 1e-3f);
			const GoalFrameRimHit e = MeasureGoalFrameRim(band, Vector3(0.0f, y1, hd + 0.3f));
			check("rim_under_crossbar_0.3m_deep", e.part == 2 && std::fabs(e.distance - 0.3f) < 1e-3f);
		}

		// 判定(範囲・床・速さ・間隔)
		{
			Detector det;
			det.Reset();
			check("hit_on_side_post", det.Evaluate(band, s, Vector3(x1, 3.5f, hd), wallNormalAway, 10.0f, 1000, 7).verdict == Verdict::Hit);
			check("hit_band_surface_0.3m_outside", det.Evaluate(band, s, Vector3(x1 + 0.3f, 3.5f, -hd), wallNormalHome, 10.0f, 1000, 7).verdict == Verdict::Hit);
			check("no_hit_wall_1m_outside", det.Evaluate(band, s, Vector3(x1 + 1.0f, 3.5f, hd), wallNormalAway, 10.0f, 5000, 7).verdict == Verdict::None);
			check("hit_under_crossbar_0.3m_deep", det.Evaluate(band, s, Vector3(0.0f, y1, hd + 0.3f), Vector3(0.0f, -1.0f, 0.0f), 10.0f, 9000, 7).verdict == Verdict::Hit);
			check("no_hit_deep_ceiling_1.5m", det.Evaluate(band, s, Vector3(0.0f, y1, hd + 1.5f), Vector3(0.0f, -1.0f, 0.0f), 10.0f, 13000, 7).verdict == Verdict::None);
			// 床とみなす接触(ポストの根元のすぐ前の床)
			check("no_hit_floor_normal_near_post_bottom", det.Evaluate(band, s, Vector3(x1 + 0.05f, 0.0f, hd - band.floorRampRadius + 0.1f), Vector3(0.0f, 1.0f, 0.0f), 10.0f, 17000, 7).verdict == Verdict::None);
			check("no_hit_slow", det.Evaluate(band, s, Vector3(x1, 3.5f, hd), wallNormalAway, 2.0f, 21000, 7).verdict == Verdict::None);
		}
		{
			Detector det;
			det.Reset();
			const Verdict v1 = det.Evaluate(band, s, Vector3(x1, 3.5f, hd), wallNormalAway, 10.0f, 100, 7).verdict;
			const Verdict v2 = det.Evaluate(band, s, Vector3(x1, 3.0f, hd), wallNormalAway, 10.0f, 112, 7).verdict;	// 0.1 秒後
			const Verdict v3 = det.Evaluate(band, s, Vector3(x1, 3.0f, hd), wallNormalAway, 10.0f, 148, 7).verdict;	// 前の Hit から 0.4 秒後
			check("cooldown_first_hit", v1 == Verdict::Hit);
			check("cooldown_suppresses_0.1s", v2 == Verdict::Suppressed);
			check("cooldown_ends_0.4s", v3 == Verdict::Hit);
			check("cooldown_other_goal_independent", det.Evaluate(band, s, Vector3(-x1, 3.0f, -hd), wallNormalHome, 10.0f, 150, 7).verdict == Verdict::Hit);
			check("cooldown_other_body_independent", det.Evaluate(band, s, Vector3(x1, 3.0f, hd), wallNormalAway, 10.0f, 150, 99).verdict == Verdict::Hit);
		}
		char head[96];
		std::snprintf(head, sizeof(head), "checks=%d fail=%d fault=%s", checks, fail, FaultName(s_fault));
		report = std::string(head) + report;
		return fail;
	}

} // namespace GoalPostHit
