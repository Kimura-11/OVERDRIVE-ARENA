#pragma once
//==============================================================================
// BotTeam.h
//
//   新しいボット(ステートマシンのボット。2026-12 の段階B)の「知覚」と「予測」と、チームごとの係。
//   GPU・ImGui・シーンを知らない(ArenaScene が毎フレーム BotWorldView を作って渡す)。
//
//   ・BotWorldView: ボットへ渡す情報(ボールの位置と速度、全車の状態、ブーストパッド、キックオフの後か、ボット戦か)。
//   ・BotTeamCoordinator: 毎フレーム1回、全ボットより先に動く係。
//       1) 反応の遅れ: ボールの位置と速度を一緒に記録し、遅らせた時刻の位置と速度を補間して使う(位置の差から速度を求めない)。
//       2) 予測: 遅らせた位置と速度から、放物線+床・壁・カーブ・天井・ゴールの口の縁の跳ね返りで数秒先まで(BotDrive::PredictBall。段階D で壁などを足した)。
//       3) 全車の迎撃点と到達時間(BotDrive::FindIntercept。旋回の終わりの速さの形)。
//       4) チームごとに「追う役」を1台だけ決める(各ボットが別々に決めると、2台が同時に追う・2台とも引くが起きやすいため)。
//          2v2・3v3: 味方の中で一番早い1台。交代は、今の役より ChaseMargin 秒以上早く、今の役が最低継続時間を過ぎたときだけ。
//          1v1: 相手より ChaseMargin 秒以上早ければ追う役になり、ChaseMargin 秒以上遅れたら外れる。両方が外れたままなら早いほうが追う(試合が止まらないように)。
//       5) キックオフ: チームで一番早く着く1台だけがキックオフへ行く(ほかは戻る)。キックオフの最初のフレームに決めて、そのキックオフの間は変えない。
//==============================================================================
#include "BotDrive.h"
#include "BoostPads.h"
#include <deque>

struct BotCarView {
	bool valid = false;
	int team = 0;
	Vector3 position{};
	Vector3 forward{ 0.0f, 0.0f, 1.0f };
	Vector3 velocity{};
	float yawRate = 0.0f;
	float boost = 0.0f;
	bool unlimitedBoost = false;
	bool canDrive = true;
	bool bot = false;			// 段階E1: ボットの車(狙いつきの迎撃点を計算する。人の車は回り込みなしの到達時間のまま)
};

struct BotWorldView {
	static constexpr int kMaxCars = 6;
	Vector3 ballPosition{};
	Vector3 ballVelocity{};
	float ballRadius = 0.9175f;
	int carCount = 0;
	BotCarView cars[kMaxCars];
	const BoostPads::Field* pads = nullptr;	// ボット戦だけ(トレーニングでは nullptr = ブースト取りに入らない)
	bool vsBot = false;
	int teamSize = 1;
	float kickoffAge = -1.0f;				// キックオフの GO からの秒(キックオフの後でなければ -1)
	bool ballTouchedSinceKickoff = false;
	float deltaSeconds = 0.0f;
	Vector3 ownGoal[2];						// チームごとの自陣ゴールの中央(床の高さ。0=青)
	int lastTouchSlot = -1;					// stage G: the car that touched the ball last (-1 = none) and the number of touches so far
	int touchCount = 0;
	BotDrive::ArenaShape arena = BotDrive::DefaultArenaShape();	// 段階D: ボールの予測の跳ね返りに使うアリーナの形(ArenaScene が Arena の値から作る)
};

// 新しいボットの調整値(Bot.ini の新しい項目。BotAI が持ち、SyncBotTuning で全員にそろう)。
struct BotSmParams {
	float minStateSeconds = 0.5f;			// 一度入った状態はこの秒数出ない(立て直し・キックオフの終わりは例外)。追う役の交代にも使う
	float chaseMarginSeconds = 0.3f;		// 追う役のヒステリシス[秒]
	float retreatDistance = 6.0f;			// 戻る位置の、自陣ゴールからの距離[m]
	float boostPickupBelow = 70.0f;			// ブースト取りに入る残量(2026-12-09 に30から変更。止まる時間を減らすため)
	float boostDetourSeconds = 1.5f;		// 許す寄り道の時間[秒](2026-12-09 に1.0から変更)
	float predictSeconds = 4.0f;			// ボールの予測の長さ[秒]
	float predictStep = 0.1f;				// ボールの予測の間隔[秒]
	float kickoffMaxSeconds = 3.0f;			// キックオフの状態の最長時間[秒]
	float dangerDistance = 30.0f;			// 1v1: ボールが自陣ゴールからこの距離より近ければ、相手が先でも追う[m](0で無効)
	float loiterRadius = 4.0f;				// 戻る: 守る位置に着いた後に回る円の半径[m](円のゴール側の端が守る位置)
	float loiterSpeed = 6.0f;				// 戻る: 円を回る速さ[m/s]
	float defendFollowRate = 3.0f;			// 戻る: 守る位置を追う速さ[1/s](大きいほどすぐ追う。目標が飛ばないようにする)
	float bigPadBonusSeconds = 0.5f;		// ブースト取り: 大きいパッドの寄り道の損から引く秒
	float supportDistance = 12.0f;			// 2v2・3v3: 戻る2台目以降を、戻る位置からさらにこの距離ずつ前へ置く[m]
	// 段階C1(2026-12-09): 「相手がボールを持っている」の判定と、構える・シャドー
	float possessDistance = 4.0f;			// 車とボールの距離がこれ以内[m]
	float possessRelSpeed = 5.0f;			// 車とボールの速度の差がこれ以内[m/s](一緒に動いている)
	float possessHoldSeconds = 0.3f;		// 条件がこの秒数続いたら「持っている」、外れる条件がこの秒数続いたら「離した」
	float readyDistance = 22.0f;			// 構える: ボールからゴール側へこの距離の点を目標にする[m]
	float shadowDistance = 12.0f;			// シャドー: ボールからゴール側へこの距離の点を目標にする[m]
	float shadowApproachSpeed = 3.0f;		// ボールが自陣ゴールへこの速さ[m/s]より速く向かってきたらシャドー(出るときは1m/s 下)
	float readyPadDetourSeconds = 0.6f;		// 構える: 満タンでなければ、寄り道がこの秒数以下のパッドを拾う
	// 段階C2(2026-12-09): ジャンプで迎撃
	float jumpCooldownSeconds = 1.0f;		// 着地してからこの秒数は次のジャンプで迎撃に入らない
	// 段階D2(2026-12-10): セーブ(自陣ゴールに入る軌道のボールを止めに行く)
	float saveHorizonSeconds = 3.0f;		// 予測で自陣ゴールに入る時刻がこの秒数以内なら危険
	float saveUncertainSeconds = 1.0f;		// 予測がカーブ・面取り・ゴールの口の縁で跳ね返ってから入るときは、その跳ね返りからゴールまでがこの秒数以内のときだけ信じる
	float saveReleaseSeconds = 0.3f;		// 危険でない状態がこの秒数続いたら危険の終わり
	float savePostMargin = 1.5f;			// 入らない予測でも、ボールの中心がゴールの口からこの距離以内で奥の壁に来る(縁で跳ね返る)なら危険とみなす[m]
	float saveArriveMargin = 0.15f;			// 止める点に、ボールより少なくともこの秒数前に着けること
	float saveSideOffset = 2.0f;			// 後ろから追いかけるときは、ボールの通り道から横へこの距離ずらした点を目標にして追い越す[m]
	float saveBlockDepth = 1.0f;			// 最後の手段: ゴールラインのこの距離手前で塞ぐ[m]
	// 段階E1(2026-12-11): シュートの狙いとクリア(値の意味は BotDrive::AimParams)
	float aimPostMargin = 1.0f;				// シュート: ポストからボールの半径+この距離の内側を狙う[m]
	float aimClearDistance = 30.0f;			// 迎撃点が自陣ゴールからこの距離以内ならクリア[m]
	float aimMinConeDeg = 6.0f;				// シュートの扇形がこれより細ければクリア[度]
	float aimLeadMax = 15.0f;				// 回り込みの経由点を当てる点から最大この距離手前に置く[m]
	float aimClearMinAway = 0.2f;			// クリアの向きの「自陣ゴールから離れる」成分の下限
	float aimSearchSeconds = 3.0f;			// 狙いつきの迎撃点を探す長さ[秒]
	float aimNearDistance = 6.0f;			// 当てる点からこの距離以内では、向きの残りのずれを当てる位置の横のずらしで直す[m]
	float aimShotPatience = 1.0f;			// クリアよりこの秒数以内の遅れで打てるシュートがあればシュートにする
	float saveDeflectOffset = 0.5f;			// セーブの前から(種類1)、当てる点を横へずらして自陣ゴールの口から外れる向きへ弾く[m](0で今まで)
	// 段階E2(2026-12-11): フリップで打つ(追うでシュート・クリアの当て方のときだけ)
	float flipMinSpeed = 8.0f;				// 前進の速さがこれ以上のときだけ使う[m/s](大きくすれば使わない)
	float flipMaxAngleDeg = 10.0f;			// 車の向きと押す向きの差がこれ以内のときだけ使う[度]
	float flipOwnGoalDistance = 30.0f;		// 当てる点のボールが自陣ゴールの中央・自陣ゴールラインからこの距離以内なら使わない[m]
	float flipOpponentMargin = 0.3f;		// 相手の到達時間が自分よりこの秒数以上遅いときだけ使う(ほぼ同時なら使わない)
	float flipMaxBallHeight = 1.8f;			// 当たるときのボールの中心がこの高さ以下のときだけ使う[m]
	// 段階E3(2026-12-11): パワースライド(操作の段 BotDrive::Drive。追う・戻る・構える・シャドー・ブースト取りで使う)
	float powerslideStartDeg = 100.0f;		// 目標が機首からこの角度以上なら押し始める[度](180以上で使わない)
	float powerslideStopDeg = 90.0f;		// この角度以内になったら離す[度](2026-12-11 に計測で30から90へ。短く押すほうが早く着く)
	float powerslideMinSpeed = 6.0f;		// 前進の速さがこれ以上のときだけ押し始める[m/s]
	float powerslideHoldSeconds = 0.15f;	// 押し始めたら少なくともこの秒数は押す
	// 段階「壁」(2026-12-11): 壁を走って打つ
	float wallMaxHeight = 10.0f;			// ボールの中心の高さがこれ以下の壁の点だけ向かう[m](0で壁を使わない)
	float wallMinSpeed = 5.0f;				// 壁の上でこの速さ[m/s]より遅くなったら降りる(落ちそうなとき)
	// 段階F(2026-12-11): キックオフ
	float kickoffFlipSpeed = 0.0f;		// キックオフの途中で前のフリップをする速さ[m/s](0=途中ではしない。代わりに当たる瞬間のフリップ)
	float kickoffPadDetourSeconds = 1.0f;	// キックオフに行かない車(2v2・3v3)が、寄り道がこの秒数以下のパッドを取ってから戻る
	// 段階G(2026-12-11): 影響マップ
	// 段階G(2026-12-11): ローテーション(2v2・3v3)
	bool rotationEnabled = true;			// ローテーションを使う(切ると段階F の役割の決め方に戻る。影響マップは作り続ける)
	float rotationThirdPenalty = 0.4f;		// 誰が追うかの見積もりに足す秒: 3番手
	float rotationBackPenalty = 0.8f;		// 同: 下がっている最中の車、触れた直後の1番手
	float rotationBackSeconds = 2.0f;		// 1番手を外れてから「下がる」でいる最長[秒]
	float rotationTouchSeconds = 1.5f;		// 1番手が触れてから、交代しやすくする秒
	float supportBallDistance = 18.0f;		// 2番手の理想の、ボールからの距離[m]
	float thirdGoalDistance = 10.0f;		// 3番手の理想の、自陣ゴールからの距離[m]
	float supportMarginWeight = 0.6f;		// 立つ位置の点数: 味方が先に着ける(差を ±1秒で切る)の重み
	float supportLaneWeight = 0.8f;			// 同: ゴールとボールを結ぶ線に近い(15m で0)の重み
	float supportDangerWeight = 1.5f;		// 同: 危険度 × 自陣ゴールに近い(40m で0)の重み
	float mapCellSize = 4.0f;				// 升目の大きさ[m](3〜8)
	float wallLeadMax = 6.0f;				// 当てる点から押す向きの反対へ置く経由点の最長[m]
	BotDrive::AimParams AimParamsOf() const
	{
		BotDrive::AimParams a;
		a.postMargin = aimPostMargin; a.clearDistance = aimClearDistance; a.minConeDeg = aimMinConeDeg;
		a.leadMax = aimLeadMax; a.clearMinAway = aimClearMinAway; a.searchSeconds = aimSearchSeconds; a.shotPatience = aimShotPatience;
		return a;
	}
};

class BotTeamCoordinator {
public:
	struct CarPlan {
		BotDrive::Intercept intercept;
		// 段階E1: 狙いつきの迎撃点(ボットの車だけ。見つからなければ valid=false で、追うは今の当て方)と、誰が追うかに使う到達時間
		// (ボット=狙いつきの迎撃点が見つかればその見積もり、見つからなければ回り込みなしの迎撃点の見積もり。人の車=回り込みなし)。
		BotDrive::AimedHit aim;
		float chaseEta = 1e9f;
		bool chaser = false;
		bool kickoffTaker = false;
		int supportRank = 0;		// 追う役でない味方のうち何番目か(スロット順。0=ゴールに一番近い位置)
		bool danger = false;		// 1v1 で、ボールが自陣ゴールに近いので追う役に入った
		bool challenge = false;		// 1v1 で、相手がボールを離したので追う役に入った(チャレンジ)
		// 段階G: ローテーション(2v2・3v3)。role = 順番(0=1番手、1=2番手、2=3番手、-1=決まっていない)。rotateBack = 1番手を外れた直後で下がっている。
		// supportSpot = 2番手・3番手の立つ位置(影響マップの升目の中心。supportValid のときだけ)。
		int role = -1;
		bool rotateBack = false;
		bool supportValid = false;
		Vector3 supportSpot{};
		float supportScore = 0.0f;
		bool shadowRole = false;	// 構える・シャドーをする1台(追う役でない味方のうち一番前。1v1・2v2 ではその1台)
		// 段階D2: セーブ。saver はチームのセーブ役(そのチームの追う役も兼ねる)。save はこの車のセーブの計画(危険のあるチームの車だけ計算する)。
		bool saver = false;
		struct Save {
			int mode = 0;					// 0=なし、1=前から(車がボールより自陣ゴール側)、2=追い越し(後ろ・横から)、3=最後の手段(ゴールラインの手前で塞ぐ)、
											// 4=追い越した後(車が今のボールより前に出た): ボールの通り道の上の点で止まってボールの方を向く
			BotDrive::Intercept intercept;	// 止める点(mode 1・2。mode 3 では、塞ぐ位置でジャンプで届くボールのときだけ jump の点)
			Vector3 driveTarget{};			// 今向かう点(前から=止める点の自陣ゴール側、追い越し=横へずらした点、最後の手段=塞ぐ位置)
			float eta = 1e9f;				// driveTarget に着く見積もり[秒](セーブ役の選び方に使う)
			bool detour = false;			// 最後の手段で、まずボールの横を通る点へ向かっている(止まらずに走る)
			float arriveSpeed = 23.0f;		// 目標に着いたときの速さ(追い越しはボールの速さ=並んでから前に出て止まれるように)
		} save;
	};
	// 段階D2: チームごとの危険(予測で自陣ゴールに入る)。
	struct Threat {
		bool active = false;
		int kind = 0;				// 1=ゴールに入る予測、2=ポストに近い(入らない予測だが、口の縁で跳ね返る/口の近くで奥の壁に来る)
		float time = 0.0f;			// ゴールラインに来る時刻[秒](今から)
		Vector3 pos{};				// ゴールラインに来る位置(ゴールに入る点、またはポストの近くの跳ね返りの点)
		float uncertainBounceTime = -1.0f;	// ゴールの前の最後の外れやすい跳ね返り(カーブ・面取り・口の縁)の時刻(無ければ -1)
		int saver = -1;				// セーブ役のスロット
	};
	// 迎撃に使う点: セーブ役ならセーブの止める点、それ以外は今の迎撃点(段階D2。ジャンプで迎撃の状態がこれを読む)。
	static const BotDrive::Intercept& ActiveIntercept(const CarPlan& plan) { return plan.saver ? plan.save.intercept : plan.intercept; }
	struct Stats {
		double seconds = 0.0;				// 数えた時間(キックオフの後の試合中)
		double chaseOverlapSeconds[2] = {};	// 同じチームの2台以上が同時に「追う(キックオフを含む)」にいた時間(ArenaScene が NoteChasers で足す)
		int chaserChanges[2] = {};			// 追う役が替わった回数
		double updateMicroseconds = 0.0;	// 直近の Update にかかった時間
		double maxUpdateMicroseconds = 0.0;
		double totalUpdateMicroseconds = 0.0;
		int updates = 0;
		double maxPredictMicroseconds = 0.0;	// 段階D: Update のうちボールの予測(知覚を含む)にかかった時間
		double totalPredictMicroseconds = 0.0;
		int threats[2] = {};				// 段階D2: 危険が始まった回数
		// stage G (2026-12-11): where the coordinator time goes (for the heaviness work before J). Parts: 0 predict (incl. perceive), 1 intercepts
		// (FindIntercept, incl. the wall points), 2 aim (FindAimedHit, one car per frame), 3 save (UpdateSave), 4 influence map, 5 the rest.
		static constexpr int kParts = 6;
		double partTotal[kParts] = {};
		double partMax[kParts] = {};
		double partAtMax[kParts] = {};		// the parts of the slowest frame
		int slowFrames = 0;					// frames over kSlowMicroseconds
		int slowDominant[kParts] = {};		// in those frames, which part was the largest
		int interceptsAtMax = 0;			// intercepts recomputed in the slowest frame
		int rotations[2] = {};				// stage G: times the roles rotated (the 1st changed to another car of the team)
		int saverChanges[2] = {};			// セーブ役が替わった回数
	};

	void Reset();				// all (incl. stats). On entering the scene
	void ResetForKickoff();	// everything except the stats (kickoff, RESET_MATCH, training reset, switching to the new bot)
	// reactionDelay: 反応の遅れ[秒](全ボットで同じ値。SyncBotTuning でそろう)。
	void Update(const BotWorldView& world, const BotSmParams& params, float reactionDelay);
	const CarPlan& Plan(int slot) const { return m_plans[slot]; }
	bool AimMemoryValid(int slot) const { return m_aimMemory[slot].valid; }	// E1: for the reset test
	int ChaserOf(int team) const { return m_chaser[team]; }
	float BestEtaOfTeam(int team, int excludeSlot) const;
	const BotDrive::BallPrediction& Prediction() const { return m_prediction; }
	Vector3 PerceivedBallPosition() const { return m_perceivedPos; }
	Vector3 PerceivedBallVelocity() const { return m_perceivedVel; }
	// ArenaScene が、ボットの今の状態から「追う(キックオフを含む)」にいる台数をチームごとに渡す(計測用)。
	void NoteChasers(int team, int count, float dt);
	const Stats& GetStats() const { return m_stats; }
	// 段階C1: ボールを持っている車(いなければ -1)。判定には反応の遅れを入れたボールを使う。
	int PossessorSlot() const { return m_owner; }
	bool OpponentPossesses(int team) const { return m_owner >= 0 && m_teamOf[m_owner] >= 0 && m_teamOf[m_owner] != team; }
	// ボールがそのチームの自陣ゴールへ向かう速さ[m/s](向かっていれば正)。
	float BallApproachSpeed(int team) const { return m_approach[team]; }
	// 段階D2: そのチームの危険(予測で自陣ゴールに入る)。
	const Threat& ThreatOf(int team) const { return m_threat[team]; }
	// ---- 段階G(2026-12-11): 影響マップ(到達時間の支配マップ) ----
	// 床の平らな所を mapCellSize の升目に分け、車ごとに「升目の中心への到達時間」(BotDrive::QuickArrival)を持つ。作り直しは1フレームに1台分ずつ
	// (3v3 なら6フレームで全体)。チームの値 = 味方の最短、差 = 相手の最短 − 味方の最短(正なら味方が先)。
	static constexpr int kMapMaxCells = 40 * 40;
	float DangerLevel(int team) const { return (team == 0 || team == 1) ? m_dangerLevel[team] : 0.0f; }	// stage G: 0..1
	int MapCols() const { return m_mapCols; }
	int MapRows() const { return m_mapRows; }
	float MapCellSize() const { return m_mapCell; }
	bool MapCellValid(int idx) const { return idx >= 0 && idx < m_mapCols * m_mapRows && m_mapValid[idx]; }
	Vector3 MapCellCenter(int idx) const;
	int MapCellAt(float x, float z) const;	// -1 = outside the grid or not on the flat floor
	float MapCarEta(int slot, int idx) const;	// 1e9 = not built yet
	float MapTeamEta(int team, int idx) const;
	float MapMargin(int team, int idx) const;	// opponent best - own best, clamped to +-9
	bool MapReady() const;					// every valid car has a layer
	int MapBuilds() const { return m_mapBuilds; }
	// test: recompute one cell of a car's layer from the query the layer was built with (quick = the same function as the map, full = EstimateArrival)
	bool MapRecompute(int slot, int idx, float& quick, float& full) const;
	double MapLastMicroseconds() const { return m_mapLastUs; }
	double MapMaxMicroseconds() const { return m_mapMaxUs; }
	double MapAverageMicroseconds() const { return m_mapBuildsTimed > 0 ? m_mapTotalUs / m_mapBuildsTimed : 0.0; }

private:
	struct Sample { double time; Vector3 pos; Vector3 vel; };
	void Perceive(const BotWorldView& world, float reactionDelay);
	void UpdateSave(const BotWorldView& world, const BotSmParams& params);	// 段階D2: 危険の判定・各車のセーブの計画・セーブ役
	std::deque<Sample> m_history;
	double m_time = 0.0;
	unsigned m_frame = 0;
	int m_aimTurn = 0;	// E1: the next slot whose aim is recomputed (one bot car per frame, in turn)
	bool m_hasPlan[BotWorldView::kMaxCars] = {};
	Vector3 m_perceivedPos{};
	Vector3 m_perceivedVel{};
	BotDrive::BallPrediction m_prediction;
	CarPlan m_plans[BotWorldView::kMaxCars];
	int m_teamOf[BotWorldView::kMaxCars] = { -1, -1, -1, -1, -1, -1 };
	int m_chaser[2] = { -1, -1 };
	float m_chaserHeld[2] = { 0.0f, 0.0f };
	bool m_danger[2] = { false, false };	// 1v1 のゴールの危機(ヒステリシスのため覚える)
	float m_possessOn[BotWorldView::kMaxCars] = {};	// 持っている条件が続いている秒
	float m_possessOff = 0.0f;						// 持っている車が条件から外れている秒
	int m_owner = -1;
	float m_challengeTimer[2] = { 0.0f, 0.0f };	// 1v1: 相手がボールを離してから追う役に入れる残りの秒
	float m_approach[2] = { 0.0f, 0.0f };
	bool m_inKickoff = false;
	int m_kickoffTaker[2] = { -1, -1 };
	Threat m_threat[2];
	float m_threatOff[2] = { 0.0f, 0.0f };	// 危険の条件から外れている秒
	float m_saverHeld[2] = { 0.0f, 0.0f };
	bool m_saveWasValid[BotWorldView::kMaxCars] = {};
	// stage G: rotation
	void UpdateRotation(const BotWorldView& world, const BotSmParams& params, bool kickoffNow);
	float RotationBias(int slot, const BotSmParams& params) const;
	float SpotScore(const BotWorldView& world, const BotSmParams& params, int team, int role, int idx, int chaserSlot, const Vector3& avoid, bool hasAvoid) const;
	int m_order[2][BotWorldView::kMaxCars] = {};
	int m_orderCount[2] = { 0, 0 };
	int m_role[BotWorldView::kMaxCars] = { -1, -1, -1, -1, -1, -1 };
	float m_rotateTimer[BotWorldView::kMaxCars] = {};
	float m_touchRotate[BotWorldView::kMaxCars] = {};
	float m_spotTimer[BotWorldView::kMaxCars] = {};
	int m_spotIdx[BotWorldView::kMaxCars] = { -1, -1, -1, -1, -1, -1 };
	int m_lastTouchCount = 0;
	float m_dangerLevel[2] = { 0.0f, 0.0f };
	// stage G: influence map
	void UpdateMap(const BotWorldView& world, const BotSmParams& params);
	void SetupMapGrid(const BotWorldView& world, float cell);
	float m_mapCell = 0.0f;
	int m_mapCols = 0, m_mapRows = 0;
	float m_mapX0 = 0.0f, m_mapZ0 = 0.0f;
	bool m_mapValid[kMapMaxCells] = {};
	float m_mapEta[BotWorldView::kMaxCars][kMapMaxCells];
	bool m_mapHas[BotWorldView::kMaxCars] = {};
	BotDrive::ArrivalQuery m_mapQuery[BotWorldView::kMaxCars];
	int m_mapTeam[BotWorldView::kMaxCars] = { -1, -1, -1, -1, -1, -1 };
	int m_mapTurn = 0;
	int m_mapChunk = 0;				// stage G: the layer of one car is built in kMapChunks frames (Debug time)
	int m_mapWorkSlot = -1;
	BotDrive::ArrivalQuery m_mapWorkQuery;
	float m_mapWork[kMapMaxCells];
	int m_mapBuilds = 0;
	int m_mapBuildsTimed = 0;
	double m_mapLastUs = 0.0, m_mapMaxUs = 0.0, m_mapTotalUs = 0.0;
	BotDrive::AimedHit m_aimMemory[BotWorldView::kMaxCars];	// E1: the last valid aim of each car (kept for kAimMemorySeconds) so the aimed goal point / clear direction does not flip
	float m_aimMemoryAge[BotWorldView::kMaxCars] = {};	// 前のフレームにセーブの止める点が見つかっていた(ヒステリシス)
	Stats m_stats;
};
