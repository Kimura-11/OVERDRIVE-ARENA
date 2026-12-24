#pragma once
//==============================================================================
// BallTouchHistory.h
//
//   「どの車が、いつ、どこで、どれだけの強さでボールに触れたか」の履歴と、ゴールごとの得点者の記録(2026-11-19、⑧)。
//   見た目・物理には触れない記録だけの部品。ArenaScene が持ち、Ball::OnCarBallContact が接触のたびに Record() を呼ぶ。
//   リプレイ(ゴール後の再生)と SHOTS・SAVES の判定が、後からここを読む(判定自体は今は作らない)。
//
//   接触の数え方: Bullet が車とボールの実接触を検出した物理 tick を1回の接触とする。追加インパルスがかからない弱い接触も含む。
//   同じ車の接触が kMergeTicks 以内に続くときは1件にまとめる(間に他の車の接触があれば別の件)。
//   履歴は新しい順に kCapacity 件。これとは別に、チームごとの「最後の接触者」を持つ(履歴から押し出されても得点者の判定が狂わないため)。
//
//   得点者の規則(本家に合わせた私の理解。本家の確証は未確認。docs/handoff/08 参照):
//   得点したチームの選手のうち、最後にボールに触れた人が得点者。得点したチームの誰も触れていなければ得点者なし。
//   うち最後の接触者が相手チームならオウンゴール、誰も触れていなければ「接触なし」。
//==============================================================================
#include <cstdint>
#include <string>
#include "../system/commontypes.h"

// 履歴の1件(同じ車の連続した接触をまとめたもの)。
struct BallTouch {
	int slot = -1;						// 車のスロット(青全員→オレンジ全員の順)
	int team = -1;						// 0=青、1=オレンジ
	uint64_t firstTick = 0;				// 最初に接触した物理 tick(1/120秒刻み)
	uint64_t lastTick = 0;				// まとめた接触のうち最後の tick
	float matchRemainingSeconds = -1.0f;	// 最初の接触の時点の残り試合時間(トレーニングは-1)
	Vector3 position = Vector3::Zero;	// 最初の接触の接触点
	Vector3 ballDeltaV = Vector3::Zero;	// 接触でボールの速度が変わった量の合計(Bulletの衝突解決+追加インパルス)[m/s]
	float strength = 0.0f;				// 打球の強さ: 接触した tick の車とボールの相対速度の最大値[m/s]
	int contactTicks = 0;				// まとめた接触の tick 数
};

// ゴール1回の記録。
struct GoalRecord {
	static constexpr int kMaxTouches = 16;
	int index = 0;						// この試合(トレーニングは今のアリーナ)の何点目のゴールか(1から)
	int scoringTeam = -1;				// 得点したチーム(0=青、1=オレンジ)。オウンゴールも相手チームの得点
	int scorerSlot = -1;				// 得点者のスロット。-1=得点者なし
	bool ownGoal = false;				// 最後の接触者が相手チームで、得点したチームの誰も触れていない
	bool noTouch = false;				// 誰も触れずに入った
	int lastToucherSlot = -1;			// 最後に触れた車(チームを問わない)
	int lastToucherTeam = -1;
	float matchRemainingSeconds = -1.0f;	// ゴールの時点の残り試合時間(トレーニングは-1)
	float ballSpeed = 0.0f;				// ゴールのフレームのボールの速さ[m/s](⑦のリプレイの表示用。ArenaScene::CheckGoalAndRespawn が入れる。2026-11-24)
	bool training = false;
	int touchCount = 0;					// touches に入っている件数
	BallTouch touches[kMaxTouches];		// ゴール時点の履歴のコピー(新しい順)
};

class BallTouchHistory {
public:
	static constexpr int kCapacity = 16;		// 履歴の件数
	static constexpr int kMergeTicks = 12;		// 同じ車の接触をまとめる幅(物理 tick。0.1秒)
	static constexpr int kMaxSlots = 6;

	// 記録の入切(ゴール演出・キックオフのカウントダウン中は切る。ボールが固定されていて、近くの車の接触が偽の記録になるため)。
	void SetEnabled(bool enabled) { m_enabled = enabled; }
	bool IsEnabled() const { return m_enabled; }

	// 履歴・チームごとの最後の接触者を消す(キックオフ)。接触の延べ数は消さない。
	void Clear();

	// スロットごとのチーム(ArenaScene が毎フレーム渡す)と、今の残り試合時間(トレーニングは-1)。
	void SetTeamOfSlot(int slot, int team);
	void SetMatchRemainingSeconds(float seconds) { m_matchRemaining = seconds; }

	// 接触を1回記録する(Ball::OnCarBallContact から。物理 tick ごと)。ballDeltaV はその tick の Bullet による速度変化。
	void Record(int slot, uint64_t tick, const Vector3& position, const Vector3& ballDeltaV, float strength);
	// 追加インパルスをかけたとき、最新の件へ速度変化を足す(Record の直後に同じ車で呼ぶ)。
	void AddExtraDeltaV(const Vector3& deltaV);

	// --- 取得(リプレイ・SHOTS・SAVES・⑦向け) ---
	int Count() const { return m_count; }
	// 新しい順。index 0 が最新。範囲外は nullptr。
	const BallTouch* Recent(int index) const;
	// 最後の接触(チームを問わない)。無ければ false。
	bool LastTouch(BallTouch& out) const;
	// 指定チームの最後の接触。無ければ false。
	bool LastTouchOfTeam(int team, BallTouch& out) const;
	// キックオフから数えない延べの接触数(検証用)。
	uint32_t TotalTouches() const { return m_total; }

	// 得点したチームから、いまの履歴で得点者を決めて記録を作る(履歴は変えない)。
	GoalRecord ResolveGoal(int scoringTeam) const;

	// 自己診断(RPC TOUCH_SELFTEST。ゲームの状態に依存しない)。まとめ方・別の件になる条件・リングバッファ・チームごとの最後の接触者・得点者の規則を調べる。
	// 失敗数を返し、report に "pass=N fail=M ..." と失敗した項目名を入れる。
	static int SelfTest(std::string& report);

private:
	bool m_enabled = true;
	BallTouch m_ring[kCapacity];	// m_ring[0]が最新(挿入時にずらす。件数が小さいので単純にする)
	int m_count = 0;
	BallTouch m_lastOfTeam[2];
	bool m_hasTeam[2] = { false, false };
	int m_teamOfSlot[kMaxSlots] = { 0, 0, 0, 1, 1, 1 };
	float m_matchRemaining = -1.0f;
	uint32_t m_total = 0;
};
