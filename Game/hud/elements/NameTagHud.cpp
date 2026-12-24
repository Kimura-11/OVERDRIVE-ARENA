#include "NameTagHud.h"
#include <algorithm>
#include <string>
#include "../HudNames.h"
#include "../../system/Hud2D.h"
#include "../../ui/UiTheme.h"
#include "../../ui/UiParts.h"

namespace {
	namespace T = Ui::Theme;

	Color Rgb(uint32_t rgb, float alpha = 1.0f) { return Hud2D::FromRgb(rgb, alpha); }

	// 平行四辺形(左右の辺が「/」の向きに傾く)の4頂点。Ui::DrawSlantPlate(ui/UiParts.cpp の SlantQuad)と同じ式。inset>0 で内側へ。
	void SlantQuad(const Vector2& mn, const Vector2& mx, float inset, Vector2 out[4])
	{
		const float h = mx.y - mn.y;
		const float s = h * T::kSlantTan;
		const float io = inset * 1.0223f;	// 1/cos(12度)
		const float y0 = mn.y + inset;
		const float y1 = mx.y - inset;
		const auto left = [&](float y) { return mn.x + s * (mx.y - y) / h; };
		const auto right = [&](float y) { return mx.x - s * (y - mn.y) / h; };
		out[0] = Vector2(left(y0) + io, y0);
		out[1] = Vector2(right(y0) - io, y0);
		out[2] = Vector2(right(y1) - io, y1);
		out[3] = Vector2(left(y1) + io, y1);
	}

	// 線(Hud2D::StrokePolygon = ImGui の AddPolyline の太い線)が、中心線から外へ何px(実際の画面のpx)まで描かれるか。imgui_draw.cpp の式:
	// 太さ1px以下の線は外へ1px、整数の太さ(画像を使う線)は太さ/2+1px(外側は透明に近い)、それ以外は太さ/2+0.5px(縁の1pxのなめらかさを含む)。
	float StrokeOuterExtentPx(float thicknessPx)
	{
		if (thicknessPx <= 1.0f) {
			return 1.0f;
		}
		const float fractional = thicknessPx - static_cast<float>(static_cast<int>(thicknessPx));
		if (fractional <= 0.00001f && thicknessPx < 63.0f) {
			return thicknessPx * 0.5f + 1.0f;
		}
		return thicknessPx * 0.5f + 0.5f;
	}

	// 名札の札(2026-11-24)。共通の Ui::DrawSlantPlate から、外側の暗い縁の線だけを除いたもの(地の上下グラデーションと明るい線は同じ色・太さ・濃さ)。
	// 共通の部品の既定の見た目は変えない(観戦の札・リプレイの札は今までどおり DrawSlantPlate)。暗い線を描くかは kNameTagPlateDarkBorder。
	// [縁(2026-11-25、実機確認から)] 明るい線を札の外形の縁に置き(線の外側の端=外形)、線の外には何も描かない。地は線の内側だけ(線の中心線まで。
	// 地の外周の1pxのなめらかさは線の下に収まる)。地と線は同じ平行四辺形なので、角の形もそろう。外形の大きさ(8m÷距離)は変えていない。
	// 以前は地を外形いっぱいに、線を内側 kBorderInset(4)の位置に描いていたので、線の外に地の色が帯のようにはみ出して見えた。
	void DrawNameTagPlate(const Vector2& mn, const Vector2& mx, const Color& top, const Color& bottom, const Color& innerBorder, float alpha)
	{
		const auto withAlpha = [alpha](const Color& c) { return Color(c.x, c.y, c.z, c.w * alpha); };
		if constexpr (T::kNameTagPlateDarkBorder) {
			Vector2 body[4];
			SlantQuad(mn, mx, 0.0f, body);
			Hud2D::FillQuad(body[0], body[1], body[2], body[3], withAlpha(top), withAlpha(top), withAlpha(bottom), withAlpha(bottom));
			Hud2D::StrokePolygon(body, 4, Rgb(T::kDark, 0.95f * alpha), T::kBorderDarkWidth);
			Vector2 inner[4];
			SlantQuad(mn, mx, T::kBorderInset, inner);
			Hud2D::StrokePolygon(inner, 4, withAlpha(innerBorder), T::kBorderLightWidth);
			return;
		}
		const float canvasScale = std::max(Hud2D::CanvasScale(), 0.0001f);
		const float lineInset = StrokeOuterExtentPx(T::kBorderLightWidth * canvasScale) / canvasScale;	// 線の中心線(仮想px、外形から)
		Vector2 edge[4];
		SlantQuad(mn, mx, lineInset, edge);
		Hud2D::FillQuad(edge[0], edge[1], edge[2], edge[3], withAlpha(top), withAlpha(top), withAlpha(bottom), withAlpha(bottom));
		Hud2D::StrokePolygon(edge, 4, withAlpha(innerBorder), T::kBorderLightWidth);
	}
}

void NameTagHud::Reset()
{
	m_content = NameTagText::Content();
}

void NameTagHud::Update(float /*deltaSeconds*/, const HudSnapshot& snapshot)
{
	// 位置・大きさ・濃さ・奥行きは今フレームの車・ボール・カメラの値だけで決まる(状態を持たない)。
	// 札の矩形のために、画面の座標の変換と名前の幅(大きさ kNameTagTextSize で測る)を渡す。
	NameTagText::Layout layout;
	layout.ndcToVirtual = &Hud2D::NdcToVirtual;
	const int n = std::min(snapshot.nameTagCarCount, static_cast<int>(HudSnapshot::kMaxNameTagCars));
	for (int i = 0; i < n; ++i) {
		const std::string name = HudNames::SlotName(snapshot.nameTagCars[i].slot, snapshot.spectate);
		layout.textWidth[i] = name.empty() ? 0.0f : Hud2D::MeasureString(name.c_str(), T::kNameTagTextSize, true).x;
	}
	m_content = NameTagText::Build(snapshot, &layout);
}

void NameTagHud::Draw()
{
	if (m_content.drawCount <= 0) {
		return;
	}
	const Hud2D::Layer previousLayer = Hud2D::GetLayer();
	Hud2D::SetLayer(Hud2D::Layer::Background);	// ほかの HUD・ポーズの暗転の下

	for (int k = 0; k < m_content.drawCount; ++k) {
		const NameTagText::Tag& t = m_content.tags[m_content.drawOrder[k]];
		const std::string name = HudNames::SlotName(t.slot, m_content.spectate);
		if (name.empty() || !t.hasPlate) {
			continue;
		}
		const float textSize = T::kNameTagTextSize * t.scale;
		// 札の矩形は純粋関数が求めた値(名札の点=車の上0.9mを札の下端の中央にした矩形)。
		const Vector2 mn = t.plateMin;
		const Vector2 mx = t.plateMax;
		const Vector2 p((mn.x + mx.x) * 0.5f, mx.y);
		const float h = mx.y - mn.y;
		const bool orange = (t.team == 1);
		// 奥行きで欠けさせる(2026-11-24、案B): この名札の札と文字だけ、ピクセルシェーダーを shader/nameTagPS.hlsl に替え、シーンの奥行きが名札の奥行き
		// (カメラ側へ寄せた点)より手前の画素を欠けさせる。シーンの奥行きを読む口が無い設定では何もしない(今までの 2D のまま)。
		Hud2D::BeginDepthOcclusion(t.depthNdc);
		DrawNameTagPlate(mn, mx,
			Rgb(orange ? T::kScoreboardOrangeTop : T::kScoreboardBlueTop),
			Rgb(orange ? T::kScoreboardOrangeBottom : T::kScoreboardBlueBottom),
			Rgb(orange ? T::kSpectOrangeBorder : T::kSpectBlueBorder), T::kNameTagPlateAlpha * t.alpha);
		Hud2D::TextStyle st;
		st.japanese = true;
		st.topColor = Hud2D::White();
		st.bottomColor = Hud2D::White();
		st.alpha = t.alpha;
		Hud2D::DrawString(name.c_str(), Vector2(p.x, p.y - h * 0.5f), textSize, st, Hud2D::HAlign::Center, 0.5f);
		Hud2D::EndDepthOcclusion();
	}

	Hud2D::SetLayer(previousLayer);
}
