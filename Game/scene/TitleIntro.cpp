#include "TitleIntro.h"
#include <algorithm>
#include <chrono>
#include <cstdio>
#include "../AppConfig.h"
#include "../system/TuningStore.h"
#include "../system/Logger.h"
#include "../gameplay/MenuStage.h"
#include "../gameplay/MenuFlow.h"
#include "../gameplay/TitleBackdropMatch.h"
#include "../sound/SoundSystem.h"
#include "../sound/SoundSettings.h"
#include <cmath>

// このファイルの文字列は英数字だけ(Tune のラベル=保存キー)なので、文字コードの個別設定は付けていない。

namespace TitleIntro {

	namespace {
		Params g_params;
		Mode g_mode = Mode::Default;
		bool g_playedOnce = false;
		bool g_settingsLoaded = false;
		const char* const kGroup = "Menu";

		int64_t NowTicks()
		{
			return std::chrono::steady_clock::now().time_since_epoch().count();
		}
		double TicksToSeconds(int64_t ticks)
		{
			using Period = std::chrono::steady_clock::period;
			return static_cast<double>(ticks) * static_cast<double>(Period::num) / static_cast<double>(Period::den);
		}
		float Clamp01(double v) { return static_cast<float>(std::clamp(v, 0.0, 1.0)); }
		double SmootherStep(double u) { u = std::clamp(u, 0.0, 1.0); return u * u * u * (u * (u * 6.0 - 15.0) + 10.0); }
		constexpr double kGravity = 6.5;		// ボールの放物線の重力[m/s^2](試合の重力と同じ値。見た目の式に使うだけ)
		constexpr double kBgmBackJump = 0.25;	// BGM の位置がこれより大きく戻ったら(流し直された)、この演出の残りは実際の経過時間で進める
	}

	const char* ClockKindName(ClockKind kind)
	{
		switch (kind) {
		case ClockKind::Frame: return "frame";
		case ClockKind::Bgm: return "bgm";
		default: return "wall";
		}
	}

	//--------------------------------------------------------------------------
	// 時間割・ボール・カメラ(閉じた式)
	//--------------------------------------------------------------------------
	Schedule ComputeSchedule(const Params& p, double dropSeconds)
	{
		Schedule s;
		const double drop = std::max(0.0, dropSeconds);
		s.drop = drop;
		const double fixed = static_cast<double>(p.preBlack) + p.iconFadeIn + p.iconFadeOut + p.postBlack;
		const double holdMax = std::max(0.0, static_cast<double>(p.iconHold));
		const double holdMin = std::min(holdMax, static_cast<double>(kIconHoldMin));
		const double arenaMin = std::max(0.0, static_cast<double>(p.arenaMinimum));
		constexpr double kEps = 1.0e-4;	// 調整値は float なので、ちょうどの値(既定の 6.5 秒)が丸めの差で別の場合に入らないように
		if (drop >= fixed + holdMax + arenaMin - kEps) {
			// サビが遅い(または丁度): アイコンはいつもの長さ、暗いアリーナを長くする。
			s.iconHold = holdMax;
			s.songStart = 0.0;
		} else if (drop >= fixed + holdMin + arenaMin - kEps) {
			// サビが早い: アイコンを出す時間を縮める(最短 kIconHoldMin)。
			s.iconHold = drop - fixed - arenaMin;
			s.songStart = 0.0;
			s.holdShortened = true;
		} else {
			// それでも足りない: アイコンは最短、曲を鳴らし始めるのを遅らせる(待ってから頭から。途中からは始めない)。
			s.iconHold = holdMin;
			s.songStart = fixed + holdMin + arenaMin - drop;
			s.holdShortened = (holdMin < holdMax);
			s.songDelayed = true;
		}
		s.arenaStart = static_cast<double>(p.preBlack) + p.iconFadeIn + s.iconHold + p.iconFadeOut + p.postBlack;
		s.logoTime = s.songStart + drop;
		s.arenaSeconds = s.logoTime - s.arenaStart;
		return s;
	}

	BallPose ComputeBall(const Params& p, const Schedule& s, double t, float goalLineZ)
	{
		// 放物線: 蹴った時刻 t0 = ロゴの時刻 − BallFlight に出発点(床の上)を出て、ロゴの時刻ちょうどにゴールラインを越える点
		// (x=BallEndX, y=BallEndY, z=ゴールライン+半径=ボール全体が越えた位置)に来る。t0 より前は出発点に止まっている。ロゴの後は描かない。
		BallPose b;
		const double r = kBallRadius;
		const Vector3 p0(p.ballStartX, static_cast<float>(r), p.ballStartZ);
		const Vector3 p1(p.ballEndX, std::max(static_cast<float>(r), p.ballEndY), goalLineZ + static_cast<float>(r));
		const double flight = std::max(0.2, static_cast<double>(p.ballFlight));
		const double t0 = s.logoTime - flight;
		if (t >= s.logoTime) return b;
		b.visible = true;
		const double vx = (p1.x - p0.x) / flight, vz = (p1.z - p0.z) / flight;
		const double vy0 = (p1.y - p0.y) / flight + 0.5 * kGravity * flight;
		if (t <= t0) {
			b.position = p0;
			b.velocity = Vector3::Zero;
		} else {
			const double u = t - t0;
			b.position = Vector3(static_cast<float>(p0.x + vx * u), static_cast<float>(p0.y + vy0 * u - 0.5 * kGravity * u * u), static_cast<float>(p0.z + vz * u));
			b.velocity = Vector3(static_cast<float>(vx), static_cast<float>(vy0 - kGravity * u), static_cast<float>(vz));
			// 転がる向きの回転: 水平の進む向きに直交する軸のまわりに、水平の速さ÷半径×倍率。
			const double h = std::sqrt(vx * vx + vz * vz);
			if (h > 1.0e-4) b.spinAxis = Vector3(static_cast<float>(vz / h), 0.0f, static_cast<float>(-vx / h));
			b.spinAngle = static_cast<float>(h / r * u * p.ballSpin);
		}
		return b;
	}

	CameraPose ComputeCamera(const Params& p, const Schedule& s, double t, bool atGoal)
	{
		// 爆発の CameraMove 秒前までは Start、そこから爆発(ロゴ)の時刻までになめらかに(smootherstep)Goal へ。
		// ロゴの後・飛ばした後(atGoal)は Goal のまま止める(静止したタイトルの構図へは戻さない。2026-12-08の見直し)。
		CameraPose c;
		const Vector3 a(p.camStartX, p.camStartY, p.camStartZ), al(p.camStartLookX, p.camStartLookY, p.camStartLookZ);
		const Vector3 g(p.camGoalX, p.camGoalY, p.camGoalZ), gl(p.camGoalLookX, p.camGoalLookY, p.camGoalLookZ);
		double u = 1.0;
		if (!atGoal) {
			const double move = std::max(0.0, static_cast<double>(p.cameraMove));
			u = (move > 1.0e-4) ? SmootherStep((t - (s.logoTime - move)) / move) : (t >= s.logoTime ? 1.0 : 0.0);
		}
		const float w = static_cast<float>(u);
		c.active = true;
		c.blend = w;
		c.position = a + (g - a) * w;
		c.lookAt = al + (gl - al) * w;
		c.fovHorizontal = p.camStartFov + (p.camGoalFov - p.camStartFov) * w;
		return c;
	}

	const char* PhaseName(Phase phase)
	{
		switch (phase) {
		case Phase::Boot: return "boot";
		case Phase::Preload: return "preload";
		case Phase::PreBlack: return "pre_black";
		case Phase::IconIn: return "icon_in";
		case Phase::IconHold: return "icon_hold";
		case Phase::IconOut: return "icon_out";
		case Phase::PostBlack: return "post_black";
		case Phase::Arena: return "arena";
		default: return "final";
		}
	}

	Mode GetMode() { return g_mode; }
	void SetMode(Mode mode) { g_mode = mode; }
	const char* ModeName(Mode mode)
	{
		switch (mode) {
		case Mode::Off: return "off";
		case Mode::Play: return "play";
		default: return "default";
		}
	}

	Params& GetParams() { return g_params; }

	void DrawTuningUI()
	{
		Params& p = g_params;
		if (Tune::TreeNode("TitleIntro")) {
			Tune::SliderFloat("PreBlack (s)", &p.preBlack, 0.0f, 3.0f);
			Tune::SliderFloat("IconFadeIn (s)", &p.iconFadeIn, 0.0f, 2.0f);
			Tune::SliderFloat("IconHold (s)", &p.iconHold, 0.0f, 8.0f);
			Tune::SliderFloat("IconFadeOut (s)", &p.iconFadeOut, 0.0f, 2.0f);
			Tune::SliderFloat("PostBlack (s)", &p.postBlack, 0.0f, 3.0f);
			Tune::SliderFloat("ArenaFadeIn (s)", &p.arenaFadeIn, 0.0f, 3.0f);
			Tune::SliderFloat("ArenaMinimum (s)", &p.arenaMinimum, 0.5f, 10.0f);
			Tune::SliderFloat("InputLockAfterLogo (s)", &p.inputLockAfterLogo, 0.0f, 2.0f);
			Tune::SliderFloat("ArenaBrightness", &p.arenaBrightness, 0.05f, 1.0f);
			Tune::SliderFloat("LightsUp (s)", &p.lightsUp, 0.0f, 3.0f);
			Tune::SliderFloat("ExplosionVolume", &p.explosionVolume, 0.0f, 2.0f);
			if (Tune::TreeNode("Ball")) {
				Tune::SliderFloat("BallFlight (s)", &p.ballFlight, 0.3f, 6.0f);
				Tune::SliderFloat("BallStartX", &p.ballStartX, -38.0f, 38.0f);
				Tune::SliderFloat("BallStartZ", &p.ballStartZ, -48.0f, 45.0f);
				Tune::SliderFloat("BallEndX", &p.ballEndX, -8.0f, 8.0f);
				Tune::SliderFloat("BallEndY", &p.ballEndY, 0.9f, 5.5f);
				Tune::SliderFloat("BallSpin", &p.ballSpin, 0.0f, 3.0f);
				Tune::TreePop();
			}
			if (Tune::TreeNode("Camera")) {
				Tune::SliderFloat("StartX", &p.camStartX, -40.0f, 40.0f);
				Tune::SliderFloat("StartY", &p.camStartY, 0.3f, 19.0f);
				Tune::SliderFloat("StartZ", &p.camStartZ, -50.0f, 50.0f);
				Tune::SliderFloat("StartLookX", &p.camStartLookX, -40.0f, 40.0f);
				Tune::SliderFloat("StartLookY", &p.camStartLookY, 0.0f, 19.0f);
				Tune::SliderFloat("StartLookZ", &p.camStartLookZ, -50.0f, 52.0f);
				Tune::SliderFloat("StartFov", &p.camStartFov, 40.0f, 130.0f);
				Tune::SliderFloat("GoalX", &p.camGoalX, -40.0f, 40.0f);
				Tune::SliderFloat("GoalY", &p.camGoalY, 0.3f, 19.0f);
				Tune::SliderFloat("GoalZ", &p.camGoalZ, -50.0f, 50.0f);
				Tune::SliderFloat("GoalLookX", &p.camGoalLookX, -40.0f, 40.0f);
				Tune::SliderFloat("GoalLookY", &p.camGoalLookY, 0.0f, 19.0f);
				Tune::SliderFloat("GoalLookZ", &p.camGoalLookZ, -50.0f, 60.0f);
				Tune::SliderFloat("GoalFov", &p.camGoalFov, 40.0f, 130.0f);
				Tune::SliderFloat("CameraMove (s)", &p.cameraMove, 0.0f, 6.0f);
				Tune::TreePop();
			}
			Tune::TreePop();
		}
	}

	void EnsureSettingsLoaded()
	{
		if (g_settingsLoaded) return;
		g_settingsLoaded = true;
		Tune::LoadGroup(kGroup, []() { DrawTuningUI(); MenuFlow::DrawTuningUI(); TitleBackdropMatch::DrawTuningUI(); });
	}

	bool SaveSettings()
	{
		return Tune::SaveGroup(kGroup, []() { DrawTuningUI(); MenuFlow::DrawTuningUI(); TitleBackdropMatch::DrawTuningUI(); });
	}

	bool LoadSettings()
	{
		g_settingsLoaded = true;
		return Tune::LoadGroup(kGroup, []() { DrawTuningUI(); MenuFlow::DrawTuningUI(); TitleBackdropMatch::DrawTuningUI(); });
	}

	bool ShouldPlayOnEnter()
	{
		const AppConfig& cfg = GetAppConfig();
		if (cfg.startInArena) return false;		// --arena は重いものを作らずにアリーナへ進む(Play の上書きでも同じ)
		if (g_mode == Mode::Off) return false;
		if (g_mode == Mode::Play) return true;
		return !cfg.headless && !cfg.rpc && !g_playedOnce;
	}

	bool PlayedOnce() { return g_playedOnce; }

	//--------------------------------------------------------------------------
	// Clock
	//--------------------------------------------------------------------------
	void Clock::Start(Source source)
	{
		m_started = true;
		m_source = source;
		m_startTicks = NowTicks();
		m_frameSeconds = 0.0;
	}

	void Clock::Advance(uint64_t deltaMicroseconds)
	{
		if (m_started && m_source == Source::Frame) {
			m_frameSeconds += static_cast<double>(deltaMicroseconds) * 1.0e-6;
		}
	}

	double Clock::Seconds() const
	{
		if (!m_started) return 0.0;
		// BGM の再生位置を使うかは Controller::SampleClock が決める(段階③)。ここは土台(実際の経過時間か、フレームの dt の合計)。
		if (m_source == Source::Frame) return m_frameSeconds;
		return TicksToSeconds(NowTicks() - m_startTicks);
	}

	const char* Clock::SourceName(Source source)
	{
		return source == Source::Frame ? "frame" : "wall";
	}

	//--------------------------------------------------------------------------
	// Controller
	//--------------------------------------------------------------------------
	void Controller::BeginIntro()
	{
		g_playedOnce = true;
		m_phase = Phase::Boot;
		m_intro = true;
		m_bootDrawn = false;
		m_warmDrawn = false;
		m_skipped = false;
		m_waitRelease = false;
		m_lockActive = false;
		m_logoJustShown = false;
		m_time = 0.0;
		m_logoShownAt = -1.0;
		m_preloadMs = -1.0;
		m_clock = Clock{};
		m_timeline = g_params;
		m_sched = ComputeSchedule(m_timeline, SoundSettings::BgmDropSeconds());
		ResetSync();
		LOG_INFO("Title", "title intro: start (drop %.3f s, icon hold %.3f s, dark arena %.3f s, song start %.3f s, logo at %.3f s)",
			m_sched.drop, m_sched.iconHold, m_sched.arenaSeconds, m_sched.songStart, m_sched.logoTime);
	}

	void Controller::BeginStatic()
	{
		m_phase = Phase::Final;
		m_intro = false;
		m_skipped = false;
		m_waitRelease = false;
		m_lockActive = false;
		m_logoJustShown = false;
		m_time = 0.0;
		m_logoShownAt = -1.0;
		m_clock = Clock{};
		m_sched = ComputeSchedule(m_timeline, SoundSettings::BgmDropSeconds());
		ResetSync();
	}

	void Controller::ResetSync()
	{
		m_clockKind = ClockKind::Wall;
		m_clockReason = "none";
		m_wallOffset = 0.0;
		m_lastRaw = -1.0;
		m_bgmSerial = 0;
		m_bgmUnreliable = false;
		m_bgmSamples = 0;
		m_skipSongStart = 0.0;
		m_skipSeekTarget = -1.0;
		m_explosionDue = false;
		m_expTime = -1.0;
		m_expRaw = -1.0;
		m_expClock = ClockKind::Wall;
		m_expBySkip = false;
	}

	double Controller::ArenaStart() const
	{
		return m_sched.arenaStart;
	}

	double Controller::LogoTime() const
	{
		return m_sched.logoTime;
	}

	const char* Controller::BgmClockBlocker(double& rawPosition) const
	{
		rawPosition = -1.0;
		if (!Sound::IsInitialized()) return "no_sound";
		if (Sound::IsNullBackend()) return "null_backend";	// --nosound など: 再生位置が実際の音と結びつかない
		if (!Sound::IsMenuBgmEnabled()) return "bgm_disabled";
		if (Sound::MenuBgmSource() == Sound::BgmSource::None) return (m_time < m_sched.songStart) ? "before_song" : "bgm_not_playing";
		if (m_bgmUnreliable) return "bgm_restarted";
		const double raw = Sound::MenuBgmRawPositionSeconds();
		if (raw < 0.0) return "bgm_not_playing";
		rawPosition = raw;
		return nullptr;
	}

	double Controller::SampleClock()
	{
		const double base = m_clock.Seconds();
		if (m_clock.GetSource() == Clock::Source::Frame) {
			m_clockKind = ClockKind::Frame;
			m_clockReason = "headless";
			m_time = base;
			return m_time;
		}
		// 土台(実際の経過時間)に、BGM の位置から戻ったときの差を足して、時刻が跳ばないようにつなぐ。
		double t = base + m_wallOffset;
		ClockKind kind = ClockKind::Wall;
		const char* reason = "final";
		m_lastRaw = -1.0;
		if (m_phase != Phase::Final) {
			double raw = -1.0;
			reason = BgmClockBlocker(raw);
			if (!reason) {
				const double bgmT = m_sched.songStart + raw - static_cast<double>(SoundSettings::BgmAvOffsetMs()) * 1.0e-3;
				const uint32_t serial = Sound::MenuBgmStartSerial();
				if (m_bgmSerial != 0 && serial != m_bgmSerial && bgmT < m_time - kBgmBackJump) {
					// 曲が頭から流し直された(声を失った・DropSeconds を変えた): 残りは実際の経過時間で進める。
					m_bgmUnreliable = true;
					reason = "bgm_restarted";
					LOG_WARN("Title", "title intro: the BGM restarted from the head; using the wall clock for the rest of the intro");
				} else {
					m_bgmSerial = serial;
					m_lastRaw = raw;
					t = bgmT;
					m_wallOffset = bgmT - base;
					kind = ClockKind::Bgm;
					reason = "bgm";
					++m_bgmSamples;
				}
			}
		}
		if (t < m_time) t = m_time;	// 時刻は戻さない(音の位置が少し遅れて読めたときは、そのフレームは止まって見えるだけ)
		m_time = t;
		m_clockKind = kind;
		m_clockReason = reason;
		return m_time;
	}

	void Controller::MarkExplosion()
	{
		m_explosionDue = true;
		m_expTime = m_time;
		m_expRaw = m_lastRaw;
		m_expClock = m_clockKind;
	}

	void Controller::GoFinal(bool lock)
	{
		m_phase = Phase::Final;
		m_lockActive = lock;
		m_logoShownAt = SampleClock();
		m_logoJustShown = true;
	}

	void Controller::Update(uint64_t deltaMicroseconds, bool headless, bool anyHeld)
	{
		m_logoJustShown = false;
		const bool held = (m_injectedHeld >= 0) ? (m_injectedHeld != 0) : anyHeld;

		switch (m_phase) {
		case Phase::Boot:
			// 最初のフレームは黒だけを描いた。次の update(=ここ)で背景を作る。ヘッドレスは描画しないので、背景を作らずに進む。
			if (m_bootDrawn || headless) {
				if (!headless) {
					const auto t0 = std::chrono::steady_clock::now();
					MenuStage::Get().Preload();
					m_preloadMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
					LOG_INFO("Title", "title intro: menu background preloaded in %.1f ms", m_preloadMs);
				}
				m_phase = Phase::Preload;
			}
			return;
		case Phase::Preload:
			// 背景を1回(黒の下で)描いて、残りの GPU 資源も作った。その次のフレームを時刻0にする。
			if (m_warmDrawn || headless) {
				m_clock.Start(headless ? Clock::Source::Frame : Clock::Source::Wall);
				m_time = 0.0;
				m_phase = Phase::PreBlack;
			}
			return;
		default:
			break;
		}

		// 時計を進めて読む(読むのは SampleClock の1か所。ほかは飛ばしたときに GoFinal から読むだけ)。
		m_clock.Advance(deltaMicroseconds);
		SampleClock();

		if (m_phase == Phase::Final) {
			if (m_waitRelease && !held) {
				m_waitRelease = false;
			}
			return;
		}

		const Params& p = m_timeline;
		const double b1 = p.preBlack;
		const double b2 = b1 + p.iconFadeIn;
		const double b3 = b2 + m_sched.iconHold;
		const double b4 = b3 + p.iconFadeOut;
		const double b5 = b4 + p.postBlack;
		const double b6 = LogoTime();
		const double t = m_time;
		if (t >= b6) {
			// 爆発の時刻(=サビ)を過ぎた最初のフレーム: 爆発を始め、ロゴを出す。
			MarkExplosion();
			GoFinal(true);
		} else if (t >= b5) {
			m_phase = Phase::Arena;
		} else if (t >= b4) {
			m_phase = Phase::PostBlack;
		} else if (t >= b3) {
			m_phase = Phase::IconOut;
		} else if (t >= b2) {
			m_phase = Phase::IconHold;
		} else if (t >= b1) {
			m_phase = Phase::IconIn;
		} else {
			m_phase = Phase::PreBlack;
		}
	}

	bool Controller::WantsStage() const
	{
		return m_phase == Phase::Preload || m_phase == Phase::Arena || m_phase == Phase::Final;
	}

	bool Controller::Skip(bool countAsInput)
	{
		if (m_phase == Phase::Final) {
			return false;
		}
		if (!m_clock.Started()) {
			// 背景を作る前に飛ばした: 時計だけ始める(背景は最後の状態の最初の描画で今までどおり作られる)。
			m_clock.Start(GetAppConfig().headless ? Clock::Source::Frame : Clock::Source::Wall);
		}
		m_skipped = true;
		++m_skips;
		m_waitRelease = countAsInput;
		// 曲: サビより前を鳴らしていれば、サビの位置へ飛ばす(TitleScene が SkipSeekTarget を読んでクロスフェード)。
		// まだ鳴っていなければ(Boot・Preload・曲の始まりを遅らせている間)、サビの位置から始める(BgmStartSeconds)。サビを過ぎていればそのまま。
		if (!GetAppConfig().headless) {
			if (Sound::MenuBgmSource() != Sound::BgmSource::None) {
				const double raw = Sound::MenuBgmRawPositionSeconds();
				if (raw >= 0.0 && raw < m_sched.drop) m_skipSeekTarget = m_sched.drop;
			} else if (!Sound::IsMenuBgmWanted()) {
				m_skipSongStart = m_sched.drop;
			}
		}
		m_lastRaw = (Sound::MenuBgmSource() != Sound::BgmSource::None) ? Sound::MenuBgmRawPositionSeconds() : -1.0;
		MarkExplosion();
		m_expBySkip = true;
		GoFinal(true);
		LOG_INFO("Title", "title intro: skipped at t=%.3f", m_time);
		return true;
	}

	void Controller::StopToStatic()
	{
		if (m_phase != Phase::Final) {
			if (!m_clock.Started()) {
				m_clock.Start(GetAppConfig().headless ? Clock::Source::Frame : Clock::Source::Wall);
			}
			GoFinal(false);
		}
		m_lockActive = false;
		m_waitRelease = false;
		m_intro = false;
	}

	bool Controller::BgmReady() const
	{
		if (m_phase == Phase::Boot || m_phase == Phase::Preload) return false;
		if (m_phase == Phase::Final) return true;
		return m_time >= m_sched.songStart;	// サビが早すぎて曲の始まりを遅らせている間は待つ
	}

	float Controller::StageBrightness() const
	{
		const float dark = std::clamp(m_timeline.arenaBrightness, 0.0f, 1.0f);
		switch (m_phase) {
		case Phase::Boot: case Phase::Preload: case Phase::PreBlack: case Phase::IconIn: case Phase::IconHold: case Phase::IconOut: case Phase::PostBlack: case Phase::Arena:
			return m_intro ? dark : 1.0f;
		default:
			// 2026-12-08(段階⑤の実機確認の後): 演出を流したタイトルは、ロゴの後(飛ばした後も)ボタンを押すまで暗いままにする(本家と同じ)。
			// 明るくなるのはセレクトへの切り替わり(MenuFlow。カットから LightsUp 秒)。そのため lightsUp(「LightsUp (s)」)は今は使っていない
			// (保存キーは残す)。演出を流さない静止したタイトルは今までどおり1。
			return m_intro ? dark : 1.0f;
		}
	}

	bool Controller::AcceptsAny() const
	{
		return m_phase == Phase::Final && !m_waitRelease && LockRemaining() <= 0.0f;
	}

	float Controller::LockRemaining() const
	{
		if (!m_lockActive || m_phase != Phase::Final) return 0.0f;
		const double r = static_cast<double>(m_timeline.inputLockAfterLogo) - (m_time - m_logoShownAt);
		return static_cast<float>(std::max(0.0, r));
	}

	float Controller::BlackAlpha() const
	{
		switch (m_phase) {
		case Phase::Boot: case Phase::Preload: case Phase::PreBlack: case Phase::IconIn: case Phase::IconHold: case Phase::IconOut: case Phase::PostBlack:
			return 1.0f;
		case Phase::Arena:
			if (m_timeline.arenaFadeIn <= 1.0e-4f) return 0.0f;
			return 1.0f - Clamp01((m_time - ArenaStart()) / m_timeline.arenaFadeIn);
		default:
			return 0.0f;
		}
	}

	float Controller::IconAlpha() const
	{
		const Params& p = m_timeline;
		const double b1 = p.preBlack;
		const double b2 = b1 + p.iconFadeIn;
		const double b3 = b2 + m_sched.iconHold;
		switch (m_phase) {
		case Phase::IconIn: return p.iconFadeIn <= 1.0e-4f ? 1.0f : Clamp01((m_time - b1) / p.iconFadeIn);
		case Phase::IconHold: return 1.0f;
		case Phase::IconOut: return p.iconFadeOut <= 1.0e-4f ? 0.0f : 1.0f - Clamp01((m_time - b3) / p.iconFadeOut);
		default: return 0.0f;
		}
	}

	std::string Controller::DescribeForRpc() const
	{
		const Params& p = m_timeline;
		const Schedule& s = m_sched;
		char buf[1800];
		std::snprintf(buf, sizeof(buf),
			"phase=%s phase_index=%d intro=%d clock=%s clock_started=%d time=%.4f skipped=%d skips=%d wait_release=%d lock_active=%d lock_remaining=%.4f "
			"accepts_any=%d ignored=%d logo_shown_at=%.4f black_alpha=%.4f icon_alpha=%.4f arena_start=%.4f logo_time=%.4f preload_ms=%.1f "
			"t_preblack=%.3f t_icon_in=%.3f t_icon_hold=%.3f t_icon_out=%.3f t_postblack=%.3f t_arena_fade=%.3f t_explosion=%.3f t_lock=%.3f held_injected=%d "
			"clock_src=%s clock_reason=%s bgm_samples=%d bgm_raw=%.4f bgm_unreliable=%d av_offset_ms=%.1f drop=%.4f song_start=%.4f icon_hold_used=%.4f arena_seconds=%.4f "
			"hold_shortened=%d song_delayed=%d t_arena_min=%.3f brightness=%.4f exp_fired=%d exp_by_skip=%d exp_time=%.4f exp_minus_drop_ms=%.2f exp_clock=%s exp_bgm_pos=%.4f exp_bgm_err_ms=%.2f "
			"exp_kind=%d exp_seed=%u exp_sound=%d exp_count=%d skip_seek=%.4f skip_song_start=%.4f bgm_ready=%d stalls=%d",
			PhaseName(m_phase), static_cast<int>(m_phase), m_intro ? 1 : 0, Clock::SourceName(m_clock.GetSource()), m_clock.Started() ? 1 : 0, m_time,
			m_skipped ? 1 : 0, m_skips, m_waitRelease ? 1 : 0, m_lockActive ? 1 : 0, LockRemaining(),
			AcceptsAny() ? 1 : 0, m_ignored, m_logoShownAt, BlackAlpha(), IconAlpha(), ArenaStart(), LogoTime(), m_preloadMs,
			p.preBlack, p.iconFadeIn, static_cast<float>(s.iconHold), p.iconFadeOut, p.postBlack, p.arenaFadeIn, static_cast<float>(s.arenaSeconds), p.inputLockAfterLogo, m_injectedHeld,
			ClockKindName(m_clockKind), m_clockReason, m_bgmSamples, m_lastRaw, m_bgmUnreliable ? 1 : 0, SoundSettings::BgmAvOffsetMs(), s.drop, s.songStart, s.iconHold, s.arenaSeconds,
			s.holdShortened ? 1 : 0, s.songDelayed ? 1 : 0, p.arenaMinimum, StageBrightness(), m_expTime >= 0.0 ? 1 : 0, m_expBySkip ? 1 : 0, m_expTime,
			m_expTime >= 0.0 ? (m_expTime - s.logoTime) * 1000.0 : 0.0, ClockKindName(m_expClock), m_expRaw, m_expRaw >= 0.0 ? (m_expRaw - s.drop) * 1000.0 : 0.0,
			m_expKind, m_expSeed, m_expSound ? 1 : 0, m_expCount, m_skipSeekTarget, m_skipSongStart, BgmReady() ? 1 : 0, m_stalls);
		return buf;
	}

} // namespace TitleIntro
