#pragma once
//==============================================================================
// NameTagHud.h
//
//   車の上の名札(⑦の B。2026-11-24)。ボット戦の試合中(プレイ・観戦・リプレイ)に、車の少し上へ、チームの色の小さな斜めの札と名前を出す。
//   見た目だけで、ゲームの状態は読み書きしない(値は HudSnapshot の nameTagCars とカメラの行列)。どの車に出すか・位置・大きさ・濃さは
//   hud/NameTagText(純粋関数)が決め、ここは描くだけ(札の矩形・名札の奥行きも純粋関数の値。ここは画面の座標の変換と名前の幅を渡す。手前のものに重なる部分を欠けさせるのは Hud2D::BeginDepthOcclusion)。名前は hud/HudNames(「あなた」「ボット N」。メンバー表・リザルトと同じ規則)。
//   [描画先] Hud2D の背景レイヤー。HudRegistry で最初に登録するので、スコアボード・ブースト・観戦の札・リプレイの表示(暗転を含む)・カウントダウンの下になる
//   (リプレイの暗転に覆われる)。GOAL! の文字(前面)とポーズの暗転(前面)はさらに上。
//   寸法と色は ui/UiTheme.h の kNameTag*(保存しない)。日本語の文字列は持たない。
//==============================================================================
#include "../IHudElement.h"
#include "../NameTagText.h"

class NameTagHud : public IHudElement {
public:
	const char* Name() const override { return "name_tags"; }
	void Update(float deltaSeconds, const HudSnapshot& snapshot) override;
	void Draw() override;
	// 入場時のリセット: 前回の表示を捨てる(次の Update まで描かない)。
	void Reset() override;

private:
	NameTagText::Content m_content;
};
