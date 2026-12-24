#include "SpectateHudText.h"

namespace SpectateHudText {

	Content Build(const HudSnapshot& s)
	{
		Content c;
		// 観戦かどうかは spectateCamState(0=観戦ではない)で決める(spectate フラグはスコアボード用)。
		if (s.spectateCamState == 0) {
			return c;
		}
		c.bannerVisible = true;
		c.count = (s.spectateEntryCount < HudSnapshot::kSpectateMaxEntries) ? s.spectateEntryCount : HudSnapshot::kSpectateMaxEntries;
		const int bots = c.count - 2;	// 並びの最後の2つがディレクターとオートカム
		for (int i = 0; i < c.count; ++i) {
			Entry& e = c.entries[i];
			if (i < bots) {
				e.kind = EntryKind::Bot;
				e.team = s.spectateEntryTeam[i];
				e.botNumber = i + 1;
			} else {
				e.kind = (i == bots) ? EntryKind::Director : EntryKind::AutoCam;
			}
			e.key = i + 1;
			e.selected = (i == s.spectateSelected);
		}
		c.bandVisible = c.count >= 3;
		c.selected = (s.spectateSelected >= 0 && s.spectateSelected < c.count) ? s.spectateSelected : -1;
		c.keyboard = (s.spectateInputDevice == 0);
		c.showDigits = c.bandVisible && c.keyboard;
		c.showLbRb = c.bandVisible && !c.keyboard;
		if (s.spectateCamState == 1) {
			c.shownTeam = s.spectateFollowTeam;
			c.shownBotNumber = s.spectateFollowNumber;
		}
		return c;
	}

	std::string EntryId(const Entry& entry)
	{
		switch (entry.kind) {
		case EntryKind::Director: return "director";
		case EntryKind::AutoCam: return "autocam";
		default: return "bot" + std::to_string(entry.botNumber);
		}
	}

	std::string SelectedId(const Content& content)
	{
		if (content.selected < 0) {
			return "-";
		}
		return EntryId(content.entries[content.selected]);
	}

	std::string BandText(const Content& content)
	{
		if (!content.bandVisible) {
			return "-";
		}
		std::string out;
		for (int i = 0; i < content.count; ++i) {
			const Entry& e = content.entries[i];
			if (i) out += ",";
			out += EntryId(e);
			if (e.kind == EntryKind::Bot) out += (e.team == 1) ? ":o" : ":b";
			if (e.selected) out += "*";
		}
		return out;
	}

} // namespace SpectateHudText