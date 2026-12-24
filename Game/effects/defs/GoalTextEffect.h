#pragma once
//==============================================================================
// GoalTextEffect.h
//
//   ゴール演出の2D部分: 「GOAL!」の文字と、軽い画面フラッシュ。GoalScored で始まる。
//   文字はHud2D(Russo One)で、白の上下グラデーション+得点した側の色の縁取り+斜体。ポップイン(拡大しながら
//   現れて少し行き過ぎて戻る)→保持→フェードアウト。画面フラッシュは文字の後ろ(同じ前面の描画先で先に描く)。
//   全体は約1.45秒で、ゲームのゴール演出の待ち(GoalEffect: 1.5秒)の中に収まる。
//   キックオフの開始・試合のリセットで止まる(待ちの時間とずれても、次の場面に残らない)。
//   得点した側(event.team): 0=ホーム→青、1=アウェイ→オレンジ(それ以外は青)。
//==============================================================================
#include "../EffectRegistry.h"

const EffectDef& GoalTextDef();

// GOAL! の文字の時間割(純粋な関数。描画と検証用の RPC GOAL_TEXT_CALC が同じものを使う。2026-12-07)。
// variant はゴールの出来事の種類(GoalExplosionStyle)。いつもは 0.3秒で出て 1.05〜1.45秒で消える。
// GoalExplosionStyle::GoalTextEndSeconds が正の種類(GOAL文字=0.9秒)は、その時刻に消え終わるよう、フェードを0.35秒前から始める。
struct GoalTextFrame {
	float alpha = 0.0f;		// 不透明度(0〜1)
	float scale = 1.0f;		// 大きさの倍率
	float rise = 0.0f;		// 上へ流れる量[仮想px]
	bool finished = false;	// 消え終わった(演出を終える)
	float duration = 0.0f;	// 消え終わる時刻[s]
	float fadeStart = 0.0f;	// フェードを始める時刻[s]
};
GoalTextFrame GoalTextAt(int variant, float age);
