#pragma once
//==============================================================================
// SoftParticleParams.h
//
//   Per-effect soft particle widths [m] (0 = off). Part of the saved group "Effect" (settings/Effect.ini). The tuning UI is
//   DrawSoftParticleTuningUI() (tree "SoftParticle"; the labels are the save keys, so do not rename them). Kept in a static
//   struct (like JumpEffectParams) because the settings must be saveable / loadable in headless mode too, where no effect exists.
//
//   Flat quads lying on a surface (jump ring, impact flash) and the impact-spark streaks have NO item on purpose: they start on the
//   surface they would be softened against, so any width would hide them.
//   The ON/OFF and "sample 0 only" comparison switches live in Fx::SoftParticleSwitches (system/ParticleRenderer.h) and are not saved.
//==============================================================================

struct SoftParticleParams {
	float boostSmoke = 0.4f;	// boost smoke (billboards)
	float boostSpark = 0.0f;	// boost sparks (tiny, softening would only hide them on the floor)
	float boostStreak = 0.0f;	// supersonic streaks (start near the ground beside the rear wheels)
	float jumpDust = 0.3f;		// ground jump dust
	float jumpAirPuff = 0.2f;	// air jump / flip smoke
	float goalExpOrb = 0.5f;	// goal explosion (10 kinds, 2026-11-25): light orbs. Sparks, embers, debris, rings, floor layers, pillar and lines are always 0
	float goalExpSmoke = 0.6f;	// goal explosion: smoke / cold smoke / dust (alpha blended)

	static SoftParticleParams& Get();
};

void DrawSoftParticleTuningUI();
