#include "BoostMeterHud.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../../system/Hud2D.h"
#include "../../system/TuningStore.h"

namespace {
	constexpr float kPi = 3.14159265358979f;
	constexpr float kOuterRadius = 110.0f;	// 輪の外側の半径[仮想px](Scale=1のとき)
	constexpr float kGlowAttackTime = 0.08f;	// ブーストを押してから光が出きるまで(時定数)[秒]
	constexpr float kGlowReleaseTime = 0.25f;	// 離してから光が消えるまで(時定数)[秒]
	constexpr float kFlashTime = 0.35f;			// 満タンの瞬間の光の長さ[秒]
	constexpr float kWarnBelow = 15.0f;			// これ未満で輪が脈打つ[%]
	constexpr float kWarnHz = 0.8f;				// 脈打つ速さ[回/秒]
	constexpr int kGlowLayers = 4;				// 疑似グロウの重ね描きの層の数
	constexpr float kGlowStep = 4.5f;			// 1層ごとの広がり[仮想px]
	constexpr size_t kMaxLines = 48;			// 同時に飛ぶ流線の最大数
	constexpr float kLineStartGap = 6.0f;		// 流線の先端が輪の外側から出る位置[仮想px]

	float Saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }

	float SmoothStep(float t)
	{
		t = Saturate(t);
		return t * t * (3.0f - 2.0f * t);
	}

	Color Lerp(const Color& a, const Color& b, float t)
	{
		return Color(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
	}

	Color WithAlpha(const Color& c, float alpha)
	{
		return Color(c.x, c.y, c.z, alpha);
	}

	// 検証用の直近の状態(GET_STATEのhud_*)。
	BoostMeterHud::State g_state;
}

BoostMeterHud::BoostMeterHud()
{
	m_lines.reserve(kMaxLines);
}

void BoostMeterHud::Reset()
{
	m_initialized = false;
	m_time = 0.0f;
	m_target = 0.0f;
	m_prevTarget = 0.0f;
	m_shown = 0.0f;
	m_glow = 0.0f;
	m_flashAge = -1.0f;
	m_lowMix = 0.0f;
	m_warn = 0.0f;
	m_unlimited = false;
	m_spawnAcc = 0.0f;
	m_lines.clear();
	g_state = State();
}

BoostMeterHud::State BoostMeterHud::PeekState()
{
	return g_state;
}

float BoostMeterHud::Rand01()
{
	m_rng ^= m_rng << 13;
	m_rng ^= m_rng >> 17;
	m_rng ^= m_rng << 5;
	return static_cast<float>(m_rng & 0xFFFFFF) / static_cast<float>(0x1000000);
}

Color BoostMeterHud::RingColor(float t)
{
	// 青 → 白 → オレンジ。中央を白にして、青とオレンジの間が灰色に濁らないようにする。
	const Color white = Hud2D::FromRgb(0xF2F6FF);
	t = Saturate(t);
	return (t < 0.5f) ? Lerp(Hud2D::Blue(), white, t * 2.0f) : Lerp(white, Hud2D::Orange(), (t - 0.5f) * 2.0f);
}

void BoostMeterHud::Update(float deltaSeconds, const HudSnapshot& s)
{
	const float dt = deltaSeconds;
	m_time += dt;

	// 実際の残量[%]。無限ブーストは、残量が減らないので100のまま見せる。
	const float capacity = (s.boostCapacity > 0.0f) ? s.boostCapacity : 100.0f;
	m_unlimited = s.boostUnlimited;
	m_target = m_unlimited ? 100.0f : Saturate(s.boostAmount / capacity) * 100.0f;

	// 最初のフレームは、0から動かさず実際の値から始める。
	if (!m_initialized) {
		m_initialized = true;
		m_shown = m_target;
		m_prevTarget = m_target;
	}

	// 表示値は実際の残量へ指数的に追従する(輪と数字は同じ表示値から作るので、ばらばらに跳ばない)。
	m_shown += (m_target - m_shown) * (1.0f - std::exp(-std::max(m_p.smoothRate, 0.0f) * dt));
	if (std::fabs(m_target - m_shown) < 0.02f) {
		m_shown = m_target;
	}

	// 満タンになった瞬間(減った状態から満タンへ戻った立ち上がりだけ。起動時・無限ブーストでは出さない)。
	const float fullLevel = 100.0f - 1.0e-3f;
	if (m_p.fullFlash && !m_unlimited && m_prevTarget < fullLevel && m_target >= fullLevel) {
		m_flashAge = 0.0f;
	}
	m_prevTarget = m_target;
	if (m_flashAge >= 0.0f) {
		m_flashAge += dt;
		if (m_flashAge >= kFlashTime) {
			m_flashAge = -1.0f;
		}
	}

	// ブースト中の光。
	const float glowTarget = s.boosting ? 1.0f : 0.0f;
	const float glowTime = (glowTarget > m_glow) ? kGlowAttackTime : kGlowReleaseTime;
	m_glow += (glowTarget - m_glow) * (1.0f - std::exp(-dt / glowTime));
	if (m_glow < 0.001f && glowTarget == 0.0f) {
		m_glow = 0.0f;
	}

	// 残量が少ない時: オレンジ寄り(lowStartからその半分にかけて0→1)と、脈打ち(15%未満)。0は暗く落とす(Drawで扱う)。
	const float lowStart = std::max(m_p.lowStart, 1.0f);
	m_lowMix = SmoothStep((lowStart - m_shown) / (lowStart * 0.5f));
	m_warn = (m_shown > 0.5f) ? Saturate((kWarnBelow - m_shown) / 5.0f) : 0.0f;

	// 流線: 光の強さに比例して輪の外周から出し、外向きに流す。
	for (Line& l : m_lines) {
		l.age += dt;
		l.dist += l.speed * dt;
	}
	m_lines.erase(std::remove_if(m_lines.begin(), m_lines.end(), [](const Line& l) { return l.age >= l.life; }), m_lines.end());
	if (m_p.speedLines && m_glow > 0.05f) {
		m_spawnAcc += std::max(m_p.speedLineRate, 0.0f) * m_glow * dt;
		while (m_spawnAcc >= 1.0f) {
			m_spawnAcc -= 1.0f;
			if (m_lines.size() >= kMaxLines) {
				continue;
			}
			Line l;
			l.angleDeg = RandRange(0.0f, 360.0f);
			l.speed = RandRange(360.0f, 520.0f);
			l.length = m_p.speedLineLength * RandRange(0.6f, 1.3f);
			l.width = RandRange(6.0f, 12.0f);
			l.life = RandRange(0.28f, 0.42f);
			l.dist = (kOuterRadius + kLineStartGap) * m_p.scale;
			m_lines.push_back(l);
		}
	} else {
		m_spawnAcc = 0.0f;
	}

	g_state.valid = true;
	g_state.target = m_target;
	g_state.shown = m_shown;
	g_state.glow = m_glow;
	g_state.flash = (m_flashAge >= 0.0f) ? 1.0f - m_flashAge / kFlashTime : 0.0f;
	g_state.lowMix = m_lowMix;
	g_state.lines = static_cast<int>(m_lines.size());
	g_state.unlimited = m_unlimited;
}

void BoostMeterHud::Draw()
{
	if (!m_p.enabled || !m_initialized) {
		return;
	}
	const Hud2D::Layer previousLayer = Hud2D::GetLayer();
	Hud2D::SetLayer(Hud2D::Layer::Background);	// ImGuiのウィンドウ(デバッグパネルなど)の後ろ。ゴール演出の文字(前面)よりも奥

	const float S = m_p.scale;
	const Vector2 c(m_p.centerX, m_p.centerY);
	const float pulse = 0.5f + 0.5f * std::sin(2.0f * kPi * kWarnHz * m_time);	// 0〜1
	const float flashU = (m_flashAge >= 0.0f) ? Saturate(m_flashAge / kFlashTime) : 1.0f;
	const float flashF = (m_flashAge >= 0.0f) ? 1.0f - flashU : 0.0f;			// 1→0
	const bool empty = m_shown <= 0.5f;

	// 満タンの瞬間は、輪が少し膨らむ。
	const float R = kOuterRadius * S * (1.0f + 0.07f * std::sin(kPi * flashU) * (m_flashAge >= 0.0f ? 1.0f : 0.0f));
	const float T = m_p.thickness * S;
	const float inner = R - T;

	const Color navy = Hud2D::FromRgb(0x000E22);

	// --- 流線(輪の後ろ。輪の外周から外向きに流れる) ---
	for (const Line& l : m_lines) {
		const float u = l.age / l.life;
		const float fadeIn = Saturate(l.age / 0.04f);
		const float a = 0.85f * fadeIn * std::pow(1.0f - u, 1.5f);
		if (a < 0.01f) {
			continue;
		}
		const float rad = l.angleDeg * kPi / 180.0f;
		const Vector2 dir(std::cos(rad), std::sin(rad));
		const Vector2 perp(-dir.y, dir.x);
		const float headD = l.dist;
		const float tailD = std::max(headD - l.length * S, (kOuterRadius + 2.0f) * S);
		// 輪の上の同じ向きの色(真上=0、時計回り)を、少し白に寄せて使う。
		const float t = std::fmod(l.angleDeg + 90.0f + 360.0f, 360.0f) / 360.0f;
		Color col = Lerp(RingColor(t), Hud2D::Orange(), m_lowMix);
		col = Lerp(col, Hud2D::White(), 0.3f);
		const float wh = l.width * S * 0.5f;
		const float wt = wh * 0.15f;
		const Vector2 head = c + dir * headD;
		const Vector2 tail = c + dir * tailD;
		Hud2D::FillQuad(tail - perp * wt, tail + perp * wt, head + perp * wh, head - perp * wh,
			WithAlpha(col, 0.0f), WithAlpha(col, 0.0f), WithAlpha(col, a), WithAlpha(col, a));
	}

	// --- 台座(輪の下の、下向きの山形) ---
	if (m_p.pedestal) {
		const float y0 = c.y + R + 4.0f * S;
		const float halfW = R * 1.05f;
		const float drop = 30.0f * S;
		const float band = 20.0f * S;
		const float line = 3.0f * S;
		const Color topC = WithAlpha(navy, 0.85f);
		const Color botC = Color(0.0f, 0.0f, 0.0f, 0.45f);
		const Vector2 L0(c.x - halfW, y0), L1(c.x, y0 + drop), L2(c.x, y0 + drop + band), L3(c.x - halfW, y0 + band);
		const Vector2 R0(c.x + halfW, y0), R1(c.x, y0 + drop), R2(c.x, y0 + drop + band), R3(c.x + halfW, y0 + band);
		Hud2D::FillQuad(L0, L1, L2, L3, topC, topC, botC, botC);
		Hud2D::FillQuad(R1, R0, R3, R2, topC, topC, botC, botC);
		// 下の縁の細い線(左=青、中央=白、右=オレンジ。残量が少ないときはオレンジ寄り)。
		const Color accL = Lerp(Hud2D::Blue(), Hud2D::Orange(), m_lowMix);
		const Color accC = Lerp(Hud2D::White(), Hud2D::Orange(), m_lowMix * 0.6f);
		const Color accR = Hud2D::Orange();
		Hud2D::FillQuad(L3, L2, Vector2(L2.x, L2.y + line), Vector2(L3.x, L3.y + line), accL, accC, accC, accL);
		Hud2D::FillQuad(R2, R3, Vector2(R3.x, R3.y + line), Vector2(R2.x, R2.y + line), accC, accR, accR, accC);
		// 無限ブースト: 台座の下に小さく「INF」。
		if (m_unlimited && m_p.showInfTag) {
			Hud2D::TextStyle st;
			st.topColor = Hud2D::White();
			st.bottomColor = Hud2D::FromRgb(0xBFE0FA);
			st.outlineColor = Hud2D::Blue();
			st.outlineWidth = 3.0f * S;
			st.shear = 0.2f;
			Hud2D::DrawString("INF", Vector2(c.x, y0 + drop + band + line + 6.0f * S), 28.0f * S, st, Hud2D::HAlign::Center, 0.0f);
		}
	}

	// --- 中央の暗い円(数字を読みやすくする) ---
	if (m_p.backdropAlpha > 0.0f) {
		Hud2D::FillCircle(c, R + 3.0f * S, WithAlpha(navy, 0.35f * m_p.backdropAlpha / 0.6f));
		Hud2D::FillCircle(c, inner, WithAlpha(navy, m_p.backdropAlpha));
		Hud2D::FillCircle(c, inner * 0.62f, Color(0.0f, 0.0f, 0.0f, 0.5f * m_p.backdropAlpha));
	}

	// --- 輪 ---
	const int n = std::max(3, m_p.segments);
	const float step = 360.0f / static_cast<float>(n);
	const float gap = std::clamp(m_p.gapDegrees, 0.0f, step * 0.9f);
	const float fill = Saturate(m_shown / 100.0f);
	const float dim = empty ? 0.0f : 1.0f - 0.30f * m_warn * (1.0f - pulse);	// ごく少ない時の脈打ち(暗くなる方向)
	const Color offColor = WithAlpha(navy, 0.55f);

	// 疑似グロウの強さ: ブースト中の光 / 満タンの瞬間 / 少ない時のほのかな光(オレンジ)の最大。
	const float lowGlow = empty ? 0.0f : m_lowMix * 0.30f * (0.6f + 0.4f * pulse);
	const float glowAmt = std::max({ m_glow * m_p.glowStrength, flashF * 1.2f * m_p.glowStrength, lowGlow });

	for (int pass = 0; pass < 2; ++pass) {	// pass0=グロウ(輪の下)、pass1=輪本体
		if (pass == 0 && glowAmt < 0.01f) {
			continue;
		}
		for (int i = 0; i < n; ++i) {
			const float a0 = -90.0f + step * static_cast<float>(i) + gap * 0.5f;
			const float a1 = -90.0f + step * static_cast<float>(i + 1) - gap * 0.5f;
			const float local = Saturate(fill * static_cast<float>(n) - static_cast<float>(i));
			const float am = a0 + (a1 - a0) * local;	// ここまでが満ちている

			Color col = RingColor((static_cast<float>(i) + 0.5f) / static_cast<float>(n));
			col = Lerp(col, Hud2D::Orange(), m_lowMix);
			col = Lerp(col, Hud2D::White(), flashF * 0.85f);

			if (pass == 0) {
				if (local <= 0.0f) {
					continue;
				}
				for (int k = kGlowLayers; k >= 1; --k) {
					const float g = kGlowStep * static_cast<float>(k) * S;
					const float alpha = std::min(0.40f, 0.16f * glowAmt / std::pow(static_cast<float>(k), 0.7f));
					Hud2D::FillArc(c, R + g, T + 2.0f * g, a0, am, WithAlpha(col, alpha));
				}
			} else {
				if (local > 0.0f) {
					Hud2D::FillArc(c, R, T, a0, am, WithAlpha(col, dim));
				}
				if (local < 1.0f) {
					Hud2D::FillArc(c, R, T, am, a1, offColor);
				}
			}
		}
	}

	// --- 数字(0〜100) ---
	{
		char text[8];
		std::snprintf(text, sizeof(text), "%d", static_cast<int>(std::lround(m_shown)));
		Hud2D::TextStyle st;
		st.topColor = Hud2D::White();
		st.bottomColor = Lerp(Hud2D::FromRgb(0xBFE0FA), Hud2D::FromRgb(0xFFDCC0), m_lowMix);
		st.outlineColor = Lerp(Hud2D::Blue(), Hud2D::Orange(), m_lowMix);
		st.outlineWidth = 5.0f * S;
		st.shear = 0.2f;
		st.alpha = empty ? 0.55f : dim;
		Hud2D::DrawString(text, c, m_p.numberSize * S, st, Hud2D::HAlign::Center, 0.5f);
	}

	Hud2D::SetLayer(previousLayer);
}

void BoostMeterHud::DrawTuningUI()
{
	// ラベルは設定ファイル(settings/Hud.ini)のキーそのものなので、決めたら変えないこと(変えると保存値が読まれなくなる)。
	if (Tune::TreeNode("ブーストメーター")) {
		Tune::Checkbox("Enabled(表示する)", &m_p.enabled);
		Tune::SliderFloat("CenterX(中心X[仮想px])", &m_p.centerX, 200.0f, 1900.0f, "%.0f");
		Tune::SliderFloat("CenterY(中心Y[仮想px])", &m_p.centerY, 150.0f, 1000.0f, "%.0f");
		Tune::SliderFloat("Scale(全体の大きさの倍率)", &m_p.scale, 0.5f, 2.0f);
		Tune::SliderInt("Segments(刻みの数)", &m_p.segments, 8, 60);
		Tune::SliderFloat("GapDegrees(刻みの隙間[度])", &m_p.gapDegrees, 0.0f, 10.0f);
		Tune::SliderFloat("Thickness(輪の太さ[仮想px])", &m_p.thickness, 8.0f, 40.0f, "%.1f");
		Tune::SliderFloat("SmoothRate(表示値の追従の速さ[1/s])", &m_p.smoothRate, 2.0f, 60.0f, "%.1f");
		Tune::SliderFloat("LowStart(オレンジ寄りになり始める残量[%])", &m_p.lowStart, 10.0f, 100.0f, "%.0f");
		Tune::SliderFloat("NumberSize(数字の大きさ[仮想px])", &m_p.numberSize, 40.0f, 140.0f, "%.0f");
		Tune::SliderFloat("BackdropAlpha(中央の暗い円の濃さ)", &m_p.backdropAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("GlowStrength(ブースト中の光。0でなし)", &m_p.glowStrength, 0.0f, 2.0f);
		Tune::Checkbox("SpeedLines(流線を出す)", &m_p.speedLines);
		Tune::SliderFloat("SpeedLineRate(流線の発生量[本/秒])", &m_p.speedLineRate, 0.0f, 120.0f, "%.0f");
		Tune::SliderFloat("SpeedLineLength(流線の長さ[仮想px])", &m_p.speedLineLength, 20.0f, 200.0f, "%.0f");
		Tune::Checkbox("FullFlash(満タンになった瞬間の光)", &m_p.fullFlash);
		Tune::Checkbox("Pedestal(台座の山形)", &m_p.pedestal);
		Tune::Checkbox("ShowInfTag(無限ブースト時にINFを出す)", &m_p.showInfTag);
		Tune::TreePop();
	}
}
