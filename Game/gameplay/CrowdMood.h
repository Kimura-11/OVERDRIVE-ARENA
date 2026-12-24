#pragma once
//==============================================================================
// CrowdMood.h(2026-11-30)
//
//   観客(gameplay/Crowd)の「盛り上がり度」を、出来事(GameEvents)から決める小さな状態機械。
//   GPU・シーン・ゲームの状態を使わない純粋なクラスなので、ヘッドレスのテスト(RPC CROWD_SIM)から
//   作り物の出来事と dt を渡して、そのまま確かめられる。描画(Crowd)とサウンド(段階2)は、ここで決めた値を読むだけ。
//
//   [ファンの組] 0=青のファン、1=オレンジのファン、2=どちらでもない色の服の人。
//   [決まり](値は CrowdParams)
//     GoalScored(team=T)      : 組Tを1.0、相手の組を OpponentExcitement、どちらでもない組を NeutralExcitement まで上げ、
//                              ExcitedHold 秒保ってから、時定数 Decay 秒で平常(0)へ戻す。
//     ReplayGoalBurst(team=T) : 上と同じ形で、強さは ReplayGoalExcitement 倍(リプレイの中のゴールで上げ直す)。
//     BallHit(strength>=BigHitSpeed) : 全部の組を BigHitExcitement まで(0.5秒保つ)。
//     KickoffGo               : 全部の組を KickoffGoExcitement まで(0.3秒保つ)。
//     MatchStart / MatchReset : 平常に戻す。
//   上げるときは、見た目の値(Level)が 0.06 秒の時定数で追いつく(1フレームで跳ばない)。下げるときは Energy そのもの。
//   dt=0(ポーズ中)なら何も変わらない。
//==============================================================================
#include <cstdint>
#include "GameEvents.h"

struct CrowdParams;

class CrowdMood {
public:
	enum Group { kBlueFans = 0, kOrangeFans = 1, kNeutralFans = 2, kGroupCount = 3 };

	// テストが「壊れたら FAIL する」ことを確かめるための、わざと間違える動き(RPC CROWD_SIM / SET_CROWD の fault=)。
	enum class Fault { None = 0, SwapTeams, NoDecay, IgnoreGoal, IgnoreReset, AdvanceWhilePaused, NoCheer };

	struct Settings {
		float holdSeconds = 2.5f;
		float decaySeconds = 2.5f;
		float opponent = 0.15f;
		float neutral = 0.6f;
		float replayFactor = 0.7f;
		float bigHitSpeed = 25.0f;
		float bigHit = 0.3f;
		float kickoffGo = 0.2f;
		float postHit = 0.0f;		// goal frame hit by the ball (GoalPostHit, 2026-12-01). 0 = no reaction (default)
		static Settings FromParams(const CrowdParams& p);
	};

	struct Stats {
		uint32_t handled = 0;		// OnEvent に渡された数
		uint32_t goals = 0;
		uint32_t replayGoals = 0;
		uint32_t bigHits = 0;
		uint32_t kickoffGos = 0;
		uint32_t postHits = 0;		// ball GoalPostHit events that raised the crowd (postHit > 0)
		uint32_t resets = 0;
		int lastGoalTeam = -1;
	};

	void Reset();
	void OnEvent(const GameEvents::Event& e, const Settings& s);
	void Advance(float deltaSeconds, const Settings& s);

	float Level(int group) const { return (group >= 0 && group < kGroupCount) ? m_level[group] : 0.0f; }
	float Energy(int group) const { return (group >= 0 && group < kGroupCount) ? m_energy[group] : 0.0f; }
	const Stats& GetStats() const { return m_stats; }

	// 歓声のきっかけ(段階2。2026-12-01): ゴール(GoalScored)・リプレイの中のゴール(ReplayGoalBurst)を盛り上がり度に反映するたびに1増える回数と、
	// そのときの歓声の音量(ゴール1.0、リプレイ replayFactor)。サウンドはこの回数が増えたフレームに歓声を1回鳴らす(見た目と同じ出来事の解釈)。
	// Reset では戻さない(増えたかどうかだけを見るため)。
	uint32_t CheerSerial() const { return m_cheerSerial; }
	float CheerVolume() const { return m_cheerVolume; }

	void SetFault(Fault f) { m_fault = f; }
	Fault GetFault() const { return m_fault; }
	static const char* FaultName(Fault f);
	static bool ParseFault(const char* text, Fault& out);

	static constexpr float kAttackSeconds = 0.06f;	// 上げるときの見た目の時定数

private:
	void Impulse(int group, float amount, float holdSeconds);
	void Goal(int team, float scale, const Settings& s);

	float m_energy[kGroupCount] = {};
	float m_hold[kGroupCount] = {};
	float m_level[kGroupCount] = {};
	Stats m_stats;
	uint32_t m_cheerSerial = 0;
	float m_cheerVolume = 1.0f;
	Fault m_fault = Fault::None;
};
