#include "ReplayHud.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <string>
#include "../HudNames.h"
#include "../../system/Hud2D.h"
#include "../../ui/UiTheme.h"
#include "../../ui/UiParts.h"

namespace {
	namespace T = Ui::Theme;

	Color Rgb(uint32_t rgb, float alpha = 1.0f) { return Hud2D::FromRgb(rgb, alpha); }

	// 間隔を広げた英字(ASCII)。leftAlign=anchorX が左端、そうでなければ中央。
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

	// 時計のアイコン: 白い輪と、12時と3時を指す2本の針。
	void DrawClockIcon(const Vector2& c, float r)
	{
		const Color white = Hud2D::White();
		Hud2D::FillArc(c, r, r * 0.22f, -90.0f, 270.0f, white);
		const float w = r * 0.13f;
		const float up = r * 0.58f;
		const float right = r * 0.46f;
		Hud2D::FillQuad(Vector2(c.x - w, c.y + w), Vector2(c.x - w, c.y - up), Vector2(c.x + w, c.y - up), Vector2(c.x + w, c.y + w), white, white, white, white);
		Hud2D::FillQuad(Vector2(c.x - w, c.y - w), Vector2(c.x + right, c.y - w), Vector2(c.x + right, c.y + w), Vector2(c.x - w, c.y + w), white, white, white, white);
	}

	// ボールのアイコン: 白い円の中に、暗い五角形(サッカーボールの模様の単純な形)。
	void DrawBallIcon(const Vector2& c, float r)
	{
		Hud2D::FillCircle(c, r, Hud2D::White());
		Vector2 pts[5];
		Color cols[5];
		const float pr = r * 0.42f;
		for (int i = 0; i < 5; ++i) {
			const float a = (-90.0f + 72.0f * static_cast<float>(i)) * 3.14159265f / 180.0f;
			pts[i] = Vector2(c.x + std::cos(a) * pr, c.y + std::sin(a) * pr);
			cols[i] = Rgb(T::kDark);
		}
		Hud2D::FillPolygon(pts, cols, 5);
	}

	Hud2D::TextStyle InfoStyle()
	{
		Hud2D::TextStyle st;
		st.topColor = Hud2D::White();
		st.bottomColor = Rgb(T::kMetalShadow);
		st.outlineColor = Rgb(T::kDark, 0.7f);
		st.outlineWidth = 3.0f;
		st.shear = T::kSlantTan;
		return st;
	}
}

void ReplayHud::Reset()
{
	m_content = ReplayHudText::Content();
}

void ReplayHud::Update(float /*deltaSeconds*/, const HudSnapshot& snapshot)
{
	// 暗転も表示も HudSnapshot の値(ゲームの時間)だけで決まる(ポーズ中は止まる)ので、描画側の dt は使わない。
	m_content = ReplayHudText::Build(snapshot);
}

void ReplayHud::Draw()
{
	using namespace ReplayHudText;
	if (!m_content.visible && m_content.fade <= 0.001f) {
		return;
	}
	const Hud2D::Layer previousLayer = Hud2D::GetLayer();
	Hud2D::SetLayer(Hud2D::Layer::Background);	// ポーズの暗転(前面)の下になる

	if (m_content.visible) {
		// 画面の下の暗さ(画面の左右の端まで。16:9以外の余白も含む)
		Vector2 sMin, sMax;
		Hud2D::ScreenRectVirtual(sMin, sMax);
		if (sMax.y > T::kReplayShadeTop) {
			Hud2D::FillBoxGradientV(Vector2(sMin.x, T::kReplayShadeTop), sMax, Rgb(T::kDark, 0.0f), Rgb(T::kDark, T::kReplayShadeAlpha));
		}

		// 左下: 赤い点と REPLAY の札
		{
			const Vector2 mn(T::kReplayBannerX, T::kReplayBannerY);
			const Vector2 mx(mn.x + T::kReplayBannerWidth, mn.y + T::kReplayBannerHeight);
			Ui::DrawSlantPlate(mn, mx, Rgb(T::kNavy), Rgb(T::kDark), Rgb(T::kBrightBlue), T::kReplayBannerAlpha);
			const float h = mx.y - mn.y;
			const float cy = (mn.y + mx.y) * 0.5f;
			const float dotX = mn.x + h * T::kSlantTan * 0.5f + 26.0f;
			Hud2D::FillCircle(Vector2(dotX, cy), T::kReplayBannerDotRadius, Rgb(T::kReplayBannerDot));
			Hud2D::TextStyle st;
			st.topColor = Hud2D::White();
			st.bottomColor = Hud2D::White();
			DrawSpaced("REPLAY", dotX + T::kReplayBannerDotRadius + 18.0f, cy, T::kReplayBannerTextSize, T::kReplayBannerTextSpacing, st, true);
		}

		const float cx = Hud2D::kCanvasWidth * 0.5f;
		// 下の中央: SCORED BY と得点者の札
		if (m_content.plate != Plate::None) {
			Hud2D::TextStyle label;
			label.topColor = Hud2D::White(0.95f);
			label.bottomColor = Rgb(T::kSubText);
			DrawSpaced("SCORED BY", cx, T::kReplayScoredByY, T::kReplayScoredBySize, T::kReplayScoredBySpacing, label, false);

			const float x0 = cx - T::kReplayPlateWidth * 0.5f;
			const float x1 = cx + T::kReplayPlateWidth * 0.5f;
			const float y0 = T::kReplayPlateTop;
			const float y1 = y0 + T::kReplayPlateHeight;
			const bool orange = (m_content.team == 1);
			Ui::DrawSlantPlate(Vector2(x0, y0), Vector2(x1, y1),
				Rgb(orange ? T::kScoreboardOrangeTop : T::kScoreboardBlueTop),
				Rgb(orange ? T::kScoreboardOrangeBottom : T::kScoreboardBlueBottom),
				Rgb(orange ? T::kSpectOrangeBorder : T::kSpectBlueBorder), T::kReplayPlateAlpha);
			const std::string name = (m_content.plate == Plate::Player) ? HudNames::SlotName(m_content.slot, m_content.spectate) : HudNames::TeamName(m_content.team);
			Hud2D::TextStyle ns;
			ns.japanese = true;
			ns.bold = true;
			ns.topColor = Hud2D::White();
			ns.bottomColor = Hud2D::White();
			Hud2D::DrawString(name.c_str(), Vector2(cx, (y0 + y1) * 0.5f), T::kReplayNameSize, ns, Hud2D::HAlign::Center, 0.5f);
		}

		// 時計のアイコン+時刻、ボールのアイコン+速さ(行全体を中央に)
		{
			const Hud2D::TextStyle st = InfoStyle();
			const std::string speed = std::to_string(m_content.kmh) + " KM/H";
			const float r = T::kReplayInfoIconRadius;
			const float w1 = Hud2D::MeasureString(m_content.clock.c_str(), T::kReplayInfoTextSize).x;
			const float w2 = Hud2D::MeasureString(speed.c_str(), T::kReplayInfoTextSize).x;
			const float total = (r * 2.0f + T::kReplayInfoIconGap + w1) + T::kReplayInfoItemGap + (r * 2.0f + T::kReplayInfoIconGap + w2);
			float x = cx - total * 0.5f;
			const float y = T::kReplayInfoY;
			DrawClockIcon(Vector2(x + r, y), r);
			x += r * 2.0f + T::kReplayInfoIconGap;
			Hud2D::DrawString(m_content.clock.c_str(), Vector2(x, y), T::kReplayInfoTextSize, st, Hud2D::HAlign::Left, 0.5f);
			x += w1 + T::kReplayInfoItemGap;
			DrawBallIcon(Vector2(x + r, y), r);
			x += r * 2.0f + T::kReplayInfoIconGap;
			Hud2D::DrawString(speed.c_str(), Vector2(x, y), T::kReplayInfoTextSize, st, Hud2D::HAlign::Left, 0.5f);
		}

		// 右下: A スキップ(下端を REPLAY の札にそろえる)
		{
			// キーは今のジャンプの割り当て(段階4。キーボード=ジャンプのキー、コントローラー=Xbox のジャンプのボタン)。以前はいつも "A"。
			const char* const kKeys[] = { m_content.skipKey.c_str() };
			const char* text = HudNames::SkipText();
			const Vector2 size = Ui::MeasureKeyHint(kKeys, 1, text);
			const float bottom = T::kReplayBannerY + T::kReplayBannerHeight;
			Ui::DrawKeyHint(Vector2(T::kReplaySkipRight - size.x, bottom - size.y), kKeys, 1, text);
		}
	}

	// 暗転(画面全体。余白も含む)。リプレイの表示の上。カウントダウンは後に登録されているので、さらにその上に描かれる。
	if (m_content.fade > 0.001f) {
		Hud2D::FillScreen(Color(0.0f, 0.0f, 0.0f, m_content.fade));
	}

	Hud2D::SetLayer(previousLayer);
}
