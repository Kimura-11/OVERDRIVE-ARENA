#include "WavDecoder.h"
#include <cstring>

namespace Sound {

	namespace {
		uint16_t ReadU16(const uint8_t* p) { return static_cast<uint16_t>(p[0] | (p[1] << 8)); }
		uint32_t ReadU32(const uint8_t* p) { return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) | (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24); }
	}

	bool WavDecoder::Decode(const std::vector<uint8_t>& bytes, PcmData& out, std::string& error) const
	{
		out = PcmData{};
		if (bytes.size() < 12 || std::memcmp(bytes.data(), "RIFF", 4) != 0 || std::memcmp(bytes.data() + 8, "WAVE", 4) != 0) {
			error = "not a RIFF/WAVE file";
			return false;
		}

		bool haveFmt = false;
		uint16_t formatTag = 0, channels = 0, bits = 0;
		uint32_t sampleRate = 0;
		const uint8_t* dataPtr = nullptr;
		uint32_t dataSize = 0;

		size_t pos = 12;
		while (pos + 8 <= bytes.size()) {
			const uint8_t* chunk = bytes.data() + pos;
			const uint32_t size = ReadU32(chunk + 4);
			const size_t bodyPos = pos + 8;
			if (bodyPos + size > bytes.size()) {
				// 最後のdataチャンクのサイズが実際より大きく書かれているファイルがあるので、残りの範囲に丸める。
				if (std::memcmp(chunk, "data", 4) == 0 && bodyPos <= bytes.size()) {
					dataPtr = bytes.data() + bodyPos;
					dataSize = static_cast<uint32_t>(bytes.size() - bodyPos);
				}
				break;
			}
			if (std::memcmp(chunk, "fmt ", 4) == 0) {
				if (size < 16) {
					error = "fmt chunk is too small";
					return false;
				}
				formatTag = ReadU16(bytes.data() + bodyPos);
				channels = ReadU16(bytes.data() + bodyPos + 2);
				sampleRate = ReadU32(bytes.data() + bodyPos + 4);
				bits = ReadU16(bytes.data() + bodyPos + 14);
				if (formatTag == 0xFFFE && size >= 26) {
					// WAVE_FORMAT_EXTENSIBLE: 先頭2バイトのサブ形式がPCM(1)なら、PCMとして扱う。
					formatTag = ReadU16(bytes.data() + bodyPos + 24);
				}
				haveFmt = true;
			} else if (std::memcmp(chunk, "data", 4) == 0) {
				dataPtr = bytes.data() + bodyPos;
				dataSize = size;
			}
			pos = bodyPos + size + (size & 1u);	// チャンクは偶数バイト境界に詰められる
		}

		if (!haveFmt) {
			error = "no fmt chunk";
			return false;
		}
		if (!dataPtr) {
			error = "no data chunk";
			return false;
		}
		if (formatTag != 1) {
			error = "unsupported format (only PCM is supported, format tag " + std::to_string(formatTag) + ")";
			return false;
		}
		if (bits != 16) {
			error = "unsupported bit depth (only 16-bit PCM is supported, " + std::to_string(bits) + "-bit)";
			return false;
		}
		if (channels < 1 || channels > 2) {
			error = "unsupported channel count (mono or stereo only, " + std::to_string(channels) + " channels)";
			return false;
		}
		if (sampleRate < 8000 || sampleRate > 192000) {
			error = "unsupported sample rate " + std::to_string(sampleRate);
			return false;
		}

		const size_t frameBytes = static_cast<size_t>(channels) * 2;
		const size_t frames = dataSize / frameBytes;
		if (frames == 0) {
			error = "no audio data";
			return false;
		}
		out.sampleRate = sampleRate;
		out.channels = channels;
		out.samples.resize(frames * channels);
		// リトルエンディアンの符号つき16ビット。Windows(x86/x64)はリトルエンディアンなので、そのまま写す
		// (2026-12-09。1サンプルずつ写すと、メニューの BGM(約31MB)で Debug ビルドの起動が数秒延びたため)。
		std::memcpy(out.samples.data(), dataPtr, frames * channels * sizeof(int16_t));
		return true;
	}

} // namespace Sound
