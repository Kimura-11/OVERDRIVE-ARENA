#pragma once
//==============================================================================
// HudVisibility.h
//
//   HUD の要素ごとの表示条件(⑦。2026-11-24)。HudRegistry.cpp が HudSystem::Options::visible に渡し、検証用の RPC(GET_HUD_OVERLAY の hidden)も
//   同じ関数を呼ぶ(ヘッドレスは描画しないので、「隠しているもの」はこの結果で確かめる)。
//   リプレイ中(replayActive)は、スコアボード(トレーニングのリセットの表示を含む)・ブーストUI・観戦の札を隠す。
//   リプレイ中でないときは、今までどおり(ブーストUIは観戦のボール単独のときだけ隠す=boostVisible)。BoostMeterHud 自身はこれを知らない。
//==============================================================================
#include <string>
#include "IHudElement.h"

namespace HudVisibility {

	inline bool Scoreboard(const HudSnapshot& s) { return !s.replayActive; }
	inline bool Boost(const HudSnapshot& s) { return s.boostVisible && !s.replayActive; }
	inline bool Spectate(const HudSnapshot& s) { return !s.replayActive; }

	// 検証用: 隠している要素の名前を ',' でつないだもの(無ければ "none")。
	inline std::string HiddenList(const HudSnapshot& s)
	{
		std::string out;
		const auto add = [&out](const char* name) { if (!out.empty()) out += ","; out += name; };
		if (!Scoreboard(s)) add("scoreboard");
		if (!Boost(s)) add("boost");
		if (!Spectate(s)) add("spectate");
		return out.empty() ? std::string("none") : out;
	}

} // namespace HudVisibility
