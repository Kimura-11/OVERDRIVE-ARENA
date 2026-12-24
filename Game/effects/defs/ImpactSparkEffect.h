#pragma once
//==============================================================================
// ImpactSparkEffect.h
//
//   ぶつかった瞬間の火花(見た目だけ)。出来事で一度だけ始まって、約0.2秒以内に自分で終わる型(IEffect)。
//   定義は2つ(見た目は同じ):
//     CarImpactSparkDef() ... CarImpact(車↔壁・床・天井・他の車)で始まる。
//     BallHitSparkDef()   ... BallHit(車↔ボール)で、BallSparkEnabled が真かつ強さが BallSparkMinStrength 以上のときだけ始まる。
//   「面に沿った平たい光」と「細い火花の筋」でできている:
//     光 ... 接触面(event.normal)に寝かせた1枚の板(assets/effect/circle_05.png、加算)。長軸は面に沿った相対速度の向き
//            (無ければ面の中の水平方向)。最初のコマから見え、黄色→橙→赤に変わりながら小さくなって約0.15秒で消える。
//            板は ParticleRenderer の「面に寝かせる板」(ParticleInstance::normal)で描く。
//     筋 ... 細い黄色の板(assets/effect/trace_01.png、加算)を強さに応じて5〜10粒。面から離れる向きと面に沿った速度の向きに偏らせ、
//            重力で落ちる。
//   粒子は壁・天井を通り抜ける(ブーストの粒子と同じ)。乱数はこの演出専用(出来事の通し番号が種)でゲームの乱数には触れない。
//   調整値は ImpactSparkParams(Effect グループ)。始まる時点の値を写して使う。
//   ゲームの状態は読み書きしない。生成と更新は描画側の実時間dtで行うので、ヘッドレスでは何も作られない。
//==============================================================================
#include "../EffectRegistry.h"

const EffectDef& CarImpactSparkDef();
const EffectDef& BallHitSparkDef();
