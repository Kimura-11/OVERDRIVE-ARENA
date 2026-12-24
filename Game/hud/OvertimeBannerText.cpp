#include "OvertimeBannerText.h"
#include <algorithm>
#include "../ui/UiTheme.h"

namespace OvertimeBannerText {

	namespace {
		namespace T = Ui::Theme;

		// 保険の条件の余裕[秒](経過時間と GO からの秒数は同じ dt で進むので、浮動小数の足し算の誤差だけを見込む)。
		constexpr float kElapsedSlack = 0.05f;

		// 終わりがゆっくりの曲線(0→1)。キックオフの数字(KickoffCountdownText)と同じ形。
		float EaseOut(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			const float u = 1.0f - t;
			return 1.0f - u * u * u;
		}
	}

	Content Build(const HudSnapshot& snapshot)
	{
		Content c;
		if (!snapshot.matchActive || !snapshot.matchOvertime) {
			return c;
		}
		// 保険: オーバータイムの経過時間が GO からの秒数(カウントダウン中は0)以下のときだけ(= オーバータイムの最初のキックオフ)。
		const float goAge = snapshot.kickoffActive ? 0.0f : snapshot.kickoffGoAge;
		if (snapshot.matchOvertimeSeconds > std::max(goAge, 0.0f) + kElapsedSlack) {
			return c;
		}
		if (snapshot.kickoffActive) {
			c.visible = true;
			c.phase = std::max(snapshot.kickoffElapsed, 0.0f);
			const float popT = (T::kOvertimeBannerPopSeconds > 0.0f) ? c.phase / T::kOvertimeBannerPopSeconds : 1.0f;
			c.scale = 1.0f + (T::kOvertimeBannerPopScale - 1.0f) * (1.0f - EaseOut(popT));
			const float fadeT = (T::kKickoffFadeInSeconds > 0.0f) ? std::clamp(c.phase / T::kKickoffFadeInSeconds, 0.0f, 1.0f) : 1.0f;
			c.alpha = T::kKickoffFadeInStartAlpha + (1.0f - T::kKickoffFadeInStartAlpha) * fadeT;
			return c;
		}
		if (goAge >= 0.0f && goAge < T::kOvertimeBannerFadeOutSeconds) {
			const float t = std::clamp(goAge / T::kOvertimeBannerFadeOutSeconds, 0.0f, 1.0f);
			c.visible = true;
			c.fadingOut = true;
			c.phase = goAge;
			c.alpha = 1.0f - t;
			c.scale = 1.0f + (T::kOvertimeBannerExitScale - 1.0f) * t;
		}
		return c;
	}

} // namespace OvertimeBannerText
