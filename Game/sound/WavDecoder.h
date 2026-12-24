#pragma once
//==============================================================================
// WavDecoder.h
//
//   音声ファイルのデコーダー。IAudioDecoder の後ろに隠してあるので、将来 ogg などを足すときは
//   このインターフェースを実装したクラスを1つ足し、SoundBank に渡すだけでよい(他は変えない)。
//   WavDecoder は WAV(RIFF)の PCM 16ビット・モノ/ステレオだけを読む。それ以外は理由つきで失敗を返す
//   (失敗した音は、SoundBank が仮の音に置き換えて警告ログを出す)。
//==============================================================================
#include "SoundTypes.h"

namespace Sound {

	class IAudioDecoder {
	public:
		virtual ~IAudioDecoder() = default;
		virtual const char* Name() const = 0;
		// bytes(ファイルの中身)を out に変換する。失敗したら false と理由(error)を返す。
		virtual bool Decode(const std::vector<uint8_t>& bytes, PcmData& out, std::string& error) const = 0;
	};

	class WavDecoder : public IAudioDecoder {
	public:
		const char* Name() const override { return "wav"; }
		bool Decode(const std::vector<uint8_t>& bytes, PcmData& out, std::string& error) const override;
	};

} // namespace Sound
