#pragma once
//==============================================================================
// SelectScene.h
//
//   モード選択画面です。TitleSceneの後、ArenaScene(ゲーム本編)へ入る前に挟まる。Game/menu/ のメニュー(ScreenMenu)で、
//   トレーニング / VS ボット / 設定 / ゴール爆発 / ゲーム終了 を選ぶ(見た目は仮のHud2D)。
//     ・トレーニング、VS ボット: GameModeState(GameMode.h)へ選んだモードを記録してArenaSceneへ遷移する
//       (VS ボットは、VS ボット設定の画面ができるまでは今までどおり試合へ直接入る)。
//     ・設定: 設定の画面ができるまでは灰色で選べない。
//     ・ゲーム終了: 確認(キャンセル/終了する。初期カーソルはキャンセル)を経てアプリを終了する。
//
//   シーン遷移ループ: TitleScene → SelectScene → ArenaScene → ...
//==============================================================================
#include "../system/IScene.h"
#include "../menu/IMenuScene.h"

class SelectScene : public IScene, public Menu::IMenuScene {
public:
	static constexpr int kItemVsBot = 1;	// ルートの「VS ボット」の項目番号
	static constexpr int kItemGoalExplosion = 3;	// ルートの「ゴール爆発」の項目番号(2026-11-26。「設定」の次、「ゲーム終了」の前)
	// 次に SelectScene が開くとき、カーソルをこの項目に置く(1回だけ。VS ボット設定のキャンセルで使う。試合から戻るときは使わず先頭のまま)。
	static void RememberCursor(int item);
	// ほかの画面からセレクトへ戻る(2026-12-16、⑥の段階1=F。出口の4つ=VS ボット設定の戻る・ゴール爆発の種類を選ぶ画面の戻る・
	// リザルトの「セレクトに戻る」・試合からセレクト、が SetCurrentScene("SelectScene") の代わりに呼ぶ)。窓のある起動なら、Menu.ini を
	// まだ読んでいなければ読み、常駐の MenuStage の「戻るときの寄り」を始めてから切り替える。ヘッドレスは今までどおり切り替えるだけ。
	// RPC の GOTO_SCENE はここを通らない(今までのカット)。
	static void ReturnToSelect();
	// メニューの画面(VS ボット設定・ゴール爆発の種類を選ぶ画面・リザルト)へ本物の入口から入る(2026-12-16、⑥の段階2=E)。窓のある起動なら
	// 入るときのフェード(MenuStage::BeginScreenFade。stageScreen=MenuStage::Screen の番号)を始めてから SetCurrentScene(sceneName)。ヘッドレスは切り替えるだけ。
	static void EnterMenuScreen(const char* sceneName, int stageScreen);

	void init() override;
	void update(uint64_t deltaMicroseconds) override;
	void draw(uint64_t deltaMicroseconds) override;
	void dispose() override;

	Menu::ScreenMenu& GetScreenMenu() override { return m_menu; }
	const char* GetScreenName() const override { return "select"; }

private:
	Menu::ScreenMenu m_menu;
};
