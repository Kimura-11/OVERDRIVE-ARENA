#include "XAudio2Backend.h"
#include "../system/Logger.h"
#include <xaudio2.h>
#include <x3daudio.h>
#include <cstdio>
#include <algorithm>

#pragma comment(lib, "xaudio2.lib")	// X3DAudioInitialize / X3DAudioCalculate も xaudio2.lib に入っている(x3daudio.lib は無い)

namespace Sound {

	namespace {
		std::string HrText(const char* what, HRESULT hr)
		{
			char buf[160];
			std::snprintf(buf, sizeof(buf), "%s failed (hr=0x%08X)", what, static_cast<unsigned>(hr));
			return buf;
		}
	}

	struct XAudio2Backend::Impl {
		struct Buf {
			std::vector<int16_t> samples;
			WAVEFORMATEX format{};
			uint16_t channels = 0;
		};
		struct Vc {
			bool used = false;
			IXAudio2SourceVoice* voice = nullptr;
			Bus bus = Bus::Sfx;
			bool loop = false;
			bool started = false;
			bool mono = false;
			bool paused = false;		// Stop(0) で止めている(Start(0) で続きから鳴る)
			uint32_t sampleRate = 0;	// 再生位置を秒にするため
			uint64_t startFrame = 0;	// 鳴らし始めた位置[フレーム](2026-12-08、段階③。再生位置に足す)
			float lastMatrix[2] = { -1.0f, -1.0f };
		};

		Microsoft::WRL::ComPtr<IXAudio2> xa2;
		IXAudio2MasteringVoice* master = nullptr;
		IXAudio2SubmixVoice* submix[static_cast<int>(Bus::Count)] = {};
		X3DAUDIO_HANDLE x3d = {};
		bool x3dReady = false;
		bool comOwned = false;			// 自分のCoInitializeExが成功したときだけtrue(終了時にCoUninitializeで対にする)
		bool shutDown = false;
		int deviceChannels = 0;
		int deviceRate = 0;
		ListenerPose listener;
		std::vector<std::unique_ptr<Buf>> buffers;
		std::vector<Vc> voices;
	};

	XAudio2Backend::XAudio2Backend() : m_impl(new Impl()) {}

	XAudio2Backend::~XAudio2Backend()
	{
		Shutdown();
	}

	std::unique_ptr<XAudio2Backend> XAudio2Backend::Create(bool simulateFailure, std::string& failureReason)
	{
		if (simulateFailure) {
			failureReason = "simulated failure (--sound-simulate-failure)";
			return nullptr;
		}

		std::unique_ptr<XAudio2Backend> self(new XAudio2Backend());
		Impl& m = *self->m_impl;

		// COM: すでに別の方式で初期化されていても(RPC_E_CHANGED_MODE)止まらずに進む。その場合は対にしない。
		// S_OK / S_FALSE(すでに同じ方式で初期化済み)は成功で、どちらも終了時にCoUninitializeが要る。
		const HRESULT comHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
		if (comHr == RPC_E_CHANGED_MODE) {
			m.comOwned = false;
			LOG_INFO("Sound", "COM was already initialized with a different threading mode; continuing without owning it");
		} else if (SUCCEEDED(comHr)) {
			m.comOwned = true;
		} else {
			failureReason = HrText("CoInitializeEx", comHr);
			return nullptr;	// selfの破棄でShutdownが呼ばれるが、comOwned=falseなのでCoUninitializeはしない
		}

		HRESULT hr = XAudio2Create(m.xa2.GetAddressOf(), 0, XAUDIO2_DEFAULT_PROCESSOR);
		if (FAILED(hr)) {
			failureReason = HrText("XAudio2Create", hr);
			return nullptr;
		}
		hr = m.xa2->CreateMasteringVoice(&m.master);
		if (FAILED(hr) || !m.master) {
			failureReason = HrText("CreateMasteringVoice (no usable audio output device?)", hr);
			return nullptr;
		}
		XAUDIO2_VOICE_DETAILS details{};
		m.master->GetVoiceDetails(&details);
		m.deviceChannels = static_cast<int>(details.InputChannels);
		m.deviceRate = static_cast<int>(details.InputSampleRate);

		// バスごとのサブミックス(ステレオ。デバイスのサンプルレートに合わせる)。
		for (int i = 0; i < static_cast<int>(Bus::Count); ++i) {
			hr = m.xa2->CreateSubmixVoice(&m.submix[i], 2, details.InputSampleRate);
			if (FAILED(hr) || !m.submix[i]) {
				failureReason = HrText("CreateSubmixVoice", hr);
				return nullptr;
			}
		}

		// 3Dの計算は、サブミックスのステレオ配置(左右)に対して行う。
		hr = X3DAudioInitialize(SPEAKER_STEREO, X3DAUDIO_SPEED_OF_SOUND, m.x3d);
		m.x3dReady = SUCCEEDED(hr);
		if (!m.x3dReady) {
			LOG_WARN("Sound", "%s; 3D sounds will be played centered", HrText("X3DAudioInitialize", hr).c_str());
		}
		return self;
	}

	int XAudio2Backend::DeviceChannels() const { return m_impl->deviceChannels; }
	int XAudio2Backend::DeviceSampleRate() const { return m_impl->deviceRate; }

	BufferHandle XAudio2Backend::CreateBuffer(const PcmData& pcm)
	{
		if (pcm.channels < 1 || pcm.channels > 2 || pcm.sampleRate == 0 || pcm.Frames() == 0) {
			return kInvalidHandle;
		}
		auto b = std::make_unique<Impl::Buf>();
		b->samples = pcm.samples;
		b->channels = pcm.channels;
		b->format.wFormatTag = WAVE_FORMAT_PCM;
		b->format.nChannels = pcm.channels;
		b->format.nSamplesPerSec = pcm.sampleRate;
		b->format.wBitsPerSample = 16;
		b->format.nBlockAlign = static_cast<WORD>(pcm.channels * 2);
		b->format.nAvgBytesPerSec = pcm.sampleRate * b->format.nBlockAlign;
		b->format.cbSize = 0;
		m_impl->buffers.push_back(std::move(b));
		return static_cast<BufferHandle>(m_impl->buffers.size() - 1);
	}

	VoiceHandle XAudio2Backend::CreateVoice(BufferHandle buffer, Bus bus, bool loop, double startSeconds)
	{
		Impl& m = *m_impl;
		if (m.shutDown || buffer < 0 || buffer >= static_cast<int>(m.buffers.size()) || static_cast<int>(bus) < 0 || static_cast<int>(bus) >= static_cast<int>(Bus::Count)) {
			return kInvalidHandle;
		}
		const Impl::Buf& buf = *m.buffers[buffer];

		XAUDIO2_SEND_DESCRIPTOR send{};
		send.Flags = 0;
		send.pOutputVoice = m.submix[static_cast<int>(bus)];
		XAUDIO2_VOICE_SENDS sends{};
		sends.SendCount = 1;
		sends.pSends = &send;

		IXAudio2SourceVoice* sv = nullptr;
		// 再生速度の最大比はXAudio2の既定(2.0)。ピッチは0.5〜2.0に丸めて使う。
		HRESULT hr = m.xa2->CreateSourceVoice(&sv, &buf.format, 0, XAUDIO2_DEFAULT_FREQ_RATIO, nullptr, &sends, nullptr);
		if (FAILED(hr) || !sv) {
			return kInvalidHandle;
		}
		XAUDIO2_BUFFER xb{};
		xb.Flags = XAUDIO2_END_OF_STREAM;
		xb.AudioBytes = static_cast<UINT32>(buf.samples.size() * sizeof(int16_t));
		xb.pAudioData = reinterpret_cast<const BYTE*>(buf.samples.data());
		xb.LoopCount = loop ? XAUDIO2_LOOP_INFINITE : 0;	// 無限ループは継ぎ目なし(サンプル単位で先頭へ戻る)
		// 途中から鳴らす(2026-12-08、段階③): PlayBegin=始める位置。ループは LoopBegin=0・LoopLength=0(=曲全体)なので、最後まで鳴ったら頭へ戻る。
		const uint32_t totalFrames = static_cast<uint32_t>(buf.samples.size() / (buf.channels ? buf.channels : 1));
		uint32_t startFrame = 0;
		if (startSeconds > 0.0 && totalFrames > 1) {
			const double f = startSeconds * static_cast<double>(buf.format.nSamplesPerSec);
			startFrame = static_cast<uint32_t>(std::min(f, static_cast<double>(totalFrames - 1)));
			xb.PlayBegin = startFrame;
			xb.PlayLength = 0;
			if (loop) { xb.LoopBegin = 0; xb.LoopLength = 0; }
		}
		hr = sv->SubmitSourceBuffer(&xb);
		if (FAILED(hr) && startFrame > 0) {
			// 途中からの指定を受け付けなかった: 頭から鳴らす(音が出ないよりよい)。
			LOG_WARN("Sound", "XAudio2: starting at %.3f s was rejected (hr=0x%08X); starting from the head", startSeconds, static_cast<unsigned>(hr));
			xb.PlayBegin = 0; xb.PlayLength = 0; xb.LoopBegin = 0; xb.LoopLength = 0;
			startFrame = 0;
			hr = sv->SubmitSourceBuffer(&xb);
		}
		if (FAILED(hr)) {
			sv->DestroyVoice();
			return kInvalidHandle;
		}

		Impl::Vc v;
		v.used = true;
		v.voice = sv;
		v.bus = bus;
		v.loop = loop;
		v.mono = (buf.channels == 1);
		v.sampleRate = buf.format.nSamplesPerSec;
		v.startFrame = startFrame;
		for (size_t i = 0; i < m.voices.size(); ++i) {
			if (!m.voices[i].used) {
				m.voices[i] = v;
				return static_cast<VoiceHandle>(i);
			}
		}
		m.voices.push_back(v);
		return static_cast<VoiceHandle>(m.voices.size() - 1);
	}

	void XAudio2Backend::StartVoice(VoiceHandle voice)
	{
		Impl& m = *m_impl;
		if (voice < 0 || voice >= static_cast<int>(m.voices.size()) || !m.voices[voice].used) return;
		m.voices[voice].voice->Start(0);
		m.voices[voice].started = true;
	}

	void XAudio2Backend::DestroyVoice(VoiceHandle voice)
	{
		Impl& m = *m_impl;
		if (voice < 0 || voice >= static_cast<int>(m.voices.size()) || !m.voices[voice].used) return;
		m.voices[voice].voice->Stop(0);
		m.voices[voice].voice->DestroyVoice();
		m.voices[voice] = Impl::Vc{};
	}

	bool XAudio2Backend::IsVoiceFinished(VoiceHandle voice)
	{
		Impl& m = *m_impl;
		if (voice < 0 || voice >= static_cast<int>(m.voices.size()) || !m.voices[voice].used) return true;
		const Impl::Vc& v = m.voices[voice];
		if (!v.started || v.loop) return false;
		XAUDIO2_VOICE_STATE state{};
		v.voice->GetState(&state, XAUDIO2_VOICE_NOSAMPLESPLAYED);
		return state.BuffersQueued == 0;
	}

	void XAudio2Backend::SetVoicePaused(VoiceHandle voice, bool paused)
	{
		Impl& m = *m_impl;
		if (voice < 0 || voice >= static_cast<int>(m.voices.size()) || !m.voices[voice].used) return;
		Impl::Vc& v = m.voices[voice];
		if (paused) {
			if (v.started && !v.paused) v.voice->Stop(0);	// 再生位置は保たれる(バッファは入ったまま)
			v.paused = true;
		} else {
			v.voice->Start(0);
			v.started = true;
			v.paused = false;
		}
	}

	double XAudio2Backend::VoicePositionSeconds(VoiceHandle voice)
	{
		Impl& m = *m_impl;
		if (voice < 0 || voice >= static_cast<int>(m.voices.size()) || !m.voices[voice].used) return -1.0;
		const Impl::Vc& v = m.voices[voice];
		if (v.sampleRate == 0) return 0.0;
		if (!v.started) return static_cast<double>(v.startFrame) / static_cast<double>(v.sampleRate);
		XAUDIO2_VOICE_STATE state{};
		v.voice->GetState(&state, 0);
		return static_cast<double>(v.startFrame + state.SamplesPlayed) / static_cast<double>(v.sampleRate);
	}

	void XAudio2Backend::SetVoiceVolume(VoiceHandle voice, float volume)
	{
		Impl& m = *m_impl;
		if (voice < 0 || voice >= static_cast<int>(m.voices.size()) || !m.voices[voice].used) return;
		m.voices[voice].voice->SetVolume(volume < 0.0f ? 0.0f : volume);
	}

	void XAudio2Backend::SetVoicePitch(VoiceHandle voice, float pitchRatio)
	{
		Impl& m = *m_impl;
		if (voice < 0 || voice >= static_cast<int>(m.voices.size()) || !m.voices[voice].used) return;
		const float clamped = pitchRatio < 0.5f ? 0.5f : (pitchRatio > 2.0f ? 2.0f : pitchRatio);
		m.voices[voice].voice->SetFrequencyRatio(clamped);
	}

	void XAudio2Backend::SetVoiceEmitter(VoiceHandle voice, bool has, const Vector3& position, float minDistance, float maxDistance, float distanceScale)
	{
		Impl& m = *m_impl;
		if (voice < 0 || voice >= static_cast<int>(m.voices.size()) || !m.voices[voice].used) return;
		Impl::Vc& v = m.voices[voice];
		if (!v.mono) return;	// 3Dにできるのはモノの波形だけ(SoundBankが3Dの音をモノにしてから渡す)

		float matrix[2] = { 0.7071f, 0.7071f };	// 位置なし/計算できないとき: 中央(左右同じ)
		if (has && m.x3dReady) {
			const float maxD = (maxDistance > 0.1f ? maxDistance : 0.1f);
			const float minD = (minDistance < maxD * 0.99f ? (minDistance > 0.0f ? minDistance : 0.0f) : maxD * 0.99f);
			// 距離の減衰: minDistance以内は1(減衰なし)、maxDistanceで0になる直線。distanceScaleは両方を同じ比で伸ばす(大きいほど遠くまで聞こえる)。
			X3DAUDIO_DISTANCE_CURVE_POINT points[3] = { { 0.0f, 1.0f }, { minD / maxD, 1.0f }, { 1.0f, 0.0f } };
			X3DAUDIO_DISTANCE_CURVE curve{ points, 3 };

			X3DAUDIO_LISTENER listener{};
			listener.OrientFront = X3DAUDIO_VECTOR(m.listener.front.x, m.listener.front.y, m.listener.front.z);
			listener.OrientTop = X3DAUDIO_VECTOR(m.listener.up.x, m.listener.up.y, m.listener.up.z);
			listener.Position = X3DAUDIO_VECTOR(m.listener.position.x, m.listener.position.y, m.listener.position.z);

			X3DAUDIO_EMITTER emitter{};
			emitter.ChannelCount = 1;
			emitter.OrientFront = X3DAUDIO_VECTOR(0.0f, 0.0f, 1.0f);
			emitter.OrientTop = X3DAUDIO_VECTOR(0.0f, 1.0f, 0.0f);
			emitter.Position = X3DAUDIO_VECTOR(position.x, position.y, position.z);
			emitter.pVolumeCurve = &curve;
			emitter.CurveDistanceScaler = maxD * (distanceScale > 0.01f ? distanceScale : 0.01f);
			emitter.DopplerScaler = 1.0f;

			float result[2] = { 0.0f, 0.0f };
			X3DAUDIO_DSP_SETTINGS dsp{};
			dsp.SrcChannelCount = 1;
			dsp.DstChannelCount = 2;
			dsp.pMatrixCoefficients = result;
			X3DAudioCalculate(m.x3d, &listener, &emitter, X3DAUDIO_CALCULATE_MATRIX, &dsp);
			matrix[0] = result[0];
			matrix[1] = result[1];
		}
		if (matrix[0] != v.lastMatrix[0] || matrix[1] != v.lastMatrix[1]) {
			v.voice->SetOutputMatrix(m.submix[static_cast<int>(v.bus)], 1, 2, matrix);
			v.lastMatrix[0] = matrix[0];
			v.lastMatrix[1] = matrix[1];
		}
	}

	void XAudio2Backend::SetListener(const ListenerPose& pose)
	{
		m_impl->listener = pose;
	}

	void XAudio2Backend::SetBusVolume(Bus bus, float volume)
	{
		Impl& m = *m_impl;
		const int i = static_cast<int>(bus);
		if (i >= 0 && i < static_cast<int>(Bus::Count) && m.submix[i]) {
			m.submix[i]->SetVolume(volume < 0.0f ? 0.0f : volume);
		}
	}

	void XAudio2Backend::SetMasterVolume(float volume)
	{
		if (m_impl->master) {
			m_impl->master->SetVolume(volume < 0.0f ? 0.0f : volume);
		}
	}

	void XAudio2Backend::Update(float)
	{
		// 声の寿命はIsVoiceFinished(毎フレームの問い合わせ)で見る。ここですることは無い。
	}

	void XAudio2Backend::Shutdown()
	{
		Impl& m = *m_impl;
		if (m.shutDown) return;
		m.shutDown = true;
		// 破棄の順: 声 → サブミックス → マスター → XAudio2本体。波形のメモリは声が全て無くなってから消す。
		for (Impl::Vc& v : m.voices) {
			if (v.used && v.voice) {
				v.voice->Stop(0);
				v.voice->DestroyVoice();
			}
			v = Impl::Vc{};
		}
		for (IXAudio2SubmixVoice*& s : m.submix) {
			if (s) {
				s->DestroyVoice();
				s = nullptr;
			}
		}
		if (m.master) {
			m.master->DestroyVoice();
			m.master = nullptr;
		}
		if (m.xa2) {
			m.xa2->StopEngine();
			m.xa2.Reset();
		}
		m.buffers.clear();
		if (m.comOwned) {
			CoUninitialize();	// 自分のCoInitializeExが成功したときだけ
			m.comOwned = false;
		}
	}

} // namespace Sound
