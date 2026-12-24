#include "SoundSystem.h"
#include "SoundSettings.h"
#include "SoundBank.h"
#include "VoicePool.h"
#include "WavDecoder.h"
#include "SoundRegistry.h"
#include "CarLoopController.h"
#include "CrowdSoundController.h"
#include "BgmSyncTest.h"
#include "../gameplay/GameEvents.h"
#include "NullBackend.h"
#include "XAudio2Backend.h"
#include "../AppConfig.h"
#include "../Application.h"
#include "../system/Logger.h"
#include "../system/imgui/imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <random>

namespace Sound {

	namespace {

		constexpr float kPauseFadeSeconds = 0.05f;		// ポーズの開閉でSfxバスを無音にする・戻すフェード
		constexpr float kSceneExitFadeSeconds = 0.08f;	// アリーナを出るとき、Ui バス以外の声を止めるフェード
		constexpr const char* kMenuBgmName = "bgm_menu";		// メニューの BGM(sounds.csv の行。file 列に曲の WAV)
		constexpr const char* kBgmSyncTestName = "bgm_sync_test";	// 確認用の仮の音(コードで作る。カタログの行ではない)
		constexpr float kBgmSwitchFadeSeconds = 0.3f;	// 鳴っている BGM を止めて頭から流し直すとき・音を替えるときのフェードアウト
		constexpr float kBgmDuckAttackSeconds = 0.1f;	// ダッキングで下げる速さ(DuckVolume まで下がる時間。保存しない)
		struct State {
			bool initialized = false;
			std::unique_ptr<IAudioBackend> backend;
			WavDecoder decoder;
			SoundBank bank;
			VoicePool pool;
			bool noSoundFlag = false;			// --nosound
			bool fallback = false;				// 本物のバックエンドを作れずNullに落ちた
			std::string fallbackReason;
			ListenerPose listener;
			float focusGain = 1.0f;
			bool focused = true;
			bool paused = false;			// ポーズ画面中(Sfxバスだけ無音にする。初期化の有無に関係なく覚える)
			float pauseGain = 1.0f;			// Sfxバスへ掛ける倍率(ポーズで0へ、解除で1へ、PauseFadeSeconds でなめらかに)
			LoopHandle bgm;
			std::map<std::string, LoopHandle> rpcLoops;	// SOUND_PLAY で鳴らしたループ(名前→札)
			// 出来事の音と車ごとのループ(3-3)
			SoundRegistry registry;
			CarLoopController loops;
			CrowdSoundController crowd;		// crowd murmur loop (2026-12-01)
			SoundFrameState frame;
			GameEvents::ReaderId eventReader = -1;
			uint32_t eventsRead = 0;		// 読み手から取り出した出来事の数
			uint32_t eventsIgnored = 0;		// EventSoundsEnabledがオフで、鳴らさず捨てた数
			uint32_t eventsMatched = 0;		// 規則に合った出来事の数(オンのとき)
			uint32_t soundsFromEvents = 0;	// 出来事の規則で実際に鳴らした音の数
			uint32_t eventsDiscarded = 0;	// ResetScene で、鳴らさず捨てた数(サウンドの読み手の分だけ)
			// 前回バックエンドへ渡したバス音量(変わったときだけ渡す)
			float lastMaster = -1.0f, lastBus[3] = { -1.0f, -1.0f, -1.0f };
			// 変化版の組の選び方と揺れの乱数(3-4)。見た目や物理の乱数とは別に持つ(固定の種)。
			std::mt19937 rng{ 20261112u };
			std::map<std::string, int> lastVariant;	// 組の名前 → 直前に選んだ番号(同じ音が2回続けて出ないように)
			// メニューの BGM(2026-12-08、段階②)
			LoopHandle menuBgm;
			bool bgmWant = false;			// MenuBgmDirector が「流したい」と言っているか
			bool bgmEnabled = true;			// RPC SET_BGM enabled=0 で false(保存しない)
			bool bgmSyncTest = false;		// 確認用の仮の音を曲の代わりに鳴らすか(保存しない。起動のたびに false)
			BgmSource bgmSource = BgmSource::None;
			SoundId bgmSongId = kInvalidSound;
			SoundId bgmSyncId = kInvalidSound;
			float bgmSyncDrop = -1.0f;		// 仮の音を作ったときの DropSeconds
			float bgmDuck = 1.0f;			// ダッキングの倍率(声の音量に掛ける)
			bool bgmDucking = false;
			float bgmRetryTimer = 0.0f;		// 鳴らせなかったとき、次に試すまでの秒
			uint32_t bgmStarts = 0, bgmStops = 0, bgmRestarts = 0, bgmLost = 0;
			float bgmLastFadeIn = -1.0f, bgmLastFadeOut = -1.0f;
			double bgmLastStartPos = 0.0;	// 最後に鳴らし始めた位置[秒](段階③。0=頭から)
			uint32_t bgmSeeks = 0;			// SeekMenuBgm で途中へ飛んだ回数(段階③。演出を飛ばしたときだけ)
			float bgmLastSeekFade = -1.0f;
			std::vector<SoundId> bgmDuckIds;	// 鳴っている間 BGM を下げる音(組 goal_variant)
		};

		State& S()
		{
			static State s;
			return s;
		}

		const char* UiSoundName(UiSound sound)
		{
			switch (sound) {
			case UiSound::Select: return "ui_select";
			case UiSound::Confirm: return "ui_confirm";
			case UiSound::Back: return "ui_back";
			}
			return "";
		}

		std::string Sanitize(std::string text)
		{
			for (char& c : text) {
				if (c == ' ') c = '_';
			}
			return text;
		}

		// 聞き手の向きを正規直交にする(X3DAudioは、前と上が直交した単位ベクトルを要求する)。左手系: 右 = 上 x 前、上 = 前 x 右。
		ListenerPose Orthonormalize(const Vector3& position, Vector3 front, Vector3 up)
		{
			ListenerPose p;
			p.position = position;
			if (front.LengthSquared() < 1.0e-8f) front = Vector3(0.0f, 0.0f, 1.0f);
			front.Normalize();
			if (up.LengthSquared() < 1.0e-8f) up = Vector3(0.0f, 1.0f, 0.0f);
			up.Normalize();
			Vector3 right = up.Cross(front);
			if (right.LengthSquared() < 1.0e-6f) {
				// 前と上がほぼ平行(真上・真下を向いている)。別の上を選び直す。
				up = (std::fabs(front.y) < 0.99f) ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(0.0f, 0.0f, 1.0f);
				right = up.Cross(front);
			}
			right.Normalize();
			p.front = front;
			p.up = front.Cross(right);
			p.up.Normalize();
			return p;
		}

		Vector3 RelativeToWorld(const ListenerPose& l, float right, float up, float front)
		{
			const Vector3 r = l.up.Cross(l.front);
			return l.position + r * right + l.up * up + l.front * front;
		}

		float Random01(State& s)
		{
			return std::uniform_real_distribution<float>(0.0f, 1.0f)(s.rng);
		}

		// 名前から鳴らす音を決める。組の名前なら組の中から1つをランダムに(直前と同じ番号は避ける)、そうでなければ音の名前そのもの。
		SoundId ResolveName(State& s, const std::string& name)
		{
			const std::vector<SoundId>* group = s.bank.FindGroup(name);
			if (!group || group->empty()) return s.bank.Find(name);
			const int n = static_cast<int>(group->size());
			int index = 0;
			if (n > 1) {
				auto it = s.lastVariant.find(name);
				const int last = it == s.lastVariant.end() ? -1 : it->second;
				index = std::min(n - 1, static_cast<int>(Random01(s) * static_cast<float>(n - (last >= 0 ? 1 : 0))));
				if (last >= 0 && index >= last) ++index;	// 直前の番号を飛ばして数える
			}
			s.lastVariant[name] = index;
			return (*group)[index];
		}

		// 単発を鳴らす前の揺れ(その音の pitch_jitter / volume_jitter。±の幅で一様)。
		void ApplyJitter(State& s, const SoundDef& def, PlayParams& p)
		{
			if (def.pitchJitter > 0.0f) p.pitch *= 1.0f + def.pitchJitter * (Random01(s) * 2.0f - 1.0f);
			if (def.volumeJitter > 0.0f) p.volume *= 1.0f + def.volumeJitter * (Random01(s) * 2.0f - 1.0f);
		}

		// 組か音の名前で単発を鳴らす(揺れつき)。鳴らした音の番号を返す(鳴らせなければ kInvalidSound)。
		SoundId PlayByName(State& s, const std::string& name, PlayParams p)
		{
			const SoundId id = ResolveName(s, name);
			const SoundDef* def = s.bank.Get(id);
			if (!def) return kInvalidSound;
			ApplyJitter(s, *def, p);
			return s.pool.PlayOneShot(id, p) ? id : kInvalidSound;
		}

		// ---- メニューの BGM(2026-12-08、段階②) ----
		const char* BgmSourceName(BgmSource source)
		{
			switch (source) {
			case BgmSource::Song: return "song";
			case BgmSource::SyncTest: return "sync_test";
			default: return "none";
			}
		}

		// 曲のファイルが読めているか(file 列が空・読めない・形式が違うときは仮の音になっているので false=鳴らさない)。
		bool BgmSongAvailable(State& s)
		{
			const SoundDef* def = s.bank.Get(s.bgmSongId);
			return def && !def->placeholder && !def->loadFailed;
		}

		// 確認用の仮の音を(まだなら)作ってカタログへ足す。最初に有効にしたときだけ作る(Release の通常の起動では作られない)。
		SoundId EnsureBgmSyncTest(State& s)
		{
			if (s.bgmSyncId != kInvalidSound) return s.bgmSyncId;
			const float drop = SoundSettings::BgmDropSeconds();
			SoundDef d;
			d.name = kBgmSyncTestName;
			d.bus = Bus::Bgm;
			d.volume = 0.8f;
			d.loop = true;
			d.priority = 10;
			d.maxVoices = 1;
			s.bgmSyncId = s.bank.AddGenerated(d, GenerateBgmSyncTest(drop), *s.backend);
			if (s.bgmSyncId != kInvalidSound) {
				s.pool.SyncBankSize();
				s.bgmSyncDrop = drop;
				LOG_INFO("Sound", "bgm_sync_test generated (drop %.2f s, length %.1f s)", drop, BgmSyncTestLengthSeconds(drop));
			}
			return s.bgmSyncId;
		}

		BgmSource DesiredBgmSource(State& s)
		{
			if (!s.bgmEnabled) return BgmSource::None;
			if (s.bgmSyncTest) return BgmSource::SyncTest;
			return BgmSongAvailable(s) ? BgmSource::Song : BgmSource::None;
		}

		SoundId BgmSoundOf(State& s, BgmSource source)
		{
			if (source == BgmSource::Song) return s.bgmSongId;
			if (source == BgmSource::SyncTest) return s.bgmSyncId;
			return kInvalidSound;
		}

		// 鳴っている BGM を止めて(oldFadeSeconds。既定 kBgmSwitchFadeSeconds)、source を startSeconds の位置(既定は曲の頭)から鳴らす。None なら止めるだけ。
		// 途中から鳴らすのは、タイトルの起動演出を飛ばしたときだけ(段階③。試合から戻ったときは必ず頭から)。
		void StartBgmVoice(State& s, BgmSource source, float fadeInSeconds, double startSeconds = 0.0, float oldFadeSeconds = kBgmSwitchFadeSeconds)
		{
			if (s.pool.IsLoopActive(s.menuBgm)) {
				s.pool.StopLoop(s.menuBgm, oldFadeSeconds);
			}
			s.menuBgm = LoopHandle{};
			s.bgmSource = BgmSource::None;
			if (source == BgmSource::None) return;
			const SoundId id = (source == BgmSource::SyncTest) ? EnsureBgmSyncTest(s) : s.bgmSongId;
			if (id == kInvalidSound) {
				s.bgmRetryTimer = 1.0f;
				return;
			}
			PlayParams p;
			p.volume = s.bgmDuck;
			p.fadeSeconds = std::max(0.0f, fadeInSeconds);
			const SoundDef* def = s.bank.Get(id);
			p.startSeconds = (def && startSeconds > 0.0 && startSeconds < static_cast<double>(def->durationSeconds)) ? startSeconds : 0.0;
			s.menuBgm = s.pool.StartLoop(id, p);
			if (!s.menuBgm.IsValid()) {
				s.bgmRetryTimer = 1.0f;
				LOG_WARN("Sound", "menu BGM: the voice could not be started (%s); retrying in 1 s", BgmSourceName(source));
				return;
			}
			s.bgmSource = source;
			++s.bgmStarts;
			s.bgmLastFadeIn = fadeInSeconds;
			s.bgmLastStartPos = p.startSeconds;
		}

		// 毎フレーム(Sound::Update): 仮の音の作り直し、鳴らす音の切り替え、失った声の流し直し、ダッキング。
		void UpdateMenuBgm(State& s, float dt)
		{
			bool restart = false;
			const float drop = SoundSettings::BgmDropSeconds();
			if (s.bgmSyncId != kInvalidSound && std::fabs(drop - s.bgmSyncDrop) > 1.0e-4f) {
				// DropSeconds を変えた: 仮の音を作り直す(鳴っていれば頭から流し直す)。
				if (s.bank.ReplaceWaveform(s.bgmSyncId, GenerateBgmSyncTest(drop), *s.backend)) {
					s.bgmSyncDrop = drop;
					restart = (s.bgmSource == BgmSource::SyncTest);
				}
			}
			if (s.bgmRetryTimer > 0.0f) s.bgmRetryTimer -= dt;

			if (s.bgmWant) {
				if (s.bgmSource != BgmSource::None && !s.pool.IsLoopActive(s.menuBgm)) {
					// 声を失った(奪われた・まとめて止められた)。頭から流し直す。
					++s.bgmLost;
					LOG_WARN("Sound", "menu BGM: the voice was lost (%s); starting again from the head", BgmSourceName(s.bgmSource));
					s.bgmSource = BgmSource::None;
					s.menuBgm = LoopHandle{};
				}
				const BgmSource desired = DesiredBgmSource(s);
				if ((desired != s.bgmSource || restart) && s.bgmRetryTimer <= 0.0f) {
					++s.bgmRestarts;
					StartBgmVoice(s, desired, 0.0f);
				}
			}

			// ダッキング: ゴール爆発の音(組 goal_variant)が鳴っている間は DuckVolume 倍へ kBgmDuckAttackSeconds で下げ、
			// 鳴り終わったら DuckReleaseSeconds で1へ戻す。
			const float duckVolume = SoundSettings::BgmDuckVolume();
			s.bgmDucking = !s.bgmDuckIds.empty() && s.pool.AnyVoiceOf(s.bgmDuckIds);
			const float target = s.bgmDucking ? duckVolume : 1.0f;
			const float span = std::max(1.0e-3f, 1.0f - duckVolume);
			if (s.bgmDuck > target) {
				s.bgmDuck = std::max(target, s.bgmDuck - dt * span / kBgmDuckAttackSeconds);
			} else if (s.bgmDuck < target) {
				const float release = SoundSettings::BgmDuckReleaseSeconds();
				s.bgmDuck = (release > 1.0e-4f) ? std::min(target, s.bgmDuck + dt * span / release) : target;
			}
			if (s.pool.IsLoopActive(s.menuBgm)) {
				PlayParams p;
				p.volume = s.bgmDuck;
				s.pool.UpdateLoop(s.menuBgm, p);
			}
		}
	}

	void Init()
	{
		State& s = S();
		if (s.initialized) return;

		// 保存値(Sound.ini)はヘッドレスでも読む(他のグループと同じ。Detectionの値などをArenaSceneが使うため)。
		SoundSettings::LoadSaved();

		const AppConfig& cfg = GetAppConfig();
		if (cfg.headless) {
			LOG_INFO("Sound", "headless mode: the sound system is not created");
			return;
		}

		s.noSoundFlag = cfg.noSound;
		if (cfg.noSound) {
			s.backend = std::make_unique<NullBackend>();
			LOG_INFO("Sound", "--nosound: using the null backend (the sound logic runs, nothing is played)");
		} else {
			std::string reason;
			std::unique_ptr<XAudio2Backend> xa = XAudio2Backend::Create(cfg.soundSimulateFailure, reason);
			if (xa) {
				LOG_INFO("Sound", "XAudio2 started: %d channels, %d Hz", xa->DeviceChannels(), xa->DeviceSampleRate());
				s.backend = std::move(xa);
			} else {
				s.fallback = true;
				s.fallbackReason = reason;
				LOG_WARN("Sound", "audio output is not available (%s); continuing without sound (null backend)", reason.c_str());
				s.backend = std::make_unique<NullBackend>();
			}
		}

		s.bank.Load("assets/sound/sounds.csv", "assets/sound/", s.decoder, *s.backend);
		s.pool.Init(s.backend.get(), &s.bank);
		// ポーズ中に一時停止する音 = ゴール爆発の10行(組 goal_variant。2026-11-25)。
		if (const std::vector<SoundId>* goalGroup = s.bank.FindGroup(kGoalVariantGroup)) {
			s.pool.SetPausableSounds(*goalGroup);
		}
		s.initialized = true;
		// メニューの BGM(2026-12-08): 曲の行と、ダッキングの対象(ゴール爆発の音 = 組 goal_variant)。
		s.bgmSongId = s.bank.Find(kMenuBgmName);
		if (const std::vector<SoundId>* goalGroup = s.bank.FindGroup(kGoalVariantGroup)) {
			s.bgmDuckIds = *goalGroup;
		}
		if (s.bgmSongId == kInvalidSound) {
			LOG_WARN("Sound", "menu BGM: no '%s' row in sounds.csv (the menus stay silent)", kMenuBgmName);
		} else if (!BgmSongAvailable(s)) {
			LOG_INFO("Sound", "menu BGM: no song file for '%s' (the menus stay silent until a WAV is set in the file column)", kMenuBgmName);
		}

		// 出来事の音の規則と、車ごとのループ(3-3)。出来事の読み手を1つ足す(今までに積まれた分は読まない)。
		RegisterAllSoundRules(s.registry);
		s.loops.Init();
		s.crowd.Init();
		s.eventReader = GameEvents::AddReader();
		if (s.eventReader < 0) {
			LOG_WARN("Sound", "no free GameEvents reader: sounds for game events are not available");
		}
	}

	void Shutdown()
	{
		State& s = S();
		if (!s.initialized) return;
		s.crowd.StopAll();
		s.loops.StopAll();
		s.pool.StopAll(true);
		s.rpcLoops.clear();
		s.bgm = LoopHandle{};
		s.menuBgm = LoopHandle{};
		s.bgmSource = BgmSource::None;
		s.backend->Shutdown();
		s.backend.reset();
		s.initialized = false;
		LOG_INFO("Sound", "sound system shut down");
	}

	bool IsInitialized()
	{
		return S().initialized;
	}

	void Update(float deltaSeconds)
	{
		State& s = S();
		if (!s.initialized) return;
		const float dt = std::clamp(deltaSeconds, 0.0f, 0.1f);	// ウィンドウを掴んだときなどの長い停止を、そのまま進めない

		// 最小化・前面でないときは、既定で無音(UnfocusedVolume)。出入りは FocusFadeSeconds でなめらかに。
		HWND hwnd = Application::GetWindow();
		s.focused = hwnd && !IsIconic(hwnd) && GetForegroundWindow() == hwnd;
		const float target = s.focused ? 1.0f : SoundSettings::UnfocusedVolume();
		const float fade = SoundSettings::FocusFadeSeconds();
		const float step = fade > 1.0e-4f ? dt / fade : 1.0f;
		if (s.focusGain < target) s.focusGain = std::min(target, s.focusGain + step);
		else if (s.focusGain > target) s.focusGain = std::max(target, s.focusGain - step);

		const float master = SoundSettings::MasterVolume() * s.focusGain;
		if (master != s.lastMaster) {
			s.backend->SetMasterVolume(master);
			s.lastMaster = master;
		}
		// ポーズ: Sfxバスだけ倍率を0へ(Ui・Bgmバスは影響を受けない)。鳴っている声は止めず、無音にするだけ(解除すると続きから聞こえる)。
		{
			const float pauseTarget = s.paused ? 0.0f : 1.0f;
			const float pstep = dt / kPauseFadeSeconds;
			if (s.pauseGain < pauseTarget) s.pauseGain = std::min(pauseTarget, s.pauseGain + pstep);
			else if (s.pauseGain > pauseTarget) s.pauseGain = std::max(pauseTarget, s.pauseGain - pstep);
		}
		// ポーズ中のゴールの音(2026-11-25): Sfx バスのフェードが0になってから、ゴールの音(組 goal_variant)の声だけ止める(最大0.05秒のずれ)。
		// 戻ったら続きから鳴らす(演出の時間もポーズ中は止まるので、見た目と合う)。ポーズ中に始まったゴールの音は止めた状態で作る。ほかの音は今までどおり無音にするだけ。
		s.pool.SetPausableStartPaused(s.paused);
		if (s.paused && s.pauseGain <= 0.0f) {
			s.pool.SetPausablePaused(true);
		} else if (!s.paused) {
			s.pool.SetPausablePaused(false);
		}
		const float bus[3] = { SoundSettings::SfxVolume() * s.pauseGain, SoundSettings::UiVolume(), SoundSettings::BgmVolume() };
		for (int i = 0; i < 3; ++i) {
			if (bus[i] != s.lastBus[i]) {
				s.backend->SetBusVolume(static_cast<Bus>(i), bus[i]);
				s.lastBus[i] = bus[i];
			}
		}

		// 出来事の音: 読み手から溜まった出来事を全部取り出す。オフのときは鳴らさず捨てる(溜め込まない)。
		const bool eventSounds = SoundSettings::EventSoundsEnabled();
		// Crowd (2026-12-01): the murmur loop and the goal cheer. Before the event rules, so a goal sound started in the same frame comes after the cheer
		// (sound_last stays the goal sound), and before the car loops. Its own flag in the frame state: it keeps playing during the replay (car loops stop).
		s.crowd.Update(dt, s.frame, eventSounds);
		if (s.eventReader >= 0) {
			GameEvents::Event e;
			while (GameEvents::Pop(s.eventReader, e)) {
				++s.eventsRead;
				if (!eventSounds) {
					++s.eventsIgnored;
					continue;
				}
				const int played = s.registry.Handle(e);
				++s.eventsMatched;
				s.soundsFromEvents += static_cast<uint32_t>(played);
			}
		}
		// 車ごとのループ(エンジン・ブースト・超音速・パワースライド)。オフのときは止める。
		s.loops.Update(dt, s.frame, eventSounds);

		// メニューの BGM(2026-12-08)。流す・止めるは MenuBgmDirector が先に決めている(gameloop で Sound::Update の直前)。
		UpdateMenuBgm(s, dt);

		s.backend->SetListener(s.listener);
		s.backend->Update(dt);
		s.pool.Update(dt);
	}

	SoundId FindSound(const char* name)
	{
		State& s = S();
		return (s.initialized && name) ? s.bank.Find(name) : kInvalidSound;
	}

	bool PlayOneShot(SoundId id, const PlayParams& params)
	{
		State& s = S();
		return s.initialized && s.pool.PlayOneShot(id, params);
	}

	bool PlayOneShot(const char* name, const PlayParams& params)
	{
		State& s = S();
		if (!s.initialized || !name) return false;
		return PlayByName(s, name, params) != kInvalidSound;
	}

	LoopHandle StartLoop(SoundId id, const PlayParams& params)
	{
		State& s = S();
		return s.initialized ? s.pool.StartLoop(id, params) : LoopHandle{};
	}

	bool UpdateLoop(LoopHandle handle, const PlayParams& params)
	{
		State& s = S();
		return s.initialized && s.pool.UpdateLoop(handle, params);
	}

	void StopLoop(LoopHandle handle, float fadeSeconds)
	{
		State& s = S();
		if (s.initialized) s.pool.StopLoop(handle, fadeSeconds);
	}

	bool IsLoopActive(LoopHandle handle)
	{
		State& s = S();
		return s.initialized && s.pool.IsLoopActive(handle);
	}

	void SetFrameState(const SoundFrameState& state)
	{
		State& s = S();
		if (s.initialized) s.frame = state;
	}

	void SetPaused(bool paused)
	{
		S().paused = paused;
	}

	bool IsPaused()
	{
		return S().paused;
	}

	void ResetScene()
	{
		State& s = S();
		s.paused = false;	// アリーナを出るときはポーズも解除(Sfxバスの倍率はUpdateで1へ戻る)
		if (!s.initialized) return;
		// アリーナを出るとき: Ui バス(画面操作の音)以外の声を、短いフェードで全部止める(単発・ループ・3Dでない音も)。
		// 続けて車の状態を空にし、車のループの管理(次のフレームで作り直されないように)も止める。
		s.pool.StopAllExceptBus(Bus::Ui, kSceneExitFadeSeconds);
		s.frame = SoundFrameState{};
		s.loops.StopAll();
		s.crowd.StopAll();
		// サウンドの読み手に溜まった出来事を捨てる(古いシーンの出来事が、次のシーンで鳴らないように)。
		// 捨てるのはサウンドの読み手の分だけ。演出(読み手0番)の読む位置と統計は変えない。
		if (s.eventReader >= 0) {
			GameEvents::Event e;
			while (GameEvents::Pop(s.eventReader, e)) ++s.eventsDiscarded;
		}
	}

	int StopSoundsByName(const char* name, float fadeSeconds)
	{
		State& s = S();
		if (!s.initialized || !name) return 0;
		// 組の名前なら、組の全部の行の声を止める(2026-11-25。ゴール爆発の10行 = 組 goal_variant)。そうでなければ音の名前そのもの。
		if (const std::vector<SoundId>* group = s.bank.FindGroup(name)) {
			int n = 0;
			for (SoundId id : *group) n += s.pool.StopByName(id, fadeSeconds);
			return n;
		}
		const SoundId id = s.bank.Find(name);
		return id == kInvalidSound ? 0 : s.pool.StopByName(id, fadeSeconds);
	}

	void PlayBgm(const char* name, float fadeSeconds)
	{
		State& s = S();
		if (!s.initialized) return;
		const SoundId id = s.bank.Find(name ? name : "");
		if (id == kInvalidSound) {
			LOG_WARN("Sound", "PlayBgm: unknown sound '%s'", name ? name : "(null)");
			return;
		}
		s.pool.StopLoop(s.bgm, fadeSeconds);
		PlayParams p;
		p.fadeSeconds = fadeSeconds;
		s.bgm = s.pool.StartLoop(id, p);
	}

	void StopBgm(float fadeSeconds)
	{
		State& s = S();
		if (!s.initialized) return;
		s.pool.StopLoop(s.bgm, fadeSeconds);
		s.bgm = LoopHandle{};
	}

	// ---- メニューの BGM(2026-12-08、段階②) ----
	void StartMenuBgm(float fadeInSeconds)
	{
		StartMenuBgmAt(0.0, fadeInSeconds);
	}

	void StartMenuBgmAt(double positionSeconds, float fadeInSeconds)
	{
		State& s = S();
		s.bgmWant = true;
		s.bgmRetryTimer = 0.0f;
		if (!s.initialized) return;
		StartBgmVoice(s, DesiredBgmSource(s), fadeInSeconds, positionSeconds);
	}

	bool SeekMenuBgm(double positionSeconds, float crossfadeSeconds)
	{
		State& s = S();
		if (!s.initialized || !s.bgmWant) return false;
		// 鳴っている声を crossfadeSeconds で消しながら、新しい声を positionSeconds から crossfadeSeconds で立ち上げる(2つが重なる=クロスフェード)。
		const float fade = std::max(0.0f, crossfadeSeconds);
		StartBgmVoice(s, DesiredBgmSource(s), fade, positionSeconds, fade);
		if (!s.pool.IsLoopActive(s.menuBgm)) return false;
		++s.bgmSeeks;
		s.bgmLastSeekFade = fade;
		return true;
	}

	double MenuBgmRawPositionSeconds()
	{
		State& s = S();
		if (!s.initialized) return -1.0;
		double position = 0.0;
		float gain = 0.0f;
		if (!s.pool.PeekLoop(s.menuBgm, position, gain) || position < 0.0) return -1.0;
		return position;
	}

	uint32_t MenuBgmStartSerial() { return S().bgmStarts; }

	bool IsNullBackend()
	{
		State& s = S();
		return !s.initialized || !s.backend || s.backend->IsNull();
	}

	void StopMenuBgm(float fadeOutSeconds)
	{
		State& s = S();
		const bool wasWanted = s.bgmWant;
		s.bgmWant = false;
		if (!s.initialized) return;
		if (s.pool.IsLoopActive(s.menuBgm)) {
			s.pool.StopLoop(s.menuBgm, std::max(0.0f, fadeOutSeconds));
		}
		s.menuBgm = LoopHandle{};
		s.bgmSource = BgmSource::None;
		if (wasWanted) {
			++s.bgmStops;
			s.bgmLastFadeOut = fadeOutSeconds;
		}
	}

	bool IsMenuBgmWanted() { return S().bgmWant; }

	BgmSource MenuBgmSource()
	{
		State& s = S();
		return (s.initialized && s.pool.IsLoopActive(s.menuBgm)) ? s.bgmSource : BgmSource::None;
	}

	double MenuBgmLengthSeconds()
	{
		State& s = S();
		if (!s.initialized || !s.pool.IsLoopActive(s.menuBgm)) return 0.0;
		const SoundDef* def = s.bank.Get(BgmSoundOf(s, s.bgmSource));
		return def ? static_cast<double>(def->durationSeconds) : 0.0;
	}

	double MenuBgmPositionSeconds()
	{
		State& s = S();
		if (!s.initialized) return -1.0;
		double position = 0.0;
		float gain = 0.0f;
		if (!s.pool.PeekLoop(s.menuBgm, position, gain) || position < 0.0) return -1.0;
		const double length = MenuBgmLengthSeconds();
		return length > 1.0e-6 ? std::fmod(position, length) : position;
	}

	void SetBgmSyncTestEnabled(bool enabled) { S().bgmSyncTest = enabled; }
	bool IsBgmSyncTestEnabled() { return S().bgmSyncTest; }
	void SetMenuBgmEnabled(bool enabled) { S().bgmEnabled = enabled; }
	bool IsMenuBgmEnabled() { return S().bgmEnabled; }

	std::string DescribeBgmForRpc()
	{
		State& s = S();
		char buf[1700];
		if (!s.initialized) {
			std::snprintf(buf, sizeof(buf), "OK bgm_initialized=0 bgm_headless=%d bgm_enabled=%d bgm_sync_test=%d",
				GetAppConfig().headless ? 1 : 0, s.bgmEnabled ? 1 : 0, s.bgmSyncTest ? 1 : 0);
			return buf;
		}
		const bool active = s.pool.IsLoopActive(s.menuBgm);
		int songFading = 0, syncFading = 0;
		float songGain = 0.0f, syncGain = 0.0f;
		const int songVoices = (s.bgmSongId != kInvalidSound) ? s.pool.CountVoicesOf(s.bgmSongId, &songFading, &songGain) : 0;
		const int syncVoices = (s.bgmSyncId != kInvalidSound) ? s.pool.CountVoicesOf(s.bgmSyncId, &syncFading, &syncGain) : 0;
		double rawPos = -1.0;
		float gain = 0.0f;
		if (!s.pool.PeekLoop(s.menuBgm, rawPos, gain)) {
			gain = std::max(songGain, syncGain);	// 止めた後のフェードアウト中の声
		}
		const char* state = active ? "playing" : ((songFading + syncFading) > 0 ? "fading" : "stopped");
		const SoundDef* song = s.bank.Get(s.bgmSongId);
		const SoundDef* playing = active ? s.bank.Get(BgmSoundOf(s, s.bgmSource)) : nullptr;
		const char* playingName = !active ? "none" : (s.bgmSource == BgmSource::SyncTest ? kBgmSyncTestName : (song && !song->file.empty() ? song->file.c_str() : "?"));
		std::snprintf(buf, sizeof(buf),
			"OK bgm_initialized=1 bgm_enabled=%d bgm_want=%d bgm_sync_test=%d bgm_source=%s bgm_state=%s bgm_playing_sound=%s "
			"bgm_position=%.4f bgm_raw_position=%.4f bgm_length=%.4f bgm_file=%s bgm_song_available=%d bgm_voices=%d bgm_fading=%d bgm_gain=%.3f "
			"bgm_duck=%.3f bgm_ducking=%d bgm_priority=%d bgm_bus_volume=%.3f bgm_starts=%u bgm_stops=%u bgm_restarts=%u bgm_lost=%u "
			"bgm_last_fade_in=%.3f bgm_last_fade_out=%.3f bgm_drop=%.3f bgm_av_offset_ms=%.1f bgm_match_fade_out=%.3f bgm_return_fade_in=%.3f "
			"bgm_duck_volume=%.3f bgm_duck_release=%.3f bgm_sync_generated=%d bgm_sync_length=%.3f bgm_last_start_pos=%.4f bgm_seeks=%u bgm_last_seek_fade=%.3f bgm_null_backend=%d",
			s.bgmEnabled ? 1 : 0, s.bgmWant ? 1 : 0, s.bgmSyncTest ? 1 : 0, BgmSourceName(active ? s.bgmSource : BgmSource::None), state, playingName,
			MenuBgmPositionSeconds(), rawPos, MenuBgmLengthSeconds(), (song && !song->file.empty()) ? song->file.c_str() : "-", BgmSongAvailable(s) ? 1 : 0,
			songVoices + syncVoices, songFading + syncFading, gain,
			s.bgmDuck, s.bgmDucking ? 1 : 0, playing ? playing->priority : (song ? song->priority : 0), SoundSettings::BgmVolume(),
			s.bgmStarts, s.bgmStops, s.bgmRestarts, s.bgmLost,
			s.bgmLastFadeIn, s.bgmLastFadeOut, SoundSettings::BgmDropSeconds(), SoundSettings::BgmAvOffsetMs(), SoundSettings::BgmMatchFadeOutSeconds(), SoundSettings::BgmReturnFadeInSeconds(),
			SoundSettings::BgmDuckVolume(), SoundSettings::BgmDuckReleaseSeconds(), s.bgmSyncId != kInvalidSound ? 1 : 0, BgmSyncTestLengthSeconds(SoundSettings::BgmDropSeconds()),
			s.bgmLastStartPos, s.bgmSeeks, s.bgmLastSeekFade, s.backend->IsNull() ? 1 : 0);
		return buf;
	}

	void DrawBgmDebugUI()
	{
		State& s = S();
		if (!s.initialized) {
			ImGui::TextDisabled("Sound system is not created (headless mode).");
			return;
		}
		const SoundDef* song = s.bank.Get(s.bgmSongId);
		ImGui::Text("Song: %s", (song && !song->file.empty()) ? song->file.c_str() : "(bgm_menu has no file: the menus are silent)");
		if (song && !song->file.empty() && !BgmSongAvailable(s)) {
			ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "The song file could not be loaded (see the log). The menus are silent.");
		}
		const double pos = MenuBgmPositionSeconds();
		ImGui::Text("Playing: %s | position %.2f / %.2f s | duck %.2f%s", BgmSourceName(MenuBgmSource()), pos < 0.0 ? 0.0 : pos, MenuBgmLengthSeconds(), s.bgmDuck, s.bgmDucking ? " (ducking)" : "");
		ImGui::Text("Wanted by the scene: %s | starts %u, stops %u, restarts %u", s.bgmWant ? "yes" : "no", s.bgmStarts, s.bgmStops, s.bgmRestarts);
		ImGui::Checkbox("Sync test tone (bgm_sync_test, not saved)", &s.bgmSyncTest);
		ImGui::TextDisabled("Clicks every 1 s, a high click every 4 s, a held tone from DropSeconds. Plays instead of the song while checked.");
		ImGui::Checkbox("BGM enabled (not saved)", &s.bgmEnabled);
		if (s.bgmWant && ImGui::Button("Restart from the head")) {
			StartBgmVoice(s, DesiredBgmSource(s), 0.0f);
		}
	}

	namespace {
		int g_uiRequests[3] = {};	// 画面操作の音を鳴らそうとした回数(種類ごと。検証用。ヘッドレスでも数える)
	}

	int UiRequestCount(UiSound sound)
	{
		const int i = static_cast<int>(sound);
		return (i >= 0 && i < 3) ? g_uiRequests[i] : 0;
	}

	void PlayUi(UiSound sound)
	{
		if (!SoundSettings::EventSoundsEnabled()) return;	// 画面操作の音も、出来事の音と同じ切り替え(既定はオン)
		const int i = static_cast<int>(sound);
		if (i >= 0 && i < 3) ++g_uiRequests[i];
		PlayOneShot(UiSoundName(sound));
	}

	void SetListenerFromScene(const Vector3& cameraPosition, const Vector3& cameraFront, const Vector3& cameraUp, const Vector3& carPosition)
	{
		State& s = S();
		if (!s.initialized) return;
		s.listener = Orthonormalize(SoundSettings::ListenerAtCar() ? carPosition : cameraPosition, cameraFront, cameraUp);
	}

	void DrawTuningUI()
	{
		SoundSettings::DrawTuningUI();
	}

	std::string DescribeStateForRpc()
	{
		State& s = S();
		char buf[1400];
		if (!s.initialized) {
			// 保存項目はヘッドレスでも読む(SoundSettings::LoadSaved)ので、ブーストパッドの音の倍率だけはここでも返す(settings_save.ps1 の確認用。2026-11-28)。
			std::snprintf(buf, sizeof(buf), "OK sound_initialized=0 sound_headless=%d sound_pad_bot_volume=%.3f sound_pad_bot_volume_saved=%.3f sound_pad_bot_volume_override=%.3f",
				GetAppConfig().headless ? 1 : 0, SoundSettings::BoostPickupBotVolume(), SoundSettings::BoostPickupBotVolumeSaved(), SoundSettings::BoostPickupBotVolumeOverride());
			return buf;
		}
		const VoicePool::Stats& st = s.pool.GetStats();
		const SoundBank::LoadReport& rep = s.bank.GetReport();
		const SoundDef* last = s.bank.Get(st.lastSound);
		std::snprintf(buf, sizeof(buf),
			"OK sound_initialized=1 sound_backend=%s sound_nosound_flag=%d sound_fallback=%d sound_fallback_reason=%s "
			"sound_device_channels=%d sound_device_rate=%d sound_sounds=%d sound_from_files=%d sound_placeholders=%d sound_failed=%d "
			"sound_oneshot=%d sound_loops=%d sound_fading=%d sound_played=%u sound_rejected_interval=%u sound_rejected_priority=%u sound_rejected_nosound=%u sound_stolen=%u "
			"sound_last=%s sound_master=%.3f sound_sfx=%.3f sound_ui=%.3f sound_bgm=%.3f sound_focus_gain=%.3f sound_foreground=%d "
			"sound_listener=%.2f,%.2f,%.2f sound_listener_front=%.3f,%.3f,%.3f sound_listener_up=%.3f,%.3f,%.3f sound_event_sounds=%d sound_paused=%d sound_pause_gain=%.3f",
			s.backend->Name(), s.noSoundFlag ? 1 : 0, s.fallback ? 1 : 0, s.fallback ? Sanitize(s.fallbackReason).c_str() : "none",
			s.backend->DeviceChannels(), s.backend->DeviceSampleRate(), rep.total, rep.fromFile, rep.placeholders, rep.failed,
			st.activeOneShot, st.activeLoop, st.fading, st.played, st.rejectedInterval, st.rejectedPriority, st.rejectedNoSound, st.stolen,
			last ? last->name.c_str() : "none", SoundSettings::MasterVolume(), SoundSettings::SfxVolume(), SoundSettings::UiVolume(), SoundSettings::BgmVolume(),
			s.focusGain, s.focused ? 1 : 0,
			s.listener.position.x, s.listener.position.y, s.listener.position.z,
			s.listener.front.x, s.listener.front.y, s.listener.front.z, s.listener.up.x, s.listener.up.y, s.listener.up.z,
			SoundSettings::EventSoundsEnabled() ? 1 : 0, s.paused ? 1 : 0, s.pauseGain);
		std::string text = buf;

		// 出来事の音と車ごとのループ(3-3)。sound_loops_carN は4桁(エンジン・ブースト・超音速・パワースライドの順で、鳴っていれば1)。
		const GameEvents::ReaderStats rs = s.eventReader >= 0 ? GameEvents::GetReaderStats(s.eventReader) : GameEvents::ReaderStats{};
		char extra[900];
		std::snprintf(extra, sizeof(extra),
			" sound_rules=%d sound_events_read=%u sound_events_ignored=%u sound_events_matched=%u sound_sounds_from_events=%u sound_event_pending=%u sound_event_dropped=%u "
			"sound_car_loops=%d sound_frame_active=%d sound_ss_gate0=%d sound_ss_gate1=%d sound_loops_car0=%d%d%d%d sound_loops_car1=%d%d%d%d "
			"sound_groups=%d sound_last_pitch=%.4f sound_last_volume=%.4f sound_last_priority=%d sound_boost_starts=%u sound_boost_start_last=%d sound_ss_starts=%u sound_ss_start_last=%d sound_events_discarded=%u",
			s.registry.Count(), s.eventsRead, s.eventsIgnored, s.eventsMatched, s.soundsFromEvents, rs.pending, rs.dropped,
			s.loops.ActiveLoops(), s.frame.active ? 1 : 0, s.loops.SupersonicGate(0) ? 1 : 0, s.loops.SupersonicGate(1) ? 1 : 0,
			s.loops.LoopActive(0, CarLoopController::Engine) ? 1 : 0, s.loops.LoopActive(0, CarLoopController::Boost) ? 1 : 0,
			s.loops.LoopActive(0, CarLoopController::Supersonic) ? 1 : 0, s.loops.LoopActive(0, CarLoopController::Powerslide) ? 1 : 0,
			s.loops.LoopActive(1, CarLoopController::Engine) ? 1 : 0, s.loops.LoopActive(1, CarLoopController::Boost) ? 1 : 0,
			s.loops.LoopActive(1, CarLoopController::Supersonic) ? 1 : 0, s.loops.LoopActive(1, CarLoopController::Powerslide) ? 1 : 0,
			s.bank.GroupCount(), st.lastPitch, st.lastVolume, st.lastPriority, s.loops.BoostStarts(), s.loops.LastBoostStartSlot(), s.loops.SupersonicStarts(), s.loops.LastSupersonicStartSlot(), s.eventsDiscarded);
		text += extra;
		{
			char crowdBuf[320];
			std::snprintf(crowdBuf, sizeof(crowdBuf), " sound_crowd_active=%d sound_crowd_excitement=%.3f sound_crowd_loop=%d sound_crowd_gain=%.3f sound_crowd_starts=%u sound_crowd_serial=%u sound_crowd_cheers=%u sound_crowd_cheer_skipped=%u sound_crowd_cheer_volume=%.3f",
				s.frame.crowdActive ? 1 : 0, s.frame.crowdExcitement, s.crowd.LoopActive() ? 1 : 0, s.crowd.Gain(), s.crowd.Starts(),
				s.frame.crowdCheerSerial, s.crowd.Cheers(), s.crowd.CheerSkipped(), s.crowd.LastCheerVolume());
			text += crowdBuf;
		}
		// 今鳴っている声の一覧(音の名前:バス:L/S:3D/2D[:F][:P])。検証用。:P はポーズ中に一時停止しているゴールの音。
		text += " sound_voice_list=" + s.pool.DescribeVoices();
		// ゴールの音(組 goal_variant)の最初の声: 名前・再生位置[秒]・一時停止中か(2026-11-25。ポーズで止まり、戻ると続きから鳴ることの検証用)。
		{
			std::string goalName;
			double goalPos = -1.0;
			bool goalPaused = false;
			const bool has = s.pool.PeekPausableVoice(goalName, goalPos, goalPaused);
			char goalBuf[160];
			std::snprintf(goalBuf, sizeof(goalBuf), " sound_goal_voice=%s sound_goal_pos=%.4f sound_goal_paused=%d", has ? goalName.c_str() : "none", has ? goalPos : -1.0, goalPaused ? 1 : 0);
			text += goalBuf;
		}
		// 規則で最後に鳴らした音の名前と音量(揺れの前)と、ブーストパッドの音の自分以外の倍率(2026-11-28。検証用)。
		// pad_bot_volume=実際に使う値、_saved=Sound.ini の保存値(Tune::)、_override=SET_SOUND pad_bot_volume= の一時の値(負=無し)。
		{
			const char* lastRule = SoundRegistry::LastRuleSound();
			char ruleBuf[256];
			std::snprintf(ruleBuf, sizeof(ruleBuf), " sound_last_rule_sound=%s sound_last_rule_volume=%.4f sound_pad_bot_volume=%.3f sound_pad_bot_volume_saved=%.3f sound_pad_bot_volume_override=%.3f",
				(lastRule && *lastRule) ? lastRule : "none", SoundRegistry::LastRuleVolume(),
				SoundSettings::BoostPickupBotVolume(), SoundSettings::BoostPickupBotVolumeSaved(), SoundSettings::BoostPickupBotVolumeOverride());
			text += ruleBuf;
		}
		return text;
	}

	std::string RpcPlay(const std::string& name, bool hasPosition, float x, float y, float z, float volume, float pitch, float strength, bool stop)
	{
		State& s = S();
		if (!s.initialized) return "ERR sound_not_initialized";

		// 変化版の組の名前なら、規則と同じ選び方・揺れで鳴らす(どの音が選ばれたかは GET_SOUND の sound_last)。
		if (!stop && s.bank.FindGroup(name)) {
			PlayParams gp;
			gp.hasPosition = hasPosition;
			gp.position = Vector3(x, y, z);
			gp.volume = std::max(0.0f, volume);
			if (strength >= 0.0f) gp.volume *= 0.25f + 0.75f * std::min(strength / 20.0f, 1.0f);
			gp.pitch = pitch;
			const SoundId chosen = PlayByName(s, name, gp);
			const SoundDef* cd = s.bank.Get(chosen);
			if (!cd) return "ERR not_played name=" + name + " (rejected by min_interval / priority / voice limits, or the sound cannot play)";
			return "OK played name=" + name + " variant=" + cd->name;
		}

		const SoundId id = s.bank.Find(name);
		const SoundDef* def = s.bank.Get(id);
		if (!def) return "ERR unknown_sound name=" + name;

		if (stop) {
			auto it = s.rpcLoops.find(name);
			if (it == s.rpcLoops.end() || !s.pool.IsLoopActive(it->second)) return "ERR no_such_loop name=" + name;
			s.pool.StopLoop(it->second);
			s.rpcLoops.erase(it);
			return "OK stopped name=" + name;
		}

		PlayParams p;
		p.hasPosition = hasPosition;
		p.position = Vector3(x, y, z);
		p.volume = std::max(0.0f, volume);
		if (strength >= 0.0f) {
			p.volume *= 0.25f + 0.75f * std::min(strength / 20.0f, 1.0f);	// 仮の規則(3-3で音ごとの規則に置き換える)
		}
		p.pitch = pitch;

		if (def->loop) {
			auto it = s.rpcLoops.find(name);
			if (it != s.rpcLoops.end()) {
				s.pool.StopLoop(it->second);
				s.rpcLoops.erase(it);
			}
			const LoopHandle h = s.pool.StartLoop(id, p);
			if (!h.IsValid()) return "ERR not_played name=" + name;
			s.rpcLoops[name] = h;
			return "OK loop_started name=" + name;
		}
		if (!s.pool.PlayOneShot(id, p)) return "ERR not_played name=" + name + " (rejected by min_interval / priority / voice limits, or the sound cannot play)";
		return "OK played name=" + name;
	}

	// ---------------------------------------------------------------------------------------------
	// 確認用パネル(Debugビルドの「Sound」ヘッダー→「Test」)。保存しない値だけ。
	// ---------------------------------------------------------------------------------------------
	void DrawTestUI()
	{
		State& s = S();
		if (!ImGui::TreeNode("Test (not saved)")) return;

		if (!s.initialized) {
			ImGui::TextDisabled("Sound system is not created (headless mode).");
			ImGui::TreePop();
			return;
		}

		// --- 状態 ---
		ImGui::Text("Backend: %s%s", s.backend->Name(), s.noSoundFlag ? "  (--nosound)" : "");
		if (s.fallback) {
			ImGui::TextColored(ImVec4(1.0f, 0.6f, 0.2f, 1.0f), "Fallback to null backend: %s", s.fallbackReason.c_str());
		}
		if (!s.backend->IsNull()) {
			ImGui::Text("Device: %d channels, %d Hz", s.backend->DeviceChannels(), s.backend->DeviceSampleRate());
		}
		const SoundBank::LoadReport& rep = s.bank.GetReport();
		const VoicePool::Stats& st = s.pool.GetStats();
		ImGui::Text("Sounds: %d (files %d, placeholder tones %d, failed %d)%s", rep.total, rep.fromFile, rep.placeholders, rep.failed, rep.catalogMissing ? "  [sounds.csv not found]" : "");
		ImGui::Text("Voices: one-shot %d, loop %d, fading %d | played %u, stolen %u, rejected: interval %u / priority %u", st.activeOneShot, st.activeLoop, st.fading, st.played, st.stolen, st.rejectedInterval, st.rejectedPriority);
		ImGui::Text("Window: %s | focus gain %.2f", s.focused ? "foreground" : "not foreground (silent by default)", s.focusGain);
		const SoundDef* last = s.bank.Get(st.lastSound);
		ImGui::Text("Last sound: %s", last ? last->name.c_str() : "(none)");
		ImGui::Text("Event sounds: %s | events read %u (ignored while OFF %u), sounds started by rules %u | car loops playing %d",
			SoundSettings::EventSoundsEnabled() ? "ON" : "OFF (Volume/EventSoundsEnabled)", s.eventsRead, s.eventsIgnored, s.soundsFromEvents, s.loops.ActiveLoops());
		ImGui::Text("Listener: (%.1f, %.1f, %.1f)  front (%.2f, %.2f, %.2f)", s.listener.position.x, s.listener.position.y, s.listener.position.z, s.listener.front.x, s.listener.front.y, s.listener.front.z);
		ImGui::Separator();

		// --- 音の選択 ---
		static int selected = 0;
		static float relRight = 0.0f, relUp = 0.0f, relFront = 10.0f;
		static float testVolume = 1.0f, testPitch = 1.0f;
		static LoopHandle testLoop;
		selected = std::clamp(selected, 0, std::max(0, s.bank.Count() - 1));
		const SoundDef* cur = s.bank.Get(selected);
		if (ImGui::BeginCombo("Sound", cur ? cur->name.c_str() : "(none)")) {
			for (int i = 0; i < s.bank.Count(); ++i) {
				const SoundDef* d = s.bank.Get(i);
				char label[160];
				std::snprintf(label, sizeof(label), "%s  [%s%s%s%s]", d->name.c_str(), BusName(d->bus), d->loop ? ", loop" : "", d->spatial ? ", 3D" : "", d->placeholder ? ", placeholder" : "");
				if (ImGui::Selectable(label, i == selected)) selected = i;
			}
			ImGui::EndCombo();
		}
		if (!cur) {
			ImGui::TreePop();
			return;
		}
		ImGui::TextDisabled("%s | %.2f s | %s | priority %d | max voices %d | min interval %.2f s | distance %.0f..%.0f m",
			cur->placeholder ? "placeholder tone" : "file", cur->durationSeconds, cur->spatial ? "3D (mono)" : "2D", cur->priority, cur->maxVoices, cur->minIntervalSeconds, cur->minDistance, cur->maxDistance);

		// --- 音量の補正(確認用。保存しない。ゲーム中に鳴る同じ音にも効く。再起動で元に戻る) ---
		{
			static SoundId trimFor = kInvalidSound;
			static float trimDb = 0.0f;
			static bool trimGroup = true;
			if (trimFor != selected) {
				trimFor = selected;
				trimDb = (cur->csvVolume > 1.0e-6f && cur->volume > 1.0e-6f) ? 20.0f * std::log10(cur->volume / cur->csvVolume) : 0.0f;
			}
			const std::vector<SoundId>* group = cur->group.empty() ? nullptr : s.bank.FindGroup(cur->group);
			if (group) ImGui::Checkbox("Apply the trim to the whole group", &trimGroup);
			bool changed = ImGui::SliderFloat("Volume trim [dB]", &trimDb, -24.0f, 12.0f);
			ImGui::SameLine();
			if (ImGui::Button("Reset trim")) { trimDb = 0.0f; changed = true; }
			if (changed) {
				const float factor = std::pow(10.0f, trimDb / 20.0f);
				if (group && trimGroup) {
					for (SoundId member : *group) {
						const SoundDef* md = s.bank.Get(member);
						if (md) s.bank.SetVolume(member, md->csvVolume * factor);
					}
				} else {
					s.bank.SetVolume(selected, cur->csvVolume * factor);
				}
			}
			ImGui::TextDisabled("volume column in sounds.csv: %.3f  ->  with the trim: %.3f  (copy this value into sounds.csv%s)",
				cur->csvVolume, cur->volume, (group && trimGroup) ? " for every sound of the group, each scaled the same way" : "");
		}

		// --- 位置(聞き手からの相対。聞き手の右・上・前の向き) ---
		ImGui::SliderFloat("Right (x) [m]", &relRight, -40.0f, 40.0f);
		ImGui::SliderFloat("Up (y) [m]", &relUp, -20.0f, 20.0f);
		ImGui::SliderFloat("Front (z) [m]", &relFront, -40.0f, 40.0f);
		ImGui::SliderFloat("Volume (x)", &testVolume, 0.0f, 1.5f);
		ImGui::SliderFloat("Pitch (ratio)", &testPitch, 0.5f, 2.0f);
		if (ImGui::Button("Left")) { relRight = -10.0f; relUp = 0.0f; relFront = 0.0f; }
		ImGui::SameLine();
		if (ImGui::Button("Right")) { relRight = 10.0f; relUp = 0.0f; relFront = 0.0f; }
		ImGui::SameLine();
		if (ImGui::Button("Front")) { relRight = 0.0f; relUp = 0.0f; relFront = 10.0f; }
		ImGui::SameLine();
		if (ImGui::Button("Behind")) { relRight = 0.0f; relUp = 0.0f; relFront = -10.0f; }
		ImGui::SameLine();
		if (ImGui::Button("Above")) { relRight = 0.0f; relUp = 10.0f; relFront = 0.0f; }
		ImGui::SameLine();
		if (ImGui::Button("Center (0,0,0)")) { relRight = 0.0f; relUp = 0.0f; relFront = 0.0f; }

		PlayParams p;
		p.hasPosition = true;
		p.position = RelativeToWorld(s.listener, relRight, relUp, relFront);
		p.volume = testVolume;
		p.pitch = testPitch;

		// ループは鳴っている間、毎フレームスライダーの値を反映する(聞き手からの相対位置のまま付いてくる)。
		if (testLoop.IsValid()) {
			if (!s.pool.UpdateLoop(testLoop, p)) testLoop = LoopHandle{};
		}

		if (!cur->loop) {
			if (ImGui::Button("Play one-shot at position")) PlayOneShot(selected, p);
			ImGui::SameLine();
			PlayParams p2d = p;
			p2d.hasPosition = false;
			if (ImGui::Button("Play one-shot (no position)")) PlayOneShot(selected, p2d);
		} else {
			if (ImGui::Button("Start loop")) {
				if (testLoop.IsValid()) StopLoop(testLoop);
				testLoop = StartLoop(selected, p);
			}
			ImGui::SameLine();
			if (ImGui::Button("Stop loop (fade out)")) {
				StopLoop(testLoop);
				testLoop = LoopHandle{};
			}
			ImGui::TextDisabled("Loop: %s. It keeps its position relative to the listener; sliders apply while it plays.", testLoop.IsValid() ? "playing" : "stopped");
		}

		ImGui::Separator();
		if (ImGui::Button("Start BGM (bgm_test)")) PlayBgm("bgm_test", 1.0f);
		ImGui::SameLine();
		if (ImGui::Button("Stop BGM")) StopBgm(1.0f);
		ImGui::SameLine();
		if (ImGui::Button("Stop all sounds")) {
			s.pool.StopAll(false);
			testLoop = LoopHandle{};
			s.bgm = LoopHandle{};
			s.rpcLoops.clear();
		}
		ImGui::TextDisabled("Nothing in this Test tree is saved. Do not press the Save button for checks (it only writes the Volume / Voices / ... items).");
		ImGui::TreePop();
	}

} // namespace Sound
