#include "ScoreboardHud.h"
#include <algorithm>
#include <cstring>
#include <string>
#include "../../system/Hud2D.h"
#include "../../ui/UiTheme.h"
#include "../../ui/UiParts.h"

namespace {
	namespace T = Ui::Theme;

	Color Rgb(uint32_t rgb, float alpha = 1.0f) { return Hud2D::FromRgb(rgb, alpha); }

	// 数字の枠の幅: 0〜9のうち一番広い幅(Russo Oneの数字が等幅でも、そうでなくても、枠の幅は同じにして文字の位置を揺らさない)。
	float DigitCell(float size)
	{
		float cell = 0.0f;
		for (char c = '0'; c <= '9'; ++c) {
			const char s[2] = { c, '\0' };
			cell = std::max(cell, Hud2D::MeasureString(s, size).x);
		}
		// '-'(トレーニングの「--:--」)も同じ枠に収める。
		cell = std::max(cell, Hud2D::MeasureString("-", size).x);
		return cell;
	}

	Hud2D::TextStyle DigitStyle()
	{
		Hud2D::TextStyle st;
		st.topColor = Hud2D::White();
		st.bottomColor = Rgb(T::kMetalShadow);
		st.outlineColor = Rgb(T::kDark, 0.6f);
		st.outlineWidth = T::kScoreboardDigitOutline;
		st.shear = T::kSlantTan;
		return st;
	}

	void DrawGlyph(char c, float centerX, float centerY, float size, const Hud2D::TextStyle& st)
	{
		const char s[2] = { c, '\0' };
		Hud2D::DrawString(s, Vector2(centerX, centerY), size, st, Hud2D::HAlign::Center, 0.5f);
	}

	// 得点: 面の中央に、桁ごとの固定の枠を並べる。面の内側の幅に収まらなければ文字を縮める。
	void DrawScore(const std::string& text, float centerX, float centerY, float innerWidth)
	{
		float size = T::kScoreboardScoreSize;
		const float n = static_cast<float>(text.size());
		const float width = n * DigitCell(size);
		if (width > innerWidth && width > 0.0f) {
			size *= innerWidth / width;
		}
		const float cell = DigitCell(size);
		const Hud2D::TextStyle st = DigitStyle();
		float x = centerX - n * cell * 0.5f + cell * 0.5f;
		for (char c : text) {
			DrawGlyph(c, x, centerY, size, st);
			x += cell;
		}
	}

	// 時間: コロンの位置を固定する。「M:SS」を基準(分1桁+秒2桁で面の中央)にして、コロンの左へ分、右へ秒の枠を並べる。
	// 分が2桁(10:00以上)でも、コロンと秒は動かず、分だけ左へ伸びる。トレーニングの「--:--」は左右とも2桁なので、面の中央に置く。
	void DrawClock(const std::string& text, float centerX, float centerY, float halfInner)
	{
		const size_t colon = text.find(':');
		if (colon == std::string::npos) {
			return;
		}
		const int left = static_cast<int>(colon);
		const int right = static_cast<int>(text.size() - colon - 1);
		const bool dashes = text.find('-') != std::string::npos;
		const int refLeft = dashes ? 2 : 1;	// 基準の分の桁数(--:-- は中央に置く)

		float size = T::kScoreboardClockSize;
		// 分が2桁のとき(最悪の場合)でも面に収まる大きさにそろえる(分の桁数で大きさが変わらないように、常に最悪の場合で決める)。
		const float cellW = DigitCell(size);
		const float colonW = Hud2D::MeasureString(":", size).x;
		const float leftExtent = (2.0f + 0.5f) * cellW + colonW * 0.5f;	// 基準位置のコロンから、2桁の分の左端まで
		if (leftExtent > halfInner && leftExtent > 0.0f) {
			size *= halfInner / leftExtent;
		}
		const float cell = DigitCell(size);
		const float colonX = centerX - static_cast<float>(right - refLeft) * cell * 0.5f;
		const Hud2D::TextStyle st = DigitStyle();

		DrawGlyph(':', colonX, centerY, size, st);
		const float colonHalf = Hud2D::MeasureString(":", size).x * 0.5f;
		for (int i = 0; i < left; ++i) {	// 分(右端の桁がコロンのすぐ左)
			const float x = colonX - colonHalf - cell * (static_cast<float>(left - i) - 0.5f);
			DrawGlyph(text[static_cast<size_t>(i)], x, centerY, size, st);
		}
		for (int i = 0; i < right; ++i) {	// 秒(左端の桁がコロンのすぐ右)
			const float x = colonX + colonHalf + cell * (static_cast<float>(i) + 0.5f);
			DrawGlyph(text[colon + 1 + static_cast<size_t>(i)], x, centerY, size, st);
		}
	}

	// オーバータイムの時計(「+M:SS」「+MM:SS」。2026-12-06、⑦)。通常の時計(DrawClock)とは別の置き方:
	//   基準は「+M:SS」(分1桁)を面の中央に置いたときのコロンの位置。分が2桁になっても、コロンと秒は動かず、「+」と十の位だけが左へ伸びる。
	//   大きさは、いちばん長い「+MM:SS」が面に収まる値に、オーバータイムのあいだ固定する(10:00 をまたいでも大きさが変わらない)。
	//   数字は通常の時計と同じ桁ごとの固定の枠(DigitCell)に置くので、値が変わっても文字の位置は揺れない。「+」は自分の幅の枠に置く。
	//   通常の時計より少し右に置かれる(入った瞬間に数字が約10px(1280x720)ずれる。ユーザー了承)、大きさは約62(通常は64)。
	void DrawOvertimeClock(const std::string& text, float centerX, float centerY, float halfInner)
	{
		if (text.empty() || text[0] != '+') {
			return;
		}
		const std::string body = text.substr(1);
		const size_t colon = body.find(':');
		if (colon == std::string::npos) {
			return;
		}
		const int left = static_cast<int>(colon);
		const int right = static_cast<int>(body.size() - colon - 1);
		// 大きさ sz のときの、面の中心から見たコロンの中心のずれ・最悪の場合の左端・右端までの距離。
		auto extents = [](float sz, float& colonOffset, float& leftWorst, float& rightExtent) {
			const float cell = DigitCell(sz);
			const float colonW = Hud2D::MeasureString(":", sz).x;
			const float plusW = Hud2D::MeasureString("+", sz).x;
			const float refWidth = plusW + cell + colonW + 2.0f * cell;	// 「+M:SS」の幅
			colonOffset = -refWidth * 0.5f + plusW + cell + colonW * 0.5f;
			leftWorst = refWidth * 0.5f + cell;							// 「+MM:SS」の左端(十の位の分だけ左へ伸びる)
			rightExtent = refWidth * 0.5f;
		};
		float size = T::kScoreboardClockSize;
		float colonOffset = 0.0f, leftWorst = 0.0f, rightExtent = 0.0f;
		extents(size, colonOffset, leftWorst, rightExtent);
		const float need = std::max(leftWorst, rightExtent);
		if (need > halfInner && need > 0.0f) {
			size *= halfInner / need;
			extents(size, colonOffset, leftWorst, rightExtent);
		}
		const float cell = DigitCell(size);
		const float colonX = centerX + colonOffset;
		const float colonHalf = Hud2D::MeasureString(":", size).x * 0.5f;
		const float plusW = Hud2D::MeasureString("+", size).x;
		const Hud2D::TextStyle st = DigitStyle();

		DrawGlyph(':', colonX, centerY, size, st);
		for (int i = 0; i < left; ++i) {	// 分(右端の桁がコロンのすぐ左)
			const float x = colonX - colonHalf - cell * (static_cast<float>(left - i) - 0.5f);
			DrawGlyph(body[static_cast<size_t>(i)], x, centerY, size, st);
		}
		for (int i = 0; i < right; ++i) {	// 秒(左端の桁がコロンのすぐ右)
			const float x = colonX + colonHalf + cell * (static_cast<float>(i) + 0.5f);
			DrawGlyph(body[colon + 1 + static_cast<size_t>(i)], x, centerY, size, st);
		}
		const float plusX = colonX - colonHalf - cell * static_cast<float>(left) - plusW * 0.5f;	// 分のいちばん左の桁のすぐ左
		DrawGlyph('+', plusX, centerY, size, st);
	}

	// 間隔を広げた小さい文字(中央揃え)。
	void DrawSpaced(const char* text, float anchorX, float centerY, float size, float spacing, const Hud2D::TextStyle& st, bool leftAlign = false)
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
		float x = leftAlign ? anchorX : anchorX - total * 0.5f;	// leftAlign=anchorXが左端、そうでなければ中央
		for (size_t i = 0; i < count; ++i) {
			const char s[2] = { text[i], '\0' };
			Hud2D::DrawString(s, Vector2(x, centerY), size, st, Hud2D::HAlign::Left, 0.5f);
			x += widths[i] + spacing;
		}
	}

	void DrawLegendRow(const char* label, uint32_t teamColor, float y)
	{
		const float x = T::kLegendX;
		Hud2D::FillBox(Vector2(x, y), Vector2(x + T::kLegendWidth, y + T::kLegendHeight), Rgb(T::kDark, T::kLegendAlpha));
		Hud2D::FillBox(Vector2(x, y), Vector2(x + T::kLegendBarWidth, y + T::kLegendHeight), Rgb(teamColor));
		Hud2D::TextStyle st;
		st.topColor = Hud2D::White();
		st.bottomColor = Hud2D::White();
		DrawSpaced(label, x + T::kLegendBarWidth + 16.0f, y + T::kLegendHeight * 0.5f, T::kLegendTextSize, 3.0f, st, true);
	}
}

void ScoreboardHud::Reset()
{
	m_text = Scoreboard::Text();
	m_valid = false;
}

void ScoreboardHud::Update(float /*deltaSeconds*/, const HudSnapshot& snapshot)
{
	m_text = Scoreboard::Build(snapshot);
	m_valid = true;
}

void ScoreboardHud::Draw()
{
	if (!m_valid) {
		return;
	}
	const Hud2D::Layer previousLayer = Hud2D::GetLayer();
	Hud2D::SetLayer(Hud2D::Layer::Background);	// ブーストメーターと同じ。ポーズの暗転(前面)の下になる

	const float cx = Hud2D::kCanvasWidth * 0.5f;
	const float top = T::kScoreboardTop;
	const float h = T::kScoreboardHeight;
	const float bottom = top + h;
	const float totalWidth = T::kScoreboardSideWidth * 2.0f + T::kScoreboardTimeWidth;
	const float x0 = cx - totalWidth * 0.5f;
	const float xBlueRight = x0 + T::kScoreboardSideWidth;
	const float xOrangeLeft = xBlueRight + T::kScoreboardTimeWidth;
	const float x1 = xOrangeLeft + T::kScoreboardSideWidth;
	const float slant = h * T::kScoreboardSlantTan;
	const float midY = top + h * 0.5f;

	// 青の面: 左の辺が斜め(上端が左、下端が右の「\」。全体が上辺の長い台形になる)
	{
		const Vector2 p[4] = { Vector2(x0, top), Vector2(xBlueRight, top), Vector2(xBlueRight, bottom), Vector2(x0 + slant, bottom) };
		const Color c[4] = { Rgb(T::kScoreboardBlueTop), Rgb(T::kScoreboardBlueTop), Rgb(T::kScoreboardBlueBottom), Rgb(T::kScoreboardBlueBottom) };
		Hud2D::FillPolygon(p, c, 4);
	}
	// オレンジの面: 右の辺が斜め(上端が右、下端が左の「/」)
	{
		const Vector2 p[4] = { Vector2(xOrangeLeft, top), Vector2(x1, top), Vector2(x1 - slant, bottom), Vector2(xOrangeLeft, bottom) };
		const Color c[4] = { Rgb(T::kScoreboardOrangeTop), Rgb(T::kScoreboardOrangeTop), Rgb(T::kScoreboardOrangeBottom), Rgb(T::kScoreboardOrangeBottom) };
		Hud2D::FillPolygon(p, c, 4);
	}
	// 時間の面: 暗い紺
	Hud2D::FillBoxGradientV(Vector2(xBlueRight, top), Vector2(xOrangeLeft, bottom), Rgb(T::kNavy, T::kScoreboardTimeAlpha), Rgb(T::kDark, T::kScoreboardTimeAlpha));

	// 下の台形の札(上辺が広い)+モード名
	{
		const float pw = T::kScoreboardPlateWidth * 0.5f;
		const float ins = T::kScoreboardPlateInset;
		const Vector2 p[4] = { Vector2(cx - pw, bottom), Vector2(cx + pw, bottom), Vector2(cx + pw - ins, bottom + T::kScoreboardPlateHeight), Vector2(cx - pw + ins, bottom + T::kScoreboardPlateHeight) };
		const Color c[4] = { Rgb(T::kNavy, T::kScoreboardPlateAlpha), Rgb(T::kNavy, T::kScoreboardPlateAlpha), Rgb(T::kDark, T::kScoreboardPlateAlpha), Rgb(T::kDark, T::kScoreboardPlateAlpha) };
		Hud2D::FillPolygon(p, c, 4);
		Hud2D::TextStyle ls;
		ls.topColor = Hud2D::White();
		ls.bottomColor = Rgb(T::kSubText);
		DrawSpaced(m_text.modeLabel.c_str(), cx, bottom + T::kScoreboardPlateHeight * 0.5f, T::kScoreboardLabelSize, T::kScoreboardLabelSpacing, ls);
	}

	// 数字
	const float sideInner = T::kScoreboardSideWidth - slant * 0.5f - T::kScoreboardPad * 2.0f;	// 中段の幅(斜めの辺の分を引く)
	DrawScore(m_text.blueScore, x0 + slant * 0.25f + T::kScoreboardSideWidth * 0.5f, midY, sideInner);
	DrawScore(m_text.orangeScore, xOrangeLeft + (T::kScoreboardSideWidth - slant * 0.5f) * 0.5f, midY, sideInner);
	if (m_text.clockKind == Scoreboard::ClockKind::Overtime) {
		DrawOvertimeClock(m_text.clock, cx, midY, T::kScoreboardTimeWidth * 0.5f - T::kScoreboardPad);
	} else {
		DrawClock(m_text.clock, cx, midY, T::kScoreboardTimeWidth * 0.5f - T::kScoreboardPad);
	}

	// 左上の凡例(VS ボットだけ)
	if (m_text.legendVisible) {
		DrawLegendRow(m_text.legendBlue.c_str(), T::kBlue, T::kLegendY);
		DrawLegendRow(m_text.legendOrange.c_str(), T::kOrange, T::kLegendY + T::kLegendHeight + T::kLegendGap);
	}
	// 左上のリセットのキー表示(トレーニングだけ。凡例とは同時に出ない)。キーは RとXbox Back(InputBindings.h の kTrainingReset*)。
	if (m_text.resetHintVisible) {
		// 2026-12-15(段階4)から、直前に入力した機械の表記だけ(キーボード=R、コントローラー=BACK)。以前は R と BACK の両方。
		const char* const keys[] = { m_text.resetKey };
		Ui::DrawKeyHint(Vector2(T::kKeyHintX, T::kKeyHintY), keys, 1, "リセット");
	}

	Hud2D::SetLayer(previousLayer);
}
