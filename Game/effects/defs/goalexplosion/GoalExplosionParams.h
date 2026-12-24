#pragma once
//==============================================================================
// GoalExplosionParams.h
//
//   ゴール爆発(10種類。2026-11-25)の調整項目(Tune::。Effect グループ = settings/Effect.ini のツリー GoalExplosion)。
//   ・種類の選び方と強さの式は gameplay/GoalExplosionStyle(同じツリーの先頭に並ぶ)。
//   ・発光の強さは effects/defs/GlowParams(ツリー Glow の GoalExp*Glow)、ソフトパーティクルの幅は SoftParticleParams(GoalExp*Width)。
//   ・ここには画面フラッシュの倍率と、種類ごとの主な倍率だけを置く(個々の数値は GoalExplosionRecipes.cpp の表。全部をスライダーにしない)。
//   ラベル(=保存キー)は英数字だけ(文字コードの3設定は不要)。ラベルは後から変えないこと。
//==============================================================================
#include "../../../gameplay/GoalExplosionStyle.h"

struct GoalExplosionTypeTune {
	float countScale = 1.0f;	// 粒子の個数の倍率(強さ I と掛け合わせる)
	float sizeScale = 1.0f;		// 時間の層(閃光・リング・床の光・柱)の大きさの倍率
	float glowScale = 1.0f;		// この種類の発光の強さの倍率(ツリー Glow の値に掛ける)
	float flashStrength = 0.55f;	// 画面フラッシュの強さ(仕様の値。全体の FlashScale を掛ける)
};

struct GoalExplosionParams {
	// 画面フラッシュの倍率(0〜1)。光過敏への配慮で既定は0.6(仕様の0.55〜0.7に掛けるので、既定では最大約0.42)。Release では変えられないので安全側。
	float flashScale = 0.6f;
	// ニアフェード(段階7b): 「半径÷カメラからの距離」(画面を覆う割合)の、薄くし始める値と消える値(光の玉・煙の値。閃光・床の光は定数の倍率を掛ける)。
	float nearFadeStart = 0.25f;
	float nearFadeEnd = 0.5f;
	GoalExplosionTypeTune types[GoalExplosionStyle::Count];
	// GOAL文字のばね(2026-12-07。ツリー Letters の SpringStrength・SpringDamping・SpringStartTime (s))。演出を作るときに写す(GoalExp::LetterSpring)。
	// 既定 100・17・0.3(以前の値 40・9 は項目を動かせば戻せる)。
	float letterSpringK = 100.0f;
	float letterSpringC = 17.0f;
	float letterSpringStart = 0.3f;
	// GOAL文字の点の大きさの倍率(2026-12-07。ツリー Letters の DotSize)。点の半幅 = 0.14m × DotSize × SizeScale。文字の並び(位置・幅)には掛けない。
	// 既定2.0(半幅0.28m。遠くから升目の4粒が1つの光の玉に見える大きさ)。SizeScale の既定と、SizeScale が掛かる閃光・床のリング・ゴール枠の光は変えない。
	float letterDotSize = 2.0f;

	GoalExplosionParams();
	static GoalExplosionParams& Get();
};

// ツリー GoalExplosion(種類・強さの式・フラッシュ・種類ごとの倍率)。Effect グループの UI 関数から呼ぶ。
void DrawGoalExplosionTuningUI();
