#pragma once
//==============================================================================
// ProbeEffect.h
//
//   見た目の無い、動作確認用の演出。EffectSystem の取り出し・取り消し・上限を調べるためだけにある
//   (Debugビルドだけ登録する。EffectRegistry.cpp)。段階2cで本物の演出が入っても、検証用に残してよい。
//
//     ProbeGoalDef : GoalScored で始まり3秒。キックオフの開始で止まる。
//     ProbeHitDef  : BallHit で始まり0.5秒。
//     ProbeLongDef : MatchEnd で始まり10秒。キックオフでは止まらない(MatchStart/MatchResetだけで止まる)。上限の検証用。
//                    (段階2b-3までは CarJump だった。本物のジャンプ演出が CarJump で始まるようになり、上限の数え方に混ざるため、
//                     本物の演出が反応しない MatchEnd に変えた。)
//==============================================================================
#include "../EffectRegistry.h"

const EffectDef& ProbeGoalDef();
const EffectDef& ProbeHitDef();
const EffectDef& ProbeLongDef();
