#pragma once
//==============================================================================
// SettingsPages.h
//
//   設定の枠のページ(見出し SETTINGS・タブ カメラ/操作/サウンド・ボタンガイド)を作る1か所。
//   セレクトとポーズが、それぞれ自分の MenuSystem へ AddPage して、「設定」の項目の Submenu の行き先にする
//   (同じ定義を2か所へ登録する。ページはコピーされる)。タブの中身は空(段階5で作る)。
//   キャンセル(B / Esc)は1つ戻る=開いた画面・カーソルへ戻る(シーンの切り替えは無い)。
//==============================================================================
#include "MenuTypes.h"

namespace Menu {

	extern const char* const kSettingsPageId;	// "settings"
	extern const char* const kSettingsResetPageId;	// "settings_reset"(このタブを初期値に戻す、の確認)

	// 設定のページ。段階5aから、カメラ・サウンドのタブに行(Slider)が入った。操作のタブ(段階5b)はキーの割り当ての行(ItemKind::Binding。値は system/InputBindingStore)。値は menu/SettingsStore が読み書きする。
	// セレクトとポーズは、この2つのページを両方 AddPage する(確認ページを足さないと、X で確認が開かない)。
	MenuPage MakeSettingsPage();
	MenuPage MakeSettingsResetPage();

} // namespace Menu
