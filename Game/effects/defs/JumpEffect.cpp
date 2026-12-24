#include "JumpEffect.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include "JumpEffectParams.h"
#include "../../gameplay/CarType.h"
#include "../../system/Logger.h"
#include "../../system/MipTexture.h"
#include "../../system/ParticleRenderer.h"
#include "SoftParticleParams.h"
#include "GlowParams.h"

namespace {
	constexpr int kMaxInstances = 64;		// 描画部品のインスタンスバッファの大きさ
	constexpr int kMaxPuffs = 20;			// 煙の粒数の上限
	constexpr float kRingAlphaScale = 3.5f;		// 光の円盤のalpha倍率(PS定数b7。最終アルファは1で頭打ち)
	constexpr float kSmokeAlphaScale = 3.0f;	// 煙の画像のアルファは低いので、PS定数b7のalphaScaleで補う(最終アルファは1で頭打ち)

	class Rng {
	public:
		explicit Rng(uint32_t seed) : m_state(seed ? seed : 0x9E3779B9u) {}
		float Next01()
		{
			m_state ^= m_state << 13;
			m_state ^= m_state >> 17;
			m_state ^= m_state << 5;
			return static_cast<float>(m_state & 0xFFFFFF) / static_cast<float>(0x1000000);
		}
		float Range(float a, float b) { return a + (b - a) * Next01(); }

	private:
		uint32_t m_state;
	};

	struct Shared {
		Fx::ParticleRenderer renderer;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texGlow;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texSmoke[2];
		bool loaded = false;
		bool failed = false;
	};

	Shared& GetShared()
	{
		static Shared s;
		return s;
	}

	bool EnsureLoaded()
	{
		Shared& s = GetShared();
		if (s.loaded) {
			return true;
		}
		if (s.failed) {
			return false;
		}
		const bool ok = LoadTextureWithMips("assets/effect/circle_05.png", s.texGlow)
			&& LoadTextureWithMips("assets/effect/smoke_04.png", s.texSmoke[0])
			&& LoadTextureWithMips("assets/effect/smoke_07.png", s.texSmoke[1])
			&& s.renderer.Create(kMaxInstances);
		if (!ok) {
			LOG_WARN("JumpEffect", "load failed (assets/effect/circle_05.png, smoke_04.png, smoke_07.png or shader/particle*.hlsl missing); jump effects disabled");
			s.renderer.Release();
			s.texGlow.Reset();
			s.texSmoke[0].Reset();
			s.texSmoke[1].Reset();
			s.failed = true;
			return false;
		}
		s.loaded = true;
		return true;
	}

	void ReleaseShared()
	{
		Shared& s = GetShared();
		s.renderer.Release();
		s.texGlow.Reset();
		s.texSmoke[0].Reset();
		s.texSmoke[1].Reset();
		s.loaded = false;
		s.failed = false;
	}

	Vector3 ColorOf(const float c[3]) { return Vector3(c[0], c[1], c[2]); }
	Vector3 Lerp3(const Vector3& a, const Vector3& b, float t) { return a + (b - a) * t; }
	float Lerp(float a, float b, float t) { return a + (b - a) * t; }

	Vector3 RandomDirection(Rng& rng)
	{
		const float z = rng.Range(-1.0f, 1.0f);
		const float t = rng.Range(0.0f, 6.2831853f);
		const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
		return Vector3(r * std::cos(t), z, r * std::sin(t));
	}

	// 面(法線n)の上のランダムな向き。
	Vector3 RandomInPlane(Rng& rng, const Vector3& n, const Vector3& axisU, const Vector3& axisV)
	{
		const float t = rng.Range(0.0f, 6.2831853f);
		(void)n;
		return axisU * std::cos(t) + axisV * std::sin(t);
	}

	struct Puff {
		Vector3 pos;
		Vector3 vel;
		float age = 0.0f;
		float life = 0.5f;
		int tex = 0;
		float rotation = 0.0f;
		float growFrom = 0.5f;	// 出始めの大きさ(完成時の大きさに対する割合)
	};

	enum class Kind { Ground, Air };

	class JumpEffect : public IEffect {
	public:
		JumpEffect(const GameEvents::Event& e, Kind kind, const char* name) : m_kind(kind)
		{
			m_name = name;
			m_priority = 5;
			m_cancelOnKickoff = true;
			m_p = JumpEffectParams::Get();	// 始まる時点の値を写す
			const JumpEffectParams& p = m_p;

			Rng rng(static_cast<uint32_t>(e.sequence * 2654435761ull + 4242ull));
			if (kind == Kind::Ground) {
				Vector3 up = e.normal;
				if (up.LengthSquared() < 1e-6f) {
					up = Vector3(0.0f, 1.0f, 0.0f);
				}
				up.Normalize();
				m_normal = up;
				// 足元: 車体中心から、静止時の車体中心の高さ(型の値)だけ車の下側へ。
				m_origin = e.position - up * CarTypes::Current().restCentre;
				m_axisU = (std::fabs(up.y) < 0.9f) ? up.Cross(Vector3(0.0f, 1.0f, 0.0f)) : up.Cross(Vector3(1.0f, 0.0f, 0.0f));
				m_axisU.Normalize();
				m_axisV = up.Cross(m_axisU);
				m_axisV.Normalize();

				const int count = std::clamp(p.dustCount, 0, kMaxPuffs);
				for (int i = 0; i < count; ++i) {
					Puff d;
					const float r = p.dustRadius * std::sqrt(rng.Next01());
					const Vector3 radial = RandomInPlane(rng, up, m_axisU, m_axisV);
					d.pos = m_origin + radial * r + up * rng.Range(0.02f, 0.12f);
					d.vel = radial * rng.Range(0.2f, 0.7f) + up * (p.dustRise * rng.Range(0.7f, 1.3f));
					d.life = p.dustLife * rng.Range(0.75f, 1.15f);
					d.tex = (rng.Next01() < 0.5f) ? 0 : 1;
					d.rotation = rng.Range(0.0f, 6.2831853f);
					d.growFrom = rng.Range(0.45f, 0.65f);
					m_maxLife = std::max(m_maxLife, d.life);
					m_puffs.push_back(d);
				}
				if (p.ringStrength > 0.0f && p.ringSize > 0.0f) {
					m_maxLife = std::max(m_maxLife, p.ringLife);
				}
			} else {
				m_origin = e.position;
				const int count = std::clamp(p.airPuffCount, 0, kMaxPuffs);
				for (int i = 0; i < count; ++i) {
					Puff d;
					const Vector3 dir = RandomDirection(rng);
					d.pos = m_origin + dir * rng.Range(0.15f, 0.4f);
					d.vel = dir * rng.Range(0.6f, 1.4f);
					d.life = p.airPuffLife * rng.Range(0.75f, 1.15f);
					d.tex = (rng.Next01() < 0.5f) ? 0 : 1;
					d.rotation = rng.Range(0.0f, 6.2831853f);
					d.growFrom = rng.Range(0.4f, 0.6f);
					m_maxLife = std::max(m_maxLife, d.life);
					m_puffs.push_back(d);
				}
			}
			if (m_puffs.empty() && m_maxLife <= 0.0f) {
				m_finished = true;
			}
		}

		void Update(float deltaSeconds) override
		{
			m_age += deltaSeconds;
			const float damp = std::exp(-2.0f * deltaSeconds);
			for (Puff& d : m_puffs) {
				d.age += deltaSeconds;
				d.vel *= damp;
				d.pos += d.vel * deltaSeconds;
			}
			if (m_age >= m_maxLife) {
				m_finished = true;
			}
		}

		void Draw3D(const Vector3& cameraPosition) override
		{
			if (m_finished || !EnsureLoaded()) {
				return;
			}
			Shared& sh = GetShared();
			const bool ground = (m_kind == Kind::Ground);

			// 地上ジャンプの光の円盤(面に寝た板。1枚)。
			m_glowBatch.clear();
			if (ground && m_p.ringStrength > 0.0f && m_p.ringSize > 0.0f && m_p.ringLife > 0.0f && m_age < m_p.ringLife) {
				const float u = m_age / m_p.ringLife;
				const float grow = 1.0f - (1.0f - u) * (1.0f - u);	// 速く広がって止まる
				const float radius = 0.5f * m_p.ringSize * Lerp(0.3f, 1.0f, grow);
				const float a = std::pow(1.0f - u, 1.5f);
				const Vector3 c = ColorOf(m_p.ringColor);
				const Vector3 center = m_origin + m_normal * 0.02f;
				Fx::ParticleInstance inst{};
				inst.center[0] = center.x;
				inst.center[1] = center.y;
				inst.center[2] = center.z;
				inst.halfWidth = radius;
				inst.axis[0] = m_axisU.x;
				inst.axis[1] = m_axisU.y;
				inst.axis[2] = m_axisU.z;
				inst.halfLength = 0.0f;	// 0以下=円(半幅と同じ)
				inst.normal[0] = m_normal.x;
				inst.normal[1] = m_normal.y;
				inst.normal[2] = m_normal.z;
				const float s = m_p.ringStrength;
				inst.color[0] = c.x * std::max(1.0f, s);
				inst.color[1] = c.y * std::max(1.0f, s);
				inst.color[2] = c.z * std::max(1.0f, s);
				inst.color[3] = a * std::min(1.0f, s);
				m_glowBatch.push_back(inst);
			}

			// 煙(土ぼこり・空中の煙)。通常ブレンドなので、テクスチャごとに奥から手前へ並べて描く。
			const Vector3 cA = ground ? ColorOf(m_p.dustColor) : ColorOf(m_p.airPuffColorA);
			const Vector3 cB = ground ? ColorOf(m_p.dustColor) : ColorOf(m_p.airPuffColorB);
			const float size = ground ? m_p.dustSize : m_p.airPuffSize;
			const float alphaMax = ground ? m_p.dustAlpha : 0.6f;
			for (int layer = 0; layer < 2; ++layer) {
				m_smokeOrder.clear();
				for (size_t i = 0; i < m_puffs.size(); ++i) {
					const Puff& d = m_puffs[i];
					if (d.tex == layer && d.age < d.life) {
						m_smokeOrder.push_back({ (d.pos - cameraPosition).LengthSquared(), i });
					}
				}
				if (m_smokeOrder.empty()) {
					continue;
				}
				std::sort(m_smokeOrder.begin(), m_smokeOrder.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
				m_smokeBatch[layer].clear();
				for (const auto& o : m_smokeOrder) {
					const Puff& d = m_puffs[o.second];
					const float u = d.age / d.life;
					const float fadeIn = std::min(1.0f, d.age / 0.05f);
					const float a = alphaMax * fadeIn * std::pow(1.0f - u, 1.5f);
					if (a < 0.003f) {
						continue;
					}
					const float diameter = size * Lerp(d.growFrom, 1.0f, 1.0f - (1.0f - u) * (1.0f - u));
					const Vector3 c = Lerp3(cA, cB, u);
					Fx::ParticleInstance inst{};
					inst.center[0] = d.pos.x;
					inst.center[1] = d.pos.y;
					inst.center[2] = d.pos.z;
					inst.halfWidth = diameter * 0.5f;
					inst.halfLength = 0.0f;	// ビルボード
					inst.color[0] = c.x;
					inst.color[1] = c.y;
					inst.color[2] = c.z;
					inst.color[3] = a;
					inst.rotation = d.rotation + u * 0.6f;
					m_smokeBatch[layer].push_back(inst);
				}
			}

			if (m_glowBatch.empty() && m_smokeBatch[0].empty() && m_smokeBatch[1].empty()) {
				return;
			}
			sh.renderer.Begin();
			// 煙を先に(通常ブレンド)、光を後に(加算)。
			for (int layer = 0; layer < 2; ++layer) {
				if (m_smokeBatch[layer].empty()) {
					continue;
				}
				Fx::BatchParams smokeParams;
				smokeParams.rgbMix = 0.0f;	// 画像は形(アルファ)だけ使い、色は設定値
				smokeParams.alphaScale = kSmokeAlphaScale;
				smokeParams.softWidth = ground ? SoftParticleParams::Get().jumpDust : SoftParticleParams::Get().jumpAirPuff;
				sh.renderer.DrawBatch(m_smokeBatch[layer].data(), static_cast<int>(m_smokeBatch[layer].size()), sh.texSmoke[layer].Get(), false, smokeParams);
			}
			if (!m_glowBatch.empty()) {
				// circle_05 is a faint soft disc (alpha ~0.3 at most, fading to 0 at the rim). Only its shape (alpha) is used and the alpha is
				// scaled up, so the disc reads as a glowing patch whose rim also shows beside / behind the car body, which hides the middle.
				Fx::BatchParams ringParams;
				ringParams.rgbMix = 0.0f;
				ringParams.alphaScale = kRingAlphaScale;
				ringParams.glow = GlowParams::Get().jumpRing;
				sh.renderer.DrawBatch(m_glowBatch.data(), static_cast<int>(m_glowBatch.size()), sh.texGlow.Get(), true, ringParams);
			}
			sh.renderer.End();
			m_smokeBatch[0].clear();
			m_smokeBatch[1].clear();
		}

	private:
		Kind m_kind;
		JumpEffectParams m_p;
		Vector3 m_origin;
		Vector3 m_normal = Vector3(0.0f, 1.0f, 0.0f);
		Vector3 m_axisU = Vector3(1.0f, 0.0f, 0.0f);
		Vector3 m_axisV = Vector3(0.0f, 0.0f, 1.0f);
		float m_age = 0.0f;
		float m_maxLife = 0.0f;
		std::vector<Puff> m_puffs;
		std::vector<Fx::ParticleInstance> m_glowBatch;
		std::vector<Fx::ParticleInstance> m_smokeBatch[2];
		std::vector<std::pair<float, size_t>> m_smokeOrder;
	};

	std::unique_ptr<IEffect> MakeGround(const GameEvents::Event& e)
	{
		if (!JumpEffectParams::Get().enabled) {
			return nullptr;
		}
		return std::make_unique<JumpEffect>(e, Kind::Ground, "car_jump_fx");
	}

	std::unique_ptr<IEffect> MakeDoubleJump(const GameEvents::Event& e)
	{
		if (!JumpEffectParams::Get().enabled) {
			return nullptr;
		}
		return std::make_unique<JumpEffect>(e, Kind::Air, "car_double_jump_fx");
	}

	std::unique_ptr<IEffect> MakeFlip(const GameEvents::Event& e)
	{
		if (!JumpEffectParams::Get().enabled) {
			return nullptr;
		}
		return std::make_unique<JumpEffect>(e, Kind::Air, "car_flip_fx");
	}
}

const EffectDef& CarJumpFxDef()
{
	static const EffectDef def{ "car_jump_fx", GameEvents::Type::CarJump, &MakeGround, &ReleaseShared };
	return def;
}

const EffectDef& CarDoubleJumpFxDef()
{
	static const EffectDef def{ "car_double_jump_fx", GameEvents::Type::CarDoubleJump, &MakeDoubleJump, &ReleaseShared };
	return def;
}

const EffectDef& CarFlipFxDef()
{
	static const EffectDef def{ "car_flip_fx", GameEvents::Type::CarFlip, &MakeFlip, &ReleaseShared };
	return def;
}
