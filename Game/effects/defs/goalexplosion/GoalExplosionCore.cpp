#include "GoalExplosionCore.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "GoalExplosionParams.h"
#include "GoalExplosionRecipes.h"
#include "../../../gameplay/GoalExplosionStyle.h"

namespace GoalExp {

	namespace {
		constexpr float kPi = 3.14159265f;
		constexpr float kFloorY = 0.05f;			// 粒子が跳ねる床の高さ
		constexpr float kFloorLayerY = 0.03f;		// 床に寝かせる層を床から浮かせる量(ソフトの幅は0)
		constexpr float kRingFloorY = 0.04f;		// 床のリング(床の光より少し上。重なってちらつかないように)
		constexpr int kFloorRingSegments = 56;
		constexpr int kAirRingSegments = 48;

		float Saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }
		float EaseOut(float x) { x = Saturate(x); const float u = 1.0f - x; return 1.0f - u * u * u; }
		float SmoothStep(float a, float b, float x) { const float t = Saturate((x - a) / (b - a)); return t * t * (3.0f - 2.0f * t); }
		Vector3 Lerp3(const Vector3& a, const Vector3& b, float t) { return a + (b - a) * t; }

		Fx::ParticleInstance MakeInstance(const Vector3& c, float halfWidth, const Vector3& color, float alpha)
		{
			Fx::ParticleInstance inst;
			std::memset(&inst, 0, sizeof(inst));
			inst.center[0] = c.x; inst.center[1] = c.y; inst.center[2] = c.z;
			inst.halfWidth = halfWidth;
			inst.color[0] = color.x; inst.color[1] = color.y; inst.color[2] = color.z; inst.color[3] = alpha;
			return inst;
		}
		void SetAxis(Fx::ParticleInstance& inst, const Vector3& axis, float halfLength)
		{
			inst.axis[0] = axis.x; inst.axis[1] = axis.y; inst.axis[2] = axis.z;
			inst.halfLength = halfLength;
		}
		void SetNormal(Fx::ParticleInstance& inst, const Vector3& n)
		{
			inst.normal[0] = n.x; inst.normal[1] = n.y; inst.normal[2] = n.z;
		}

		Vector3 Ramp(const Particle& p, float u)
		{
			if (u < p.mid) return Lerp3(p.c0, p.c1, p.mid > 0.0f ? u / p.mid : 1.0f);
			return Lerp3(p.c1, p.c2, (u - p.mid) / std::max(1.0e-4f, 1.0f - p.mid));
		}

		uint64_t Fnv(uint64_t h, const void* data, size_t bytes)
		{
			const uint8_t* b = static_cast<const uint8_t*>(data);
			for (size_t i = 0; i < bytes; ++i) {
				h ^= b[i];
				h *= 1099511628211ull;
			}
			return h;
		}

		const BatchInfo kBatchInfos[kBatchCount] = {
			{ kTexCircle, true, kGlowNone, kSoftNone, false, 1.0f, 2.8f, 2.8f },	// FloorGlow (near fade 0.7 -> 1.4)
			{ kTexBand, true, kGlowRing, kSoftNone, false },		// FloorRing
			{ kTexSmoke, false, kGlowNone, kSoftSmoke, true, 1.0f, 1.0f, 1.0f },	// Smoke (near fade 0.25 -> 0.5)
			{ kTexBand, true, kGlowSpark, kSoftNone, false },		// Spark
			{ kTexCircle, true, kGlowOrb, kSoftOrb, false, 1.0f, 1.0f, 1.0f },		// Orb (near fade 0.25 -> 0.5)
			{ kTexCircle, true, kGlowCore, kSoftNone, false, 1.0f, 2.0f, 1.8f },	// Core (near fade 0.5 -> 0.9)
			{ kTexBand, true, kGlowRing, kSoftNone, false },		// Ring
			{ kTexPillar, true, kGlowPillar, kSoftNone, false },	// Pillar
			{ kTexBand, true, kGlowLine, kSoftNone, false },		// Line
			{ kTexSquare, true, kGlowSpark, kSoftNone, false },		// Ember
			{ kTexSpike, true, kGlowSheet, kSoftNone, false },		// Spike (soft width 0: the root grows out of the floor)
			{ kTexTriangle, true, kGlowSpark, kSoftNone, false },	// Shard
			{ kTexBand, true, kGlowLine, kSoftNone, false },		// Bolt
			{ kTexCircle, true, kGlowSpark, kSoftNone, false },	// Dot (GOAL letters; was Star of the galaxy, same index)
			{ kTexBand, true, kGlowCore, kSoftNone, false },		// Meteor
			{ kTexSquare, false, kGlowNone, kSoftNone, false },	// Rock (alpha blend, dark)
			{ kTexBand, true, kGlowRing, kSoftNone, false, 0.5f },	// Grid (floor lines; wide area -> half glow)
			{ kTexBand, true, kGlowSheet, kSoftNone, false },		// Bar
			{ kTexAurora, true, kGlowSheet, kSoftNone, false, 0.4f },	// Sheet (aurora curtains; large area -> weak glow)
		};
	}

	const BatchInfo& GetBatchInfo(int batch) { return kBatchInfos[std::clamp(batch, 0, kBatchCount - 1)]; }

	void Batches::Clear()
	{
		for (auto& l : list) l.clear();
		for (auto& l : nearList) l.clear();
		nearCulled = 0;
		for (int& c : nearCulledBy) c = 0;
	}
	int Batches::NearTotal() const
	{
		int n = 0;
		for (const auto& l : nearList) n += static_cast<int>(l.size());
		return n;
	}
	int Batches::Total() const
	{
		int n = 0;
		for (const auto& l : list) n += static_cast<int>(l.size());
		for (const auto& l : nearList) n += static_cast<int>(l.size());	// 段階7b: 近くの粒も描く(遠いカメラでは0)
		return n;
	}
	int Batches::MaxList() const
	{
		int n = 0;
		for (const auto& l : list) n = std::max(n, static_cast<int>(l.size()));
		for (const auto& l : nearList) n = std::max(n, static_cast<int>(l.size()));	// 別の DrawBatch で描くので別に数える
		return n;
	}

	float EndFade(float t) { return 1.0f - SmoothStep(kEndFadeStart, kEndFadeEnd, t); }

	float SafeFlicker(float t, float until, float phase)
	{
		if (t >= until) return 1.0f;
		const float amp = 0.2f * (1.0f - SmoothStep(until - 0.15f, until, t));
		return 1.0f + amp * std::sin(2.0f * kPi * 2.5f * t + phase);
	}

	//--------------------------------------------------------------------------
	// 画面フラッシュ
	//--------------------------------------------------------------------------
	void ScreenFlash::Schedule(float time, float strength, PulseMode mode)
	{
		if (strength <= 0.0f) return;
		if (mode == PulseMode::Strong) {
			m_pulses.push_back({ time, strength, false });
			m_lastAccepted = time;
			return;
		}
		if (mode == PulseMode::Soft) {
			m_pulses.push_back({ time, strength * 0.3f, true });
			return;
		}
		if (time - m_lastAccepted >= 0.34f) {
			m_pulses.push_back({ time, strength, false });
			m_lastAccepted = time;
		} else {
			m_pulses.push_back({ time, strength * 0.3f, true });
		}
	}

	void ScreenFlash::Advance(float age, float flashAge)
	{
		for (Pulse& p : m_pulses) {
			if (p.start < 0.0f && age >= p.time) p.start = flashAge;
		}
	}

	float ScreenFlash::Level(float flashAge) const
	{
		float level = 0.0f;
		for (const Pulse& p : m_pulses) {
			if (p.start < 0.0f) continue;
			const float dt = flashAge - p.start;
			if (dt < 0.0f) continue;
			if (!p.soft) {
				if (dt < 0.12f) {
					const float k = 1.0f - dt / 0.12f;
					level += p.strength * k * k;
				}
			} else if (dt < 0.3f) {
				const float rise = SmoothStep(0.0f, 0.1f, dt);
				const float fall = 1.0f - SmoothStep(0.1f, 0.3f, dt);
				level += p.strength * rise * fall;
			}
		}
		return Saturate(level);
	}

	int ScreenFlash::AcceptedCount() const
	{
		int n = 0;
		for (const Pulse& p : m_pulses) n += p.soft ? 0 : 1;
		return n;
	}
	int ScreenFlash::SoftenedCount() const
	{
		return static_cast<int>(m_pulses.size()) - AcceptedCount();
	}

	//--------------------------------------------------------------------------
	// Core
	//--------------------------------------------------------------------------
	Core::Core(const Setup& setup)
		: m_setup(setup)
	{
		m_setup.kind = GoalExplosionStyle::Normalize(setup.kind);
		m_rng = setup.seed ? setup.seed : 0x9E3779B9u;
		const GoalExplosionTypeTune& tune = GoalExplosionParams::Get().types[m_setup.kind];
		m_intensity = GoalExplosionStyle::Intensity(setup.ballSpeed);
		m_ctx.origin = setup.origin;
		m_ctx.goalSign = (setup.origin.z >= 0.0f) ? 1 : -1;
		m_ctx.intensity = m_intensity;
		m_ctx.speedScale = GoalExplosionStyle::SpeedScale(m_intensity);
		m_ctx.countScale = m_intensity * tune.countScale;
		m_ctx.sizeScale = tune.sizeScale;
		m_ctx.white = Vector3(1.0f, 1.0f, 1.0f);
		m_ctx.hot = Vector3(1.0f, 0.78f, 0.40f);
		m_ctx.teamColor = (setup.team == 1) ? Vector3(1.0f, 0.48f, 0.10f) : Vector3(0.15f, 0.55f, 1.0f);
		m_ctx.typeColor = m_ctx.teamColor;
		m_ctx.dark = m_ctx.teamColor * 0.25f;
		m_layers.flashColor = m_ctx.teamColor;
		m_screenFlashColor = Lerp3(m_ctx.white, m_ctx.teamColor, 0.5f);
		ApplyRecipe(*this);	// 種類ごとの設定データ(粒子を出し、層とフラッシュを決める)
	}

	float Core::Random01()
	{
		m_rng ^= m_rng << 13;
		m_rng ^= m_rng >> 17;
		m_rng ^= m_rng << 5;
		return static_cast<float>(m_rng & 0xFFFFFF) / static_cast<float>(0x1000000);
	}

	Vector3 Core::RandomDirection()
	{
		const float z = Range(-1.0f, 1.0f);
		const float t = Range(0.0f, 2.0f * kPi);
		const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
		return Vector3(r * std::cos(t), z, r * std::sin(t));
	}

	void Core::Update(float deltaSeconds)
	{
		const float dt = std::max(0.0f, deltaSeconds);
		m_age += dt;
		if (m_updatedOnce) {
			m_flashAge += dt;
		}
		m_updatedOnce = true;
		m_flash.Advance(m_age, m_flashAge);
		// 雷の落ちる時刻: 演出の時計がその時刻に達したフレームを記録する(そのフレームで最大の明るさ=音の落ちる音と同じフレーム)。
		for (size_t i = 0; i < m_special.strikeTimes.size(); ++i) {
			if (m_special.strikeStart[i] < 0.0f && m_age >= m_special.strikeTimes[i]) m_special.strikeStart[i] = m_age;
		}
		// 隕石の着弾の時刻も同じ(そのフレームで着弾の層が最大=音の着弾の音と同じフレーム)。
		for (size_t i = 0; i < m_special.impactTimes.size(); ++i) {
			if (m_special.impactStart[i] < 0.0f && m_age >= m_special.impactTimes[i]) m_special.impactStart[i] = m_age;
		}
		// 音波の拍・サイバーのスキャンの終わりも同じ(段階6)。
		for (size_t i = 0; i < m_special.beatTimes.size(); ++i) {
			if (m_special.beatStart[i] < 0.0f && m_age >= m_special.beatTimes[i]) m_special.beatStart[i] = m_age;
		}
		if (m_special.gridRadius > 0.0f && m_special.scanStart < 0.0f && m_age >= m_special.gridGrow) m_special.scanStart = m_age;
		for (Particle& p : m_particles) {
			const float before = p.age;
			p.age += dt;
			if (p.age <= p.delay) continue;
			const float step = std::min(dt, p.age - std::max(before, p.delay));
			p.vel *= std::exp(-p.drag * step);
			p.vel.y += p.gravity * step;
			p.pos += p.vel * step;
			p.rot += p.spin * step;
			if (p.bounce && p.pos.y < kFloorY && p.vel.y < 0.0f) {
				p.pos.y = kFloorY;
				p.vel.y *= -p.restitution;
				p.vel.x *= 0.7f;
				p.vel.z *= 0.7f;
			}
		}
	}

	void Core::DecideLetterSide(const Vector3& cameraPosition)
	{
		SpecialData& sp = m_special;
		if (sp.letters.empty() || sp.letterSide != 0) return;
		// カメラがゴールの面より奥(ゴールの中・裏)にあるときだけ、左右を反転する(そこから見て読める並びにする)。
		const bool behind = (static_cast<float>(m_ctx.goalSign) * cameraPosition.z) > (static_cast<float>(m_ctx.goalSign) * sp.letterPlaneZ);
		sp.letterSide = behind ? -1 : 1;
		if (!behind) return;
		// 文字の並びはゴールの中心(x=0)を軸に左右対称に置いてあるので、反転は x の符号を変えるだけ。
		for (LetterDot& d : sp.letters) d.target.x = -d.target.x;
		for (int i = sp.letterSparkBegin; i < sp.letterSparkEnd && i < static_cast<int>(m_particles.size()); ++i) {
			m_particles[static_cast<size_t>(i)].pos.x = -m_particles[static_cast<size_t>(i)].pos.x;
		}
	}

	float Core::ScreenFlashLevel() const
	{
		return m_flash.Level(m_flashAge) * GoalExplosionParams::Get().flashScale * EndFade(m_age);
	}

	bool Core::InsideArenaFloor(float x, float z) const
	{
		const EffectArenaInfo& a = m_setup.arena;
		if (std::fabs(x) <= a.fieldHalfWidth && std::fabs(z) <= a.goalLineZ) return true;
		return std::fabs(x) <= a.goalHalfWidth && std::fabs(z) <= a.goalLineZ + a.goalDepth;
	}

	void Core::Build(const Vector3& cameraPosition, Batches& out) const
	{
		out.Clear();
		const float endFade = EndFade(m_age);
		if (endFade <= 0.0f) return;
		BuildLayers(cameraPosition, endFade, out);
		BuildSpecial(cameraPosition, endFade, out);
		BuildParticles(cameraPosition, endFade, out);
		// 煙(通常ブレンド)は奥から手前へ。
		std::vector<Fx::ParticleInstance>& smoke = out.list[kBatchSmoke];
		std::sort(smoke.begin(), smoke.end(), [&](const Fx::ParticleInstance& a, const Fx::ParticleInstance& b) {
			const Vector3 pa(a.center[0], a.center[1], a.center[2]);
			const Vector3 pb(b.center[0], b.center[1], b.center[2]);
			return (pa - cameraPosition).LengthSquared() > (pb - cameraPosition).LengthSquared();
		});
		ApplyNearFade(cameraPosition, out);
	}

	//--------------------------------------------------------------------------
	// ニアフェード(段階7b。案A・案D): カメラの近くで画面を大きく覆う板(光の玉・煙・閃光・床の光)ほど薄くし、ほぼ透明になったら描くリストから外す。
	// 目安は「半径÷カメラからの距離」(画面を覆う割合)。薄くし始める値以下の粒は計算を飛ばし、値も並びも1ビットも変えない
	// (遠いカメラの見た目と GOALEXP_SIM のハッシュを変えないため)。薄くした粒は nearList へ移し、描く側が発光の2回目の描画から外す(案D)。
	// 距離には下限を付ける(カメラが粒の中に入っても割り算が壊れない)。氷の棘など、ここに無いまとまりには掛けない。
	//--------------------------------------------------------------------------
	void Core::ApplyNearFade(const Vector3& cameraPosition, Batches& out) const
	{
		constexpr float kMinDistance = 0.05f;
		constexpr float kCullAlpha = 0.003f;	// これより薄くなった粒は描かない(粒子の組み立てで使っている値と同じ)
		const GoalExplosionParams& gp = GoalExplosionParams::Get();
		const float baseStart = std::max(0.0f, gp.nearFadeStart);
		const float baseEnd = std::max(baseStart + 1.0e-3f, gp.nearFadeEnd);
		for (int b = 0; b < kBatchCount; ++b) {
			const BatchInfo& info = GetBatchInfo(b);
			if (info.nearStartMul <= 0.0f) continue;
			std::vector<Fx::ParticleInstance>& list = out.list[b];
			if (list.empty()) continue;
			const float start = baseStart * info.nearStartMul;
			const float end = std::max(start + 1.0e-3f, baseEnd * info.nearEndMul);
			// 遠いカメラでは1つも当たらないことが多いので、まず当たる粒があるかだけ調べる(無ければ何もしない)。
			bool any = false;
			for (const Fx::ParticleInstance& inst : list) {
				const Vector3 d(inst.center[0] - cameraPosition.x, inst.center[1] - cameraPosition.y, inst.center[2] - cameraPosition.z);
				const float dist = std::max(kMinDistance, d.Length());
				if (inst.halfWidth / dist > start) { any = true; break; }
			}
			if (!any) continue;
			std::vector<Fx::ParticleInstance> keep;
			keep.reserve(list.size());
			std::vector<Fx::ParticleInstance>& nearList = out.nearList[b];
			for (const Fx::ParticleInstance& inst : list) {
				const Vector3 d(inst.center[0] - cameraPosition.x, inst.center[1] - cameraPosition.y, inst.center[2] - cameraPosition.z);
				const float dist = std::max(kMinDistance, d.Length());
				const float cover = inst.halfWidth / dist;
				if (!(cover > start)) {
					keep.push_back(inst);
					continue;
				}
				const float fade = 1.0f - SmoothStep(start, end, cover);
				const float alpha = inst.color[3] * fade;
				if (!(alpha >= kCullAlpha)) {	// NaN でも外す
					++out.nearCulled;
					++out.nearCulledBy[b];
					continue;
				}
				Fx::ParticleInstance faded = inst;
				faded.color[3] = alpha;
				nearList.push_back(faded);
			}
			list.swap(keep);
		}
	}

	void Core::BuildParticles(const Vector3& cameraPosition, float endFade, Batches& out) const
	{
		(void)cameraPosition;
		for (const Particle& p : m_particles) {
			const float a = p.age - p.delay;
			if (a <= 0.0f || a >= p.life) continue;
			const float u = Saturate(a / p.life);
			const float fadeIn = std::min(1.0f, a / 0.02f);
			const Vector3 color = Ramp(p, u);
			switch (p.part) {
			case kPartSpark: {
				const float alpha = p.alpha * fadeIn * std::pow(1.0f - u, 1.5f) * endFade;
				if (alpha < 0.003f) break;
				const float speed = p.vel.Length();
				const Vector3 dir = speed > 1.0e-3f ? p.vel / speed : Vector3(0.0f, 1.0f, 0.0f);
				Fx::ParticleInstance inst = MakeInstance(p.pos, p.size0, color, alpha);
				SetAxis(inst, dir, std::max(0.04f, speed * 0.02f));	// 長さ = 速さ×0.04秒
				out.list[kBatchSpark].push_back(inst);
				break;
			}
			case kPartOrb: {
				const float alpha = p.alpha * fadeIn * std::pow(1.0f - u, 1.3f) * endFade;
				if (alpha < 0.003f) break;
				const float radius = p.size0 + (p.size1 - p.size0) * EaseOut(u);
				out.list[kBatchOrb].push_back(MakeInstance(p.pos, radius, color, alpha));
				break;
			}
			case kPartSmoke: {
				const float alpha = p.alpha * std::sin(kPi * u) * endFade;
				if (alpha < 0.003f) break;
				Fx::ParticleInstance inst = MakeInstance(p.pos, p.size0 + (p.size1 - p.size0) * u, color, alpha);
				inst.rotation = p.rot;
				out.list[kBatchSmoke].push_back(inst);
				break;
			}
			case kPartEmber: {
				const float flicker = 0.55f + 0.45f * (0.5f + 0.5f * std::sin(p.phase + 2.0f * kPi * p.flickerHz * a));
				const float alpha = p.alpha * fadeIn * flicker * (1.0f - u * u * u) * endFade;
				if (alpha < 0.003f) break;
				Fx::ParticleInstance inst = MakeInstance(p.pos, p.size0, color, alpha);
				inst.rotation = p.rot;
				out.list[kBatchEmber].push_back(inst);
				break;
			}
			case kPartDebris:
			case kPartShard: {
				const float alpha = p.alpha * fadeIn * std::pow(1.0f - u, 1.2f) * endFade;
				if (alpha < 0.003f) break;
				Fx::ParticleInstance inst = MakeInstance(p.pos, p.size0, color, alpha);
				inst.rotation = p.rot;
				out.list[p.part == kPartShard ? kBatchShard : kBatchEmber].push_back(inst);
				break;
			}
			case kPartRock: {
				// 暗い岩のかけら(通常ブレンド)。終わりの3割で薄くする。
				const float alpha = p.alpha * fadeIn * (1.0f - SmoothStep(0.7f, 1.0f, u)) * endFade;
				if (alpha < 0.003f) break;
				Fx::ParticleInstance inst = MakeInstance(p.pos, p.size0, color, alpha);
				inst.rotation = p.rot;
				out.list[kBatchRock].push_back(inst);
				break;
			}
			default:
				break;
			}
		}
	}

	void Core::BuildLayers(const Vector3& cameraPosition, float endFade, Batches& out) const
	{
		const float t = m_age;
		const Context& c = m_ctx;
		const float I = c.intensity * c.sizeScale;
		const Vector3 up(0.0f, 1.0f, 0.0f);

		// 閃光: 半径 7m×I×(1-exp(-18t))、不透明度 exp(-5t)。白 → 種類の色。
		if (m_layers.flash) {
			const float alpha = std::exp(-5.0f * t) * endFade;
			if (alpha > 0.005f) {
				const float radius = std::max(0.2f, 7.0f * I * m_layers.centerScale * (1.0f - std::exp(-18.0f * t)));
				const Vector3 color = Lerp3(c.white, m_layers.flashColor, SmoothStep(0.0f, 0.3f, t));
				out.list[kBatchCore].push_back(MakeInstance(c.origin, radius, color, alpha));
			}
		}

		// 床の光: 床に平たく置いた放射状のグラデーション(半径10m×I)。不透明度 0.9×exp(-decay×t)。
		if (m_layers.floorGlow) {
			const float alpha = 0.9f * std::exp(-m_layers.floorGlowDecay * t) * endFade;
			if (alpha > 0.005f) {
				Fx::ParticleInstance inst = MakeInstance(Vector3(c.origin.x, kFloorLayerY, c.origin.z), 10.0f * I * m_layers.centerScale, m_layers.flashColor, alpha);
				SetNormal(inst, up);
				SetAxis(inst, Vector3(1.0f, 0.0f, 0.0f), 0.0f);
				out.list[kBatchFloorGlow].push_back(inst);
			}
		}

		// 床のリング: 1秒で半径26m×I まで(ease-out)、不透明度 (1-u)^2。0.1秒遅れて白い2本目(18m)。どの種類でもチームカラー。
		// 1枚の大きな板にせず、短い板を円に並べる(画面全体を加算で塗る重さを避ける)。アリーナの床の外にはみ出す板は描かない。
		if (m_layers.floorRings) {
			struct RingSpec { float delay; float duration; float radius; float thickness; Vector3 color; float alpha; };
			const RingSpec rings[2] = {
				{ 0.0f, 1.0f, 26.0f * I, 1.6f, c.teamColor, 1.0f },
				{ 0.1f, 1.0f, 18.0f * I, 0.9f, Vector3(0.95f, 0.95f, 0.95f), 0.8f },
			};
			for (const RingSpec& r : rings) {
				const float u = (t - r.delay) / r.duration;
				if (u <= 0.0f || u >= 1.0f) continue;
				const float alpha = r.alpha * (1.0f - u) * (1.0f - u) * endFade;
				if (alpha < 0.005f) continue;
				const float radius = std::max(0.5f, r.radius * EaseOut(u));
				const float halfWidth = 0.5f * r.thickness * (1.0f - 0.5f * u) * std::max(0.6f, I);
				const float halfLen = kPi * radius / kFloorRingSegments * 1.04f;
				for (int i = 0; i < kFloorRingSegments; ++i) {
					const float th = (i + 0.5f) * 2.0f * kPi / kFloorRingSegments;
					const float x = c.origin.x + radius * std::cos(th);
					const float z = c.origin.z + radius * std::sin(th);
					if (!InsideArenaFloor(x, z)) continue;
					Fx::ParticleInstance inst = MakeInstance(Vector3(x, kRingFloorY, z), halfWidth, r.color, alpha);
					SetNormal(inst, up);
					SetAxis(inst, Vector3(-std::sin(th), 0.0f, std::cos(th)), halfLen);
					out.list[kBatchFloorRing].push_back(inst);
				}
			}
		}

		// 空中のリング: カメラの方を向いた円。0.5秒で半径14m×I まで(ease-out)、不透明度 (1-u)^2、太いものから細くなる。
		if (m_layers.airRing) {
			const float u = t / 0.5f;
			if (u > 0.0f && u < 1.0f) {
				const float alpha = (1.0f - u) * (1.0f - u) * endFade;
				Vector3 view = cameraPosition - c.origin;
				if (view.LengthSquared() < 1.0e-4f) view = Vector3(0.0f, 0.0f, -1.0f);
				view.Normalize();
				Vector3 a = view.Cross(up);
				if (a.LengthSquared() < 1.0e-4f) a = Vector3(1.0f, 0.0f, 0.0f);
				a.Normalize();
				Vector3 b = view.Cross(a);
				b.Normalize();
				const float radius = std::max(0.3f, 14.0f * I * m_layers.centerScale * EaseOut(u));
				const float halfWidth = (1.2f - 1.0f * u) * std::max(0.6f, I) * 0.5f;
				const float halfLen = kPi * radius / kAirRingSegments * 1.04f;
				const Vector3 color = Lerp3(c.white, m_layers.flashColor, SmoothStep(0.0f, 0.35f, t));
				for (int i = 0; i < kAirRingSegments; ++i) {
					const float th = (i + 0.5f) * 2.0f * kPi / kAirRingSegments;
					const Vector3 pos = c.origin + (a * std::cos(th) + b * std::sin(th)) * radius;
					Vector3 tangent = a * -std::sin(th) + b * std::cos(th);
					Fx::ParticleInstance inst = MakeInstance(pos, halfWidth, color, alpha);
					SetAxis(inst, tangent, halfLen);
					out.list[kBatchRing].push_back(inst);
				}
			}
		}

		// 光の柱: 中心から上へ40mの縦長の板(根元が明るく、上は透明)。幅は 2.2m×I から少し広がる。不透明度 exp(-1.6t)。
		if (m_layers.pillar) {
			const float alpha = std::exp(-1.6f * t) * endFade;
			if (alpha > 0.005f) {
				const float halfWidth = 1.1f * I * (1.0f + 0.3f * std::min(t, 1.0f));
				Fx::ParticleInstance inst = MakeInstance(c.origin + up * 20.0f, halfWidth, Lerp3(c.white, m_layers.flashColor, 0.45f), alpha);
				SetAxis(inst, up, 20.0f);
				out.list[kBatchPillar].push_back(inst);
			}
		}

		// ゴール枠の発光: ボールが入ったゴールの枠(左のポスト → 丸い角 → クロスバー → 丸い角 → 右のポスト)を、短い筋の並びで光らせる。
		// exp(-decay×t)(decay の既定は2.2=今までと同じ。GOAL文字は1.0)。
		if (m_layers.frameGlow) {
			float alpha = std::exp(-m_layers.frameGlowDecay * t) * endFade;
			if (t < m_layers.frameFlickerUntil) alpha *= SafeFlicker(t, m_layers.frameFlickerUntil, 0.7f);
			if (alpha > 0.005f) {
				std::vector<Vector3> path;
				BuildFramePath(path);
				for (size_t i = 0; i + 1 < path.size(); ++i) {
					Vector3 d = path[i + 1] - path[i];
					const float len = d.Length();
					if (len < 1.0e-3f) continue;
					d /= len;
					Fx::ParticleInstance inst = MakeInstance((path[i] + path[i + 1]) * 0.5f, 0.32f, m_layers.flashColor, alpha);
					SetAxis(inst, d, len * 0.5f + 0.15f);
					out.list[kBatchLine].push_back(inst);
				}
			}
		}
	}

	void Core::BuildFramePath(std::vector<Vector3>& path) const
	{
		const EffectArenaInfo& ar = m_setup.arena;
		const float z = m_ctx.goalSign * (ar.goalLineZ + ar.goalPostForwardOffset);
		const float hw = ar.goalHalfWidth;
		const float h = ar.goalHeight;
		const float R = std::clamp(ar.goalCornerRadius, 0.0f, std::min(hw * 0.95f, h * 0.5f));
		path.clear();
		path.reserve(64);
		auto addLine = [&](const Vector3& p0, const Vector3& p1) {
			const float len = (p1 - p0).Length();
			const int n = std::max(1, static_cast<int>(std::ceil(len / 0.8f)));
			for (int i = (path.empty() ? 0 : 1); i <= n; ++i) path.push_back(Lerp3(p0, p1, static_cast<float>(i) / n));
		};
		auto addArc = [&](float cx, float cy, float a0, float a1) {
			const int n = 8;
			for (int i = 1; i <= n; ++i) {
				const float ang = a0 + (a1 - a0) * static_cast<float>(i) / n;
				path.push_back(Vector3(cx + R * std::cos(ang), cy + R * std::sin(ang), z));
			}
		};
		addLine(Vector3(-hw, 0.0f, z), Vector3(-hw, h - R, z));
		if (R > 0.01f) addArc(-hw + R, h - R, kPi, kPi * 0.5f);
		addLine(Vector3(-hw + R, h, z), Vector3(hw - R, h, z));
		if (R > 0.01f) addArc(hw - R, h - R, kPi * 0.5f, 0.0f);
		addLine(Vector3(hw, h - R, z), Vector3(hw, 0.0f, z));
	}

	uint64_t Core::StateHash() const
	{
		uint64_t h = 1469598103934665603ull;
		for (const Particle& p : m_particles) {
			h = Fnv(h, &p.pos, sizeof(p.pos));
			h = Fnv(h, &p.vel, sizeof(p.vel));
			h = Fnv(h, &p.age, sizeof(p.age));
			h = Fnv(h, &p.rot, sizeof(p.rot));
		}
		h = Fnv(h, &m_age, sizeof(m_age));
		return h;
	}

} // namespace GoalExp
