#include "KickoffCountdownHud.h"
#include "../../system/Hud2D.h"
#include "../../ui/UiTheme.h"
#include "../../ui/UiParts.h"

namespace {
	namespace T = Ui::Theme;
}

void KickoffCountdownHud::Reset()
{
	m_content = KickoffCountdownText::Content();
}

void KickoffCountdownHud::Update(float /*deltaSeconds*/, const HudSnapshot& snapshot)
{
	// 動きはゲームの時間(スナップショットの値)だけで決まる(ポーズ中は止まる)ので、描画側の dt は使わない。
	m_content = KickoffCountdownText::Build(snapshot);
}

void KickoffCountdownHud::Draw()
{
	using namespace KickoffCountdownText;
	if (m_content.kind == Kind::None || m_content.alpha <= 0.001f) {
		return;
	}
	char buffer[8];
	const char* text = DisplayText(m_content, buffer, static_cast<int>(sizeof(buffer)));
	if (!*text) {
		return;
	}
	const Hud2D::Layer previousLayer = Hud2D::GetLayer();
	Hud2D::SetLayer(Hud2D::Layer::Background);	// ポーズの暗転(前面)の下になる

	const Vector2 pos(Hud2D::kCanvasWidth * 0.5f, T::kKickoffY);
	const float size = T::kKickoffSize * m_content.scale;
	if (m_content.kind == Kind::Go) {
		// GO!: 塗りは数字と同じ金属調、縁取りと光彩をオレンジにする。
		Ui::HeadingColors colors;
		colors.customOutline = true;
		colors.outline = T::kKickoffGoOutline;
		colors.outlineAlpha = T::kKickoffGoOutlineAlpha;
		colors.customGlow = true;
		colors.glow = T::kKickoffGoOutline;
		colors.glowAlpha = T::kHeadingGlowAlpha;
		Ui::DrawHeading(text, pos, size, Ui::HeadingKind::Metal, Hud2D::HAlign::Center, 0.0f, m_content.alpha, &colors);
	} else {
		// 3・2・1: 白から金属の影への上下のグラデーション、青い縁取りと光彩(Metal の既定)。
		Ui::DrawHeading(text, pos, size, Ui::HeadingKind::Metal, Hud2D::HAlign::Center, 0.0f, m_content.alpha);
	}

	Hud2D::SetLayer(previousLayer);
}
