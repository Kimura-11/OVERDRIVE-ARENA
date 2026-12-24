#pragma once
//==============================================================================
// BotAI.h
//
//   対戦相手AI(ボット)です。v1の「ボールへ向かって走るだけ」の状態機械に、
//   難易度パラメータを追加した。実際のロケットリーグの内蔵ボット(Rookie/Pro/
//   All-Star)は、思考ロジック自体を複雑にするのではなく「反応遅延・予測精度・
//   実行精度」の3つのノブで強さを調整していると考えられている(公式に仕組みが
//   公開されているわけではないが、コミュニティの観察から広く支持されている
//   説明)。このプロジェクトでも同じ3軸を採用する:
//
//     ・反応遅延(m_reactionDelaySeconds): ボールの「今の」位置ではなく、
//       この秒数だけ過去の位置を見て反応する(人間の反応時間に相当)。
//     ・判断間隔(m_decisionIntervalSeconds): 毎フレーム完璧に照準し直すのでは
//       なく、この間隔でしか「狙う地点」を更新しない(人間の断続的な判断に相当)。
//     ・予測誤差(m_aimErrorRadius): 判断のたびに、狙う地点へランダムなズレを
//       加える(ボールの弾道予測が完璧ではないことに相当)。
//     ・実行精度(m_executionNoise): 最終的なステアリング出力へ毎フレーム
//       ランダムなノイズを加える(操作の手ブレに相当)。
//
//   Rookie/Pro/All-Starの3プリセット+手動調整用のCustomをDrawTuningUI()の
//   コンボボックスから選べる。
//
//   守備的判断: 判断間隔ごとに、単にボールを追うだけでなく「自陣ゴールとボールの
//   どちらがより自陣ゴールに近いか」を比較する。ボールの方が自分より自陣ゴールに
//   近い(=ボールが自分の背後に回り込んでいて、決められると失点する状態)場合は、
//   ボールへ直接突っ込むのではなく、ボールと自陣ゴールを結ぶ線上の、ゴール前
//   m_defensivePositionDistanceの地点へ戻ることを優先する(ゴール前を空けない
//   ための単純な「ゴールサイド」判定)。それ以外(ボールより自分の方がゴール側に
//   いて安全な状態)は、これまで通りボールへ直接向かう。
//==============================================================================
#include "Car.h"
#include "BotDrive.h"
#include "BotTeam.h"
#include "../system/RandomEngine.h"
#include <deque>
#include <vector>

class BotAI {
public:
	// ---- 新しいボット/今のボットの切り替え(2026-12。ステートマシンのボットの段階A) ----
	// Classic = 今のボット(ボールへ全開で向かう+簡単な守備。判断は11-08から変えていない)。
	// StateMachine = 新しいボット(段階Aでは操作の段だけを使う仮の動き。段階Bでステートマシンに置き換える)。
	// 切り替えはプロセス全体で1つ(全ボット共通)で、保存しない。決まり方(上から優先): RPC SET_BOT_BRAIN / Debug の Bot AI のウインドウ
	// (実行中の上書き)> 起動引数 --bot=old|new > kDefaultBrain。審査会で問題が出たら、その場で今のボットへ戻すための仕組み。
	enum class Brain { Classic = 0, StateMachine = 1 };
	static constexpr Brain kDefaultBrain = Brain::StateMachine;	// 既定はここ1か所(2026-12-09に新しいボットへ切り替えた。今のボットへ戻すには --bot=old か SET_BOT_BRAIN brain=old か Bot AI のウインドウ)
	static Brain ActiveBrain();
	static Brain StartupBrain();				// 起動引数 --bot= があればその値、無ければ kDefaultBrain
	static void SetBrainOverride(int brain);	// -1=上書きなし(起動時の値へ戻す)、0=今のボット、1=新しいボット
	static int GetBrainOverride();

	// ---- 段階Aの確認用の仮の動き(新しいボットのときだけ。保存しない。全ボット共通) ----
	// Ball = 遅らせたボールの位置(判断の間隔・予測誤差つき)へ向かう。Point = 指定した位置へ向かい、着いたら止まって待つ
	// (目標が真後ろで近ければ、操作の段が自動で後退を選ぶ)。
	// StateMachine = 段階Bのステートマシン(既定)。Ball / Point は段階Aの確認用の仮の動き(検証用に残す)。
	enum class TestMode { Ball = 0, Point = 1, StateMachine = 2 };
	static void SetTestMode(TestMode mode, const Vector3& point, float arriveSpeed);
	static TestMode GetTestMode();
	static Vector3 GetTestPoint();
	static float GetTestArriveSpeed();
	// 段階E3: Point の仮の動きでパワースライドを使うか(RPC SET_BOT_TEST ps=1。検証用・保存しない。既定は使わない)
	static void SetTestPowerslide(bool on);
	static bool GetTestPowerslide();
	// 段階F(計測用・保存しない): キックオフのフリップ。mode 0=調整項目どおり、1=当たる瞬間のフリップ(E2 の判定)、2=フリップなし、3=途中のフリップ。speed ≧ 0 なら KickoffFlipSpeed の代わり
	static void SetTestKickoff(int mode, float flipSpeed);
	static int GetTestKickoffMode();
	static float GetTestKickoffSpeed();

	// 検証・表示用(RPC GET_BOT_DRIVE)。AIの動きには影響しない。
	const BotDrive::DriveDebug& GetDriveDebug() const { return m_driveDebug; }
	Vector3 GetLastDriveTarget() const { return m_lastDriveTarget; }

	// ---- 段階B: ステートマシン(新しいボットの判断の段) ----
	// 状態1つにつき Enter(入った瞬間に1回)・Execute(毎フレーム)・Exit(抜ける瞬間に1回)を持つクラス(BotAI.cpp の BotState の派生)。
	// 立て直しと詰まりの回復は、どの状態でも先に見る割り込み(グローバルステート)。
	enum class StateId { None = -1, Kickoff = 0, Chase = 1, Retreat = 2, BoostPickup = 3, Recover = 4, StallRecovery = 5, Ready = 6, Shadow = 7, JumpIntercept = 8, Save = 9, FlipShot = 10, WallHit = 11, Rotate = 12, Support = 13, Count = 14 };
	// 切り替わった理由(表示は gameplay/BotDebugOverlay.cpp で日本語にする。value は秒や残量など)。
	enum class Reason { None = 0, KickoffStart, KickoffNotTaker, BallTouched, KickoffTimeout, TeamFastest, FasterThanOpponent,
		TeammateFaster, OpponentFaster, BoostLow, BoostPicked, PadGone, NotDriving, Landed, StallStart, StallEnd, GoalDanger, OpponentPossess, BallApproach, PossessionLost, JumpChosen, JumpLanded, JumpAborted,
		SaveThreat, SaveNearPost, SaveBlock, SaveJump, SaveDone, FlipChosen, FlipLanded, WallChosen, WallLeft, KickoffPad, RotateBack, RotateDone, SupportRole, Count };
	// 判断に使う世界の情報とチームの係。ArenaScene が Update の前に毎フレーム渡す(今のボットは使わない)。
	void SetWorld(const BotWorldView* world, const BotTeamCoordinator* team, int teamIndex, int slot) { m_world = world; m_team = team; m_teamIndex = teamIndex; m_mySlot = slot; }
	// 調整値(Bot.ini の新しい項目。DrawTuningUI のツリー StateMachine)。
	const BotSmParams& GetSmParams() const { return m_sm; }
	StateId GetStateId() const;					// 表示用の今の状態(詰まりの回復で下がっている間は StallRecovery)
	StateId GetLogicalState() const { return m_state; }
	float GetStateSeconds() const { return m_stateSeconds; }
	Reason GetReason() const { return m_reason; }
	float GetReasonValue() const { return m_reasonValue; }
	float GetReasonAge() const { return m_reasonAge; }
	Vector3 GetDefendPoint() const { return m_defendPoint; }
	Vector3 GetLoiterCenter() const { return m_loiterCenter; }
	bool IsLoitering() const { return m_loitering; }
	bool IsJumpPressed() const { return m_jumpPressed; }
	int GetPadTarget() const { return m_padTarget; }
	// 段階E1: 追うの当て方(0=そのまま、1=シュート、2=クリア)と、そのときの当てる点・押す向き・経由点(表示・RPC 用)。
	struct AimView { int mode = 0; Vector3 contact{}; Vector3 push{}; Vector3 approach{}; Vector3 goalPoint{}; Vector3 ballPoint{}; float sideOffset = 0.0f; bool nearPhase = false; float hold = 0.0f; };
	const AimView& GetAimView() const { return m_aimView; }
	bool IsChasingForStats() const;				// 計測用: 新しいボットは「追う」「キックオフ」、今のボットは「ボールへ向かう判断」のとき真
	struct SmStats {
		int transitions = 0;					// 状態が切り替わった回数(詰まりの回復の出入りは数えない)
		double stateSeconds[static_cast<int>(StateId::Count)] = {};
		double classicAttackSeconds = 0.0;		// 今のボット: ボールへ向かっていた時間
		double classicDefendSeconds = 0.0;
		int challenges = 0;						// 段階C1: チャレンジ(相手が離した・ゴールの危機で追うに入った、または構える・シャドーから追うに入った)の回数
		int challengeTouches = 0;				// そのうち、追うの間にボールに触れた回数
		int jumps = 0;							// 段階C2: ジャンプで迎撃で跳んだ回数
		int jumpTouches = 0;					// そのうち、跳んでから1.5秒以内にボールに触れた回数
		int touches = 0;						// ボールに触れた回数(接触履歴の新しい1件ごと)
		int classicSwitches = 0;				// 今のボット: 攻撃と守備の判断が入れ替わった回数
		double stuckSeconds = 0.0;				// 動こうとしているのに速さ1m/s未満の時間(走れる状態のとき)
		int saves = 0;							// 段階D2: セーブに入った回数(セーブの中のジャンプも同じ1回に数える)
		int saveStops = 0;						// そのうち、入ってから予測のゴールの時刻+1秒の間(セーブを続ける間は延びる)に失点しなかった回数
		int saveConceded = 0;					// そのうち、その間に失点した回数
		// 段階E1: 追う(シュート・クリア・そのまま)の間にボールに触れた回数と、触れた直後のボールの予測が相手ゴールに入った回数(枠に飛んだシュート)
		int shotTouches = 0;
		int clearTouches = 0;
		int plainTouches = 0;
		int onTarget = 0;						// 触れた直後の予測が相手ゴールに入った(当て方に関係なく。ArenaScene が NoteShotOnTarget で数える)
		int ownGoalDirected = 0;				// 触れた直後の予測が自陣ゴールに入った
		double shotSeconds = 0.0;				// 追うで、当て方がシュート/クリアだった時間
		double clearSeconds = 0.0;
		// 段階E2: フリップで打つ。flips=1回目を押した回数、flipTouches=押してから1.0秒以内にボールに触れた回数、
		// flipSpeed*=その触れた約0.09秒後のボールの速さの合計と数、hitSpeed*=追う(フリップなし)で触れたときの同じ値(比べるため)
		int flips = 0;
		int flipTouches = 0;
		double flipSpeedSum = 0.0;
		int flipSpeedCount = 0;
		double hitSpeedSum = 0.0;
		int hitSpeedCount = 0;
		// 段階E3: パワースライドを押し始めた回数と、押していた時間の合計
		int powerslides = 0;
		// 段階「壁」: 壁で打つに入った回数、その状態で触れた回数、そのうち車が壁(カーブを含む)の上にいた回数、遅くて降りた回数
		int kickoffFlips = 0;		// 段階F: キックオフのフリップの回数、キックオフの間にパッドを取りに行った回数
		int kickoffPads = 0;
		int wallEntries = 0;
		int wallTouches = 0;
		int wallTouchesOnWall = 0;
		int wallAborts = 0;
		double powerslideSeconds = 0.0;
		double seconds = 0.0;
	};
	const SmStats& GetSmStats() const { return m_smStats; }
	// ArenaScene が、このボットがボールに触れた(接触履歴に新しい1件が増えた)ときに呼ぶ(計測用。動きには影響しない)。
	void NoteBallTouch();
	// 段階E1(計測用): 触れた直後のボールの予測が、相手ゴールに入る(+1)/自陣ゴールに入る(-1)とき ArenaScene が呼ぶ。
	void NoteShotResult(int result) { if (result > 0) ++m_smStats.onTarget; else if (result < 0) ++m_smStats.ownGoalDirected; }
	// 段階E2(計測用): 同じ時点(触れて約0.09秒後)のボールの速さ。フリップで触れたか、追うで触れたかで分けて足す。
	void NoteHitSpeed(float speed);
	int GetFlipFrames() const { return m_flipFrames; }
	// 段階「壁」(表示・RPC 用): 当てる点・経由点・押す向き、降りた後の待ち
	struct WallView { bool active = false; int edge = -1; Vector3 contact{}; Vector3 target{}; Vector3 push{}; bool shot = false; };
	const WallView& GetWallView() const { return m_wallView; }
	float GetWallCooldown() const { return m_wallCooldown; }
	int GetKickoffFlipFrames() const { return m_kickoffFlipFrames; }
	bool GetKickoffFlipDone() const { return m_kickoffFlipDone; }
	bool GetRotateReached() const { return m_rotateReached; }
	Vector3 GetRotateTarget() const { return m_rotateTarget; }
	int GetRotatePad() const { return m_rotatePad; }
	// 計測用: 壁で打つの間か、抜けて 0.5秒以内(当たる直前に迎撃点が床の点に切り替わることがあるため)に、車がカーブ・壁の上で触れた
	void NoteTouchOnWall(bool onWall) { if (onWall && (m_state == StateId::WallHit || m_wallRecent > 0.0f)) ++m_smStats.wallTouchesOnWall; }
	// ArenaScene が、このボットのチームが失点したときに呼ぶ(計測用。動きには影響しない)。
	void NoteGoalAgainst();
	// Debug の表示(ArenaScene::DrawBotDebugOverlay)のオン・オフ。保存しない(アシストの3D表示と同じ扱い)。全体の既定はオフ。
	struct OverlayOptions { bool enabled = false; bool foreground = false; bool lines = true; bool numbers = true; bool prediction = true;
		bool map = false; int mapTeam = 0; };	// stage G: the influence map (team 0 = blue view, 1 = orange view)
	static OverlayOptions& Overlay();
	Brain GetLastBrain() const { return m_lastBrain; }

	enum class Difficulty {
		Rookie,
		Pro,
		AllStar,
		Custom,
	};

	// 毎フレーム呼ぶ。botCar(ボット自身の車)の現在位置・向きと、trueBallPosition
	// (ボールの本当の現在位置)、ownGoalPosition(このボットが守る側のゴールの
	// 中心位置)から、このフレームでボットが入力するCarInputを計算する。難易度
	// パラメータ(反応遅延・判断間隔・予測誤差・実行精度)と、守備的な位置取りの
	// 判断はすべてこの中で行われる。
	CarInput Update(const Car& botCar, const Vector3& trueBallPosition, const Vector3& ownGoalPosition, float deltaSeconds);

	void DrawTuningUI();

	// 調整値(難易度と各ノブ)だけを other からコピーする。2v2・3v3でスロットごとにBotAIを持つとき、調整画面・保存の値を全員にそろえるために使う。
	// 内部状態(乱数・ボール位置の履歴・判断のタイマー)はコピーしない。AIの動きの計算は変えない。
	void CopyTuningFrom(const BotAI& other);

	// 詰まりの回復(2026-11-18)。速度の大きさが kStallSpeed 未満のままスロットル全開が一定時間(ボットごとにばらつく)続いたら、短い時間だけスロットル-1で下がる。
	// 目標の選び方・守備の判断・通常の走行の式は変えない。ばらつきは m_rng から決める。ただしノイズを切っているとき(AimErrorRadius==0 かつ ExecutionNoise==0。
	// テストの決定的な設定)は、乱数を使わず、スロット番号から決まる固定の値にする(スロットごとに値が違うので、2台が同時に下がる繰り返しにならない。決定性も保てる)。
	// SetSlotIndex は ArenaScene が車のスロット番号(0〜5)を渡す。
	void SetSlotIndex(int slot) { if (slot != m_slotIndex) { m_slotIndex = slot; m_stallThreshold = -1.0f; } }
	// 試合が止まっている間(キックオフのカウントダウン・ゴール演出など)に ArenaScene が呼ぶ。詰まりの検知のタイマーと、下がっている途中の状態を空にする。
	void NotifyMatchPaused() { m_stallTimer = 0.0f; m_reverseRemaining = 0.0f; }
	// キックオフ(RESET_MATCH を含む)と、トレーニングの置き直し(R のリセット・ゴール演出の後)で ArenaScene が呼ぶ(2026-12-11)。
	// 新しいボットの途中の状態(状態・タイマー・ジャンプ・守る位置・パッド・計測の途中の記録)を戻す。計測の数・乱数・調整値・反応の遅れの記録は残す。
	// 今のボットと共用の値(狙う点・判断のタイマー・運転の記憶)は、新しいボットが動いているときだけ戻す(今のボットの動きを変えないため)。
	void ResetForKickoff();

	// 検証用(RPC GET_MATCH / GET_BOT_RECOVERY)。AIの動きには影響しない。
	int GetRecoveryCount() const { return m_recoveryCount; }
	const std::vector<Vector3>& GetRecoveryPositions() const { return m_recoveryPositions; }

	// Read-only getters for verification (RPC GET_MATCH). They do not affect the AI.
	int GetDifficultyIndex() const { return static_cast<int>(m_difficulty); }
	float GetReactionDelaySeconds() const { return m_reactionDelaySeconds; }
	float GetAimErrorRadius() const { return m_aimErrorRadius; }

private:
	// NOTE: プリセットを選ぶと、対応する4つの難易度パラメータをまとめて書き換える。
	// Customは「現在の値をそのまま維持する」ことを意味し、スライダーを個別に
	// 動かした時にも自動的にこれへ切り替わる(DrawTuningUI参照)。
	void ApplyPreset(Difficulty difficulty);

	// 反応遅延の実装用: ボール位置の履歴を保持し、m_reactionDelaySeconds秒前の
	// 位置を線形補間して返す。
	struct BallSample { float time; Vector3 position; };
	Vector3 GetDelayedBallPosition(const Vector3& trueBallPosition);

	std::deque<BallSample> m_ballHistory;
	float m_elapsedTime = 0.0f;

	// --- 詰まりの回復 ---
	static constexpr float kStallSpeed = 1.0f;			// 速度の大きさ(3D。壁・天井を走るときも使えるよう水平成分にしない)がこれ未満なら「動いていない」[m/s]
	static constexpr float kStallDetectMin = 0.8f;		// 検知までの時間の範囲[秒]
	static constexpr float kStallDetectMax = 1.4f;
	static constexpr float kReverseMin = 0.4f;			// 下がる時間の範囲[秒]
	static constexpr float kReverseMax = 0.9f;
	void DrawStallParams(float& detect, float& reverse);	// ばらつきを決める(m_rng、またはノイズ0のときはスロットル番号から決まる固定値)
	// 詰まりの回復の本体(2026-12に Update の末尾から切り出した。中身・順番は同じ)。今のボットと新しいボットの両方が、出来上がった入力の最後に呼ぶ。
	void ApplyStallRecovery(const Car& botCar, const Vector3& carPos, float deltaSeconds, CarInput& input);

	// 頭脳ごとの本体。Update が ActiveBrain() で振り分ける。
	CarInput UpdateClassic(const Car& botCar, const Vector3& trueBallPosition, const Vector3& ownGoalPosition, float deltaSeconds);
	CarInput UpdateStateMachine(const Car& botCar, const Vector3& trueBallPosition, const Vector3& ownGoalPosition, float deltaSeconds);
	Brain m_lastBrain = kDefaultBrain;
	BotDrive::DriveMemory m_driveMemory;
	BotDrive::DriveDebug m_driveDebug;
	Vector3 m_lastDriveTarget{};

	// ---- 段階B: ステートマシンの状態(BotAI.cpp の BotState の派生が読み書きする) ----
	friend struct BotStateAccess;
	CarInput UpdateBrainStateMachine(const Car& botCar, const Vector3& ownGoalPosition, float deltaSeconds);
	void ResetStateMachineState();	// 新しいボットだけが使う状態を戻す(ResetForKickoff と頭脳の切り替えが呼ぶ)
	void ChangeState(StateId next, Reason reason, float value, const struct BotContext& ctx);
	StateId ProposeState(const struct BotContext& ctx, Reason& reason, float& value) const;
	bool FlipAllowed(const struct BotContext& ctx, const BotTeamCoordinator::CarPlan& plan, float oppBest) const;	// 段階E2: このフレームにフリップで打つに入るか
	const BotWorldView* m_world = nullptr;
	const BotTeamCoordinator* m_team = nullptr;
	int m_teamIndex = 0;
	int m_mySlot = 0;
	StateId m_state = StateId::None;
	float m_stateSeconds = 0.0f;
	Reason m_reason = Reason::None;
	float m_reasonValue = 0.0f;
	float m_reasonAge = 0.0f;
	float m_notDrivingSeconds = 0.0f;
	Vector3 m_defendPoint{};			// なめらかに追った守る位置(表示・RPC にも使う)
	bool m_defendSmoothValid = false;
	Vector3 m_loiterCenter{};			// 周回の円の中心
	bool m_loitering = false;			// 円を回っている(着く前は円へ向かう)
	int m_loiterSide = 0;				// 円の向きを決める「フィールドの中央側」の符号(0=まだ決めていない)
	int m_padTarget = -1;
	float m_padBoostAtEnter = 0.0f;
	bool m_classicAttack = true;
	bool m_classicDecided = false;
	SmStats m_smStats;
	// 調整値(Bot.ini の新しい項目。DrawTuningUI のツリー StateMachine。CopyTuningFrom でそろえる)
	BotSmParams m_sm;
	bool m_inChallenge = false;
	bool m_jumpPressed = false;		// ジャンプで迎撃: もう跳んだ
	int m_jumpFrames = 0;			// 押してからのフレーム数
	float m_jumpSincePress = 0.0f;
	float m_jumpCooldown = 0.0f;
	float m_jumpTouchWindow = 0.0f;
	bool m_jumpTouched = false;
	bool m_challengeTouched = false;
	AimView m_aimView;				// 段階E1: 追うの当て方(判断の間隔ごとに決め、毎フレーム経由点を取り直す)
	int m_flipFrames = 0;			// 段階E2: フリップで打つ。1回目を押したフレームを1として数える(0=その状態でない)
	float m_flipSince = 0.0f;		// 1回目を押してからの秒
	int m_flipAimMode = 0;			// 入ったときの当て方(1=シュート、2=クリア。計測用)
	float m_flipTouchWindow = 0.0f;	// 計測用: これが正の間に初めて触れたらフリップで触れたと数える
	bool m_flipTouched = false;
	WallView m_wallView;			// 段階「壁」
	bool m_rotateReached = false;	// 段階G: 下がるの目標に着いた(係が下がるをやめるまで覚える)
	Vector3 m_rotateTarget{};
	int m_rotatePad = -1;
	int m_kickoffFlipFrames = 0;	// 段階F: キックオフのフリップの途中のフレーム(0=していない)
	bool m_kickoffFlipDone = false;	// このキックオフでフリップをした
	float m_wallRecent = 0.0f;		// 計測用: 壁で打つを抜けてからの残り(0.5秒から減る)
	float m_wallCooldown = 0.0f;	// 壁から降りた後、これが正の間は壁で打つに入らない
	int m_hitSpeedPending = 0;		// 計測用: 次の NoteHitSpeed をどちらに足すか(1=フリップ、2=追う、0=足さない)
	bool m_saveOpen = false;		// 段階D2(計測用): セーブに入ってから、止めたか失点したかがまだ決まっていない
	float m_saveWindow = 0.0f;		// 止めたとみなすまでの残りの秒
	mutable float m_padCheckCooldown = 0.0f;	// ブースト取りの候補を探す間隔(パッド34個の到達時間を毎フレームは計算しない)
	int m_slotIndex = 0;
	float m_stallTimer = 0.0f;			// 走行できる状態で動いていない時間
	float m_stallThreshold = -1.0f;		// 今回の検知までの時間(負なら未決定。使うときに決める)
	float m_reverseRemaining = 0.0f;		// 下がっている残り時間
	float m_reverseDuration = 0.0f;
	int m_recoveryCount = 0;
	std::vector<Vector3> m_recoveryPositions;	// 回復を始めた位置(検証用。最大256件)

	RandomEngine m_rng;

	Difficulty m_difficulty = Difficulty::Pro;

	// --- 難易度パラメータ(ApplyPresetのコメント、および各フィールドの説明を参照) ---
	float m_reactionDelaySeconds = 0.2f;
	float m_decisionIntervalSeconds = 0.15f;
	float m_aimErrorRadius = 1.0f;
	float m_executionNoise = 0.1f;

	// 判断間隔ごとに決める「狙う地点」。次の判断タイミングまではこれを使い続ける。
	float m_decisionTimer = 0.0f;
	Vector3 m_lastAimPoint{};
	bool m_hasAimPoint = false;

	// --- v1から引き継いだ操作パラメータ ---
	// ボール方向に対する車の右方向成分(-1〜1)を、この倍率でそのままステアリング値
	// (-1〜1にクランプ)として使う。大きいほど鋭く曲がろうとする。
	float m_steerGain = 3.0f;

	// この距離より遠く、かつ十分ボールの方向を向いている(m_boostAlignmentThreshold
	// 以上)場合にブーストを使う、という単純なヒューリスティック。
	float m_boostDistanceThreshold = 8.0f;

	// ボール方向への正対度合い(車の前方ベクトルとボール方向の内積。1.0で完全に正対)。
	// これ以上のときだけブーストを使う。
	float m_boostAlignmentThreshold = 0.9f;

	// --- 守備的判断のパラメータ ---
	// 守備状態と判定された場合、自陣ゴールからこれだけ離れた(ボール方向への)地点を
	// 目標にする。0にするとゴールの真ん前で待ち構える形になる。
	float m_defensivePositionDistance = 6.0f;
};
