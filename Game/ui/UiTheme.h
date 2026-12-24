#pragma once
//==============================================================================
// UiTheme.h
//
//   共通のUI部品(UiParts)とメニューの配置(menu/MenuView)が使う、色・寸法・角度・光彩の層数の定数を1か所に集めたもの。
//   見た目を調整するときは、ここの値を変えてビルドし直す(ImGuiのスライダーにはしていない。保存対象にもしていない)。
//   寸法は 1920x1080 の仮想キャンバス(Hud2D)のピクセル。デザイン資料の目安どおりの値で、実機で見て調整する想定。
//==============================================================================
#include <cstdint>

namespace Ui {
namespace Theme {

	// --- 色(0xRRGGBB) ---------------------------------------------------------------
	constexpr uint32_t kBlue = 0x0B8CEB;
	constexpr uint32_t kBrightBlue = 0x5DC2FF;
	constexpr uint32_t kOrange = 0xFF7A1A;
	constexpr uint32_t kWhite = 0xFBFBFB;
	constexpr uint32_t kMetalShadow = 0xD5E0E8;	// 金属調の見出しの下側の色
	constexpr uint32_t kDark = 0x000E22;			// 暗色
	constexpr uint32_t kNavy = 0x0B2244;			// 非選択のボタン・箱の上側の地(暗い紺)
	constexpr uint32_t kSubText = 0xA9D4F5;			// 補足の行の文字(非選択)
	constexpr uint32_t kBorderLight = 0xB4E6FF;		// 選択中のボタンの内側の縁(明るい青)
	constexpr uint32_t kNavyBottom = 0x061630;		// 非選択のボタンの下側の地
	constexpr uint32_t kOrangeBright = 0xFFA24D;		// オレンジのボタン(選択中)の上側
	constexpr uint32_t kOrangeDeep = 0xC25A12;		// オレンジのボタン(非選択)の下側

	// --- 斜めの角度 -----------------------------------------------------------------
	constexpr float kSlantDegrees = 12.0f;
	constexpr float kSlantTan = 0.21256f;			// tan(12度)。ボタンの左右の辺のずれ = 高さ x これ。見出しのせん断も同じ値

	// --- 斜めのボタン ---------------------------------------------------------------
	constexpr int kGlowLayers = 4;					// 選択中の外側の光彩(拡大した半透明の層)の枚数
	constexpr float kGlowStep = 5.0f;				// 層ごとの広がり[px]
	constexpr float kGlowAlpha = 0.11f;				// いちばん内側の層の不透明度(外側ほど薄くなる)
	constexpr float kBorderDarkWidth = 6.0f;		// 二重の縁: 外側の暗い線
	constexpr float kBorderLightWidth = 2.5f;		// 二重の縁: 内側の明るい青の線
	constexpr float kBorderInset = 4.0f;			// 内側の線を内へ寄せる量
	constexpr float kOrangeMarkWidth = 16.0f;		// 選択中の左端のオレンジの印の太さ
	constexpr float kNormalFillAlpha = 0.92f;
	constexpr float kHoverFillAlpha = 0.30f;		// マウスが乗っている非選択のボタン(設定の枠のタブ)に重ねる明るい青の濃さ
	constexpr float kHoverBorderAlpha = 0.75f;		// 同じく、内側の明るい縁の濃さ
	constexpr float kDisabledAlpha = 0.35f;			// 無効(灰色)の項目の全体の薄さ
	constexpr float kButtonTextPad = 44.0f;			// 左寄せのとき、辺の斜めの分を除いた左の余白
	constexpr float kLabelSizeTall = 52.0f;			// 高いボタン(125px級)のラベル
	constexpr float kSubSizeTall = 30.0f;
	constexpr float kLabelSizeShort = 42.0f;		// 低いボタン(95px級)のラベル
	constexpr float kSubSizeShort = 26.0f;
	constexpr float kTallButtonHeight = 110.0f;		// これ以上の高さを「高いボタン」として文字を大きくする

	// --- 角を切った箱 ----------------------------------------------------------------
	constexpr float kCutCorner = 34.0f;				// 左上と右下を斜めに切る量
	constexpr float kBoxLineWidth = 3.5f;
	constexpr int kBoxGlowLayers = 3;
	constexpr float kBoxGlowStep = 4.0f;
	constexpr float kBoxGlowAlpha = 0.10f;
	constexpr float kBoxFillAlpha = 0.95f;

	// --- 見出し ----------------------------------------------------------------------
	constexpr float kHeadingOutline = 6.0f;			// 青い縁取りの太さ(大きさ84基準。小さい見出しは比例して細くする)
	constexpr float kHeadingGlowAlpha = 0.07f;		// 光彩(縁取りを太くして重ねる)の不透明度。縁取りの重ね描きは同じ所で足し算になるので小さい
	constexpr float kHeadingGlowExtra1 = 12.0f;
	constexpr float kHeadingGlowExtra2 = 6.0f;

	// --- 見出しの下の飾り(山形の台座) -----------------------------------------------
	constexpr float kChevronWidth = 360.0f;
	constexpr float kChevronBlueHeight = 12.0f;
	constexpr float kChevronOrangeHeight = 5.0f;
	constexpr float kChevronInset = 26.0f;			// 下辺が上辺より左右へ縮む量

	// --- ボタンガイド ----------------------------------------------------------------
	constexpr float kGuideCircleRadius = 22.0f;
	constexpr float kGuideKeySize = 30.0f;
	constexpr float kGuideTextSize = 30.0f;
	constexpr float kGuideItemGap = 52.0f;
	constexpr float kGuideBandHeight = 96.0f;		// 画面下部の暗い帯(セレクト)
	constexpr float kGuideBandAlpha = 0.72f;

	// --- スピード線(画面の端から伸びる細い横線) --------------------------------------
	struct SpeedLine {
		float y;			// 仮想キャンバスのy
		float length;		// 端からの長さ
		float thickness;
		bool orange;		// false=青
		bool fromRight;		// true=右端から、false=左端から
		float alpha;		// 端での不透明度(内側へ向かって0になる)
	};
	constexpr SpeedLine kSelectSpeedLines[] = {
		{ 118.0f, 760.0f, 3.0f, false, true, 0.55f },
		{ 150.0f, 520.0f, 2.0f, true, true, 0.50f },
		{ 196.0f, 880.0f, 3.0f, false, true, 0.45f },
		{ 868.0f, 700.0f, 3.0f, false, true, 0.50f },
		{ 902.0f, 960.0f, 2.0f, true, true, 0.45f },
		{ 944.0f, 540.0f, 3.0f, false, true, 0.55f },
	};

	// --- ロゴの置き場所(今は仮の表示。透明PNGに差し替えるときは UiParts.cpp の DrawLogoPlaceholder の中身を、この矩形へ画像を描く処理にする) ---
	constexpr float kLogoLeft = 96.0f;
	constexpr float kLogoTop = 44.0f;
	constexpr float kLogoWidth = 520.0f;
	constexpr float kLogoHeight = 150.0f;

	// --- ロゴ画像(段階2b。assets/ui/overdrive_arena_logo.png、1604x656の透明PNG) ----------------
	constexpr const char* kLogoImagePath = "assets/ui/overdrive_arena_logo.png";
	constexpr float kLogoAspect = 656.0f / 1604.0f;		// 高さ/幅(置き場所の仮の枠の高さにも使う)
	constexpr float kSelectLogoWidth = 390.0f;			// セレクト: 左上のロゴの幅(左上は kLogoLeft / kLogoTop)

	// --- 起動演出のアイコン(2026-12-07。assets/ui/overdrive_arena_icon.png、背景が透明のPNG。ユーザーが用意する) ----------------
	// 画像が無いあいだは、山形の飾りとスピード線の仮の表示を同じ中心に描く(UiParts の DrawIcon)。
	constexpr const char* kIconImagePath = "assets/ui/overdrive_arena_icon.png";
	constexpr float kTitleIconCenterX = 960.0f;			// アイコンの中心(仮想キャンバス)
	constexpr float kTitleIconCenterY = 540.0f;
	constexpr float kTitleIconWidth = 360.0f;			// アイコンの幅(高さは画像の縦横比から)
	constexpr float kTitleIconMaxHeight = 360.0f;		// 縦長の画像のときの高さの上限
	constexpr float kIconPlaceholderChevronWidth = 260.0f;	// 仮の表示: 山形の飾りの幅
	constexpr float kIconPlaceholderLineLength = 300.0f;		// 仮の表示: 左右のスピード線の長さ

	// --- タイトル画面(段階2b) ---------------------------------------------------------
	constexpr float kTitleLogoWidth = 1240.0f;			// 中央のロゴの幅(高さは縦横比から約507px)
	constexpr float kTitleLogoTop = 190.0f;
	constexpr float kTitlePromptY = 790.0f;				// "PRESS ANY BUTTON" の中心のy
	constexpr float kTitlePromptSize = 52.0f;
	constexpr float kTitlePromptSpacing = 6.0f;
	constexpr float kTitleDecoY = 850.0f;				// 点滅する文字の下の飾り線(青→オレンジ)の中心のy
	constexpr float kTitleDecoWidth = 560.0f;
	constexpr float kTitleDecoThickness = 3.0f;
	constexpr float kTitleBandTop = 130.0f;				// 中央の暗転の帯: 上端(ここから濃くなり始める)
	constexpr float kTitleBandBottom = 960.0f;			// 下端(ここで消え切る)
	constexpr float kTitleBandFade = 190.0f;			// 上下の、濃さが変わる区間の高さ
	constexpr float kTitleBandAlpha = 0.25f;			// 帯の中央の黒(暗色)の不透明度(2026-12-14 に実機で見比べて 0.58→0.25。ユーザーの決定。使うのはタイトルの帯だけ)
	// 画面に入るときのフェードの大きな薄い画面名(2026-12-16、⑥の段階2=E。VS BOT・GOAL EXPLOSION・RESULTS)。大きさと不透明度は保存項目
	// (Menu.ini のツリー MenuScreenFade の NameSize・NameAlpha)。位置と幅の上限はここ。上部に右寄せ。
	constexpr float kScreenNameRight = 1864.0f;			// 右端(右寄せの基準)
	constexpr float kScreenNameTop = 0.0f;				// 行の上端
	constexpr float kScreenNameMaxWidth = 1300.0f;		// 幅の上限。超えるときは大きさを縮めて収める
	constexpr uint32_t kScreenFadeBackdrop = 0x000E22;	// 入るときに 3D の背景に重ねる暗い紺(暗色 kDark と同じ)
	constexpr float kTitleBlinkPeriod = 1.6f;			// 点滅の周期[秒](なめらかなcos。目安)
	constexpr float kTitleBlinkMin = 0.35f;				// 点滅の明るさの下限
	constexpr float kTitleBlinkMax = 1.0f;				// 上限
	constexpr float kTitleBlinkMaxDelta = 0.1f;			// 時間の積算で、1フレームに進める上限[秒](止まった後に急に進まないため)
	constexpr float kVersionRightMargin = 48.0f;		// バージョン表記(右下): 右端からの余白
	constexpr float kVersionBottomMargin = 36.0f;		// 下端からの余白
	constexpr float kVersionSize = 30.0f;
	constexpr float kVersionAlpha = 0.75f;
	constexpr SpeedLine kTitleSpeedLines[] = {			// ロゴの左右(左=画面の左端から、右=右端から)
		{ 300.0f, 560.0f, 3.0f, false, false, 0.55f },
		{ 352.0f, 400.0f, 2.0f, true,  false, 0.50f },
		{ 436.0f, 640.0f, 3.0f, false, false, 0.45f },
		{ 560.0f, 480.0f, 3.0f, true,  false, 0.50f },
		{ 300.0f, 560.0f, 3.0f, true,  true,  0.55f },
		{ 352.0f, 400.0f, 2.0f, false, true,  0.50f },
		{ 436.0f, 640.0f, 3.0f, true,  true,  0.45f },
		{ 560.0f, 480.0f, 3.0f, false, true,  0.50f },
	};

	// --- セレクトの左側の暗転(左端が濃く、右へ消える) ----------------------------------------
	constexpr float kSelectDimWidth = 1150.0f;
	constexpr float kSelectDimAlpha = 0.62f;

	// --- 配置: セレクト(左側の縦並び) -------------------------------------------------
	constexpr float kScreenButtonWidth = 830.0f;
	constexpr float kScreenButtonHeight = 110.0f;	// 2026-11-26: 5つ目の項目(ゴール爆発)を足したので125→110(下端936。下のガイド帯は984から)
	constexpr float kScreenButtonGap = 14.0f;		// 同じく20→14(リザルトの CenterList も使うが、ボタンが1つなので見た目は変わらない)
	constexpr float kScreenLeft = 100.0f;
	constexpr float kScreenHeadingX = 112.0f;
	constexpr float kScreenHeadingY = 252.0f;
	constexpr float kScreenHeadingSize = 50.0f;
	constexpr float kScreenHeadingSpacing = 14.0f;	// 文字の間隔の広げ幅[px]
	constexpr float kScreenListTop = 330.0f;

	// --- 配置: VS ボット設定(段階2c。左=チーム人数とモード、右=メンバー表と試合開始) ---------------
	constexpr float kSetupLeft = 100.0f;
	constexpr float kSetupDecoBlueY = 188.0f;		// 見出しの上の飾り線(画面の左端から伸びる)
	constexpr float kSetupDecoBlueLength = 640.0f;
	constexpr float kSetupDecoBlueThickness = 4.0f;
	constexpr float kSetupDecoOrangeY = 201.0f;
	constexpr float kSetupDecoOrangeLength = 420.0f;
	constexpr float kSetupDecoOrangeThickness = 3.0f;
	constexpr float kSetupFirstTop = 296.0f;		// 最初の小見出しのブロックの上端
	constexpr float kSetupSectionLabelOffset = 24.0f;	// ブロックの上端から小見出し(TEAM SIZE / MODE)の中心まで
	constexpr float kSetupSectionLabelSize = 30.0f;	// 小見出しの大きさ(英語。間隔を広げた斜体の明るい青)
	constexpr float kSetupSectionLabelSpacing = 8.0f;
	constexpr float kSetupSectionHeight = 56.0f;		// 小見出しのブロックの高さ(その下からボタン)
	constexpr float kSetupTeamButtonWidth = 220.0f;	// チーム人数の横並びのボタン
	constexpr float kSetupTeamButtonHeight = 100.0f;
	constexpr float kSetupTeamButtonGap = 20.0f;
	constexpr float kSetupSectionGap = 40.0f;		// 小見出しのブロックの下の余白
	constexpr float kSetupModeWidth = 720.0f;		// モードの縦並びの大きなボタン
	constexpr float kSetupModeHeight = 130.0f;
	constexpr float kSetupModeGap = 20.0f;
	constexpr float kSetupStartCenterX = 1430.0f;	// 試合開始(オレンジ。メンバー表の下)
	constexpr float kSetupStartTop = 720.0f;
	constexpr float kSetupStartWidth = 590.0f;
	constexpr float kSetupStartHeight = 110.0f;
	constexpr float kSetupLeftDimWidth = 1000.0f;	// 左のメニューの下の暗転(左端が濃く、右へ消える)
	constexpr float kSetupRightDimStart = 900.0f;	// 右のメンバー表の下の暗転(ここから濃くなり始める)
	constexpr float kSetupRightDimFull = 1000.0f;	// ここから右端まで一定
	constexpr float kSetupDimAlpha = 0.62f;

	// --- 配置: ゴール爆発の種類を選ぶ画面(2026-11-26。Style::KindList。左に11行の縦並び、右はプレビュー) ---------------
	// 見出しと飾り線は VS ボット設定と同じ部品で、11行が入るよう全体を上へ寄せる(飾り線は kSetupDeco* を kKindDecoOffsetY だけずらす)。
	constexpr float kKindHeadingY = 200.0f;			// 見出し GOAL EXPLOSION の中心
	constexpr float kKindDecoOffsetY = kKindHeadingY - kScreenHeadingY;	// 飾り線のずらし(VS ボット設定の見出しとの位置関係を保つ)
	constexpr float kKindLeft = 100.0f;
	constexpr float kKindButtonWidth = 560.0f;
	constexpr float kKindButtonHeight = 58.0f;
	constexpr float kKindButtonGap = 6.0f;
	constexpr float kKindListTop = 250.0f;			// 11行で下端は948(下のガイド帯は984から)
	constexpr float kKindDimWidth = 980.0f;			// 左の一覧の下の暗転(左端が濃く、右へ消える)
	constexpr float kKindDimAlpha = 0.62f;
	// 右上の「再生中」の表示(シーンが背景として描く)
	constexpr float kKindNowRight = 1830.0f;		// 右端
	constexpr float kKindNowLabelY = 112.0f;		// 英語の小見出し(NOW PLAYING)の中心
	constexpr float kKindNowLabelSize = 30.0f;
	constexpr float kKindNowNameY = 170.0f;			// 日本語の「再生中:○○」の中心
	constexpr float kKindNowNameSize = 48.0f;
	constexpr float kKindNowDimLeft = 1240.0f;		// 右上の文字の下の暗い帯(左端は透明)
	constexpr float kKindNowDimTop = 64.0f;
	constexpr float kKindNowDimBottom = 214.0f;
	constexpr float kKindNowDimAlpha = 0.55f;

	// --- メンバー表(VS ボット設定の右側) -------------------------------------------------
	constexpr float kMemberCenterX = 1430.0f;
	constexpr float kMemberTitleY = 252.0f;			// 見出し(1 ON 1)の中心のy
	constexpr float kMemberTitleSize = 44.0f;
	constexpr float kMemberTitleSpacing = 8.0f;
	constexpr float kMemberBandTop = 312.0f;			// BLUE / ORANGE の帯
	constexpr float kMemberBandHeight = 50.0f;
	constexpr float kMemberBandWidth = 355.0f;
	constexpr float kMemberColumnOffset = 250.0f;	// 帯の中心の、メンバー表の中心からの左右のずれ(間に VS を置く)
	constexpr float kMemberBandTextSize = 30.0f;
	constexpr float kMemberVsSize = 66.0f;
	constexpr float kMemberRowTop = 380.0f;			// 名前の行(最初の行の上端)
	constexpr float kMemberRowHeight = 62.0f;
	constexpr float kMemberRowGap = 12.0f;
	constexpr float kMemberRowTextSize = 32.0f;
	constexpr float kMemberRowLine = 6.0f;			// 行の左のチーム色の縦線の太さ
	constexpr float kMemberRowAlpha = 0.88f;

	// --- 配置: 中央の縦並び(リザルト。見出し・箱は無く、ボタンだけを置き換える。使うのはリザルトだけ) ------------
	constexpr float kCenterListTop = 884.0f;			// ボタンの上端(画面の一番下に置く。2026-11-17: 520→884)
	constexpr float kCenterListButtonWidth = 640.0f;
	constexpr float kCenterListButtonHeight = 104.0f;

	// --- リザルト画面(2026-11-17。ResultScene。寸法は実機で見て調整する想定) ---------------------------
	constexpr float kResultBandHalfFlat = 400.0f;		// 中央の暗転の帯: 中心から左右へ、濃さが一定の半幅
	constexpr float kResultBandFade = 380.0f;			// その外側で、薄くなって消える幅
	constexpr float kResultBandAlpha = 0.62f;			// 帯の濃さ(暗色の不透明度)
	constexpr float kResultHeadingY = 150.0f;			// BLUE WINS / ORANGE WINS / DRAW の中心のy
	constexpr float kResultHeadingSize = 150.0f;		// 144px(焼き込みの最大)を超えるので、少し拡大される(ぼやけ具合は実機で判断)
	constexpr float kResultLineGap = 56.0f;				// 見出しの左右端から横線までの余白
	constexpr float kResultLineLength = 560.0f;			// 横線の長さ(見出しから離れるほど薄くなる)
	constexpr float kResultLineThickness = 5.0f;
	constexpr float kResultLineAlpha = 0.9f;
	constexpr float kResultDrawGlowAlpha = 0.05f;		// 引き分けの見出しの光彩(白っぽく控えめ)
	constexpr float kResultScoreY = 312.0f;				// 最終スコア(BLUE  3 - 2  ORANGE)の中心のy
	constexpr float kResultScoreSize = 120.0f;
	constexpr float kResultScoreLabelSize = 44.0f;
	constexpr float kResultScoreLabelOffset = 430.0f;	// BLUE / ORANGE のラベルの、中心からの左右のずれ
	constexpr float kResultTableCenterX = 960.0f;
	constexpr float kResultTableWidth = 1000.0f;
	constexpr float kResultTableHeaderTop = 410.0f;		// 列の見出し(PLAYER / GOALS)の上端
	constexpr float kResultTableHeaderHeight = 44.0f;
	constexpr float kResultTableHeaderSize = 30.0f;
	constexpr float kResultTableRowsTop = 464.0f;		// 最初の行の上端
	constexpr float kResultRowGap = 10.0f;
	constexpr float kResultRowHeightBig = 84.0f;		// 行が2つ以下
	constexpr float kResultRowHeightMid = 68.0f;		// 4つ以下
	constexpr float kResultRowHeightSmall = 56.0f;		// 5〜6
	constexpr float kResultRowLine = 10.0f;				// 左のチーム色の縦線の太さ
	constexpr float kResultRowAlpha = 0.86f;
	constexpr float kResultRowNameSize = 38.0f;
	constexpr float kResultRowValueSize = 46.0f;
	constexpr float kResultNamePad = 34.0f;				// 縦線から名前までの余白
	constexpr uint32_t kResultBlueRowLeft = 0x0A5CB0;		// 青チームの行の地(左→右)
	constexpr uint32_t kResultBlueRowRight = 0x0B2850;
	constexpr uint32_t kResultBlueRowLine = 0x063A78;		// 濃い青の縦線
	constexpr uint32_t kResultOrangeRowLeft = 0xB4500E;		// オレンジチームの行の地(左→右)
	constexpr uint32_t kResultOrangeRowRight = 0x45220C;
	constexpr uint32_t kResultOrangeRowLine = kOrange;		// オレンジの縦線

	// --- 配置: ポーズの箱 ------------------------------------------------------------
	constexpr float kPauseBoxWidth = 760.0f;
	constexpr float kPauseBoxMinHeight = 660.0f;	// 見出しのあるページ(ポーズ本体)の高さ
	constexpr float kPauseButtonWidth = 570.0f;
	constexpr float kPauseButtonHeight = 95.0f;
	constexpr float kPauseButtonGap = 24.0f;
	constexpr float kPauseTopPad = 54.0f;
	constexpr float kPauseHeadingBlock = 150.0f;	// 見出し+山形の高さ(余白を含む)
	constexpr float kPauseMessageBlock = 130.0f;
	constexpr float kPauseGuideBlock = 96.0f;		// 箱の下部のボタンガイドの高さ(余白を含む)
	constexpr float kPauseHeadingSize = 88.0f;
	constexpr float kPauseMessageSize = 38.0f;
	constexpr float kPauseTitleSize = 70.0f;		// 英語の見出しが無いページの日本語の見出し(従来の表示)

	// --- 配置: 設定の枠(大きな角切りの箱+タブ。ポーズ・セレクトの上に重ねる) ---------------
	constexpr float kSettingsBoxWidth = 1660.0f;
	constexpr float kSettingsBoxHeight = 910.0f;
	constexpr float kSettingsPad = 64.0f;			// 箱の左右の内側の余白
	constexpr float kSettingsHeadingSize = 64.0f;
	constexpr float kSettingsHeadingY = 66.0f;		// 箱の上端から見出しの中心まで
	constexpr float kSettingsTabTop = 128.0f;		// 箱の上端からタブの上端まで
	constexpr float kSettingsTabHeight = 76.0f;
	constexpr float kSettingsTabWidth = 300.0f;		// タブの幅の最大。実際の幅はタブの数から決まる(MenuView。5つで292。2026-12-05)
	constexpr float kSettingsTabGap = 18.0f;
	constexpr float kSettingsFrameTop = 236.0f;		// 箱の上端から左右の枠の上端まで
	constexpr float kSettingsFrameBottomPad = 138.0f;	// 箱の下端から左右の枠の下端まで(ボタンガイドの場所)
	constexpr float kSettingsLeftWidth = 680.0f;	// 左の枠(項目)の幅。右の枠(説明)は残り
	constexpr float kSettingsFrameGap = 28.0f;
	constexpr float kSettingsFrameAlpha = 0.55f;	// 枠の地(暗色)の不透明度
	constexpr float kSettingsFrameLine = 2.0f;
	constexpr float kSettingsUnderDim = 0.62f;		// 親ページを暗くする黒の不透明度

	// 設定の行(段階5a。左の枠の中。行は上から詰めて並べる。枠は536px高)
	constexpr float kSettingsRowHeight = 80.0f;
	constexpr float kSettingsRowGap = 6.0f;
	constexpr float kSettingsRowTopPad = 12.0f;		// 枠の上端から最初の行まで
	constexpr float kSettingsRowSidePad = 10.0f;	// 枠の左右から行まで
	constexpr float kSettingsRowTextPad = 22.0f;	// 行の左端から文字・バーまで
	constexpr float kSettingsRowLabelSize = 30.0f;
	constexpr float kSettingsRowLabelMinSize = 24.0f;	// ラベルが幅に入らないときに縮める下限(2026-12-05。入るラベルは kSettingsRowLabelSize のまま)
	constexpr float kSettingsRowLabelGap = 16.0f;		// ラベルの右端と ‹ (Toggle / Choice)・値(Slider)の間に空ける幅
	constexpr float kSettingsRowValueSize = 34.0f;	// 値の数字(Russo One)の大きさ
	constexpr float kSettingsRowBarHeight = 10.0f;
	constexpr float kSettingsRowBarBottomPad = 14.0f;	// 行の下端からバーの下端まで
	constexpr float kSettingsRowBarHitPad = 14.0f;	// バーの上下にはみ出させるクリックの範囲(バーの帯)
	constexpr float kSettingsRowArrowWidth = 56.0f;	// ‹ › のクリックの幅
	constexpr float kSettingsRowChoiceValueWidth = 170.0f;	// Toggle / Choice の値の表示の幅(‹ と › の間)
	constexpr float kSettingsRowAccentWidth = 7.0f;	// 選択中の行の左端のオレンジの印の幅
	constexpr uint32_t kSettingsBarTrack = 0x16314F;	// バーの空の部分
	// 右の枠(説明)
	constexpr float kSettingsDescPad = 40.0f;
	constexpr float kSettingsDescHeadingSize = 44.0f;
	constexpr float kSettingsDescLineWidth = 120.0f;	// 見出しの下のオレンジの短い線の長さ
	constexpr float kSettingsDescLineThickness = 6.0f;
	constexpr float kSettingsDescTextSize = 30.0f;
	constexpr float kSettingsDescLineHeight = 48.0f;
	// 「操作」タブ(キーの割り当て。段階5b): 左の枠を広げ(キーボードと Xbox の2つのセルが入る幅)、右の枠の説明は残りの幅。1行に2つのセル。行が多いのでスクロールする。
	constexpr float kSettingsBindLeftWidth = 980.0f;		// 操作タブの左の枠の幅(ほかのタブは kSettingsLeftWidth)
	constexpr float kSettingsBindHeaderHeight = 44.0f;		// 左の枠の上端の、列の見出し(キーボード / Xbox)の高さ
	constexpr float kSettingsBindRowHeight = 64.0f;
	constexpr float kSettingsBindRowGap = 6.0f;
	constexpr int kSettingsBindVisibleRows = 6;				// いちどに見える行数(残りはスクロール)
	constexpr float kSettingsBindCellOffset0 = 290.0f;		// 行の左端から、キーボードのセルの左端まで
	constexpr float kSettingsBindCellOffset1 = 620.0f;		// 行の左端から、Xbox のセルの左端まで
	constexpr float kSettingsBindCellWidth = 310.0f;
	constexpr float kSettingsBindCellPad = 8.0f;			// セルの上下の余白(行の高さの内側)
	constexpr float kSettingsBindCellTextSize = 28.0f;
	constexpr float kSettingsBindHeaderTextSize = 24.0f;
	constexpr uint32_t kSettingsBindDuplicate = 0xFF4D4D;	// 「重複」の印の赤
	constexpr float kSettingsBindDuplicateSize = 26.0f;	// 「重複」の印の文字の大きさ(仮想px。2026-11-18に20→26)
	constexpr float kSettingsBindScrollBarWidth = 8.0f;		// スクロールの目印(左の枠の右端の細い帯)
	constexpr float kSettingsBindBlinkPeriod = 0.9f;		// 割り当て待ちのセルの点滅の周期[s]

	// --- スコアボード(試合中の画面の上の中央。hud/elements/ScoreboardHud。実機で見て調整する) --------------------
	constexpr float kScoreboardTop = 25.0f;			// 画面(仮想キャンバス)の上端から
	constexpr float kScoreboardHeight = 92.0f;
	constexpr float kScoreboardSideWidth = 150.0f;	// 青・オレンジの面の幅
	constexpr float kScoreboardTimeWidth = 230.0f;	// 時間の面の幅(全体 150+230+150 = 530)
	constexpr float kScoreboardSlantTan = kSlantTan;	// 青の左の辺は「\」(上端が左)、オレンジの右の辺は「/」(上端が右)。全体が上辺の長い台形(上辺=全幅530、下辺=全幅-傾き2つ分)。傾きの大きさだけをここで決める
	constexpr float kScoreboardScoreSize = 72.0f;	// 得点の数字の大きさ
	constexpr float kScoreboardClockSize = 64.0f;	// 時間の数字の大きさ(分が2桁でも面に収まる大きさ。収まらなければ自動で縮める)
	constexpr float kScoreboardDigitOutline = 3.0f;
	constexpr float kScoreboardPad = 8.0f;			// 面の内側の余白(文字がはみ出さないための余裕)
	constexpr uint32_t kScoreboardBlueTop = 0x2AA6FF;		// 青の面(上→下)
	constexpr uint32_t kScoreboardBlueBottom = 0x0A5CB0;
	constexpr uint32_t kScoreboardOrangeTop = 0xFF9A3D;		// オレンジの面(上→下)
	constexpr uint32_t kScoreboardOrangeBottom = 0xC25A12;
	constexpr float kScoreboardTimeAlpha = 0.94f;			// 時間の面(kNavy→kDark)の不透明度
	constexpr float kScoreboardPlateWidth = 300.0f;			// 下の台形の札
	constexpr float kScoreboardPlateHeight = 30.0f;
	constexpr float kScoreboardPlateInset = 14.0f;			// 下辺が上辺より左右へ縮む量
	constexpr float kScoreboardPlateAlpha = 0.88f;
	constexpr float kScoreboardLabelSize = 18.0f;			// モード名の大きさ
	constexpr float kScoreboardLabelSpacing = 5.0f;			// モード名の文字の間隔
	constexpr float kLegendX = 40.0f;						// 左上の凡例(VS ボットだけ)
	constexpr float kLegendY = 36.0f;
	constexpr float kLegendWidth = 176.0f;
	constexpr float kLegendHeight = 38.0f;
	constexpr float kLegendGap = 6.0f;
	constexpr float kLegendBarWidth = 7.0f;					// 左のチーム色の縦線
	constexpr float kLegendTextSize = 24.0f;
	constexpr float kLegendAlpha = 0.78f;
	// 左上のキー操作ヒント(トレーニングのリセット。凡例と同じ場所。キーアイコンはボタンガイドと同じ丸)
	constexpr float kKeyHintX = 40.0f;
	constexpr float kKeyHintY = 36.0f;
	constexpr float kKeyHintPad = 10.0f;					// 札の内側の余白
	constexpr float kKeyHintKeyGap = 10.0f;					// キーアイコンどうしの間隔
	constexpr float kKeyHintTextGap = 16.0f;				// 最後のキーアイコンと説明の間隔
	constexpr float kKeyHintTextSize = 30.0f;					// ボタンガイドの説明(kGuideTextSize)と同じ
	constexpr float kKeyHintAlpha = 0.78f;

	// ---- 観戦中のHUD(hud/elements/SpectateHud。左上の SPECTATING の札、下の中央の追っている対象の札、操作の案内) ----
	// 左上の札(位置は凡例・リセット表示と同じ。観戦ではそれらを出さない)
	constexpr float kSpectBannerX = 40.0f;
	constexpr float kSpectBannerY = 36.0f;
	constexpr float kSpectBannerWidth = 320.0f;
	constexpr float kSpectBannerHeight = 58.0f;
	constexpr float kSpectBannerDotRadius = 9.0f;			// オレンジの丸の印
	constexpr float kSpectBannerTextSize = 28.0f;
	constexpr float kSpectBannerTextSpacing = 7.0f;
	constexpr float kSpectBannerAlpha = 0.92f;
	// 下の中央の札(斜めの札)
	constexpr float kSpectPlateWidth = 460.0f;
	constexpr float kSpectPlateHeight = 110.0f;
	constexpr float kSpectPlateTop = 856.0f;				// 上端(仮想キャンバス。案内の行まで含めて画面の下端に収まる)
	constexpr float kSpectPlateAlpha = 0.94f;
	constexpr float kSpectFollowLabelSize = 22.0f;			// 「FOLLOWING」
	constexpr float kSpectFollowLabelSpacing = 6.0f;
	constexpr float kSpectNameSize = 50.0f;					// 「ボット N」(日本語の太字)
	constexpr float kSpectBallLabelSize = 54.0f;			// 「BALL CAM」
	constexpr float kSpectBallLabelSpacing = 5.0f;
	constexpr float kSpectArrowGap = 26.0f;					// 札の左右の端と ← → のキーアイコンの間隔
	constexpr uint32_t kSpectBlueBorder = 0xA9DEFF;			// 青い札の内側の縁
	constexpr uint32_t kSpectOrangeBorder = 0xFFE2C4;		// オレンジの札の内側の縁
	// 操作の案内(札の下)
	constexpr float kSpectGuideGap = 20.0f;					// 札の下端と案内の上端の間隔
	// 切り替えの見せ方(実時間のdt。ポーズ中は止まる)
	constexpr float kSpectColorBlendSeconds = 0.4f;			// 札の地の色(チーム色⇔中立)。カメラのブレンドと同じ長さ
	constexpr float kSpectTextFadeSeconds = 0.2f;			// 名前・案内のフェードイン
	constexpr float kSpectArrowFadeSeconds = 0.2f;			// ← → のキーアイコンの出入り
	// 観戦の帯(2026-12-15、観戦カメラの作り直しの段階3。下の中央の横一列の札。並び=青のボット→オレンジのボット→ディレクター→オートカム)。
	// 置き場所: ブーストUI(右下。輪の外側は x 約1620 から)・スコアボード(上)・キックオフのカウントダウン(中央 y 430)・オーバータイムの告知(y 245)と
	// 重ならない、画面の下の中央。8枚(3v3)で帯の幅 1162、両端の LB・RB を足しても x 約311〜1609。リプレイの表示とは同時に出ない(リプレイ中は観戦の HUD を隠す)。
	constexpr float kSpectBandTop = 942.0f;					// 札の上端
	constexpr float kSpectBandPlateWidth = 140.0f;
	constexpr float kSpectBandPlateHeight = 46.0f;
	constexpr float kSpectBandGap = 6.0f;					// 札と札の間
	constexpr float kSpectBandTextSize = 22.0f;				// 札の名前(日本語の太字。入らなければ小さくする)
	constexpr float kSpectBandTextMinSize = 14.0f;
	constexpr float kSpectBandAlpha = 0.94f;
	constexpr uint32_t kSpectBandGrayTop = 0x6B7380;		// ディレクター・オートカムの灰色の札(上→下)
	constexpr uint32_t kSpectBandGrayBottom = 0x3A404A;
	constexpr uint32_t kSpectBandGrayBorder = 0xC8CED6;
	constexpr uint32_t kSpectBandSelectedTop = 0xFFFFFF;	// 選んでいる札は白(文字は暗色 kDark)
	constexpr uint32_t kSpectBandSelectedBottom = 0xDCE6EF;
	constexpr uint32_t kSpectBandSelectedBorder = 0xFFFFFF;
	constexpr float kSpectBandKeyGap = 8.0f;				// 札の下端と数字キーのキーアイコンの間(キーボードの表記)
	constexpr float kSpectBandLbRbGap = 12.0f;				// 帯の端と LB・RB のキーアイコンの間(コントローラーの表記)
	constexpr float kSpectBandTitleGap = 14.0f;				// 札の上端と、カメラの印・名前の行の下端の間
	constexpr float kSpectBandTitleSize = 30.0f;			// 選んでいるものの名前(日本語の太字)
	constexpr float kSpectBandIconWidth = 34.0f;			// カメラの印(本体)
	constexpr float kSpectBandIconHeight = 22.0f;
	// --- キックオフのカウントダウン(⑦。hud/elements/KickoffCountdownHud。画面の中央の「3・2・1」と「GO!」) ---
	// 金属調の見出し(Ui::DrawHeading の Metal)と同じ描き方。数字は青い縁取りと光彩、GO! はオレンジの縁取りと光彩。
	// 時間はゲームの時間(HudSnapshot の残り秒・GO からの秒)で決めるので、ポーズ中は止まる。
	constexpr float kKickoffY = 430.0f;						// 文字の中心のy(画面の中央より少し上。GOAL! は y=410)
	constexpr float kKickoffSize = 210.0f;					// 文字の大きさ。Russo One の焼き込み(最大144px)を拡大するので、GOAL!(220)と同じ程度にぼやける
	constexpr float kKickoffFadeInStartAlpha = 0.4f;		// 出た瞬間の不透明度(最初のフレームから見える。音と同じ瞬間)
	constexpr float kKickoffFadeInSeconds = 0.06f;			// そこから1まで上がる時間
	constexpr float kKickoffDigitPopScale = 1.35f;			// 数字が出た瞬間の大きさ(倍率)。そこから1へ縮む
	constexpr float kKickoffDigitPopSeconds = 0.22f;		// 縮む時間(終わりがゆっくりの曲線)
	constexpr float kKickoffGoSeconds = 0.8f;				// GO! を出す長さ
	constexpr float kKickoffGoPopScale = 1.5f;				// GO! が出た瞬間の大きさ
	constexpr float kKickoffGoPopSeconds = 0.18f;
	constexpr float kKickoffGoFadeSeconds = 0.3f;			// 最後のこの時間で薄くなって消える
	constexpr float kKickoffGoExitScale = 1.12f;			// 消えるときに少し広がる(最後の倍率)
	constexpr uint32_t kKickoffGoOutline = kOrange;			// GO! の縁取り・光彩の色
	constexpr float kKickoffGoOutlineAlpha = 0.95f;

	// ---- オーバータイムの告知(hud/elements/OvertimeBannerHud。2026-12-06、⑦)----
	// オーバータイムの最初の(ただ1回の)キックオフのカウントダウンの間、数字の上に「OVERTIME」を出し、GO で消す。縁取りと光彩は GO! と同じオレンジ。
	constexpr float kOvertimeBannerY = 245.0f;				// 文字の中心のy(数字は kKickoffY=430。GO! が大きく出る瞬間(1.5倍)の光彩と触れない高さ。y=262 では触れた)
	constexpr float kOvertimeBannerSize = 104.0f;			// 文字の大きさ
	constexpr float kOvertimeBannerPopScale = 1.25f;		// 出た瞬間の大きさ(倍率)。そこから1へ縮む(出方と不透明度の上がり方は数字と同じ曲線・kKickoffFadeIn*)
	constexpr float kOvertimeBannerPopSeconds = 0.25f;
	constexpr float kOvertimeBannerFadeOutSeconds = 0.25f;	// GO からこの時間で消える
	constexpr float kOvertimeBannerExitScale = 1.08f;		// 消えるときに少し広がる(最後の倍率)

	// ---- リザルトのオーバータイムの表示(scene/ResultScene。2026-12-06、⑦)----
	constexpr float kResultOvertimeY = 382.0f;				// 「OVERTIME +1:23」の中心のy(最終スコア kResultScoreY=312 と表の見出し kResultTableHeaderTop=410 の間)
	constexpr float kResultOvertimeSize = 34.0f;
	constexpr float kResultOvertimeSpacing = 4.0f;			// 文字の間隔

	// --- リプレイ中の画面(⑦の A。hud/elements/ReplayHud。2026-11-24) ---
	// 暗転(黒の不透明度)の時間。ゲームの時間(HudSnapshot の値)から計算するので、ポーズ中は止まる。
	constexpr float kReplayStartFadeOutSeconds = 0.25f;		// 演出の最後のこの時間で黒へ(リプレイに入るときだけ)
	constexpr float kReplayStartFadeInSeconds = 0.4f;		// リプレイの最初のこの時間で黒から明ける
	constexpr float kReplayEndFadeOutSeconds = 0.3f;		// リプレイの最後のこの時間で黒へ(最後まで見たとき)
	constexpr float kReplayEndFadeInSeconds = 0.35f;		// リプレイの後のキックオフの最初のこの時間で明ける(飛ばしたときも)
	// 画面の下の暗さ(下から上へ薄くなる縦のグラデーション。画面の左右の端まで)
	constexpr float kReplayShadeTop = 600.0f;				// ここ(仮想y)で透明
	constexpr float kReplayShadeAlpha = 0.72f;				// 画面の下端の不透明度(kDark)
	// 左下の REPLAY の札(観戦の SPECTATING の札と同じ形)
	constexpr float kReplayBannerX = 40.0f;
	constexpr float kReplayBannerY = 986.0f;				// 上端(下端は1044)
	constexpr float kReplayBannerWidth = 260.0f;
	constexpr float kReplayBannerHeight = 58.0f;
	constexpr float kReplayBannerDotRadius = 9.0f;
	constexpr uint32_t kReplayBannerDot = 0xE8323C;			// 赤い点
	constexpr float kReplayBannerTextSize = 28.0f;
	constexpr float kReplayBannerTextSpacing = 7.0f;
	constexpr float kReplayBannerAlpha = 0.92f;
	// 下の中央: SCORED BY の見出し、得点者の札、時刻と速さの行
	constexpr float kReplayScoredByY = 836.0f;				// 見出しの中心のy
	constexpr float kReplayScoredBySize = 22.0f;
	constexpr float kReplayScoredBySpacing = 6.0f;
	constexpr float kReplayPlateWidth = 460.0f;
	constexpr float kReplayPlateHeight = 80.0f;
	constexpr float kReplayPlateTop = 856.0f;				// 札の上端(下端は936)
	constexpr float kReplayPlateAlpha = 0.94f;
	constexpr float kReplayNameSize = 46.0f;				// 名前(日本語の太字)
	constexpr float kReplayInfoY = 978.0f;					// 時刻と速さの行の中心のy
	constexpr float kReplayInfoTextSize = 34.0f;
	constexpr float kReplayInfoIconRadius = 14.0f;			// 時計・ボールのアイコンの半径
	constexpr float kReplayInfoIconGap = 12.0f;				// アイコンと文字の間
	constexpr float kReplayInfoItemGap = 48.0f;				// 時刻と速さの間
	// 右下の A スキップの案内(Ui::DrawKeyHint。下端を REPLAY の札にそろえる)
	constexpr float kReplaySkipRight = 1880.0f;				// 右端の x

	// --- 車の上の名札(⑦の B。hud/elements/NameTagHud。2026-11-24) ---
	constexpr float kNameTagHeight = 0.9f;					// 当たり判定の中心から世界の上方向へ[m](札の下端をこの点に置く)
	constexpr float kNameTagScaleRefDist = 8.0f;			// 大きさ = この距離[m] ÷ カメラからの距離
	constexpr float kNameTagScaleMin = 0.55f;				// 大きさの下限
	constexpr float kNameTagScaleMax = 1.0f;				// 大きさの上限
	constexpr float kNameTagAlphaNearDist = 15.0f;			// この距離[m]までは濃さ1
	constexpr float kNameTagAlphaFarDist = 60.0f;			// この距離[m]から先は最低の濃さ
	constexpr float kNameTagAlphaMin = 0.6f;				// 最低の濃さ
	constexpr float kNameTagScreenMargin = 0.05f;			// 画面の外の判定の余白(NDC。-1-余白〜1+余白の外は出さない)
	constexpr float kNameTagTextSize = 30.0f;				// 名前の大きさ(倍率1のとき。日本語)
	constexpr float kNameTagPlateHeight = 42.0f;			// 札の高さ(倍率1のとき)
	constexpr float kNameTagPadX = 18.0f;					// 札の左右の余白(倍率1のとき。斜めの分は別に足す)
	constexpr float kNameTagPlateAlpha = 0.9f;				// 札の不透明度(さらに距離の濃さを掛ける)
	constexpr bool kNameTagPlateDarkBorder = false;			// 札の外側の暗い縁の線を描くか(2026-11-24 に実機で無くした。本家の名札にも縁の線が無い。観戦・リプレイの札は今までどおり描く)
	// 奥行きで隠す(2026-11-24、案B。手前の不透明なものに重なる部分だけ欠ける。本家と同じ考え方)。以前のボールに重なったら濃さを下げる規則(kNameTagBall* の3つ)は撤去した。
	constexpr float kNameTagDepthBias = 0.0f;				// m。名札の奥行きを比べる点を、名札の点からカメラ側へ寄せる量。2026-11-25 に実機でユーザーが0に決めた(寄せない。Debug の一時スライダーは消した。寄せる仕組みは NameTagText に残す)

	// --- アリーナに入る前のロード画面(scene/LoadingScreen。2026-11-28)。保存しない(実機で見て調整する) ---
	constexpr float kLoadingDimAlpha = 0.72f;				// 背景(メニューの背景のアリーナ)を暗くする濃さ(暗色 kDark)
	constexpr float kLoadingBottomBandTop = 820.0f;			// 下の帯(ヒントと回る印の下)をさらに暗くし始める y
	constexpr float kLoadingBottomBandAlpha = 0.55f;		// 下の帯の濃さ(画面の下端で)
	constexpr float kLoadingHeadingY = 360.0f;				// 見出し(TRAINING / VS BOT 1v1 / SPECTATING)の中心の y
	constexpr float kLoadingHeadingSize = 112.0f;
	constexpr float kLoadingHeadingSpacing = 6.0f;
	constexpr float kLoadingDecoY = 440.0f;					// 見出しの下の青→オレンジの細い線
	constexpr float kLoadingDecoWidth = 760.0f;
	constexpr float kLoadingDecoThickness = 4.0f;
	constexpr float kLoadingMemberTitleY = 520.0f;			// メンバー表(小さく)の見出しの中心の y
	constexpr float kLoadingMemberScale = 0.68f;			// メンバー表の大きさ(VS ボット設定のものを1として)
	constexpr float kLoadingRingX = 1800.0f;				// 回る印の中心(右下)
	constexpr float kLoadingRingY = 964.0f;
	constexpr float kLoadingRingRadius = 30.0f;
	constexpr float kLoadingRingThickness = 8.0f;
	constexpr int kLoadingRingSegments = 12;
	constexpr float kLoadingRingGapDegrees = 8.0f;
	constexpr float kLoadingRingLit = 0.34f;				// 明るい部分の割合
	constexpr float kLoadingRingDegPerSecond = 300.0f;		// 回る速さ(度/秒)
	constexpr float kLoadingTextRight = 1752.0f;			// 「LOADING」の右端の x(回る印の左)
	constexpr float kLoadingTextSize = 34.0f;
	constexpr float kLoadingTextSpacing = 8.0f;
	constexpr float kLoadingHintX = 96.0f;					// ヒント(左下)の左端
	constexpr float kLoadingHintLabelY = 918.0f;			// 小見出し「TIP」の中心の y
	constexpr float kLoadingHintLabelSize = 28.0f;
	constexpr float kLoadingHintY = 966.0f;					// ヒントの文の中心の y
	constexpr float kLoadingHintSize = 30.0f;
	constexpr float kLoadingHintMaxWidth = 1420.0f;			// これより長い文は小さくして収める(回る印と重ならない幅)

} // namespace Theme
} // namespace Ui
