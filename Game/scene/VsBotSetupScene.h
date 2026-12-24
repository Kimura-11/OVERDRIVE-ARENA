#pragma once
//==============================================================================
// VsBotSetupScene.h
//
//   VS ボット設定の画面。セレクトの「VS ボット」で開く(試合へ直接は入らない)。Game/menu/ のメニュー(ScreenMenu。配置は Style::SetupList)で、
//   チーム人数(1v1 / 2v2 / 3v3)、モード(プレイ / 観戦)、試合開始を選ぶ。どちらも Choice 項目で、今は 1v1 とプレイだけ選べる(他は choiceEnabled で灰色)。
//     ・試合開始: GameModeState(GameMode.h)へ VsBot・チーム人数・遊び方を記録して ArenaScene へ(今は今までと同じ 1v1 のボット戦)。
//     ・キャンセル(B / Esc): セレクトへ戻る。セレクトのカーソルは「VS ボット」(SelectScene::RememberCursor)。
//   画面の右側(メンバー表の場所)は空けてある(段階2)。モードの選択肢は今は横並びの Choice で、デザインの縦に並ぶ大きなボタンへは段階2で直す予定。
//
//   シーン遷移: SelectScene → VsBotSetupScene → ArenaScene。
//==============================================================================
#include "../system/IScene.h"
#include "../menu/IMenuScene.h"

class VsBotSetupScene : public IScene, public Menu::IMenuScene {
public:
	void init() override;
	void update(uint64_t deltaMicroseconds) override;
	void draw(uint64_t deltaMicroseconds) override;
	void dispose() override;

	Menu::ScreenMenu& GetScreenMenu() override { return m_menu; }
	const char* GetScreenName() const override { return "vsbot_setup"; }

	void DrawBackground() const;	// 左右の暗転とメンバー表(メニューの背景として、ボタンより先に描く)

	// (2026-12-16、⑧ H)VS ボットの試合を「試合をやめる」でやめたときの戻り先。やめた試合の人数(1〜3)とモード(観戦なら真)を覚え、
	// 次の init でカーソルを「試合開始」に置いて、入るときのフェード(E)と画面名 VS BOT つきで VS ボット設定へ入る(F の寄りは使わない)。
	static void ReturnFromMatch(int teamSize, bool spectate);

private:
	Menu::ScreenMenu m_menu;
	int m_teamIndex = 0;	// 0=1v1、1=2v2、2=3v3(今は0だけ選べる)
	int m_modeIndex = 0;	// 0=プレイ、1=観戦(今は0だけ選べる)
};
