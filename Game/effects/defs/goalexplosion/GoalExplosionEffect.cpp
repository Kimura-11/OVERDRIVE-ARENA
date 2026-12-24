#include "GoalExplosionEffect.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include "GoalExplosionCore.h"
#include "GoalExplosionParams.h"
#include "../GlowParams.h"
#include "../SoftParticleParams.h"
#include "../../EffectArenaInfo.h"
#include "../../../gameplay/GoalExplosionStyle.h"
#include "../../../system/Hud2D.h"
#include "../../../system/Logger.h"
#include "../../../system/MipTexture.h"
#include "../../../system/ParticleRenderer.h"
#include "../../../system/renderer.h"

namespace {

	GoalExplosionStats g_stats;

	//--------------------------------------------------------------------------
	// 共有する GPU リソース(描画部品・テクスチャ)。最初の描画で作り、シーン終了(EffectDef::release)で解放する。
	// 画像の素材を増やさないため、帯・柱・四角のテクスチャはコードで作る(光の円は circle_05、煙は smoke_04 の既存の素材)。
	//--------------------------------------------------------------------------
	struct Shared {
		Fx::ParticleRenderer renderer;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> textures[GoalExp::kTexCount];
		bool loaded = false;
		bool failed = false;
	};
	Shared& GetShared()
	{
		static Shared s;
		return s;
	}

	bool CreateTextureRgba(int width, int height, const std::vector<uint8_t>& rgba, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& out)
	{
		ID3D11Device* device = Renderer::GetDevice();
		if (!device) return false;
		D3D11_TEXTURE2D_DESC td = {};
		td.Width = static_cast<UINT>(width);
		td.Height = static_cast<UINT>(height);
		td.MipLevels = 1;
		td.ArraySize = 1;
		td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		td.SampleDesc.Count = 1;
		td.Usage = D3D11_USAGE_IMMUTABLE;
		td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		D3D11_SUBRESOURCE_DATA init = {};
		init.pSysMem = rgba.data();
		init.SysMemPitch = static_cast<UINT>(width * 4);
		Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
		if (FAILED(device->CreateTexture2D(&td, &init, tex.GetAddressOf()))) return false;
		return SUCCEEDED(device->CreateShaderResourceView(tex.Get(), nullptr, out.GetAddressOf()));
	}

	// 帯の断面(横 u の中央が1、端が0のなめらかな山)。筋・リング・枠の線に使う。
	float BandProfile(float u)
	{
		const float x = std::fabs(2.0f * u - 1.0f);
		const float k = std::clamp(1.0f - x, 0.0f, 1.0f);
		return k * k * (3.0f - 2.0f * k);
	}

	bool CreateGeneratedTextures(Shared& s)
	{
		// 帯(64×4): 横は山、縦は一定。
		{
			const int w = 64, h = 4;
			std::vector<uint8_t> px(static_cast<size_t>(w * h * 4));
			for (int y = 0; y < h; ++y) {
				for (int x = 0; x < w; ++x) {
					const float a = BandProfile((x + 0.5f) / w);
					uint8_t* p = &px[static_cast<size_t>((y * w + x) * 4)];
					p[0] = p[1] = p[2] = 255;
					p[3] = static_cast<uint8_t>(std::lround(a * 255.0f));
				}
			}
			if (!CreateTextureRgba(w, h, px, s.textures[GoalExp::kTexBand])) return false;
		}
		// 光の柱(32×128): 横は山、縦は根元(画像の下 = v=1)が明るく上は透明。
		{
			const int w = 32, h = 128;
			std::vector<uint8_t> px(static_cast<size_t>(w * h * 4));
			for (int y = 0; y < h; ++y) {
				const float v = (y + 0.5f) / h;
				const float vertical = std::pow(v, 1.8f);
				for (int x = 0; x < w; ++x) {
					const float a = BandProfile((x + 0.5f) / w) * vertical;
					uint8_t* p = &px[static_cast<size_t>((y * w + x) * 4)];
					p[0] = p[1] = p[2] = 255;
					p[3] = static_cast<uint8_t>(std::lround(a * 255.0f));
				}
			}
			if (!CreateTextureRgba(w, h, px, s.textures[GoalExp::kTexPillar])) return false;
		}
		// 四角(16×16): 縁を1画素だけ柔らかく(残り火・光る破片)。
		{
			const int w = 16, h = 16;
			std::vector<uint8_t> px(static_cast<size_t>(w * h * 4));
			for (int y = 0; y < h; ++y) {
				for (int x = 0; x < w; ++x) {
					const bool edge = (x == 0 || y == 0 || x == w - 1 || y == h - 1);
					uint8_t* p = &px[static_cast<size_t>((y * w + x) * 4)];
					p[0] = p[1] = p[2] = 255;
					p[3] = edge ? 110 : 255;
				}
			}
			if (!CreateTextureRgba(w, h, px, s.textures[GoalExp::kTexSquare])) return false;
		}
		// 氷の棘(64×128。段階4): 画像の上(v=0)が先端、下(v=1)が根元(板を寝かせる描き方では、軸の + 側=先端が画像の上)。
		// 形は先の細い三角形。半透明の面(0.22)と、明るい縁(縁から内側へ消える)、中央の稜線(0.6)。外側は約1.5画素でなめらかに消す。
		{
			const int w = 64, h = 128;
			const float aa = 1.5f / (w * 0.5f);
			std::vector<uint8_t> px(static_cast<size_t>(w * h * 4));
			for (int y = 0; y < h; ++y) {
				const float v = (y + 0.5f) / h;
				const float half = std::pow(v, 0.9f);	// 半幅(0=先端、1=根元)
				for (int x = 0; x < w; ++x) {
					const float sx = std::fabs(2.0f * (x + 0.5f) / w - 1.0f);
					const float inside = half - sx;
					const float coverage = std::clamp(inside / aa + 0.5f, 0.0f, 1.0f);
					const float edge = 1.0f - std::clamp(inside / 0.14f, 0.0f, 1.0f);
					const float ridge = 1.0f - std::clamp(sx / 0.06f, 0.0f, 1.0f);
					const float a = coverage * std::max(0.22f, std::max(edge * 0.95f, ridge * 0.6f));
					uint8_t* p = &px[static_cast<size_t>((y * w + x) * 4)];
					p[0] = p[1] = p[2] = 255;
					p[3] = static_cast<uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f));
				}
			}
			if (!CreateTextureRgba(w, h, px, s.textures[GoalExp::kTexSpike])) return false;
		}
		// 三角形(32×32。氷の破片): 面0.45、縁が明るい。
		{
			const int w = 32, h = 32;
			const float vx[3] = { 0.5f, 0.06f, 0.94f };
			const float vy[3] = { 0.06f, 0.90f, 0.90f };
			std::vector<uint8_t> px(static_cast<size_t>(w * h * 4));
			for (int y = 0; y < h; ++y) {
				for (int x = 0; x < w; ++x) {
					const float u = (x + 0.5f) / w, v = (y + 0.5f) / h;
					float minDist = 1.0e9f;
					for (int e = 0; e < 3; ++e) {
						const int f = (e + 1) % 3;
						const float ex = vx[f] - vx[e], ey = vy[f] - vy[e];
						const float len = std::sqrt(ex * ex + ey * ey);
						// 辺からの距離(この頂点の並びでは内側が正。中心(0.5, 0.6)で3辺とも正になることを確かめた)
						const float d = ((u - vx[e]) * ey - (v - vy[e]) * ex) / len;
						minDist = std::min(minDist, d);
					}
					const float coverage = std::clamp(minDist / (1.5f / w) + 0.5f, 0.0f, 1.0f);
					const float edge = 1.0f - std::clamp(minDist / 0.12f, 0.0f, 1.0f);
					const float a = coverage * std::max(0.45f, edge);
					uint8_t* p = &px[static_cast<size_t>((y * w + x) * 4)];
					p[0] = p[1] = p[2] = 255;
					p[3] = static_cast<uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f));
				}
			}
			if (!CreateTextureRgba(w, h, px, s.textures[GoalExp::kTexTriangle])) return false;
		}
		// オーロラの幕(32×128。段階6): 画像の上(v=0)が幕の上端。縦は「下が緑(80,255,170)、中ほどが紫(170,90,255)、上が透明」。
		// 横は cos² の山(1.5m刻みで半幅1.5mの板を並べると、重なりの和が一定になり継ぎ目が見えない)。
		{
			const int w = 32, h = 128;
			std::vector<uint8_t> px(static_cast<size_t>(w * h * 4));
			for (int y = 0; y < h; ++y) {
				const float b = 1.0f - (y + 0.5f) / h;	// 下端からの高さ(0=下端、1=上端)
				const float k = std::clamp((b - 0.25f) / 0.40f, 0.0f, 1.0f);
				const float mix = k * k * (3.0f - 2.0f * k);
				const float r = 80.0f + (170.0f - 80.0f) * mix;
				const float g = 255.0f + (90.0f - 255.0f) * mix;
				const float bl = 170.0f + (255.0f - 170.0f) * mix;
				const float bottomFade = std::clamp(b / 0.08f, 0.0f, 1.0f);
				const float topFade = 1.0f - std::clamp((b - 0.55f) / 0.45f, 0.0f, 1.0f);
				const float vertical = bottomFade * topFade * topFade;
				for (int x = 0; x < w; ++x) {
					const float u = (x + 0.5f) / w;
					const float c = std::cos(3.14159265f * (u - 0.5f));
					const float a = vertical * c * c;
					uint8_t* p = &px[static_cast<size_t>((y * w + x) * 4)];
					p[0] = static_cast<uint8_t>(std::lround(r));
					p[1] = static_cast<uint8_t>(std::lround(g));
					p[2] = static_cast<uint8_t>(std::lround(bl));
					p[3] = static_cast<uint8_t>(std::lround(std::clamp(a, 0.0f, 1.0f) * 255.0f));
				}
			}
			if (!CreateTextureRgba(w, h, px, s.textures[GoalExp::kTexAurora])) return false;
		}
		return true;
	}

	bool EnsureLoaded()
	{
		Shared& s = GetShared();
		if (s.loaded) return true;
		if (s.failed) return false;
		const bool ok = LoadTextureWithMips("assets/effect/circle_05.png", s.textures[GoalExp::kTexCircle])
			&& LoadTextureWithMips("assets/effect/smoke_04.png", s.textures[GoalExp::kTexSmoke])
			&& CreateGeneratedTextures(s)
			&& s.renderer.Create(GoalExp::kMaxInstances);
		if (!ok) {
			LOG_WARN("GoalExplosion", "load failed (assets/effect/circle_05.png, smoke_04.png, generated textures or shader/particle*.hlsl); goal explosion disabled");
			s.renderer.Release();
			for (auto& t : s.textures) t.Reset();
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
		for (auto& t : s.textures) t.Reset();
		s.loaded = false;
		s.failed = false;
	}

	float GlowFor(GoalExp::GlowKind kind, float typeScale)
	{
		const GlowParams& g = GlowParams::Get();
		float v = 0.0f;
		switch (kind) {
		case GoalExp::kGlowSpark: v = g.goalExpSpark; break;
		case GoalExp::kGlowOrb: v = g.goalExpOrb; break;
		case GoalExp::kGlowCore: v = g.goalExpCore; break;
		case GoalExp::kGlowRing: v = g.goalExpRing; break;
		case GoalExp::kGlowPillar: v = g.goalExpPillar; break;
		case GoalExp::kGlowLine: v = g.goalExpLine; break;
		case GoalExp::kGlowSheet: v = g.goalExpSheet; break;
		default: v = 0.0f; break;
		}
		return v * typeScale;
	}

	float SoftFor(GoalExp::SoftKind kind)
	{
		const SoftParticleParams& sp = SoftParticleParams::Get();
		switch (kind) {
		case GoalExp::kSoftOrb: return sp.goalExpOrb;
		case GoalExp::kSoftSmoke: return sp.goalExpSmoke;
		default: return 0.0f;
		}
	}

	//--------------------------------------------------------------------------
	// 演出
	//--------------------------------------------------------------------------
	class GoalExplosionEffect : public IEffect {
	public:
		GoalExplosionEffect(const GoalExp::Setup& setup, bool replay)
			: m_core(setup)
		{
			m_name = replay ? "goal_explosion_replay" : "goal_explosion";
			m_priority = 10;
			m_cancelOnKickoff = true;
			++g_stats.spawned;
			if (replay) ++g_stats.spawnedReplay;
			++g_stats.alive;
			g_stats.lastVariant = m_core.Kind();
			g_stats.lastTeam = setup.team;
			g_stats.lastIntensity = m_core.Intensity();
			g_stats.lastSeed = setup.seed;
		}
		~GoalExplosionEffect() override { --g_stats.alive; }

		void Update(float deltaSeconds) override
		{
			m_core.Update(deltaSeconds);
			g_stats.lastAge = m_core.Age();
			g_stats.lastFlashAge = m_core.FlashAge();
			g_stats.lastFlash = m_core.ScreenFlashLevel();
			++g_stats.updates;
			if (m_core.Finished()) m_finished = true;
		}

		void Draw3D(const Vector3& cameraPosition) override
		{
			// GOAL文字の左右の向きを、最初の描画のカメラの位置で1回だけ決める(ゴールの爆発・リプレイの爆発・選ぶ画面のプレビューが同じ入口を通る)。
			m_core.DecideLetterSide(cameraPosition);
			m_core.Build(cameraPosition, m_batches);
			if (m_batches.Total() == 0 || !EnsureLoaded()) return;
			Shared& s = GetShared();
			const float typeGlow = GoalExplosionParams::Get().types[m_core.Kind()].glowScale;
			s.renderer.Begin();
			// 描画部品の上限(1回の DrawBatch で2048)を超えるまとまりは、2048ずつに分けて描く(黙って切り捨てない。2026-11-26、段階4)。
			// 分けた回数は統計(fx_goalexp_chunked)に数え、最初の1回だけログに出す。既定の強さ・倍率ではどの種類も超えない(GOALEXP_SIM の over_cap)。
			auto drawList = [&](const std::vector<Fx::ParticleInstance>& list, const GoalExp::BatchInfo& info, const Fx::BatchParams& params) {
				const int total = static_cast<int>(list.size());
				if (total > GoalExp::kMaxInstances) {
					++g_stats.chunkedDraws;
					static bool logged = false;
					if (!logged) {
						logged = true;
						LOG_INFO("GoalExplosion", "a batch has %d instances (over the %d cap): drawn in parts (kind %d)", total, GoalExp::kMaxInstances, m_core.Kind());
					}
				}
				for (int first = 0; first < total; first += GoalExp::kMaxInstances) {
					const int count = std::min(GoalExp::kMaxInstances, total - first);
					s.renderer.DrawBatch(list.data() + first, count, s.textures[info.texture].Get(), info.additive, params);
				}
			};
			for (int b = 0; b < GoalExp::kBatchCount; ++b) {
				const std::vector<Fx::ParticleInstance>& list = m_batches.list[b];
				const std::vector<Fx::ParticleInstance>& nearList = m_batches.nearList[b];
				if (list.empty() && nearList.empty()) continue;
				const GoalExp::BatchInfo& info = GoalExp::GetBatchInfo(b);
				Fx::BatchParams params;
				params.glow = GlowFor(info.glow, typeGlow) * info.glowMul;
				params.softWidth = SoftFor(info.soft);
				if (info.texture == GoalExp::kTexSmoke) {
					params.rgbMix = 0.0f;	// 煙は画像の形(アルファ)だけを使い、色は粒子の色(ブーストの煙と同じ考え方)
				}
				if (!list.empty()) drawList(list, info, params);
				// 段階7b(案D): ニアフェードが掛かった近くの大きな粒は、シーンへは薄くして描き(色は Core が薄くした値)、発光の2回目の描画からは外す。
				// 奥から手前へ並べる煙では、近くの粒(カメラに近い)を後に描くので、並びの崩れは小さい。
				if (!nearList.empty()) {
					Fx::BatchParams nearParams = params;
					nearParams.glow = 0.0f;
					drawList(nearList, info, nearParams);
					g_stats.nearDrawn += static_cast<uint32_t>(nearList.size());
				}
			}
			g_stats.nearCulled += static_cast<uint32_t>(m_batches.nearCulled);
			s.renderer.End();
		}

		void Draw2D() override
		{
			const float level = m_core.ScreenFlashLevel();
			if (level <= 0.002f) return;
			const Hud2D::Layer previous = Hud2D::GetLayer();
			Hud2D::SetLayer(Hud2D::Layer::Foreground);	// GOAL! の文字と同じ層。この演出は GOAL! より先に登録しているので、文字より先に描く
			const Vector3 c = m_core.ScreenFlashColor();
			Hud2D::FillScreenAdditive(Color(c.x, c.y, c.z, level));
			Hud2D::SetLayer(previous);
		}

	private:
		GoalExp::Core m_core;
		GoalExp::Batches m_batches;
	};

	GoalExp::Setup MakeSetup(const GameEvents::Event& e)
	{
		GoalExp::Setup s;
		s.kind = GoalExplosionStyle::Normalize(e.variant);
		s.team = (e.team == 1) ? 1 : 0;
		s.origin = e.position;
		s.ballSpeed = e.strength;
		s.seed = e.seed ? e.seed : static_cast<uint32_t>(e.sequence * 2654435761ull + 12345ull);
		if (s.seed == 0) s.seed = 1;
		s.arena = EffectArenaInfo::Current();
		return s;
	}

	std::unique_ptr<IEffect> MakeGoalExplosion(const GameEvents::Event& e)
	{
		return std::make_unique<GoalExplosionEffect>(MakeSetup(e), false);
	}
	std::unique_ptr<IEffect> MakeGoalExplosionReplay(const GameEvents::Event& e)
	{
		return std::make_unique<GoalExplosionEffect>(MakeSetup(e), true);
	}
}

const EffectDef& GoalExplosionDef()
{
	static const EffectDef def{ "goal_explosion", GameEvents::Type::GoalScored, &MakeGoalExplosion, &ReleaseShared };
	return def;
}

const EffectDef& GoalExplosionReplayDef()
{
	static const EffectDef def{ "goal_explosion_replay", GameEvents::Type::ReplayGoalBurst, &MakeGoalExplosionReplay, nullptr };
	return def;
}

GoalExplosionStats PeekGoalExplosionStats()
{
	return g_stats;
}
