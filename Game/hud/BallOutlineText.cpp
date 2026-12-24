#include "BallOutlineText.h"
#include "../system/TuningStore.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <DirectXMath.h>

namespace BallOutlineText {

	namespace {
		Params g_params;
		DebugOverrides g_debug;

		bool ProjectClip(const Matrix4x4& viewProj, const Vector3& p, Vector4& outClip)
		{
			outClip = Vector4::Transform(Vector4(p.x, p.y, p.z, 1.0f), viewProj);
			return (outClip.w > 1.0e-5f) && outClip.z >= 0.0f;
		}
	}

	Params& GetParams() { return g_params; }
	DebugOverrides& Debug() { return g_debug; }

	void DrawTuningUI()
	{
		// ラベルは設定ファイル(settings/Hud.ini)のキーそのものなので、決めたら変えないこと。
		Params& p = g_params;
		if (Tune::TreeNode("BallOutline")) {
			Tune::Checkbox("Enabled", &p.enabled);
			Tune::ColorEdit3("Color", p.color);
			Tune::SliderFloat("Opacity", &p.opacity, 0.0f, 1.0f, "%.2f");
			Tune::SliderFloat("Thickness (px)", &p.thickness, 1.0f, 10.0f, "%.1f");
			Tune::SliderFloat("MinRadius (px)", &p.minRadius, 4.0f, 60.0f, "%.0f");
			Tune::SliderFloat("FadeIn (s)", &p.fadeIn, 0.0f, 0.5f, "%.3f");
			Tune::SliderFloat("FadeOut (s)", &p.fadeOut, 0.0f, 0.5f, "%.3f");
			Tune::SliderFloat("HiddenRatio", &p.hiddenRatio, 0.05f, 1.0f, "%.2f");
			Tune::TreePop();
		}
	}

	const char* ReasonName(Reason r)
	{
		switch (r) {
		case Reason::Disabled: return "disabled";
		case Reason::NoCamera: return "no_camera";
		case Reason::NoBall: return "no_ball";
		case Reason::Behind: return "behind";
		case Reason::OffScreen: return "offscreen";
		case Reason::Unknown: return "unknown";
		case Reason::Visible: return "visible";
		case Reason::Hidden: return "hidden";
		}
		return "?";
	}

	Content Build(const HudSnapshot& s, const Layout& layout, const Params& p)
	{
		Content c;
		if (!p.enabled) {
			c.reason = Reason::Disabled;
			return c;
		}
		if (!s.cameraValid || layout.ndcToVirtual == nullptr) {
			c.reason = Reason::NoCamera;	// ヘッドレス(描画しない)
			return c;
		}
		if (!s.outlineBallVisible || s.outlineBallRadius <= 0.0f) {
			c.reason = Reason::NoBall;		// ゴール演出中(ボールは描かれない)など
			return c;
		}
		const Vector3 toBall = s.outlineBallPosition - s.cameraPosition;
		const float d = toBall.Length();
		Vector4 clip;
		if (d <= s.outlineBallRadius || !ProjectClip(s.cameraViewProj, s.outlineBallPosition, clip)) {
			c.reason = Reason::Behind;
			return c;
		}
		const Vector2 ndc(clip.x / clip.w, clip.y / clip.w);
		if (std::fabs(ndc.x) > 1.0f || std::fabs(ndc.y) > 1.0f) {
			c.reason = Reason::OffScreen;
			return c;
		}
		// 画面に写した半径: 視線に垂直な向きへ r*d/sqrt(d²-r²) ずらした点を写す(hud/NameTagText のボールの円と同じ式)。
		const Vector3 dir = toBall / d;
		Vector3 perp = Vector3::UnitY - dir * dir.Dot(Vector3::UnitY);
		if (perp.LengthSquared() < 1.0e-6f) {
			perp = Vector3::UnitX - dir * dir.Dot(Vector3::UnitX);
		}
		perp.Normalize();
		const float r = s.outlineBallRadius;
		const float offset = r * d / std::sqrt(std::max(d * d - r * r, 1.0e-6f));
		Vector4 edgeClip;
		if (!ProjectClip(s.cameraViewProj, s.outlineBallPosition + perp * offset, edgeClip)) {
			c.reason = Reason::Behind;
			return c;
		}
		c.center = layout.ndcToVirtual(ndc);
		const Vector2 edge = layout.ndcToVirtual(Vector2(edgeClip.x / edgeClip.w, edgeClip.y / edgeClip.w));
		c.projectedRadius = (edge - c.center).Length();
		c.radius = std::max(c.projectedRadius, p.minRadius);
		c.onScreen = true;
		if (!s.outlineOcclusionValid) {
			c.reason = Reason::Unknown;	// 結果が無い・古い・クエリが使えない: 出さない
			return c;
		}
		c.hiddenFraction = std::clamp(1.0f - s.outlineVisibleFraction, 0.0f, 1.0f);
		c.wantShow = c.hiddenFraction >= p.hiddenRatio;
		c.reason = c.wantShow ? Reason::Hidden : Reason::Visible;
		return c;
	}

	float StepFade(float alpha, bool want, float dt, float fadeIn, float fadeOut)
	{
		if (dt <= 0.0f) {
			return alpha;
		}
		if (want) {
			return fadeIn <= 0.0f ? 1.0f : std::min(1.0f, alpha + dt / fadeIn);
		}
		return fadeOut <= 0.0f ? 0.0f : std::max(0.0f, alpha - dt / fadeOut);
	}

	namespace {
		Vector2 TestNdcToVirtual(const Vector2& ndc)
		{
			return Vector2((ndc.x + 1.0f) * 960.0f, (1.0f - ndc.y) * 540.0f);
		}

		// カメラ(原点、+Z を見る)と、縦の視野角 60 度・16:9 の射影。
		HudSnapshot TestSnapshot(const Vector3& ball, float radius, bool visible, bool occValid, float visibleFraction)
		{
			HudSnapshot s;
			const DirectX::XMMATRIX view = DirectX::XMMatrixLookAtLH(DirectX::XMVectorSet(0, 0, 0, 1), DirectX::XMVectorSet(0, 0, 1, 1), DirectX::XMVectorSet(0, 1, 0, 0));
			const DirectX::XMMATRIX proj = DirectX::XMMatrixPerspectiveFovLH(DirectX::XMConvertToRadians(60.0f), 16.0f / 9.0f, 0.1f, 1000.0f);
			s.cameraValid = true;
			s.cameraViewProj = Matrix4x4(view * proj);
			s.cameraPosition = Vector3::Zero;
			s.outlineBallVisible = visible;
			s.outlineBallPosition = ball;
			s.outlineBallRadius = radius;
			s.outlineOcclusionValid = occValid;
			s.outlineVisibleFraction = visibleFraction;
			return s;
		}
	}

	std::string SelfTest()
	{
		int ok = 0;
		int fail = 0;
		std::string failed;
		auto check = [&](bool cond, const char* name) {
			if (cond) { ++ok; } else { ++fail; failed += ","; failed += name; }
		};
		Layout layout;
		layout.ndcToVirtual = &TestNdcToVirtual;
		Params p;	// 既定値で調べる(保存値・一時の値に左右されない)
		const float r = 0.9175f;
		const float projScale = 1.0f / std::tan(DirectX::XMConvertToRadians(30.0f));

		// 1. 画面の大きさ: 正面 10m のボールの半径 = 540 × 射影の倍率 × r/sqrt(d²-r²)
		{
			const float d = 10.0f;
			const Content c = Build(TestSnapshot(Vector3(0, 0, d), r, true, true, 0.0f), layout, p);
			const float expect = 540.0f * projScale * r / std::sqrt(d * d - r * r);
			check(c.onScreen && std::fabs(c.projectedRadius - expect) < 0.05f, "size_10m");
			check(std::fabs(c.center.x - 960.0f) < 0.01f && std::fabs(c.center.y - 540.0f) < 0.01f, "center_10m");
			check(std::fabs(c.radius - std::max(expect, p.minRadius)) < 0.05f, "radius_10m");
		}
		// 2. 下限: 遠い(300m)ボールは minRadius になる
		{
			const Content c = Build(TestSnapshot(Vector3(0, 0, 300.0f), r, true, true, 0.0f), layout, p);
			check(c.onScreen && c.projectedRadius < p.minRadius && std::fabs(c.radius - p.minRadius) < 1.0e-4f, "min_radius");
		}
		// 3. 隠れている割合の判定(既定 0.5 以上で出す)
		{
			const Vector3 b(0, 0, 10.0f);
			check(!Build(TestSnapshot(b, r, true, true, 0.6f), layout, p).wantShow, "hidden_0.4_no");
			check(Build(TestSnapshot(b, r, true, true, 0.4f), layout, p).wantShow, "hidden_0.6_yes");
			check(Build(TestSnapshot(b, r, true, true, 0.5f), layout, p).wantShow, "hidden_0.5_yes");
			check(Build(TestSnapshot(b, r, true, true, 1.0f), layout, p).reason == Reason::Visible, "visible_reason");
			check(Build(TestSnapshot(b, r, true, true, 0.0f), layout, p).reason == Reason::Hidden, "hidden_reason");
			const Content u = Build(TestSnapshot(b, r, true, false, 0.0f), layout, p);
			check(!u.wantShow && u.reason == Reason::Unknown && u.onScreen, "unknown_no");
		}
		// 4. 画面の外・カメラの後ろ・ボールが描かれていない・カメラが無い・無効
		{
			const Content off = Build(TestSnapshot(Vector3(30.0f, 0, 10.0f), r, true, true, 0.0f), layout, p);
			check(!off.wantShow && !off.onScreen && off.reason == Reason::OffScreen, "offscreen");
			const Content beh = Build(TestSnapshot(Vector3(0, 0, -10.0f), r, true, true, 0.0f), layout, p);
			check(!beh.wantShow && !beh.onScreen && beh.reason == Reason::Behind, "behind");
			const Content nob = Build(TestSnapshot(Vector3(0, 0, 10.0f), r, false, true, 0.0f), layout, p);
			check(!nob.wantShow && nob.reason == Reason::NoBall, "no_ball_celebration");
			HudSnapshot hs = TestSnapshot(Vector3(0, 0, 10.0f), r, true, true, 0.0f);
			hs.cameraValid = false;
			check(Build(hs, layout, p).reason == Reason::NoCamera, "no_camera_headless");
			Params off2 = p;
			off2.enabled = false;
			check(Build(TestSnapshot(Vector3(0, 0, 10.0f), r, true, true, 0.0f), layout, off2).reason == Reason::Disabled, "disabled");
		}
		// 5. フェード(65FPS): 出るのは 0.08 秒 = 6 フレーム目で 1、消えるのは 0.12 秒 = 8 フレーム目で 0。0.04 秒で半分。
		{
			const float dt = 1.0f / 65.0f;
			float a = 0.0f;
			int framesIn = 0;
			while (a < 1.0f && framesIn < 100) { a = StepFade(a, true, dt, p.fadeIn, p.fadeOut); ++framesIn; }
			check(framesIn == 6, "fade_in_6_frames");
			int framesOut = 0;
			while (a > 0.0f && framesOut < 100) { a = StepFade(a, false, dt, p.fadeIn, p.fadeOut); ++framesOut; }
			check(framesOut == 8, "fade_out_8_frames");
			check(std::fabs(StepFade(0.0f, true, 0.04f, p.fadeIn, p.fadeOut) - 0.5f) < 1.0e-4f, "fade_in_half");
			check(StepFade(0.3f, true, 0.0f, p.fadeIn, p.fadeOut) == 0.3f, "fade_paused_dt0");
			check(StepFade(0.0f, true, dt, 0.0f, 0.0f) == 1.0f && StepFade(1.0f, false, dt, 0.0f, 0.0f) == 0.0f, "fade_zero_time_instant");
		}
		char head[64];
		std::snprintf(head, sizeof(head), "ok=%d fail=%d", ok, fail);
		std::string out(head);
		if (!failed.empty()) {
			out += " failed=" + failed.substr(1);
		}
		return out;
	}

} // namespace BallOutlineText
