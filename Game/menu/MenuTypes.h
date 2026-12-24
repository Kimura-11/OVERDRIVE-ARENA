#pragma once
//==============================================================================
// MenuTypes.h
//
//   メニューの「データの型」だけを置く(描画・入力デバイス・シーンは知らない)。
//   ポーズ画面(PauseMenu)が最初の利用者。後から設定の項目(スライダー・オン/オフ・選択肢・下の画面)を足すときも、
//   この表(MenuPage / MenuItem)に項目を足すだけで済むようにしてある。
//
//   [今回の範囲] 実際に動くのは Button と Submenu だけ。Toggle / Slider / Choice は、持つデータの型を決めてあるだけで、
//   MenuSystem::Update は左右の入力を使わず、描画(MenuView)も対応していない(設定ページを作るときに実装する)。
//==============================================================================
#include <functional>
#include <string>
#include <vector>
#include "../system/CommonTypes.h"

namespace Menu {

	enum class ItemKind {
		Button,		// 決定で onConfirm を呼ぶ
		Submenu,	// 決定で submenuPageId のページをスタックへ積む(キャンセルで戻る)
		Toggle,		// (型だけ)左右/決定でオン・オフ。getBool / setBool
		Slider,		// (型だけ)左右で値を動かす。minValue〜maxValue、step、getFloat / setFloat
		Choice,		// (型だけ)左右で選択肢を切り替える。choices、getIndex / setIndex
		Binding,	// 設定の「操作」タブの行(段階5b)。1行に2つのセル(0=キーボード、1=Xbox)。左右でセルを動かし、決定で割り当て待ちに入る
	};

	struct MenuItem {
		ItemKind kind = ItemKind::Button;
		std::string label;						// 表示する文字(UTF-8)
		std::string subLabel;					// 2行目の小さな補足(空なら1行だけの従来表示)
		std::function<bool()> enabled;			// 空=常に有効。falseの項目は選べず、薄く描く
		std::function<void()> onConfirm;		// Button の決定時の動作

		std::string submenuPageId;				// Submenu: 積むページのid

		std::function<bool()> getBool;			// Toggle
		std::function<void(bool)> setBool;

		float minValue = 0.0f;					// Slider
		float maxValue = 1.0f;
		float step = 0.1f;
		std::function<float()> getFloat;
		std::function<void(float)> setFloat;

		std::vector<std::string> choices;		// Choice
		std::function<int()> getIndex;
		std::function<void(int)> setIndex;
		std::function<bool(int)> choiceEnabled;	// Choice: 選択肢ごとの有効/無効(空=すべて有効)。無効な選択肢は左右で選べず、薄く描く
		bool accent = false;					// 真ならオレンジのボタンで描く(「試合開始」など、主な動作の Button)
		std::string sectionLabel;					// SetupList: この項目の上に出す小見出し(英語。TEAM SIZE / MODE など。空なら出さない)
		std::function<bool()> isChosen;			// Button: 「選ばれている」ときに真(モードのラジオボタン。カーソルが別の行にあっても青い地で分かる。空=常に偽)

		std::string keyIcon;					// 空でなければ、ボタンの左にこのボタン名のキーアイコン(白い丸。"A")を描く(リザルトのボタン。見た目だけで、操作は変えない)

		// --- 設定の行(段階5a)。設定の枠(tabs のあるページ)の項目として描かれる ---
		std::string description;				// 右の枠に出す説明(2〜3行。\n で改行)。見出しは label
		std::function<std::string()> valueText;	// 行の右に出す現在の値の文字(Slider の数字・Toggle/Choice の中身)。空なら choices から作る
		std::function<bool()> isDefault;		// 空でなければ、既定値と同じかを返す(今は表示に使わない。検証用)
		bool popAfterConfirm = false;			// Button: 決定の動作のあと、1つ戻る(確認ダイアログの「キャンセル」「戻す」)
		// 左右でカーソルを横の項目へ移す(2026-12-15、VS ボット設定: モードの行 → 右で「試合開始」、「試合開始」→ 左で選ばれているモードの行)。
		// 空でなければ、左右を押したときにこの関数が返す番号の項目へカーソルを移す(上下の移動と同じく result.moved。-1・範囲外・無効な項目なら何もしない)。
		// 空なら今までどおり(Slider / Toggle / Choice の値を1段動かす。Button は何もしない)。
		std::function<int()> leftTo;
		std::function<int()> rightTo;

		// --- キーの割り当て行(段階5b。kind == Binding)。セルは0=キーボード、1=Xbox(cellCount個) ---
		std::function<std::string(int)> cellText;		// セルに出す文字(「W」「RT」など。選択できないセルは「左スティック(固定)」など)
		std::function<bool(int)> cellEnabled;			// セルが選べるか(空=すべて選べる)。選べないセルは灰色で、左右でも決定でも入らない
		std::function<bool(int)> cellDuplicate;			// セルに赤い「重複」の印を出すか(空=出さない)
		std::function<bool(int, int)> cellAssign;		// 割り当て待ちで押されたキー(セル0=DIK_*)・ボタン(セル1=XINPUT_GAMEPAD_* かトリガーの仮想コード)を割り当てる。受け付けたら true(候補にできないものは false で、待ちのまま)
		int cellCount = 2;

		bool IsCellEnabled(int cell) const { return cell >= 0 && cell < cellCount && (!cellEnabled || cellEnabled(cell)); }

		bool IsEnabled() const { return !enabled || enabled(); }
		bool IsChosen() const { return isChosen && isChosen(); }
		bool IsChoiceEnabled(int index) const { return !choiceEnabled || choiceEnabled(index); }
	};

	// ボタンガイド1つ(丸の中のボタン名+日本語の説明)。文言は呼び出し側(各ページの定義)が持つ。
	struct GuideEntry {
		std::string key;						// "A"、"B"
		std::string text;						// 「決定」「戻る」など
	};

	struct MenuPage {
		std::string id;							// ページの名前(Submenuの行き先・RPCの確認に使う)
		std::string title;						// 見出し(空なら描かない)
		std::string heading;					// 英語の見出し(Russo One。空なら描かない)。新しい見た目(Ui部品)でだけ使い、あれば title の代わりに描く
		std::string message;					// 見出しの下の説明文(空なら描かない。確認ダイアログの問いに使う)
		std::vector<GuideEntry> guide;			// ボタンガイド(空なら描かない)。新しい見た目でだけ使う
		std::vector<MenuItem> items;
		int defaultCursor = 0;					// ページを開いた(積んだ)ときの初期カーソル
		bool persistentRoot = false;			// 真なら、このページが最下層のとき、キャンセル/閉じるを押してもメニューを閉じない(画面用。タイトル・セレクト・リザルト)
		std::vector<std::string> tabs;			// 空でなければ「設定の枠」(大きな箱+タブ)で描くページ。タブの名前。タブの番号はスタックの段ごとに MenuSystem が覚える。
												// 項目が0個でもタブは切り替わる。親ページ(1つ下の段)を下に描いて暗くした上に重ねる。
		std::vector<std::vector<MenuItem>> tabItems;	// タブごとの項目(設定の枠。空なら全タブとも items)。タブの番号 t の項目は ItemsAt(t)
		std::string resetPageId;				// 空でなければ、X(このタブを初期値に戻す)で積む確認ページのid。項目が1つ以上あるタブだけ
		std::function<void(int)> onReset;		// X を押したとき、確認ページを積む前に呼ぶ(押したタブの番号を渡す)

		// --- キーの割り当て(段階5b) ---
		int bindingVisibleRows = 0;				// Binding の行が並ぶタブで、いちどに見える行数(0=スクロールしない)。カーソルが見える位置に来るようにスクロールする
		std::vector<GuideEntry> captureGuide;	// 割り当て待ちの間のボタンガイド(「Esc 取り消し」だけ)
		std::vector<std::string> captureCellText;	// 割り当て待ちのセルに出す文字。セルごと(0=「キー待ち…」、1=「ボタン待ち…」)
		std::vector<std::string> captureHint;	// 割り当て待ちの間、右の枠に出す案内。セルごと
		std::vector<std::string> bindingHeaders;	// Binding の列の見出し。セルごと(0=「キーボード」、1=「Xbox」)。空なら出さない
		std::string duplicateText;				// 重複したセルの右上に出す赤い印の文字(「重複」)。空なら出さない
		// (日本語の文言はページの定義=SettingsPages.cpp が持つ。描く側の MenuView.cpp は文字コードの設定が無いので、日本語のリテラルを書かない)

		std::vector<std::vector<GuideEntry>> tabGuide;	// タブごとのボタンガイド(設定の枠。空、またはそのタブが空なら guide)。ボタン名の並びは guide と同じにすること(クリックの判定は guide のボタン名を使う)
		const std::vector<GuideEntry>& GuideAt(int tab) const {
			if (tab >= 0 && tab < static_cast<int>(tabGuide.size()) && !tabGuide[tab].empty()) {
				return tabGuide[tab];
			}
			return guide;
		}

		const std::vector<MenuItem>& ItemsAt(int tab) const {
			if (!tabItems.empty() && tab >= 0 && tab < static_cast<int>(tabItems.size())) {
				return tabItems[tab];
			}
			return items;
		}
	};

	// 1フレーム分のメニュー操作。デバイス(キーボード・Xbox・マウス)から MenuInput.cpp が1か所で作る。
	// テスト(RPC)は、これを直接作って渡せる。
	struct MenuInput {
		bool up = false;
		bool down = false;
		bool left = false;				// Choice の値を切り替える(Slider / Toggle は未実装)
		bool right = false;
		bool confirm = false;			// 決定(Enter / A)
		bool cancel = false;			// 1つ戻る。いちばん上のページなら閉じる(Esc / B)
		bool close = false;				// 階層に関係なく閉じる(Start)
		bool tabPrev = false;			// タブを前へ(LB / Q)。tabs のあるページだけ効く。端では反対の端へ回る
		bool tabNext = false;			// タブを次へ(RB / E)
		bool rightClick = false;		// 右クリックした瞬間(B と同じ「戻る」として扱う。メニューを開いているときだけ集める)
		bool sideClick = false;			// マウスのサイドボタン(戻る)を押した瞬間(B と同じ)
		std::string guideClickKey;		// クリックしたボタンガイドのボタン名("A"/"B"/"LB"/"RB"。ページのガイドにあるものだけ効く)
		bool any = false;				// 「何かボタン」(タイトル用。Esc・Alt・F1・F9・F11などは含めない。画面用の収集のときだけ立つ)
		Vector2 pointer = Vector2(-1.0f, -1.0f);	// マウスの位置(仮想キャンバスの座標)
		bool pointerMoved = false;		// 前のフレームから動いたか(ホバーで選ぶのは動いたときだけ。キーでの選択をマウスが上書きしない)
		bool click = false;				// 左クリックした瞬間
		int hoverIndex = -1;			// pointer の下にある項目(PauseMenu が MenuView の配置から求めて入れる。-1=無い)
		int hoverChoice = -1;			// pointer の下にある Choice の選択肢の番号(hoverIndex の項目が Choice で、その選択肢の上にあるときだけ。-1=無い)

		// --- 設定の行の操作(段階5a) ---
		bool reset = false;				// このタブを初期値に戻す(X。設定の枠だけ)
		bool leftHeld = false;			// ←(十字キーの左)を押し続けている(Slider のリピート用。押した瞬間は left も立つ)
		bool rightHeld = false;
		bool upHeld = false;			// ↑(矢印キー・十字キーの上・左スティックの上)を押し続けている(上下の押し続けの繰り返し用。2026-12-16。押した瞬間は up も立つ)
		bool downHeld = false;
		float dt = 0.0f;				// 前の更新からの実時間[s](リピートの数え用。上限0.1)
		bool mouseDown = false;			// 左ボタンを押している(バーのドラッグ用)
		float hoverBarFrac = -1.0f;		// pointer が hoverIndex の Slider のバーの帯の上にあるとき、バーの左端0〜右端1の位置。-1=バーの上にない
		float cursorBarFrac = -1.0f;	// カーソルの行が Slider のとき、pointer の x がバーのどこか(0〜1。範囲外は端)。ドラッグ中に使う。-1=Slider でない
		int hoverArrow = 0;				// pointer が hoverIndex の Toggle/Choice の ‹(-1)・›(+1)の上にあるとき。0=無い

		// --- 割り当て待ちの入力(段階5b)。どのフレームでも集める(使うのは MenuSystem が割り当て待ちのときだけ) ---
		int bindKey = -1;				// このフレームに押された、割り当て候補にできるキー(DIK_*。Alt押下中・Esc・R・F1・F9・F11・Winキーは除く)。-1=無い
		int bindPad = 0;				// このフレームに押された、割り当て候補にできる Xbox のボタン/トリガー(Back・Start は除く)。0=無い
		bool bindEscape = false;		// Esc を押した瞬間(割り当て待ちの取り消し。Xbox の B は取り消しではなく候補)

		// --- 設定の枠のタブのマウス操作(2026-11-18) ---
		int hoverTab = -1;				// pointer の下にあるタブの番号(-1=無い)。表示用(選ばれていないタブを少し明るく描く)。PauseMenu / ScreenMenu が入れる
		int clickTab = -1;				// この瞬間にクリックしたタブの番号(-1=無い)。今のタブと違えば、そのタブへ切り替える(LB / RB と同じ後処理)。割り当て待ちの間は使わない

		// --- テスト用(RPC SET_MENU の pointer=x,y。2026-12-16) ---
		bool pointerHitTest = false;	// 注入した入力でも、pointer から項目・選択肢・ガイド・タブを本物の入力と同じ当たり判定で求める
	};

} // namespace Menu
