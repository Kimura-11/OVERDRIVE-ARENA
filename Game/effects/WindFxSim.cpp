#include "WindFxSim.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <vector>
#include "FxSimHash.h"
#include "defs/BoostEffect.h"
#include "defs/SupersonicWindEffect.h"
#include "defs/SupersonicWindParams.h"

namespace {
	constexpr float kDt = 1.0f / 65.0f;
	constexpr float kThreshold = 22.0f;		// Car::GetSupersonicThreshold() の既定値
	constexpr int kMaxFrames = 4000;
	constexpr int kCars = EffectFrameState::kMaxCars;

	struct SimCar {
		int slot = 0;
		Vector3 pos;
		Quaternion rot = Quaternion::Identity;
		Vector3 vel;
	};
	struct SimFrame {
		float dt = kDt;
		int count = 0;
		SimCar cars[kCars];
		int focus = 0;
		bool clear = false;		// このフレームの前に Clear(リプレイの開始・終了と同じ)
		bool grounded = true;	// 車が面の上にいる(線が面より下へ入っていないかを調べる)
	};
	using Builder = void (*)(int n, std::vector<SimFrame>& out);
	struct Scenario {
		const char* name;
		int defaultFrames;
		Builder build;
	};

	float WrapZ(float z)
	{
		while (z > 40.0f) z -= 80.0f;
		while (z < -40.0f) z += 80.0f;
		return z;
	}

	// 車の向きの基底(右・上・前)から姿勢を作る(行ベクトルの規約: (1,0,0)→右、(0,1,0)→上、(0,0,1)→前)。
	Quaternion Basis(const Vector3& right, const Vector3& up, const Vector3& fwd)
	{
		const Matrix4x4 m(right.x, right.y, right.z, 0.0f, up.x, up.y, up.z, 0.0f, fwd.x, fwd.y, fwd.z, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f);
		return Quaternion::CreateFromRotationMatrix(m);
	}

	SimCar FloorCar(int slot, float x, float z, float speed)
	{
		SimCar c;
		c.slot = slot;
		c.pos = Vector3(x, SupersonicWindEffect::kRestHeight, z);
		c.vel = Vector3(0.0f, 0.0f, speed);
		return c;
	}

	// 床を +Z へ走る1台。速さは speedOf(フレーム)。位置は積分して -40〜40 で折り返す(折り返しは位置の飛び)。
	template <typename F>
	void BuildFloorOne(int n, std::vector<SimFrame>& out, F speedOf)
	{
		float z = -40.0f;
		for (int f = 0; f < n; ++f) {
			SimFrame fr;
			const float v = speedOf(f);
			z = WrapZ(z + v * kDt);
			fr.cars[fr.count++] = FloorCar(0, 0.0f, z, v);
			out.push_back(fr);
		}
	}

	// 0〜100で 0→25m/s、300まで25(超音速)、その後20(抜ける)。
	void BuildStraight(int n, std::vector<SimFrame>& out)
	{
		BuildFloorOne(n, out, [](int f) { return f < 100 ? 25.0f * static_cast<float>(f) / 100.0f : (f < 300 ? 25.0f : 20.0f); });
	}
	// しきい値の境目: 21.9(出ない)→22.0(ONになる)→21.5(ヒステリシスでONのまま)→20.99(OFF)。
	void BuildThreshold(int n, std::vector<SimFrame>& out)
	{
		BuildFloorOne(n, out, [](int f) { return f < 100 ? 21.9f : (f < 200 ? 22.0f : (f < 300 ? 21.5f : 20.99f)); });
	}
	// 2台。focus の車は遅く、見ていない車だけが超音速。
	void BuildTwoCars(int n, std::vector<SimFrame>& out, float v0, float v1, int focusA, int focusB)
	{
		float z0 = -30.0f, z1 = -20.0f;
		for (int f = 0; f < n; ++f) {
			SimFrame fr;
			z0 = WrapZ(z0 + v0 * kDt);
			z1 = WrapZ(z1 + v1 * kDt);
			fr.cars[fr.count++] = FloorCar(0, -12.0f, z0, v0);
			fr.cars[fr.count++] = FloorCar(1, 12.0f, z1, v1);
			fr.focus = (f < n / 2) ? focusA : focusB;
			out.push_back(fr);
		}
	}
	void BuildNonFocus(int n, std::vector<SimFrame>& out) { BuildTwoCars(n, out, 5.0f, 25.0f, 0, 0); }
	void BuildFocus1(int n, std::vector<SimFrame>& out) { BuildTwoCars(n, out, 5.0f, 25.0f, 1, 1); }
	void BuildSwitch(int n, std::vector<SimFrame>& out) { BuildTwoCars(n, out, 25.0f, 25.0f, 0, 1); }
	void BuildNoFocus(int n, std::vector<SimFrame>& out)
	{
		BuildFloorOne(n, out, [](int) { return 25.0f; });
		for (SimFrame& fr : out) fr.focus = -1;
	}
	// リプレイの開始・終了と同じ Clear を2回挟み(位置も飛ぶ)、ヒステリシスの帯(21〜22m/s)の速さで判定を比べる。
	void BuildReplay(int n, std::vector<SimFrame>& out)
	{
		float z0 = -30.0f, z1 = -20.0f;
		for (int f = 0; f < n; ++f) {
			SimFrame fr;
			const float v0 = f < 100 ? 23.0f : (f < 200 ? 21.5f : (f < 300 ? 22.5f : (f < 400 ? 21.5f : 20.0f)));
			const float v1 = f < 100 ? 22.5f : (f < 150 ? 21.5f : (f < 250 ? 22.3f : (f < 350 ? 21.6f : 23.0f)));
			if (f == 100 || f == 300) {
				fr.clear = true;
				z0 = WrapZ(z0 + 25.0f);
				z1 = WrapZ(z1 + 25.0f);
			}
			z0 = WrapZ(z0 + v0 * kDt);
			z1 = WrapZ(z1 + v1 * kDt);
			fr.cars[fr.count++] = FloorCar(0, -10.0f, z0, v0);
			fr.cars[fr.count++] = FloorCar(1, 10.0f, z1, v1);
			fr.focus = 0;
			out.push_back(fr);
		}
	}
	// 超音速のまま、150〜249 は dt=0(ポーズ)。
	void BuildPause(int n, std::vector<SimFrame>& out)
	{
		BuildFloorOne(n, out, [](int) { return 25.0f; });
		for (int f = 150; f < std::min(n, 250); ++f) {
			out[static_cast<size_t>(f)].dt = 0.0f;
			out[static_cast<size_t>(f)].cars[0].pos = out[149].cars[0].pos;
		}
	}
	// 面の上を +Z へ25m/sで走る1台(壁・天井)。
	void BuildSurface(int n, std::vector<SimFrame>& out, const Vector3& center, const Vector3& up)
	{
		const Vector3 fwd(0.0f, 0.0f, 1.0f);
		const Quaternion rot = Basis(up.Cross(fwd), up, fwd);
		float z = -30.0f;
		for (int f = 0; f < n; ++f) {
			SimFrame fr;
			z = WrapZ(z + 25.0f * kDt);
			SimCar c;
			c.slot = 0;
			c.pos = Vector3(center.x, center.y, z);
			c.rot = rot;
			c.vel = fwd * 25.0f;
			fr.cars[fr.count++] = c;
			out.push_back(fr);
		}
	}
	void BuildWall(int n, std::vector<SimFrame>& out) { BuildSurface(n, out, Vector3(41.0f - SupersonicWindEffect::kRestHeight, 8.0f, 0.0f), Vector3(-1.0f, 0.0f, 0.0f)); }
	void BuildCeiling(int n, std::vector<SimFrame>& out) { BuildSurface(n, out, Vector3(0.0f, 20.0f - SupersonicWindEffect::kRestHeight, 0.0f), Vector3(0.0f, -1.0f, 0.0f)); }
	// 空中: 傾いた車が斜め上へ約23.4m/s。
	void BuildAir(int n, std::vector<SimFrame>& out)
	{
		const Quaternion rot = Quaternion::CreateFromYawPitchRoll(0.7f, 0.4f, 0.3f);
		for (int f = 0; f < n; ++f) {
			SimFrame fr;
			SimCar c;
			c.slot = 0;
			c.pos = Vector3(0.0f, 10.0f, 0.0f);
			c.rot = rot;
			c.vel = Vector3(14.0f, 8.0f, 17.0f);
			fr.cars[fr.count++] = c;
			fr.grounded = false;
			out.push_back(fr);
		}
	}
	// 超音速のまま、200 で位置が30m飛ぶ(Clear なし)。
	void BuildTeleport(int n, std::vector<SimFrame>& out)
	{
		float z = -40.0f;
		for (int f = 0; f < n; ++f) {
			SimFrame fr;
			if (f == 200) z = WrapZ(z + 30.0f);
			z = WrapZ(z + 25.0f * kDt);
			fr.cars[fr.count++] = FloorCar(0, 0.0f, z, 25.0f);
			out.push_back(fr);
		}
	}

	const Scenario kScenarios[] = {
		{ "straight",  650, BuildStraight },
		{ "threshold", 500, BuildThreshold },
		{ "nonfocus",  300, BuildNonFocus },
		{ "focus1",    300, BuildFocus1 },
		{ "nofocus",   300, BuildNoFocus },
		{ "switch",    400, BuildSwitch },
		{ "replay",    500, BuildReplay },
		{ "pause",     350, BuildPause },
		{ "wall",      400, BuildWall },
		{ "ceiling",   400, BuildCeiling },
		{ "air",       400, BuildAir },
		{ "teleport",  400, BuildTeleport },
	};

	bool ParseFault(const std::string& s, SupersonicWindEffect::TestFault& out)
	{
		using F = SupersonicWindEffect::TestFault;
		struct Entry { const char* name; F f; };
		const Entry table[] = {
			{ "none", F::None }, { "threshold", F::Threshold }, { "hysteresis", F::Hysteresis }, { "focus", F::Focus },
			{ "noclear", F::NoClear }, { "width", F::Width }, { "exit", F::Exit }, { "region", F::Region },
			{ "pause", F::Pause }, { "nospawn", F::NoSpawn },
		};
		for (const Entry& e : table) {
			if (s == e.name) {
				out = e.f;
				return true;
			}
		}
		return false;
	}

	// この実行の間だけ一時スイッチ・太さ・壊し方を変え、終わったら元に戻す。
	class OptionScope {
	public:
		OptionScope()
			: m_widthPx(SupersonicWindParams::Get().widthPx), m_fault(SupersonicWindEffect::Fault())
		{
		}
		~OptionScope()
		{
			SupersonicWindParams::Get().widthPx = m_widthPx;
			SupersonicWindEffect::Fault() = m_fault;
		}
	private:
		float m_widthPx;
		SupersonicWindEffect::TestFault m_fault;
	};

	void AddHash(FxSim::Hash& acc, uint64_t v)
	{
		acc.U32(static_cast<uint32_t>(v & 0xFFFFFFFFu));
		acc.U32(static_cast<uint32_t>(v >> 32));
	}
}

std::string WindFxSim::Run(const std::string& scenario, int frames, const Options& options)
{
	if (scenario == "list" || scenario.empty()) {
		std::string names = "OK wind_sim_scenarios=";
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
	SupersonicWindEffect::TestFault fault = SupersonicWindEffect::TestFault::None;
	if (!ParseFault(options.fault, fault)) {
		return "ERR unknown_fault";
	}

	OptionScope scope;
	if (options.widthPx >= 0.0f) SupersonicWindParams::Get().widthPx = options.widthPx;
	SupersonicWindEffect::Fault() = fault;

	const int n = std::clamp(frames > 0 ? frames : sc->defaultFrames, 1, kMaxFrames);
	std::vector<SimFrame> script;
	script.reserve(static_cast<size_t>(n));
	sc->build(n, script);

	const SupersonicWindParams& p = SupersonicWindParams::Get();
	float aMin = p.aheadMin, aMax = p.aheadMax;
	const float farLimit = std::max(std::fabs(aMin), std::fabs(aMax)) + std::max(p.radiusMin, p.radiusMax) + 0.01f;
	const float projScaleY = 1.0f / (std::tan(55.0f * 3.14159265f / 180.0f) / (16.0f / 9.0f));	// 水平FOV110・16:9 の縦の倍率
	const float viewportHeight = 720.0f;

	// 作業用のインスタンス(動いている演出とは別)。BoostEffect は FX_SIM と同じ SimSession(共有の乱数・粒子を退避して戻す)。
	SupersonicWindEffect wind;
	BoostEffect boost;
	BoostEffect::SimSession boostSession(boost);

	FxSim::Hash stateAcc, batchAcc;
	std::vector<Fx::ParticleInstance> insts;
	int gateFrames = 0, linesMax = 0, nonFocus = 0, regionViol = 0, farCount = 0, gateMismatch = 0, clearLines = 0, clearGate = 0;
	int pauseChanged = 0, linesBeforeGate = 0;
	double linesSumGate = 0.0;
	float widthErr = 0.0f, alphaMax = 0.0f;
	std::string transitions;
	int transitionCount = 0;
	int prevFocus = -100;
	bool prevGate = false;
	bool seenGateOn = false;
	int lastOffFrame = -1;
	int zeroAfterExit = -2;	// -2 = 抜けていない、-1 = 抜けた後に0本にならなかった

	for (int f = 0; f < n; ++f) {
		const SimFrame& fr = script[static_cast<size_t>(f)];
		if (fr.clear) {
			// リプレイの開始・終了(EffectSystem::ResetForNewScene が条件が続く型の Clear を呼ぶ)と同じ。
			// BoostEffect は変えないので、SimSession の「車がいないフレーム(dt=0)」で同じ状態(判定・強さが0)にする。
			wind.Clear();
			boostSession.Step(0.0f, nullptr, 0);
			clearLines += static_cast<int>(wind.Lines().size());
			for (int s = 0; s < kCars; ++s) clearGate += wind.Gate(s) ? 1 : 0;
		}

		EffectFrameState frame;
		BoostEffect::CarState states[kCars];
		for (int i = 0; i < fr.count; ++i) {
			EffectCarState& cs = frame.cars[frame.carCount++];
			cs.slot = fr.cars[i].slot;
			cs.boosting = false;
			cs.position = fr.cars[i].pos;
			cs.rotation = fr.cars[i].rot;
			cs.velocity = fr.cars[i].vel;
			cs.nozzleLocal = Vector3(0.0f, 0.0f, -0.6f);
			cs.supersonicThreshold = kThreshold;
			states[i] = cs;
		}
		frame.focusSlot = fr.focus;
		// カメラ: 見ている車(無ければ1台目)の3m後ろ・0.9m上から車を見る。
		const SimCar& camCar = fr.cars[0];
		const SimCar* target = &camCar;
		for (int i = 0; i < fr.count; ++i) if (fr.cars[i].slot == fr.focus) target = &fr.cars[i];
		const Vector3 carFwd = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), target->rot);
		frame.cameraValid = true;
		frame.cameraPosition = target->pos - carFwd * 3.0f + Vector3(0.0f, 0.9f, 0.0f);
		Vector3 camFwd = target->pos - frame.cameraPosition;
		camFwd.Normalize();
		frame.cameraForward = camFwd;
		frame.cameraProjScaleY = projScaleY;
		frame.viewportHeight = viewportHeight;

		FxSim::Hash before;
		if (fr.dt == 0.0f) wind.HashState(before);

		boostSession.Step(fr.dt, states, fr.count);
		wind.UpdateCore(fr.dt, frame);

		if (fr.dt == 0.0f) {
			FxSim::Hash after;
			wind.HashState(after);
			if (after.Value() != before.Value()) ++pauseChanged;
		}

		// 判定が BoostEffect と一致するか(いる車ぜんぶ)。
		const BoostEffect::Stats bs = boostSession.GetStats();
		for (int i = 0; i < fr.count; ++i) {
			const int s = fr.cars[i].slot;
			if (wind.Gate(s) != bs.ssGate[s]) ++gateMismatch;
		}

		const int lines = static_cast<int>(wind.Lines().size());
		linesMax = std::max(linesMax, lines);

		// 見ている車の判定の切り替わり。
		if (fr.focus >= 0) {
			const bool g = wind.Gate(fr.focus);
			if (fr.focus != prevFocus) {
				prevGate = false;
				prevFocus = fr.focus;
			}
			if (g != prevGate) {
				if (transitionCount < 16) {
					transitions += (transitions.empty() ? "" : ",") + std::to_string(f) + ":" + (g ? "1" : "0");
				}
				++transitionCount;
				if (!g) {
					lastOffFrame = f;
					zeroAfterExit = -1;	// 0本になるのを待つ
				}
				prevGate = g;
			}
			if (g) {
				++gateFrames;
				linesSumGate += lines;
				seenGateOn = true;
			}
		}
		if (!seenGateOn && lines > 0) ++linesBeforeGate;
		if (zeroAfterExit == -1 && lines == 0) {
			zeroAfterExit = f - lastOffFrame;
		}

		// このフレームに出た線(年齢がちょうど dt)を調べる。
		for (const SupersonicWindEffect::Line& line : wind.Lines()) {
			if (fr.dt <= 0.0f || line.age != fr.dt) continue;
			if (line.ownerSlot != fr.focus) ++nonFocus;
			const SimCar* owner = nullptr;
			for (int i = 0; i < fr.count; ++i) if (fr.cars[i].slot == line.ownerSlot) owner = &fr.cars[i];
			const Vector3 e0 = line.pos - line.axis * (line.length * 0.5f);
			const Vector3 e1 = line.pos + line.axis * (line.length * 0.5f);
			bool bad = !SupersonicWindEffect::InsideArena(e0) || !SupersonicWindEffect::InsideArena(e1);
			if (owner && fr.grounded) {
				const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), owner->rot);
				const Vector3 base = owner->pos - up * SupersonicWindEffect::kRestHeight;
				if ((e0 - base).Dot(up) < -1.0e-3f || (e1 - base).Dot(up) < -1.0e-3f) bad = true;
			}
			if (bad) ++regionViol;
			if (owner && (line.pos - owner->pos).Length() > farLimit) ++farCount;
		}

		// 太さ(画面のpx)と濃さ。
		wind.BuildInstances(insts);
		const SupersonicWindEffect::CameraInfo& cam = wind.Camera();
		const float factor = SupersonicWindEffect::kQuadWidth;
		const float expectedPx = std::max(1.0f, p.widthPx);
		FxSim::Hash hb;
		for (const Fx::ParticleInstance& inst : insts) {
			const Vector3 c(inst.center[0], inst.center[1], inst.center[2]);
			const float depth = (c - cam.position).Dot(cam.forward);
			const float pxPerMeter = cam.projScaleY * cam.viewportHeight * 0.5f / depth;
			const float px = 2.0f * inst.halfWidth * pxPerMeter / factor;
			widthErr = std::max(widthErr, std::fabs(px - expectedPx));
			alphaMax = std::max(alphaMax, inst.color[3]);
			for (float v : inst.center) hb.F32(v);
			hb.F32(inst.halfWidth);
			for (float v : inst.axis) hb.F32(v);
			hb.F32(inst.halfLength);
			for (float v : inst.color) hb.F32(v);
		}
		AddHash(batchAcc, hb.Value());
		FxSim::Hash hs;
		wind.HashState(hs);
		AddHash(stateAcc, hs.Value());
	}

	char buf[1024];
	std::snprintf(buf, sizeof(buf),
		"OK wind_sim scenario=%s frames=%d fault=%s state_hash=%016llx batch_hash=%016llx gate_frames=%d transitions=%s "
		"lines_max=%d lines_avg_gate=%.3f lines_final=%d spawned=%u nonfocus=%d region_viol=%d far=%d width_err=%.5f alpha_max=%.4f "
		"gate_mismatch=%d clear_lines=%d clear_gate=%d pause_changed=%d zero_after_exit=%d lines_before_gate=%d",
		sc->name, n, options.fault.c_str(),
		static_cast<unsigned long long>(stateAcc.Value()), static_cast<unsigned long long>(batchAcc.Value()),
		gateFrames, transitions.empty() ? "-" : transitions.c_str(),
		linesMax, gateFrames > 0 ? linesSumGate / gateFrames : 0.0, static_cast<int>(wind.Lines().size()), wind.SpawnedCount(),
		nonFocus, regionViol, farCount, widthErr, alphaMax,
		gateMismatch, clearLines, clearGate, pauseChanged, zeroAfterExit, linesBeforeGate);
	return buf;
}
