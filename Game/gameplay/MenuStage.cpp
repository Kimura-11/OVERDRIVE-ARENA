#include "MenuStage.h"
#include <chrono>
#include <cmath>
#include <cstdio>
#include <string>
#include "Arena.h"
#include "ArenaBackdrop.h"
#include "ArenaDeco.h"
#include "ArenaDecoParams.h"
#include "BoostPadView.h"
#include "Crowd.h"
#include "CrowdParams.h"
#include "BoostPads.h"
#include "../Application.h"
#include "../AppConfig.h"
#include "CarModel.h"
#include "CarType.h"
#include "../physics/NullPhysicsWorld.h"
#include "../system/TuningStore.h"
#include "../system/DebugUI.h"
#include "../system/Logger.h"
#include "../system/scenemanager.h"
#include "MatchState.h"
#include "GameMode.h"
#include "../effects/EffectArenaInfo.h"
#include "../system/ShadowMap.h"
#include "../system/renderer.h"
#include "BallModel.h"
#include "BallMarker.h"
#include "TitleBackdropMatch.h"
#include "StageDim.h"
#include "../system/Hud2D.h"
#include "../ui/UiTheme.h"
#include <algorithm>
#ifdef _DEBUG
#include "../system/imgui/imgui.h"
#endif

// このファイルの文字列(調整パネルのラベルなど)はASCIIだけで、Tune:: のラベルも持たないので、文字コードの個別設定は要らない。

namespace {
	using Clock = std::chrono::steady_clock;
	double MsSince(Clock::time_point t0)
	{
		return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
	}
	constexpr int kPlayerCarVariant = 1;		// 車体色(CarModel の色番号。Car.h: 0=黄 1=青 2=赤 3=灰 4=紫。プレイヤーの青は1)
}

MenuStage& MenuStage::Get()
{
	static MenuStage instance;
	return instance;
}

MenuStage::MenuStage()
{
	m_live[0] = MenuStageParams::kTitle;
	m_live[1] = MenuStageParams::kSelect;
	m_live[2] = MenuStageParams::kVsBotSetup;
	m_live[3] = MenuStageParams::kResult;
	m_live[4] = MenuStageParams::kGoalExplosion;
}

MenuStage::~MenuStage() = default;

MenuStage::Stats MenuStage::GetStats()
{
	Stats s = Get().m_stats;
	s.exists = (Get().m_arena != nullptr);
	return s;
}

bool MenuStage::EnsureCreated()
{
	if (m_arena) {
		return true;
	}
	const Clock::time_point t0 = Clock::now();
	m_world = std::make_unique<NullPhysicsWorld>();
	m_world->Init();
	m_arena = std::make_unique<Arena>();
	m_arena->Init(m_world.get());		// メッシュ生成・シェーダーのコンパイルはここ1回だけ
	m_backdrop = std::make_unique<ArenaBackdrop>();	// GPU資源は最初の Draw で作られる
	ReloadSettings();
	// 車のモデル(OBJ・テクスチャ・シェーダー)も、セレクトへ入った瞬間の引っかかりにならないよう、作成時(最初のタイトル)に読んでおく。
	// CarModel は試合の車と共有のシングルトンなので、2回目以降は何もしない。
	CarModel::Get().EnsureLoaded();
	m_stats.created++;
	m_stats.createMs = MsSince(t0);
	return true;
}

void MenuStage::ReloadSettings()
{
	// 試合(ArenaScene::init)と同じ読み方: DrawTuningUI を Apply モードで走らせる。値が変わった項目があれば Arena は Regenerate する
	// (Null の物理世界に静的メッシュを作るだけ)。変わらなければ何もしない。ファイルが無ければ何もしない。
	if (m_arena) {
		Arena* arena = m_arena.get();
		Tune::LoadGroup("Arena", [arena]() { arena->DrawTuningUI(); });
	}
	if (m_backdrop) {
		ArenaBackdrop* backdrop = m_backdrop.get();
		Tune::LoadGroup("Backdrop", [backdrop]() { backdrop->DrawTuningUI(); });
	}
	// 壁・天井の装飾(試合と同じ settings/ArenaDeco.ini。値は静的な ArenaDecoParams で、試合と共有)。
	Tune::LoadGroup("ArenaDeco", []() { DrawArenaDecoTuningUI(); });
	// Boost pads: only the BoostPads tree of settings/Match.ini (PadsEnabled etc.), shared with the match.
	Tune::LoadGroup("Match", []() { DrawBoostPadTuningUI(); });
	// 客席の観客(試合と同じ settings/Crowd.ini。値は静的な CrowdParams で、試合と共有)。
	Tune::LoadGroup("Crowd", []() { DrawCrowdTuningUI(); });
	m_settingsStale = false;
	m_stats.settingsReloads++;
}

Vector3 MenuStage::CameraPosition() const
{
	if (m_lastCamValid) {
		return m_lastCamPos;	// 直近の Draw で実際に使った位置(タイトルの起動演出のカメラも含む)
	}
	const MenuStageParams::Preset p = (m_lastScreen == Screen::Select) ? SelectFramed() : m_live[static_cast<int>(m_lastScreen)];
	return Vector3(p.camPos[0], p.camPos[1], p.camPos[2]);
}

void MenuStage::SetTitleIntro(const void* owner, const TitleIntroOverlay& overlay)
{
	m_introOwner = owner;
	m_intro = overlay;
}

void MenuStage::ClearTitleIntro()
{
	m_introOwner = nullptr;
	m_intro = TitleIntroOverlay{};
}

void MenuStage::ResetLivePreset(Screen s)
{
	const MenuStageParams::Preset* d[kScreenCount] = { &MenuStageParams::kTitle, &MenuStageParams::kSelect, &MenuStageParams::kVsBotSetup, &MenuStageParams::kResult, &MenuStageParams::kGoalExplosion };
	m_live[static_cast<int>(s)] = *d[static_cast<int>(s)];
}

void MenuStage::SetTitleLastFrame(const Vector3& position, const Vector3& lookAt, float fovHorizontal, float brightness)
{
	m_lastCamPos = position;
	m_lastCamLook = lookAt;
	m_lastCamFov = fovHorizontal;
	m_lastCamValid = true;
	m_lastBrightness = brightness;
}

bool MenuStage::BeginTitleToSelect()
{
	MenuFlow::Params& fp = MenuFlow::Get();
	if (!fp.enabled) {
		return false;	// オフ=今までのカット
	}
	// 始まりの絵=直前の Draw(タイトルの最後の絵)。まだ描いていなければプリセットのタイトル。
	if (m_lastCamValid) {
		m_flowStart.pos = m_lastCamPos;
		m_flowStart.look = m_lastCamLook;
		m_flowStart.fov = m_lastCamFov;
	} else {
		const MenuStageParams::Preset& t = m_live[static_cast<int>(Screen::Title)];
		m_flowStart.pos = Vector3(t.camPos[0], t.camPos[1], t.camPos[2]);
		m_flowStart.look = Vector3(t.camLookAt[0], t.camLookAt[1], t.camLookAt[2]);
		m_flowStart.fov = t.fovHorizontal;
	}
	m_flowStart.brightness = m_lastBrightness;
	m_flowActive = true;
	m_flowOwner = nullptr;
	m_flowTime = 0.0;
	m_flowLast = MenuFlow::Pose{};
	m_flowLast.phase = MenuFlow::Phase::UiFirst;
	m_flowLast.uiAlpha = MenuFlow::UiAlpha(fp, 0.0);
	m_flowLast.remaining = MenuFlow::TotalSeconds(fp);
	m_flowLast.brightness = m_flowStart.brightness;
	m_flowReturn = false;
	m_flowStarts++;
	return true;
}

bool MenuStage::BeginReturnToSelect()
{
	const MenuFlow::ReturnParams& rp = MenuFlow::GetReturn();
	if (GetAppConfig().headless || !rp.enabled) {
		return false;	// ヘッドレスは背景を描かない。オフ=今までのカット
	}
	// タイトル → セレクトの途中(UI が先に出る間)から戻ることは無いが、渡されたタイトルの背景が残っていれば、ここで片付ける。
	if (m_flowActive && !m_flowReturn) {
		m_flowCancelled++;
		ReleaseHandedOverBackdrop("flow_cancelled");
	} else if (m_flowActive) {
		m_retCancelled++;
	}
	m_flowActive = true;
	m_flowReturn = true;
	m_flowOwner = nullptr;
	m_flowTime = 0.0;
	m_flowLast = MenuFlow::Pose{};
	m_flowLast.phase = MenuFlow::Phase::Glide;
	m_flowLast.glideU = 0.0f;
	m_flowLast.remaining = MenuFlow::ReturnTotalSeconds(rp);
	m_retStarts++;
	return true;
}

void MenuStage::AdvanceFlow(float dt)
{
	if (m_flowActive && m_flowOwner) {	// 最初のセレクトの描画が t=0(描く前に進めない)
		m_flowTime += std::clamp(dt, 0.0f, 0.1f);
	}
}

float MenuStage::FlowUiAlpha() const
{
	return (m_flowActive && !m_flowReturn) ? MenuFlow::UiAlpha(MenuFlow::Get(), m_flowTime) : 1.0f;	// 戻るときの寄りは UI を薄くしない(段階1)
}

MenuStage::FlowStats MenuStage::GetFlowStats() const
{
	FlowStats s;
	s.active = m_flowActive;
	s.phase = m_flowActive ? static_cast<int>(m_flowLast.phase) : 0;
	s.time = m_flowTime;
	const double total = m_flowReturn ? MenuFlow::ReturnTotalSeconds(MenuFlow::GetReturn()) : MenuFlow::TotalSeconds(MenuFlow::Get());
	s.remaining = m_flowActive ? std::max(0.0, total - m_flowTime) : 0.0;
	s.kind = (m_flowActive && m_flowReturn) ? 1 : 0;
	s.retStarts = m_retStarts;
	s.retFinished = m_retFinished;
	s.retCancelled = m_retCancelled;
	s.uiAlpha = FlowUiAlpha();
	s.glideU = m_flowActive ? m_flowLast.glideU : 1.0f;
	s.brightness = m_flowActive ? m_flowLast.brightness : 1.0f;
	s.starts = m_flowStarts;
	s.finished = m_flowFinished;
	s.cancelled = m_flowCancelled;
	s.frozenDraws = m_flowFrozenDraws;
	s.bgReleaseFrameMs = m_bgReleaseFrameMs;
	s.bgReleaseMs = m_bgReleaseMs;
	s.flowMaxFrameMs = m_flowMaxFrameMs;
	s.bgReleases = m_bgReleases;
	return s;
}

bool MenuStage::BeginScreenFade(Screen screen)
{
	if (GetAppConfig().headless || !MenuFlow::GetFade().enabled) {
		return false;	// ヘッドレスは背景を描かない。オフ=今までの絵
	}
	if (m_fadeActive) {
		m_fadeCancelled++;	// 前のフェードの途中で次の画面へ進んだ
	}
	m_fadeActive = true;
	m_fadeScreen = screen;
	m_fadeOwner = nullptr;
	m_fadeTime = 0.0;
	m_fadeStarts++;
	return true;
}

void MenuStage::AdvanceScreenFade(float dt)
{
	if (m_fadeActive && m_fadeOwner) {	// 最初の描画が t=0(描く前に進めない)
		m_fadeTime += std::clamp(dt, 0.0f, 0.1f);
	}
}

bool MenuStage::FadeLive(Screen screen) const
{
	return m_fadeActive && m_fadeOwner && screen == m_fadeScreen
		&& static_cast<const void*>(SceneManager::GetCurrentScene()) == m_fadeOwner;
}

float MenuStage::ScreenFadeUiAlpha(Screen screen) const
{
	return FadeLive(screen) ? MenuFlow::FadeAt(MenuFlow::GetFade(), m_fadeTime).uiAlpha : 1.0f;
}

void MenuStage::DrawScreenFadeBackdrop(Screen screen) const
{
	if (!FadeLive(screen)) {
		return;
	}
	const float a = MenuFlow::FadeAt(MenuFlow::GetFade(), m_fadeTime).backdropAlpha;
	if (a > 0.0f) {
		Hud2D::FillScreen(Hud2D::FromRgb(Ui::Theme::kScreenFadeBackdrop, a));
	}
}

const char* MenuStage::ScreenName(Screen screen)
{
	switch (screen) {
	case Screen::VsBotSetup: return "VS BOT";
	case Screen::GoalExplosion: return "GOAL EXPLOSION";
	case Screen::Result: return "RESULTS";
	default: return nullptr;
	}
}

void MenuStage::DrawScreenName(Screen screen) const
{
	const MenuFlow::FadeParams& fp = MenuFlow::GetFade();
	const char* name = ScreenName(screen);
	if (!fp.enabled || !fp.nameEnabled || !name) {
		return;
	}
	// 大きさは NameSize。幅の上限(kScreenNameMaxWidth)を超えるときは縮めて収める。上部に右寄せ。
	float size = std::max(1.0f, fp.nameSize);
	const float w = Hud2D::MeasureString(name, size).x;
	if (w > Ui::Theme::kScreenNameMaxWidth) {
		size *= Ui::Theme::kScreenNameMaxWidth / w;
	}
	Hud2D::TextStyle st;
	const float alpha = (m_nameTestAlpha >= 0.0f) ? m_nameTestAlpha : fp.nameAlpha;
	const Color c = m_nameColorTest ? Color(m_nameTestR, m_nameTestG, m_nameTestB, 1.0f) : Hud2D::White();
	st.topColor = c;
	st.bottomColor = c;
	st.alpha = std::clamp(alpha, 0.0f, 1.0f);
	Hud2D::DrawString(name, Vector2(Ui::Theme::kScreenNameRight, Ui::Theme::kScreenNameTop), size, st, Hud2D::HAlign::Right, 0.0f);
	const float dw = Hud2D::MeasureString(name, size).x;
	m_nameDraws++;
	m_nameSize = size;
	m_nameX0 = Ui::Theme::kScreenNameRight - dw;
	m_nameX1 = Ui::Theme::kScreenNameRight;
	m_nameY0 = Ui::Theme::kScreenNameTop;
	m_nameY1 = Ui::Theme::kScreenNameTop + size;
}

void MenuStage::DrawScreenHud(Screen screen, const std::function<void()>& drawUi, float extraUiAlpha, const std::function<void()>& beforeUi) const
{
	DrawScreenFadeBackdrop(screen);
	if (beforeUi) {
		beforeUi();
	}
	const float a = std::clamp(extraUiAlpha * ScreenFadeUiAlpha(screen), 0.0f, 1.0f);
	if (a < 1.0f) {
		Hud2D::BeginAlphaScope();
	}
	DrawScreenName(screen);	// UI の一番下
	if (drawUi) {
		drawUi();
	}
	if (a < 1.0f) {
		Hud2D::EndAlphaScope(a);
	}
}
MenuStage::FadeStats MenuStage::GetFadeStats() const
{
	FadeStats s;
	const bool live = m_fadeActive && m_fadeOwner && static_cast<const void*>(SceneManager::GetCurrentScene()) == m_fadeOwner;
	s.active = live;
	s.screen = m_fadeActive ? static_cast<int>(m_fadeScreen) : -1;
	s.time = m_fadeTime;
	if (live) {
		const MenuFlow::FadeState fs = MenuFlow::FadeAt(MenuFlow::GetFade(), m_fadeTime);
		s.uiAlpha = fs.uiAlpha;
		s.backdropAlpha = fs.backdropAlpha;
	}
	s.starts = m_fadeStarts;
	s.finished = m_fadeFinished;
	s.cancelled = m_fadeCancelled;
	s.nameDraws = m_nameDraws;
	s.nameSize = m_nameSize;
	s.nameX0 = m_nameX0; s.nameY0 = m_nameY0; s.nameX1 = m_nameX1; s.nameY1 = m_nameY1;
	return s;
}

void MenuStage::SetNameTestOverride(bool colorOn, float r, float g, float b, float alpha)
{
	m_nameColorTest = colorOn;
	m_nameTestR = r; m_nameTestG = g; m_nameTestB = b;
	m_nameTestAlpha = alpha;
}
void MenuStage::ResetSelectOrbit()
{
	m_orbit = MenuFlow::OrbitState{};
	m_orbitOwner = nullptr;
	m_orbitResets++;
}

void MenuStage::UpdateSelectOrbit(const MenuFlow::OrbitInput& in, float dt)
{
	const void* cur = static_cast<const void*>(SceneManager::GetCurrentScene());
	if (m_orbitOwner != cur) {
		ResetSelectOrbit();	// ほかのシーンになっていた(セレクトを出て戻った・GOTO_SCENE で入り直した): 忘れる
		m_orbitOwner = cur;
	}
	MenuFlow::OrbitStep(MenuFlow::GetOrbit(), m_orbit, in, dt, MenuFlow::OrbitBasePitchDeg(SelectFramed()));
	m_orbitLastBlocked = in.blocked;
	m_orbitUpdates++;
}

bool MenuStage::OrbitLive() const
{
	return m_orbitOwner && static_cast<const void*>(SceneManager::GetCurrentScene()) == m_orbitOwner;
}

MenuStage::OrbitStats MenuStage::GetOrbitStats() const
{
	OrbitStats s;
	const float base = MenuFlow::OrbitBasePitchDeg(SelectFramed());
	s.live = OrbitLive();
	s.identity = !s.live || MenuFlow::OrbitIsIdentity(m_orbit, base);
	s.yawDeg = m_orbit.yawDeg;
	s.pitchDeg = m_orbit.pitchSet ? m_orbit.pitchDeg : base;
	s.basePitchDeg = base;
	s.idle = m_orbit.idle;
	s.stickNeedsRelease = m_orbit.stickNeedsRelease;
	s.autoRotating = m_orbit.autoRotating;
	s.lastBlocked = m_orbitLastBlocked;
	s.updates = m_orbitUpdates;
	s.resets = m_orbitResets;
	s.orbitDraws = m_orbitDraws;
	return s;
}
void MenuStage::PublishEffectArenaInfo() const
{
	if (!m_arena) {
		return;
	}
	// ArenaScene::draw と同じ式(試合の爆発と同じ寸法で、ゴール枠の発光・床の層が置かれる)。
	const Arena& a = *m_arena;
	EffectArenaInfo info;
	info.goalHalfWidth = a.GoalHalfWidth;
	info.goalHeight = a.GetEffectiveGoalHeight();
	info.goalDepth = a.GoalDepth;
	info.goalLineZ = Arena::FieldDepth * 0.5f;
	info.fieldHalfWidth = Arena::FieldWidth * 0.5f;
	info.ceilingY = Arena::FieldHeight;
	info.goalCornerRadius = std::clamp(a.GoalTunnelRadius, 0.0f, std::min(a.GoalHalfWidth * 0.95f, info.goalHeight * 0.5f));
	info.goalPostTubeRadius = a.GoalPostTubeRadius;
	info.goalPostForwardOffset = a.GoalPostForwardOffset;
	EffectArenaInfo::Set(info);
}

void MenuStage::ReleaseHandedOverBackdrop(const char* reason)
{
	if (TitleBackdropMatch::ReleaseHandedOver(reason)) {
		m_bgReleasePending = true;
		m_bgReleases++;
		m_bgReleaseMs = TitleBackdropMatch::Get().LastReleaseMs();
	}
}

void MenuStage::Release()
{
	ShadowMap::Get().Release();	// 影のシャドウマップ(試合と共有。何度呼んでも安全)。メニューの背景を作っていなくても、終了時に Renderer より先に解放する
	if (!m_arena && !m_backdrop && !m_world) {
		return;
	}
	ArenaDeco::Get().Release();	// 壁・天井の装飾の GPU 資源(試合と共有。何度呼んでも安全)
	BoostPadView::Get().Release();	// boost pad meshes (shared with the match; safe to call twice)
	Crowd::Get().Release();		// 客席の観客の GPU 資源(試合と共有。何度呼んでも安全)
	BallMarker::Get().Release();	// ボールの床の目印(タイトルの起動演出のボール。試合と共有。何度呼んでも安全)
	if (m_arena) {
		m_arena->Dispose();
	}
	m_backdrop.reset();
	m_arena.reset();
	if (m_world) {
		m_world->Dispose();
		m_world.reset();
	}
	m_stats.released++;
	LOG_INFO("MenuStage", "released the menu background resources (release #%d)", m_stats.released);	// 実際に解放したときだけ(2回目以降の呼び出しは上で戻る)
}

void MenuStage::Draw(Screen screen)
{
	const Clock::time_point t0 = Clock::now();
	// タイトルの背景を片付けたフレームの長さ(前の Draw の始まりから、この Draw の始まりまで)と、切り替わりの間の Draw の間隔の最大(段階③の計測。RPC GET_MENU_STAGE)。
	if (m_prevDrawValid) {
		const double interval = std::chrono::duration<double, std::milli>(t0 - m_prevDrawStart).count();
		if (m_bgReleasePending) {
			m_bgReleaseFrameMs = interval;
			m_bgReleasePending = false;
		}
		if (m_prevDrawInFlow) {
			m_flowMaxFrameMs = std::max(m_flowMaxFrameMs, interval);
		}
	}
	m_prevDrawStart = t0;
	m_prevDrawValid = true;
	m_prevDrawInFlow = m_flowActive;
	// タイトルの背景のボット戦(2026-12-13): 持ち主のタイトルが今のシーンでなくなっていたら片付ける(LeaveTitle を通らずに出た経路の安全網。
	// 例: Debug の調整パネルからリザルトを開いたとき)。持っていなければ何もしない。
	TitleBackdropMatch::ReleaseIfOwnerNotCurrent();
	const bool wasCreated = (m_arena != nullptr);
	EnsureCreated();
	if (m_settingsStale && wasCreated) {
		ReloadSettings();
	}

	const bool switched = (m_stats.draws == 0) || (screen != m_lastScreen);
	if (screen != Screen::Select && m_orbitOwner) {
		ResetSelectOrbit();	// セレクト以外の画面を描いた(セレクトを出た): 回した角度を忘れる(段階3=D)
	}
	m_lastScreen = screen;

	// (2026-12-16) Select uses the preset pulled back by SelectFraming/DistanceScale (1.0 = the preset itself). The title -> Select cut and the F glide's start
	// are still computed from today's preset (m_live); only where they end is the framed preset.
	const MenuStageParams::Preset p = (screen == Screen::Select) ? SelectFramed() : m_live[static_cast<int>(screen)];

	// タイトルの起動演出の上書き(段階③)。渡したシーンが今のシーンでなくなったら(タイトルを出たフレーム)消す。
	if (m_introOwner && static_cast<const void*>(SceneManager::GetCurrentScene()) != m_introOwner) {
		ClearTitleIntro();
	}
	const bool intro = (m_introOwner != nullptr) && (screen == Screen::Title);

	// タイトル → セレクトの切り替わり(段階⑤)。セレクト以外の画面を描いたら、または結びついたシーンが今のシーンでなくなったら、そこで終える
	// (決定して次の画面へ進んだ・ロード画面へ入った。次の画面は今までどおりの絵)。最初にセレクトを描いたシーンに結びつける。
	bool flow = false;
	if (m_flowActive) {
		const void* cur = static_cast<const void*>(SceneManager::GetCurrentScene());
		if (screen != Screen::Select || (m_flowOwner && cur != m_flowOwner)) {
			m_flowActive = false;
			m_flowOwner = nullptr;
			if (m_flowReturn) {
				m_retCancelled++;	// 戻るときの寄りの途中で決定して次の画面へ進んだ(タイトルの背景は関係しない)
			} else {
				m_flowCancelled++;
				ReleaseHandedOverBackdrop("flow_cancelled");	// 寄りの途中で決定して次の画面へ進んだ: その切り替わりで片付ける
			}
		} else {
			if (!m_flowOwner) {
				m_flowOwner = cur;
			}
			m_flowLast = m_flowReturn ? MenuFlow::ComputeReturn(MenuFlow::GetReturn(), m_flowTime, m_live[static_cast<int>(Screen::Select)], p)
				: MenuFlow::Compute(MenuFlow::Get(), m_flowTime, m_flowStart, m_live[static_cast<int>(Screen::Select)], p);
			if (m_flowLast.phase == MenuFlow::Phase::None && m_flowReturn) {
				m_flowActive = false;	// 戻るときの寄りが終わった(このフレームからプリセットそのまま)
				m_flowOwner = nullptr;
				m_retFinished++;
			} else if (m_flowLast.phase == MenuFlow::Phase::None) {
				m_flowActive = false;	// 動きが終わった(このフレームからプリセットそのまま=今の静止したセレクトの絵)
				m_flowOwner = nullptr;
				m_flowFinished++;
				ReleaseHandedOverBackdrop("flow_finished");	// 寄りが終わった最初のフレーム(絵が止まっているので、片付けの重さが動きに出ない)
			} else {
				flow = true;
			}
		}
	}

	// 画面に入るときのフェード(段階2=E)。フェードする画面以外を描いたら、または結びついたシーンが今のシーンでなくなったら終える(途中で次の画面へ進んだ)。
	// 最初にその画面を描いたシーンに結びつける(そこが t=0)。両方のフェードが終わったら終える。描く絵(3D)はここでは変えない(暗い紺は HUD で重ねる)。
	if (m_fadeActive) {
		const void* cur = static_cast<const void*>(SceneManager::GetCurrentScene());
		if (screen != m_fadeScreen || (m_fadeOwner && cur != m_fadeOwner)) {
			m_fadeActive = false;
			m_fadeOwner = nullptr;
			m_fadeCancelled++;
		} else {
			if (!m_fadeOwner) {
				m_fadeOwner = cur;
			}
			if (MenuFlow::FadeAt(MenuFlow::GetFade(), m_fadeTime).done) {
				m_fadeActive = false;
				m_fadeOwner = nullptr;
				m_fadeFinished++;
			}
		}
	}
	float bright = 1.0f;
	if (intro) {
		bright = std::clamp(m_intro.brightness, 0.0f, 1.0f);
	} else if (flow) {
		bright = std::clamp(m_flowLast.brightness, 0.0f, 1.0f);
	}
	const bool dim = bright < 0.9999f;
	const bool showBall = intro && m_intro.showBall;
	m_lastBrightness = dim ? bright : 1.0f;

	Vector3 camPos(p.camPos[0], p.camPos[1], p.camPos[2]);
	Vector3 camLook(p.camLookAt[0], p.camLookAt[1], p.camLookAt[2]);
	float camFov = p.fovHorizontal;
	Vector3 camUp(0.0f, 1.0f, 0.0f);	// world up except while the Select orbit is turned (MenuFlow::OrbitPose)
	if (intro && m_intro.cameraOverride) {
		camPos = m_intro.camPos;
		camLook = m_intro.camLookAt;
		camFov = m_intro.fovHorizontal;
	} else if (flow) {
		camPos = m_flowLast.pos;
		camLook = m_flowLast.look;
		camFov = m_flowLast.fov;
	} else if (screen == Screen::Select && OrbitLive()) {
		// セレクトでカメラを車の周りに回した(段階3=D)。回していなければプリセットそのまま(今までの絵)。
		const float base = MenuFlow::OrbitBasePitchDeg(p);
		if (!MenuFlow::OrbitIsIdentity(m_orbit, base)) {
			MenuFlow::OrbitPose(p, m_orbit.yawDeg, m_orbit.pitchSet ? m_orbit.pitchDeg : base, camPos, camLook, camUp);
			m_orbitDraws++;
		}
	}
	m_camera.SetPosition(camPos);
	m_camera.SetLookat(camLook);
	m_camera.SetFov(camFov);
	m_camera.SetUP(camUp);
	m_lastCamPos = camPos;
	m_lastCamLook = camLook;
	m_lastCamUp = camUp;
	m_lastCamFov = camFov;
	m_lastCamValid = true;

	// タイトルの背景のボット戦(段階③): セレクトへの切り替わりの UI が先に出る間は、背景の試合を止めた絵(更新しない・時間0)で描く。
	// 低いカメラへのカットの瞬間から、このメニューの背景の絵になる(入れ替わりはカットに隠れる)。
	if (flow && m_flowLast.phase == MenuFlow::Phase::UiFirst && TitleBackdropMatch::Get().WantsFrozenDraw()) {
		TitleBackdropMatch::Get().DrawFrozen(bright);
		m_flowFrozenDraws++;
		const double fms = MsSince(t0);
		m_stats.draws++;
		m_stats.screen = static_cast<int>(screen);
		m_stats.lastDrawMs = fms;
		if (switched) {
			m_stats.screenSwitches++;
			m_stats.lastSwitchDrawMs = fms;
		}
		return;
	}

	// 落ち影(system/ShadowMap。試合と共有の1つの実体)。影がオンのときだけ、太陽から見た深度を描く(影を落とすのはセレクトの画面の車だけ)。
	// 光源の行列を b1/b2 に入れたまま戻るので、この直後の m_camera.Draw() でカメラの行列に戻る。影がオフなら何もしない。
	{
		const ShadowMap::ArenaBox shadowBox = ShadowMap::BoxFromArena(Arena::FieldWidth, Arena::FieldDepth, Arena::FieldHeight, m_arena->GoalDepth);
		ShadowMap::Get().RenderPass(shadowBox, [&]() {
			if (p.showCar && CarModel::Get().EnsureLoaded()) {
				const Quaternion rot = Quaternion::CreateFromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), p.carYaw);
				const Matrix4x4 base = Matrix4x4::CreateFromQuaternion(rot)
					* Matrix4x4::CreateTranslation(Vector3(p.carPos[0], p.carPos[1], p.carPos[2]));
				CarModel::Get().DrawDepth(base, CarTypes::Current(), p.carSteer, 0.0f);
			}
			if (showBall && BallModel::Get().EnsureLoaded()) {
				BallModel::Get().DrawDepth(m_intro.ballRadius, m_intro.ballPos, m_intro.ballRot);
			}
		});
	}

	// 暗いアリーナ(段階③): 試合と共有の照明の値を、この Draw の間だけ倍率を掛けた値にする(下の「元へ戻す」で戻す)。
	// 2026-12-14: 処理を部品(gameplay/StageDim)へ取り出した(タイトルの背景の試合にも外から掛けるため。中身・順番は同じ)。
	StageDim stageDim;
	if (dim) {
		stageDim.Apply(bright, *m_arena, *m_backdrop);
	}

	m_camera.Draw();

	// 描く順は試合(ArenaScene::draw)と同じ: 床 → ポスト → 車 → 背景(空・スタジアム) → ガラス。
	m_arena->Draw();
	m_arena->DrawGoalPosts();
	BoostPadView::Get().Draw(nullptr);	// boost pads, all active (shared with the match)

	if (p.showCar && CarModel::Get().EnsureLoaded()) {
		const Quaternion rot = Quaternion::CreateFromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), p.carYaw);
		const Matrix4x4 base = Matrix4x4::CreateFromQuaternion(rot)
			* Matrix4x4::CreateTranslation(Vector3(p.carPos[0], p.carPos[1], p.carPos[2]));
		CarModel::Get().Draw(base, CarTypes::Current(), kPlayerCarVariant, p.carSteer, 0.0f);
	}

	// タイトルの起動演出のボール(段階③。試合と同じ順番: 車の後・梁と背景の前。床の目印→ボール)。
	if (showBall) {
		if (BallMarkerParams::Get().style == 1) {
			BallMarker::SetCameraPosition(camPos);
			BallMarker::Get().Draw(m_intro.ballPos, m_intro.ballRadius, 0.0f);
		}
		if (BallModel::Get().EnsureLoaded()) {
			const float t = std::clamp(m_intro.ballTint, 0.0f, 1.0f);
			BallModel::Get().Draw(m_intro.ballRadius, m_intro.ballPos, m_intro.ballRot, Color(t, t, t, 1.0f), 0.0f);
		}
	}

	ArenaDeco::Get().DrawOpaque(*m_arena);	// 天井の梁(試合と同じ順番: ボールの位置=車の後・背景の前)
	m_backdrop->Draw(m_arena->GoalDepth);
	// 客席の観客(試合と共有の1つの実体)。メニューでは出来事を読まず、時計だけを進めて平常の動きで描く。
	{
		static Clock::time_point s_lastCrowdTick;
		static bool s_crowdTickValid = false;
		const Clock::time_point now = Clock::now();
		const float crowdDt = s_crowdTickValid ? static_cast<float>(std::chrono::duration<double>(now - s_lastCrowdTick).count()) : 0.0f;
		s_lastCrowdTick = now;
		s_crowdTickValid = true;
		Crowd::Get().AdvanceClock(crowdDt);
		Crowd::Get().Draw(*m_backdrop, m_arena->GoalDepth, camPos,
			static_cast<float>(Application::GetHeight()), true);
	}
	m_arena->DrawTransparent();
	ArenaDeco::Get().DrawLights(*m_arena, m_camera.GetViewMatrix(), m_camera.GetProjMatrix(), static_cast<float>(Application::GetHeight()));	// 縁の線・光(ガラスの直後)
	ShadowMap::Get().EndFrame();	// 次の描画は、影のパスが済むまで床は影を受けない

	// 暗いアリーナの値を元へ戻す(試合と共有の値なので、必ず戻す)。
	stageDim.Restore();

	const double ms = MsSince(t0);
	m_stats.draws++;
	m_stats.screen = static_cast<int>(screen);
	m_stats.lastDrawMs = ms;
	if (switched) {
		m_stats.screenSwitches++;
		m_stats.lastSwitchDrawMs = ms;
	}
	if (wasCreated && ms > m_stats.maxDrawMs) {
		m_stats.maxDrawMs = ms;
	}
}

#ifdef _DEBUG
void MenuStage::RegisterDebugPanel()
{
	DebugUI::RedistDebugFunction([]() { MenuStage::Get().DrawDebugPanel(); });
}

namespace {
	// 「リザルトを開く」ボタンの要求(-1=なし)。保存しない。
	int g_pendingHome = -1;
	int g_pendingAway = -1;

	void AppendPreset(std::string& out, const char* name, const MenuStageParams::Preset& p)
	{
		char buf[640];
		std::snprintf(buf, sizeof(buf),
			"\tconstexpr Preset %s = {\n"
			"\t\t{ %.3ff, %.3ff, %.3ff },\n"
			"\t\t{ %.3ff, %.3ff, %.3ff },\n"
			"\t\t%.1ff,\n"
			"\t\t%s,\n"
			"\t\t{ %.3ff, %.3ff, %.3ff }, %.4ff, %.4ff\n"
			"\t};\n\n",
			name, p.camPos[0], p.camPos[1], p.camPos[2], p.camLookAt[0], p.camLookAt[1], p.camLookAt[2],
			p.fovHorizontal, p.showCar ? "true" : "false", p.carPos[0], p.carPos[1], p.carPos[2], p.carYaw, p.carSteer);
		out += buf;
	}
}

void MenuStage::ApplyDebugRequest()
{
	if (g_pendingHome < 0) {
		return;
	}
	// RPC の GOTO_SCENE scene=ResultScene home= away= と同じ処理(StartNewMatch → 得点を足す → 切り替え)。
	const int home = g_pendingHome;
	const int away = g_pendingAway;
	g_pendingHome = g_pendingAway = -1;
	MatchState& match = MatchState::GetInstance();
	match.StartNewMatch();
	// 検証用の作られた値: そのチームの先頭スロット(青=0、オレンジ=チーム人数)が決めたことにして個人のGOALSにも足す(RPCの同じ処理と同じ。docs/handoff/08)。
	const int orangeFirstSlot = std::clamp(GameModeState::GetInstance().GetTeamSize(), 1, 3);
	for (int i = 0; i < home; ++i) { match.AddHomeScore(); match.AddPlayerGoal(0); }
	for (int i = 0; i < away; ++i) { match.AddAwayScore(); match.AddPlayerGoal(orangeFirstSlot); }
	SceneManager::SetCurrentScene("ResultScene");
}

void MenuStage::DrawDebugPanel()
{
	if (!m_arena) {
		return;		// まだ一度も描かれていない
	}
	ImGui::SetNextWindowSize(ImVec2(420.0f, 470.0f), ImGuiCond_FirstUseEver);
	if (!ImGui::Begin("Menu Stage###MenuStage")) {
		ImGui::End();
		return;
	}
	static const char* const kNames[kScreenCount] = { "Title", "Select", "VsBotSetup", "Result", "GoalExplosion" };
	const int idx = static_cast<int>(m_lastScreen);
	MenuStageParams::Preset& p = m_live[idx];
	ImGui::Text("Screen: %s (sliders are NOT saved)", kNames[idx]);
	ImGui::DragFloat3("camPos", p.camPos, 0.05f);
	ImGui::DragFloat3("camLookAt", p.camLookAt, 0.05f);
	ImGui::SliderFloat("fovHorizontal", &p.fovHorizontal, 40.0f, 130.0f, "%.1f");
	ImGui::Checkbox("showCar", &p.showCar);
	ImGui::DragFloat3("carPos", p.carPos, 0.02f);
	ImGui::SliderAngle("carYaw", &p.carYaw, -360.0f, 360.0f);
	ImGui::SliderAngle("carSteer", &p.carSteer, -30.0f, 30.0f);
	if (ImGui::Button("Reset this screen")) {
		const MenuStageParams::Preset* d[kScreenCount] = { &MenuStageParams::kTitle, &MenuStageParams::kSelect, &MenuStageParams::kVsBotSetup, &MenuStageParams::kResult, &MenuStageParams::kGoalExplosion };
		p = *d[idx];
	}
	ImGui::Separator();
	if (ImGui::Button("Copy as C++ constants")) {
		std::string out = "// MenuStageParams.h (all five screens)\n";
		AppendPreset(out, "kTitle", m_live[0]);
		AppendPreset(out, "kSelect", m_live[1]);
		AppendPreset(out, "kVsBotSetup", m_live[2]);
		AppendPreset(out, "kResult", m_live[3]);
		AppendPreset(out, "kGoalExplosion", m_live[4]);
		ImGui::SetClipboardText(out.c_str());
	}
	ImGui::TextDisabled("Copies all five screens to the clipboard.");
	ImGui::Separator();
	ImGui::TextDisabled("Open the result screen (debug only, not saved)");
	if (ImGui::Button("Blue wins 3-2")) { g_pendingHome = 3; g_pendingAway = 2; }
	ImGui::SameLine();
	if (ImGui::Button("Orange wins 2-3")) { g_pendingHome = 2; g_pendingAway = 3; }
	ImGui::SameLine();
	if (ImGui::Button("Draw 1-1")) { g_pendingHome = 1; g_pendingAway = 1; }
	ImGui::End();
}
#endif
