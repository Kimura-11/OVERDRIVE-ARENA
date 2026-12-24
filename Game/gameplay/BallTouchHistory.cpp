#include "BallTouchHistory.h"
#include <algorithm>

void BallTouchHistory::Clear()
{
	m_count = 0;
	m_hasTeam[0] = m_hasTeam[1] = false;
}

void BallTouchHistory::SetTeamOfSlot(int slot, int team)
{
	if (slot >= 0 && slot < kMaxSlots) {
		m_teamOfSlot[slot] = (team == 1) ? 1 : 0;
	}
}

void BallTouchHistory::Record(int slot, uint64_t tick, const Vector3& position, const Vector3& ballDeltaV, float strength)
{
	if (!m_enabled || slot < 0 || slot >= kMaxSlots) {
		return;
	}
	++m_total;
	const int team = m_teamOfSlot[slot];

	// 同じ車の接触が kMergeTicks 以内に続くなら、最新の件にまとめる。間に他の車の接触があれば最新の件の車が違うので、別の件になる。
	// 前回値が tick より大きい(物理ワールド再生成など)ときもまとめない。
	if (m_count > 0) {
		BallTouch& newest = m_ring[0];
		if (newest.slot == slot && tick >= newest.lastTick && tick - newest.lastTick <= static_cast<uint64_t>(kMergeTicks)) {
			newest.lastTick = tick;
			newest.ballDeltaV += ballDeltaV;
			newest.strength = std::max(newest.strength, strength);
			++newest.contactTicks;
			m_lastOfTeam[team] = newest;
			m_hasTeam[team] = true;
			return;
		}
	}

	// 新しい件を先頭に入れる(古い件を1つずつ後ろへずらし、容量を超えた分は捨てる)。
	const int keep = std::min(m_count, kCapacity - 1);
	for (int i = keep; i > 0; --i) {
		m_ring[i] = m_ring[i - 1];
	}
	BallTouch t;
	t.slot = slot;
	t.team = team;
	t.firstTick = tick;
	t.lastTick = tick;
	t.matchRemainingSeconds = m_matchRemaining;
	t.position = position;
	t.ballDeltaV = ballDeltaV;
	t.strength = strength;
	t.contactTicks = 1;
	m_ring[0] = t;
	m_count = keep + 1;
	m_lastOfTeam[team] = t;
	m_hasTeam[team] = true;
}

void BallTouchHistory::AddExtraDeltaV(const Vector3& deltaV)
{
	if (m_count == 0) {
		return;
	}
	m_ring[0].ballDeltaV += deltaV;
	const int team = m_ring[0].team;
	if (team >= 0 && team < 2) {
		m_lastOfTeam[team] = m_ring[0];
	}
}

const BallTouch* BallTouchHistory::Recent(int index) const
{
	return (index >= 0 && index < m_count) ? &m_ring[index] : nullptr;
}

bool BallTouchHistory::LastTouch(BallTouch& out) const
{
	if (m_count == 0) {
		return false;
	}
	out = m_ring[0];
	return true;
}

bool BallTouchHistory::LastTouchOfTeam(int team, BallTouch& out) const
{
	if (team < 0 || team > 1 || !m_hasTeam[team]) {
		return false;
	}
	out = m_lastOfTeam[team];
	return true;
}

GoalRecord BallTouchHistory::ResolveGoal(int scoringTeam) const
{
	GoalRecord g;
	g.scoringTeam = scoringTeam;
	g.matchRemainingSeconds = m_matchRemaining;
	BallTouch last;
	if (LastTouch(last)) {
		g.lastToucherSlot = last.slot;
		g.lastToucherTeam = last.team;
	}
	BallTouch scorer;
	if (LastTouchOfTeam(scoringTeam, scorer)) {
		g.scorerSlot = scorer.slot;
	} else if (g.lastToucherSlot >= 0) {
		g.ownGoal = true;	// 得点したチームの誰も触れておらず、触れたのは相手チームだけ
	} else {
		g.noTouch = true;
	}
	g.touchCount = std::min(m_count, GoalRecord::kMaxTouches);
	for (int i = 0; i < g.touchCount; ++i) {
		g.touches[i] = m_ring[i];
	}
	return g;
}

// 自己診断(RPC TOUCH_SELFTEST)。ゲームの状態に依存しない。
int BallTouchHistory::SelfTest(std::string& report)
{
	int pass = 0, fail = 0;
	std::string failed;
	auto check = [&](const char* name, bool ok) {
		if (ok) { ++pass; } else { ++fail; failed += std::string(" ") + name; }
	};
	const Vector3 p(1.0f, 2.0f, 3.0f);
	const Vector3 dv(0.0f, 0.0f, 2.0f);

	// 1. 同じ車の連続接触(12 tick以内)は1件にまとめる。速度変化は合計、強さは最大、接触tick数は数える。
	{
		BallTouchHistory h;
		h.SetTeamOfSlot(0, 0);
		h.Record(0, 100, p, dv, 3.0f);
		h.Record(0, 105, p, dv, 7.0f);
		h.Record(0, 112, p, dv, 5.0f);
		check("merge_same_slot_one_entry", h.Count() == 1);
		const BallTouch* t = h.Recent(0);
		check("merge_ticks_counted", t && t->contactTicks == 3 && t->firstTick == 100 && t->lastTick == 112);
		check("merge_dv_sum_strength_max", t && t->ballDeltaV.z > 5.99f && t->ballDeltaV.z < 6.01f && t->strength > 6.99f && t->strength < 7.01f);
		check("merge_total_counts_every_contact", h.TotalTouches() == 3);
	}
	// 2. まとめる幅は最後の接触から12 tick(ちょうど12はまとめる、13は別の件)。
	{
		BallTouchHistory h;
		h.Record(0, 100, p, dv, 1.0f);
		h.Record(0, 112, p, dv, 1.0f);
		check("gap_12_merges", h.Count() == 1);
		h.Record(0, 125, p, dv, 1.0f);
		check("gap_13_new_entry", h.Count() == 2 && h.Recent(0)->firstTick == 125 && h.Recent(1)->lastTick == 112);
	}
	// 3. 間に他の車の接触があれば、同じ車でも別の件(最後に触った車は変わらない=最新の件の車)。
	{
		BallTouchHistory h;
		h.SetTeamOfSlot(0, 0); h.SetTeamOfSlot(1, 0); h.SetTeamOfSlot(2, 1);
		h.Record(0, 100, p, dv, 1.0f);
		h.Record(2, 103, p, dv, 1.0f);
		h.Record(0, 106, p, dv, 1.0f);
		check("interleaved_three_entries", h.Count() == 3);
		BallTouch last;
		check("interleaved_last_touch_is_latest_car", h.LastTouch(last) && last.slot == 0 && last.firstTick == 106);
		check("interleaved_order_newest_first", h.Recent(0)->slot == 0 && h.Recent(1)->slot == 2 && h.Recent(2)->slot == 0);
		h.Record(2, 108, p, dv, 1.0f);
		check("other_car_after_merge_is_new_entry", h.Count() == 4 && h.Recent(0)->slot == 2);
		h.Record(2, 110, p, dv, 1.0f);
		check("same_car_merges_after_other_car", h.Count() == 4 && h.Recent(0)->contactTicks == 2);
		BallTouch teamLast;
		check("last_touch_of_team_blue_is_slot0", h.LastTouchOfTeam(0, teamLast) && teamLast.slot == 0);
		check("last_touch_of_team_orange_is_slot2", h.LastTouchOfTeam(1, teamLast) && teamLast.slot == 2 && teamLast.lastTick == 110);
	}
	// 4. 追加インパルスの速度変化は最新の件へ足す。
	{
		BallTouchHistory h;
		h.Record(0, 100, p, dv, 1.0f);
		h.AddExtraDeltaV(Vector3(0.0f, 0.0f, 5.0f));
		check("extra_dv_added_to_newest", h.Recent(0)->ballDeltaV.z > 6.99f && h.Recent(0)->ballDeltaV.z < 7.01f);
	}
	// 5. リングバッファは新しい16件。チームごとの最後の接触者は押し出されても残る。
	{
		BallTouchHistory h;
		h.SetTeamOfSlot(0, 0); h.SetTeamOfSlot(3, 1);
		h.Record(0, 1000, p, dv, 1.0f);
		for (int i = 0; i < 20; ++i) {
			h.Record(3, 2000 + i * 100, p, dv, 1.0f);
		}
		check("ring_keeps_16", h.Count() == kCapacity);
		check("ring_newest_first", h.Recent(0)->firstTick == 2000 + 19 * 100 && h.Recent(kCapacity - 1)->firstTick == 2000 + 4 * 100);
		BallTouch blue;
		check("team_last_survives_overflow", h.LastTouchOfTeam(0, blue) && blue.slot == 0 && blue.firstTick == 1000);
		check("recent_out_of_range_is_null", h.Recent(kCapacity) == nullptr && h.Recent(-1) == nullptr);
		h.Clear();
		check("clear_empties_history_and_teams", h.Count() == 0 && !h.LastTouchOfTeam(0, blue) && !h.LastTouchOfTeam(1, blue));
	}
	// 6. 記録の入切: 切っている間は何も足さない。
	{
		BallTouchHistory h;
		h.SetEnabled(false);
		h.Record(0, 100, p, dv, 1.0f);
		check("disabled_records_nothing", h.Count() == 0 && h.TotalTouches() == 0);
	}
	// 7. 得点者の規則。
	{
		BallTouchHistory h;
		h.SetTeamOfSlot(0, 0); h.SetTeamOfSlot(1, 0); h.SetTeamOfSlot(2, 1);
		GoalRecord g = h.ResolveGoal(0);
		check("goal_no_touch", g.noTouch && !g.ownGoal && g.scorerSlot == -1 && g.lastToucherSlot == -1 && g.touchCount == 0);
		h.Record(2, 100, p, dv, 1.0f);
		g = h.ResolveGoal(0);
		check("goal_own_goal_when_only_opponent_touched", g.ownGoal && !g.noTouch && g.scorerSlot == -1 && g.lastToucherSlot == 2 && g.scoringTeam == 0);
		g = h.ResolveGoal(1);
		check("goal_scorer_is_last_toucher_of_scoring_team", g.scorerSlot == 2 && !g.ownGoal);
		h.Record(0, 200, p, dv, 1.0f);
		h.Record(1, 300, p, dv, 1.0f);
		g = h.ResolveGoal(0);
		check("goal_scorer_is_last_of_two_teammates", g.scorerSlot == 1 && !g.ownGoal && g.lastToucherSlot == 1 && g.touchCount == 3);
		h.Record(2, 400, p, dv, 1.0f);
		g = h.ResolveGoal(0);
		check("goal_defender_last_touch_still_credits_earlier_teammate", g.scorerSlot == 1 && !g.ownGoal && g.lastToucherSlot == 2);
	}

	report = "OK pass=" + std::to_string(pass) + " fail=" + std::to_string(fail) + (fail ? " failed:" + failed : std::string());
	return fail;
}
