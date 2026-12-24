#include "TitleBackdropMatch.h"
#include "../scene/ArenaScene.h"
#include "../system/scenemanager.h"
#include "../system/Logger.h"
#include "../AppConfig.h"
#include "GameEvents.h"
#include "GameMode.h"
#include "MatchState.h"
#include "StageDim.h"
#include "BotAI.h"
#include "../system/TuningStore.h"
#include "../effects/IEffect.h"
#include "../effects/defs/goalexplosion/GoalExplosionEffect.h"
#include "../ui/UiTheme.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <random>

// タイトルの背景のボット戦(2026-12-13)。設計は TitleBackdropMatch.h の先頭のコメント。

namespace {
	TitleBackdropMatch::Mode g_mode = TitleBackdropMatch::Mode::Default;
	bool g_hasSeed = false;
	uint32_t g_seed = 0;
	int g_teamSizeOverride = -1;
	TitleBackdropMatch::Params g_params;
	using Clock = std::chrono::steady_clock;
	double MsSince(Clock::time_point t0) { return std::chrono::duration<double, std::milli>(Clock::now() - t0).count(); }
}

void TitleBackdropMatch::SetMode(Mode mode) { g_mode = mode; }
TitleBackdropMatch::Mode TitleBackdropMatch::GetMode() { return g_mode; }
const char* TitleBackdropMatch::ModeName(Mode mode)
{
	switch (mode) {
	case Mode::On: return "on";
	case Mode::Off: return "off";
	default: return "default";
	}
}
void TitleBackdropMatch::SetSeedOverride(bool has, uint32_t seed) { g_hasSeed = has; g_seed = seed; }
void TitleBackdropMatch::SetTeamSizeOverride(int teamSize) { g_teamSizeOverride = (teamSize >= 1 && teamSize <= 3) ? teamSize : -1; }
int TitleBackdropMatch::TeamSize() { return g_teamSizeOverride > 0 ? g_teamSizeOverride : std::clamp(g_params.teamSize, 1, 3); }
TitleBackdropMatch::Params& TitleBackdropMatch::GetParams() { return g_params; }

void TitleBackdropMatch::DrawTuningUI()
{
	if (Tune::TreeNode("TitleBackdrop")) {
		Tune::SliderFloat("Delay (s)", &g_params.delay, 0.0f, 20.0f);
		Tune::SliderFloat("FadeOut (s)", &g_params.fadeOut, 0.0f, 2.0f);
		Tune::SliderFloat("FadeIn (s)", &g_params.fadeIn, 0.0f, 2.0f);
		Tune::SliderFloat("Brightness (-1 = title)", &g_params.brightness, -1.0f, 1.0f);
		Tune::SliderInt("TeamSize", &g_params.teamSize, 1, 3);
		Tune::SliderFloat("CelebrationSeconds (s)", &g_params.celebrationSeconds, 1.0f, 10.0f);
		Tune::SliderFloat("BandAlpha (-1 = title)", &g_params.bandAlphaBackdrop, -1.0f, 1.0f);	// 2026-12-14: ロゴの周りの帯(背景の試合が見えている間)
		DirectorCamera::DrawTuningUI();	// 段階④の④: ツリー Director(16項目)
		Tune::TreePop();
	}
	// 静かなタイトル(起動演出の後で背景の試合が始まる前の暗いタイトル、演出を流さなかったタイトル)のロゴの周りの帯(2026-12-14)。
	if (Tune::TreeNode("TitleBand")) {
		Tune::SliderFloat("BandAlpha", &g_params.bandAlphaTitle, 0.0f, 1.0f);
		Tune::TreePop();
	}
}

// 静かなタイトルの帯の既定値は、ui/UiTheme.h の定数と同じ値(2026-12-14 から両方 0.25。定数を使うのはタイトルの帯だけ)。
static_assert(TitleBackdropMatch::Params{}.bandAlphaTitle == Ui::Theme::kTitleBandAlpha, "the default title band alpha must equal kTitleBandAlpha");

float TitleBackdropMatch::BandAlpha(const Params& p, const Show& show, bool backdropShown)
{
	const float title = std::clamp(p.bandAlphaTitle, 0.0f, 1.0f);
	if (!backdropShown) {
		return title;
	}
	const float match = (p.bandAlphaBackdrop < 0.0f) ? title : std::clamp(p.bandAlphaBackdrop, 0.0f, 1.0f);
	switch (show.phase) {
	case ShowPhase::FadeOut:
		return title + (match - title) * std::clamp(show.black, 0.0f, 1.0f);	// 黒が濃くなるのと一緒に混ぜる(真っ黒で match)
	case ShowPhase::FadeIn:
	case ShowPhase::Live:
		return match;
	default:
		return title;
	}
}

TitleBackdropMatch::Show TitleBackdropMatch::ComputeShow(const Params& p, double sinceLogo)
{
	Show s;
	if (sinceLogo < 0.0) {
		return s;	// Hidden(ロゴの前)
	}
	const double d = std::max(0.0, static_cast<double>(p.delay));
	const double o = std::max(0.0, static_cast<double>(p.fadeOut));
	const double i = std::max(0.0, static_cast<double>(p.fadeIn));
	if (sinceLogo < d) {
		s.phase = ShowPhase::Wait;
	} else if (sinceLogo < d + o) {
		s.phase = ShowPhase::FadeOut;
		s.black = static_cast<float>((sinceLogo - d) / o);
	} else if (sinceLogo < d + o + i) {
		s.phase = ShowPhase::FadeIn;
		s.black = static_cast<float>(1.0 - (sinceLogo - d - o) / i);
		s.drawMatch = true;
	} else {
		s.phase = ShowPhase::Live;
		s.drawMatch = true;
	}
	s.black = std::clamp(s.black, 0.0f, 1.0f);
	return s;
}

const char* TitleBackdropMatch::ShowPhaseName(ShowPhase phase)
{
	switch (phase) {
	case ShowPhase::Wait: return "wait";
	case ShowPhase::FadeOut: return "fadeout";
	case ShowPhase::FadeIn: return "fadein";
	case ShowPhase::Live: return "live";
	default: return "hidden";
	}
}

bool TitleBackdropMatch::ShouldCreate(bool introPlaying)
{
	if (g_mode == Mode::On) return true;
	if (g_mode == Mode::Off) return false;
	const AppConfig& cfg = GetAppConfig();
	return introPlaying && !cfg.headless && !cfg.rpc && !cfg.startInArena;
}

TitleBackdropMatch& TitleBackdropMatch::Get()
{
	static TitleBackdropMatch s;
	return s;
}

TitleBackdropMatch::~TitleBackdropMatch()
{
	// 終了時に static の破棄で来たときだけ(ふつうは TitleScene::dispose が先に片付ける)。
	if (m_scene) {
		GameEvents::ScopedMute mute;
		m_scene->ReleaseAsTitleBackdrop();
		m_scene.reset();
	}
}

bool TitleBackdropMatch::Create(const void* owner, bool startNow, const char* reason)
{
	Release("recreate");
	const Clock::time_point t0 = Clock::now();
	ArenaScene::TitleBackdropConfig cfg;
	cfg.teamSize = TeamSize();
	uint32_t seed = g_seed;
	if (!g_hasSeed) {
		std::random_device rd;
		seed = rd();
	}
	cfg.kickoffSeed = seed;
	cfg.explosionSeed = seed ^ 0x5BD1E995u;
	cfg.celebrationSeconds = std::max(1.0f, g_params.celebrationSeconds);
	cfg.startKickoffNow = startNow;
	{
		GameEvents::ScopedMute mute;	// init の MatchStart・KickoffStart などを積まない・数えない
		m_scene = std::make_unique<ArenaScene>();
		m_scene->InitAsTitleBackdrop(cfg);
	}
	m_owner = owner;
	m_lastKickoffSeed = seed;
	m_director.Reset(seed ^ 0x2545F491u);	// 寄りの絵の順番・左右・間隔の揺れ(背景専用の乱数)
	m_directorOut = DirectorCamera::Output{};
	m_show = Show{};
	m_sinceLogo = -1.0;
	m_lastFrame = FramePose{};
	m_handedOver = false;
	m_frozenWanted = false;
	m_goalFx.reset();
	m_goalsSeen = 0;
	m_draws = 0;
	m_warmDraws = 0;
	m_frozenDraws = 0;
	m_lastDrawMs = 0.0;
	m_maxDrawMs = 0.0;
	m_warmDrawMs = -1.0;
	m_updates = 0;
	m_updateSumUs = 0.0;
	m_updateMaxUs = 0.0;
	m_lastCreateMs = MsSince(t0);
	m_lastCreateReason = reason ? reason : "none";
	++m_creates;
	LOG_INFO("TitleBg", "title backdrop match created (%s, %dv%d, seed %u) in %.1f ms", m_lastCreateReason.c_str(), cfg.teamSize, cfg.teamSize, seed, m_lastCreateMs);
	return true;
}

void TitleBackdropMatch::StartKickoff()
{
	if (!m_scene || m_scene->TitleBackdropStarted()) {
		return;
	}
	GameEvents::ScopedMute mute;
	m_scene->StartTitleBackdropKickoff();
}

bool TitleBackdropMatch::Started() const
{
	return m_scene && m_scene->TitleBackdropStarted();
}

void TitleBackdropMatch::Update(uint64_t deltaMicroseconds)
{
	if (!m_scene || !m_scene->TitleBackdropStarted()) {
		return;
	}
	const Clock::time_point t0 = Clock::now();
	{
		GameEvents::ScopedMute mute;
		m_scene->update(deltaMicroseconds);
	}
	// 段階④の④: ディレクターのカメラ。update の後の場面の値で決め、そのフレームの描画に間に合うように反映する
	// (GO のフレームに高い絵、キックオフが始まったフレームに寄りの絵。追う車のカットは次の update でその車の絵になる)。
	m_directorOut = m_scene->ApplyDirectorCamera(m_director, deltaMicroseconds);
	// 背景のゴール爆発(見た目だけ。段階③)。背景のゴールが増えたフレームに、そのゴールの種類と種で1つ作る(GameEvents を通さない専用の入口)。
	// 音は鳴らさない(背景の試合はゲームの音を入れず、BGM だけにする決定。2026-12-14)。
	if (m_scene->TitleBackdropGoals() > m_goalsSeen) {
		m_goalsSeen = m_scene->TitleBackdropGoals();
		const EffectDef& def = GoalExplosionDef();
		if (def.create) {
			m_goalFx = def.create(m_scene->TitleBackdropLastGoal());
			++m_goalFxCount;
		}
	}
	if (m_goalFx) {
		m_goalFx->Update(std::min(static_cast<float>(deltaMicroseconds) * 1.0e-6f, 0.1f));
		if (m_goalFx->IsFinished()) {
			m_goalFx.reset();
		}
	}
	const double us = std::chrono::duration<double, std::micro>(Clock::now() - t0).count();
	++m_updates;
	m_updateSumUs += us;
	m_updateMaxUs = std::max(m_updateMaxUs, us);
}

void TitleBackdropMatch::Release(const char* reason)
{
	if (!m_scene) {
		return;
	}
	const Clock::time_point t0 = Clock::now();
	m_goalFx.reset();
	m_handedOver = false;
	m_frozenWanted = false;
	{
		GameEvents::ScopedMute mute;
		m_scene->ReleaseAsTitleBackdrop();
		m_scene.reset();	// 空・スタジアム・アリーナの描画メッシュなど、メンバーが持つものもここで解放される
	}
	m_owner = nullptr;
	m_lastReleaseMs = MsSince(t0);
	m_maxReleaseMs = std::max(m_maxReleaseMs, m_lastReleaseMs);
	m_lastReleaseReason = reason ? reason : "none";
	++m_releases;
	LOG_INFO("TitleBg", "title backdrop match released (%s) in %.2f ms", m_lastReleaseReason.c_str(), m_lastReleaseMs);
}

void TitleBackdropMatch::ReleaseIfAlive(const char* reason)
{
	TitleBackdropMatch& m = Get();
	if (m.m_scene) {
		m.Release(reason);
	}
}

void TitleBackdropMatch::ReleaseIfOwnerNotCurrent()
{
	TitleBackdropMatch& m = Get();
	if (m.m_scene && !m.m_handedOver && static_cast<const void*>(SceneManager::GetCurrentScene()) != m.m_owner) {
		m.Release("owner_left");
	}
}

void TitleBackdropMatch::Draw(uint64_t deltaMicroseconds, float brightness, bool warm)
{
	if (!m_scene) {
		return;
	}
	const Clock::time_point t0 = Clock::now();
	const float bright = std::clamp(brightness, 0.0f, 1.0f);
	{
		StageDim dim;
		dim.Apply(bright, m_scene->ArenaForDim(), m_scene->BackdropForDim());
		m_scene->draw(deltaMicroseconds);
		Vector3 pos, look;
		float fov = 90.0f;
		m_scene->GetCameraPose(pos, look, fov);
		if (m_goalFx) {
			m_goalFx->Draw3D(pos);	// 背景の試合の後(ガラスの後。試合と同じ順)。ArenaScene::draw がアリーナの寸法を演出へ渡してある
		}
		if (!warm) {
			m_lastFrame.valid = true;
			m_lastFrame.position = pos;
			m_lastFrame.lookAt = look;
			m_lastFrame.fovHorizontal = fov;
			m_lastFrame.brightness = bright;
		}
		dim.Restore();
	}
	const double ms = MsSince(t0);
	if (warm) {
		++m_warmDraws;
		m_warmDrawMs = ms;
	} else {
		++m_draws;
		m_lastDrawMs = ms;
		m_maxDrawMs = std::max(m_maxDrawMs, ms);
	}
}

void TitleBackdropMatch::DrawFrozen(float brightness)
{
	if (!m_scene) {
		return;
	}
	const int draws = m_draws;
	const double lastMs = m_lastDrawMs, maxMs = m_maxDrawMs;
	const FramePose keep = m_lastFrame;
	Draw(0, brightness, false);	// 時間0: 演出・観客・矢印は進まない。update は呼ばないので車もボールもカメラも止まったまま
	m_draws = draws;
	m_lastDrawMs = lastMs;
	m_maxDrawMs = maxMs;
	m_lastFrame = keep;
	++m_frozenDraws;
}

void TitleBackdropMatch::DrawGoalFlash()
{
	if (m_scene && m_goalFx && m_show.drawMatch && !m_handedOver) {
		m_goalFx->Draw2D();
	}
}

void TitleBackdropMatch::HandOverToFlow(bool drawFrozen)
{
	if (!m_scene) {
		return;
	}
	m_handedOver = true;
	m_frozenWanted = drawFrozen;
	m_owner = nullptr;
	LOG_INFO("TitleBg", "title backdrop handed over to the title -> select transition (frozen picture: %s)", drawFrozen ? "yes" : "no");
}

bool TitleBackdropMatch::ReleaseHandedOver(const char* reason)
{
	TitleBackdropMatch& m = Get();
	if (m.m_scene && m.m_handedOver) {
		m.Release(reason);
		return true;
	}
	return false;
}

std::string TitleBackdropMatch::DescribeForRpc() const
{
	const MatchState& match = MatchState::GetInstance();
	const GameModeState& gm = GameModeState::GetInstance();
	const GameEvents::Stats es = GameEvents::GetStats();
	uint32_t evtTotal = 0;
	for (uint32_t n : es.published) evtTotal += n;
	char head[1400];
	std::snprintf(head, sizeof(head),
		"OK alive=%d mode=%s owner_current=%d started=%d creates=%d releases=%d last_create_ms=%.2f last_create_reason=%s last_release_ms=%.3f max_release_ms=%.3f last_release_reason=%s seed=%u team_size=%d updates=%llu update_avg_us=%.1f update_max_us=%.1f"
		" match_home=%d match_away=%d match_overtime=%d match_zero_wait=%d match_remaining=%.3f match_records=%d gm_mode=%d gm_team_size=%d gm_play_style=%d evt_total=%u evt_muted=%d"
		" show_phase=%s show_since_logo=%.6f show_black=%.6f show_match=%d handed_over=%d frozen=%d draws=%d warm_draws=%d frozen_draws=%d last_draw_ms=%.3f max_draw_ms=%.3f warm_draw_ms=%.2f goal_fx=%d goal_fx_count=%d"
		" p_delay=%.3f p_fade_out=%.3f p_fade_in=%.3f p_brightness=%.3f p_team=%d p_celebration=%.3f",
		m_scene ? 1 : 0, ModeName(g_mode), (m_scene && static_cast<const void*>(SceneManager::GetCurrentScene()) == m_owner) ? 1 : 0, Started() ? 1 : 0,
		m_creates, m_releases, m_lastCreateMs, m_lastCreateReason.c_str(), m_lastReleaseMs, m_maxReleaseMs, m_lastReleaseReason.c_str(), m_lastKickoffSeed, TeamSize(),
		static_cast<unsigned long long>(m_updates), m_updates ? m_updateSumUs / static_cast<double>(m_updates) : 0.0, m_updateMaxUs,
		match.GetHomeScore(), match.GetAwayScore(), match.IsOvertime() ? 1 : 0, match.IsZeroWait() ? 1 : 0, match.GetRemainingSeconds(), static_cast<int>(match.GetGoalRecords().size()),
		static_cast<int>(gm.GetMode()), gm.GetTeamSize(), static_cast<int>(gm.GetPlayStyle()), evtTotal, GameEvents::IsMuted() ? 1 : 0,
		ShowPhaseName(m_show.phase), m_sinceLogo, m_show.black, m_show.drawMatch ? 1 : 0, m_handedOver ? 1 : 0, m_frozenWanted ? 1 : 0,
		m_draws, m_warmDraws, m_frozenDraws, m_lastDrawMs, m_maxDrawMs, m_warmDrawMs, m_goalFx ? 1 : 0, m_goalFxCount,
		g_params.delay, g_params.fadeOut, g_params.fadeIn, g_params.brightness, g_params.teamSize, g_params.celebrationSeconds);
	std::string out = head;
	{
		// ロゴの周りの帯(2026-12-14): 調整値と、今の段階で描く濃さ(背景が生きていてタイトルの持ち主のとき)。
		char band[160];
		const bool shown = (m_scene != nullptr) && static_cast<const void*>(SceneManager::GetCurrentScene()) == m_owner;
		std::snprintf(band, sizeof(band), " p_band_backdrop=%.3f p_band_title=%.3f band_alpha=%.4f",
			g_params.bandAlphaBackdrop, g_params.bandAlphaTitle, BandAlpha(g_params, m_show, shown));
		out += band;
	}
	if (!m_scene) {
		return out;
	}
	const ArenaScene& s = *m_scene;
	const ArenaMatchSnapshot snap = s.GetMatchSnapshot();
	const Vector3 bp = s.GetBall().GetPosition();
	const Vector3 bv = s.GetBall().GetVelocity();
	char mid[512];
	std::snprintf(mid, sizeof(mid), " goals=%d kickoffs=%d celebration=%d kickoff_active=%d cars=%d bodies=%d ball=%.5f,%.5f,%.5f ball_vel=%.5f,%.5f,%.5f",
		s.TitleBackdropGoals(), s.TitleBackdropKickoffs(), s.IsGoalCelebrationActive() ? 1 : 0, s.IsKickoffActive() ? 1 : 0, snap.carCount, s.PhysicsBodyCount(),
		bp.x, bp.y, bp.z, bv.x, bv.y, bv.z);
	out += mid;
	{
		// 本物の入力を読まないことの検査用(段階③): 背景のポーズ画面・観戦カメラの状態と追う車・見回しの角度(どれも読むだけ)。
		const ArenaSpectateCamSnapshot sc = s.GetSpectateCameraSnapshot();
		const CameraChase& cam = s.DebugGetCamera();
		char in[384];
		std::snprintf(in, sizeof(in), " pause_open=%d spect_state=%d spect_follow=%d spect_serial=%u look_yaw=%.4f look_pitch=%.4f orbit_yaw=%.3f orbit_pitch=%.3f",
			s.GetStateSnapshot().pauseOpen ? 1 : 0, sc.state, sc.followSlot, sc.serial,
			DirectX::XMConvertToDegrees(cam.GetManualYawOffset()), cam.GetManualPitchOffsetDegrees(), 0.0f, 0.0f);	// orbit_*: 観戦の公転は 2026-12-15 に削除(キーは互換のため0のまま残す)
		out += in;
	}
	{
		// 段階④の④: ディレクターのカメラの状態(読み取りだけ)。
		const DirectorCamera& d = m_director;
		const DirectorCamera::Output& o = m_directorOut;
		const DirectorCamera::Params& dp = DirectorCamera::GetParams();
		const CameraChase& cam = s.DebugGetCamera();
		const Vector3 cp = cam.GetPosition();
		const Vector3 cl = cam.GetLookat();
		const Vector3 cu = cam.GetUP();
		char dir[1024];
		std::snprintf(dir, sizeof(dir), " dir_phase=%s dir_follow=%d dir_cut=%d dir_pose=%d dir_shot_car=%d dir_shot_index=%d dir_shot_time=%.6f dir_shots=%d dir_overviews=%d dir_ov_time=%.6f"
			" dir_hold=%.6f dir_switches=%d dir_reason=%s dir_best=%d dir_best_eta=%.4f dir_clock=%.6f cam_cuts=%d cam_override=%d"
			" cam_pos=%.5f,%.5f,%.5f cam_look=%.5f,%.5f,%.5f cam_up=%.5f,%.5f,%.5f cam_fov=%.4f"
			" dp_shot=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f dp_ov=%.3f,%.3f,%.3f,%.3f,%.3f,%.3f dp_follow=%.3f,%.3f,%.3f,%.3f brain=%d",
			DirectorCamera::PhaseName(d.GetPhase()), d.FollowSlot(), o.cut ? 1 : 0, o.poseActive ? 1 : 0, d.ShotCar(), d.ShotIndex(), d.ShotTime(), d.Shots(), d.Overviews(), d.OverviewTime(),
			d.HoldTime(), d.Switches(), d.LastReason(), d.BestSlot(), d.BestEta(), d.Clock(), cam.CutCount(), cam.PoseOverrideActive() ? 1 : 0,
			cp.x, cp.y, cp.z, cl.x, cl.y, cl.z, cu.x, cu.y, cu.z, cam.GetFov(),
			dp.shotSeconds, dp.shotJitter, dp.shotDistance, dp.shotSide, dp.shotHeight, dp.shotFov,
			dp.overviewSeconds, dp.overviewStartElevation, dp.overviewEndElevation, dp.overviewStartDistance, dp.overviewEndDistance, dp.overviewFov,
			dp.minHoldSeconds, dp.maxHoldSeconds, dp.touchSwitchDelay, dp.leaveMargin, static_cast<int>(BotAI::ActiveBrain()));
		out += dir;
	}
	for (const ArenaMatchCarSnapshot& c : snap.cars) {
		char car[256];
		std::snprintf(car, sizeof(car), " c%d=%d,%.5f,%.5f,%.5f,%.5f,%.4f,%.4f,%d,%d,%d,eta:%.3f",
			c.slot, c.team, c.position.x, c.position.y, c.position.z, c.yaw, c.input.throttle, c.input.steering,
			c.input.jump ? 1 : 0, c.input.boost ? 1 : 0, c.input.powerslide ? 1 : 0, s.BotChaseEta(c.slot));
		out += car;
		std::snprintf(car, sizeof(car), ",deta:%.4f,dsrc:%d,fwd:%.5f/%.5f/%.5f", s.DirectorEta(c.slot), s.DirectorEtaSource(c.slot), c.forward.x, c.forward.y, c.forward.z);
		out += car;
	}
	return out;
}
