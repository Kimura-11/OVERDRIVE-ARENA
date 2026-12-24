#pragma once
//==============================================================================
// BoostEffectParams.h
//
//   ブーストのエフェクト(effects/defs/BoostEffect)の調整値。保存グループ「Effect」(settings/Effect.ini)の
//   ブースト部分で、ImGui(Tune::)の調整項目は DrawBoostEffectTuningUI()。
//   演出の本体(BoostEffect)は EffectSystem が作って持つが、EffectSystem はヘッドレスでは作られない。
//   一方、設定の保存・読み込み(Effect グループ)はヘッドレスでも動くので、調整値はここに静的に1つだけ持つ
//   (演出の本体の有無に関係なく、いつでも読み書きできる)。
//==============================================================================

struct BoostEffectParams {
	bool enabled = true;
	bool drawBeforeGlass = false;	// false=ガラスの後(B)、true=ガラスの前(A)
	bool profile = false;			// 計測(CPU時間・GPUタイムスタンプ)

	bool smokeEnabled = true;
	float smokeRate = 45.0f;		// 個/秒(1台)
	float smokeLife = 0.9f;
	float smokeSize0 = 0.30f;
	float smokeSize1 = 1.0f;
	float smokeAlpha = 1.0f;
	float smokeTexMix = 0.0f;		// 画像の明暗(RGB)を混ぜる割合。0=形(アルファ)だけ、1=画像のRGBをそのまま
	float smokeAlphaScale = 4.0f;	// 最終アルファへの倍率(1より上で濃く。結果は1で頭打ち)
	float smokeSpeed = 1.5f;		// 排気口から後ろへの初速
	float smokeSpread = 0.5f;
	float smokeRise = 0.6f;
	float smokeInherit = 0.3f;		// 車の速度を引き継ぐ割合
	float smokeColor0[3] = { 1.0f, 150.0f / 255.0f, 50.0f / 255.0f };
	float smokeColor1[3] = { 1.0f, 150.0f / 255.0f, 50.0f / 255.0f };

	bool sparkEnabled = true;
	float sparkRate = 70.0f;
	float sparkLife = 0.35f;
	float sparkSize = 0.09f;
	float sparkAlpha = 1.0f;
	float sparkSpeed = 9.0f;
	float sparkSpread = 2.5f;
	float sparkGravity = -4.0f;
	float sparkInherit = 0.5f;
	float sparkColor0[3] = { 1.00f, 0.85f, 0.50f };
	float sparkColor1[3] = { 1.00f, 0.35f, 0.05f };

	// 超音速の筋(開始速度はCarの値。ここには持たない)
	bool streakEnabled = true;
	float streakRate = 24.0f;		// 本/秒(片側。強さを掛ける)
	float streakLength = 1.8f;		// 全長[m]
	float streakLife = 0.30f;
	float streakWidth = 0.12f;		// 板の幅[m](素材のにじみを含む)
	float streakAlpha = 0.8f;
	float streakColor0[3] = { 0.85f, 0.95f, 1.00f };
	float streakColor1[3] = { 0.60f, 0.80f, 1.00f };
	float streakFadeIn = 0.15f;		// 強さが0→1になる時間[s]
	float streakFadeOut = 0.40f;	// 強さが1→0になる時間[s]
	float streakHysteresis = 1.0f;	// OFFの速さ=開始-この値[m/s](本家の維持の下限と同じ幅)

	// 静的に1つだけ(プロセスの間ずっと残る)。
	static BoostEffectParams& Get();
};

// ImGui(Tune::)の調整項目。Draw/Collect/Applyの3通りに使い回す(system/TuningStore.h)。
void DrawBoostEffectTuningUI();
