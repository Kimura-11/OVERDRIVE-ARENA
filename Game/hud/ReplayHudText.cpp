#include "ReplayHudText.h"
#include <algorithm>
#include <cmath>
#include "HudNames.h"
#include "ScoreboardText.h"
#include "../ui/UiTheme.h"

namespace ReplayHudText {

	namespace {
		namespace T = Ui::Theme;

		// 残り時間 remaining が window 秒を切ったら 0→1 へ(黒へ落ちる)。
		float FadeOutNearEnd(float remaining, float window)
		{
			if (window <= 0.0f || remaining >= window) {
				return 0.0f;
			}
			return std::clamp(1.0f - remaining / window, 0.0f, 1.0f);
		}

		// 始まってからの時間 elapsed が window 秒になるまで 1→0 へ(黒から明ける)。
		float FadeInFromStart(float elapsed, float window)
		{
			if (window <= 0.0f || elapsed >= window) {
				return 0.0f;
			}
			return std::clamp(1.0f - elapsed / window, 0.0f, 1.0f);
		}
	}

	float Fade(const HudSnapshot& s)
	{
		float fade = 0.0f;
		// 演出の最後: リプレイに入る見込みのときだけ黒へ落とす(リプレイが無効なら今までどおり、演出からそのままキックオフへ)。
		if (s.goalCelebrationActive && s.replayPending) {
			fade = std::max(fade, FadeOutNearEnd(s.goalCelebrationRemaining, T::kReplayStartFadeOutSeconds));
		}
		// リプレイ中: 最初は黒から明け、最後は黒へ落ちる。
		if (s.replayActive) {
			fade = std::max(fade, FadeInFromStart(s.replayElapsed, T::kReplayStartFadeInSeconds));
			fade = std::max(fade, FadeOutNearEnd(s.replayLength - s.replayElapsed, T::kReplayEndFadeOutSeconds));
		}
		// リプレイの後のキックオフ(最後まで見たときも、飛ばしたときも): 最初に黒から明ける。
		if (s.kickoffActive && s.kickoffAfterReplay) {
			fade = std::max(fade, FadeInFromStart(s.kickoffElapsed, T::kReplayEndFadeInSeconds));
		}
		return std::clamp(fade, 0.0f, 1.0f);
	}

	Content Build(const HudSnapshot& s)
	{
		Content c;
		c.fade = Fade(s);
		if (!s.replayActive) {
			return c;
		}
		c.visible = true;
		c.spectate = s.spectate;
		if (s.replayScorerKind == 1 && s.replayScorerSlot >= 0) {
			c.plate = Plate::Player;
			c.slot = s.replayScorerSlot;
			c.team = s.replayScorerTeam;
		} else if (s.replayScorerKind == 2 && (s.replayScoringTeam == 0 || s.replayScoringTeam == 1)) {
			c.plate = Plate::Team;
			c.team = s.replayScoringTeam;
		}
		c.clock = Scoreboard::FormatClock(s.matchRemainingSeconds);
		c.skipKey = s.replaySkipKey;
		c.kmh = static_cast<int>(std::lround(std::max(0.0f, s.replayBallSpeed) * 3.6f));
		return c;
	}

	const char* PlateName(Plate plate)
	{
		switch (plate) {
		case Plate::Player: return "player";
		case Plate::Team: return "team";
		default: return "none";
		}
	}

	std::string NameId(const Content& c)
	{
		switch (c.plate) {
		case Plate::Player: return HudNames::SlotRpcName(c.slot, c.spectate);
		case Plate::Team: return HudNames::TeamRpcName(c.team);
		default: return "-";
		}
	}

	const char* TeamId(int team)
	{
		if (team == 0) return "blue";
		if (team == 1) return "orange";
		return "-";
	}

} // namespace ReplayHudText
