#pragma once
//==============================================================================
// SpectateHud.h
//
//   観戦(VS ボットの観戦。ボットだけの試合)のときだけ出る HUD。見た目だけで、ゲームの状態は読み書きしない(値は HudSnapshot)。
//     ・左上: 「SPECTATING」の札(オレンジの丸の印+間隔を広げた白い英字。暗い紺の地に明るい青の縁の斜めの札)。
//     ・下の中央(2026-12-15、観戦カメラの作り直しの段階3。本家の観戦の帯の形): 横一列の札。並び=青のボット(番号順)→ オレンジのボット →
//       ディレクター → オートカム(操作の並びと同じ)。ボットは名札と同じ名前(「ボット N」)をチームの色(青・オレンジ)の札で、
//       ディレクターとオートカムは灰色の札に「ディレクター」「オートカム」。選んでいる札は白い地に暗い文字。
//       帯の上にカメラの印と、選んでいるものの名前。キーの表記は直前に入力した機械に合わせる(キーボード=札の下にその札の数字キー、
//       コントローラー=帯の左の端に LB・右の端に RB。Xbox の表記)。
//     以前の下の中央の札(FOLLOWING ボット N / BALL CAM)・← →・「ボールを見る / ボットを追う」の案内は、この帯に置き換えた。
//   内容の決定は hud/SpectateHudText(純粋関数)。観戦でないときは何も描かない。切り替えは1コマで替わる(カメラのカットと同じ)。
//   寸法と色は ui/UiTheme.h の kSpect*・kSpectBand*(保存しない。Hud.ini に項目は無い)。Layer::Background で描くので、ポーズの暗転(前面)の下に暗く透ける。
//   日本語の文字列を持つので、Game.vcxproj でファイル単位の /execution-charset:utf-8(PCHなし・ForcedInclude空)を付けている。
//==============================================================================
#include "../../system/CommonTypes.h"
#include "../IHudElement.h"
#include "../SpectateHudText.h"

class SpectateHud : public IHudElement {
public:
	const char* Name() const override { return "spectate"; }
	void Update(float deltaSeconds, const HudSnapshot& snapshot) override;
	void Draw() override;
	void Reset() override;

private:
	void DrawBand() const;

	SpectateHudText::Content m_content;
};