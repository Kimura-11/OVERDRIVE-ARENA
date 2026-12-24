#pragma once
//==============================================================================
// SupersonicGate.h
//
//   「超音速か」の判定の式(1か所)。ブーストのエフェクトの超音速の筋(effects/defs/BoostEffect.cpp)と、
//   サウンドの超音速のループ(sound/CarLoopController.cpp)が、同じ式で判定するために共有する。
//   車の3Dの速さで、開始のしきい値(Car::GetSupersonicThreshold())以上でON、(開始 - ヒステリシス)未満でOFF。維持時間は無い。
//   (Car::GetDebugInfo の supersonic は水平速度だけの別の判定で、誰も読んでいない。CLAUDE.mdの既知の問題(F)。)
//==============================================================================
#include <algorithm>

namespace SupersonicGate {

	// ヒステリシスの既定値[m/s](本家の維持の下限と同じ幅)。BoostEffectParams::streakHysteresis の既定値と同じ。
	constexpr float kDefaultHysteresis = 1.0f;

	// 前フレームの判定 previous と、今の3Dの速さ speed から、今の判定を返す。
	inline bool Update(bool previous, float speed, float threshold, float hysteresis)
	{
		const float stop = std::max(0.0f, threshold - hysteresis);
		return previous ? (speed >= stop) : (speed >= threshold);
	}

} // namespace SupersonicGate
