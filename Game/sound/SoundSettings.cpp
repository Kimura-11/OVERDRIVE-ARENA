#include "SoundSettings.h"
#include "../system/TuningStore.h"
#include <algorithm>

namespace {
	// 保存する値(既定値は SoundSettings.h の表のとおり)。
	float s_master = 0.8f, s_sfx = 1.0f, s_ui = 1.0f, s_bgm = 0.6f;
	bool s_eventSounds = true;		// 出来事・車のループ・画面操作に音を鳴らすか(既定はON。3-4で本物のWAVを入れたため。3-3〜3-4の途中まではOFFだった)
	int s_maxOneShot = SoundSettings::kPoolOneShotCapacity;
	int s_maxLoop = SoundSettings::kPoolLoopCapacity;
	float s_loopFade = 0.04f, s_focusFade = 0.15f, s_unfocused = 0.0f;
	bool s_listenerAtCar = true;
	float s_distanceScale = 1.0f;
	float s_enginePitchMin = 0.6f, s_enginePitchMax = 1.8f, s_engineVolIdle = 0.25f, s_engineVolMax = 0.8f, s_engineSpeedMax = 23.0f, s_engineSmoothing = 12.0f;
	float s_bounceMinApproach = 1.5f, s_bounceCooldown = 0.10f;
	float s_hitSoftMax = 6.0f, s_hitHardMin = 16.0f;	// ボールに触れた音の強さ(相対速度[m/s])の分け目(3-4)
	float s_carHitHardMin = 8.0f;					// 車の衝突の音の強さ(接近の速さ[m/s])の分け目。未満=弱、以上=強(4回目)
	float s_boostPickupBotVolume = 0.6f;			// ブーストパッドを取った音の、自分の車以外の倍率(2026-11-28。0=鳴らさない)
	float s_boostPickupBotVolumeOverride = -1.0f;	// RPC SET_SOUND pad_bot_volume= の一時の値(保存しない。負=使わない)
	float s_crowdLoopIdle = 0.3f;					// crowd murmur loop: gain at excitement 0 (2026-12-01)
	float s_crowdLoopExcited = 1.0f;				// crowd murmur loop: gain at excitement 1
	// ゴールの枠に当たった判定(2026-12-01。gameplay/GoalPostHit。ArenaScene が毎回読む)と、鳴らし方
	float s_goalPostMinApproach = 3.0f;				// 接近の速さの下限[m/s]
	float s_goalPostCooldown = 0.25f;				// 同じ相手・同じゴールで続けて出さない間隔[s]
	float s_goalPostMargin = 0.15f;					// 判定の範囲 = 帯の幅 + この余裕[m]
	bool s_goalPostReplacesBounce = true;			// ポストに当たった跳ね返りでは ball_bounce を鳴らさない(カーンだけ)。オフなら重ねる
	float s_goalPostCarVolume = 0.0f;				// 車がポストに当たったときのカーンの音量の倍率(既定0=鳴らさない)
	// menu BGM (2026-12-08, stage 2. Bgm tree). DropSeconds / AvOffsetMs are used from stage 3.
	float s_bgmDropSeconds = 6.41f;				// start of the chorus [s] (2026-12-09: gravity_drop_menu.wav, the drop is 6.41 s after the head)
	float s_bgmAvOffsetMs = 0.0f;				// sound vs picture offset [ms]
	float s_bgmMatchFadeOut = 0.6f;				// fade-out when a match is entered (from the decision = the loading screen)
	float s_bgmReturnFadeIn = 1.0f;				// fade-in from the head of the song when coming back from a match
	float s_bgmDuckVolume = 0.35f;				// BGM gain while the goal explosion preview sound plays
	float s_bgmDuckRelease = 0.5f;				// seconds to come back from the ducked gain
}

namespace SoundSettings {

	void DrawTuningUI()
	{
		// ラベル(=保存キー)とツリー名は変えないこと。ASCIIだけ。
		if (Tune::TreeNode("Volume")) {
			Tune::SliderFloat("MasterVolume", &s_master, 0.0f, 1.0f);
			Tune::SliderFloat("SfxVolume", &s_sfx, 0.0f, 1.0f);
			Tune::SliderFloat("UiVolume", &s_ui, 0.0f, 1.0f);
			Tune::SliderFloat("BgmVolume", &s_bgm, 0.0f, 1.0f);
			Tune::Checkbox("EventSoundsEnabled", &s_eventSounds);
			Tune::TextDisabled("EventSoundsEnabled: ON = sounds for game events, per-car loops (engine / boost / supersonic / powerslide) and UI sounds (ON by default; OFF = silent except the Test tree)");
			Tune::TreePop();
		}
		if (Tune::TreeNode("Voices")) {
			Tune::SliderInt("MaxOneShotVoices", &s_maxOneShot, 1, kPoolOneShotCapacity);
			Tune::SliderInt("MaxLoopVoices", &s_maxLoop, 1, kPoolLoopCapacity);
			Tune::TreePop();
		}
		if (Tune::TreeNode("Fade")) {
			Tune::SliderFloat("LoopFadeSeconds", &s_loopFade, 0.0f, 0.5f);
			Tune::SliderFloat("FocusFadeSeconds", &s_focusFade, 0.0f, 1.0f);
			Tune::TreePop();
		}
		if (Tune::TreeNode("Focus")) {
			Tune::SliderFloat("UnfocusedVolume", &s_unfocused, 0.0f, 1.0f);
			Tune::TextDisabled("UnfocusedVolume: volume factor while minimized / not the foreground window (0 = silent)");
			Tune::TreePop();
		}
		if (Tune::TreeNode("Listener")) {
			Tune::Checkbox("ListenerAtCar", &s_listenerAtCar);
			Tune::SliderFloat("DistanceScale", &s_distanceScale, 0.1f, 10.0f);
			Tune::TextDisabled("ListenerAtCar: ON = listener at your car, OFF = at the camera (direction always follows the camera)");
			Tune::TextDisabled("DistanceScale: bigger = 3D sounds are heard from farther away");
			Tune::TreePop();
		}
		if (Tune::TreeNode("Engine")) {
			Tune::SliderFloat("EnginePitchMin", &s_enginePitchMin, 0.5f, 2.0f);
			Tune::SliderFloat("EnginePitchMax", &s_enginePitchMax, 0.5f, 2.0f);
			Tune::SliderFloat("EngineVolumeIdle", &s_engineVolIdle, 0.0f, 1.0f);
			Tune::SliderFloat("EngineVolumeMax", &s_engineVolMax, 0.0f, 1.0f);
			Tune::SliderFloat("EngineSpeedMax", &s_engineSpeedMax, 5.0f, 40.0f);
			Tune::SliderFloat("EngineSmoothing", &s_engineSmoothing, 1.0f, 40.0f);
			Tune::TreePop();
		}
		if (Tune::TreeNode("Detection")) {
			Tune::SliderFloat("BallBounceMinApproach", &s_bounceMinApproach, 0.5f, 5.0f);
			Tune::SliderFloat("BallBounceCooldown", &s_bounceCooldown, 0.0f, 0.5f);
			Tune::SliderFloat("GoalPostMinApproach", &s_goalPostMinApproach, 1.5f, 15.0f);
			Tune::SliderFloat("GoalPostCooldown", &s_goalPostCooldown, 0.0f, 1.0f);
			Tune::SliderFloat("GoalPostMargin", &s_goalPostMargin, 0.0f, 1.0f);
			Tune::TextDisabled("Goal frame hit (GoalPostHit): contact within band width + GoalPostMargin [m] of the goal-mouth edge, not floor-like, approach >= GoalPostMinApproach [m/s] (also limited by BallBounceMinApproach)");
			Tune::TreePop();
		}
		if (Tune::TreeNode("Mapping")) {
			Tune::SliderFloat("HitSoftMax", &s_hitSoftMax, 1.0f, 15.0f);
			Tune::SliderFloat("HitHardMin", &s_hitHardMin, 5.0f, 30.0f);
			Tune::TextDisabled("Ball-hit sound set by relative speed [m/s]: below HitSoftMax = soft, from HitHardMin = hard, in between = medium");
			Tune::SliderFloat("CarHitHardMin", &s_carHitHardMin, 3.0f, 30.0f);
			Tune::TextDisabled("Car-impact sound set by approach speed [m/s]: below CarHitHardMin = soft, from CarHitHardMin = hard (car-vs-car is almost always hard)");
			Tune::SliderFloat("BoostPickupBotVolume", &s_boostPickupBotVolume, 0.0f, 1.0f);
			Tune::TextDisabled("Boost pad pickup sound of cars other than the local car (the followed bot when spectating): volume multiplier, 0 = silent");
			Tune::Checkbox("GoalPostReplacesBounce", &s_goalPostReplacesBounce);
			Tune::SliderFloat("GoalPostCarVolume", &s_goalPostCarVolume, 0.0f, 1.0f);
			Tune::TextDisabled("Goal frame clang (ball_post): on = the ball bounce sound is not played for a goal frame hit; off = both. GoalPostCarVolume: clang when a car hits the frame, 0 = silent");
			Tune::TreePop();
		}
		if (Tune::TreeNode("Crowd")) {
			Tune::SliderFloat("CrowdLoopIdle", &s_crowdLoopIdle, 0.0f, 1.0f);
			Tune::SliderFloat("CrowdLoopExcited", &s_crowdLoopExcited, 0.0f, 2.0f);
			Tune::TextDisabled("Crowd murmur loop (crowd_ambience_loop): gain = CrowdLoopIdle at excitement 0, CrowdLoopExcited at 1 (the crowd's most excited group)");
			Tune::TreePop();
		}
		DrawBgmTuningUI();
	}

	void DrawBgmTuningUI()
	{
		// Labels (= saved keys) and the tree name must not change. ASCII only.
		if (Tune::TreeNode("Bgm")) {
			Tune::SliderFloat("DropSeconds", &s_bgmDropSeconds, 0.0f, 120.0f);
			Tune::SliderFloat("AvOffsetMs", &s_bgmAvOffsetMs, -300.0f, 300.0f);
			Tune::SliderFloat("MatchFadeOutSeconds", &s_bgmMatchFadeOut, 0.0f, 3.0f);
			Tune::SliderFloat("ReturnFadeInSeconds", &s_bgmReturnFadeIn, 0.0f, 5.0f);
			Tune::SliderFloat("DuckVolume", &s_bgmDuckVolume, 0.0f, 1.0f);
			Tune::SliderFloat("DuckReleaseSeconds", &s_bgmDuckRelease, 0.0f, 3.0f);
			Tune::TextDisabled("Menu BGM (bgm_menu): DropSeconds = start of the chorus in the song, AvOffsetMs = sound vs picture offset (both used from stage 3). MatchFadeOutSeconds: fade-out when a match is entered. ReturnFadeInSeconds: fade-in from the head of the song after a match. DuckVolume / DuckReleaseSeconds: gain while the goal explosion preview sound plays, and the time to come back.");
			Tune::TreePop();
		}
	}

	namespace {
		bool s_loadedFromFile = false;
		float* VolumePtr(Volume which)
		{
			switch (which) {
			case Volume::Master: return &s_master;
			case Volume::Bgm: return &s_bgm;
			case Volume::Sfx: return &s_sfx;
			default: return &s_ui;
			}
		}
	}

	void LoadSaved()
	{
		s_loadedFromFile = true;
		Tune::LoadGroup("Sound", []() { DrawTuningUI(); });
	}

	void EnsureLoaded()
	{
		if (!s_loadedFromFile) {
			LoadSaved();
		}
	}

	bool Save()
	{
		EnsureLoaded();
		return Tune::SaveGroup("Sound", []() { DrawTuningUI(); });
	}

	float GetVolume(Volume which)
	{
		return std::clamp(*VolumePtr(which), 0.0f, 1.0f);
	}

	void SetVolume(Volume which, float value)
	{
		EnsureLoaded();
		*VolumePtr(which) = std::clamp(value, 0.0f, 1.0f);
	}

	float DefaultVolume(Volume which)
	{
		switch (which) {
		case Volume::Master: return 0.8f;
		case Volume::Bgm: return 0.6f;
		default: return 1.0f;
		}
	}

	float MasterVolume() { return std::clamp(s_master, 0.0f, 1.0f); }
	float SfxVolume() { return std::clamp(s_sfx, 0.0f, 1.0f); }
	float UiVolume() { return std::clamp(s_ui, 0.0f, 1.0f); }
	float BgmVolume() { return std::clamp(s_bgm, 0.0f, 1.0f); }
	bool EventSoundsEnabled() { return s_eventSounds; }
	void SetEventSoundsEnabled(bool enabled) { s_eventSounds = enabled; }

	int MaxOneShotVoices() { return std::clamp(s_maxOneShot, 1, kPoolOneShotCapacity); }
	int MaxLoopVoices() { return std::clamp(s_maxLoop, 1, kPoolLoopCapacity); }

	float LoopFadeSeconds() { return std::clamp(s_loopFade, 0.0f, 0.5f); }
	float FocusFadeSeconds() { return std::clamp(s_focusFade, 0.0f, 1.0f); }
	float UnfocusedVolume() { return std::clamp(s_unfocused, 0.0f, 1.0f); }

	bool ListenerAtCar() { return s_listenerAtCar; }
	float DistanceScale() { return std::clamp(s_distanceScale, 0.1f, 10.0f); }

	float EnginePitchMin() { return std::clamp(s_enginePitchMin, 0.5f, 2.0f); }
	float EnginePitchMax() { return std::clamp(s_enginePitchMax, 0.5f, 2.0f); }
	float EngineVolumeIdle() { return std::clamp(s_engineVolIdle, 0.0f, 1.0f); }
	float EngineVolumeMax() { return std::clamp(s_engineVolMax, 0.0f, 1.0f); }
	float EngineSpeedMax() { return std::clamp(s_engineSpeedMax, 5.0f, 40.0f); }
	float EngineSmoothing() { return std::clamp(s_engineSmoothing, 1.0f, 40.0f); }

	float BallBounceMinApproach() { return std::clamp(s_bounceMinApproach, 0.5f, 5.0f); }
	float BallBounceCooldown() { return std::clamp(s_bounceCooldown, 0.0f, 0.5f); }

	float HitSoftMax() { return std::clamp(s_hitSoftMax, 1.0f, 15.0f); }
	float HitHardMin() { return std::max(std::clamp(s_hitHardMin, 5.0f, 30.0f), HitSoftMax()); }
	float CarHitHardMin() { return std::clamp(s_carHitHardMin, 3.0f, 30.0f); }

	float BoostPickupBotVolume()
	{
		const float v = (s_boostPickupBotVolumeOverride >= 0.0f) ? s_boostPickupBotVolumeOverride : s_boostPickupBotVolume;
		return std::clamp(v, 0.0f, 1.0f);
	}
	float BoostPickupBotVolumeSaved() { return std::clamp(s_boostPickupBotVolume, 0.0f, 1.0f); }
	void SetBoostPickupBotVolumeOverride(float value) { s_boostPickupBotVolumeOverride = (value >= 0.0f) ? std::clamp(value, 0.0f, 1.0f) : -1.0f; }
	float BoostPickupBotVolumeOverride() { return s_boostPickupBotVolumeOverride; }
	float CrowdLoopIdle() { return std::clamp(s_crowdLoopIdle, 0.0f, 1.0f); }
	float CrowdLoopExcited() { return std::clamp(s_crowdLoopExcited, 0.0f, 2.0f); }
	float GoalPostMinApproach() { return std::clamp(s_goalPostMinApproach, 1.5f, 15.0f); }
	float GoalPostCooldown() { return std::clamp(s_goalPostCooldown, 0.0f, 1.0f); }
	float GoalPostMargin() { return std::clamp(s_goalPostMargin, 0.0f, 1.0f); }
	bool GoalPostReplacesBounce() { return s_goalPostReplacesBounce; }
	float GoalPostCarVolume() { return std::clamp(s_goalPostCarVolume, 0.0f, 1.0f); }
	float BgmDropSeconds() { return std::clamp(s_bgmDropSeconds, 0.0f, 120.0f); }
	float BgmAvOffsetMs() { return std::clamp(s_bgmAvOffsetMs, -300.0f, 300.0f); }
	float BgmMatchFadeOutSeconds() { return std::clamp(s_bgmMatchFadeOut, 0.0f, 3.0f); }
	float BgmReturnFadeInSeconds() { return std::clamp(s_bgmReturnFadeIn, 0.0f, 5.0f); }
	float BgmDuckVolume() { return std::clamp(s_bgmDuckVolume, 0.0f, 1.0f); }
	float BgmDuckReleaseSeconds() { return std::clamp(s_bgmDuckRelease, 0.0f, 3.0f); }

} // namespace SoundSettings
