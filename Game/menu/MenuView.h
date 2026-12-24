#pragma once
//==============================================================================
// MenuView.h
//
//   メニュー1ページを Hud2D で描く(画面全体の暗転・パネル・見出し・項目)。ImGuiの型は使わない。
//   配置(パネルと項目の矩形)はここの1か所で決め、マウスの当たり判定(HitTest)も同じ配置を使う。
//   座標はすべて Hud2D の仮想キャンバス(1920x1080)。
//   今回は Button / Submenu の項目だけを描く(Toggle / Slider / Choice の見た目は、設定ページを作るときに足す)。
//   文字は日本語用のフォント(Hud2D::TextStyle::japanese)。焼いていない字は描けない(Hud2D.cpp の BuildJapaneseRanges)。
//==============================================================================
#include <functional>
#include <utility>
#include <vector>
#include "MenuTypes.h"

namespace Menu {

	// 描き方の指定(既定=ポーズ画面と同じ: 画面全体の暗転+パネル)。
	// 画面(タイトル・セレクト・リザルト)は dim=false にして、background に画面ごとの背景(見出し・スコアなど)を描かせる。
	// 見た目の配置(Ui部品を使う新しい描き方で使う)。
	//   PauseBox   = 画面中央の角切りの箱(ポーズ・確認ダイアログ)。英語の見出し・斜めのボタン・箱の下部のボタンガイド
	//   ScreenList = 左側の縦並び(セレクト)。ロゴの置き場所・英語の見出し・斜めのボタン・下部のガイド帯
	//   CenterList = 中央の縦並びのボタンだけ(リザルト。背景の文字は呼び出し側が描く)
//   SetupList  = 左側の縦並びの設定画面(VS ボット設定)。Choice は横に並ぶ斜めのボタン(行のラベル・選択中の選択肢の説明つき)、Button はオレンジにもできる。右側は空ける
	// 説明文(message)のあるページ(確認ダイアログ)は、どの指定でも PauseBox(オレンジの縁)で描く。
	//   SettingsBox = 設定の枠(大きな角切りの箱+タブ+左右の枠。tabs のあるページは、どの指定でもこれで描く。親ページを下に描いて暗くした上に重ねる)
	//   KindList    = 左側の11行の縦並び(ゴール爆発の種類を選ぶ画面。2026-11-26)。見出し・飾り線・ガイド帯は SetupList と同じ部品で、全体を上へ寄せる。
	//                 ボタンは左寄せ・1行。右側は空ける(プレビューと「再生中」はシーンが描く)
	enum class Style { PauseBox, ScreenList, CenterList, SetupList, SettingsBox, KindList };

	struct ViewOptions {
		Style style = Style::PauseBox;			// 配置の種類
		bool dim = true;						// 画面全体を暗くするか
		bool panel = true;						// ページのパネル(枠・見出し・項目)を描くか。偽ならページは何も描かない(タイトル)
		std::function<void()> background;		// 暗転の前に描く(空なら何もしない)。Hud2D の前面レイヤーで呼ばれる
		// 設定の枠(tabs のあるページ)を描くとき、下に描く親ページ(1つ下の段)。親の配置は style、カーソルは parentCursor。nullptr なら親は描かない。
		const MenuPage* parentPage = nullptr;
		int parentCursor = 0;
		int tab = 0;							// 設定の枠の、選ばれているタブの番号
		int hoverGuide = -1;					// マウスが乗っているボタンガイドの番号(-1=無い)。丸を縁付きで明るく描く
		int hoverTab = -1;						// マウスが乗っている設定の枠のタブの番号(-1=無い)。選ばれていないタブなら少し明るく描く(選ばれているタブの見た目は変えない)
		int scroll = 0;							// 設定の枠の Binding の行のスクロール(いちばん上に見える行の番号)
		int cell = 0;								// カーソルの Binding の行で、選ばれているセル(0=キーボード、1=Xbox)
		bool capturing = false;					// キーの割り当て待ち中(待ちのセルを点滅させ、右の枠とボタンガイドを待ち用に替える)
		int captureCell = 0;
	};

	struct ViewLayout {
		Vector2 panelMin;
		Vector2 panelMax;
		float titleCenterY = 0.0f;		// 見出し(あれば)の中心のy
		float messageCenterY = 0.0f;	// 説明文(あれば)の中心のy
		float headingCenterY = 0.0f;	// 英語の見出し(PauseBox)の中心のy
		// SettingsBox: タブの矩形(ページの tabs の順)・左の枠(項目)・右の枠(説明)
		std::vector<std::pair<Vector2, Vector2>> tabRects;
		Vector2 leftFrameMin = Vector2(0.0f, 0.0f);
		Vector2 leftFrameMax = Vector2(0.0f, 0.0f);
		Vector2 rightFrameMin = Vector2(0.0f, 0.0f);
		Vector2 rightFrameMax = Vector2(0.0f, 0.0f);
		float chevronTopY = 0.0f;		// 見出しの下の山形の上端のy
		Vector2 guideCenter = Vector2(0.0f, 0.0f);	// ボタンガイドの中心(ガイドがあるページだけ有効)
		float firstItemTop = 0.0f;		// 最初の項目の上端のy
		float itemHeight = 0.0f;
		float itemGap = 0.0f;
		float itemLeft = 0.0f;
		float itemRight = 0.0f;

		// 項目ごとの矩形(SetupList など、縦に等間隔でない配置が使う。空なら上の itemLeft/firstItemTop… の等間隔の式)。
		struct Rect { Vector2 min; Vector2 max; };
		struct ItemGeom {
			Rect rect;						// 項目の外接矩形(Choice の行は選択肢の列全体)。当たり判定の項目の範囲
			float labelCenterY = -1.0f;		// 行のラベルの中心のy(<0=ラベルなし)
			std::vector<Rect> choices;		// Choice: 選択肢ごとの矩形
			// 設定の行(SettingsBox): Slider のバー(幅0なら無い)・バーのクリックの帯、Toggle/Choice の ‹ › のクリックの矩形(幅0なら無い)
			Rect bar = { Vector2(0.0f, 0.0f), Vector2(0.0f, 0.0f) };
			Rect barBand = { Vector2(0.0f, 0.0f), Vector2(0.0f, 0.0f) };
			Rect arrowLeft = { Vector2(0.0f, 0.0f), Vector2(0.0f, 0.0f) };
			Rect arrowRight = { Vector2(0.0f, 0.0f), Vector2(0.0f, 0.0f) };
			Rect valueRect = { Vector2(0.0f, 0.0f), Vector2(0.0f, 0.0f) };	// Toggle/Choice の値を出す矩形(‹ と › の間)
		};
		std::vector<ItemGeom> geoms;

		// 設定の枠の「操作」タブ(Binding の行)の追加情報(段階5b)。bindingTab が真のとき、左の枠は広く、列の見出しとスクロールの目印がある。
		// 画面の外にある行(スクロールで隠れた行)の geoms は、画面の外の矩形(当たり判定に掛からない)。choices はセルごとの矩形(0=キーボード、1=Xbox)。
		bool bindingTab = false;
		Rect bindHeader0 = { Vector2(0.0f, 0.0f), Vector2(0.0f, 0.0f) };	// 列の見出し(キーボード)
		Rect bindHeader1 = { Vector2(0.0f, 0.0f), Vector2(0.0f, 0.0f) };	// 列の見出し(Xbox)
		Rect scrollTrack = { Vector2(0.0f, 0.0f), Vector2(0.0f, 0.0f) };	// スクロールの目印の溝(幅0=スクロールしない)
		int firstVisible = 0;				// いちばん上に見える行
		int visibleCount = 0;				// 見える行数(0=全部見える/スクロールなし)
		int totalRows = 0;
		std::vector<Rect> guideRects;		// ボタンガイドごとのクリックできる範囲(page.guide と同じ順。ガイドを描かない配置では空)

		Vector2 ItemMin(int i) const {
			if (!geoms.empty()) return geoms[i].rect.min;
			return Vector2(itemLeft, firstItemTop + static_cast<float>(i) * (itemHeight + itemGap));
		}
		Vector2 ItemMax(int i) const {
			if (!geoms.empty()) return geoms[i].rect.max;
			return Vector2(itemRight, firstItemTop + static_cast<float>(i) * (itemHeight + itemGap) + itemHeight);
		}
	};

	// tab=設定の枠(tabs のあるページ)の、選ばれているタブの番号(その項目 ItemsAt(tab) の行を並べる)。ほかのページでは使わない。
	ViewLayout ComputeLayout(const MenuPage& page, Style style = Style::PauseBox, int tab = 0, int scroll = 0);

	// pointer(仮想キャンバスの座標)の下にある項目の番号。無ければ-1。
	int HitTest(const MenuPage& page, const Vector2& pointer, Style style = Style::PauseBox, int tab = 0, int scroll = 0);

	// 設定の枠の行の当たり判定(段階5a)。いずれも tab のタブの項目 index の行の幾何を使う。
	// バーの帯の上にあれば、バーの左端0〜右端1の位置(端の外は0・1に丸める)。帯の上になければ -1。
	float HitTestBar(const MenuPage& page, int index, const Vector2& pointer, int tab, int scroll = 0);
	// pointer の x がバーのどこか(0〜1。端の外は端)。行が Slider でなければ -1。ドラッグ中に使う(y は見ない)。
	float BarFractionAt(const MenuPage& page, int index, const Vector2& pointer, int tab, int scroll = 0);
	// pointer が ‹(-1)・›(+1)の上にあれば。無ければ 0。
	int HitTestArrow(const MenuPage& page, int index, const Vector2& pointer, int tab, int scroll = 0);

	// pointer の下にある Choice の選択肢の番号(HitTest が返す項目が Choice で、その選択肢の矩形の上にあるとき)。無ければ-1。
	// pointer の下にあるボタンガイドの番号(page.guide の添字)。無ければ -1。描画と同じ配置(guideRects)を使う。
	int HitTestGuide(const MenuPage& page, const Vector2& pointer, Style style = Style::PauseBox, int tab = 0);
	// ボタンガイドとボタンの中のキーアイコンに描く名前(2026-12-15、観戦カメラの作り直しの段階4)。action=GuideEntry::key / MenuItem::keyIcon
	// (押したときの操作の名前。"A" "B" "X" "LB" "RB" "Esc")。描く名前は直前に入力した機械(system/InputDevice)で替わる:
	//   キーボード(マウスを含む): A → Enter、B → Esc、X → X、LB → Q、RB → E、Esc → Esc(メニューのキーボードの決まったキー。Menu::CollectMenuInput)
	//   コントローラー: Esc → START(割り当て待ちを取り消すのは Start)、ほかは操作の名前のまま(Xbox の表記)
	// 描画と当たり判定(ComputeLayout の guideRects)が同じ名前で幅を計るので、表記が替わってもクリックの位置と操作はそろう
	// (クリックで起きる操作は GuideEntry::key で決まり、描く名前には依らない)。
	// device: 0=キーボード、1=コントローラー、-1=今の InputDevice::Current()。
	const char* GuideKeyLabel(const std::string& action, int device = -1);

	// pointer の下にある設定の枠のタブの番号(page.tabs の添字)。無ければ -1。描画と同じ配置(tabRects。タブの外接矩形)を使う。tabs の無いページでは常に -1。
	int HitTestTab(const MenuPage& page, const Vector2& pointer, Style style = Style::PauseBox, int tab = 0);

	int HitTestChoice(const MenuPage& page, const Vector2& pointer, Style style = Style::PauseBox, int tab = 0, int scroll = 0);

	// 設定の枠(tabs のあるページ)のとき、input.hoverIndex(設定済みとする)とカーソルの行に対して、バー・矢印の当たり判定の値
	// (hoverBarFrac / cursorBarFrac / hoverArrow)を入れる。それ以外のページでは何もしない。
	void FillSettingsPointerInfo(MenuInput& input, const MenuPage& page, int cursor, int tab, int scroll = 0);

	// 暗転とページを前面に描く。cursor=選択中の項目。ImGuiのフレームの中(DebugUI::RedistHUDFunctionの関数など)で呼ぶ。
	void Draw(const MenuPage& page, int cursor);
	void Draw(const MenuPage* page, int cursor, const ViewOptions& options);	// page が nullptr でも background は描く

} // namespace Menu
