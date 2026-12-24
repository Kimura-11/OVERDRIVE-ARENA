#include "GoalTextEffect.h"
#include <algorithm>
#include <cmath>
#include "../../system/Hud2D.h"
#include "../../gameplay/GoalExplosionStyle.h"

namespace {
	// 時間割[秒]。全体はゲームのゴール演出の待ち(1.5秒)より少し短くする。
	constexpr float kDuration = 1.45f;
	constexpr float kPopTime = 0.30f;		// 拡大しながら現れる時間
	constexpr float kFadeInTime = 0.08f;	// 現れる時の透明から不透明まで
	constexpr float kFadeStart = 1.05f;		// ここからフェードアウト

	// 画面(仮想キャンバス)での位置と大きさ。
	constexpr float kTextCenterX = Hud2D::kCanvasWidth * 0.5f;
	constexpr float kTextCenterY = 410.0f;	// 中央よりやや上(車とボールの見える位置を塞ぎすぎない)
	constexpr float kTextSize = 220.0f;		// 文字の大きさ(行の高さ)[仮想px]
	constexpr float kOutlineWidth = 11.7f;	// 縁取りの太さ[仮想px](文字の大きさに合わせて拡大縮小する)
	constexpr float kShear = 0.22f;			// 斜体
	constexpr float kRiseOnFade = 26.0f;	// フェードアウト中に上へ流れる量[仮想px]
	constexpr float kShortFade = 0.35f;		// GOAL letters: fade length before the early end (GoalExplosionStyle::GoalTextEndSeconds)

	float Saturate(float v) { return std::clamp(v, 0.0f, 1.0f); }

	float SmoothStep(float t)
	{
		t = Saturate(t);
		return t * t * (3.0f - 2.0f * t);
	}

	// 終わりで少し行き過ぎて戻る(0→1。途中で1を超える)。
	float EaseOutBack(float t)
	{
		t = Saturate(t);
		constexpr float c1 = 2.2f;
		constexpr float c3 = c1 + 1.0f;
		const float u = t - 1.0f;
		return 1.0f + c3 * u * u * u + c1 * u * u;
	}

	class GoalTextEffect : public IEffect {
	public:
		GoalTextEffect(int team, int variant)
			: m_team(team), m_variant(variant)
		{
			m_name = "goal_text";
			m_priority = 10;
			m_cancelOnKickoff = true;
		}

		void Update(float deltaSeconds) override
		{
			m_age += deltaSeconds;
			if (GoalTextAt(m_variant, m_age).finished) {
				m_finished = true;
			}
		}

		void Draw2D() override
		{
			const Hud2D::Layer previousLayer = Hud2D::GetLayer();
			Hud2D::SetLayer(Hud2D::Layer::Foreground);	// ImGuiのウィンドウ(デバッグパネルなど)より手前

			const Color teamColor = (m_team == 1) ? Hud2D::Orange() : Hud2D::Blue();
			const Color teamTint = (m_team == 1) ? Hud2D::FromRgb(0xFFDCC0) : Hud2D::FromRgb(0xBFE0FA);	// 文字の下端の薄い色

			// 画面フラッシュは2026-11-25からゴール爆発(effects/defs/goalexplosion)の加算のフラッシュが描く(二重にならないよう、ここでは描かない)。

			// 文字: ポップイン(0.4倍から拡大し、少し行き過ぎて1倍へ)→保持(ごくゆっくり大きく)→フェードアウト(上へ流れる)。時間割は GoalTextAt。
			const GoalTextFrame frame = GoalTextAt(m_variant, m_age);
			const float scale = frame.scale;
			const float alpha = frame.alpha;
			const float rise = frame.rise;

			if (alpha > 0.0f) {
				Hud2D::TextStyle style;
				style.topColor = Hud2D::White();
				style.bottomColor = teamTint;
				style.outlineColor = teamColor;
				style.outlineWidth = kOutlineWidth * scale;
				style.shear = kShear;
				style.alpha = alpha;
				Hud2D::DrawString("GOAL!", Vector2(kTextCenterX, kTextCenterY - rise), kTextSize * scale, style,
					Hud2D::HAlign::Center, 0.5f);
			}

			Hud2D::SetLayer(previousLayer);
		}

	private:
		int m_team;
		int m_variant;	// ゴールの出来事の種類(GOAL文字なら早く消す。GoalExplosionStyle::GoalTextEndSeconds)
		float m_age = 0.0f;
	};

	std::unique_ptr<IEffect> MakeGoalText(const GameEvents::Event& e)
	{
		return std::make_unique<GoalTextEffect>(e.team, e.variant);
	}
}

GoalTextFrame GoalTextAt(int variant, float age)
{
	GoalTextFrame f;
	f.duration = kDuration;
	f.fadeStart = kFadeStart;
	const float end = GoalExplosionStyle::GoalTextEndSeconds(variant);
	if (end > 0.0f) {
		f.duration = end;
		f.fadeStart = std::max(kPopTime, end - kShortFade);
	}
	const float pop = 0.4f + 0.6f * EaseOutBack(age / kPopTime);
	const float drift = 1.0f + 0.05f * Saturate(age / f.duration);
	f.scale = pop * drift;
	const float fadeIn = Saturate(age / kFadeInTime);
	const float fadeOutT = Saturate((age - f.fadeStart) / (f.duration - f.fadeStart));
	f.alpha = fadeIn * (1.0f - SmoothStep(fadeOutT));
	f.rise = kRiseOnFade * SmoothStep(fadeOutT);
	f.finished = age >= f.duration;
	return f;
}

const EffectDef& GoalTextDef()
{
	static const EffectDef def{ "goal_text", GameEvents::Type::GoalScored, &MakeGoalText };
	return def;
}
