#pragma once
//==============================================================================
// MenuSystem.h
//
//   メニューの核。ページの表と、ページのスタック(下の画面へ進み、キャンセルで戻る)、カーソルを持つ。
//   描画(MenuView)・入力デバイス(MenuInput)・シーンは知らない。1フレーム分の MenuInput を受けて状態を進める。
//   項目の動作(onConfirm)は呼び出し側(PauseMenu)がラムダで渡す。
//==============================================================================
#include <string>
#include <vector>
#include "MenuTypes.h"

namespace Menu {

	// Update が起こしたこと(効果音などを鳴らす側が見る)。
	struct MenuUpdateResult {
		bool moved = false;			// カーソルが動いた
		bool confirmed = false;		// 項目を決定した
		bool pushed = false;		// 下のページへ進んだ
		bool popped = false;		// 1つ戻った
		bool closed = false;		// メニューが閉じた
		bool changed = false;		// Choice の値が変わった
		bool tabChanged = false;	// タブが切り替わった
		bool cancelledAtRoot = false;	// 最下層が persistentRoot のページで、キャンセル/閉じるが押された(閉じない。画面用)
		bool captureStarted = false;	// キーの割り当て待ちに入った(段階5b)
		bool captureCancelled = false;	// 割り当て待ちを取り消した
		bool bound = false;				// 割り当て待ちでキー/ボタンを割り当てた
	};

	class MenuSystem {
	public:
		// ページを登録する(idが同じなら置き換え)。CurrentPage() が返したポインタは、次の AddPage まで有効。
		void AddPage(const MenuPage& page);

		// rootPageId のページを最下層として開く。開いたあとのカーソルは、そのページの defaultCursor(無効な項目なら次の有効な項目)。
		bool Open(const std::string& rootPageId);
		void Close();
		bool IsOpen() const { return m_open; }

		// ページを積む・1つ戻る(いちばん下のページを戻すと閉じる)。onConfirm の中からも呼べる。
		bool Push(const std::string& pageId);
		void Pop();

		MenuUpdateResult Update(const MenuInput& input);

		// 今のページ(開いていなければ nullptr)・カーソル・階層の深さ。
		const MenuPage* CurrentPage() const;
		int Cursor() const;
		int Depth() const { return static_cast<int>(m_stack.size()); }

		// 今のページの1つ下の段(親)のページ・カーソル。無ければ nullptr / 0。設定の枠が、親を下に描くために使う。
		const MenuPage* ParentPage() const;
		int ParentCursor() const;
		// 今のページのタブの番号(tabs が無ければ0)。
		int Tab() const;
		// 今のページの、今のタブの項目(tabItems があればそのタブの項目、無ければ items)。開いていなければ nullptr。
		const std::vector<MenuItem>* CurrentItems() const;

		// キーの割り当て行(Binding。段階5b)。Cell=カーソルの行で今選ばれているセル(選べるセルへ丸めた値)。
		// Scroll=いちばん上に見える行の番号(今のタブが Binding の行で、bindingVisibleRows のあるときだけ0以外)。
		// Capturing=割り当て待ち中か。待ち中は、取り消し・割り当て以外の操作(決定・戻る・閉じる・タブ・上下)はすべて捨てる。
		int Cell() const;
		int Scroll() const;
		bool Capturing() const { return m_capturing; }
		int CaptureCell() const { return m_captureCell; }

	private:
		struct Frame {
			int pageIndex = 0;
			int cursor = 0;
			int tab = 0;	// tabs のあるページのタブの番号(段ごと)
			int scroll = 0;	// Binding の行のスクロール(いちばん上に見える行)
		};
		MenuUpdateResult UpdateImpl(const MenuInput& input);
		MenuUpdateResult UpdateCapture(const MenuInput& input);
		int EffectiveCell(const MenuItem& item) const;
		int VisibleRows() const;
		void KeepCursorVisible();
		int FindPage(const std::string& id) const;
		int FirstEnabled(const std::vector<MenuItem>& items, int start, int direction) const;
		void Activate(int index, MenuUpdateResult& result);
		// Slider / Toggle / Choice を dir(-1/+1)へ1段動かす。値が変わったら true。
		bool StepItem(const MenuItem& item, int dir) const;
		bool SetSliderFromFraction(const MenuItem& item, float fraction) const;
		// ResetHold: 左右の繰り返し・ドラッグ・割り当て待ちと、上下の繰り返しの全部を止める(ページの積み・戻し・開閉・タブの切り替え)。
		// ResetRowHold: 上下の繰り返しだけは止めない(上下の移動で行が替わったとき。上下の繰り返しが自分の移動で止まらないように)。
		void ResetHold();
		void ResetRowHold();
		void ResetVerticalHold();
		// 上下の繰り返しの1段: 割った余りを使わずに dir の向きの選べる項目を探す(灰色は飛ばす)。無ければ動かない(端で止まる)。
		bool RepeatStepVertical(const std::vector<MenuItem>& items, int dir, MenuUpdateResult& result);

	public:
		// 上下の押し続けの繰り返し(2026-12-16)。値はすべて推測(実機で未検証)。保存しない定数。
		static constexpr float kVerticalRepeatStart = 0.4f;		// 押し続けてから繰り返し始めるまで[秒]
		static constexpr float kVerticalRepeatPeriod = 0.12f;	// 繰り返しの間隔[秒]
		// 検証用の数(プロセス全体。全部の MenuSystem で足す)。RPC の GET_MENU_REPEAT が返す。
		struct RepeatStats {
			int verticalSteps = 0;		// 繰り返しで上下に1段動いた回数
			int verticalBlocked = 0;	// 繰り返しの時刻が来たが、端で選べる項目が無く動かなかった回数
			int horizontalSteps = 0;	// 設定のバーの左右の繰り返しで値が変わった回数
			int lastHoldDir = 0;		// 直近に更新した MenuSystem の上下の押し続けの向き(-1=上、+1=下、0=なし・繰り返しの対象外)
			float lastHoldTime = 0.0f;	// その押し続けの時間[秒]
		};
		static const RepeatStats& GetRepeatStats();
	private:

		std::vector<MenuPage> m_pages;
		std::vector<Frame> m_stack;
		bool m_open = false;

		// ←→を押し続けたときのリピート(Slider だけ)。0.4秒押し続けると0.1秒ごとに1段、1.5秒を超えると0.05秒ごと。
		int m_holdDir = 0;
		float m_holdTime = 0.0f;
		float m_repeatTimer = 0.0f;
		// ↑↓を押し続けたときの繰り返し(左右とは別の時計。上下の移動では止まらない)。押した瞬間(up / down)にだけ始まる
		// (メニューを開く・ページが替わる前から押していた分では繰り返さない)。
		int m_vHoldDir = 0;
		float m_vHoldTime = 0.0f;
		float m_vRepeatTimer = 0.0f;
		bool m_dragging = false;		// Slider のバーをマウスでドラッグ中
		int m_cellWant = 0;				// Binding の行で選びたいセル(選べない行に移ったら、その行の選べるセルへ丸めて見せる。行を戻ると元のセルに戻る)
		bool m_capturing = false;		// キー/ボタンの割り当て待ち
		int m_captureCell = 0;			// 割り当て待ちのセル
	};

} // namespace Menu
