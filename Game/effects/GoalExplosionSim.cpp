#include "GoalExplosionSim.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "defs/goalexplosion/GoalExplosionCore.h"
#include "defs/goalexplosion/GoalExplosionRecipes.h"
#include "defs/goalexplosion/GoalExplosionParams.h"
#include "../gameplay/GoalExplosionStyle.h"

namespace {
	uint64_t Fnv(uint64_t h, const void* data, size_t bytes)
	{
		const uint8_t* b = static_cast<const uint8_t*>(data);
		for (size_t i = 0; i < bytes; ++i) {
			h ^= b[i];
			h *= 1099511628211ull;
		}
		return h;
	}

	// GOAL文字(2026-12-07): 1.0秒(文字ができる時刻)に達した最初のフレームと、2.2秒(弾ける時刻)の直前のフレームの、目標からのずれの最大値と、
	// 演出の時計が2.2秒に達したフレームの値を記録する(読みやすさと、弾ける瞬間が音と同じフレームであることの確認)。
	void LetterProbe(const GoalExp::Core& core, float& err10, float& err22, float& burst)
	{
		const GoalExp::SpecialData& sp = core.Special();
		if (sp.letters.empty()) return;
		const float t = core.Age();
		float worst = 0.0f;
		for (const GoalExp::LetterDot& d : sp.letters) {
			Vector3 pos, vel;
			GoalExp::LetterEvaluate(sp.letterSpring, d, t, pos, vel);
			worst = std::max(worst, (pos - d.target).Length());
		}
		if (err10 < 0.0f && t >= GoalExp::kLetterLockTime) err10 = worst;
		if (t < GoalExp::kLetterBurstTime) err22 = worst;
		else if (burst < 0.0f) burst = t;
	}

	std::string RunOne(int kind, uint32_t seed, int frames, float speed, const Vector3& camera)
	{
		GoalExp::Setup setup;
		setup.kind = kind;
		setup.team = 0;
		setup.origin = Vector3(0.0f, 1.2f, 51.9f);	// オレンジのゴール(+Z)の中、ラインの0.9m奥(判定のフレームのボールの位置の目安)
		setup.ballSpeed = speed;
		setup.seed = seed ? seed : 1u;
		setup.arena = EffectArenaInfo();				// Arena の既定の寸法(保存値・今のシーンに依存しない)
		GoalExp::Core core(setup);
		constexpr float dt = 1.0f / 65.0f;
		const int n = frames > 0 ? frames : static_cast<int>(std::ceil(GoalExp::kDuration / dt)) + 2;

		GoalExp::Batches batches;
		uint64_t batchHash = 1469598103934665603ull;
		uint64_t flashHash = 1469598103934665603ull;
		int maxTotal = 0, maxList = 0, nanCount = 0, visible34 = -1;
		float flashPeak = 0.0f;
		// 段階4: 専用の層の時刻(音と合わせる時刻の確認用)。棘が見えた最後の時計の値と、消えた最初の時計の値。
		float spikeLast = -1.0f, spikeEnd = -1.0f;
		int maxSpikeInst = 0, maxBoltInst = 0, maxDotInst = 0;
		float meteorLast = -1.0f;	// 段階5: 隕石の筋が見えた最後の時計の値
		float letterErr10 = -1.0f, letterErr22 = -1.0f, letterBurst = -1.0f;	// GOAL文字(LetterProbe)
		// 段階6: 音波の棒が伸びたフレーム(棒の長さの合計が前のフレームより30%以上増えた)と、新しい床のリングが出たフレーム(出たばかりの不透明度1の板がある)
		std::string barOnsets, ringOnsets;
		float prevBar = -1.0f;
		int prevRing = 0;
		char onset[32];
		// stage 7b (near fade): the largest near list per batch (faded and drawn without the glow redraw) and the particles removed
		int nearMax[GoalExp::kBatchCount] = {};
		int culledBy[GoalExp::kBatchCount] = {};
		int culledTotal = 0, nearTotalMax = 0;
		for (int f = 0; f < n; ++f) {
			core.Update(dt);
			core.DecideLetterSide(camera);
			core.Build(camera, batches);
			const int spikeInst = static_cast<int>(batches.list[GoalExp::kBatchSpike].size());
			maxSpikeInst = std::max(maxSpikeInst, spikeInst);
			maxBoltInst = std::max(maxBoltInst, static_cast<int>(batches.list[GoalExp::kBatchBolt].size()));
			maxDotInst = std::max(maxDotInst, static_cast<int>(batches.list[GoalExp::kBatchDot].size()));
			LetterProbe(core, letterErr10, letterErr22, letterBurst);
			if (!batches.list[GoalExp::kBatchMeteor].empty()) meteorLast = core.Age();
			if (!core.Special().beatTimes.empty()) {
				float bar = 0.0f;
				for (const Fx::ParticleInstance& inst : batches.list[GoalExp::kBatchBar]) bar += inst.halfLength;
				if (bar > 0.0f && (prevBar <= 0.0f || bar > prevBar * 1.3f)) { std::snprintf(onset, sizeof(onset), "%s%.4f", barOnsets.empty() ? "" : "/", core.Age()); barOnsets += onset; }
				prevBar = bar;
				// 新しいリングは出たフレームだけ不透明度が1(次のフレームで (1-u)^2 ≈ 0.95)。前の拍のリングが同じフレームに消えても数えられるよう、
				// 板の数の増え方ではなく「不透明度0.97より大きい板」が20枚以上あるフレームを数える(音波は共通の床のリングを出さない)。
				int fresh = 0;
				for (const Fx::ParticleInstance& inst : batches.list[GoalExp::kBatchFloorRing]) fresh += (inst.color[3] > 0.97f) ? 1 : 0;
				if (fresh >= 20) { std::snprintf(onset, sizeof(onset), "%s%.4f", ringOnsets.empty() ? "" : "/", core.Age()); ringOnsets += onset; }
				prevRing = fresh;
			}
			if (spikeInst > 0) spikeLast = core.Age();
			else if (spikeLast >= 0.0f && spikeEnd < 0.0f) spikeEnd = core.Age();
			maxTotal = std::max(maxTotal, batches.Total());
			maxList = std::max(maxList, batches.MaxList());
			nearTotalMax = std::max(nearTotalMax, batches.NearTotal());
			culledTotal += batches.nearCulled;
			for (int b = 0; b < GoalExp::kBatchCount; ++b) {
				nearMax[b] = std::max(nearMax[b], static_cast<int>(batches.nearList[b].size()));
				culledBy[b] += batches.nearCulledBy[b];
			}
			for (const auto& list : batches.nearList) {
				for (const Fx::ParticleInstance& inst : list) {
					const float* v = reinterpret_cast<const float*>(&inst);
					for (int k = 0; k < 16; ++k) {
						if (!std::isfinite(v[k])) { ++nanCount; break; }
					}
				}
				if (!list.empty()) batchHash = Fnv(batchHash, list.data(), list.size() * sizeof(Fx::ParticleInstance));
			}
			for (const auto& list : batches.list) {
				for (const Fx::ParticleInstance& inst : list) {
					const float* v = reinterpret_cast<const float*>(&inst);
					for (int k = 0; k < 16; ++k) {
						if (!std::isfinite(v[k])) { ++nanCount; break; }
					}
				}
				if (!list.empty()) batchHash = Fnv(batchHash, list.data(), list.size() * sizeof(Fx::ParticleInstance));
			}
			const float flash = core.ScreenFlashLevel();
			flashPeak = std::max(flashPeak, flash);
			flashHash = Fnv(flashHash, &flash, sizeof(flash));
			if (visible34 < 0 && core.Age() >= 3.4f) {
				visible34 = 0;
				for (const auto& list : batches.list) {
					for (const Fx::ParticleInstance& inst : list) {
						if (inst.color[3] > 0.01f) ++visible34;
					}
				}
				for (const auto& list : batches.nearList) {
					for (const Fx::ParticleInstance& inst : list) {
						if (inst.color[3] > 0.01f) ++visible34;
					}
				}
			}
		}
		// 光の予定: 「予定の時刻:光り始めたフレームのフラッシュの時計」。雷の落ちた時刻: 演出の時計が落ちる時刻に達したフレームの値。
		std::string flashStarts, strikeStarts;
		char tmp[64];
		std::string flashStrong;	// 強い光の予定の時刻(2026-11-26。1秒に3回までの確認・音波の決めの確認)
		for (int i = 0; i < core.Flash().PulseCount(); ++i) {
			std::snprintf(tmp, sizeof(tmp), "%s%.3f:%.4f", i ? "/" : "", core.Flash().PulseTime(i), core.Flash().PulseStart(i));
			flashStarts += tmp;
			if (core.Flash().PulseStrong(i)) {
				std::snprintf(tmp, sizeof(tmp), "%s%.3f:%.4f", flashStrong.empty() ? "" : "/", core.Flash().PulseTime(i), core.Flash().PulseStart(i));
				flashStrong += tmp;
			}
		}
		if (flashStrong.empty()) flashStrong = "-";
		const GoalExp::SpecialData& sp = core.Special();
		for (size_t i = 0; i < sp.strikeStart.size(); ++i) {
			std::snprintf(tmp, sizeof(tmp), "%s%.3f:%.4f", i ? "/" : "", sp.strikeTimes[i], sp.strikeStart[i]);
			strikeStarts += tmp;
		}
		std::string impactStarts;	// 段階5: 隕石の着弾「予定の時刻:演出の時計が達したフレームの値」
		for (size_t i = 0; i < sp.impactStart.size(); ++i) {
			std::snprintf(tmp, sizeof(tmp), "%s%.3f:%.4f", i ? "/" : "", sp.impactTimes[i], sp.impactStart[i]);
			impactStarts += tmp;
		}
		if (impactStarts.empty()) impactStarts = "-";
		std::string beatStarts;		// 段階6: 音波の拍「予定の時刻:演出の時計が達したフレームの値」
		for (size_t i = 0; i < sp.beatStart.size(); ++i) {
			std::snprintf(tmp, sizeof(tmp), "%s%.3f:%.4f", i ? "/" : "", sp.beatTimes[i], sp.beatStart[i]);
			beatStarts += tmp;
		}
		if (beatStarts.empty()) beatStarts = "-";
		if (barOnsets.empty()) barOnsets = "-";
		if (ringOnsets.empty()) ringOnsets = "-";
		// GOAL文字: 0.3秒のつなぎ目の差(飛び散る区間の終わりとばねの区間の始まりの、位置と速度の差の最大)、文字の幅、G の x の平均(向きの確認)。
		float letterJoint = 0.0f, letterGx = 0.0f, letterOde = 0.0f;
		uint64_t layoutHash = 1469598103934665603ull;
		float minX = 1.0e9f, maxX = -1.0e9f;
		int gCount = 0;
		for (size_t i = 0; i < sp.letters.size(); ++i) {
			const GoalExp::LetterDot& d = sp.letters[i];
			Vector3 pa, va, pb, vb;
			GoalExp::LetterPhaseA(d, sp.letterSpring.start, pa, va);
			GoalExp::LetterPhaseB(sp.letterSpring, d, sp.letterSpring.start, pb, vb);
			letterJoint = std::max(letterJoint, std::max((pa - pb).Length(), (va - vb).Length()));
			// 2026-12-07: ばねの区間の式が y'' = −k y − c y' を満たすかの確かめ(3つの場合のどれの式でも)。中央差分の速度・加速度と、式の速度・
			// ばねの加速度との差を (1 + |式の値|) で割った値の最大。float の丸めと差分の誤差で 1e-3 前後になる。
			const GoalExp::LetterSpring& ls = sp.letterSpring;
			const float taus[4] = { 0.05f, 0.2f, 0.5f, 1.0f };
			for (float tauOff : taus) {
				const float tt = ls.start + tauOff;
				if (tt + 1.0e-3f >= GoalExp::kLetterBurstTime) continue;
				constexpr float h = 1.0e-3f;
				Vector3 p0, v0, pm, vm, pp, vp;
				GoalExp::LetterPhaseB(ls, d, tt, p0, v0);
				GoalExp::LetterPhaseB(ls, d, tt - h, pm, vm);
				GoalExp::LetterPhaseB(ls, d, tt + h, pp, vp);
				const Vector3 numVel = ((pp - d.target) - (pm - d.target)) / (2.0f * h);
				const Vector3 numAcc = (vp - vm) / (2.0f * h);
				const Vector3 springAcc = (p0 - d.target) * (-ls.k) - v0 * ls.c;
				letterOde = std::max(letterOde, (numVel - v0).Length() / (1.0f + v0.Length()));
				letterOde = std::max(letterOde, (numAcc - springAcc).Length() / (1.0f + springAcc.Length()));
			}			minX = std::min(minX, d.target.x);
			maxX = std::max(maxX, d.target.x);
			layoutHash = Fnv(layoutHash, &d.target, sizeof(d.target));	// 文字の並び(目標の位置)。ばね・点の大きさでは変わらないこと
			if (i < 17 * 4) { letterGx += d.target.x; ++gCount; }	// 最初の68個が G(17升目×4個)
		}
		if (gCount > 0) letterGx /= static_cast<float>(gCount);
		const float letterWidth = sp.letters.empty() ? -1.0f : (maxX - minX);
		if (flashStarts.empty()) flashStarts = "-";
		if (strikeStarts.empty()) strikeStarts = "-";
		char nearText[256];
		// near_<batch>=largest near list / particles removed by the near fade over the run (orb, smoke, flash core, floor glow)
		std::snprintf(nearText, sizeof(nearText), "near_max=%d near_culled=%d near_orb=%d/%d near_smoke=%d/%d near_core=%d/%d near_floor=%d/%d",
			nearTotalMax, culledTotal,
			nearMax[GoalExp::kBatchOrb], culledBy[GoalExp::kBatchOrb], nearMax[GoalExp::kBatchSmoke], culledBy[GoalExp::kBatchSmoke],
			nearMax[GoalExp::kBatchCore], culledBy[GoalExp::kBatchCore], nearMax[GoalExp::kBatchFloorGlow], culledBy[GoalExp::kBatchFloorGlow]);
		char buf[2600];
		std::snprintf(buf, sizeof(buf),
			"kind=%s intensity=%.3f particles=%d max_inst=%d max_list=%d cap=%d over_cap=%d nan=%d visible_34=%d flash_peak=%.4f flash_accepted=%d flash_soft=%d "
			"state_hash=%016llx batch_hash=%016llx flash_hash=%016llx "
			"dt=%.5f spikes=%d spike_inst=%d spike_last=%.4f spike_end=%.4f shatter=%.3f bolt_inst=%d strikes=%s flash_starts=%s "
			"letters=%d dot_inst=%d letter_side=%d letter_gx=%.3f letter_width=%.3f letter_err10=%.4f letter_err22=%.5f letter_joint=%.2e letter_burst=%.4f letter_ode=%.2e letter_k=%.2f letter_c=%.2f letter_start=%.3f letter_dot=%.4f letter_layout=%016llx "
			"meteors=%d meteor_last=%.4f impacts=%s motes=%d "
			"grid_r=%.3f scan=%.3f:%.4f beats=%s bar_onsets=%s ring_onsets=%s curtains=%d flash_strong=%s %s",
			GoalExplosionStyle::Id(kind), core.Intensity(), core.ParticleCount(), maxTotal, maxList,
			GoalExp::kMaxInstances, maxList > GoalExp::kMaxInstances ? 1 : 0, nanCount, visible34, flashPeak,
			core.Flash().AcceptedCount(), core.Flash().SoftenedCount(),
			static_cast<unsigned long long>(core.StateHash()), static_cast<unsigned long long>(batchHash), static_cast<unsigned long long>(flashHash),
			dt, static_cast<int>(sp.spikes.size()), maxSpikeInst, spikeLast, spikeEnd, sp.shatterTime, maxBoltInst, strikeStarts.c_str(), flashStarts.c_str(),
			static_cast<int>(sp.letters.size()), maxDotInst, sp.letterSide, letterGx, letterWidth, letterErr10, letterErr22, letterJoint, letterBurst, letterOde, sp.letterSpring.k, sp.letterSpring.c, sp.letterSpring.start, sp.letters.empty() ? -1.0f : sp.letters[0].size, static_cast<unsigned long long>(layoutHash),
			static_cast<int>(sp.meteors.size()), meteorLast, impactStarts.c_str(), static_cast<int>(sp.motes.size()),
			sp.gridRadius, sp.gridRadius > 0.0f ? sp.gridGrow : -1.0f, sp.scanStart, beatStarts.c_str(), barOnsets.c_str(), ringOnsets.c_str(), static_cast<int>(sp.curtains.size()), flashStrong.c_str(), nearText);
		return buf;
	}
}

namespace GoalExplosionSim {
	namespace {
		// 2026-12-07: GOAL文字のばねと点の大きさを、この1回の実行の間だけ差し替える(負の値は差し替えない)。調整項目の値は終わったら元に戻す(保存もしない)。
		struct SpringOverride {
			float saved[4];
			explicit SpringOverride(const LetterArgs& a)
			{
				GoalExplosionParams& p = GoalExplosionParams::Get();
				saved[0] = p.letterSpringK; saved[1] = p.letterSpringC; saved[2] = p.letterSpringStart; saved[3] = p.letterDotSize;
				if (a.k >= 0.0f) p.letterSpringK = a.k;
				if (a.c >= 0.0f) p.letterSpringC = a.c;
				if (a.start >= 0.0f) p.letterSpringStart = a.start;
				if (a.dotSize >= 0.0f) p.letterDotSize = a.dotSize;
			}
			~SpringOverride()
			{
				GoalExplosionParams& p = GoalExplosionParams::Get();
				p.letterSpringK = saved[0]; p.letterSpringC = saved[1]; p.letterSpringStart = saved[2]; p.letterDotSize = saved[3];
			}
		};
	}

	std::string Run(const std::string& kind, uint32_t seed, int frames, float speed, float camX, float camY, float camZ, const LetterArgs& letter)
	{
		const SpringOverride springOverride(letter);
		if (kind == "all") {
			std::string out = "OK";
			for (int k = 0; k < GoalExplosionStyle::Count; ++k) {
				out += " # " + RunOne(k, seed, frames, speed, Vector3(camX, camY, camZ));
			}
			return out;
		}
		const int k = GoalExplosionStyle::FromId(kind.c_str());
		if (k < 0 || k >= GoalExplosionStyle::Count) {
			return "ERR unknown_kind (fire|ice|lightning|fireworks|letters|meteor|tornado|cyber|beat|aurora|0-9|all)";
		}
		return "OK " + RunOne(k, seed, frames, speed, Vector3(camX, camY, camZ));
	}
}
