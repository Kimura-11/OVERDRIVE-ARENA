#pragma once
//==============================================================================
// ScreenMenu.h
//
//   画面(タイトル・セレクト・リザルト。次の段階ではVSボット設定)用のメニュー。MenuSystem(ページ・スタック・カーソル)と、
//   入力の収集(MenuInput。画面用=ジョイスティックのボタン1も決定、「何かボタン」あり)・描画(MenuView。暗転なし+背景の関数)・
//   画面操作の効果音をつなぐ。PauseMenuと違い、閉じない(ルートのページは persistentRoot)。シーンの切り替えは知らない:
//   項目の動作(onConfirm)・「何かボタン」の動作(SetAnyHandler)を、各シーンがラムダで渡す。
//
//   検証用(RPC): InjectInput で渡した MenuInput が、次の Update でデバイスの代わりに1回だけ使われる(SET_MENU)。
//==============================================================================
#include <functional>
#include <optional>
#include <string>
#include "MenuSystem.h"
#include "MenuView.h"

namespace Menu {

	class ScreenMenu {
	public:
		void AddPage(const MenuPage& page) { m_menu.AddPage(page); }
		bool Open(const std::string& rootPageId);

		// 「何かボタン」を押したときの動作(タイトル用)。空なら何もしない。
		void SetAnyHandler(std::function<void()> handler) { m_onAny = std::move(handler); }
		// 背景(見出しなど)の描画関数。Draw の中で、パネルより先に呼ばれる。
		void SetBackground(std::function<void()> background) { m_options.background = std::move(background); }
		// パネル(ページの枠・項目)を描くか。タイトルは項目が無いので偽。
		void SetPanelVisible(bool visible) { m_options.panel = visible; }
		// 配置の種類(セレクト=ScreenList、リザルト=CenterList)。当たり判定も同じ配置を使う。
		void SetStyle(Style style) { m_options.style = style; }
		Style GetStyle() const { return m_options.style; }

		// 毎フレーム呼ぶ(各シーンの update)。入力を集めて(injected があれば代わりにそれを使う)メニューを進め、効果音を鳴らす。
		MenuUpdateResult Update();

		// 前面に描く(ImGuiのフレームの中で呼ぶ)。
		void Draw() const;

		// 項目の動作の中から「決定音を鳴らさない」ことを指定する(キャンセルのボタンが、決定音の代わりに戻る音を鳴らすとき)。
		void SkipConfirmSound() { m_skipConfirmSound = true; }

		// 検証用(RPC)。
		void InjectInput(const MenuInput& input) { m_injected = input; }

		MenuSystem& System() { return m_menu; }
		const MenuSystem& System() const { return m_menu; }
		const char* PageId() const;
		int Cursor() const { return m_menu.Cursor(); }
		int Depth() const { return m_menu.Depth(); }
		int HoverTab() const { return m_hoverTab; }	// マウスが乗っている設定の枠のタブ(-1=無い)
		// 何も無い所で押し始めたマウスのドラッグ(2026-12-16、⑥の段階3=D。セレクトでカメラを車の周りに回す)。
		// 有効な間、項目・選択肢・ボタンガイド・タブの無い所で左ボタンを押し始めると「ドラッグ」になり、離すまで続く。ドラッグの間は、項目のホバーでの選択・
		// 決定(クリック)・タブとガイドのクリックが起きない(押し始めの場所で決まる)。項目の上で押し始めたときは今までどおり決定になる。
		// 無効にするとドラッグはそこで終わる(押し続けていても、もう一度押し始めるまでドラッグにならない)。動いた量は ConsumeDragDelta で受け取る[仮想ピクセル]。
		void SetEmptyDragEnabled(bool enabled) { m_emptyDragEnabled = enabled; }
		Vector2 ConsumeDragDelta() { const Vector2 d = m_dragDelta; m_dragDelta = Vector2(0.0f, 0.0f); return d; }
		bool Dragging() const { return m_dragging; }
		int DragStarts() const { return m_dragStarts; }
	private:
		MenuSystem m_menu;
		ViewOptions m_options;		// dim=false(画面は暗くしない)
		std::function<void()> m_onAny;
		std::optional<MenuInput> m_injected;
		bool m_skipConfirmSound = false;
		bool m_opened = false;
		int m_hoverGuide = -1;		// マウスが乗っているボタンガイドの番号(-1=無い)。Draw が丸を縁付きで描く
		int m_hoverTab = -1;		// マウスが乗っている設定の枠のタブ(-1=無い)。Draw が少し明るく描く
		bool m_hoverTabInjected = false;	// m_hoverTab が RPC の hover_tab=N で入れたものか(実際のマウスが動くまで保つ)
		bool m_emptyDragEnabled = false;
		bool m_dragging = false;
		Vector2 m_dragLast = Vector2(0.0f, 0.0f);
		Vector2 m_dragDelta = Vector2(0.0f, 0.0f);
		int m_dragStarts = 0;

	public:
		ScreenMenu() { m_options.dim = false; }
	};

} // namespace Menu
