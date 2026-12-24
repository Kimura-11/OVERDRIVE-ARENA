#pragma once
//==============================================================================
// IAudioBackend.h
//
//   音を実際に出す部品(バックエンド)のインターフェース。実装は2つ:
//     XAudio2Backend ... 本物(Windowsの XAudio2 + 3Dの位置計算は X3DAudio)
//     NullBackend    ... 音は出さないが、声(ボイス)の寿命・数は本物と同じように進める
//   音が出せない環境(音声デバイスが無い・初期化に失敗・--nosound)でも、ゲームと検証が同じ流れで動くようにするための分け方。
//   SoundSystem / VoicePool / SoundBank は、このインターフェースだけを知っていて、XAudio2は知らない。
//==============================================================================
#include "SoundTypes.h"

namespace Sound {

	class IAudioBackend {
	public:
		virtual ~IAudioBackend() = default;

		virtual const char* Name() const = 0;		// "xaudio2" / "null"
		virtual bool IsNull() const = 0;
		virtual int DeviceChannels() const = 0;		// 出力デバイスのチャンネル数(Nullは0)
		virtual int DeviceSampleRate() const = 0;	// 出力デバイスのサンプルレート(Nullは0)

		// 波形をバックエンドへ渡す(中でコピーを持つ)。失敗したら kInvalidHandle。終了までは解放しない。
		virtual BufferHandle CreateBuffer(const PcmData& pcm) = 0;

		// 声を1つ作る(まだ鳴らさない)。失敗したら kInvalidHandle。bus=出力先の系統。
		// startSeconds(2026-12-08、段階③): 鳴らし始める位置[秒]。0=頭から。ループは最後まで鳴ったら頭へ戻る(曲全体をループ)。
		// 再生位置(VoicePositionSeconds)は、この位置から数える(=startSeconds + 鳴らした長さ)。
		virtual VoiceHandle CreateVoice(BufferHandle buffer, Bus bus, bool loop, double startSeconds = 0.0) = 0;
		virtual void StartVoice(VoiceHandle voice) = 0;
		virtual void DestroyVoice(VoiceHandle voice) = 0;				// 止めて破棄する(鳴っていても止まる)
		virtual bool IsVoiceFinished(VoiceHandle voice) = 0;			// 鳴り終わったか(ループは常にfalse)。毎フレーム見に行く方式(コールバックは使わない)
		virtual void SetVoiceVolume(VoiceHandle voice, float volume) = 0;
		virtual void SetVoicePitch(VoiceHandle voice, float pitchRatio) = 0;	// 0.5〜2.0
		// 一時停止と再開(2026-11-25、ポーズ中のゴールの音)。paused=true で止め(再生位置を保つ)、false で続きから鳴らす。
		// まだ鳴らし始めていない声に false を渡すと、鳴らし始める(StartVoice と同じ)。
		virtual void SetVoicePaused(VoiceHandle voice, bool paused) = 0;
		virtual double VoicePositionSeconds(VoiceHandle voice) = 0;		// 再生位置[秒]=鳴らし始めた位置+鳴らした長さ(ループしても足し続ける。分からなければ-1)

		// 3Dの音(モノの波形の声だけ)。has=falseは位置なし(中央)。聞き手は SetListener で渡した姿勢。
		virtual void SetVoiceEmitter(VoiceHandle voice, bool has, const Vector3& position, float minDistance, float maxDistance, float distanceScale) = 0;
		virtual void SetListener(const ListenerPose& pose) = 0;

		virtual void SetBusVolume(Bus bus, float volume) = 0;
		virtual void SetMasterVolume(float volume) = 0;

		virtual void Update(float deltaSeconds) = 0;	// 毎フレーム(Nullは時間を進める)
		virtual void Shutdown() = 0;					// 全ての声・バスを破棄する。2回呼んでよい
	};

} // namespace Sound
