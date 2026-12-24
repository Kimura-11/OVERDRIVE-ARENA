#pragma once
//==============================================================================
// GoalExplosionSelectScene.h
//
//   ゴール爆発の種類を選ぶ画面(2026-11-26)。セレクトの「ゴール爆発」(項目3)で開く。
//   左に種類の一覧(10種類+ランダム。Game/menu/ のメニュー、配置は Style::KindList)、右側の背景(MenuStage の画面 GoalExplosion)でプレビュー。
//     ・カーソルを動かす: プレビューだけ(GoalExplosionPreview。カーソルが0.25秒止まったら自動で再生、終わったら1.0秒あけて繰り返す)。
//     ・A(決定・クリック): その種類にする(GoalExplosionStyle の設定へ入れ、settings/Effect.ini の1行だけを書く=GoalExplosionPrefs)。
//       画面には残る(カーソルもプレビューもそのまま)。決めた種類は青の地(isChosen)。
//     ・B(戻る): プレビューを止め、セレクトへ戻る(カーソルは「ゴール爆発」)。最後に A で決めた種類が残る。
//   画面フラッシュはメニューの文字より先(下)に描く。右上に「再生中:○○」(ランダムは「ランダム → ○○」)。
//
//   シーン遷移: SelectScene → GoalExplosionSelectScene → SelectScene。
//==============================================================================
#include "../system/IScene.h"
#include "../menu/IMenuScene.h"
#include "../gameplay/GoalExplosionPreview.h"

class GoalExplosionSelectScene : public IScene, public Menu::IMenuScene {
public:
	void init() override;
	void update(uint64_t deltaMicroseconds) override;
	void draw(uint64_t deltaMicroseconds) override;
	void dispose() override;

	Menu::ScreenMenu& GetScreenMenu() override { return m_menu; }
	const char* GetScreenName() const override { return "goalexp_select"; }

	// プレビューを止める(画面を出るとき。RPC の GOTO_SCENE で出るときも呼ぶ)。
	void StopPreview() { m_preview.Stop(); }

	// 検証用(RPC GET_GOALEXP_PREVIEW / SET_GOALEXP_PREVIEW)。
	GoalExplosionPreview& Preview() { return m_preview; }
	int CursorSetting() const { return m_cursorSetting; }	// 今のカーソルの種類(0〜9、10=ランダム。-1=まだ無い)

private:
	void DrawBackground() const;	// 左の暗転と、右上の「再生中」(メニューの背景として、ボタンより先に描く)
	void Leave();

	Menu::ScreenMenu m_menu;
	GoalExplosionPreview m_preview;
	int m_cursorSetting = -1;
};
