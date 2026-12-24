#include "SteerSlowAssist.h"
#include "../../gameplay/CarType.h"
#include "../../system/TuningStore.h"
#include "../../system/imgui/imgui.h"
#ifdef _DEBUG
#include "../../system/DebugDraw3D.h"
#endif
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
	constexpr float kPi = 3.14159265358979f;
	constexpr float kDegToRad = kPi / 180.0f;
	constexpr float kBallGravity = 6.5f;			// ボールにかかる重力[m/s^2](このプロジェクトのワールド重力。IPhysicsWorld には読み出し口が無いので定数で持つ)
	constexpr float kMinClosingForPrediction = 1.0f;	// 予測の到達時間を求めるときの、近づく速さの下限[m/s](0に近いと時間が発散するため)
	constexpr float kAwayPressThreshold = 0.3f;		// 「外れる向きを押している」とみなす入力の大きさ
	constexpr float kAwayFractionForHold = 0.75f;	// 同・外れる向きの度合い(0向かう〜1外れる)のしきい値
	constexpr float kRelevantWeight = 0.05f;		// 押し続けた時間を数える、アシストが関係している重みの下限
	constexpr float kEpsAngleFraction = 0.3f;		// 外れる/向かうの境目の幅(許容角に対する割合)
	constexpr float kEpsAngleMin = 0.5f * kDegToRad;

	float Clamp01(float x) { return std::min(1.0f, std::max(0.0f, x)); }

	// x が x0 のとき0、x1 のとき1、間は smoothstep。x1 < x0 でも使える(向きが逆になるだけ)。
	float Ramp(float x, float x0, float x1)
	{
		const float d = x1 - x0;
		if (std::fabs(d) < 1.0e-5f) return (x >= x1) ? 1.0f : 0.0f;
		const float t = Clamp01((x - x0) / d);
		return t * t * (3.0f - 2.0f * t);
	}

	float Sign(float x) { return x > 0.0f ? 1.0f : (x < 0.0f ? -1.0f : 0.0f); }
}

void SteerSlowAssist::ModifyInput(const Assist::Context& ctx, float strength, CarInput& input)
{
	if (ctx.slot < 0 || ctx.slot >= Assist::kSlotCount) return;
	State& st = m_state[ctx.slot];
	Debug& dbg = m_debug[ctx.slot];
	dbg = Debug();
	dbg.ran = true;
	dbg.steerIn = input.steering;
	dbg.steerOut = input.steering;
	// 3D表示用の記録(読み取った値を書き写すだけ。判定には使わない)。
	dbg.ballValid = ctx.ballValid;
	dbg.ballPos = ctx.ballPos;
	dbg.carPos = ctx.carPos;
	dbg.carVel = ctx.carVel;
	dbg.ballRadius = ctx.ballRadius;

	// 前のフレームも呼ばれていなければ、古い状態を捨てる(キックオフ・ゴール演出・無効の間は呼ばれない)。
	if (!st.valid || ctx.frameIndex != st.lastFrame + 1) {
		st = State();
	}
	st.valid = true;
	st.lastFrame = ctx.frameIndex;
	const float dt = std::max(ctx.dt, 0.0f);

	// --- 止める状況(重みを0にして、なまらせの状態も捨てる) ---
	int reason = kOk;
	if (!ctx.ballValid) reason = kNoBall;
	else if (ctx.surface != Assist::SurfaceKind::Floor || ctx.wheelsTouching < 3) reason = kNotFloor;
	else if (!ctx.canDrive) reason = kCannotDrive;
	else if (ctx.flipping) reason = kFlipping;
	else if (ctx.powersliding || ctx.powerslideAmount > 0.05f || input.powerslide) reason = kPowerslide;
	else if (ctx.steerDirection < 0.9f || ctx.forwardSpeed <= 0.0f) reason = kReverse;

	// 基準の向きと、ボールの位置(現在または予測)。
	Vector3 fwdH(ctx.carForward.x, 0.0f, ctx.carForward.z);
	if (reason == kOk) {
		if (fwdH.LengthSquared() < 1.0e-6f) { reason = kNotFloor; } else { fwdH.Normalize(); }
	}
	if (reason != kOk) {
		st.gain = 0.0f;
		st.awayHold = 0.0f;
		st.releaseTimer = 0.0f;
		dbg.reason = reason;
		return;
	}

	const int judge = static_cast<int>(m_probeJudge + 0.5f);
	const int mode = static_cast<int>(m_probeMode + 0.5f);

	Vector3 refDir = fwdH;
	if (judge >= 3) {
		const Vector3 velH(ctx.carVel.x, 0.0f, ctx.carVel.z);
		const float sp = velH.Length();
		if (sp > 1.0e-3f) {
			const float b = Ramp(sp, m_blendStart, m_blendEnd);
			Vector3 mixed = fwdH * (1.0f - b) + (velH / sp) * b;
			if (mixed.LengthSquared() > 1.0e-6f) { mixed.Normalize(); refDir = mixed; }
		}
	}

	dbg.refDir = refDir;	// 3D表示用の記録

	// ボールの位置。判定案2・3は、近づくまでの時間だけ先の位置(重力だけの放物線。床で止める。壁・天井の反射は扱わない)。
	Vector3 P = ctx.ballPos;
	if (judge >= 2 && m_leadTimeMax > 0.0f) {
		const float closing = std::max(ctx.ballClosingSpeed, kMinClosingForPrediction);
		float t = 0.0f;
		for (int it = 0; it < 3; ++it) {
			const float dx = P.x - ctx.carPos.x, dz = P.z - ctx.carPos.z;
			t = std::min(std::sqrt(dx * dx + dz * dz) / closing, m_leadTimeMax);
			P.x = ctx.ballPos.x + ctx.ballVel.x * t;
			P.z = ctx.ballPos.z + ctx.ballVel.z * t;
			P.y = ctx.ballPos.y + ctx.ballVel.y * t - 0.5f * kBallGravity * t * t;
			if (P.y < ctx.ballRadius) P.y = ctx.ballRadius;
		}
		dbg.lead = t;
	}
	dbg.predY = P.y;
	dbg.predPos = P;	// 3D表示用の記録

	const float relX = P.x - ctx.carPos.x;
	const float relZ = P.z - ctx.carPos.z;
	const float d = std::sqrt(relX * relX + relZ * relZ);
	dbg.dist = d;
	if (d < 0.5f) {
		st.gain = 0.0f;
		st.awayHold = 0.0f;
		st.releaseTimer = 0.0f;
		dbg.reason = kTooClose;
		return;
	}

	// 角度のずれ e(+が右)と、当たれる許容角 θ_hit。
	const float crossY = refDir.z * relX - refDir.x * relZ;
	const float dotv = refDir.x * relX + refDir.z * relZ;
	const float e = std::atan2(crossY, dotv);
	const float absE = std::fabs(e);
	const float halfWidth = CarTypes::Current().width * 0.5f;
	const float reach = std::max(ctx.ballRadius + halfWidth + m_hitMargin, 0.05f);
	const float theta = std::max(std::asin(std::min(0.95f, reach / d)), 1.0f * kDegToRad);
	dbg.eDeg = e / kDegToRad;
	dbg.thetaDeg = theta / kDegToRad;
	dbg.reach = reach;		// 3D表示用の記録
	dbg.geomValid = true;

	// --- 重み(どれも連続。掛け合わせる) ---
	dbg.wAngle = 1.0f - Ramp(absE, theta, theta * std::max(m_fadeOutRatio, 1.01f));
	const float maxAngle = m_maxAngleDeg * kDegToRad;
	dbg.wMax = 1.0f - Ramp(absE, maxAngle - 15.0f * kDegToRad, maxAngle);
	dbg.wFar = Ramp(d, m_farStart, m_farFull);
	dbg.wNear = Ramp(d, m_nearEnd, m_nearStart);
	dbg.wClose = Ramp(ctx.ballClosingSpeed, 0.5f, 1.5f);
	dbg.wSpeed = Ramp(ctx.forwardSpeed, std::max(m_minSpeed - 1.0f, 0.1f), std::max(m_minSpeed, 0.2f));
	dbg.wHeight = Ramp(P.y, m_maxReachHeight, m_maxReachHeight - 0.5f);
	const float wBase = dbg.wAngle * dbg.wMax * dbg.wFar * dbg.wNear * dbg.wClose * dbg.wSpeed * dbg.wHeight;
	dbg.wBase = wBase;

	// --- 外れる向きか向かう向きか(0=向かう、1=外れる。e=0付近は連続的に混ぜる) ---
	const float s = input.steering;
	float away = 0.5f;
	if (std::fabs(s) >= 0.05f) {
		const float eps = std::max(kEpsAngleFraction * theta, kEpsAngleMin);
		const float toward = std::max(-1.0f, std::min(1.0f, e * Sign(s) / eps));
		away = 0.5f - 0.5f * toward;
	}
	dbg.away = away;

	// --- 抜け出し(外れる向きを押し続けた時間。キーボードもスティックも同じ。倒し量では抜けない) ---
	// 「押している」= 入力の大きさが kAwayPressThreshold(0.3)より大きく、かつ外れる向き(away>=0.75)。
	const bool awayPressing = (std::fabs(s) > kAwayPressThreshold) && (away >= kAwayFractionForHold);
	if (wBase < kRelevantWeight) {
		st.awayHold = 0.0f;
		st.releaseTimer = 0.0f;
	} else if (awayPressing) {
		st.awayHold += dt;
		st.releaseTimer = 0.0f;
	} else {
		st.releaseTimer += dt;
		if (st.releaseTimer >= m_rearmTime) st.awayHold = 0.0f;
	}
	dbg.awayHold = st.awayHold;
	const float wEscape = 1.0f - Ramp(st.awayHold, m_escapeHoldStart, std::max(m_escapeHoldEnd, m_escapeHoldStart + 0.01f));
	dbg.wEscape = wEscape;

	// --- なまらせ(dtに依存しない指数追従) ---
	const float target = wBase * wEscape;
	dbg.target = target;
	const float tau = (target > st.gain) ? m_attackTau : m_releaseTau;
	const float alpha = (tau > 1.0e-4f) ? (1.0f - std::exp(-dt / tau)) : 1.0f;
	st.gain += (target - st.gain) * alpha;
	dbg.gain = st.gain;

	// --- 弱め方 ---
	const float str = Clamp01(strength);
	const float kAway = 1.0f - str * st.gain * (1.0f - m_minScale);
	float kToward = 1.0f;
	dbg.wInner = 1.0f - Ramp(absE, 0.4f * theta, 0.6f * theta);
	if (mode <= 1) {
		kToward = kAway;										// S1: 左右一律
	} else if (mode >= 3) {
		kToward = 1.0f - str * st.gain * dbg.wInner * (1.0f - m_innerTowardScale);	// S3: 許容角の内側だけ向かう向きも少し弱める
	}																// S2: 向かう向きは弱めない
	const float k = kToward + (kAway - kToward) * away;
	dbg.kAway = kAway;
	dbg.kToward = kToward;
	dbg.k = k;
	if (k != 1.0f) {
		input.steering = s * k;
	}
	dbg.steerOut = input.steering;
}

void SteerSlowAssist::DrawTuningUI()
{
	// ラベル(=保存キー)は変えないこと。ASCIIだけ。よく触るものを上に、残りは折りたたみ「Advanced」に置く。
	Tune::SliderFloat("MinScale", &m_minScale, 0.1f, 1.0f);
	Tune::SliderFloat("FadeOutRatio", &m_fadeOutRatio, 1.2f, 4.0f);
	Tune::SliderFloat("FarStart", &m_farStart, 10.0f, 40.0f);
	Tune::SliderFloat("FarFull", &m_farFull, 5.0f, 30.0f);
	Tune::SliderFloat("NearStart", &m_nearStart, 1.0f, 6.0f);
	Tune::SliderFloat("NearEnd", &m_nearEnd, 0.5f, 5.0f);
	Tune::SliderFloat("EscapeHoldStart", &m_escapeHoldStart, 0.2f, 1.5f);
	Tune::SliderFloat("EscapeHoldEnd", &m_escapeHoldEnd, 0.3f, 2.5f);
	Tune::TextDisabled("MinScale: steering scale for the direction AWAY from the ball (1 = no effect)");
	Tune::TextDisabled("FadeOutRatio: weight reaches 0 at (hit cone half-angle x this)");
	Tune::TextDisabled("Far*/Near*: distance window (m). Weight 0 beyond FarStart and inside NearEnd");
	Tune::TextDisabled("EscapeHold*: holding the away direction this long (s) releases the assist (keyboard escape)");

	if (Tune::TreeNode("Advanced")) {
		Tune::SliderFloat("InnerTowardScale", &m_innerTowardScale, 0.5f, 1.0f);
		Tune::SliderFloat("HitMargin", &m_hitMargin, -0.5f, 1.0f);
		Tune::SliderFloat("MaxAngleDeg", &m_maxAngleDeg, 20.0f, 90.0f);
		Tune::SliderFloat("MinSpeed", &m_minSpeed, 1.0f, 8.0f);
		Tune::SliderFloat("MaxReachHeight", &m_maxReachHeight, 1.2f, 3.0f);
		Tune::SliderFloat("LeadTimeMax", &m_leadTimeMax, 0.0f, 1.5f);
		Tune::SliderFloat("RearmTime", &m_rearmTime, 0.05f, 1.0f);
		Tune::SliderFloat("AttackTau", &m_attackTau, 0.0f, 0.5f);
		Tune::SliderFloat("ReleaseTau", &m_releaseTau, 0.0f, 1.0f);
		Tune::SliderFloat("RefBlendStart", &m_blendStart, 0.0f, 10.0f);
		Tune::SliderFloat("RefBlendEnd", &m_blendEnd, 1.0f, 15.0f);
		Tune::TextDisabled("InnerTowardScale: S3 only. Scale for the direction TOWARD the ball inside the hit cone");
		Tune::TextDisabled("LeadTimeMax: ball prediction horizon (s). 0 = current ball position");
		Tune::TreePop();
	}

	// 比較用の一時スイッチ(保存しない)。
	if (Tune::TreeNode("Experiment")) {
		Tune::SliderFloatTransient("ProbeJudge", &m_probeJudge, 1.0f, 3.0f, "%.0f");
		Tune::SliderFloatTransient("ProbeMode", &m_probeMode, 1.0f, 3.0f, "%.0f");
		Tune::TextDisabled("ProbeJudge (not saved): 1 = ball now + heading, 2 = predicted ball + heading, 3 = predicted ball + velocity direction");
		Tune::TextDisabled("ProbeMode (not saved): 1 = S1 uniform, 2 = S2 away only, 3 = S3 away + mild inner damping");
		Tune::TreePop();
	}
}

bool SteerSlowAssist::SetParam(const char* key, float value)
{
	struct Item { const char* key; float* target; };
	const Item items[] = {
		{ "probe_judge", &m_probeJudge }, { "probe_mode", &m_probeMode },
		{ "min_scale", &m_minScale }, { "fade_ratio", &m_fadeOutRatio },
		{ "far_start", &m_farStart }, { "far_full", &m_farFull }, { "near_start", &m_nearStart }, { "near_end", &m_nearEnd },
		{ "hold_start", &m_escapeHoldStart }, { "hold_end", &m_escapeHoldEnd },
		{ "inner_scale", &m_innerTowardScale }, { "hit_margin", &m_hitMargin }, { "max_angle", &m_maxAngleDeg },
		{ "min_speed", &m_minSpeed }, { "max_height", &m_maxReachHeight }, { "lead_time", &m_leadTimeMax },
		{ "rearm", &m_rearmTime }, { "attack_tau", &m_attackTau }, { "release_tau", &m_releaseTau },
		{ "blend_start", &m_blendStart }, { "blend_end", &m_blendEnd },
	};
	for (const Item& it : items) {
		if (std::strcmp(key, it.key) == 0) { *it.target = value; return true; }
	}
	return false;
}

namespace {
	const char* kReasonNames[] = { "ok", "not_floor", "cannot_drive", "flipping", "powerslide", "reverse", "no_ball", "too_close" };

	void WeightRow(const char* label, float w)
	{
		ImGui::ProgressBar(std::max(0.0f, std::min(1.0f, w)), ImVec2(120.0f, 0.0f), "");
		ImGui::SameLine();
		ImGui::Text("%-8s %.3f", label, w);
	}
}

void SteerSlowAssist::DrawDebugUI()
{
	ImGui::Text("judge %d  mode S%d  (probe values, not saved)", static_cast<int>(m_probeJudge + 0.5f), static_cast<int>(m_probeMode + 0.5f));
#ifdef _DEBUG
	// 3D表示の要素ごとのオン・オフ(保存しない。全体のオン・オフは Assist ウインドウの上の 3D overlay)。
	if (ImGui::TreeNode("3D overlay elements##steerslow")) {
		ImGui::Checkbox("heading / velocity / ball lines##ss3d", &m_ovDirs);
		ImGui::Checkbox("predicted ball (circle, height)##ss3d", &m_ovPred);
		ImGui::Checkbox("hit strip (weight 1)##ss3d", &m_ovStrip);
		ImGui::Checkbox("outer curve (weight 0)##ss3d", &m_ovOuter);
		ImGui::Checkbox("distance window arcs##ss3d", &m_ovArcs);
		ImGui::Checkbox("max angle rays##ss3d", &m_ovRays);
		ImGui::Checkbox("hit arc at the ball distance##ss3d", &m_ovHitArc);
		ImGui::TreePop();
	}
#endif
	for (int slot = 0; slot < Assist::kSlotCount; ++slot) {
		const Debug& d = m_debug[slot];
		if (!d.ran) continue;
		ImGui::Text("[%s] state: %s", slot == Assist::kSlotPlayer ? "player" : "bot",
			kReasonNames[std::max(0, std::min(static_cast<int>(kReasonCount) - 1, d.reason))]);
		if (d.reason != kOk && d.reason != kTooClose) continue;
		ImGui::Text("  angle error e %.1f deg   hit half-angle %.1f deg", d.eDeg, d.thetaDeg);
		ImGui::Text("  distance %.1f m   predicted ball y %.2f m   lead %.2f s", d.dist, d.predY, d.lead);
		WeightRow("angle", d.wAngle);
		WeightRow("maxAng", d.wMax);
		WeightRow("far", d.wFar);
		WeightRow("near", d.wNear);
		WeightRow("closing", d.wClose);
		WeightRow("speed", d.wSpeed);
		WeightRow("height", d.wHeight);
		WeightRow("product", d.wBase);
		WeightRow("escape", d.wEscape);
		WeightRow("target", d.target);
		WeightRow("gain", d.gain);
		ImGui::Text("  away fraction %.2f   awayHold %.2f s   inner weight %.2f", d.away, d.awayHold, d.wInner);
		ImGui::Text("  scale: away %.3f  toward %.3f  -> k %.3f    steering %.2f -> %.2f", d.kAway, d.kToward, d.k, d.steerIn, d.steerOut);
	}
}

#ifdef _DEBUG
// Debugビルドだけの3D表示。直近のフレームの判定の記録(m_debug)と調整値から描く。読み取りだけで、ゲームの状態も判定も変えない。
// 幾何: 基準の向き refDir から見たボールの角度のずれを e、距離を d とすると、「当たれる」(重み1)の条件 |e| <= asin(reach/d) は、
//       「refDir に対する横ずれが reach 以内」(= 幅 2*reach の帯)と同じ。重み0になる外側は e = FadeOutRatio * asin(reach/r) の曲線(r = reach / sin(e/FadeOutRatio))。
void SteerSlowAssist::DrawDebugOverlay(int slot, const Assist::DebugOverlayOptions& opt)
{
	if (slot < 0 || slot >= Assist::kSlotCount) return;
	const Debug& d = m_debug[slot];
	if (!d.ran) return;
	using namespace DebugDraw3D;
	const Color white(0.95f, 0.95f, 0.95f, 0.95f), cyan(0.35f, 0.85f, 1.0f, 0.95f), yellow(1.0f, 0.9f, 0.25f, 0.95f);
	const Color orange(1.0f, 0.55f, 0.15f, 0.95f), green(0.3f, 1.0f, 0.4f, 0.95f), red(1.0f, 0.3f, 0.3f, 0.9f);
	const Color grey(0.75f, 0.75f, 0.75f, 0.7f), violet(0.75f, 0.5f, 1.0f, 0.9f), blue(0.45f, 0.65f, 1.0f, 0.9f);
	const float floorY = 0.04f;
	const Vector3 carP = d.carPos;
	const Vector3 carFloor(carP.x, floorY, carP.z);
	const int reasonIdx = std::max(0, std::min(static_cast<int>(kReasonCount) - 1, d.reason));

	// 止まっている(効かない)とき: 理由だけ出す。ボールへの線は薄く。
	if (d.reason != kOk) {
		if (opt.lines && m_ovDirs && d.ballValid) Line(carP, d.ballPos, grey, 1.0f);
		if (opt.numbers) TextF(carP + Vector3(0.0f, 1.3f, 0.0f), orange, Vector2(14.0f, -40.0f), "STEER ASSIST OFF\nreason: %s", kReasonNames[reasonIdx]);
		return;
	}

	const Vector3 refDir = d.refDir;
	const Vector3 right(refDir.z, 0.0f, -refDir.x);
	const float aRef = std::atan2(refDir.x, refDir.z);			// yaw of the reference direction (0 = +z, + toward +x = right)
	const Vector3 P = d.predPos;
	const float theta = d.thetaDeg * kDegToRad;
	const float ratio = std::max(m_fadeOutRatio, 1.01f);
	const float maxAng = m_maxAngleDeg * kDegToRad;
	auto dirAt = [](float a) { return Vector3(std::sin(a), 0.0f, std::cos(a)); };

	if (opt.lines) {
		// 向きと線
		if (m_ovDirs) {
			Line(carP, carP + refDir * std::min(m_farStart, 25.0f), cyan, 2.0f);			// 判定に使った基準の向き
			const Vector3 velH(d.carVel.x, 0.0f, d.carVel.z);
			const float sp = velH.Length();
			if (sp > 0.5f) Line(carP, carP + velH / sp * std::min(sp, 25.0f), yellow, 2.0f);	// 速度の向き(長さ=速さ[m])
			if (d.ballValid) Line(carP, d.ballPos, grey, 1.0f);							// ボールの今の位置へ
		}
		// 予測したボール位置
		if (m_ovPred) {
			Line(carP, P, orange, 2.0f);
			const Vector3 pf(P.x, floorY, P.z);
			FloorCircle(pf, d.ballRadius, orange, 2.0f, true, 32);
			Line(pf, P, orange, 1.5f);
			Dot(P, 5.0f, orange);
			if (d.ballValid) FloorCircle(Vector3(d.ballPos.x, floorY, d.ballPos.z), d.ballRadius, grey, 1.0f, false, 24);	// ボールの今の位置(影)
		}
		// 当たれる許容角の帯(重み1)
		if (m_ovStrip && d.reach > 0.0f) {
			const Vector3 a0 = carFloor - right * d.reach, a1 = carFloor + right * d.reach;
			const Vector3 far0 = a0 + refDir * m_farStart, far1 = a1 + refDir * m_farStart;
			const Vector3 quad[4] = { a0, a1, far1, far0 };
			FilledPolygon(quad, 4, Color(0.3f, 1.0f, 0.4f, 0.14f));
			Polyline(quad, 4, Color(0.3f, 1.0f, 0.4f, 0.8f), 1.5f, true);
		}
		// 重みが0になる外側の曲線(角度の重み。左右)
		if (m_ovOuter && d.reach > 0.0f) {
			const float eStart = ratio * std::asin(std::min(0.95f, d.reach / std::max(m_farStart, d.reach * 1.05f)));
			if (eStart < maxAng) {
				const int n = 40;
				Vector3 pts[n + 1];
				for (int side = -1; side <= 1; side += 2) {
					for (int i = 0; i <= n; ++i) {
						const float e = eStart + (maxAng - eStart) * static_cast<float>(i) / static_cast<float>(n);
						const float s = std::sin(e / ratio);
						const float r = std::min(200.0f, d.reach / std::max(s, 1.0e-3f));
						pts[i] = carFloor + dirAt(aRef + static_cast<float>(side) * e) * r;
					}
					Polyline(pts, n + 1, red, 1.5f, false);
				}
			}
		}
		// 距離の窓(遠い側 FarStart/FarFull、近い側 NearStart/NearEnd)と最大角の線
		if (m_ovArcs) {
			FloorArc(carFloor, m_farStart, aRef - maxAng, aRef + maxAng, Color(0.45f, 0.65f, 1.0f, 0.55f), 1.5f, 40);
			FloorArc(carFloor, m_farFull, aRef - maxAng, aRef + maxAng, blue, 1.5f, 40);
			FloorArc(carFloor, m_nearStart, aRef - maxAng, aRef + maxAng, violet, 1.5f, 24);
			FloorArc(carFloor, m_nearEnd, aRef - maxAng, aRef + maxAng, red, 1.5f, 24);
		}
		if (m_ovRays) {
			Line(carFloor, carFloor + dirAt(aRef - maxAng) * m_farStart, violet, 1.0f);
			Line(carFloor, carFloor + dirAt(aRef + maxAng) * m_farStart, violet, 1.0f);
		}
		// ボールの距離での許容角の弧: 緑=重み1(±hit)、赤=重み0(±hit x FadeOutRatio)
		if (m_ovHitArc) {
			FloorArc(carFloor, d.dist, aRef - theta, aRef + theta, green, 4.0f, 16);
			FloorArc(carFloor, d.dist, aRef - std::min(theta * ratio, 3.0f), aRef + std::min(theta * ratio, 3.0f), red, 2.0f, 32);
			Line(carFloor, Vector3(P.x, floorY, P.z), white, 1.0f);							// 床の上でのボールへの向き(e の端)
		}
	}

	if (opt.numbers) {
		// 距離の窓のラベル(基準の向きの先)
		if (m_ovArcs) {
			TextF(carFloor + refDir * m_farStart, blue, Vector2(6.0f, -8.0f), "far %.0fm w=0", m_farStart);
			TextF(carFloor + refDir * m_farFull, blue, Vector2(6.0f, -8.0f), "far %.0fm w=1", m_farFull);
			TextF(carFloor + refDir * m_nearStart, violet, Vector2(6.0f, -8.0f), "near %.1fm w=1", m_nearStart);
			TextF(carFloor + refDir * m_nearEnd, red, Vector2(6.0f, -8.0f), "near %.1fm w=0", m_nearEnd);
		}
		if (m_ovRays) {
			TextF(carFloor + dirAt(aRef + maxAng) * m_farStart, violet, Vector2(6.0f, -8.0f), "max %.0f deg", m_maxAngleDeg);
		}
		// ボール(予測位置)の横: 角度のずれ・許容角・距離
		TextF(P, white, Vector2(16.0f, -52.0f), "e %+.1f  hit %.1f deg\nd %.1f m  lead %.2f s\nball y %.2f m", d.eDeg, d.thetaDeg, d.dist, d.lead, d.predY);
		// 車の上: 重み・効き・k・ステアの前後
		TextF(carP + Vector3(0.0f, 1.3f, 0.0f), (d.gain > 0.05f) ? green : white, Vector2(-120.0f, -118.0f),
			"STEER ASSIST  gain %.2f (target %.2f)\nk %.2f  (away %.2f / toward %.2f)\nsteer %+.2f -> %+.2f\nw ang %.2f dist %.2f high %.2f esc %.2f\n  closing %.2f speed %.2f hold %.2fs",
			d.gain, d.target, d.k, d.kAway, d.kToward, d.steerIn, d.steerOut,
			d.wAngle * d.wMax, d.wFar * d.wNear, d.wHeight, d.wEscape, d.wClose, d.wSpeed, d.awayHold);
	}
}
#endif

void SteerSlowAssist::ResetState()
{
	for (int i = 0; i < Assist::kSlotCount; ++i) {
		m_state[i] = State();
		m_debug[i] = Debug();
	}
}

void SteerSlowAssist::AppendRpcState(std::string& out) const
{
	char buf[640];
	for (int slot = 0; slot < Assist::kSlotCount; ++slot) {
		const Debug& d = m_debug[slot];
		std::snprintf(buf, sizeof(buf),
			" assist_steerslow_run%d=%d assist_steerslow_reason%d=%d assist_steerslow_e%d=%.3f assist_steerslow_theta%d=%.3f"
			" assist_steerslow_dist%d=%.3f assist_steerslow_py%d=%.3f assist_steerslow_wbase%d=%.4f assist_steerslow_wesc%d=%.4f"
			" assist_steerslow_gain%d=%.4f assist_steerslow_away%d=%.3f assist_steerslow_k%d=%.4f assist_steerslow_hold%d=%.3f"
			" assist_steerslow_sin%d=%.4f assist_steerslow_sout%d=%.4f",
			slot, d.ran ? 1 : 0, slot, d.reason, slot, d.eDeg, slot, d.thetaDeg,
			slot, d.dist, slot, d.predY, slot, d.wBase, slot, d.wEscape,
			slot, d.gain, slot, d.away, slot, d.k, slot, d.awayHold,
			slot, d.steerIn, slot, d.steerOut);
		out += buf;
	}
}
