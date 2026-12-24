#pragma once
//==============================================================================
// GoalExplosionEffect.h
//
//   ゴール爆発(10種類。2026-11-25)の演出。今の「最小のゴール演出」の粒子の爆発(GoalBurstEffect)を置き換えた。
//   ・GoalScored(本物のゴール・Debug の再生ボタン・FX_EMIT)と ReplayGoalBurst(リプレイの爆発)の2つで始まる(定義が2つ、中身は同じ)。
//   ・種類は出来事の variant(-1 は炎)、強さはボールの速さ(strength)、形の乱数は seed(0 なら通し番号)。サウンドも同じ出来事を読む。
//   ・動きは GoalExplosionCore(GPU を使わない)。この演出は、それを描画部品(Fx::ParticleRenderer。上限2048)で描き、
//     画面フラッシュを Hud2D の加算の塗りで前面の層に描く(GOAL! の文字より先。登録の順番で決まる)。
//   ・優先度10、キックオフで止まる。リプレイありではリプレイの開始で全演出が止まる(⑧の StartReplay)。
//==============================================================================
#include "../../EffectRegistry.h"

const EffectDef& GoalExplosionDef();			// GoalScored
const EffectDef& GoalExplosionReplayDef();		// ReplayGoalBurst

// 検証用(GET_STATE の fx_goalexp_*)。描画側で演出が作られたときだけ増える(ヘッドレスは0のまま)。
struct GoalExplosionStats {
	uint32_t spawned = 0;		// 始めた数(本物・リプレイの合計)
	uint32_t spawnedReplay = 0;	// うちリプレイの爆発
	int alive = 0;				// 今動いている数
	int lastVariant = -1;		// 直近に始めた種類
	int lastTeam = -1;
	float lastIntensity = 0.0f;
	uint32_t lastSeed = 0;
	// 直近に Update した爆発の時計と画面フラッシュ(検証用。音とのずれの確認に使う): 演出の経過[秒]・フラッシュの時計[秒]・フラッシュの明るさ
	float lastAge = 0.0f;
	float lastFlashAge = 0.0f;
	float lastFlash = 0.0f;
	uint32_t updates = 0;
	uint32_t chunkedDraws = 0;	// 上限2048を超えたまとまりを分けて描いた回数(2026-11-26。既定では0のまま)
	uint32_t nearDrawn = 0;		// ニアフェードで薄くして描いた粒の累計(段階7b。発光の2回目の描画からは外した粒)
	uint32_t nearCulled = 0;	// ニアフェードで消えて描かなかった粒の累計(段階7b)
};
GoalExplosionStats PeekGoalExplosionStats();
