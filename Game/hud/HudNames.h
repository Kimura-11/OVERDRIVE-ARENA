#pragma once
//==============================================================================
// HudNames.h
//
//   HUD に出す日本語の名前・文言を1か所にまとめる(⑦。2026-11-24)。リプレイの得点者の札(hud/elements/ReplayHud)と、
//   これから作る車の上の名札(B)が使う。HudNames.cpp だけが日本語の文字列リテラルを持つので、Game.vcxproj でこの .cpp だけに
//   /execution-charset:utf-8・PCHなし・ForcedInclude空を付けている(呼ぶ側の .cpp は日本語を持たないので設定は要らない)。
//   名前の規則は、VS ボット設定のメンバー表・リザルト・ArenaScene::SlotDisplayName と同じ:
//     プレイ: スロット0=「あなた」、ほかは「ボット <スロット>」。観戦: 全員ボットで「ボット <スロット+1>」。
//   検証用の ASCII の識別名(RPC)は ArenaScene::SlotRpcName と同じ規則(you・bot1…)と、チームの team_blue・team_orange。
//==============================================================================
#include <string>

namespace HudNames {

	// 車のスロットの表示名(UTF-8)。spectate=観戦か。slot<0 は空文字。
	std::string SlotName(int slot, bool spectate);
	// チームの表示名(UTF-8)。0=「青チーム」、1=「オレンジチーム」、それ以外は空文字。
	std::string TeamName(int team);
	// 飛ばす操作の案内の文言(UTF-8)。「スキップ」。
	const char* SkipText();

	// 検証用の ASCII の識別名。
	std::string SlotRpcName(int slot, bool spectate);	// "you"・"bot1"… slot<0 は "none"
	const char* TeamRpcName(int team);					// "team_blue"・"team_orange"・"none"

} // namespace HudNames
