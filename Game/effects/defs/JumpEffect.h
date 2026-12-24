#pragma once
//==============================================================================
// JumpEffect.h
//
//   車のジャンプの演出(見た目だけ)。出来事で一度だけ始まって、約0.6秒以内に自分で終わる型(IEffect)。定義は3つ:
//     CarJumpFxDef()       ... CarJump(地上ジャンプ)。足元の面(車の上方向=event.normal の反対側)に寝た橙の光の円盤が一瞬広がって消え、
//                              茶色の土ぼこり(assets/effect/smoke_04・smoke_07、通常ブレンド)が足元から湧いてゆっくり昇る。壁・天井でも同じ(面は車の下側)。
//     CarDoubleJumpFxDef() ... CarDoubleJump(方向入力なしの空中ジャンプ)。車の周りに小さな煙(橙→茶)が数粒。
//     CarFlipFxDef()       ... CarFlip(方向入力ありの空中ジャンプ)。空中ジャンプと同じ。
//   光の円盤は ParticleRenderer の「面に寝かせる板」(ParticleInstance::normal)で描く(assets/effect/circle_05.png、加算)。
//   粒子は壁・天井を通り抜ける。乱数はこの演出専用(出来事の通し番号が種)でゲームの乱数には触れない。
//   調整値は JumpEffectParams(Effect グループ)。始まる時点の値を写して使う。
//   ゲームの状態は読み書きしない。生成と更新は描画側の実時間dtで行うので、ヘッドレスでは何も作られない。
//==============================================================================
#include "../EffectRegistry.h"

const EffectDef& CarJumpFxDef();
const EffectDef& CarDoubleJumpFxDef();
const EffectDef& CarFlipFxDef();
