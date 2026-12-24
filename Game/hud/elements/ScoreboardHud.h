#pragma once
//==============================================================================
// ScoreboardHud.h
//
//   スコアボード(試合中の画面の上の中央)。見た目だけ。値は HudSnapshot で受け取り、文字は hud/ScoreboardText(純粋関数)が作り、Hud2D で描く。
//
//   [見た目] 左に青のスコアの面(左の辺が斜め)、中央に暗い紺の時間の面、右にオレンジのスコアの面(右の辺が斜め)。全体で約530x92px、上端から約25px。
//     下に台形の札(約300x30px)とモード名(VS BOT / TRAINING。間隔を広げた小さな文字)。
//     左上の凡例(YOU / BOT。VS ボットだけ)。数字と英語は Russo One(日本語は使わない)。
//   [数字の置き方] Russo One の数字は等幅とは限らないので、桁ごとに「0〜9の最大幅」の固定の枠に中央揃えで置く。
//     得点は面の中央に枠を並べる。時間はコロンの位置を固定し、分は左へ、秒は右へ枠を並べる(分が1桁↔2桁、秒が変わっても、コロンと秒の位置は動かない)。
//   [動き] アニメーションは付けない(値が変わったら、その場で文字が替わるだけ)。
//   [描画先] Hud2D の背景レイヤー(ブーストメーターと同じ。ポーズの暗転・GOAL! の文字は前面なので、その下/上になる)。
//   寸法と色は ui/UiTheme.h の kScoreboard* / kLegend*(Tune には入れない。Hud.ini は変えない)。
//==============================================================================
#include "../IHudElement.h"
#include "../ScoreboardText.h"

class ScoreboardHud : public IHudElement {
public:
	const char* Name() const override { return "scoreboard"; }
	void Update(float deltaSeconds, const HudSnapshot& snapshot) override;
	void Draw() override;
	// 入場時のリセット: 前回の表示を捨てる(次の Update まで描かない)。
	void Reset() override;

private:
	Scoreboard::Text m_text;
	bool m_valid = false;
};
