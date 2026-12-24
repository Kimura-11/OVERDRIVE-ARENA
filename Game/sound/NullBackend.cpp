#include "NullBackend.h"

namespace Sound {

	// 途中から鳴らす位置(2026-12-08、段階③)。波形の長さの内側へ丸める。
	double NullBackend::StartAt(BufferHandle buffer, double startSeconds) const
	{
		if (startSeconds <= 0.0 || buffer < 0 || buffer >= static_cast<int>(m_buffers.size())) return 0.0;
		const double len = m_buffers[buffer].seconds;
		return startSeconds < len ? startSeconds : 0.0;
	}

	BufferHandle NullBackend::CreateBuffer(const PcmData& pcm)
	{
		if (pcm.sampleRate == 0 || pcm.Frames() == 0) {
			return kInvalidHandle;
		}
		Buffer b;
		b.seconds = static_cast<double>(pcm.Frames()) / static_cast<double>(pcm.sampleRate);
		m_buffers.push_back(b);
		return static_cast<BufferHandle>(m_buffers.size() - 1);
	}

	VoiceHandle NullBackend::CreateVoice(BufferHandle buffer, Bus, bool loop, double startSeconds)
	{
		if (buffer < 0 || buffer >= static_cast<int>(m_buffers.size())) {
			return kInvalidHandle;
		}
		for (size_t i = 0; i < m_voices.size(); ++i) {
			if (!m_voices[i].used) {
				m_voices[i] = Voice{};
				m_voices[i].used = true;
				m_voices[i].buffer = buffer;
				m_voices[i].loop = loop;
				m_voices[i].elapsed = StartAt(buffer, startSeconds);
				return static_cast<VoiceHandle>(i);
			}
		}
		Voice v;
		v.used = true;
		v.buffer = buffer;
		v.loop = loop;
		v.elapsed = StartAt(buffer, startSeconds);
		m_voices.push_back(v);
		return static_cast<VoiceHandle>(m_voices.size() - 1);
	}

	void NullBackend::StartVoice(VoiceHandle voice)
	{
		if (voice >= 0 && voice < static_cast<int>(m_voices.size()) && m_voices[voice].used) {
			m_voices[voice].started = true;
		}
	}

	void NullBackend::DestroyVoice(VoiceHandle voice)
	{
		if (voice >= 0 && voice < static_cast<int>(m_voices.size())) {
			m_voices[voice] = Voice{};
		}
	}

	bool NullBackend::IsVoiceFinished(VoiceHandle voice)
	{
		if (voice < 0 || voice >= static_cast<int>(m_voices.size()) || !m_voices[voice].used) {
			return true;
		}
		const Voice& v = m_voices[voice];
		if (!v.started || v.loop) {
			return false;
		}
		return v.elapsed >= m_buffers[v.buffer].seconds;
	}

	void NullBackend::SetVoiceVolume(VoiceHandle, float) {}

	void NullBackend::SetVoicePitch(VoiceHandle voice, float pitchRatio)
	{
		if (voice >= 0 && voice < static_cast<int>(m_voices.size()) && m_voices[voice].used) {
			m_voices[voice].pitch = pitchRatio;
		}
	}

	void NullBackend::SetVoicePaused(VoiceHandle voice, bool paused)
	{
		if (voice < 0 || voice >= static_cast<int>(m_voices.size()) || !m_voices[voice].used) return;
		m_voices[voice].paused = paused;
		if (!paused) m_voices[voice].started = true;
	}

	double NullBackend::VoicePositionSeconds(VoiceHandle voice)
	{
		if (voice < 0 || voice >= static_cast<int>(m_voices.size()) || !m_voices[voice].used) return -1.0;
		return m_voices[voice].elapsed;
	}

	void NullBackend::Update(float deltaSeconds)
	{
		for (Voice& v : m_voices) {
			if (v.used && v.started && !v.paused) {
				v.elapsed += static_cast<double>(deltaSeconds) * static_cast<double>(v.pitch);
			}
		}
	}

	void NullBackend::Shutdown()
	{
		m_voices.clear();
		m_buffers.clear();
	}

} // namespace Sound
