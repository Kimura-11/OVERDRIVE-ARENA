#pragma once
//==============================================================================
// XAudio2Backend.h
//
//   本物のバックエンド。Windowsの XAudio2(音を鳴らす)と X3DAudio(3Dの位置から左右の振り分けと距離の減衰を計算する)を使う。
//   XAudio2のヘッダーは .cpp の中に閉じ込めてある(この.hを読む側は XAudio2 を知らない)。
//
//   [構成] 出力デバイス(マスターボイス) ← 3つのサブミックス(Sfx / Ui / Bgm。バスごとの音量) ← 声(ソースボイス)。
//   [COM] 初期化は CoInitializeEx。すでに別の方式で初期化済み(RPC_E_CHANGED_MODE)でも止まらずに進み、
//         自分の呼び出しが成功したときだけ、終了時に CoUninitialize で対にする。
//   [座標系] X3DAudio は左手系(xは左から右、yは下から上、zは手前から奥)で、このゲームと同じ。変換は要らない
//         (Windows SDK 10.0.26100.0 の x3daudio.h の冒頭コメントで確認)。
//==============================================================================
#include "IAudioBackend.h"
#include <memory>

namespace Sound {

	class XAudio2Backend : public IAudioBackend {
	public:
		// 作れたらバックエンドを返す。失敗したら nullptr を返し、理由を failureReason に入れる(呼ぶ側が警告ログを出して NullBackend にする)。
		// simulateFailure=true(--sound-simulate-failure)は、初期化が失敗した場合の道筋を試すために、必ず失敗させる。
		static std::unique_ptr<XAudio2Backend> Create(bool simulateFailure, std::string& failureReason);

		~XAudio2Backend() override;

		const char* Name() const override { return "xaudio2"; }
		bool IsNull() const override { return false; }
		int DeviceChannels() const override;
		int DeviceSampleRate() const override;

		BufferHandle CreateBuffer(const PcmData& pcm) override;
		VoiceHandle CreateVoice(BufferHandle buffer, Bus bus, bool loop, double startSeconds = 0.0) override;
		void StartVoice(VoiceHandle voice) override;
		void DestroyVoice(VoiceHandle voice) override;
		bool IsVoiceFinished(VoiceHandle voice) override;
		void SetVoiceVolume(VoiceHandle voice, float volume) override;
		void SetVoicePitch(VoiceHandle voice, float pitchRatio) override;
		void SetVoicePaused(VoiceHandle voice, bool paused) override;
		double VoicePositionSeconds(VoiceHandle voice) override;
		void SetVoiceEmitter(VoiceHandle voice, bool has, const Vector3& position, float minDistance, float maxDistance, float distanceScale) override;
		void SetListener(const ListenerPose& pose) override;
		void SetBusVolume(Bus bus, float volume) override;
		void SetMasterVolume(float volume) override;
		void Update(float deltaSeconds) override;
		void Shutdown() override;

	private:
		XAudio2Backend();
		struct Impl;
		std::unique_ptr<Impl> m_impl;
	};

} // namespace Sound
