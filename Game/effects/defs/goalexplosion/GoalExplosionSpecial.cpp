//==============================================================================
// GoalExplosionSpecial.cpp
//
//   ゴール爆発の「種類ごとの専用の層」(共通の部品で表せないもの。段階4: 氷の棘、雷の稲妻とゴール枠の放電)。
//   データは GoalExplosionRecipes.cpp が Core::Special() に作り、ここでは毎フレームの描画用インスタンスを作るだけ(GPU を使わない)。
//   形を作り直す乱数は、爆発の種(Setup::seed)と時刻の区切りから毎回作る(Core の乱数・ほかの乱数には触れない。同じ種なら同じ形)。
//   炎などの専用の層を持たない種類では SpecialData が空なので、何も足さない。
//==============================================================================
#include "GoalExplosionCore.h"
#include <algorithm>
#include <cmath>
#include <cstring>

namespace GoalExp {

	namespace {
		constexpr float kPi = 3.14159265f;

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

		// 形を作り直すための小さな乱数(種と区切りの番号から作る。xorshift32)。
		struct ShapeRng {
			uint32_t s;
			ShapeRng(uint32_t seed, uint32_t a, uint32_t b)
			{
				uint32_t h = seed * 2654435761u ^ (a + 0x9E3779B9u) * 2246822519u ^ (b + 0x7F4A7C15u) * 3266489917u;
				h ^= h >> 15; h *= 2246822519u; h ^= h >> 13; h *= 3266489917u; h ^= h >> 16;
				s = h ? h : 0x1234567u;
			}
			float Next01()
			{
				s ^= s << 13; s ^= s >> 17; s ^= s << 5;
				return static_cast<float>(s & 0xFFFFFF) / static_cast<float>(0x1000000);
			}
			float Range(float a, float b) { return a + (b - a) * Next01(); }
			Vector3 Direction()
			{
				const float z = Range(-1.0f, 1.0f);
				const float t = Range(0.0f, 2.0f * kPi);
				const float r = std::sqrt(std::max(0.0f, 1.0f - z * z));
				return Vector3(r * std::cos(t), z, r * std::sin(t));
			}
		};

		// 中点変位: a → b の線を levels 回分割し、各区間の中点を「区間の長さ×rough」以内でずらす(区間に垂直な向き)。
		// planeNormal を渡すと、その向きの成分を除く(ゴール枠の放電は枠の面の中でずらす)。
		void Midpoint(const Vector3& a, const Vector3& b, int levels, float rough, ShapeRng& rng, const Vector3* planeNormal, std::vector<Vector3>& out)
		{
			out.clear();
			out.push_back(a);
			out.push_back(b);
			std::vector<Vector3> next;
			for (int l = 0; l < levels; ++l) {
				next.clear();
				next.reserve(out.size() * 2);
				for (size_t i = 0; i + 1 < out.size(); ++i) {
					const Vector3& p = out[i];
					const Vector3& q = out[i + 1];
					Vector3 d = q - p;
					const float len = d.Length();
					next.push_back(p);
					if (len < 1.0e-4f) continue;
					d /= len;
					Vector3 perp = rng.Direction();
					perp -= d * perp.Dot(d);
					if (planeNormal) perp -= *planeNormal * perp.Dot(*planeNormal);
					if (perp.LengthSquared() < 1.0e-6f) perp = Vector3(0.0f, 1.0f, 0.0f).Cross(d);
					if (perp.LengthSquared() > 1.0e-8f) perp.Normalize();
					next.push_back((p + q) * 0.5f + perp * (rng.Range(-rough, rough) * len));
				}
				next.push_back(out.back());
				out.swap(next);
			}
		}

		// 折れ線を筋の並びで描く(各区間に1本。継ぎ目が切れないよう少し重ねる)。
		void PushPolyline(const std::vector<Vector3>& pts, float halfWidth, const Vector3& color, float alpha, std::vector<Fx::ParticleInstance>& out)
		{
			for (size_t i = 0; i + 1 < pts.size(); ++i) {
				Vector3 d = pts[i + 1] - pts[i];
				const float len = d.Length();
				if (len < 1.0e-4f) continue;
				d /= len;
				Fx::ParticleInstance inst = MakeInstance((pts[i] + pts[i + 1]) * 0.5f, halfWidth, color, alpha);
				inst.axis[0] = d.x; inst.axis[1] = d.y; inst.axis[2] = d.z;
				inst.halfLength = len * 0.5f + halfWidth * 0.5f;
				out.push_back(inst);
			}
		}

		// 色相(0〜1)→ 色(彩度0.8・明るさ1)。音波の棒の虹色。
		Vector3 HueToColor(float h)
		{
			const float s = 0.8f;
			const float x = h * 6.0f;
			const int i = static_cast<int>(x) % 6;
			const float f = x - std::floor(x);
			const float p = 1.0f - s, q = 1.0f - s * f, r = 1.0f - s * (1.0f - f);
			switch (i) {
			case 0: return Vector3(1.0f, r, p);
			case 1: return Vector3(q, 1.0f, p);
			case 2: return Vector3(p, 1.0f, r);
			case 3: return Vector3(p, q, 1.0f);
			case 4: return Vector3(r, p, 1.0f);
			default: return Vector3(1.0f, p, q);
			}
		}

		// 折れ線の上の、始点からの道のり s の点。
		Vector3 PointAlong(const std::vector<Vector3>& path, const std::vector<float>& cum, float s)
		{
			if (path.empty()) return Vector3();
			if (s <= 0.0f) return path.front();
			for (size_t i = 0; i + 1 < path.size(); ++i) {
				if (s <= cum[i + 1]) {
					const float seg = std::max(1.0e-5f, cum[i + 1] - cum[i]);
					return Lerp3(path[i], path[i + 1], (s - cum[i]) / seg);
				}
			}
			return path.back();
		}
	}

	//--------------------------------------------------------------------------
	// GOAL文字の粒の動き(2026-12-07)。どの区間も時刻からの閉じた式なので、フレームの長さによらず同じ位置になる。
	//--------------------------------------------------------------------------
	namespace {
		constexpr float kLetterDragA = 1.5f;		// 0〜start秒の空気抵抗
		constexpr float kLetterGravityA = -4.0f;	// 0〜start秒の重力
		constexpr float kLetterGravityC = -6.0f;	// 2.2秒からの重力
		constexpr float kLetterCriticalEps = 1.0e-4f;	// |k − (c/2)²| がこれより小さければ臨界減衰の式を使う
	}

	void LetterPhaseA(const LetterDot& d, float t, Vector3& pos, Vector3& vel)
	{
		// v' = −k v + g(g は y だけ): v = v0 e^{-kt} + (g/k)(1 − e^{-kt})、x = x0 + (v0 − g/k)(1 − e^{-kt})/k + (g/k) t
		const Vector3 gk(0.0f, kLetterGravityA / kLetterDragA, 0.0f);
		const float e = std::exp(-kLetterDragA * t);
		vel = d.v0 * e + gk * (1.0f - e);
		pos = d.p0 + (d.v0 - gk) * ((1.0f - e) / kLetterDragA) + gk * t;
	}

	void LetterPhaseB(const LetterSpring& s, const LetterDot& d, float t, Vector3& pos, Vector3& vel)
	{
		// 目標からのずれ y = x − 目標 は y'' = −k y − c y'(減衰つきのばね)。τ = t − start、初期値は start の位置・速度(pa・va)。
		// α = c/2、判別 D = k − α²。調整項目で c を大きくしても式で解けるよう、3つの場合を分ける(2026-12-07):
		//   D > 0(振動する): y = e^{−ατ}(A cos ωτ + B sin ωτ)、ω = √D、A = y0、B = (v0 + α y0)/ω
		//   D < 0(振動しない): y = c1 e^{r1 τ} + c2 e^{r2 τ}、r = −α ± √(−D)、c1 = (v0 − r2 y0)/(r1 − r2)、c2 = y0 − c1
		//   D ≈ 0(臨界): y = (y0 + (v0 + α y0) τ) e^{−ατ}
		const float alpha = 0.5f * s.c;
		const float disc = s.k - alpha * alpha;
		const float tau = t - s.start;
		const Vector3 y0 = d.pa - d.target;
		const Vector3& v0 = d.va;
		if (disc > kLetterCriticalEps) {
			const float omega = std::sqrt(disc);
			const Vector3 B = (v0 + y0 * alpha) / omega;
			const float e = std::exp(-alpha * tau);
			const float co = std::cos(omega * tau), si = std::sin(omega * tau);
			pos = d.target + (y0 * co + B * si) * e;
			vel = ((B * omega - y0 * alpha) * co - (y0 * omega + B * alpha) * si) * e;
		} else if (disc < -kLetterCriticalEps) {
			const float r = std::sqrt(-disc);
			const float r1 = -alpha + r, r2 = -alpha - r;
			const Vector3 c1 = (v0 - y0 * r2) / (r1 - r2);
			const Vector3 c2 = y0 - c1;
			const float e1 = std::exp(r1 * tau), e2 = std::exp(r2 * tau);
			pos = d.target + c1 * e1 + c2 * e2;
			vel = c1 * (r1 * e1) + c2 * (r2 * e2);
		} else {
			const Vector3 bc = v0 + y0 * alpha;
			const float e = std::exp(-alpha * tau);
			pos = d.target + (y0 + bc * tau) * e;
			vel = (v0 - bc * (alpha * tau)) * e;
		}
	}

	void LetterEvaluate(const LetterSpring& s, const LetterDot& d, float t, Vector3& pos, Vector3& vel)
	{
		if (t < s.start) {
			LetterPhaseA(d, std::max(0.0f, t), pos, vel);
			return;
		}
		if (t < kLetterBurstTime) {
			LetterPhaseB(s, d, t, pos, vel);
			return;
		}
		// 2.2秒: ばねから外れる。位置は連続、速度はばねの速度(ほぼ0)+弾ける速度。そこから重力−6の放物線。
		Vector3 p2, v2;
		LetterPhaseB(s, d, kLetterBurstTime, p2, v2);
		const float tau = t - kLetterBurstTime;
		const Vector3 v = v2 + d.kick;
		const Vector3 g(0.0f, kLetterGravityC, 0.0f);
		pos = p2 + v * tau + g * (0.5f * tau * tau);
		vel = v + g * tau;
	}
	void Core::BuildSpecial(const Vector3& cameraPosition, float endFade, Batches& out) const
	{
		(void)cameraPosition;
		const SpecialData& sp = m_special;
		const Context& c = m_ctx;
		const float t = m_age;

		//----------------------------------------------------------------------
		// 氷の棘: 中心に近い順に spikeGrowSeconds(0.15秒)で伸びる。十字に交差させた2枚の板(加算の半透明の面と明るい縁=テクスチャ)。
		// 砕ける直前の0.15秒で少し明るくなり(ひびが入る)、shatterTime(1.3秒=音の砕ける音)で消える(同じ時刻に破片が飛ぶ=Recipes の粒子)。
		//----------------------------------------------------------------------
		if (!sp.spikes.empty() && (sp.shatterTime < 0.0f || t < sp.shatterTime)) {
			const float crack = (sp.shatterTime > 0.0f) ? 1.0f + 0.6f * SmoothStep(sp.shatterTime - 0.15f, sp.shatterTime, t) : 1.0f;
			for (const IceSpike& s : sp.spikes) {
				const float g0 = (t - s.growStart) / std::max(0.01f, sp.spikeGrowSeconds);
				if (g0 <= 0.0f) continue;
				const float g = EaseOut(g0);
				const float len = s.height * g;
				const float halfWidth = s.halfWidth * (0.45f + 0.55f * g);
				const Vector3 color = Lerp3(c.white, c.typeColor, SmoothStep(0.0f, 0.35f, t - s.growStart)) * crack;
				const float alpha = 0.85f * endFade;
				const Vector3 center = s.root + s.axis * (len * 0.5f);
				const Vector3* normals[2] = { &s.n1, &s.n2 };
				for (const Vector3* n : normals) {
					Fx::ParticleInstance inst = MakeInstance(center, halfWidth, color, alpha);
					inst.axis[0] = s.axis.x; inst.axis[1] = s.axis.y; inst.axis[2] = s.axis.z;
					inst.halfLength = len * 0.5f;
					inst.normal[0] = n->x; inst.normal[1] = n->y; inst.normal[2] = n->z;
					out.list[kBatchSpike].push_back(inst);
				}
			}
		}

		//----------------------------------------------------------------------
		// 雷の稲妻: 上空の点から中心へ。明るさは各回の exp(-14×落ちてからの時間) の合計(最大1.2)に、0.75秒までの揺れ(±20%・毎秒2.5回)を掛ける。
		// 形は boltReshapeSeconds(0.035秒)ごとに作り直す(落ちるたびにも作り直す)。明るさは形と関係なく時間だけで決まるので、作り直しは点滅にならない。
		// 太い光(チームカラー寄り)と細い白い芯の2本。枝分かれを1本ずつ付ける。
		//----------------------------------------------------------------------
		if (!sp.strikeTimes.empty()) {
			float brightness = 0.0f;
			int lastStrike = -1;
			for (size_t i = 0; i < sp.strikeTimes.size(); ++i) {
				if (sp.strikeStart[i] < 0.0f) continue;
				brightness += std::exp(-14.0f * (t - sp.strikeStart[i]));
				lastStrike = static_cast<int>(i);
			}
			brightness = std::min(brightness, 1.2f) * SafeFlicker(t, 0.75f, 1.9f) * endFade;
			if (lastStrike >= 0 && brightness > 0.01f) {
				const float sinceStrike = std::max(0.0f, t - sp.strikeStart[lastStrike]);
				const uint32_t epoch = static_cast<uint32_t>(sinceStrike / std::max(0.005f, sp.boltReshapeSeconds));
				const float width = c.sizeScale * (0.7f + 0.3f * c.intensity);
				std::vector<Vector3> pts;
				std::vector<Vector3> branch;
				std::vector<Fx::ParticleInstance>& list = out.list[kBatchBolt];
				for (size_t b = 0; b < sp.boltTops.size(); ++b) {
					ShapeRng rng(m_setup.seed, static_cast<uint32_t>(lastStrike) * 4096u + epoch, static_cast<uint32_t>(b));
					const Vector3 top = sp.boltTops[b];
					Midpoint(top, c.origin, 6, 0.35f, rng, nullptr, pts);
					PushPolyline(pts, 0.38f * width, sp.boltGlowColor, 0.5f * brightness, list);
					PushPolyline(pts, 0.07f * width, c.white, std::min(1.0f, brightness), list);
					// 枝分かれ: 稲妻の途中(30〜70%)から、少し外へ曲げた短い稲妻。
					const size_t k = static_cast<size_t>(rng.Range(0.3f, 0.7f) * static_cast<float>(pts.size() - 1));
					Vector3 dir = c.origin - top;
					const float total = dir.Length();
					if (total > 1.0e-3f) {
						dir /= total;
						Vector3 side = rng.Direction();
						side -= dir * side.Dot(dir);
						if (side.LengthSquared() > 1.0e-6f) side.Normalize();
						Vector3 bdir = dir + side * 0.9f;
						bdir.Normalize();
						const Vector3 end = pts[k] + bdir * (total * rng.Range(0.2f, 0.35f));
						Midpoint(pts[k], end, 4, 0.35f, rng, nullptr, branch);
						PushPolyline(branch, 0.25f * width, sp.boltGlowColor, 0.3f * brightness, list);
						PushPolyline(branch, 0.045f * width, c.white, std::min(1.0f, 0.6f * brightness), list);
					}
				}
			}
		}

		//----------------------------------------------------------------------
		// ゴール枠の放電: 枠の辺の一部(約2m)を4回分割でギザギザにした短い放電が、枠の上を這う(dischargeUntil=1.8秒まで)。
		// 這う位置は時間で連続的に動き、ギザギザの形だけ0.035秒ごとに作り直す。明るさは時間で減り、±20%・毎秒2.5回の揺れ。
		//----------------------------------------------------------------------
		if (sp.dischargeUntil > 0.0f && t < sp.dischargeUntil && sp.dischargeCount > 0) {
			const float env = (1.0f - SmoothStep(sp.dischargeUntil * 0.5f, sp.dischargeUntil, t)) * SafeFlicker(t, sp.dischargeUntil, 2.3f) * endFade;
			if (env > 0.01f) {
				std::vector<Vector3> path;
				BuildFramePath(path);
				std::vector<float> cum(path.size(), 0.0f);
				for (size_t i = 1; i < path.size(); ++i) cum[i] = cum[i - 1] + (path[i] - path[i - 1]).Length();
				const float total = path.empty() ? 0.0f : cum.back();
				if (total > 1.0f) {
					const Vector3 planeNormal(0.0f, 0.0f, 1.0f);	// ゴール枠の面(z が一定)の中でずらす
					const uint32_t epoch = static_cast<uint32_t>(t / std::max(0.005f, sp.boltReshapeSeconds));
					std::vector<Vector3> pts;
					std::vector<Fx::ParticleInstance>& list = out.list[kBatchBolt];
					const float segLen = 2.0f;
					for (int k = 0; k < sp.dischargeCount; ++k) {
						const float dirSign = (k % 2 == 0) ? 1.0f : -1.0f;
						float s0 = std::fmod(total * (static_cast<float>(k) + 0.5f) / sp.dischargeCount + dirSign * 6.0f * t, total);
						if (s0 < 0.0f) s0 += total;
						s0 = std::min(s0, total - segLen);
						ShapeRng rng(m_setup.seed, 90000u + epoch, static_cast<uint32_t>(k));
						Midpoint(PointAlong(path, cum, s0), PointAlong(path, cum, s0 + segLen), 4, 0.35f, rng, &planeNormal, pts);
						PushPolyline(pts, 0.18f, sp.boltGlowColor, 0.6f * env, list);
						PushPolyline(pts, 0.04f, c.white, 0.9f * env, list);
					}
				}
			}
		}

		const Vector3 up(0.0f, 1.0f, 0.0f);
		const float layerScale = c.intensity * c.sizeScale;

		//----------------------------------------------------------------------
		// GOAL文字(2026-12-07。銀河から置き換えた): 粒ごとに、その時刻の位置を式で求める(LetterEvaluate。0〜start秒(既定0.3)は飛び散る、start〜2.2秒は
		// 目標へのばね(値は作るときに写した sp.letterSpring)、2.2秒からは弾ける放物線)。不透明度は出始め0.05秒で1になり、文字の間は1のまま(寿命で薄くしない)、
		// 2.9〜3.4秒で消える(共通の終わりの窓 2.8〜3.3秒も掛かる)。床より下に回った粒は、銀河と同じく床の手前で薄くする。
		// 小さな光の点のまとまり(kBatchDot。加算・ソフトなし・発光は火花と同じ)に描く。
		//----------------------------------------------------------------------
		if (!sp.letters.empty()) {
			const float lifeFade = 1.0f - SmoothStep(2.9f, 3.4f, t);
			const float fadeIn = SmoothStep(0.0f, 0.05f, t);
			for (const LetterDot& d : sp.letters) {
				Vector3 pos, vel;
				LetterEvaluate(sp.letterSpring, d, t, pos, vel);
				const float floorFade = SmoothStep(-0.3f, 0.4f, pos.y);
				const float alpha = fadeIn * lifeFade * floorFade * endFade;
				if (alpha < 0.003f) continue;
				out.list[kBatchDot].push_back(MakeInstance(pos, d.size, d.color, std::min(1.0f, alpha)));
			}
		}

		//----------------------------------------------------------------------
		// 隕石: 上空30mから fall(0.35秒)で床へ。太くて長い光の筋(白からオレンジ)と、先頭の光。着弾のフレーム(演出の時計が着弾の時刻に達した
		// 最初のフレーム=音の着弾の音と同じ)で消え、その場所に床のリング(10m。チームカラー)・床の光・閃光を出す(破片・火花・土煙は Recipes の粒子)。
		// 床の層は床から少し浮かせ、ソフトの幅は0(床のリング・床の光のまとまりはソフトなし)。
		//----------------------------------------------------------------------
		for (const Meteor& m : sp.meteors) {
			if (t < m.t0 || t >= m.t0 + m.fall) continue;
			const float a = (t - m.t0) / m.fall;
			const Vector3 head = m.start + (m.land - m.start) * a;
			Vector3 dir = m.land - m.start;
			const float len = dir.Length();
			if (len < 1.0e-3f) continue;
			dir /= len;
			const float trail = std::min(7.0f * layerScale, len * a + 0.5f);
			Fx::ParticleInstance glow = MakeInstance(head - dir * (trail * 0.5f), 0.55f * layerScale, Lerp3(c.white, c.typeColor, 0.55f), 0.85f * endFade);
			glow.axis[0] = dir.x; glow.axis[1] = dir.y; glow.axis[2] = dir.z;
			glow.halfLength = trail * 0.5f;
			out.list[kBatchMeteor].push_back(glow);
			Fx::ParticleInstance core = MakeInstance(head - dir * (trail * 0.3f), 0.18f * layerScale, c.white, endFade);
			core.axis[0] = dir.x; core.axis[1] = dir.y; core.axis[2] = dir.z;
			core.halfLength = trail * 0.3f;
			out.list[kBatchMeteor].push_back(core);
			out.list[kBatchCore].push_back(MakeInstance(head, 1.1f * layerScale, Lerp3(c.white, c.typeColor, 0.3f), 0.9f * endFade));
		}
		for (size_t i = 0; i < sp.impactTimes.size(); ++i) {
			if (sp.impactStart[i] < 0.0f) continue;
			const float u = t - sp.impactStart[i];
			const Vector3 p = sp.impactPos[i];
			// 閃光
			const float flashAlpha = std::exp(-6.0f * u) * endFade;
			if (flashAlpha > 0.005f) {
				const float radius = std::max(0.2f, 4.0f * layerScale * (1.0f - std::exp(-18.0f * u)));
				out.list[kBatchCore].push_back(MakeInstance(p + up * 0.6f, radius, Lerp3(c.white, c.typeColor, SmoothStep(0.0f, 0.3f, u)), flashAlpha));
			}
			// 床の光(半径6m×I)
			const float glowAlpha = 0.9f * std::exp(-2.5f * u) * endFade;
			if (glowAlpha > 0.005f) {
				Fx::ParticleInstance inst = MakeInstance(Vector3(p.x, 0.03f, p.z), 6.0f * layerScale, c.typeColor, glowAlpha);
				inst.normal[1] = 1.0f;
				inst.axis[0] = 1.0f;
				out.list[kBatchFloorGlow].push_back(inst);
			}
			// 床のリング(0.8秒で半径10m×I、不透明度 (1-u)^2。チームカラー)。床の外にはみ出す板は描かない。
			const float ru = u / 0.8f;
			if (ru > 0.0f && ru < 1.0f) {
				const float alpha = (1.0f - ru) * (1.0f - ru) * endFade;
				const float radius = std::max(0.3f, 10.0f * layerScale * EaseOut(ru));
				const int segments = 40;
				const float halfWidth = 0.6f * (1.0f - 0.5f * ru) * std::max(0.6f, layerScale);
				const float halfLen = kPi * radius / segments * 1.04f;
				for (int k = 0; k < segments; ++k) {
					const float th = (k + 0.5f) * 2.0f * kPi / segments;
					const float x = p.x + radius * std::cos(th);
					const float z = p.z + radius * std::sin(th);
					if (!InsideArenaFloor(x, z)) continue;
					Fx::ParticleInstance inst = MakeInstance(Vector3(x, 0.04f, z), halfWidth, c.teamColor, alpha);
					inst.normal[1] = 1.0f;
					inst.axis[0] = -std::sin(th); inst.axis[2] = std::cos(th);
					inst.halfLength = halfLen;
					out.list[kBatchFloorRing].push_back(inst);
				}
			}
		}

		//----------------------------------------------------------------------
		// 竜巻: 床から立ち上がる渦。粒は極座標で動かす(角度 θ0 + ω×経過、高さ h0 + vh×経過、半径 r0 + 高さ×0.45 で上ほど広い)。
		// 風の筋は、この動きを時間で微分した速度の向きに伸ばす。岩のかけら・煙も同じ渦に乗る。天井(20m)を抜けてもよい(ガラス越しに見える)。
		//----------------------------------------------------------------------
		for (const TornadoMote& m : sp.motes) {
			const float a = t - m.delay;
			if (a <= 0.0f || a >= m.life) continue;
			const float u = a / m.life;
			const float h = m.h0 + m.vh * a;
			const float r = m.r0 + h * 0.45f;
			const float theta = m.theta0 + m.omega * a;
			const float cs = std::cos(theta), sn = std::sin(theta);
			const Vector3 pos = sp.tornadoBase + Vector3(r * cs, h, r * sn);
			const Vector3 color = Lerp3(m.c0, m.c1, u);
			const float fadeIn = SmoothStep(0.0f, 0.08f, a);
			if (m.kind == 0) {
				// 速度 = d/dt(r cosθ, h, r sinθ) = (dr cosθ − rω sinθ, vh, dr sinθ + rω cosθ)、dr = 0.45×vh
				const float dr = 0.45f * m.vh;
				Vector3 vel(dr * cs - r * m.omega * sn, m.vh, dr * sn + r * m.omega * cs);
				const float speed = vel.Length();
				if (speed < 1.0e-3f) continue;
				vel /= speed;
				const float alpha = m.alpha * fadeIn * std::pow(1.0f - u, 1.2f) * endFade;
				if (alpha < 0.003f) continue;
				Fx::ParticleInstance inst = MakeInstance(pos, m.size, color, alpha);
				inst.axis[0] = vel.x; inst.axis[1] = vel.y; inst.axis[2] = vel.z;
				inst.halfLength = std::clamp(speed * 0.02f, 0.15f, 1.4f);
				out.list[kBatchSpark].push_back(inst);
			} else if (m.kind == 1) {
				const float alpha = m.alpha * fadeIn * (1.0f - SmoothStep(0.7f, 1.0f, u)) * endFade;
				if (alpha < 0.003f) continue;
				Fx::ParticleInstance inst = MakeInstance(pos, m.size, color, alpha);
				inst.rotation = m.phase + m.spin * a;
				out.list[kBatchRock].push_back(inst);
			} else {
				const float alpha = m.alpha * std::sin(kPi * u) * endFade;
				if (alpha < 0.003f) continue;
				Fx::ParticleInstance inst = MakeInstance(pos, m.size * (1.0f + 0.8f * u), color, alpha);
				inst.rotation = m.phase + m.spin * a;
				out.list[kBatchSmoke].push_back(inst);
			}
		}

		//----------------------------------------------------------------------
		// サイバー: 床のグリッド線(1.5m間隔)を光らせる。光る範囲は中心からの半径で、gridGrow(0.8秒)で gridRadius(20m×I)まで広がる
		// (広がり終わる時刻は強さで変えない=音のスキャン音の0.8秒と同じ)。範囲の縁に明るいリング、gridFadeEnd(2.5秒)で消える。
		// 線は床に寝かせた板(床から0.035m浮かせる。ソフトの幅0)。線は3mごとに切り、アリーナの床の外の部分は描かない。縁に近いほど明るい。
		// 中心にワイヤーフレームの立方体(一辺3.2m×I)を2軸で回しながら exp(-0.8t) で消す。
		//----------------------------------------------------------------------
		if (sp.gridRadius > 0.0f) {
			const float grow = EaseOut(std::min(1.0f, t / std::max(0.01f, sp.gridGrow)));
			const float R = sp.gridRadius * grow;
			const float env = (1.0f - SmoothStep(sp.gridGrow, sp.gridFadeEnd, t)) * endFade;
			if (env > 0.005f && R > 0.3f) {
				const float spacing = 1.5f;
				const float segLen = 3.0f;
				const int lines = static_cast<int>(R / spacing);
				const Vector3 gc = sp.gridCenter;
				std::vector<Fx::ParticleInstance>& list = out.list[kBatchGrid];
				for (int dir = 0; dir < 2; ++dir) {
					for (int i = -lines; i <= lines; ++i) {
						const float d = i * spacing;
						const float half = std::sqrt(std::max(0.0f, R * R - d * d));
						if (half < 0.1f) continue;
						const int pieces = std::max(1, static_cast<int>(std::ceil(2.0f * half / segLen)));
						const float piece = 2.0f * half / pieces;
						for (int k = 0; k < pieces; ++k) {
							const float s0 = -half + (k + 0.5f) * piece;
							const float x = gc.x + (dir == 0 ? d : s0);
							const float z = gc.z + (dir == 0 ? s0 : d);
							if (!InsideArenaFloor(x, z)) continue;
							const float dist = std::sqrt(d * d + s0 * s0);
							const float edge = SmoothStep(R - 3.5f, R, dist);
							const float alpha = env * (0.25f + 0.75f * edge);
							Fx::ParticleInstance inst = MakeInstance(Vector3(x, 0.035f, z), 0.045f, Lerp3(sp.gridColor, c.white, 0.35f * edge), alpha);
							inst.normal[1] = 1.0f;
							if (dir == 0) inst.axis[2] = 1.0f; else inst.axis[0] = 1.0f;
							inst.halfLength = piece * 0.5f;
							list.push_back(inst);
						}
					}
				}
				// 縁のリング
				const int segments = 64;
				const float halfLen = kPi * R / segments * 1.04f;
				const Vector3 edgeColor = Lerp3(c.white, sp.gridEdgeColor, SmoothStep(0.0f, 0.5f, t));
				for (int k = 0; k < segments; ++k) {
					const float th = (k + 0.5f) * 2.0f * kPi / segments;
					const float x = gc.x + R * std::cos(th);
					const float z = gc.z + R * std::sin(th);
					if (!InsideArenaFloor(x, z)) continue;
					Fx::ParticleInstance inst = MakeInstance(Vector3(x, 0.04f, z), 0.18f, edgeColor, env);
					inst.normal[1] = 1.0f;
					inst.axis[0] = -std::sin(th); inst.axis[2] = std::cos(th);
					inst.halfLength = halfLen;
					list.push_back(inst);
				}
			}
			// 回る立方体
			const float cubeAlpha = std::exp(-0.8f * t) * endFade;
			if (sp.cubeSide > 0.0f && cubeAlpha > 0.005f) {
				const float ax = 1.3f * t, ay = 0.9f * t;
				const float cx = std::cos(ax), sx = std::sin(ax), cy = std::cos(ay), sy = std::sin(ay);
				const float h = sp.cubeSide * 0.5f;
				Vector3 v[8];
				for (int i = 0; i < 8; ++i) {
					const Vector3 p((i & 1) ? h : -h, (i & 2) ? h : -h, (i & 4) ? h : -h);
					const Vector3 rx(p.x, p.y * cx - p.z * sx, p.y * sx + p.z * cx);	// x 軸まわり
					const Vector3 ry(rx.x * cy + rx.z * sy, rx.y, -rx.x * sy + rx.z * cy);	// y 軸まわり
					v[i] = sp.cubeCenter + ry;
				}
				static const int kEdges[12][2] = { {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7} };
				const Vector3 color = Lerp3(c.white, sp.gridColor, SmoothStep(0.0f, 0.4f, t));
				for (const auto& e : kEdges) {
					std::vector<Vector3> seg = { v[e[0]], v[e[1]] };
					PushPolyline(seg, 0.16f, color, 0.5f * cubeAlpha, out.list[kBatchLine]);
					PushPolyline(seg, 0.045f, c.white, cubeAlpha, out.list[kBatchLine]);
				}
			}
		}

		//----------------------------------------------------------------------
		// 音波: 中心の前側(フィールド側)の半円(半径7m×I)に、床から伸びるイコライザーの棒28本(幅0.7m)。
		// 高さは (0.4 + 3.5×|sin(9t + 棒の位相)|×拍の強さ)×I、拍の強さは 0.35 + 各拍の exp(-6×拍からの時間) の合計。拍は0・0.3・0.6・0.9・1.2・1.5秒で、
		// どれも演出の時計がその時刻に達したフレーム(=音 goal_beat_01 の拍と同じ)から強さが上がる。棒の色は角度と時間で色相が回る虹色(上ほど白い)。
		// 拍ごとに床のリング(0.6秒で16m×I。チームカラー)と中心の光の脈動。棒の根元は床から0.03m浮かせる(ソフトの幅0)。2.4秒から0.5秒で消える。
		//----------------------------------------------------------------------
		if (!sp.beatTimes.empty()) {
			float strength = 0.35f, pulse = 0.0f;
			for (size_t i = 0; i < sp.beatTimes.size(); ++i) {
				if (sp.beatStart[i] < 0.0f) continue;
				const float u = t - sp.beatStart[i];
				strength += std::exp(-6.0f * u);
				pulse += std::exp(-8.0f * u);
			}
			const float fade = (1.0f - SmoothStep(sp.barFadeStart, sp.barFadeStart + 0.5f, t)) * endFade;
			if (fade > 0.005f) {
				const Vector3 fwd(0.0f, 0.0f, -static_cast<float>(c.goalSign));	// フィールド側
				for (int i = 0; i < sp.barCount; ++i) {
					const float a = kPi * (i + 0.5f) / sp.barCount;
					Vector3 base = sp.barCenter + (Vector3(1.0f, 0.0f, 0.0f) * std::cos(a) + fwd * std::sin(a)) * sp.barRadius;
					base.y = 0.03f;
					const float h = (0.4f + 3.5f * std::fabs(std::sin(9.0f * t + i * 0.7f)) * strength) * c.intensity * c.sizeScale;
					float hue = a / kPi + 0.35f * t;
					hue -= std::floor(hue);
					const Vector3 col = HueToColor(hue);
					for (int k = 0; k < 4; ++k) {
						const float y0 = h * k / 4.0f;
						Fx::ParticleInstance inst = MakeInstance(base + up * (y0 + h / 8.0f), sp.barHalfWidth, Lerp3(col, c.white, 0.75f * k / 3.0f), 0.9f * fade);
						inst.axis[1] = 1.0f;
						inst.halfLength = h / 8.0f + 0.01f;
						out.list[kBatchBar].push_back(inst);
					}
				}
				// 拍ごとの床のリング(チームカラー)
				for (size_t i = 0; i < sp.beatTimes.size(); ++i) {
					if (sp.beatStart[i] < 0.0f) continue;
					const float ru = (t - sp.beatStart[i]) / 0.6f;	// 拍のフレームで0(リングはそのフレームから出る)
					if (ru >= 1.0f) continue;
					const float alpha = (1.0f - ru) * (1.0f - ru) * fade;
					const float radius = std::max(0.5f, 16.0f * layerScale * EaseOut(ru));
					const int segments = 48;
					const float halfLen = kPi * radius / segments * 1.04f;
					const float halfWidth = 0.55f * (1.0f - 0.5f * ru) * std::max(0.6f, layerScale);
					for (int k = 0; k < segments; ++k) {
						const float th = (k + 0.5f) * 2.0f * kPi / segments;
						const float x = sp.barCenter.x + radius * std::cos(th);
						const float z = sp.barCenter.z + radius * std::sin(th);
						if (!InsideArenaFloor(x, z)) continue;
						Fx::ParticleInstance inst = MakeInstance(Vector3(x, 0.04f, z), halfWidth, c.teamColor, alpha);
						inst.normal[1] = 1.0f;
						inst.axis[0] = -std::sin(th); inst.axis[2] = std::cos(th);
						inst.halfLength = halfLen;
						out.list[kBatchFloorRing].push_back(inst);
					}
				}
				// 中心の光の脈動
				if (pulse > 0.01f) {
					out.list[kBatchCore].push_back(MakeInstance(sp.barCenter, (1.0f + 1.6f * std::min(pulse, 1.5f)) * layerScale, Lerp3(c.white, c.typeColor, 0.4f), std::min(1.0f, 0.8f * pulse) * fade));
				}
			}
		}

		//----------------------------------------------------------------------
		// オーロラ: ゴールの奥の空に光の幕を3枚(Recipes が奥行き14・19・24m、下端5・7・9m、高さ5〜8mで作る)。横1.5m刻みの縦長の板の並びで、
		// 下端の高さと奥行きを sin で揺らす(時間とともに流れる)。縦の色は画像(下が緑、中ほどが紫、上が透明)。真ん中の幕はチームカラー寄り。
		// auroraGrow(0.6秒)で伸び、auroraFadeStart(2.3秒)から auroraFadeSeconds(0.9秒)で消える(3.2秒で消える。段階2で決めた)。
		//----------------------------------------------------------------------
		if (!sp.curtains.empty()) {
			const float grow = EaseOut(std::min(1.0f, t / std::max(0.01f, sp.auroraGrow)));
			const float env = (1.0f - SmoothStep(sp.auroraFadeStart, sp.auroraFadeStart + sp.auroraFadeSeconds, t)) * endFade;
			if (env > 0.005f && grow > 0.0f) {
				for (const AuroraCurtain& cur : sp.curtains) {
					for (float x = -sp.auroraHalfX; x <= sp.auroraHalfX + 1.0e-3f; x += 1.5f) {
						const float bottom = cur.bottom + 0.6f * std::sin(0.35f * x + 1.3f * t + cur.phase);
						const float z = cur.z + static_cast<float>(c.goalSign) * 1.2f * std::sin(0.22f * x - 0.8f * t + cur.phase2);
						const float h = cur.height * grow * (0.85f + 0.15f * std::sin(0.5f * x + cur.phase));
						const float edge = 1.0f - SmoothStep(sp.auroraHalfX - 4.0f, sp.auroraHalfX, std::fabs(x));
						const float alpha = 0.55f * env * edge;
						if (alpha < 0.003f || h < 0.05f) continue;
						Fx::ParticleInstance inst = MakeInstance(Vector3(c.origin.x + x, bottom + h * 0.5f, z), 1.5f, cur.tint, alpha);
						inst.axis[1] = 1.0f;
						inst.halfLength = h * 0.5f;
						inst.normal[2] = 1.0f;	// フィールドの方を向いた縦の面
						out.list[kBatchSheet].push_back(inst);
					}
				}
			}
		}
	}

} // namespace GoalExp
