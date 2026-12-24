#include "BoostFxSim.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "FxSimHash.h"
#include "defs/BoostEffect.h"

namespace {
	constexpr float kDt = 1.0f / 65.0f;				// 通常の1フレーム(headlessのSTEPと同じ)
	constexpr float kSupersonicThreshold = 22.0f;	// Car::GetSupersonicThreshold()の既定
	constexpr int kMaxFrames = 4000;

	// 排気口の位置(車のローカル座標)。実物はCarModel(GPUのモデルを読んだ後でないと決まらない)から取るので、
	// ここでは固定の値を使う(検証用なので、エフェクトの動きを決める入力として固定されていれば足りる)。
	const Vector3 kNozzleLocal(0.0f, -0.10f, -0.75f);

	// 1台分の入力(読むだけ)。エフェクトの実装によらない形で持つ。
	struct Sample {
		int slot = 0;
		bool boosting = false;
		Vector3 position;
		Quaternion rotation;
		Vector3 velocity;
	};

	struct Frame {
		float dt = kDt;
		int count = 0;
		Sample cars[4];
		Vector3 camera;
	};

	// シナリオの中で車を動かすための簡単な物体。位置を速度で積分し、姿勢はヨー・ピッチ・ロールで決める。
	struct Body {
		Vector3 pos;
		float yaw = 0.0f;
		float pitch = 0.0f;
		float roll = 0.0f;
		float speed = 0.0f;
	};

	Sample MakeSample(int slot, bool boosting, const Body& b)
	{
		Sample s;
		s.slot = slot;
		s.boosting = boosting;
		s.position = b.pos;
		s.rotation = Quaternion::CreateFromYawPitchRoll(b.yaw, b.pitch, b.roll);
		s.velocity = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), s.rotation) * b.speed;
		return s;
	}

	void Advance(Body& b, const Sample& s, float dt) { b.pos += s.velocity * dt; }

	void SetCamera(Frame& f)
	{
		f.camera = f.count > 0 ? f.cars[0].position + Vector3(4.0f, 2.5f, -6.0f) : Vector3(0.0f, 2.5f, -6.0f);
	}

	// 超音速のシナリオの速度の山谷。20.5〜22.6付近でヒステリシス(開始22.0・OFF21.0)の内側を通る。
	float SupersonicSpeed(float t)
	{
		if (t < 2.0f)  return 15.0f + 11.0f * (t / 2.0f);
		if (t < 3.5f)  return 26.0f;
		if (t < 6.0f)  return 26.0f - 5.5f * ((t - 3.5f) / 2.5f);
		if (t < 7.0f)  return 20.5f + 1.0f * (t - 6.0f);
		if (t < 8.0f)  return 21.5f + 1.1f * (t - 7.0f);
		return 22.6f;
	}

	struct Scenario {
		const char* name;
		int defaultFrames;
		void (*build)(int frames, std::vector<Frame>& out);
	};

	// 直進して加速し続けるブースト(煙・火花。後半は超音速の筋も)。
	void BuildCruise(int frames, std::vector<Frame>& out)
	{
		Body b;
		b.pos = Vector3(0.0f, 0.3f, -45.0f);
		for (int f = 0; f < frames; ++f) {
			const float t = static_cast<float>(f) * kDt;
			b.speed = std::min(23.0f, 5.0f + 6.0f * t);
			Frame fr;
			fr.count = 1;
			fr.cars[0] = MakeSample(0, true, b);
			SetCamera(fr);
			out.push_back(fr);
			Advance(b, fr.cars[0], kDt);
		}
	}

	// ブーストなしで超音速をまたぐ(筋の判定のON/OFFとヒステリシス、強さの立ち上がり・消え際)。
	void BuildSupersonic(int frames, std::vector<Frame>& out)
	{
		Body b;
		b.pos = Vector3(-3.0f, 0.3f, -48.0f);
		for (int f = 0; f < frames; ++f) {
			const float t = static_cast<float>(f) * kDt;
			b.speed = SupersonicSpeed(t);
			Frame fr;
			fr.count = 1;
			fr.cars[0] = MakeSample(0, false, b);
			SetCamera(fr);
			out.push_back(fr);
			Advance(b, fr.cars[0], kDt);
		}
	}

	// 曲がりながらブースト+超音速(姿勢が変わる。排気口の向きと筋の発生位置が動く)。
	void BuildBoostTurn(int frames, std::vector<Frame>& out)
	{
		Body b;
		b.pos = Vector3(5.0f, 1.0f, -40.0f);
		for (int f = 0; f < frames; ++f) {
			const float t = static_cast<float>(f) * kDt;
			b.speed = 12.0f + 11.0f * std::min(1.0f, t);
			b.yaw += 0.9f * std::cos(1.3f * t) * kDt;
			b.pitch = 0.15f * std::sin(0.7f * t);
			b.roll = 0.3f * std::sin(0.9f * t);
			Frame fr;
			fr.count = 1;
			fr.cars[0] = MakeSample(0, true, b);
			SetCamera(fr);
			out.push_back(fr);
			Advance(b, fr.cars[0], kDt);
		}
	}

	// ブーストの入り切りの繰り返し(押していない間は出さない・残った粒子は自然に消える)。
	void BuildToggle(int frames, std::vector<Frame>& out)
	{
		Body b;
		b.pos = Vector3(0.0f, 0.3f, -30.0f);
		for (int f = 0; f < frames; ++f) {
			const float t = static_cast<float>(f) * kDt;
			b.speed = 12.0f + 8.0f * std::sin(0.5f * t);
			const bool boosting = ((f / 20) % 2 == 0) || (f % 97 < 7);
			Frame fr;
			fr.count = 1;
			fr.cars[0] = MakeSample(0, boosting, b);
			SetCamera(fr);
			out.push_back(fr);
			Advance(b, fr.cars[0], kDt);
		}
	}

	// テレポート(リセット等)をまたぐ: 4mを超える移動では補間しない、4m以内は補間する。
	void BuildTeleport(int frames, std::vector<Frame>& out)
	{
		Body b;
		b.pos = Vector3(0.0f, 0.3f, -45.0f);
		b.speed = 20.0f;
		for (int f = 0; f < frames; ++f) {
			if (f == 150) b.pos += Vector3(25.0f, 0.0f, 0.0f);
			if (f == 300) b.pos += Vector3(0.0f, 0.0f, 3.0f);
			if (f == 400) b.pos += Vector3(0.0f, 5.0f, 0.0f);
			b.speed = (f >= 200 && f < 330) ? 24.0f : 20.0f;
			Frame fr;
			fr.count = 1;
			fr.cars[0] = MakeSample(0, true, b);
			SetCamera(fr);
			out.push_back(fr);
			Advance(b, fr.cars[0], kDt);
		}
	}

	// 2台(スロット0と1)。2台目は途中から現れ、途中で消える(居ない間は状態をリセットする)。
	void BuildTwoCars(int frames, std::vector<Frame>& out)
	{
		Body a, c;
		a.pos = Vector3(0.0f, 0.3f, -45.0f);
		a.speed = 20.0f;
		c.pos = Vector3(8.0f, 0.3f, 40.0f);
		c.yaw = 3.14159265f;
		for (int f = 0; f < frames; ++f) {
			Frame fr;
			fr.count = 0;
			fr.cars[fr.count++] = MakeSample(0, true, a);
			const bool present1 = (f >= 100 && f < 340);
			if (present1) {
				c.speed = (f < 250) ? 18.0f : 24.0f;
				fr.cars[fr.count++] = MakeSample(1, f < 250, c);
			}
			SetCamera(fr);
			out.push_back(fr);
			Advance(a, fr.cars[0], kDt);
			if (present1) Advance(c, fr.cars[1], kDt);
		}
	}

	// 4台(上限kMaxCars)。粒子の上限(煙32・火花48・筋32)に当たる。
	void BuildFourCars(int frames, std::vector<Frame>& out)
	{
		Body bodies[4];
		const float speeds[4] = { 14.0f, 18.0f, 23.0f, 25.0f };
		for (int i = 0; i < 4; ++i) {
			bodies[i].pos = Vector3(-9.0f + 6.0f * static_cast<float>(i), 0.3f, -45.0f);
			bodies[i].speed = speeds[i];
			bodies[i].yaw = 0.05f * static_cast<float>(i);
		}
		for (int f = 0; f < frames; ++f) {
			Frame fr;
			fr.count = 4;
			for (int i = 0; i < 4; ++i) {
				fr.cars[i] = MakeSample(i, i != 1 || f > 60, bodies[i]);
			}
			SetCamera(fr);
			out.push_back(fr);
			for (int i = 0; i < 4; ++i) Advance(bodies[i], fr.cars[i], kDt);
		}
	}

	// dtがばらつく(0.05秒のクランプ、細かいdt、大きなdt)。
	void BuildDtMix(int frames, std::vector<Frame>& out)
	{
		const float dts[8] = { 0.0154f, 0.0154f, 0.0300f, 0.0020f, 0.2000f, 0.0154f, 0.0500f, 0.0010f };
		Body b;
		b.pos = Vector3(0.0f, 0.3f, -45.0f);
		b.speed = 24.0f;
		for (int f = 0; f < frames; ++f) {
			const float dt = dts[f % 8];
			Frame fr;
			fr.dt = dt;
			fr.count = 1;
			fr.cars[0] = MakeSample(0, true, b);
			SetCamera(fr);
			out.push_back(fr);
			Advance(b, fr.cars[0], std::min(dt, 0.05f));
		}
	}

	// ほぼ止まったままブースト(速さ0.5m/s以下の筋は出さない・煙と火花は後ろへ出る)と、ゆっくり動く区間。
	void BuildIdle(int frames, std::vector<Frame>& out)
	{
		Body b;
		b.pos = Vector3(0.0f, 0.3f, 0.0f);
		for (int f = 0; f < frames; ++f) {
			b.speed = (f < 120) ? 0.0f : (f < 200 ? 0.3f : 3.0f);
			Frame fr;
			fr.count = 1;
			fr.cars[0] = MakeSample(0, true, b);
			SetCamera(fr);
			out.push_back(fr);
			Advance(b, fr.cars[0], kDt);
		}
	}

	const Scenario kScenarios[] = {
		{ "cruise",     400, BuildCruise },
		{ "supersonic", 700, BuildSupersonic },
		{ "boost_turn", 600, BuildBoostTurn },
		{ "toggle",     480, BuildToggle },
		{ "teleport",   450, BuildTeleport },
		{ "twocars",    480, BuildTwoCars },
		{ "fourcars",   360, BuildFourCars },
		{ "dtmix",      500, BuildDtMix },
		{ "idle",       300, BuildIdle },
	};

	void AddHash(FxSim::Hash& acc, uint64_t v)
	{
		acc.U32(static_cast<uint32_t>(v & 0xFFFFFFFFu));
		acc.U32(static_cast<uint32_t>(v >> 32));
	}

	void HashInputs(FxSim::Hash& h, const Frame& fr)
	{
		h.F32(fr.dt);
		h.I32(fr.count);
		for (int i = 0; i < fr.count; ++i) {
			const Sample& s = fr.cars[i];
			h.I32(s.slot);
			h.Bool(s.boosting);
			h.V3(s.position);
			h.F32(s.rotation.x); h.F32(s.rotation.y); h.F32(s.rotation.z); h.F32(s.rotation.w);
			h.V3(s.velocity);
		}
		h.V3(fr.camera);
	}
}

// ここから先が、エフェクトの実装(BoostEffect)に依存する部分。シナリオ・ハッシュの計算は上と共通。
std::string BoostFxSim::Run(const std::string& scenario, int frames)
{
	if (scenario == "list" || scenario.empty()) {
		std::string names = "OK fx_sim_scenarios=";
		for (size_t i = 0; i < sizeof(kScenarios) / sizeof(kScenarios[0]); ++i) {
			names += (i ? "," : "");
			names += kScenarios[i].name;
		}
		return names;
	}
	const Scenario* sc = nullptr;
	for (const Scenario& s : kScenarios) {
		if (scenario == s.name) {
			sc = &s;
			break;
		}
	}
	if (!sc) {
		return "ERR unknown_scenario";
	}
	const int n = std::clamp(frames > 0 ? frames : sc->defaultFrames, 1, kMaxFrames);
	std::vector<Frame> script;
	script.reserve(static_cast<size_t>(n));
	sc->build(n, script);

	// 作業用のインスタンス(EffectSystemが持つ動いているものとは別。粒子は空から始める)。共有の乱数は SimSession が退避・復元する。
	BoostEffect effect;
	BoostEffect::SimSession session(effect);
	FxSim::Hash inputAcc, stateAcc, batchAcc;
	int maxParticles = 0;
	int gateFrames = 0;
	double envSum = 0.0;
	for (const Frame& fr : script) {
		BoostEffect::CarState states[4];
		for (int i = 0; i < fr.count; ++i) {
			BoostEffect::CarState& st = states[i];
			st.slot = fr.cars[i].slot;
			st.boosting = fr.cars[i].boosting;
			st.position = fr.cars[i].position;
			st.rotation = fr.cars[i].rotation;
			st.velocity = fr.cars[i].velocity;
			st.nozzleLocal = kNozzleLocal;
			st.supersonicThreshold = kSupersonicThreshold;
		}
		HashInputs(inputAcc, fr);
		session.Step(fr.dt, states, fr.count);

		FxSim::Hash hs;
		session.HashState(hs);
		AddHash(stateAcc, hs.Value());
		FxSim::Hash hb;
		session.HashBatches(fr.camera, hb);
		AddHash(batchAcc, hb.Value());

		const BoostEffect::Stats st = session.GetStats();
		maxParticles = std::max(maxParticles, st.particles);
		gateFrames += st.ssGate[0] ? 1 : 0;
		envSum += static_cast<double>(st.ssEnv[0]);
	}

	char buf[512];
	std::snprintf(buf, sizeof(buf),
		"OK fx_sim scenario=%s frames=%d input_hash=%016llx state_hash=%016llx batch_hash=%016llx max_particles=%d final_particles=%d gate_frames=%d env_sum=%.6f",
		sc->name, n,
		static_cast<unsigned long long>(inputAcc.Value()), static_cast<unsigned long long>(stateAcc.Value()),
		static_cast<unsigned long long>(batchAcc.Value()),
		maxParticles, session.GetStats().particles, gateFrames, envSum);
	return buf;
}
