#include "GoalExplosionParams.h"
#include "../../../system/TuningStore.h"

GoalExplosionParams::GoalExplosionParams()
{
	// 種類ごとの画面フラッシュの強さ(仕様の0秒の値。複数回光る種類の2回目以降は種類のデータ側で持つ)。
	types[GoalExplosionStyle::Fire].flashStrength = 0.55f;
	types[GoalExplosionStyle::Ice].flashStrength = 0.6f;
	types[GoalExplosionStyle::Lightning].flashStrength = 0.7f;
	types[GoalExplosionStyle::Fireworks].flashStrength = 0.15f;
	types[GoalExplosionStyle::Letters].flashStrength = 0.3f;	// GOAL文字(2026-12-07。以前の4番は銀河0.4): 0秒0.3。1.0秒0.25・2.2秒0.4 はこれに比例
	types[GoalExplosionStyle::Meteor].flashStrength = 0.35f;
	types[GoalExplosionStyle::Tornado].flashStrength = 0.3f;
	types[GoalExplosionStyle::Cyber].flashStrength = 0.5f;
	types[GoalExplosionStyle::Beat].flashStrength = 0.18f;
	types[GoalExplosionStyle::Aurora].flashStrength = 0.35f;
}

GoalExplosionParams& GoalExplosionParams::Get()
{
	static GoalExplosionParams instance;
	return instance;
}

namespace {
	// letters: GOAL文字のツリーだけ、ばねの3項目を足す(2026-12-07。保存キー Letters/SpringStrength など。ラベルは変えないこと)。
	void DrawTypeTree(const char* tree, GoalExplosionTypeTune& t, GoalExplosionParams* letters = nullptr)
	{
		if (Tune::TreeNode(tree)) {
			Tune::SliderFloat("CountScale", &t.countScale, 0.0f, 3.0f);
			Tune::SliderFloat("SizeScale", &t.sizeScale, 0.2f, 3.0f);
			Tune::SliderFloat("GlowScale", &t.glowScale, 0.0f, 5.0f);
			Tune::SliderFloat("FlashStrength", &t.flashStrength, 0.0f, 1.0f);
			if (letters) {
				// 加速度 = (目標 − 位置)×強さ − 速度×減衰。減衰が 2√強さ 以上だと行き過ぎずに近づく(式は3つの場合とも解ける)。
				Tune::SliderFloat("SpringStrength", &letters->letterSpringK, 10.0f, 300.0f);
				Tune::SliderFloat("SpringDamping", &letters->letterSpringC, 1.0f, 40.0f);
				Tune::SliderFloat("SpringStartTime (s)", &letters->letterSpringStart, 0.0f, 0.8f);
				Tune::TextDisabled("Spring: default 100 / 17 / 0.3 (before: 40 / 9). Applied to the next explosion.");
				// 点の半幅 = 0.14m × DotSize × SizeScale(文字の並びは変わらない)。
				Tune::SliderFloat("DotSize", &letters->letterDotSize, 0.5f, 3.0f);
				Tune::TextDisabled("Dot half width = 0.14 m x DotSize x SizeScale (default 2.0; 1.0 = the first size).");
			}
			Tune::TreePop();
		}
	}
}

void DrawGoalExplosionTuningUI()
{
	GoalExplosionParams& p = GoalExplosionParams::Get();
	if (Tune::TreeNode("GoalExplosion")) {
		GoalExplosionStyle::DrawSettingItems();
		Tune::SliderFloat("FlashScale(0-1)", &p.flashScale, 0.0f, 1.0f);
		Tune::TextDisabled("Screen flash: at most 3 per second (fixed). Glow: tree Glow (GoalExp*Glow).");
		// 段階7b: ニアフェード(カメラの近くで画面を大きく覆う光の玉・煙・閃光・床の光を薄くし、消えたものは描かない。発光の2回目の描画からも外す)。
		Tune::SliderFloat("NearFadeStart(cover)", &p.nearFadeStart, 0.05f, 2.0f);
		Tune::SliderFloat("NearFadeEnd(cover)", &p.nearFadeEnd, 0.1f, 4.0f);
		Tune::TextDisabled("cover = radius / camera distance. Orb/smoke x1, flash x2 / x1.8, floor glow x2.8.");
		// 種類ごとのツリー。作り終えた種類だけ並べる(段階3: 炎、段階4: 氷・雷・花火)。
		DrawTypeTree("Fire", p.types[GoalExplosionStyle::Fire]);
		DrawTypeTree("Ice", p.types[GoalExplosionStyle::Ice]);
		DrawTypeTree("Lightning", p.types[GoalExplosionStyle::Lightning]);
		DrawTypeTree("Fireworks", p.types[GoalExplosionStyle::Fireworks]);
		DrawTypeTree("Letters", p.types[GoalExplosionStyle::Letters], &p);	// 2026-12-07(以前の4番は Galaxy。古い Galaxy/ のキーは読まれないだけ)
		DrawTypeTree("Meteor", p.types[GoalExplosionStyle::Meteor]);
		DrawTypeTree("Tornado", p.types[GoalExplosionStyle::Tornado]);
		DrawTypeTree("Cyber", p.types[GoalExplosionStyle::Cyber]);	// 段階6
		DrawTypeTree("Beat", p.types[GoalExplosionStyle::Beat]);
		DrawTypeTree("Aurora", p.types[GoalExplosionStyle::Aurora]);
		Tune::TreePop();
	}
}
