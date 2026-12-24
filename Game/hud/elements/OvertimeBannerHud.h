#pragma once
//==============================================================================
// OvertimeBannerHud.h
//
//   オーバータイムの告知(⑦。2026-12-06)。オーバータイムの最初のキックオフのカウントダウンの間、数字の上に金属調の「OVERTIME」を出し、GO で消す。
//   見た目だけで、ゲームの状態は読み書きしない(値は HudSnapshot の matchOvertime・matchOvertimeSeconds・kickoff*)。
//   内容(大きさ・不透明度)は hud/OvertimeBannerText(純粋関数)が決め、ここは Ui::DrawHeading(Metal、縁取りと光彩は GO! と同じオレンジ)で描くだけ。
//   状態(タイマー)は持たない。音は鳴らさない(告知の音は⑥が出来事 OvertimeStart で作る)。
//   [描画先] Hud2D の背景レイヤー(ポーズの暗転の下に暗く透ける)。HudRegistry でカウントダウンの直前に登録(リプレイの後の暗転より上、数字より下)。
//   寸法は ui/UiTheme.h の kOvertimeBanner*(保存しない)。日本語の文字列は持たない。
//==============================================================================
#include "../IHudElement.h"
#include "../OvertimeBannerText.h"

class OvertimeBannerHud : public IHudElement {
public:
	const char* Name() const override { return "overtime_banner"; }
	void Update(float deltaSeconds, const HudSnapshot& snapshot) override;
	void Draw() override;
	// 入場時のリセット: 前回の表示を捨てる(次の Update まで描かない)。
	void Reset() override;

private:
	OvertimeBannerText::Content m_content;
};
