#include "ImpactSparkEffect.h"
#include <algorithm>
#include <cmath>
#include <vector>
#include "ImpactSparkParams.h"
#include "GlowParams.h"
#include "../../system/Logger.h"
#include "../../system/MipTexture.h"
#include "../../system/ParticleRenderer.h"

namespace {
	constexpr int kMaxInstances = 128;		// 描画部品のインスタンスバッファの大きさ(1回のDrawBatchの上限。筋40本×(本体+先端)=80まで)
	constexpr int kMaxStreaks = 40;			// 筋の粒数の上限(調整項目の上限と同じ)
	constexpr float kDrag = 1.2f;			// 筋の速度の減衰[1/s]
	constexpr float kBiasGain = 1.5f;		// StreakAwayBias=1のときの、跳ね返りの向きの重み(StreakAwayBias=0で段階1より前と同じ向き)
	constexpr float kFirstFade = 0.03f;		// 白寄りの黄色から通常の色へ移る時間[s](FlashFirstTimeのあと)
	constexpr float kBaseAlphaScale = 2.0f;	// 色の層のalpha倍率(PS定数b7。circle_05のアルファは中心0.92から急に薄くなるので、見える範囲を広げる)
	constexpr float kFirstBoost = 1.25f;	// 最初のコマの明るさの上乗せ(白寄りの間だけ。加算なので白っぽく強く光る)
	constexpr float kStreakAlphaScale = 2.0f;	// trace_01の画像のアルファは最大でも約0.5なので、PS定数b7のalphaScaleで補う(BoostEffectの筋と同じ)
	// カメラから遠い衝突でも画面上で小さくなりすぎないよう、筋の太さ・長さと光の大きさに掛ける距離補正。距離÷kDistanceDiv(下限1倍・上限kDistanceMax倍)。
	constexpr float kDistanceDiv = 6.0f;
	constexpr float kDistanceMax = 3.0f;

	// --- 乱数(この演出専用。xorshift) ------------------------------------------------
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

	// --- 共有するGPUリソース(テクスチャ・描画部品)。2つの定義(衝突・ボール)で共有し、最初の描画で作る ----
	struct Shared {
		Fx::ParticleRenderer renderer;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texGlow;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> texStreak;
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
			&& LoadTextureWithMips("assets/effect/trace_01.png", s.texStreak)
			&& s.renderer.Create(kMaxInstances);
		if (!ok) {
			LOG_WARN("ImpactSparkEffect", "load failed (assets/effect/circle_05.png, trace_01.png or shader/particle*.hlsl missing); impact sparks disabled");
			s.renderer.Release();
			s.texGlow.Reset();
			s.texStreak.Reset();
			s.failed = true;
			return false;
		}
		s.loaded = true;
		return true;
	}

	// シーン終了(デバイスが生きている間)に呼ばれる。何度呼ばれてもよく、次の描画で作り直す。
	void ReleaseShared()
	{
		Shared& s = GetShared();
		s.renderer.Release();
		s.texGlow.Reset();
		s.texStreak.Reset();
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

	struct Streak {
		Vector3 pos;
		Vector3 vel;
		Vector3 dir;		// 出た向き(速度がほぼ0になったときの筋の向き)
		float age = 0.0f;
		float life = 0.2f;
	};

	// 面に沿った平たい光(黄→橙→赤へ変わりながら小さくなる)と、細い黄色の火花の筋。衝突(CarImpact)とボールへの接触(BallHit)で同じ見た目。
	class ImpactSparkEffect : public IEffect {
	public:
		ImpactSparkEffect(const GameEvents::Event& e, bool ball)
		{
			m_name = ball ? "ball_hit_spark" : "car_impact_spark";
			m_priority = 5;
			m_cancelOnKickoff = true;

			m_p = ImpactSparkParams::Get();	// 始まる時点の値を写す
			const ImpactSparkParams& p = m_p;
			m_origin = e.position;

			// 面の法線。車の衝突はevent.normalが「相手→車」で、そのまま面から離れる向き。ボールは「車→ボール」。
			Vector3 n = e.normal;
			if (n.LengthSquared() < 1e-6f) {
				n = Vector3(0.0f, 1.0f, 0.0f);
			}
			n.Normalize();
			m_normal = n;

			// 面に沿った相対速度(CarImpactだけ。ボールは0)。光の長軸と筋の偏りに使う。
			Vector3 slideDir(0.0f, 0.0f, 0.0f);
			float slideWeight = 0.0f;
			const float slideLen = e.velocity.Length();
			if (slideLen > 0.3f) {
				slideDir = e.velocity / slideLen;
				slideWeight = 0.8f * std::min(1.0f, slideLen / 4.0f);
			}
			// 光の長軸: 面に沿った速度の向き。無ければ面の中の水平方向(面が水平ならX軸)。
			Vector3 axis = slideDir - n * slideDir.Dot(n);
			if (axis.LengthSquared() < 1e-4f) {
				axis = (std::fabs(n.y) < 0.9f) ? n.Cross(Vector3(0.0f, 1.0f, 0.0f)) : n.Cross(Vector3(1.0f, 0.0f, 0.0f));
			}
			axis.Normalize();
			m_axis = axis;

			// 強さ(接近の速さ/ボールとの相対速度)を0〜1に直し、さらに[StrengthRangeMin, StrengthRangeMax](既定0.4〜0.8)へ縮める。
			// 光の大きさ・明るさ、筋の粒数・初速(強さで変わる見た目すべて)が、この縮めた値で決まる。
			const float mapRange = std::max(p.flashMapHigh - p.flashMapLow, 0.01f);
			const float raw01 = std::clamp((e.strength - p.flashMapLow) / mapRange, 0.0f, 1.0f);
			const float s01 = Lerp(std::clamp(p.strengthRangeMin, 0.0f, 1.0f), std::clamp(p.strengthRangeMax, 0.0f, 1.0f), raw01);
			m_s01 = s01;

			// 筋が飛ぶ向きの偏り: 面で跳ね返る向き。面に沿った相対速度(接線)は保ち、面の法線の成分は反転して離れる向きになる(速度=slide+n×接近の速さ)。
			// ボールはslideが無いのでn。StreakAwayBias=0なら使わず、段階1より前と同じ向きになる。
			Vector3 bounce = e.velocity + n * std::max(e.strength, 1.0f);
			if (bounce.LengthSquared() < 1e-6f) {
				bounce = n;
			}
			bounce.Normalize();
			const float biasWeight = std::clamp(p.streakAwayBias, 0.0f, 1.0f) * kBiasGain;
			const int lo = std::clamp(p.streakCountMin, 0, kMaxStreaks);
			const int hi = std::clamp(std::max(p.streakCountMin, p.streakCountMax), 0, kMaxStreaks);
			const int count = static_cast<int>(std::lround(Lerp(static_cast<float>(lo), static_cast<float>(hi), s01)));

			Rng rng(static_cast<uint32_t>(e.sequence * 2654435761ull + 777ull));
			const float spread = std::clamp(p.streakSpread, 0.0f, 1.0f);
			// 散る向きの広さ: 0は面から離れる向き・面に沿った速度の向きへの偏りそのまま、1は偏りを弱めて面の上の半球へ広く散らす。
			slideWeight *= Lerp(1.0f, 0.2f, spread);
			const float awayWeight = Lerp(0.9f, 0.2f, spread);
			const float randomWeight = Lerp(0.75f, 1.0f, spread);
			m_streaks.reserve(static_cast<size_t>(count));
			for (int i = 0; i < count; ++i) {
				Vector3 dir = n * awayWeight + slideDir * slideWeight + bounce * biasWeight + RandomDirection(rng) * randomWeight;
				dir.Normalize();
				const float dp = dir.Dot(n);
				if (dp < 0.1f) {	// 面の中へ向かう粒は、面から離れる側へ寄せる
					dir += n * (0.3f - dp);
					dir.Normalize();
				}
				Streak s;
				s.pos = m_origin + n * 0.03f;
				s.vel = dir * (rng.Range(0.6f, 1.0f) * p.streakSpeed * Lerp(0.8f, 1.2f, s01));
				s.dir = dir;
				s.life = p.streakLife * rng.Range(0.7f, 1.1f);
				m_maxLife = std::max(m_maxLife, s.life);
				m_streaks.push_back(s);
			}
			if (p.flashStrength > 0.0f && p.flashSize > 0.0f) {
				m_maxLife = std::max(m_maxLife, p.flashLife);
			}
			if (m_streaks.empty() && m_maxLife <= 0.0f) {
				m_finished = true;
			}
		}

		void Update(float deltaSeconds) override
		{
			m_age += deltaSeconds;
			const float damp = std::exp(-kDrag * deltaSeconds);
			for (Streak& s : m_streaks) {
				s.age += deltaSeconds;
				s.vel *= damp;
				s.vel.y += m_p.streakGravity * deltaSeconds;
				s.pos += s.vel * deltaSeconds;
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
			const float originBoost = std::clamp((m_origin - cameraPosition).Length() / kDistanceDiv, 1.0f, kDistanceMax);

			// 面に沿った平たい光(色の層+明るい芯)。
			m_glowBatch.clear();
			m_baseBatch.clear();
			const float life = m_p.flashLife;
			if (m_p.flashStrength > 0.0f && m_p.flashSize > 0.0f && life > 0.0f && m_age < life) {
				const float peak = std::clamp(m_p.flashPeakTime, 0.0f, life * 0.9f);
				// 明るさ: 最初のコマから見え(0.65)、peakでいちばん明るく、あとは寿命の終わりへ向かって消える。
				float a;
				if (m_age < peak) {
					a = Lerp(0.65f, 1.0f, m_age / std::max(peak, 1e-4f));
				} else {
					a = std::pow(1.0f - (m_age - peak) / std::max(life - peak, 1e-4f), 1.5f);
				}
				// 色: 黄(peakまで)→橙→赤。
				const float ct = std::clamp((m_age - peak) / std::max(life - peak, 1e-4f), 0.0f, 1.0f);
				const Vector3 cb = ColorOf(m_p.flashColorBright);
				const Vector3 cm = ColorOf(m_p.flashColorMid);
				const Vector3 ce = ColorOf(m_p.flashColorEnd);
				Vector3 c = (ct < 0.4f) ? Lerp3(cb, cm, ct / 0.4f) : Lerp3(cm, ce, (ct - 0.4f) / 0.6f);
				// 最初の1〜2コマは白に近い黄色で強く光り(FlashFirstTime)、そこから黄→橙→赤へ移る。wは白寄りの度合い(1→0)。
				const float fk = std::clamp((m_age - m_p.flashFirstTime) / kFirstFade, 0.0f, 1.0f);
				const float firstW = (m_p.flashFirstTime > 0.0f) ? (1.0f - fk * fk * (3.0f - 2.0f * fk)) : 0.0f;
				const Vector3 cPlain = c;	// 色の層はここまでの色(白寄りを弱めにしか混ぜない。白いボールの上でも見えるように)
				c = Lerp3(c, ColorOf(m_p.flashFirstColor), firstW);
				// 大きさ: 出る直前に少し大きくなり、peakを過ぎて少ししてから小さくなる。
				float scale;
				if (m_age < peak) {
					scale = Lerp(0.7f, 1.0f, m_age / std::max(peak, 1e-4f));
				} else {
					const float hold = peak + 0.02f;
					const float k = std::clamp((m_age - hold) / std::max(life - hold, 1e-4f), 0.0f, 1.0f);
					scale = Lerp(1.0f, m_p.flashShrink, k * k * (3.0f - 2.0f * k));
				}
				// 向き: 面の法線。FlashCameraFacingでカメラ側へ寄せる(隠れたときの保険)。
				Vector3 n = m_normal;
				if (m_p.flashCameraFacing > 0.0f) {
					Vector3 toCam = cameraPosition - m_origin;
					if (toCam.LengthSquared() > 1e-6f) {
						toCam.Normalize();
						const Vector3 mixed = n * (1.0f - m_p.flashCameraFacing) + toCam * m_p.flashCameraFacing;
						n = (mixed.LengthSquared() > 1e-4f) ? mixed : toCam;
						n.Normalize();
					}
				}
				// 強さに応じた大きさ・明るさ(弱い接触は小さく暗く、強い衝突は大きく明るく)。
				const float sizeMul = Lerp(m_p.flashSizeWeak, m_p.flashSizeStrong, m_s01);
				const float brightMul = Lerp(m_p.flashBrightWeak, m_p.flashBrightStrong, m_s01) * Lerp(1.0f, kFirstBoost, firstW);
				const float halfLong = 0.5f * m_p.flashSize * sizeMul * scale * originBoost;
				// 2層: 色の層(通常ブレンド。白いボール・青いガラス・緑の床の上でも見える)と、明るい芯(加算。小さく強く光る)。
				const Vector3 center = m_origin + n * m_p.flashLift;
				const float strength = m_p.flashStrength * brightMul;
				Fx::ParticleInstance inst{};
				inst.center[0] = center.x;
				inst.center[1] = center.y;
				inst.center[2] = center.z;
				inst.axis[0] = m_axis.x;
				inst.axis[1] = m_axis.y;
				inst.axis[2] = m_axis.z;
				inst.normal[0] = n.x;
				inst.normal[1] = n.y;
				inst.normal[2] = n.z;
				// 色の層。
				const Vector3 cBase = Lerp3(cPlain, ColorOf(m_p.flashFirstColor), 0.35f * firstW);
				inst.halfLength = halfLong;
				inst.halfWidth = halfLong * m_p.flashAspect;
				inst.color[0] = cBase.x;
				inst.color[1] = cBase.y;
				inst.color[2] = cBase.z;
				inst.color[3] = a * std::clamp(m_p.flashBaseAlpha, 0.0f, 1.0f) * std::min(1.0f, strength);
				m_baseBatch.push_back(inst);
				// 明るい芯(白寄りの黄から色へ)。
				if (m_p.flashCoreStrength > 0.0f && m_p.flashCoreSize > 0.0f) {
					const Vector3 cCore = Lerp3(c, ColorOf(m_p.flashFirstColor), 0.5f);
					const float coreStrength = strength * m_p.flashCoreStrength;
					inst.halfLength = halfLong * m_p.flashCoreSize;
					inst.halfWidth = inst.halfLength * m_p.flashAspect;
					inst.color[0] = cCore.x * std::max(1.0f, coreStrength);
					inst.color[1] = cCore.y * std::max(1.0f, coreStrength);
					inst.color[2] = cCore.z * std::max(1.0f, coreStrength);
					inst.color[3] = a * std::min(1.0f, coreStrength);
					m_glowBatch.push_back(inst);
				}
			}
			// 火花の筋。先頭(頭)が粒子の位置で、後ろ(速度と逆向き)へ長さぶん伸びる。
			m_streakBatch.clear();
			const Vector3 head = ColorOf(m_p.streakColorHead);
			const Vector3 tail = ColorOf(m_p.streakColorTail);
			for (const Streak& s : m_streaks) {
				if (s.age >= s.life) {
					continue;
				}
				const float u = s.age / s.life;
				const float fadeIn = std::min(1.0f, s.age / 0.01f);
				const float a = fadeIn * std::pow(1.0f - u, 1.3f);
				if (a < 0.01f) {
					continue;
				}
				const Vector3 c = Lerp3(head, tail, u);
				Vector3 dir = s.vel;
				const float speed = dir.Length();
				dir = (speed > 0.05f) ? dir / speed : s.dir;
				const float boost = std::clamp((s.pos - cameraPosition).Length() / kDistanceDiv, 1.0f, kDistanceMax);
				// 長さはそのときの速さに比例(速く飛ぶ間は長く、落ちて遅くなると短く)。下限・上限で挟む。
				const float lenMin = std::max(m_p.streakLengthMin, 0.001f);
				const float lenMax = std::max(m_p.streakLengthMax, lenMin);
				const float length = std::clamp(speed * m_p.streakLengthPerSpeed, lenMin, lenMax) * boost;
				const float width = m_p.streakWidth * Lerp(1.0f, 0.7f, u) * boost;
				Fx::ParticleInstance inst{};
				inst.halfWidth = width * 0.5f;
				inst.axis[0] = dir.x;
				inst.axis[1] = dir.y;
				inst.axis[2] = dir.z;
				// 本体(頭から後ろへ全長)。
				const Vector3 center = s.pos - dir * (length * 0.5f);
				inst.center[0] = center.x;
				inst.center[1] = center.y;
				inst.center[2] = center.z;
				inst.halfLength = length * 0.5f;
				inst.color[0] = c.x;
				inst.color[1] = c.y;
				inst.color[2] = c.z;
				inst.color[3] = a;
				m_streakBatch.push_back(inst);
				// 先端(頭)の白寄りの黄色の短い板を、同じ向き・同じ頭の位置に重ねる(加算)。
				const float tipRatio = std::clamp(m_p.streakTipRatio, 0.0f, 1.0f);
				if (tipRatio > 0.0f) {
					const float tipLen = length * tipRatio;
					const Vector3 tipCenter = s.pos - dir * (tipLen * 0.5f);
					inst.center[0] = tipCenter.x;
					inst.center[1] = tipCenter.y;
					inst.center[2] = tipCenter.z;
					inst.halfLength = tipLen * 0.5f;
					inst.color[0] = m_p.streakColorTip[0];
					inst.color[1] = m_p.streakColorTip[1];
					inst.color[2] = m_p.streakColorTip[2];
					m_streakBatch.push_back(inst);
				}
			}
			if (m_baseBatch.empty() && m_glowBatch.empty() && m_streakBatch.empty()) {
				return;
			}
			sh.renderer.Begin();
			// 光も筋も深度テストを通す(手前のボール・車・壁に隠れる。深度は書き込まない)。
			Fx::BatchParams baseParams;
			baseParams.alphaScale = kBaseAlphaScale;	// circle_05は縁が薄いので、色の層は倍率で広げる
			Fx::BatchParams coreParams;
			coreParams.glow = GlowParams::Get().impactCore;
			if (!m_baseBatch.empty()) {
				sh.renderer.DrawBatch(m_baseBatch.data(), static_cast<int>(m_baseBatch.size()), sh.texGlow.Get(), false, baseParams);	// 通常ブレンド
			}
			if (!m_glowBatch.empty()) {
				sh.renderer.DrawBatch(m_glowBatch.data(), static_cast<int>(m_glowBatch.size()), sh.texGlow.Get(), true, coreParams);	// 加算
			}
			if (!m_streakBatch.empty()) {
				Fx::BatchParams streakParams;
				streakParams.rgbMix = 0.0f;	// 画像は形(アルファ)だけ使い、色は設定値
				streakParams.alphaScale = kStreakAlphaScale;
				streakParams.glow = GlowParams::Get().impactStreak;
				sh.renderer.DrawBatch(m_streakBatch.data(), static_cast<int>(m_streakBatch.size()), sh.texStreak.Get(), true, streakParams);
			}
			sh.renderer.End();
		}

	private:
		ImpactSparkParams m_p;		// 始まった時点の調整値
		float m_s01 = 0.0f;			// 強さを0〜1に直し、[StrengthRangeMin, StrengthRangeMax]へ縮めた値(FlashMapLow〜FlashMapHigh)
		Vector3 m_origin;
		Vector3 m_normal;
		Vector3 m_axis;
		float m_age = 0.0f;
		float m_maxLife = 0.0f;
		std::vector<Streak> m_streaks;
		std::vector<Fx::ParticleInstance> m_baseBatch;		// 描画のたびに使い回す作業用(色の層)
		std::vector<Fx::ParticleInstance> m_glowBatch;		// 明るい芯
		std::vector<Fx::ParticleInstance> m_streakBatch;
	};

	std::unique_ptr<IEffect> MakeCarImpactSpark(const GameEvents::Event& e)
	{
		// 自分の車が関わる衝突だけ見せる(ボット同士・ボットと壁などは出さない。出来事は全ての車の分が積まれ、見せるかはここで決める)。
		if (!ImpactSparkParams::Get().sparkEnabled || !GameEvents::InvolvesLocalSlot(e)) {
			return nullptr;
		}
		return std::make_unique<ImpactSparkEffect>(e, false);
	}

	std::unique_ptr<IEffect> MakeBallHitSpark(const GameEvents::Event& e)
	{
		const ImpactSparkParams& p = ImpactSparkParams::Get();
		// 自分の車がボールに触れたときだけ見せる(ボットとボールの接触は出さない)。
		if (!p.sparkEnabled || !p.ballSparkEnabled || e.strength < p.ballSparkMinStrength || !GameEvents::InvolvesLocalSlot(e)) {
			return nullptr;
		}
		return std::make_unique<ImpactSparkEffect>(e, true);
	}
}

const EffectDef& CarImpactSparkDef()
{
	static const EffectDef def{ "car_impact_spark", GameEvents::Type::CarImpact, &MakeCarImpactSpark, &ReleaseShared };
	return def;
}

const EffectDef& BallHitSparkDef()
{
	static const EffectDef def{ "ball_hit_spark", GameEvents::Type::BallHit, &MakeBallHitSpark, &ReleaseShared };
	return def;
}
