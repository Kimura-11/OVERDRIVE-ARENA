#pragma once
//==============================================================================
// GlowParams.h(2026-11-25、ブルーム)
//
//   各エフェクトの発光の強さ(Fx::BatchParams::glow に渡す値。0=光らない)。保存グループ「Effect」(settings/Effect.ini)のツリー「Glow」。
//   ラベル(=保存キー)は変えないこと。ヘッドレスでも保存・読み込みできるよう、SoftParticleParams と同じく静的な構造体で持つ。
//   ブルーム全体のオン・オフと強さ・広がりは RenderSettings(Render グループ)。
//
//   既定値は控えめ(Release には設定画面が無いため)。光らせるのは加算の小さな光だけで、煙・色の層・土ぼこりは光らせない。
//   goalExp* はゴール爆発(10種類。effects/defs/goalexplosion)用(2026-11-25に、最小のゴール演出の GoalLumpGlow・GoalSparkGlow を消して置き換えた)。
//   ゴール爆発は「既定のブルームでは効果がほぼ見えない」ことを受けて、ほかの演出より強めの値から始める(実機で決める)。
//==============================================================================

struct GlowParams {
	float boostSpark = 0.4f;	// ブーストの火花(加算)
	float boostStreak = 0.15f;	// 超音速の筋(加算。床の近くを通るので弱め)
	float impactCore = 0.5f;	// 衝突の火花の芯(加算)
	float impactStreak = 0.4f;	// 衝突の火花の筋(加算)
	float jumpRing = 0.2f;		// ジャンプの光の輪(加算。足元で目立ちすぎないよう弱め)
	float goalExpSpark = 1.0f;	// ゴール爆発: 火花・残り火・光る破片(加算)
	float goalExpOrb = 1.0f;	// ゴール爆発: 光の玉(加算)
	float goalExpCore = 1.2f;	// ゴール爆発: 中心の閃光(加算)
	float goalExpRing = 0.8f;	// ゴール爆発: 空中・床のリング(加算。細い板の並び)
	float goalExpPillar = 0.6f;	// ゴール爆発: 光の柱(加算。面積が大きく、発光の2回目の描画の重さに効く)
	float goalExpLine = 1.0f;	// ゴール爆発: 線(ゴール枠の発光・稲妻・グリッド・筋)
	float goalExpSheet = 0.6f;	// ゴール爆発: 面(氷の棘・音波の棒・オーロラの幕)

	static GlowParams& Get();
};

void DrawGlowTuningUI();
