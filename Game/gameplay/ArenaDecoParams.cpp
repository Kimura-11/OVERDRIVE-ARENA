#include "ArenaDecoParams.h"
#include "../system/TuningStore.h"

ArenaDecoParams& ArenaDecoParams::Get()
{
	static ArenaDecoParams params;
	return params;
}

// ラベル(=保存キー)は英語。後から変えないこと(ArenaDecoParams.h の先頭)。
void DrawArenaDecoTuningUI()
{
	ArenaDecoParams& p = ArenaDecoParams::Get();
	Tune::Checkbox("DecoEnabled", &p.enabled);

	if (Tune::TreeNode("GlassPattern")) {
		static const char* const patterns[] = { "Grid (old)", "Hexagon", "Both" };
		Tune::Combo("Pattern", &p.glassPattern, patterns, 3);
		Tune::SliderFloat("HexSize (m)", &p.hexSize, 0.1f, 3.0f);
		Tune::SliderFloat("HexLineWidth (px)", &p.hexLineWidthPx, 0.5f, 4.0f);
		Tune::SliderFloat("HexAlpha", &p.hexAlpha, 0.0f, 1.0f);
		Tune::ColorEdit3("HexColor", p.hexColor);
		Tune::SliderFloat("HexFadeNear (m)", &p.hexFadeNear, 0.0f, 100.0f);
		Tune::SliderFloat("HexFadeFar (m)", &p.hexFadeFar, 1.0f, 200.0f);
		Tune::SliderFloat("HexFarAlpha", &p.hexFarAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("HexFadeCellPxMin", &p.hexFadeCellPxMin, 0.0f, 20.0f);
		Tune::SliderFloat("HexFadeCellPxFull", &p.hexFadeCellPxFull, 1.0f, 40.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("BaseBand")) {
		Tune::Checkbox("BandEnabled", &p.bandEnabled);
		Tune::SliderFloat("BandTop (m)", &p.bandTop, 0.3f, 2.5f);
		Tune::ColorEdit3("BandColor", p.bandColor);
		Tune::SliderFloat("BandAlpha", &p.bandAlpha, 0.0f, 1.0f);
		Tune::Checkbox("BandLightsEnabled", &p.bandLightsEnabled);
		Tune::SliderFloat("BandLightSpacing (m)", &p.bandLightSpacing, 1.0f, 20.0f);
		Tune::SliderFloat("BandLightHeight (m)", &p.bandLightHeight, 0.3f, 2.5f);
		Tune::SliderFloat("BandLightRadius (m)", &p.bandLightRadius, 0.01f, 0.5f);
		Tune::SliderFloat("BandLightMinPx", &p.bandLightMinPx, 0.5f, 6.0f);
		Tune::ColorEdit3("BandLightColor", p.bandLightColor);
		Tune::SliderFloat("BandLightAlpha", &p.bandLightAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("BandLightGlow", &p.bandLightGlow, 0.0f, 5.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("RimLines")) {
		Tune::Checkbox("RimEnabled", &p.rimEnabled);
		Tune::Checkbox("WallTop", &p.rimWallTop);
		Tune::Checkbox("CeilingEdge", &p.rimCeilingEdge);
		Tune::Checkbox("BevelEdges", &p.rimBevel);
		Tune::Checkbox("FloorRampTop", &p.rimFloorRampTop);
		Tune::SliderFloat("RimWidth (m)", &p.rimWidth, 0.01f, 0.6f);
		Tune::SliderFloat("RimMinPx", &p.rimMinPx, 0.5f, 6.0f);
		Tune::ColorEdit3("RimColor", p.rimColor);
		Tune::SliderFloat("RimAlpha", &p.rimAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("RimGlow", &p.rimGlow, 0.0f, 5.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("Beams")) {
		Tune::Checkbox("BeamsEnabled", &p.beamsEnabled);
		Tune::SliderFloat("BeamSpacing (m)", &p.beamSpacing, 6.0f, 60.0f);
		Tune::SliderFloat("BeamGap (m above ceiling)", &p.beamGap, 2.5f, 15.0f);
		Tune::SliderFloat("BeamHeight (m)", &p.beamHeight, 0.2f, 4.0f);
		Tune::SliderFloat("BeamWidth (m)", &p.beamWidth, 0.2f, 4.0f);
		Tune::ColorEdit3("BeamColor", p.beamColor);
		Tune::Checkbox("BeamLightsEnabled", &p.beamLightsEnabled);
		Tune::ColorEdit3("BeamLightColor", p.beamLightColor);
		Tune::SliderFloat("BeamLightIntensity", &p.beamLightIntensity, 0.0f, 4.0f);
		Tune::SliderFloat("BeamLightHalfLength (m)", &p.beamLightHalfLength, 1.0f, 45.0f);
		Tune::SliderFloat("BeamLightAlpha", &p.beamLightAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("BeamLightGlow", &p.beamLightGlow, 0.0f, 5.0f);
		Tune::TreePop();
	}

	Tune::SliderFloat("StructureAmbient", &p.ambient, 0.0f, 5.0f);
}
