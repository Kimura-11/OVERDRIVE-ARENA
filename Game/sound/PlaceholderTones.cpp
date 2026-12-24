#include "PlaceholderTones.h"
#include <algorithm>
#include <cmath>

namespace Sound {

	namespace {
		constexpr float kTwoPi = 6.28318530718f;
		constexpr float kPeak = 0.35f;		// 仮の音の最大の大きさ(0〜1)。耳を傷めないよう控えめ

		// 決まった種の線形合同法(毎回同じ音になる。ゲームの乱数には触れない)。
		struct Lcg {
			uint32_t s = 20261111u;
			float Next() { s = s * 1664525u + 1013904223u; return static_cast<float>((s >> 8) & 0xFFFFu) / 32768.0f - 1.0f; }
		};

		int16_t ToPcm(float v)
		{
			v = std::clamp(v, -1.0f, 1.0f);
			return static_cast<int16_t>(std::lrintf(v * 32767.0f));
		}

		// 長さN個の中に整数周期が入るように周波数を調整する(ループの継ぎ目をなくす)。
		float SnapToWholeCycles(float freq, uint32_t frames, uint32_t sampleRate)
		{
			const float cycles = std::max(1.0f, std::round(freq * static_cast<float>(frames) / static_cast<float>(sampleRate)));
			return cycles * static_cast<float>(sampleRate) / static_cast<float>(frames);
		}
	}

	PlaceholderShape ParsePlaceholderShape(const std::string& text, bool* ok)
	{
		struct Entry { const char* name; PlaceholderShape shape; };
		static const Entry kEntries[] = {
			{ "sine", PlaceholderShape::Sine }, { "square", PlaceholderShape::Square }, { "noise", PlaceholderShape::Noise },
			{ "click", PlaceholderShape::Click }, { "engine", PlaceholderShape::Engine }, { "chord", PlaceholderShape::Chord },
		};
		for (const Entry& e : kEntries) {
			if (text == e.name) {
				if (ok) *ok = true;
				return e.shape;
			}
		}
		if (ok) *ok = false;
		return PlaceholderShape::Sine;
	}

	PcmData GeneratePlaceholderTone(PlaceholderShape shape, float freqHz, float seconds, bool loop, uint32_t sampleRate)
	{
		PcmData pcm;
		pcm.sampleRate = sampleRate;
		pcm.channels = 1;
		const uint32_t frames = std::max<uint32_t>(64u, static_cast<uint32_t>(std::max(0.02f, seconds) * static_cast<float>(sampleRate)));
		pcm.samples.assign(frames, 0);
		const float freq = std::clamp(freqHz, 20.0f, 8000.0f);
		const float dt = 1.0f / static_cast<float>(sampleRate);

		// 単発の音の包み: 出だし5ms、末尾は0へ。ループの音は包まない(継ぎ目をなくすため)。
		auto envelope = [&](uint32_t i) {
			if (loop) return 1.0f;
			const float t = static_cast<float>(i) * dt;
			const float total = static_cast<float>(frames) * dt;
			const float attack = std::min(1.0f, t / 0.005f);
			const float release = std::clamp((total - t) / std::max(0.01f, total * 0.5f), 0.0f, 1.0f);
			return attack * release;
		};

		switch (shape) {
		case PlaceholderShape::Sine:
		case PlaceholderShape::Square: {
			const float f = loop ? SnapToWholeCycles(freq, frames, sampleRate) : freq;
			for (uint32_t i = 0; i < frames; ++i) {
				const float ph = kTwoPi * f * static_cast<float>(i) * dt;
				float v = std::sin(ph);
				if (shape == PlaceholderShape::Square) v = (v >= 0.0f ? 0.6f : -0.6f);
				pcm.samples[i] = ToPcm(v * kPeak * envelope(i));
			}
			break;
		}
		case PlaceholderShape::Chord: {
			// ドミソ(1 : 1.25 : 1.5)。それぞれ整数周期に合わせる(ループの継ぎ目をなくす)。
			const float ratios[3] = { 1.0f, 1.25f, 1.5f };
			float f[3];
			for (int k = 0; k < 3; ++k) f[k] = loop ? SnapToWholeCycles(freq * ratios[k], frames, sampleRate) : freq * ratios[k];
			for (uint32_t i = 0; i < frames; ++i) {
				float v = 0.0f;
				for (int k = 0; k < 3; ++k) v += std::sin(kTwoPi * f[k] * static_cast<float>(i) * dt) / 3.0f;
				pcm.samples[i] = ToPcm(v * kPeak * envelope(i));
			}
			break;
		}
		case PlaceholderShape::Engine: {
			// 基本の音と倍音(1,2,3,4倍)。ゆっくりした揺らぎは整数周期にして、ループの継ぎ目をなくす。
			const float f = loop ? SnapToWholeCycles(freq, frames, sampleRate) : freq;
			const float wobbleCycles = std::max(1.0f, std::round(0.0f + 4.0f * static_cast<float>(frames) / static_cast<float>(sampleRate)));
			const float wobbleHz = wobbleCycles * static_cast<float>(sampleRate) / static_cast<float>(frames);
			const float amp[4] = { 1.0f, 0.5f, 0.33f, 0.2f };
			for (uint32_t i = 0; i < frames; ++i) {
				const float t = static_cast<float>(i) * dt;
				const float wobble = 1.0f + 0.15f * std::sin(kTwoPi * wobbleHz * t);
				float v = 0.0f;
				for (int h = 0; h < 4; ++h) v += amp[h] * std::sin(kTwoPi * f * static_cast<float>(h + 1) * t);
				pcm.samples[i] = ToPcm(v * 0.25f * kPeak * 2.0f * wobble * envelope(i));
			}
			break;
		}
		case PlaceholderShape::Noise: {
			// 減衰するノイズ(単発)。ループは、先頭の一部を末尾と混ぜて継ぎ目をなくす。
			Lcg rng;
			const uint32_t blend = loop ? std::min<uint32_t>(frames / 4u, 2400u) : 0u;
			std::vector<float> raw(frames + blend);
			float lp = 0.0f;
			for (float& x : raw) {
				lp += 0.5f * (rng.Next() - lp);	// 少し高域を丸める
				x = lp;
			}
			for (uint32_t i = 0; i < frames; ++i) {
				float v = raw[i];
				if (i < blend) {
					const float t = static_cast<float>(i) / static_cast<float>(blend);
					v = raw[i] * t + raw[frames + i] * (1.0f - t);
				}
				const float decay = loop ? 1.0f : std::exp(-5.0f * static_cast<float>(i) / static_cast<float>(frames));
				pcm.samples[i] = ToPcm(v * 1.6f * kPeak * decay * (loop ? 1.0f : envelope(i)));
			}
			break;
		}
		case PlaceholderShape::Click: {
			// 短い低音の「ドン」+ ノイズ(ぶつかった感じの代わり)。単発専用。
			Lcg rng;
			for (uint32_t i = 0; i < frames; ++i) {
				const float t = static_cast<float>(i) * dt;
				const float thump = std::sin(kTwoPi * freq * t * (1.0f - 0.5f * t / std::max(0.02f, seconds))) * std::exp(-t * 18.0f);
				const float noise = rng.Next() * std::exp(-t * 60.0f);
				pcm.samples[i] = ToPcm((thump * 0.8f + noise * 0.4f) * kPeak * 1.6f * std::min(1.0f, t / 0.002f));
			}
			break;
		}
		}
		return pcm;
	}

} // namespace Sound
