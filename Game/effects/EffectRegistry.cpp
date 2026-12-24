#include "EffectRegistry.h"
#include "defs/BoostEffect.h"
#include "defs/goalexplosion/GoalExplosionEffect.h"
#include "defs/GoalTextEffect.h"
#include "defs/ImpactSparkEffect.h"
#include "defs/JumpEffect.h"
#include "defs/ProbeEffect.h"
#include "defs/SupersonicWindEffect.h"

// ここに演出定義を1行ずつ並べる。上から下の順に登録される。
void RegisterAllEffects(EffectRegistry& registry)
{
	// ゴール(GoalScored)の演出。ゴール爆発は3.6秒の作り(見せ場は3.1秒まで。ゴール演出の終わり=既定3.4秒で切られる)、GOAL! の文字は約1.45秒。
	registry.Add(GoalExplosionDef());		// ゴール爆発(10種類。3Dと加算の画面フラッシュ)。GoalScored。GOAL! より先に登録する(フラッシュを文字より先に描くため)
	registry.Add(GoalExplosionReplayDef());	// 同じ爆発をリプレイの中でもう一度(ReplayGoalBurst)
	registry.Add(GoalTextDef());	// 「GOAL!」の文字(2D)。画面フラッシュはゴール爆発の加算のフラッシュへ移した

	// ぶつかった瞬間の火花(見た目だけ)。面に沿った光と細い筋。一度だけ出て約0.2秒で終わる。
	registry.Add(CarImpactSparkDef());	// CarImpact(車↔壁・床・天井・他の車)
	registry.Add(BallHitSparkDef());	// BallHit(車↔ボール)。見た目は同じ(BallSparkEnabled / BallSparkMinStrength で絞る)

	// ジャンプの演出(見た目だけ)。一度だけ出て約0.6秒以内に終わる。
	registry.Add(CarJumpFxDef());		// CarJump(地上ジャンプ)。足元の橙の光の円盤と土ぼこり
	registry.Add(CarDoubleJumpFxDef());	// CarDoubleJump(方向入力なしの空中ジャンプ)。車の周りの小さな煙
	registry.Add(CarFlipFxDef());		// CarFlip(方向入力ありの空中ジャンプ)。同じ煙

	// 条件が続く間ずっと出る型(出来事では始まらず、リセット・キックオフでも止まらない)。
	registry.AddSustained(BoostEffectDef());	// ブースト中の煙・火花と、超音速の筋(3D)
	registry.AddSustained(SupersonicWindEffectDef());	// 超音速の風の線(カメラが見ている車が超音速の間だけ。2026-11-26)

#ifdef _DEBUG
	// 動作確認用の見た目の無い演出(取り出し・取り消し・上限の検証用)。Debugビルドだけ。
	registry.Add(ProbeGoalDef());
	registry.Add(ProbeHitDef());
	registry.Add(ProbeLongDef());
#endif
	(void)registry;
}
