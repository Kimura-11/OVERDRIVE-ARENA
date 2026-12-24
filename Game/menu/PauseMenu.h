#pragma once
//==============================================================================
// PauseMenu.h
//
//   ゲーム中のポーズ画面。メニューの核(MenuSystem)に、ポーズのページ(下の2つ)を登録し、入力の収集(MenuInput)・
//   描画(MenuView)・効果音をつなぐ。ArenaScene が1つ持つ。シーンの切り替えは知らず、「セレクトに戻る」の実処理は
//   ArenaScene が渡す関数(Config::leaveToSelect)が行う。
//
//   ページ:
//     root     「ポーズ」 … 「ゲームに戻る」(閉じる)、「設定」(設定の枠)、「試合をやめる」(ボット戦。確認へ)または「セレクトに戻る」(トレーニング。確認なし)
//     confirm  「試合をやめますか?」 … 「キャンセル」「やめる」(初期カーソルは「キャンセル」。ボット戦だけ)
//     settings 設定の枠(SettingsPages.h。タブ カメラ/操作/サウンド。中身は段階5)
//   確認ページは Config::confirmBeforeLeave が真のとき(ボット戦)だけ、「セレクトに戻る」の行き先になる。偽(トレーニング)は確認なしで戻る。
//   設定の項目を足すときは、Init にページと項目を足す(MenuTypes.h の項目の型を使う)。
//==============================================================================
#include <functional>
#include "MenuSystem.h"

namespace Menu {

	class PauseMenu {
	public:
		struct Config {
			bool confirmBeforeLeave = false;		// 「セレクトに戻る」の前に確認を出すか(ボット戦=真)
			std::function<void()> leaveToSelect;	// 「セレクトに戻る」の実処理(ArenaScene::LeaveToSelect)
		};

		void Init(const Config& config);

		bool IsOpen() const { return m_menu.IsOpen(); }
		void Open();
		void Close();	// 音なしで閉じる(シーンを出るとき・RPC)

		// メニューが開いている間、毎フレーム呼ぶ。injected があれば、デバイスの代わりにそれを使う(テスト用のRPC)。
		void Update(const MenuInput* injected = nullptr);

		// 前面に描く(ImGuiのフレームの中で呼ぶ)。閉じていれば何もしない。
		void Draw() const;

		// 検証用(GET_STATE の pause_*)。
		const char* PageId() const;
		int Cursor() const { return m_menu.Cursor(); }
		int Depth() const { return m_menu.Depth(); }
		int Tab() const { return m_menu.Tab(); }
		int HoverTab() const { return m_hoverTab; }	// マウスが乗っている設定の枠のタブ(-1=無い)
		int Cell() const { return m_menu.Cell(); }
		bool Capturing() const { return m_menu.Capturing(); }
		int CaptureCell() const { return m_menu.CaptureCell(); }
		int Scroll() const { return m_menu.Scroll(); }

	private:
		MenuSystem m_menu;
		Config m_config;
		int m_hoverGuide = -1;				// マウスが乗っているボタンガイドの番号(-1=無い)
		int m_hoverTab = -1;		// マウスが乗っている設定の枠のタブ(-1=無い)。Draw が少し明るく描く
		bool m_hoverTabInjected = false;	// m_hoverTab が RPC の hover_tab=N で入れたものか(実際のマウスが動くまで保つ)
		bool m_suppressCloseSound = false;	// 「セレクトに戻る」で閉じるときは、戻る側の音(ArenaScene)だけを鳴らす
	};

} // namespace Menu
