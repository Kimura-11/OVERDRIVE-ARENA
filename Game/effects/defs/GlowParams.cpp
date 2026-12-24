#include "GlowParams.h"
#include "../../system/TuningStore.h"

GlowParams& GlowParams::Get()
{
	static GlowParams instance;
	return instance;
}

void DrawGlowTuningUI()
{
	// ラベルは英数字だけ(この.cppに文字コードの個別設定は不要)。ラベル=保存キーなので変えないこと。
	GlowParams& p = GlowParams::Get();
	if (Tune::TreeNode("Glow")) {
		Tune::SliderFloat("BoostSparkGlow(0=off)", &p.boostSpark, 0.0f, 10.0f);
		Tune::SliderFloat("BoostStreakGlow(0=off)", &p.boostStreak, 0.0f, 10.0f);
		Tune::SliderFloat("ImpactCoreGlow(0=off)", &p.impactCore, 0.0f, 10.0f);
		Tune::SliderFloat("ImpactStreakGlow(0=off)", &p.impactStreak, 0.0f, 10.0f);
		Tune::SliderFloat("JumpRingGlow(0=off)", &p.jumpRing, 0.0f, 10.0f);
		Tune::SliderFloat("GoalExpSparkGlow(0=off)", &p.goalExpSpark, 0.0f, 10.0f);
		Tune::SliderFloat("GoalExpOrbGlow(0=off)", &p.goalExpOrb, 0.0f, 10.0f);
		Tune::SliderFloat("GoalExpCoreGlow(0=off)", &p.goalExpCore, 0.0f, 10.0f);
		Tune::SliderFloat("GoalExpRingGlow(0=off)", &p.goalExpRing, 0.0f, 10.0f);
		Tune::SliderFloat("GoalExpPillarGlow(0=off)", &p.goalExpPillar, 0.0f, 10.0f);
		Tune::SliderFloat("GoalExpLineGlow(0=off)", &p.goalExpLine, 0.0f, 10.0f);
		Tune::SliderFloat("GoalExpSheetGlow(0=off)", &p.goalExpSheet, 0.0f, 10.0f);
		Tune::TextDisabled("Bloom on/off, intensity and radius: Render window");
		Tune::TreePop();
	}
}
