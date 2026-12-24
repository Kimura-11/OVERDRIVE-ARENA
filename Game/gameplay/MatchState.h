#pragma once
//==============================================================================
// MatchState.h
//
//   1試合(タイトル→アリーナ→リザルトの1周)を通しての得点・残り時間を保持する
//   シングルトンです。ゴールが発生してもArenaSceneのインスタンス自体は作り直さず
//   (キックオフはシーン遷移を伴わない、同一シーン内での位置リセットに変わった。
//   ArenaScene::StartKickoff()参照)、試合が終了する(残り時間が0になる)まで
//   同じArenaSceneインスタンスが生き続けるが、そのArenaScene自身のメンバとして
//   持たせるのではなくシングルトンとして独立させている——将来リプレイ機能などが
//   試合結果を参照したくなった場合にも、ArenaSceneのライフタイムに縛られずに
//   参照できるようにするため。
//
//   得点の呼び方は本家ロケットリーグのチーム分けに合わせて「ホーム(青、車が背にして
//   スポーンする側のゴールを守る)」「アウェイ(オレンジ、車が攻める側)」としている
//   (色分けの詳細はArenaGeometry.cppを参照)。対戦相手AIがまだ実装されていない
//   現時点では、アウェイゴールに決めた得点だけがプレイヤーの得点として実質的な
//   意味を持つが、ホームゴールへの得点(オウンゴール相当)も対戦相手AI実装後に
//   そのまま使えるよう、両方を独立して数えるようにしてある。
//==============================================================================
#include <algorithm>
#include <vector>
#include "BallTouchHistory.h"

class MatchState {
public:
	enum class Result {
		HomeWin,
		AwayWin,
		Draw,
	};

	static MatchState& GetInstance() {
		static MatchState instance;
		return instance;
	}

	MatchState(const MatchState&) = delete;
	MatchState& operator=(const MatchState&) = delete;

	// 新しい試合の開始。得点・残り時間をすべて初期状態に戻す
	// (ArenaScene::init()——つまりTitleSceneからアリーナへ入った瞬間——から呼ばれる)。
	void StartNewMatch() {
		m_homeScore = 0;
		m_awayScore = 0;
		m_remainingSeconds = m_matchDurationSeconds;
		for (int& g : m_playerGoals) g = 0;
		m_goalRecords.clear();
		m_zeroWait = false;
		m_overtime = false;
		m_overtimeSeconds = 0.0f;
	}

	// --- 個人のGOALS(2026-11-19、⑧) ---------------------------------------------------
	// スロットごと(青全員→オレンジ全員の順、最大6)。チームの得点(m_homeScore/m_awayScore)は別で、オウンゴールも相手チームの得点になる。
	// ゴールの記録(GoalRecord)から RecordGoal が足す。得点者なし(オウンゴール・接触なし)のゴールは、どのスロットにも足さない。
	// トレーニングは MatchState を触らない(今までどおり)ので、ここには入らない。
	static constexpr int kMaxPlayerSlots = 6;
	int GetPlayerGoals(int slot) const { return (slot >= 0 && slot < kMaxPlayerSlots) ? m_playerGoals[slot] : 0; }
	void AddPlayerGoal(int slot) { if (slot >= 0 && slot < kMaxPlayerSlots) m_playerGoals[slot]++; }

	// ゴールの記録を残し、得点者がいれば個人のGOALSを1足す。チームの得点は呼び出し側が AddHomeScore/AddAwayScore で足す(ここでは触らない)。
	void RecordGoal(GoalRecord record) {
		record.index = static_cast<int>(m_goalRecords.size()) + 1;
		if (record.scorerSlot >= 0) AddPlayerGoal(record.scorerSlot);
		m_goalRecords.push_back(record);
	}
	const std::vector<GoalRecord>& GetGoalRecords() const { return m_goalRecords; }

	// 試合中(キックオフのカウントダウン中・ゴール演出中・リプレイ中・ポーズ中を除く)、毎フレーム呼ぶ。
	// オーバータイム中は経過時間を数え上げ、それ以外は残り時間を0まで減らす(0で止まる)。
	void Update(float deltaSeconds) {
		if (m_overtime) {
			m_overtimeSeconds += deltaSeconds;
			return;
		}
		if (m_remainingSeconds > 0.0f) {
			m_remainingSeconds = std::max(0.0f, m_remainingSeconds - deltaSeconds);
		}
	}

	// --- 試合時間0秒の扱いとオーバータイム(2026-12-06、⑧) -------------------------------------
	// 残り時間が0になっても、ボールが床に触れるまで試合は続く(0秒の待ち)。床に触れたら、得点に差があれば終わり、同点ならオーバータイム。
	// オーバータイムは時間無制限で経過時間を数え、先に得点したチームの勝ち。判定と流れは ArenaScene(update・ContinueAfterGoal)。
	// ここは状態を持つだけ。⑦の時計の「+0:12」・告知・リザルトの延長の表示は、この値(HudSnapshot と ResultData に写す)を読む。
	bool IsZeroWait() const { return m_zeroWait; }		// 0秒でボールが床に触れるのを待っている(オーバータイム中は偽)
	bool IsOvertime() const { return m_overtime; }		// オーバータイム中(試合がオーバータイムで決着したときも、次の StartNewMatch まで真のまま)
	float GetOvertimeSeconds() const { return m_overtimeSeconds; }	// オーバータイムの経過時間[秒](0から数え上げる)
	void BeginZeroWait() { if (!m_overtime) m_zeroWait = true; }
	void EndZeroWait() { m_zeroWait = false; }
	void BeginOvertime() { m_overtime = true; m_zeroWait = false; m_overtimeSeconds = 0.0f; m_remainingSeconds = 0.0f; }
	void SetOvertimeSecondsForTest(float seconds) { if (m_overtime) m_overtimeSeconds = std::max(0.0f, seconds); }	// 検証用(⑦、2026-12-06): RPC の SET_MATCH_CLOCK ot_seconds= と GOTO_SCENE ... ot= からだけ呼ぶ。試合の進行からは呼ばない
	// 残り時間を直接決める(検証用の RPC SET_MATCH_CLOCK と Debug のボタン)。0より大きくすると0秒の待ちは解ける。オーバータイム中は何もしない。
	void SetRemainingSeconds(float seconds) {
		if (m_overtime) return;
		m_remainingSeconds = std::max(0.0f, seconds);
		if (m_remainingSeconds > 0.0f) m_zeroWait = false;
	}

	void AddHomeScore() { m_homeScore++; }
	void AddAwayScore() { m_awayScore++; }

	int GetHomeScore() const { return m_homeScore; }
	int GetAwayScore() const { return m_awayScore; }
	float GetRemainingSeconds() const { return m_remainingSeconds; }

	// 規定の試合時間を使い切ったか(残り0で、オーバータイムではない)。2026-12-06から、真になってもすぐには終わらない
	// (ArenaScene::update が0秒の待ちに入れ、ボールが床に触れたときに終わるかオーバータイムかを決める)。
	bool IsTimeUp() const { return !m_overtime && m_remainingSeconds <= 0.0f; }

	Result GetResult() const {
		if (m_homeScore > m_awayScore) return Result::HomeWin;
		if (m_awayScore > m_homeScore) return Result::AwayWin;
		return Result::Draw;
	}

	// NOTE: デバッグ実行中にImGuiから直接調整できるようpublicにしてある
	// (ArenaSceneのデバッグパネルから&m_matchDurationSecondsとして参照する)。
	// 実際のロケットリーグの1試合は5分(300秒)。
	float m_matchDurationSeconds = 300.0f;

private:
	MatchState() = default;

	int m_homeScore = 0;
	int m_awayScore = 0;
	int m_playerGoals[kMaxPlayerSlots] = {};
	std::vector<GoalRecord> m_goalRecords;
	float m_remainingSeconds = 300.0f;
	bool m_zeroWait = false;
	bool m_overtime = false;
	float m_overtimeSeconds = 0.0f;
};
