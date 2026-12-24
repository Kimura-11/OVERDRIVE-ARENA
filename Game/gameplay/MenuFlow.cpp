#include "MenuFlow.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../system/TuningStore.h"

// このファイルの Tune:: のラベルは英数字だけなので、文字コードの個別設定は要らない。

namespace MenuFlow {

	namespace {
		Params g_params;
		ReturnParams g_return;
		FadeParams g_fade;
		OrbitParams g_orbit;
		FramingParams g_framing;	// (2026-12-16) the Select framing (distance scale)
		constexpr float kPi = 3.14159265358979f;
		constexpr double kFirstFrame = 1.0 / 60.0;	// UI のフェードの最初の描画を「1コマ進んだ所」から数える(最初のコマから薄く見えるように)

		float Clamp01(float v) { return std::clamp(v, 0.0f, 1.0f); }
		float SmoothStep(float x) { x = Clamp01(x); return x * x * (3.0f - 2.0f * x); }

		// セレクトのプリセットを、車のまわりの円筒の座標(角度・水平の距離・高さ)と注視点(車から見た前・横・高さ)に分けたもの。
		struct Orbit {
			float cx = 0.0f, cz = 0.0f;		// 車の位置(水平)
			float theta = 0.0f;				// カメラの方位(車から見たカメラの向き。atan2(x, z))
			float dist = 0.0f;				// 水平の距離
			float height = 0.0f;			// カメラの高さ
			float lookFwd = 0.0f;			// 注視点: カメラの前の向きの成分(車の位置から)
			float lookSide = 0.0f;			// 注視点: カメラの右の向きの成分(車の位置から)
			float lookY = 0.0f;				// 注視点の高さ
		};
		void Axes(float theta, float& fx, float& fz, float& rx, float& rz)
		{
			fx = -std::sin(theta); fz = -std::cos(theta);	// カメラ→車の水平の向き
			rx = fz; rz = -fx;								// その右(左手系・Y上: 前+Z なら右は+X)
		}
		Orbit FromPreset(const MenuStageParams::Preset& s)
		{
			Orbit o;
			o.cx = s.carPos[0]; o.cz = s.carPos[2];
			const float dx = s.camPos[0] - o.cx, dz = s.camPos[2] - o.cz;
			o.theta = std::atan2(dx, dz);
			o.dist = std::sqrt(dx * dx + dz * dz);
			o.height = s.camPos[1];
			float fx, fz, rx, rz;
			Axes(o.theta, fx, fz, rx, rz);
			const float lx = s.camLookAt[0] - o.cx, lz = s.camLookAt[2] - o.cz;
			o.lookFwd = lx * fx + lz * fz;
			o.lookSide = lx * rx + lz * rz;
			o.lookY = s.camLookAt[1];
			return o;
		}
		void ToCamera(const Orbit& o, Vector3& pos, Vector3& look)
		{
			pos = Vector3(o.cx + o.dist * std::sin(o.theta), o.height, o.cz + o.dist * std::cos(o.theta));
			float fx, fz, rx, rz;
			Axes(o.theta, fx, fz, rx, rz);
			look = Vector3(o.cx + fx * o.lookFwd + rx * o.lookSide, o.lookY, o.cz + fz * o.lookFwd + rz * o.lookSide);
		}
		Orbit CutOrbit(const Params& p, const Orbit& fin)
		{
			Orbit c = fin;
			c.theta = fin.theta + p.cutOrbitDeg * kPi / 180.0f;
			c.dist = std::max(0.5f, p.cutDistance);
			c.height = std::max(0.05f, p.cutHeight);
			c.lookSide = fin.lookSide + p.cutSideShift;
			return c;
		}
	}

	Params& Get() { return g_params; }

	void DrawTuningUI()
	{
		Params& p = g_params;
		if (Tune::TreeNode("MenuFlow")) {
			Tune::Checkbox("Enabled", &p.enabled);
			Tune::SliderFloat("UiLead (s)", &p.uiLead, 0.0f, 0.5f);
			Tune::SliderFloat("UiFade (s)", &p.uiFade, 0.0f, 0.5f);
			Tune::SliderFloat("Glide (s)", &p.glide, 0.0f, 3.0f);
			Tune::SliderFloat("LightsUp (s)", &p.lightsUp, 0.0f, 2.0f);
			Tune::SliderFloat("StartSpeed", &p.startSpeed, 0.0f, 3.0f);
			Tune::SliderFloat("CutHeight (m)", &p.cutHeight, 0.1f, 3.0f);
			Tune::SliderFloat("CutSideShift (m)", &p.cutSideShift, -15.0f, 15.0f);
			Tune::SliderFloat("CutDistance (m)", &p.cutDistance, 2.0f, 20.0f);
			Tune::SliderFloat("CutOrbit (deg)", &p.cutOrbitDeg, -120.0f, 120.0f);
			Tune::SliderFloat("CutBrightness (-1 = title)", &p.cutBrightness, -1.0f, 1.0f);
			Tune::TreePop();
		}
		// セレクトへ戻るときの寄り(2026-12-16、⑥の段階1=F)。同じ保存グループ Menu の別のツリー。
		ReturnParams& r = g_return;
		if (Tune::TreeNode("MenuReturn")) {
			Tune::Checkbox("Enabled", &r.enabled);
			Tune::SliderFloat("Glide (s)", &r.glide, 0.0f, 3.0f);
			Tune::SliderFloat("StartSpeed", &r.startSpeed, 0.0f, 3.0f);
			Tune::SliderFloat("StartDistance (m)", &r.startDistance, 1.0f, 20.0f);
			Tune::SliderFloat("StartHeight (m)", &r.startHeight, 0.1f, 8.0f);
			Tune::SliderFloat("StartOrbit (deg)", &r.startOrbitDeg, -180.0f, 180.0f);
			Tune::TreePop();
		}
		// 画面に入るときのフェードと大きな薄い画面名(2026-12-16、⑥の段階2=E)。同じ保存グループ Menu の別のツリー。
		FadeParams& f = g_fade;
		if (Tune::TreeNode("MenuScreenFade")) {
			Tune::Checkbox("Enabled", &f.enabled);
			Tune::SliderFloat("UiFade (s)", &f.uiFade, 0.0f, 1.0f);
			Tune::SliderFloat("BackdropFade (s)", &f.backdropFade, 0.0f, 1.0f);
			Tune::Checkbox("NameEnabled", &f.nameEnabled);
			Tune::SliderFloat("NameSize", &f.nameSize, 40.0f, 400.0f);
			Tune::SliderFloat("NameAlpha", &f.nameAlpha, 0.0f, 1.0f);
			Tune::TreePop();
		}
		// セレクトでカメラを車の周りに回す(2026-12-16、⑥の段階3=D)。同じ保存グループ Menu の別のツリー。
		OrbitParams& o = g_orbit;
		if (Tune::TreeNode("SelectOrbit")) {
			Tune::Checkbox("Enabled", &o.enabled);
			Tune::SliderFloat("StickSpeed (deg/s)", &o.stickSpeed, 0.0f, 720.0f);
			Tune::SliderFloat("MouseSpeed (deg/px)", &o.mouseSpeed, 0.0f, 2.0f);
			Tune::SliderFloat("PitchMin (deg)", &o.pitchMin, -30.0f, 89.0f);
			Tune::SliderFloat("PitchMax (deg)", &o.pitchMax, -30.0f, 89.0f);
			Tune::Checkbox("AutoRotate", &o.autoRotate);
			Tune::SliderFloat("AutoDelay (s)", &o.autoDelay, 0.0f, 120.0f);
			Tune::SliderFloat("AutoSpeed (deg/s)", &o.autoSpeed, 0.0f, 90.0f);
			// 2026-12-16: the tilt blend of the look direction (OrbitPose). Up to TiltBlendStart the picture does not tilt; from TiltBlendEnd the whole
			// camera turns with its tilt. Keep TiltBlendEnd at about 66 or lower (above ~69 deg the level solution turns fast and does not exist).
			Tune::SliderFloat("TiltBlendStart (deg)", &o.tiltBlendStart, 0.0f, 66.0f);
			Tune::SliderFloat("TiltBlendEnd (deg)", &o.tiltBlendEnd, 0.0f, 66.0f);
			Tune::TreePop();
		}
		// (2026-12-16) the Select framing: pull the Select camera back from the car by DistanceScale (direction and look direction kept). Read every frame.
		FramingParams& fr = g_framing;
		if (Tune::TreeNode("SelectFraming")) {
			Tune::SliderFloat("DistanceScale", &fr.distanceScale, 1.0f, 2.5f);
			// (2026-12-16) move the car sideways on the screen (fraction of the screen width, minus = left) by turning the look direction only.
			Tune::SliderFloat("CarShiftX", &fr.carShiftX, -0.20f, 0.05f);
			Tune::TreePop();
		}
	}

	ReturnParams& GetReturn() { return g_return; }

	double ReturnTotalSeconds(const ReturnParams& p)
	{
		return std::max(0.0f, p.glide);
	}

	namespace {
		Orbit ReturnStartOrbit(const ReturnParams& p, const Orbit& fin)
		{
			Orbit s = fin;	// 注視点の組(車から見た前・横・高さ)はセレクトのまま=車は画面の同じ側に見えたまま大きくなる
			s.theta = fin.theta + p.startOrbitDeg * kPi / 180.0f;
			s.dist = std::max(0.5f, p.startDistance);
			s.height = std::max(0.05f, p.startHeight);
			return s;
		}
	}

	void ReturnStartPose(const ReturnParams& p, const MenuStageParams::Preset& select, Vector3& outPos, Vector3& outLook)
	{
		ToCamera(ReturnStartOrbit(p, FromPreset(select)), outPos, outLook);
	}

	Pose ComputeReturn(const ReturnParams& p, double t, const MenuStageParams::Preset& select)
	{
		return ComputeReturn(p, t, select, select);
	}

	Pose ComputeReturn(const ReturnParams& p, double t, const MenuStageParams::Preset& reference, const MenuStageParams::Preset& select)
	{
		Pose r;
		r.fov = select.fovHorizontal;
		r.pos = Vector3(select.camPos[0], select.camPos[1], select.camPos[2]);
		r.look = Vector3(select.camLookAt[0], select.camLookAt[1], select.camLookAt[2]);
		r.glideU = 1.0f;
		const double total = ReturnTotalSeconds(p);
		if (!p.enabled || t >= total) {
			return r;	// 終わった(プリセットそのまま=今の静止したセレクトの絵)
		}
		r.phase = Phase::Glide;
		r.remaining = total - t;
		const float x = (p.glide > 0.0f) ? static_cast<float>(t) / p.glide : 1.0f;
		const float u = GlideCurve(x, p.startSpeed);
		r.glideU = u;
		const Orbit fin = FromPreset(select);
		const Orbit st = ReturnStartOrbit(p, FromPreset(reference));	// the start from today's preset (unchanged by SelectFraming)
		Orbit o;
		o.cx = fin.cx; o.cz = fin.cz;
		o.theta = st.theta + (fin.theta - st.theta) * u;
		o.dist = st.dist + (fin.dist - st.dist) * u;
		o.height = st.height + (fin.height - st.height) * u;
		o.lookFwd = st.lookFwd + (fin.lookFwd - st.lookFwd) * u;
		o.lookSide = st.lookSide + (fin.lookSide - st.lookSide) * u;
		o.lookY = st.lookY + (fin.lookY - st.lookY) * u;
		ToCamera(o, r.pos, r.look);
		return r;
	}

	std::string ReturnSelfTest(const MenuStageParams::Preset& select)
	{
		int pass = 0, fail = 0;
		std::string failed;
		auto check = [&](const char* name, bool ok) { if (ok) { ++pass; } else { ++fail; failed += " FAIL:"; failed += name; } };
		const ReturnParams p;	// 既定値(保存値に左右されない)
		const Vector3 car(select.carPos[0], select.carPos[1], select.carPos[2]);
		const Vector3 preset(select.camPos[0], select.camPos[1], select.camPos[2]);
		const Vector3 presetLook(select.camLookAt[0], select.camLookAt[1], select.camLookAt[2]);
		auto horiz = [&](const Vector3& v) { const float dx = v.x - car.x, dz = v.z - car.z; return std::sqrt(dx * dx + dz * dz); };
		auto azim = [&](const Vector3& v) { return std::atan2(v.x - car.x, v.z - car.z); };
		auto angDiff = [&](float a, float b) { float d = a - b; while (d > kPi) d -= 2.0f * kPi; while (d < -kPi) d += 2.0f * kPi; return d; };

		// 1. 始まり(t=0): 車から水平に7m・高さ2.2m・セレクトの位置から35度回した位置。ComputeReturn の t=0 と ReturnStartPose が同じ。
		const Pose p0 = ComputeReturn(p, 0.0, select);
		Vector3 sp, sl;
		ReturnStartPose(p, select, sp, sl);
		check("start_distance_7", std::fabs(horiz(p0.pos) - 7.0f) < 1.0e-3f);
		check("start_height_2_2", std::fabs(p0.pos.y - 2.2f) < 1.0e-4f);
		check("start_orbit_35", std::fabs(angDiff(azim(p0.pos), azim(preset)) - 35.0f * kPi / 180.0f) < 1.0e-3f);
		check("start_pose_same_as_t0", (p0.pos - sp).Length() < 1.0e-4f && (p0.look - sl).Length() < 1.0e-4f);
		check("start_phase_glide_fov_bright_ui", p0.phase == Phase::Glide && std::fabs(p0.fov - select.fovHorizontal) < 1.0e-4f
			&& p0.brightness == 1.0f && p0.uiAlpha == 1.0f && p0.glideU == 0.0f);
		// 2. 終わり(t>=1.0): プリセットそのまま(位置・注視点が完全に同じ)、phase None。
		const Pose p1 = ComputeReturn(p, 1.0, select);
		check("end_exact_preset", p1.phase == Phase::None && p1.pos == preset && p1.look == presetLook && p1.fov == select.fovHorizontal);
		check("total_1_0", std::fabs(ReturnTotalSeconds(p) - 1.0) < 1.0e-9);
		// 3. 途中: プリセットまでの距離が毎回縮み(単調)、終わり近くはゆっくり(最後の刻みは最初の刻みの1/4未満)、終わる直前はプリセットのすぐ近く。
		bool mono = true;
		float prev = (p0.pos - preset).Length();
		float firstStep = -1.0f, lastStep = 0.0f;
		for (int i = 1; i < 100; ++i) {
			const Pose q = ComputeReturn(p, i * 0.01, select);
			const float d = (q.pos - preset).Length();
			if (!(d < prev)) mono = false;
			const float step = prev - d;
			if (firstStep < 0.0f) firstStep = step;
			lastStep = step;
			prev = d;
		}
		check("distance_decreases_every_step", mono);
		check("ends_slowly", firstStep > 0.0f && lastStep < firstStep * 0.25f);
		check("near_end_close", (ComputeReturn(p, 0.99, select).pos - preset).Length() < 0.01f);
		// 4. オフなら t=0 からプリセットそのまま(今までのカット)。
		ReturnParams off; off.enabled = false;
		const Pose po = ComputeReturn(off, 0.0, select);
		check("disabled_is_cut", po.phase == Phase::None && po.pos == preset && po.look == presetLook);
		// 5. 寄りの間、車が画面の前にある(カメラ→車の向きとカメラ→注視点の向きの角度が水平の視野角の半分より小さい)。
		bool carInFront = true;
		for (int i = 0; i < 100; ++i) {
			const Pose q = ComputeReturn(p, i * 0.01, select);
			Vector3 toCar = car - q.pos; toCar.Normalize();
			Vector3 toLook = q.look - q.pos; toLook.Normalize();
			const float ang = std::acos(std::clamp(toCar.Dot(toLook), -1.0f, 1.0f));
			if (!(ang < select.fovHorizontal * 0.5f * kPi / 180.0f)) carInFront = false;
		}
		check("car_in_view_during_glide", carInFront);
		// 6. タイトル → セレクトの値の組は既定値のまま別(この組を変えても Params は変わらない)。
		const Params title;
		check("title_params_separate", title.glide == 0.60f && title.uiLead == 0.10f && title.cutDistance == 5.0f);
		return "OK pass=" + std::to_string(pass) + " fail=" + std::to_string(fail) + failed;
	}

	const char* PhaseName(Phase p)
	{
		switch (p) {
		case Phase::UiFirst: return "ui";
		case Phase::Glide: return "glide";
		default: return "none";
		}
	}

	double TotalSeconds(const Params& p)
	{
		return std::max(0.0f, p.uiLead) + std::max(std::max(0.0f, p.glide), std::max(0.0f, p.lightsUp));
	}

	float GlideCurve(float x, float startSpeed)
	{
		// 3次のエルミート曲線: u(0)=0、u(1)=1、u'(0)=v0、u'(1)=0。v0 が0〜3なら単調に増える。
		x = Clamp01(x);
		const float v0 = std::clamp(startSpeed, 0.0f, 3.0f);
		return v0 * x + (3.0f - 2.0f * v0) * x * x + (v0 - 2.0f) * x * x * x;
	}

	float UiAlpha(const Params& p, double t)
	{
		if (!p.enabled || p.uiFade <= 0.0f) return 1.0f;
		return Clamp01(static_cast<float>((t + kFirstFrame) / p.uiFade));
	}

	void CutPose(const Params& p, const MenuStageParams::Preset& select, Vector3& outPos, Vector3& outLook)
	{
		ToCamera(CutOrbit(p, FromPreset(select)), outPos, outLook);
	}

	Pose Compute(const Params& p, double t, const StartPose& start, const MenuStageParams::Preset& select)
	{
		return Compute(p, t, start, select, select);
	}

	Pose Compute(const Params& p, double t, const StartPose& start, const MenuStageParams::Preset& reference, const MenuStageParams::Preset& select)
	{
		Pose r;
		r.uiAlpha = UiAlpha(p, t);
		r.fov = select.fovHorizontal;
		r.pos = Vector3(select.camPos[0], select.camPos[1], select.camPos[2]);
		r.look = Vector3(select.camLookAt[0], select.camLookAt[1], select.camLookAt[2]);
		r.glideU = 1.0f;
		const double total = TotalSeconds(p);
		if (!p.enabled || t >= total) {
			return r;	// 動きは終わった(プリセットそのまま=今の静止したセレクトの絵)
		}
		r.remaining = total - t;
		const float lead = std::max(0.0f, p.uiLead);
		if (t < lead) {
			r.phase = Phase::UiFirst;	// UI だけ先に出し、カメラと暗さはタイトルのまま
			r.pos = start.pos;
			r.look = start.look;
			r.fov = start.fov;
			r.brightness = start.brightness;
			r.glideU = 0.0f;
			return r;
		}
		r.phase = Phase::Glide;
		const float since = static_cast<float>(t - lead);
		const float x = (p.glide > 0.0f) ? since / p.glide : 1.0f;
		const float u = GlideCurve(x, p.startSpeed);
		r.glideU = u;
		const Orbit fin = FromPreset(select);
		const Orbit cut = CutOrbit(p, FromPreset(reference));	// the cut camera from today's preset (unchanged by SelectFraming)
		Orbit o;
		o.cx = fin.cx; o.cz = fin.cz;
		o.theta = cut.theta + (fin.theta - cut.theta) * u;
		o.dist = cut.dist + (fin.dist - cut.dist) * u;
		o.height = cut.height + (fin.height - cut.height) * u;
		o.lookFwd = cut.lookFwd + (fin.lookFwd - cut.lookFwd) * u;
		o.lookSide = cut.lookSide + (fin.lookSide - cut.lookSide) * u;
		o.lookY = cut.lookY + (fin.lookY - cut.lookY) * u;
		ToCamera(o, r.pos, r.look);
		const float b0 = (p.cutBrightness >= 0.0f) ? Clamp01(p.cutBrightness) : Clamp01(start.brightness);
		const float y = (p.lightsUp > 0.0f) ? since / p.lightsUp : 1.0f;
		r.brightness = b0 + (1.0f - b0) * SmoothStep(y);
		return r;
	}

	FadeParams& GetFade() { return g_fade; }

	double FadeTotalSeconds(const FadeParams& p)
	{
		return std::max(0.0f, std::max(p.uiFade, p.backdropFade));
	}

	FadeState FadeAt(const FadeParams& p, double t)
	{
		FadeState s;
		if (!p.enabled) {
			return s;	// オフ: UI 1・暗い紺0・done(今までの絵)
		}
		const double tt = std::max(0.0, t);
		s.uiAlpha = (p.uiFade > 0.0f) ? Clamp01(static_cast<float>(tt / p.uiFade)) : 1.0f;
		s.backdropAlpha = (p.backdropFade > 0.0f) ? 1.0f - Clamp01(static_cast<float>(tt / p.backdropFade)) : 0.0f;
		s.done = tt >= FadeTotalSeconds(p);
		return s;
	}

	std::string FadeSelfTest()
	{
		int pass = 0, fail = 0;
		std::string failed;
		auto check = [&](const char* name, bool ok) { if (ok) { ++pass; } else { ++fail; failed += " FAIL:"; failed += name; } };
		const FadeParams p;	// 既定値(保存値に左右されない)
		const FadeState s0 = FadeAt(p, 0.0);
		check("defaults_0_12_0_10_200_0_08", p.enabled && p.uiFade == 0.12f && p.backdropFade == 0.10f && p.nameEnabled && p.nameSize == 200.0f && p.nameAlpha == 0.08f);
		check("t0_ui_0_backdrop_1", s0.uiAlpha == 0.0f && s0.backdropAlpha == 1.0f && !s0.done);
		const FadeState s5 = FadeAt(p, 0.05);
		check("t0_05_ui_linear", std::fabs(s5.uiAlpha - 0.05f / 0.12f) < 1.0e-5f);
		check("t0_05_backdrop_linear", std::fabs(s5.backdropAlpha - 0.5f) < 1.0e-5f);
		const FadeState s10 = FadeAt(p, 0.10);
		check("t0_10_backdrop_0_ui_below_1", s10.backdropAlpha == 0.0f && s10.uiAlpha < 1.0f && !s10.done);
		const FadeState s12 = FadeAt(p, 0.12);
		check("t0_12_done_ui_1", s12.uiAlpha == 1.0f && s12.backdropAlpha == 0.0f && s12.done);
		check("total_0_12", std::fabs(FadeTotalSeconds(p) - 0.12) < 1.0e-6);
		bool monoUi = true, monoBg = true;
		float prevUi = -1.0f, prevBg = 2.0f;
		for (int i = 0; i <= 40; ++i) {
			const FadeState s = FadeAt(p, i * 0.005);
			if (s.uiAlpha < prevUi) { monoUi = false; }
			if (s.backdropAlpha > prevBg) { monoBg = false; }
			prevUi = s.uiAlpha; prevBg = s.backdropAlpha;
		}
		check("ui_never_decreases", monoUi);
		check("backdrop_never_increases", monoBg);
		check("negative_t_is_start", FadeAt(p, -1.0).uiAlpha == 0.0f && FadeAt(p, -1.0).backdropAlpha == 1.0f);
		FadeParams off = p;
		off.enabled = false;
		const FadeState so = FadeAt(off, 0.0);
		check("disabled_is_final_picture", so.uiAlpha == 1.0f && so.backdropAlpha == 0.0f && so.done);
		FadeParams zero = p;
		zero.uiFade = 0.0f;
		zero.backdropFade = 0.0f;
		const FadeState sz = FadeAt(zero, 0.0);
		check("zero_lengths_no_fade", sz.uiAlpha == 1.0f && sz.backdropAlpha == 0.0f && sz.done);
		check("title_and_return_params_separate", static_cast<const void*>(&GetFade()) != static_cast<const void*>(&GetReturn())
			&& static_cast<const void*>(&GetFade()) != static_cast<const void*>(&Get()));
		char buf[96];
		snprintf(buf, sizeof(buf), "OK pass=%d fail=%d", pass, fail);
		return std::string(buf) + failed;
	}

	OrbitParams& GetOrbit() { return g_orbit; }

	namespace {
		// v を単位ベクトル k のまわりに a ラジアン回す(Rodrigues。右手の向き)。
		Vector3 RotateAxis(const Vector3& v, const Vector3& k, float a)
		{
			const float c = std::cos(a), s = std::sin(a);
			const Vector3 kxv(k.y * v.z - k.z * v.y, k.z * v.x - k.x * v.z, k.x * v.y - k.y * v.x);
			const float kd = k.x * v.x + k.y * v.y + k.z * v.z;
			return v * c + kxv * s + k * (kd * (1.0f - c));
		}
		float WrapDeg(float d)
		{
			d = std::fmod(d, 360.0f);
			if (d > 180.0f) d -= 360.0f;
			if (d <= -180.0f) d += 360.0f;
			return d;
		}
	}

	float OrbitBasePitchDeg(const MenuStageParams::Preset& select)
	{
		const float ox = select.camPos[0] - select.carPos[0], oy = select.camPos[1] - select.carPos[1], oz = select.camPos[2] - select.carPos[2];
		return std::atan2(oy, std::sqrt(ox * ox + oz * oz)) * 180.0f / kPi;
	}

	void OrbitStep(const OrbitParams& p, OrbitState& s, const OrbitInput& in, float dt, float basePitchDeg)
	{
		s.autoRotating = false;
		const bool stickOn = (in.stickX != 0.0f || in.stickY != 0.0f);
		if (!stickOn) {
			s.stickNeedsRelease = false;	// 離した(デッドゾーンの内側)。次に倒した分から数える
		}
		if (!p.enabled || in.blocked) {
			if (stickOn) {
				s.stickNeedsRelease = true;	// 読まない間に倒していた分は、離すまで数えない
			}
			s.idle = 0.0f;
			return;
		}
		const float d = std::clamp(dt, 0.0f, 0.1f);
		const bool useStick = stickOn && !s.stickNeedsRelease;
		const bool dragOn = (in.dragDx != 0.0f || in.dragDy != 0.0f);
		float dYaw = 0.0f, dPitch = 0.0f;
		if (useStick) {
			dYaw += in.stickX * p.stickSpeed * d;
			dPitch += in.stickY * p.stickSpeed * d;
		}
		if (dragOn) {
			dYaw += in.dragDx * p.mouseSpeed;
			dPitch += in.dragDy * p.mouseSpeed;	// 下へドラッグするとカメラが上がる
		}
		if (useStick || dragOn || in.otherInput) {
			s.idle = 0.0f;
		} else {
			s.idle += d;
			if (p.autoRotate && s.idle >= p.autoDelay) {
				dYaw += p.autoSpeed * d;
				s.autoRotating = true;
			}
		}
		if (dYaw != 0.0f) {
			s.yawDeg = WrapDeg(s.yawDeg + dYaw);
		}
		if (dPitch != 0.0f) {
			const float lo = std::min(p.pitchMin, p.pitchMax), hi = std::max(p.pitchMin, p.pitchMax);
			const float cur = s.pitchSet ? s.pitchDeg : basePitchDeg;
			s.pitchDeg = std::clamp(cur + dPitch, lo, hi);
			s.pitchSet = true;
		}
	}

	bool OrbitIsIdentity(const OrbitState& s, float basePitchDeg)
	{
		return s.yawDeg == 0.0f && (!s.pitchSet || s.pitchDeg == basePitchDeg);
	}

	bool OrbitProjectNdc(const Vector3& pos, const Vector3& look, const Vector3& up, float hfovDeg, float aspect, const Vector3& point, float& outX, float& outY)
	{
		// XMMatrixLookAtLH と同じ軸: 前 f = 注視点 - 位置、右 r = up × f、上 u = f × r。
		Vector3 f = look - pos;
		f.Normalize();
		Vector3 r = up.Cross(f);
		r.Normalize();
		const Vector3 u = f.Cross(r);
		const Vector3 d = point - pos;
		const float z = d.Dot(f);
		const float t = std::tan(hfovDeg * kPi / 360.0f);
		if (z <= 1.0e-6f || t <= 0.0f || aspect <= 0.0f) {
			outX = outY = 0.0f;
			return false;
		}
		outX = d.Dot(r) / z / t;
		outY = d.Dot(u) / z / (t / aspect);
		return true;
	}

	void OrbitPose(const MenuStageParams::Preset& select, float yawDeg, float pitchDeg, Vector3& outPos, Vector3& outLook, Vector3& outUp)
	{
		OrbitPose(select, yawDeg, pitchDeg, outPos, outLook, outUp, GetOrbit());
	}

	void OrbitPose(const MenuStageParams::Preset& select, float yawDeg, float pitchDeg, Vector3& outPos, Vector3& outLook, Vector3& outUp, const OrbitParams& op)
	{
		const Vector3 pivot(select.carPos[0], select.carPos[1], select.carPos[2]);
		const Vector3 cam(select.camPos[0], select.camPos[1], select.camPos[2]);
		const Vector3 look(select.camLookAt[0], select.camLookAt[1], select.camLookAt[2]);
		const Vector3 worldUp(0.0f, 1.0f, 0.0f);
		const float base = OrbitBasePitchDeg(select);
		outUp = worldUp;
		if (yawDeg == 0.0f && pitchDeg == base) {
			outPos = cam;
			outLook = look;
			return;
		}
		Vector3 o = cam - pivot, l = look - pivot;
		// 上下: 車から見たカメラの水平の向き h に直角な水平の軸(h × 上)のまわりに、仰角の差だけ回す(カメラと注視点を一緒に)。
		const float hl = std::sqrt(o.x * o.x + o.z * o.z);
		Vector3 axis(0.0f, 0.0f, 0.0f);
		const float pa = (pitchDeg - base) * kPi / 180.0f;
		if (hl > 1.0e-6f) {
			const Vector3 h(o.x / hl, 0.0f, o.z / hl);
			axis = Vector3(-h.z, 0.0f, h.x);	// h × (0,1,0)
			o = RotateAxis(o, axis, pa);
			l = RotateAxis(l, axis, pa);
		}
		// 左右: 世界の上の軸のまわりに方位だけ回す。
		const float ya = yawDeg * kPi / 180.0f;
		o = RotateAxis(o, worldUp, ya);
		l = RotateAxis(l, worldUp, ya);
		outPos = pivot + o;
		outLook = pivot + l;
		if (pitchDeg == base || hl <= 1.0e-6f) {
			return;	// 左右だけ: 今までどおり(注視点も一緒に回すので、車は画面の同じ所に残り、傾かない)
		}
		// 見る向き(2026-12-16): 回していないときの「カメラから見た車の向き」(カメラの右・上・前の成分 a, b, c)を、新しい位置でも同じにする
		// (車の中心が画面の同じ所に映る)。車への向き d = a r + b u + c f を満たす (r, u, f) は、d のまわりの回転の角度 alpha で1つ決まる。
		//   ・傾かない解(右 r の高さ r.y = 0): 仰角が低いときに使う(画面の横線が水平のまま)。仰角が約69度を越えると解が無くなり、その手前で見る向きが
		//     真下を通って速く回る(仰角0.05度で3.5度)ので、高い所ではこれだけを使えない。
		//   ・カメラごと回す解(回していないときのカメラの向き全体を、位置と同じ回転で回す): どの仰角でもなめらかだが、仰角が上がるほど傾く(86度で約20度)。
		//   TiltBlendStart〜TiltBlendEnd(既定30〜60度)の間で、角度 alpha を傾かない解からカメラごと回す解へ smoothstep で寄せる。
		//   画面の横線(地平線)が見えるのは仰角が約17度より低いときだけなので、30度まで傾かなければ地平線は傾かない。
		Vector3 f0 = look - cam;
		f0.Normalize();
		Vector3 r0 = worldUp.Cross(f0);
		r0.Normalize();
		const Vector3 u0 = f0.Cross(r0);
		Vector3 d0 = pivot - cam;
		d0.Normalize();
		const float a = d0.Dot(r0), b = d0.Dot(u0), c = d0.Dot(f0);
		Vector3 d = pivot - outPos;
		d.Normalize();
		const float dY = d.y;
		const float hz = std::sqrt(std::max(0.0f, 1.0f - dY * dY));
		const float s = std::sqrt(std::max(0.0f, 1.0f - a * a));
		if (hz < 1.0e-5f || s < 1.0e-5f) {
			return;	// 真上・真横すぎて決まらない(範囲0〜86度では起きない)。今までどおり
		}
		Vector3 e1 = worldUp - d * dY;	// d に直角で、いちばん上を向く向き
		e1.Normalize();
		const Vector3 e2 = d.Cross(e1);
		auto frameAt = [&](float alpha, Vector3& r, Vector3& f, Vector3& u) {
			r = d * a + (e1 * std::cos(alpha) + e2 * std::sin(alpha)) * s;
			Vector3 w = d - r * a;	// r に直角な残り(長さ s)
			w.Normalize();
			const Vector3 q = r.Cross(w);
			f = w * (c / s) + q * (b / s);
			u = w * (b / s) - q * (c / s);
		};
		// 傾かない解: cos(alpha) = -a dY / (s hz)。2つのうち上 u が上を向く方(解が無いときは傾きがいちばん小さい所)。
		const float ca = std::clamp(-a * dY / (s * hz), -1.0f, 1.0f);
		float alphaLevel = 0.0f, bestUpY = -2.0f;
		for (int sign = 0; sign < 2; ++sign) {
			const float al = (sign == 0 ? 1.0f : -1.0f) * std::acos(ca);
			Vector3 r, f, u;
			frameAt(al, r, f, u);
			if (u.y > bestUpY) {
				bestUpY = u.y;
				alphaLevel = al;
			}
		}
		// カメラごと回す解: 回していないときの右 r0 を、位置と同じ回転で回した向き。
		const Vector3 rr = RotateAxis(RotateAxis(r0, axis, pa), worldUp, ya);
		const float alphaRigid = std::atan2(rr.Dot(e2), rr.Dot(e1));
		const float t0 = op.tiltBlendStart, t1 = op.tiltBlendEnd;
		float wgt;
		if (t1 > t0) {
			const float x = std::clamp((pitchDeg - t0) / (t1 - t0), 0.0f, 1.0f);
			wgt = x * x * (3.0f - 2.0f * x);
		} else {
			wgt = (pitchDeg >= t0) ? 1.0f : 0.0f;
		}
		float diff = alphaRigid - alphaLevel;
		while (diff > kPi) diff -= 2.0f * kPi;
		while (diff < -kPi) diff += 2.0f * kPi;
		Vector3 r, f, u;
		frameAt(alphaLevel + wgt * diff, r, f, u);
		outLook = outPos + f * (look - cam).Length();
		outUp = u;	}

	std::string OrbitSelfTest(const MenuStageParams::Preset& select)
	{
		int pass = 0, fail = 0;
		std::string failed;
		auto check = [&](const char* name, bool ok) { if (ok) { ++pass; } else { ++fail; failed += " FAIL:"; failed += name; } };
		const OrbitParams p;	// 既定値
		const float base = OrbitBasePitchDeg(select);
		const Vector3 car(select.carPos[0], select.carPos[1], select.carPos[2]);
		const Vector3 cam(select.camPos[0], select.camPos[1], select.camPos[2]);
		const Vector3 look(select.camLookAt[0], select.camLookAt[1], select.camLookAt[2]);
		auto elev = [&](const Vector3& v) { const Vector3 o = v - car; return std::atan2(o.y, std::sqrt(o.x * o.x + o.z * o.z)) * 180.0f / kPi; };
		auto dist = [&](const Vector3& v) { return (v - car).Length(); };
		check("defaults", p.enabled && p.stickSpeed == 120.0f && p.mouseSpeed == 0.25f && p.pitchMin == 0.0f && p.pitchMax == 86.0f && !p.autoRotate && p.autoDelay == 10.0f && p.autoSpeed == 4.0f);
		// 1. 回していない値ならプリセットそのまま(ビット単位)。
		Vector3 pp, pl, pu;
		OrbitPose(select, 0.0f, base, pp, pl, pu);
		check("identity_is_preset", pp == cam && pl == look);
		OrbitState s0;
		check("fresh_state_is_identity", OrbitIsIdentity(s0, base));
		// 2. 方位: 90度で、車からの距離・高さ・注視点までの距離が同じ。360度で元に戻る。
		Vector3 p90, l90;
		OrbitPose(select, 90.0f, base, p90, l90, pu);
		check("yaw90_keeps_distance_height", std::fabs(dist(p90) - dist(cam)) < 1.0e-4f && std::fabs(p90.y - cam.y) < 1.0e-4f && std::fabs((l90 - p90).Length() - (look - cam).Length()) < 1.0e-4f);
		Vector3 p360, l360;
		OrbitPose(select, 360.0f, base, p360, l360, pu);
		check("yaw360_back_to_start", (p360 - cam).Length() < 1.0e-4f && (l360 - look).Length() < 1.0e-4f);
		// 3. 仰角: 指定の仰角になる、距離は同じ。
		Vector3 p86, l86;
		OrbitPose(select, 30.0f, 86.0f, p86, l86, pu);
		check("pitch86_elevation", std::fabs(elev(p86) - 86.0f) < 1.0e-2f && std::fabs(dist(p86) - dist(cam)) < 1.0e-4f);
		Vector3 p0, l0;
		OrbitPose(select, 0.0f, 0.0f, p0, l0, pu);
		check("pitch0_at_car_height", std::fabs(p0.y - car.y) < 1.0e-4f && std::fabs(dist(p0) - dist(cam)) < 1.0e-4f);
		// 3b. 見る向き(2026-12-16): どの仰角・方位でも、車の中心が画面の上で回していないときと同じ所に映る(16:9・水平の視野角はプリセット)。
		//     回していないとき・左右だけのときは上方向が世界の上のまま。仰角30度(TiltBlendStart)までは傾かない。注視点までの距離は同じ。
		//     仰角を上げていくとき、見る向きと画面の横の向きがなめらかに変わる(仰角0.25度ごとの変化が0.5度以下。傾かない解だけだと約69度で約17度跳ぶ)。
		check("tilt_defaults", p.tiltBlendStart == 30.0f && p.tiltBlendEnd == 60.0f);
		const Vector3 worldUp(0.0f, 1.0f, 0.0f);
		Vector3 iu;
		OrbitPose(select, 0.0f, base, pp, pl, iu, p);
		check("identity_up_is_world", iu == worldUp);
		Vector3 yu;
		OrbitPose(select, 90.0f, base, p90, l90, yu, p);
		check("yaw_only_up_is_world", yu == worldUp);
		const float aspect = 16.0f / 9.0f;
		float nx0 = 0.0f, ny0 = 0.0f;
		OrbitProjectNdc(cam, look, worldUp, select.fovHorizontal, aspect, car, nx0, ny0);
		auto rollOf = [&](const Vector3& cp, const Vector3& cl, const Vector3& cu) {
			Vector3 fw = cl - cp;
			fw.Normalize();
			Vector3 rt = cu.Cross(fw);
			rt.Normalize();
			return std::asin(std::clamp(rt.y, -1.0f, 1.0f)) * 180.0f / kPi;
		};
		float maxErr = 0.0f, roll86 = 0.0f, maxRollTo30 = 0.0f, maxLookErr = 0.0f;
		bool allInFront = true;
		const float pitches[] = { base, 30.0f, 60.0f, 86.0f };
		const float yaws[] = { 0.0f, 90.0f, -90.0f, 180.0f };
		for (float pt : pitches) {
			for (float yw : yaws) {
				Vector3 cp, cl, cu;
				OrbitPose(select, yw, pt, cp, cl, cu, p);
				float nx = 0.0f, ny = 0.0f;
				allInFront = OrbitProjectNdc(cp, cl, cu, select.fovHorizontal, aspect, car, nx, ny) && allInFront;
				maxErr = std::max(maxErr, std::max(std::fabs(nx - nx0), std::fabs(ny - ny0)));
				const float roll = std::fabs(rollOf(cp, cl, cu));
				if (pt <= 30.0f) maxRollTo30 = std::max(maxRollTo30, roll);
				if (pt == 86.0f) roll86 = std::max(roll86, roll);
				maxLookErr = std::max(maxLookErr, std::fabs((cl - cp).Length() - (look - cam).Length()));
			}
		}
		check("car_stays_on_screen", allInFront && maxErr < 1.0e-3f);
		check("no_roll_up_to_30", maxRollTo30 < 0.01f);
		check("look_distance_kept", maxLookErr < 1.0e-3f);
		// 仰角を回していないときの値から86度まで0.25度ずつ上げて、見る向き・画面の横の向きの1歩の変化の最大。
		float maxStep = 0.0f;
		for (float yw : yaws) {
			Vector3 pf, pr;
			bool first = true;
			for (float pt = base; pt <= 86.0f + 1.0e-4f; pt += 0.25f) {
				Vector3 cp, cl, cu;
				OrbitPose(select, yw, std::min(pt, 86.0f), cp, cl, cu, p);
				Vector3 fw = cl - cp;
				fw.Normalize();
				Vector3 rt = cu.Cross(fw);
				rt.Normalize();
				if (!first) {
					const float df = std::acos(std::clamp(fw.Dot(pf), -1.0f, 1.0f)) * 180.0f / kPi;
					const float dr = std::acos(std::clamp(rt.Dot(pr), -1.0f, 1.0f)) * 180.0f / kPi;
					maxStep = std::max(maxStep, std::max(df, dr));
				}
				pf = fw;
				pr = rt;
				first = false;
			}
		}
		check("smooth_in_pitch", maxStep < 0.5f);
		// 回していないときの仰角のすぐ上(0.01度)は、左右だけのとき(今までどおり)とほとんど同じ見る向き・横の向き(切り替わりで跳ばない)。
		Vector3 ap, al, au, bp, bl, bu;
		OrbitPose(select, 40.0f, base, ap, al, au, p);
		OrbitPose(select, 40.0f, base + 0.01f, bp, bl, bu, p);
		Vector3 fa = al - ap, fb = bl - bp;
		fa.Normalize();
		fb.Normalize();
		Vector3 ra = au.Cross(fa), rb = bu.Cross(fb);
		ra.Normalize();
		rb.Normalize();
		check("continuous_near_base", fa.Dot(fb) > 0.99999f && ra.Dot(rb) > 0.99999f);		// 4. 右スティック: 満倒し1秒で120度(右で方位プラス)、上でカメラが上がる、上限86・下限0で止まる。
		OrbitState s;
		OrbitInput none;
		OrbitStep(p, s, none, 0.01f, base);	// スティックを離した状態から始める
		OrbitInput in;
		in.stickX = 1.0f;
		for (int i = 0; i < 50; ++i) OrbitStep(p, s, in, 0.02f, base);
		check("stick_120deg_per_s", std::fabs(s.yawDeg - 120.0f) < 1.0e-2f);
		in.stickX = 0.0f; in.stickY = 1.0f;
		for (int i = 0; i < 100; ++i) OrbitStep(p, s, in, 0.02f, base);
		check("pitch_stops_at_86", s.pitchSet && s.pitchDeg == 86.0f);
		in.stickY = -1.0f;
		for (int i = 0; i < 100; ++i) OrbitStep(p, s, in, 0.02f, base);
		check("pitch_stops_at_0", s.pitchDeg == 0.0f);
		// 5. 左右は制限なし: 一周以上回しても -180〜180 に折り返して続く。
		OrbitState sw;
		OrbitStep(p, sw, none, 0.01f, base);
		OrbitInput dr;
		dr.dragDx = 400.0f;	// 400px x 0.25 = 100度
		for (int i = 0; i < 4; ++i) OrbitStep(p, sw, dr, 0.01f, base);
		check("drag_wraps_400deg_to_40", std::fabs(sw.yawDeg - 40.0f) < 1.0e-3f);
		OrbitInput dd;
		dd.dragDy = 40.0f;	// 下へ40px = カメラが10度上がる
		OrbitStep(p, sw, dd, 0.01f, base);
		check("drag_down_raises_camera", std::fabs(sw.pitchDeg - (base + 10.0f)) < 1.0e-3f);
		// 6. 読まない間に倒していたスティックは、離すまで数えない。入ってきたときに倒していた分も数えない。
		OrbitState sb;
		OrbitInput held;
		held.stickX = 1.0f;
		OrbitStep(p, sb, held, 0.02f, base);
		check("held_at_entry_ignored", sb.yawDeg == 0.0f);
		OrbitStep(p, sb, none, 0.02f, base);
		OrbitStep(p, sb, held, 0.02f, base);
		check("after_release_counts", sb.yawDeg > 0.0f);
		const float before = sb.yawDeg;
		OrbitInput blk = held;
		blk.blocked = true;
		OrbitStep(p, sb, blk, 0.02f, base);
		check("blocked_does_not_move", sb.yawDeg == before);
		OrbitStep(p, sb, held, 0.02f, base);
		check("held_through_block_ignored", sb.yawDeg == before);
		OrbitStep(p, sb, none, 0.02f, base);
		OrbitStep(p, sb, held, 0.02f, base);
		check("repress_counts", sb.yawDeg > before);
		// 7. 自動で回る: 既定はオフ。オンなら10秒触らないと毎秒4度、触ると止まって数え直す。
		OrbitState sa;
		for (int i = 0; i < 1100; ++i) OrbitStep(p, sa, none, 0.01f, base);
		check("auto_off_by_default", sa.yawDeg == 0.0f && !sa.autoRotating);
		OrbitParams pa = p;
		pa.autoRotate = true;
		OrbitState sc;
		for (int i = 0; i < 999; ++i) OrbitStep(pa, sc, none, 0.01f, base);
		check("auto_not_before_10s", sc.yawDeg == 0.0f);
		for (int i = 0; i < 101; ++i) OrbitStep(pa, sc, none, 0.01f, base);
		check("auto_after_10s_4deg_per_s", sc.autoRotating && std::fabs(sc.yawDeg - 4.0f) < 0.05f);
		OrbitInput other;
		other.otherInput = true;
		const float y1 = sc.yawDeg;
		OrbitStep(pa, sc, other, 0.01f, base);
		check("touch_stops_auto", sc.yawDeg == y1 && sc.idle == 0.0f && !sc.autoRotating);
		// 8. オフなら何をしても回さない。
		OrbitParams po = p;
		po.enabled = false;
		OrbitState so;
		OrbitStep(po, so, dr, 0.01f, base);
		check("disabled_no_move", OrbitIsIdentity(so, base));
		char buf[200];
		snprintf(buf, sizeof(buf), "OK pass=%d fail=%d car_ndc_max_err=%.6f roll86=%.2f max_step=%.3f", pass, fail, maxErr, roll86, maxStep);
		return std::string(buf) + failed;
	}

	FramingParams& GetFraming() { return g_framing; }

	MenuStageParams::Preset FramedSelect(const MenuStageParams::Preset& select, float scale, float shiftX)
	{
		if (scale == 1.0f && shiftX == 0.0f) {
			return select;	// そのまま(ビット単位で同じ)
		}
		MenuStageParams::Preset out = select;
		if (scale != 1.0f) {
			for (int i = 0; i < 3; ++i) {
				const float cam = select.carPos[i] + (select.camPos[i] - select.carPos[i]) * scale;	// 車からカメラへの向きを保ち、距離だけ scale 倍
				out.camLookAt[i] = select.camLookAt[i] + (cam - select.camPos[i]);				// 注視点はカメラと同じだけ平行に動かす(見る向きを保つ)
				out.camPos[i] = cam;
			}
		}
		if (shiftX != 0.0f) {
			// 車を画面の上で横へ寄せる(2026-12-16): カメラの位置・視野角・車は変えず、見る向きだけを決め直す。カメラから見た車の向きの
			// 横の傾き(x/z)を 2 × shiftX × tan(水平の視野角/2) だけ変え、縦の傾き(y/z)は保つ(=車の中心の縦の位置はどの縦横比でも同じ)。
			// その向きを満たし、画面の横線が水平(右の軸の高さ0)になる見る向きを、D の傾かない解と同じ式で求める。見下ろす角度はわずかに変わる。
			const Vector3 worldUp(0.0f, 1.0f, 0.0f);
			const Vector3 pos(out.camPos[0], out.camPos[1], out.camPos[2]);
			const Vector3 look(out.camLookAt[0], out.camLookAt[1], out.camLookAt[2]);
			const Vector3 car(select.carPos[0], select.carPos[1], select.carPos[2]);
			Vector3 f0 = look - pos;
			const float lookDist = f0.Length();
			f0.Normalize();
			Vector3 r0 = worldUp.Cross(f0);
			r0.Normalize();
			const Vector3 u0 = f0.Cross(r0);
			Vector3 d = car - pos;
			d.Normalize();
			const float zc = d.Dot(f0);
			if (zc > 1.0e-4f && lookDist > 1.0e-4f) {
				const float tx = d.Dot(r0) / zc + 2.0f * shiftX * std::tan(select.fovHorizontal * kPi / 360.0f);
				const float ty = d.Dot(u0) / zc;
				const float len = std::sqrt(tx * tx + ty * ty + 1.0f);
				const float a = tx / len, b = ty / len, c = 1.0f / len;	// 欲しい「カメラから見た車の向き」(右・上・前)
				const float dY = d.y;
				const float hz = std::sqrt(std::max(0.0f, 1.0f - dY * dY));
				const float s = std::sqrt(std::max(0.0f, 1.0f - a * a));
				if (hz > 1.0e-5f && s > 1.0e-5f) {
					Vector3 e1 = worldUp - d * dY;
					e1.Normalize();
					const Vector3 e2 = d.Cross(e1);
					const float ca = std::clamp(-a * dY / (s * hz), -1.0f, 1.0f);
					float bestUpY = -2.0f;
					Vector3 bestF = f0;
					for (int sign = 0; sign < 2; ++sign) {
						const float al = (sign == 0 ? 1.0f : -1.0f) * std::acos(ca);
						const Vector3 r = d * a + (e1 * std::cos(al) + e2 * std::sin(al)) * s;
						Vector3 w = d - r * a;
						w.Normalize();
						const Vector3 q = r.Cross(w);
						const Vector3 f = w * (c / s) + q * (b / s);
						const Vector3 u = w * (b / s) - q * (c / s);
						if (u.y > bestUpY) {
							bestUpY = u.y;
							bestF = f;
						}
					}
					const Vector3 nl = pos + bestF * lookDist;	// 注視点までの距離は同じ
					out.camLookAt[0] = nl.x; out.camLookAt[1] = nl.y; out.camLookAt[2] = nl.z;
				}
			}
		}
		return out;
	}

	std::string FramingSelfTest(const MenuStageParams::Preset& select)
	{
		int pass = 0, fail = 0;
		std::string failed;
		auto check = [&](const char* name, bool ok) { if (ok) { ++pass; } else { ++fail; failed += " FAIL:"; failed += name; } };
		const FramingParams fp;	// 既定値
		check("defaults_1_7_shift_-0_04", fp.distanceScale == 1.7f && fp.carShiftX == -0.04f);
		const Vector3 car(select.carPos[0], select.carPos[1], select.carPos[2]);
		const Vector3 cam(select.camPos[0], select.camPos[1], select.camPos[2]);
		const Vector3 look(select.camLookAt[0], select.camLookAt[1], select.camLookAt[2]);
		const Vector3 worldUp(0.0f, 1.0f, 0.0f);
		// 1. 1.0 ならプリセットそのまま(ビット単位)。
		const MenuStageParams::Preset s1 = FramedSelect(select, 1.0f);
		bool same1 = s1.fovHorizontal == select.fovHorizontal && s1.showCar == select.showCar && s1.carYaw == select.carYaw && s1.carSteer == select.carSteer;
		for (int i = 0; i < 3; ++i) same1 = same1 && s1.camPos[i] == select.camPos[i] && s1.camLookAt[i] == select.camLookAt[i] && s1.carPos[i] == select.carPos[i];
		check("scale1_is_preset", same1);
		// 2. 1.3 / 1.5 / 2.0 / 2.5: 車からの距離が scale 倍、向き・見る向き・車の画面の位置・見下ろす角度は同じ。視野角・車は同じ。
		float nx0 = 0.0f, ny0 = 0.0f;
		OrbitProjectNdc(cam, look, worldUp, select.fovHorizontal, 16.0f / 9.0f, car, nx0, ny0);
		Vector3 dir0 = cam - car;
		const float dist0 = dir0.Length();
		dir0.Normalize();
		Vector3 view0 = look - cam;
		view0.Normalize();
		float maxNdc = 0.0f, maxDir = 0.0f, maxRatio = 0.0f;
		bool sameRest = true;
		const float scales[] = { 1.3f, 1.5f, 2.0f, 2.5f };
		for (float k : scales) {
			const MenuStageParams::Preset s = FramedSelect(select, k);
			const Vector3 c(s.camPos[0], s.camPos[1], s.camPos[2]), l(s.camLookAt[0], s.camLookAt[1], s.camLookAt[2]);
			Vector3 d = c - car;
			maxRatio = std::max(maxRatio, std::fabs(d.Length() / dist0 - k));
			d.Normalize();
			Vector3 v = l - c;
			v.Normalize();
			maxDir = std::max(maxDir, std::max((d - dir0).Length(), (v - view0).Length()));
			float nx = 0.0f, ny = 0.0f;
			OrbitProjectNdc(c, l, worldUp, s.fovHorizontal, 16.0f / 9.0f, car, nx, ny);
			maxNdc = std::max(maxNdc, std::max(std::fabs(nx - nx0), std::fabs(ny - ny0)));
			sameRest = sameRest && s.fovHorizontal == select.fovHorizontal && s.carYaw == select.carYaw && s.carPos[0] == select.carPos[0]
				&& s.carPos[1] == select.carPos[1] && s.carPos[2] == select.carPos[2] && s.showCar == select.showCar;
		}
		check("distance_scaled", maxRatio < 1.0e-4f);
		check("direction_and_view_kept", maxDir < 1.0e-5f);
		check("car_same_place_on_screen", maxNdc < 1.0e-4f);
		check("fov_and_car_unchanged", sameRest);
		// 2b. 横へ寄せる(CarShiftX): 引く量1.7で −0.03・−0.05・−0.10・+0.05。車の中心が 2 × shiftX(正規化した座標。画面の幅の shiftX)だけ横へ動き、
		//     縦の位置は同じ。カメラの位置・注視点までの距離は寄せない値と同じ。画面の横線は水平(注視点で決まる見る向きに、世界の上で傾きなし)。
		const MenuStageParams::Preset s17 = FramedSelect(select, 1.7f, 0.0f);
		float sx0 = 0.0f, sy0 = 0.0f;
		OrbitProjectNdc(Vector3(s17.camPos[0], s17.camPos[1], s17.camPos[2]), Vector3(s17.camLookAt[0], s17.camLookAt[1], s17.camLookAt[2]), worldUp, select.fovHorizontal, 16.0f / 9.0f, car, sx0, sy0);
		float maxShiftErr = 0.0f, maxPosErr = 0.0f;
		const float shifts[] = { -0.03f, -0.05f, -0.10f, 0.05f };
		for (float sh : shifts) {
			const MenuStageParams::Preset s = FramedSelect(select, 1.7f, sh);
			const Vector3 c(s.camPos[0], s.camPos[1], s.camPos[2]), l(s.camLookAt[0], s.camLookAt[1], s.camLookAt[2]);
			float nx = 0.0f, ny = 0.0f;
			OrbitProjectNdc(c, l, worldUp, s.fovHorizontal, 16.0f / 9.0f, car, nx, ny);
			maxShiftErr = std::max(maxShiftErr, std::max(std::fabs(nx - (sx0 + 2.0f * sh)), std::fabs(ny - sy0)));
			const Vector3 c17(s17.camPos[0], s17.camPos[1], s17.camPos[2]), l17(s17.camLookAt[0], s17.camLookAt[1], s17.camLookAt[2]);
			maxPosErr = std::max(maxPosErr, std::max((c - c17).Length(), std::fabs((l - c).Length() - (l17 - c17).Length())));
		}
		check("shift_moves_car_x_only", maxShiftErr < 1.0e-4f);
		check("shift_keeps_camera_position", maxPosErr < 1.0e-4f);
		// 3. タイトル → セレクト: カットの位置は今のまま、止まる先が引いた構図。
		const MenuStageParams::Preset s15 = FramedSelect(select, 1.5f, -0.05f);	// 引いて横へ寄せた構図(止まる先)
		const Params pp;
		StartPose st;
		st.pos = Vector3(-9.0f, 3.0f, 30.0f);
		st.look = Vector3(0.5f, 2.6f, 50.0f);
		const double lead = std::max(0.0f, pp.uiLead);
		const Pose c0 = Compute(pp, lead, st, select, select), c1 = Compute(pp, lead, st, select, s15);
		check("title_cut_unchanged", (c0.pos - c1.pos).Length() < 1.0e-4f && (c0.look - c1.look).Length() < 1.0e-4f);
		const Pose e1 = Compute(pp, TotalSeconds(pp) + 0.01, st, select, s15);
		check("title_ends_at_framed", e1.phase == Phase::None && e1.pos == Vector3(s15.camPos[0], s15.camPos[1], s15.camPos[2])
			&& e1.look == Vector3(s15.camLookAt[0], s15.camLookAt[1], s15.camLookAt[2]));
		// 4. F の寄り: 始まりの位置は今のまま、止まる先が引いた構図。
		const ReturnParams rp;
		const Pose r0 = ComputeReturn(rp, 0.0, select, select), r1 = ComputeReturn(rp, 0.0, select, s15);
		check("return_start_unchanged", (r0.pos - r1.pos).Length() < 1.0e-4f && (r0.look - r1.look).Length() < 1.0e-4f);
		const Pose re = ComputeReturn(rp, ReturnTotalSeconds(rp) + 0.01, select, s15);
		check("return_ends_at_framed", re.phase == Phase::None && re.pos == Vector3(s15.camPos[0], s15.camPos[1], s15.camPos[2])
			&& re.look == Vector3(s15.camLookAt[0], s15.camLookAt[1], s15.camLookAt[2]));
		// 5. D: 引いたプリセットで回すと、距離は引いた距離、車の中心は同じ所。回していなければ引いたプリセットそのまま。
		const OrbitParams op;
		Vector3 ip, il, iu;
		OrbitPose(s15, 0.0f, OrbitBasePitchDeg(s15), ip, il, iu, op);
		check("orbit_identity_is_framed", ip == Vector3(s15.camPos[0], s15.camPos[1], s15.camPos[2]) && il == Vector3(s15.camLookAt[0], s15.camLookAt[1], s15.camLookAt[2]));
		Vector3 tp, tl, tu;
		OrbitPose(s15, 90.0f, 86.0f, tp, tl, tu, op);
		float nx86 = 0.0f, ny86 = 0.0f;
		OrbitProjectNdc(tp, tl, tu, select.fovHorizontal, 16.0f / 9.0f, car, nx86, ny86);
		check("orbit_keeps_framed_distance_and_place", std::fabs((tp - car).Length() - dist0 * 1.5f) < 1.0e-3f && std::fabs(nx86 - (nx0 - 0.10f)) < 1.0e-3f && std::fabs(ny86 - ny0) < 1.0e-3f);	// 寄せた位置(−0.05 = 正規化した座標で −0.10)を保つ
		char buf[200];
		snprintf(buf, sizeof(buf), "OK pass=%d fail=%d car_ndc_max_err=%.6f shift_max_err=%.6f", pass, fail, maxNdc, maxShiftErr);
		return std::string(buf) + failed;
	}
} // namespace MenuFlow