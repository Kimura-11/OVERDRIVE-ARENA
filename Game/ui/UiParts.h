#pragma once
//==============================================================================
// UiParts.h
//
//   共通のUI部品。Hud2D(2D描画の窓口)の上に作った、デザインの部品の描き方だけを持つ(メニューの項目・入力・配置は知らない。
//   配置は menu/MenuView が決めて、ここの関数を呼ぶ)。色・寸法・角度は UiTheme.h の定数。
//   ImGuiのフレームの中(DebugUI::RedistHUDFunctionの関数など)で呼ぶこと(Hud2Dと同じ)。
//   このファイルは日本語の文字列を持たない(ボタンガイドの文言などは呼び出し側が渡す)。
//==============================================================================
#include "../system/Hud2D.h"
#include "UiTheme.h"

namespace Ui {

	enum class ButtonState {
		Normal,		// 非選択: 暗い紺の地、細く暗い縁
		Selected,	// 選択中: 青のグラデーション、二重の縁、左端のオレンジの印、外側の光彩
		Disabled,	// 無効(灰色): 非選択の見た目を全体に薄く描く
		Chosen,		// 選ばれている選択肢(Choice)で、その行にカーソルが無いとき: 青の地(光彩・オレンジの印なし)
	};

	struct ButtonDesc {
		const char* label = "";			// 1行目(日本語の太字。大きい)
		const char* subLabel = nullptr;	// 2行目(日本語の通常の太さ。小さい。無ければ1行だけで縦中央)
		ButtonState state = ButtonState::Normal;
		bool centered = false;			// true=文字を中央に、false=左寄せ
		bool orange = false;		// オレンジの色(試合開始など。選択中は明るいオレンジ+白の印、非選択はオレンジの地)
		const char* keyIcon = nullptr;	// ボタンの左に描くキーアイコン(白い丸+ボタン名。"A"など。nullなら描かない。リザルトの「セレクトに戻る」)
		bool hover = false;				// マウスが乗っている(Normal の見た目のときだけ効く。地を少し明るい青にし、縁を明るくする。設定の枠のタブ)
	};

	// 平行四辺形のバー。min〜maxはその外接矩形(当たり判定と同じ矩形)。左右の辺が約12度に傾く。
	void DrawSlantButton(const Vector2& min, const Vector2& max, const ButtonDesc& desc);

	enum class BoxKind {
		Blue,		// 明るい青の縁(ポーズ・設定)
		Orange,		// オレンジの縁(確認ダイアログ)
	};
	// 左上と右下の角を斜めに切った箱。地は紺から暗色への縦のグラデーション。
	void DrawCutBox(const Vector2& min, const Vector2& max, BoxKind kind);

	enum class HeadingKind {
		Metal,			// 白い金属調の上下グラデーション+青い縁取り+青い光彩(PAUSED)
		BrightBlue,		// 明るい青(SELECT MODE。小さめで間隔を広げる)
	};
	// 見出しの色の上書き(リザルトのチーム色など)。customXxx が偽の項目は、kind の既定の色のまま。
	struct HeadingColors {
		bool customFill = false;
		uint32_t fillTop = 0;			// 塗りの上端の色
		uint32_t fillBottom = 0;		// 下端の色
		bool customOutline = false;
		uint32_t outline = 0;			// 縁取りの色
		float outlineAlpha = 0.9f;
		bool customGlow = false;
		uint32_t glow = 0;				// 光彩の色
		float glowAlpha = Theme::kHeadingGlowAlpha;
	};
	// 見出し(英語。Russo One。せん断した斜体)。pos=基準点。letterSpacing[px]>0なら文字の間隔を広げる(ASCIIだけ)。
	// colors=nullptr なら従来どおり(縁取り・光彩は青)。
	void DrawHeading(const char* text, const Vector2& pos, float size, HeadingKind kind,
		Hud2D::HAlign align = Hud2D::HAlign::Center, float letterSpacing = 0.0f, float alpha = 1.0f,
		const HeadingColors* colors = nullptr);

	// 見出しの下の飾り: 下向きの山形の台座(青の帯の下に、オレンジの細い帯)。centerX=中心、topY=上端。
	void DrawChevron(float centerX, float topY, float width);

	// スピード線(青とオレンジの細い横線。画面の端から内側へ消えていく)。線の一覧は UiTheme の kSelectSpeedLines。
	void DrawSpeedLines();
	// 線の一覧を指定する版(タイトルは kTitleSpeedLines)。
	void DrawSpeedLines(const Theme::SpeedLine* lines, int count);

	struct GuideItem {
		const char* key;	// 丸の中に描く名前(ASCII。"A"、"Enter"。矢印は "<UP>" など)。押したときの操作の名前ではない(Menu::GuideEntry::key が操作の名前)
		const char* text;	// 説明(日本語。呼び出し側が渡す)
	};
	// ボタンガイド。center=全体の中央(横)と行の中心(縦)。
	// ガイド1つぶんのクリックできる範囲(描画と同じ寸法から求める。丸+説明の外接矩形)。
	struct GuideRect {
		Vector2 min;
		Vector2 max;
	};
	// ボタンガイドの各項目の矩形を out へ書く(out は count 個以上。最大8個)。DrawButtonGuide と同じ配置。
	void LayoutButtonGuide(const GuideItem* items, int count, const Vector2& center, GuideRect* out);
	// hoverIndex >= 0 のとき、その項目の丸を縁付きで明るく描く(マウスが乗っている印)。-1 なら従来どおり。
	void DrawButtonGuide(const GuideItem* items, int count, const Vector2& center, int hoverIndex = -1);
	// 画面下部の暗い帯(キャンバスの全幅。top=上端のy、height=高さ)。
	void DrawGuideBand(float top, float height);

	// キーアイコン1つ(白い丸、2文字以上は長丸+暗色のボタン名)。x=左端、cy=中心のy、keyWidth=丸なら直径・長丸なら幅。
	// ボタンガイド・ボタン内のキーアイコン・DrawKeyHint が共有する(外から呼べる形にしただけで、見た目は変えていない)。
	void DrawGuideKeyCap(float x, float cy, float keyWidth, const char* key, float alpha);
	// キーアイコンの幅(1文字は丸の直径、2文字以上は長丸の幅、矢印は丸)。ボタンガイド・DrawKeyHint・MeasureKeyHint が使う(2026-12-15、段階4)。
	float KeyCapWidth(const char* key);
	// "<UP>"=0、"<DOWN>"=1、"<LEFT>"=2、"<RIGHT>"=3(丸の中の三角形で描く矢印のキー)。それ以外は -1。
	int ArrowOfKeyName(const char* key);

	// キー操作のヒント札: 暗い札に、キーアイコンを並べ、その後ろに説明を置く(例 "R" "BACK" → "リセット")。
	// topLeft=札の左上。keys=キー名(ASCII)の配列、keyCount=個数(最大4)。text=説明(日本語。呼び出し側が渡す=このファイルは日本語を持たない)。
	// alpha=札・アイコン・文字をまとめて薄くする。
	void DrawKeyHint(const Vector2& topLeft, const char* const* keys, int keyCount, const char* text, float alpha = 1.0f);

	// DrawKeyHint の札の幅・高さ(中央に置くための計測。DrawKeyHint と同じ式)。
	Vector2 MeasureKeyHint(const char* const* keys, int keyCount, const char* text);

	// 色を指定できる斜めの札(観戦中のHUD)。min〜max=外接矩形(DrawSlantButton と同じ形・傾き)。地は topRgb→bottomRgb の縦グラデーション、
	// 外側に暗い縁、内側に innerBorder の細い縁。alpha で全体を薄くする。選択・光彩・オレンジの印などの状態は持たない。
	void DrawSlantPlate(const Vector2& min, const Vector2& max, const Color& top, const Color& bottom, const Color& innerBorder, float alpha = 1.0f);

	// 矢印のキーアイコン(白い丸に暗い三角)。x=左端、cy=中心のy。Russo One は矢印の文字を持たないので、文字でなく三角で描く。
	void DrawArrowKeyCap(float x, float cy, bool pointRight, float alpha);
	float ArrowKeyCapWidth();	// DrawArrowKeyCap の幅(直径)

	// メンバー表(VS ボット設定の右側。段階2c)。見出し(例 "1 ON 1")、左に BLUE の帯、右に ORANGE の帯、間に VS、各帯の下に名前の行(暗い地+チーム色の縦線)。
	// 名前(日本語)は呼び出し側が渡す(このファイルは日本語の文字列を持たない)。行の数は blueCount / orangeCount(最大3)。
	struct MemberTableDesc {
		const char* title = "";						// 見出し(ASCII)
		const char* blueNames[3] = {};					// 青チームの名前(UTF-8)
		int blueCount = 0;
		const char* orangeNames[3] = {};
		int orangeCount = 0;
	};
	// titleCenterX / titleY = 見出しの中心(既定は VS ボット設定の位置)、scale = 大きさ(既定1)。既定値のままなら VS ボット設定の見た目と同じ
	// (ロード画面が中央に小さく出すために 2026-11-28 に足した。全部の座標と大きさを見出しの中心を基準に scale 倍する)。
	void DrawMemberTable(const MemberTableDesc& desc, float titleCenterX = Theme::kMemberCenterX, float titleY = Theme::kMemberTitleY, float scale = 1.0f);

	// リザルトの表(2026-11-17)。列は配列で渡す(今は PLAYER と GOALS。SHOTS・SAVES は集計ができたら列を足す)。
	// 先頭の列=名前(日本語の太字。残りの幅を使う)、2列目以降=数値(Russo One。固定幅、中央揃え)。文字列は呼び出し側が渡す(このファイルは日本語を持たない)。
	constexpr int kResultMaxColumns = 4;
	constexpr int kResultMaxRows = 6;
	struct ResultColumn {
		const char* header = "";	// 列の見出し(ASCII)
		float width = 0.0f;			// 2列目以降の幅[px]。先頭の列は残りの幅なので無視
	};
	struct ResultRow {
		bool orange = false;			// false=青チーム、true=オレンジチーム
		const char* cells[kResultMaxColumns] = {};	// 列ごとの文字(UTF-8)
	};
	struct ResultTableDesc {
		ResultColumn columns[kResultMaxColumns];
		int columnCount = 0;
		ResultRow rows[kResultMaxRows];
		int rowCount = 0;
	};
	void DrawResultTable(const ResultTableDesc& desc);

	// ロゴの置き場所(仮の表示)。透明PNGに差し替えるときは、この関数の中身を画像の描画に変える(矩形は UiTheme の kLogo*)。
	void DrawLogoPlaceholder();

	// ロゴ画像(段階2b)。最初の描画で assets/ui/overdrive_arena_logo.png を読む(ヘッドレスは描画しないので読まない)。
	// 読めなかったら、ログ(Ui)に1回だけ警告を出し、同じ位置・幅の仮の枠(DrawLogoPlaceholder相当)を描く(クラッシュしない)。
	// pos=基準点[仮想px]、width=幅[仮想px](高さは縦横比から)。
	void DrawLogo(const Vector2& pos, float width, Hud2D::HAlign align = Hud2D::HAlign::Left, float alpha = 1.0f);
	void ReleaseLogo();		// 何度呼んでも安全(シーンのdispose()から呼ぶ)
	bool IsLogoLoaded();	// 画像を読めているか(検証用)

	// 起動演出のアイコン(2026-12-07)。ロゴと同じ読み方(最初の描画で assets/ui/overdrive_arena_icon.png を読む。ミップの段は DrawImage が選ぶ)。
	// center=中心[仮想px]、alpha=濃さ。読めなかったら、ログ(Ui)に1回だけ警告を出し、山形の飾りとスピード線の仮の表示を描く。
	void DrawIcon(const Vector2& center, float alpha);
	void ReleaseIcon();		// 何度呼んでも安全(タイトルの dispose() から)
	bool IsIconLoaded();	// 画像を読めているか(検証用)
	bool IconTried();		// 読みを試したか(検証用。仮の表示のときは true かつ IsIconLoaded が false)

} // namespace Ui
