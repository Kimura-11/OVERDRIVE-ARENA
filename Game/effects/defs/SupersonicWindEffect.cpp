#include "SupersonicWindEffect.h"
#include <algorithm>
#include <cmath>
#include "SupersonicWindParams.h"
#include "BoostEffectParams.h"
#include "../EffectArenaInfo.h"
#include "../FxSimHash.h"
#include "../../gameplay/SupersonicGate.h"
#include "../../system/Logger.h"
#include "../../system/renderer.h"

namespace {
	// EffectSystem が持つ(動いている)インスタンス。PeekStats が読む。WIND_SIM の作業用インスタンスは登録しない。
	SupersonicWindEffect* g_live = nullptr;

	std::unique_ptr<ISustainedEffect> CreateSupersonicWind()
	{
		auto effect = std::make_unique<SupersonicWindEffect>();
		g_live = effect.get();
		return effect;
	}

	constexpr float kMinHeight = 0.05f;			// 走る面からの高さの下限[m]
	constexpr float kMinEndHeight = 0.02f;		// 線の両端が面より下へ入らない余裕[m]
	constexpr float kMinViewDepth = 0.3f;		// これよりカメラに近い線は描かない(頂点シェーダーも0.4〜1.2mで薄くする)
	constexpr int kSpawnAttempts = 12;			// 範囲の点を引き直す回数の上限(全部外れたらそのフレームは出さない)
	constexpr float kFallbackWorldWidth = 0.015f;	// カメラの値が無いときの見える線の幅[m]
	constexpr float kPi = 3.14159265358979f;

	float Smoothstep(float e0, float e1, float x)
	{
		const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	// 単位ベクトル dir に垂直な単位ベクトルを1本作る。
	Vector3 Perpendicular(const Vector3& dir)
	{
		const Vector3 helper = std::fabs(dir.y) < 0.9f ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
		Vector3 u = dir.Cross(helper);
		u.Normalize();
		return u;
	}

	// 細い線の画像(32x256、白で、アルファだけが形)。横(u)は山形、縦(v)は両端へ細く薄くなる。ミップは CPU で 2x2 の平均を重ねて作る。
	bool CreateLineTexture(Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& out)
	{
		constexpr int kW = 32;
		constexpr int kH = 256;
		std::vector<std::vector<float>> levels;
		std::vector<int> widths, heights;
		std::vector<float> base(static_cast<size_t>(kW * kH));
		for (int y = 0; y < kH; ++y) {
			const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(kH);
			const float taper = std::sin(kPi * v);
			const float sigma = 0.19f * (0.30f + 0.70f * taper);
			const float g0 = std::exp(-0.5f * (0.5f / sigma) * (0.5f / sigma));
			for (int x = 0; x < kW; ++x) {
				const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(kW);
				const float d = (u - 0.5f) / sigma;
				const float g = std::exp(-0.5f * d * d);
				const float across = std::max(0.0f, (g - g0) / (1.0f - g0));
				base[static_cast<size_t>(y * kW + x)] = across * std::pow(std::max(0.0f, taper), 0.8f);
			}
		}
		levels.push_back(base);
		widths.push_back(kW);
		heights.push_back(kH);
		while (widths.back() > 1 || heights.back() > 1) {
			const int w = widths.back();
			const int h = heights.back();
			const int nw = std::max(1, w / 2);
			const int nh = std::max(1, h / 2);
			const std::vector<float>& src = levels.back();
			std::vector<float> dst(static_cast<size_t>(nw * nh));
			for (int y = 0; y < nh; ++y) {
				for (int x = 0; x < nw; ++x) {
					float sum = 0.0f;
					for (int dy = 0; dy < 2; ++dy) {
						for (int dx = 0; dx < 2; ++dx) {
							const int sx = std::min(w - 1, x * 2 + dx);
							const int sy = std::min(h - 1, y * 2 + dy);
							sum += src[static_cast<size_t>(sy * w + sx)];
						}
					}
					dst[static_cast<size_t>(y * nw + x)] = sum * 0.25f;
				}
			}
			levels.push_back(std::move(dst));
			widths.push_back(nw);
			heights.push_back(nh);
		}

		std::vector<std::vector<uint8_t>> bytes(levels.size());
		std::vector<D3D11_SUBRESOURCE_DATA> init(levels.size());
		for (size_t i = 0; i < levels.size(); ++i) {
			bytes[i].resize(levels[i].size() * 4);
			for (size_t k = 0; k < levels[i].size(); ++k) {
				const float a = std::clamp(levels[i][k], 0.0f, 1.0f);
				bytes[i][k * 4 + 0] = 255;
				bytes[i][k * 4 + 1] = 255;
				bytes[i][k * 4 + 2] = 255;
				bytes[i][k * 4 + 3] = static_cast<uint8_t>(a * 255.0f + 0.5f);
			}
			init[i].pSysMem = bytes[i].data();
			init[i].SysMemPitch = static_cast<UINT>(widths[i] * 4);
			init[i].SysMemSlicePitch = 0;
		}

		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = kW;
		desc.Height = kH;
		desc.MipLevels = static_cast<UINT>(levels.size());
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		ID3D11Device* device = Renderer::GetDevice();
		if (!device) {
			return false;
		}
		Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
		if (FAILED(device->CreateTexture2D(&desc, init.data(), tex.GetAddressOf()))) {
			return false;
		}
		return SUCCEEDED(device->CreateShaderResourceView(tex.Get(), nullptr, out.ReleaseAndGetAddressOf()));
	}
}

SupersonicWindEffect::TestFault& SupersonicWindEffect::Fault()
{
	static TestFault fault = TestFault::None;
	return fault;
}

SupersonicWindEffect::SupersonicWindEffect() = default;

SupersonicWindEffect::~SupersonicWindEffect()
{
	if (g_live == this) {
		g_live = nullptr;
	}
}

const SustainedEffectDef& SupersonicWindEffectDef()
{
	static const SustainedEffectDef def = { "supersonic_wind", &CreateSupersonicWind };
	return def;
}

bool SupersonicWindEffect::IsEnabled() const
{
	return SupersonicWindParams::Get().enabled;
}

float SupersonicWindEffect::Rand01()
{
	return m_uniform(m_rng);
}

bool SupersonicWindEffect::EnsureReady()
{
	if (m_loaded) {
		return true;
	}
	if (m_failed) {
		return false;
	}
	bool ok = CreateLineTexture(m_texGenerated);
	ok = m_renderer.Create(kLineCap) && ok;
	if (!ok) {
		LOG_WARN("SupersonicWind", "could not create the line texture or the particle renderer (shader/particle*.hlsl missing?); effect disabled");
		Release();
		m_failed = true;
		return false;
	}
	m_loaded = true;
	LOG_INFO("SupersonicWind", "loaded: up to %d lines", kLineCap);
	return true;
}

void SupersonicWindEffect::Release()
{
	m_renderer.Release();
	m_texGenerated.Reset();
	m_cars = {};
	m_lines.clear();
	m_loaded = false;
	m_failed = false;
}

void SupersonicWindEffect::Clear()
{
	if (Fault() == TestFault::NoClear) {
		return;	// 検証用(わざと壊す)。ゲームの経路では Fault は常に None
	}
	m_cars = {};
	m_lines.clear();
	m_lastDrawn = m_lastOnScreen = m_lastOutsideBox = 0;
}

void SupersonicWindEffect::Update(float deltaSeconds, const EffectFrameState& frame)
{
	if (!m_loaded) {
		return;
	}
	UpdateCore(deltaSeconds, frame);
}

void SupersonicWindEffect::UpdateCore(float deltaSeconds, const EffectFrameState& frame)
{
	const TestFault fault = Fault();
	float dt = std::clamp(deltaSeconds, 0.0f, 0.05f);
	if (fault == TestFault::Pause) {
		dt = std::max(dt, 1.0f / 65.0f);	// 検証用(わざと壊す): ポーズ中(dt=0)も進める
	}
	const SupersonicWindParams& p = SupersonicWindParams::Get();
	const BoostEffectParams& bp = BoostEffectParams::Get();

	m_camera.valid = frame.cameraValid;
	m_camera.position = frame.cameraPosition;
	m_camera.forward = frame.cameraForward;
	m_camera.projScaleY = frame.cameraProjScaleY;
	m_camera.viewportHeight = frame.viewportHeight;
	m_camera.viewProj = frame.cameraViewProj;
	m_focusSlot = frame.focusSlot;

	// 判定はブーストのエフェクトの超音速の筋と同じ式・同じしきい値・同じヒステリシス(BoostEffectParams を読むだけ)。
	const float hysteresis = (fault == TestFault::Hysteresis) ? 0.0f : bp.streakHysteresis;
	bool present[kMaxCars] = {};
	for (int i = 0; i < frame.carCount; ++i) {
		const EffectCarState& s = frame.cars[i];
		if (s.slot < 0 || s.slot >= kMaxCars) {
			continue;
		}
		present[s.slot] = true;
		CarWind& w = m_cars[s.slot];
		const float speed = s.velocity.Length();
		const float threshold = s.supersonicThreshold + ((fault == TestFault::Threshold) ? 0.5f : 0.0f);
		w.gate = SupersonicGate::Update(w.gate, speed, threshold, hysteresis);
		const float rampTime = w.gate ? bp.streakFadeIn : bp.streakFadeOut;
		const float step = rampTime > 1.0e-3f ? dt / rampTime : 1.0f;
		w.x = w.gate ? std::min(1.0f, w.x + step) : std::max(0.0f, w.x - step);
		w.env = w.x * w.x * (3.0f - 2.0f * w.x);

		const bool emitter = (fault != TestFault::NoSpawn) && ((fault == TestFault::Focus) || (s.slot == frame.focusSlot));
		if (!emitter || speed <= 0.5f) {
			w.acc = 0.0f;
			continue;
		}
		// 出す量に超音速の筋と同じ強さを掛ける(抜けるときは出す量が減っていき、今ある線は寿命まで残る)。
		const float k = w.env;
		if (k <= 0.001f) {
			w.acc = 0.0f;
			continue;
		}
		w.acc += p.linesPerSecond * k * dt;
		const int n = static_cast<int>(w.acc);
		w.acc -= static_cast<float>(n);
		for (int j = 0; j < n; ++j) {
			SpawnLine(s, speed);
		}
	}
	for (int slot = 0; slot < kMaxCars; ++slot) {
		if (!present[slot]) {
			m_cars[slot] = CarWind{};
		}
	}

	Simulate(dt);
}

void SupersonicWindEffect::SpawnLine(const EffectCarState& s, float speed)
{
	const SupersonicWindParams& p = SupersonicWindParams::Get();
	const TestFault fault = Fault();
	const int cap = std::clamp(p.maxLines, 1, kLineCap);
	if (static_cast<int>(m_lines.size()) >= cap) {
		return;
	}

	const Vector3 dir = s.velocity / speed;
	const Vector3 carUp = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), s.rotation);
	const Vector3 base = s.position - carUp * kRestHeight;	// 走る面の上の点(車の下)

	// 範囲は車の周り: 車の位置から速度の向きへ Ahead Min〜Max、その軸から Radius Min〜Max。線は世界に止まる。
	float aMin = p.aheadMin;
	float aMax = p.aheadMax;
	if (aMin > aMax) {
		std::swap(aMin, aMax);
	}
	const Vector3 origin = s.position;
	const float rMin = std::min(p.radiusMin, p.radiusMax);
	const float rMax = std::max(p.radiusMin, p.radiusMax);
	const float hMax = std::max(kMinHeight + 0.01f, p.heightMax);

	// 速度の向きに垂直な面の中の2本の軸: upN(車の上方向を垂直な面へ写したもの)と side。
	// 車の上方向が速度の向きに近すぎる(真上・真下へ飛ぶ)ときは、高さの制約を掛けず、軸の周りに出す。
	const Vector3 upPerp = carUp - dir * carUp.Dot(dir);
	const float c = upPerp.Length();
	const bool heightMode = (c >= 0.3f) && (fault != TestFault::Region);
	const Vector3 upN = (c >= 1.0e-3f) ? upPerp / c : Perpendicular(dir);
	Vector3 side = dir.Cross(upN);
	side.Normalize();

	for (int attempt = 0; attempt < kSpawnAttempts; ++attempt) {
		const float a = RandRange(aMin, aMax);
		const Vector3 q = origin + dir * a;
		const float sOff = RandRange(-rMax, rMax);
		float t;
		if (heightMode) {
			const float hq = (q - base).Dot(carUp);
			const float h = RandRange(kMinHeight, hMax);
			t = (h - hq) / c;
		} else {
			t = RandRange(-rMax, rMax);
		}
		const float r = std::sqrt(sOff * sOff + t * t);
		if (r < rMin || r > rMax) {
			continue;
		}
		const Vector3 center = q + side * sOff + upN * t;
		const float len = std::max(0.1f, p.length * (1.0f + p.lengthJitter * RandRange(-1.0f, 1.0f)));
		const Vector3 e0 = center - dir * (len * 0.5f);
		const Vector3 e1 = center + dir * (len * 0.5f);
		if (fault != TestFault::Region) {
			if (!InsideArena(e0) || !InsideArena(e1)) {
				continue;
			}
			if (heightMode && ((e0 - base).Dot(carUp) < kMinEndHeight || (e1 - base).Dot(carUp) < kMinEndHeight)) {
				continue;
			}
		}
		Line line;
		line.pos = center;
		line.axis = dir;
		line.length = len;
		line.life = RandRange(std::min(p.lifetimeMin, p.lifetimeMax), std::max(p.lifetimeMin, p.lifetimeMax));
		line.age = 0.0f;
		line.ownerSlot = s.slot;
		m_lines.push_back(line);
		++m_spawned;
		return;
	}
}

void SupersonicWindEffect::Simulate(float dt)
{
	const bool immortal = (Fault() == TestFault::Exit);	// 検証用(わざと壊す)
	for (size_t i = 0; i < m_lines.size();) {
		Line& line = m_lines[i];
		line.age += dt;
		if (!immortal && line.age >= line.life) {
			line = m_lines.back();
			m_lines.pop_back();
			continue;
		}
		++i;
	}
}

bool SupersonicWindEffect::InsideArena(const Vector3& pt)
{
	const EffectArenaInfo& a = EffectArenaInfo::Current();
	constexpr float m = 0.1f;
	if (pt.y < 0.02f || pt.y > a.ceilingY - m || std::fabs(pt.x) > a.fieldHalfWidth - m) {
		return false;
	}
	if (std::fabs(pt.z) < a.goalLineZ - m) {
		return true;
	}
	// ゴールの中(開口部の奥)だけは、ゴールラインの外でもよい。
	return std::fabs(pt.x) < a.goalHalfWidth - m && pt.y < a.goalHeight - m && std::fabs(pt.z) < a.goalLineZ + a.goalDepth - m;
}

void SupersonicWindEffect::BuildInstances(std::vector<Fx::ParticleInstance>& out) const
{
	out.clear();
	const SupersonicWindParams& p = SupersonicWindParams::Get();
	const float factor = kQuadWidth;
	const bool worldWidth = (Fault() == TestFault::Width) || !m_camera.valid || m_camera.projScaleY <= 0.0f || m_camera.viewportHeight <= 0.0f;
	for (const Line& line : m_lines) {
		const float u = line.life > 1.0e-4f ? line.age / line.life : 1.0f;
		float a = p.opacity * (1.0f - Smoothstep(0.6f, 1.0f, u));
		if (p.fadeIn > 1.0e-4f) {
			a *= std::min(1.0f, line.age / p.fadeIn);
		}
		// 1px 未満の指定は、幅を1pxに保って濃さを下げる(細すぎる板はちらつくため)。
		float px = p.widthPx;
		if (px < 1.0f && Fault() != TestFault::Width) {
			a *= std::max(0.0f, px);
			px = 1.0f;
		}
		float halfWidth;
		if (worldWidth) {
			halfWidth = 0.5f * kFallbackWorldWidth * factor;
		} else {
			const float depth = (line.pos - m_camera.position).Dot(m_camera.forward);
			if (depth < kMinViewDepth) {
				continue;
			}
			const float pxPerMeter = m_camera.projScaleY * m_camera.viewportHeight * 0.5f / depth;
			halfWidth = 0.5f * px * factor / pxPerMeter;
		}
		if (a < 0.002f) {
			continue;
		}
		Fx::ParticleInstance inst;
		inst.center[0] = line.pos.x;
		inst.center[1] = line.pos.y;
		inst.center[2] = line.pos.z;
		inst.halfWidth = halfWidth;
		inst.axis[0] = line.axis.x;
		inst.axis[1] = line.axis.y;
		inst.axis[2] = line.axis.z;
		inst.halfLength = line.length * 0.5f;
		inst.color[0] = p.color[0];
		inst.color[1] = p.color[1];
		inst.color[2] = p.color[2];
		inst.color[3] = std::min(1.0f, a);
		inst.rotation = 0.0f;
		inst.pad[0] = inst.pad[1] = inst.pad[2] = 0.0f;
		out.push_back(inst);
	}
}

void SupersonicWindEffect::Draw3D(const Vector3& cameraPosition)
{
	(void)cameraPosition;	// 太さに使うカメラの値は Update で受け取っている(同じフレームの値)
	m_lastDrawn = 0;
	m_lastOnScreen = 0;
	m_lastOutsideBox = 0;
	if (!m_loaded || !m_renderer.IsReady() || m_lines.empty()) {
		return;
	}
	CountScreenLines(m_lastOnScreen, m_lastOutsideBox);	// 診断だけ(描き方は変えない)
	BuildInstances(m_batchScratch);
	if (m_batchScratch.empty() || Fault() == TestFault::NoDraw) {
		return;	// NoDraw: 検証用(わざと壊す)。ゲームの経路では Fault は常に None
	}
	m_lastDrawn = static_cast<int>(m_batchScratch.size());
	const SupersonicWindParams& p = SupersonicWindParams::Get();
	Fx::BatchParams params;	// rgbMix 1・alphaScale 1(作った画像は白で、形はアルファだけ)
	params.softWidth = p.softWidth;
	params.glow = p.glow;
	m_renderer.Begin();
	m_renderer.DrawBatch(m_batchScratch.data(), static_cast<int>(m_batchScratch.size()), m_texGenerated.Get(), true, params);
	m_renderer.End();
}

SupersonicWindEffect::Stats SupersonicWindEffect::GetStats() const
{
	Stats s;
	s.exists = true;
	s.ready = m_loaded;
	s.lines = static_cast<int>(m_lines.size());
	s.focusSlot = m_focusSlot;
	s.focusGate = Gate(m_focusSlot);
	s.focusEnv = Env(m_focusSlot);
	s.spawned = m_spawned;
	for (int i = 0; i < kMaxCars; ++i) {
		s.gate[i] = m_cars[i].gate;
	}
	s.drawn = m_lastDrawn;
	s.onScreen = m_lastOnScreen;
	s.outsideBox = m_lastOutsideBox;
	return s;
}

void SupersonicWindEffect::CountScreenLines(int& onScreen, int& outsideBox) const
{
	onScreen = 0;
	outsideBox = 0;
	if (!m_camera.valid) {
		return;
	}
	constexpr int kSamples = 9;	// 線の上の9点を画面に写す
	for (const Line& line : m_lines) {
		bool visible = false;
		bool outside = false;
		for (int i = 0; i < kSamples; ++i) {
			const float t = static_cast<float>(i) / static_cast<float>(kSamples - 1) - 0.5f;
			const Vector3 p = line.pos + line.axis * (line.length * t);
			const Vector4 c = Vector4::Transform(Vector4(p.x, p.y, p.z, 1.0f), m_camera.viewProj);
			if (c.w <= 0.01f) {
				continue;
			}
			const float x = c.x / c.w, y = c.y / c.w, z = c.z / c.w;
			if (x < -1.0f || x > 1.0f || y < -1.0f || y > 1.0f || z < 0.0f || z > 1.0f) {
				continue;
			}
			visible = true;
			const float fx = (x + 1.0f) * 0.5f;
			const float fy = (1.0f - y) * 0.5f;
			if (fx < kBoxLeft || fx > kBoxRight || fy < kBoxTop || fy > kBoxBottom) {
				outside = true;
			}
		}
		onScreen += visible ? 1 : 0;
		outsideBox += outside ? 1 : 0;
	}
}

SupersonicWindEffect::Stats SupersonicWindEffect::PeekStats()
{
	return g_live ? g_live->GetStats() : Stats{};
}

void SupersonicWindEffect::HashState(FxSim::Hash& h) const
{
	for (const CarWind& w : m_cars) {
		h.Bool(w.gate); h.F32(w.x); h.F32(w.env); h.F32(w.acc);
	}
	// The constants 1.0f (the old exit fade) and a zero vector (the old line velocity) stay in the hash so the WIND_SIM hashes recorded before the
	// 2026-11-26 cleanup (which removed the unadopted exit modes and the moving lines) remain comparable.
	h.I32(m_focusSlot);
	h.F32(1.0f);
	h.I32(static_cast<int>(m_lines.size()));
	for (const Line& line : m_lines) {
		h.V3(line.pos); h.V3(line.axis); h.V3(Vector3::Zero);
		h.F32(line.length); h.F32(line.age); h.F32(line.life); h.I32(line.ownerSlot);
	}
}
