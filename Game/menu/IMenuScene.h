#pragma once
//==============================================================================
// IMenuScene.h
//
//   メニュー(ScreenMenu)を持つシーンの共通の窓口。RPC(GET_MENU / SET_MENU)が、SceneManager を触らずに
//   現在のシーンから dynamic_cast でこれを取り出して、ページ・カーソル・項目の状態を読み、入力を注入する。
//   ArenaScene のポーズ(PauseMenu)はこれに含めない(SET_PAUSE / pause_* が別にある)。
//==============================================================================
#include "ScreenMenu.h"

namespace Menu {

	class IMenuScene {
	public:
		virtual ~IMenuScene() = default;
		virtual ScreenMenu& GetScreenMenu() = 0;
		virtual const char* GetScreenName() const = 0;	// "title" / "select" / "result"(GET_SCENE の scene= と同じ)

		// メニューの BGM(2026-12-08、段階②。scene/MenuBgmDirector が毎フレーム読む)。
		// この印(IMenuScene であること)がある画面では BGM を流し続ける。
		virtual bool BgmReady() const { return true; }				// false の間は BGM を始めない(タイトルの起動演出の時計が始まる前)
		virtual bool RestartsBgmOnEnter() const { return false; }	// 別のシーンから入ったとき、曲の頭から流し直す(タイトル)
		// 鳴らし始める位置[秒](2026-12-08、段階③)。既定は0=曲の頭。タイトルの起動演出を、曲が始まる前に飛ばしたときだけサビの位置を返す。
		// 試合から戻ったとき(return_from_match)は、この値に関係なく頭から流す(ユーザー決定)。
		virtual double BgmStartSeconds() const { return 0.0; }
	};

} // namespace Menu
