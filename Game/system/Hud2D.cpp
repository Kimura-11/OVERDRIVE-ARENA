#include "Hud2D.h"
#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <set>
#include <vector>
#include "Logger.h"
#include "MipTexture.h"
#include "imgui/imgui.h"
#include <d3dcompiler.h>			// 名札の奥行きのシェーダー(BeginDepthOcclusion)
#include <wrl/client.h>
#include "renderer.h"				// デバイス(読むだけ)
#include "ParticleRenderer.h"		// シーンの奥行き(Fx::GetSoftDepthSource。読むだけ)

namespace {
	// フォントは作業ディレクトリ基準の相対パス(他のassetsと同じ。PostBuildでexeの横へコピーされる)。
	constexpr const char* kFontPath = "assets/font/RussoOne-Regular.ttf";
	// 焼き込む大きさ[px]。描く大きさ(画面のピクセル)以上で一番小さいものを選ぶ。
	constexpr float kBakedSizes[] = { 32.0f, 72.0f, 144.0f };
	constexpr int kBakedCount = static_cast<int>(sizeof(kBakedSizes) / sizeof(kBakedSizes[0]));

	ImFont* g_fonts[kBakedCount] = {};

	// 日本語用(Meiryo。システムのフォント。DebugUIの既定フォントと同じファイル)。焼く文字は最小限(下のBuildJapaneseRanges)にして、アトラスを増やしすぎない。
	constexpr const char* kJpFontPath = "C:\\Windows\\Fonts\\meiryo.ttc";
	constexpr float kJpBakedSizes[] = { 48.0f, 96.0f };
	constexpr int kJpBakedCount = static_cast<int>(sizeof(kJpBakedSizes) / sizeof(kJpBakedSizes[0]));
	ImFont* g_jpFonts[kJpBakedCount] = {};
		// 日本語の太字(Meiryo Bold)。48pxの1種だけ焼く(ボタンの1行目のラベル用)。無いPCでは通常のMeiryoで描く(ログに出す)。
		constexpr const char* kJpBoldFontPath = "C:\\Windows\\Fonts\\meiryob.ttc";
		constexpr float kJpBoldBakedSize = 48.0f;
		ImFont* g_jpBoldFont = nullptr;
	ImVector<ImWchar> g_jpRanges;	// ImGuiがBuildするまで生きている必要がある(static)
	Hud2D::Layer g_layer = Hud2D::Layer::Background;
	bool g_testSheetVisible = false;

	constexpr float kPi = 3.14159265358979f;

	ImDrawList* DrawList()
	{
		return (g_layer == Hud2D::Layer::Foreground) ? ImGui::GetForegroundDrawList() : ImGui::GetBackgroundDrawList();
	}

	ImVec2 CanvasOrigin()
	{
		const ImVec2 d = ImGui::GetIO().DisplaySize;
		const float s = Hud2D::CanvasScale();
		return ImVec2((d.x - Hud2D::kCanvasWidth * s) * 0.5f, (d.y - Hud2D::kCanvasHeight * s) * 0.5f);
	}

	ImVec2 ToScreenImVec(const Vector2& v)
	{
		const float s = Hud2D::CanvasScale();
		const ImVec2 o = CanvasOrigin();
		return ImVec2(o.x + v.x * s, o.y + v.y * s);
	}

	float Saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }

	ImU32 ToU32(const Color& c, float alphaScale = 1.0f)
	{
		return ImGui::ColorConvertFloat4ToU32(ImVec4(Saturate(c.x), Saturate(c.y), Saturate(c.z), Saturate(c.w * alphaScale)));
	}

	ImVec4 ToVec4(const Color& c, float alphaScale)
	{
		return ImVec4(c.x, c.y, c.z, c.w * alphaScale);
	}

	// 描く大きさ(画面のピクセル)に合うフォントを選ぶ。読み込めていなければ既定のフォント。
	ImFont* PickFont(float screenSize, bool japanese = false, bool bold = false)
	{
		if (japanese && bold && g_jpBoldFont) {
			return g_jpBoldFont;	// 太字は48pxの1種だけ(拡大・縮小して使う)
		}
		if (japanese) {
			// 日本語用: 描く大きさ以上で一番小さいもの。読み込めていなければ既定のフォント(DebugUIのMeiryo 18px。全ての日本語の字を持つ)。
			for (int i = 0; i < kJpBakedCount; ++i) {
				if (g_jpFonts[i] && kJpBakedSizes[i] >= screenSize * 0.9f) {
					return g_jpFonts[i];
				}
			}
			for (int i = kJpBakedCount - 1; i >= 0; --i) {
				if (g_jpFonts[i]) {
					return g_jpFonts[i];
				}
			}
			return ImGui::GetFont();
		}
		if (!g_fonts[0]) {
			return ImGui::GetFont();
		}
		for (int i = 0; i < kBakedCount; ++i) {
			if (g_fonts[i] && kBakedSizes[i] >= screenSize * 0.9f) {
				return g_fonts[i];
			}
		}
		for (int i = kBakedCount - 1; i >= 0; --i) {
			if (g_fonts[i]) {
				return g_fonts[i];
			}
		}
		return ImGui::GetFont();
	}

	// 文字列を1回描き、描いた頂点に「上下グラデーション」と「せん断」を後から掛ける。
	// 描画リストのAddTextは頂点ごとの色を直接は指定できないので、頂点バッファを書き換える。
	// shearPivotY=せん断の軸にする画面のy(ベースライン。パスごとのずれ込みで動かす)。
	void EmitText(ImDrawList* dl, ImFont* font, float px, const ImVec2& p, const char* text,
		const ImVec4& top, const ImVec4& bottom, bool gradient, float shear, float shearPivotY)
	{
		const int v0 = dl->VtxBuffer.Size;
		dl->AddText(font, px, p, IM_COL32_WHITE, text);	// 色は後で頂点ごとに決める(白で描いて置き換える)
		const int v1 = dl->VtxBuffer.Size;
		if (v1 <= v0) {
			return;
		}

		float minY = FLT_MAX, maxY = -FLT_MAX;
		for (int i = v0; i < v1; ++i) {
			minY = std::min(minY, dl->VtxBuffer[i].pos.y);
			maxY = std::max(maxY, dl->VtxBuffer[i].pos.y);
		}
		const float height = std::max(maxY - minY, 1.0e-3f);

		for (int i = v0; i < v1; ++i) {
			ImDrawVert& v = dl->VtxBuffer[i];
			const float t = gradient ? Saturate((v.pos.y - minY) / height) : 0.0f;
			const ImVec4 c(top.x + (bottom.x - top.x) * t, top.y + (bottom.y - top.y) * t,
				top.z + (bottom.z - top.z) * t, top.w + (bottom.w - top.w) * t);
			v.col = ImGui::ColorConvertFloat4ToU32(c);
			if (shear != 0.0f) {
				v.pos.x += (shearPivotY - v.pos.y) * shear;
			}
		}
	}

	// 輪の1本の弧(両端は半径方向に切った平らな端)。
	void StrokeArc(ImDrawList* dl, const ImVec2& c, float radiusMid, float a0, float a1, ImU32 col, float thickness)
	{
		if (a1 - a0 < 1.0e-4f) {
			return;
		}
		dl->PathArcTo(c, radiusMid, a0, a1, 0);
		dl->PathStroke(col, ImDrawFlags_None, thickness);
	}

		// 凸の多角形(三角形・四角形。頂点は輪郭の順)を、外周に1pxの透明な縁をつけて塗る(段階2d)。
		// PrimWriteで直接描く塗りにはImGuiのアンチエイリアスが掛からず、縁が階段状になる。
		// 内側は元の形・色のまま、その外へ「頂点の色でアルファだけ0」の縁を1px(画面のピクセル)足して、縁をなめらかにする。
		// 鋭い角で縁が長く伸びないよう、角の外向きの移動量は最大kFringeMiterLimit[px]で打ち切る。
		constexpr float kFringePx = 1.0f;
		constexpr float kFringeMiterLimit = 2.0f;

		void FillPolyWithFringe(ImDrawList* dl, const ImVec2* pos, const ImU32* col, int n)
		{
			const ImVec2 uv = ImGui::GetFontTexUvWhitePixel();

			// 向き(画面はyが下向き。符号つき面積が正なら時計回り)。面積がほぼ0なら縁は付けない。
			float area2 = 0.0f;
			for (int i = 0; i < n; ++i) {
				const ImVec2& a = pos[i];
				const ImVec2& b = pos[(i + 1) % n];
				area2 += a.x * b.y - b.x * a.y;
			}
			const bool fringe = std::fabs(area2) > 1.0e-3f;
			const float orient = (area2 >= 0.0f) ? 1.0f : -1.0f;

			// 辺ごとの外向きの単位法線(長さ0の辺は0)。
			ImVec2 edgeNormal[8] = {};	// kMaxPolygonPoints(8)まで。3・4頂点の呼び出しの結果は配列の大きさに依存しない
			if (fringe) {
				for (int i = 0; i < n; ++i) {
					const ImVec2& a = pos[i];
					const ImVec2& b = pos[(i + 1) % n];
					const float dx = b.x - a.x, dy = b.y - a.y;
					const float len = std::sqrt(dx * dx + dy * dy);
					if (len > 1.0e-4f) {
						edgeNormal[i] = ImVec2(dy / len * orient, -dx / len * orient);
					}
				}
			}

			const int vtxCount = fringe ? n * 2 : n;
			const int idxCount = (n - 2) * 3 + (fringe ? n * 6 : 0);
			dl->PrimReserve(idxCount, vtxCount);
			const ImDrawIdx base = static_cast<ImDrawIdx>(dl->_VtxCurrentIdx);

			for (int i = 1; i + 1 < n; ++i) {	// 内側(元の形)
				dl->PrimWriteIdx(base);
				dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + i));
				dl->PrimWriteIdx(static_cast<ImDrawIdx>(base + i + 1));
			}
			for (int i = 0; i < n; ++i) {
				dl->PrimWriteVtx(pos[i], uv, col[i]);
			}
			if (!fringe) {
				return;
			}

			for (int i = 0; i < n; ++i) {	// 外周の縁(アルファ0)
				const ImVec2& n0 = edgeNormal[(i + n - 1) % n];
				const ImVec2& n1 = edgeNormal[i];
				ImVec2 m(n0.x + n1.x, n0.y + n1.y);
				const bool has0 = (n0.x != 0.0f || n0.y != 0.0f), has1 = (n1.x != 0.0f || n1.y != 0.0f);
				if (has0 && has1) {
					m = ImVec2(m.x * 0.5f, m.y * 0.5f);
					const float r2 = m.x * m.x + m.y * m.y;	// 角の内角が小さいほど小さい(外へ伸びる)
					const float scale = (r2 > 1.0e-6f) ? std::min(1.0f / r2, kFringeMiterLimit / kFringePx) : 0.0f;
					m = ImVec2(m.x * scale, m.y * scale);
				}
				const ImVec2 outer(pos[i].x + m.x * kFringePx, pos[i].y + m.y * kFringePx);
				dl->PrimWriteVtx(outer, uv, col[i] & ~IM_COL32_A_MASK);
			}
			for (int i = 0; i < n; ++i) {
				const int j = (i + 1) % n;
				const ImDrawIdx in0 = static_cast<ImDrawIdx>(base + i), in1 = static_cast<ImDrawIdx>(base + j);
				const ImDrawIdx out0 = static_cast<ImDrawIdx>(base + n + i), out1 = static_cast<ImDrawIdx>(base + n + j);
				dl->PrimWriteIdx(in0);
				dl->PrimWriteIdx(in1);
				dl->PrimWriteIdx(out1);
				dl->PrimWriteIdx(in0);
				dl->PrimWriteIdx(out1);
				dl->PrimWriteIdx(out0);
			}
		}
}

namespace Hud2D {

	// 日本語用のフォントを焼く文字: ASCII・記号(全角を含む)・ひらがな・カタカナ+下の漢字。
	// 画面に出す日本語に新しい漢字を足したら、ここへ字を足すこと(足さないと、その字は焼かれず'?'になる)。
	static void BuildJapaneseRanges()
	{
		static const ImWchar baseRanges[] = {
			0x0020, 0x007E,	// ASCII
			0x3000, 0x303F,	// 句読点・記号
			0x3040, 0x309F,	// ひらがな
			0x30A0, 0x30FF,	// カタカナ(「ー」を含む)
			0xFF01, 0xFF5E,	// 全角の英数・記号(「?」など)
			0x2026, 0x2026,	// 「…」(キー待ち…)
			0x2190, 0x2193,	// 矢印 ←↑→↓(十字キーとキーボードの矢印キーの名前)
			0,
		};
		static const ImWchar kanji[] = {
			0x623B,	// 戻
			0x8A66,	// 試
			0x5408,	// 合
			0x7D42,	// 終
			0x4E86,	// 了
			0x8A2D,	// 設
			0x5B9A,	// 定
			0x97F3,	// 音
			0x91CF,	// 量
			0x64CD,	// 操
			0x4F5C,	// 作
			0x753B,	// 画
			0x9762,	// 面
			0x4F55,	// 何
			0x62BC,	// 押
			0x9078,	// 選
			0x629E,	// 択
			0x6C7A,	// 決
			0x4E0A,	// 上
			0x4E0B,	// 下
			0x518D,	// 再
			0x958B,	// 開
			0x5BFE,	// 対
			0x53C2,	// 参
			0x52A0,	// 加
			0x9752,	// 青
			0x898B,	// 見
			0x4EBA,	// 人
			0x6570,	// 数
			0x89B3,	// 観
			0x6226,	// 戦
			0x59CB,	// 始
			0x5207,	// 切
			0x66FF,	// 替
			0x9032,	// 進
			0x884C,	// 行
			0x5931,	// 失
			0x524D,	// 前
			0x6B21,	// 次
			0x4E2D,	// 中
			0x4E3B,	// 主
			0x4ECA,	// 今
			0x4F53,	// 体
			0x5024,	// 値
			0x5165,	// 入
			0x5168,	// 全
			0x521D,	// 初
			0x52B9,	// 効
			0x52D5,	// 動
			0x53F3,	// 右
			0x5411,	// 向
			0x56DE,	// 回
			0x56F2,	// 囲
			0x56FA,	// 固
			0x5927,	// 大
			0x592E,	// 央
			0x5B57,	// 字
			0x5C0F,	// 小
			0x5E83,	// 広
			0x5EA6,	// 度
			0x5F93,	// 従
			0x6574,	// 整
			0x65E9,	// 早
			0x6620,	// 映
			0x66F2,	// 曲
			0x671F,	// 期
			0x679C,	// 果
			0x697D,	// 楽
			0x7BC4,	// 範
			0x7D20,	// 素
			0x805E,	// 聞
			0x8996,	// 視
			0x89D2,	// 角
			0x8ABF,	// 調
			0x8DDD,	// 距
			0x8ECA,	// 車
			0x8FFD,	// 追
			0x901F,	// 速
			0x91CE,	// 野
			0x96E2,	// 離
			0x9AD8,	// 高
			0x9CF4,	// 鳴
			// 設定の「操作」タブ(キーの割り当て。段階5b)で足した字
			0x4F7F,	// 使
			0x5272,	// 割
			0x5341,	// 十
			0x53D6,	// 取
			0x578B,	// 型
			0x5DE6,	// 左
			0x5F53,	// 当
			0x5F85,	// 待
			0x5F8C,	// 後
			0x6307,	// 指
			0x65B9,	// 方
			0x672A,	// 未
			0x6A2A,	// 横
			0x6BB5,	// 段
			0x6D88,	// 消
			0x6ED1,	// 滑
			0x76EE,	// 目
			0x76F4,	// 直
			0x7A7A,	// 空
			0x8907,	// 複
			0x8FBC,	// 込
			0x9000,	// 退
			0x91CD,	// 重
			0x9593,	// 間
			// ゴール爆発の種類を選ぶ画面(2026-11-26): 種類の名前と「ゴール爆発」「爆発の種類を選ぶ」「再生中」
			0x708E,	// 炎
			0x6C37,	// 氷
			0x96F7,	// 雷
			0x82B1,	// 花
			0x706B,	// 火
			0x9280,	// 銀
			0x6CB3,	// 河
			0x9695,	// 隕
			0x77F3,	// 石
			0x7ADC,	// 竜
			0x5DFB,	// 巻
			0x6CE2,	// 波
			0x7A2E,	// 種
			0x985E,	// 類
			0x7206,	// 爆
			0x767A,	// 発
			0x751F,	// 生
			0x4E00,	// 一 (2026-11-28 loading screen hints)
			0x5909,	// 変 (2026-11-28 loading screen hints)
			0x8D70,	// 走 (2026-11-28 loading screen hints)
			0x4E57,	// 乗 (2026-11-28 loading screen hints)
			0x58C1,	// 壁 (2026-11-28 loading screen hints)
			0x5E8A,	// 床 (2026-11-28 loading screen hints)
			0x79FB,	// 移 (2026-11-28 loading screen hints)
			0x5206,	// 分 (2026-11-28 loading screen hints)
			0x5897,	// 増 (2026-11-28 loading screen hints)
			0x6E1B,	// 減 (2026-11-28 loading screen hints)
			0x4F4D,	// 位 (2026-11-28 loading screen hints)
			0x7F6E,	// 置 (2026-11-28 loading screen hints)
			0x5F71,	// 影 (2026-12-01 settings: Graphics tab, shadow row)
			0x4F4E,	// 低 (2026-12-01 settings: Graphics tab, shadow quality "low")
			0x6587,	// 文 (2026-12-07 goal explosion kind "GOAL文字")
		};
		ImFontGlyphRangesBuilder builder;
		builder.AddRanges(baseRanges);
		for (ImWchar c : kanji) {
			builder.AddChar(c);
		}
		g_jpRanges.clear();
		builder.BuildRanges(&g_jpRanges);
	}

	void LoadFonts()
	{
		// 日本語用(Meiryo)。ファイルが無い・読めないときは、日本語もRusso One側の失敗と同じく既定のフォントで描く。
		if (std::filesystem::exists(kJpFontPath)) {
			BuildJapaneseRanges();
			ImGuiIO& jpIo = ImGui::GetIO();
			for (int i = 0; i < kJpBakedCount; ++i) {
				ImFontConfig cfg;
				cfg.OversampleH = 1;
				cfg.OversampleV = 1;
				cfg.MergeMode = false;
				g_jpFonts[i] = jpIo.Fonts->AddFontFromFileTTF(kJpFontPath, kJpBakedSizes[i], &cfg, g_jpRanges.Data);
			}
			// 太字(48pxの1種)。無い・読めないときは通常のMeiryoで描く(ログに出す)。
			if (std::filesystem::exists(kJpBoldFontPath)) {
				ImFontConfig boldCfg;
				boldCfg.OversampleH = 1;
				boldCfg.OversampleV = 1;
				boldCfg.MergeMode = false;
				g_jpBoldFont = jpIo.Fonts->AddFontFromFileTTF(kJpBoldFontPath, kJpBoldBakedSize, &boldCfg, g_jpRanges.Data);
			}
			if (!g_jpBoldFont) {
				LOG_WARN("Hud2D", "Japanese bold font not available (%s); bold labels fall back to the regular Meiryo", kJpBoldFontPath);
			}
			if (!g_jpFonts[0]) {
				LOG_WARN("Hud2D", "Japanese font load failed (%s); Japanese text falls back to the default font", kJpFontPath);
			}
		} else {
			LOG_WARN("Hud2D", "Japanese font not found (%s); Japanese text falls back to the default font", kJpFontPath);
		}

		if (!std::filesystem::exists(kFontPath)) {
			LOG_WARN("Hud2D", "font not found (%s); text falls back to the default font", kFontPath);
			return;
		}
		// 0x20-0x7E(ASCII)だけ。ImGuiがBuildするまで範囲の配列が生きている必要があるのでstatic。
		static const ImWchar ranges[] = { 0x0020, 0x007E, 0 };
		ImGuiIO& io = ImGui::GetIO();
		for (int i = 0; i < kBakedCount; ++i) {
			ImFontConfig cfg;
			cfg.OversampleH = (i == 0) ? 2 : 1;	// 小さい字だけ横方向を細かく焼いて、縮小・小サイズでもにじまないようにする
			cfg.OversampleV = 1;
			cfg.MergeMode = false;
			g_fonts[i] = io.Fonts->AddFontFromFileTTF(kFontPath, kBakedSizes[i], &cfg, ranges);
		}
		if (!g_fonts[0]) {
			LOG_WARN("Hud2D", "font load failed (%s); text falls back to the default font", kFontPath);
		}
	}

	bool IsFontReady()
	{
		return g_fonts[0] != nullptr;
	}

	void SetLayer(Layer layer)
	{
		g_layer = layer;
	}

	Layer GetLayer()
	{
		return g_layer;
	}

	namespace {
		int g_alphaScopeBg = -1;	// BeginAlphaScope の時点の頂点の数(背景の層)。-1=範囲の外
		int g_alphaScopeFg = -1;	// 同じ(前面の層)
		void ScaleVertexAlpha(ImDrawList* dl, int from, float alpha)
		{
			if (!dl || from < 0) return;
			const float a = std::clamp(alpha, 0.0f, 1.0f);
			for (int i = from; i < dl->VtxBuffer.Size; ++i) {
				ImU32& col = dl->VtxBuffer[i].col;
				const unsigned va = (col >> IM_COL32_A_SHIFT) & 0xFFu;
				const unsigned na = static_cast<unsigned>(static_cast<float>(va) * a + 0.5f);
				col = (col & ~IM_COL32_A_MASK) | (static_cast<ImU32>(na) << IM_COL32_A_SHIFT);
			}
		}
	}

	void BeginAlphaScope()
	{
		g_alphaScopeBg = ImGui::GetBackgroundDrawList()->VtxBuffer.Size;
		g_alphaScopeFg = ImGui::GetForegroundDrawList()->VtxBuffer.Size;
	}

	void EndAlphaScope(float alpha)
	{
		if (alpha < 1.0f) {
			ScaleVertexAlpha(ImGui::GetBackgroundDrawList(), g_alphaScopeBg, alpha);
			ScaleVertexAlpha(ImGui::GetForegroundDrawList(), g_alphaScopeFg, alpha);
		}
		g_alphaScopeBg = g_alphaScopeFg = -1;
	}

	float CanvasScale()
	{
		const ImVec2 d = ImGui::GetIO().DisplaySize;
		if (d.x <= 0.0f || d.y <= 0.0f) {
			return 1.0f;
		}
		return std::min(d.x / kCanvasWidth, d.y / kCanvasHeight);
	}

	Vector2 ToScreen(const Vector2& v)
	{
		const ImVec2 p = ToScreenImVec(v);
		return Vector2(p.x, p.y);
	}

	bool IsJapaneseFontReady()
	{
		return g_jpFonts[0] != nullptr;
	}

	Vector2 ToVirtual(const Vector2& screenPx)
	{
		const float s = CanvasScale();
		const ImVec2 o = CanvasOrigin();
		return Vector2((screenPx.x - o.x) / s, (screenPx.y - o.y) / s);
	}

	Vector2 NdcToVirtual(const Vector2& ndc)
	{
		const ImVec2 d = ImGui::GetIO().DisplaySize;
		const Vector2 screenPx((ndc.x * 0.5f + 0.5f) * d.x, (1.0f - (ndc.y * 0.5f + 0.5f)) * d.y);
		return ToVirtual(screenPx);
	}

	void ScreenRectVirtual(Vector2& outMin, Vector2& outMax)
	{
		const ImVec2 d = ImGui::GetIO().DisplaySize;
		outMin = ToVirtual(Vector2(0.0f, 0.0f));
		outMax = ToVirtual(Vector2(d.x, d.y));
	}

	//--------------------------------------------------------------------------
	// 奥行きで欠けさせる描画(車の上の名札。2026-11-24)。ImGui の描画リストに UserCallback を差し込み、その間だけピクセルシェーダーを
	// shader/nameTagPS.hlsl に替える(ImGui のシェーダーと同じ入出力・同じ「頂点の色×フォントの画像」に、シーンの奥行きとの比べを足したもの)。
	// コールバックは DebugUI::Render の中(ImGui の描画の途中)で呼ばれる。そのときシーンの奥行きは、Renderer::EndScene の後でどこにも DSV として
	// 結ばれていないので、SRV として読める。差し込む前の PS の定数バッファ b0 と t1/t2 を覚えておき、End で戻してから ImGui の状態に戻す。
	//--------------------------------------------------------------------------
	namespace {
		struct DepthOcclusionGpu {
			bool tried = false;
			bool ok = false;
			Microsoft::WRL::ComPtr<ID3D11PixelShader> ps;
			Microsoft::WRL::ComPtr<ID3D11Buffer> cb;
		} g_occGpu;
		struct DepthOcclusionSlot { float depth = 1.0f; };
		DepthOcclusionSlot g_occSlots[64];		// 1フレームの名札の数(最大6)より十分多い。描画リストが使い終わるまで(同じフレームの描画まで)値を保つ
		int g_occNext = 0;
		bool g_occOpen = false;				// Begin を差し込み、End をまだ差し込んでいない
		// コールバックの間だけ替える状態の、替える前の値(End で戻す)。
		ID3D11Buffer* g_occPrevCb = nullptr;
		ID3D11ShaderResourceView* g_occPrevSrv[2] = { nullptr, nullptr };
		bool g_occBound = false;

		bool EnsureDepthOcclusionShader()
		{
			if (g_occGpu.tried) {
				return g_occGpu.ok;
			}
			g_occGpu.tried = true;
			ID3D11Device* device = Renderer::GetDevice();
			if (!device) {
				return false;
			}
			Microsoft::WRL::ComPtr<ID3DBlob> code;
			Microsoft::WRL::ComPtr<ID3DBlob> errors;
			// 共通の CompileShaderFromFile は HLSL のエラーでダイアログを出すので、床の芝と同じく直接呼ぶ。
			HRESULT hr = D3DCompileFromFile(L"shader/nameTagPS.hlsl", nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE,
				"main", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, 0, code.GetAddressOf(), errors.GetAddressOf());
			if (FAILED(hr)) {
				LOG_WARN("Hud2D", "name tag shader load failed (shader/nameTagPS.hlsl); name tags are drawn without depth occlusion%s%s",
					errors ? ": " : "", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
				return false;
			}
			if (FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, g_occGpu.ps.GetAddressOf()))) {
				LOG_WARN("Hud2D", "name tag shader create failed; name tags are drawn without depth occlusion");
				return false;
			}
			D3D11_BUFFER_DESC bd = {};
			bd.ByteWidth = 16;
			bd.Usage = D3D11_USAGE_DYNAMIC;
			bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
			bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			if (FAILED(device->CreateBuffer(&bd, nullptr, g_occGpu.cb.GetAddressOf()))) {
				LOG_WARN("Hud2D", "name tag constant buffer create failed; name tags are drawn without depth occlusion");
				g_occGpu.ps.Reset();
				return false;
			}
			g_occGpu.ok = true;
			return true;
		}

		void DepthOcclusionBeginCallback(const ImDrawList*, const ImDrawCmd* cmd)
		{
			ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
			ID3D11ShaderResourceView* depth = nullptr;
			int samples = 0;
			if (!ctx || !g_occGpu.ok || !Fx::GetSoftDepthSource(&depth, &samples) || !depth) {
				return;	// 奥行きが無い: ImGui のシェーダーのまま(今までの 2D)
			}
			const DepthOcclusionSlot* slot = static_cast<const DepthOcclusionSlot*>(cmd->UserCallbackData);
			D3D11_MAPPED_SUBRESOURCE mapped;
			if (FAILED(ctx->Map(g_occGpu.cb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
				return;
			}
			float* p = static_cast<float*>(mapped.pData);
			p[0] = slot ? slot->depth : 1.0f;
			p[1] = static_cast<float>(samples);
			p[2] = 0.0f;
			p[3] = 0.0f;
			ctx->Unmap(g_occGpu.cb.Get(), 0);
			// 替える前の値を覚える(End で戻す)。
			ctx->PSGetConstantBuffers(0, 1, &g_occPrevCb);
			ctx->PSGetShaderResources(1, 2, g_occPrevSrv);
			g_occBound = true;
			ID3D11Buffer* cb = g_occGpu.cb.Get();
			ctx->PSSetConstantBuffers(0, 1, &cb);
			ID3D11ShaderResourceView* srvs[2] = { samples > 1 ? depth : nullptr, samples > 1 ? nullptr : depth };	// t1=MSAA、t2=1サンプル
			ctx->PSSetShaderResources(1, 2, srvs);
			ctx->PSSetShader(g_occGpu.ps.Get(), nullptr, 0);
		}

		void DepthOcclusionEndCallback(const ImDrawList*, const ImDrawCmd*)
		{
			ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
			if (!ctx || !g_occBound) {
				return;
			}
			ctx->PSSetConstantBuffers(0, 1, &g_occPrevCb);
			ctx->PSSetShaderResources(1, 2, g_occPrevSrv);
			if (g_occPrevCb) { g_occPrevCb->Release(); g_occPrevCb = nullptr; }
			for (ID3D11ShaderResourceView*& s : g_occPrevSrv) {
				if (s) { s->Release(); s = nullptr; }
			}
			g_occBound = false;
			// ピクセルシェーダーなどは、この後に差し込む ImDrawCallback_ResetRenderState が ImGui の状態へ戻す。
		}
	}

	bool IsDepthOcclusionAvailable()
	{
		// 先に奥行きの有無を見る(ヘッドレス・直描きではシェーダーを読まない)。
		if (!Fx::GetSoftDepthSource(nullptr, nullptr)) {
			return false;
		}
		return EnsureDepthOcclusionShader();
	}

	void BeginDepthOcclusion(float tagDepth)
	{
		if (g_occOpen || !IsDepthOcclusionAvailable()) {
			return;
		}
		DepthOcclusionSlot& slot = g_occSlots[g_occNext];
		g_occNext = (g_occNext + 1) % static_cast<int>(sizeof(g_occSlots) / sizeof(g_occSlots[0]));
		slot.depth = tagDepth;
		DrawList()->AddCallback(&DepthOcclusionBeginCallback, &slot);
		g_occOpen = true;
	}

	void EndDepthOcclusion()
	{
		if (!g_occOpen) {
			return;
		}
		DrawList()->AddCallback(&DepthOcclusionEndCallback, nullptr);
		DrawList()->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
		g_occOpen = false;
	}

	bool IsJapaneseBoldFontReady()
	{
		return g_jpBoldFont != nullptr;
	}

	void GetFontAtlasSize(int& width, int& height)
	{
		width = height = 0;
		if (ImGui::GetCurrentContext() == nullptr) {
			return;
		}
		const ImFontAtlas* atlas = ImGui::GetIO().Fonts;
		width = atlas->TexWidth;
		height = atlas->TexHeight;
	}

	Vector2 MeasureString(const char* text, float size, bool japanese, bool bold)
	{
		if (!text || !*text) {
			return Vector2(0.0f, size);
		}
		const float s = CanvasScale();
		const float px = size * s;
		ImFont* font = PickFont(px, japanese, bold);
		const ImVec2 sz = font->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
		return Vector2(sz.x / s, size);
	}

#ifdef _DEBUG
	// Debug build only: when the font chosen for a string has no glyph for a character (it would be drawn as the fallback "?"),
	// log it once per character, so a missing kanji is found at once (add it to the kanji array in BuildJapaneseRanges).
	static void ReportMissingGlyphs(const ImFont* font, const char* text, bool japanese)
	{
		static std::set<unsigned> reported;
		const unsigned char* p = reinterpret_cast<const unsigned char*>(text);
		while (*p) {
			unsigned c = 0;
			int len = 1;
			if (p[0] < 0x80) { c = p[0]; }
			else if ((p[0] & 0xE0) == 0xC0 && (p[1] & 0xC0) == 0x80) { c = ((p[0] & 0x1Fu) << 6) | (p[1] & 0x3Fu); len = 2; }
			else if ((p[0] & 0xF0) == 0xE0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80) { c = ((p[0] & 0x0Fu) << 12) | ((p[1] & 0x3Fu) << 6) | (p[2] & 0x3Fu); len = 3; }
			else if ((p[0] & 0xF8) == 0xF0 && (p[1] & 0xC0) == 0x80 && (p[2] & 0xC0) == 0x80 && (p[3] & 0xC0) == 0x80) { c = 0x10000u; len = 4; }
			if (c >= 0x20 && c < 0x10000u && font->FindGlyphNoFallback(static_cast<ImWchar>(c)) == nullptr) {
				const unsigned key = c | (japanese ? 0x80000000u : 0u);
				if (reported.insert(key).second) {
					char one[8] = {};
					for (int i = 0; i < len && i < 4; ++i) { one[i] = static_cast<char>(p[i]); }
					LOG_WARN("Hud2D", "missing glyph U+%04X '%s' in the %s font (drawn as a fallback character). text: %s", c, one, japanese ? "Japanese" : "default", text);
				}
			}
			p += len;
		}
	}
#endif

	void DrawString(const char* text, const Vector2& pos, float size, const TextStyle& style, HAlign align, float anchorY)
	{
		if (!text || !*text) {
			return;
		}
		ImDrawList* dl = DrawList();
		const float s = CanvasScale();
		const float px = size * s;
		if (px < 1.0f) {
			return;
		}
		ImFont* font = PickFont(px, style.japanese, style.bold);
		{
			// 文字のアトラスの大きさを1回だけログに出す(太字を足した後の計測用)。
			static bool atlasLogged = false;
			if (!atlasLogged) {
				atlasLogged = true;
				const ImFontAtlas* atlas = ImGui::GetIO().Fonts;
				LOG_INFO("Hud2D", "font atlas %dx%d", atlas->TexWidth, atlas->TexHeight);
			}
		}
#ifdef _DEBUG
		ReportMissingGlyphs(font, text, style.japanese);
#endif

		ImVec2 p = ToScreenImVec(pos);
		const ImVec2 sz = font->CalcTextSizeA(px, FLT_MAX, 0.0f, text);
		if (align == HAlign::Center) {
			p.x -= sz.x * 0.5f;
		} else if (align == HAlign::Right) {
			p.x -= sz.x;
		}
		p.y -= px * anchorY;
		// せん断の軸=ベースライン(文字の下端)。Ascentは行の上端からベースラインまでの距離(焼いた大きさ基準)。
		const float baselineY = p.y + font->Ascent * (px / font->FontSize);

		// 縁取り: 文字を円周上にずらして重ね描きする(太いときは内側にもう一周)。縁取りは文字の後ろ。
		const float r = style.outlineWidth * s;
		if (r > 0.01f && style.outlineColor.w * style.alpha > 0.0f) {
			const ImVec4 oc = ToVec4(style.outlineColor, style.alpha);
			const int dirs = (r < 2.5f) ? 8 : 16;
			const int rings = (r > 5.0f) ? 2 : 1;
			for (int ring = 1; ring <= rings; ++ring) {
				const float rr = r * static_cast<float>(ring) / static_cast<float>(rings);
				const float phase = (ring % 2 == 0) ? (kPi / static_cast<float>(dirs)) : 0.0f;
				for (int d = 0; d < dirs; ++d) {
					const float a = 2.0f * kPi * static_cast<float>(d) / static_cast<float>(dirs) + phase;
					const float ox = std::cos(a) * rr;
					const float oy = std::sin(a) * rr;
					EmitText(dl, font, px, ImVec2(p.x + ox, p.y + oy), text, oc, oc, false, style.shear, baselineY + oy);
				}
			}
		}

		const bool gradient = style.topColor.x != style.bottomColor.x || style.topColor.y != style.bottomColor.y
			|| style.topColor.z != style.bottomColor.z || style.topColor.w != style.bottomColor.w;
		EmitText(dl, font, px, p, text, ToVec4(style.topColor, style.alpha), ToVec4(style.bottomColor, style.alpha),
			gradient, style.shear, baselineY);
	}

	void DrawRingSegmented(const Vector2& center, float radius, float thickness, int segments, float gapDegrees,
		float fill, const Color& onColor, const Color& offColor, float startDegrees)
	{
		if (segments < 1 || radius <= 0.0f || thickness <= 0.0f) {
			return;
		}
		ImDrawList* dl = DrawList();
		const float s = CanvasScale();
		const ImVec2 c = ToScreenImVec(center);
		const float rMid = (radius - thickness * 0.5f) * s;
		const float th = thickness * s;
		const ImU32 on = ToU32(onColor);
		const ImU32 off = ToU32(offColor);

		const float step = 360.0f / static_cast<float>(segments);
		const float gap = std::clamp(gapDegrees, 0.0f, step * 0.9f);
		const float toRad = kPi / 180.0f;
		const float f = Saturate(fill);
		for (int i = 0; i < segments; ++i) {
			const float a0 = startDegrees + step * static_cast<float>(i) + gap * 0.5f;
			const float a1 = startDegrees + step * static_cast<float>(i + 1) - gap * 0.5f;
			const float local = Saturate(f * static_cast<float>(segments) - static_cast<float>(i));
			const float am = a0 + (a1 - a0) * local;	// ここまでが満ちている
			StrokeArc(dl, c, rMid, a0 * toRad, am * toRad, on, th);
			StrokeArc(dl, c, rMid, am * toRad, a1 * toRad, off, th);
		}
	}

	void FillBox(const Vector2& min, const Vector2& max, const Color& color)
	{
		DrawList()->AddRectFilled(ToScreenImVec(min), ToScreenImVec(max), ToU32(color));
	}

	void FillBoxGradientV(const Vector2& min, const Vector2& max, const Color& topColor, const Color& bottomColor)
	{
		const ImU32 t = ToU32(topColor);
		const ImU32 b = ToU32(bottomColor);
		DrawList()->AddRectFilledMultiColor(ToScreenImVec(min), ToScreenImVec(max), t, t, b, b);
	}

	void FillBoxGradientH(const Vector2& min, const Vector2& max, const Color& leftColor, const Color& rightColor)
	{
		const ImU32 l = ToU32(leftColor);
		const ImU32 r = ToU32(rightColor);
		DrawList()->AddRectFilledMultiColor(ToScreenImVec(min), ToScreenImVec(max), l, r, r, l);
	}

	namespace {
		struct ImageEntry {
			bool used = false;
			int width = 0;
			int height = 0;
			Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> full;
			std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>> levels;
			std::vector<int> levelW;
			std::vector<int> levelH;
		};
		std::vector<ImageEntry> g_images;
		int g_imageLevelUsed = -1;
	}

	ImageId CreateImage(const char* path)
	{
		ImageEntry e;
		MipTextureInfo info;
		if (!LoadTextureWithMips(path, e.full, &info, true)) {
			LOG_WARN("Hud2D", "image load failed: %s", path);
			return kInvalidImage;
		}
		if (!CreateMipLevelViews(e.full.Get(), e.levels, e.levelW, e.levelH)) {
			LOG_WARN("Hud2D", "image mip views failed: %s", path);
			return kInvalidImage;
		}
		e.used = true;
		e.width = info.width;
		e.height = info.height;
		for (size_t i = 0; i < g_images.size(); ++i) {
			if (!g_images[i].used) { g_images[i] = std::move(e); return static_cast<ImageId>(i); }
		}
		g_images.push_back(std::move(e));
		return static_cast<ImageId>(g_images.size() - 1);
	}

	void ReleaseImage(ImageId id)
	{
		if (id < 0 || id >= static_cast<int>(g_images.size())) return;
		g_images[id] = ImageEntry();
	}

	bool IsImageValid(ImageId id)
	{
		return id >= 0 && id < static_cast<int>(g_images.size()) && g_images[id].used;
	}

	Vector2 GetImageSize(ImageId id)
	{
		if (!IsImageValid(id)) return Vector2(0.0f, 0.0f);
		return Vector2(static_cast<float>(g_images[id].width), static_cast<float>(g_images[id].height));
	}

	int GetImageLevelUsed() { return g_imageLevelUsed; }

	void DrawImage(ImageId id, const Vector2& pos, float width, HAlign align, float alpha)
	{
		if (!IsImageValid(id) || width <= 0.0f) return;
		const ImageEntry& e = g_images[id];
		const float height = width * static_cast<float>(e.height) / static_cast<float>(e.width);
		float left = pos.x;
		if (align == HAlign::Center) left -= width * 0.5f;
		else if (align == HAlign::Right) left -= width;
		const ImVec2 a = ToScreenImVec(Vector2(left, pos.y));
		const ImVec2 b = ToScreenImVec(Vector2(left + width, pos.y + height));
		// 画面上の幅以上で一番小さい段(無ければ最大の段=0)
		const float screenW = width * CanvasScale();
		int level = 0;
		for (int k = static_cast<int>(e.levels.size()) - 1; k >= 0; --k) {
			if (static_cast<float>(e.levelW[k]) >= screenW) { level = k; break; }
		}
		g_imageLevelUsed = level;
		const ImU32 tint = ImGui::ColorConvertFloat4ToU32(ImVec4(1.0f, 1.0f, 1.0f, Saturate(alpha)));
		DrawList()->AddImage(static_cast<ImTextureID>(e.levels[level].Get()), a, b, ImVec2(0.0f, 0.0f), ImVec2(1.0f, 1.0f), tint);
	}

	void StrokeBox(const Vector2& min, const Vector2& max, const Color& color, float thickness)
	{
		DrawList()->AddRect(ToScreenImVec(min), ToScreenImVec(max), ToU32(color), 0.0f, ImDrawFlags_None,
			thickness * CanvasScale());
	}

	void FillScreen(const Color& color)
	{
		DrawList()->AddRectFilled(ImVec2(0.0f, 0.0f), ImGui::GetIO().DisplaySize, ToU32(color));
	}

	namespace {
		Microsoft::WRL::ComPtr<ID3D11BlendState> g_additiveBlend;
		bool g_additiveTried = false;

		bool EnsureAdditiveBlend()
		{
			if (g_additiveTried) {
				return g_additiveBlend != nullptr;
			}
			g_additiveTried = true;
			ID3D11Device* device = Renderer::GetDevice();
			if (!device) {
				return false;
			}
			D3D11_BLEND_DESC bd = {};
			bd.RenderTarget[0].BlendEnable = TRUE;
			bd.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;	// ImGui のピクセルシェーダーは 頂点の色×白い画素 を出すので、RGB×A を足す
			bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
			bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
			bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
			bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
			bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
			bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
			if (FAILED(device->CreateBlendState(&bd, g_additiveBlend.GetAddressOf()))) {
				LOG_WARN("Hud2D", "additive blend state create failed; the additive screen flash is not drawn");
				g_additiveBlend.Reset();
				return false;
			}
			return true;
		}

		void AdditiveBeginCallback(const ImDrawList*, const ImDrawCmd*)
		{
			ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
			if (!ctx || !g_additiveBlend) {
				return;
			}
			const float factor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			ctx->OMSetBlendState(g_additiveBlend.Get(), factor, 0xffffffff);
		}
	}

	void FillScreenAdditive(const Color& color)
	{
		if (color.w <= 0.0f || !EnsureAdditiveBlend()) {
			return;
		}
		const float a = std::clamp(color.w, 0.0f, 1.0f);
		ImDrawList* list = DrawList();
		list->AddCallback(&AdditiveBeginCallback, nullptr);
		list->AddRectFilled(ImVec2(0.0f, 0.0f), ImGui::GetIO().DisplaySize, ToU32(Color(color.x, color.y, color.z, a)));
		list->AddCallback(ImDrawCallback_ResetRenderState, nullptr);	// ImGui のブレンド・シェーダーへ戻す
	}

	void FillArc(const Vector2& center, float radius, float thickness, float startDegrees, float endDegrees, const Color& color)
	{
		if (radius <= 0.0f || thickness <= 0.0f || color.w <= 0.0f) {
			return;
		}
		const float s = CanvasScale();
		const float toRad = kPi / 180.0f;
		StrokeArc(DrawList(), ToScreenImVec(center), (radius - thickness * 0.5f) * s, startDegrees * toRad, endDegrees * toRad,
			ToU32(color), thickness * s);
	}

	void FillCircle(const Vector2& center, float radius, const Color& color)
	{
		if (radius <= 0.0f || color.w <= 0.0f) {
			return;
		}
		DrawList()->AddCircleFilled(ToScreenImVec(center), radius * CanvasScale(), ToU32(color), 0);
	}

	void FillTriangle(const Vector2& p0, const Vector2& p1, const Vector2& p2, const Color& c0, const Color& c1, const Color& c2)
	{
		const ImVec2 pos[3] = { ToScreenImVec(p0), ToScreenImVec(p1), ToScreenImVec(p2) };
		const ImU32 col[3] = { ToU32(c0), ToU32(c1), ToU32(c2) };
		FillPolyWithFringe(DrawList(), pos, col, 3);
	}

	void FillQuad(const Vector2& p0, const Vector2& p1, const Vector2& p2, const Vector2& p3,
		const Color& c0, const Color& c1, const Color& c2, const Color& c3)
	{
		const ImVec2 pos[4] = { ToScreenImVec(p0), ToScreenImVec(p1), ToScreenImVec(p2), ToScreenImVec(p3) };
		const ImU32 col[4] = { ToU32(c0), ToU32(c1), ToU32(c2), ToU32(c3) };
		FillPolyWithFringe(DrawList(), pos, col, 4);
	}

	void FillPolygon(const Vector2* points, const Color* colors, int count)
	{
		if (!points || !colors || count < 3 || count > kMaxPolygonPoints) {
			return;
		}
		ImVec2 pos[kMaxPolygonPoints];
		ImU32 col[kMaxPolygonPoints];
		for (int i = 0; i < count; ++i) {
			pos[i] = ToScreenImVec(points[i]);
			col[i] = ToU32(colors[i]);
		}
		FillPolyWithFringe(DrawList(), pos, col, count);
	}

	void StrokePolygon(const Vector2* points, int count, const Color& color, float thickness)
	{
		if (!points || count < 3 || count > kMaxPolygonPoints || color.w <= 0.0f) {
			return;
		}
		ImVec2 pos[kMaxPolygonPoints];
		for (int i = 0; i < count; ++i) {
			pos[i] = ToScreenImVec(points[i]);
		}
		DrawList()->AddPolyline(pos, count, ToU32(color), ImDrawFlags_Closed, thickness * CanvasScale());
	}

	// ---------------------------------------------------------------------------------
	// 確認用のテスト表示
	// ---------------------------------------------------------------------------------

	void SetTestSheetVisible(bool visible)
	{
#ifdef _DEBUG
		g_testSheetVisible = visible;
#else
		(void)visible;
#endif
	}

	bool IsTestSheetVisible()
	{
#ifdef _DEBUG
		return g_testSheetVisible;
#else
		return false;
#endif
	}

#ifdef _DEBUG
	namespace {
		TextStyle MakeStyle(const Color& top, const Color& bottom, const Color& outline, float outlineWidth, float shear)
		{
			TextStyle st;
			st.topColor = top;
			st.bottomColor = bottom;
			st.outlineColor = outline;
			st.outlineWidth = outlineWidth;
			st.shear = shear;
			return st;
		}
	}

	void DrawTestSheet()
	{
		if (!g_testSheetVisible) {
			return;
		}
		const Layer prevLayer = g_layer;
		g_layer = Layer::Foreground;

		const Color paper = White();
		const TextStyle plain = MakeStyle(paper, paper, Color(0, 0, 0, 0), 0.0f, 0.0f);
		const Color navy = FromRgb(0x0A1220, 0.92f);

		// 背景と、仮想キャンバスの枠(座標の対応を確かめる)
		FillBox(Vector2(0.0f, 0.0f), Vector2(kCanvasWidth, kCanvasHeight), navy);
		StrokeBox(Vector2(2.0f, 2.0f), Vector2(kCanvasWidth - 2.0f, kCanvasHeight - 2.0f), FromRgb(0xFFD21A), 4.0f);
		DrawString("0,0", Vector2(14.0f, 10.0f), 26.0f, plain);
		DrawString("1920,1080", Vector2(kCanvasWidth - 14.0f, kCanvasHeight - 10.0f), 26.0f, plain, HAlign::Right, 1.0f);
		DrawString("HUD2D TEST SHEET   CANVAS 1920x1080   FONT RUSSO ONE", Vector2(kCanvasWidth * 0.5f, 14.0f), 30.0f, plain, HAlign::Center);

		// 行A: 大きい文字(白のグラデーション+青の縁取り+斜体 / オレンジ側)
		DrawString("GOAL!", Vector2(60.0f, 70.0f), 250.0f,
			MakeStyle(White(), FromRgb(0xBFE0FA), Blue(), 14.0f, 0.22f));
		DrawString("GOAL!", Vector2(1010.0f, 70.0f), 250.0f,
			MakeStyle(White(), FromRgb(0xFFDCC0), Orange(), 14.0f, 0.22f));

		// 行B: 部品を1つずつ足していく(せん断 / 縁取り / 上下グラデーション)
		const float rowB = 360.0f;
		const float sizeB = 76.0f;
		DrawString("PLAIN", Vector2(60.0f, rowB), sizeB, plain);
		DrawString("SHEAR", Vector2(400.0f, rowB), sizeB, MakeStyle(paper, paper, Color(0, 0, 0, 0), 0.0f, 0.25f));
		DrawString("OUTLINE", Vector2(760.0f, rowB), sizeB, MakeStyle(paper, paper, Blue(), 6.0f, 0.0f));
		DrawString("GRADIENT", Vector2(1180.0f, rowB), sizeB, MakeStyle(White(), Blue(), Color(0, 0, 0, 0), 0.0f, 0.0f));
		DrawString("ALL", Vector2(1640.0f, rowB), sizeB, MakeStyle(White(), FromRgb(0xFFC48A), Orange(), 6.0f, 0.25f));

		// 行C: 数字と記号(スコア・時計用)
		DrawString("0123456789 : . - ! ? %", Vector2(60.0f, 470.0f), 96.0f, MakeStyle(White(), FromRgb(0xBFE0FA), Blue(), 7.0f, 0.18f));
		DrawString("3 - 2     4:59", Vector2(1240.0f, 470.0f), 96.0f, MakeStyle(White(), FromRgb(0xFFDCC0), Orange(), 7.0f, 0.18f));

		// 行D: 小さい字(焼いた大きさの切り替えの確認)
		DrawString("The quick brown fox jumps over the lazy dog 0123456789", Vector2(60.0f, 600.0f), 48.0f, plain);
		DrawString("The quick brown fox jumps over the lazy dog 0123456789", Vector2(60.0f, 660.0f), 32.0f, plain);
		DrawString("The quick brown fox jumps over the lazy dog 0123456789", Vector2(60.0f, 704.0f), 22.0f, plain);

		// 行E: 刻みの輪(満ちる割合 0 / 25 / 50 / 75 / 100%)
		const float fills[5] = { 0.0f, 0.25f, 0.5f, 0.75f, 1.0f };
		const char* labels[5] = { "0%", "25%", "50%", "75%", "100%" };
		for (int i = 0; i < 5; ++i) {
			const Vector2 c(170.0f + 230.0f * static_cast<float>(i), 880.0f);
			DrawRingSegmented(c, 100.0f, 24.0f, 12, 6.0f, fills[i], Blue(), FromRgb(0x23405C), -90.0f);
			DrawString(labels[i], c, 40.0f, plain, HAlign::Center, 0.5f);
		}
		// ブーストメーター風(オレンジ・刻みが多い・太い)と、小さい輪
		DrawRingSegmented(Vector2(1440.0f, 880.0f), 130.0f, 34.0f, 20, 4.0f, 0.62f, Orange(), FromRgb(0x5A3A20), -90.0f);
		DrawString("62", Vector2(1440.0f, 880.0f), 84.0f, MakeStyle(White(), FromRgb(0xFFC48A), Orange(), 5.0f, 0.2f), HAlign::Center, 0.5f);
		DrawRingSegmented(Vector2(1700.0f, 880.0f), 56.0f, 14.0f, 8, 10.0f, 0.5f, White(), FromRgb(0x3A4A5A), -90.0f);
		DrawRingSegmented(Vector2(1830.0f, 880.0f), 56.0f, 14.0f, 36, 3.0f, 0.8f, Blue(), FromRgb(0x23405C), -90.0f);

		g_layer = prevLayer;
	}
#else
	void DrawTestSheet()
	{
	}
#endif

} // namespace Hud2D
