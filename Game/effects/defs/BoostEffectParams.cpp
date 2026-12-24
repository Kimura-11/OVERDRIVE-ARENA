#include "BoostEffectParams.h"
#include "BoostEffect.h"
#include "../../system/TuningStore.h"

BoostEffectParams& BoostEffectParams::Get()
{
	static BoostEffectParams instance;
	return instance;
}

void DrawBoostEffectTuningUI()
{
	BoostEffectParams& p = BoostEffectParams::Get();
	if (Tune::TreeNode("全体")) {
		Tune::Checkbox("Enabled", &p.enabled);
		Tune::Checkbox("DrawBeforeGlass(ガラスの前に描く。オフはガラスの後)", &p.drawBeforeGlass);
		Tune::Checkbox("Profile(CPU/GPU時間を計測する)", &p.profile);
		const BoostEffect::Stats st = BoostEffect::PeekStats();
		Tune::Text("ready=%d  particles=%d  cpu=%.3f ms  gpu=%.3f ms", st.ready ? 1 : 0, st.particles, st.cpuMs, st.gpuMs);
		Tune::TreePop();
	}
	if (Tune::TreeNode("煙")) {
		Tune::Checkbox("SmokeEnabled", &p.smokeEnabled);
		Tune::SliderFloat("SmokeRate(個/秒)", &p.smokeRate, 0.0f, 120.0f);
		Tune::SliderFloat("SmokeLife(秒)", &p.smokeLife, 0.2f, 2.0f);
		Tune::SliderFloat("SmokeSizeStart(m)", &p.smokeSize0, 0.05f, 1.0f);
		Tune::SliderFloat("SmokeSizeEnd(m)", &p.smokeSize1, 0.1f, 3.0f);
		Tune::SliderFloat("SmokeAlpha", &p.smokeAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("SmokeAlphaScale(1より上で濃く。結果は1で頭打ち)", &p.smokeAlphaScale, 1.0f, 4.0f);
		Tune::SliderFloat("SmokeTextureMix(0は形だけ、1は画像の明暗)", &p.smokeTexMix, 0.0f, 1.0f);
		Tune::SliderFloat("SmokeSpeed", &p.smokeSpeed, 0.0f, 6.0f);
		Tune::SliderFloat("SmokeSpread", &p.smokeSpread, 0.0f, 2.0f);
		Tune::SliderFloat("SmokeRise", &p.smokeRise, 0.0f, 3.0f);
		Tune::SliderFloat("SmokeInherit(車の速度の引き継ぎ)", &p.smokeInherit, 0.0f, 1.0f);
		Tune::ColorEdit3("SmokeColorStart", p.smokeColor0);
		Tune::ColorEdit3("SmokeColorEnd", p.smokeColor1);
		Tune::TreePop();
	}
	if (Tune::TreeNode("火花")) {
		Tune::Checkbox("SparkEnabled", &p.sparkEnabled);
		Tune::SliderFloat("SparkRate(個/秒)", &p.sparkRate, 0.0f, 200.0f);
		Tune::SliderFloat("SparkLife(秒)", &p.sparkLife, 0.1f, 1.5f);
		Tune::SliderFloat("SparkSize(m)", &p.sparkSize, 0.02f, 0.3f);
		Tune::SliderFloat("SparkAlpha", &p.sparkAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("SparkSpeed", &p.sparkSpeed, 0.0f, 25.0f);
		Tune::SliderFloat("SparkSpread", &p.sparkSpread, 0.0f, 8.0f);
		Tune::SliderFloat("SparkGravity", &p.sparkGravity, -15.0f, 0.0f);
		Tune::SliderFloat("SparkInherit(車の速度の引き継ぎ)", &p.sparkInherit, 0.0f, 1.0f);
		Tune::ColorEdit3("SparkColorStart", p.sparkColor0);
		Tune::ColorEdit3("SparkColorEnd", p.sparkColor1);
		Tune::TreePop();
	}
	if (Tune::TreeNode("超音速の筋")) {
		Tune::Checkbox("StreakEnabled", &p.streakEnabled);
		Tune::SliderFloat("StreakRate(本/秒・片側)", &p.streakRate, 0.0f, 80.0f);
		Tune::SliderFloat("StreakLength(全長m)", &p.streakLength, 0.3f, 6.0f);
		Tune::SliderFloat("StreakLife(秒)", &p.streakLife, 0.1f, 1.0f);
		Tune::SliderFloat("StreakWidth(m)", &p.streakWidth, 0.02f, 0.6f);
		Tune::SliderFloat("StreakAlpha(強さ)", &p.streakAlpha, 0.0f, 1.0f);
		Tune::ColorEdit3("StreakColorStart", p.streakColor0);
		Tune::ColorEdit3("StreakColorEnd", p.streakColor1);
		Tune::SliderFloat("StreakFadeIn(秒。出始めの強さが0→1になる時間)", &p.streakFadeIn, 0.0f, 1.0f);
		Tune::SliderFloat("StreakFadeOut(秒。消え始めの強さが1→0になる時間)", &p.streakFadeOut, 0.0f, 2.0f);
		Tune::SliderFloat("StreakHysteresis(m/s。OFFの速さ=Carの開始速度-この値)", &p.streakHysteresis, 0.0f, 5.0f);
		Tune::TreePop();
	}
}
