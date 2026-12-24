#include "MenuBgmDirector.h"
#include "../menu/IMenuScene.h"
#include "../sound/SoundSystem.h"
#include "../sound/SoundSettings.h"
#include "../system/scenemanager.h"
#include "../system/IScene.h"
#include "../system/Logger.h"
#include <cstdio>

namespace MenuBgmDirector {

	namespace {
		constexpr float kRestartFadeSeconds = 0.3f;	// 起動演出を流し直すときなど、鳴っている曲を止めるフェード
		constexpr float kSkipFadeSeconds = 0.15f;	// 起動演出を曲の前に飛ばして、サビの位置から始めるときのフェードイン(段階③)

		enum class Kind { None = 0, Menu = 1, NonMenu = 2 };

		struct State {
			IScene* prevScene = nullptr;
			Kind prevKind = Kind::None;		// 直前のフレームのシーンの種類(None=起動して最初のフレーム)
			bool menuScene = false;
			bool ready = false;
			bool waitingReady = false;		// BgmReady() が false の間、始めるのを待っている
			uint32_t starts = 0;
			uint32_t stops = 0;
			std::string lastEvent = "none";
			float lastStartFade = -1.0f;
			float lastStopFade = -1.0f;
			double lastStartPos = 0.0;		// 最後に鳴らし始めた位置[秒](段階③)
		};

		State& S()
		{
			static State s;
			return s;
		}

		void Start(State& s, float fade, const char* why, double startSeconds = 0.0)
		{
			Sound::StartMenuBgmAt(startSeconds, fade);
			++s.starts;
			s.lastStartFade = fade;
			s.lastStartPos = startSeconds;
			s.lastEvent = why;
			if (startSeconds > 0.0) {
				LOG_INFO("Bgm", "menu BGM: start at %.3f s (%s, fade-in %.2f s)", startSeconds, why, fade);
			} else {
				LOG_INFO("Bgm", "menu BGM: start from the head (%s, fade-in %.2f s)", why, fade);
			}
		}

		void Stop(State& s, float fade, const char* why)
		{
			Sound::StopMenuBgm(fade);
			++s.stops;
			s.lastStopFade = fade;
			s.lastEvent = why;
			LOG_INFO("Bgm", "menu BGM: stop (%s, fade-out %.2f s)", why, fade);
		}
	}

	void Update(float /*deltaSeconds*/)
	{
		State& s = S();
		if (!Sound::IsInitialized()) return;	// ヘッドレス・初期化前

		IScene* cur = SceneManager::GetCurrentScene();
		Menu::IMenuScene* menu = dynamic_cast<Menu::IMenuScene*>(cur);
		const bool entered = (cur != s.prevScene);
		s.menuScene = (menu != nullptr);
		s.ready = menu ? menu->BgmReady() : false;

		if (!menu) {
			if (Sound::IsMenuBgmWanted()) {
				Stop(s, SoundSettings::BgmMatchFadeOutSeconds(), "left_menu");
			}
			s.waitingReady = false;
		} else if (!s.ready) {
			// タイトルの起動演出の時計が始まる前: 鳴っていれば止めて待つ。
			if (Sound::IsMenuBgmWanted()) {
				Stop(s, kRestartFadeSeconds, "wait_ready");
			}
			s.waitingReady = true;
		} else if (!Sound::IsMenuBgmWanted()) {
			// 流していない: 試合から戻ったならフェードインで頭から(ユーザー決定。続きからは再開しない)。それ以外(起動・起動演出の時計の始まり)はいきなり。
			// 位置はシーンが決める(BgmStartSeconds。既定は頭。タイトルの起動演出を曲の前に飛ばしたときだけサビ)。
			const bool fromMatch = (s.prevKind == Kind::NonMenu);
			if (fromMatch) {
				Start(s, SoundSettings::BgmReturnFadeInSeconds(), "return_from_match", 0.0);
			} else {
				const double at = menu->BgmStartSeconds();
				Start(s, at > 0.0 ? kSkipFadeSeconds : 0.0f, s.waitingReady ? "intro_clock_start" : "menu_start", at);
			}
			s.waitingReady = false;
		} else if (entered && menu->RestartsBgmOnEnter()) {
			// 別のメニューの画面からタイトルへ入った(GOTO_SCENE など): 曲の頭から流し直す。
			Start(s, 0.0f, "title_enter", menu->BgmStartSeconds());
		}

		s.prevScene = cur;
		s.prevKind = menu ? Kind::Menu : Kind::NonMenu;
	}

	std::string DescribeForRpc()
	{
		const State& s = S();
		char buf[320];
		std::snprintf(buf, sizeof(buf), " dir_menu_scene=%d dir_ready=%d dir_waiting=%d dir_starts=%u dir_stops=%u dir_last=%s dir_last_start_fade=%.3f dir_last_stop_fade=%.3f dir_last_start_pos=%.4f",
			s.menuScene ? 1 : 0, s.ready ? 1 : 0, s.waitingReady ? 1 : 0, s.starts, s.stops, s.lastEvent.c_str(), s.lastStartFade, s.lastStopFade, s.lastStartPos);
		return buf;
	}

} // namespace MenuBgmDirector
