#include "ArenaScene.h"
#include "../system/SceneClassFactory.h"
#include "../system/DebugUI.h"
#include "../system/renderer.h"
#include "../system/imgui/imgui.h"
#include "../physics/BulletPhysicsWorld.h"
#include "../system/InputManager.h"
#include "../system/scenemanager.h"
#include "../system/TuningStore.h"
#include "../system/TuningWindows.h"
#include "../system/Logger.h"
#include "../system/InputBindingStore.h"
#include "../AppConfig.h"
#include "../effects/defs/BoostEffect.h"
#include "../effects/defs/ImpactSparkParams.h"
#include "../effects/defs/SoftParticleParams.h"
#include "../effects/defs/GlowParams.h"
#include "../effects/defs/JumpEffectParams.h"
#include "../effects/defs/SupersonicWindParams.h"
#include "../Application.h"
#include "../gameplay/BallArrow.h"
#include "../gameplay/ArenaDeco.h"
#include "../gameplay/ArenaDecoParams.h"
#include "../gameplay/Crowd.h"
#include "../gameplay/CrowdParams.h"
#include "../gameplay/GoalBlast.h"
#include "../gameplay/GameEvents.h"
#include "../effects/EffectSystem.h"
#include "../effects/EffectArenaInfo.h"
#include "../effects/defs/goalexplosion/GoalExplosionParams.h"
#include "../gameplay/GoalExplosionStyle.h"
#include "../hud/HudSystem.h"
#include "../system/RenderSettings.h"
#include "../sound/SoundSystem.h"
#include "../menu/MenuInput.h"
#include "../sound/SoundSettings.h"
#include "../hud/elements/BoostMeterHud.h"
#include "../hud/BallOutlineText.h"
#include "../system/BallOcclusion.h"
#include "../assist/AssistSystem.h"
#ifdef _DEBUG
#include "../system/DebugDraw3D.h"
#endif
#include "../gameplay/CarModel.h"
#include "../gameplay/CarType.h"
#include "../gameplay/BoostPadView.h"
#include "../gameplay/BallMarker.h"
#include "../gameplay/MenuStage.h"
#include "SelectScene.h"
#include "VsBotSetupScene.h"
#include "../system/ShadowMap.h"
#include "../gameplay/TitleBackdropMatch.h"
#include "TitleIntro.h"
#include "../system/InputDevice.h"	// 観戦のディレクターの調整値(Menu.ini)を読むため(TitleIntro::EnsureSettingsLoaded / SaveSettings / LoadSettings)
#include <random>
#include <chrono>
#include <cstring>
#include <algorithm>
#include <cmath>
#include <cstdio>

// "ArenaScene" という文字列から SceneManager::SetCurrentScene() で生成できるように登録する
REGISTER_CLASS(ArenaScene)

namespace {
	// 試合の流れの出来事を演出システムへ知らせる(gameplay/GameEvents.h)。出来事をデータとして積むだけで、試合の進行は変えない。
	void PublishFlowEvent(GameEvents::Type type, int team = -1, int value = 0)
	{
		GameEvents::Event e;
		e.type = type;
		e.team = team;
		e.value = value;
		GameEvents::Publish(e);
	}

	// 物理側が通知した車の衝突(IPhysicsWorld::SetCarImpactHandler)を、演出システムの出来事へ積み替える。積むだけで、物理・試合は変えない。
	void PublishCarImpact(const CarImpactInfo& info)
	{
		GameEvents::Event e;
		e.type = GameEvents::Type::CarImpact;
		e.bodyId = info.car;
		e.otherBodyId = info.other;
		e.value = static_cast<int>(info.surface);
		e.position = info.point;
		e.normal = info.normal;
		e.velocity = info.slideVelocity;
		e.strength = info.approach;
		GameEvents::Publish(e);
	}

	// 物理側が通知したボールの跳ね返り(IPhysicsWorld::SetBallBounceHandler)を、出来事へ積み替える。サウンドだけが使う(演出は登録していない)。積むだけで、物理・試合は変えない。
	// postMark: goal side (0 = home -Z, 1 = away +Z) when this contact was judged a goal frame hit (GoalPostHit), else -1 (2026-12-01).
	void PublishBallBounce(const BallBounceInfo& info, int postMark = -1)
	{
		GameEvents::Event e;
		e.type = GameEvents::Type::BallBounce;
		e.team = postMark;
		e.value = static_cast<int>(info.surface);
		e.position = info.point;
		e.normal = info.normal;
		e.strength = info.approach;
		GameEvents::Publish(e);
	}
}

// Goal frame hits (2026-12-01). The settings are read from Sound.ini (Detection), like the ball bounce thresholds.
GoalPostHit::Settings ArenaScene::MakeGoalPostSettings() const
{
	GoalPostHit::Settings s;
	s.minApproach = SoundSettings::GoalPostMinApproach();
	s.cooldownSeconds = SoundSettings::GoalPostCooldown();
	s.margin = SoundSettings::GoalPostMargin();
	return s;
}

// Ball vs arena bounce (physics notification, values only). If the contact is on the goal frame (gameplay/GoalPostHit),
// publish GoalPostHit first, then the BallBounce with the post mark in team (the sound plays the clang instead of the bounce).
// Nothing in physics or the ball is changed.
void ArenaScene::OnBallBounce(const BallBounceInfo& info)
{
	const GoalPostHit::Result r = m_goalPostDetector.Evaluate(m_arena.GetGoalFrameBandParams(), MakeGoalPostSettings(),
		info.point, info.normal, info.approach, info.tick, static_cast<uint32_t>(info.ball));
	if (r.verdict == GoalPostHit::Verdict::Hit) {
		GameEvents::Event e;
		e.type = GameEvents::Type::GoalPostHit;
		e.team = r.goal;
		e.value = r.part;
		e.position = info.point;
		e.normal = info.normal;
		e.strength = info.approach;
		GameEvents::Publish(e);
	}
	PublishBallBounce(info, (r.verdict != GoalPostHit::Verdict::None) ? r.goal : -1);
}

// Car impact (physics notification, values only). Car vs arena contacts on the goal frame also publish GoalPostHit (slot = the car).
// The sound for the car is off by default (Sound.ini Mapping/GoalPostCarVolume = 0). The CarImpact event itself is unchanged.
void ArenaScene::OnCarImpact(const CarImpactInfo& info)
{
	PublishCarImpact(info);
	if (info.surface == CarImpactSurface::Car || info.other != INVALID_RIGID_BODY) {
		return;
	}
	const GoalPostHit::Result r = m_goalPostDetector.Evaluate(m_arena.GetGoalFrameBandParams(), MakeGoalPostSettings(),
		info.point, info.normal, info.approach, info.tick, static_cast<uint32_t>(info.car));
	if (r.verdict == GoalPostHit::Verdict::Hit) {
		GameEvents::Event e;
		e.type = GameEvents::Type::GoalPostHit;
		e.bodyId = info.car;
		e.team = r.goal;
		e.value = r.part;
		e.position = info.point;
		e.normal = info.normal;
		e.strength = info.approach;
		GameEvents::Publish(e);
	}
}

void ArenaScene::init()
{
	// 安全網(2026-12-13): タイトルの背景のボット戦(gameplay/TitleBackdropMatch)が残っていたら、この物理世界を作る前に片付ける
	// (Bullet の接触の一覧などは「1つのプロセスに物理世界は1つ」前提の共有の変数のため)。ふだんは背景が無いので何もしない。
	if (!m_titleBackdrop) {
		TitleBackdropMatch::ReleaseIfAlive("ArenaScene::init");
	}

	// NOTE(追加): SelectSceneが書き込んだモードを読み取り、このシーンが生きている間
	// ずっと参照する(GameMode.h参照)。以降のボット有効化・試合ループ開始の分岐は
	// すべてこの値を基準にする。
	// タイトルの背景(m_titleBackdrop)は GameModeState を読まず、ボット戦の観戦として組む(人数は InitAsTitleBackdrop が渡す)。
	m_mode = m_titleBackdrop ? GameMode::VsBot : GameModeState::GetInstance().GetMode();

	// --- 物理ワールド初期化 -----------------------------------------------
	m_physicsWorld = std::make_unique<BulletPhysicsWorld>();
	m_physicsWorld->Init();

	// --- ゲームオブジェクト生成 -------------------------------------------
	m_arena.Init(m_physicsWorld.get());

	// NOTE(追加): CheckGoalAndRespawn()が後でこの値ちょうどへリセットできるように、
	// (Init()へ直接渡すだけでなく)メンバ変数として保持している。現状スポーン地点が
	// 1箇所しかない理由についてはArenaScene.hのコメントを参照(まだ対戦相手/マルチプレイが無いため)。
	m_carSpawnPosition = Vector3(0.0f, 1.0f, -34.0f);
	m_carSpawnYaw = 0.0f;
	m_ballSpawnPosition = Vector3(0.0f, 3.0f, 0.0f);

	// 試合の組み方(2026-11-18): VsBotは GameModeState のチーム人数・プレイ/観戦を読む。スロットは「青全員 → オレンジ全員」の順。
	// トレーニングはこれまでどおり、プレイヤー1台(スロット0)だけ(デバッグでスロット1のボットを足せる)。
	{
		GameModeState& gm = GameModeState::GetInstance();
		m_teamSize = (m_mode == GameMode::VsBot) ? gm.GetTeamSize() : 1;
		m_spectate = (m_mode == GameMode::VsBot) && gm.GetPlayStyle() == VsBotPlayStyle::Spectate;
		if (m_titleBackdrop) {
			m_teamSize = std::clamp(m_titleBackdropConfig.teamSize, 1, 3);
			m_spectate = true;
		}
		m_carCount = (m_mode == GameMode::VsBot) ? m_teamSize * 2 : 1;
		for (int s = 0; s < kMaxCarCount; ++s) {
			m_slots[s] = SlotInfo{};
			m_slots[s].team = (m_mode == GameMode::VsBot) ? (s < m_teamSize ? 0 : 1) : (s == 0 ? 0 : 1);
		}
		// アシストの「ボット区分」は、プレイ=オレンジの1台目(スロットN。1v1では今までのボットと同じ車)、トレーニングのボット=スロット1、観戦=なし。
		m_assistBotSlot = (m_mode == GameMode::VsBot) ? (m_spectate ? -1 : m_teamSize) : 1;
		m_slots[0].spawnPosition = m_carSpawnPosition;
		m_slots[0].spawnYaw = m_carSpawnYaw;
	}

	m_car.Init(m_physicsWorld.get(), m_carSpawnPosition);
	// ボット戦(VsBot)ではプレイヤー車も無限ブーストなし(Car::IsUnlimitedBoost参照)。Car.iniのUnlimitedBoostは書き換えず、保存もしない。
	m_car.SetForceFiniteBoost(m_mode == GameMode::VsBot);
	m_ball.Init(m_physicsWorld.get(), m_ballSpawnPosition);
	// ボールの接触履歴と得点者の記録(gameplay/BallTouchHistory.h)。記録だけで物理は変えない。
	m_touchHistory = BallTouchHistory{};
	m_coordBrain = BotAI::ActiveBrain();
	m_botTeam.Reset();	// 新しいボットの係(計測の数も含めて空にする)
	m_lastGoal = GoalRecord{};
	m_hasLastGoal = false;
	m_goalCount = 0;
	m_ball.SetTouchHistory(&m_touchHistory);
	m_debugBotsFrozen = false;

	// --- 演出システムへの知らせ口の準備(gameplay/GameEvents.h) ----------------
	// ヘッドレスは描画しない(出来事を取り出す側が無い)ので、積まずにカウンタだけ数える。
	// タイトルの背景: 収集の設定とバッファには触れない(背景の更新・描画の間は TitleBackdropMatch が消音を掛ける)。
	// 車の体とスロットの対応表だけは背景の車で作る(ボールの接触の記録=ボットの判断が SlotOfBody を読むため)。
	if (!m_titleBackdrop) {
		GameEvents::SetCollecting(!GetAppConfig().headless);
		GameEvents::ClearQueue();
	}
	GameEvents::ClearCarSlots();
	// 「自分」の車(この画面で操作し、カメラが見ている車)のスロットは、ここ1か所で決める。衝突の火花などは、自分が関わる出来事だけ見せる(GameEvents::InvolvesLocalSlot)。
	// マルチプレイでは、この画面の車のスロットをここで決めればよい(出来事は全ての車の分を積み、見せるかは演出側が決める)。
	constexpr int kLocalPlayerSlot = 0;
	GameEvents::BindCarSlot(m_car.GetBodyHandle(), kLocalPlayerSlot);
	if (!m_titleBackdrop) {
		GameEvents::SetLocalSlot(kLocalPlayerSlot);
	}
	m_goalPostDetector.Reset();
	m_physicsWorld->SetBallBounceHandler([this](const BallBounceInfo& info) { OnBallBounce(info); });	// ボールの跳ね返りの通知(サウンド用。記録は値を読むだけ)
	m_physicsWorld->SetCarImpactHandler([this](const CarImpactInfo& info) { OnCarImpact(info); });	// 車の衝突の通知(見た目の演出用。記録は値を読むだけ)

	// --- 対戦相手AI(ボット)初期化 ---------------------------------------
	// NOTE(追加): プレイヤーとは反対側(アウェイゴール寄り)にスポーンし、ホームゴール
	// (プレイヤー側)を攻める向き(yaw=180度)で配置する。これにより、ボットがゴールを
	// 決めるとCheckGoalAndRespawn()のcrossedHomeLine判定が成立し、スコアボード上
	// 「アウェイ」の得点として正しく計上される。トレーニングモードではボット自体を
	// 無効化する(SetBotEnabled(false)は物理ボディを一切生成しない=画面に現れない)。
	// 2v2・3v3では、青の味方ボットとオレンジの相手ボットを、スロットの順に作る(位置は最初のStartKickoffが決める)。
	if (m_mode == GameMode::VsBot) {
		for (int s = 1; s < m_carCount; ++s) {
			CreateSlotCar(s);
		}
	} else {
		// トレーニング: ボットは出さない(SetBotEnabled(true)でスロット1に足せる)。
		m_slots[1].spawnPosition = Vector3(0.0f, 1.0f, 34.0f);
		m_slots[1].spawnYaw = DirectX::XM_PI;
	}

	// --- 保存済みの試合時間の読み込み(次の試合状態の初期化より前に反映する) ---
	LoadSettingGroup("Match");

	// --- ゴール後のリプレイ(⑧)の状態を新規と同じにする(記録は StartKickoff でも空にする) ---
	StopReplay();
	m_replay.Clear();
	m_replaySkipLatch = false;
	m_debugReplaySkipRequest = false;
	m_debugReplaySkipHeld = m_debugReplaySkipHeldPrev = m_debugReplaySkipEdge = false;
	m_replayCount = m_replaySkipCount = m_replayFinishedCount = 0;
	m_kickoffGoAge = -1.0f;	// ⑦のカウントダウンの「GO!」の表示用(前のアリーナの値を残さない)
	m_kickoffAfterReplay = false;	// ⑦の暗転の表示用
	m_cameraMatricesValid = false;	// ⑦の名札の表示用(このシーンの最初の draw で立つ)

	// --- 試合状態初期化 ------------------------------------------------
	PublishFlowEvent(GameEvents::Type::MatchStart, -1, m_mode == GameMode::VsBot ? 1 : 0);
	if (m_mode == GameMode::VsBot) {
		// NOTE(追加): SelectSceneからここへ入ってきた=新しい試合の開始。得点・残り時間を
		// リセットし、最初のキックオフを開始する(以後、ゴールのたびにStartKickoff()が
		// 再度呼ばれる。CheckGoalAndRespawn()参照)。
		// タイトルの背景は MatchState に触れない(前の本物の試合の得点・記録をリザルトのために残す)。
		// キックオフは、作るだけのとき(startKickoffNow=false)は StartTitleBackdropKickoff を待つ。
		if (!m_titleBackdrop) {
			MatchState::GetInstance().StartNewMatch();
			StartKickoff();
		} else if (m_titleBackdropConfig.startKickoffNow) {
			StartKickoff();
			m_titleBackdropStarted = true;
		}
	} else {
		// NOTE(追加): トレーニングモードには試合ループ(MatchState・キックオフの
		// カウントダウン・ゴール演出)が一切無いため、StartKickoff()は呼ばず、
		// 車・ボールをスポーン地点へ置くだけで即座に操作可能にする。
		m_car.ResetTo(m_carSpawnPosition, m_carSpawnYaw);
		m_ball.ResetTo(m_ballSpawnPosition);
		m_boostPads.Reset();	// ブーストパッドを全部取れる状態にする(ボット戦は StartKickoff が戻す)
	}

	// --- カメラ設定 --------------------------------------------------
	// NOTE(更新): カメラ機能 第2段階: CarCam/BallCam切替に対応したCameraChaseは、
	// 固定オフセットベクトルではなくDistance/Height/PitchAngleからオフセットを算出するように
	// なった。以下の数値は本家RLでよく言われる「プロ標準」カメラ設定: FOV 110、
	// Distance 270uu、Height 100uu(本プロジェクトの÷100スケール換算で2.7/1.0)、
	// Angle -4度、Stiffness 0.45。
	// NOTE(変更): 本家RLのカメラ設定(FOV110/距離300uu/高さ90uu/Angle-5/Stiffness0.40/Swivel4.0/
	// Transition1.20)が、CameraChaseの既定値(コンストラクタと各メンバーの初期値)。ここで設定し直す必要はない。
	// NOTE(追加): 車が壁に近づいたときに、カメラがアリーナの壁の外側へ押し出されて
	// しまわないようにするための設定(プレイヤー視点でどう見えていたかについては
	// CameraChase::SetArenaBoundsのコメントを参照)。マージン0.3は壁・床・天井のメッシュから
	// 少し余裕を持たせるだけの値(ニアクリップ0.1mより大きい)。
	m_camera.SetArenaBounds(Arena::FieldWidth * 0.5f, Arena::FieldHeight, Arena::FieldDepth * 0.5f, 0.3f);
	m_camera.SetPosition(Vector3(0.0f, 1.5f, -6.0f));
	m_camera.SetLookat(m_car.GetPosition());

	// --- 保存済みの設定の読み込み(settings/*.ini。ImGuiの「保存」ボタンで書かれる) ---
	// カメラの初期設定より後に読み込むことで、保存した値が優先される。
	LoadSettingGroup("Physics");
	LoadSettingGroup("Car");
	LoadSettingGroup("Ball");
	LoadSettingGroup("Arena");
	LoadSettingGroup("ArenaDeco");	// 壁・天井の装飾(gameplay/ArenaDecoParams。見た目だけ。2026-11-26)
	LoadSettingGroup("Backdrop");
	LoadSettingGroup("Crowd");		// 客席の観客(gameplay/CrowdParams。見た目だけ。2026-11-30)
	LoadSettingGroup("Shadow");		// 落ち影(system/ShadowMap。見た目だけ。2026-12-01。メニューの背景は最初に使うときに読む)
	LoadSettingGroup("Bot");
	SyncBotTuning();	// 全員のボットAIの調整値をスロット0のAIにそろえる
	CameraSettings::Get();	// 設定画面が使うカメラの値の置き場を、先に Camera.ini から読む(下のLoadSettingGroupで m_camera が同じ値を受けるときの NoteChanged が、ずれた値を書かないように)
	LoadSettingGroup("Camera");
	CameraSettings::ApplyTo(m_camera);	// 設定画面(セレクトでも)で変えた値が先にあれば、それを反映する。保存済みの値と同じなら何も変わらない
	m_cameraSettingsRevision = CameraSettings::Revision();
	// 観戦カメラ(camera/SpectateCameraRig。2026-12-15 に作り直した): 最初の種類はディレクター(保存しない。起動している間だけ覚える種類は
	// SpectateCameraRig の中ではなく、この試合の中だけ。最初は毎回ディレクター)。追う車はスロット0から始め、ディレクターが決める。
	// LB/RB(Q/E)・←/→ の操作は ReadSpectateCameraInput。観戦でなければ使わない。
	m_specRig.Reset(m_carCount);
	m_specCutPending = false;
	m_specView = SpecView::None;
	m_specShownSlot = -1;
	m_specShownSerial = 0;
	m_specLocalSlot = -1;
	m_specLocalSince = 0.0f;
	m_specPrevAutoCam = false;
	m_specDirectorOut = DirectorCamera::Output{};
	m_specAutoOut = AutoCamera::Output{};
	if (m_spectate) {
		m_camera.SetMode(FollowedCarUsesBallCam() ? CameraChase::Mode::BallCam : CameraChase::Mode::CarCam);
	}
	if (m_spectate && !m_titleBackdrop) {
		// 上の SetMode(カーカム→ボールカメラ)が始めた従来の 0.4秒の直線補間を止める(観戦の切り替えはすべてカット。2026-12-15。
		// タイトルの背景は今までどおり=絵を変えないため、ここを通らない)。
		m_camera.Cut();
		// ディレクターの調整値はタイトルの背景と共通(settings/Menu.ini の TitleBackdrop/Director)。まだ読んでいなければここで1回読む
		// (Menu.ini を読むのはふつう最初のタイトルの画面。--arena や GOTO_SCENE で直接入ったときのため)。
		TitleIntro::EnsureSettingsLoaded();
		RestartSpectateDirector();
		// 試合をまたいで覚えている観戦のカメラ(2026-12-15、段階3。ユーザー決定: 保存せず、起動している間だけ覚える)。
		// 覚えていたボットが、この試合の同じスロット・同じチームにいなければディレクター(覚えている値もディレクターに直す)。
		const SpectateMemory mem = s_specMemory;
		if (mem.mode == static_cast<int>(SpectateCameraRig::Mode::AutoCam)) {
			m_specRig.SetMode(static_cast<int>(SpectateCameraRig::Mode::AutoCam));
		} else if (mem.mode == static_cast<int>(SpectateCameraRig::Mode::Bot)) {
			if (mem.slot >= 0 && mem.slot < m_carCount && m_slots[mem.slot].team == mem.team) {
				m_specRig.SetMode(static_cast<int>(SpectateCameraRig::Mode::Bot));
				m_specRig.SetFollowSlot(mem.slot);
			} else {
				s_specMemory = SpectateMemory{};
			}
		}
	}
	LoadSettingGroup("Effect");
	// タイトルの背景: ここから下(HUD・アシスト・キー割り当て・単一インスタンスのリセット・調整の窓・HUD の関数・ポーズ・ロード画面の受け取り)は通らない。
	// 背景は HUD を描かず、アシストはかからず(観戦)、本物の入力を読まず、タイトルの調整の窓と HUD の関数の一覧に触れない。
	if (m_titleBackdrop) {
		m_loadEntered = false;
		m_loadPhase = LoadingScreen::Phase::None;
		m_loadPhaseTime = 0.0f;
		m_loadLiveDrawNoted = true;
		return;
	}
	LoadSettingGroup("Hud");
	AssistSystem::ResetOverrideFromCommandLine();	// アシスト全体の一時の上書きを起動時の値(--assist=)へ戻す(前のシーンでRPCが変えた値を持ち越さない)
	LoadSettingGroup("Assist");
	AssistSystem::Get().MarkSavedFileLoaded();	// 設定画面(assist/AssistSettings)が、アリーナの中で開いたときに読み直さないための印
	LoadSettingGroup("KeyBindings");

	// --- 使い回される単一インスタンスの前回の状態を捨てる(設定の読み込みの後、最初の update / draw の前) ---
	ResetPersistentState();

	// --- デバッグUI登録 ------------------------------------------------
	// NOTE(追加): この大きなデバッグダンプパネルは開発用途専用のため、Debugビルドでのみ
	// 登録している(DebugUI自体はReleaseビルドでも初期化・描画され続ける。両方の構成で
	// 有効なままの、下にあるブーストメーターHUDの登録を参照)。
	// --- チューニング用ウインドウの一覧(新しいチューニング項目はここへ1行足す。docs/handoff/07 と CLAUDE.md 参照) ---
	// メインウインドウへ直接書かず、TuningWindows::Add(表示名, 固定ID, 中身を描く関数)で登録する。メニュー項目・ウインドウ・開閉状態の保存(Windows.ini)は自動で付く。
	// 固定ID(第2引数)は imgui.ini と Windows.ini のキーなので変えないこと。ImGuiの描画は Debug ビルドの TuningWindows::Draw() だけが呼ぶ(Releaseでは出ない)。
	TuningWindows::Clear();

		// NOTE(追加): カメラ調整用のリアルタイムスライダー。毎フレームCameraChaseから
		// 現在値を読み取り、変更があればそのまま書き戻す。そのため、常に
		// ArenaScene::init()で設定した値を反映しつつ(かつ上書きも可能な)状態になっている。
		TuningWindows::Add("Camera Tuning", "CameraTuning", [this]() {
			DrawSettingsButtons("Camera");
			m_camera.DrawTuningUI();
		});

		// NOTE(追加): 質量・ブースト加速度・ジャンプ速度などのチューニング値を、デバッグ実行中に
		// 再ビルドせずその場で調整できるようにするための要望を受けて追加。実装はCar::DrawTuningUI()
		// 側にまとめてあり(private:なメンバーへ直接アクセスするため)、ここでは呼ぶだけ。
		TuningWindows::Add("Car Tuning", "CarTuning", [this]() {
			DrawSettingsButtons("Car");
			m_car.DrawTuningUI();
		});
		// NOTE(追加): Ball/Arenaも同じ考え方でチューニングUIを追加。Arena側はスライダーが
		// 変化するとメッシュ・物理コライダーを丸ごと作り直す(Arena::DrawTuningUI参照)。
		TuningWindows::Add("Ball Tuning", "BallTuning", [this]() {
			DrawSettingsButtons("Ball");
			m_ball.DrawTuningUI();
		});
		TuningWindows::Add("Arena Tuning", "ArenaTuning", [this]() {
			DrawSettingsButtons("Arena");
			m_arena.DrawTuningUI();
		});
		TuningWindows::Add("Backdrop (Sky / Stadium)", "Backdrop", [this]() {
			DrawSettingsButtons("Backdrop");
			m_backdrop.DrawTuningUI();
		});
		// 壁・天井の装飾(見た目だけ。gameplay/ArenaDeco と Arena のガラスのシェーダー。2026-11-26)。保存先は settings/ArenaDeco.ini。
		TuningWindows::Add("アリーナの装飾", "ArenaDeco", [this]() {
			DrawSettingsButtons("ArenaDeco");
			DrawArenaDecoTuningUI();
		});
		// 落ち影(見た目だけ。system/ShadowMap。2026-12-01)。保存先は settings/Shadow.ini。品質は設定画面(グラフィックのタブ)の値。
		// Debug の道具(PCF off・シャドウマップの表示・光源の範囲の線)は Debug ビルドだけ・保存しない。
		TuningWindows::Add("影", "Shadow", [this]() {
			DrawSettingsButtons("Shadow");
			ShadowMap::DrawTuningUI();
			const ShadowMap::Stats& ss = ShadowMap::Get().GetStats();
			ImGui::Separator();
			ImGui::Text("map %dx%d  passes %d  casters %d (calls %d)  binds %d  gpu_created %d  released %d%s",
				ss.size, ss.size, ss.passes, ss.lastCasters, ss.lastCasterCalls, ss.receiverBinds, ss.gpuCreated, ss.released, ss.failed ? "  FAILED" : "");
			if (ss.lightValid) {
				const float spanX = ss.light.maxX - ss.light.minX, spanY = ss.light.maxY - ss.light.minY;
				ImGui::Text("light span %.1f x %.1f m, depth %.1f m, texel %.3f x %.3f m", spanX, spanY, ss.light.farZ - ss.light.nearZ,
					ss.size > 0 ? spanX / ss.size : 0.0f, ss.size > 0 ? spanY / ss.size : 0.0f);
			}
		});
		// 客席の観客(見た目だけ。gameplay/Crowd。2026-11-30)。保存先は settings/Crowd.ini。下の状態の行は保存しない(Debug ビルドの表示だけ)。
		TuningWindows::Add("観客", "Crowd", [this]() {
			DrawSettingsButtons("Crowd");
			DrawCrowdTuningUI();
			const Crowd::Stats cs = Crowd::Get().GetStats();
			const CrowdMood& mood = Crowd::Get().Mood();
			ImGui::Separator();
			ImGui::Text("人数 %d  描画 %d  A2C %d  読み手 %d", cs.people, cs.drawCalls, cs.a2c ? 1 : 0, cs.reader);
			ImGui::Text("盛り上がり度 青 %.2f / オレンジ %.2f / どちらでもない %.2f", mood.Level(0), mood.Level(1), mood.Level(2));
			ImGui::Text("ゴール %u  リプレイのゴール %u  強いシュート %u", mood.GetStats().goals, mood.GetStats().replayGoals, mood.GetStats().bigHits);
		});
		// NOTE(追加): 対戦相手AI(ボット)の有効/無効切り替え。オフにするとSetBotEnabled()が
		// 物理ボディごと破棄するため、チェックを外すと本当に画面から消える(単なる非表示
		// フラグではない)。BotAI自体のチューニング値は、ボットが有効な間だけ表示する
		// (無効化されている間は調整しても意味が無いため)。
		TuningWindows::Add("Bot AI", "BotAI", [this]() {
			// 新しいボット/今のボットの切り替え(2026-12。保存しない。全ボット共通。RPC SET_BOT_BRAIN と同じ値)。
			// ImGui を直接呼ぶ(Tune:: ではない)ので、「保存」ボタンを押しても Bot.ini には書かれない。
			{
				const char* brainNames[] = { "今のボット", "新しいボット" };
				int brain = static_cast<int>(BotAI::ActiveBrain());
				if (ImGui::Combo("ボットの頭脳(保存しない)", &brain, brainNames, IM_ARRAYSIZE(brainNames))) {
					BotAI::SetBrainOverride(brain);
				}
				ImGui::TextDisabled("起動時の値: %s%s", BotAI::StartupBrain() == BotAI::Brain::Classic ? "今のボット" : "新しいボット",
					BotAI::GetBrainOverride() < 0 ? "(上書きなし)" : "(上書き中)");
				if (BotAI::GetBrainOverride() >= 0 && ImGui::Button("上書きをやめる(起動時の値へ戻す)")) {
					BotAI::SetBrainOverride(-1);
				}
				{
					BotAI::OverlayOptions& ov = BotAI::Overlay();
					ImGui::Checkbox("新しいボットの表示(保存しない)", &ov.enabled);
					if (ov.enabled) {
						ImGui::SameLine(); ImGui::Checkbox("手前に描く", &ov.foreground);
						ImGui::Checkbox("線と印", &ov.lines); ImGui::SameLine();
						ImGui::Checkbox("到達時間", &ov.numbers); ImGui::SameLine();
						ImGui::Checkbox("ボールの予測", &ov.prediction);
					}
					// 段階G: 影響マップ(Debug だけ描く。保存しない)
					ImGui::Checkbox("影響マップの表示(保存しない)", &ov.map);
					if (ov.map) { ImGui::SameLine(); ImGui::RadioButton("青から見る", &ov.mapTeam, 0); ImGui::SameLine(); ImGui::RadioButton("オレンジから見る", &ov.mapTeam, 1); }
				}
				if (BotAI::ActiveBrain() == BotAI::Brain::StateMachine && ImGui::TreeNode("新しいボットの動き(検証用。保存しない)")) {
					int mode = static_cast<int>(BotAI::GetTestMode());
					Vector3 point = BotAI::GetTestPoint();
					float arrive = BotAI::GetTestArriveSpeed();
					bool changed = false;
					changed |= ImGui::RadioButton("ステートマシン(段階B。既定)", &mode, 2);
					changed |= ImGui::RadioButton("段階Aの仮の動き: ボールへ向かう", &mode, 0);
					changed |= ImGui::RadioButton("段階Aの仮の動き: 指定した位置へ向かい、止まって待つ", &mode, 1);
					changed |= ImGui::DragFloat("目標の X", &point.x, 0.1f, -40.0f, 40.0f, "%.1f");
					changed |= ImGui::DragFloat("目標の Z", &point.z, 0.1f, -50.0f, 50.0f, "%.1f");
					changed |= ImGui::SliderFloat("到着したい速さ", &arrive, 0.0f, 23.0f, "%.1f");
					const int botSlot = IsHumanSlot(0) ? 1 : 0;
					if (botSlot < m_carCount) {
						const Car& c = CarAt(botSlot);
						if (ImGui::Button("目標を最初のボットの真後ろ6mにする")) {
							Vector3 f = c.GetTrueForward();
							f.y = 0.0f;
							if (f.LengthSquared() > 1e-6f) f.Normalize();
							point = c.GetPosition() - f * 6.0f;
							mode = 1;
							arrive = 0.0f;
							changed = true;
						}
						const BotDrive::DriveDebug& dd = m_ais[botSlot].GetDriveDebug();
						ImGui::Text("最初のボット: 距離 %.1fm 角度 %.0f度 出したい速さ %.1f 前進速度 %.1f", dd.distance, dd.angle * 57.2958f, dd.desiredSpeed, dd.forwardSpeed);
						ImGui::Text("後退 %d 着いた %d ブースト %d スロットル %.2f ステア %.2f", dd.reversing ? 1 : 0, dd.arrived ? 1 : 0, dd.boost ? 1 : 0, dd.throttle, dd.steer);
					}
					if (changed) BotAI::SetTestMode(static_cast<BotAI::TestMode>(mode), point, arrive);
					ImGui::TreePop();
				}
				ImGui::Separator();
			}
			DrawSettingsButtons("Bot");
			bool botEnabled = BotEnabled();
			if (m_mode != GameMode::VsBot && ImGui::Checkbox("BotEnabled", &botEnabled)) {
				SetBotEnabled(botEnabled);
			}
			if (BotEnabled() || m_spectate) {
				m_ais[0].DrawTuningUI();
				SyncBotTuning();	// 全員のボットAIへ同じ値を渡す
			}
		});
		// ブーストエフェクト(見た目だけ。effects/defs/BoostEffect)。保存先はsettings/Effect.ini。
		TuningWindows::Add("Effect (Boost)", "EffectBoost", [this]() {
			DrawSettingsButtons("Effect");
			DrawBoostEffectTuningUI();
			BallArrow::Get().DrawTuningUI();
			DrawImpactSparkTuningUI();
			DrawJumpEffectTuningUI();
			DrawSoftParticleTuningUI();
			DrawGlowTuningUI();
			DrawSupersonicWindTuningUI();	// 超音速の風の線(ツリー SupersonicWind。2026-11-26)
		});
		// ゴール爆発(10種類。effects/defs/goalexplosion、2026-11-25)。種類・強さの式・画面フラッシュ・種類ごとの倍率(ツリー GoalExplosion)、
		// 発光の強さ(ツリー Glow。Effect (Boost) と同じ項目)と、見比べ用の「ゴール爆発を再生」。保存先は settings/Effect.ini。
		TuningWindows::Add("ゴール爆発", "GoalExplosion", [this]() {
			DrawSettingsButtons("Effect");
			DrawGoalExplosionTuningUI();
			DrawGlowTuningUI();
			ImGui::Separator();
			ImGui::TextWrapped("ゴール爆発を再生: ゴールしなくても、決めた位置でエフェクトと音を出す(GoalScored を積むだけ。試合の進行・得点・爆風・ボールは動かさない)。種類は上の GoalExplosionType(ランダムなら毎回選び直す)。");
			const char* places[] = { "オレンジのゴール(+Z)", "青のゴール(-Z)", "中央" };
			ImGui::Combo("位置", &m_debugExplosionPlace, places, 3);
			const char* teams[] = { "青", "オレンジ" };
			ImGui::Combo("得点したチーム", &m_debugExplosionTeam, teams, 2);
			ImGui::SliderFloat("ボールの速さ(m/s)", &m_debugExplosionSpeed, 0.0f, 60.0f, "%.1f");
			ImGui::Text("強さ I = %.2f(速さ20m/sで1.0)", GoalExplosionStyle::Intensity(m_debugExplosionSpeed));
			if (ImGui::Button("ゴール爆発を再生")) {
				const float lineZ = Arena::FieldDepth * 0.5f;
				GameEvents::Event goal;
				goal.type = GameEvents::Type::GoalScored;
				goal.team = m_debugExplosionTeam;
				goal.value = (m_mode == GameMode::VsBot) ? 1 : 0;
				goal.position = (m_debugExplosionPlace == 0) ? Vector3(0.0f, 1.2f, lineZ + 0.9f)
					: (m_debugExplosionPlace == 1) ? Vector3(0.0f, 1.2f, -(lineZ + 0.9f)) : Vector3(0.0f, 1.2f, 0.0f);
				goal.strength = m_debugExplosionSpeed;
				goal.variant = GoalExplosionStyle::Pick();
				goal.seed = GoalExplosionStyle::NextSeed();
				GameEvents::Publish(goal);
			}
			ImGui::SameLine();
			ImGui::Text("直近の種類: %s", GoalExplosionStyle::LastPicked() >= 0 ? GoalExplosionStyle::DisplayName(GoalExplosionStyle::LastPicked()) : "-");
			ImGui::TextDisabled("音の確認は Sound ウインドウの Test(goal_*_01)。ブルームのオン・オフは Render ウインドウの Bloom。");
		});
		// HUD(ブーストメーターなど。見た目だけ。hud/HudSystem)。保存先はsettings/Hud.ini。
		TuningWindows::Add("HUD", "Hud", [this]() {
			DrawSettingsButtons("Hud");
			HudSystem::Get().DrawTuningUI();
		});
		// ボールの輪郭(2026-12-02。hud/elements/BallOutlineHud・system/BallOcclusion)。保存する項目は Hud グループのツリー BallOutline(HUD のウインドウにも同じ項目が出る)。
		TuningWindows::Add("ボールの輪郭", "BallOutline", [this]() {
			DrawSettingsButtons("Hud");
			BallOutlineText::DrawTuningUI();
			// 判定の様子(表示だけ。保存しない): 中心の判定の範囲を変えたときや、出ない理由を調べるときに、今の割合とクエリの数が見えるように残す。
			const BallOcclusion::Result occ = BallOcclusion::Latest();
			const BallOcclusion::Stats& os = BallOcclusion::GetStats();
			ImGui::Text("判定: %s  見えている割合 %.2f (%llu / %llu)", occ.valid ? "あり" : "なし", occ.visibleFraction,
				static_cast<unsigned long long>(occ.passed), static_cast<unsigned long long>(occ.total));
			ImGui::TextDisabled("クエリ: 作成 %d  失敗 %d  描いた %lld  読めた %lld  待ち %d", os.created ? 1 : 0, os.failed ? 1 : 0, os.issued, os.resolved, os.pending);
		});
		// 描画設定(アンチエイリアシング。見た目だけ。system/RenderSettings)。保存先はsettings/Render.ini(起動時に読み込む)。
		TuningWindows::Add("Render (Anti-aliasing)", "Render", [this]() {
			DrawSettingsButtons("Render");
			RenderSettings::DrawTuningUI();
		});
		// サウンド(sound/SoundSystem)。保存先はsettings/Sound.ini(起動時に読み込む)。「Test」ツリーは保存しない確認用。
		TuningWindows::Add("Sound", "Sound", [this]() {
			DrawSettingsButtons("Sound");
			Sound::DrawTuningUI();
			Sound::DrawTestUI();
#ifdef _DEBUG
			// ブーストパッドを取った音を、パッドを取らずに耳で確かめる(Debug だけ。2026-11-28)。見ている車(LocalSlot)にいちばん近い、その大きさのパッドの位置で
			// BoostPickup の出来事を1つ積むだけ(実際に取ったときと同じサウンドの規則を通る)。パッドの状態・所持量・試合の進行は変えない
			// (出来事の数 evt_boost_pickup は増える)。演出のコードは使わない。
			if (ImGui::TreeNode("BoostPickup Preview (debug)")) {
				ImGui::TextWrapped("Publishes a BoostPickup event for the focused car at the nearest pad of that size. Pads, boost and the match are not changed.");
				const int localSlot = GameEvents::LocalSlot();
				auto preview = [&](bool big) {
					const int slot = (localSlot >= 0 && localSlot < m_carCount) ? localSlot : 0;
					const Vector3 carPos = m_physicsWorld->GetPosition(CarAt(slot).GetBodyHandle());
					int best = -1;
					float bestD2 = 0.0f;
					for (int i = 0; i < BoostPads::kPadCount; ++i) {
						const BoostPads::Pad& pad = m_boostPads.GetPad(i);
						if (pad.big != big) continue;
						const float dx = pad.position.x - carPos.x;
						const float dz = pad.position.z - carPos.z;
						const float d2 = dx * dx + dz * dz;
						if (best < 0 || d2 < bestD2) {
							best = i;
							bestD2 = d2;
						}
					}
					if (best < 0) return;
					GameEvents::Event e;
					e.type = GameEvents::Type::BoostPickup;
					e.slot = slot;
					e.value = big ? 1 : 0;
					e.team = best;
					e.position = m_boostPads.GetPad(best).position;
					e.strength = 0.0f;	// 増えた量は無い(プレビュー)
					GameEvents::Publish(e);
				};
				if (ImGui::Button("Play Small")) preview(false);
				ImGui::SameLine();
				if (ImGui::Button("Play Big")) preview(true);
				ImGui::TreePop();
			}
#endif
		});
		// アシスト(assist/AssistSystem)。保存先はsettings/Assist.ini(init で読み込む)。ここだけ書き換え前後の入力も出る。
		TuningWindows::Add("Assist", "Assist", [this]() {
			DrawSettingsButtons("Assist");
			AssistSystem::Get().DrawTuningUI();
			AssistSystem::Get().DrawDebugUI();
		});
		// NOTE(追加): 重力・反発係数・摩擦係数はIPhysicsWorldインターフェースには生やさず
		// (物理エンジンの抽象化にImGui依存を持ち込みたくないため)、BulletPhysicsWorldの
		// 実体をdynamic_castで取得できた場合(=実際にBulletで動いている場合)だけ表示する。
		// NullPhysicsWorldの場合はここに何も表示されない。
		TuningWindows::Add("Physics Tuning", "PhysicsTuning", [this]() {
		if (auto* bulletWorld = dynamic_cast<BulletPhysicsWorld*>(m_physicsWorld.get())) {
				DrawSettingsButtons("Physics");
				bulletWorld->DrawTuningUI();
			}
		});

		// ゴール記録(⑧の仮の確認用。ImGuiのウインドウはDebugビルドの TuningWindows::Draw() だけが描く)。直近のゴールの得点者と接触履歴、個人のGOALS。
		// ⑦(GOAL!の演出と得点の表示)が正式な表示を作るまでの仮。値は m_touchHistory・m_lastGoal・MatchState を読むだけ。
		TuningWindows::Add("ゴール記録", "GoalLog", [this]() {
			const MatchState& match = MatchState::GetInstance();
			if (m_mode == GameMode::VsBot) {
				ImGui::Text("個人のGOALS(チームの得点: 青 %d - %d オレンジ)", match.GetHomeScore(), match.GetAwayScore());
				for (int s = 0; s < m_carCount; ++s) {
					ImGui::Text("  slot %d  %s  [%s]  %d", s, SlotDisplayName(s).c_str(), m_slots[s].team == 0 ? "青" : "オレンジ", match.GetPlayerGoals(s));
				}
			} else {
				ImGui::TextUnformatted("トレーニング: 個人のGOALSは数えない(記録だけ)");
			}
			ImGui::Separator();
			if (const GoalRecord* g = GetLastGoalRecord()) {
				ImGui::Text("直近のゴール #%d(%s チームの得点)", g->index, g->scoringTeam == 0 ? "青" : "オレンジ");
				ImGui::TextUnformatted(GoalSummaryText(*g).c_str());
				ImGui::Text("最後に触れた車: %s  残り %.1f 秒", SlotDisplayName(g->lastToucherSlot).c_str(), g->matchRemainingSeconds);
				for (int i = 0; i < g->touchCount; ++i) {
					const BallTouch& t = g->touches[i];
					ImGui::Text("  [%d] %s  %s  tick %llu-%llu  強さ %.1f  速度変化 %.1f  接触 %d tick", i, SlotDisplayName(t.slot).c_str(), t.team == 0 ? "青" : "オレンジ",
						static_cast<unsigned long long>(t.firstTick), static_cast<unsigned long long>(t.lastTick), t.strength, t.ballDeltaV.Length(), t.contactTicks);
				}
			} else {
				ImGui::TextUnformatted("まだゴールが決まっていない");
			}
			ImGui::Separator();
			ImGui::Text("今の接触履歴(新しい順。キックオフで消える) %d 件", m_touchHistory.Count());
			for (int i = 0; i < m_touchHistory.Count(); ++i) {
				const BallTouch& t = *m_touchHistory.Recent(i);
				ImGui::Text("  [%d] %s  %s  tick %llu-%llu  強さ %.1f", i, SlotDisplayName(t.slot).c_str(), t.team == 0 ? "青" : "オレンジ",
					static_cast<unsigned long long>(t.firstTick), static_cast<unsigned long long>(t.lastTick), t.strength);
			}
		});

		// NOTE(追加): 試合時間・得点のデバッグ用調整。MatchDurationは実プレイでは5分だが、
		// 開発中に毎回5分待つのは非効率なため、その場で短くできるようにしている。
		// 「試合を強制終了」は勝敗判定・ResultSceneへの遷移をすぐに確認するためのボタン。
		TuningWindows::Add("Match Tuning", "MatchTuning", [this]() {
			MatchState& match = MatchState::GetInstance();
			ImGui::Text("Score: Home %d - %d Away", match.GetHomeScore(), match.GetAwayScore());
			ImGui::Text("Remaining: %.1fs   Kickoff: %s   Goal Celebration: %s",
				match.GetRemainingSeconds(), m_kickoffActive ? "yes" : "no", m_goalCelebrationActive ? "yes" : "no");
			// 0秒の待ち・オーバータイムの仮の表示(⑦が正式な表示を作るまで。2026-12-06)。
			if (match.IsOvertime()) {
				const int ot = static_cast<int>(match.GetOvertimeSeconds());
				ImGui::Text("状態: オーバータイム +%d:%02d(先に得点したチームの勝ち)", ot / 60, ot % 60);
			} else if (match.IsZeroWait()) {
				ImGui::TextUnformatted("状態: 0秒の待ち(ボールが床に触れたら、差があれば終わり・同点ならオーバータイム)");
			} else {
				ImGui::TextUnformatted("状態: 試合中");
			}
			DrawSettingsButtons("Match");
			DrawMatchTuningUI();
			// 「試合を強制終了」は今までどおり、得点に関係なく(同点でも)すぐリザルトへ(次の update で。0秒の待ち・オーバータイムは通らない)。
			if (ImGui::Button("試合を強制終了")) {
				m_debugForceEndRequest = true;
			}
			ImGui::SameLine();
			if (ImGui::Button("残り5秒にする")) {
				match.SetRemainingSeconds(5.0f);
			}
			ImGui::SameLine();
			if (ImGui::Button("0秒の待ちに入る")) {
				match.SetRemainingSeconds(0.0f);	// 次の試合中のフレームで0秒の待ちに入る(キックオフ・演出中ならその後)
			}

			// NOTE(追加): ゴール演出(GoalEffect)はまだ実際の演出内容を持たない差し込み口
			// のみのシステムのため、実際にゴールを決めなくても動作確認できるよう、
			// テスト起動ボタンを用意している。GoalEffect::HasEffect()で、演出が
			// 組み込まれているかどうか(実装済みかどうか)も一目でわかるようにしている。
			ImGui::Text("GoalEffect: %s", GoalEffect::GetInstance().HasEffect() ? "実装済み" : "未実装(無演出)");
			if (ImGui::Button("ゴール演出をテスト再生")) {
				// 演出システム用の出来事も積む(実際のゴールと同じ。ホームの得点として、ボールの位置で)。
				GameEvents::Event goal;
				goal.type = GameEvents::Type::GoalScored;
				goal.team = 0;
				goal.value = (m_mode == GameMode::VsBot) ? 1 : 0;
				goal.position = m_ball.GetPosition();
				goal.strength = m_ball.GetVelocity().Length();
				goal.variant = GoalExplosionStyle::Pick();	// ゴール爆発の種類(本物のゴールと同じく1回だけ決める)
				goal.seed = GoalExplosionStyle::NextSeed();
				GameEvents::Publish(goal);
				StartGoalCelebration();
			}
			// 演出の長さは2026-11-20から、ウインドウ「ゴールの爆風」の GoalCelebrationSeconds(GoalBlast::GoalCelebrationSeconds)。
			// GoalEffect::m_minDurationSeconds はもう読まないので、そのスライダーは外した。
			ImGui::Text("演出の長さ: %.2f秒(「ゴールの爆風」のウインドウで調整)", GoalBlast::GoalCelebrationSeconds());
		});

		// ゴールの爆風(gameplay/GoalBlast.h): ゴールの瞬間に近くの車を吹き飛ばす半径・強さ・減り方・上向きの成分。保存先は Match グループ(settings/Match.ini)。
		TuningWindows::Add("ゴールの爆風", "GoalBlast", [this]() {
			DrawSettingsButtons("Match");
			GoalBlast::DrawTuningUI();
		});

		// ゴール後のリプレイ(gameplay/GoalReplay.h。⑧、2026-11-23): 有効・無効と、ゴールの前と後に再生する時間。保存先は Match グループ(settings/Match.ini)。
		TuningWindows::Add("リプレイ", "Replay", [this]() {
			DrawSettingsButtons("Match");
			GoalReplay::DrawTuningUI();
			ImGui::Text("再生中: %s  経過 %.2f / %.2f 秒", m_replayActive ? "はい" : "いいえ",
				m_replayActive ? static_cast<float>(m_replay.PlaybackElapsed()) : 0.0f,
				m_replayActive ? static_cast<float>(m_replay.PlaybackLength()) : 0.0f);
			ImGui::Text("記録 %d / %d フレーム、記録の平均 %.2f us・最大 %.2f us", m_replay.Count(), GoalReplay::kCapacity,
				m_replay.RecordAverageMicroseconds(), m_replay.RecordMaxMicroseconds());
		});

		// 観戦カメラ(2026-12-15、段階1): ディレクターの調整値(タイトルの背景と共通。保存先は Menu グループ(settings/Menu.ini)の TitleBackdrop/Director)と、
		// 観戦中の状態の表示(保存しない)。「保存」は Menu.ini 全体を書く(タイトルの起動演出・切り替わり・背景の試合の項目も一緒に書く。片方だけ書くとほかの行が消えるため)。
		TuningWindows::Add("観戦カメラ", "SpectateCamera", [this]() {
			ImGui::PushID("SpectateCamera");
			if (ImGui::Button("保存")) {
				TitleIntro::SaveSettings();
			}
			ImGui::SameLine();
			if (ImGui::Button("保存値を読み込む")) {
				TitleIntro::LoadSettings();
			}
			ImGui::SameLine();
			const std::string& status = Tune::StatusText("Menu");
			ImGui::TextDisabled("%s", !status.empty() ? status.c_str() : (Tune::HasSavedFile("Menu") ? "保存ファイルあり" : "未保存(初期値)"));
			ImGui::PopID();
			ImGui::TextDisabled("ディレクターの値はタイトルの背景と共通です(保存先 Menu.ini)");
			DirectorCamera::DrawTuningUI();
			ImGui::Separator();
			// オートカム(2026-12-15、段階2): 保存先は Match グループ(settings/Match.ini)。この「保存」は Match.ini 全体を書く(ほかのウインドウの Match の項目も)。
			DrawSettingsButtons("Match");
			AutoCamera::DrawTuningUI();
			if (m_spectate && !m_titleBackdrop) {
				const char* modeName = (m_specRig.GetMode() == SpectateCameraRig::Mode::Director) ? "ディレクター"
					: (m_specRig.GetMode() == SpectateCameraRig::Mode::AutoCam ? "オートカム" : "特定のボット");
				ImGui::Text("種類: %s  追う車: スロット %d  映している車: %d  自分のスロット: %d", modeName, m_specRig.FollowSlot(), m_specShownSlot, GameEvents::LocalSlot());
				ImGui::Text("ディレクター: %s  映す時間 %.1f 秒  理由 %s  種 %u", DirectorCamera::PhaseName(m_specDirector.GetPhase()),
					m_specDirector.HoldTime(), m_specDirector.LastReason(), m_specDirectorSeed);
				const AutoCamera::Eval& ae = m_specAuto.CurrentEval();
				ImGui::Text("オートカム: %s  置き場所 %d  映す時間 %.1f 秒  距離 %.1f m  見下ろし %.0f 度  見通し %s  視野角 %.0f 度  理由 %s",
					AutoCamera::PhaseName(m_specAuto.GetPhase()), m_specAuto.Station(), m_specAuto.HoldTime(), ae.distance, ae.lookDown,
					ae.visible ? "あり" : "なし", m_specAuto.Fov(), m_specAuto.LastReason());
			} else {
				ImGui::TextDisabled("観戦の試合ではありません");
			}
		});

		// ブーストパッド(gameplay/BoostPads.h。2026-11-28): 有効・量・再出現の秒・キックオフの所持量・ボット戦の自然回復。保存先は Match グループ(settings/Match.ini)。
		TuningWindows::Add("ブーストパッド", "BoostPads", [this]() {
			DrawSettingsButtons("Match");
			DrawBoostPadTuningUI();
			int active = 0;
			for (int i = 0; i < BoostPads::kPadCount; ++i) {
				active += m_boostPads.GetPad(i).active ? 1 : 0;
			}
			ImGui::Text("取れるパッド %d / %d、取られた回数 %d", active, BoostPads::kPadCount, m_boostPads.TotalPickups());
		});

		// NOTE(追加): 操作キー/ボタン割り当て変更UI。使い勝手を重視し、プルダウンでは
		// なく「変更」ボタン→次に押したキー/ボタンをそのまま割り当てる方式にしている
		// (Escでキャンセル可能)。キーボードとコントローラ(Xbox/汎用ジョイスティック)は
		// 別々の割り当てとして管理する(コントローラはスティック/トリガーがアナログ
		// 操作のため、ボタン単位でリバインドできる項目自体がキーボードと一致しないため。
		// 詳しくはInputBindings.hのコメント参照)。
		TuningWindows::Add("Key Bindings", "KeyBindings", [this]() {
			CInputManager& dbgInput = CInputManager::GetInstance();
			DrawSettingsButtons("KeyBindings");
			if (m_rebindDevice != RebindDevice::None && dbgInput.IsKeyTriggered(DIK_ESCAPE)) {
				m_rebindDevice = RebindDevice::None;
			}

			if (ImGui::TreeNodeEx("キーボード", ImGuiTreeNodeFlags_DefaultOpen)) {
				if (m_rebindDevice == RebindDevice::Keyboard) {
					CarAction action = static_cast<CarAction>(m_rebindActionIndex);
					ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f),
						"「%s」に割り当てるキーを押してください... (Escでキャンセル)", GetCarActionLabel(action));
					int pressed = ScanAnyKeyTriggered(dbgInput);
					if (pressed >= 0) {
						m_keyBindings.Set(action, pressed);
						m_rebindDevice = RebindDevice::None;
					}
				}
				for (int i = 0; i < static_cast<int>(CarAction::Count); ++i) {
					CarAction action = static_cast<CarAction>(i);
					ImGui::PushID(i);
					ImGui::Text("%s", GetCarActionLabel(action));
					ImGui::SameLine(220.0f);
					const bool isRebindingThis = (m_rebindDevice == RebindDevice::Keyboard && m_rebindActionIndex == i);
					std::string buttonLabel = isRebindingThis ? "キー待ち..." : GetKeyDisplayName(m_keyBindings.Get(action));
					if (ImGui::Button(buttonLabel.c_str(), ImVec2(130.0f, 0.0f))) {
						m_rebindDevice = isRebindingThis ? RebindDevice::None : RebindDevice::Keyboard;
						m_rebindActionIndex = i;
					}
					for (int j = 0; j < static_cast<int>(CarAction::Count); ++j) {
						if (j != i && m_keyBindings.keys[j] == m_keyBindings.keys[i]) {
							ImGui::SameLine();
							ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "(重複)");
							break;
						}
					}
					ImGui::PopID();
				}
				if (ImGui::Button("キーボードをデフォルトに戻す")) {
					m_keyBindings = KeyBindings{};
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("Xboxコントローラ")) {
				if (m_rebindDevice == RebindDevice::Xbox) {
					XboxAction action = static_cast<XboxAction>(m_rebindActionIndex);
					ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f),
						"「%s」に割り当てるボタンを押してください... (Escでキャンセル)", GetXboxActionLabel(action));
					int pressed = ScanAnyXboxButtonTriggered(dbgInput);
					if (pressed != 0) {
						m_xboxBindings.Set(action, pressed);
						m_rebindDevice = RebindDevice::None;
					}
				}
				for (int i = 0; i < static_cast<int>(XboxAction::Count); ++i) {
					XboxAction action = static_cast<XboxAction>(i);
					ImGui::PushID(i + 1000);
					ImGui::Text("%s", GetXboxActionLabel(action));
					ImGui::SameLine(220.0f);
					const bool isRebindingThis = (m_rebindDevice == RebindDevice::Xbox && m_rebindActionIndex == i);
					const char* buttonLabel = isRebindingThis ? "ボタン待ち..." : GetXboxButtonDisplayName(m_xboxBindings.Get(action));
					if (ImGui::Button(buttonLabel, ImVec2(130.0f, 0.0f))) {
						m_rebindDevice = isRebindingThis ? RebindDevice::None : RebindDevice::Xbox;
						m_rebindActionIndex = i;
					}
					for (int j = 0; j < static_cast<int>(XboxAction::Count); ++j) {
						if (j != i && m_xboxBindings.buttons[j] == m_xboxBindings.buttons[i]) {
							ImGui::SameLine();
							ImGui::TextColored(ImVec4(1.0f, 0.4f, 0.3f, 1.0f), "(重複)");
							break;
						}
					}
					ImGui::PopID();
				}
				if (ImGui::Button("Xboxをデフォルトに戻す")) {
					m_xboxBindings = XboxBindings{};
				}
				ImGui::TreePop();
			}

			if (ImGui::TreeNode("汎用ジョイスティック(DualShock/DualSense等・未検証)")) {
				if (m_rebindDevice == RebindDevice::Joystick) {
					JoystickAction action = static_cast<JoystickAction>(m_rebindActionIndex);
					ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f),
						"「%s」に割り当てるボタンを押してください... (Escでキャンセル)", GetJoystickActionLabel(action));
					int pressed = ScanAnyJoystickButtonTriggered(dbgInput);
					if (pressed >= 0) {
						m_joystickBindings.Set(action, pressed);
						m_rebindDevice = RebindDevice::None;
					}
				}
				for (int i = 0; i < static_cast<int>(JoystickAction::Count); ++i) {
					JoystickAction action = static_cast<JoystickAction>(i);
					ImGui::PushID(i + 2000);
					ImGui::Text("%s", GetJoystickActionLabel(action));
					ImGui::SameLine(220.0f);
					const bool isRebindingThis = (m_rebindDevice == RebindDevice::Joystick && m_rebindActionIndex == i);
					char buttonLabel[32];
					if (isRebindingThis) {
						std::snprintf(buttonLabel, sizeof(buttonLabel), "ボタン待ち...");
					} else {
						std::snprintf(buttonLabel, sizeof(buttonLabel), "ボタン%d", m_joystickBindings.Get(action));
					}
					if (ImGui::Button(buttonLabel, ImVec2(130.0f, 0.0f))) {
						m_rebindDevice = isRebindingThis ? RebindDevice::None : RebindDevice::Joystick;
						m_rebindActionIndex = i;
					}
					ImGui::PopID();
				}
				if (ImGui::Button("ジョイスティックをデフォルトに戻す")) {
					m_joystickBindings = JoystickBindings{};
				}
				ImGui::TreePop();
			}
		});

		// メインウインドウ(概要とデバッグ表示だけ。メニューの Window から開閉)。初期位置はメニューバーと重ならないよう y=40。
		TuningWindows::Add("RocketLeagueFramework - ArenaScene", "ArenaMain", [this]() {
			CInputManager& dbgInput = CInputManager::GetInstance();
			ImGui::Text("Physics: %s", m_physicsWorld->IsUsingRealPhysics() ? "Bullet (real)" : "NullPhysicsWorld (placeholder)");
			Vector3 carPos = m_car.GetPosition();
			Vector3 ballPos = m_ball.GetPosition();
			ImGui::Text("Car  pos: (%.2f, %.2f, %.2f)", carPos.x, carPos.y, carPos.z);
			ImGui::Text("Ball pos: (%.2f, %.2f, %.2f)", ballPos.x, ballPos.y, ballPos.z);
			ImGui::Text("Camera mode: %s (C to toggle)", m_camera.GetMode() == CameraChase::Mode::CarCam ? "CarCam" : "BallCam");

		// --- 車移動デバッグ: キー入力状態(現在の割り当てを反映) ---
		ImGui::Text("Key states:");
		for (int i = 0; i < static_cast<int>(CarAction::Count); ++i) {
			CarAction action = static_cast<CarAction>(i);
			const bool pressed = dbgInput.IsKeyPressed(m_keyBindings.Get(action));
			ImGui::SameLine();
			ImGui::TextColored(pressed ? ImVec4(0.3f, 1.0f, 0.3f, 1.0f) : ImVec4(0.6f, 0.6f, 0.6f, 1.0f),
				"%s", GetKeyDisplayName(m_keyBindings.Get(action)).c_str());
		}

			// NOTE(追加): コントローラー状態表示。DualShock4/DualSenseの軸割り当て
			// (未検証の推測値、CJoystickInput.h参照)を、デバッガを繋がなくても実機と
			// 突き合わせて確認・修正できるように、生のジョイスティック軸の値もあえて表示している。
			if (dbgInput.IsXboxControllerConnected()) {
				ImGui::Text("Controller: Xbox (XInput) connected");
				ImGui::Text("  LStick: (%.2f, %.2f)  RStick: (%.2f, %.2f)  LT:%.2f RT:%.2f",
					dbgInput.GetXboxLeftStickX(), dbgInput.GetXboxLeftStickY(),
					dbgInput.GetXboxRightStickX(), dbgInput.GetXboxRightStickY(),
					dbgInput.GetXboxLeftTrigger(), dbgInput.GetXboxRightTrigger());
			} else if (dbgInput.IsGenericJoystickConnected()) {
				ImGui::Text("Controller: Generic joystick (DirectInput, e.g. DualShock4/DualSense) connected");
				ImGui::Text("  LStick: (%.2f, %.2f)  RStick: (%.2f, %.2f)  LT:%.2f RT:%.2f",
					dbgInput.GetJoystickLeftStickX(), dbgInput.GetJoystickLeftStickY(),
					dbgInput.GetJoystickRightStickX(), dbgInput.GetJoystickRightStickY(),
					dbgInput.GetJoystickLeftTrigger(), dbgInput.GetJoystickRightTrigger());
				ImGui::Text("  Raw axes X:%ld Y:%ld Z:%ld Rx:%ld Ry:%ld Rz:%ld",
					CJoystickInput::GetInstance().GetRawAxisX(), CJoystickInput::GetInstance().GetRawAxisY(),
					CJoystickInput::GetInstance().GetRawAxisZ(), CJoystickInput::GetInstance().GetRawAxisRx(),
					CJoystickInput::GetInstance().GetRawAxisRy(), CJoystickInput::GetInstance().GetRawAxisRz());
			} else {
				ImGui::Text("Controller: none connected");
			}

		// --- 車移動デバッグ: 入力値・速度・チューニング値・向きベクトルをまとめて表示 ---
		ImGui::Separator();
		ImGui::Text("Car Movement Debug");
		const CarDebugInfo& carDebug = m_lastCarDebugInfo;
		ImGui::Text("Throttle: %.2f   Steering: %.2f", carDebug.throttle, carDebug.steering);
		ImGui::Text("Speed: %.2f   Forward Speed: %.2f", carDebug.speed, carDebug.forwardSpeed);
		ImGui::Text("MaxForwardSpeed: %.1f   MaxReverseSpeed: %.1f", carDebug.maxForwardSpeed, carDebug.maxReverseSpeed);
		ImGui::Text("Acceleration: %.0f   SteeringSpeed: %.2f", carDebug.accelPower, carDebug.turnSpeed);
		ImGui::Text("BrakePower: %.0f   LateralGrip: %.2f", carDebug.brakePower, carDebug.lateralGrip);
		ImGui::Text("Powersliding: %s   EffectiveLateralGrip: %.2f", carDebug.powersliding ? "yes" : "no", carDebug.effectiveLateralGrip);
		ImGui::Text("Grounded: %s   DoubleJumpAvailable: %s   Flipping: %s   FlipCancelling: %s", carDebug.grounded ? "yes" : "no", carDebug.doubleJumpAvailable ? "yes" : "no", carDebug.flipping ? "yes" : "no", carDebug.flipCancelling ? "yes" : "no");
		ImGui::Text("FlipTimeoutTimer: %.2fs", carDebug.flipTimeoutTimer);
		{
			float flipTimeoutDuration = m_car.GetFlipTimeoutDuration();
			if (ImGui::SliderFloat("FlipTimeoutDuration", &flipTimeoutDuration, 0.1f, 5.0f)) {
				m_car.SetFlipTimeoutDuration(flipTimeoutDuration);
			}
		}
		ImGui::Text("WheelsDown: %s   SelfRighting: %s   StuckTimer: %.2fs", carDebug.wheelsDown ? "yes" : "no", carDebug.selfRighting ? "yes" : "no", carDebug.stuckTimer);
		ImGui::Text("WheelsGrounded: %s   WheelsTouching: %d/4", carDebug.wheelsGrounded ? "yes" : "no", carDebug.wheelsTouchingCount);
		ImGui::Text("Boost: %.1f / %.0f   Boosting: %s   RegenTimer: %.1fs", carDebug.boostAmount, carDebug.boostCapacity, carDebug.boosting ? "yes" : "no", carDebug.boostRegenTimer);
		ImGui::Text("AirRoll(stick): %s   DAR-Left: %s   DAR-Right: %s",
			m_lastCarInput.airRoll ? "yes" : "no",
			m_lastCarInput.directionalAirRollLeft ? "yes" : "no",
			m_lastCarInput.directionalAirRollRight ? "yes" : "no");
		ImGui::Text("Forward: (%.2f, %.2f, %.2f)", carDebug.forward.x, carDebug.forward.y, carDebug.forward.z);
		ImGui::Text("Right:   (%.2f, %.2f, %.2f)", carDebug.right.x, carDebug.right.y, carDebug.right.z);
		ImGui::Text("Up:      (%.2f, %.2f, %.2f)", carDebug.up.x, carDebug.up.y, carDebug.up.z);

		// --- デバッグ用: マウス移動時に物体が動く問題の調査のため、gameloop()から渡された
		//     deltaMicroseconds(クランプ前の生の値)と、これまでの最大値を表示する。
		//     原因が特定できたらこのブロックごと削除して構わない。
		ImGui::Separator();
		ImGui::Text("[DEBUG] Raw deltaMicroseconds: %llu us (%.4f s)",
			(unsigned long long)m_lastRawDeltaMicroseconds, m_lastRawDeltaMicroseconds / 1000000.0f);
		ImGui::Text("[DEBUG] Max raw deltaMicroseconds seen: %llu us (%.4f s)",
			(unsigned long long)m_maxRawDeltaMicroseconds, m_maxRawDeltaMicroseconds / 1000000.0f);
		if (ImGui::Button("Reset Max")) {
			m_maxRawDeltaMicroseconds = 0;
		}

		ImGui::TextWrapped("Car ground movement (Phase 1: throttle/steering via Bullet impulse + angular velocity) is implemented in Car::Update().");
		}, true, "Window", ImVec2(20.0f, 40.0f), ImVec2(560.0f, 720.0f));

#ifdef _DEBUG
	DebugUI::RedistDebugFunction([]() { TuningWindows::Draw(); });
	// アシストの判定の中身の3D表示(線・床の図形・世界座標の文字。Debugビルドだけ。F1で他のデバッグ表示と一緒に消える)。読み取りだけ。
	DebugUI::RedistDebugFunction([]() { if (AssistSystem::Exists()) AssistSystem::Get().DrawDebugOverlay(); });
	// 影のデバッグ表示(シャドウマップを画面の隅に・光源の範囲の箱の線。Debugビルドだけ。保存しない。ウィンドウ「影」のチェックで出す)。
	DebugUI::RedistDebugFunction([]() { ShadowMap::Get().DrawDebugOverlay(); });
	// 新しいボット(ステートマシン)の表示(頭上の状態名・理由・迎撃点・戻る位置・パッド・到達時間。Debugビルドだけ。保存しない。既定オフ)。
	DebugUI::RedistDebugFunction([this]() { DrawBotDebugOverlay(); });
#endif
	LoadSettingGroup("Windows");	// 開閉状態(settings/Windows.ini)。上の一覧に登録した後で読む

	// --- HUD(hud/HudSystem。ブーストメーターなど。見た目だけ) -----------------------
	// 以前はここにImGuiのProgressBarのブーストメーターがあった。今はHudSystemの要素(hud/elements/BoostMeterHud)が
	// Hud2Dで描く。HudSystemはdrawで更新する(実時間のdt。ヘッドレスはdrawを呼ばないので更新・描画されない)。
	// RedistHUDFunctionなので、F1キーによるデバッグUIの表示/非表示トグルの影響を受けず、Releaseビルドでも描画される。
	DebugUI::RedistHUDFunction([this]() {
		if (IsLoadHolding()) {
			return;	// 入場直後のロード画面の待ちの間は HUD を隠す(ロード画面を上に重ねる)
		}
		if (HudSystem::Exists()) {
			HudSystem::Get().Draw();
		}
		});

	// --- RPC操縦中の表示(--rpcモードのみ) ---------------------------------
	// NOTE(追加): Claudeが注入した入力で車を操縦している間だけ、画面左上に小さく表示する。人が今
	// 「自分では操作できない状態」であること、F9で取り戻せることを一目で分かるようにするため。
	// RedistHUDFunctionなのでReleaseビルドでも出る。--rpcでなければ何も描かない。
	DebugUI::RedistHUDFunction([this]() {
		if (!GetAppConfig().rpc || !m_externalCarInputOverride.has_value() || IsLoadHolding()) {
			return;
		}
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize
			| ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoCollapse
			| ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_NoFocusOnAppearing
			| ImGuiWindowFlags_AlwaysAutoResize;
		ImGui::SetNextWindowPos(ImVec2(20.0f, 20.0f), ImGuiCond_Always, ImVec2(0.0f, 0.0f));
		ImGui::SetNextWindowBgAlpha(0.55f);
		ImGui::Begin("RpcControlHUD", nullptr, flags);
		ImGui::TextColored(ImVec4(1.0f, 0.8f, 0.2f, 1.0f), "RPC操縦中 (F9で解除)");
		ImGui::End();
		});

	// リプレイ中の画面(REPLAY の札・得点者の札・A スキップ・前後の暗転)は hud/elements/ReplayHud(Hud2D)が描く(⑦の A、2026-11-24)。
	// 以前ここにあった Debug ビルドだけの仮の表示(ReplayDebugHUD)は消した。メニューバーの「リプレイ」の調整ウインドウは残している。

	// キックオフのカウントダウン(画面の中央の「3・2・1」と「GO!」)は hud/elements/KickoffCountdownHud(Hud2D)が描く(⑦、2026-11-24)。
	// 以前ここにあった ImGui の仮の数字(KickoffCountdownHUD)は消した。得点・時間のスコアボードは hud/elements/ScoreboardHud。

	// --- 演出システムの2D部分(「GOAL!」の文字・画面フラッシュなど) ----------------
	// HUDと同じImGuiのフレームの中で描く(Hud2Dは前面に描く)。RedistHUDFunctionなのでF1トグルの影響を受けず、
	// Releaseビルドでも出る。演出システムはdrawで作られるので、作られる前(最初のdraw前)は何もしない。
	DebugUI::RedistHUDFunction([this]() {
		if (EffectSystem::PeekStats().created && !IsLoadHolding()) {
			EffectSystem::Get().Draw2D();
		}
		});

	// --- ポーズ画面(menu/PauseMenu) ----------------------------------------------
	// 「セレクトに戻る」に確認を挟むのはボット戦だけ(トレーニングは確認なしで戻る)。他のHUDより後に登録して、いちばん上に描く
	// (Hud2Dの前面。暗転は画面全体)。RedistHUDFunctionなのでF1やReleaseに関係なく出る。
	{
		Menu::PauseMenu::Config pauseConfig;
		pauseConfig.confirmBeforeLeave = (m_mode == GameMode::VsBot);
		// (2026-12-16、⑧ H)VS ボット(プレイ・観戦)の「試合をやめる」は VS ボット設定へ、トレーニングの「セレクトに戻る」はセレクトへ。
		pauseConfig.leaveToSelect = [this]() { if (m_mode == GameMode::VsBot) { LeaveToVsBotSetup(); } else { LeaveToSelect(); } };
		m_pauseMenu.Init(pauseConfig);
		DebugUI::RedistHUDFunction([this]() { m_pauseMenu.Draw(); });
	}

	// --- 入場直後のロード画面の待ち(scene/LoadingScreen。2026-11-28) -----------------------------------
	// メニューの決定からロード画面(LoadingScene)を通って来たときだけ待つ(ほかの入口=ヘッドレス・--arena・GOTO_SCENE・LOAD_ARENA_SCENE は待たない)。
	// いちばん最後に登録して、ほかの HUD の上に描く: 待ちの間はロード画面(最後は黒へ)、フェードインの間は黒をアリーナの上に重ねる。
	m_loadEntered = LoadingScreen::ConsumeHandoff();
	m_loadPhase = m_loadEntered ? LoadingScreen::Phase::Hold : LoadingScreen::Phase::None;
	m_loadPhaseTime = 0.0f;
	m_loadLiveDrawNoted = false;
	DebugUI::RedistHUDFunction([this]() {
		switch (m_loadPhase) {
		case LoadingScreen::Phase::Hold:
			LoadingScreen::Draw(0.0f);
			break;
		case LoadingScreen::Phase::FadeOut:
			LoadingScreen::Draw(m_loadPhaseTime / LoadingScreen::kFadeOutSeconds);
			break;
		case LoadingScreen::Phase::FadeIn:
			LoadingScreen::DrawBlack(1.0f - m_loadPhaseTime / LoadingScreen::kFadeInSeconds);
			break;
		default:
			break;
		}
		});
}

void ArenaScene::UpdateLoadHold(uint64_t deltaMicroseconds)
{
	if (m_loadPhase == LoadingScreen::Phase::Hold) {
		// 決定からの経過(ロード画面のシーンの分と、読み込みで止まったフレームの分を含む)が最低表示時間に達したら、黒へ消え始める。
		LoadingScreen::AddElapsed(deltaMicroseconds);
		if (LoadingScreen::Elapsed() >= LoadingScreen::kMinSeconds) {
			m_loadPhase = LoadingScreen::Phase::FadeOut;
			m_loadPhaseTime = 0.0f;
		}
	} else if (m_loadPhase == LoadingScreen::Phase::FadeOut) {
		m_loadPhaseTime += std::min(static_cast<float>(deltaMicroseconds) * 1.0e-6f, 0.1f);
		if (m_loadPhaseTime >= LoadingScreen::kFadeOutSeconds) {
			// 黒になった。次の update から試合が進む(キックオフの3秒はフェードインの始まりから数える)。
			m_loadPhase = LoadingScreen::Phase::FadeIn;
			m_loadPhaseTime = 0.0f;
		}
	}
}

bool ArenaScene::CheckGoalAndRespawn()
{
	// NOTE(修正): ゴール演出・キックオフのカウントダウン中は、この判定自体を素通りする。
	// 以前はこのガードが無く、ゴール演出中はボールをあえて動かさずゴールの中に置いた
	// ままにしている(update()参照)せいで、この関数が毎フレーム再度「ゴールが成立した」
	// と検知してしまい、StartGoalCelebration()が毎フレーム呼ばれてタイマーが0へ
	// リセットされ続け、得点が際限なく加算されたままゴール演出が永久に終わらない
	// (=試合が完全にフリーズする)という重大な不具合があった。
	if (m_goalCelebrationActive || m_kickoffActive) {
		return false;
	}

	// NOTE(更新): アリーナの奥壁には実際に切り抜かれたゴール開口部ができている
	// (Arena::GoalHalfWidth/GoalHeight/GoalDepthおよびArenaGeometry.cppを参照)。そのため、
	// 単に壁面に触れたかどうかではなく、ボールがゴールライン(壁面を越えた側の近い方の端)を
	// 完全に通過したかどうかを判定している。実際に開口部がある以上、壁面に「触れる」ことは
	// 開口部のすぐ横をかすめるような場合など、ゴールマウスの外側にいながら正当に起こり得るため。
	// 両端をチェックしている: +Zは「アウェイ」ゴール(ArenaGeometry.cppで定義されている
	// Arena自身のオレンジ/アウェイ側の壁の色分けと対応。車が攻める側)、-Zは「ホーム」ゴール
	// (青、車がそこを背にしてスポーンする側=守る側)。
	const Vector3 ballPos = m_ball.GetPosition();
	const float ballRadius = m_ball.GetRadius();
	const float halfDepth = Arena::FieldDepth * 0.5f;

	// NOTE(修正): 以前はm_arena.GoalHeight(要求値そのもの)を基準にしていたが、実際の
	// 開口部はランプの階層境界にスナップされるため要求値より高くなることがある
	// (Arena::GetEffectiveGoalHeight()自身のコメント参照)。FloorRampRadius/
	// CeilingRampRadiusを大きく調整した組み合わせでは、ボールが見た目上・物理的には
	// 正当に開口部を通過しているのにこの判定だけが古い(低い)高さのままで、ゴールと
	// 認識されずネットの中に閉じ込められる不整合があったため、常にArena側が実際に
	// 生成した高さを問い合わせるようにした。
	const bool withinGoalWindow = std::fabs(ballPos.x) < m_arena.GoalHalfWidth
		&& ballPos.y < m_arena.GetEffectiveGoalHeight();
	const bool crossedAwayLine = (ballPos.z - ballRadius) >= halfDepth;
	const bool crossedHomeLine = (ballPos.z + ballRadius) <= -halfDepth;

	if (!withinGoalWindow || (!crossedAwayLine && !crossedHomeLine)) {
		return false;
	}

	// 演出システムへの知らせ(gameplay/GameEvents.h)。ゴールが成立した瞬間に1回だけ(祝福・キックオフ中はこの関数の先頭で素通りする)。
	// トレーニングでも積む(valueでモードを区別する)。アウェイ(+Z)のゴールに入ればホーム(team 0)の得点。
	{
		GameEvents::Event goal;
		goal.type = GameEvents::Type::GoalScored;
		goal.team = crossedAwayLine ? 0 : 1;
		goal.value = (m_mode == GameMode::VsBot) ? 1 : 0;
		goal.position = ballPos;
		goal.normal = m_ball.GetVelocity();
		goal.strength = goal.normal.Length();
		// ゴール爆発の種類と形の種(2026-11-25): ゴール1回につきここで1度だけ決めて出来事に入れる。演出とサウンドは同じ値を読む(種類ごとの分岐は書かない)。
		if (m_titleBackdrop) {
			// タイトルの背景: 背景専用の乱数(試合の GoalExplosionStyle::Pick / NextSeed・直前の種類には触れない)。種類はプレイヤーの設定、ランダムなら一様に。
			const int setting = GoalExplosionStyle::Setting();
			goal.variant = (setting >= 0 && setting < GoalExplosionStyle::Count) ? setting
				: std::uniform_int_distribution<int>(0, GoalExplosionStyle::Count - 1)(m_titleExplosionRng);
			goal.seed = static_cast<uint32_t>(m_titleExplosionRng());
			if (goal.seed == 0) goal.seed = 0x9E3779B9u;
			m_titleLastGoalEvent = goal;
		} else {
			goal.variant = GoalExplosionStyle::Pick();
			goal.seed = GoalExplosionStyle::NextSeed();
		}
		m_replayGoalVariant = goal.variant;
		m_replayGoalSeed = goal.seed;
		m_replayGoalStrength = goal.strength;
		GameEvents::Publish(goal);
	}

	// NOTE(更新): トレーニングモードには得点・ゴール演出・キックオフのカウントダウンが
	// 存在しないため、ゴールライン通過を検知したら即座に車・ボールを元の位置へ戻すだけ
	// (StartKickoff()は呼ばない——m_kickoffActiveをtrueにすると入力停止のカウントダウンが
	// 始まってしまうため)。
	// 得点者の記録(gameplay/BallTouchHistory.h)。ゴール判定そのもの・チームの得点は変えない。個人のGOALSは MatchState(ボット戦だけ)。
	{
		// 段階D2(計測用。動きには影響しない): 失点したチームのボットへ知らせる(セーブで止めたか失点したかを数える)。
		{
			const int conceding = crossedAwayLine ? 1 : 0;
			for (int s = 0; s < m_carCount; ++s) {
				if (!IsHumanSlot(s) && m_slots[s].team == conceding) m_ais[s].NoteGoalAgainst();
			}
		}
		GoalRecord record = m_touchHistory.ResolveGoal(crossedAwayLine ? 0 : 1);
		record.training = (m_mode != GameMode::VsBot);
		record.ballSpeed = m_ball.GetVelocity().Length();	// ⑦のリプレイの表示用(GoalScored の strength と同じ値。表示だけで、判定・得点は変えない)
		if (m_mode == GameMode::VsBot && !m_titleBackdrop) {	// タイトルの背景は得点の記録に触れない
			MatchState::GetInstance().RecordGoal(record);
			record = MatchState::GetInstance().GetGoalRecords().back();	// RecordGoalが付けた通し番号を取り込む
		} else {
			record.index = m_goalCount + 1;
		}
		m_lastGoal = record;
		m_hasLastGoal = true;
		++m_goalCount;
#ifdef _DEBUG
		LogGoalRecord(record);
#endif
	}

	// トレーニング(2026-11-20): ボット戦と同じゴール演出(爆風・ボールを外す・1.5秒)に入る。得点・MatchStateには触れない。
	// 演出が終わる(時間切れ・R/Back)と EndTrainingCelebration() が、ボールを戻して車とボールを初期位置へ置く(カウントダウンなし)。
	// 爆風の中心(2026-11-22): ボールの中心がゴールラインの面を通った点(判定のフレームのボールは線から約0.74〜1.08m奥にいる)。
	// ボールを物理ワールドから外す(StartGoalCelebration)前に読む。爆発の見た目の位置(GoalScored の position=ballPos)は変えない。
	const Vector3 blastCenter = GoalBlast::GoalLineCenter(ballPos, m_ball.GetVelocity(), crossedAwayLine ? halfDepth : -halfDepth);
	if (m_mode != GameMode::VsBot) {
		ApplyGoalBlast(blastCenter, crossedAwayLine);
		StartGoalCelebration();
		return true;
	}

	// NOTE(更新): 試合時間・キックオフの導入により、ゴールが成立してもこのシーンからは
	// 抜けなくなった。アウェイゴール(車が攻める側)に決まればホーム(プレイヤー側)の得点、
	// ホームゴールに決まればアウェイ側の得点として加算し(対戦相手AIがまだいない現時点では
	// 事実上オウンゴールに相当するが、AI実装後もそのまま使える形にしてある)、ゴール演出を
	// 開始する(演出終了後、自動的にキックオフへ戻る。StartGoalCelebration参照)。試合
	// そのものが終わるのは試合時間が0になってボールが床に触れたとき(差があれば)か、オーバータイムの得点の後だけ(update()・ContinueAfterGoal参照)。
	// タイトルの背景: 得点・0秒の待ち・リプレイの印を通さず、爆風と演出(背景の長さ)だけ。終わると update が直接キックオフへ戻す。
	if (m_titleBackdrop) {
		++m_titleBackdropGoals;
		ApplyGoalBlast(blastCenter, crossedAwayLine);
		StartGoalCelebration();
		return true;
	}
	if (crossedAwayLine) {
		MatchState::GetInstance().AddHomeScore();
	} else {
		MatchState::GetInstance().AddAwayScore();
	}
	// 0秒の待ちの間のゴール(2026-12-06): 得点にする。待ちはここで終わり(時計は0のまま)、演出・リプレイの後に ContinueAfterGoal が
	// 差があればリザルト、同点ならオーバータイムへ進める。
	MatchState::GetInstance().EndZeroWait();

	// リプレイ(⑧): ゴールの時刻(直前に記録したフレーム=このフレーム)と、爆発の見た目の位置・色を覚える。ゲームの状態は変えない。
	m_replay.MarkGoal();
	m_replayGoalBallPos = ballPos;
	m_replayGoalTeam = crossedAwayLine ? 0 : 1;

	// ゴールの爆風: 爆発の見た目(GoalScoredで始まる)と同じフレームに、ゴールラインの面の中心から球の範囲の車を吹き飛ばす。
	ApplyGoalBlast(blastCenter, crossedAwayLine);
	StartGoalCelebration();
	return true;
}

void ArenaScene::LeaveToSelect()
{
	// 手順と順番は変えない: 先にUiバス以外の音を止め(ResetScene)、そのあと「戻る」の音を鳴らす(先に鳴らすとフェードされて消える)。
	// SceneManager は切り替え前のシーンの dispose() を呼ばないので、音の停止はここで直接行う(既知の問題(H))。
	m_leavingToSelect = true;
	m_pauseMenu.Close();
	m_resumeInputLatch = false;
	Sound::SetPaused(false);	// ポーズのSfx無音を解除(ResetSceneも解除するが、順番に頼らず明示する)
	Sound::ResetScene();
	Sound::PlayUi(Sound::UiSound::Back);
	SelectScene::ReturnToSelect();	// 戻るときの寄り(2026-12-16、⑥の段階1)を始めてからセレクトへ(ヘッドレスは切り替えるだけ)
}

void ArenaScene::LeaveToVsBotSetup()
{
	// (2026-12-16、⑧ H)VS ボットの試合を「試合をやめる」でやめた: VS ボット設定へ戻る(もう1試合を始めやすくするため)。やめた試合の人数とモードを
	// 選んだ状態で、カーソルは「試合開始」。入るときのフェード(E)と画面名 VS BOT つき、F の寄りは使わない(車がいるのはセレクトだけ)。
	// 音の手順と順番は LeaveToSelect と同じ(先にUiバス以外の音を止め、そのあと「戻る」の音)。
	m_leavingToSelect = true;
	m_pauseMenu.Close();
	m_resumeInputLatch = false;
	Sound::SetPaused(false);
	Sound::ResetScene();
	Sound::PlayUi(Sound::UiSound::Back);
	VsBotSetupScene::ReturnFromMatch(m_teamSize, m_spectate);	// ヘッドレスは切り替えるだけ
}
const char* ArenaScene::TrainingResetBlockedReason() const
{
	if (m_mode == GameMode::VsBot) return "vsbot";
	if (m_pauseMenu.IsOpen()) return "paused";
	if (m_kickoffActive) return "kickoff";
	// ゴール演出中(トレーニング)は拒否しない: R / Back は演出を打ち切ってすぐリセットする(EndTrainingCelebration)。
	if (m_rebindDevice != RebindDevice::None) return "rebind";
	return nullptr;
}

bool ArenaScene::DebugRequestTrainingReset(std::string& reason)
{
	const char* blocked = TrainingResetBlockedReason();
	if (blocked != nullptr) {
		reason = blocked;
		return false;
	}
	m_debugTrainingResetRequest = true;
	reason.clear();
	return true;
}

bool ArenaScene::DebugPause(int on, const std::string& menuCommand)
{
	if (!menuCommand.empty()) {
		Menu::MenuInput in;
		if (menuCommand == "up") in.up = true;
		else if (menuCommand == "down") in.down = true;
		else if (menuCommand == "left") in.left = true;
		else if (menuCommand == "right") in.right = true;
		else if (menuCommand == "confirm") in.confirm = true;
		else if (menuCommand == "cancel") in.cancel = true;
		else if (menuCommand == "close") in.close = true;
		else if (menuCommand == "tab_prev") in.tabPrev = true;
		else if (menuCommand == "tab_next") in.tabNext = true;
		else if (menuCommand == "rclick") in.rightClick = true;			// 右クリック(B と同じ)
		else if (menuCommand == "xbutton") in.sideClick = true;			// サイドボタン(B と同じ)
		else if (menuCommand.rfind("guide_", 0) == 0) in.guideClickKey = menuCommand.substr(6);	// ガイドのクリック(A/B/LB/RB)
		else return false;
		m_debugMenuInput = in;
	}
	if (on == 1) {
		m_pauseMenu.Open();
		Sound::SetPaused(true);
	} else if (on == 0) {
		m_pauseMenu.Close();
		Sound::SetPaused(false);
		m_resumeInputLatch = false;
		m_debugMenuInput.reset();
	}
	return true;
}

void ArenaScene::StartGoalCelebration()
{
	m_goalCelebrationActive = true;
	m_goalCelebrationTimer = 0.0f;
	// ボールは爆発して消えた扱い: 物理ワールドから外す(演出中は車に押されず、BallHit・接触履歴・2点目が起きない)。位置はゴールの中のまま
	// (カメラ・矢印などは今の位置を読み続ける)で、描かない。キックオフ(StartKickoff)で、外す前の衝突のグループ・マスクのまま戻す。
	m_ball.SetInWorld(false);
}

void ArenaScene::EndTrainingCelebration()
{
	// 演出が終わる唯一の出口(トレーニング): 時間切れとR/Backの打ち切りの両方がここを通る。演出中でなければ何もしない(二重に戻さない)。
	if (!m_goalCelebrationActive) {
		return;
	}
	m_goalCelebrationActive = false;
	m_goalCelebrationTimer = 0.0f;
	m_endedCelebrationThisFrame = true;	// このフレームは車の入力とボットのAIを止める(置いた直後に速度が付かないように)
	m_ball.SetInWorld(true);	// 外す前のグループ・マスクのまま戻す。先に戻してから位置を決める(戻っていれば何もしない)
	m_car.ResetTo(m_carSpawnPosition, m_carSpawnYaw);
	m_ball.ResetTo(m_ballSpawnPosition);
	if (m_carCount > 1) {
		m_bots[0].ResetTo(m_slots[1].spawnPosition, m_slots[1].spawnYaw);	// デバッグ用ボット(爆風で飛ばされている)
	}
	ResetBotsForKickoff();	// 2026-12-11: debug bot state (same as kickoff)
	m_boostPads.Reset();	// 置き直しと一緒にブーストパッドも全部取れる状態に戻す
	m_touchHistory.Clear();	// ボールを置き直したので、接触の履歴も消す(最後のゴールの記録は m_lastGoal に残る)
	// ボット戦のキックオフ開始と同じ出来事を1回だけ積む(カウントダウンは無い)。読むのは、演出の取り消しとゴールの音の停止だけ。
	PublishFlowEvent(GameEvents::Type::KickoffStart);
}

// =====================================================================================================
// ゴール後のリプレイ(⑧ gameplay/GoalReplay。2026-11-23)
//   流れ(ボット戦・観戦だけ): ゴール → 演出(m_goalCelebrationActive。今のまま)→ StartReplay → UpdateReplay(毎フレーム)→ EndReplay → StartKickoff。
//   リプレイの間は update が UpdateReplay の後で戻るので、物理・車・ボット・アシスト・ゴール判定・試合時間・接触履歴は進まず、出来事も積まれない。
//   描画は Car / Ball の描画の上書き(SetDrawOverride)で記録の値を使う。物理の剛体は動かさない。ボールは演出から引き続き物理の世界の外。
//   リプレイを抜ける経路: 時間切れ・飛ばす(EndReplay → StartKickoff)、RESET_MATCH(StartKickoff)、ポーズからの退出・GOTO_SCENE・本物の終了(新しいシーン)。
//   どれもボールを戻すのは StartKickoff の1か所(Ball::SetInWorld は状態が同じなら何もしない)。
// =====================================================================================================
void ArenaScene::RecordReplayFrame(float deltaSeconds)
{
	// ボット戦と観戦だけ記録する(トレーニングにはリプレイが無い)。リプレイの有効・無効に関係なく記録する(途中で有効にしても使えるように。1フレーム約360バイトのコピーだけ)。
	if (m_mode != GameMode::VsBot) {
		return;
	}
	GoalReplay::Frame frame;
	frame.carCount = std::min(m_carCount, GoalReplay::kMaxCars);
	for (int s = 0; s < frame.carCount; ++s) {
		frame.cars[s] = CarAt(s).MakeReplayPose();
	}
	frame.ball = m_ball.MakeReplayPose();
	m_replay.Record(deltaSeconds, frame);
}

bool ArenaScene::StartReplay()
{
	if (m_mode != GameMode::VsBot) {
		return false;
	}
	const GoalReplay::Params& params = GoalReplay::GetParams();
	if (!m_replay.BeginPlayback(params.preSeconds, params.postSeconds)) {
		return false;	// 記録・ゴールが無い(呼び出し側はそのままキックオフへ)
	}
	m_replayActive = true;
	++m_replayCount;
	m_replayBurstTriggered = false;
	// サウンドへの合図(2026-11-25): リプレイが始まった(ゴールの音を0.3秒のフェードで止める規則がこれを読む)。ゲーム側は知らせるだけ。
	// この後に積む ReplayGoalBurst の音は止めない(出来事は積んだ順に読まれ、止める規則はそのとき鳴っている声だけを止める)。
	{
		GameEvents::Event replayStart;
		replayStart.type = GameEvents::Type::ReplayStart;
		GameEvents::Publish(replayStart);
	}
	// 仮のカメラが追う車: 得点者 → 最後に触れた車 → スロット0。
	int focus = 0;
	if (m_hasLastGoal) {
		if (m_lastGoal.scorerSlot >= 0) {
			focus = m_lastGoal.scorerSlot;
		} else if (m_lastGoal.lastToucherSlot >= 0) {
			focus = m_lastGoal.lastToucherSlot;
		}
	}
	if (focus < 0 || focus >= m_carCount) {
		focus = 0;
	}
	m_replayFocusSlot = focus;
	// 観戦のディレクターの自由な位置のカメラ(寄りの絵・真上の絵)が残っていれば外す(リプレイのカメラの上に残らないように。2026-12-15)。
	if (m_camera.PoseOverrideActive()) {
		m_camera.SetPoseOverride(false, Vector3(), Vector3(), Vector3(0.0f, 1.0f, 0.0f), 90.0f);
	}
	m_replaySavedCameraMode = m_camera.GetMode();
	m_camera.SetMode(CameraChase::Mode::BallCam);
	// ライブのブーストの煙・火花を消す(リプレイの車の位置へ粒子が伸びないように)。演出システムが作られていなければ(ヘッドレス)何もしない。
	EffectSystem::ResetForNewScene();
	ApplyReplayPose();
	UpdateReplayCamera(0.0f);
	return true;
}

void ArenaScene::UpdateReplay(float deltaSeconds)
{
	// 飛ばす: ジャンプのキー・ボタンの「押した瞬間」だけ(リプレイに入る前から押し続けているボタンでは飛ばない)。RPC は skip=1 か held の押した瞬間。
	CInputManager& input = CInputManager::GetInstance();
	const bool skip = m_debugReplaySkipRequest || m_debugReplaySkipEdge || ReplaySkipTriggered(input);
	m_debugReplaySkipRequest = false;
	if (skip) {
		++m_replaySkipCount;
		EndReplay(true);
		return;
	}
	if (!m_replay.AdvancePlayback(deltaSeconds)) {
		++m_replayFinishedCount;
		EndReplay(false);
		return;
	}
	ApplyReplayPose();
	UpdateReplayCamera(deltaSeconds);
}

void ArenaScene::ApplyReplayPose()
{
	GoalReplay::Frame frame;
	if (!m_replay.Sample(m_replay.PlaybackTime(), frame)) {
		return;
	}
	m_replayCurrent = frame;
	const int n = std::min(frame.carCount, m_carCount);
	for (int s = 0; s < n; ++s) {
		CarAt(s).SetDrawOverride(frame.cars[s]);
	}
	m_ball.SetDrawOverride(frame.ball);
	// 再生の時刻がゴールの時刻に達したら、ゴール爆発(見た目と音)をもう一度出す合図を積む(1回だけ。2026-11-25に、draw からの
	// EffectSystem::SpawnByName("goal_burst") をこの出来事に置き換えた)。元のゴールと同じ種類・種・速さ・位置・チーム。GoalScored とは別の種類。
	if (!m_replayBurstTriggered && m_replay.HasGoal() && m_replay.PlaybackTime() >= m_replay.GoalTime() - 1.0e-6) {
		m_replayBurstTriggered = true;
		GameEvents::Event burst;
		burst.type = GameEvents::Type::ReplayGoalBurst;
		burst.team = m_replayGoalTeam;
		burst.value = 1;
		burst.position = m_replayGoalBallPos;
		burst.strength = m_replayGoalStrength;
		burst.variant = m_replayGoalVariant;
		burst.seed = m_replayGoalSeed;
		GameEvents::Publish(burst);
	}
}

void ArenaScene::EndReplay(bool skipped)
{
	(void)skipped;
	// 終わった後、飛ばすボタン(ジャンプ)を離すまで車の入力を空にする(飛ばしたときも、最後まで再生したときも。押しっぱなしのジャンプが
	// キックオフの後に入らないように)。押していなければ次の入力の読み取りですぐ解除される。
	m_replaySkipLatch = true;
	// 時計が0(0秒のゴール)かオーバータイムなら、差があればリザルト・同点ならオーバータイムのキックオフ(2026-12-06)。それ以外はキックオフ。
	// どちらのキックオフも StartKickoff の先頭で StopReplay(状態と描画の上書きを消す)→ ボールを物理の世界へ戻す → 配置。
	if (ContinueAfterGoal()) {
		return;	// リザルトへ切り替わった(呼んだ側の UpdateReplay → update はすぐ戻る)
	}
	m_kickoffAfterReplay = true;	// ⑦の暗転の表示用(このキックオフはリプレイの後。StartKickoff の先頭で下ろしてから立てる。流れは変えない)
}

void ArenaScene::StopReplay()
{
	m_car.ClearDrawOverride();
	for (Car& bot : m_bots) {
		bot.ClearDrawOverride();
	}
	m_ball.ClearDrawOverride();
	if (!m_replayActive) {
		return;
	}
	m_replayActive = false;
	m_replay.EndPlayback();
	// カメラのモードを入る前へ戻す。観戦は追う車のボールカメラへ1コマでカットする(2026-12-15 に 0.4秒のブレンドから替えた。
	// 次の update のカメラの区間で Cut して追う車の向きを一度渡し直し、その後にディレクターが寄りの絵へ切り替える)。
	if (m_spectate) {
		m_camera.SetMode(FollowedCarUsesBallCam() ? CameraChase::Mode::BallCam : CameraChase::Mode::CarCam);
		m_specCutPending = true;
	} else {
		m_camera.SetMode(m_replaySavedCameraMode);
	}
	EffectSystem::ResetForNewScene();	// リプレイの車の位置に残ったブーストの煙・火花を消す(作られていなければ何もしない)
}

void ArenaScene::UpdateReplayCamera(float deltaSeconds)
{
	// ④が差し替える(リプレイ用のカメラ)。今は仮: 記録から補間した値(m_replayCurrent)の車 m_replayFocusSlot を、ボールカムで追う。
	// 物理の位置は止まっているので、カメラへ渡すのは必ず記録の値(車の位置・向き・接地、ボールの位置)。
	// ④が使える値: m_replayCurrent(今描いている全車とボールの位置・向き・速度)、m_replay(記録の全フレーム・ゴールの時刻・再生の時刻)、
	// m_lastGoal(得点者・最後に触れた車・ゴール時点の接触履歴のコピー)、m_replayFocusSlot(今追っている車)。
	const GoalReplay::CarPose& car = m_replayCurrent.cars[std::clamp(m_replayFocusSlot, 0, GoalReplay::kMaxCars - 1)];
	const Vector3 forward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), car.rotation);
	const Vector3 right = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), car.rotation);
	const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), car.rotation);
	m_camera.SetTargetPosition(car.position);
	if (car.canDrive) {
		m_camera.SetTargetYaw(std::atan2(forward.x, forward.z));
		m_camera.SetTargetOrientationBasis(forward, right, up);
	}
	m_camera.SetTargetAirborne(!car.canDrive);
	m_camera.SetTargetDrift(0.0f, 0.0f);
	m_camera.SetBallPosition(m_replayCurrent.ball.position);
	m_camera.SetGoalBounds(m_arena.GoalHalfWidth, m_arena.GetEffectiveGoalHeight(), m_arena.GoalDepth);
	m_camera.Update(deltaSeconds);
}

bool ArenaScene::ReplaySkipTriggered(CInputManager& input) const
{
	// キーボードのジャンプのキー(設定で変えていればその割り当て)。Debug の ImGui に文字を入力している間は数えない。
	const bool typing = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput;
	if (!typing && input.IsKeyTriggered(m_keyBindings.Get(CarAction::Jump))) {
		return true;
	}
	// Xbox のジャンプのボタン(既定 A。本家のリプレイ画面の「A を押してスキップ」)。
	if (input.IsXboxControllerConnected() && input.IsXboxBindingTriggered(m_xboxBindings.Get(XboxAction::Jump))) {
		return true;
	}
	// 汎用ジョイスティック(PS系)のジャンプのボタン(割り当ては推測で未検証)。
	if (!input.IsXboxControllerConnected() && input.IsGenericJoystickConnected()
		&& input.IsJoystickButtonTriggered(m_joystickBindings.Get(JoystickAction::Jump))) {
		return true;
	}
	return false;
}

bool ArenaScene::ReplaySkipHeld(CInputManager& input) const
{
	if (m_debugReplaySkipHeld) {
		return true;
	}
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::Jump))) {
		return true;
	}
	if (input.IsXboxControllerConnected() && input.IsXboxBindingPressed(m_xboxBindings.Get(XboxAction::Jump))) {
		return true;
	}
	if (!input.IsXboxControllerConnected() && input.IsGenericJoystickConnected()
		&& input.IsJoystickButtonPressed(m_joystickBindings.Get(JoystickAction::Jump))) {
		return true;
	}
	return false;
}

void ArenaScene::DebugSetReplay(int enabledOverride, bool skip, int held)
{
	if (enabledOverride >= -1) {
		GoalReplay::EnabledOverride() = enabledOverride;
	}
	if (skip) {
		m_debugReplaySkipRequest = true;
	}
	if (held >= 0) {
		m_debugReplaySkipHeld = (held != 0);
	}
}

std::string ArenaScene::ReplayRpcText() const
{
	char buf[512];
	std::string out;
	const GoalReplay::Params& p = GoalReplay::GetParams();
	std::snprintf(buf, sizeof(buf),
		"replay_active=%d enabled=%d override=%d pre=%.3f post=%.3f frames=%d capacity=%d has_goal=%d goal_time=%.6f oldest_time=%.6f newest_time=%.6f "
		"play_start=%.6f play_end=%.6f play_time=%.6f elapsed=%.6f length=%.6f focus_slot=%d burst=%d count=%d skips=%d finished=%d latch=%d held=%d "
		"celebration=%d kickoff=%d ball_in_world=%d rec_calls=%llu rec_avg_us=%.3f rec_max_us=%.3f car_count=%d goal_variant=%d goal_seed=%u",
		m_replayActive ? 1 : 0, GoalReplay::IsEnabled() ? 1 : 0, GoalReplay::EnabledOverride(), p.preSeconds, p.postSeconds,
		m_replay.Count(), GoalReplay::kCapacity, m_replay.HasGoal() ? 1 : 0, m_replay.GoalTime(), m_replay.OldestTime(), m_replay.NewestTime(),
		m_replay.PlaybackStart(), m_replay.PlaybackEnd(), m_replayActive ? m_replay.PlaybackTime() : 0.0,
		m_replayActive ? m_replay.PlaybackElapsed() : 0.0, m_replayActive ? m_replay.PlaybackLength() : 0.0,
		m_replayFocusSlot, m_replayBurstTriggered ? 1 : 0, m_replayCount, m_replaySkipCount, m_replayFinishedCount,
		m_replaySkipLatch ? 1 : 0, m_debugReplaySkipHeld ? 1 : 0,
		m_goalCelebrationActive ? 1 : 0, m_kickoffActive ? 1 : 0, m_ball.IsInWorld() ? 1 : 0,
		m_replay.RecordCalls(), m_replay.RecordAverageMicroseconds(), m_replay.RecordMaxMicroseconds(), m_carCount, m_replayGoalVariant, m_replayGoalSeed);
	out = buf;
	// 1フレーム分を「車ごと x,y,z,qx,qy,qz,qw,boost,canDrive を ; 区切り / ボール x,y,z,qx,qy,qz,qw,visible」の文字にする。
	const auto frameText = [](const GoalReplay::Frame& f) {
		std::string s;
		char b[200];
		for (int i = 0; i < f.carCount; ++i) {
			const GoalReplay::CarPose& c = f.cars[i];
			std::snprintf(b, sizeof(b), "%s%.5f,%.5f,%.5f,%.6f,%.6f,%.6f,%.6f,%d,%d", i ? ";" : "",
				c.position.x, c.position.y, c.position.z, c.rotation.x, c.rotation.y, c.rotation.z, c.rotation.w, c.boosting ? 1 : 0, c.canDrive ? 1 : 0);
			s += b;
		}
		std::snprintf(b, sizeof(b), "|%.5f,%.5f,%.5f,%.6f,%.6f,%.6f,%.6f,%d",
			f.ball.position.x, f.ball.position.y, f.ball.position.z, f.ball.rotation.x, f.ball.rotation.y, f.ball.rotation.z, f.ball.rotation.w, f.ball.visible ? 1 : 0);
		s += b;
		return s;
	};
	// newest=記録の一番新しいフレーム(試合中は「今描いた値」と同じ)、drawn=リプレイ中に今描いている値(記録から補間した値)。
	GoalReplay::Frame newest;
	if (m_replay.FrameAt(m_replay.Count() - 1, newest)) {
		out += " newest=" + frameText(newest);
	} else {
		out += " newest=none";
	}
	out += m_replayActive ? (" drawn=" + frameText(m_replayCurrent)) : std::string(" drawn=none");
	// 描画の上書きが設定されている車・ボール(1/0。リプレイ中だけ1になるはず)。
	std::string ov = " overrides=";
	for (int s = 0; s < m_carCount; ++s) {
		ov += CarAt(s).HasDrawOverride() ? '1' : '0';
	}
	ov += m_ball.HasDrawOverride() ? "|1" : "|0";
	out += ov;
	return out;
}

int ArenaScene::EffectFocusSlot(int fault) const
{
	// リプレイ中は、仮のカメラが追っている車(UpdateReplayCamera と同じ番号)。
	if (m_replayActive && fault != 1) {
		return (m_replayFocusSlot >= 0 && m_replayFocusSlot < m_carCount) ? m_replayFocusSlot : -1;
	}
	if (m_spectate) {
		// ディレクターの真上の絵のときは、見ている車は無い(2026-12-15。以前はボール単独のとき)。fault=2 はその判断を飛ばす(検査用)。
		if (IsSpectateFreeView() && fault != 2) {
			return -1;
		}
		// 映している車(寄りの絵の車・追う車)。タイトルの背景は追う車。
		const int slot = (!m_titleBackdrop && m_specShownSlot >= 0) ? m_specShownSlot : m_specRig.FollowSlot();
		return (slot >= 0 && slot < m_carCount) ? slot : -1;
	}
	return 0;
}

std::string ArenaScene::EffectFocusRpcText(int fault) const
{
	char buf[256];
	// ball_only= は、2026-12-15 から「ディレクターの真上の絵」(車を映していない)の意味。キーの名前は互換のため残した。
	std::snprintf(buf, sizeof(buf), "focus=%d replay=%d replay_focus=%d spectate=%d ball_only=%d follow=%d car_count=%d fault=%d",
		EffectFocusSlot(fault), m_replayActive ? 1 : 0, m_replayActive ? m_replayFocusSlot : -1, m_spectate ? 1 : 0,
		IsSpectateFreeView() ? 1 : 0, m_spectate ? m_specRig.FollowSlot() : -1, m_carCount, fault);
	return buf;
}

void ArenaScene::ApplyGoalBlast(const Vector3& center, bool scoredInPositiveZGoal)
{
	const GoalBlast::Params& params = GoalBlast::GetParams();
	++m_blastCount;
	m_lastBlastCenter = center;
	// blast_dir(RPC): 中心の真上の車の向き(入ったゴールと反対の水平の向き+仰角)。車ごとの向きは m_lastBlastCarDir。
	m_lastBlastDirection = GoalBlast::Direction(params, GoalBlast::AwayFromGoal(scoredInPositiveZGoal));
	for (int s = 0; s < kMaxCarCount; ++s) {
		m_lastBlastCarDir[s] = Vector3::Zero;
		m_lastBlastDeltaV[s] = Vector3::Zero;
		m_lastBlastDeltaW[s] = Vector3::Zero;
		m_lastBlastLaunched[s] = false;
		m_lastBlastApexCapped[s] = false;
		m_lastBlastUpBeforeCap[s] = 0.0f;
	}
	for (int s = 0; s < m_carCount; ++s) {
		Car& car = CarAt(s);
		const GoalBlast::Result r = GoalBlast::Compute(params, center, scoredInPositiveZGoal, car.GetPosition(), car.GetVelocity());
		m_lastBlastDeltaV[s] = r.deltaV;
		m_lastBlastCarDir[s] = r.direction;
		m_lastBlastApexCapped[s] = r.apexCapped;
		m_lastBlastUpBeforeCap[s] = r.upSpeedBeforeCap;
		if (r.weight <= 0.0f) {
			continue;	// 半径の外: 速度も地上の扱いも変えない
		}
		// アシストと同じ書き方: 速度を直接書く(質量に依らず、速度の変化[m/s]として効く)。壊れる処理は無い。速度の大きさの上限(23m/s)は次の Car::Update が掛ける。
		m_physicsWorld->SetLinearVelocity(car.GetBodyHandle(), r.velocity);
		if (r.launch) {
			// 地上の扱い(面から離れる速度の除去など)で上向きの速度が消されないよう、ジャンプ直後と同じ窓だけ止める。ジャンプとしては扱わない。
			car.NotifyLaunched();
			m_lastBlastLaunched[s] = true;
			// 車体を少しだけ傾ける(2026-11-22): 爆発に近い側(車から中心への水平の向き)が持ち上がる回転の速さを足し、止まるのは空中の減衰に任せる。
			// 打ち上げた車だけ(地上に残る車に足すと、車輪・サスペンションとぶつかって揺れるため)。
			const Quaternion rot = m_physicsWorld->GetRotation(car.GetBodyHandle());
			const Vector3 right = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), rot);
			const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);
			const Vector3 forward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rot);
			const Vector3 dw = GoalBlast::TiltAngularVelocity(params, -r.horizontal, r.weight, right, up, forward, car.GetAirControlDamping());
			m_lastBlastDeltaW[s] = dw;
			if (dw.LengthSquared() > 0.0f) {
				m_physicsWorld->SetAngularVelocity(car.GetBodyHandle(), m_physicsWorld->GetAngularVelocity(car.GetBodyHandle()) + dw);
			}
		}
	}
}

void ArenaScene::ApplyBoostRegenPolicy()
{
	// ボット戦の自然回復は「RegenInMatch」のときだけ(既定オフ=本家と同じ)。トレーニングは今までどおり(Car.ini の値で回復)。
	// Car.ini の値(BoostRegenDelay/Rate)は書き換えない。回復するかどうかの実行時のフラグだけを配る。
	const bool regen = (m_mode != GameMode::VsBot) || BoostPadParams::Get().regenInMatch;
	for (int s = 0; s < m_carCount; ++s) {
		CarAt(s).SetBoostRegenEnabled(regen);
	}
}

void ArenaScene::UpdateBoostPads(float deltaSeconds)
{
	m_padPickups.clear();
	BoostPads::CarSample samples[kMaxCarCount];
	int n = 0;
	for (int s = 0; s < m_carCount; ++s) {
		const Car& car = CarAt(s);
		const RigidBodyHandle h = car.GetBodyHandle();
		const Vector3 pos = m_physicsWorld->GetPosition(h);
		const Quaternion rot = m_physicsWorld->GetRotation(h);
		const Vector3 right = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), rot);
		const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);
		const Vector3 forward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rot);
		samples[n++] = BoostPads::MakeSample(s, pos, right, up, forward, car.GetSize(), car.GetBoostAmount(), car.GetBoostCapacity());
	}
	m_boostPads.Update(deltaSeconds, samples, n, m_padPickups);
	for (const BoostPads::Pickup& pk : m_padPickups) {
		Car& car = CarAt(pk.slot);
		const float before = car.GetBoostAmount();
		car.AddBoost(pk.amount);	// 容量(100)で頭打ち
		const float gained = car.GetBoostAmount() - before;
		m_lastPadPickupAmount = gained;
		const BoostPads::Pad& pad = m_boostPads.GetPad(pk.pad);
		GameEvents::Event e;
		e.type = GameEvents::Type::BoostPickup;
		e.slot = pk.slot;
		e.value = pad.big ? 1 : 0;
		e.team = pk.pad;		// パッドの番号(0〜5=大、6〜33=小)
		e.position = pad.position;
		e.strength = gained;	// 実際に増えた量
		GameEvents::Publish(e);
	}
}

std::string ArenaScene::BoostPadsRpcText() const
{
	std::string out;
	char buf[256];
	const BoostPadParams& p = BoostPadParams::Get();
	int active = 0;
	for (int i = 0; i < BoostPads::kPadCount; ++i) {
		active += m_boostPads.GetPad(i).active ? 1 : 0;
	}
	const BoostPadView::Stats view = BoostPadView::GetStats();
	std::snprintf(buf, sizeof(buf),
		"enabled=%d count=%d big=%d small=%d active=%d pickups=%d last_slot=%d last_pad=%d last_amount=%.3f resets=%d regen0=%d regen_in_match=%d",
		p.enabled ? 1 : 0, BoostPads::kPadCount, BoostPads::kBigCount, BoostPads::kSmallCount, active, m_boostPads.TotalPickups(),
		m_boostPads.LastPickupSlot(), m_boostPads.LastPickupPad(), m_lastPadPickupAmount, m_boostPads.ResetCount(),
		m_car.IsBoostRegenEnabled() ? 1 : 0, p.regenInMatch ? 1 : 0);
	out += buf;
	std::snprintf(buf, sizeof(buf), " small_amount=%.3f big_amount=%.3f small_cd=%.3f big_cd=%.3f kickoff_boost=%.4f",
		p.smallAmount, p.bigAmount, p.smallCooldown, p.bigCooldown, p.kickoffBoost);
	out += buf;
	std::snprintf(buf, sizeof(buf), " cyl_r_small=%.3f cyl_r_big=%.3f cyl_h=%.3f box_small=%.3f box_big=%.3f box_h=%.3f gpu_created=%d draws=%d",
		BoostPads::CylinderRadius(false), BoostPads::CylinderRadius(true), BoostPads::CylinderHeight(),
		BoostPads::BoxHalfWidth(false), BoostPads::BoxHalfWidth(true), BoostPads::BoxHeight(), view.gpuCreated, view.draws);
	out += buf;
	for (int i = 0; i < BoostPads::kPadCount; ++i) {
		const BoostPads::Pad& pad = m_boostPads.GetPad(i);
		std::snprintf(buf, sizeof(buf), " pad%d=%d,%d,%.3f,%.3f,%.3f,%.3f,%d", i, pad.big ? 1 : 0, pad.active ? 1 : 0, pad.cooldown,
			pad.position.x, pad.position.y, pad.position.z, pad.pickups);
		out += buf;
	}
	return out;
}

void ArenaScene::ResetBotsForKickoff()
{
	// Coordinator: everything except the stats. Every slot's BotAI (unused slots are harmless): the new bot's in-progress state;
	// values shared with the old bot only when the new bot runs (BotAI::ResetForKickoff). Random seeds are not reseeded.
	m_botTeam.ResetForKickoff();
	for (BotAI& ai : m_ais) ai.ResetForKickoff();
	m_shotEvalSlot = -1;	// E1 (measurement only): drop a pending "shot on target" check
	m_shotEvalFrames = 0;
}

void ArenaScene::UpdateBotWorld(float deltaSeconds)
{
	BotWorldView& w = m_botWorld;
	w.ballPosition = m_ball.GetPosition();
	w.ballVelocity = m_ball.GetVelocity();
	w.ballRadius = m_ball.GetRadius();
	w.carCount = m_carCount;
	for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
		BotCarView& c = w.cars[s];
		c = BotCarView{};
		if (s >= m_carCount) continue;
		const Car& car = CarAt(s);
		c.valid = true;
		c.team = m_slots[s].team;
		c.position = car.GetPosition();
		c.forward = car.GetTrueForward();
		c.velocity = car.GetVelocity();
		c.yawRate = car.GetAngularVelocity().y;
		c.boost = car.GetBoostAmount();
		c.unlimitedBoost = car.IsUnlimitedBoost();
		c.canDrive = car.CanDrive();
		c.bot = !IsHumanSlot(s);
	}
	w.vsBot = (m_mode == GameMode::VsBot);
	w.pads = w.vsBot ? &m_boostPads : nullptr;
	w.teamSize = m_teamSize;
	w.lastTouchSlot = (m_touchHistory.Count() > 0) ? m_touchHistory.Recent(0)->slot : -1;	// stage G
	w.touchCount = static_cast<int>(m_touchHistory.TotalTouches());
	w.kickoffAge = w.vsBot ? m_kickoffGoAge : -1.0f;
	w.ballTouchedSinceKickoff = m_touchHistory.Count() > 0;
	w.deltaSeconds = deltaSeconds;
	w.ownGoal[0] = OwnGoalOf(0);
	w.ownGoal[1] = OwnGoalOf(1);
	// 段階D: ボールの予測の跳ね返りに使うアリーナの形(ImGui でカーブの半径などを変えても合うように、毎フレーム Arena の値から作る)
	{
		BotDrive::ArenaShape& a = w.arena;
		a.halfWidth = Arena::FieldWidth * 0.5f;
		a.halfDepth = Arena::FieldDepth * 0.5f;
		a.height = Arena::FieldHeight;
		a.cornerBevel = m_arena.CornerBevel;
		a.floorRampRadius = m_arena.FloorRampRadius;
		a.ceilingRampRadius = m_arena.CeilingRampRadius;
		a.goalHalfWidth = m_arena.GoalHalfWidth;
		a.goalHeight = m_arena.GoalHeight;
		a.goalTunnelRadius = m_arena.GoalTunnelRadius;
		a.Prepare();
	}
	m_botTeam.Update(w, m_ais[0].GetSmParams(), m_ais[0].GetReactionDelaySeconds());
	for (int s = 0; s < m_carCount; ++s) {
		m_ais[s].SetWorld(&m_botWorld, &m_botTeam, m_slots[s].team, s);
	}
}

static const char* BotStateAscii(BotAI::StateId id)
{
	switch (id) {
	case BotAI::StateId::Kickoff: return "kickoff";
	case BotAI::StateId::Chase: return "chase";
	case BotAI::StateId::Retreat: return "retreat";
	case BotAI::StateId::BoostPickup: return "boost_pickup";
	case BotAI::StateId::Recover: return "recover";
	case BotAI::StateId::StallRecovery: return "stall";
	case BotAI::StateId::Ready: return "ready";
	case BotAI::StateId::Shadow: return "shadow";
	case BotAI::StateId::JumpIntercept: return "jump";
	case BotAI::StateId::Save: return "save";
	case BotAI::StateId::FlipShot: return "flip";
	case BotAI::StateId::WallHit: return "wall";
	case BotAI::StateId::Rotate: return "rotate";
	case BotAI::StateId::Support: return "support";
	default: return "none";
	}
}

std::string ArenaScene::BotStateRpcText(int slot) const
{
	if (slot < 0 || slot >= m_carCount) return "ERR bad_slot";
	const BotAI& ai = m_ais[slot];
	const BotTeamCoordinator::CarPlan& plan = m_botTeam.Plan(slot);
	const int team = m_slots[slot].team;
	const Vector3 dp = ai.GetDefendPoint();
	const Vector3 ip = plan.intercept.point;
	const Vector3 pb = m_botTeam.PerceivedBallPosition();
	const Vector3 vb = m_botTeam.PerceivedBallVelocity();
	char buf[2200];
	std::snprintf(buf, sizeof(buf),
		"slot=%d team=%d human=%d brain=%s state=%s logical=%s state_seconds=%.3f reason=%d reason_value=%.3f reason_age=%.3f "
		"chaser=%d kickoff_taker=%d shadow_role=%d challenge=%d possessor=%d approach=%.2f team_chaser=%d eta=%.3f mate_best=%.3f opp_best=%.3f intercept_valid=%d intercept=%.3f,%.3f,%.3f intercept_time=%.3f intercept_jump=%d intercept_rise=%.3f "
		"defend=%.3f,%.3f loiter=%d loiter_center=%.3f,%.3f pad=%d perceived_ball=%.3f,%.3f,%.3f perceived_vel=%.3f,%.3f,%.3f predict_count=%d coord_us=%.1f coord_max_us=%.1f pred_bounces=%d pred_goal=%d pred_goal_time=%.3f pred_clearance=%.3f",
		slot, team, IsHumanSlot(slot) ? 1 : 0, ai.GetLastBrain() == BotAI::Brain::Classic ? "old" : "new",
		BotStateAscii(ai.GetStateId()), BotStateAscii(ai.GetLogicalState()), ai.GetStateSeconds(),
		static_cast<int>(ai.GetReason()), ai.GetReasonValue(), ai.GetReasonAge(),
		plan.chaser ? 1 : 0, plan.kickoffTaker ? 1 : 0, plan.shadowRole ? 1 : 0, plan.challenge ? 1 : 0, m_botTeam.PossessorSlot(), m_botTeam.BallApproachSpeed(team), m_botTeam.ChaserOf(team), plan.intercept.eta,
		m_botTeam.BestEtaOfTeam(team, slot), m_botTeam.BestEtaOfTeam(1 - team, -1),
		plan.intercept.valid ? 1 : 0, ip.x, ip.y, ip.z, plan.intercept.ballTime, plan.intercept.jump ? 1 : 0, plan.intercept.riseSeconds, dp.x, dp.z, ai.IsLoitering() ? 1 : 0, ai.GetLoiterCenter().x, ai.GetLoiterCenter().z, ai.GetPadTarget(),
		pb.x, pb.y, pb.z, vb.x, vb.y, vb.z, m_botTeam.Prediction().count,
		m_botTeam.GetStats().updateMicroseconds, m_botTeam.GetStats().maxUpdateMicroseconds,
		m_botTeam.Prediction().bounceCount, m_botTeam.Prediction().goalSide, m_botTeam.Prediction().goalTime,
		(plan.intercept.index >= 0 && plan.intercept.index < m_botTeam.Prediction().count) ? m_botTeam.Prediction().clearance[plan.intercept.index] : -1.0f);
	// 段階D2: セーブ(既存のキーの後ろに足す)
	{
		const BotTeamCoordinator::Threat& th = m_botTeam.ThreatOf(team);
		const BotTeamCoordinator::CarPlan::Save& sv = plan.save;
		const Vector3 sp = sv.intercept.point;
		const Vector3 st = sv.driveTarget;
		char sb[512];
		std::snprintf(sb, sizeof(sb),
			" threat=%d threat_kind=%d threat_time=%.3f threat_pos=%.3f,%.3f,%.3f threat_uncertain=%.3f saver=%d team_saver=%d save_mode=%d save_valid=%d save_point=%.3f,%.3f,%.3f save_time=%.3f save_eta=%.3f save_jump=%d save_target=%.3f,%.3f",
			th.active ? 1 : 0, th.kind, th.time, th.pos.x, th.pos.y, th.pos.z, th.uncertainBounceTime, plan.saver ? 1 : 0, th.saver,
			sv.mode, sv.intercept.valid ? 1 : 0, sp.x, sp.y, sp.z, sv.intercept.ballTime, sv.eta, sv.intercept.jump ? 1 : 0, st.x, st.z);
		std::string out = buf;
		out += sb;
		// 段階E1: 狙いつきの迎撃点(係)と、追うの今の当て方(ボット)。既存のキーの後ろに足す。
		const BotDrive::AimedHit& ah = plan.aim;
		const BotAI::AimView& av = ai.GetAimView();
		char ab[640];
		std::snprintf(ab, sizeof(ab),
			" aim_valid=%d aim_mode=%d aim_time=%.3f aim_eta=%.3f aim_ball=%.3f,%.3f,%.3f aim_dir=%.3f,%.3f aim_push=%.3f,%.3f aim_contact=%.3f,%.3f aim_goal=%.3f,%.3f chase_eta=%.3f"
			" chase_aim=%d chase_contact=%.3f,%.3f chase_approach=%.3f,%.3f chase_near=%d chase_side=%.3f drive_target=%.3f,%.3f aim_mem=%d chase_hold=%.3f",
			ah.valid ? 1 : 0, static_cast<int>(ah.mode), ah.ballTime, ah.eta, ah.ballPoint.x, ah.ballPoint.y, ah.ballPoint.z, ah.shotDir.x, ah.shotDir.z,
			ah.pushDir.x, ah.pushDir.z, ah.contact.x, ah.contact.z, ah.goalPoint.x, ah.goalPoint.z, plan.chaseEta,
			av.mode, av.contact.x, av.contact.z, av.approach.x, av.approach.z, av.nearPhase ? 1 : 0, av.sideOffset, ai.GetLastDriveTarget().x, ai.GetLastDriveTarget().z,
			m_botTeam.AimMemoryValid(slot) ? 1 : 0, av.hold);
		out += ab;
		// E2: flip shot (appended after the existing keys)
		std::snprintf(ab, sizeof(ab), " flip_frames=%d powerslide=%d", ai.GetFlipFrames(), ai.GetDriveDebug().powerslide ? 1 : 0);	// E3: powerslide
		out += ab;
		// stage wall: the wall intercept and the wall state
		const BotAI::WallView& wv = ai.GetWallView();
		out += " kickoff_flip_frames=" + std::to_string(ai.GetKickoffFlipFrames()) + " kickoff_flip_done=" + std::to_string(ai.GetKickoffFlipDone() ? 1 : 0);	// stage F
		out += " map_ready=" + std::to_string(m_botTeam.MapReady() ? 1 : 0);	// stage G: every car has an influence map layer
		std::snprintf(ab, sizeof(ab), " role=%d rotate_back=%d rotate_reached=%d support_valid=%d support_spot=%.2f,%.2f danger=%.2f", plan.role, plan.rotateBack ? 1 : 0,
			ai.GetRotateReached() ? 1 : 0, plan.supportValid ? 1 : 0, plan.supportSpot.x, plan.supportSpot.z, m_botTeam.DangerLevel(m_slots[slot].team));	// stage G
		out += ab;
		std::snprintf(ab, sizeof(ab), " ic_wall=%d ic_wall_edge=%d wall_active=%d wall_shot=%d wall_contact=%.2f,%.2f,%.2f wall_target=%.2f,%.2f,%.2f wall_push=%.3f,%.3f,%.3f wall_cooldown=%.2f",
			plan.intercept.wall ? 1 : 0, plan.intercept.wallEdge, wv.active ? 1 : 0, wv.shot ? 1 : 0, wv.contact.x, wv.contact.y, wv.contact.z,
			wv.target.x, wv.target.y, wv.target.z, wv.push.x, wv.push.y, wv.push.z, ai.GetWallCooldown());
		out += ab;
		return out;
	}
}

std::string ArenaScene::BotStatsRpcText() const
{
	const BotTeamCoordinator::Stats& ts = m_botTeam.GetStats();
	char b[512];
	std::snprintf(b, sizeof(b), "brain=%s cars=%d team_size=%d spectate=%d overlap_blue=%.3f overlap_orange=%.3f chaser_changes=%d,%d coord_avg_us=%.1f coord_max_us=%.1f coord_updates=%d predict_avg_us=%.1f predict_max_us=%.1f threats=%d,%d saver_changes=%d,%d",
		BotAI::ActiveBrain() == BotAI::Brain::Classic ? "old" : "new", m_carCount, m_teamSize, m_spectate ? 1 : 0,
		ts.chaseOverlapSeconds[0], ts.chaseOverlapSeconds[1], ts.chaserChanges[0], ts.chaserChanges[1], ts.updates > 0 ? ts.totalUpdateMicroseconds / ts.updates : 0.0, ts.maxUpdateMicroseconds, ts.updates,
		ts.updates > 0 ? ts.totalPredictMicroseconds / ts.updates : 0.0, ts.maxPredictMicroseconds, ts.threats[0], ts.threats[1], ts.saverChanges[0], ts.saverChanges[1]);
	std::string out = b;
	for (int s = 0; s < m_carCount; ++s) {
		const BotAI::SmStats& st = m_ais[s].GetSmStats();
		std::snprintf(b, sizeof(b), " car%d=human:%d,team:%d,seconds:%.3f,transitions:%d,kickoff:%.3f,chase:%.3f,retreat:%.3f,boost_pickup:%.3f,recover:%.3f,stall:%.3f,classic_attack:%.3f,classic_defend:%.3f,classic_switches:%d,stuck:%.3f,recoveries:%d,ready:%.3f,shadow:%.3f,challenges:%d,challenge_touches:%d,touches:%d,jump_state:%.3f,jumps:%d,jump_touches:%d,save_state:%.3f,saves:%d,save_stops:%d,save_conceded:%d",
			s, IsHumanSlot(s) ? 1 : 0, m_slots[s].team, st.seconds, st.transitions,
			st.stateSeconds[0], st.stateSeconds[1], st.stateSeconds[2], st.stateSeconds[3], st.stateSeconds[4], st.stateSeconds[5],
			st.classicAttackSeconds, st.classicDefendSeconds, st.classicSwitches, st.stuckSeconds, m_ais[s].GetRecoveryCount(),
			st.stateSeconds[6], st.stateSeconds[7], st.challenges, st.challengeTouches, st.touches, st.stateSeconds[8], st.jumps, st.jumpTouches,
			st.stateSeconds[9], st.saves, st.saveStops, st.saveConceded);
		out += b;
		// E1: appended after the existing per-car keys
		std::snprintf(b, sizeof(b), " aim%d=shot_touches:%d,clear_touches:%d,plain_touches:%d,on_target:%d,own_goal_dir:%d,shot_seconds:%.3f,clear_seconds:%.3f",
			s, st.shotTouches, st.clearTouches, st.plainTouches, st.onTarget, st.ownGoalDirected, st.shotSeconds, st.clearSeconds);
		out += b;
		// E2: flip shot
		std::snprintf(b, sizeof(b), " flip%d=flips:%d,flip_touches:%d,flip_speed_avg:%.2f,flip_speed_n:%d,hit_speed_avg:%.2f,hit_speed_n:%d,flip_state:%.3f",
			s, st.flips, st.flipTouches, st.flipSpeedCount > 0 ? st.flipSpeedSum / st.flipSpeedCount : 0.0, st.flipSpeedCount,
			st.hitSpeedCount > 0 ? st.hitSpeedSum / st.hitSpeedCount : 0.0, st.hitSpeedCount, st.stateSeconds[static_cast<int>(BotAI::StateId::FlipShot)]);
		out += b;
		// E3: power slide
		std::snprintf(b, sizeof(b), " ps%d=starts:%d,seconds:%.3f", s, st.powerslides, st.powerslideSeconds);
		out += b;
		// stage G
		std::snprintf(b, sizeof(b), " rot%d=rotate:%.3f,support:%.3f", s, st.stateSeconds[static_cast<int>(BotAI::StateId::Rotate)], st.stateSeconds[static_cast<int>(BotAI::StateId::Support)]);
		out += b;
		// stage F
		std::snprintf(b, sizeof(b), " kick%d=flips:%d,pads:%d", s, st.kickoffFlips, st.kickoffPads);
		out += b;
		// stage wall
		std::snprintf(b, sizeof(b), " wall%d=entries:%d,touches:%d,touches_on_wall:%d,aborts:%d,seconds:%.3f", s, st.wallEntries, st.wallTouches, st.wallTouchesOnWall, st.wallAborts,
			st.stateSeconds[static_cast<int>(BotAI::StateId::WallHit)]);
		out += b;
	}
	// stage G: where the coordinator time goes (parts: predict / intercept / aim / save / map / rest), averages and maxima in microseconds,
	// the parts of the slowest frame, and the frames over 8 ms with the part that was the largest in them.
	{
		const double n = ts.updates > 0 ? static_cast<double>(ts.updates) : 1.0;
		std::snprintf(b, sizeof(b), " parts_avg_us=%.1f/%.1f/%.1f/%.1f/%.1f/%.1f parts_max_us=%.1f/%.1f/%.1f/%.1f/%.1f/%.1f at_max_us=%.1f/%.1f/%.1f/%.1f/%.1f/%.1f at_max_intercepts=%d slow_frames=%d slow_by=%d/%d/%d/%d/%d/%d",
			ts.partTotal[0] / n, ts.partTotal[1] / n, ts.partTotal[2] / n, ts.partTotal[3] / n, ts.partTotal[4] / n, ts.partTotal[5] / n,
			ts.partMax[0], ts.partMax[1], ts.partMax[2], ts.partMax[3], ts.partMax[4], ts.partMax[5],
			ts.partAtMax[0], ts.partAtMax[1], ts.partAtMax[2], ts.partAtMax[3], ts.partAtMax[4], ts.partAtMax[5], ts.interceptsAtMax, ts.slowFrames,
			ts.slowDominant[0], ts.slowDominant[1], ts.slowDominant[2], ts.slowDominant[3], ts.slowDominant[4], ts.slowDominant[5]);
		out += b;
	}
	std::snprintf(b, sizeof(b), " rotations=%d,%d danger=%.2f,%.2f", ts.rotations[0], ts.rotations[1], m_botTeam.DangerLevel(0), m_botTeam.DangerLevel(1));	// stage G
	out += b;
	return out;
}

// 状態名と切り替わった理由の日本語(表示用)。この .cpp は文字コードの3設定つきなので、ここに置く。
static const char* BotStateNameJa(BotAI::StateId id)
{
	switch (id) {
	case BotAI::StateId::Kickoff: return "キックオフ";
	case BotAI::StateId::Chase: return "追う";
	case BotAI::StateId::Retreat: return "戻る";
	case BotAI::StateId::BoostPickup: return "ブースト取り";
	case BotAI::StateId::Recover: return "立て直し";
	case BotAI::StateId::StallRecovery: return "詰まりの回復";
	case BotAI::StateId::Ready: return "構える";
	case BotAI::StateId::Shadow: return "シャドー";
	case BotAI::StateId::JumpIntercept: return "ジャンプで迎撃";
	case BotAI::StateId::Save: return "セーブ";
	case BotAI::StateId::FlipShot: return "フリップで打つ";
	case BotAI::StateId::WallHit: return "壁で打つ";
	case BotAI::StateId::Rotate: return "下がる";
	case BotAI::StateId::Support: return "備える";
	default: return "-";
	}
}

static std::string BotReasonTextJa(BotAI::Reason r, float v)
{
	char b[96];
	switch (r) {
	case BotAI::Reason::KickoffStart: return "キックオフに行く";
	case BotAI::Reason::KickoffNotTaker: return "味方がキックオフ";
	case BotAI::Reason::BallTouched: return "ボールに触れた";
	case BotAI::Reason::KickoffTimeout: return "キックオフの時間切れ";
	case BotAI::Reason::TeamFastest: std::snprintf(b, sizeof(b), "味方より先 %.1f秒", v); return b;
	case BotAI::Reason::FasterThanOpponent: std::snprintf(b, sizeof(b), "相手より先 %.1f秒", v); return b;
	case BotAI::Reason::TeammateFaster: std::snprintf(b, sizeof(b), "味方が先 %.1f秒", v); return b;
	case BotAI::Reason::OpponentFaster: std::snprintf(b, sizeof(b), "相手が先 %.1f秒", v); return b;
	case BotAI::Reason::BoostLow: std::snprintf(b, sizeof(b), "ブーストが少ない %.0f", v); return b;
	case BotAI::Reason::BoostPicked: return "ブーストを取った";
	case BotAI::Reason::PadGone: return "パッドが消えた";
	case BotAI::Reason::NotDriving: return "走れない";
	case BotAI::Reason::Landed: return "接地した";
	case BotAI::Reason::StallStart: return "止まったまま";
	case BotAI::Reason::StallEnd: return "抜け出した";
	case BotAI::Reason::GoalDanger: return "ゴールの危機";
	case BotAI::Reason::OpponentPossess: return "相手がボールを持っている";
	case BotAI::Reason::BallApproach: std::snprintf(b, sizeof(b), "ボールが向かってくる %.1fm/s", v); return b;
	case BotAI::Reason::PossessionLost: return "相手がボールを離した";
	case BotAI::Reason::JumpChosen: std::snprintf(b, sizeof(b), "ジャンプで届く %.1fm", v); return b;
	case BotAI::Reason::JumpLanded: return "着地した";
	case BotAI::Reason::JumpAborted: return "ジャンプをやめた";
	case BotAI::Reason::SaveThreat: std::snprintf(b, sizeof(b), "ゴールまで %.1f秒", v); return b;
	case BotAI::Reason::SaveNearPost: std::snprintf(b, sizeof(b), "ポストに近い %.1f秒", v); return b;
	case BotAI::Reason::SaveBlock: return "最後の手段: ラインで塞ぐ";
	case BotAI::Reason::SaveJump: std::snprintf(b, sizeof(b), "セーブのジャンプ %.1fm", v); return b;
	case BotAI::Reason::FlipChosen: std::snprintf(b, sizeof(b), "フリップで打つ %.1fm/s", v); return b;
	case BotAI::Reason::FlipLanded: return "フリップの後に着地した";
	case BotAI::Reason::WallChosen: return "迎撃点が壁の上";
	case BotAI::Reason::RotateBack: return "1番手を外れて下がる";
	case BotAI::Reason::RotateDone: return "下がり終えた";
	case BotAI::Reason::SupportRole: return "2番手として備える";
	case BotAI::Reason::KickoffPad: return "キックオフの間にパッドを取る";
	case BotAI::Reason::WallLeft: return "迎撃点が壁でなくなった";
	case BotAI::Reason::SaveDone: return "危険が去った";
	default: return "";
	}
}

void ArenaScene::DrawBotDebugOverlay() const
{
#ifdef _DEBUG
	const BotAI::OverlayOptions& opt = BotAI::Overlay();
	if (!opt.enabled && !opt.map) return;
	if (!DebugDraw3D::Begin(opt.foreground)) return;
	// stage G: the influence map. Each floor cell is tinted blue (the viewing team arrives first) or orange (the other team first); the stronger the
	// difference (up to 1.5 s) the more opaque. The viewing team is chosen in the Bot AI window.
	if (opt.map && BotAI::ActiveBrain() == BotAI::Brain::StateMachine && m_botTeam.MapReady()) {
		const int team = std::clamp(opt.mapTeam, 0, 1);
		const float h = m_botTeam.MapCellSize() * 0.5f - 0.15f;
		const int n = m_botTeam.MapCols() * m_botTeam.MapRows();
		const Color mine = (team == 0) ? Color(0.15f, 0.45f, 1.0f, 1.0f) : Color(1.0f, 0.5f, 0.1f, 1.0f);
		const Color theirs = (team == 0) ? Color(1.0f, 0.5f, 0.1f, 1.0f) : Color(0.15f, 0.45f, 1.0f, 1.0f);
		for (int idx = 0; idx < n; ++idx) {
			if (!m_botTeam.MapCellValid(idx)) continue;
			const float m = m_botTeam.MapMargin(team, idx);
			const float a = 0.08f + 0.32f * std::min(1.0f, std::fabs(m) / 1.5f);
			const Color base = (m >= 0.0f) ? mine : theirs;
			const Vector3 c = m_botTeam.MapCellCenter(idx);
			const Vector3 quad[4] = { Vector3(c.x - h, 0.04f, c.z - h), Vector3(c.x + h, 0.04f, c.z - h), Vector3(c.x + h, 0.04f, c.z + h), Vector3(c.x - h, 0.04f, c.z + h) };
			DebugDraw3D::FilledPolygon(quad, 4, Color(base.x, base.y, base.z, a));
		}
	}
	if (!opt.enabled) { DebugDraw3D::End(); return; }
	const Color kChase(1.0f, 0.55f, 0.1f, 1.0f);
	const Color kRetreat(0.3f, 0.65f, 1.0f, 1.0f);
	const Color kPad(1.0f, 0.9f, 0.2f, 1.0f);
	const Color kText(1.0f, 1.0f, 1.0f, 1.0f);
	const bool newBrain = BotAI::ActiveBrain() == BotAI::Brain::StateMachine;
	if (newBrain && opt.prediction && opt.lines) {
		const BotDrive::BallPrediction& pr = m_botTeam.Prediction();
		if (pr.count >= 2) DebugDraw3D::Polyline(pr.pos, pr.count, Color(1.0f, 1.0f, 1.0f, 0.35f), 1.0f);
		// 段階D: 跳ね返った点の印(床=白、壁=水色、天井=紫、床→壁・壁→天井のカーブ=緑、ゴールの口の縁=橙)と、ゴールに入る点の印
		for (int b = 0; b < pr.bounceCount; ++b) {
			const BotDrive::PredictBounce& pb = pr.bounces[b];
			Color c(1.0f, 1.0f, 1.0f, 0.9f);
			switch (pb.surface) {
			case BotDrive::BounceSurface::Wall: c = Color(0.3f, 0.9f, 1.0f, 0.9f); break;
			case BotDrive::BounceSurface::Ceiling: c = Color(0.8f, 0.4f, 1.0f, 0.9f); break;
			case BotDrive::BounceSurface::FloorCurve: case BotDrive::BounceSurface::CeilingCurve: c = Color(0.4f, 1.0f, 0.4f, 0.9f); break;
			case BotDrive::BounceSurface::GoalRim: c = Color(1.0f, 0.6f, 0.1f, 0.9f); break;
			default: break;
			}
			DebugDraw3D::Dot(pb.pos, 5.0f, c);
		}
		if (pr.goalSide >= 0) {
			const Color gc = (pr.goalSide == 0) ? Color(0.3f, 0.6f, 1.0f, 1.0f) : Color(1.0f, 0.55f, 0.1f, 1.0f);
			DebugDraw3D::Dot(pr.goalPos, 8.0f, gc);
			char gb[64];
			std::snprintf(gb, sizeof(gb), "ゴールに入る %.1f秒", pr.goalTime);
			DebugDraw3D::Text(pr.goalPos + Vector3(0.0f, 1.2f, 0.0f), gb, gc);
		}
	}
	for (int s = 0; s < m_carCount; ++s) {
		if (IsHumanSlot(s)) continue;
		const BotAI& ai = m_ais[s];
		const Car& car = CarAt(s);
		const Vector3 p = car.GetPosition();
		const Vector3 head = p + Vector3(0.0f, 1.4f, 0.0f);
		if (ai.GetLastBrain() == BotAI::Brain::Classic) {
			DebugDraw3D::Text(head, ai.IsChasingForStats() ? "今のボット(ボールへ)" : "今のボット(守備)", kText);
			continue;
		}
		const BotAI::StateId st = ai.GetStateId();
		std::string text = BotStateNameJa(st);
		if (st == BotAI::StateId::Chase) {
			const int am = ai.GetAimView().mode;
			text += (am == 1) ? "(シュート)" : (am == 2) ? "(クリア)" : "(そのまま)";
		}
		if (ai.GetDriveDebug().powerslide) text += "(パワースライド)";	// 段階E3
		{	// 段階G: 2v2・3v3 の順番と立つ位置
			const BotTeamCoordinator::CarPlan& rp = m_botTeam.Plan(s);
			if (m_teamSize > 1 && rp.role >= 0) { text += " [" + std::to_string(rp.role + 1) + "番手]"; }
			if (m_teamSize > 1 && rp.supportValid && (rp.role == 1 || rp.role == 2) && opt.lines) DebugDraw3D::FloorCircle(Vector3(rp.supportSpot.x, 0.05f, rp.supportSpot.z), 1.5f, rp.role == 1 ? Color(0.4f, 1.0f, 0.5f, 0.9f) : Color(0.6f, 0.6f, 1.0f, 0.9f), 2.0f);
		}
		if (ai.GetReasonAge() < 1.5f) {
			const std::string reason = BotReasonTextJa(ai.GetReason(), ai.GetReasonValue());
			if (!reason.empty()) text += "\n" + reason;
		}
		const BotTeamCoordinator::CarPlan& plan = m_botTeam.Plan(s);
		if (opt.numbers) {
			const int team = m_slots[s].team;
			char b[128];
			const float mate = m_botTeam.BestEtaOfTeam(team, s);
			const float opp = m_botTeam.BestEtaOfTeam(1 - team, -1);
			if (mate < 1e8f) std::snprintf(b, sizeof(b), "\n自分 %.1f 味方 %.1f 相手 %.1f", plan.intercept.eta, mate, opp);
			else std::snprintf(b, sizeof(b), "\n自分 %.1f 相手 %.1f", plan.intercept.eta, opp);
			text += b;
		}
		DebugDraw3D::Text(head, text.c_str(), kText);
		if (!opt.lines) continue;
		if (plan.saver && (st == BotAI::StateId::Save || st == BotAI::StateId::JumpIntercept)) {
			// 段階D2: セーブ(赤)。止める点の円と、そこからゴールに入る予測の点(段階D の印)への線、車から今の目標への線。
			const Color kSave(1.0f, 0.2f, 0.2f, 1.0f);
			const BotTeamCoordinator::CarPlan::Save& sv = plan.save;
			const BotTeamCoordinator::Threat& th = m_botTeam.ThreatOf(m_slots[s].team);
			const Vector3 tgt(sv.driveTarget.x, 0.05f, sv.driveTarget.z);
			DebugDraw3D::Line(p, tgt, kSave, 2.0f);
			DebugDraw3D::FloorCircle(tgt, 0.6f, kSave, 1.5f);
			if (sv.intercept.valid) {
				const Vector3 ip = sv.intercept.point;
				DebugDraw3D::Dot(ip, 7.0f, kSave);
				DebugDraw3D::FloorCircle(Vector3(ip.x, 0.05f, ip.z), 1.2f, kSave, 2.5f);
				if (th.active) DebugDraw3D::Line(ip, th.pos, Color(1.0f, 0.2f, 0.2f, 0.6f), 1.5f);
			} else if (th.active) {
				DebugDraw3D::Line(tgt, th.pos, Color(1.0f, 0.2f, 0.2f, 0.6f), 1.5f);
			}
			if (th.active && th.kind == 2) DebugDraw3D::Dot(th.pos, 8.0f, Color(1.0f, 0.6f, 0.1f, 1.0f));
		}
		if ((st == BotAI::StateId::Chase || st == BotAI::StateId::JumpIntercept) && plan.intercept.jump && !plan.saver) {
			// ジャンプで届く迎撃点(黄緑): 空中の点と真下の床の点を縦の線で結び、跳ぶまでの秒を出す。
			const Vector3 ip = plan.intercept.point;
			const Color kJump(0.7f, 1.0f, 0.2f, 1.0f);
			DebugDraw3D::Line(p, Vector3(ip.x, 0.05f, ip.z), kJump, 2.0f);
			DebugDraw3D::Line(Vector3(ip.x, 0.05f, ip.z), ip, kJump, 2.0f);
			DebugDraw3D::Dot(ip, 6.0f, kJump);
			DebugDraw3D::FloorCircle(Vector3(ip.x, 0.05f, ip.z), 0.8f, kJump, 1.5f);
			char jb[64];
			if (st == BotAI::StateId::JumpIntercept && ai.IsJumpPressed()) std::snprintf(jb, sizeof(jb), "ジャンプ中");
			else std::snprintf(jb, sizeof(jb), "跳ぶまで %.2f秒", std::max(0.0f, plan.intercept.ballTime - plan.intercept.riseSeconds));
			DebugDraw3D::Text(ip + Vector3(0.0f, 0.6f, 0.0f), jb, kJump);
		} else if (st == BotAI::StateId::WallHit) {
			// 段階「壁」: 車→操作の目標の線、当てる点、押す向きの矢印、予測のボールの点(シュート=橙、クリア=水色)
			const BotAI::WallView& wv = ai.GetWallView();
			const Color kWall = wv.shot ? Color(1.0f, 0.55f, 0.1f, 1.0f) : Color(0.3f, 0.9f, 1.0f, 1.0f);
			DebugDraw3D::Line(p, wv.target, kWall, 2.0f);
			DebugDraw3D::Dot(wv.target, 6.0f, kWall);
			DebugDraw3D::Dot(wv.contact, 8.0f, kWall);
			DebugDraw3D::Line(wv.contact, wv.contact + wv.push * 2.5f, kWall, 3.0f);
			DebugDraw3D::Dot(plan.intercept.point, 5.0f, kChase);
		} else if (st == BotAI::StateId::Chase && ai.GetAimView().mode != 0) {
			// 段階E1: 狙いつきの当て方(シュート=橙、クリア=水色)。車→経由点の線、経由点の点、当てる点の円、ボール→狙う点の線、押す向きの短い矢印。
			const BotAI::AimView& av = ai.GetAimView();
			const Color kAim = (av.mode == 1) ? Color(1.0f, 0.55f, 0.1f, 1.0f) : Color(0.3f, 0.9f, 1.0f, 1.0f);
			const Vector3 ap(av.approach.x, 0.05f, av.approach.z);
			const Vector3 cp(av.contact.x, 0.05f, av.contact.z);
			const Vector3 bp(av.ballPoint.x, 0.9f, av.ballPoint.z);
			DebugDraw3D::Line(p, ap, kAim, 2.0f);
			DebugDraw3D::Dot(ap, 6.0f, kAim);
			DebugDraw3D::FloorCircle(cp, 0.6f, kAim, 2.0f);
			DebugDraw3D::Line(cp, Vector3(cp.x + av.push.x * 2.5f, 0.05f, cp.z + av.push.z * 2.5f), kAim, 3.0f);
			DebugDraw3D::Line(bp, Vector3(av.goalPoint.x, 0.9f, av.goalPoint.z), Color(kAim.x, kAim.y, kAim.z, 0.55f), 1.5f);
			DebugDraw3D::Dot(Vector3(av.goalPoint.x, 0.9f, av.goalPoint.z), 8.0f, kAim);
			if (av.nearPhase) {
				// 当てる点の近く(当てる線に乗る段階)
				DebugDraw3D::Text(cp + Vector3(0.0f, 0.8f, 0.0f), "線に乗る", kAim);
			}
		} else if (st == BotAI::StateId::Chase || st == BotAI::StateId::Kickoff) {
			const Vector3 ip = plan.intercept.point;
			DebugDraw3D::Line(p, ip, kChase, 2.0f);
			DebugDraw3D::Dot(ip, 5.0f, kChase);
			DebugDraw3D::FloorCircle(Vector3(ip.x, 0.05f, ip.z), 1.0f, kChase, 1.5f);
		} else if (st == BotAI::StateId::Retreat) {
			const Vector3 dp = ai.GetDefendPoint();
			const Vector3 lc = ai.GetLoiterCenter();
			DebugDraw3D::FloorCircle(Vector3(dp.x, 0.05f, dp.z), 0.5f, kRetreat, 2.0f);
			DebugDraw3D::FloorCircle(Vector3(lc.x, 0.05f, lc.z), ai.GetSmParams().loiterRadius, kRetreat, ai.IsLoitering() ? 2.5f : 1.0f);
			if (!ai.IsLoitering()) DebugDraw3D::Line(p, Vector3(lc.x, 0.05f, lc.z), kRetreat, 2.0f);
		} else if (st == BotAI::StateId::Ready || st == BotAI::StateId::Shadow) {
			const Color kGuard = (st == BotAI::StateId::Shadow) ? Color(0.9f, 0.3f, 1.0f, 1.0f) : Color(0.3f, 1.0f, 0.5f, 1.0f);
			const Vector3 gp = ai.GetDefendPoint();
			DebugDraw3D::Line(p, Vector3(gp.x, 0.05f, gp.z), kGuard, 2.0f);
			DebugDraw3D::FloorCircle(Vector3(gp.x, 0.05f, gp.z), 1.5f, kGuard, 2.0f);
			const Vector3 pb = m_botTeam.PerceivedBallPosition();
			DebugDraw3D::Line(Vector3(gp.x, 0.05f, gp.z), Vector3(pb.x, 0.05f, pb.z), Color(kGuard.x, kGuard.y, kGuard.z, 0.4f), 1.0f);
		} else if (st == BotAI::StateId::BoostPickup && ai.GetPadTarget() >= 0) {
			const Vector3 pp = m_boostPads.GetPad(ai.GetPadTarget()).position;
			DebugDraw3D::Line(p, Vector3(pp.x, 0.05f, pp.z), kPad, 2.0f);
			DebugDraw3D::FloorCircle(Vector3(pp.x, 0.05f, pp.z), 1.5f, kPad, 2.0f);
		}
	}
	// ボールを持っている車のまわりの輪(白)。
	if (newBrain && opt.lines) {
		const int owner = m_botTeam.PossessorSlot();
		if (owner >= 0 && owner < m_carCount) { const Vector3 op = CarAt(owner).GetPosition(); DebugDraw3D::FloorCircle(Vector3(op.x, 0.05f, op.z), 2.5f, Color(1.0f, 1.0f, 1.0f, 0.9f), 2.5f); }
	}
	DebugDraw3D::End();
#endif
}

std::string ArenaScene::BotDriveRpcText(int slot) const
{
	if (slot < 0 || slot >= m_carCount) return "ERR bad_slot";
	const Car& car = CarAt(slot);
	const BotAI& ai = m_ais[slot];
	const BotDrive::DriveDebug& d = ai.GetDriveDebug();
	const Vector3 target = ai.GetLastDriveTarget();
	const BotDrive::ArrivalQuery q = BotDrive::MakeQuery(car, target);
	const BotDrive::ArrivalEstimate ec = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::TowardTarget);
	const BotDrive::ArrivalEstimate em = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::Magnitude);
	const Vector3 p = car.GetPosition();
	const Vector3 v = car.GetVelocity();
	char buf[1024];
	std::snprintf(buf, sizeof(buf),
		"slot=%d human=%d brain=%s brain_active=%s brain_override=%d brain_startup=%s test_mode=%s test_point=%.3f,%.3f test_arrive=%.2f "
		"target=%.3f,%.3f dist=%.3f angle=%.4f desired=%.3f fwd_speed=%.3f radius_cap=%.3f reversing=%d arrived=%d boost=%d throttle=%.3f steer=%.3f "
		"pos=%.4f,%.4f,%.4f vel=%.4f,%.4f,%.4f yawrate=%.4f boost_amount=%.2f unlimited=%d candrive=%d "
		"eta_comp=%.4f eta_comp_turn=%.4f eta_comp_straight=%.4f eta_comp_v0=%.3f eta_mag=%.4f eta_mag_turn=%.4f eta_mag_straight=%.4f eta_mag_v0=%.3f eta_angle=%.4f eta_reverse=%d",
		slot, IsHumanSlot(slot) ? 1 : 0,
		ai.GetLastBrain() == BotAI::Brain::Classic ? "old" : "new",
		BotAI::ActiveBrain() == BotAI::Brain::Classic ? "old" : "new",
		BotAI::GetBrainOverride(),
		BotAI::StartupBrain() == BotAI::Brain::Classic ? "old" : "new",
		BotAI::GetTestMode() == BotAI::TestMode::Ball ? "ball" : "point",
		BotAI::GetTestPoint().x, BotAI::GetTestPoint().z, BotAI::GetTestArriveSpeed(),
		target.x, target.z, d.distance, d.angle, d.desiredSpeed, d.forwardSpeed, d.radiusCap,
		d.reversing ? 1 : 0, d.arrived ? 1 : 0, d.boost ? 1 : 0, d.throttle, d.steer,
		p.x, p.y, p.z, v.x, v.y, v.z, car.GetAngularVelocity().y, car.GetBoostAmount(), car.IsUnlimitedBoost() ? 1 : 0, car.CanDrive() ? 1 : 0,
		ec.total, ec.turn, ec.straight, ec.startSpeed, em.total, em.turn, em.straight, em.startSpeed, ec.angle, ec.reverse ? 1 : 0);
	// E3: appended after the existing keys
	char pb[96];
	std::snprintf(pb, sizeof(pb), " powerslide=%d test_ps=%d", d.powerslide ? 1 : 0, BotAI::GetTestPowerslide() ? 1 : 0);
	return std::string(buf) + pb;
}

std::string ArenaScene::GoalBlastRpcText() const
{
	std::string out;
	char buf[256];
	IPhysicsWorld::BodyCollisionInfo info;
	const bool haveInfo = m_ball.GetCollisionInfo(&info);
	std::snprintf(buf, sizeof(buf), "ball_in_world=%d ball_info=%d ball_group=%d ball_mask=%d ball_flags=%d ball_user_index=%d ball_activation=%d",
		m_ball.IsInWorld() ? 1 : 0, haveInfo ? 1 : 0, info.filterGroup, info.filterMask, info.collisionFlags, info.userIndex, info.activationState);
	out += buf;
	const Vector3 bp = m_ball.GetPosition();
	const Vector3 bv = m_ball.GetVelocity();
	std::snprintf(buf, sizeof(buf), " ball_pos=%.3f,%.3f,%.3f ball_vel=%.3f,%.3f,%.3f", bp.x, bp.y, bp.z, bv.x, bv.y, bv.z);
	out += buf;
	std::snprintf(buf, sizeof(buf), " celebration=%d kickoff=%d goal_count=%d blast_count=%d blast_center=%.3f,%.3f,%.3f",
		m_goalCelebrationActive ? 1 : 0, m_kickoffActive ? 1 : 0, m_goalCount, m_blastCount,
		m_lastBlastCenter.x, m_lastBlastCenter.y, m_lastBlastCenter.z);
	out += buf;
	std::snprintf(buf, sizeof(buf), " blast_dir=%.4f,%.4f,%.4f celebration_seconds=%.4f celebration_timer=%.4f blast_inner=%.3f",
		m_lastBlastDirection.x, m_lastBlastDirection.y, m_lastBlastDirection.z, GoalBlast::GoalCelebrationSeconds(), m_goalCelebrationTimer,
		GoalBlast::GetParams().innerRadius);
	out += buf;
	out += " cars=";
	for (int s = 0; s < m_carCount; ++s) {
		const Car& car = CarAt(s);
		const Vector3 p = car.GetPosition();
		const Vector3 v = car.GetVelocity();
		const Vector3 w = car.GetAngularVelocity();
		const Vector3& d = m_lastBlastDeltaV[s];
		std::snprintf(buf, sizeof(buf), "%s%d:p=%.3f/%.3f/%.3f:v=%.3f/%.3f/%.3f:w=%.3f/%.3f/%.3f:dv=%.3f/%.3f/%.3f:launched=%d:lifting=%d:wheels=%d",
			s == 0 ? "" : ",", s, p.x, p.y, p.z, v.x, v.y, v.z, w.x, w.y, w.z, d.x, d.y, d.z,
			m_lastBlastLaunched[s] ? 1 : 0, car.IsLaunchSuppressing() ? 1 : 0, car.GetLastWheelsGroundedCount());
		out += buf;
		// 2026-11-22: 直近の爆風で足した回転の速さ(dw)と、今の車体の上・前の向き(傾きの検査用)。
		const Vector3& dw = m_lastBlastDeltaW[s];
		const Quaternion rot = m_physicsWorld->GetRotation(car.GetBodyHandle());
		const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);
		const Vector3 fwd = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rot);
		std::snprintf(buf, sizeof(buf), ":dw=%.4f/%.4f/%.4f:up=%.4f/%.4f/%.4f:fwd=%.4f/%.4f/%.4f:capped=%d:vy0=%.3f",
			dw.x, dw.y, dw.z, up.x, up.y, up.z, fwd.x, fwd.y, fwd.z, m_lastBlastApexCapped[s] ? 1 : 0, m_lastBlastUpBeforeCap[s]);
		out += buf;
		// 2026-11-22: 直近の爆風でこの車を吹き飛ばす向き(単位ベクトル。半径の外の車も計算した向き。爆風がまだ無ければ 0)。
		const Vector3& bd = m_lastBlastCarDir[s];
		std::snprintf(buf, sizeof(buf), ":bdir=%.4f/%.4f/%.4f", bd.x, bd.y, bd.z);
		out += buf;
	}
	return out;
}

std::string ArenaScene::SlotRpcName(int slot) const
{
	if (slot < 0) return "none";
	if (slot == 0 && !m_spectate) return "you";
	return "bot" + std::to_string(m_spectate ? slot + 1 : slot);	// プレイでは slot 0 が「あなた」なので、ボットの番号はスロットと同じ
}

std::string ArenaScene::SlotDisplayName(int slot) const
{
	if (slot < 0) return "なし";
	if (slot == 0 && !m_spectate) return "あなた";
	return "ボット " + std::to_string(m_spectate ? slot + 1 : slot);	// メンバー表・リザルトと同じ規則
}

std::string ArenaScene::GoalSummaryText(const GoalRecord& record) const
{
	if (record.scorerSlot >= 0) {
		return SlotDisplayName(record.scorerSlot) + " のゴール";
	}
	if (record.ownGoal) {
		return "オウンゴール(最後に触れたのは " + SlotDisplayName(record.lastToucherSlot) + ")";
	}
	return "得点者なし(誰も触れずに入った)";
}

#ifdef _DEBUG
void ArenaScene::LogGoalRecord(const GoalRecord& record) const
{
	LOG_INFO("Goal", "#%d team=%s scorer=%s own_goal=%d no_touch=%d last_toucher=%s remaining=%.1f touches=%d",
		record.index, record.scoringTeam == 0 ? "blue" : "orange", SlotRpcName(record.scorerSlot).c_str(),
		record.ownGoal ? 1 : 0, record.noTouch ? 1 : 0, SlotRpcName(record.lastToucherSlot).c_str(),
		record.matchRemainingSeconds, record.touchCount);
	for (int i = 0; i < record.touchCount && i < 8; ++i) {
		const BallTouch& t = record.touches[i];
		LOG_INFO("Goal", "  touch[%d] %s team=%s tick=%llu..%llu ticks=%d strength=%.2f dv=%.2f",
			i, SlotRpcName(t.slot).c_str(), t.team == 0 ? "blue" : "orange",
			static_cast<unsigned long long>(t.firstTick), static_cast<unsigned long long>(t.lastTick), t.contactTicks, t.strength, t.ballDeltaV.Length());
	}
}
#endif

Vector3 ArenaScene::OwnGoalOf(int team) const
{
	// 青チームの自陣ゴールは-Z側(車が背にしてスポーンする側)、オレンジは+Z側。
	return Vector3(0.0f, 0.0f, (team == 0 ? -1.0f : 1.0f) * Arena::FieldDepth * 0.5f);
}

BallGoalLine::Plane ArenaScene::MakeBallGoalPlane() const
{
	// 見た目(灰色にする面)とゴールの判定を必ずそろえるため、CheckGoalAndRespawn の halfDepth・withinGoalWindow と同じ値を使う。
	BallGoalLine::Plane plane;
	plane.valid = true;
	plane.lineZ = Arena::FieldDepth * 0.5f;
	plane.halfWidth = m_arena.GoalHalfWidth;
	plane.topY = m_arena.GetEffectiveGoalHeight();
	return plane;
}

void ArenaScene::CreateSlotCar(int slot)
{
	// スロット1以上の車(スロット0は init が m_car を作る)。位置はこのあとのStartKickoff(トレーニングはResetTo)が決めるので、ここは仮。
	Car& car = CarAt(slot);
	const int team = m_slots[slot].team;
	const Vector3 placeholder(team == 0 ? -1.0f : 1.0f, 1.0f, (team == 0 ? -1.0f : 1.0f) * 34.0f + static_cast<float>(slot) * 3.0f);
	car.Init(m_physicsWorld.get(), placeholder);
	car.SetModelVariant(team == 0 ? 1 : 2);	// 青チームは青い車体、オレンジチームは赤い車体(最低限のチームの見分け)
	car.SetForceFiniteBoost(m_mode == GameMode::VsBot);	// ボット戦では無限ブーストなし(トレーニングでデバッグ用に出したボットは今のまま無限)
	GameEvents::BindCarSlot(car.GetBodyHandle(), slot);	// 演出・サウンドの出来事の車のスロット
	car.ResetTo(m_slots[slot].spawnPosition, m_slots[slot].spawnYaw);
}

void ArenaScene::DisposeSlotCar(int slot)
{
	CarAt(slot).Dispose();
	GameEvents::BindCarSlot(0, slot);
}

void ArenaScene::SyncBotTuning()
{
	for (int s = 1; s < kMaxCarCount; ++s) {
		m_ais[s].CopyTuningFrom(m_ais[0]);
	}
	for (int s = 0; s < kMaxCarCount; ++s) {
		m_ais[s].SetSlotIndex(s);	// 詰まりの回復のばらつき(ノイズ0のときの固定値)をスロットごとに変える
	}
}

void ArenaScene::SetBotEnabled(bool enabled)
{
	// トレーニングでデバッグ用に出すボット(スロット1・オレンジ)だけを足す・外す。VS ボットは試合の人数が決まっているので何もしない。
	if (m_mode == GameMode::VsBot || enabled == BotEnabled()) {
		return;
	}
	if (enabled) {
		m_slots[1].team = 1;
		m_slots[1].spawnPosition = Vector3(0.0f, 1.0f, 34.0f);
		m_slots[1].spawnYaw = DirectX::XM_PI;
		m_carCount = 2;
		// NOTE(追加): Car::Init()は位置だけを受け取り向きは常に既定(yaw=0)になるため、CreateSlotCarがResetTo()で本来のyaw(180度、ホームゴールを向く)を適用する。
		CreateSlotCar(1);
	} else {
		// NOTE(追加): 物理ボディごと破棄する(単に描画・更新をスキップするだけではない)。
		// 「offなら消える」という要望に対応するためで、後で再度有効化した際は
		// Init()から作り直すため、中途半端な状態が残る心配もない。
		DisposeSlotCar(1);
		m_carCount = 1;
	}
}

void ArenaScene::StartKickoff()
{
	// VS ボット: 本家の5か所(gameplay/KickoffLayout.h)から、キックオフのたびに決め直す。青が人数ぶんをランダムに選び、オレンジは同じ番号をミラーする。
	// ヘッドレスの既定は1v1のプレイだけ今までの固定配置(Legacy)。通常起動・--rpcは常にランダム。トレーニングはこれまでどおりの位置。
	if (m_mode == GameMode::VsBot) {
		Kickoff::Placement plan[kMaxCarCount];
		Kickoff::Mode effective = Kickoff::Mode::Random;
		// タイトルの背景は背景専用の乱数(方式は常に Random。試合の乱数・SET_KICKOFF の種と方式に触れない)。
		const int n = Kickoff::Plan(m_teamSize, m_spectate, GetAppConfig().headless, plan, &effective, m_titleBackdrop ? &m_titleKickoffRng : nullptr);
		m_kickoffEffective = static_cast<int>(effective);
		for (int s = 0; s < m_carCount && s < n; ++s) {
			m_slots[s].team = plan[s].team;
			m_slots[s].spawnPosition = Vector3(plan[s].x, plan[s].y, plan[s].z);
			m_slots[s].spawnYaw = plan[s].yaw;
			m_slots[s].spot = plan[s].spot;
		}
	}

	// NOTE(追加): Car::ResetTo/Ball::ResetToは、位置・速度だけでなくブースト残量や
	// ジャンプ/フリップ/セルフライトの全タイマーもInit()直後の状態へ戻す(Car::ResetTo
	// 自身のコメント参照)。そのため、試合開始時の最初のキックオフも、ゴール後の
	// キックオフも、常に全く同じ「まっさらな」状態から再開する。
	m_kickoffAfterReplay = false;	// ⑦の暗転の表示用(リプレイの後のキックオフだけ EndReplay が立て直す)
	m_goalCelebrationActive = false;	// 演出中にここへ来る経路(RESET_MATCH・デバッグのテスト再生)でも演出の状態を残さない
	m_goalCelebrationTimer = 0.0f;
	StopReplay();		// リプレイ中にここへ来る経路(時間切れ・飛ばす・RESET_MATCH)でも、リプレイの状態と描画の上書きを残さない
	m_replay.Clear();	// 記録はキックオフで空にする(前のゴールの演出の場面が次のリプレイへ混ざらないように)
	m_car.ResetTo(m_slots[0].spawnPosition, m_slots[0].spawnYaw);
	m_ball.SetInWorld(true);	// ゴール演出中は物理ワールドから外している。先に戻してから(外す前のグループ・マスクのまま)位置を決める
	m_ball.ResetTo(m_ballSpawnPosition);
	for (int s = 1; s < m_carCount; ++s) {
		m_bots[s - 1].ResetTo(m_slots[s].spawnPosition, m_slots[s].spawnYaw);
	}
	// ブーストパッド(2026-11-28): キックオフで全パッドを取れる状態に戻す。ボット戦の所持量は 100/3(RocketSim の BOOST_SPAWN_AMOUNT。
	// ResetTo は満タンに戻すので、その後で置き換える)。トレーニング(RESET_MATCH で来る)は今までどおり満タン。
	m_boostPads.Reset();
	if (m_mode == GameMode::VsBot) {
		for (int s = 0; s < m_carCount; ++s) {
			CarAt(s).SetBoostAmount(BoostPadParams::Get().kickoffBoost);
		}
	}
	m_touchHistory.Clear();	// キックオフでボールの接触履歴を消す(次の接触から記録。カウントダウン中は記録を切っている)
	ResetBotsForKickoff();	// 新しいボットの係と全ボットの途中の状態を戻す(2026-12-11。前の場面の状態を持ち越さない)。計測の数・乱数は残す
	m_kickoffActive = true;
	m_kickoffTimer = kKickoffCountdownDuration;
	if (m_titleBackdrop) {
		++m_titleBackdropKickoffs;
	}
	m_kickoffGoAge = -1.0f;	// ⑦のカウントダウンの「GO!」の表示用(表示だけ。GO のフレームに0にする)

	// 演出システムへの知らせ(キックオフの開始と、最初の数字)。以降の数字とGOはupdate()が積む。
	PublishFlowEvent(GameEvents::Type::KickoffStart);
	PublishFlowEvent(GameEvents::Type::KickoffCount, -1, static_cast<int>(std::ceil(kKickoffCountdownDuration)));
}

//==============================================================================
// 試合時間0秒の扱いとオーバータイム(2026-12-06、⑧)
//   0秒になったら時計を止め、ボールが床に触れるまで試合を続ける(0秒の待ち。MatchState::IsZeroWait)。
//   床に触れたら、差があれば試合を終え、同点ならオーバータイム(時間無制限・経過時間を数える・先に得点したチームの勝ち)。
//   0秒の待ちの間・オーバータイムのゴールは、演出 → リプレイの後に ContinueAfterGoal が同じ規則で行き先を決める。
//   床の判定は物理側の読み取り専用の記録(IPhysicsWorld::GetBallFloorTouchesSince)。出来事(BallBounce など)の積み方は変えていない。
//==============================================================================
void ArenaScene::UpdateBallFloorTouch(uint64_t tickBeforeStep)
{
	m_ballFloorTouchedThisStep = false;
	if (!m_ball.IsInWorld()) {
		return;	// ゴール演出・リプレイの間(ボールは物理の世界の外で、接触は起きない)
	}
	BallFloorTouch touches[IPhysicsWorld::kBallFloorTouchHistory];
	const int n = m_physicsWorld->GetBallFloorTouchesSince(tickBeforeStep, touches, IPhysicsWorld::kBallFloorTouchHistory);
	m_floorRawCount = n;	// 検証用(RPC GET_MATCH の match_floor_raw): 条件で絞る前の、このステップの床らしい接触の数と最後の値
	if (n > 0) {
		m_floorRawLast = touches[n - 1];
	}
	for (int i = 0; i < n; ++i) {
		const BallFloorTouch& t = touches[i];
		if (t.distance > kFloorTouchMaxDistance) continue;		// 離れている(Bullet は少し離れた点も接触として持つ)
		if (t.point.y > kFloorTouchMaxHeight) continue;			// カーブの斜面(壁の扱い。本家のフォーラムの記述に合わせた)
		// ゴールネットの中の床も床に数える(ゴールラインをまたいで止まったボールで待ちが終わらなくならないように)。
		// 完全にラインを越えたボールは、同じフレームのゴールの判定が先に数える(update の順番)。
		m_ballFloorTouchedThisStep = true;
		m_lastBallFloorTouchPoint = t.point;
		++m_floorTouchByContact;
	}
	// 2つ目の確かめ: ステップの後のボールの中心から真下へレイ(アリーナの静的なメッシュだけに当たる)。床の端(カーブの始まりとの境目)で
	// 止まったボールは、物理の接触の記録が tick ごとに来ないことがある(2026-12-06の調査。中央の床では毎 tick 来る)ので、止まって・転がって
	// 床に乗っているボールはこちらで拾う。跳ね返りの一瞬の接触(ステップの途中で離れる)は、上の接触の記録が拾う。
	if (!m_ballFloorTouchedThisStep) {
		const Vector3 c = m_ball.GetPosition();
		const float r = m_ball.GetRadius();
		Vector3 hitNormal{};
		float hitDistance = 0.0f;
		if (m_physicsWorld->Raycast(c, Vector3(0.0f, -1.0f, 0.0f), r + kFloorTouchMaxDistance + 0.05f, INVALID_RIGID_BODY, &hitNormal, &hitDistance)) {
			const float pointY = c.y - hitDistance;
			if (hitDistance <= r + kFloorTouchMaxDistance && hitNormal.y > 0.7f && pointY <= kFloorTouchMaxHeight) {
				m_ballFloorTouchedThisStep = true;
				m_lastBallFloorTouchPoint = Vector3(c.x, pointY, c.z);
				++m_floorTouchByRay;
			}
		}
	}
	if (m_ballFloorTouchedThisStep) {
		++m_ballFloorTouchSteps;
	}
}

void ArenaScene::EndMatch()
{
	const MatchState& match = MatchState::GetInstance();
	const int home = match.GetHomeScore();
	const int away = match.GetAwayScore();
	LOG_INFO("Match", "match end: %d-%d%s", home, away, match.IsOvertime() ? " (overtime)" : "");
	// 演出システムへの知らせ(直後にシーンが切り替わるので、今は誰も表示しない)。valueはホームの得点、teamは勝った側(-1=引き分け)。
	PublishFlowEvent(GameEvents::Type::MatchEnd, home > away ? 0 : (away > home ? 1 : -1), home);
	Sound::ResetScene();	// Ui バス以外の音を止める(SceneManager は dispose() を呼ばないため)
	SelectScene::EnterMenuScreen("ResultScene", static_cast<int>(MenuStage::Screen::Result));	// 入るときのフェード(段階2=E。ヘッドレスは切り替えるだけ)
}

void ArenaScene::EnterOvertime()
{
	MatchState& match = MatchState::GetInstance();
	if (!match.IsOvertime()) {
		match.BeginOvertime();
		++m_overtimeStartCount;
		LOG_INFO("Match", "overtime: tied at %d-%d, kickoff", match.GetHomeScore(), match.GetAwayScore());
		// ⑥の告知の音・⑦の告知の表示に使う出来事(今は誰も読まない)。この後の StartKickoff が KickoffStart を積む。
		PublishFlowEvent(GameEvents::Type::OvertimeStart, -1, match.GetHomeScore());
	}
	StartKickoff();	// ブースト 100/3・ランダムな配置・3秒のカウントダウン(普段のキックオフと同じ)
}

bool ArenaScene::FinishRegulation()
{
	const MatchState& match = MatchState::GetInstance();
	if (match.GetHomeScore() != match.GetAwayScore()) {
		EndMatch();
		return true;
	}
	EnterOvertime();
	return false;
}

bool ArenaScene::ContinueAfterGoal()
{
	const MatchState& match = MatchState::GetInstance();
	if (m_mode == GameMode::VsBot && (match.IsOvertime() || match.IsTimeUp())) {
		return FinishRegulation();	// オーバータイムの得点は必ず差がつくのでリザルト。0秒のゴールは差があればリザルト、同点ならオーバータイム
	}
	StartKickoff();
	return false;
}

bool ArenaScene::DebugSetMatchClock(float remaining, int home, int away, std::string* error)
{
	if (m_mode != GameMode::VsBot) {
		if (error) *error = "not_vsbot";
		return false;
	}
	MatchState& match = MatchState::GetInstance();
	if ((home >= 0 && home < match.GetHomeScore()) || (away >= 0 && away < match.GetAwayScore())) {
		if (error) *error = "score_can_only_increase";
		return false;
	}
	if (remaining >= 0.0f && match.IsOvertime()) {
		if (error) *error = "overtime_has_no_clock";
		return false;
	}
	// 検証用の作られた値: そのチームの先頭のスロット(青=0、オレンジ=チーム人数)が決めたことにして、個人のGOALSにも足す(GOTO_SCENE home= と同じ)。
	// ゴールの記録(GoalRecord)・出来事は作らない。
	while (home >= 0 && match.GetHomeScore() < home) { match.AddHomeScore(); match.AddPlayerGoal(0); }
	while (away >= 0 && match.GetAwayScore() < away) { match.AddAwayScore(); match.AddPlayerGoal(m_teamSize); }
	if (remaining >= 0.0f) {
		match.SetRemainingSeconds(remaining);
	}
	return true;
}

namespace {
	// アシストへ渡す状況情報(読み取りだけ)。アシストが動くフレームにだけ作る(1フレーム1回、全アシストで共有)。
	// 位置・向き・速度は今の物理の値。接地まわり(surface / wheelsTouching / canDrive など)は前フレームの Car::Update が残した値。
	Assist::Context MakeAssistContext(int slot, const Car& car, const CarInput& input, float dt, unsigned long long frameIndex, const Vector3& ballPos, const Vector3& ballVel, float ballRadius)
	{
		const CarDebugInfo info = car.GetDebugInfo(input);
		Assist::Context c;
		c.slot = slot;
		c.dt = dt;
		c.frameIndex = frameIndex;
		c.carPos = car.GetPosition();
		c.carVel = car.GetVelocity();
		c.carAngVel = car.GetAngularVelocity();
		c.carForward = info.forward;
		c.carRight = info.right;
		c.carUp = info.up;
		c.speed = c.carVel.Length();
		c.forwardSpeed = c.carVel.Dot(c.carForward);
		c.surfaceNormal = info.surfaceNormal;
		c.wheelsTouching = info.wheelsTouchingCount;
		c.canDrive = info.canDrive;
		c.flipping = info.flipping;
		c.doubleJumpAvailable = info.doubleJumpAvailable;
		c.boostAmount = info.boostAmount;
		c.powerslideAmount = info.powerslideAmount;
		c.powersliding = info.powersliding;
		c.steerDirection = car.GetSteerDirection();
		// 面の種類(CarImpact と同じしきい値: 法線のyが0.7より大きい=床、-0.7より小さい=天井、それ以外=壁)。接地していないときは空中。
		if (!info.grounded) {
			c.surface = Assist::SurfaceKind::Air;
		} else if (c.surfaceNormal.y > 0.7f) {
			c.surface = Assist::SurfaceKind::Floor;
		} else if (c.surfaceNormal.y < -0.7f) {
			c.surface = Assist::SurfaceKind::Ceiling;
		} else {
			c.surface = Assist::SurfaceKind::Wall;
		}
		c.ballValid = true;
		c.ballRadius = ballRadius;
		c.ballPos = ballPos;
		c.ballVel = ballVel;
		const Vector3 rel = ballPos - c.carPos;
		c.ballRelLocal = Vector3(rel.Dot(c.carRight), rel.Dot(c.carUp), rel.Dot(c.carForward));
		c.ballDistance = rel.Length();
		c.ballHorizontalDistance = std::sqrt(rel.x * rel.x + rel.z * rel.z);
		c.ballBearing = std::atan2(c.ballRelLocal.x, c.ballRelLocal.z);
		if (c.ballDistance > 1.0e-4f) {
			c.ballClosingSpeed = -(ballVel - c.carVel).Dot(rel / c.ballDistance);
		}
		c.controlsLocked = false;
		c.input = input;
		return c;
	}

	// アシストが足した「加速度×dt」を、Car::Update の後で車の速度・角速度へ足す。どちらもゼロなら物理に触らない。
	void ApplyAssistAcceleration(AssistSystem& assist, const Assist::Context& ctx, const CarInput& finalInput, IPhysicsWorld& world, RigidBodyHandle body)
	{
		Vector3 deltaV = Vector3::Zero;
		Vector3 deltaW = Vector3::Zero;
		assist.ApplyAcceleration(ctx, finalInput, deltaV, deltaW);
		if (deltaV.LengthSquared() > 0.0f) {
			world.SetLinearVelocity(body, world.GetLinearVelocity(body) + deltaV);
		}
		if (deltaW.LengthSquared() > 0.0f) {
			world.SetAngularVelocity(body, world.GetAngularVelocity(body) + deltaW);
		}
	}
}

void ArenaScene::update(uint64_t deltaMicroseconds)
{
	// タイトルの背景のボット戦(2026-12-13): 作っただけで、まだ始めていない(ロゴが出る前)間は何も進めない。
	if (m_titleBackdrop && !m_titleBackdropStarted) {
		return;
	}
	// --- 入場直後のロード画面の待ち(scene/LoadingScreen) ------------------------------------------
	// 待ち(Hold・FadeOut)の間は、ここで戻る: 物理・ボット・キックオフの時間・試合時間・カメラ・アシスト・ポーズの操作は進まない(ポーズと同じ考え方)。
	if (IsLoadHolding()) {
		UpdateLoadHold(deltaMicroseconds);
		return;
	}

	// 設定画面(ポーズの設定・Debugの調整)でカメラの値が変わっていたら、自分のカメラへ反映する(番号を毎フレーム見る。コールバックは使わない)。
	// ポーズ中でも反映する(FOVは描画で毎フレーム効くので、設定画面の後ろのシーンがすぐ変わる。ほかの値はカメラの更新が再開してから効く)。
	if (m_cameraSettingsRevision != CameraSettings::Revision()) {
		CameraSettings::ApplyTo(m_camera);
		m_cameraSettingsRevision = CameraSettings::Revision();
	}

	// --- ポーズ画面(menu/PauseMenu) --------------------------------------------
	// 開いている間は、ここで戻る=物理のStep・ボット・ブースト・ジャンプの猶予・試合時間・キックオフとゴール演出のタイマー・カメラ・アシストが
	// すべて止まる(どれもこのupdateの中でdeltaSecondsだけで進むため)。再開しても、止めていた時間のdtはまとめて入らない
	// (gameloopのdtは前フレームの実測値で、物理側にも1/60秒のクランプがある。Bulletの端数の持ち越しもそのまま残る)。
	// 開く操作(Esc・XboxのStart)・メニューの操作・閉じたあとの入力の止め方はここだけで扱う。ヘッドレスは実デバイスを読まないので、RPCのSET_PAUSEだけが開閉できる。
	// タイトルの背景は本物の入力を読まない(Esc・Start でポーズ画面を開かない)。
	if (!m_titleBackdrop) {
		CInputManager& pauseInput = CInputManager::GetInstance();
		// 直前に入力した機械(キーボードかコントローラーか)は、2026-12-15 の段階4から game.cpp の gameupdate が入力の更新の直後に
		// 毎フレーム1回だけ更新する(メニューの画面でも、ポーズ中も)。ここでは更新しない(二重に進めない)。
		if (m_pauseMenu.IsOpen()) {
			const std::optional<Menu::MenuInput> injected = m_debugMenuInput;
			m_debugMenuInput.reset();
			m_pauseMenu.Update(injected ? &*injected : nullptr);
			// 閉じたら(「ゲームに戻る」・Esc・B・Start)、押していたボタンが離されるまで車の入力を止める。シーンを出た場合は不要(LeaveToSelectが閉じる)。
			if (!m_pauseMenu.IsOpen() && !m_leavingToSelect) {
				m_resumeInputLatch = true;
			}
			Sound::SetPaused(m_pauseMenu.IsOpen());	// 閉じたら解除(シーンを出た場合はLeaveToSelectが先に解除済み)
			return;	// 開いていたフレーム、閉じたフレーム、シーンを出たフレームは、ここまで(物理は進めない)
		}
		// リバインド待ち(Debugのキー割り当てUI。EscがキャンセルなのでEscでは開かない)の間は開かない。
		if (m_rebindDevice == RebindDevice::None && Menu::IsOpenTriggered(pauseInput)) {
			m_pauseMenu.Open();
			Sound::SetPaused(true);	// ポーズ中はSfxバスだけ無音(Uiバスは鳴る)
			return;
		}
	}

	// 入場直後のフェードイン(黒からアリーナへ。scene/LoadingScreen)。試合はもう進んでいる。ポーズ中は上で戻るので、フェードも止まる。
	if (m_loadPhase == LoadingScreen::Phase::FadeIn) {
		m_loadPhaseTime += std::min(static_cast<float>(deltaMicroseconds) * 1.0e-6f, 0.1f);
		if (m_loadPhaseTime >= LoadingScreen::kFadeInSeconds) {
			m_loadPhase = LoadingScreen::Phase::None;
			m_loadPhaseTime = 0.0f;
		}
	}

	// --- トレーニングのリセット(キーボードのR・XboxのBack。RPCはRESET_TRAINING) -----------------------
	// トレーニングのときだけ、押した瞬間に車とボールを初期位置へ戻す(ゴールしたときの枝と同じ ResetTo。カウントダウンなし)。
	// ポーズの判定の後・物理のStepの前で行う。VS ボット・ポーズ中(上でreturn済み)・キックオフ中・ゴール演出中・割り当て待ち中は何も起きない。
	// 戻すのは車(位置・向き・速度・ブースト満タン・ジャンプ/フリップ/ステアの状態。Car::ResetToの中身)とボール(位置・速度・回転)と、
	// デバッグ用ボットのAIの途中の状態(ResetBotsForKickoff。2026-12-11。デバッグ用ボットの位置はこれまでどおり戻さない)。
	// カメラ・アシスト・演出・サウンドには触れず、GameEventsも積まない。このフレームの車の入力は空にする(押しっぱなしのボタンが入らないように)。
	bool trainingResetThisFrame = false;
	m_endedCelebrationThisFrame = false;	// EndTrainingCelebration が今フレームの途中で立てる(車・ボットが置き直された直後のフレームは入力・AIを止める)
	{
		CInputManager& resetInput = CInputManager::GetInstance();
		const bool rpcRequest = m_debugTrainingResetRequest;
		m_debugTrainingResetRequest = false;
		// ImGuiの文字入力中(Debugの調整ウィンドウ)は、Rの打鍵でリセットしない。
		const bool typing = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput;
		const bool keyPressed = !typing && resetInput.IsKeyTriggered(kTrainingResetKey);
		const bool padPressed = resetInput.IsXboxButtonTriggered(static_cast<WORD>(kTrainingResetXboxButton));
		if ((rpcRequest || keyPressed || padPressed) && TrainingResetBlockedReason() == nullptr) {
			if (m_goalCelebrationActive) {
				EndTrainingCelebration();	// ゴール演出中のR/Back: 打ち切ってすぐリセット(ボールをワールドへ戻す処理もここ1か所)
			} else {
				m_car.ResetTo(m_carSpawnPosition, m_carSpawnYaw);
				m_ball.ResetTo(m_ballSpawnPosition);
				m_boostPads.Reset();	// ブーストパッドも全部取れる状態に戻す
				m_touchHistory.Clear();	// ボールを置き直したので、接触の履歴も消す(トレーニングにキックオフは無い)
			}
			ResetBotsForKickoff();	// 2026-12-11: debug bot state (same as kickoff)
			trainingResetThisFrame = true;
			++m_trainingResetCount;
		}
	}

	// デバッグ用: クランプする前の生の値を記録しておく(上記の表示用。原因特定後は削除して構わない)。
	m_lastRawDeltaMicroseconds = deltaMicroseconds;
	m_maxRawDeltaMicroseconds = std::max(m_maxRawDeltaMicroseconds, deltaMicroseconds);

	float deltaSeconds = static_cast<float>(deltaMicroseconds) / 1000000.0f;

	// Application::MainLoop()がPeekMessageを開いている間だけgameloop()(引いてはupdate())を呼ぶ構造のため、
	// マウス移動などでウィンドウメッセージが集中すると、次のupdate()の呼び出し間隔が一時的に
	// 大きく空くことがある。その大きくなったdeltaSecondsをそのままStep()の物理計算に使うと、
	// 重力の積分や接触判定が粗くなり、静止しているはずの物体が急に動いたように見える。
	// ゲームループ本体の構造は変えず、ここで受け取った値を安全な範囲にクランプするだけの防止策。
	// 目標フレームレート(65fps = 1/65秒)よりわずかに大きい値にしてあることで、通常フレームの
	// deltaSecondsはこのクランプの影響を受けず、メッセージ集中で間隔が空いたときだけ切り詰められる。
	constexpr float kMaxDeltaSeconds = 1.0f / 60.0f;
	deltaSeconds = std::min(deltaSeconds, kMaxDeltaSeconds);

	// --- ゴール後のリプレイ(⑧ gameplay/GoalReplay) ------------------------------------------------
	// RPC で注入した「飛ばすボタンを押している」状態の押した瞬間は、リプレイ中かどうかに関係なく毎フレーム更新する
	// (演出中から押し続けていた場合に、リプレイに入っても「押した瞬間」にならないように。実デバイスは CInputManager が同じことをしている)。
	m_debugReplaySkipEdge = m_debugReplaySkipHeld && !m_debugReplaySkipHeldPrev;
	m_debugReplaySkipHeldPrev = m_debugReplaySkipHeld;
	// リプレイ中は、ここで戻る: 物理の Step・車・ボット・アシスト・ゴール判定・試合時間・接触履歴・出来事の時計は進まない
	// (そのため出来事・カウンター・得点・接触履歴は何も変わらない)。ポーズ中は上で戻るので、再生も止まる。
	if (m_replayActive) {
		UpdateReplay(deltaSeconds);
		return;
	}

	GameEvents::AdvanceClock(deltaSeconds);	// 出来事の「接触の立ち上がり」判定用の時計(演出システム。物理には影響しない)
	m_physicsWorld->SetCarImpactSettings(ImpactSparkParams::Get().ToSettings());	// 衝突の通知のしきい値(調整項目の値を渡すだけ)
	{
		BallBounceSettings bounce;	// ボールの跳ね返りの通知のしきい値(Sound.iniのDetection。既定は物理側の既定と同じ値)
		bounce.minApproach = SoundSettings::BallBounceMinApproach();
		bounce.cooldownSeconds = SoundSettings::BallBounceCooldown();
		m_physicsWorld->SetBallBounceSettings(bounce);
	}
	// ボールの接触履歴へ、この物理ステップの前提を渡す(チーム分け・残り試合時間・記録の入切)。ゴール演出・キックオフのカウントダウン中は
	// ボールが固定されていて近くの車の接触が偽の記録になるので、記録を切る。ステップの中で記録が足される。
	for (int s = 0; s < m_carCount; ++s) {
		m_touchHistory.SetTeamOfSlot(s, m_slots[s].team);
	}
	m_touchHistory.SetMatchRemainingSeconds(m_mode == GameMode::VsBot ? MatchState::GetInstance().GetRemainingSeconds() : -1.0f);
	m_touchHistory.SetEnabled(!m_goalCelebrationActive && !m_kickoffActive);
	const uint64_t tickBeforeStep = m_physicsWorld->GetPhysicsTick();	// 0秒の終わりの判定用(このステップの中の床の接触だけを読む)
	m_physicsWorld->Step(deltaSeconds);
	UpdateBallFloorTouch(tickBeforeStep);

	// --- ブーストパッド(2026-11-28) ---------------------------------------------
	// 物理のステップの直後・車の更新の前に1回だけ判定する(RocketSim の1tick の巡り「動く→取る→使う」と同じ順)。
	// 車の位置は物理の今の値(車の m_transform は車の更新で物理から写すので、ここではまだ前のフレームの値)。
	ApplyBoostRegenPolicy();
	UpdateBoostPads(deltaSeconds);

	// --- ゴール演出・キックオフ・試合時間(ボット戦モードのみ) -----------------
	// NOTE(追加): トレーニングモードには試合ループそのものが存在しない
	// (m_goalCelebrationActive/m_kickoffActiveは一切trueにならず、MatchStateも
	// 更新しない)ため、このブロックごとボット戦モード限定にしている。
	//
	// ゴール演出中・キックオフのカウントダウン中は試合時間を進めない(本家RLも
	// どちらの間もタイマーが止まっている)。ゴール演出が終わると自動的にキックオフへ
	// 進み、キックオフが終わると通常の試合進行に戻る。どちらの状態でもない場合のみ
	// 試合時間を進め、0になった瞬間にResultScene(勝敗判定・最終スコア表示)へ
	// 遷移する。既にResultSceneへ抜けるため、このフレームの残りの処理(カメラ更新
	// など)は不要なので直後にreturnする。
	// NOTE(修正): トレーニングモードには試合終了(ボット戦の時間切れ・オーバータイムの決着)に相当する
	// 自然な終わりが無いため、Escキーで*いつでも*直接SelectSceneへ戻れるようにしている
	// (ボット戦モードでは既存の試合ループのみを終了条件とし、この抜け道は用意しない)。
	// 以前はこのチェックがゴール演出・キックオフ中は素通りされる下のif/elseチェーンの
	// 最後の枝にあり、デバッグの「ゴール演出をテスト再生」ボタン(下記参照)をトレーニング
	// モードで押すとEscすら効かなくなっていたため、ここへ独立して引き上げた。
	// NOTE(変更): トレーニングのEsc即退出は、ポーズ画面に変えた(ファイル先頭のupdateのポーズの節)。Escはポーズを開き、
	// 「セレクトに戻る」(確認なし)がLeaveToSelect()で同じ手順の出口になる。ボット戦は試合終了(下)のほかに、同じポーズ画面の「セレクトに戻る」(確認あり)から出られる。

	// NOTE(修正): ゴール演出・キックオフの進行はモードを問わず行う(トレーニングモードの
	// デバッグ「ゴール演出をテスト再生」ボタンがStartGoalCelebration()を無条件に呼べる
	// ため、進行側もモードを問わず対応できないと、演出が始まったのに誰も終わらせられず
	// 入力停止のまま固まってしまう——実際に報告されたバグ)。試合時間(MatchState)の
	// 進行・ResultSceneへの遷移だけがボット戦モード限定。
	// Debug の「試合を強制終了」(Match Tuning のウインドウ): 今までどおり、得点に関係なく(同点でも)すぐリザルトへ。0秒の待ち・オーバータイムは通らない。
	if (m_debugForceEndRequest) {
		m_debugForceEndRequest = false;
		if (m_mode == GameMode::VsBot) {
			EndMatch();
			return;
		}
	}
	if (m_goalCelebrationActive) {
		// NOTE(追加): 演出内容(GoalEffect)が実装されるまでは、ボールも車も特に動かす
		// 理由が無いため位置はそのままにしている。実際の演出(スローモーション・
		// カメラカットなど)が組み込まれた際、必要であればここで制御を追加する。
		m_goalCelebrationTimer += deltaSeconds;
		// 演出の長さは⑧の値(GoalBlast::GoalCelebrationSeconds。2026-11-20に GoalEffect::m_minDurationSeconds から切り離した)。
		// GoalEffect に演出関数が差し込まれているときだけ、従来どおりその関数の終了条件を使う(今は誰も差し込んでいない)。
		const GoalEffect& goalEffect = GoalEffect::GetInstance();
		const bool celebrationContinues = m_titleBackdrop
			? (m_goalCelebrationTimer < m_titleBackdropConfig.celebrationSeconds)	// タイトルの背景: 背景の長さ(爆風は本物と同じ)
			: goalEffect.HasEffect()
			? goalEffect.Update(m_goalCelebrationTimer)
			: (m_goalCelebrationTimer < GoalBlast::GoalCelebrationSeconds());
		if (!celebrationContinues) {
			if (m_titleBackdrop) {
				// タイトルの背景: リプレイ・ContinueAfterGoal(共有の MatchState を読む)・EndMatch を必ず通さず、直接キックオフへ戻す
				// (前の本物の試合がオーバータイムで終わっていても、リザルトへ行かない)。
				m_goalCelebrationActive = false;
				StartKickoff();
			} else if (m_mode == GameMode::VsBot) {
				m_goalCelebrationActive = false;
				// ボット戦・観戦: 演出の後にリプレイ(⑧)。無効・記録が無いときは今までどおりすぐキックオフ。
				// リプレイに入ったフレームはここで戻る(このフレームの車・ボットの更新はしない。ボールは物理の世界から外したまま)。
				if (GoalReplay::IsEnabled() && StartReplay()) {
					return;
				}
				// 時計が0(0秒のゴール)かオーバータイムなら、差があればリザルト・同点ならオーバータイム(2026-12-06)。それ以外はキックオフ。
				if (ContinueAfterGoal()) {
					return;	// リザルトへ切り替わった
				}
			} else {
				EndTrainingCelebration();	// トレーニング: カウントダウンなしで初期位置へ
			}
		}
	} else if (m_kickoffActive) {
		// NOTE(追加): カウントダウン中は毎フレームボールをスポーン地点へ固定し直す
		// (Ball::ResetToは速度もゼロにする)。そうしないと重力でボールが自由落下し続け、
		// カウントダウンが終わる頃には床を突き抜けるほど落ちてしまう。
		m_ball.ResetTo(m_ballSpawnPosition);
		const int countBefore = static_cast<int>(std::ceil(m_kickoffTimer));
		m_kickoffTimer -= deltaSeconds;
		if (m_kickoffTimer <= 0.0f) {
			m_kickoffActive = false;
			m_kickoffGoAge = 0.0f;	// ⑦の「GO!」の表示用(このフレームから車が動ける。表示はこのフレームの描画から)
			PublishFlowEvent(GameEvents::Type::KickoffGo);
		} else if (static_cast<int>(std::ceil(m_kickoffTimer)) != countBefore) {
			PublishFlowEvent(GameEvents::Type::KickoffCount, -1, static_cast<int>(std::ceil(m_kickoffTimer)));
		}
	} else if (m_mode == GameMode::VsBot && !m_titleBackdrop) {	// タイトルの背景は MatchState を進めない(時計が進まない=試合が終わらない)
		// ⑦の「GO!」の表示用(表示だけ。試合中だけ進める。ポーズ・ゴール演出・リプレイ中はこの節に来ないので止まる)。
		if (m_kickoffGoAge >= 0.0f) {
			m_kickoffGoAge += deltaSeconds;
			if (m_kickoffGoAge > kKickoffGoAgeLimit) {
				m_kickoffGoAge = -1.0f;
			}
		}
		MatchState& match = MatchState::GetInstance();
		match.Update(deltaSeconds);	// オーバータイム中は経過時間を数え上げる
		// 試合時間0秒の扱い(2026-12-06): 時計は0で止め、ボールが床に触れるまで試合を続ける(0秒の待ち)。
		// 床に触れたかの判定と行き先は、このフレームのゴールの判定の後(update の CheckGoalAndRespawn の直後)。
		if (match.IsTimeUp() && !match.IsZeroWait()) {
			match.BeginZeroWait();
			LOG_INFO("Match", "time is up: waiting for the ball to touch the floor (score %d-%d)", match.GetHomeScore(), match.GetAwayScore());
		}
	}

	// --- 車の入力(WASD)を取得 -------------------------------------------
	// CInputManager(DirectInputラッパー)からキー状態を取得する。
	// キー状態自体の更新(Update())はメインループ側で毎フレーム呼ばれている前提。
	CInputManager& input = CInputManager::GetInstance();
	CarInput carInput{};

	// NOTE(追加・--rpcモード): Claudeが注入した入力(SET_CAR_INPUT)で車を操縦している間も、人がF9キーで
	// 操作を取り戻せるようにする(切断時の自動解除はRpcServiceFrame()側)。DirectInputのキーボードは
	// ウィンドウにフォーカスがあるときだけ読めるため、F9はゲーム画面をクリックして有効にしてから押す。
	// rpcが無効(通常起動・headless)のときは何もしない。
	if (GetAppConfig().rpc && m_externalCarInputOverride.has_value() && input.IsKeyTriggered(DIK_F9)) {
		m_externalCarInputOverride.reset();
		LOG_INFO("Rpc", "injected car input released by F9");
	}
	// RPCが車を操縦している間(--rpcのときだけ)は、実デバイスによるカメラ操作(マウス/右スティックの
	// 見回し、カメラ切替キー)も無視する。人がうっかり触ってもカメラの数値が乱れないようにするため。
	// 車の入力はこれとは別に、m_externalCarInputOverrideがある間は実デバイスを読まない(下記)。
	// Esc(トレーニングを抜ける)は上で処理済みで、人の非常口としてこの間も有効のまま。
	// 観戦では、人の入力(キーボード・コントローラー・RPCで注入した入力)をどの車にも渡さない。LB・RB・Y(既定ではパワースライド・エアロール・カメラ切替)も車の入力としては読まない。
	// ポーズ・メニューの操作は上のポーズの節が別に処理するので、観戦中も効く。
	const bool rpcDriving = GetAppConfig().rpc && m_externalCarInputOverride.has_value() && !m_spectate;

	// NOTE(追加): ヘッドレスRPC(DebugRpcServer)向け。SetExternalCarInput()で外部から入力が
	// 設定されている間は、実デバイス(キーボード/コントローラー)のポーリングを一切行わず、
	// その値をそのまま使う(自動テスト・デバッグ支援用)。クランプ処理(下記)はどちらの
	// 経路でも共通して適用される。
	if (m_spectate) {
		// 観戦: 入力は読まない(carInputは空のまま。スロット0はボットのAIが動かす)。
	} else if (m_externalCarInputOverride.has_value()) {
		carInput = *m_externalCarInputOverride;
	} else {
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::ThrottleForward))) carInput.throttle += 1.0f;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::ThrottleBack))) carInput.throttle -= 1.0f;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::SteerRight))) carInput.steering += 1.0f;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::SteerLeft))) carInput.steering -= 1.0f;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::Powerslide))) carInput.powerslide = true;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::Jump))) carInput.jump = true;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::AirRoll))) carInput.airRoll = true;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::AirRollLeft))) carInput.directionalAirRollLeft = true;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::AirRollRight))) carInput.directionalAirRollRight = true;
	if (input.IsKeyPressed(m_keyBindings.Get(CarAction::Boost))) carInput.boost = true;

	// NOTE(追加): キーボードのW/Sは地上のスロットルと空中ピッチの両方を同じ値で
	// 駆動する(本プロジェクト当初からの設計のまま、変更なし)。そもそもなぜこの2つが
	// 別フィールドとして分かれているのかについてはCarInput::aerialPitchのコメントを参照
	// (下記の通り、コントローラーの加速/後退トリガーを空中回転に影響させないための措置)。
	carInput.aerialPitch = carInput.throttle;

	// NOTE(追加): コントローラー対応。Xboxコントローラーは信頼できるボタン/軸割り当てのため
	// XInput(CXInput.h)経由で扱う。DualShock4/DualSenseなどXInput非対応のコントローラーは、
	// 汎用のDirectInputジョイスティックデバイス(CJoystickInput.h)にフォールバックするが、
	// その正確な軸/ボタン配置はあくまでベストエフォートの推測であり、実機では未検証
	// (CJoystickInput.hのヘッダコメント参照)。このマッピングは本プロジェクト独自の方式
	// (Rocket League本家のコントローラーデフォルトそのままではない): 左スティックで
	// ステアリング、右/左トリガーで前進/後退のスロットル、Aでジャンプ、Xでブースト、
	// LBでパワースライド、RBでエアロール(スティック型)、D-padの左右で方向指定型エアロール、
	// 右スティックでカメラ見回し(下記のマウスと同じ手動見回しシステムに入力される)。
	// キーボード入力を上書きするのではなく加算合成するため、両方を併用・使い分けできる。
	if (input.IsXboxControllerConnected()) {
		carInput.steering += input.GetXboxLeftStickX();
		// NOTE(修正): トリガーは地上のスロットルのみに反映する。以前は空中ピッチのために
		// GetXboxLeftStickY()もthrottleへ加算していた(当時はthrottleが空中ピッチを兼ねていた)。
		// しかしこれだと、地上で加速するためにRT/LT(ZR/ZL)を押しっぱなしにしていると、車が
		// 地面を離れた瞬間に機首が回転し続けてしまっていた。トリガーが地上走行用のつもりでも、
		// throttleの値が0に戻るわけではないため。現在は空中ピッチはスティックのみから入力される
		// 別フィールド(下記のaerialPitch)として扱われるため、トリガーは本家RL自身の
		// コントローラー方式と同じく、地上スロットル専用のままになっている。
		// NOTE(更新・トリガーの割り当て): アクセル/後退も割り当て項目にした(既定はRT/LT)。トリガーに割り当てた場合は
		// アナログ値、ボタンに割り当てた場合は0/1。LT/RTは他の操作(ブーストなど)にも割り当てられる。
		carInput.throttle += input.GetXboxBindingValue(m_xboxBindings.Get(XboxAction::Accelerate))
					- input.GetXboxBindingValue(m_xboxBindings.Get(XboxAction::Reverse));
		// NOTE(追加): 空中ピッチ、スティックのみで入力(CarInput::aerialPitchのコメントと
		// 上のNOTEを参照)。符号(スティック上 = トリガー駆動の「前進」と同じ向き)は
		// ベストな推測であり、実機では未検証。ピッチが逆に感じる場合は反転すること。
		carInput.aerialPitch += input.GetXboxLeftStickY();
		if (input.IsXboxBindingPressed(m_xboxBindings.Get(XboxAction::Jump))) carInput.jump = true;
		if (input.IsXboxBindingPressed(m_xboxBindings.Get(XboxAction::Boost))) carInput.boost = true;
		if (input.IsXboxBindingPressed(m_xboxBindings.Get(XboxAction::Powerslide))) carInput.powerslide = true;
		if (input.IsXboxBindingPressed(m_xboxBindings.Get(XboxAction::AirRoll))) carInput.airRoll = true;
		if (input.IsXboxBindingPressed(m_xboxBindings.Get(XboxAction::AirRollLeft))) carInput.directionalAirRollLeft = true;
		if (input.IsXboxBindingPressed(m_xboxBindings.Get(XboxAction::AirRollRight))) carInput.directionalAirRollRight = true;
		if (input.IsXboxBindingTriggered(m_xboxBindings.Get(XboxAction::CameraToggle))) m_camera.ToggleMode();
	} else if (input.IsGenericJoystickConnected()) {
		carInput.steering += input.GetJoystickLeftStickX();
		// 上のXbox分岐のNOTEを参照。同じ分割(トリガー=地上スロットルのみ、スティック=
		// 空中ピッチのみ)であり、注意点も同じ(符号、および根底にあるDualShock4/DualSenseの
		// 軸割り当てそのものが、ここでも未検証であること)。
		carInput.throttle += input.GetJoystickRightTrigger() - input.GetJoystickLeftTrigger();
		carInput.aerialPitch += input.GetJoystickLeftStickY();
		// 以下のボタンインデックスは、DualShock4/DualSenseの一般的なDirectInput順序
		// (0=Square,1=Cross,2=Circle,3=Triangle,4=L1,5=R1)を前提にしている。未検証のため、
		// 誤っていれば調整すること。
		if (input.IsJoystickButtonPressed(m_joystickBindings.Get(JoystickAction::Jump))) carInput.jump = true;
		if (input.IsJoystickButtonPressed(m_joystickBindings.Get(JoystickAction::Boost))) carInput.boost = true;
		if (input.IsJoystickButtonPressed(m_joystickBindings.Get(JoystickAction::Powerslide))) carInput.powerslide = true;
		if (input.IsJoystickButtonPressed(m_joystickBindings.Get(JoystickAction::AirRoll))) carInput.airRoll = true;
		if (input.IsJoystickDPadLeft()) carInput.directionalAirRollLeft = true;
		if (input.IsJoystickDPadRight()) carInput.directionalAirRollRight = true;
	}
	} // m_externalCarInputOverride.has_value() ならここまでスキップ
	carInput.throttle = std::clamp(carInput.throttle, -1.0f, 1.0f);
	carInput.steering = std::clamp(carInput.steering, -1.0f, 1.0f);
	carInput.aerialPitch = std::clamp(carInput.aerialPitch, -1.0f, 1.0f);

	// NOTE(追加): カメラ機能 第2段階: CarCam/BallCam切替。キーを押しっぱなしにしても
	// 毎フレーム切り替わってしまわないよう、IsKeyPressedではなくIsKeyTriggered
	// (エッジ検出)を使用している。
	if (!rpcDriving && !m_spectate && input.IsKeyTriggered(m_keyBindings.Get(CarAction::CameraToggle))) m_camera.ToggleMode();
	// 観戦のカメラ操作(LB/RB・Q/E・←/→)。車の入力は上で読まない(観戦)ので、ここは観戦カメラの切り替えだけ。ポーズ中はこのupdateが先頭で戻るので読まれない。
	if (m_spectate && !m_titleBackdrop) {	// タイトルの背景は Q・E・LB・RB・矢印キーでカメラを替えない
		ReadSpectateCameraInput(input);
	}
	// ポーズから戻った直後: 再開に使ったボタン(特にXboxのAはジャンプと重なる)が離されるまで、車の入力を止める。
	// 注入された入力(RPC)で操縦している間は対象外。ヘッドレスは実デバイスを読まないので、ボタンは押されておらず、すぐ解除される。
	if (m_resumeInputLatch) {
		if (!m_externalCarInputOverride.has_value() && Menu::IsMenuButtonHeld(input)) {
			carInput = CarInput{};
		} else {
			m_resumeInputLatch = false;
		}
	}
	// トレーニングのリセットをしたフレームは、車の入力を空にする(押しっぱなしのボタン・RPCで保持した入力が、リセット直後の車に入らないように)。
	if (trainingResetThisFrame || m_endedCelebrationThisFrame) {
		carInput = CarInput{};
	}
	// リプレイ(⑧)が終わった後: 飛ばすボタン(ジャンプ)が離されるまで車の入力を空にする(押しっぱなしのジャンプがキックオフの後に入らないように)。
	// 飛ばしたときも最後まで再生したときも同じ。注入した入力(RPC)で操縦している間も空にする(RPC の held で押しっぱなしを試すため)。
	if (m_replaySkipLatch) {
		if (ReplaySkipHeld(input)) {
			carInput = CarInput{};
		} else {
			m_replaySkipLatch = false;
		}
	}
	m_lastCarInput = carInput;	// デバッグ表示用に保持しておく

	// NOTE(追加): 手動カメラ見回し(マウス)。ピクセル差分を固定の感度でラジアンへ変換し、
	// CameraChaseへ渡す。CameraChase側で独自のピッチクランプが適用される
	// (ApplyManualLookのヘッダコメント参照)。現状意味を持つのはCarCamのみ
	// (BallCamは常にボールを正面に見る)だが、無条件に呼び出しても害はない。
	// 見回しの速さは本家のSwivel設定(既定4.0)に比例させる(4.0のとき従来と同じ)。
	const float swivelScale = m_camera.GetSwivel() / 4.0f;
	const float kMouseLookSensitivity = 0.003f * swivelScale;
	// 観戦(タイトルの背景を含む)は、マウス・右スティックの見回しを読まない(2026-12-15。以前のボール単独の公転は削除した)。
	// RPC SET_CAMERA_LOOK で注入した値も、観戦では使わずに捨てる。RPC 操縦中も実デバイスの見回しを読まない(lookDevicesIgnored)。
	const bool lookDevicesIgnored = rpcDriving || m_titleBackdrop || m_spectate;
	float mouseDeltaX = lookDevicesIgnored ? 0.0f : static_cast<float>(input.GetMouseDeltaX());
	float mouseDeltaY = lookDevicesIgnored ? 0.0f : static_cast<float>(input.GetMouseDeltaY());
	if (!m_spectate) {
		m_camera.ApplyManualLook(mouseDeltaX * kMouseLookSensitivity, mouseDeltaY * kMouseLookSensitivity);
		if (m_injectedCamLookMouseX != 0.0f || m_injectedCamLookMouseY != 0.0f) {
			// RPC SET_CAMERA_LOOK で注入したマウスの移動量(テスト用)。実際のマウスと同じ感度で1回だけ使う。
			m_camera.ApplyManualLook(m_injectedCamLookMouseX * kMouseLookSensitivity, m_injectedCamLookMouseY * kMouseLookSensitivity);
		}
	}
	m_injectedCamLookMouseX = 0.0f;
	m_injectedCamLookMouseY = 0.0f;

	// NOTE(追加): コントローラーによるカメラ見回し(右スティック)。上のマウスの
	// フレームごとのピクセル差分とは異なり、スティックの値は保持され続ける傾き量
	// (-1〜1)であるため、差分方式ではなく速度方式(フル傾け時のラジアン/秒 ×
	// deltaSeconds)にしている。Y軸の符号(スティック上 = 上を見る)はベストな推測であり、
	// 実機では未検証。逆になっている場合はkControllerLookSpeedのY成分を反転すること。
	const float kControllerLookSpeed = 2.5f * swivelScale;
	float controllerLookX = 0.0f;
	float controllerLookY = 0.0f;
	if (lookDevicesIgnored) {
		// 何もしない(上記の理由で、RPC操縦中は実デバイスのカメラ見回しを無視する。タイトルの背景も読まない)
	} else if (input.IsXboxControllerConnected()) {
		controllerLookX = input.GetXboxRightStickX();
		controllerLookY = -input.GetXboxRightStickY();
	} else if (input.IsGenericJoystickConnected()) {
		controllerLookX = input.GetJoystickRightStickX();
		controllerLookY = -input.GetJoystickRightStickY();
	}
	if (!m_spectate && (m_injectedCamLookStickX != 0.0f || m_injectedCamLookStickY != 0.0f)) {
		// RPC SET_CAMERA_LOOK で注入された右スティックの生の値(テスト用。-1〜1、上が正。0を送るまで保持)。Xbox と同じデッドゾーン(8689/32768)を除き、同じ符号で使う。
		constexpr float kXboxDeadzone = 8689.0f / 32768.0f;
		auto dz = [&](float v) {
			const float a = std::fabs(v);
			return a < kXboxDeadzone ? 0.0f : (v < 0.0f ? -1.0f : 1.0f) * (a - kXboxDeadzone) / (1.0f - kXboxDeadzone);
		};
		controllerLookX = dz(m_injectedCamLookStickX);
		controllerLookY = -dz(m_injectedCamLookStickY);
	}
	if (controllerLookX != 0.0f || controllerLookY != 0.0f) {
		m_camera.ApplyManualLook(controllerLookX * kControllerLookSpeed * deltaSeconds,
			controllerLookY * kControllerLookSpeed * deltaSeconds);
	}

	// NOTE(変更・エアロールの回転軸): 以前はBallCam中、空中入力(ピッチ/ヨー/ロール)の基準軸を
	// カメラのforward/right/upへ差し替えていた(Car::SetAirControlReferenceFrame)。そのためBallCamでは
	// エアロールが車体ではなくカメラの前方軸まわりに回り、車の向きと無関係に画面固定の軸で回ってしまっていた
	// (ヘッドレス計測: 車体の前方軸との一致が0.07、カメラの前方軸との一致が1.00)。本家RLはCarCam/BallCamに
	// 関わらず、ピッチ・ヨー・ロールとも車体自身の軸で回すため、常に車体基準(オーバーライド無し)にする。
	// Car側の仕組み(SetAirControlReferenceFrame)は残してあるが、現在はどこからも設定しない。
	// 検証: tests/headless/airroll_axis.ps1(CarCam/BallCamとも車体の前方軸との一致が1.00になること)。
	m_car.ClearAirControlReferenceFrame();

	// NOTE(追加): ゴール演出中・キックオフのカウントダウン中は、プレイヤーの入力を車へ
	// 一切反映しない(本家RLもどちらの間も操作不能)。carInputをすべてデフォルト
	// (ゼロ/false)へ差し替えるだけなので、カメラや各種デバッグ表示は普段通り更新
	// され続ける。
	// 2026-11-20: 人の入力のロックは、キックオフのカウントダウン中だけ。ゴール演出中は、リプレイ(次の作業)までの間、普段と同じように操作できる
	// (観戦ではもともと人の入力を車へ渡さない=上の分岐)。ボットのAIとアシストは、ゴール演出中もキックオフ中も止めたまま(controlsLocked)。
	// ボットは入力ゼロで惰性。ゴール演出中のボールは物理ワールドから外していて(StartGoalCelebration)、車は触れない。
	const bool controlsLocked = m_goalCelebrationActive || m_kickoffActive || m_endedCelebrationThisFrame;
	if (m_kickoffActive) {
		carInput = CarInput{};
	}

	// アシスト(assist/。基盤。具体的なアシストは登録順に連鎖する)。差し込み口は2つ:
	//   1) ここ: 入力を物理に渡す前に書き換える(Car::Update の前)。
	//   2) Car::Update の後: 各アシストの「加速度×dt」を車の速度・角速度に足す。
	// 全体オフ・無効・強さ0・対象外・操作ロック中は何も呼ばず(状況情報も作らず)、入力も速度も触らない=アシストが無かったときと同じ。
	// アシストの区分は2つだけ: 区分0(Player)=人が操作している車(プレイのスロット0)、区分1(Bot)=オレンジの1台目(m_assistBotSlot。1v1では今までのボットと同じ車)。
	// 味方のボット・オレンジの2台目以降・観戦のどの車にもアシストはかけない(区分の状態が2つ分しか無いため。観戦はTargetの設定に関わらず止まる)。
	AssistSystem& assist = AssistSystem::Get();
	static unsigned long long s_assistFrameIndex = 0;	// update の呼び出しごとに1ずつ増える通し番号(アシストが呼ばれないフレームも数える。Context::frameIndex)
	++s_assistFrameIndex;
	bool bucketRan[2] = { false, false };
	const Vector3 ballPosNow = m_ball.GetPosition();
	// 新しいボット(ステートマシン。2026-12)の知覚・予測・チームの係。全車を更新する前の状態から1回だけ作る。
	// 今のボットのときは何もしない(今のボットの動きには関係しない)。
	{
		// 2026-12-11: switching from the old bot to the new bot resets the coordinator (it is not updated while the old bot runs, so it is stale).
		const BotAI::Brain activeBrain = BotAI::ActiveBrain();
		if (activeBrain != m_coordBrain && activeBrain == BotAI::Brain::StateMachine) m_botTeam.ResetForKickoff();
		m_coordBrain = activeBrain;
	}
	if (BotAI::ActiveBrain() == BotAI::Brain::StateMachine && !controlsLocked && !m_debugBotsFrozen) {
		UpdateBotWorld(deltaSeconds);
	}
	// 計測用(動きには影響しない): 接触履歴の新しい1件ごとに、触れたボットへ知らせる(チャレンジ・ジャンプで触れた回数を数えるため)。
	if (m_touchHistory.Count() > 0) {
		const BallTouch& t = *m_touchHistory.Recent(0);
		if (t.firstTick != m_botTouchSeenTick || t.slot != m_botTouchSeenSlot) {
			m_botTouchSeenTick = t.firstTick; m_botTouchSeenSlot = t.slot;
			if (m_shotEvalSlot >= 0 && m_shotEvalSlot < m_carCount) m_ais[m_shotEvalSlot].NoteHitSpeed(-1.0f);	// E2: a newer touch came first; drop the pending speed
			if (t.slot >= 0 && t.slot < m_carCount && !IsHumanSlot(t.slot)) {
				m_ais[t.slot].NoteTouchOnWall(CarAt(t.slot).GetTrueUp().y < 0.9f);	// stage wall: a touch while the car is on a wall or a curve
				m_ais[t.slot].NoteBallTouch();
				m_shotEvalSlot = t.slot;
				m_shotEvalFrames = 6;	// 段階E1: 接触が終わって速度が決まってから(約0.09秒後)予測する
			}
		}
	}
	// 段階E1(計測用。動きには影響しない): ボットが触れてから6フレーム後のボールの位置と速度から予測し(反応の遅れなし・4秒)、
	// 相手ゴールに入るなら「枠に飛んだ」、自陣ゴールに入るなら「自陣ゴールへ」と、触れたボットへ知らせる。次の接触が先に来たら、そちらで数える。
	if (m_shotEvalSlot >= 0 && --m_shotEvalFrames <= 0) {
		const int s = m_shotEvalSlot;
		m_shotEvalSlot = -1;
		if (s < m_carCount && m_botWorld.arena.prepared) {
			BotDrive::BallPrediction pr;
			BotDrive::PredictBall(m_ball.GetPosition(), m_ball.GetVelocity(), m_ball.GetRadius(), 4.0f, 0.1f, m_botWorld.arena, pr);
			const int team = m_slots[s].team;
			const int ownSide = (OwnGoalOf(team).z < 0.0f) ? 0 : 1;
			if (pr.goalSide >= 0) m_ais[s].NoteShotResult(pr.goalSide == ownSide ? -1 : 1);
		}
		if (s < m_carCount) m_ais[s].NoteHitSpeed(m_ball.GetVelocity().Length());	// E2 (measurement only): ball speed after a flip / chase touch
	}
	for (int slot = 0; slot < m_carCount; ++slot) {
		Car& car = CarAt(slot);
		CarInput in{};
		int bucket = -1;
		if (IsHumanSlot(slot)) {
			in = carInput;
			bucket = Assist::kSlotPlayer;
		} else {
			// ボットのAI(観戦のスロット0も含む)。プレイヤーと同じく、ゴール演出中・キックオフのカウントダウン中は入力を与えない。
			if (m_debugBotsFrozen) {
				m_ais[slot].NotifyMatchPaused();	// 検証用: AIを動かさない(入力なし)
			} else if (!controlsLocked) {
				in = m_ais[slot].Update(car, ballPosNow, OwnGoalOf(m_slots[slot].team), deltaSeconds);
			} else {
				m_ais[slot].NotifyMatchPaused();	// 試合が止まっている間は詰まりの検知を進めず、タイマーを空にする
			}
			if (slot == m_assistBotSlot) {
				bucket = Assist::kSlotBot;
			}
		}
		Assist::Context ctx;
		bool ran = false;
		if (bucket >= 0 && !controlsLocked && assist.AnyActiveFor(bucket)) {
			ctx = MakeAssistContext(bucket, car, in, deltaSeconds, s_assistFrameIndex, ballPosNow, m_ball.GetVelocity(), m_ball.GetRadius());
			const CarInput inputBeforeAssist = in;
			assist.ApplyInput(ctx, in);
			if (bucket == Assist::kSlotPlayer && !Assist::InputsEqual(inputBeforeAssist, in)) {
				m_lastCarInput = in;	// 書き換わったフレームだけ、デバッグ表示用の入力も書き換え後にする
			}
			ran = true;
			bucketRan[bucket] = true;
		}
		if (slot == 0 && !IsHumanSlot(0)) {
			m_lastCarInput = in;	// 観戦: デバッグ表示用の入力はボットの入力
		}
		car.Update(deltaSeconds, in);
		if (ran) {
			ApplyAssistAcceleration(assist, ctx, in, *m_physicsWorld, car.GetBodyHandle());
		}
		m_slotInput[slot] = in;
		m_slotAssistRan[slot] = ran;

		if (slot == 0) {
			// NOTE(追加): DebugUIコールバックごとに毎回計算するのではなく、参照する物理状態が
			// 更新された直後であるここで1回だけ計算している(理由についてはArenaScene.hの
			// m_lastCarDebugInfoのコメントを参照)。
			m_lastCarDebugInfo = m_car.GetDebugInfo(m_lastCarInput);
		}
	}
	// 計測用(動きには影響しない): 同じチームのボット2台以上が同時に「追う」にいた時間(今のボットはボールへ向かう判断)。
	if (!controlsLocked && !m_debugBotsFrozen && m_mode == GameMode::VsBot) {
		int chasing[2] = { 0, 0 };
		for (int slot = 0; slot < m_carCount; ++slot) {
			if (IsHumanSlot(slot)) continue;
			if (m_ais[slot].IsChasingForStats()) ++chasing[m_slots[slot].team];
		}
		for (int t = 0; t < 2; ++t) m_botTeam.NoteChasers(t, chasing[t], deltaSeconds);
	}
	for (int b = 0; b < 2; ++b) {
		if (!bucketRan[b]) {
			assist.ClearReport(b);
		}
	}

	m_ball.Update(deltaSeconds);

	// リプレイ(⑧)の記録: 全車とボールの更新が終わった後(=このフレームに描かれる値)、ゴールの判定の直前。読むだけ。
	RecordReplayFrame(deltaSeconds);

	// NOTE(更新): Psyonix追加インパルスは、以前はここで毎フレーム近接判定していたが、
	// Bulletが車とボールの実接触を検出した物理サブステップの終了時に、Ball::OnCarBallContact()が
	// IPhysicsWorldのハンドラ経由で直接呼ばれる方式に変更した(Init内でハンドラを登録)。

	if (CheckGoalAndRespawn()) {
		return;
	}

	// 0秒の待ちの終わり(2026-12-06): このフレームの物理のステップの中でボールが床に触れていれば(UpdateBallFloorTouch)、差があればリザルト、
	// 同点ならオーバータイム。0秒になったフレームにボールがすでに床に触れていれば、そのフレームで決まる。ゴールの判定の後に見るので、
	// 同じフレームでボールが完全にラインを越えていればゴールが先(ゴールネットの中の床に触れてもゴールになる)。
	if (m_mode == GameMode::VsBot && !m_titleBackdrop && !m_goalCelebrationActive && !m_kickoffActive) {
		MatchState& match = MatchState::GetInstance();
		if (match.IsZeroWait() && m_ballFloorTouchedThisStep) {
			LOG_INFO("Match", "the ball touched the floor at 0 seconds (%.2f, %.2f, %.2f)", m_lastBallFloorTouchPoint.x, m_lastBallFloorTouchPoint.y, m_lastBallFloorTouchPoint.z);
			match.EndZeroWait();
			if (FinishRegulation()) {
				return;	// リザルトへ切り替わった
			}
		}
	}

	// --- カメラへ渡す値: 見る車は GetCameraFocusCar()(プレイはスロット0。観戦は SpectateCameraRig の追う車) ---
	const Car& focusCar = GetCameraFocusCar();
	// 観戦: 人が種類・追うボットを替えたフレーム(とリプレイの後)は、1コマでカットする(2026-12-15 に 0.4秒のブレンドから替えた)。
	// 観戦でなければ m_specCutPending は立たない(タイトルの背景も立てない。ディレクターのカットは ApplyDirectorCamera が行う)。
	const bool specCut = m_specCutPending;
	if (specCut) {
		m_camera.Cut();
	}
	// 観戦で特定のボットを追うカメラのあいだは、ディレクターの自由な位置のカメラ(寄りの絵・真上の絵)を使わない(この Update の前に外す)。
	// (ディレクターとオートカムは、この後のカメラの区間の最後で毎フレーム上書きを渡し直す)
	if (m_spectate && !m_titleBackdrop && m_specRig.GetMode() == SpectateCameraRig::Mode::Bot && m_camera.PoseOverrideActive()) {
		m_camera.SetPoseOverride(false, Vector3(), Vector3(), Vector3(0.0f, 1.0f, 0.0f), 90.0f);
	}
	// 基準点は当たり判定(剛体)の中心(本家RLのカメラの基準)。
	m_camera.SetTargetPosition(focusCar.GetPosition());

	// NOTE(追加): CarCamの周回ヨーは、車が実際に地面(または面)を走行している間だけ
	// 車の向きに追従する。本家RLのカメラも、空中では車の現在の回転に合わせて回転する
	// のではなく、視覚的に安定した状態を保つ(そうしないと、フリップ/エアロール/
	// きりもみ回転のたびにカメラ自体も一緒に回転してしまい、助けになるどころか
	// 方向感覚を失わせてしまう)。位置の追従は(上記の通り)どちらにせよ毎フレーム
	// 行われ、ヨーが向きに追従する挙動だけが接地時限定である。単純に空中では
	// SetTargetYaw()を呼ばないことで、車が地面を離れた瞬間の向きのままヨーが
	// 固定される仕組み。この上に加算される手動見回し(マウス/右スティック)は
	// この制限の影響を受けない。
	// (観戦で追うボットを切り替えたフレームは、空中でも新しい車の向きを一度渡す。古い車の向きが残らないように)
	if (focusCar.CanDrive() || specCut) {
		m_camera.SetTargetYaw(focusCar.GetYaw());
		// NOTE(追加): CarCamは走行中、車の実際の現在の向きに合わせてロールする
		// (本家RLのカメラも同様で、例えば壁を走行中は車に合わせて傾く)。すぐ上のヨーの
		// 呼び出しと同じ条件でゲートされている理由については、SetTargetOrientationBasis()
		// 自身のコメントを参照(空中ではフリップ/きりもみ回転に合わせて回転せず、最後に
		// 接地していたときの向きのまま固定される)。
		m_camera.SetTargetOrientationBasis(focusCar.GetTrueForward(), focusCar.GetTrueRight(), focusCar.GetTrueUp());
	}
	// 空中では向きは変えず高さだけ上げる(CameraChase::SetTargetAirborne参照)。
	m_camera.SetTargetAirborne(!focusCar.CanDrive());
	// ドリフト中・急旋回中のCarCam用: パワースライド量と、車のヨー角速度(車の上方向まわり)。調整値が0(または量0・ヨー角速度が小さい)ならカメラは従来と同じ。
	m_camera.SetTargetDrift(focusCar.GetPowerslideAmount(), focusCar.GetAngularVelocity().Dot(focusCar.GetTrueUp()));
	m_specCutPending = false;
	m_camera.SetBallPosition(m_ball.GetPosition());
	// ゴールの寸法はImGuiで変更できるので毎フレーム渡す(CameraChase::SetGoalBounds参照)。
	m_camera.SetGoalBounds(m_arena.GoalHalfWidth, m_arena.GetEffectiveGoalHeight(), m_arena.GoalDepth);
	m_camera.Update(deltaSeconds);
	// 観戦のディレクター(2026-12-15、段階1): タイトルの背景と同じ判断(DirectorCamera)を、追うカメラの Update の後に呼ぶ(タイトルの背景が
	// update の後に呼ぶのと同じ順番)。ポーズ・リプレイ・ロード画面の待ちのあいだは、この update が手前で戻るので呼ばれない(時間も止まる)。
	// 特定のボットを追うカメラのあいだは、判断だけ進めて結果を使わない(LB / RB で戻ったときに、ディレクターの今の絵がすぐ出るように)。
	// タイトルの背景は TitleBackdropMatch が update の後に自分のディレクターで呼ぶので、ここでは呼ばない。
	// オートカム(2026-12-15、段階2)も同じ値で毎フレーム進める(選んでいないあいだも下で動かし、結果は使わない)。オートカムを選んでいれば、
	// その結果をいつも自由な位置のカメラとして渡す(置き場所・キックオフの寄りの絵と真上の絵・ゴールの寄りの絵)。
	if (m_spectate && !m_titleBackdrop) {
		const DirectorCamera::Input directorIn = BuildDirectorInput(deltaMicroseconds);
		m_specDirectorOut = ApplyDirectorCameraInput(m_specDirector, directorIn, m_specRig.GetMode() == SpectateCameraRig::Mode::Director);
		m_specAutoOut = m_specAuto.Update(BuildAutoCamInput(directorIn));
		if (m_specRig.GetMode() == SpectateCameraRig::Mode::AutoCam) {
			m_camera.SetPoseOverride(m_specAutoOut.poseActive, m_specAutoOut.position, m_specAutoOut.lookAt, m_specAutoOut.up, m_specAutoOut.fovHorizontal);
		}
		UpdateSpectateView(deltaSeconds);
	}

	// NOTE(追加・実機確認「車がポストに当たる」対応): 物理的な衝突ではなく、Arena::
	// IsTouchingGoalPost()による純粋な距離判定のみ(車・ボールの位置/速度には一切影響しない)。
	// 診断用(GET_STATEのcar/ball_touching_post)に毎フレーム更新しておく。
	m_carTouchingGoalPost = m_arena.IsTouchingGoalPost(m_car.GetPosition(), m_car.GetSize().x * 0.5f);
	m_ballTouchingGoalPost = m_arena.IsTouchingGoalPost(m_ball.GetPosition(), m_ball.GetRadius());
}

namespace {
	// 演出システム(条件が続く型)へ渡す、車1台分の状態(読むだけ)。排気口の位置は車の型・モデルから決まる。
	EffectCarState MakeEffectCarState(int slot, const Car& car)
	{
		EffectCarState s;
		s.slot = slot;
		s.boosting = car.IsBoosting();
		s.position = car.GetPosition();
		s.rotation = car.GetRotation();
		s.velocity = car.GetVelocity();
		s.nozzleLocal = CarModel::Get().GetExhaustLocal(CarTypes::Current());
		s.supersonicThreshold = car.GetSupersonicThreshold();
		return s;
	}

	// ブーストのエフェクトを使う前提条件: 車のモデルが読めている(排気口の位置がモデルから決まるため)。
	bool CarModelReady() { return CarModel::Get().EnsureLoaded(); }
}

void ArenaScene::draw(uint64_t deltaMicroseconds)
{
	// 演出システム(effects/EffectSystem)。ゲーム側が積んだ出来事を取り出して演出を始め、実時間のdtで進める。
	// 物理の固定ステップの外。ヘッドレスはdrawを呼ばないので、システム自体が作られない。
	// 描画は、3Dをこの関数の最後(Draw3D)、2DをHUDのImGuiフレーム内(init()のRedistHUDFunction→Draw2D)で行う。
	// ポーズ中は、実時間で進む演出・HUD・矢印のdtを0にして、止める(描画そのものは続くので、止まった画面が出る)。
	// 入場直後のロード画面の待ち(Hold・FadeOut)の間も、ポーズと同じく0にする(アリーナは描くが、何も進めない)。
	const bool loadHolding = IsLoadHolding();
	const std::chrono::steady_clock::time_point drawStart = std::chrono::steady_clock::now();
	const float fxDt = (m_pauseMenu.IsOpen() || loadHolding) ? 0.0f : static_cast<float>(deltaMicroseconds) * 1.0e-6f;
	// 演出が読むアリーナの寸法(読み取り専用。ゴール爆発の枠・床の層が使う)。毎フレーム渡し直すので、ゴールの寸法を変えても追従する。
	{
		EffectArenaInfo info;
		info.goalHalfWidth = m_arena.GoalHalfWidth;
		info.goalHeight = m_arena.GetEffectiveGoalHeight();
		info.goalDepth = m_arena.GoalDepth;
		info.goalLineZ = Arena::FieldDepth * 0.5f;
		info.fieldHalfWidth = Arena::FieldWidth * 0.5f;
		info.ceilingY = Arena::FieldHeight;
		info.goalCornerRadius = std::clamp(m_arena.GoalTunnelRadius, 0.0f, std::min(m_arena.GoalHalfWidth * 0.95f, info.goalHeight * 0.5f));
		info.goalPostTubeRadius = m_arena.GoalPostTubeRadius;
		info.goalPostForwardOffset = m_arena.GoalPostForwardOffset;
		EffectArenaInfo::Set(info);
	}
	EffectSystem::Get().Update(fxDt);
	// 客席の観客(gameplay/Crowd。見た目だけ)。自分の読み手から出来事を取り出して盛り上がり度を決め、観客の時計を進める。
	// dt は演出と同じ(ポーズ中とロード画面の待ちの間は0で止まる。リプレイ中は進む)。
	Crowd::Get().Update(fxDt);

	// サウンドの聞き手(読み取りだけ): 向き・上はカメラ、位置はListenerAtCar(ON=自分の車、OFF=カメラ)。
	// 観戦では映している車の位置(追う車・寄りの絵の車・特定のボット)。ディレクターの真上の絵とオートカムのときは、案に関係なくカメラの位置(2026-12-15)。
	// 観戦でなければ従来どおり自分の車。リプレイ(⑧)中は、仮のカメラが追っている車の記録の位置(物理の位置は止まっているため)。
	const Vector3 listenerCarPos = m_replayActive ? m_replayCurrent.cars[m_replayFocusSlot].position
		: (SpectateListensAtCamera() ? m_camera.GetPosition()
			: ((m_spectate && m_specShownSlot >= 0) ? CarAt(m_specShownSlot).GetPosition() : GetCameraFocusCar().GetPosition()));
	if (!m_titleBackdrop) {	// タイトルの背景は聞き手を動かさない(音は段階⑤で決める)
		Sound::SetListenerFromScene(m_camera.GetPosition(), m_camera.GetLookat() - m_camera.GetPosition(), m_camera.GetUP(), listenerCarPos);
	}

	// 落ち影(system/ShadowMap。見た目だけ)。影がオンのときだけ、太陽から見た深度を描く(影を落とすのは全車とボールだけ)。
	// 光源の行列を b1/b2 に入れたまま戻るので、この直後の m_camera.Draw() でカメラの行列に戻る。影がオフなら何もしない(資源も作らない)。
	// ロード画面の待ちの間は、上からメニューの背景を描き直す(その中で影のパスをする)ので、ここでは飛ばす。
	if (!loadHolding) {
		const ShadowMap::ArenaBox shadowBox = ShadowMap::BoxFromArena(Arena::FieldWidth, Arena::FieldDepth, Arena::FieldHeight, m_arena.GoalDepth);
		ShadowMap::Get().RenderPass(shadowBox, [&]() {
			for (int s = 0; s < m_carCount; ++s) {
				CarAt(s).DrawShadowCaster();
			}
			m_ball.DrawShadowCaster();
		});
	}

	m_camera.Draw();
	m_cameraMatricesValid = true;	// 今フレームのカメラの行列ができた(⑦の名札が画面の位置を求めるのに使う)
#ifdef _DEBUG
	// アシストの3D表示(Debugビルドだけ。assist/AssistSystem::DrawDebugOverlay)用に、今フレームのカメラの行列を渡す。読み取りだけ。
	DebugDraw3D::SetCamera(m_camera.GetViewMatrix(), m_camera.GetProjMatrix());
#endif

	// HUD(hud/HudSystem。ブーストメーターなど)。ゲーム側の値を読み取り専用の写し(HudSnapshot)にして渡し、実時間のdtで進める。
	// 描画は、HUDのImGuiフレーム内(init()のRedistHUDFunction→HudSystem::Draw)で行う。
	// 2026-11-24(⑦の B): m_camera.Draw() の後へ移した。名札(hud/elements/NameTagHud)が今フレームのカメラの行列で画面の位置を求めるため
	// (前は Draw の前で、1フレーム前の行列になっていた)。ほかの要素は HudSnapshot の値だけを読むので、呼ぶ位置を移しても同じ。
	if (!m_titleBackdrop) {	// タイトルの背景は HUD を描かない(HUD の関数も登録しない)
		BallOcclusion::Poll();	// ボールの輪郭: 前のフレームに出したクエリの結果を待たずに読む(MakeHudSnapshot が Latest を読む)
		HudSystem::Get().Update(fxDt, MakeHudSnapshot());
	}

	m_arena.Draw();
	m_arena.DrawGoalPosts();
	BoostPadView::Get().Draw(&m_boostPads);	// ブーストパッド(見た目だけ。床の後・車の前。取れないパッドは暗く、大パッドの球は消える)

	// ブーストエフェクト(見た目だけ。effects/defs/BoostEffect。演出システムが持つ「条件が続く間ずっと出る型」)。
	// 生成・更新は描画側で実時間のdtで行う(物理の1/120秒ステップの外。ヘッドレスはdrawを呼ばないので何も作られない)。
	// 車の円錐の炎は、エフェクト(煙・火花)が使える間は描かない。エフェクトを無効にした時や、モデル・テクスチャ・
	// シェーダーが読めずエフェクトが作れない時だけ、予備として円錐の炎を出す(車を描く前に決める)。
	EffectSystem& effects = EffectSystem::Get();
	const bool fxActive = effects.ActivateSustained("boost", &CarModelReady);
	// 超音速の風の線(見た目だけ。effects/defs/SupersonicWindEffect。2026-11-26)。車のモデルを使わないので前提条件は無い。
	const bool windActive = effects.ActivateSustained("supersonic_wind", nullptr);
	for (int s = 0; s < m_carCount; ++s) {
		CarAt(s).SetDrawConeFlame(!fxActive);
	}

	for (int s = 0; s < m_carCount; ++s) {
		CarAt(s).Draw();
	}
	// ボールの床の目印(gameplay/BallMarker。見た目だけ)が、点線の「奥側」を決めるのに使うカメラの位置(読むだけ)。
	BallMarker::SetCameraPosition(m_camera.GetPosition());
	// ボールのゴールラインの面で切った灰色の表示(gameplay/BallGoalLine。見た目だけ)が使う面(判定と同じ値)を毎フレーム渡す。
	BallGoalLine::SetPlane(MakeBallGoalPlane());
	m_ball.Draw();

	// 壁・天井の装飾のうち、天井の梁(不透明。見た目だけ。gameplay/ArenaDeco)。背景の前に描くので、隠れた空の画素が省かれる。
	ArenaDeco::Get().DrawOpaque(m_arena);

	// アリーナの外側の背景(空・太陽・スタジアム。見た目だけ)。不透明物を描いた後・ガラスと粒子より前。
	// 終わると、描画前に結ばれていたステート・シェーダー・マテリアルを戻す(gameplay/ArenaBackdrop.h)。
	m_backdrop.Draw(m_arena.GoalDepth);
	// 客席の観客(見た目だけ。gameplay/Crowd)。背景の直後(ガラス・粒子より前)。客席の寸法は背景の公開の値を読むだけ。
	Crowd::Get().Draw(m_backdrop, m_arena.GoalDepth, m_camera.GetPosition(), static_cast<float>(Application::GetHeight()), false);

	// ボール方向の矢印(見た目だけ。gameplay/BallArrow)。車・ボールの位置は読むだけで、物理・カメラには触れない。
	// 更新と描画は描画側(実時間のdt)で行う。ヘッドレスはdrawを呼ばないので何も作られない。
	{
		BallArrow::Input arrowIn;
		// 矢印は、カーカムのとき追っている車を中心に出す(プレイでは自分の車。観戦はいつもボールカメラなので出ない)。
		const Car& arrowCar = GetCameraFocusCar();
		// リプレイ(⑧)中は出さない(仮のカメラはボールカムで、矢印はカーカムだけの表示。物理の位置は止まっている)。
		arrowIn.carCam = m_camera.GetMode() == CameraChase::Mode::CarCam && !IsSpectateFreeView() && !m_replayActive;
		arrowIn.carPos = arrowCar.GetPosition();
		arrowIn.carUp = arrowCar.GetTrueUp();
		arrowIn.carRight = arrowCar.GetTrueRight();
		arrowIn.carForward = arrowCar.GetTrueForward();
		arrowIn.carWidth = arrowCar.GetSize().x;
		arrowIn.ballPos = m_ball.GetPosition();
		BallArrow& arrow = BallArrow::Get();
		arrow.Update(fxDt, arrowIn);
		arrow.Draw();
	}

	// サウンド(sound/)へ渡す車の状態(読み取りだけ。エンジン・ブースト・超音速・パワースライドのループの駆動用)。ヘッドレスはdrawを呼ばない。
	{
		const auto makeSoundCar = [](const Car& car) {
			Sound::SoundCarState c;
			c.valid = true;
			c.position = car.GetPosition();
			c.velocity = car.GetVelocity();
			c.canDrive = car.CanDrive();
			c.boosting = car.IsBoosting();
			c.powerslideAmount = car.GetPowerslideAmount();
			c.supersonicThreshold = car.GetSupersonicThreshold();
			return c;
		};
		Sound::SoundFrameState soundFrame;
		// リプレイ(⑧)中は車の状態を渡さない(エンジン・ブーストなどのループ音を消す。リプレイの音は後回し)。
		// 入場直後のロード画面の待ちの間も渡さない(エンジンなどのループ音を、アリーナが見える前に鳴らさない)。
		soundFrame.active = !m_replayActive && !loadHolding;
		if (soundFrame.active) {
			for (int s = 0; s < m_carCount; ++s) {
				soundFrame.cars[s] = makeSoundCar(CarAt(s));
			}
		}
		// 観客のざわめきと歓声(2026-12-01。sound/CrowdSoundController)。リプレイ中も鳴らし続け、ロード画面の待ちの間と観客を無効にしたときは鳴らさない。
		// 値は観客(gameplay/Crowd)の盛り上がり度をそのまま渡すので、見た目の盛り上がりと音の大きさの変化が同じ曲線になる。
		{
			const Crowd& crowd = Crowd::Get();
			soundFrame.crowdActive = !loadHolding && CrowdParams::Get().enabled;
			soundFrame.crowdExcitement = crowd.LoudestLevel();
			soundFrame.crowdCheerSerial = crowd.CheerSerial();
			soundFrame.crowdCheerVolume = crowd.CheerVolume();
		}
		if (!m_titleBackdrop) {	// タイトルの背景は車のループ音・観客のざわめきを渡さない(BGM だけ。段階⑤で決める)
			Sound::SetFrameState(soundFrame);
		}
	}

	// どの演出も使えない間は車の状態を渡さず、UpdateSustainedが粒子を消す(使えない演出は、状態を渡しても Clear されるだけ)。
	EffectFrameState fxFrame;
	if (fxActive || windActive) {
		for (int s = 0; s < m_carCount; ++s) {
			EffectCarState cs = MakeEffectCarState(s, CarAt(s));
			if (m_replayActive && s < m_replayCurrent.carCount) {
				// リプレイ(⑧)中のブーストの煙・火花・超音速の筋は、記録から補間した値で出す(物理の値は止まっている)。
				const GoalReplay::CarPose& pose = m_replayCurrent.cars[s];
				cs.boosting = pose.boosting;
				cs.position = pose.position;
				cs.rotation = pose.rotation;
				cs.velocity = pose.velocity;
			}
			fxFrame.cars[fxFrame.carCount++] = cs;
		}
		// カメラが見ている車と、カメラの値(演出へ渡す情報だけ。読まない演出には影響しない)。行列は今フレームの m_camera.Draw() の後なので今の値。
		fxFrame.focusSlot = EffectFocusSlot();
		fxFrame.cameraValid = m_cameraMatricesValid;
		if (m_cameraMatricesValid) {
			const Matrix4x4 view = m_camera.GetViewMatrix();
			Vector3 forward(view._13, view._23, view._33);	// 行ベクトルの view 行列の3列目=カメラの前
			forward.Normalize();
			fxFrame.cameraPosition = m_camera.GetPosition();
			fxFrame.cameraForward = forward;
			fxFrame.cameraProjScaleY = m_camera.GetProjMatrix()._22;
			fxFrame.viewportHeight = static_cast<float>(Application::GetHeight());
			fxFrame.cameraViewProj = view * m_camera.GetProjMatrix();
		}
	}
	// リプレイの爆発は2026-11-25から出来事 ReplayGoalBurst(update の ApplyReplayPose が積む)で始まる(EffectSystem::Update が取り出す)。
	effects.UpdateSustained(fxDt, fxFrame);
	// 描画順: 既定は「ガラスの後」(Bの案)。「ガラスの前」(A)にすると、エフェクトの上にガラスの線が重なる(エフェクトの設定 DrawBeforeGlass)。
	effects.DrawSustained(EffectDrawLayer::BeforeGlass, m_camera.GetPosition());
	// 壁・天井(半透明のガラス)は、車・ボールを描いた後に描く(Arena::DrawTransparent参照)。
	m_arena.DrawTransparent();
	// 壁・天井の装飾のうち、縁の線・根元の光・照明のにじみ(見た目だけ。gameplay/ArenaDeco)。ガラスの直後に足しただけで、既存の層の順番は変えていない。
	ArenaDeco::Get().DrawLights(m_arena, m_camera.GetViewMatrix(), m_camera.GetProjMatrix(), static_cast<float>(Application::GetHeight()));
	effects.DrawSustained(EffectDrawLayer::AfterGlass, m_camera.GetPosition());

	// 演出システムの3D部分(ゴールの粒子の爆発など。ガラスの後)。見た目だけ。
	effects.Draw3D(m_camera.GetPosition());

	// ボールの輪郭(2026-12-02): 3D を描き終えた所(シーンの奥行きがまだ結ばれている)で、ボールの中心の手前の小さな円盤が隠れているかを
	// オクルージョンクエリで調べる(system/BallOcclusion。色も奥行きも書かない。結果は次のフレームの Poll で読む)。ロード画面の待ちの間は出さない。
	if (!loadHolding && !m_titleBackdrop) {
		Vector3 ballPos;
		const bool ballVisible = BallDrawState(ballPos);
		BallOcclusion::Issue(ballVisible, m_camera.GetViewMatrix() * m_camera.GetProjMatrix(), m_camera.GetPosition(), m_camera.GetProjMatrix()._22,
			static_cast<float>(Application::GetHeight()), ballPos, m_ball.GetRadius(), BallOutlineText::kOcclusionRangeRatio);
	}

	// 入場直後のロード画面(scene/LoadingScreen): 待ちの間に描いた回数と、最初の1回・待ちの後の最初の1回の CPU 時間を知らせる(RPC GET_LOADING。
	// 最初の描画で作る資源(空のシェーダー・エフェクト・ボールのモデル)が待ちの間に作られたことを、待ちの後の最初の描画が軽いことで確かめる)。
	if (m_loadEntered && (loadHolding || !m_loadLiveDrawNoted)) {
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - drawStart).count();
		LoadingScreen::NoteArenaDraw(loadHolding, ms);
		if (!loadHolding) {
			m_loadLiveDrawNoted = true;
		}
	}
	// 待ちの間は、描いたアリーナの上に、ロード画面の背景(メニューの背景のタイトルのプリセット)を描き直す。奥行きだけを消してから描く
	// (メニューの背景の空は画面全体を最も奥で塗るので、アリーナの絵は全部上書きされる)。暗くする・文字は HUD のフレームで LoadingScreen::Draw が重ねる。
	if (loadHolding) {
		ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
		ID3D11RenderTargetView* rtv = nullptr;
		ID3D11DepthStencilView* dsv = nullptr;
		ctx->OMGetRenderTargets(1, &rtv, &dsv);
		if (dsv) {
			ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
			dsv->Release();
		}
		if (rtv) {
			rtv->Release();
		}
		MenuStage::Get().Draw(MenuStage::Screen::Title);
	}
	ShadowMap::Get().EndFrame();	// 次のフレームは、影のパスが済むまで床は影を受けない
}

int ArenaScene::PhysicsBodyCount() const
{
	if (auto* bulletWorld = dynamic_cast<BulletPhysicsWorld*>(m_physicsWorld.get())) {
		return bulletWorld->BodyCount();
	}
	return -1;
}

void ArenaScene::ResetPersistentState()
{
	// SceneManager は切り替え前のシーンの dispose() を呼ばない(CLAUDE.md 既知の問題(H))ので、使い回される単一インスタンスは前回の状態のまま残る。
	// ここで、見た目・内部状態だけを新規起動と同じにする。設定値・調整値・GPUリソース・共有の乱数(固定シード)・アシストの一時の上書き(SET_ASSIST)には触れない。
	// どれも、まだ作られていなければ(ヘッドレス・最初の入場)何もしない。
	EffectSystem::ResetForNewScene();	// 実行中の演出を止め、ブーストの煙・火花・筋の粒子と車ごとの状態を消す
	HudSystem::ResetForNewScene();		// ブーストメーターの表示値・光・閃光・流線を捨てる(次の更新で実際の残量から始まる)
	BallArrow::Get().ResetState();		// 矢印の向きの履歴と状態を捨てる
	AssistSystem::ResetState();			// アシストの内部状態と車ごとの記録を捨てる
	Crowd::ResetForNewScene();			// 観客の盛り上がり度を平常に戻し、観客の読み手に溜まった出来事を捨てる(設定・GPU 資源・時計は残す)
	BallOcclusion::ResetResults();		// ボールの輪郭の判定の古い結果を捨てる(GPU 資源は残す)
}

void ArenaScene::dispose()
{
	Sound::SetPaused(false);
	Sound::ResetScene();		// 車のループの音を止め、サウンドへ渡す車の状態を空にする(ヘッドレスでは何もしない)
	EffectSystem::Release();	// 実行中の演出を全て止めて破棄する。ブーストのエフェクトのGPUリソース(テクスチャ・シェーダー・バッファ)と粒子も解放する(次のinit後の最初のdrawで作り直す)
	HudSystem::Release();		// HUDの要素を破棄する(次のinitのLoadSettingGroup("Hud")で作り直す)
	AssistSystem::Release();	// アシストを破棄する(次のGetで登録と既定値から作り直し、initのLoadSettingGroup("Assist")で保存値が入る)
	BallArrow::Get().Release();
	ArenaDeco::Get().Release();	// 壁・天井の装飾の GPU 資源(試合とメニューの背景で共有。次の Draw で作り直す)
	Crowd::Get().Release();		// 客席の観客の GPU 資源(試合とメニューの背景で共有。次の Draw で作り直す)
	BoostPadView::Get().Release();	// ブーストパッドの見た目の GPU 資源(試合とメニューの背景で共有。次の Draw で作り直す)
	BallMarker::Get().Release();	// ボールの床の目印の GPU 資源(次の Draw で作り直す)
	BallOcclusion::Release();		// ボールの輪郭の判定のクエリとシェーダー(何度呼んでも安全。次の Issue で作り直す)
	ShadowMap::Get().Release();		// 影のシャドウマップの GPU 資源(試合とメニューの背景で共有。何度呼んでも安全。次に影がオンで描くときに作り直す)
	m_ball.Dispose();
	m_car.Dispose();
	for (Car& bot : m_bots) {
		bot.Dispose();	// 作っていない車でも安全(Car::Dispose()はbody未生成時no-op)
	}
	m_arena.Dispose();

	if (m_physicsWorld) {
		m_physicsWorld->Dispose();
		m_physicsWorld.reset();
	}
}

//==============================================================================
// タイトルの背景のボット戦(2026-12-13、段階④の①)
//   gameplay/TitleBackdropMatch が持つ ArenaScene(シーンの切り替えには使わない)。ボットだけの試合(観戦と同じ組み方)で、
//   得点・試合時間・リプレイ・リザルトへの移動・HUD・ポーズ・本物の入力・調整の窓・GameModeState・試合の乱数に触れない。
//   ボットは試合と同じ update のループ(m_ais[slot].Update)をそのまま通る。
//==============================================================================
void ArenaScene::InitAsTitleBackdrop(const TitleBackdropConfig& config)
{
	m_titleBackdrop = true;
	m_titleBackdropConfig = config;
	m_titleBackdropStarted = false;
	m_titleBackdropReleased = false;
	m_titleBackdropGoals = 0;
	m_titleBackdropKickoffs = 0;
	m_titleKickoffRng.seed(config.kickoffSeed);
	m_titleExplosionRng.seed(config.explosionSeed);
	init();
}

void ArenaScene::StartTitleBackdropKickoff()
{
	if (!m_titleBackdrop || m_titleBackdropReleased) {
		return;
	}
	StartKickoff();
	m_titleBackdropStarted = true;
}

void ArenaScene::ReleaseAsTitleBackdrop()
{
	// ArenaScene::dispose は使わない(Sound::ResetScene で BGM まで止め、メニューの背景と共有の GPU 資源=装飾・観客・ブーストパッド・
	// ボールの目印・影まで解放して、セレクトの寄りの途中で作り直しの引っかかりが出るため)。背景だけが持つものを片付ける。
	// 空・スタジアム(m_backdrop)とアリーナの描画メッシュは、この ArenaScene を壊すときにメンバーと一緒に解放される(TitleBackdropMatch が続けて壊す)。
	if (!m_titleBackdrop || m_titleBackdropReleased) {
		return;
	}
	m_titleBackdropReleased = true;
	m_titleBackdropStarted = false;
	EffectSystem::Release();	// 背景の draw が作ったブーストの煙などの演出(次の本物のアリーナの最初の draw で作り直す)
	m_ball.Dispose();
	m_car.Dispose();
	for (Car& bot : m_bots) {
		bot.Dispose();
	}
	m_arena.Dispose();
	if (m_physicsWorld) {
		m_physicsWorld->Dispose();
		m_physicsWorld.reset();
	}
	GameEvents::ClearCarSlots();	// 背景の車の体の番号を対応表に残さない
}

DirectorCamera::Output ArenaScene::ApplyDirectorCamera(DirectorCamera& director, uint64_t deltaMicroseconds, bool apply)
{
	return ApplyDirectorCameraInput(director, BuildDirectorInput(deltaMicroseconds), apply);
}

DirectorCamera::Input ArenaScene::BuildDirectorInput(uint64_t deltaMicroseconds)
{
	DirectorCamera::Input in;
	in.dt = std::min(static_cast<float>(deltaMicroseconds) / 1000000.0f, 1.0f / 60.0f);	// update と同じ切り方
	in.carCount = std::min(m_carCount, DirectorCamera::kMaxCars);
	const Vector3 ballPos = m_ball.GetPosition();
	in.ballPosition = ballPos;
	in.kickoff = m_kickoffActive;
	in.celebration = m_goalCelebrationActive;
	if (const BallTouch* t = m_touchHistory.Recent(0)) {
		in.lastTouchSlot = t->slot;
		in.lastTouchTick = t->lastTick;
	}
	in.arenaHalfWidth = Arena::FieldWidth * 0.5f;
	in.arenaCeiling = Arena::FieldHeight;
	in.arenaHalfDepth = Arena::FieldDepth * 0.5f;
	const bool newBrain = BotAI::ActiveBrain() == BotAI::Brain::StateMachine;
	for (int s = 0; s < in.carCount; ++s) {
		const Car& car = CarAt(s);
		DirectorCamera::CarIn& c = in.cars[s];
		c.valid = true;
		c.position = car.GetPosition();
		c.forward = car.GetTrueForward();
		float eta = -1.0f;
		int source = 0;
		if (!IsHumanSlot(s)) {
			const float planEta = newBrain ? m_botTeam.Plan(s).chaseEta : 1e9f;
			if (planEta >= 0.0f && planEta < 1e8f) {
				eta = planEta;
				source = 1;
			} else {
				eta = BotDrive::EstimateArrival(BotDrive::MakeQuery(car, ballPos)).total;
				source = 2;
			}
		}
		c.eta = eta;
		m_directorEta[s] = eta;
		m_directorEtaSource[s] = source;
	}
	return in;
}

DirectorCamera::Output ArenaScene::ApplyDirectorCameraInput(DirectorCamera& director, const DirectorCamera::Input& in, bool apply)
{
	const DirectorCamera::Output out = director.Update(in);
	if (!apply) {
		return out;	// 観戦の特定のボットを追うカメラ: 判断だけ進める(カメラ・追う車は触らない)
	}
	if (out.followSlot >= 0 && out.followSlot < m_carCount && m_spectate) {
		if (m_specRig.SetFollowSlot(out.followSlot) || out.cut) {
			// カット: 0.4秒のブレンドを始めず、ボールカメラの向き・車の位置の遅れの記録を捨てる。新しい車の向きを一度渡す(次の update で1コマで決まる)。
			const Car& focus = CarAt(out.followSlot);
			m_camera.Cut();
			m_camera.SetTargetPosition(focus.GetPosition());
			m_camera.SetTargetYaw(focus.GetYaw());
			m_camera.SetTargetOrientationBasis(focus.GetTrueForward(), focus.GetTrueRight(), focus.GetTrueUp());
		}
	}
	m_camera.SetPoseOverride(out.poseActive, out.position, out.lookAt, out.up, out.fovHorizontal);
	return out;
}

AutoCamera::Input ArenaScene::BuildAutoCamInput(const DirectorCamera::Input& base) const
{
	AutoCamera::Input in;
	in.base = base;
	in.ballVelocity = m_ball.GetVelocity();
	in.ballRadius = m_ball.GetRadius();
	// 演出の間だけ得点者(オウンゴール・接触なしは -1 で、そのときは最新の接触の車)
	if (m_goalCelebrationActive && m_hasLastGoal) {
		in.goalScorerSlot = m_lastGoal.scorerSlot;
	}
	in.goalHalfWidth = m_arena.GoalHalfWidth;
	in.goalHeight = m_arena.GetEffectiveGoalHeight();
	const float w = static_cast<float>(Application::GetWidth());
	const float h = static_cast<float>(Application::GetHeight());
	in.aspect = (w > 0.0f && h > 0.0f) ? w / h : 16.0f / 9.0f;
	return in;
}

float ArenaScene::BotChaseEta(int slot) const
{
	if (slot < 0 || slot >= m_carCount || IsHumanSlot(slot)) {
		return -1.0f;
	}
	return m_botTeam.Plan(slot).chaseEta;
}

// NOTE(追加): ヘッドレスRPC(DebugRpcServer)の`GET_STATE`コマンド向け。車・ボール・試合状態を
// 1回にまとめて返す(ArenaScene.hのArenaStateSnapshot参照)。
HudSnapshot ArenaScene::MakeHudSnapshot() const
{
	HudSnapshot s;
	s.boostAmount = m_lastCarDebugInfo.boostAmount;
	s.boostCapacity = m_lastCarDebugInfo.boostCapacity;
	s.boosting = m_car.IsBoosting();
	s.boostUnlimited = m_car.IsUnlimitedBoost();
	// 観戦: ブーストの値は映している車(追う車・寄りの絵の車・特定のボット)のものに替える(ブーストメーターの見た目は変えず、渡す値だけを替える)。
	// 真上の絵(車を映していない)では boostVisible=偽(隠すのはHUD側)。タイトルの背景は追う車のまま(HUD を描かない。RPC の値だけ)。
	if (m_spectate) {
		const bool free = IsSpectateFreeView();
		const int slot = (!m_titleBackdrop && m_specShownSlot >= 0) ? m_specShownSlot : m_specRig.FollowSlot();
		const Car& followed = CarAt(slot);
		const CarDebugInfo info = followed.GetDebugInfo(CarInput{});
		s.boostAmount = info.boostAmount;
		s.boostCapacity = info.boostCapacity;
		s.boosting = followed.IsBoosting();
		s.boostUnlimited = followed.IsUnlimitedBoost();
		s.spectateCamState = free ? 2 : 1;
		if (!free) {
			s.spectateFollowTeam = m_slots[slot].team;
			s.spectateFollowNumber = slot + 1;	// 観戦では「ボット N」の N=スロット+1(メンバー表・リザルトと同じ)
		}
		s.spectateMode = static_cast<int>(m_specRig.GetMode());
		s.spectateTargetSerial = m_titleBackdrop ? m_specRig.Serial() : m_specShownSerial;
		s.boostVisible = !free && !IsSpectateAutoCam();	// オートカムでは、寄りの絵(キックオフ・ゴール)のあいだも隠す
		// 観戦の帯(段階3): 並びとチーム、選んでいる札、キーの表記(直前に入力した機械)。タイトルの背景は HUD を描かないが値は同じ式で入れる。
		s.spectateEntryCount = std::min(m_specRig.EntryCount(), HudSnapshot::kSpectateMaxEntries);
		for (int i = 0; i < s.spectateEntryCount; ++i) {
			s.spectateEntryTeam[i] = (i < m_carCount) ? m_slots[i].team : -1;
		}
		s.spectateSelected = m_specRig.SelectedIndex();
		s.spectateInputDevice = static_cast<int>(InputDevice::Current());
	}
	// キーの表記(段階4): トレーニングのリセット(R / BACK)とリプレイを飛ばすキー(今のジャンプの割り当て)。
	s.inputDevice = static_cast<int>(InputDevice::Current());
	{
		const std::string skipKey = (InputDevice::Current() == InputDevice::Kind::Pad)
			? std::string(GetXboxButtonCapName(m_xboxBindings.Get(XboxAction::Jump)))
			: GetKeyCapName(m_keyBindings.Get(CarAction::Jump));
		std::snprintf(s.replaySkipKey, sizeof(s.replaySkipKey), "%s", skipKey.c_str());
	}
	// 得点・時間はボット戦だけ。トレーニングはMatchStateを読まない(更新もリセットもされず、前回の試合の値が残るため)。
	if (m_mode == GameMode::VsBot) {
		const MatchState& match = MatchState::GetInstance();
		s.matchActive = true;
		s.scoreBlue = match.GetHomeScore();
		s.scoreOrange = match.GetAwayScore();
		s.matchRemainingSeconds = match.GetRemainingSeconds();
		s.matchZeroWait = match.IsZeroWait();
		s.matchOvertime = match.IsOvertime();
		s.matchOvertimeSeconds = match.GetOvertimeSeconds();
		s.spectate =(GameModeState::GetInstance().GetPlayStyle() == VsBotPlayStyle::Spectate);
		s.teamSize = m_teamSize;
	}
	// ゴール後のリプレイ(⑧)。⑦が表示・暗転に使う値(今はどの HUD も読まない)。
	s.replayActive = m_replayActive;
	if (m_replayActive) {
		s.replayElapsed = static_cast<float>(m_replay.PlaybackElapsed());
		s.replayLength = static_cast<float>(m_replay.PlaybackLength());
		s.replayGoalOffset = static_cast<float>(m_replay.GoalTime() - m_replay.PlaybackStart());
	}
	// キックオフのカウントダウン(⑦ hud/elements/KickoffCountdownHud)。以前の ImGui の数字と同じくボット戦(観戦を含む)だけ。
	// トレーニングは RESET_MATCH でカウントダウンが始まることがあるが、今までどおり出さない(既定値のまま)。
	if (m_mode == GameMode::VsBot) {
		s.kickoffActive = m_kickoffActive;
		s.kickoffRemaining = m_kickoffActive ? m_kickoffTimer : 0.0f;
		s.kickoffGoAge = m_kickoffGoAge;
		s.kickoffElapsed = m_kickoffActive ? std::max(0.0f, kKickoffCountdownDuration - m_kickoffTimer) : 0.0f;
		s.kickoffAfterReplay = m_kickoffActive && m_kickoffAfterReplay;
		// リプレイ中の画面(⑦の A hud/elements/ReplayHud)。値を読むだけ。
		s.goalCelebrationActive = m_goalCelebrationActive;
		if (m_goalCelebrationActive) {
			// 演出の長さは update と同じ GoalBlast::GoalCelebrationSeconds()(GoalEffect に演出関数が差し込まれているときは終わりが分からないので、残りは長さからの見積もり)
			s.goalCelebrationRemaining = std::max(0.0f, GoalBlast::GoalCelebrationSeconds() - m_goalCelebrationTimer);
			s.replayPending = GoalReplay::IsEnabled() && m_replay.HasGoal();
		}
		if (m_hasLastGoal && (m_goalCelebrationActive || m_replayActive)) {
			s.replayScoringTeam = m_lastGoal.scoringTeam;
			s.replayBallSpeed = m_lastGoal.ballSpeed;
			if (m_lastGoal.scorerSlot >= 0 && m_lastGoal.scorerSlot < m_carCount) {
				s.replayScorerKind = 1;
				s.replayScorerSlot = m_lastGoal.scorerSlot;
				s.replayScorerTeam = m_slots[m_lastGoal.scorerSlot].team;
			} else {
				s.replayScorerKind = 2;	// オウンゴール・得点者なし: 得点したチームの名前
			}
		}
		// 車の上の名札(⑦の B hud/elements/NameTagHud)。どの車に出すかは HUD 側の純粋関数(hud/NameTagText)が決める。ここは値を読むだけ。
		// リプレイ中は物理の位置が止まっているので、記録から補間した値(m_replayCurrent)を使う。
		const int n = std::min(m_carCount, static_cast<int>(HudSnapshot::kMaxNameTagCars));
		s.nameTagCarCount = n;
		for (int k = 0; k < n; ++k) {
			HudNameTagCar& c = s.nameTagCars[k];
			c.valid = true;
			c.slot = k;
			c.team = m_slots[k].team;
			c.position = (m_replayActive && k < m_replayCurrent.carCount) ? m_replayCurrent.cars[k].position : CarAt(k).GetPosition();
		}
		s.replayFocusSlot = m_replayActive ? m_replayFocusSlot : -1;
		// ボール(名札がボールの奥にあるときに薄くするため。描くときと同じ値: リプレイ中は記録、それ以外は物理の値と「物理の世界にいるか」)。
		s.nameTagBallVisible = m_replayActive ? m_replayCurrent.ball.visible : m_ball.IsInWorld();
		s.nameTagBallPosition = m_replayActive ? m_replayCurrent.ball.position : m_ball.GetPosition();
		s.nameTagBallRadius = m_ball.GetRadius();
	}
	// ボールの輪郭(hud/elements/BallOutlineHud)。モードに関係なく入れる。描くときと同じ値(リプレイ中は記録)と、中心が隠れているかの最新の結果。
	s.outlineBallVisible = BallDrawState(s.outlineBallPosition);
	s.outlineBallRadius = m_ball.GetRadius();
	{
		const BallOcclusion::Result occ = BallOcclusion::Latest();
		s.outlineOcclusionValid = occ.valid;
		s.outlineVisibleFraction = occ.visibleFraction;
	}
	// カメラの行列(名札の画面の位置)。描画で作られたときだけ(ヘッドレスは偽)。camera.h の既存のゲッターを読むだけ。
	s.cameraValid = m_cameraMatricesValid;
	if (m_cameraMatricesValid) {
		s.cameraViewProj = m_camera.GetViewMatrix() * m_camera.GetProjMatrix();
		s.cameraPosition = m_camera.GetPosition();
	}
	return s;
}

// 観戦のカメラ操作(すべて固定の割り当て。操作タブの割り当てには従わない。2026-12-15 の段階3で一列の並びの形にした)。押した瞬間だけ反応する(Triggered)。
//   並び: 青のボット(番号順)→ オレンジのボット(番号順)→ ディレクター → オートカム(camera/SpectateCameraRig)。
//   コントローラー(Xbox): LB=前、RB=次。端まで行ったら反対の端へ。
//   キーボード: 文字の段の数字キー 1〜9 で並びの番号を直接選ぶ(1v1 は 1〜4、2v2 は 1〜6、3v3 は 1〜8。並びに無い数字は何もしない)。
//     テンキーの 1〜9 も同じ番号(2026-12-15、段階3の承認のときにユーザーが決めた。札の下の数字の表記は分けない)。表は SpectateDigitOfKey。
//     Debug で ImGui の文字の入力欄に打っている間は数字キーを読まない。
//   Q / E・← →・十字キー・Y / C では観戦のカメラは替わらない。切り替えはどれも1コマのカット。
void ArenaScene::ReadSpectateCameraInput(CInputManager& input)
{
	if (input.IsXboxControllerConnected()) {
		if (input.IsXboxButtonTriggered(XINPUT_GAMEPAD_LEFT_SHOULDER)) {
			DebugSpectateCamera(-1, -1, 1, true);
		}
		if (input.IsXboxButtonTriggered(XINPUT_GAMEPAD_RIGHT_SHOULDER)) {
			DebugSpectateCamera(-1, -1, 2, true);
		}
	}
	const bool typing = ImGui::GetCurrentContext() != nullptr && ImGui::GetIO().WantTextInput;
	if (!typing) {
		static const int kKeys[] = {
			DIK_1, DIK_2, DIK_3, DIK_4, DIK_5, DIK_6, DIK_7, DIK_8, DIK_9,
			DIK_NUMPAD1, DIK_NUMPAD2, DIK_NUMPAD3, DIK_NUMPAD4, DIK_NUMPAD5, DIK_NUMPAD6, DIK_NUMPAD7, DIK_NUMPAD8, DIK_NUMPAD9,
		};
		for (int dik : kKeys) {
			if (input.IsKeyTriggered(dik)) {
				const int k = SpectateDigitOfKey(dik);
				if (k > 0) DebugSpectateCamera(-1, -1, 100 + k, true);
			}
		}
	}
}

int ArenaScene::SpectateDigitOfKey(int dik)
{
	if (dik >= DIK_1 && dik <= DIK_9) return dik - DIK_1 + 1;	// 文字の段: DIK_1〜DIK_9 は連番(0x02〜0x0A)
	switch (dik) {	// テンキー: 連番ではない(7・8・9 が 0x47〜0x49、4・5・6 が 0x4B〜0x4D、1・2・3 が 0x4F〜0x51)
	case DIK_NUMPAD1: return 1;
	case DIK_NUMPAD2: return 2;
	case DIK_NUMPAD3: return 3;
	case DIK_NUMPAD4: return 4;
	case DIK_NUMPAD5: return 5;
	case DIK_NUMPAD6: return 6;
	case DIK_NUMPAD7: return 7;
	case DIK_NUMPAD8: return 8;
	case DIK_NUMPAD9: return 9;
	default: return 0;
	}
}

// Decides whether the camera that follows the watched car uses the ball cam. This is the single place for that decision.
// Today every watched car is a bot, so it is always ON (the spectator cannot turn it off).
bool ArenaScene::FollowedCarUsesBallCam() const
{
	// TODO(future): when a human player can be watched, return that player's own camera state (their ball cam ON/OFF) here.
	return true;
}

void ArenaScene::OnSpectateCameraChanged(bool cut)
{
	// 追う車のカメラは、追う車のボールカムの状態に従う(今は常にボールカメラ)。見回しの角度は観戦では使わないので0へ戻す。
	m_camera.SetMode(FollowedCarUsesBallCam() ? CameraChase::Mode::BallCam : CameraChase::Mode::CarCam);
	m_camera.ResetManualLook();
	BallArrow::Get().ResetState();	// 矢印の向きの履歴は、前に追っていた車のもの
	if (cut) {
		m_specCutPending = true;	// 次のカメラの区間で1コマのカット(追う車が替わった)
	}
}

bool ArenaScene::DebugSpectateCamera(int mode, int followSlot, int press, bool remember)
{
	if (!m_spectate || m_titleBackdrop) {
		return false;	// タイトルの背景は人の操作でカメラを替えない
	}
	const SpectateCameraRig::Mode modeBefore = m_specRig.GetMode();
	const int followBefore = m_specRig.FollowSlot();
	if (mode >= 1) {
		m_specRig.SetMode(mode);
	}
	if (followSlot >= 0 && followSlot < m_carCount) {
		if (m_specRig.GetMode() != SpectateCameraRig::Mode::Bot) {
			m_specRig.SetMode(static_cast<int>(SpectateCameraRig::Mode::Bot));
		}
		m_specRig.SetFollowSlot(followSlot);
	}
	if (press == 1 || press == 2) {
		m_specRig.Step(press == 1 ? -1 : +1);	// LB=前・RB=次(端で反対の端へ)
	} else if (press > 100) {
		m_specRig.SelectIndex(press - 101);		// 数字キー k は並びの k 番目(並びに無ければ何もしない)
	}
	const SpectateCameraRig::Mode modeAfter = m_specRig.GetMode();
	if (modeAfter != modeBefore || m_specRig.FollowSlot() != followBefore) {
		// 特定のボットを追うカメラで追う車が替わった・入ったときはここでカット。ディレクターへ替えたときは、ディレクターが選んだ車が違えば
		// ApplyDirectorCamera がカットし、同じ車ならそのまま続く(寄りの絵・真上の絵ならその場で上書きの絵になる)。オートカムはその場で上書きの絵になる。
		const bool botView = (modeAfter == SpectateCameraRig::Mode::Bot);
		OnSpectateCameraChanged(botView);
	}
	if (remember) {
		// 試合をまたいで覚える(保存しない。ボットはスロットとチームで覚え、次の試合の init で同じスロット・同じチームにいれば戻す)。
		s_specMemory.mode = static_cast<int>(modeAfter);
		s_specMemory.slot = (modeAfter == SpectateCameraRig::Mode::Bot) ? m_specRig.FollowSlot() : -1;
		s_specMemory.team = (modeAfter == SpectateCameraRig::Mode::Bot) ? m_slots[m_specRig.FollowSlot()].team : -1;
	}
	return true;
}

void ArenaScene::RestartSpectateDirector()
{
	// 種: RPC で指定されていればその値、なければ起動ごとの乱数(本物の試合は毎回違う順番で寄りの絵を映す)。
	if (s_specDirectorSeedOverride >= 0) {
		m_specDirectorSeed = static_cast<uint32_t>(s_specDirectorSeedOverride);
	} else {
		std::random_device rd;
		m_specDirectorSeed = rd();
	}
	m_specDirector.Reset(m_specDirectorSeed);
	m_specDirectorOut = DirectorCamera::Output{};
	// オートカムの中のディレクターの部品(キックオフの寄りの絵)は、観戦のディレクターと同じ種にする(同じ値を受け取るので、寄りの絵の順番が
	// ディレクターとそろい、キックオフの途中でディレクター ⇔ オートカムを替えても絵が跳ばない)。
	m_specAuto.Reset(m_specDirectorSeed);
	m_specAutoOut = AutoCamera::Output{};
}

void ArenaScene::UpdateSpectateView(float deltaSeconds)
{
	// 今映っているものを決める: 特定のボットを追うカメラ → そのボット。ディレクター → 上書きの絵が無ければ追う車、寄りの絵ならその車、真上の絵なら車なし。
	SpecView view = SpecView::Follow;
	int shown = m_specRig.FollowSlot();
	if (m_specRig.GetMode() == SpectateCameraRig::Mode::Director && m_specDirectorOut.poseActive) {
		if (m_specDirector.GetPhase() == DirectorCamera::Phase::Shots && m_specDirector.ShotCar() >= 0 && m_specDirector.ShotCar() < m_carCount) {
			view = SpecView::Shot;
			shown = m_specDirector.ShotCar();
		} else {
			view = SpecView::Free;
			shown = -1;
		}
	} else if (m_specRig.GetMode() == SpectateCameraRig::Mode::AutoCam) {
		// オートカム: 寄りの絵(キックオフ・ゴール)はその車、置き場所と真上の絵は車なし。
		if (m_specAutoOut.shownSlot >= 0 && m_specAutoOut.shownSlot < m_carCount) {
			view = SpecView::Shot;
			shown = m_specAutoOut.shownSlot;
		} else {
			view = SpecView::Free;
			shown = -1;
		}
	}
	if (view != m_specView || shown != m_specShownSlot) {
		++m_specShownSerial;
		if (shown >= 0 && shown != m_specShownSlot) {
			BallArrow::Get().ResetState();
		}
	}
	// 「自分」のスロットをボールにいちばん近い車にするあいだ(真上の絵か、オートカムのあいだずっと)。
	const bool nearestLocal = (view == SpecView::Free) || (m_specRig.GetMode() == SpectateCameraRig::Mode::AutoCam);
	const bool wasNearestLocal = (m_specView == SpecView::Free) || m_specPrevAutoCam;
	const bool enteredFree = nearestLocal && !wasNearestLocal;
	m_specPrevAutoCam = (m_specRig.GetMode() == SpectateCameraRig::Mode::AutoCam);
	m_specView = view;
	m_specShownSlot = shown;

	// 「自分」のスロット(衝突の火花は自分が関わる出来事だけ出す・車のループ音の優先・ブーストパッドの音の音量)。
	// 車を映しているあいだはその車。真上の絵のあいだはボールにいちばん近い車で、2秒より短い間隔では替えない(真上の絵に入った瞬間だけはすぐ決める)。
	m_specLocalSince += std::max(0.0f, deltaSeconds);
	int local = shown;
	if (nearestLocal) {
		const Vector3 ball = m_ball.GetPosition();
		int nearest = -1;
		float best = 1e30f;
		for (int s = 0; s < m_carCount; ++s) {
			const float d = (CarAt(s).GetPosition() - ball).LengthSquared();
			if (d < best) { best = d; nearest = s; }
		}
		local = m_specLocalSlot;
		if (enteredFree) {
			local = nearest;
			m_specLocalSince = 0.0f;	// 入った瞬間に選んだ車も、2秒は替えない(同じ車のままでも数え直す)
		} else if (m_specLocalSlot < 0 || (nearest != m_specLocalSlot && m_specLocalSince >= kSpectateLocalSlotHoldSeconds)) {
			local = nearest;
		}
	}
	if (local >= 0 && local != m_specLocalSlot) {
		m_specLocalSlot = local;
		m_specLocalSince = 0.0f;
		GameEvents::SetLocalSlot(local);
	}
}

void ArenaScene::DebugCameraLook(float stickX, float stickY, float mouseX, float mouseY)
{
	if (stickX > -999.0f) m_injectedCamLookStickX = stickX;
	if (stickY > -999.0f) m_injectedCamLookStickY = stickY;
	if (mouseX > -999.0f) m_injectedCamLookMouseX += mouseX;
	if (mouseY > -999.0f) m_injectedCamLookMouseY += mouseY;
}

ArenaSpectateCamSnapshot ArenaScene::GetSpectateCameraSnapshot() const
{
	ArenaSpectateCamSnapshot c;
	c.spectate = m_spectate;
	if (!m_spectate) {
		return c;
	}
	c.mode = static_cast<int>(m_specRig.GetMode());
	c.selected = m_specRig.SelectedIndex();
	c.entryCount = m_specRig.EntryCount();
	c.memoryMode = s_specMemory.mode;
	c.memorySlot = s_specMemory.slot;
	c.memoryTeam = s_specMemory.team;
	c.view = static_cast<int>(m_specView);
	c.chaseSlot = m_specRig.FollowSlot();
	c.rigSerial = m_specRig.Serial();
	c.cameraMode = (m_camera.GetMode() == CameraChase::Mode::BallCam) ? 1 : 0;
	c.arrowEligible = (c.cameraMode == 0) && !IsSpectateFreeView();
	// HUD へ渡す値(HudSnapshot)をそのまま読み返す(RPC・テストが、HUD が実際に受け取る値を確かめられるように)。
	const HudSnapshot hud = MakeHudSnapshot();
	c.state = hud.spectateCamState;
	c.followTeam = hud.spectateFollowTeam;
	c.followNumber = hud.spectateFollowNumber;
	c.followSlot = (hud.spectateFollowNumber > 0) ? hud.spectateFollowNumber - 1 : -1;
	c.serial = hud.spectateTargetSerial;
	c.boostAmount = hud.boostAmount;
	c.boostCapacity = hud.boostCapacity;
	c.boostVisible = hud.boostVisible;
	c.listenerOverrideCarPos = SpectateListensAtCamera() ? m_camera.GetPosition()
		: ((m_specShownSlot >= 0) ? CarAt(m_specShownSlot).GetPosition() : GetCameraFocusCar().GetPosition());
	c.localSlot = GameEvents::LocalSlot();
	c.poseOverride = m_camera.PoseOverrideActive();
	c.cutCount = m_camera.CutCount();
	c.modeBlend = m_camera.GetModeBlendT();
	c.cameraPos = m_camera.GetPosition();
	c.cameraLook = m_camera.GetLookat();
	c.cameraFov = m_camera.GetFov();
	c.ballPos = m_ball.GetPosition();
	if (!m_titleBackdrop) {
		const DirectorCamera& d = m_specDirector;
		c.dirPhase = DirectorCamera::PhaseName(d.GetPhase());
		c.dirFollow = d.FollowSlot();
		c.dirShotCar = d.ShotCar();
		c.dirShots = d.Shots();
		c.dirOverviews = d.Overviews();
		c.dirSwitches = d.Switches();
		c.dirHold = d.HoldTime();
		c.dirOverviewTime = d.OverviewTime();
		c.dirReason = d.LastReason();
		c.dirBest = d.BestSlot();
		c.dirClock = d.Clock();
		c.dirSeed = m_specDirectorSeed;
		const AutoCamera& a = m_specAuto;
		c.acPhase = AutoCamera::PhaseName(a.GetPhase());
		c.acStation = a.Station();
		c.acStationPos = a.CurrentEval().position;
		c.acRail = a.RailOffset(a.Station());
		c.acHold = a.HoldTime();
		c.acOccluded = a.OccludedTime();
		c.acDistance = a.CurrentEval().distance;
		c.acLookDown = a.CurrentEval().lookDown;
		c.acInRange = a.CurrentEval().inRange;
		c.acVisible = a.CurrentEval().visible;
		c.acFov = a.Fov();
		c.acLook = a.LookAt();
		c.acCuts = a.Cuts();
		c.acStationCuts = a.StationCuts();
		c.acGoalShots = a.GoalShots();
		c.acGoalSlot = a.GoalSlot();
		c.acShown = m_specAutoOut.shownSlot;
		c.acEvaluations = a.Evaluations();
		c.acReason = a.LastReason();
		c.acPoseActive = m_specAutoOut.poseActive;
		c.acOutPos = m_specAutoOut.position;
		c.acOutLook = m_specAutoOut.lookAt;
		c.acOutFov = m_specAutoOut.fovHorizontal;
	}
	return c;
}

std::string ArenaScene::DescribeSimState() const
{
	auto hx = [](float v) {
		uint32_t u = 0;
		std::memcpy(&u, &v, sizeof(u));
		char t[12];
		std::snprintf(t, sizeof(t), "%08x", u);
		return std::string(t);
	};
	auto v3 = [&](const Vector3& v) { return hx(v.x) + "/" + hx(v.y) + "/" + hx(v.z); };
	auto q4 = [&](const Quaternion& q) { return hx(q.x) + "/" + hx(q.y) + "/" + hx(q.z) + "/" + hx(q.w); };
	std::string out = "cars=" + std::to_string(m_carCount)
		+ " kickoff=" + (m_kickoffActive ? "1" : "0")
		+ " celebration=" + (m_goalCelebrationActive ? "1" : "0")
		+ " kickoff_timer=" + hx(m_kickoffTimer)
		+ " celebration_timer=" + hx(m_goalCelebrationTimer);
	for (int s = 0; s < m_carCount; ++s) {
		const Car& c = CarAt(s);
		const CarInput& in = m_slotInput[s];
		const int bits = (in.powerslide ? 1 : 0) | (in.jump ? 2 : 0) | (in.airRoll ? 4 : 0)
			| (in.directionalAirRollLeft ? 8 : 0) | (in.directionalAirRollRight ? 16 : 0) | (in.boost ? 32 : 0);
		out += " c" + std::to_string(s) + "=in:" + hx(in.throttle) + "/" + hx(in.steering) + "/" + hx(in.aerialPitch) + "/" + std::to_string(bits)
			+ ",p:" + v3(c.GetPosition()) + ",q:" + q4(c.GetRotation()) + ",v:" + v3(c.GetVelocity()) + ",w:" + v3(c.GetAngularVelocity())
			+ ",b:" + hx(c.GetBoostAmount());
	}
	out += " ball=p:" + v3(m_ball.GetPosition()) + ",q:" + q4(m_ball.GetRotation()) + ",v:" + v3(m_ball.GetVelocity()) + ",w:" + v3(m_ball.GetAngularVelocity());
	return out;
}

ArenaMatchSnapshot ArenaScene::GetMatchSnapshot() const
{
	ArenaMatchSnapshot m;
	m.carCount = m_carCount;
	m.teamSize = m_teamSize;
	m.spectate = m_spectate;
	m.training = (m_mode != GameMode::VsBot);
	m.kickoffEffective = m_kickoffEffective;
	for (int s = 0; s < m_carCount; ++s) {
		const Car& car = CarAt(s);
		ArenaMatchCarSnapshot c;
		c.slot = s;
		c.team = m_slots[s].team;
		c.human = IsHumanSlot(s);
		c.position = car.GetPosition();
		c.yaw = car.GetYaw();
		c.forward = car.GetTrueForward();
		c.spot = m_slots[s].spot;
		c.input = m_slotInput[s];
		c.assistRan = m_slotAssistRan[s];
		c.aiDifficulty = m_ais[s].GetDifficultyIndex();
		c.aiReactionDelay = m_ais[s].GetReactionDelaySeconds();
		c.aiAimError = m_ais[s].GetAimErrorRadius();
		c.assistBucket = (s == 0 && !m_spectate) ? Assist::kSlotPlayer : (s == m_assistBotSlot ? Assist::kSlotBot : -1);
		c.recoveryCount = m_ais[s].GetRecoveryCount();
		c.recoveryPositions = m_ais[s].GetRecoveryPositions();
		m.cars.push_back(c);
	}
	return m;
}

ArenaStateSnapshot ArenaScene::GetStateSnapshot() const

{
	ArenaStateSnapshot snapshot{};
	snapshot.pauseOpen = m_pauseMenu.IsOpen();
	snapshot.pausePage = m_pauseMenu.PageId();
	snapshot.pauseCursor = m_pauseMenu.Cursor();
	snapshot.pauseDepth = m_pauseMenu.Depth();
	snapshot.pauseTab = m_pauseMenu.Tab();
	snapshot.pauseCell = m_pauseMenu.Cell();
	snapshot.pauseCapture = m_pauseMenu.Capturing() ? m_pauseMenu.CaptureCell() : -1;
	snapshot.pauseScroll = m_pauseMenu.Scroll();
	snapshot.pauseHoverTab = m_pauseMenu.HoverTab();
	snapshot.trainingResetCount = m_trainingResetCount;
	snapshot.camCfg[0] = m_camera.GetFov();
	snapshot.camCfg[1] = m_camera.GetDistance();
	snapshot.camCfg[2] = m_camera.GetHeight();
	snapshot.camCfg[3] = m_camera.GetPitchAngleDegrees();
	snapshot.camCfg[4] = m_camera.GetStiffness();
	snapshot.camCfg[5] = m_camera.GetSwivel();
	snapshot.pauseInputLatch = m_resumeInputLatch;
	snapshot.carPosition = m_car.GetPosition();
	snapshot.carVelocity = m_car.GetVelocity();
	snapshot.carYaw = m_car.GetYaw();
	snapshot.carDebugInfo = m_car.GetDebugInfo(m_lastCarInput);
	snapshot.carBoostUnlimited = m_car.IsUnlimitedBoost();

	snapshot.ballPosition = m_ball.GetPosition();
	snapshot.ballVelocity = m_ball.GetVelocity();
	snapshot.ballRotation = m_ball.GetRotation();
	snapshot.ballAngularVelocity = m_ball.GetAngularVelocity();
	snapshot.cameraPosition = m_camera.GetPosition();
	snapshot.cameraLookat = m_camera.GetLookat();
	snapshot.cameraUp = m_camera.GetUP();
	snapshot.cameraInsideSwing = m_camera.GetInsideSwing();
	snapshot.cameraBallHold = m_camera.ComputeBallHoldWeight(m_car.GetPosition(), m_ball.GetPosition());
	snapshot.carTouchingGoalPost = m_carTouchingGoalPost;
	snapshot.ballTouchingGoalPost = m_ballTouchingGoalPost;
	snapshot.carHitDebugInfo = m_ball.GetLastHitDebugInfo();

	snapshot.homeScore = MatchState::GetInstance().GetHomeScore();
	snapshot.awayScore = MatchState::GetInstance().GetAwayScore();
	snapshot.remainingSeconds = MatchState::GetInstance().GetRemainingSeconds();
	snapshot.kickoffActive = m_kickoffActive;
	snapshot.goalCelebrationActive = m_goalCelebrationActive;

	// GET_STATEの bot_* は、スロット1のボット(1v1のオレンジのボット。2v2以上では青の味方ボット)の値。全ての車はGET_MATCHで見る。
	snapshot.botEnabled = BotEnabled();
	if (BotEnabled()) {
		const Car& botCar = m_bots[0];
		snapshot.botCarPosition = botCar.GetPosition();
		snapshot.botBoostAmount = botCar.GetDebugInfo(CarInput{}).boostAmount;
		snapshot.botBoostUnlimited = botCar.IsUnlimitedBoost();
		const CarDebugInfo botInfo = botCar.GetDebugInfo(CarInput{});
		snapshot.botCarForwardSpeed = botInfo.forwardSpeedForSteering;
		snapshot.botSteerDirection = botInfo.steerDirectionUsed;
	}
	snapshot.carBoostThrust = m_car.IsBoosting();
	snapshot.carBoostHold = m_car.IsBoostHeldWithFuel();
	snapshot.carBoostButton = m_car.GetBoostButton();
	snapshot.carBoostingTime = m_car.GetBoostingTime();
	if (BotEnabled()) {
		snapshot.botBoostThrust = m_bots[0].IsBoosting();
		snapshot.botBoostButton = m_bots[0].GetBoostButton();
	}
	snapshot.carBoostForceFinite = m_car.IsForceFiniteBoost();
	snapshot.carBoostOverride = m_car.GetDebugUnlimitedOverride();
	const BoostEffect::Stats fxStats = BoostEffect::PeekStats();
	snapshot.fxReady = fxStats.ready;
	snapshot.fxParticles = fxStats.particles;
	snapshot.fxCpuMs = fxStats.cpuMs;
	snapshot.fxGpuMs = fxStats.gpuMs;
	snapshot.fxSsGate = fxStats.ssGate[0];
	snapshot.fxSsEnv = fxStats.ssEnv[0];
	snapshot.fxSsGate1 = fxStats.ssGate[1];
	snapshot.fxSsEnv1 = fxStats.ssEnv[1];
	// ボール方向の矢印(gameplay/BallArrow)。drawで更新された値(ヘッドレスは更新されず全て0)。
	{
		const BallArrow::State& as = BallArrow::Get().GetState();
		snapshot.arrowVisible = as.visible;
		snapshot.arrowPos = as.pos;
		snapshot.arrowDir = as.dir;
		snapshot.arrowCenter = as.center;
		snapshot.arrowLength = as.length;
		snapshot.arrowRootLocal = as.rootLocal;
		snapshot.arrowTipLocal = as.tipLocal;
		// 矢印の根元・先端が、床・壁・天井(アリーナのメッシュ)の向こう側へ出ていないか: 球の中心から各点へレイを飛ばし、
		// 途中で面に当たれば、その点が面を越えた量[m](0=越えていない)。
		if (as.visible && m_physicsWorld) {
			auto penetration = [&](const Vector3& p) {
				const Vector3 d = p - as.center;
				const float dist = d.Length();
				float hit = 0.0f;
				if (dist > 1e-4f && m_physicsWorld->Raycast(as.center, d / dist, dist, INVALID_RIGID_BODY, nullptr, &hit)) {
					return dist - hit;
				}
				return 0.0f;
			};
			snapshot.arrowRootPen = penetration(as.pos - as.dir * (as.length * 0.5f));
			snapshot.arrowTipPen = penetration(as.pos + as.dir * (as.length * 0.5f));
		}
	}
	return snapshot;
}

// NOTE(追加): ヘッドレスRPCの`RESET_MATCH`コマンド向け。
void ArenaScene::DebugResetMatch()
{
	MatchState::GetInstance().StartNewMatch();
	PublishFlowEvent(GameEvents::Type::MatchReset, -1, m_mode == GameMode::VsBot ? 1 : 0);
	StartKickoff();
}

// NOTE(追加): ヘッドレスRPCの`SET_TRANSFORM`コマンド向け。
void ArenaScene::DebugSetCarVelocity(const Vector3& linearVelocity, const Vector3& angularVelocity, int slot)
{
	if (slot < 0 || slot >= m_carCount) return;
	CarAt(slot).DebugSetVelocity(linearVelocity, angularVelocity);
}

void ArenaScene::DebugSetBallVelocity(const Vector3& linearVelocity)
{
	m_ball.DebugSetVelocity(linearVelocity);
}

void ArenaScene::DebugTeleport(bool isCar, const Vector3& position, float yawRadians, float pitchNoseUpRadians, float rollRadians, int slot)
{
	if (isCar) {
		if (slot < 0 || slot >= m_carCount) return;
		Car& target = CarAt(slot);
		target.ResetTo(position, yawRadians);
		if (pitchNoseUpRadians != 0.0f || rollRadians != 0.0f) {
			target.DebugSetAttitude(pitchNoseUpRadians, rollRadians);
		}
	} else {
		m_ball.ResetTo(position);
	}
}

//------------------------------------------------------------------------------
// 設定の保存・読み込み(仕組みは system/TuningStore.h 参照)
//   グループ: Camera / Car / Ball / Arena / Bot / Physics / Match / KeyBindings
//   保存先: settings/<グループ名>.ini(実行ファイルのあるフォルダ)
//------------------------------------------------------------------------------
void ArenaScene::DrawMatchTuningUI()
{
	MatchState& match = MatchState::GetInstance();
	Tune::SliderFloat("MatchDurationSeconds", &match.m_matchDurationSeconds, 10.0f, 600.0f);
}

std::function<void()> ArenaScene::MakeTuningUI(const char* group)
{
	if (std::strcmp(group, "Camera") == 0) return [this]() { m_camera.DrawTuningUI(); };
	if (std::strcmp(group, "Car") == 0)    return [this]() { m_car.DrawTuningUI(); };
	if (std::strcmp(group, "Ball") == 0)   return [this]() { m_ball.DrawTuningUI(); };
	if (std::strcmp(group, "Arena") == 0)  return [this]() { m_arena.DrawTuningUI(); };
	if (std::strcmp(group, "Backdrop") == 0) return [this]() { m_backdrop.DrawTuningUI(); };
	if (std::strcmp(group, "ArenaDeco") == 0) return []() { DrawArenaDecoTuningUI(); };
	if (std::strcmp(group, "Crowd") == 0) return []() { DrawCrowdTuningUI(); };
	if (std::strcmp(group, "Shadow") == 0) return []() { ShadowMap::DrawTuningUI(); };
	if (std::strcmp(group, "Bot") == 0)   return [this]() { m_ais[0].DrawTuningUI(); };
	if (std::strcmp(group, "Match") == 0)  return [this]() { DrawMatchTuningUI(); GoalBlast::DrawTuningUI(); GoalReplay::DrawTuningUI(); DrawBoostPadTuningUI(); AutoCamera::DrawTuningUI(); };
	if (std::strcmp(group, "Effect") == 0) return []() { DrawBoostEffectTuningUI(); BallArrow::Get().DrawTuningUI(); DrawImpactSparkTuningUI(); DrawJumpEffectTuningUI(); DrawSoftParticleTuningUI(); DrawGlowTuningUI(); DrawGoalExplosionTuningUI(); DrawSupersonicWindTuningUI(); };
	if (std::strcmp(group, "Hud") == 0)    return []() { HudSystem::Get().DrawTuningUI(); };
	if (std::strcmp(group, "Render") == 0) return []() { RenderSettings::DrawTuningUI(); };
	if (std::strcmp(group, "Sound") == 0)  return []() { SoundSettings::DrawTuningUI(); };
	if (std::strcmp(group, "Assist") == 0) return []() { AssistSystem::Get().DrawTuningUI(); };
	if (std::strcmp(group, "Physics") == 0) {
		return [this]() {
			// NullPhysicsWorldの場合は調整項目が無いので何もしない(デバッグパネルと同じ扱い)。
			if (auto* bulletWorld = dynamic_cast<BulletPhysicsWorld*>(m_physicsWorld.get())) {
				bulletWorld->DrawTuningUI();
			}
		};
	}
	return nullptr;
}

void ArenaScene::SaveSettingGroup(const char* group)
{
	if (std::strcmp(group, "KeyBindings") == 0) {
		SaveKeyBindings();
		return;
	}
	if (std::strcmp(group, "Windows") == 0) {	// チューニングウインドウの開閉状態(TuningWindows)
		TuningWindows::Save();
		return;
	}
	const std::function<void()> ui = MakeTuningUI(group);
	if (ui) {
		Tune::SaveGroup(group, ui);
	}
}

void ArenaScene::LoadSettingGroup(const char* group)
{
	if (std::strcmp(group, "KeyBindings") == 0) {
		LoadKeyBindings();
		return;
	}
	if (std::strcmp(group, "Windows") == 0) {
		TuningWindows::Load();
		return;
	}
	const std::function<void()> ui = MakeTuningUI(group);
	if (ui) {
		Tune::LoadGroup(group, ui);
	}
	if (std::strcmp(group, "Bot") == 0) {
		SyncBotTuning();
	}
}

void ArenaScene::DrawSettingsButtons(const char* group)
{
	ImGui::PushID(group);
	if (ImGui::Button("保存")) {
		SaveSettingGroup(group);
	}
	ImGui::SameLine();
	if (ImGui::Button("保存値を読み込む")) {
		LoadSettingGroup(group);
	}
	ImGui::SameLine();
	const std::string& status = Tune::StatusText(group);
	const char* text = !status.empty() ? status.c_str()
		: (Tune::HasSavedFile(group) ? "保存ファイルあり" : "未保存(初期値)");
	ImGui::TextDisabled("%s", text);
	ImGui::PopID();
}

void ArenaScene::SaveKeyBindings()
{
	int count = 0;
	if (InputBindingStore::Save(&count)) {
		Tune::SetStatusText("KeyBindings", "保存しました(" + std::to_string(count) + "項目)");
	}
}

bool ArenaScene::LoadKeyBindings()
{
	int applied = 0;
	if (!InputBindingStore::Load(&applied)) {
		Tune::SetStatusText("KeyBindings", "保存ファイルがありません");
		return false;
	}
	Tune::SetStatusText("KeyBindings", "読み込みました(" + std::to_string(applied) + "項目)");
	return true;
}