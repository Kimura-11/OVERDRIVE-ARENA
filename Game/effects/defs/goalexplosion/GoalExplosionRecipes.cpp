#include "GoalExplosionRecipes.h"
#include <algorithm>
#include <cmath>
#include "GoalExplosionCore.h"
#include "GoalExplosionParams.h"
#include "../../../gameplay/GoalExplosionStyle.h"

namespace GoalExp {

	namespace {
		// 色の役割(表では色の値でなく役割を書く。炎は「種類の色」=チームカラー)。
		enum ColorRole : int { kWhite = 0, kHot, kType, kTeam, kDark, kSmokeLight, kSmokeDark, kIceMist, kIceMistDark };

		// 粒子の出し方1行(数は強さ1のとき。実際は ×I×CountScale)。
		struct EmitterSpec {
			PartKind part;
			int count;
			float speedMin, speedMax;	// [m/s](×(0.7+0.3I))
			float lifeMin, lifeMax;		// [s]
			float size0Min, size0Max;	// 半幅(光の玉・煙は出始めの大きさ)[m]
			float size1Min, size1Max;	// 光の玉の最大半径・煙の消える時の半幅[m](ほかは使わない)
			float alpha;
			float drag;					// 空気抵抗(毎フレーム exp(-drag×dt))
			float gravity;				// y の加速度(正=浮く)
			bool bounce;
			float restitution;
			float delay;				// 出す時刻[s](時間差で層を重ねる)
			float upBias;				// 向きを上へ寄せる量
			float fieldBias;			// 向きをフィールド側(ゴールの外)へ寄せる量
			ColorRole c0, c1, c2;		// 白 → 種類の色 → 暗い色
			float flickerMin, flickerMax;	// 残り火の明滅[Hz]
			float spinMin, spinMax;		// 破片の回転[rad/s]
		};

		// 1. 炎(仕様の数): 火花300(速さ14〜48、寿命0.5〜1.4、跳ねる)、光の玉38(最大半径1.5〜3.7、少し上へ浮く)、煙26(0.12秒遅れ)、
		//    残り火90(跳ねる)、光る破片26(跳ねる)。重力・抵抗・反発・寄せ方は仕様に無いので決めた値(見た目で調整する。未検証)。
		const EmitterSpec kFire[] = {
			{ kPartSpark, 300, 14.0f, 48.0f, 0.5f, 1.4f, 0.025f, 0.025f, 0.0f, 0.0f, 1.0f, 1.2f, -9.8f, true, 0.35f, 0.0f, 0.35f, 0.45f, kWhite, kType, kDark, 0, 0, 0, 0 },
			{ kPartOrb, 38, 2.0f, 7.0f, 0.7f, 1.3f, 0.4f, 0.4f, 1.5f, 3.7f, 0.45f, 2.5f, 1.2f, false, 0.0f, 0.0f, 0.5f, 0.3f, kWhite, kHot, kType, 0, 0, 0, 0 },
			{ kPartSmoke, 26, 1.0f, 4.0f, 1.6f, 2.5f, 1.0f, 1.6f, 3.0f, 4.8f, 0.5f, 1.0f, 0.9f, false, 0.0f, 0.12f, 0.8f, 0.2f, kSmokeLight, kSmokeDark, kSmokeDark, 0, 0, 0, 0 },
			{ kPartEmber, 90, 4.0f, 14.0f, 1.2f, 2.4f, 0.06f, 0.09f, 0.0f, 0.0f, 1.0f, 0.9f, -6.0f, true, 0.4f, 0.02f, 0.5f, 0.4f, kHot, kType, kDark, 8.0f, 16.0f, 0, 0 },
			{ kPartDebris, 26, 6.0f, 18.0f, 1.0f, 2.0f, 0.10f, 0.18f, 0.0f, 0.0f, 0.9f, 0.5f, -9.8f, true, 0.35f, 0.0f, 0.6f, 0.4f, kHot, kType, kDark, 0, 0, 6.0f, 14.0f },
		};

		// 2. 氷(仕様の数): 最初に氷の破片90(回転する三角形)、きらめく粒160(ゆっくり落ちる、明滅)、冷気の煙30(白っぽく薄い)。
		//    棘22本と、1.3秒に砕けるときの破片(棘1本につき6個)は SetupIce で作る。重力・抵抗・反発は仕様に無いので決めた値(未検証)。
		const EmitterSpec kIce[] = {
			{ kPartShard, 90, 8.0f, 22.0f, 0.9f, 1.6f, 0.12f, 0.22f, 0.0f, 0.0f, 0.95f, 0.8f, -9.8f, true, 0.3f, 0.0f, 0.45f, 0.35f, kWhite, kType, kDark, 0, 0, 6.0f, 16.0f },
			{ kPartEmber, 160, 2.0f, 9.0f, 1.8f, 2.6f, 0.035f, 0.06f, 0.0f, 0.0f, 0.9f, 1.8f, -0.8f, false, 0.0f, 0.0f, 0.5f, 0.2f, kWhite, kType, kType, 4.0f, 9.0f, 0, 0 },
			{ kPartSmoke, 30, 1.0f, 3.5f, 1.8f, 2.6f, 1.2f, 1.8f, 3.5f, 5.5f, 0.28f, 1.0f, 0.25f, false, 0.0f, 0.05f, 0.1f, 0.3f, kIceMist, kIceMist, kIceMistDark, 0, 0, 0, 0 },
		};

		// 3. 雷(仕様の数): 火花260(速く、短命)、残り火70(速く明滅)。稲妻・ゴール枠の放電は専用の層(GoalExplosionSpecial.cpp)。
		const EmitterSpec kLightning[] = {
			{ kPartSpark, 260, 20.0f, 55.0f, 0.25f, 0.6f, 0.022f, 0.022f, 0.0f, 0.0f, 1.0f, 1.6f, -9.8f, true, 0.3f, 0.0f, 0.3f, 0.45f, kWhite, kType, kDark, 0, 0, 0, 0 },
			{ kPartEmber, 70, 8.0f, 20.0f, 0.5f, 1.1f, 0.05f, 0.08f, 0.0f, 0.0f, 1.0f, 1.4f, -6.0f, true, 0.4f, 0.0f, 0.5f, 0.4f, kWhite, kType, kDark, 14.0f, 24.0f, 0, 0 },
		};

		// 4. 花火の中心の小さめの爆発(仕様の数: 火花90)。5発の破裂は SetupFireworks で作る(1発ごとに色相が違うため)。
		const EmitterSpec kFireworksCenter[] = {
			{ kPartSpark, 90, 10.0f, 30.0f, 0.4f, 1.0f, 0.025f, 0.025f, 0.0f, 0.0f, 1.0f, 1.4f, -9.8f, true, 0.35f, 0.0f, 0.35f, 0.45f, kWhite, kType, kDark, 0, 0, 0, 0 },
		};

		// 7. 竜巻の最初の火花100(仕様の数)。渦に乗る風の筋・岩のかけら・煙は SetupTornado で作る(極座標で動かすため)。
		const EmitterSpec kTornadoSparks[] = {
			{ kPartSpark, 100, 12.0f, 36.0f, 0.4f, 1.0f, 0.025f, 0.025f, 0.0f, 0.0f, 1.0f, 1.4f, -9.8f, true, 0.35f, 0.0f, 0.35f, 0.45f, kWhite, kType, kDark, 0, 0, 0, 0 },
		};

		// 8. サイバーの火花120、10. オーロラの火花80(仕様の数)。
		const EmitterSpec kCyberSparks[] = {
			{ kPartSpark, 120, 12.0f, 34.0f, 0.4f, 0.9f, 0.022f, 0.022f, 0.0f, 0.0f, 1.0f, 1.4f, -9.8f, true, 0.3f, 0.0f, 0.35f, 0.45f, kWhite, kType, kDark, 0, 0, 0, 0 },
		};
		const EmitterSpec kAuroraSparks[] = {
			{ kPartSpark, 80, 10.0f, 30.0f, 0.5f, 1.1f, 0.025f, 0.025f, 0.0f, 0.0f, 1.0f, 1.3f, -9.8f, true, 0.35f, 0.0f, 0.4f, 0.4f, kWhite, kType, kDark, 0, 0, 0, 0 },
		};


		Vector3 Rgb(int r, int g, int b) { return Vector3(r / 255.0f, g / 255.0f, b / 255.0f); }
		Vector3 Lerp3c(const Vector3& a, const Vector3& b, float t) { return a + (b - a) * t; }

		// 種類の色(仕様にある色はその値。炎・花火はチームカラー)。
		Vector3 TypeColor(int kind, const Vector3& team)
		{
			switch (kind) {
			case GoalExplosionStyle::Ice: return Rgb(150, 225, 255);
			case GoalExplosionStyle::Lightning: return Rgb(160, 180, 255);
			case GoalExplosionStyle::Meteor: return Rgb(255, 140, 50);
			case GoalExplosionStyle::Tornado: return Rgb(190, 205, 225);
			case GoalExplosionStyle::Cyber: return Rgb(0, 240, 220);
			case GoalExplosionStyle::Beat: return Rgb(255, 80, 200);
			case GoalExplosionStyle::Aurora: return Rgb(80, 255, 170);
			default: return team;	// 炎・花火・GOAL文字
			}
		}

		Vector3 RoleColor(const Core::Context& c, ColorRole role)
		{
			switch (role) {
			case kWhite: return c.white;
			case kHot: return c.hot;
			case kType: return c.typeColor;
			case kTeam: return c.teamColor;
			case kDark: return c.dark;
			case kSmokeLight: return Vector3(0.30f, 0.27f, 0.25f) + c.teamColor * 0.08f;
			case kSmokeDark: return Vector3(0.12f, 0.11f, 0.11f);
			case kIceMist: return Vector3(0.80f, 0.90f, 1.0f);
			case kIceMistDark: return Vector3(0.55f, 0.66f, 0.78f);
			}
			return c.white;
		}

		void Emit(Core& core, const EmitterSpec* specs, int specCount)
		{
			const Core::Context& c = core.Ctx();
			for (int s = 0; s < specCount; ++s) {
				const EmitterSpec& e = specs[s];
				const int n = std::max(0, static_cast<int>(std::lround(e.count * c.countScale)));
				for (int i = 0; i < n; ++i) {
					Particle p;
					p.part = e.part;
					Vector3 dir = core.RandomDirection();
					dir.y += e.upBias;
					dir.z -= e.fieldBias * static_cast<float>(c.goalSign);
					if (dir.y < -0.2f) dir.y = -dir.y * 0.5f;	// 床へ真っ直ぐ向かう粒を減らす
					if (dir.LengthSquared() < 1.0e-6f) dir = Vector3(0.0f, 1.0f, 0.0f);
					dir.Normalize();
					p.pos = c.origin + core.RandomDirection() * core.Range(0.0f, 0.3f);
					p.vel = dir * core.Range(e.speedMin, e.speedMax) * c.speedScale;
					p.life = core.Range(e.lifeMin, e.lifeMax);
					p.delay = e.delay;
					p.size0 = core.Range(e.size0Min, e.size0Max);
					p.size1 = core.Range(e.size1Min, e.size1Max);
					p.alpha = e.alpha;
					p.drag = e.drag;
					p.gravity = e.gravity;
					p.bounce = e.bounce;
					p.restitution = e.restitution;
					p.c0 = RoleColor(c, e.c0);
					p.c1 = RoleColor(c, e.c1);
					p.c2 = RoleColor(c, e.c2);
					p.flickerHz = core.Range(e.flickerMin, e.flickerMax);
					p.phase = core.Range(0.0f, 6.2831853f);
					p.rot = core.Range(0.0f, 6.2831853f);
					p.spin = core.Range(e.spinMin, e.spinMax) * (core.Random01() < 0.5f ? -1.0f : 1.0f);
					core.AddParticle(p);
				}
			}
		}

		// 色相(0〜1)→ 色(彩度0.75・明るさ1)。花火の1発ごとの色。
		Vector3 HueColor(float h)
		{
			h = h - std::floor(h);
			const float s = 0.75f;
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

		int Scaled(int count, float scale) { return std::max(0, static_cast<int>(std::lround(count * scale))); }

		// 氷: 棘を床に置き(中心から2〜8m、高さ2〜5.5m、外向きに15〜32°傾ける)、中心に近い順に伸び始める時刻を決める。
		// 根元がアリーナの床(ゴールの中の床を含む)の外になる位置は選び直す(壁の向こうから生えないように)。1.3秒に砕ける破片も作る。
		void SetupIce(Core& core, const Core::Context& c)
		{
			SpecialData& sp = core.Special();
			const float s = c.speedScale * c.sizeScale;
			const int n = std::min(64, Scaled(22, c.countScale));
			const Vector3 up(0.0f, 1.0f, 0.0f);
			struct Placed { IceSpike spike; float dist; };
			std::vector<Placed> placed;
			for (int i = 0; i < n; ++i) {
				for (int tries = 0; tries < 16; ++tries) {
					const float ang = core.Range(0.0f, 6.2831853f);
					const float dist = core.Range(2.0f, 8.0f) * s;
					const float x = c.origin.x + dist * std::cos(ang);
					const float z = c.origin.z + dist * std::sin(ang);
					if (!core.InsideArenaFloor(x, z)) continue;
					const float lean = core.Range(0.26f, 0.56f);
					const Vector3 radial(std::cos(ang), 0.0f, std::sin(ang));
					Placed p;
					p.spike.root = Vector3(x, 0.0f, z);
					p.spike.axis = up * std::cos(lean) + radial * std::sin(lean);
					p.spike.axis.Normalize();
					p.spike.n1 = Vector3(-std::sin(ang), 0.0f, std::cos(ang));
					p.spike.n2 = p.spike.axis.Cross(p.spike.n1);
					p.spike.n2.Normalize();
					p.spike.height = core.Range(2.0f, 5.5f) * s;
					p.spike.halfWidth = core.Range(0.38f, 0.62f) * s;
					p.dist = dist;
					placed.push_back(p);
					break;
				}
			}
			std::sort(placed.begin(), placed.end(), [](const Placed& a, const Placed& b) { return a.dist < b.dist; });
			const float d0 = 2.0f * s, d1 = 8.0f * s;
			for (Placed& p : placed) {
				p.spike.growStart = 0.02f + 0.28f * std::clamp((p.dist - d0) / std::max(0.01f, d1 - d0), 0.0f, 1.0f);
				sp.spikes.push_back(p.spike);
			}
			sp.spikeGrowSeconds = 0.15f;
			sp.shatterTime = 1.3f;	// 音(goal_ice_01)の砕ける音と同じ時刻
			// 砕ける破片: 棘1本につき6個。棘の上のばらばらの位置から、外向き・上向きに飛ぶ。
			for (const IceSpike& spike : sp.spikes) {
				Vector3 radial(spike.axis.x, 0.0f, spike.axis.z);
				if (radial.LengthSquared() > 1.0e-6f) radial.Normalize();
				for (int j = 0; j < 6; ++j) {
					Particle p;
					p.part = kPartShard;
					p.pos = spike.root + spike.axis * (spike.height * core.Range(0.15f, 0.95f));
					Vector3 dir = radial * core.Range(0.4f, 1.0f) + up * core.Range(0.2f, 0.9f) + core.RandomDirection() * 0.35f;
					if (dir.LengthSquared() < 1.0e-6f) dir = up;
					dir.Normalize();
					p.vel = dir * core.Range(4.0f, 10.0f) * c.speedScale;
					p.life = core.Range(0.9f, 1.4f);
					p.delay = sp.shatterTime;
					p.size0 = p.size1 = core.Range(0.14f, 0.26f) * s;
					p.alpha = 1.0f;
					p.drag = 0.6f;
					p.gravity = -9.8f;
					p.bounce = true;
					p.restitution = 0.3f;
					p.c0 = c.white; p.c1 = c.typeColor; p.c2 = c.dark; p.mid = 0.3f;
					p.rot = core.Range(0.0f, 6.2831853f);
					p.spin = core.Range(6.0f, 16.0f) * (core.Random01() < 0.5f ? -1.0f : 1.0f);
					core.AddParticle(p);
				}
			}
		}

		// 花火: 5発を0.3・0.5・0.7・0.95・1.2秒に上空で破裂させる(音 goal_fireworks_01 の破裂と同じ時刻)。
		// 高さ9〜15m、左右±11m、ゴールの奥2〜8m。破裂の0.25秒前に床から打ち上げの光の筋、破裂で全方向に火花130、
		// 破裂点に閃光(光の玉)、0.7〜1.1秒遅れてパチパチと光る粒50。色は1発ごとにランダムな色相。
		void SetupFireworks(Core& core, const Core::Context& c, float flashStrength)
		{
			static const float kBurstTimes[5] = { 0.3f, 0.5f, 0.7f, 0.95f, 1.2f };
			const EffectArenaInfo& ar = core.Arena();
			const float layerScale = c.intensity * c.sizeScale;
			for (float bt : kBurstTimes) {
				core.FlashSchedule().Schedule(bt, flashStrength);	// 1秒に3回までは ScreenFlash が守る
				const Vector3 burst(core.Range(-11.0f, 11.0f), core.Range(9.0f, 15.0f), c.goalSign * (ar.goalLineZ + core.Range(2.0f, 8.0f)));
				const Vector3 hue = HueColor(core.Random01());
				// 打ち上げの光の筋: 床から0.25秒で破裂点まで上がる(減速しながら。頂点で破裂)。
				{
					Particle p;
					p.part = kPartSpark;
					const float h = burst.y - 0.1f;
					p.pos = Vector3(burst.x, 0.1f, burst.z);
					p.vel = Vector3(0.0f, 2.0f * h / 0.25f, 0.0f);
					p.gravity = -2.0f * h / (0.25f * 0.25f);
					p.drag = 0.0f;
					p.life = 0.25f;
					p.delay = bt - 0.25f;
					p.size0 = p.size1 = 0.05f;
					p.alpha = 1.0f;
					p.c0 = c.white; p.c1 = Lerp3c(c.white, hue, 0.5f); p.c2 = hue; p.mid = 0.5f;
					core.AddParticle(p);
				}
				// 破裂の火花(全方向。重力は弱め-4)。
				const int sparks = Scaled(130, c.countScale);
				for (int i = 0; i < sparks; ++i) {
					Particle p;
					p.part = kPartSpark;
					p.pos = burst;
					p.vel = core.RandomDirection() * core.Range(7.0f, 12.0f) * c.speedScale;
					p.life = core.Range(1.0f, 1.6f);
					p.delay = bt;
					p.size0 = p.size1 = 0.03f;
					p.alpha = 1.0f;
					p.drag = 1.6f;
					p.gravity = -4.0f;
					p.c0 = c.white; p.c1 = hue; p.c2 = hue * 0.3f; p.mid = 0.25f;
					core.AddParticle(p);
				}
				// 破裂点の閃光(光の玉1つ)。
				{
					Particle p;
					p.part = kPartOrb;
					p.pos = burst;
					p.vel = Vector3(0.0f, 0.0f, 0.0f);
					p.life = 0.35f;
					p.delay = bt;
					p.size0 = 0.5f;
					p.size1 = 3.0f * layerScale;
					p.alpha = 0.85f;
					p.drag = 0.0f;
					p.gravity = 0.0f;
					p.c0 = c.white; p.c1 = hue; p.c2 = hue; p.mid = 0.4f;
					core.AddParticle(p);
				}
				// パチパチと光る粒(火花が広がった辺りで、0.7〜1.1秒遅れて短く明滅する)。
				const int crackles = Scaled(50, c.countScale);
				for (int i = 0; i < crackles; ++i) {
					Particle p;
					p.part = kPartEmber;
					p.pos = burst + core.RandomDirection() * core.Range(4.0f, 7.0f) * c.speedScale + Vector3(0.0f, -1.2f, 0.0f);
					p.vel = Vector3(core.Range(-0.5f, 0.5f), core.Range(-1.5f, -0.5f), core.Range(-0.5f, 0.5f));
					p.life = core.Range(0.25f, 0.5f);
					p.delay = bt + core.Range(0.7f, 1.1f);
					p.size0 = p.size1 = core.Range(0.06f, 0.09f);
					p.alpha = 1.0f;
					p.drag = 1.0f;
					p.gravity = -2.0f;
					p.c0 = c.white; p.c1 = Lerp3c(c.white, hue, 0.4f); p.c2 = hue * 0.5f; p.mid = 0.35f;
					p.flickerHz = core.Range(16.0f, 26.0f);
					p.phase = core.Range(0.0f, 6.2831853f);
					core.AddParticle(p);
				}
			}
		}
	}

	namespace {
		// GOAL文字(2026-12-07。銀河から置き換えた): 5×7 のドットの文字「G」「O」「A」「L」を、ゴールの口の面の0.2m奥に置く。
		// 升目0.75m、4文字の中心は左右 −6.6・−2.2・2.2・6.6m、いちばん上の行の高さ5.2m(試作の寸法。ゴールの幅17.86・高さ6.4275 と違えば
		// 縦横の比の小さい方で一様に合わせる)。文字の大きさと位置は強さ I で変えない(読みやすさ)。粒は升目1つに4個(強さ・CountScale でも変えない)、
		// 目標は升目の中心から ±0.125m ずらす。並びはフィールド側から読める向き(x にゴールの向きの符号を掛ける)で作り、カメラがゴールの面より
		// 奥にあれば、最初の描画で左右を反転する(Core::DecideLetterSide)。動きの式は GoalExplosionSpecial.cpp(LetterPhaseA/B・LetterEvaluate)。
		const char* const kLetterGlyphs[4][7] = {
			{ ".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".###." },	// G
			{ ".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###." },	// O
			{ ".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#" },	// A
			{ "#....", "#....", "#....", "#....", "#....", "#....", "#####" },	// L
		};

		// 文字ができた後に弾ける火花・最初の火花(白っぽい色からチームカラーへ。数は仕様の120。弾けるときの150は SetupLetters で作る)。
		const EmitterSpec kLetterSparks[] = {
			{ kPartSpark, 120, 12.0f, 34.0f, 0.4f, 0.9f, 0.025f, 0.025f, 0.0f, 0.0f, 1.0f, 1.4f, -9.8f, true, 0.3f, 0.0f, 0.35f, 0.45f, kWhite, kType, kDark, 0, 0, 0, 0 },
		};

		void SetupLetters(Core& core, const Core::Context& c)
		{
			SpecialData& sp = core.Special();
			const EffectArenaInfo& ar = core.Arena();
			const float g = static_cast<float>(c.goalSign);
			// 試作の寸法(幅17.86・高さ6.4275)に対する実際のゴールの比。同じなら1(既定のアリーナでは1)。
			const float fit = std::min(ar.goalHalfWidth / 8.93f, ar.goalHeight / 6.4275f);
			const float cell = 0.75f * fit;
			const float jitter = 0.125f * fit;
			const float topY = 5.2f * fit;
			const float centers[4] = { -6.6f * fit, -2.2f * fit, 2.2f * fit, 6.6f * fit };
			sp.letterPlaneZ = g * (ar.goalLineZ + 0.2f);
			sp.letterSide = 0;
			// ばねの値は作るときに調整項目から1回だけ写す(2026-12-07。動いている演出は項目を動かしても変わらない)。範囲外の保存値は丸める
			// (引き寄せ始める時刻は弾ける2.2秒より前)。
			const GoalExplosionParams& gp = GoalExplosionParams::Get();
			sp.letterSpring.k = std::max(1.0f, gp.letterSpringK);
			sp.letterSpring.c = std::max(0.0f, gp.letterSpringC);
			sp.letterSpring.start = std::min(std::max(0.0f, gp.letterSpringStart), 2.0f);
			const float dotSize = std::min(std::max(0.1f, gp.letterDotSize), 5.0f);	// 点の大きさの倍率(調整項目 Letters/DotSize)
			for (int letter = 0; letter < 4; ++letter) {
				for (int row = 0; row < 7; ++row) {
					for (int col = 0; col < 5; ++col) {
						if (kLetterGlyphs[letter][row][col] != '#') continue;
						const float lx = centers[letter] + (col - 2) * cell;	// 読む向きの x(左が負)
						const float ly = topY - row * cell;
						for (int k = 0; k < 4; ++k) {
							LetterDot d;
							d.target = Vector3(g * (lx + core.Range(-jitter, jitter)), ly + core.Range(-jitter, jitter), sp.letterPlaneZ);
							// 0秒: 中心から飛び散る(向きの寄せ方はほかの種類の Emit と同じ規則。速さは 8〜20m/s ×(0.7+0.3I))。
							Vector3 dir = core.RandomDirection();
							dir.y += 0.35f;
							dir.z -= 0.3f * g;
							if (dir.y < -0.2f) dir.y = -dir.y * 0.5f;
							if (dir.LengthSquared() < 1.0e-6f) dir = Vector3(0.0f, 1.0f, 0.0f);
							dir.Normalize();
							d.p0 = c.origin + core.RandomDirection() * core.Range(0.0f, 0.3f);
							d.v0 = dir * core.Range(8.0f, 20.0f) * c.speedScale;
							// 引き寄せ始める時刻の位置・速度(飛び散る区間の式 LetterPhaseA そのもの。目標によらないので作るときに求めておく)。
							LetterPhaseA(d, sp.letterSpring.start, d.pa, d.va);
							d.kick = core.RandomDirection() * core.Range(6.0f, 16.0f) * c.speedScale;
							d.color = Lerp3c(c.white, c.teamColor, core.Range(0.0f, 0.4f));
							d.size = 0.14f * dotSize * c.sizeScale;	// DotSize は点の大きさだけ(並びには掛けない。乱数の使い方も変えない)
							sp.letters.push_back(d);
						}
					}
				}
			}
			// 2.2秒に弾ける火花150(全方向。文字の粒の位置から出る普通の粒子。反転するときは DecideLetterSide が一緒に x を反転する)。
			sp.letterSparkBegin = core.ParticleCount();
			const int sparks = sp.letters.empty() ? 0 : Scaled(150, c.countScale);
			for (int i = 0; i < sparks; ++i) {
				const LetterDot& from = sp.letters[static_cast<size_t>(core.Random01() * static_cast<float>(sp.letters.size())) % sp.letters.size()];
				Particle p;
				p.part = kPartSpark;
				p.pos = from.target;
				p.vel = core.RandomDirection() * core.Range(8.0f, 22.0f) * c.speedScale;
				p.life = core.Range(0.5f, 1.0f);
				p.delay = kLetterBurstTime;
				p.size0 = p.size1 = 0.025f;
				p.alpha = 1.0f;
				p.drag = 1.4f;
				p.gravity = -9.8f;
				p.bounce = true;
				p.restitution = 0.3f;
				p.c0 = c.white; p.c1 = c.teamColor; p.c2 = c.dark; p.mid = 0.35f;
				core.AddParticle(p);
			}
			sp.letterSparkEnd = core.ParticleCount();
		}

		// 隕石: 4個が0.05・0.3・0.5・0.75秒に上空30mから落ち、0.35秒で床に当たる(着弾 0.40・0.65・0.85・1.10秒=音 goal_meteor_01 の着弾と同じ時刻)。
		// 落ちる場所はゴールの周り(左右±8m。ゴールラインの手前7m〜奥3m。アリーナの床の外は選び直す)。隕石はゴールの奥の上空から斜めに落ちる。
		// 着弾ごとに、その場所に床のリング(10m)・床の光・閃光(専用の層)、岩のかけら30(跳ねる)・火花60・土煙8(粒子)、画面フラッシュ0.35。
		void SetupMeteor(Core& core, const Core::Context& c, float flashStrength)
		{
			static const float kStarts[4] = { 0.05f, 0.3f, 0.5f, 0.75f };
			SpecialData& sp = core.Special();
			const EffectArenaInfo& ar = core.Arena();
			const Vector3 up(0.0f, 1.0f, 0.0f);
			for (float t0 : kStarts) {
				Meteor m;
				m.t0 = t0;
				m.fall = 0.35f;
				m.land = Vector3(0.0f, 0.0f, c.goalSign * (ar.goalLineZ - 3.0f));
				for (int tries = 0; tries < 16; ++tries) {
					const float x = core.Range(-8.0f, 8.0f);
					const float z = c.goalSign * (ar.goalLineZ + core.Range(-7.0f, 3.0f));
					if (core.InsideArenaFloor(x, z)) { m.land = Vector3(x, 0.0f, z); break; }
				}
				m.start = m.land + Vector3(core.Range(-5.0f, 5.0f), 30.0f, c.goalSign * core.Range(8.0f, 14.0f));
				sp.meteors.push_back(m);
				const float impact = m.t0 + m.fall;
				sp.impactTimes.push_back(impact);
				sp.impactStart.push_back(-1.0f);
				sp.impactPos.push_back(m.land);
				core.FlashSchedule().Schedule(impact, flashStrength);	// 着弾は約0.2〜0.25秒おき: 1秒に3回までの規則で 0.40・0.85 が強い光、0.65・1.10 は弱い持続
				const Vector3 at = m.land + up * 0.2f;
				// 岩のかけら(暗い。最初だけ熱い色)
				const int rocks = Scaled(30, c.countScale);
				for (int i = 0; i < rocks; ++i) {
					Particle p;
					p.part = kPartRock;
					Vector3 dir = core.RandomDirection();
					dir.y = std::fabs(dir.y) + 0.4f;
					dir.Normalize();
					p.pos = at;
					p.vel = dir * core.Range(4.0f, 12.0f) * c.speedScale;
					p.life = core.Range(1.0f, 1.8f);
					p.delay = impact;
					p.size0 = p.size1 = core.Range(0.09f, 0.18f);
					p.alpha = 1.0f;
					p.drag = 0.6f;
					p.gravity = -9.8f;
					p.bounce = true;
					p.restitution = 0.35f;
					p.c0 = Vector3(1.0f, 0.55f, 0.25f); p.c1 = Vector3(0.22f, 0.17f, 0.14f); p.c2 = Vector3(0.12f, 0.10f, 0.09f); p.mid = 0.15f;
					p.rot = core.Range(0.0f, 6.2831853f);
					p.spin = core.Range(4.0f, 12.0f) * (core.Random01() < 0.5f ? -1.0f : 1.0f);
					core.AddParticle(p);
				}
				// 火花
				const int sparks = Scaled(60, c.countScale);
				for (int i = 0; i < sparks; ++i) {
					Particle p;
					p.part = kPartSpark;
					Vector3 dir = core.RandomDirection();
					dir.y = std::fabs(dir.y) * 0.8f + 0.2f;
					dir.Normalize();
					p.pos = at;
					p.vel = dir * core.Range(8.0f, 26.0f) * c.speedScale;
					p.life = core.Range(0.4f, 0.9f);
					p.delay = impact;
					p.size0 = p.size1 = 0.025f;
					p.alpha = 1.0f;
					p.drag = 1.2f;
					p.gravity = -9.8f;
					p.bounce = true;
					p.restitution = 0.35f;
					p.c0 = c.white; p.c1 = c.typeColor; p.c2 = c.dark; p.mid = 0.35f;
					core.AddParticle(p);
				}
				// 土煙
				const int dust = Scaled(8, c.countScale);
				for (int i = 0; i < dust; ++i) {
					Particle p;
					p.part = kPartSmoke;
					Vector3 dir = core.RandomDirection();
					dir.y = std::fabs(dir.y) * 0.5f + 0.2f;
					dir.Normalize();
					p.pos = at;
					p.vel = dir * core.Range(1.0f, 3.0f);
					p.life = core.Range(1.4f, 2.0f);
					p.delay = impact;
					p.size0 = core.Range(1.0f, 1.5f);
					p.size1 = core.Range(3.0f, 4.5f);
					p.alpha = 0.45f;
					p.drag = 1.0f;
					p.gravity = 0.4f;
					p.c0 = Vector3(0.32f, 0.28f, 0.24f); p.c1 = Vector3(0.24f, 0.21f, 0.18f); p.c2 = Vector3(0.16f, 0.14f, 0.12f); p.mid = 0.5f;
					p.rot = core.Range(0.0f, 6.2831853f);
					core.AddParticle(p);
				}
			}
		}

		// 竜巻: 床から立ち上がる渦。風の筋280(角度は毎秒7〜10ラジアン、高さは毎秒3〜8m上がる、半径は0.4〜1.4m+高さ×0.45)、
		// 岩のかけら40と煙30も同じ渦に乗せる。出す時刻を0〜1.3秒にばらして、渦が約2秒続くようにする(寿命・遅れは仕様に無いので決めた値)。
		void SetupTornado(Core& core, const Core::Context& c)
		{
			SpecialData& sp = core.Special();
			const float s = c.speedScale * c.sizeScale;
			sp.tornadoBase = Vector3(c.origin.x, 0.05f, c.origin.z);
			const Vector3 windColor = Lerp3c(c.typeColor, c.teamColor, 0.35f);
			const int streaks = Scaled(280, c.countScale);
			for (int i = 0; i < streaks; ++i) {
				TornadoMote m;
				m.kind = 0;
				m.theta0 = core.Range(0.0f, 6.2831853f);
				m.omega = core.Range(7.0f, 10.0f);
				m.h0 = core.Range(0.0f, 1.0f);
				m.vh = core.Range(3.0f, 8.0f);
				m.r0 = core.Range(0.4f, 1.4f) * s;
				m.delay = core.Range(0.0f, 1.3f);
				m.life = core.Range(0.9f, 1.6f);
				m.size = 0.035f;
				m.alpha = 0.9f;
				m.c0 = c.white; m.c1 = windColor;
				sp.motes.push_back(m);
			}
			const int rocks = Scaled(40, c.countScale);
			for (int i = 0; i < rocks; ++i) {
				TornadoMote m;
				m.kind = 1;
				m.theta0 = core.Range(0.0f, 6.2831853f);
				m.omega = core.Range(5.0f, 8.0f);
				m.h0 = core.Range(0.0f, 0.5f);
				m.vh = core.Range(2.0f, 5.0f);
				m.r0 = core.Range(0.6f, 1.6f) * s;
				m.delay = core.Range(0.05f, 0.8f);
				m.life = core.Range(1.2f, 2.0f);
				m.size = core.Range(0.08f, 0.16f);
				m.alpha = 1.0f;
				m.spin = core.Range(4.0f, 10.0f);
				m.phase = core.Range(0.0f, 6.2831853f);
				m.c0 = Vector3(0.35f, 0.30f, 0.26f); m.c1 = Vector3(0.15f, 0.13f, 0.12f);
				sp.motes.push_back(m);
			}
			const int smoke = Scaled(30, c.countScale);
			for (int i = 0; i < smoke; ++i) {
				TornadoMote m;
				m.kind = 2;
				m.theta0 = core.Range(0.0f, 6.2831853f);
				m.omega = core.Range(3.0f, 5.0f);
				m.h0 = core.Range(0.0f, 0.5f);
				m.vh = core.Range(1.5f, 4.0f);
				m.r0 = core.Range(1.0f, 2.5f) * s;
				m.delay = core.Range(0.0f, 1.0f);
				m.life = core.Range(1.4f, 2.2f);
				m.size = core.Range(1.0f, 2.0f) * s;
				m.alpha = 0.35f;
				m.spin = core.Range(-1.0f, 1.0f);
				m.phase = core.Range(0.0f, 6.2831853f);
				m.c0 = Vector3(0.36f, 0.36f, 0.38f) + c.teamColor * 0.05f; m.c1 = Vector3(0.20f, 0.20f, 0.22f);
				sp.motes.push_back(m);
			}
		}
	}

	namespace {
		// サイバー: 床のグリッド(0.8秒で20m×I まで。広がり終わる時刻は強さで変えない)・回る立方体(一辺3.2m×I)・ピクセルの四角300
		// (シアン・マゼンタ・チームカラー。小さな粒なので明滅はそのまま)。
		void SetupCyber(Core& core, const Core::Context& c)
		{
			SpecialData& sp = core.Special();
			const float s = c.intensity * c.sizeScale;
			const Vector3 magenta = Rgb(255, 60, 220);
			sp.gridRadius = 20.0f * s;
			sp.gridGrow = 0.8f;		// 音 goal_cyber_01 のスキャン音(0〜0.8秒で上がる)と同じ
			sp.gridFadeEnd = 2.5f;
			sp.gridCenter = Vector3(c.origin.x, 0.0f, c.origin.z);
			sp.gridColor = c.typeColor;
			sp.gridEdgeColor = magenta;
			sp.cubeSide = 3.2f * s;
			sp.cubeCenter = Vector3(c.origin.x, std::max(c.origin.y, sp.cubeSide * 0.5f + 0.15f), c.origin.z);	// 床に埋まらない高さ
			const Vector3 pixelColors[3] = { c.typeColor, magenta, c.teamColor };
			const int pixels = Scaled(300, c.countScale);
			for (int i = 0; i < pixels; ++i) {
				Particle p;
				p.part = kPartEmber;
				Vector3 dir = core.RandomDirection();
				dir.y += 0.4f;
				if (dir.y < -0.2f) dir.y = -dir.y * 0.5f;
				dir.Normalize();
				p.pos = c.origin + core.RandomDirection() * core.Range(0.0f, 0.3f);
				p.vel = dir * core.Range(4.0f, 14.0f) * c.speedScale;
				p.life = core.Range(1.0f, 2.0f);
				p.size0 = p.size1 = core.Range(0.06f, 0.12f);
				p.alpha = 1.0f;
				p.drag = 1.4f;
				p.gravity = -2.0f;
				const Vector3 col = pixelColors[static_cast<int>(core.Random01() * 3.0f) % 3];
				p.c0 = c.white; p.c1 = col; p.c2 = col * 0.4f; p.mid = 0.25f;
				p.flickerHz = core.Range(6.0f, 14.0f);
				p.phase = core.Range(0.0f, 6.2831853f);
				core.AddParticle(p);
			}
		}

		// 音波: 拍0・0.3・0.6・0.9・1.2・1.5秒(音 goal_beat_01 の拍。200BPM、1.5秒が決めの音)。棒28本・拍ごとの床のリング・中心の脈動は専用の層、
		// 拍ごとに水平に広がる粒40(粒子。拍の時刻に出す)。画面フラッシュ0.18は拍ごとに予定し、1秒に3回までは ScreenFlash が守る。
		void SetupBeat(Core& core, const Core::Context& c, float flashStrength)
		{
			static const float kBeats[6] = { 0.0f, 0.3f, 0.6f, 0.9f, 1.2f, 1.5f };
			SpecialData& sp = core.Special();
			const float s = c.intensity * c.sizeScale;
			sp.barCount = 28;
			sp.barRadius = 7.0f * s;
			sp.barHalfWidth = 0.35f * c.sizeScale;
			sp.barCenter = Vector3(c.origin.x, 0.0f, c.origin.z);
			sp.barFadeStart = 2.4f;
			// 画面フラッシュ: 強い光は0・0.6・1.5秒(1.5秒は音の「決め」で、いちばん目立つ瞬間。間隔は0.6秒と0.9秒で、1秒に3回までを守る)、
			// ほかの拍(0.3・0.9・1.2秒)は弱い持続(2026-11-26、ユーザー決定。それまでは自動の選び方で 0・0.6・1.2秒が強い光だった)。
			static const bool kStrongBeat[6] = { true, false, true, false, false, true };
			int beatIndex = 0;
			for (float bt : kBeats) {
				sp.beatTimes.push_back(bt);
				sp.beatStart.push_back(-1.0f);
				core.FlashSchedule().Schedule(bt, flashStrength, kStrongBeat[beatIndex++] ? PulseMode::Strong : PulseMode::Soft);
				const int sparks = Scaled(40, c.countScale);
				for (int i = 0; i < sparks; ++i) {
					Particle p;
					p.part = kPartSpark;
					const float a = core.Range(0.0f, 6.2831853f);
					Vector3 dir(std::cos(a), core.Range(0.02f, 0.15f), std::sin(a));
					dir.Normalize();
					p.pos = Vector3(c.origin.x, 1.0f, c.origin.z);
					p.vel = dir * core.Range(9.0f, 16.0f) * c.speedScale;
					p.life = core.Range(0.5f, 0.9f);
					p.delay = bt;
					p.size0 = p.size1 = 0.025f;
					p.alpha = 1.0f;
					p.drag = 1.8f;
					p.gravity = -2.0f;
					p.c0 = c.white; p.c1 = c.typeColor; p.c2 = c.dark; p.mid = 0.35f;
					core.AddParticle(p);
				}
			}
		}

		// オーロラ: ゴールの奥の空に光の幕3枚(奥行き14・19・24m、下端の高さ5・7・9m、幕の高さ5〜8m)。真ん中の幕はチームカラー寄り。
		// 空に明滅する星120(小さな粒。ゆっくり明滅)。
		void SetupAurora(Core& core, const Core::Context& c)
		{
			SpecialData& sp = core.Special();
			const EffectArenaInfo& ar = core.Arena();
			static const float kDepth[3] = { 14.0f, 19.0f, 24.0f };
			static const float kBottom[3] = { 5.0f, 7.0f, 9.0f };
			for (int i = 0; i < 3; ++i) {
				AuroraCurtain cur;
				cur.z = c.goalSign * (ar.goalLineZ + kDepth[i]);
				cur.bottom = kBottom[i];
				cur.height = core.Range(5.0f, 8.0f) * c.sizeScale;
				cur.phase = core.Range(0.0f, 6.2831853f);
				cur.phase2 = core.Range(0.0f, 6.2831853f);
				cur.tint = (i == 1) ? Lerp3c(c.white, c.teamColor * 1.2f, 0.55f) : c.white;
				sp.curtains.push_back(cur);
			}
			sp.auroraGrow = 0.6f;
			sp.auroraFadeStart = 2.3f;
			sp.auroraFadeSeconds = 0.9f;
			sp.auroraHalfX = 18.0f;
			const int stars = Scaled(120, c.countScale);
			const Vector3 starColor = Lerp3c(c.white, c.typeColor, 0.3f);
			for (int i = 0; i < stars; ++i) {
				Particle p;
				p.part = kPartEmber;
				p.pos = Vector3(c.origin.x + core.Range(-25.0f, 25.0f), core.Range(8.0f, 19.0f), c.goalSign * (ar.goalLineZ + core.Range(10.0f, 30.0f)));
				p.vel = Vector3(0.0f, 0.0f, 0.0f);
				p.life = core.Range(2.0f, 2.5f);
				p.delay = core.Range(0.1f, 0.7f);
				p.size0 = p.size1 = core.Range(0.07f, 0.12f);
				p.alpha = 0.9f;
				p.drag = 0.0f;
				p.gravity = 0.0f;
				p.c0 = c.white; p.c1 = starColor; p.c2 = starColor; p.mid = 0.3f;
				p.flickerHz = core.Range(1.0f, 3.0f);
				p.phase = core.Range(0.0f, 6.2831853f);
				core.AddParticle(p);
			}
		}
	}

	void ApplyRecipe(Core& core)
	{
		Core::Context& c = core.MutableCtx();
		const int kind = core.Kind();
		const GoalExplosionTypeTune& tune = GoalExplosionParams::Get().types[kind];
		c.typeColor = TypeColor(kind, c.teamColor);
		c.dark = c.typeColor * 0.25f;
		LayerSettings& layers = core.Layers();

		switch (kind) {
		case GoalExplosionStyle::Fire:
			// 炎: 閃光・空中のリング・床のリング2本・床の光・光の柱・ゴール枠の発光(すべてチームカラー)。画面フラッシュ0.55(0秒)。
			layers.flashColor = c.teamColor;
			core.SetScreenFlashColor(c.white * 0.5f + c.teamColor * 0.5f);
			core.FlashSchedule().Schedule(0.0f, tune.flashStrength);
			Emit(core, kFire, static_cast<int>(sizeof(kFire) / sizeof(kFire[0])));
			break;
		case GoalExplosionStyle::Ice: {
			// 氷(水色): 閃光・空中のリング・床のリング2本(チームカラーと白)・床の光(長く残す exp(-0.9t))・ゴール枠の発光は種類の色。光の柱なし。
			// 画面フラッシュは0秒で0.6、1.3秒(砕ける)で0.25(FlashStrength に比例)。
			layers.flashColor = c.typeColor;
			layers.pillar = false;
			layers.floorGlowDecay = 0.9f;
			core.SetScreenFlashColor(c.white * 0.55f + c.typeColor * 0.45f);
			core.FlashSchedule().Schedule(0.0f, tune.flashStrength);
			core.FlashSchedule().Schedule(1.3f, tune.flashStrength * (0.25f / 0.6f));
			Emit(core, kIce, static_cast<int>(sizeof(kIce) / sizeof(kIce[0])));
			SetupIce(core, c);
			break;
		}
		case GoalExplosionStyle::Lightning: {
			// 雷(青白): 上空の3点(高さ28m、ゴールの奥)から中心へ、0・0.13・0.28・0.5秒(音 goal_lightning_01 と同じ)の4回落ちる。
			// 画面フラッシュは0.7・0.5・0.45・0.3(FlashStrength に比例)。1秒に3回までは ScreenFlash が守り、0.13・0.28秒は弱い持続になる
			// (稲妻そのものは4回落ちる)。ゴール枠の発光は0.75秒まで±20%・毎秒2.5回で揺らす。光の柱なし。
			layers.flashColor = Lerp3c(c.typeColor, c.teamColor, 0.35f);
			layers.pillar = false;
			layers.frameFlickerUntil = 0.75f;
			core.SetScreenFlashColor(c.white * 0.6f + c.typeColor * 0.4f);
			static const float kStrikes[4] = { 0.0f, 0.13f, 0.28f, 0.5f };
			static const float kStrikeFlash[4] = { 0.7f, 0.5f, 0.45f, 0.3f };
			SpecialData& sp = core.Special();
			for (int i = 0; i < 4; ++i) {
				core.FlashSchedule().Schedule(kStrikes[i], tune.flashStrength * (kStrikeFlash[i] / 0.7f));
				sp.strikeTimes.push_back(kStrikes[i]);
				sp.strikeStart.push_back(-1.0f);
			}
			const EffectArenaInfo& ar = core.Arena();
			const float zTop = c.goalSign * (ar.goalLineZ + ar.goalDepth + core.Range(4.0f, 8.0f));
			const float xs[3] = { -9.0f, 0.0f, 9.0f };
			for (float x : xs) sp.boltTops.push_back(Vector3(x + core.Range(-2.0f, 2.0f), 28.0f, zTop + core.Range(-2.0f, 2.0f)));
			sp.boltReshapeSeconds = 0.035f;
			sp.boltGlowColor = Lerp3c(c.typeColor, c.teamColor, 0.55f);
			sp.dischargeUntil = 1.8f;
			sp.dischargeCount = 3;
			Emit(core, kLightning, static_cast<int>(sizeof(kLightning) / sizeof(kLightning[0])));
			break;
		}
		case GoalExplosionStyle::Fireworks: {
			// 花火: 中心は小さめの爆発(閃光・空中のリング・床の光を0.6倍、火花90)。床のリング2本・ゴール枠の発光はチームカラー。光の柱なし。
			// 画面フラッシュは各破裂で0.15(FlashStrength)。0秒には光らせない。
			layers.flashColor = c.teamColor;
			layers.pillar = false;
			layers.centerScale = 0.6f;
			core.SetScreenFlashColor(c.white * 0.8f + c.teamColor * 0.2f);
			Emit(core, kFireworksCenter, static_cast<int>(sizeof(kFireworksCenter) / sizeof(kFireworksCenter[0])));
			SetupFireworks(core, c, tune.flashStrength);
			break;
		}
		case GoalExplosionStyle::Letters: {
			// GOAL文字(チームカラー。2026-12-07): 閃光・床のリング2本(チームカラーと白)・ゴール枠の発光(exp(-t))。空中のリング・床の光・光の柱なし。
			// 0秒に火花120、2.2秒に火花150。画面フラッシュは 0秒0.3(破裂)・1.0秒0.25(文字ができる「ジャーン」)・2.2秒0.4(弾ける爆発)で、
			// FlashStrength(既定0.3)に比例。間隔は1.0秒・1.2秒なので3回とも強い光(1秒に3回までの規則の内側)。時刻は強さで変えない(音と同じ時刻)。
			layers.flashColor = c.teamColor;
			layers.airRing = false;
			layers.floorGlow = false;
			layers.pillar = false;
			layers.frameGlowDecay = 1.0f;
			core.SetScreenFlashColor(c.white * 0.6f + c.teamColor * 0.4f);
			core.FlashSchedule().Schedule(0.0f, tune.flashStrength);
			core.FlashSchedule().Schedule(kLetterLockTime, tune.flashStrength * (0.25f / 0.3f));
			core.FlashSchedule().Schedule(kLetterBurstTime, tune.flashStrength * (0.4f / 0.3f));
			// 文字の粒を先に作る(粒の乱数の使い方が強さ・CountScale で変わらない=文字の並びが強さで変わらない)。火花は後。
			SetupLetters(core, c);
			Emit(core, kLetterSparks, static_cast<int>(sizeof(kLetterSparks) / sizeof(kLetterSparks[0])));
			break;
		}
		case GoalExplosionStyle::Meteor: {
			// 隕石(オレンジ): 中心は小さめの爆発(閃光・空中のリング・床の光を0.6倍、火花90)。床のリング2本・ゴール枠の発光はチームカラー・種類の色。
			// 光の柱なし。画面フラッシュは着弾ごとに0.35(FlashStrength。0秒には光らせない)。
			layers.flashColor = c.typeColor;
			layers.pillar = false;
			layers.centerScale = 0.6f;
			core.SetScreenFlashColor(c.white * 0.6f + c.typeColor * 0.4f);
			Emit(core, kFireworksCenter, static_cast<int>(sizeof(kFireworksCenter) / sizeof(kFireworksCenter[0])));
			SetupMeteor(core, c, tune.flashStrength);
			break;
		}
		case GoalExplosionStyle::Tornado: {
			// 竜巻(灰青): 閃光・空中のリング・床の光・ゴール枠の発光は種類の色とチームカラーの間。光の柱なし。最初に火花100。画面フラッシュ0.3(0秒)。
			layers.flashColor = Lerp3c(c.typeColor, c.teamColor, 0.3f);
			layers.pillar = false;
			core.SetScreenFlashColor(c.white * 0.6f + c.typeColor * 0.4f);
			core.FlashSchedule().Schedule(0.0f, tune.flashStrength);
			Emit(core, kTornadoSparks, static_cast<int>(sizeof(kTornadoSparks) / sizeof(kTornadoSparks[0])));
			SetupTornado(core, c);
			break;
		}
		case GoalExplosionStyle::Cyber: {
			// サイバー(シアン): 閃光・空中のリング・床の光はシアン、床のリング2本はチームカラーと白。ゴール枠の発光はシアンで、1.5秒まで
			// ±20%・毎秒2.5回のなめらかな揺れ(光過敏への配慮。大きく光るもの)。光の柱なし。画面フラッシュは0秒0.5、0.15秒0.3(FlashStrength に比例)。
			layers.flashColor = c.typeColor;
			layers.pillar = false;
			layers.frameFlickerUntil = 1.5f;
			core.SetScreenFlashColor(c.white * 0.55f + c.typeColor * 0.45f);
			core.FlashSchedule().Schedule(0.0f, tune.flashStrength);
			core.FlashSchedule().Schedule(0.15f, tune.flashStrength * (0.3f / 0.5f));
			Emit(core, kCyberSparks, static_cast<int>(sizeof(kCyberSparks) / sizeof(kCyberSparks[0])));
			SetupCyber(core, c);
			break;
		}
		case GoalExplosionStyle::Beat: {
			// 音波(ピンク): 閃光・空中のリング・床の光・ゴール枠の発光は種類の色。床のリングは拍ごとのリング(チームカラー)に置き換える(共通の2本は出さない)。
			// 光の柱なし。画面フラッシュは拍ごとに0.18(FlashStrength)。
			layers.flashColor = c.typeColor;
			layers.pillar = false;
			layers.floorRings = false;
			core.SetScreenFlashColor(c.white * 0.6f + c.typeColor * 0.4f);
			SetupBeat(core, c, tune.flashStrength);
			break;
		}
		case GoalExplosionStyle::Aurora: {
			// オーロラ(緑から紫): 閃光・空中のリング・床の光(長めに残す exp(-0.9t))・ゴール枠の発光は種類の色、床のリング2本はチームカラーと白。
			// 光の柱なし。火花80。画面フラッシュ0.35(0秒)。
			layers.flashColor = c.typeColor;
			layers.pillar = false;
			layers.floorGlowDecay = 0.9f;
			core.SetScreenFlashColor(c.white * 0.6f + c.typeColor * 0.4f);
			core.FlashSchedule().Schedule(0.0f, tune.flashStrength);
			Emit(core, kAuroraSparks, static_cast<int>(sizeof(kAuroraSparks) / sizeof(kAuroraSparks[0])));
			SetupAurora(core, c);
			break;
		}
		default:
			break;	// kind は Core が GoalExplosionStyle::Normalize で0〜9にしてあるので来ない(以前の「仮の共通の爆発」は段階7cで削除)
		}
	}

} // namespace GoalExp
