#include "UiParts.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include "UiTheme.h"
#include "../system/Logger.h"

namespace Ui {

	namespace {
		Color Rgb(uint32_t rgb, float a = 1.0f) { return Hud2D::FromRgb(rgb, a); }
		Color Lerp(const Color& a, const Color& b, float t)
		{
			return Color(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
		}
		Color WithAlpha(const Color& c, float a) { return Color(c.x, c.y, c.z, c.w * a); }

		// 平行四辺形(左右の辺が傾く)の4頂点。min〜max=外接矩形。inset>0で内側へ、<0で外側へ(辺に垂直に近い量)。
		// 上の辺が右へずれる「/」の向き: 左辺のxは上で min.x+s、下で min.x。
		struct Quad4 { Vector2 p[4]; };
		Quad4 SlantQuad(const Vector2& mn, const Vector2& mx, float inset)
		{
			const float h = mx.y - mn.y;
			const float s = h * Theme::kSlantTan;
			const float io = inset * 1.0223f;	// 1/cos(12度)
			const float y0 = mn.y + inset;
			const float y1 = mx.y - inset;
			const auto left = [&](float y) { return mn.x + s * (mx.y - y) / h; };
			const auto right = [&](float y) { return mx.x - s * (y - mn.y) / h; };
			Quad4 q;
			q.p[0] = Vector2(left(y0) + io, y0);
			q.p[1] = Vector2(right(y0) - io, y0);
			q.p[2] = Vector2(right(y1) - io, y1);
			q.p[3] = Vector2(left(y1) + io, y1);
			return q;
		}

		void FillQuadV(const Quad4& q, const Color& top, const Color& bottom)
		{
			Hud2D::FillQuad(q.p[0], q.p[1], q.p[2], q.p[3], top, top, bottom, bottom);
		}

		// 左上と右下を切った6頂点。expand>0で外側へ広げる。
		int CutBoxPoints(const Vector2& mn, const Vector2& mx, float expand, Vector2* out)
		{
			const float c = Theme::kCutCorner;
			const float x0 = mn.x - expand, y0 = mn.y - expand, x1 = mx.x + expand, y1 = mx.y + expand;
			out[0] = Vector2(x0 + c, y0);
			out[1] = Vector2(x1, y0);
			out[2] = Vector2(x1, y1 - c);
			out[3] = Vector2(x1 - c, y1);
			out[4] = Vector2(x0, y1);
			out[5] = Vector2(x0, y0 + c);
			return 6;
		}
	}

	// キーアイコン(白い丸、2文字以上は長丸+暗色のボタン名)。ボタンガイドとボタン内のキーアイコンで共有する。
	// x=左端、cy=中心のy、keyWidth=丸なら直径・長丸なら幅。
	void DrawGuideKeyCap(float x, float cy, float keyWidth, const char* key, float alpha)
	{
		const float r = Theme::kGuideCircleRadius;
		const Color white = Hud2D::White(alpha);
		Hud2D::FillCircle(Vector2(x + r, cy), r, white);
		if (keyWidth > r * 2.0f) {
			Hud2D::FillCircle(Vector2(x + keyWidth - r, cy), r, white);
			Hud2D::FillBox(Vector2(x + r, cy - r), Vector2(x + keyWidth - r, cy + r), white);
		}
		// 矢印のキー("<UP>" "<DOWN>" "<LEFT>" "<RIGHT>"。2026-12-15、段階4): Russo One は矢印の文字を持たないので、丸の中に暗色の三角形を描く。
		const int arrow = ArrowOfKeyName(key);
		if (arrow >= 0) {
			const Vector2 c(x + keyWidth * 0.5f, cy);
			const float a = r * 0.52f, b = r * 0.46f;	// 三角形の先端までの長さ、底辺の半分
			static const Vector2 kDir[4] = { Vector2(0.0f, -1.0f), Vector2(0.0f, 1.0f), Vector2(-1.0f, 0.0f), Vector2(1.0f, 0.0f) };
			const Vector2 d = kDir[arrow];
			const Vector2 side(-d.y, d.x);
			const Vector2 tip = c + d * a;
			const Vector2 base = c - d * (a * 0.6f);
			const Color dark = Rgb(Theme::kDark, alpha);
			Hud2D::FillTriangle(tip, base + side * b, base - side * b, dark, dark, dark);
			return;
		}
		Hud2D::TextStyle ks;
		ks.topColor = ks.bottomColor = Rgb(Theme::kDark);
		ks.alpha = alpha;
		Hud2D::DrawString(key, Vector2(x + keyWidth * 0.5f, cy), Theme::kGuideKeySize, ks, Hud2D::HAlign::Center, 0.5f);
	}

	int ArrowOfKeyName(const char* key)
	{
		if (!key) return -1;
		if (std::strcmp(key, "<UP>") == 0) return 0;
		if (std::strcmp(key, "<DOWN>") == 0) return 1;
		if (std::strcmp(key, "<LEFT>") == 0) return 2;
		if (std::strcmp(key, "<RIGHT>") == 0) return 3;
		return -1;
	}

	float KeyCapWidth(const char* key)
	{
		const float r = Theme::kGuideCircleRadius;
		if (!key || std::strlen(key) < 2 || ArrowOfKeyName(key) >= 0) {
			return r * 2.0f;
		}
		return std::max(r * 2.0f, Hud2D::MeasureString(key, Theme::kGuideKeySize).x + 28.0f);
	}

	void DrawSlantButton(const Vector2& mn, const Vector2& mx, const ButtonDesc& desc)
	{
		const bool selected = desc.state == ButtonState::Selected;
		const bool disabled = desc.state == ButtonState::Disabled;
		const float h = mx.y - mn.y;
		const float s = h * Theme::kSlantTan;
		const float fade = disabled ? Theme::kDisabledAlpha : 1.0f;

		if (selected) {
			// 外側の光彩: 形を拡大した半透明の層を重ねる(外側ほど薄い)。外側の層から先に描く。
			for (int i = Theme::kGlowLayers; i >= 1; --i) {
				const float t = static_cast<float>(Theme::kGlowLayers - i + 1) / static_cast<float>(Theme::kGlowLayers);
				const Quad4 q = SlantQuad(mn, mx, -Theme::kGlowStep * static_cast<float>(i));
				const Color c = Rgb(desc.orange ? Theme::kOrange : Theme::kBlue, Theme::kGlowAlpha * t);
				Hud2D::FillQuad(q.p[0], q.p[1], q.p[2], q.p[3], c, c, c, c);
			}
			const Quad4 body = SlantQuad(mn, mx, 0.0f);
			if (desc.orange) {
				FillQuadV(body, Rgb(Theme::kOrangeBright), Rgb(Theme::kOrange));
			} else {
				FillQuadV(body, Rgb(Theme::kBrightBlue), Rgb(Theme::kBlue));
			}
			// 二重の縁: 外側の暗い線+内側の明るい青の線。
			Hud2D::StrokePolygon(body.p, 4, Rgb(Theme::kDark, 0.95f), Theme::kBorderDarkWidth);
			const Quad4 inner = SlantQuad(mn, mx, Theme::kBorderInset);
			Hud2D::StrokePolygon(inner.p, 4, desc.orange ? Rgb(0xFFE2C4) : Rgb(Theme::kBorderLight), Theme::kBorderLightWidth);
			// 左端のオレンジの太い印(左辺に沿った帯)。
			const float w = Theme::kOrangeMarkWidth;
			const Vector2 a(mn.x + s, mn.y), b(mn.x + s + w, mn.y), c(mn.x + w, mx.y), d(mn.x, mx.y);
			const Color o = desc.orange ? Rgb(Theme::kWhite) : Rgb(Theme::kOrange);
			Hud2D::FillQuad(a, b, c, d, o, o, o, o);
		} else if (desc.state == ButtonState::Chosen) {
			// 選ばれている選択肢(カーソルは別の行): 青の地。光彩とオレンジの印は付けない。
			const Quad4 body = SlantQuad(mn, mx, 0.0f);
			FillQuadV(body, Rgb(Theme::kBlue, 0.9f), Rgb(0x0A4F9A, 0.9f));
			Hud2D::StrokePolygon(body.p, 4, Rgb(Theme::kDark, 0.95f), 3.5f);
			const Quad4 inner = SlantQuad(mn, mx, Theme::kBorderInset);
			Hud2D::StrokePolygon(inner.p, 4, Rgb(Theme::kBorderLight, 0.8f), 2.0f);
		} else {
			const Quad4 body = SlantQuad(mn, mx, 0.0f);
			if (desc.orange) {
				FillQuadV(body, Rgb(Theme::kOrange, Theme::kNormalFillAlpha * fade), Rgb(Theme::kOrangeDeep, Theme::kNormalFillAlpha * fade));
			} else {
				FillQuadV(body, Rgb(Theme::kNavy, Theme::kNormalFillAlpha * fade), Rgb(Theme::kNavyBottom, Theme::kNormalFillAlpha * fade));
			}
			Hud2D::StrokePolygon(body.p, 4, Rgb(Theme::kDark, 0.9f * fade), 2.5f);
			if (desc.hover && !disabled) {
				// マウスが乗っている: 地に明るい青を薄く重ね、内側に明るい縁を描く(選択中ほど強くしない)。
				FillQuadV(body, Rgb(Theme::kBrightBlue, Theme::kHoverFillAlpha), Rgb(Theme::kBlue, Theme::kHoverFillAlpha));
				const Quad4 inner = SlantQuad(mn, mx, Theme::kBorderInset);
				Hud2D::StrokePolygon(inner.p, 4, Rgb(Theme::kBorderLight, Theme::kHoverBorderAlpha), 2.0f);
			}
		}

		// 文字: 1行目=日本語の太字、2行目=通常の太さ。
		const bool tall = h >= Theme::kTallButtonHeight;
		const float labelSize = tall ? Theme::kLabelSizeTall : Theme::kLabelSizeShort;
		const float subSize = tall ? Theme::kSubSizeTall : Theme::kSubSizeShort;
		const bool hasSub = desc.subLabel && desc.subLabel[0];
		const Hud2D::HAlign align = desc.centered ? Hud2D::HAlign::Center : Hud2D::HAlign::Left;
		const float textX = desc.centered ? (mn.x + mx.x) * 0.5f : mn.x + s * 0.5f + Theme::kButtonTextPad;
		const float labelY = hasSub ? mn.y + h * 0.37f : (mn.y + mx.y) * 0.5f;
		const float subY = mn.y + h * 0.76f;

		Hud2D::TextStyle label;
		label.japanese = true;
		label.bold = true;
		label.topColor = Hud2D::White();
		label.bottomColor = Hud2D::White();
		label.alpha = fade;
		Hud2D::DrawString(desc.label, Vector2(textX, labelY), labelSize, label, align, 0.5f);

		if (hasSub) {
			Hud2D::TextStyle sub;
			sub.japanese = true;
			sub.topColor = selected ? Hud2D::White(0.92f) : Rgb(Theme::kSubText);
			sub.bottomColor = sub.topColor;
			sub.alpha = fade;
			Hud2D::DrawString(desc.subLabel, Vector2(textX, subY), subSize, sub, align, 0.5f);
		}

		// キーアイコン(リザルトのボタンの A の丸): 斜めの左辺の分と印の分を除いた左の内側に置く。
		// 幅はボタンガイドと同じ KeyCapWidth(1文字は今までと同じ丸、2文字以上は長丸。2026-12-15、段階4: キーボードの表記の「Enter」が丸からはみ出したため)。
		// 左端の位置は今までと同じで、長丸は右へ伸びる。ボタンの文字は中央のまま。
		if (desc.keyIcon && desc.keyIcon[0]) {
			const float x = mn.x + s * 0.5f + Theme::kOrangeMarkWidth + 20.0f;
			DrawGuideKeyCap(x, (mn.y + mx.y) * 0.5f, KeyCapWidth(desc.keyIcon), desc.keyIcon, fade);
		}
	}

	void DrawCutBox(const Vector2& mn, const Vector2& mx, BoxKind kind)
	{
		Vector2 pts[6];
		const uint32_t edge = (kind == BoxKind::Orange) ? Theme::kOrange : Theme::kBrightBlue;

		// 縁の光彩(広げた輪郭線を薄く重ねる)。
		for (int i = Theme::kBoxGlowLayers; i >= 1; --i) {
			const int n = CutBoxPoints(mn, mx, Theme::kBoxGlowStep * static_cast<float>(i), pts);
			const float t = static_cast<float>(Theme::kBoxGlowLayers - i + 1) / static_cast<float>(Theme::kBoxGlowLayers);
			Hud2D::StrokePolygon(pts, n, Rgb(edge, Theme::kBoxGlowAlpha * t), Theme::kBoxGlowStep);
		}

		// 地: 頂点の色を高さで決める(縦の線形グラデーションを頂点の補間で再現する)。
		const int n = CutBoxPoints(mn, mx, 0.0f, pts);
		Color cols[6];
		const Color top = Rgb(Theme::kNavy, Theme::kBoxFillAlpha);
		const Color bottom = Rgb(Theme::kDark, Theme::kBoxFillAlpha);
		const float height = std::max(mx.y - mn.y, 1.0f);
		for (int i = 0; i < n; ++i) {
			cols[i] = Lerp(top, bottom, std::clamp((pts[i].y - mn.y) / height, 0.0f, 1.0f));
		}
		Hud2D::FillPolygon(pts, cols, n);
		Hud2D::StrokePolygon(pts, n, Rgb(edge), Theme::kBoxLineWidth);
	}

	void DrawHeading(const char* text, const Vector2& pos, float size, HeadingKind kind, Hud2D::HAlign align, float letterSpacing, float alpha,
		const HeadingColors* colors)
	{
		if (!text || !*text) {
			return;
		}
		const float outline = Theme::kHeadingOutline * (size / 84.0f);
		const float extraScale = size / 84.0f;

		Hud2D::TextStyle body;
		body.shear = Theme::kSlantTan;
		body.alpha = alpha;	// 点滅など(1.0なら従来どおり。光彩の層も同じ倍率で薄くなる)
		if (kind == HeadingKind::Metal) {
			body.topColor = Hud2D::White();
			body.bottomColor = Rgb(Theme::kMetalShadow);
		} else {
			body.topColor = Rgb(Theme::kBrightBlue);
			body.bottomColor = Rgb(Theme::kBlue);
		}
		body.outlineColor = (kind == HeadingKind::Metal) ? Hud2D::Blue() : Rgb(Theme::kDark, 0.9f);
		body.outlineWidth = outline;
		uint32_t glowRgb = Theme::kBlue;
		float glowAlpha = Theme::kHeadingGlowAlpha;
		if (colors) {
			if (colors->customFill) {
				body.topColor = Rgb(colors->fillTop);
				body.bottomColor = Rgb(colors->fillBottom);
			}
			if (colors->customOutline) {
				body.outlineColor = Rgb(colors->outline, colors->outlineAlpha);
			}
			if (colors->customGlow) {
				glowRgb = colors->glow;
				glowAlpha = colors->glowAlpha;
			}
		}

		// 光彩: 縁取りを太くした、文字の塗りなし(アルファ0)の重ね描きを、本体の後ろに2回。
		Hud2D::TextStyle glow1 = body;
		glow1.topColor = glow1.bottomColor = Color(0, 0, 0, 0);
		glow1.outlineColor = Rgb(glowRgb, glowAlpha);
		Hud2D::TextStyle glow2 = glow1;
		glow1.outlineWidth = outline + Theme::kHeadingGlowExtra1 * extraScale;
		glow2.outlineWidth = outline + Theme::kHeadingGlowExtra2 * extraScale;

		const auto drawAll = [&](const Vector2& p, const char* str, Hud2D::HAlign a) {
			Hud2D::DrawString(str, p, size, glow1, a, 0.5f);
			Hud2D::DrawString(str, p, size, glow2, a, 0.5f);
			Hud2D::DrawString(str, p, size, body, a, 0.5f);
		};

		if (letterSpacing <= 0.0f) {
			drawAll(pos, text, align);
			return;
		}

		// 文字の間隔を広げる: 1文字ずつ描く(ASCIIだけの見出し用)。
		const int len = static_cast<int>(std::strlen(text));
		float advance[64] = {};
		const int count = std::min(len, 63);
		float total = 0.0f;
		for (int i = 0; i < count; ++i) {
			const char one[2] = { text[i], '\0' };
			advance[i] = Hud2D::MeasureString(one, size).x;
			total += advance[i] + (i + 1 < count ? letterSpacing : 0.0f);
		}
		float x = pos.x;
		if (align == Hud2D::HAlign::Center) {
			x -= total * 0.5f;
		} else if (align == Hud2D::HAlign::Right) {
			x -= total;
		}
		for (int i = 0; i < count; ++i) {
			if (text[i] != ' ') {
				const char one[2] = { text[i], '\0' };
				drawAll(Vector2(x, pos.y), one, Hud2D::HAlign::Left);
			}
			x += advance[i] + letterSpacing;
		}
	}

	void DrawChevron(float centerX, float topY, float width)
	{
		const float hb = Theme::kChevronBlueHeight;
		const float ho = Theme::kChevronOrangeHeight;
		const float in = Theme::kChevronInset;
		const float half = width * 0.5f;
		const Color bTop = Rgb(Theme::kBrightBlue), bBottom = Rgb(Theme::kBlue);
		Hud2D::FillQuad(Vector2(centerX - half, topY), Vector2(centerX + half, topY),
			Vector2(centerX + half - in, topY + hb), Vector2(centerX - half + in, topY + hb), bTop, bTop, bBottom, bBottom);
		const Color o = Rgb(Theme::kOrange);
		Hud2D::FillQuad(Vector2(centerX - half + in, topY + hb), Vector2(centerX + half - in, topY + hb),
			Vector2(centerX + half - in * 2.0f, topY + hb + ho), Vector2(centerX - half + in * 2.0f, topY + hb + ho), o, o, o, o);
	}

	void DrawSpeedLines()
	{
		DrawSpeedLines(Theme::kSelectSpeedLines, static_cast<int>(sizeof(Theme::kSelectSpeedLines) / sizeof(Theme::kSelectSpeedLines[0])));
	}

	void DrawSpeedLines(const Theme::SpeedLine* lines, int count)
	{
		for (int i = 0; i < count; ++i) {
			const Theme::SpeedLine& l = lines[i];
			const Color edge = Rgb(l.orange ? Theme::kOrange : Theme::kBrightBlue, l.alpha);
			const Color none = WithAlpha(edge, 0.0f);
			const float y0 = l.y - l.thickness * 0.5f, y1 = l.y + l.thickness * 0.5f;
			if (l.fromRight) {
				const float xe = Hud2D::kCanvasWidth;
				Hud2D::FillQuad(Vector2(xe - l.length, y0), Vector2(xe, y0), Vector2(xe, y1), Vector2(xe - l.length, y1), none, edge, edge, none);
			} else {
				Hud2D::FillQuad(Vector2(0.0f, y0), Vector2(l.length, y0), Vector2(l.length, y1), Vector2(0.0f, y1), edge, none, none, edge);
			}
		}
	}

	namespace {
		// ボタンガイドの寸法(描画と当たり判定で共有)。
		struct GuideMetrics {
			float keyWidths[8] = {};	// 丸(1文字)は直径、2文字以上("LB"、"RB")は長丸の幅
			float widths[8] = {};		// 丸+説明の幅
			float xs[8] = {};			// 各項目の左端のx
			int n = 0;
		};
		GuideMetrics ComputeGuideMetrics(const GuideItem* items, int count, const Vector2& center)
		{
			GuideMetrics m;
			const float r = Theme::kGuideCircleRadius;
			m.n = std::min(count, 8);
			float total = 0.0f;
			for (int i = 0; i < m.n; ++i) {
				m.keyWidths[i] = KeyCapWidth(items[i].key);

				m.widths[i] = m.keyWidths[i] + 14.0f + Hud2D::MeasureString(items[i].text, Theme::kGuideTextSize, true).x;
				total += m.widths[i] + (i + 1 < m.n ? Theme::kGuideItemGap : 0.0f);
			}
			float x = center.x - total * 0.5f;
			for (int i = 0; i < m.n; ++i) {
				m.xs[i] = x;
				x += m.widths[i] + Theme::kGuideItemGap;
			}
			return m;
		}

		// 丸(または長丸)を描く。x=左端、keyWidth=丸なら直径・長丸なら幅、radius=半径。
		void FillGuidePill(float x, float cy, float keyWidth, float radius, const Color& color)
		{
			const float r0 = Theme::kGuideCircleRadius;
			const float grow = radius - r0;
			Hud2D::FillCircle(Vector2(x + r0, cy), radius, color);
			if (keyWidth > r0 * 2.0f) {
				Hud2D::FillCircle(Vector2(x + keyWidth - r0, cy), radius, color);
				Hud2D::FillBox(Vector2(x + r0, cy - radius), Vector2(x + keyWidth - r0, cy + radius), color);
			}
			(void)grow;
		}
	}

	void LayoutButtonGuide(const GuideItem* items, int count, const Vector2& center, GuideRect* out)
	{
		if (!items || count <= 0 || !out) {
			return;
		}
		const GuideMetrics m = ComputeGuideMetrics(items, count, center);
		const float r = Theme::kGuideCircleRadius;
		for (int i = 0; i < m.n; ++i) {
			out[i].min = Vector2(m.xs[i] - 6.0f, center.y - r - 6.0f);
			out[i].max = Vector2(m.xs[i] + m.widths[i] + 6.0f, center.y + r + 6.0f);
		}
	}

	void DrawButtonGuide(const GuideItem* items, int count, const Vector2& center, int hoverIndex)
	{
		if (!items || count <= 0) {
			return;
		}
		const float r = Theme::kGuideCircleRadius;
		const GuideMetrics m = ComputeGuideMetrics(items, count, center);
		for (int i = 0; i < m.n; ++i) {
			const float x = m.xs[i];
			if (i == hoverIndex) {
				// マウスが乗っている: 明るい青の縁と淡い光を、丸の外側へ重ねる。
				const float dx = 4.0f;
				FillGuidePill(x - dx * 2.0f, center.y, m.keyWidths[i] + dx * 4.0f, r + dx * 2.0f, Rgb(Theme::kBrightBlue, 0.28f));
				FillGuidePill(x - dx, center.y, m.keyWidths[i] + dx * 2.0f, r + dx, Rgb(Theme::kBrightBlue));
			}
			DrawGuideKeyCap(x, center.y, m.keyWidths[i], items[i].key, 1.0f);
			Hud2D::TextStyle text;
			text.japanese = true;
			Hud2D::DrawString(items[i].text, Vector2(x + m.keyWidths[i] + 14.0f, center.y), Theme::kGuideTextSize, text, Hud2D::HAlign::Left, 0.5f);
		}
	}
	void DrawKeyHint(const Vector2& topLeft, const char* const* keys, int keyCount, const char* text, float alpha)
	{
		if (!keys || keyCount <= 0 || !text) {
			return;
		}
		const int n = std::min(keyCount, 4);
		const float r = Theme::kGuideCircleRadius;
		float keyW[4] = {};
		float total = 0.0f;
		for (int i = 0; i < n; ++i) {
			keyW[i] = KeyCapWidth(keys[i]);

			total += keyW[i] + (i + 1 < n ? Theme::kKeyHintKeyGap : 0.0f);
		}
		Hud2D::TextStyle ts;
		ts.japanese = true;
		ts.alpha = alpha;
		const float textW = Hud2D::MeasureString(text, Theme::kKeyHintTextSize, true).x;
		const float pad = Theme::kKeyHintPad;
		const float height = r * 2.0f + pad * 2.0f;
		const float width = pad + total + Theme::kKeyHintTextGap + textW + pad;
		const float cy = topLeft.y + height * 0.5f;
		Hud2D::FillBox(topLeft, Vector2(topLeft.x + width, topLeft.y + height), Rgb(Theme::kDark, Theme::kKeyHintAlpha * alpha));
		float x = topLeft.x + pad;
		for (int i = 0; i < n; ++i) {
			DrawGuideKeyCap(x, cy, keyW[i], keys[i], alpha);
			x += keyW[i] + Theme::kKeyHintKeyGap;
		}
		x += Theme::kKeyHintTextGap - Theme::kKeyHintKeyGap;
		Hud2D::DrawString(text, Vector2(x, cy), Theme::kKeyHintTextSize, ts, Hud2D::HAlign::Left, 0.5f);
	}

	Vector2 MeasureKeyHint(const char* const* keys, int keyCount, const char* text)
	{
		if (!keys || keyCount <= 0 || !text) {
			return Vector2(0.0f, 0.0f);
		}
		const int n = std::min(keyCount, 4);
		const float r = Theme::kGuideCircleRadius;
		float total = 0.0f;
		for (int i = 0; i < n; ++i) {
			float w = r * 2.0f;
			if (std::strlen(keys[i]) >= 2) {
				w = std::max(r * 2.0f, Hud2D::MeasureString(keys[i], Theme::kGuideKeySize).x + 28.0f);
			}
			total += w + (i + 1 < n ? Theme::kKeyHintKeyGap : 0.0f);
		}
		const float textW = Hud2D::MeasureString(text, Theme::kKeyHintTextSize, true).x;
		const float pad = Theme::kKeyHintPad;
		return Vector2(pad + total + Theme::kKeyHintTextGap + textW + pad, r * 2.0f + pad * 2.0f);
	}

	void DrawSlantPlate(const Vector2& mn, const Vector2& mx, const Color& top, const Color& bottom, const Color& innerBorder, float alpha)
	{
		const Quad4 body = SlantQuad(mn, mx, 0.0f);
		FillQuadV(body, WithAlpha(top, alpha), WithAlpha(bottom, alpha));
		Hud2D::StrokePolygon(body.p, 4, Rgb(Theme::kDark, 0.95f * alpha), Theme::kBorderDarkWidth);
		const Quad4 inner = SlantQuad(mn, mx, Theme::kBorderInset);
		Hud2D::StrokePolygon(inner.p, 4, WithAlpha(innerBorder, alpha), Theme::kBorderLightWidth);
	}

	float ArrowKeyCapWidth()
	{
		return Theme::kGuideCircleRadius * 2.0f;
	}

	void DrawArrowKeyCap(float x, float cy, bool pointRight, float alpha)
	{
		const float r = Theme::kGuideCircleRadius;
		const Vector2 c(x + r, cy);
		Hud2D::FillCircle(c, r, Hud2D::White(alpha));
		const Color dark = Rgb(Theme::kDark, alpha);
		const float h = r * 0.52f;			// 三角の高さの半分
		const float w = r * 0.46f;			// 三角の幅の半分
		const float dir = pointRight ? 1.0f : -1.0f;
		// 重心が丸の中心に来るよう、先端を少し外側へ寄せる。
		Hud2D::FillTriangle(Vector2(c.x + dir * w * 1.1f, c.y), Vector2(c.x - dir * w * 0.9f, c.y - h), Vector2(c.x - dir * w * 0.9f, c.y + h), dark, dark, dark);
	}

	void DrawGuideBand(float top, float height)
	{
		Hud2D::FillBox(Vector2(0.0f, top), Vector2(Hud2D::kCanvasWidth, top + height), Rgb(Theme::kDark, Theme::kGuideBandAlpha));
	}

	void DrawLogoPlaceholder()
	{
		const Vector2 a(Theme::kLogoLeft, Theme::kLogoTop);
		const Vector2 b(Theme::kLogoLeft + Theme::kLogoWidth, Theme::kLogoTop + Theme::kLogoHeight);
		Hud2D::StrokeBox(a, b, Hud2D::White(0.22f), 2.0f);
		Hud2D::TextStyle t;
		t.alpha = 0.35f;
		Hud2D::DrawString("LOGO", Vector2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), 44.0f, t, Hud2D::HAlign::Center, 0.5f);
	}

	namespace {
		Hud2D::ImageId g_logo = Hud2D::kInvalidImage;
		bool g_logoTried = false;	// 読みを試したか(失敗しても毎フレーム読み直さない)
	}

	void DrawLogo(const Vector2& pos, float width, Hud2D::HAlign align, float alpha)
	{
		if (!g_logoTried) {
			g_logoTried = true;
			g_logo = Hud2D::CreateImage(Theme::kLogoImagePath);
			if (g_logo == Hud2D::kInvalidImage) {
				LOG_WARN("Ui", "logo image not available (%s); drawing the placeholder frame", Theme::kLogoImagePath);
			}
		}
		if (Hud2D::IsImageValid(g_logo)) {
			Hud2D::DrawImage(g_logo, pos, width, align, alpha);
			return;
		}
		// 仮の枠(同じ位置・幅)
		const float height = width * Theme::kLogoAspect;
		float left = pos.x;
		if (align == Hud2D::HAlign::Center) left -= width * 0.5f;
		else if (align == Hud2D::HAlign::Right) left -= width;
		const Vector2 a(left, pos.y), b(left + width, pos.y + height);
		Hud2D::StrokeBox(a, b, Hud2D::White(0.22f * alpha), 2.0f);
		Hud2D::TextStyle t;
		t.alpha = 0.35f * alpha;
		Hud2D::DrawString("LOGO", Vector2((a.x + b.x) * 0.5f, (a.y + b.y) * 0.5f), 44.0f, t, Hud2D::HAlign::Center, 0.5f);
	}

	void DrawMemberTable(const MemberTableDesc& desc, float titleCenterX, float titleY, float scale)
	{
		namespace T = Theme;
		// 位置と大きさ(2026-11-28): 見出しの中心を基準に、全部の座標と大きさを scale 倍して (titleCenterX, titleY) へ動かす。
		// 既定値(VS ボット設定の位置・1倍)のときは、今までと同じ式の値をそのまま使う(見た目を変えないため)。
		const bool identity = (scale == 1.0f && titleCenterX == T::kMemberCenterX && titleY == T::kMemberTitleY);
		const auto X = [&](float x) { return identity ? x : titleCenterX + (x - T::kMemberCenterX) * scale; };
		const auto Y = [&](float y) { return identity ? y : titleY + (y - T::kMemberTitleY) * scale; };
		const auto S = [&](float v) { return identity ? v : v * scale; };
		const float cx = T::kMemberCenterX;
		DrawHeading(desc.title, Vector2(X(cx), Y(T::kMemberTitleY)), S(T::kMemberTitleSize), HeadingKind::BrightBlue, Hud2D::HAlign::Center, S(T::kMemberTitleSpacing));

		const float bandH = T::kMemberBandHeight;
		const float s = bandH * T::kSlantTan;
		struct Side { float centerX; uint32_t top; uint32_t bottom; uint32_t line; const char* text; const char* const* names; int count; };
		const Side sides[2] = {
			{ cx - T::kMemberColumnOffset, T::kBrightBlue, T::kBlue, T::kBlue, "BLUE", desc.blueNames, desc.blueCount },
			{ cx + T::kMemberColumnOffset, T::kOrangeBright, T::kOrange, T::kOrange, "ORANGE", desc.orangeNames, desc.orangeCount },
		};
		for (const Side& side : sides) {
			const float x0 = side.centerX - T::kMemberBandWidth * 0.5f;
			const float x1 = side.centerX + T::kMemberBandWidth * 0.5f;
			const float y0 = T::kMemberBandTop;
			const float y1 = y0 + bandH;
			// 帯(平行四辺形。上の辺が右へずれる)
			const Vector2 pts[4] = { Vector2(X(x0 + s), Y(y0)), Vector2(X(x1), Y(y0)), Vector2(X(x1 - s), Y(y1)), Vector2(X(x0), Y(y1)) };
			const Color cols[4] = { Rgb(side.top), Rgb(side.top), Rgb(side.bottom), Rgb(side.bottom) };
			Hud2D::FillPolygon(pts, cols, 4);
			Hud2D::StrokePolygon(pts, 4, Rgb(T::kDark, 0.9f), S(3.0f));
			DrawHeading(side.text, Vector2(X(side.centerX), Y((y0 + y1) * 0.5f)), S(T::kMemberBandTextSize), HeadingKind::Metal, Hud2D::HAlign::Center, S(4.0f));
			// 名前の行
			for (int i = 0; i < side.count && i < 3; ++i) {
				const float ry0 = T::kMemberRowTop + static_cast<float>(i) * (T::kMemberRowHeight + T::kMemberRowGap);
				const float ry1 = ry0 + T::kMemberRowHeight;
				Hud2D::FillBoxGradientV(Vector2(X(x0), Y(ry0)), Vector2(X(x1), Y(ry1)), Rgb(T::kNavy, T::kMemberRowAlpha), Rgb(T::kNavyBottom, T::kMemberRowAlpha));
				Hud2D::FillBox(Vector2(X(x0), Y(ry0)), Vector2(X(x0 + T::kMemberRowLine), Y(ry1)), Rgb(side.line));
				Hud2D::TextStyle ns;
				ns.japanese = true;
				ns.bold = true;
				Hud2D::DrawString(side.names[i], Vector2(X(x0 + T::kMemberRowLine + 22.0f), Y((ry0 + ry1) * 0.5f)), S(T::kMemberRowTextSize), ns, Hud2D::HAlign::Left, 0.5f);
			}
		}
		// 間の大きな VS(金属調の斜体)
		DrawHeading("VS", Vector2(X(cx), Y(T::kMemberBandTop + bandH * 0.5f)), S(T::kMemberVsSize), HeadingKind::Metal);
	}

	void DrawResultTable(const ResultTableDesc& desc)
	{
		namespace T = Theme;
		const int cols = std::clamp(desc.columnCount, 1, kResultMaxColumns);
		const int rows = std::clamp(desc.rowCount, 0, kResultMaxRows);
		const float left = T::kResultTableCenterX - T::kResultTableWidth * 0.5f;
		const float right = left + T::kResultTableWidth;

		// 2列目以降は、右端から左へ固定幅で並べる。先頭の列(名前)は左端から。
		float centers[kResultMaxColumns] = {};
		float x = right;
		for (int c = cols - 1; c >= 1; --c) {
			centers[c] = x - desc.columns[c].width * 0.5f;
			x -= desc.columns[c].width;
		}
		const float nameX = left + T::kResultRowLine + T::kResultNamePad;

		// 列の見出し(PLAYER / GOALS)
		const float headerY = T::kResultTableHeaderTop + T::kResultTableHeaderHeight * 0.5f;
		for (int c = 0; c < cols; ++c) {
			if (c == 0) {
				DrawHeading(desc.columns[c].header, Vector2(nameX, headerY), T::kResultTableHeaderSize, HeadingKind::BrightBlue, Hud2D::HAlign::Left, 6.0f);
			} else {
				DrawHeading(desc.columns[c].header, Vector2(centers[c], headerY), T::kResultTableHeaderSize, HeadingKind::BrightBlue, Hud2D::HAlign::Center, 6.0f);
			}
		}

		// 行: 青チームは青い地+濃い青の縦線、オレンジチームはオレンジの地+オレンジの縦線。
		const float rowH = (rows <= 2) ? T::kResultRowHeightBig : (rows <= 4 ? T::kResultRowHeightMid : T::kResultRowHeightSmall);
		for (int i = 0; i < rows; ++i) {
			const ResultRow& row = desc.rows[i];
			const float y0 = T::kResultTableRowsTop + static_cast<float>(i) * (rowH + T::kResultRowGap);
			const float y1 = y0 + rowH;
			const uint32_t fillL = row.orange ? T::kResultOrangeRowLeft : T::kResultBlueRowLeft;
			const uint32_t fillR = row.orange ? T::kResultOrangeRowRight : T::kResultBlueRowRight;
			const uint32_t line = row.orange ? T::kResultOrangeRowLine : T::kResultBlueRowLine;
			Hud2D::FillBoxGradientH(Vector2(left, y0), Vector2(right, y1), Rgb(fillL, T::kResultRowAlpha), Rgb(fillR, T::kResultRowAlpha));
			Hud2D::FillBox(Vector2(left, y0), Vector2(left + T::kResultRowLine, y1), Rgb(line));
			for (int c = 0; c < cols; ++c) {
				if (!row.cells[c]) {
					continue;
				}
				if (c == 0) {
					Hud2D::TextStyle ns;
					ns.japanese = true;
					ns.bold = true;
					Hud2D::DrawString(row.cells[c], Vector2(nameX, (y0 + y1) * 0.5f), T::kResultRowNameSize, ns, Hud2D::HAlign::Left, 0.5f);
				} else {
					Hud2D::TextStyle vs;
					Hud2D::DrawString(row.cells[c], Vector2(centers[c], (y0 + y1) * 0.5f), T::kResultRowValueSize, vs, Hud2D::HAlign::Center, 0.5f);
				}
			}
		}
	}

	namespace {
		Hud2D::ImageId g_icon = Hud2D::kInvalidImage;
		bool g_iconTried = false;	// 読みを試したか(失敗しても毎フレーム読み直さない。警告は1回だけ)
	}

	void DrawIcon(const Vector2& center, float alpha)
	{
		if (alpha <= 0.0f) {
			return;
		}
		if (!g_iconTried) {
			g_iconTried = true;
			g_icon = Hud2D::CreateImage(Theme::kIconImagePath);
			if (g_icon == Hud2D::kInvalidImage) {
				LOG_WARN("Ui", "icon image not available (%s); drawing the placeholder (chevron and speed lines)", Theme::kIconImagePath);
			}
		}
		if (Hud2D::IsImageValid(g_icon)) {
			// 幅は kTitleIconWidth、縦長の画像は高さを kTitleIconMaxHeight で抑える。中心を center に置く。
			const Vector2 size = Hud2D::GetImageSize(g_icon);
			float width = Theme::kTitleIconWidth;
			float height = (size.x > 0.0f) ? width * size.y / size.x : width;
			if (height > Theme::kTitleIconMaxHeight && height > 0.0f) {
				width *= Theme::kTitleIconMaxHeight / height;
				height = Theme::kTitleIconMaxHeight;
			}
			Hud2D::DrawImage(g_icon, Vector2(center.x, center.y - height * 0.5f), width, Hud2D::HAlign::Center, alpha);
			return;
		}
		// 仮の表示: 中央に山形の飾り(青とオレンジ)、その左右に短いスピード線(中央側が濃く、外へ消える)。
		const float w = Theme::kIconPlaceholderChevronWidth;
		const float hb = Theme::kChevronBlueHeight * 2.0f;
		const float ho = Theme::kChevronOrangeHeight * 2.0f;
		const float in = Theme::kChevronInset * 2.0f;
		const float half = w * 0.5f;
		const float top = center.y - (hb + ho) * 0.5f;
		const Color bTop = Rgb(Theme::kBrightBlue, alpha), bBottom = Rgb(Theme::kBlue, alpha), o = Rgb(Theme::kOrange, alpha);
		Hud2D::FillQuad(Vector2(center.x - half, top), Vector2(center.x + half, top),
			Vector2(center.x + half - in, top + hb), Vector2(center.x - half + in, top + hb), bTop, bTop, bBottom, bBottom);
		Hud2D::FillQuad(Vector2(center.x - half + in, top + hb), Vector2(center.x + half - in, top + hb),
			Vector2(center.x + half - in * 2.0f, top + hb + ho), Vector2(center.x - half + in * 2.0f, top + hb + ho), o, o, o, o);
		const float len = Theme::kIconPlaceholderLineLength;
		const float gap = half + 24.0f;
		const float ys[3] = { center.y - 14.0f, center.y, center.y + 14.0f };
		const float lens[3] = { len * 0.7f, len, len * 0.55f };
		for (int i = 0; i < 3; ++i) {
			const float y0 = ys[i] - 1.5f, y1 = ys[i] + 1.5f;
			const Color left = Rgb(i == 1 ? Theme::kOrange : Theme::kBrightBlue, 0.75f * alpha);
			const Color right = Rgb(i == 1 ? Theme::kBrightBlue : Theme::kOrange, 0.75f * alpha);
			const Color none = WithAlpha(left, 0.0f), noneR = WithAlpha(right, 0.0f);
			const float lx1 = center.x - gap, lx0 = lx1 - lens[i];
			Hud2D::FillQuad(Vector2(lx0, y0), Vector2(lx1, y0), Vector2(lx1, y1), Vector2(lx0, y1), none, left, left, none);
			const float rx0 = center.x + gap, rx1 = rx0 + lens[i];
			Hud2D::FillQuad(Vector2(rx0, y0), Vector2(rx1, y0), Vector2(rx1, y1), Vector2(rx0, y1), right, noneR, noneR, right);
		}
	}

	void ReleaseIcon()
	{
		Hud2D::ReleaseImage(g_icon);
		g_icon = Hud2D::kInvalidImage;
		g_iconTried = false;
	}

	bool IsIconLoaded()
	{
		return Hud2D::IsImageValid(g_icon);
	}

	bool IconTried()
	{
		return g_iconTried;
	}

	void ReleaseLogo()
	{
		Hud2D::ReleaseImage(g_logo);
		g_logo = Hud2D::kInvalidImage;
		g_logoTried = false;	// 解放後にまた描かれたら読み直す
	}

	bool IsLogoLoaded()
	{
		return Hud2D::IsImageValid(g_logo);
	}

} // namespace Ui
