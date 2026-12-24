#include "CrowdParams.h"
#include "../system/TuningStore.h"

CrowdParams& CrowdParams::Get()
{
	static CrowdParams params;
	return params;
}

// ラベル(=保存キー)は英語。後から変えないこと(CrowdParams.h の先頭)。
void DrawCrowdTuningUI()
{
	CrowdParams& p = CrowdParams::Get();
	Tune::Checkbox("CrowdEnabled", &p.enabled);

	if (Tune::TreeNode("Layout")) {
		Tune::SliderFloat("Spacing (m)", &p.spacing, 0.4f, 2.0f);
		Tune::SliderInt("RowsPerTier", &p.rowsPerTier, 1, 2);
		Tune::SliderFloat("EmptySeatRatio", &p.emptySeatRatio, 0.0f, 0.9f);
		Tune::SliderFloat("HeightMin (m)", &p.heightMin, 1.0f, 2.2f);
		Tune::SliderFloat("HeightMax (m)", &p.heightMax, 1.0f, 2.2f);
		Tune::SliderFloat("TeamColorRatio", &p.teamColorRatio, 0.0f, 1.0f);
		Tune::SliderFloat("ColorVariation", &p.colorVariation, 0.0f, 0.5f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("Look")) {
		Tune::SliderFloat("Brightness", &p.brightness, 0.2f, 2.0f);
		Tune::SliderFloat("FacingClamp (deg)", &p.facingClampDegrees, 0.0f, 90.0f);
		Tune::SliderFloat("LodPixels (px)", &p.lodPixels, 1.0f, 30.0f);
		Tune::SliderFloat("MinPixels (px)", &p.minPixels, 0.5f, 4.0f);
		Tune::SliderFloat("FarColorBlend", &p.farColorBlend, 0.0f, 1.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("Motion")) {
		Tune::SliderFloat("Sway (deg)", &p.swayDegrees, 0.0f, 15.0f);
		Tune::SliderFloat("IdleArmRate", &p.idleArmRate, 0.0f, 0.5f);
		Tune::SliderFloat("JumpHeight (m)", &p.jumpHeight, 0.0f, 1.5f);
		Tune::SliderFloat("JumpRate (Hz)", &p.jumpRateHz, 0.5f, 4.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("Excitement")) {
		Tune::SliderFloat("ExcitedHold (s)", &p.excitedHoldSeconds, 0.0f, 10.0f);
		Tune::SliderFloat("Decay (s)", &p.decaySeconds, 0.1f, 10.0f);
		Tune::SliderFloat("OpponentExcitement", &p.opponentExcitement, 0.0f, 1.0f);
		Tune::SliderFloat("NeutralExcitement", &p.neutralExcitement, 0.0f, 1.0f);
		Tune::SliderFloat("ReplayGoalExcitement", &p.replayGoalExcitement, 0.0f, 1.0f);
		Tune::SliderFloat("BigHitSpeed (m/s)", &p.bigHitSpeed, 5.0f, 60.0f);
		Tune::SliderFloat("BigHitExcitement", &p.bigHitExcitement, 0.0f, 1.0f);
		Tune::SliderFloat("KickoffGoExcitement", &p.kickoffGoExcitement, 0.0f, 1.0f);
		Tune::SliderFloat("PostHitExcitement", &p.postHitExcitement, 0.0f, 1.0f);
		Tune::TreePop();
	}
}
