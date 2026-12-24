#include "BgmSyncTest.h"
#include <algorithm>
#include <cmath>

namespace Sound {

	namespace {
		constexpr uint32_t kRate = 22050;
		constexpr double kPi = 3.14159265358979323846;
		constexpr float kClickHz = 1000.0f;			// 1秒ごとのクリック
		constexpr float kBarClickHz = 2000.0f;		// 4秒ごとの高いクリック
		constexpr float kClickSeconds = 0.015f;
		constexpr float kBarClickSeconds = 0.030f;
		constexpr float kClickAmp = 0.45f;
		constexpr float kBarClickAmp = 0.60f;
		constexpr float kDropHz = 523.25f;			// サビの持続音(C5)
		constexpr float kDropAmp = 0.18f;
		constexpr float kDropEdgeSeconds = 0.020f;	// 持続音の出入りの短いフェード(ブチッという音を避ける)

		float ClampDrop(float drop) { return std::clamp(drop, 0.0f, 120.0f); }
	}

	float BgmSyncTestLengthSeconds(float dropSeconds)
	{
		const float drop = ClampDrop(dropSeconds);
		const float bars = std::ceil((drop + 8.0f) / 4.0f);
		return std::max(16.0f, bars * 4.0f);
	}

	PcmData GenerateBgmSyncTest(float dropSeconds)
	{
		const float drop = ClampDrop(dropSeconds);
		const float length = BgmSyncTestLengthSeconds(drop);
		const uint32_t frames = static_cast<uint32_t>(length * static_cast<float>(kRate));
		std::vector<float> mix(frames, 0.0f);

		// クリック(減衰するサイン。先頭1ミリ秒だけ立ち上げる)。
		const int seconds = static_cast<int>(length);
		for (int k = 0; k < seconds; ++k) {
			const bool bar = (k % 4) == 0;
			const float hz = bar ? kBarClickHz : kClickHz;
			const float dur = bar ? kBarClickSeconds : kClickSeconds;
			const float amp = bar ? kBarClickAmp : kClickAmp;
			const uint32_t start = static_cast<uint32_t>(k) * kRate;
			const uint32_t count = static_cast<uint32_t>(dur * static_cast<float>(kRate));
			for (uint32_t i = 0; i < count && start + i < frames; ++i) {
				const double t = static_cast<double>(i) / kRate;
				const double attack = std::min(1.0, t / 0.001);
				const double decay = std::exp(-t / (dur * 0.35));
				mix[start + i] += static_cast<float>(amp * attack * decay * std::sin(2.0 * kPi * hz * t));
			}
		}

		// サビの持続音(drop から曲の終わりまで)。drop が0なら全体に入り、継ぎ目のフェードは付けない。
		const uint32_t dropFrame = static_cast<uint32_t>(drop * static_cast<float>(kRate));
		const uint32_t edge = static_cast<uint32_t>(kDropEdgeSeconds * static_cast<float>(kRate));
		for (uint32_t i = dropFrame; i < frames; ++i) {
			double env = 1.0;
			if (dropFrame > 0) {
				env = std::min(env, static_cast<double>(i - dropFrame) / edge);
				env = std::min(env, static_cast<double>(frames - 1 - i) / edge);
			}
			const double t = static_cast<double>(i) / kRate;
			mix[i] += static_cast<float>(kDropAmp * std::clamp(env, 0.0, 1.0) * std::sin(2.0 * kPi * kDropHz * t));
		}

		PcmData pcm;
		pcm.sampleRate = kRate;
		pcm.channels = 1;
		pcm.samples.resize(frames);
		for (uint32_t i = 0; i < frames; ++i) {
			const float v = std::clamp(mix[i], -1.0f, 1.0f);
			pcm.samples[i] = static_cast<int16_t>(std::lround(v * 32000.0f));
		}
		return pcm;
	}

} // namespace Sound
