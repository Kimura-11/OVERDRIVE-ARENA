#pragma once
//==============================================================================
// JumpEffectParams.h
//
//   ジャンプの演出(JumpEffect)の調整値。保存グループ「Effect」(settings/Effect.ini)の一部で、ImGui(Tune::)の調整項目は
//   DrawJumpEffectTuningUI()(ツリー「ジャンプの演出」。ラベル=保存キーは最初に決めたら変えないこと)。
//   演出の本体は EffectSystem が作るが、EffectSystem はヘッドレスでは作られない一方、設定の保存・読み込みはヘッドレスでも動くので、
//   調整値はここに静的に1つだけ持つ(ImpactSparkParams と同じ)。
//==============================================================================

struct JumpEffectParams {
	bool enabled = true;

	// 地上ジャンプ(CarJump): 足元に面へ寝た橙の光の輪(円盤)と、茶色の土ぼこり。
	float ringSize = 3.0f;				// 光の直径[m](最大のとき)。追従カメラの低い視点では車体が足元の中心を隠すので、車幅の約3.6倍にした
	float ringLife = 0.15f;				// 光の寿命[s]
	float ringColor[3] = { 1.00f, 0.47f, 0.00f };	// 橙
	float ringStrength = 1.0f;			// 光の強さ(色の倍率。1を超えると白っぽくなる。透明度は1で頭打ち)
	int dustCount = 8;					// 土ぼこりの粒数
	float dustSize = 0.7f;				// 土ぼこり1粒の直径[m](消える直前の大きさ)
	float dustLife = 0.6f;				// 寿命[s]
	float dustColor[3] = { 0.45f, 0.33f, 0.22f };	// 茶
	float dustAlpha = 0.7f;				// 不透明度(最大)
	float dustRise = 0.5f;				// 面から離れる向きへ昇る速さ[m/s]
	float dustRadius = 0.5f;			// 出る位置の広がり(足元からの半径)[m]

	// 空中ジャンプ(CarDoubleJump)とフリップ(CarFlip): 車の周りに出る小さな煙の輪(橙→茶)。
	int airPuffCount = 5;				// 粒数
	float airPuffSize = 0.45f;			// 1粒の直径[m](消える直前の大きさ)
	float airPuffLife = 0.3f;			// 寿命[s]
	float airPuffColorA[3] = { 1.00f, 0.55f, 0.15f };	// 橙(出始め)
	float airPuffColorB[3] = { 0.45f, 0.33f, 0.22f };	// 茶(消える頃)

	// 静的に1つだけ(プロセスの間ずっと残る)。
	static JumpEffectParams& Get();
};

// ImGui(Tune::)の調整項目。Draw/Collect/Applyの3通りに使い回す(system/TuningStore.h)。
void DrawJumpEffectTuningUI();
