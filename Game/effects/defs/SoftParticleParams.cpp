#include "SoftParticleParams.h"
#include "../../system/TuningStore.h"
#include "../../system/ParticleRenderer.h"

SoftParticleParams& SoftParticleParams::Get()
{
	static SoftParticleParams instance;
	return instance;
}

void DrawSoftParticleTuningUI()
{
	SoftParticleParams& p = SoftParticleParams::Get();
	if (Tune::TreeNode("SoftParticle")) {
		Tune::SliderFloat("BoostSmokeWidth(m, 0=off)", &p.boostSmoke, 0.0f, 2.0f);
		Tune::SliderFloat("BoostSparkWidth(m, 0=off)", &p.boostSpark, 0.0f, 1.0f);
		Tune::SliderFloat("BoostStreakWidth(m, 0=off)", &p.boostStreak, 0.0f, 1.0f);
		Tune::SliderFloat("JumpDustWidth(m, 0=off)", &p.jumpDust, 0.0f, 2.0f);
		Tune::SliderFloat("JumpAirPuffWidth(m, 0=off)", &p.jumpAirPuff, 0.0f, 2.0f);
		Tune::SliderFloat("GoalExpOrbWidth(m, 0=off)", &p.goalExpOrb, 0.0f, 3.0f);
		Tune::SliderFloat("GoalExpSmokeWidth(m, 0=off)", &p.goalExpSmoke, 0.0f, 3.0f);
		// Comparison switches: NOT saved, so they are drawn only in Draw mode (never touched while collecting / applying settings).
		if (Tune::GetMode() == Tune::Mode::Draw) {
			Fx::SoftParticleSwitches& sw = Fx::GetSoftParticleSwitches();
			ImGui::Checkbox("SoftParticleEnabled (not saved)", &sw.enabled);
			ImGui::Checkbox("DepthSample0Only (not saved, MSAA)", &sw.sample0Only);
		}
		Tune::TreePop();
	}
}
