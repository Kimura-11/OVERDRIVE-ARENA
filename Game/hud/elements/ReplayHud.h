#pragma once
//==============================================================================
// ReplayHud.h
//
//   リプレイ中の画面(⑦の A。2026-11-24)。見た目だけで、ゲームの状態は読み書きしない(値は HudSnapshot)。
//     ・画面の下の暗さ(下から上へ薄くなる縦のグラデーション。16:9以外の画面でも左右の端まで。Hud2D::ScreenRectVirtual)
//     ・左下: 赤い点と「REPLAY」の斜めの札(観戦の SPECTATING の札と同じ形)
//     ・下の中央: 小さな見出し「SCORED BY」、得点者の札(チームの色の斜めの札に名前。オウンゴール・得点者なしは得点したチームの名前)、
//       その下に時計のアイコン+ゴールの時刻、ボールのアイコン+ゴールのときのボールの速さ(KM/H)
//     ・右下: A のキーアイコンと「スキップ」(Ui::DrawKeyHint。Xbox の表記だけ)
//     ・暗転: 画面全体を黒で覆う(リプレイの前後。濃さは hud/ReplayHudText の Fade)。リプレイの表示の上に描き、カウントダウン(HudRegistry で後に登録)はさらにその上。
//   内容は hud/ReplayHudText(純粋関数)が決め、ここは描くだけ。HUD は状態を持たない(暗転も値から計算するので、ポーズ中は止まる)。
//   日本語の文字列は持たない(名前・文言は hud/HudNames)。寸法と色は ui/UiTheme.h の kReplay*(保存しない)。
//   [描画先] Hud2D の背景レイヤー(ポーズの暗転(前面)の下になる)。リプレイ中に隠す要素(スコアボード・ブースト・観戦の札)は hud/HudVisibility。
//==============================================================================
#include "../IHudElement.h"
#include "../ReplayHudText.h"

class ReplayHud : public IHudElement {
public:
	const char* Name() const override { return "replay"; }
	void Update(float deltaSeconds, const HudSnapshot& snapshot) override;
	void Draw() override;
	// 入場時のリセット: 前回の表示を捨てる(次の Update まで描かない)。
	void Reset() override;

private:
	ReplayHudText::Content m_content;
};
