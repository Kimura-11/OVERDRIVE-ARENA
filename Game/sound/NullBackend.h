#pragma once
//==============================================================================
// NullBackend.h
//
//   音を出さないバックエンド。音声デバイスが無いとき・初期化に失敗したとき・--nosound のときに使う。
//   声の寿命(波形の長さ÷ピッチ。ループは止めるまで)は本物と同じように進めるので、声の数・奪い合い・間隔の規則は
//   本物のバックエンドと同じに動く(検証できる)。出力する音は無い。
//==============================================================================
#include "IAudioBackend.h"

namespace Sound {

	class NullBackend : public IAudioBackend {
	public:
		const char* Name() const override { return "null"; }
		bool IsNull() const override { return true; }
		int DeviceChannels() const override { return 0; }
		int DeviceSampleRate() const override { return 0; }

		BufferHandle CreateBuffer(const PcmData& pcm) override;
		VoiceHandle CreateVoice(BufferHandle buffer, Bus bus, bool loop, double startSeconds = 0.0) override;
		void StartVoice(VoiceHandle voice) override;
		void DestroyVoice(VoiceHandle voice) override;
		bool IsVoiceFinished(VoiceHandle voice) override;
		void SetVoiceVolume(VoiceHandle voice, float volume) override;
		void SetVoicePitch(VoiceHandle voice, float pitchRatio) override;
		void SetVoicePaused(VoiceHandle voice, bool paused) override;
		double VoicePositionSeconds(VoiceHandle voice) override;
		void SetVoiceEmitter(VoiceHandle, bool, const Vector3&, float, float, float) override {}
		void SetListener(const ListenerPose&) override {}
		void SetBusVolume(Bus, float) override {}
		void SetMasterVolume(float) override {}
		void Update(float deltaSeconds) override;
		void Shutdown() override;

	private:
		struct Buffer { double seconds = 0.0; };
		struct Voice {
			bool used = false;
			BufferHandle buffer = kInvalidHandle;
			bool loop = false;
			bool started = false;
			double elapsed = 0.0;	// 鳴らし始めた位置(startSeconds)から数える
			bool paused = false;	// 一時停止中は時間を進めない(再生位置を保つ)
			float pitch = 1.0f;
		};
		double StartAt(BufferHandle buffer, double startSeconds) const;
		std::vector<Buffer> m_buffers;
		std::vector<Voice> m_voices;
	};

} // namespace Sound
