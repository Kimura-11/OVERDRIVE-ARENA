#include "BallOutlineHud.h"
#include "../../system/Hud2D.h"
#include <algorithm>
#include <cmath>

namespace {
	BallOutlineHud::Runtime g_runtime;
}

const BallOutlineHud::Runtime& BallOutlineHud::GetRuntime()
{
	return g_runtime;
}

void BallOutlineHud::ResetCounters()
{
	const bool exists = g_runtime.exists;
	g_runtime = Runtime();
	g_runtime.exists = exists;
}

void BallOutlineHud::Update(float deltaSeconds, const HudSnapshot& snapshot)
{
	BallOutlineText::Layout layout;
	layout.ndcToVirtual = &Hud2D::NdcToVirtual;
	const BallOutlineText::Params& p = BallOutlineText::GetParams();
	m_content = BallOutlineText::Build(snapshot, layout, p);
	if (!m_content.onScreen) {
		m_alpha = 0.0f;	// 位置が求まらない(画面の外・カメラの後ろ・ボールが描かれていない)ときは、フェードせずにすぐ消す
	} else {
		m_alpha = BallOutlineText::StepFade(m_alpha, m_content.wantShow, deltaSeconds, p.fadeIn, p.fadeOut);
	}
	g_runtime.exists = true;
	g_runtime.content = m_content;
	g_runtime.alpha = m_alpha;
	++g_runtime.updates;
	if (m_content.wantShow != g_runtime.lastWant) {
		if (m_content.wantShow) {
			++g_runtime.showStarts;
		} else {
			++g_runtime.hideStarts;
		}
		g_runtime.lastWant = m_content.wantShow;
	}
}

void BallOutlineHud::Draw()
{
	if (m_alpha <= 0.001f || !m_content.onScreen) {
		return;
	}
	const BallOutlineText::Params& p = BallOutlineText::GetParams();
	const BallOutlineText::DebugOverrides& dbg = BallOutlineText::Debug();
	++g_runtime.draws;
	if (dbg.noDraw) {
		return;	// テスト用: 出したことにして描かない
	}
	const float* rgb = dbg.colorOverride ? dbg.color : p.color;
	const float a = std::clamp(p.opacity, 0.0f, 1.0f) * m_alpha;
	const Color col(rgb[0], rgb[1], rgb[2], dbg.colorOverride ? m_alpha : a);
	const Vector2 c = m_content.center;
	const float t = std::max(p.thickness, 0.5f);
	const float rad = m_content.radius;

	// 円の輪郭: 線の中心がボールの縁に来るように、外側の半径を太さの半分だけ大きくする(FillArc の半径は外側)。
	Hud2D::FillArc(c, rad + t * 0.5f, t, 0.0f, 360.0f, col);
}

void BallOutlineHud::DrawTuningUI()
{
	BallOutlineText::DrawTuningUI();
}

void BallOutlineHud::Reset()
{
	m_alpha = 0.0f;
	m_content = BallOutlineText::Content();
	g_runtime.lastWant = false;
}
