#pragma once
//==============================================================================
// KickoffCountdownHud.h
//
//   キックオフのカウントダウン(⑦。2026-11-24)。画面の中央より少し上に、金属調の大きな「3・2・1」と、最後に短い「GO!」を出す。
//   見た目だけで、ゲームの状態は読み書きしない(値は HudSnapshot の kickoffActive・kickoffRemaining・kickoffGoAge)。
//   内容(文字・大きさ・不透明度)は hud/KickoffCountdownText(純粋関数)が決め、ここは Ui::DrawHeading(Metal)で描くだけ。
//   以前の ImGui の仮の数字(ArenaScene の KickoffCountdownHUD)を置き換えた。
//   [描画先] Hud2D の背景レイヤー(ポーズの暗転の下に暗く透ける)。HudRegistry で最後に登録して、ほかの HUD より上に描く。
//   寸法と色は ui/UiTheme.h の kKickoff*(保存しない。Hud.ini の項目は増やしていない)。日本語の文字列は持たない。
//==============================================================================
#include "../IHudElement.h"
#include "../KickoffCountdownText.h"

class KickoffCountdownHud : public IHudElement {
public:
	const char* Name() const override { return "kickoff_countdown"; }
	void Update(float deltaSeconds, const HudSnapshot& snapshot) override;
	void Draw() override;
	// 入場時のリセット: 前回の表示を捨てる(次の Update まで描かない)。
	void Reset() override;

private:
	KickoffCountdownText::Content m_content;
};
