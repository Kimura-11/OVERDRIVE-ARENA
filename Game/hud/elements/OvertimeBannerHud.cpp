#include "OvertimeBannerHud.h"
#include "../../system/Hud2D.h"
#include "../../ui/UiTheme.h"
#include "../../ui/UiParts.h"

namespace {
	namespace T = Ui::Theme;
}

void OvertimeBannerHud::Reset()
{
	m_content = OvertimeBannerText::Content();
}

void OvertimeBannerHud::Update(float /*deltaSeconds*/, const HudSnapshot& snapshot)
{
	// 動きはゲームの時間(スナップショットの値)だけで決まる(ポーズ中は止まる)ので、描画側の dt は使わない。
	m_content = OvertimeBannerText::Build(snapshot);
}

void OvertimeBannerHud::Draw()
{
	if (!m_content.visible || m_content.alpha <= 0.001f) {
		return;
	}
	const Hud2D::Layer previousLayer = Hud2D::GetLayer();
	Hud2D::SetLayer(Hud2D::Layer::Background);	// ポーズの暗転(前面)の下になる

	// 塗りは数字と同じ金属調、縁取りと光彩は GO! と同じオレンジ(KickoffCountdownHud の GO! と同じ指定)。
	Ui::HeadingColors colors;
	colors.customOutline = true;
	colors.outline = T::kKickoffGoOutline;
	colors.outlineAlpha = T::kKickoffGoOutlineAlpha;
	colors.customGlow = true;
	colors.glow = T::kKickoffGoOutline;
	colors.glowAlpha = T::kHeadingGlowAlpha;
	Ui::DrawHeading(OvertimeBannerText::kText, Vector2(Hud2D::kCanvasWidth * 0.5f, T::kOvertimeBannerY), T::kOvertimeBannerSize * m_content.scale,
		Ui::HeadingKind::Metal, Hud2D::HAlign::Center, 0.0f, m_content.alpha, &colors);

	Hud2D::SetLayer(previousLayer);
}
