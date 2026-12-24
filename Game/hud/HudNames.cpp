#include "HudNames.h"

namespace HudNames {

	std::string SlotName(int slot, bool spectate)
	{
		if (slot < 0) {
			return std::string();
		}
		if (slot == 0 && !spectate) {
			return "あなた";
		}
		return "ボット " + std::to_string(spectate ? slot + 1 : slot);	// メンバー表・リザルト・ArenaScene::SlotDisplayName と同じ規則
	}

	std::string TeamName(int team)
	{
		if (team == 0) return "青チーム";
		if (team == 1) return "オレンジチーム";
		return std::string();
	}

	const char* SkipText()
	{
		return "スキップ";
	}

	std::string SlotRpcName(int slot, bool spectate)
	{
		if (slot < 0) return "none";
		if (slot == 0 && !spectate) return "you";
		return "bot" + std::to_string(spectate ? slot + 1 : slot);
	}

	const char* TeamRpcName(int team)
	{
		if (team == 0) return "team_blue";
		if (team == 1) return "team_orange";
		return "none";
	}

} // namespace HudNames
