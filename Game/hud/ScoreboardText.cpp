#include "ScoreboardText.h"
#include <algorithm>
#include <cstdio>

namespace Scoreboard {

	std::string FormatClock(float remainingSeconds)
	{
		// 今までのImGuiの表示と同じ式(切り上げ)。負・NaNは0。
		const float s = (remainingSeconds > 0.0f) ? remainingSeconds : 0.0f;
		int whole = static_cast<int>(s + 0.999f);
		whole = std::min(whole, 99 * 60 + 59);
		char buf[16];
		std::snprintf(buf, sizeof(buf), "%d:%02d", whole / 60, whole % 60);
		return buf;
	}

	std::string FormatOvertimeClock(float elapsedSeconds)
	{
		// 数え上げなので切り捨て(オーバータイムに入った瞬間は +0:00)。負・NaNは0(NaN は比較が偽になるので0へ落ちる)。
		const float s = (elapsedSeconds > 0.0f) ? elapsedSeconds : 0.0f;
		int whole = (s >= static_cast<float>(99 * 60 + 59)) ? (99 * 60 + 59) : static_cast<int>(s);
		whole = std::min(whole, 99 * 60 + 59);
		char buf[16];
		std::snprintf(buf, sizeof(buf), "+%d:%02d", whole / 60, whole % 60);
		return buf;
	}

	const char* ClockKindName(ClockKind kind)
	{
		switch (kind) {
		case ClockKind::Regulation: return "regulation";
		case ClockKind::ZeroWait: return "zero_wait";
		case ClockKind::Overtime: return "overtime";
		default: return "training";
		}
	}

	Text Build(const HudSnapshot& snapshot)
	{
		Text t;
		if (snapshot.matchActive) {
			if (snapshot.matchOvertime) {
				t.clock = FormatOvertimeClock(snapshot.matchOvertimeSeconds);
				t.clockKind = ClockKind::Overtime;
			} else {
				t.clock = FormatClock(snapshot.matchRemainingSeconds);	// 0秒の待ちも同じ(0:00 のまま)
				t.clockKind = snapshot.matchZeroWait ? ClockKind::ZeroWait : ClockKind::Regulation;
			}
			t.blueScore = std::to_string(std::clamp(snapshot.scoreBlue, 0, 999));
			t.orangeScore = std::to_string(std::clamp(snapshot.scoreOrange, 0, 999));
			if (snapshot.spectate) {
				// 観戦: モード札は人数に合わせる(1 ON 1 / BOTS など)。凡例(YOU / BOT)は出さない(左上は SPECTATING の札が使う)。
				const int n = std::clamp(snapshot.teamSize, 1, 3);
				t.modeLabel = std::to_string(n) + " ON " + std::to_string(n) + " / BOTS";
				t.legendVisible = false;
			} else {
				t.modeLabel = "VS BOT";
				t.legendVisible = true;
				t.legendBlue = "YOU";
				t.legendOrange = "BOT";
			}
			if (snapshot.matchOvertime) {
				t.modeLabel = "OVERTIME";	// プレイ・観戦とも。凡例(プレイだけ)はそのまま
			}
		} else {
			t.clock = "--:--";
			t.blueScore = "0";
			t.orangeScore = "0";
			t.modeLabel = "TRAINING";
			t.legendVisible = false;
			t.resetHintVisible = true;
			t.resetKey = (snapshot.inputDevice == 1) ? "BACK" : "R";
		}
		return t;
	}

} // namespace Scoreboard
