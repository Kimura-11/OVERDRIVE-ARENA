#include "KickoffCountdownText.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../ui/UiTheme.h"

namespace KickoffCountdownText {

	namespace {
		namespace T = Ui::Theme;

		// 終わりがゆっくりの曲線(0→1)。
		float EaseOut(float t)
		{
			t = std::clamp(t, 0.0f, 1.0f);
			const float u = 1.0f - t;
			return 1.0f - u * u * u;
		}

		// 出た瞬間の大きさ(popScale)から1へ縮む。
		float PopScale(float phase, float popScale, float popSeconds)
		{
			const float t = (popSeconds > 0.0f) ? phase / popSeconds : 1.0f;
			return 1.0f + (popScale - 1.0f) * (1.0f - EaseOut(t));
		}

		float FadeIn(float phase)
		{
			const float t = (T::kKickoffFadeInSeconds > 0.0f) ? std::clamp(phase / T::kKickoffFadeInSeconds, 0.0f, 1.0f) : 1.0f;
			return T::kKickoffFadeInStartAlpha + (1.0f - T::kKickoffFadeInStartAlpha) * t;
		}
	}

	Content Build(const HudSnapshot& snapshot)
	{
		Content c;
		if (snapshot.kickoffActive) {
			// ArenaScene が KickoffCount を積むのと同じ式(std::ceil(float))。残りがちょうど整数のフレームにその数字へ替わる。
			const float remaining = std::max(snapshot.kickoffRemaining, 0.0f);
			const int digit = std::max(1, static_cast<int>(std::ceil(remaining)));
			c.kind = Kind::Digit;
			c.digit = digit;
			c.phase = std::clamp(static_cast<float>(digit) - remaining, 0.0f, 1.0f);
			c.scale = PopScale(c.phase, T::kKickoffDigitPopScale, T::kKickoffDigitPopSeconds);
			c.alpha = FadeIn(c.phase);
			return c;
		}
		const float age = snapshot.kickoffGoAge;
		if (age >= 0.0f && age < T::kKickoffGoSeconds) {
			c.kind = Kind::Go;
			c.phase = age;
			c.scale = PopScale(age, T::kKickoffGoPopScale, T::kKickoffGoPopSeconds);
			c.alpha = FadeIn(age);
			const float fadeStart = T::kKickoffGoSeconds - T::kKickoffGoFadeSeconds;
			if (age > fadeStart && T::kKickoffGoFadeSeconds > 0.0f) {
				const float t = std::clamp((age - fadeStart) / T::kKickoffGoFadeSeconds, 0.0f, 1.0f);
				c.alpha *= 1.0f - t;
				c.scale *= 1.0f + (T::kKickoffGoExitScale - 1.0f) * t;
			}
			return c;
		}
		return c;
	}

	const char* DisplayText(const Content& content, char* buffer, int bufferSize)
	{
		if (!buffer || bufferSize <= 0) {
			return "";
		}
		switch (content.kind) {
		case Kind::Digit: std::snprintf(buffer, static_cast<size_t>(bufferSize), "%d", content.digit); break;
		case Kind::Go: std::snprintf(buffer, static_cast<size_t>(bufferSize), "GO!"); break;
		default: buffer[0] = '\0'; break;
		}
		return buffer;
	}

	const char* RpcText(const Content& content, char* buffer, int bufferSize)
	{
		if (!buffer || bufferSize <= 0) {
			return "none";
		}
		switch (content.kind) {
		case Kind::Digit: std::snprintf(buffer, static_cast<size_t>(bufferSize), "%d", content.digit); break;
		case Kind::Go: std::snprintf(buffer, static_cast<size_t>(bufferSize), "GO"); break;
		default: std::snprintf(buffer, static_cast<size_t>(bufferSize), "none"); break;
		}
		return buffer;
	}

} // namespace KickoffCountdownText
