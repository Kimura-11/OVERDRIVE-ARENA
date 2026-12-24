#pragma once
//==============================================================================
// PlaceholderTones.h
//
//   音声ファイルがまだ無い音のために、コードで作る「仮の音」(モノ・16ビット)。本物の音を用意するまでの代わりで、
//   位置・ピッチ・ループ・フェードの確認に使える。ループの音は、継ぎ目で波形が途切れないように作る
//   (音程のある音は、長さがちょうど整数周期になるよう周波数を微調整する。ノイズは先頭と末尾を混ぜる)。
//==============================================================================
#include "SoundTypes.h"

namespace Sound {

	// shape/freq/seconds で決まる仮の音を作る。loop=trueなら継ぎ目なしのループ向けにする。
	PcmData GeneratePlaceholderTone(PlaceholderShape shape, float freqHz, float seconds, bool loop, uint32_t sampleRate = 48000);

	PlaceholderShape ParsePlaceholderShape(const std::string& text, bool* ok);

} // namespace Sound
