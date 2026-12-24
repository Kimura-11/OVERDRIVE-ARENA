#include "SpectateHud.h"
#include <algorithm>
#include <cstring>
#include <string>
#include "../../system/Hud2D.h"
#include "../../ui/UiTheme.h"
#include "../../ui/UiParts.h"

namespace {
	namespace T = Ui::Theme;

	Color Rgb(uint32_t rgb, float alpha = 1.0f) { return Hud2D::FromRgb(rgb, alpha); }

	// 間隔を広げた英字(ASCII)。leftAlign=anchorXが左端、そうでなければ中央。
	void DrawSpaced(const char* text, float anchorX, float centerY, float size, float spacing, const Hud2D::TextStyle& st, bool leftAlign)
	{
		const size_t len = std::strlen(text);
		if (len == 0) {
			return;
		}
		float widths[32] = {};
		const size_t count = std::min<size_t>(len, 31);
		float total = 0.0f;
		for (size_t i = 0; i < count; ++i) {
			const char s[2] = { text[i], '\0' };
			widths[i] = Hud2D::MeasureString(s, size).x;
			total += widths[i];
		}
		total += spacing * static_cast<float>(count - 1);
		float x = leftAlign ? anchorX : anchorX - total * 0.5f;
		for (size_t i = 0; i < count; ++i) {
			const char s[2] = { text[i], '\0' };
			Hud2D::DrawString(s, Vector2(x, centerY), size, st, Hud2D::HAlign::Left, 0.5f);
			x += widths[i] + spacing;
		}
	}

	// 札の名前(UTF-8)。ボットは名札と同じ「ボット N」。
	std::string EntryLabel(const SpectateHudText::Entry& e)
	{
		switch (e.kind) {
		case SpectateHudText::EntryKind::Director: return "ディレクター";
		case SpectateHudText::EntryKind::AutoCam: return "オートカム";
		default: return std::string("ボット ") + std::to_string(e.botNumber);
		}
	}

	// キーアイコンの幅(1文字は丸、2文字以上は長丸。ボタンガイドと同じ考え方)。
	float KeyCapWidth(const char* key)
	{
		const float r = T::kGuideCircleRadius;
		if (std::strlen(key) <= 1) {
			return r * 2.0f;
		}
		return std::max(r * 2.0f, Hud2D::MeasureString(key, T::kGuideKeySize).x + r * 1.1f);
	}

	// カメラの印(本体の角丸に近い箱+前のレンズの台形+丸いレンズ)。中心 (cx, cy)。
	void DrawCameraIcon(float cx, float cy, const Color& color)
	{
		const float w = T::kSpectBandIconWidth;
		const float h = T::kSpectBandIconHeight;
		const float bodyW = w * 0.68f;
		const float x0 = cx - w * 0.5f;
		Hud2D::FillBox(Vector2(x0, cy - h * 0.5f), Vector2(x0 + bodyW, cy + h * 0.5f), color);
		Hud2D::FillBox(Vector2(x0 + bodyW * 0.18f, cy - h * 0.5f - 4.0f), Vector2(x0 + bodyW * 0.48f, cy - h * 0.5f), color);	// 上の出っ張り
		const float lx = x0 + bodyW + 1.0f;
		Hud2D::FillQuad(Vector2(lx, cy - h * 0.18f), Vector2(cx + w * 0.5f, cy - h * 0.5f), Vector2(cx + w * 0.5f, cy + h * 0.5f), Vector2(lx, cy + h * 0.18f), color, color, color, color);
		Hud2D::FillCircle(Vector2(x0 + bodyW * 0.5f, cy + 1.0f), h * 0.26f, Rgb(T::kDark));
	}
}

void SpectateHud::Reset()
{
	m_content = SpectateHudText::Content();
}

void SpectateHud::Update(float deltaSeconds, const HudSnapshot& snapshot)
{
	(void)deltaSeconds;
	m_content = SpectateHudText::Build(snapshot);
}

void SpectateHud::DrawBand() const
{
	using namespace SpectateHudText;
	const Content& c = m_content;
	const float w = T::kSpectBandPlateWidth;
	const float h = T::kSpectBandPlateHeight;
	const float gap = T::kSpectBandGap;
	const float total = c.count * w + (c.count - 1) * gap;
	const float cx = Hud2D::kCanvasWidth * 0.5f;
	const float left = cx - total * 0.5f;
	const float y0 = T::kSpectBandTop;
	const float y1 = y0 + h;
	const float cy = (y0 + y1) * 0.5f;
	const float slant = h * T::kSlantTan;

	for (int i = 0; i < c.count; ++i) {
		const Entry& e = c.entries[i];
		const float x0 = left + i * (w + gap);
		Color top, bottom, border;
		if (e.selected) {
			top = Rgb(T::kSpectBandSelectedTop);
			bottom = Rgb(T::kSpectBandSelectedBottom);
			border = Rgb(T::kSpectBandSelectedBorder);
		} else if (e.kind == EntryKind::Bot && e.team == 1) {
			top = Rgb(T::kScoreboardOrangeTop);
			bottom = Rgb(T::kScoreboardOrangeBottom);
			border = Rgb(T::kSpectOrangeBorder);
		} else if (e.kind == EntryKind::Bot) {
			top = Rgb(T::kScoreboardBlueTop);
			bottom = Rgb(T::kScoreboardBlueBottom);
			border = Rgb(T::kSpectBlueBorder);
		} else {
			top = Rgb(T::kSpectBandGrayTop);
			bottom = Rgb(T::kSpectBandGrayBottom);
			border = Rgb(T::kSpectBandGrayBorder);
		}
		Ui::DrawSlantPlate(Vector2(x0, y0), Vector2(x0 + w, y1), top, bottom, border, T::kSpectBandAlpha);

		// 名前(入らなければ小さくする)
		const std::string label = EntryLabel(e);
		const float inner = w - slant * 2.0f - 12.0f;
		float size = T::kSpectBandTextSize;
		const float measured = Hud2D::MeasureString(label.c_str(), size, true, true).x;
		if (measured > inner && measured > 0.0f) {
			size = std::max(T::kSpectBandTextMinSize, size * inner / measured);
		}
		Hud2D::TextStyle st;
		st.japanese = true;
		st.bold = true;
		const Color text = e.selected ? Rgb(T::kDark) : Hud2D::White();
		st.topColor = text;
		st.bottomColor = text;
		Hud2D::DrawString(label.c_str(), Vector2(x0 + w * 0.5f, cy), size, st, Hud2D::HAlign::Center, 0.5f);

		// キーボードの表記: 札の下にその札の数字キー
		if (c.showDigits) {
			const std::string key = std::to_string(e.key);
			const float kw = KeyCapWidth(key.c_str());
			Ui::DrawGuideKeyCap(x0 + w * 0.5f - kw * 0.5f, y1 + T::kSpectBandKeyGap + T::kGuideCircleRadius, kw, key.c_str(), 1.0f);
		}
	}

	// コントローラーの表記: 帯の左の端に LB、右の端に RB
	if (c.showLbRb) {
		const float lbw = KeyCapWidth("LB");
		const float rbw = KeyCapWidth("RB");
		Ui::DrawGuideKeyCap(left - T::kSpectBandLbRbGap - lbw, cy, lbw, "LB", 1.0f);
		Ui::DrawGuideKeyCap(left + total + T::kSpectBandLbRbGap, cy, rbw, "RB", 1.0f);
	}

	// 帯の上: カメラの印と、選んでいるものの名前
	if (c.selected >= 0) {
		const std::string title = EntryLabel(c.entries[c.selected]);
		const float ts = T::kSpectBandTitleSize;
		const float tw = Hud2D::MeasureString(title.c_str(), ts, true, true).x;
		const float iconGap = 12.0f;
		const float rowW = T::kSpectBandIconWidth + iconGap + tw;
		const float rowY = y0 - T::kSpectBandTitleGap - ts * 0.5f;
		const float rx = cx - rowW * 0.5f;
		DrawCameraIcon(rx + T::kSpectBandIconWidth * 0.5f, rowY, Hud2D::White());
		Hud2D::TextStyle st;
		st.japanese = true;
		st.bold = true;
		st.topColor = Hud2D::White();
		st.bottomColor = Hud2D::White();
		Hud2D::DrawString(title.c_str(), Vector2(rx + T::kSpectBandIconWidth + iconGap, rowY), ts, st, Hud2D::HAlign::Left, 0.5f);
	}
}

void SpectateHud::Draw()
{
	if (!m_content.bannerVisible) {
		return;
	}
	const Hud2D::Layer previousLayer = Hud2D::GetLayer();
	Hud2D::SetLayer(Hud2D::Layer::Background);	// ポーズの暗転(前面)の下になる

	// 左上の SPECTATING の札(今のまま)
	{
		const Vector2 mn(T::kSpectBannerX, T::kSpectBannerY);
		const Vector2 mx(mn.x + T::kSpectBannerWidth, mn.y + T::kSpectBannerHeight);
		Ui::DrawSlantPlate(mn, mx, Rgb(T::kNavy), Rgb(T::kDark), Rgb(T::kBrightBlue), T::kSpectBannerAlpha);
		const float h = mx.y - mn.y;
		const float s = h * T::kSlantTan;
		const float cy = (mn.y + mx.y) * 0.5f;
		const float dotX = mn.x + s * 0.5f + 26.0f;
		Hud2D::FillCircle(Vector2(dotX, cy), T::kSpectBannerDotRadius, Rgb(T::kOrange));
		Hud2D::TextStyle st;
		st.topColor = Hud2D::White();
		st.bottomColor = Hud2D::White();
		DrawSpaced("SPECTATING", dotX + T::kSpectBannerDotRadius + 18.0f, cy, T::kSpectBannerTextSize, T::kSpectBannerTextSpacing, st, true);
	}

	if (m_content.bandVisible) {
		DrawBand();
	}

	Hud2D::SetLayer(previousLayer);
}