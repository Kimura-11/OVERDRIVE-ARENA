#pragma once
//==============================================================================
// ArenaScene.h
//
//   ゲーム本編のシーンです。Arena(競技場) + Car(車) + Ball(ボール) +
//   CameraChase(追従カメラ) + IPhysicsWorld(BulletPhysicsWorld) を
//   ひとつにまとめて初期化・更新・描画します。
//
//   SelectScene::update() から
//     SceneManager::SetCurrentScene("ArenaScene");
//   という文字列指定だけで呼び出されます(system/SceneClassFactory.h の
//   REGISTER_CLASS マクロによって、この文字列とクラスが紐付けられています)。
//   init()はGameModeState(GameMode.h。SelectSceneが選択結果を書き込む)を読み、
//   モードによって挙動を分ける:
//     ・GameMode::VsBot(ボット戦): ボットAIを有効化し、通常の試合ループ
//       (得点・試合時間・キックオフ)で進行する。ゴールしてもこのシーンからは
//       抜けず、得点(MatchState)を加算してその場でキックオフに戻る
//       (StartKickoff())。試合時間(MatchState)が0になった時点で初めて
//       ResultSceneへ遷移する。
//     ・GameMode::Training(トレーニング): ボットは無効化され、試合ループ
//       (MatchState・キックオフのカウントダウン・ゴール演出)は一切動作しない。
//       ゴールしても即座に位置をリセットするだけで、得点も試合時間も存在しない。
//       Escキーでいつでも直接SelectSceneへ戻れる(他に終了させる手段が無いため)。
//   シーン遷移ループは
//   TitleScene → SelectScene → ArenaScene → (ボット戦のみ)ResultScene → TitleScene
//   → ...(トレーニングはEscでSelectSceneへ)と繰り返します。
//==============================================================================
#include <array>
#include <functional>
#include <memory>
#include <vector>
#include <optional>
#include "../system/IScene.h"
#include "../system/camera.h"
#include "../camera/CameraChase.h"
#include "../camera/CameraSettings.h"
#include "../camera/SpectateCameraRig.h"
#include "../physics/IPhysicsWorld.h"
#include "../gameplay/Car.h"
#include "../gameplay/Ball.h"
#include "../gameplay/BallGoalLine.h"
#include "../gameplay/Arena.h"
#include "../gameplay/ArenaBackdrop.h"
#include "../gameplay/MatchState.h"
#include "../gameplay/BallTouchHistory.h"
#include "../gameplay/GoalEffect.h"
#include "../gameplay/GoalReplay.h"
#include "../gameplay/BotAI.h"
#include "../gameplay/DirectorCamera.h"
#include "../gameplay/AutoCamera.h"
#include "../gameplay/GameMode.h"
#include "../gameplay/KickoffLayout.h"
#include "../gameplay/BoostPads.h"
#include "../gameplay/GoalPostHit.h"
#include "../gameplay/GameEvents.h"
#include "../system/InputBindings.h"
#include "../system/InputBindingStore.h"
#include "../menu/PauseMenu.h"
#include "../hud/IHudElement.h"
#include "LoadingScreen.h"
#include <string>

// NOTE(追加): ヘッドレスRPC(DebugRpcServer)の`GET_STATE`コマンド向け。車・ボール・試合状態を
// 1回にまとめて取得するためのスナップショット(ArenaScene::GetStateSnapshot()参照)。
struct ArenaStateSnapshot {
	Vector3 carPosition;
	Vector3 carVelocity;
	float carYaw = 0.0f;
	CarDebugInfo carDebugInfo;

	Vector3 ballPosition;
	Vector3 ballVelocity;
	Quaternion ballRotation;
	Vector3 ballAngularVelocity;

	int homeScore = 0;
	int awayScore = 0;
	float remainingSeconds = 0.0f;
	bool kickoffActive = false;
	bool goalCelebrationActive = false;

	bool botEnabled = false;
	Vector3 botCarPosition;

	Vector3 cameraPosition;	// チェイスカメラの現在位置(ヘッドレス検証用)
	Vector3 cameraLookat;
	Vector3 cameraUp;
	float cameraInsideSwing = 0.0f;
	float cameraBallHold = 0.0f;	// ボールカムの向きの保持の重み(車とボールの位置から。検証用)

	// NOTE(追加・実機確認「車がポストに当たる」対応): 物理的な衝突ではなく、
	// Arena::IsTouchingGoalPost()による純粋な距離判定の結果(update()で毎フレーム更新)。
	// 車・ボールの位置や速度には一切影響しない、診断・将来のゲームプレイ演出用の情報。
	bool carTouchingGoalPost = false;
	bool ballTouchingGoalPost = false;

	// NOTE(追加・実機調査「HitImpulseMultiplier=1.0で全然飛ばない原因」診断用): 直近の
	// Ball::ApplyCarHit()が計算したrelSpeed/speedFactor/impulseMagnitude/bulletDeltaV/
	// additionalDeltaV等一式(Ball.hのCarHitDebugInfo参照)を、ヘッドレスRPC(GET_STATE)
	// からも読めるようにする(今まではImGuiのみで、ヘッドレス環境から数値を直接確認
	// できなかった)。
	CarHitDebugInfo carHitDebugInfo;

	// 無限ブーストか(Car::IsUnlimitedBoost。GET_STATEのcar_boost_unlimited、SET_BOOSTの省略時の既定)。
	bool carBoostUnlimited = false;
	// 無限ブーストの扱い(検証用。GET_STATEのcar_boost_force_finite/car_boost_override/bot_boost/bot_boost_unlimited)。
	// forceFinite=ボット戦で有限に強制しているか、override=SET_BOOSTの上書き(-1=なし/0=有限/1=無限)。ボットが居ないときbotBoostAmount=-1。
	bool carBoostForceFinite = false;
	int carBoostOverride = -1;
	float botBoostAmount = -1.0f;
	bool botBoostUnlimited = false;
	// ブーストの最低持続時間の診断(検証用。GET_STATEのcar_boost_thrust/_hold/_btn/_time/bot_boost_thrust/_btn。tests/headless/boost_min_time.ps1が使う)。
	// thrust=推力がかかったか(持続中を含む)、hold=ボタンを押していて燃料がある、btn=ボタン、time=連続した持続の経過秒。
	bool carBoostThrust = false;
	bool carBoostHold = false;
	bool carBoostButton = false;
	float carBoostingTime = 0.0f;
	bool botBoostThrust = false;
	bool botBoostButton = false;
	// 後退中のステアの向きの診断(ボット): 前進速度[m/s](符号つき。ボット不在は0)と、前フレームにステア指令へ掛けた向き係数。
	float botCarForwardSpeed = 0.0f;
	float botSteerDirection = 1.0f;

	// ブーストエフェクト(effects/defs/BoostEffect)の状態(検証用。GET_STATEの末尾のfx_*)。
	// エフェクトは描画側で遅延生成されるので、ヘッドレスでは常にfxReady=false・粒子0。
	bool fxReady = false;
	int fxParticles = 0;
	float fxCpuMs = 0.0f;	// 計測(Effectの「Profile」)がONの時だけ値が入る
	float fxGpuMs = 0.0f;
	// 超音速の筋の判定(ON/OFF)と強さ(0〜1)。0=プレイヤー、1=ボット。ヘッドレスでは常に0。
	bool fxSsGate = false;
	float fxSsEnv = 0.0f;
	bool fxSsGate1 = false;
	float fxSsEnv1 = 0.0f;

	// ボール方向の矢印(gameplay/BallArrow)の状態(検証用。GET_STATEの末尾のarrow_*)。ヘッドレスでは常に0。
	bool arrowVisible = false;
	Vector3 arrowPos;			// 矢印の中心
	Vector3 arrowDir;			// 矢印の向き(単位ベクトル)
	Vector3 arrowCenter;		// 球の中心
	float arrowLength = 0.0f;
	Vector3 arrowRootLocal;	// 根元(車のローカル座標。X右・Y上・Z前)
	Vector3 arrowTipLocal;	// 先端(同上)
	float arrowRootPen = 0.0f;	// 根元がアリーナの面を越えた量[m](0=越えていない)
	float arrowTipPen = 0.0f;	// 先端(同上)

	// ポーズ画面の状態(検証用。GET_STATEのpause_*)。
	bool pauseOpen = false;
	std::string pausePage = "none";	// 開いているページのid(root / confirm。閉じていればnone)
	int pauseCursor = 0;
	int pauseDepth = 0;
	int pauseTab = 0;				// 設定の枠のタブの番号(開いていなければ0)
	int pauseCell = 0;				// 設定の枠の「操作」タブで、選ばれているセル(0=キーボード、1=Xbox)
	int pauseCapture = -1;			// キーの割り当て待ちのセル(-1=待ちでない)
	int pauseScroll = 0;			// 「操作」タブのスクロール(いちばん上に見える行)
	int pauseHoverTab = -1;			// マウスが乗っている設定の枠のタブ(-1=無い)
	float camCfg[6] = { 0, 0, 0, 0, 0, 0 };	// 今のカメラの設定値(fov[度]・距離[m]・高さ[m]・角度[度]・追従の固さ・見回しの速さ。設定画面の反映の検証用。GET_STATEのcamera_cfg)
	int trainingResetCount = 0;		// トレーニングのリセット(R / Back / RESET_TRAINING)で実際にリセットした累計回数
	bool pauseInputLatch = false;	// 再開後、押していたボタンが離されるまで車の入力を止めている間
};

// 試合に出ている車1台分の読み取り専用の写し(RPC GET_MATCHと検証用)。スロットは「青チーム全員 → オレンジチーム全員」の順
// (VS ボット設定のメンバー表・リザルトの表の並びと同じ)。プレイではスロット0が人が操作する「あなた」、観戦ではスロット0もボット。
struct ArenaMatchCarSnapshot {
	int slot = 0;
	int team = 0;				// 0=青、1=オレンジ
	bool human = false;			// 人の入力で動いている車か(観戦では常にfalse)
	Vector3 position;
	float yaw = 0.0f;
	Vector3 forward;			// 車の前方向(水平に限らない真の前方向)
	int spot = -1;				// 今のキックオフで使った5か所の番号(Legacy・トレーニングは-1)
	CarInput input;				// 直近のフレームで車へ渡した最終の入力(アシスト適用後)
	bool assistRan = false;		// 直近のフレームでアシストの連鎖が動いたか
	int aiDifficulty = -1;		// this slot's BotAI difficulty index (0=Rookie,1=Pro,2=All-Star,3=Custom)
	float aiReactionDelay = 0.0f;	// this slot's BotAI ReactionDelaySeconds (verifies the tuning sync)
	float aiAimError = 0.0f;	// this slot's BotAI AimErrorRadius
	int assistBucket = -1;		// アシストの区分(0=人の車、1=ボットの区分、-1=どちらでもない)
	int recoveryCount = 0;		// このスロットのBotAIが詰まりの回復を始めた回数(検証用。ボットの車でない人の車は0)
	std::vector<Vector3> recoveryPositions;	// その回復を始めた位置(最大256件)
};

struct ArenaMatchSnapshot {
	int carCount = 0;
	int teamSize = 1;
	bool spectate = false;
	bool training = false;
	int kickoffEffective = 0;	// 今の配置方式(1=Legacy、2=Random)
	std::vector<ArenaMatchCarSnapshot> cars;
};

// 観戦カメラの読み取り専用の写し(RPC GET_SPECTATE_CAMと検証用)。観戦でなければ spectate=false で他は既定値。
// 2026-12-15 に作り直した(種類・映しているもの・ディレクターの状態)。
struct ArenaSpectateCamSnapshot {
	bool spectate = false;
	int state = 0;				// HUD へ渡す値: 0=観戦ではない、1=車を映している(追う車・寄りの絵・特定のボット)、2=車でない絵(ディレクターの真上の絵)
	int mode = 0;				// 種類: 1=ディレクター、2=オートカム、3=特定のボット
	int selected = -1;			// 一列の並びで選んでいる番号(0〜台数-1=ボット、台数=ディレクター、台数+1=オートカム)
	int entryCount = 0;			// 並びの数(台数+2)
	int memoryMode = 0;			// 試合をまたいで覚えている種類(1〜3)と、ボットならそのスロット・チーム
	int memorySlot = -1;
	int memoryTeam = -1;
	int view = 0;				// 映しているもの: 1=追う車のボールカメラ、2=寄りの絵、3=真上の絵
	int followSlot = -1;		// 今映っている車のスロット(真上の絵・観戦でなければ-1)
	int followTeam = -1;
	int followNumber = 0;		// 「ボット N」の N(真上の絵・観戦でなければ0)
	int chaseSlot = 0;			// CameraChase が追っている車(真上の絵・寄りの絵のあいだも下で追う車)
	unsigned serial = 0;		// HUD へ渡す番号(映しているものが変わるたびに増える)
	unsigned rigSerial = 0;		// 種類か追う車が変わるたびに増える番号
	int cameraMode = 0;			// CameraChase のモード(0=CarCam、1=BallCam)
	bool arrowEligible = false;	// ボール方向の矢印を出す条件か(通常のプレイと同じ規則: カーカムのときだけ。観戦では常に偽)
	float boostAmount = 0.0f;
	float boostCapacity = 100.0f;
	bool boostVisible = true;
	Vector3 listenerOverrideCarPos;	// 音の聞き手に渡している「自分の車」の位置(真上の絵ではカメラの位置)
	int localSlot = -1;			// GameEvents の「自分」のスロット
	bool poseOverride = false;	// ディレクターの自由な位置のカメラ(寄りの絵・真上の絵)を使っているか
	int cutCount = 0;			// CameraChase のカットの回数
	float modeBlend = 1.0f;		// CameraChase の従来の直線補間の進み具合(1=補間していない。観戦の切り替えはカットなので常に1のはず)
	Vector3 cameraPos;
	Vector3 cameraLook;
	float cameraFov = 0.0f;
	Vector3 ballPos;
	// ディレクターの状態(読み取りだけ)
	const char* dirPhase = "none";
	int dirFollow = -1;
	int dirShotCar = -1;
	int dirShots = 0;
	int dirOverviews = 0;
	int dirSwitches = 0;
	float dirHold = 0.0f;
	float dirOverviewTime = 0.0f;
	const char* dirReason = "none";
	int dirBest = -1;
	double dirClock = 0.0;
	uint32_t dirSeed = 0;
	// オートカムの状態(読み取りだけ。2026-12-15、段階2)
	const char* acPhase = "none";
	int acStation = -1;
	Vector3 acStationPos;		// 今の置き場所の位置(レールを含む)
	float acRail = 0.0f;		// 今の置き場所のレールのずれ[m](角寄りは0)
	float acHold = 0.0f;
	float acOccluded = 0.0f;
	float acDistance = 0.0f;
	float acLookDown = 0.0f;
	bool acInRange = false;
	bool acVisible = false;
	float acFov = 0.0f;
	Vector3 acLook;
	int acCuts = 0;
	int acStationCuts = 0;
	int acGoalShots = 0;
	int acGoalSlot = -1;
	int acShown = -1;
	int acEvaluations = 0;
	const char* acReason = "none";
	bool acPoseActive = false;
	Vector3 acOutPos;			// オートカムの出力の位置・注視点・視野角(ディレクターのあいだも下で動いている値)
	Vector3 acOutLook;
	float acOutFov = 0.0f;
};

class ArenaScene : public IScene {
public:
	void init() override;
	void update(uint64_t deltaMicroseconds) override;
	void draw(uint64_t deltaMicroseconds) override;
	void dispose() override;

	// NOTE(追加): ヘッドレスRPC(DebugRpcServer)からのテスト用フック。実デバイス(キーボード/
	// コントローラー)からの入力の代わりに、外部から与えたCarInputをそのままプレイヤーの車へ
	// 適用させる(update()内の入力収集ブロック参照)。設定されている間は実デバイスのポーリング
	// 結果を一切使わない。ClearExternalCarInput()を呼ぶまで有効。
	void SetExternalCarInput(const CarInput& input) { m_externalCarInputOverride = input; }
	void ClearExternalCarInput() { m_externalCarInputOverride.reset(); }
	bool IsExternalCarInputActive() const { return m_externalCarInputOverride.has_value(); }

	// NOTE(追加): ヘッドレスRPCの`GET_STATE`コマンド向け。
	ArenaStateSnapshot GetStateSnapshot() const;

	// 観戦カメラ(2026-12-15 に作り直した。段階3で一列の並びの形にした)。GetSpectateCameraSnapshot は読み取りだけ。
	// DebugSpectateCamera は本物の入力(ReadSpectateCameraInput)と RPC SET_SPECTATE_CAM が通る入口:
	//   mode=1(ディレクター)/2(オートカム)/3(特定のボット)。-1は変えない。followSlot=特定のボットを追うカメラで追うボット(-1は変えない)。
	//   press=0なし/1=LB(並びの前)/2=RB(並びの次)/100+k=数字キー k(並びの k 番目を直接選ぶ。並びに無ければ何もしない)。
	//   remember=真なら、選んだものを試合をまたいで覚える(本物の入力と RPC の press= だけ。RPC の mode= / follow= はテストの道具なので覚えない)。
	//   観戦でなければ false。
	ArenaSpectateCamSnapshot GetSpectateCameraSnapshot() const;
	bool DebugSpectateCamera(int mode, int followSlot, int press, bool remember);
	// 観戦のカメラを選ぶキー(DirectInput のキーコード)→ 並びの番号(1〜9)。文字の段の 1〜9 とテンキーの 1〜9 が同じ番号(2026-12-15、段階3の承認のとき)。
	// それ以外のキーは 0。本物の入力(ReadSpectateCameraInput)と RPC の SET_SPECTATE_CAM dik= が同じ表を使う。
	static int SpectateDigitOfKey(int dik);
	// 試合をまたいで覚えている観戦のカメラ(プロセスの間だけ。保存しない)。RPC SET_SPECTATE_CAM forget=1 が忘れる(次の試合はディレクター)。
	struct SpectateMemory { int mode = 1; int slot = -1; int team = -1; };
	static void ForgetSpectateMemory() { s_specMemory = SpectateMemory{}; }
	static SpectateMemory GetSpectateMemory() { return s_specMemory; }
	// RPC SET_SPECTATE_CAM seed= 向け: 観戦のディレクターの乱数の種(seed<0 で起動ごとの乱数へ戻す)。プロセスの間だけ覚え、次の試合の init でも使う。
	// 観戦の試合の中で呼ぶと、ディレクターをその種で始め直す。
	static void SetSpectateDirectorSeedOverride(int64_t seed) { s_specDirectorSeedOverride = seed; }
	static int64_t SpectateDirectorSeedOverride() { return s_specDirectorSeedOverride; }
	void RestartSpectateDirector();
	// RPC SET_CAMERA_LOOK 向け(テスト用の恒久の口。2026-12-02)。通常の見回し(観戦のボール単独の公転以外)へ、右スティックとマウスを注入する。
	// stickX/Y=右スティックの生の値(-1〜1。上が正。0にするまで保持。Xbox と同じデッドゾーン・速さを通す)、mouseX/Y=マウスの移動量[ピクセル](次の更新で1回だけ使う)。-1000の値は「変えない」。
	void DebugCameraLook(float stickX, float stickY, float mouseX, float mouseY);
	float DebugInjectedCameraLookStickX() const { return m_injectedCamLookStickX; }
	float DebugInjectedCameraLookStickY() const { return m_injectedCamLookStickY; }

	// RPC GET_MATCH 向け(読み取りだけ)。全ての車のチーム・操作の主・位置・向き・直近の入力・アシストの区分。
	ArenaMatchSnapshot GetMatchSnapshot() const;

	// ボールの接触履歴と得点者の記録(2026-11-19、⑧。読み取りだけ。リプレイ・⑦・SHOTS/SAVES・RPC GET_GOALS・仮のウインドウが読む)。
	// 履歴はキックオフ(トレーニングはゴール・Rのリセット)で消える。最後のゴールの記録は、このアリーナを出るまで残る(トレーニングも)。
	// 個人のGOALS・試合中の全ゴールの記録は MatchState(ボット戦だけ)。
	const BallTouchHistory& GetTouchHistory() const { return m_touchHistory; }
	const GoalRecord* GetLastGoalRecord() const { return m_hasLastGoal ? &m_lastGoal : nullptr; }
	int GetGoalCount() const { return m_goalCount; }
	// ブーストパッド(2026-11-28)。RPC GET_BOOST_PADS / SET_BOOST_PADS 向け(検証用)。
	const BoostPads::Field& GetBoostPads() const { return m_boostPads; }
	void DebugResetBoostPads() { m_boostPads.Reset(); }
	// Goal frame hits (2026-12-01, gameplay/GoalPostHit). Read-only for RPC GET_GOAL_POST.
	const GoalPostHit::Detector& GetGoalPostDetector() const { return m_goalPostDetector; }
	bool DebugSetCarBoost(int slot, float amount) { if (slot < 0 || slot >= m_carCount) return false; CarAt(slot).SetBoostAmount(amount); return true; }
	std::string BoostPadsRpcText() const;
	// ボールの読み取り(RPC GET_BALL_MARKER 向け。2026-11-29。検証用。読み取りだけ)。
	const Ball& GetBall() const { return m_ball; }
	// ボールのゴールラインの面で切った灰色の表示(2026-12-07。gameplay/BallGoalLine)が使う面と開口部。
	// 面の z は CheckGoalAndRespawn と同じ式(Arena::FieldDepth * 0.5f)。draw が毎フレーム BallGoalLine::SetPlane へ渡し、RPC GET_BALL_GOALLINE も読む。
	BallGoalLine::Plane MakeBallGoalPlane() const;
	// RPC GET_GOAL_BLAST 向け(読み取りだけ。2026-11-20)。ボールが物理ワールドに入っているか・衝突のグループ/マスク/フラグ/印/休止の状態、
	// 爆風の回数・中心・車ごとの加えた速度の変化と今の速度・角速度、ゴール演出・キックオフの状態。key=value の並び。
	std::string GoalBlastRpcText() const;
	// RPC GET_BOT_DRIVE 向け(読み取りだけ。2026-12、新しいボットの段階A)。スロットの車の頭脳・操作の段の値と、今の目標への到達時間の見積もり(2通り)。
	std::string BotDriveRpcText(int slot) const;
	// RPC GET_BOT_STATE / GET_BOT_STATS 向け(読み取りだけ。2026-12、新しいボットの段階B)。
	std::string BotStateRpcText(int slot) const;
	std::string BotStatsRpcText() const;
	const BotTeamCoordinator& GetBotTeam() const { return m_botTeam; }	// stage G: the influence map RPC (read only)
	// Debug ビルドだけ: ボットの頭上の状態名・迎撃点・戻る位置・パッドの表示(gameplay/BotDebugOverlay)。
	void DrawBotDebugOverlay() const;
	// ゴール後のリプレイ(⑧。2026-11-23)。RPC GET_REPLAY 向け(読み取りだけ。key=value の並び)と、SET_REPLAY 向け(検証用)。
	// IsReplayActive / GetReplayFrame は⑦(表示・暗転)・④(カメラ)が読める値: 再生中か、今描いている値(記録から補間した全車とボールの位置・向き)。
	std::string ReplayRpcText() const;
	// カメラが見ている車のスロット(演出へ渡す情報。EffectFrameState::focusSlot。2026-11-26)。リプレイ中は追っている車、観戦でボールだけを追っているときは -1、
	// 観戦で車を追っているときはそのボット、それ以外は自分の車(0)。fault は検証用(RPC GET_EFFECT_FOCUS の fault=。0=なし、1=リプレイを見ない、2=ボール単独を見ない)で、
	// ゲームの経路では常に0。EffectFocusRpcText は RPC 向け(読み取りだけ。key=value の並び)。
	int EffectFocusSlot(int fault = 0) const;
	std::string EffectFocusRpcText(int fault) const;
	void DebugSetReplay(int enabledOverride, bool skip, int held);	// enabledOverride: -2=変えない、-1=auto、0/1。held: -1=変えない
	bool IsReplayActive() const { return m_replayActive; }
	const GoalReplay::Frame& GetReplayFrame() const { return m_replayCurrent; }
	const GoalReplay::Recorder& GetReplayRecorder() const { return m_replay; }
	// 記録の表示名(日本語。「あなた」「ボット N」。メンバー表・リザルトと同じ規則)と、RPC用のASCIIの名前(you / bot1 ...)。
	std::string SlotDisplayName(int slot) const;
	std::string SlotRpcName(int slot) const;
	// 直近のゴールを日本語1行にまとめる(仮のウインドウ用。例:「ボット 2 のゴール」「オウンゴール」)。
	std::string GoalSummaryText(const GoalRecord& record) const;
#ifdef _DEBUG
	// Debugビルドだけ: ゴールのたびに得点者と直近の接触履歴をログへ出す(ASCIIだけ)。
	void LogGoalRecord(const GoalRecord& record) const;
#endif

	// HUD(hud/HudSystem)へ渡す読み取り専用の写し。drawと、RPC GET_SCOREBOARDが同じ値を使う。
	// トレーニングはMatchStateを読まず、matchActive=false・得点0・時間0にする(MatchStateは更新もリセットもされず、前回の値が残るため)。
	HudSnapshot MakeHudSnapshot() const;
	// ボールを描くときの位置と、描くか(リプレイ中は記録の値、それ以外は物理の値と「物理の世界にいるか」)。ボールの輪郭の判定と HUD が使う。読み取りだけ。
	bool BallDrawState(Vector3& outPosition) const
	{
		outPosition = m_replayActive ? m_replayCurrent.ball.position : m_ball.GetPosition();
		return m_replayActive ? m_replayCurrent.ball.visible : m_ball.IsInWorld();
	}

	// NOTE(追加): ヘッドレスRPCの`RESET_MATCH`コマンド向け。MatchState::StartNewMatch()と
	// StartKickoff()(private)をまとめて呼ぶ。
	void DebugResetMatch();

	// --- 試合時間0秒の扱いとオーバータイム(2026-12-06、⑧) -------------------------------------------
	// RPC SET_MATCH_CLOCK 向け(検証用)。remaining<0 は「変えない」。home/away は「その得点まで増やす」(-1=変えない。今より小さい値は ERR)。
	// 足した得点は、そのチームの先頭のスロット(青=0、オレンジ=チーム人数)の個人のGOALSにも足す(GOTO_SCENE home= と同じ、作った値)。
	// ボット戦でなければ偽(何も変えない)。
	bool DebugSetMatchClock(float remaining, int home, int away, std::string* error);
	// RPC GET_MATCH 向け(読み取りだけ): 0秒の終わりの判定に使った「ボールが床に触れた」の回数(ステップの数)と、最後の接触の位置・tick。
	int GetBallFloorTouchSteps() const { return m_ballFloorTouchSteps; }
	bool BallTouchedFloorLastStep() const { return m_ballFloorTouchedThisStep; }
	const Vector3& GetLastBallFloorTouchPoint() const { return m_lastBallFloorTouchPoint; }
	int GetOvertimeStartCount() const { return m_overtimeStartCount; }
	int GetFloorRawCount() const { return m_floorRawCount; }
	int GetFloorTouchByContact() const { return m_floorTouchByContact; }
	int GetFloorTouchByRay() const { return m_floorTouchByRay; }
	const BallFloorTouch& GetFloorRawLast() const { return m_floorRawLast; }

	// NOTE(追加): ヘッドレスRPCの`SET_TRANSFORM`コマンド向け。isCar=trueならCar::ResetTo、
	// falseならBall::ResetTo(yawRadiansは無視)を呼ぶ。
	// slot(既定0)は、2台目以降の車(ボット)を動かす検証用(得点者のテスト用。2026-11-19)。範囲外は何もしない。
	void DebugTeleport(bool isCar, const Vector3& position, float yawRadians, float pitchNoseUpRadians = 0.0f, float rollRadians = 0.0f, int slot = 0);
	// ヘッドレスRPCの`SET_VELOCITY`向け(車のみ)。slotの意味は DebugTeleport と同じ。
	void DebugSetCarVelocity(const Vector3& linearVelocity, const Vector3& angularVelocity, int slot = 0);
	// ヘッドレスRPCの`SET_BOTS_FROZEN`向け(検証用)。真の間、人が操作しない車(ボット)へ入力を与えない(AIを動かさない)。得点者のテストで、
	// 置いたボットがAIの操縦で動かないようにするため。既定は偽で、シーンに入るたびに偽に戻る。
	void DebugSetBotsFrozen(bool frozen) { m_debugBotsFrozen = frozen; }
	void DebugSetTrainingBot(bool enabled) { SetBotEnabled(enabled); }	// RPC SET_TRAINING_BOT(検証用。トレーニングのデバッグボットを出す/消す)
	void DebugSetBallVelocity(const Vector3& linearVelocity);
	void DebugSetHitParams(float multiplier) { m_ball.DebugSetHitParams(multiplier); }
	void DebugSetFlipParams(float duration, float maxAngularSpeed, float pitchLockExtraTime) { m_car.DebugSetFlipParams(duration, maxAngularSpeed, pitchLockExtraTime); }
	void DebugSetAutoRoll(int enabled, int requireThrottle, float damping, float torque) { m_car.DebugSetAutoRoll(enabled, requireThrottle, damping, torque); }
	// ヘッドレス/--rpcのRPC SET_BOOST向け(検証用。プレイヤー車のブースト残量と無限ブーストを設定する)。
	// amount: プレイヤー車の残量(0〜容量にクランプ)。unlimitedOverride: -1=上書きなし/0=有限/1=無限(プレイヤー車だけ。ボット戦の「有限に強制」より優先)。
	void DebugSetBoost(float amount, int unlimitedOverride) { m_car.DebugSetBoost(amount); m_car.DebugSetUnlimitedOverride(unlimitedOverride); }
	// 残量だけ設定し、無限ブーストの上書きは今のまま(SET_BOOSTでunlimited=を省略したとき)。
	void DebugSetBoostAmount(float amount) { m_car.DebugSetBoost(amount); }
	void DebugSetDriftCamera(float viewRateBoost, float basisRateBoost, float turnRateBoost) {
		if (viewRateBoost >= 0.0f) m_camera.SetDriftViewRateBoost(viewRateBoost);
		if (basisRateBoost >= 0.0f) m_camera.SetDriftBasisRateBoost(basisRateBoost);
		if (turnRateBoost >= 0.0f) m_camera.SetTurnRateBoost(turnRateBoost);
	}
	// ヘッドレスRPCの`SET_WALL_PROTO`向け(検証用。-1の項目は変更しない): 壁でカメラを外へ出す距離[m]、ガラスの片面描画、その巻き方向の反転。
	void DebugSetWallProto(float outside, int glassOneSided, int glassFlip) {
		if (outside >= 0.0f) m_camera.SetBallCamOutsideMargin(outside);
		if (glassOneSided >= 0) m_arena.GlassOneSided = (glassOneSided != 0);
		if (glassFlip >= 0) m_arena.GlassOneSidedFlip = (glassFlip != 0);
	}
	void DebugSetBallCam(float holdMinHeight, float deadZoneDeg, float headingGain, float viewLag, float viewCap, float viewMaxRate, float viewMaxAccel) { m_camera.DebugSetBallCam(holdMinHeight, deadZoneDeg, headingGain, viewLag, viewCap, viewMaxRate, viewMaxAccel); }
	void DebugSetPowerslideParams(float riseRate, float fallRate, float latDragRate, float handbrakeLatFactor) { m_car.DebugSetPowerslideParams(riseRate, fallRate, latDragRate, handbrakeLatFactor); }
	// ヘッドレスRPCの`SET_STEER_FF`向け(検証用)。カーブ先読みFFの切り替え。ボット戦ならボット車にも同じ値を設定する
	// (ボット車は保存済みのCar設定を使わないため、比較実験で両方を揃える)。
	void DebugSetSteerFF(int enabled, float lookAheadTime, float gain, float maxDistance, float lookAheadBodyWeight) {
		m_car.DebugSetSteerFF(enabled, lookAheadTime, gain, maxDistance, lookAheadBodyWeight);
		for (int s = 1; s < m_carCount; ++s) {
			m_bots[s - 1].DebugSetSteerFF(enabled, lookAheadTime, gain, maxDistance, lookAheadBodyWeight);
		}
	}
	// ヘッドレスRPCの`SET_CAMERA_MODE`向け。ball=trueならBallCam、falseならCarCam。
	// viaToggle=true(`via=toggle`)なら、プレイヤーのキー・ボタンと同じ ToggleMode(車を中心に回す切り替え)を通す(今のモードと違うときだけ)。
	// テスト(camera_switch.ps1)がプレイヤーの切り替えを再現するための恒久の口。既定は従来の SetMode(観戦・リプレイと同じ0.4秒の直線補間)。
	void DebugSetCameraMode(bool ball, bool viaToggle = false) {
		const CameraChase::Mode mode = ball ? CameraChase::Mode::BallCam : CameraChase::Mode::CarCam;
		if (viaToggle) {
			if (m_camera.GetMode() != mode) m_camera.ToggleMode();
		} else {
			m_camera.SetMode(mode);
		}
	}
	const CameraChase& DebugGetCamera() const { return m_camera; }	// RPC GET_CAMERA_SWITCH(切り替えの状態の読み取り)
	// NOTE(追加・設定の保存): ヘッドレスRPCの`SAVE_SETTINGS`/`LOAD_SETTINGS`コマンド向け(検証用)。
	// ImGuiの「保存」「保存値を読み込む」ボタンと同じ処理を呼ぶ。groupは
	// "Camera" "Car" "Ball" "Arena" "Bot" "Physics" "Match" "KeyBindings"。
	void DebugSaveSettings(const char* group) { SaveSettingGroup(group); }
	void DebugLoadSettings(const char* group) { LoadSettingGroup(group); }

	// NOTE(追加): ヘッドレスRPCの`GET_ARENA_PARAMS`コマンド向け。ArenaのCornerBevel/
	// FloorRampRadius等(いずれもArena.hでpublicなメンバー)を読み取るためだけの参照。
	const Arena& GetArena() const { return m_arena; }

	// シーンの寿命の確認用(RPC GET_SCENE。読み取りだけ)。今生きている ArenaScene の数と、その最大値(2つ同時に存在する瞬間=再入場の init 中に2になる)。
	// SceneManager は切り替え前のシーンの dispose() を呼ばず、同じ名前のシーンは新しい init() の後に壊れるため、再入場の瞬間は古い実体と新しい実体が重なる(CLAUDE.md 既知の問題(H))。
	static int AliveCount() { return LifeCounter::alive; }
	static int AlivePeak() { return LifeCounter::peak; }
	// このシーンの物理ワールドの剛体の数(ワールドが無い・Bulletでなければ -1)。
	int PhysicsBodyCount() const;

	// ポーズ画面(menu/PauseMenu)。ヘッドレスRPCの`SET_PAUSE`向け(検証用)。
	// on: 1=開く(Escと同じ)、0=音なしで閉じる、-1=変えない。menuCommand: 空でなければ、次の update で1フレーム分のメニュー操作として使う
	// (up / down / left / right / confirm / cancel / close。ヘッドレスは実デバイスを読まないので、メニューの操作はこれで試す)。不明な名前は false。
	bool DebugPause(int on, const std::string& menuCommand);
	// 次の update で、ポーズのメニューへ渡す入力(設定の行の操作のための、DebugPause より細かい指定。SET_PAUSE が使う)。
	void DebugSetPauseInput(const Menu::MenuInput& input) { m_debugMenuInput = input; }
	bool IsPaused() const { return m_pauseMenu.IsOpen(); }

	// 入場直後のロード画面の待ち(scene/LoadingScreen。2026-11-28)。メニューの決定からロード画面(LoadingScene)を通って入ったときだけ、
	// Hold(決定から LoadingScreen::kMinSeconds まで)→ FadeOut(黒へ)→ FadeIn(黒からアリーナへ)→ None と進む。ほかの入口は最初から None。
	LoadingScreen::Phase GetLoadPhase() const { return m_loadPhase; }

	// トレーニングのリセット(キーボードのR・XboxのBackと同じ内部処理。ヘッドレスRPCの`RESET_TRAINING`向け)。
	// 今リセットできる状態なら、次の update でリセットを1回行う要求を覚えて true(キーを押したのと同じ)。できないときは false を返し、
	// reason に理由(vsbot / paused / kickoff / goal / rebind)を入れる(何も起きない)。
	bool DebugRequestTrainingReset(std::string& reason);

	// --- タイトルの背景のボット戦(2026-12-13、段階④の①。gameplay/TitleBackdropMatch が持つ) ---------------------------
	// シーンの切り替えには使わない ArenaScene を、ボットだけの試合(観戦と同じ組み方)として作る入口。
	// 人数とモードは GameModeState を読まず、ここで渡す(ユーザーが選んだ置き場所を書き換えない)。印 m_titleBackdrop が立つと、
	// init・update・draw の約20か所で、共有のもの(MatchState・TuningWindows・HUD の登録・ポーズ・本物の入力・リプレイ・試合の乱数など)に触らない道を通る。
	// 印が立っていない(ふだんの試合)ときは、どの道も今までとまったく同じ。
	struct TitleBackdropConfig {
		int teamSize = 2;				// 1〜3
		uint32_t kickoffSeed = 0;		// キックオフの配置の乱数の種(背景専用。試合の Kickoff の乱数・SET_KICKOFF には触れない)
		uint32_t explosionSeed = 0;		// ゴール爆発の種類と形の乱数の種(背景専用。GoalExplosionStyle::Pick / NextSeed には触れない)
		float celebrationSeconds = 2.5f;	// 背景のゴールの後、キックオフへ戻るまで[秒](爆風は本物と同じ。ボットの入力はこの間0)
		bool startKickoffNow = true;	// false なら、StartTitleBackdropKickoff を呼ぶまで止めておく(作るだけ)
	};
	void InitAsTitleBackdrop(const TitleBackdropConfig& config);
	// 背景専用の片付け(ArenaScene::dispose は使わない: dispose は Sound::ResetScene と、メニューの背景と共有の GPU 資源まで解放するため)。
	// 物理世界・アリーナ・車・ボール・演出(EffectSystem)・HUD(HudSystem)だけを片付け、車の体とスロットの対応表を空にする。2回呼んでも安全。
	void ReleaseAsTitleBackdrop();
	bool IsTitleBackdrop() const { return m_titleBackdrop; }
	// 背景の試合を始める(ロゴが出た瞬間に TitleBackdropMatch が呼ぶ)。止めていた間は update が何も進めない。キックオフから始める。
	void StartTitleBackdropKickoff();
	bool TitleBackdropStarted() const { return m_titleBackdropStarted; }
	// 背景の試合の数(RPC GET_TITLE_BG。読み取りだけ)。
	int TitleBackdropGoals() const { return m_titleBackdropGoals; }
	int TitleBackdropKickoffs() const { return m_titleBackdropKickoffs; }
	// 直近の背景のゴールの出来事の値(GameEvents には積まない。段階③で TitleBackdropMatch が爆発の見た目を出すのに使う予定)。
	const GameEvents::Event& TitleBackdropLastGoal() const { return m_titleLastGoalEvent; }
	bool IsGoalCelebrationActive() const { return m_goalCelebrationActive; }
	bool IsKickoffActive() const { return m_kickoffActive; }
	// 段階④(ディレクターのカメラ)が読む予定の、車ごとのボールへの到達時間(新しいボットの係の値。読み取りだけ。無ければ負)。
	float BotChaseEta(int slot) const;
	int CarCount() const { return m_carCount; }
	// 段階④の②(2026-12-14。検証用・読み取りだけ): 全車(スロット順)とボールの状態と、直近のフレームで車へ渡した入力を、
	// float のビット列(16進8桁)で並べた1行(RPC GET_SIM_STATE)。タイトルの背景と本物の観戦の試合を同じ形で比べるため。
	std::string DescribeSimState() const;
	// 段階④の③(2026-12-14。タイトルの背景を見せる): 読み取り・外から暗さを掛けるための口だけ(draw・update の処理は変えない)。
	//   暗さは gameplay/StageDim が draw の前後に、このアリーナと背景(空・スタジアム)の照明の値へ掛けて戻す。カメラは直近の update の値。
	Arena& ArenaForDim() { return m_arena; }
	ArenaBackdrop& BackdropForDim() { return m_backdrop; }
	void GetCameraPose(Vector3& position, Vector3& lookAt, float& fovHorizontal) const
	{
		position = m_camera.GetPosition();
		lookAt = m_camera.GetLookat();
		fovHorizontal = m_camera.GetFov();
	}
	// 段階④の④(2026-12-14。ディレクターのカメラ): タイトルの背景が、update の後に1フレームに1回だけ呼ぶ口(ふだんの試合・観戦では呼ばれない)。
	//   このシーンの値(全車の位置・向き、ボール、カウントダウン中か、演出中か、最新の接触、各ボットの到達時間)を director へ渡して判断させ、
	//   結果をカメラへ反映する: 追うボットを替えるときは観戦カメラの追う車を直接書き換えて CameraChase::Cut(0.4秒のブレンドなし)、
	//   自由な位置のカメラ(寄りの絵・高い絵)は CameraChase::SetPoseOverride(下では追うカメラが動き続ける)。
	//   到達時間は、新しいボットならボットの係の値(BotChaseEta)、無ければ(今のボット・係が出していない車)BotDrive::MakeQuery+EstimateArrival で
	//   ここで見積もる(読むだけ。ボットの判断には使わない)。dt は update と同じく 1/60 秒で切る。
	//   2026-12-15 から観戦(VS ボットの観戦のディレクター)でも、update のカメラの区間の最後で同じ関数を呼ぶ。apply=false のときは
	//   判断だけ進めてカメラへは何も渡さない(特定のボットを追うカメラのあいだ、ディレクターを下で動かし続けるため)。
	DirectorCamera::Output ApplyDirectorCamera(DirectorCamera& director, uint64_t deltaMicroseconds, bool apply = true);
	// ApplyDirectorCamera の中身を2つに分けたもの(2026-12-15、段階2。動きは同じ): ディレクターへ渡す値を作る(到達時間の記録も書く)と、
	// その値で判断を進めてカメラへ反映する。観戦はこの値をオートカムにも渡す(同じフレームの同じ値を2つの判断が使う)。
	DirectorCamera::Input BuildDirectorInput(uint64_t deltaMicroseconds);
	DirectorCamera::Output ApplyDirectorCameraInput(DirectorCamera& director, const DirectorCamera::Input& in, bool apply);
	// 直近の ApplyDirectorCamera が使った車ごとの到達時間と、その出どころ(1=係の値、2=この場の見積もり。RPC 用。読み取りだけ)。
	float DirectorEta(int slot) const { return (slot >= 0 && slot < DirectorCamera::kMaxCars) ? m_directorEta[slot] : -1.0f; }
	int DirectorEtaSource(int slot) const { return (slot >= 0 && slot < DirectorCamera::kMaxCars) ? m_directorEtaSource[slot] : 0; }

private:
	struct LifeCounter {
		static inline int alive = 0;
		static inline int peak = 0;
		LifeCounter() { if (++alive > peak) peak = alive; }
		LifeCounter(const LifeCounter&) : LifeCounter() {}
		~LifeCounter() { --alive; }
	};
	LifeCounter m_lifeCounter;

	// 入場時(init)に、使い回される単一インスタンス(EffectSystem・HudSystem・AssistSystem・BallArrow)の前回の状態を捨てる。
	// SceneManager は dispose() を呼ばないので、前回のアリーナの粒子・ブーストメーターの表示値・矢印・アシストの内部状態が残るため(CLAUDE.md 既知の問題(H))。
	// 設定・調整値・アシストの一時の上書き(SET_ASSIST)・GPUリソース・共有の乱数は残す。単一インスタンスを新しく足したら、ここへリセットを足すこと。再入場テスト(tests/rpc/scene_reentry.ps1)が漏れを検出する。
	void ResetPersistentState();

	// 「セレクトに戻る」の出口(ポーズ画面の「セレクトに戻る」/「はい」)。手順と順番はこの1か所だけ:
	// Sound::ResetScene(Ui以外の音を止める。SceneManager は dispose() を呼ばないため)→ PlayUi(Back)(止めた後に鳴らす。消えないように)→ SetCurrentScene("SelectScene")。
	// 呼んだ後は、このシーンの update をすぐ抜けること。
	void LeaveToSelect();
	void LeaveToVsBotSetup();	// (2026-12-16、⑧ H)VS ボットの試合をやめて VS ボット設定へ

	// ポーズ画面(menu/PauseMenu)。開いている間、update は先頭で戻り(物理・ボット・タイマー・カメラ・アシストは止まる)、
	// draw は演出・HUD・矢印のdtを0にする。
	Menu::PauseMenu m_pauseMenu;
	// 再開した直後、押していたボタン(Enter・Esc・A・B・Start・マウス左。AはジャンプとXboxで重なる)が離されるまで、車の入力を止める。
	bool m_resumeInputLatch = false;
	unsigned m_cameraSettingsRevision = 0;	// CameraSettings::Revision() のうち、m_camera へ反映済みの番号(設定画面の変更を毎フレーム見て反映する)
	bool m_leavingToSelect = false;	// LeaveToSelect が呼ばれた(このシーンを出る)
	// 入場直後のロード画面の待ち(scene/LoadingScreen)。Hold・FadeOut の間は update が先頭で戻り(物理・キックオフ・試合時間は進まない)、draw は
	// ポーズと同じく演出の時間を0にしてアリーナを描き(最初の描画で作る資源をこの間に作る)、サウンドへ車の状態を渡さず、HUD を隠し、背景とロード画面を重ねる。
	// FadeIn の間は update が普通に進む(キックオフの3秒はここから数える)。m_loadPhaseTime は FadeOut・FadeIn の経過[秒]。
	LoadingScreen::Phase m_loadPhase = LoadingScreen::Phase::None;
	float m_loadPhaseTime = 0.0f;
	bool m_loadEntered = false;		// ロード画面を通って入った(待ちの計測を LoadingScreen へ知らせる)
	bool m_loadLiveDrawNoted = false;	// 待ちの後の最初の draw の時間を知らせた
	bool IsLoadHolding() const { return m_loadPhase == LoadingScreen::Phase::Hold || m_loadPhase == LoadingScreen::Phase::FadeOut; }
	void UpdateLoadHold(uint64_t deltaMicroseconds);
	// RPC SET_PAUSE menu= で渡された、次の update で使うメニュー操作。
	std::optional<Menu::MenuInput> m_debugMenuInput;

	// トレーニングのリセット(R / XboxのBack。update のポーズの判定の直後で判定する)。
	// 理由を返す(nullptr=今リセットできる)。トレーニング以外・ポーズ中・キックオフ中・ゴール演出中・割り当て待ち中はできない。
	const char* TrainingResetBlockedReason() const;
	// RPC RESET_TRAINING が出した要求(次の update で1回だけ使う)。
	bool m_debugTrainingResetRequest = false;
	// 今フレームでリセットした回数(GET_STATEの検証用。累計)。
	int m_trainingResetCount = 0;
	bool m_endedCelebrationThisFrame = false;	// トレーニングのゴール演出が今フレームで終わった(EndTrainingCelebration)。次のupdateの先頭で偽に戻る
	bool m_debugBotsFrozen = false;	// DebugSetBotsFrozen(検証用)

	// NOTE(更新): ゴール判定。アリーナの奥壁には衝突/描画メッシュ上に実際の開口部
	// (ゴールマウス)が設けられている(Arena::GoalHalfWidth/GoalHeight/GoalDepth と
	// ArenaGeometry.cpp の穴あけ処理を参照)。そのため、単に壁面に「触れた」かどうかではなく、
	// ボールがその開口部を通ってゴールラインを完全に通過したかどうかを判定している
	// (実際に開口部が存在するので、ボールはそこを正当に通り抜けられるようになったため)。
	// NOTE(更新): 試合時間・キックオフ機能により、ゴールが成立してもResultSceneへは
	// 遷移しなくなった——MatchStateの得点を加算し、StartGoalCelebration()でゴール演出を
	// 開始する(演出終了後、自動的にStartKickoff()でその場のキックオフに戻る。試合は
	// 終わる(時間切れの後にボールが床に触れて差があるか、オーバータイムの得点)まで、同じArenaSceneインスタンス内で続く)。
	// 戻り値のtrueは「このフレームはゴール処理を開始したので、残りの処理(カメラ更新
	// など)をスキップしてよい」という意味に変わった。
	bool CheckGoalAndRespawn();

	// NOTE(追加): キックオフ(試合開始時、およびゴール演出の後)を開始する。車・ボールを
	// スポーン位置へ戻し(Car::ResetTo/Ball::ResetTo)、m_kickoffActiveをtrueにして
	// カウントダウンを開始する。カウントダウン中はupdate()が入力を無視し、試合時間
	// (MatchState)も進めない。
	void StartKickoff();

	// --- 試合時間0秒の扱いとオーバータイム(2026-12-06、⑧) -------------------------------------------
	// 物理のステップの中で、ボールが床に触れたか(床らしい接触(法線のy>0.7)のうち、接触点が床から kFloorTouchMaxHeight 以内・
	// 接触の距離が kFloorTouchMaxDistance 以内)を見る。壁・カーブの斜面は含まない。ゴールネットの中の床は含む(完全に入ればゴールの判定が先)。
	void UpdateBallFloorTouch(uint64_t tickBeforeStep);
	// 0秒でボールが床に触れた(または0秒のゴールの後)。得点に差があれば試合を終え(true=シーンが変わった)、同点ならオーバータイムに入る。
	bool FinishRegulation();
	// ゴールの演出(とリプレイ)が終わった後の行き先。時計が0かオーバータイムなら FinishRegulation、それ以外はキックオフ。true=シーンが変わった。
	bool ContinueAfterGoal();
	// オーバータイムに入る(初めて入るときだけ OvertimeStart を積む)→ キックオフ。
	void EnterOvertime();
	// 試合を終えてリザルトへ(MatchEnd を積み、Ui バス以外の音を止め、シーンを切り替える)。呼んだ側はすぐ update から戻ること。
	void EndMatch();
	static constexpr float kFloorTouchMaxHeight = 0.05f;	// 床とみなす接触点の高さの上限[m](カーブの斜面は約11°まで)
	static constexpr float kFloorTouchMaxDistance = 0.02f;	// 触れているとみなす Bullet の接触の距離の上限[m]
	bool m_ballFloorTouchedThisStep = false;
	int m_ballFloorTouchSteps = 0;
	Vector3 m_lastBallFloorTouchPoint{};
	int m_overtimeStartCount = 0;
	int m_floorTouchByContact = 0;	// 検証用: 床に触れたと決めた回数のうち、物理の接触の記録で決めた数(1ステップに複数あれば複数)
	int m_floorTouchByRay = 0;		// 検証用: 真下へのレイで決めた数(接触の記録で決まらなかったステップだけ)
	int m_floorRawCount = 0;		// 検証用: 条件で絞る前の、直前のステップの床らしい接触の数
	BallFloorTouch m_floorRawLast{};	// 検証用: その最後の値
	bool m_debugForceEndRequest = false;	// Debug の「試合を強制終了」(次の update で、得点に関係なくすぐリザルトへ)

	// NOTE(追加): ゴール演出(GoalEffect参照)を開始する。実際の演出内容はまだ未実装
	// (GoalEffectがデフォルトで「無演出」として振る舞う)だが、update()はゴール成立後、
	// この演出が終わるまでキックオフを開始せずに待つ——実際の演出が実装された時、
	// ArenaScene側のコードを一切変更せずに組み込めるようにするための仕組み。
	void StartGoalCelebration();
	void EndTrainingCelebration();	// トレーニングのゴール演出の出口(時間切れ・R/Back)。ボールを戻し、車・ボール・デバッグボットを初期位置へ(カウントダウンなし)

	// NOTE(追加): 対戦相手AI(ボット)の有効/無効を切り替える。ImGuiのチェックボックスから
	// 呼ばれる。trueにするとm_botCarの物理ボディを生成し、falseにすると破棄する——単に
	// 動きを止める・非表示にするのではなく、物理・描画の両方から完全に取り除く
	// (「offなら消える」という要望に対応するため)。
	void SetBotEnabled(bool enabled);

	// NOTE(追加・設定の保存): ImGuiで調整した値を、グループごとに settings/<グループ名>.ini へ
	// 保存・読み込みする(仕組みは system/TuningStore.h 参照)。グループ名は
	// "Camera" "Car" "Ball" "Arena" "Bot" "Physics" "Match" "KeyBindings" の8つ。
	// 起動時(init())に保存済みの値を自動で読み込む。
	void SaveSettingGroup(const char* group);
	void LoadSettingGroup(const char* group);
	// グループ名に対応する「調整UIを呼ぶ関数」(DrawTuningUI)を返す。保存/読み込みはこれを
	// Collect/Applyモードで実行する(system/TuningStore.h参照)。KeyBindingsは対象外(専用処理)。
	std::function<void()> MakeTuningUI(const char* group);
	// グループの「保存」「保存値を読み込む」ボタンと、状態表示(ImGuiのデバッグパネル用)。
	void DrawSettingsButtons(const char* group);
	// 試合時間(MatchState::m_matchDurationSeconds)のスライダー。保存対象を1か所に揃えるため独立した関数にしている。
	void DrawMatchTuningUI();
	// 操作キー/ボタンの割り当ての保存・読み込み(スライダーでない値のため専用)。
	void SaveKeyBindings();
	bool LoadKeyBindings();

	// NOTE(追加): init()の冒頭でGameModeState::GetInstance().GetMode()から一度だけ
	// 読み取り、以後このシーンが生きている間ずっとこの値を基準に挙動を分ける
	// (試合ループを回すかどうか、ボットを有効化するかどうかなど)。
	GameMode m_mode = GameMode::VsBot;

	std::unique_ptr<IPhysicsWorld> m_physicsWorld;
	CameraChase m_camera;

	Car m_car;
	Ball m_ball;
	BallTouchHistory m_touchHistory;	// ボールの接触履歴(Ball::OnCarBallContactが記録する。記録だけで物理は変えない)
	GoalRecord m_lastGoal;				// 直近のゴールの記録(トレーニングも)
	bool m_hasLastGoal = false;
	int m_goalCount = 0;				// このアリーナで記録したゴールの数(トレーニングの何点目かの番号にも使う)
	Arena m_arena;
	ArenaBackdrop m_backdrop;	// アリーナの外側の背景(空・太陽・スタジアム。見た目だけ。gameplay/ArenaBackdrop.h)

	// NOTE(追加): 対戦相手AI(ボット)。プレイヤーのm_carとは独立した2台目のCarインスタンス。
	// m_botEnabledがfalseの間はSetBotEnabled()によって物理ボディ自体が破棄されており
	// (draw()/update()でも一切参照しない)、画面から完全に消える。
	// --- 試合に出ている車(2v2・3v3・観戦に対応。2026-11-18) ---
	// 車のスロットは「青チーム全員 → オレンジチーム全員」の順(0〜m_carCount-1)。スロット0は常に m_car(プレイでは人が操作、観戦ではボットのAIで動かす)、
	// スロットs(1以上)は m_bots[s-1]。トレーニングはスロット0(プレイヤー)と、デバッグで出すスロット1のボットだけ。
	static constexpr int kMaxCarCount = 6;
	std::array<Car, kMaxCarCount - 1> m_bots;
	// 新しいボット(ステートマシン。2026-12)の知覚・予測・チームの係と、ボットへ渡す情報(UpdateBotWorld が毎フレーム作る)。
	BotTeamCoordinator m_botTeam;
	BotWorldView m_botWorld;
	void UpdateBotWorld(float deltaSeconds);
	// キックオフ・RESET_MATCH・トレーニングの置き直しで、チームの係と全スロットのボットの途中の状態を戻す(2026-12-11。計測の数は残す)。
	void ResetBotsForKickoff();
	// 前のフレームに動いていた頭脳。今のボットから新しいボットへ切り替わったフレームに、チームの係を戻す(今のボットの間は係を更新しないので古いため)。
	BotAI::Brain m_coordBrain = BotAI::kDefaultBrain;
	uint64_t m_botTouchSeenTick = 0;	// 計測用: ボットへ「ボールに触れた」を知らせた最後の接触履歴の1件(最初の tick)
	int m_botTouchSeenSlot = -1;
	int m_shotEvalSlot = -1;		// 段階E1(計測用): ボットが触れてから kShotEvalFrames 後に、ボールの予測が相手ゴール/自陣ゴールに入るかを数える
	int m_shotEvalFrames = 0;
	std::array<BotAI, kMaxCarCount> m_ais;	// スロットごとのボットAI(人が操作するスロットでは使わない)。調整値は SyncBotTuning() で全員そろえる
	int m_carCount = 1;
	int m_teamSize = 1;			// VsBotのとき GameModeState から読んだチーム人数(1〜3)
	bool m_spectate = false;	// 観戦(VsBotでボットだけの試合)。人の入力はどの車にも渡さない
	// タイトルの背景のボット戦(2026-12-13。InitAsTitleBackdrop で立つ。ふだんの試合では常に偽)。
	bool m_titleBackdrop = false;
	bool m_titleBackdropStarted = false;	// StartTitleBackdropKickoff の後(それまで update は何も進めない)
	bool m_titleBackdropReleased = false;
	TitleBackdropConfig m_titleBackdropConfig;
	std::mt19937 m_titleKickoffRng;			// 背景専用のキックオフの配置の乱数
	std::mt19937 m_titleExplosionRng;		// 背景専用のゴール爆発の種類と形の乱数
	int m_titleBackdropGoals = 0;
	int m_titleBackdropKickoffs = 0;
	GameEvents::Event m_titleLastGoalEvent{};
	struct SlotInfo {
		int team = 0;			// 0=青、1=オレンジ
		Vector3 spawnPosition{};	// 今のキックオフの位置(StartKickoffが毎回決め直す)
		float spawnYaw = 0.0f;
		int spot = -1;			// 5か所の番号(Legacy・トレーニングは-1)
	};
	std::array<SlotInfo, kMaxCarCount> m_slots;
	std::array<CarInput, kMaxCarCount> m_slotInput{};		// 直近のフレームで車へ渡した最終の入力(検証用)

	// ゴールの爆風(gameplay/GoalBlast.h)。ボット戦でゴールが成立した瞬間(爆発の見た目と同じフレーム)に、ボール位置を中心に
	// 全車の速度へ加える。検証用に、直近の中心・車ごとの加えた速度の変化・回数を覚える(GET_GOAL_BLAST)。トレーニングも同じ(デバッグ用ボットが出ていれば対象。2026-11-20)。
	// 2026-11-20: 向きは位置によらず1つ(入ったゴールと反対+仰角)。scoredInPositiveZGoal=+Zのゴールに入った。上向きの速度が十分ある車は Car::NotifyLaunched で地面から離す。
	void ApplyGoalBlast(const Vector3& center, bool scoredInPositiveZGoal);
	int m_blastCount = 0;
	Vector3 m_lastBlastCenter{};
	Vector3 m_lastBlastDirection{};
	std::array<Vector3, kMaxCarCount> m_lastBlastDeltaV{};
	std::array<Vector3, kMaxCarCount> m_lastBlastCarDir{};	// 直近の爆風で車ごとに吹き飛ばす向き(中心から車への水平の向き+仰角。2026-11-22)
	std::array<bool, kMaxCarCount> m_lastBlastLaunched{};
	std::array<bool, kMaxCarCount> m_lastBlastApexCapped{};	// 直近の爆風で頂点の高さの上限により上向きの速度を抑えたか(2026-11-22)
	std::array<float, kMaxCarCount> m_lastBlastUpBeforeCap{};	// 抑える前の上向きの速度(検証用)
	std::array<Vector3, kMaxCarCount> m_lastBlastDeltaW{};	// 直近の爆風で車体を傾けるために足した回転の速さ(打ち上げた車だけ。2026-11-22)
	std::array<bool, kMaxCarCount> m_slotAssistRan{};		// 直近のフレームでアシストの連鎖が動いたか(検証用)
	int m_kickoffEffective = 0;		// 直近のキックオフで使った配置方式(Kickoff::Mode の値)
	int m_assistBotSlot = -1;		// アシストの「ボット区分」が付く車のスロット。プレイ=オレンジの1台目(スロットN)、トレーニングのボット=1、観戦=なし(-1)

	// ブーストパッド(gameplay/BoostPads。2026-11-28)。判定は update の物理のステップの直後・車の更新の前に1回(UpdateBoostPads)。
	BoostPads::Field m_boostPads;
	std::vector<BoostPads::Pickup> m_padPickups;	// 1フレーム分の取得(使い回す)
	float m_lastPadPickupAmount = 0.0f;			// 直近の取得で実際に増えた量(検証用)
	void UpdateBoostPads(float deltaSeconds);
	// ボット戦は「RegenInMatch」がオンのときだけ自然回復を使う(既定オフ=本家と同じ)。トレーニングは今までどおり。毎フレーム全車へ配る。
	void ApplyBoostRegenPolicy();

	Car& CarAt(int slot) { return slot == 0 ? m_car : m_bots[slot - 1]; }
	const Car& CarAt(int slot) const { return slot == 0 ? m_car : m_bots[slot - 1]; }
	bool IsHumanSlot(int slot) const { return slot == 0 && !m_spectate; }
	// 車の数と並びを決めて、スロットごとの車を作る(init と SetBotEnabled が使う)。
	void CreateSlotCar(int slot);
	void DisposeSlotCar(int slot);
	// ボットのAIの調整値(Bot グループ)を、全スロットのAIへそろえる。スロット0のAIの値が元。
	void SyncBotTuning();
	// 今の車の台数がボットの有無(旧 m_botEnabled)。
	bool BotEnabled() const { return m_carCount >= 2; }
	// ボットが守るゴールの中心。青チームは-Z側、オレンジチームは+Z側。
	Vector3 OwnGoalOf(int team) const;
	// カメラが追う車(CameraChase へ渡す車)。観戦では SpectateCameraRig の追う車(ディレクターが選んだボットか、特定のボットを追うカメラのボット)。
	// ディレクターの寄りの絵・真上の絵のあいだも、下ではこの車を追い続ける(上書きを外したときにすぐ今の絵が出るように)。
	const Car& GetCameraFocusCar() const { return m_spectate ? CarAt(m_specRig.FollowSlot()) : m_car; }
	// 観戦カメラ(camera/SpectateCameraRig)。種類(ディレクター・オートカム・特定のボット)と追う車を持つ。観戦でなければ使わない。
	SpectateCameraRig m_specRig;
	static inline int64_t s_specDirectorSeedOverride = -1;
	// RPC SET_SPECTATE_CAM seed= の値(負=起動ごとの乱数)。プロセスの間だけ(s_specDirectorSeedOverride、上の行)
	static inline SpectateMemory s_specMemory{};	// 試合をまたいで覚える観戦のカメラ(DebugSpectateCamera の remember。プロセスの間だけ)
	// 観戦のディレクター(2026-12-15、段階1)。タイトルの背景(TitleBackdropMatch)とは別のインスタンスで、判断のクラスと調整値は同じ。
	// update のカメラの区間の最後で、毎フレーム ApplyDirectorCamera へ渡す(特定のボットを追うカメラのあいだも下で動かし続け、結果は使わない)。
	DirectorCamera m_specDirector;
	DirectorCamera::Output m_specDirectorOut;
	uint32_t m_specDirectorSeed = 0;	// この試合のディレクターの乱数の種(起動ごとの乱数か、RPC SET_SPECTATE_CAM seed= の値)
	float m_directorEta[DirectorCamera::kMaxCars] = { -1.0f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f };	// ApplyDirectorCamera が使った到達時間(読み取り用)
	int m_directorEtaSource[DirectorCamera::kMaxCars] = {};
	// 観戦のオートカム(2026-12-15、段階2。gameplay/AutoCamera)。ディレクターと同じ値を毎フレーム受け取り、オートカムを選んでいないあいだも下で動かし続ける
	// (選んだ瞬間に今の置き場所の絵がすぐ出るように)。乱数の種はディレクターと同じ値から作る(キックオフの寄りの絵の順番に使う)。
	AutoCamera m_specAuto;
	AutoCamera::Output m_specAutoOut;
	AutoCamera::Input BuildAutoCamInput(const DirectorCamera::Input& base) const;
	float m_injectedCamLookStickX = 0.0f;	// SET_CAMERA_LOOK で注入した右スティック(通常の見回し。0にするまで保持)
	float m_injectedCamLookStickY = 0.0f;
	float m_injectedCamLookMouseX = 0.0f;	// SET_CAMERA_LOOK で注入したマウスの移動量(次の更新で1回だけ使う)
	float m_injectedCamLookMouseY = 0.0f;
	bool m_specCutPending = false;	// 観戦: 種類か追うボットを人が替えた(update のカメラの区間で CameraChase::Cut して、新しい車の向きを一度渡す)
	// 観戦で今映っているもの(HUD・自分のスロット・聞き手・超音速の風の線が読む。UpdateSpectateView が毎フレーム決める)。
	//   Follow=追う車のボールカメラ(ディレクターの選手のカメラか、特定のボットを追うカメラ)、Shot=ディレクターの寄りの絵、Free=ディレクターの真上の絵。
	enum class SpecView : int { None = 0, Follow = 1, Shot = 2, Free = 3 };
	SpecView m_specView = SpecView::None;
	int m_specShownSlot = -1;			// Follow・Shot で映している車(Free では -1)
	unsigned m_specShownSerial = 0;		// 映しているもの(種類・車・絵)が変わるたびに増える(HUD のブーストメーターを即座に合わせる)
	int m_specLocalSlot = -1;			// GameEvents の「自分」のスロット(真上の絵ではボールにいちばん近い車。2秒より短い間隔では替えない)
	float m_specLocalSince = 0.0f;		// 「自分」のスロットを最後に替えてからの秒
	bool m_specPrevAutoCam = false;		// 前のフレームにオートカムを選んでいたか(オートカムに入った瞬間に「自分」のスロットをすぐ決める)
	static constexpr float kSpectateLocalSlotHoldSeconds = 2.0f;	// 真上の絵のあいだ「自分」のスロットを替えない最短の間隔[秒](決定済みの値。保存しない)
	bool FollowedCarUsesBallCam() const;	// 追う車のカメラがボールカムか(今は観戦する車がボットだけなので常にtrue。将来は人間のプレイヤー自身の状態を返す)
	// 観戦で、映しているものが車でない(ディレクターの真上の絵)か。
	bool IsSpectateFreeView() const { return m_spectate && !m_titleBackdrop && m_specView == SpecView::Free; }
	// 観戦でオートカムを選んでいるか(オートカムでは、聞き手はカメラの位置・自分のスロットはボールにいちばん近い車・ブーストUIは隠す)。
	bool IsSpectateAutoCam() const { return m_spectate && !m_titleBackdrop && m_specRig.GetMode() == SpectateCameraRig::Mode::AutoCam; }
	// 音の聞き手をカメラの位置にするか(真上の絵か、オートカム)。
	bool SpectateListensAtCamera() const { return IsSpectateFreeView() || IsSpectateAutoCam(); }
	// 観戦のカメラ操作(LB/RB・Q/E・←/→)を読んで m_specRig を動かす。観戦中の update が1フレームに1回呼ぶ(ポーズ中は呼ばれない)。
	void ReadSpectateCameraInput(class CInputManager& input);
	// 人が種類・追うボットを替えたあとの処理(切り替えは1コマのカット。矢印の履歴を捨てる)。
	void OnSpectateCameraChanged(bool cut);
	// ディレクターの結果と種類から、今映っているもの・自分のスロットを決める(観戦の update の最後。タイトルの背景では呼ばない)。
	void UpdateSpectateView(float deltaSeconds);

	// NOTE(追加): init()で一度だけ記録しておき、CheckGoalAndRespawn()がこの値ちょうどへ
	// リセットできるようにしている。単純化された単一スポーンの「キックオフ」に相当する
	// (本家RLはマルチプレイ用に各チーム5箇所のキックオフ位置があるが、本プロジェクトは
	// まだ対戦相手/マルチプレイが無いため、init()で使われるスポーン地点は1箇所のみ)。
	Vector3 m_carSpawnPosition{};
	float m_carSpawnYaw = 0.0f;
	Vector3 m_ballSpawnPosition{};

	// NOTE(追加): キックオフのカウントダウン状態(StartKickoff()参照)。m_kickoffActiveが
	// trueの間、update()は入力を無視し(車が動かない)、MatchStateの試合時間も進めない。
	// 実際のロケットリーグの「3・2・1」カウントダウンに合わせて3秒。
	bool m_kickoffActive = false;
	float m_kickoffTimer = 0.0f;
	static constexpr float kKickoffCountdownDuration = 3.0f;
	// カウントダウンが終わり(GO)車が動けるようになってからの時間[秒](⑦のカウントダウンの「GO!」の表示用。2026-11-24)。
	// GO のフレームに0にし、ボット戦の試合中(update の試合時間を進める節)だけ進める(ポーズ・ゴール演出・リプレイ中は進まない)。
	// -1=まだ GO していない(StartKickoff・init で -1)。kKickoffGoAgeLimit を超えたら -1 に戻す。キックオフの時間と流れは変えない(表示用の値だけ)。
	float m_kickoffGoAge = -1.0f;
	static constexpr float kKickoffGoAgeLimit = 10.0f;
	// このキックオフがリプレイの後か(⑦の暗転の表示用。2026-11-24)。EndReplay が StartKickoff の後で立て、StartKickoff の先頭・init で下ろす。流れは変えない。
	bool m_kickoffAfterReplay = false;
	// カメラの行列(m_camera.GetViewMatrix / GetProjMatrix)が描画で作られたか(⑦の B の名札の表示用。2026-11-24)。draw の m_camera.Draw() の後で立てる。
	// ヘッドレスは draw を呼ばないので偽のまま(名札の画面の位置は求めない)。
	bool m_cameraMatricesValid = false;

	// NOTE(追加): ゴール演出の状態(StartGoalCelebration()参照)。ゴールが成立すると
	// まずこれがtrueになり、GoalEffectが「演出終了」を返すまでキックオフを開始しない。
	// カウントダウンと同じく、この間は入力を無視し試合時間も進めない。
	bool m_goalCelebrationActive = false;
	float m_goalCelebrationTimer = 0.0f;

	// --- ゴール後のリプレイ(⑧ gameplay/GoalReplay。2026-11-23) --------------------------------------------
	// ボット戦と観戦だけ: ゴール → 演出(m_goalCelebrationActive)→ リプレイ(m_replayActive)→ キックオフ。トレーニングには入れない。
	// リプレイの間は物理・車・ボット・アシスト・ゴール判定・試合時間を進めず(update の先頭近くで戻る)、記録から補間した値を
	// Car / Ball の描画の上書きへ渡すだけ。ボールは演出から引き続き物理の世界から外したまま(戻すのは StartKickoff の1か所)。
	GoalReplay::Recorder m_replay;
	bool m_replayActive = false;
	GoalReplay::Frame m_replayCurrent{};	// 今描いている値(記録から補間した値。カメラ・矢印・聞き手・煙が読む)
	int m_replayFocusSlot = 0;				// 仮のカメラが追う車(得点者→最後に触れた車→スロット0)
	CameraChase::Mode m_replaySavedCameraMode = CameraChase::Mode::CarCam;	// 入る前のカメラのモード(終わったら戻す)
	bool m_replayBurstTriggered = false;	// 再生の時刻がゴールの時刻を過ぎた(爆発の見た目をもう一度出した)か
	Vector3 m_replayGoalBallPos{};			// ゴールが決まった瞬間のボールの位置(爆発の見た目の位置。GoalScored の position と同じ)
	int m_replayGoalTeam = -1;				// 得点したチーム(爆発の色)
	// ゴール爆発(2026-11-25): 元の GoalScored と同じ種類・種・ボールの速さを ReplayGoalBurst に入れる(リプレイの爆発も同じ種類・同じ形・同じ音になる)。
	int m_replayGoalVariant = -1;
	uint32_t m_replayGoalSeed = 0;
	float m_replayGoalStrength = 0.0f;
	// Debug の「ゴール爆発を再生」(ウインドウ「ゴール爆発」)の位置・チーム・ボールの速さ(保存しない)。
	int m_debugExplosionPlace = 0;			// 0=オレンジのゴール(+Z)、1=青のゴール(-Z)、2=中央
	int m_debugExplosionTeam = 0;			// 得点したチーム(0=青、1=オレンジ)
	float m_debugExplosionSpeed = 20.0f;	// ボールの速さ[m/s](20=強さ I 1.0)
	bool m_replaySkipLatch = false;			// リプレイが終わった後、飛ばすボタン(ジャンプ)を離すまで車の入力を空にする
	bool m_debugReplaySkipRequest = false;	// RPC SET_REPLAY skip=1(次の update で1回だけ飛ばす)
	bool m_debugReplaySkipHeld = false;		// RPC SET_REPLAY held=1(飛ばすボタンを押し続けている状態を注入。押した瞬間だけ飛ばす判定になる)
	bool m_debugReplaySkipHeldPrev = false;
	bool m_debugReplaySkipEdge = false;		// 注入した「押した瞬間」(毎フレーム更新)
	int m_replayCount = 0;					// このアリーナでリプレイに入った回数(検証用)
	int m_replaySkipCount = 0;				// 飛ばした回数(検証用)
	int m_replayFinishedCount = 0;			// 最後まで再生した回数(検証用)

	void RecordReplayFrame(float deltaSeconds);	// ボット戦・観戦の試合中、1フレームに1回(ゴール判定の直前)
	bool StartReplay();							// 演出の終わりに呼ぶ。始められなければ偽(呼び出し側はそのままキックオフへ)
	void UpdateReplay(float deltaSeconds);		// リプレイ中の update(飛ばす判定・時刻を進める・描画の上書き・仮のカメラ)
	void ApplyReplayPose();						// 今の再生の時刻の値を描画の上書きへ渡す
	void EndReplay(bool skipped);				// リプレイを終えてキックオフへ(時間切れ・飛ばす)
	void StopReplay();							// リプレイの状態と描画の上書きを消す(StartKickoff の先頭からも呼ぶ。リプレイ中でなければ何もしない)
	// ④が差し替える: リプレイ用の仮のカメラ。記録から補間した値(m_replayCurrent)の車 m_replayFocusSlot をボールカムで追う。
	void UpdateReplayCamera(float deltaSeconds);
	// 飛ばすボタン(キーボード=ジャンプのキー、Xbox=ジャンプのボタン(既定 A)、汎用ジョイスティック=ジャンプのボタン)の押した瞬間 / 押している間。
	bool ReplaySkipTriggered(class CInputManager& input) const;
	bool ReplaySkipHeld(class CInputManager& input) const;

	// デバッグUI(ImGuiラムダ)から直近の入力値を参照できるように保持しておく
	CarInput m_lastCarInput{};

	// NOTE(追加): SetExternalCarInput()/ClearExternalCarInput()参照。値が入っている間、
	// update()は実デバイス(キーボード/コントローラー)のポーリングを一切行わず、この値を
	// そのままプレイヤーの車の入力として使う(ヘッドレスRPC経由の自動テスト用)。
	std::optional<CarInput> m_externalCarInputOverride;

	// NOTE(追加): 操作キー/ボタンの割り当て。キーボード/Xboxコントローラ/汎用ジョイスティックは
	// それぞれ独立した割り当てとして持つ(理由はInputBindings.hのコメント参照)。
	// デバッグUIの「変更」ボタンでいつでも書き換えられる。
	// 実体はシーンの外の静的な置き場(system/InputBindingStore。段階5b)。設定の「操作」タブと同じものを触る。
	KeyBindings& m_keyBindings = InputBindingStore::Keys();
	XboxBindings& m_xboxBindings = InputBindingStore::Xbox();
	JoystickBindings& m_joystickBindings = InputBindingStore::Joystick();

	// NOTE(追加): リバインド待ち状態。Noneなら通常状態、それ以外なら該当デバイスの
	// 「次に押されたキー/ボタン」を待っている最中(m_rebindActionIndexは各デバイスの
	// Action enumをintにキャストした値)。Escでキャンセルできる。
	enum class RebindDevice { None, Keyboard, Xbox, Joystick };
	RebindDevice m_rebindDevice = RebindDevice::None;
	int m_rebindActionIndex = 0;

	// NOTE(追加): Car::GetDebugInfo()は内部でいくつかのレイキャスト(IsGrounded/
	// CountWheelsGrounded)を実行する。以前は2つの独立したDebugUIコールバック
	// (デバッグパネルとブーストメーターHUD)が毎フレームそれぞれ個別にこれを呼び出しており、
	// 無駄にレイキャストコストが2倍になっていた。そのため、update()内でフレームごとに
	// 1回だけ計算してここにキャッシュし、(init()で登録される)両方のコールバックが
	// それを参照するようにした。
	CarDebugInfo m_lastCarDebugInfo{};

	// 診断用: マウス移動時に物体が動く問題の原因調査のため、
	// gameloop()から渡されるdeltaMicroseconds(クランプ前の生の値)を記録しておく。
	// 原因が特定できたら削除して構わない一時的なデバッグ用メンバ。
	uint64_t m_lastRawDeltaMicroseconds = 0;

	// NOTE(追加・実機確認「車がポストに当たる」対応): update()で毎フレーム更新する、
	// Arena::IsTouchingGoalPost()の結果のキャッシュ(GetStateSnapshot()参照)。
	bool m_carTouchingGoalPost = false;
	bool m_ballTouchingGoalPost = false;
	// Goal frame hit detector (2026-12-01). Called from the ball bounce / car impact notifications (physics is not changed).
	GoalPostHit::Detector m_goalPostDetector;
	void OnBallBounce(const BallBounceInfo& info);
	void OnCarImpact(const CarImpactInfo& info);
	GoalPostHit::Settings MakeGoalPostSettings() const;
	uint64_t m_maxRawDeltaMicroseconds = 0;
};
