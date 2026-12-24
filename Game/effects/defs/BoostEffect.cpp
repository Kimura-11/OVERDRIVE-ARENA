#include "BoostEffect.h"
#include <algorithm>
#include <cmath>
#include <windows.h>
#include "../FxSimHash.h"
#include "SoftParticleParams.h"
#include "GlowParams.h"
#include "../../gameplay/SupersonicGate.h"
#include "../../system/Logger.h"
#include "../../system/MipTexture.h"
#include "../../system/renderer.h"

namespace {
	float QpcMs()
	{
		static LARGE_INTEGER freq = [] { LARGE_INTEGER f; QueryPerformanceFrequency(&f); return f; }();
		LARGE_INTEGER now;
		QueryPerformanceCounter(&now);
		return static_cast<float>(static_cast<double>(now.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart));
	}

	Vector3 ColorOf(const float c[3]) { return Vector3(c[0], c[1], c[2]); }

	// 単位ベクトルdirに垂直な2本の単位ベクトル(u, v)を作る。
	void MakeBasis(const Vector3& dir, Vector3& u, Vector3& v)
	{
		const Vector3 helper = std::fabs(dir.y) < 0.9f ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 0.0f, 0.0f);
		u = dir.Cross(helper);
		u.Normalize();
		v = dir.Cross(u);
	}

	float Lerp(float a, float b, float t) { return a + (b - a) * t; }

	// 超音速の筋の発生位置(車のローカル座標。原点=当たり判定の中心、Zが前)。左右の後輪の外側の後ろ。
	// 後輪の位置(型の値: 横±0.350・前後-0.483)とタイヤ中心の高さ(約-0.143)から決めた、見た目の調整前の推測値。
	const Vector3 kStreakEmitLocal[2] = { Vector3(-0.36f, -0.12f, -0.50f), Vector3(0.36f, -0.12f, -0.50f) };
	// trace_01の画像のアルファは最大でも約0.5なので、そのまま加算すると暗い。PS定数b7のalphaScaleで補う(結果は1で頭打ち)。
	constexpr float kStreakAlphaScale = 2.0f;

	// 乱数はこのエフェクト専用(固定シードのmt19937)で、全インスタンスで共有する。シーンをまたいでもリセットしない
	// (以前の単一インスタンス版のメンバと同じ並びになる)。
	std::mt19937 g_rng{ 20261031u };
	std::uniform_real_distribution<float> g_uniform{ 0.0f, 1.0f };
	// EffectSystemが持つ(動いている)インスタンス。PeekStatsが読む。FX_SIMの作業用インスタンスは登録しない。
	BoostEffect* g_live = nullptr;

	std::unique_ptr<ISustainedEffect> CreateBoostEffect()
	{
		auto effect = std::make_unique<BoostEffect>();
		g_live = effect.get();
		return effect;
	}
}

BoostEffect::BoostEffect()
	: m_p(BoostEffectParams::Get())
{
}

BoostEffect::~BoostEffect()
{
	if (g_live == this) {
		g_live = nullptr;
	}
}

float BoostEffect::Rand01()
{
	return g_uniform(g_rng);
}

const SustainedEffectDef& BoostEffectDef()
{
	static const SustainedEffectDef def = { "boost", &CreateBoostEffect };
	return def;
}

BoostEffect::Stats BoostEffect::PeekStats()
{
	return g_live ? g_live->GetStats() : Stats{};
}

bool BoostEffect::EnsureReady()
{
	if (m_loaded) {
		return true;
	}
	if (m_failed) {
		return false;
	}
	bool ok = true;
	ok = LoadTextureWithMips("assets/effect/circle_05.png", m_texSpark) && ok;
	ok = LoadTextureWithMips("assets/effect/smoke_04.png", m_texSmoke[0]) && ok;
	ok = LoadTextureWithMips("assets/effect/smoke_07.png", m_texSmoke[1]) && ok;
	ok = LoadTextureWithMips("assets/effect/trace_01.png", m_texStreak) && ok;
	ok = m_renderer.Create(kMaxInstances) && ok;
	if (!ok) {
		LOG_WARN("BoostEffect", "load failed (assets/effect/*.png or shader/particle*.hlsl missing); effect disabled");
		m_failed = true;
		Release();
		m_failed = true;
		return false;
	}

	// 計測用のGPUクエリ(使うのは「計測」ON時だけ)。
	ID3D11Device* device = Renderer::GetDevice();
	D3D11_QUERY_DESC qd{};
	for (GpuSlot& s : m_gpuSlots) {
		qd.Query = D3D11_QUERY_TIMESTAMP_DISJOINT;
		device->CreateQuery(&qd, s.disjoint.GetAddressOf());
		qd.Query = D3D11_QUERY_TIMESTAMP;
		device->CreateQuery(&qd, s.begin.GetAddressOf());
		device->CreateQuery(&qd, s.end.GetAddressOf());
	}
	m_loaded = true;
	LOG_INFO("BoostEffect", "loaded: max %d cars, %d instances", kMaxCars, kMaxInstances);
	return true;
}

void BoostEffect::Release()
{
	m_renderer.Release();
	m_texSpark.Reset();
	m_texSmoke[0].Reset();
	m_texSmoke[1].Reset();
	m_texStreak.Reset();
	for (GpuSlot& s : m_gpuSlots) {
		s = GpuSlot{};
	}
	m_gpuSlotIndex = 0;
	Clear();
	m_loaded = false;
	m_failed = false;
	m_cpuMs = 0.0f;
	m_gpuMs = 0.0f;
}

void BoostEffect::Clear()
{
	for (CarFx& fx : m_cars) {
		fx = CarFx{};
	}
	m_particleCount = 0;
}

void BoostEffect::EmitSmoke(CarFx& fx, const Vector3& pos, const Vector3& back, const Vector3& carVel, float age0)
{
	std::vector<Particle>& list = fx.smoke[fx.smokeToggle];
	fx.smokeToggle ^= 1;
	if (static_cast<int>(list.size()) >= kSmokeCap) {
		return;
	}
	Vector3 u, v;
	MakeBasis(back, u, v);
	const float angle = RandRange(0.0f, 6.2831853f);
	const float radius = std::sqrt(Rand01()) * m_p.smokeSpread;

	Particle p;
	p.vel = carVel * m_p.smokeInherit + back * (m_p.smokeSpeed * RandRange(0.6f, 1.0f))
		+ (u * std::cos(angle) + v * std::sin(angle)) * radius + Vector3(0.0f, m_p.smokeRise, 0.0f);
	p.life = m_p.smokeLife * RandRange(0.75f, 1.25f);
	p.age = std::min(age0, p.life * 0.5f);
	p.pos = pos + p.vel * p.age;
	p.size0 = m_p.smokeSize0 * RandRange(0.8f, 1.2f);
	p.size1 = m_p.smokeSize1 * RandRange(0.8f, 1.2f);
	p.rot = RandRange(0.0f, 6.2831853f);
	p.rotVel = RandRange(-0.8f, 0.8f);
	p.alpha = m_p.smokeAlpha * RandRange(0.8f, 1.0f);
	p.fadeIn = 0.1f;
	p.drag = 1.2f;
	p.c0 = ColorOf(m_p.smokeColor0);
	p.c1 = ColorOf(m_p.smokeColor1);
	list.push_back(p);
}

void BoostEffect::EmitSpark(CarFx& fx, const Vector3& pos, const Vector3& back, const Vector3& carVel, float age0)
{
	if (static_cast<int>(fx.spark.size()) >= kSparkCap) {
		return;
	}
	Vector3 u, v;
	MakeBasis(back, u, v);
	const float angle = RandRange(0.0f, 6.2831853f);
	const float radius = std::sqrt(Rand01()) * m_p.sparkSpread;

	Particle p;
	p.vel = carVel * m_p.sparkInherit + back * (m_p.sparkSpeed * RandRange(0.5f, 1.0f))
		+ (u * std::cos(angle) + v * std::sin(angle)) * radius;
	p.life = m_p.sparkLife * RandRange(0.7f, 1.3f);
	p.age = std::min(age0, p.life * 0.5f);
	p.pos = pos + p.vel * p.age;
	p.size0 = m_p.sparkSize * RandRange(0.7f, 1.3f);
	p.size1 = p.size0 * 0.3f;
	p.alpha = m_p.sparkAlpha;
	p.fadeIn = 0.02f;
	p.drag = 1.0f;
	p.gravity = m_p.sparkGravity;
	p.bounce = 0.3f;
	p.c0 = ColorOf(m_p.sparkColor0);
	p.c1 = ColorOf(m_p.sparkColor1);
	fx.spark.push_back(p);
}

void BoostEffect::EmitStreak(CarFx& fx, const Vector3& pos, const Vector3& dir, float env, float age0)
{
	if (static_cast<int>(fx.streak.size()) >= kStreakCap) {
		return;
	}
	Particle p;
	const float length = m_p.streakLength * RandRange(0.8f, 1.2f);
	p.length = length;
	p.axis = dir;
	// 筋の先頭を発生位置(車のすぐ後ろ)に置き、後ろへ伸ばす。以後は世界座標に残る(車は先へ進む)。
	p.pos = pos - dir * (length * 0.5f);
	p.life = m_p.streakLife * RandRange(0.8f, 1.2f);
	p.age = std::min(age0, p.life * 0.5f);
	p.size0 = m_p.streakWidth * RandRange(0.8f, 1.2f);
	p.size1 = p.size0;
	p.alpha = m_p.streakAlpha * env * RandRange(0.75f, 1.0f);
	p.fadeIn = 0.03f;
	p.c0 = ColorOf(m_p.streakColor0);
	p.c1 = ColorOf(m_p.streakColor1);
	fx.streak.push_back(p);
}

void BoostEffect::UpdateStreaks(CarFx& fx, const CarState& s, float dt)
{
	// 判定: 車の3Dの速さで、開始(Carの超音速のしきい値)以上でON、OFFの速さ(開始-ヒステリシス)未満でOFF。維持時間は無い。
	const float start = s.supersonicThreshold;
	const float speed = s.velocity.Length();
	fx.ssGate = SupersonicGate::Update(fx.ssGate, speed, start, m_p.streakHysteresis);	// サウンドの超音速のループと共有する式(gameplay/SupersonicGate.h)

	// 強さ: 判定へ向けて線形に動かした値をsmoothstepにする(出る・消えるときに急に変わらない)。
	const float rampTime = fx.ssGate ? m_p.streakFadeIn : m_p.streakFadeOut;
	const float step = rampTime > 1.0e-3f ? dt / rampTime : 1.0f;
	fx.ssX = fx.ssGate ? std::min(1.0f, fx.ssX + step) : std::max(0.0f, fx.ssX - step);
	fx.ssEnv = fx.ssX * fx.ssX * (3.0f - 2.0f * fx.ssX);

	Vector3 emit[2];
	for (int k = 0; k < 2; ++k) {
		emit[k] = s.position + Vector3::Transform(kStreakEmitLocal[k], s.rotation);
	}
	// テレポート(リセット等)をまたいだ補間は行わない。
	if (fx.ssHasPrev && (emit[0] - fx.ssPrev[0]).LengthSquared() > 16.0f) {
		fx.ssHasPrev = false;
	}
	const bool emitting = m_p.streakEnabled && fx.ssEnv > 0.001f && speed > 0.5f;
	if (emitting) {
		const Vector3 dir = s.velocity / speed;
		for (int k = 0; k < 2; ++k) {
			const Vector3 prev = fx.ssHasPrev ? fx.ssPrev[k] : emit[k];
			fx.streakAcc[k] += m_p.streakRate * fx.ssEnv * dt;
			const int n = static_cast<int>(fx.streakAcc[k]);
			fx.streakAcc[k] -= static_cast<float>(n);
			for (int i = 0; i < n; ++i) {
				const float f = static_cast<float>(i + 1) / static_cast<float>(n);
				EmitStreak(fx, Vector3::Lerp(prev, emit[k], f), dir, fx.ssEnv, (1.0f - f) * dt);
			}
		}
	} else {
		fx.streakAcc[0] = fx.streakAcc[1] = 0.0f;
	}
	fx.ssPrev[0] = emit[0];
	fx.ssPrev[1] = emit[1];
	fx.ssHasPrev = true;
}

void BoostEffect::Simulate(std::vector<Particle>& list, float dt)
{
	for (size_t i = 0; i < list.size();) {
		Particle& p = list[i];
		p.age += dt;
		if (p.age >= p.life) {
			p = list.back();
			list.pop_back();
			continue;
		}
		p.vel *= std::exp(-p.drag * dt);
		p.vel.y += p.gravity * dt;
		p.pos += p.vel * dt;
		p.rot += p.rotVel * dt;
		// 床に半分埋まって板が床で切れて見えないよう、中心を板の半径の0.6倍より上に保つ。
		const float u = p.age / p.life;
		const float minY = 0.6f * 0.5f * Lerp(p.size0, p.size1, u);
		if (p.pos.y < minY) {
			p.pos.y = minY;
			if (p.vel.y < 0.0f) {
				p.vel.y = -p.vel.y * p.bounce;
			}
		}
		++i;
	}
}

void BoostEffect::Update(float deltaSeconds, const EffectFrameState& frame)
{
	if (!m_loaded) {
		return;
	}
	const float t0 = m_p.profile ? QpcMs() : 0.0f;
	UpdateCore(deltaSeconds, frame.cars, frame.carCount);
	m_updateMs = m_p.profile ? QpcMs() - t0 : 0.0f;
}

void BoostEffect::UpdateCore(float deltaSeconds, const CarState* states, int count)
{
	const float dt = std::clamp(deltaSeconds, 0.0f, 0.05f);

	bool present[kMaxCars] = {};
	for (int i = 0; i < count; ++i) {
		const CarState& s = states[i];
		if (s.slot < 0 || s.slot >= kMaxCars) {
			continue;
		}
		present[s.slot] = true;
		CarFx& fx = m_cars[s.slot];
		UpdateStreaks(fx, s, dt);	// 超音速の筋はブーストの有無に関係なく出す
		if (!s.boosting) {
			// 押していない(または残量0)間は出さない。残った粒子は自然に消える。
			fx.hasPrev = false;
			fx.smokeAcc = 0.0f;
			fx.sparkAcc = 0.0f;
			continue;
		}

		const Vector3 nozzle = s.position + Vector3::Transform(s.nozzleLocal, s.rotation);
		const Vector3 back = -Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), s.rotation);
		// テレポート(リセット等)をまたいだ補間は行わない。
		if (fx.hasPrev && (nozzle - fx.prevNozzle).LengthSquared() > 16.0f) {
			fx.hasPrev = false;
		}
		const Vector3 prev = fx.hasPrev ? fx.prevNozzle : nozzle;

		// フレーム内で等間隔に出し、各粒子は「出た時刻」から今までの分だけ進めた位置に置く
		// (速く走っても煙・火花が数珠つなぎにならず連続した筋になる)。
		if (m_p.smokeEnabled) {
			fx.smokeAcc += m_p.smokeRate * dt;
			const int n = static_cast<int>(fx.smokeAcc);
			fx.smokeAcc -= static_cast<float>(n);
			for (int k = 0; k < n; ++k) {
				const float f = static_cast<float>(k + 1) / static_cast<float>(n);
				EmitSmoke(fx, Vector3::Lerp(prev, nozzle, f), back, s.velocity, (1.0f - f) * dt);
			}
		}
		if (m_p.sparkEnabled) {
			fx.sparkAcc += m_p.sparkRate * dt;
			const int n = static_cast<int>(fx.sparkAcc);
			fx.sparkAcc -= static_cast<float>(n);
			for (int k = 0; k < n; ++k) {
				const float f = static_cast<float>(k + 1) / static_cast<float>(n);
				EmitSpark(fx, Vector3::Lerp(prev, nozzle, f), back, s.velocity, (1.0f - f) * dt);
			}
		}
		fx.prevNozzle = nozzle;
		fx.hasPrev = true;
	}

	for (int slot = 0; slot < kMaxCars; ++slot) {
		CarFx& fx = m_cars[slot];
		if (!present[slot]) {
			fx.hasPrev = false;
			fx.smokeAcc = 0.0f;
			fx.sparkAcc = 0.0f;
			fx.ssGate = false;
			fx.ssX = 0.0f;
			fx.ssEnv = 0.0f;
			fx.ssHasPrev = false;
			fx.streakAcc[0] = fx.streakAcc[1] = 0.0f;
		}
		Simulate(fx.smoke[0], dt);
		Simulate(fx.smoke[1], dt);
		Simulate(fx.spark, dt);
		Simulate(fx.streak, dt);
	}
	m_particleCount = CountParticles();
}

int BoostEffect::CountParticles() const
{
	int n = 0;
	for (const CarFx& fx : m_cars) {
		n += static_cast<int>(fx.smoke[0].size() + fx.smoke[1].size() + fx.spark.size() + fx.streak.size());
	}
	return n;
}

void BoostEffect::BuildInstance(const Particle& p, float fadePower, Fx::ParticleInstance& out) const
{
	const float u = std::clamp(p.age / p.life, 0.0f, 1.0f);
	const float size = Lerp(p.size0, p.size1, u);
	const Vector3 c = Vector3::Lerp(p.c0, p.c1, u);
	const float fadeIn = p.fadeIn > 0.0f ? std::min(1.0f, p.age / p.fadeIn) : 1.0f;
	const float a = p.alpha * fadeIn * std::pow(1.0f - u, fadePower);
	out.center[0] = p.pos.x;
	out.center[1] = p.pos.y;
	out.center[2] = p.pos.z;
	out.halfWidth = size * 0.5f;
	out.axis[0] = p.axis.x;
	out.axis[1] = p.axis.y;
	out.axis[2] = p.axis.z;
	out.halfLength = p.length * 0.5f;	// 0=ビルボード(煙・火花は0のまま)
	out.color[0] = c.x;
	out.color[1] = c.y;
	out.color[2] = c.z;
	out.color[3] = a;
	out.rotation = p.rot;
	out.pad[0] = out.pad[1] = out.pad[2] = 0.0f;
}

void BoostEffect::PollGpuTimers()
{
	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	for (GpuSlot& s : m_gpuSlots) {
		if (!s.inFlight) {
			continue;
		}
		// 待たない: まだ結果が無ければ次のフレームに読む。
		D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
		if (ctx->GetData(s.disjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) {
			continue;
		}
		UINT64 tBegin = 0, tEnd = 0;
		if (ctx->GetData(s.begin.Get(), &tBegin, sizeof(tBegin), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
			ctx->GetData(s.end.Get(), &tEnd, sizeof(tEnd), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) {
			continue;
		}
		s.inFlight = false;
		if (!dj.Disjoint && dj.Frequency > 0 && tEnd >= tBegin) {
			const float ms = static_cast<float>(static_cast<double>(tEnd - tBegin) * 1000.0 / static_cast<double>(dj.Frequency));
			m_gpuMs = (m_gpuMs == 0.0f) ? ms : Lerp(m_gpuMs, ms, 0.1f);
		}
	}
}

bool BoostEffect::BuildSmokeBatch(int layer, const Vector3& cameraPosition)
{
	m_sortScratch.clear();
	for (const CarFx& fx : m_cars) {
		for (const Particle& p : fx.smoke[layer]) {
			SortItem item;
			BuildInstance(p, 1.0f, item.inst);
			if (item.inst.color[3] < 0.002f) {
				continue;
			}
			item.dist2 = (p.pos - cameraPosition).LengthSquared();
			m_sortScratch.push_back(item);
		}
	}
	if (m_sortScratch.empty()) {
		return false;
	}
	std::sort(m_sortScratch.begin(), m_sortScratch.end(),
		[](const SortItem& a, const SortItem& b) { return a.dist2 > b.dist2; });
	m_batchScratch.clear();
	for (const SortItem& item : m_sortScratch) {
		m_batchScratch.push_back(item.inst);
	}
	return true;
}

void BoostEffect::BuildSparkBatch()
{
	m_batchScratch.clear();
	for (const CarFx& fx : m_cars) {
		for (const Particle& p : fx.spark) {
			Fx::ParticleInstance inst;
			BuildInstance(p, 2.0f, inst);
			if (inst.color[3] >= 0.002f) {
				m_batchScratch.push_back(inst);
			}
		}
	}
}

void BoostEffect::BuildStreakBatch()
{
	m_batchScratch.clear();
	for (const CarFx& fx : m_cars) {
		for (const Particle& p : fx.streak) {
			Fx::ParticleInstance inst;
			BuildInstance(p, 1.0f, inst);
			if (inst.color[3] >= 0.002f) {
				m_batchScratch.push_back(inst);
			}
		}
	}
}

void BoostEffect::Draw3D(const Vector3& cameraPosition)
{
	if (!m_loaded || !m_renderer.IsReady()) {
		return;
	}
	const float t0 = m_p.profile ? QpcMs() : 0.0f;
	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

	GpuSlot* gpuSlot = nullptr;
	if (m_p.profile) {
		PollGpuTimers();
		GpuSlot& s = m_gpuSlots[m_gpuSlotIndex];
		if (!s.inFlight && s.disjoint && s.begin && s.end) {
			gpuSlot = &s;
			ctx->Begin(s.disjoint.Get());
			ctx->End(s.begin.Get());
		}
	}

	m_renderer.Begin();

	// 煙: 奥から手前の順に通常ブレンド(2種類のテクスチャを、それぞれ全車まとめて並べ替える)。
	for (int layer = 0; layer < 2; ++layer) {
		if (!BuildSmokeBatch(layer, cameraPosition)) {
			continue;
		}
		Fx::BatchParams smokeParams;
		smokeParams.rgbMix = m_p.smokeTexMix;
		smokeParams.alphaScale = m_p.smokeAlphaScale;
		smokeParams.softWidth = SoftParticleParams::Get().boostSmoke;
		m_renderer.DrawBatch(m_batchScratch.data(), static_cast<int>(m_batchScratch.size()), m_texSmoke[layer].Get(), false, smokeParams);
	}

	// 火花: 加算ブレンド(順序不問)。
	BuildSparkBatch();
	Fx::BatchParams sparkParams;
	sparkParams.softWidth = SoftParticleParams::Get().boostSpark;
	sparkParams.glow = GlowParams::Get().boostSpark;
	m_renderer.DrawBatch(m_batchScratch.data(), static_cast<int>(m_batchScratch.size()), m_texSpark.Get(), true, sparkParams);

	// 超音速の筋: 加算ブレンド(順序不問)。画像の形(アルファ)だけを使い、色は粒子の色(rgbMix=0)。
	BuildStreakBatch();
	Fx::BatchParams streakParams;
	streakParams.rgbMix = 0.0f;
	streakParams.alphaScale = kStreakAlphaScale;
	streakParams.softWidth = SoftParticleParams::Get().boostStreak;
	streakParams.glow = GlowParams::Get().boostStreak;
	m_renderer.DrawBatch(m_batchScratch.data(), static_cast<int>(m_batchScratch.size()), m_texStreak.Get(), true, streakParams);

	m_renderer.End();

	if (gpuSlot) {
		ctx->End(gpuSlot->end.Get());
		ctx->End(gpuSlot->disjoint.Get());
		gpuSlot->inFlight = true;
		m_gpuSlotIndex = (m_gpuSlotIndex + 1) % kGpuSlots;
	}
	if (m_p.profile) {
		const float ms = m_updateMs + (QpcMs() - t0);
		m_cpuMs = (m_cpuMs == 0.0f) ? ms : Lerp(m_cpuMs, ms, 0.1f);
	} else {
		m_cpuMs = 0.0f;
		m_gpuMs = 0.0f;
	}
}

BoostEffect::Stats BoostEffect::GetStats() const
{
	Stats s;
	s.ready = m_loaded && m_renderer.IsReady();
	s.particles = m_particleCount;
	s.cpuMs = m_cpuMs;
	s.gpuMs = m_gpuMs;
	for (int i = 0; i < kMaxCars; ++i) {
		s.ssGate[i] = m_cars[i].ssGate;
		s.ssEnv[i] = m_cars[i].ssEnv;
	}
	return s;
}

// ---- 検証用(FX_SIM。effects/BoostFxSim) ----
BoostEffect::SimSession::SimSession(BoostEffect& owner)
	: m_owner(owner)
	, m_savedCars(owner.m_cars)
	, m_savedRng(g_rng)
	, m_savedUniform(g_uniform)
	, m_savedParticleCount(owner.m_particleCount)
{
	for (CarFx& fx : m_owner.m_cars) {
		fx = CarFx{};
	}
	m_owner.m_particleCount = 0;
	g_rng.seed(20261031u);
}

BoostEffect::SimSession::~SimSession()
{
	m_owner.m_cars = m_savedCars;
	g_rng = m_savedRng;
	g_uniform = m_savedUniform;
	m_owner.m_particleCount = m_savedParticleCount;
}

void BoostEffect::SimSession::Step(float deltaSeconds, const CarState* states, int count)
{
	m_owner.UpdateCore(deltaSeconds, states, count);
}

void BoostEffect::SimSession::HashState(FxSim::Hash& h) const
{
	const auto hashParticles = [&h](const std::vector<Particle>& list) {
		h.I32(static_cast<int>(list.size()));
		for (const Particle& p : list) {
			h.V3(p.pos); h.V3(p.vel);
			h.F32(p.age); h.F32(p.life); h.F32(p.size0); h.F32(p.size1); h.F32(p.rot); h.F32(p.rotVel);
			h.F32(p.alpha); h.F32(p.fadeIn); h.F32(p.drag); h.F32(p.gravity); h.F32(p.bounce);
			h.V3(p.c0); h.V3(p.c1); h.V3(p.axis); h.F32(p.length);
		}
	};
	for (const CarFx& fx : m_owner.m_cars) {
		h.Bool(fx.hasPrev); h.V3(fx.prevNozzle);
		h.F32(fx.smokeAcc); h.F32(fx.sparkAcc); h.I32(fx.smokeToggle);
		h.Bool(fx.ssGate); h.F32(fx.ssX); h.F32(fx.ssEnv); h.Bool(fx.ssHasPrev);
		h.V3(fx.ssPrev[0]); h.V3(fx.ssPrev[1]); h.F32(fx.streakAcc[0]); h.F32(fx.streakAcc[1]);
		hashParticles(fx.smoke[0]); hashParticles(fx.smoke[1]); hashParticles(fx.spark); hashParticles(fx.streak);
	}
	h.I32(m_owner.m_particleCount);
}

void BoostEffect::SimSession::HashBatches(const Vector3& cameraPosition, FxSim::Hash& h)
{
	const auto hashBatch = [&h](int tag, const std::vector<Fx::ParticleInstance>& batch, float rgbMix, float alphaScale) {
		h.I32(tag);
		h.I32(static_cast<int>(batch.size()));
		h.F32(rgbMix);
		h.F32(alphaScale);
		for (const Fx::ParticleInstance& i : batch) {
			h.F32(i.center[0]); h.F32(i.center[1]); h.F32(i.center[2]); h.F32(i.halfWidth);
			h.F32(i.axis[0]); h.F32(i.axis[1]); h.F32(i.axis[2]); h.F32(i.halfLength);
			h.F32(i.color[0]); h.F32(i.color[1]); h.F32(i.color[2]); h.F32(i.color[3]);
			h.F32(i.rotation); h.F32(i.pad[0]); h.F32(i.pad[1]); h.F32(i.pad[2]);
		}
	};
	// Drawと同じ順・同じ条件(煙は空なら描かない、火花と筋は空でも描画呼び出しをする)。
	for (int layer = 0; layer < 2; ++layer) {
		if (!m_owner.BuildSmokeBatch(layer, cameraPosition)) {
			h.I32(100 + layer);	// 空
			continue;
		}
		hashBatch(10 + layer, m_owner.m_batchScratch, m_owner.m_p.smokeTexMix, m_owner.m_p.smokeAlphaScale);
	}
	m_owner.BuildSparkBatch();
	hashBatch(30, m_owner.m_batchScratch, 1.0f, 1.0f);
	m_owner.BuildStreakBatch();
	hashBatch(40, m_owner.m_batchScratch, 0.0f, kStreakAlphaScale);
}

BoostEffect::Stats BoostEffect::SimSession::GetStats() const
{
	Stats s;
	s.particles = m_owner.m_particleCount;
	for (int i = 0; i < kMaxCars; ++i) {
		s.ssGate[i] = m_owner.m_cars[i].ssGate;
		s.ssEnv[i] = m_owner.m_cars[i].ssEnv;
	}
	return s;
}

