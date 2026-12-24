#pragma once
//==============================================================================
// GoalPostHit.h(2026-12-01)
//
//   ボール(または車)がゴールの枠(ポスト・上の角・クロスバー=開口部のふち)に当たったかを決める、GPU を使わない部品。
//   ArenaScene が、物理の通知(BallBounce / CarImpact。接触点・法線・接近の速さ)を受け取ったときに呼び、当たっていれば出来事 GoalPostHit を積む。
//   物理(当たり判定・Bullet のワールド・ボールの動き)には一切触れない。新しい当たり判定も足さない。
//
//   [判定]
//     ① 接触点から、開口部のふちの線(帯を作るのと同じ線。GoalFrameBand の MeasureGoalFrameRim)までの3次元の距離が、
//        「帯の幅 + 余裕(margin)」以内(帯の上・ふちの折れ目・トンネルの内側の手前=クロスバーの下側を1つの式で扱える)
//     ② 法線(アリーナ→ボール)の y が 0.7 以下(床とみなす接触=床のカーブを転がる・弾む所は除く)
//     ③ 接近の速さが minApproach 以上
//     ④ 同じ相手(ボールか車)・同じゴールでは cooldownSeconds の間、続けて出さない(物理の tick で数える)。
//        間隔の中のポストの接触は「抑えた」(Suppressed)として返す(ボールの跳ね返りの音を鳴らさない印は付ける)
//   [テスト用の故障] SetFault で判定をわざと間違える(テストが FAIL を出せることの確認用。保存しない)。
//==============================================================================
#include <cstdint>
#include <string>
#include "GoalFrameBand.h"

namespace GoalPostHit {

	struct Settings {
		float minApproach = 3.0f;		// 接近の速さの下限[m/s]
		float cooldownSeconds = 0.25f;	// 同じ相手・同じゴールで続けて出さない間隔[s]
		float margin = 0.15f;			// 帯の幅に足す余裕[m](判定の範囲 = 帯の幅 + margin)
	};

	enum class Fault { None = 0, Range, Floor, NoCooldown };
	void SetFault(Fault f);
	Fault GetFault();
	const char* FaultName(Fault f);
	bool ParseFault(const std::string& name, Fault& out);

	enum class Verdict { None = 0, Hit = 1, Suppressed = 2 };

	struct Result {
		Verdict verdict = Verdict::None;
		int goal = -1;				// 0=自陣(-Z)、1=敵陣(+Z)
		int part = -1;				// 0=縦の辺、1=上の角、2=クロスバー
		float distance = 1e9f;		// ふちの線までの距離[m]
		float range = 0.0f;			// 使った判定の範囲[m]
		const char* reason = "";	// none / far / floor / slow / cooldown / hit
	};

	struct Stats {
		uint32_t evaluated = 0;		// 呼ばれた回数
		uint32_t hits = 0;			// Hit の回数
		uint32_t suppressed = 0;	// 間隔の中で抑えた回数
		uint32_t rejectedFar = 0;	// ふちから遠かった
		uint32_t rejectedFloor = 0;	// 床とみなした
		uint32_t rejectedSlow = 0;	// 遅かった
		Result last;				// 最後に Hit / Suppressed になった判定
		float nearestDistance = 1e9f;	// 呼ばれた中で、いちばんふちに近かった距離(テストの診断用)
	};

	class Detector {
	public:
		void Reset();
		// point=接触点、normalTowardBody=アリーナ→ボール(車)、approach=接近の速さ、tick=物理の通し番号(1/120秒)、sourceKey=相手の物理ボディの番号。
		Result Evaluate(const GoalFrameBandParams& band, const Settings& s, const Vector3& point, const Vector3& normalTowardBody,
			float approach, uint64_t tick, uint32_t sourceKey);
		const Stats& GetStats() const { return m_stats; }

	private:
		struct LastHit { uint32_t key = 0; int goal = -1; uint64_t tick = 0; bool used = false; };
		static constexpr int kMaxLast = 16;
		LastHit m_last[kMaxLast];
		Stats m_stats;
	};

	// 純粋関数の自己検査(RPC GOAL_POST_SELFTEST)。故障を入れていると失敗する項目が出る。戻り値=失敗の数。report に項目ごとの結果。
	int SelfTest(std::string& report, int& checks);

} // namespace GoalPostHit
