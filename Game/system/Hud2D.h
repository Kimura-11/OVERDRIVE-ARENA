#pragma once
//==============================================================================
// Hud2D.h
//
//   2D描画の窓口(ファサード)。文字・輪・箱を「1920x1080の仮想キャンバス」の座標で描く。
//   演出(effects/)やHUDは、この窓口だけを呼び、ImGuiの型を直接は触らない。
//   最初の中身(バックエンド)はImGuiの描画リスト。将来、別の描き方(自前のスプライト描画など)に
//   差し替えるときは、Hud2D.cppの中だけを書き換えればよい。
//
//   [仮想キャンバス]
//     座標は常に 1920x1080 の仮想ピクセル。実際の画面(今は1280x720固定)へは、縦横比を保った一様拡大
//     (min(幅/1920, 高さ/1080))で中央に置く。16:9なら画面いっぱい、それ以外は上下か左右に余白ができる。
//
//   [描画のタイミング]
//     ImGuiのフレームの中(DebugUI::RedistHUDFunctionで登録した関数の中など)で呼ぶこと。
//     ImGuiのフレームの外で呼ぶとImGuiが異常終了する。
//
//   [フォント]
//     Russo One(assets/font/RussoOne-Regular.ttf、SIL Open Font License。同じフォルダのOFL.txt)。
//     DebugUI::InitがLoadFontsを呼ぶ。ASCII(0x20-0x7E)だけを持つので、ASCII以外の文字は描けない('?'になる)。
//     ファイルが無いときだけ、全ての文字をImGuiの既定のフォント(メイリオ)で描く(大きい字は拡大されてぼやける)。
//     既存のHUDの既定フォントは変えない。
//     3つの大きさ(32/72/144px)を焼いてあり、描く大きさに近いものを選ぶ(縮小の方が拡大よりきれいなので、
//     描く大きさ以上で一番小さいものを選ぶ)。
//==============================================================================
#include <cstdint>
#include "CommonTypes.h"

namespace Hud2D {

	constexpr float kCanvasWidth = 1920.0f;
	constexpr float kCanvasHeight = 1080.0f;

	// タイトルロゴに合わせた色。
	inline Color FromRgb(uint32_t rgb, float alpha = 1.0f)
	{
		return Color(static_cast<float>((rgb >> 16) & 0xFF) / 255.0f,
			static_cast<float>((rgb >> 8) & 0xFF) / 255.0f,
			static_cast<float>(rgb & 0xFF) / 255.0f, alpha);
	}
	inline Color Blue(float alpha = 1.0f) { return FromRgb(0x0B8CEB, alpha); }
	inline Color White(float alpha = 1.0f) { return FromRgb(0xFBFBFB, alpha); }
	inline Color Orange(float alpha = 1.0f) { return FromRgb(0xFF7A1A, alpha); }

	// --- 初期化 -------------------------------------------------------------------

	// Russo Oneを読み込む。DebugUI::Initが、ImGuiの既定フォントを追加した後、フォントの確定(Build)の前に呼ぶ。
	// ファイルが無いときはログに警告を出すだけで、描画は既定のフォントで続く。
	void LoadFonts();
	bool IsFontReady();

	// --- 描画先 -------------------------------------------------------------------

	enum class Layer {
		Background,	// ImGuiのウィンドウ(デバッグパネルなど)の後ろ。既定
		Foreground,	// ImGuiのウィンドウの前
	};
	void SetLayer(Layer layer);
	Layer GetLayer();	// 描画先を一時的に変える側が、終わったら元に戻すために使う

	// まとめて薄くする(2026-12-08、タイトル→セレクトでセレクトの UI を短くフェードインするため)。BeginAlphaScope から EndAlphaScope までに
	// 両方の層へ描いた頂点の不透明度に alpha(0〜1)を掛ける。入れ子にしない。alpha が1なら何もしない(頂点はそのまま)。
	void BeginAlphaScope();
	void EndAlphaScope(float alpha);

	// --- 座標 ---------------------------------------------------------------------

	float CanvasScale();					// 仮想1pxが実際の画面で何pxか
	Vector2 ToScreen(const Vector2& v);		// 仮想座標 -> 画面の座標(ピクセル)
	// 画面の座標(ピクセル。マウスのクライアント座標など) -> 仮想座標。ToScreenの逆変換で、16:9以外の余白(キャンバスの中央寄せ)の分も戻す。
	// 余白の上の点は、仮想キャンバスの外(0〜1920/0〜1080の範囲外)の値になる。
	Vector2 ToVirtual(const Vector2& screenPx);
	// 画面全体(16:9以外の余白も含む)を仮想座標で表した矩形。16:9なら(0,0)〜(1920,1080)、それ以外は余白の分だけ外へ広がる(リプレイの画面の下の暗さなど、画面の端まで塗るとき)。
	void ScreenRectVirtual(Vector2& outMin, Vector2& outMax);
	// 正規化した画面の座標(NDC。x・y とも -1〜1、y は上が+1)-> 仮想座標。3D の位置を画面に重ねる表示(車の上の名札)に使う。画面全体(余白も含む)が -1〜1。
	Vector2 NdcToVirtual(const Vector2& ndc);

	// 奥行きで欠けさせる描画(2026-11-24。車の上の名札だけが使う)。BeginDepthOcclusion から EndDepthOcclusion までに今の層へ描いたもの(札・文字)は、
	// ImGui のピクセルシェーダーの代わりに shader/nameTagPS.hlsl で描かれ、シーンの奥行きが tagDepth より手前の画素(MSAA はサンプルの割合)だけ欠ける。
	// 見た目(色・フォント・縁のなめらかさ)は ImGui のシェーダーと同じ式。ImGui の描画リストの UserCallback で差し込み、End で ImDrawCallback_ResetRenderState に戻す。
	// tagDepth = ハードウェアの深度の値(0=近い面、1=遠い面)。ほかの描画には影響しない。
	// IsDepthOcclusionAvailable が偽(シーンの奥行きを読む口が無い=アンチエイリアスと後処理を全部切った直描き、またはシェーダーを読めない)のときは、
	// Begin/End は何もしない(今までの 2D のまま描かれる)。
	bool IsDepthOcclusionAvailable();
	void BeginDepthOcclusion(float tagDepth);
	void EndDepthOcclusion();

	bool IsJapaneseFontReady();				// 日本語用のフォント(Meiryo)を焼けたか(false=既定フォントで描く)

	// --- 文字 ---------------------------------------------------------------------

	struct TextStyle {
		Color topColor = Color(1.0f, 1.0f, 1.0f, 1.0f);		// 文字の上端の色
		Color bottomColor = Color(1.0f, 1.0f, 1.0f, 1.0f);	// 文字の下端の色(上と違えば上下グラデーション)
		Color outlineColor = Color(0.0f, 0.0f, 0.0f, 0.0f);	// 縁取りの色
		float outlineWidth = 0.0f;							// 縁取りの太さ[仮想px]。0なら縁取りなし
		float shear = 0.0f;									// 斜体(せん断)。0.25で約14度。上端が右へ傾く(ベースラインを軸にする)
		float alpha = 1.0f;									// 全体の不透明度(色のアルファに掛ける)
		bool bold = false;									// japaneseが真のときだけ有効。日本語の太字(Meiryo Bold 48pxの1種。無いPCは通常のMeiryo)
		bool japanese = false;							// true=日本語用のフォント(Meiryo。LoadFontsが焼いた文字だけ描ける)で描く。falseは従来どおりRusso One(ASCIIだけ)
	};

	enum class HAlign { Left, Center, Right };

	// 文字列の大きさ[仮想px](幅, 高さ=size)。
	// japanese=TextStyle::japaneseと同じ。日本語用のフォントで測る。
	Vector2 MeasureString(const char* text, float size, bool japanese = false, bool bold = false);
	bool IsJapaneseBoldFontReady();			// 日本語の太字を焼けたか(false=通常のMeiryoで描く)
	// 文字のアトラス(フォントの画像)の大きさ[px]。焼く前は 0x0。ヘッドレスでも焼くので読める(RPC GET_SCENE の hud_atlas。2026-11-26)。
	void GetFontAtlasSize(int& width, int& height);

	// 文字列を描く。pos=基準点[仮想px]、size=文字の大きさ(行の高さ)[仮想px]。
	// align=posが文字列の左端/中央/右端のどれか。anchorY=posが行の上端(0)から下端(1)のどこか。
	// 上下グラデーションは、その文字列が実際に描くインクの上端から下端までに掛ける。
	void DrawString(const char* text, const Vector2& pos, float size, const TextStyle& style,
		HAlign align = HAlign::Left, float anchorY = 0.0f);

	// --- 輪(刻みの輪) -------------------------------------------------------------

	// 刻みのある輪。center=中心、radius=外側の半径、thickness=輪の太さ(内側の半径=radius-thickness)[仮想px]。
	// segments=刻みの数、gapDegrees=刻みの間の隙間[度]、fill=満たす割合(0〜1。startDegreesから時計回りに、刻みの途中も割合どおりに満ちる)。
	// startDegrees=-90で真上から始まる。満ちている所はonColor、残りはoffColor。
	void DrawRingSegmented(const Vector2& center, float radius, float thickness, int segments, float gapDegrees,
		float fill, const Color& onColor, const Color& offColor, float startDegrees = -90.0f);

	// --- 箱 -----------------------------------------------------------------------

	void FillBox(const Vector2& min, const Vector2& max, const Color& color);
	void FillBoxGradientV(const Vector2& min, const Vector2& max, const Color& topColor, const Color& bottomColor);
	// 左端の色→右端の色の横グラデーション(セレクト画面の左側の暗転など)。
	void FillBoxGradientH(const Vector2& min, const Vector2& max, const Color& leftColor, const Color& rightColor);
	void StrokeBox(const Vector2& min, const Vector2& max, const Color& color, float thickness = 1.0f);
	void FillScreen(const Color& color);	// 画面全体(余白も含む)。画面のフラッシュ用
	// 画面全体へ色を加算する(2026-11-25、ゴール爆発の画面フラッシュ)。足す量は color の RGB × color.w(0〜1)。
	// ImGui の描画リストにコールバックを差し込み、その1枚の間だけ加算のブレンドに替え、すぐ ImGui の状態へ戻す(名札の奥行きと同じ作り)。
	// 加算のブレンドが作れないときは何もしない。Debug ビルドでは、この層より奥の ImGui のウインドウも一緒に明るくなる。
	void FillScreenAdditive(const Color& color);

	// --- 円弧・円・多角形(段階: ブーストメーターのために追加。上の部品の見た目は変えない) ---------------

	// 円弧1本(色は1色。両端は半径方向に切った平らな端)。radius=外側の半径、thickness=太さ(内側の半径=radius-thickness)[仮想px]。
	// startDegrees〜endDegrees=時計回りの範囲[度](-90が真上)。刻みごとに色を変えるときは、刻みの数だけ呼ぶ。
	void FillArc(const Vector2& center, float radius, float thickness, float startDegrees, float endDegrees, const Color& color);
	// 円(塗りつぶし)。
	void FillCircle(const Vector2& center, float radius, const Color& color);
	// 頂点ごとに色を指定できる三角形・四角形(頂点の間は色が補間される)。四角形の頂点は輪郭の順(p0→p1→p2→p3)に並べる。
	// 先細りの流線・山形の台座など、箱と円弧で作れない形に使う。
	// 外周には、頂点の色でアルファだけ0の1px(画面のピクセル)の縁が付く(段階2d。ImGuiの塗りのアンチエイリアスは掛からないので、縁を自前で足してなめらかにする)。内側の形・色は変わらない。
	void FillTriangle(const Vector2& p0, const Vector2& p1, const Vector2& p2, const Color& c0, const Color& c1, const Color& c2);
	void FillQuad(const Vector2& p0, const Vector2& p1, const Vector2& p2, const Vector2& p3,
		const Color& c0, const Color& c1, const Color& c2, const Color& c3);

	// 凸の多角形(3〜kMaxPolygonPoints頂点。頂点は輪郭の順)。頂点ごとの色。外周に1pxの透明な縁が付く(FillQuadと同じ)。
	// StrokePolygonは閉じた輪郭線(thickness=仮想px)。凸でなくてもよい。
	constexpr int kMaxPolygonPoints = 8;
	void FillPolygon(const Vector2* points, const Color* colors, int count);
	void StrokePolygon(const Vector2* points, int count, const Color& color, float thickness);

	// --- 画像(ロゴなど。2026-11-17、段階2b) -----------------------------------------

	// 画像のハンドル。-1=無効。名前は`LoadImage`にしない(Win32のLoadImageマクロと衝突するため)。
	using ImageId = int;
	constexpr ImageId kInvalidImage = -1;
	// PNGを、全ミップ列つき(透明部の色をにじませてから生成)で読む。失敗は-1(理由はログ`[Hud2D]`)。
	// ImGuiのDX11のサンプラーはMaxLOD=0でミップが効かないので、各段だけを見るビューも作り、DrawImageが描く大きさに合う段を選ぶ。
	ImageId CreateImage(const char* path);
	void ReleaseImage(ImageId id);				// 何度呼んでも安全(無効なidは何もしない)
	bool IsImageValid(ImageId id);
	Vector2 GetImageSize(ImageId id);			// 元の大きさ[px]。無効なら(0,0)
	// 画像を描く。pos=基準点[仮想px]、width=描く幅[仮想px](高さは縦横比から)、align=posが左端/中央/右端、alpha=不透明度。
	// 描く画面上の幅以上で一番小さいミップ段を選ぶ(縮小での縁の暗さ・ちらつきを抑える)。無効なidは何もしない。
	void DrawImage(ImageId id, const Vector2& pos, float width, HAlign align = HAlign::Left, float alpha = 1.0f);
	int GetImageLevelUsed();					// 直近のDrawImageが選んだミップ段(検証用。描いていなければ-1)

	// --- 確認用のテスト表示(Debugビルドだけ。Releaseでは何もしない) --------------------

	void SetTestSheetVisible(bool visible);
	bool IsTestSheetVisible();
	void DrawTestSheet();	// 表示中なら、文字の見本と輪を前面に描く。DebugUI::Renderが毎フレーム呼ぶ

} // namespace Hud2D
