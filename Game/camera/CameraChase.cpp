#include "CameraChase.h"
#include "../system/TuningStore.h"
#include "CameraSettings.h"
#include <cmath>
#include <algorithm>

void CameraChase::DrawTuningUI()
{
	// NOTE: 現在値を毎回ゲッターから読み、変更があればそのままセッターへ書き戻す
	// (ArenaScene::init()で設定した値を反映しつつ、上書きもできる状態を保つ)。
	// Tune::SliderFloatは、保存済みの値を読み込む(Applyモード)ときも「変更あり」を返すので、
	// 起動時の読み込みでも同じセッターが呼ばれる。
	// NOTE(変更): 本家RLのカメラ設定に合わせた値の置き場。キーを「RL設定/...」にして、以前の
	// (別の既定値のときに保存された)Camera.iniのキーは読み込まれないようにしてある。
	// ボールカム・空中・壁の挙動の値は確定済み(CameraChase.cppのk定数)なので、ここには出さない。
	if (Tune::TreeNode("RL設定")) {
		float camDistance = GetDistance();
		if (Tune::SliderFloat("Distance", &camDistance, 0.5f, 6.0f)) { SetDistance(camDistance); CameraSettings::NoteChanged(CameraSettings::Field::Distance, camDistance); }
		float camHeight = GetHeight();
		if (Tune::SliderFloat("Height", &camHeight, 0.0f, 3.0f)) { SetHeight(camHeight); CameraSettings::NoteChanged(CameraSettings::Field::Height, camHeight); }
		float camFov = GetFov();
		if (Tune::SliderFloat("FOV", &camFov, 60.0f, 140.0f)) { SetFovDegrees(camFov); CameraSettings::NoteChanged(CameraSettings::Field::Fov, camFov); }
		float camAngle = GetPitchAngleDegrees();
		if (Tune::SliderFloat("Angle", &camAngle, -30.0f, 30.0f)) { SetPitchAngleDegrees(camAngle); CameraSettings::NoteChanged(CameraSettings::Field::Angle, camAngle); }
		float camStiffness = GetStiffness();
		if (Tune::SliderFloat("Stiffness", &camStiffness, 0.0f, 1.0f)) { SetStiffness(camStiffness); CameraSettings::NoteChanged(CameraSettings::Field::Stiffness, camStiffness); }
		float camSwivel = GetSwivel();
		if (Tune::SliderFloat("Swivel", &camSwivel, 0.5f, 10.0f)) { SetSwivel(camSwivel); CameraSettings::NoteChanged(CameraSettings::Field::Swivel, camSwivel); }
		float camTransitionSpeed = GetTransitionSpeed();
		if (Tune::SliderFloat("TransitionSpeed", &camTransitionSpeed, 0.5f, 20.0f)) SetTransitionSpeed(camTransitionSpeed);
		float camTransitionSeconds = GetTransitionSecondsAt1();
		if (Tune::SliderFloat("TransitionSecondsAt1", &camTransitionSeconds, 0.05f, 2.0f)) SetTransitionSecondsAt1(camTransitionSeconds);
		Tune::TreePop();
	}
	// ドリフト中のCarCam(SetTargetDrift参照)。自作の調整項目(本家の値ではない)なので保存する。
	if (Tune::TreeNode("ドリフト中のカメラ")) {
		float driftViewBoost = GetDriftViewRateBoost();
		if (Tune::SliderFloat("ViewRateBoost(1/s。0=従来。大きいほど、ドリフト中に車が横向きに見えにくい)", &driftViewBoost, 0.0f, 80.0f)) SetDriftViewRateBoost(driftViewBoost);
		float driftBasisBoost = GetDriftBasisRateBoost();
		if (Tune::SliderFloat("BasisRateBoost(1/s。ドリフト中だけ姿勢基準の追従も速くする。0=なし)", &driftBasisBoost, 0.0f, 30.0f)) SetDriftBasisRateBoost(driftBasisBoost);
		float turnBoost = GetTurnRateBoost();
		if (Tune::SliderFloat("TurnRateBoost(1/s。ドリフトしていない急旋回でも、床の上でヨー角速度が大きいとき視線と姿勢基準の追従を速くする。0=なし)", &turnBoost, 0.0f, 40.0f)) SetTurnRateBoost(turnBoost);
		Tune::TreePop();
	}
	// ボールカム(型6)の調整項目(m_ballHoldMinHeightのコメント参照)。自作の調整値なので保存する。
	if (Tune::TreeNode("ボールカム(型6)")) {
		float holdMin = GetBallHoldMinHeight();
		if (Tune::SliderFloat("HoldMinHeight(m。車の中心からボールの中心までの相対高さが、この値の0.2m手前から向きの保持が効き始め、この値で全開。地上のボール(約0.64m)では保持せず追う。屋根の上は約1.2m。0=従来)", &holdMin, 0.0f, 2.0f)) SetBallHoldMinHeight(holdMin);
		float deadZone = GetBallHeadingDeadZoneDeg();
		if (Tune::SliderFloat("HeadingDeadZone(度。ボールの向きとの差がこの角以内なら向きを動かさない。0=オフ)", &deadZone, 0.0f, 30.0f)) SetBallHeadingDeadZoneDeg(deadZone);
		float headingGain = GetBallHeadingGain();
		if (Tune::SliderFloat("HeadingGain(1/s。向きの追従の強さ。不感帯を超えたときの追従の速さにもなる)", &headingGain, 2.0f, 40.0f)) SetBallHeadingGain(headingGain);
		float viewLag = GetBallViewLag();
		if (Tune::SliderFloat("ViewLag(視線の遅れの量。0=視線が毎フレームのボールに合う=リアルタイム、1=従来の平滑化した視線。位置はどちらもなめらか。酔うときは大きくする)", &viewLag, 0.0f, 1.0f)) SetBallViewLag(viewLag);
		Tune::SliderFloat("OutsideMargin(m。壁・天井の外へカメラを出してよい距離。0=出さない=内側に保つ。本家は壁の外へ出る。実機で2.5に決定。ガラスを片面描画にする設定とセット)", &m_ballCamOutsideMargin, 0.0f, 6.0f);
		Tune::TreePop();
	}
}

void CameraChase::ToggleMode()
{
	const Mode next = (m_mode == Mode::CarCam) ? Mode::BallCam : Mode::CarCam;
	if (!m_hasTarget) {
		SetMode(next);	// 車の位置がまだ無い(回す中心が無い)ので、従来の直線補間
		return;
	}
	// 車を中心に回す切り替え: 今の実際のカメラを、車の中心から見た相対位置と視線の向きで覚える(Update の m_swActive で補間する)。
	m_swFromOffset = m_position - m_targetPosition;
	const Vector3 view = m_lookat - m_position;
	const float viewLen = view.Length();
	m_swFromViewDir = (viewLen > 1e-4f) ? (view / viewLen) : m_viewDirection;
	m_swFromViewDist = (viewLen > 1e-4f) ? viewLen : m_viewDistance;
	m_swFromUp = m_camUp;
	m_swExtraOutside = (m_mode == Mode::BallCam || next == Mode::BallCam) ? std::max(0.0f, m_ballCamOutsideMargin) : 0.0f;

	m_mode = next;
	m_ballOrbitValid = false;	// SetMode と同じ: ボールカムの向きの平滑化を今の向きから始める
	m_ballOrbitHeadingValid = false;
	m_ballOrbitCarValid = false;
	m_modeBlendT = 1.0f;		// 従来の直線補間が途中なら止める(ここからは回す切り替えが今の実際のカメラから続ける)
	m_swActive = true;
	m_swElapsed = 0.0f;
	m_swHavePrev = false;
	m_swSnapCarCam = (next == Mode::CarCam);
	m_swSpringPosition = m_position;
}

void CameraChase::SetMode(Mode mode)
{
	m_swActive = false;		// 車を中心に回す切り替えの途中なら止める(観戦・リプレイは従来の直線補間)
	m_swSnapCarCam = false;
	if (mode == m_mode) {
		return;
	}
	m_mode = mode;
	m_ballOrbitValid = false;	// ボールカムへ切り替えるたびに、向きの平滑化を現在の向きから始める
	m_ballOrbitHeadingValid = false;
	m_ballOrbitCarValid = false;

	// NOTE: ブレンド開始点として、カメラの現在の実際の位置/注視点(新モードの目標値
	// ではなく)を記録しておく。これにより、瞬間移動するのではなく、Update()が
	// カメラが実際にあった場所から滑らかに補間して離れていけるようになる。
	m_blendFromPosition = m_position;
	m_blendFromLookat = m_lookat;
	m_modeBlendT = 0.0f;
}

void CameraChase::ApplyManualLook(float yawDelta, float pitchDelta)
{
	m_manualYawOffset += yawDelta;
	m_manualPitchOffsetDegrees = std::clamp(
		m_manualPitchOffsetDegrees + DirectX::XMConvertToDegrees(pitchDelta),
		-m_manualPitchLimitDegrees, m_manualPitchLimitDegrees);
}

void CameraChase::ComputeCarCamDesired(Vector3& outPosition, Vector3& outLookat, Vector3& outUp) const
{
	// 本家RLのカメラに合わせた組み立て。基準点は車の当たり判定(剛体)の中心。カメラは、その点から
	// 車の姿勢基準で見た「後ろ」(車の前方軸の逆)へDistance、車の上方向へHeightの位置に置き、
	// 車の前方軸をカメラの右軸まわりにAngleだけ傾けた向きを見る(壁・天井でもこの組み立て)。
	// 本家のカメラは壁・天井でもロールしない(画面の上はワールドの上)ので、カメラの上方向はここでは決めず、
	// Update()のApplyNoRollView()が、この視線方向から求める(真上付近の向きの決め方もそちら)。
	// 視線は車の前方軸と上方向だけから作るので、壁を垂直に登っても仰角を制限する必要はない。
	// 姿勢基準(m_targetForward/Up)は、Update()で平滑化済みで、空中では地上のカメラ角度(ヨーのみ・
	// ワールドUp基準)へ向かう(UpdateAirReturnBasis参照)。
	Vector3 baseForward;
	Vector3 baseUp;
	if (m_hasTargetOrientationBasis) {
		baseForward = m_targetForward;
		baseUp = m_targetUp;
	} else {
		const Matrix4x4 yawRot = Matrix4x4::CreateRotationY(m_targetYaw);
		baseForward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), yawRot);
		baseUp = Vector3(0.0f, 1.0f, 0.0f);
	}

	// 手動見回し(Swivel。2026-12-02、案D。実機で採用): ここでは見回し0の組み立てをして、下の ApplyScreenLook で画面の右・上へ回す
	// (見回しが正確に0なら何もしない=見回しの無いカメラは以前と同じ計算)。以前は、ヨーを車の上方向まわりに、ピッチを車の前方向と上方向の面の中で
	// 回していたので、壁・天井では画面の右ではなく「車から見た右」に動いた(docs/handoff/04_カメラ.md の9章)。
	// 回転0の四元数を通すのは、見回しを入れる前の計算(回転の角度が0のとき)とまったく同じ値にするため。
	const Quaternion manualYawRot = Quaternion::CreateFromAxisAngle(baseUp, 0.0f);
	const Vector3 orbitForward = Vector3::Transform(baseForward, manualYawRot);

	// 空中でも高さは変えない(本家どおり)。
	// (観戦のボール単独カメラの距離・高さ・角度の上書きは、2026-12-15 に観戦の作り直しで削除した)
	const float distance = m_distance;
	const float height = m_height;
	const float angleDeg = m_pitchAngleDegrees;
	outPosition = m_targetPosition + baseUp * height - orbitForward * distance;
	const Vector3 idealPosition = outPosition;	// 押し戻す前の位置(見回しで増えた押し戻しを求めるのに使う)
	ClampToArenaBounds(outPosition);

	Vector3 upPerp = baseUp - orbitForward * baseUp.Dot(orbitForward);
	if (upPerp.LengthSquared() < 1e-6f) {
		upPerp = baseUp;
	}
	upPerp.Normalize();
	const float pitchRad = DirectX::XMConvertToRadians(angleDeg);
	Vector3 viewDirection = orbitForward * std::cos(pitchRad) + upPerp * std::sin(pitchRad);

	m_lookDbgAxisWeight = 0.0f;
	m_lookDbgExtraPush = 0.0f;
	m_lookDbgReaimDeg = 0.0f;
	if (m_manualYawOffset != 0.0f || m_manualPitchOffsetDegrees != 0.0f) {
		ApplyScreenLook(idealPosition, outPosition, viewDirection);
	}

	constexpr float kLookatDistance = 10.0f;
	outLookat = outPosition + viewDirection * kLookatDistance;
	outUp = Vector3(0.0f, 1.0f, 0.0f);	// 実際の上方向はApplyNoRollView()が視線から決める
}

void CameraChase::ApplyScreenLook(const Vector3& idealPosition, Vector3& ioPosition, Vector3& ioView) const
{
	// 新しい見回し(案D。2026-12-02)。カメラは壁・天井でもロールしない(画面の右は常に水平)ので、
	// 横: ワールドの上方向まわり(視線が水平に近いとき)と、ロールなしのカメラの画面の上方向まわり(視線が急なとき)を、視線の仰角でなめらかに混ぜた軸で、
	//     腕(車の中心→カメラ)と視線を回す。2つの軸はどちらも「視線と画面の上」の面にあるので、どの重みでも視線は画面の右へ真っすぐ動く。
	//     視線がほぼ真上(壁を登るとき)にワールドの上方向まわりだけで回すと、画像がその場で回るだけで視線がほとんど動かないため、画面の上方向へ寄せる。
	// 縦: 視線の仰角に足す(=カメラの水平な右方向まわり)。±kLookMaxElevationDeg で止め、真上・真下を越えて向きが反転しないようにする。カメラの位置は動かさない(従来と同じ)。
	// 押し戻し: 回した腕の先を従来と同じ ClampToArenaBounds で押し戻し、見回しで増えた押し戻しの分だけ、視線を車の側へ回す
	//     (壁を横向きに走りながら壁から離れる側を見ると、腕が壁の裏へ出る。押し戻しだけだと車が画面の端へずれる)。
	const Vector3 worldUp(0.0f, 1.0f, 0.0f);
	Vector3 v0 = ioView;
	if (v0.LengthSquared() < 1e-8f) {
		return;
	}
	v0.Normalize();
	// 視線の水平の向き。視線がほぼ真上・真下で水平成分が無いときは、ApplyNoRollView が使っている水平の向き、それも無ければ壁へ向かう向き、それも無ければ+Z。
	auto horizontalOf = [&](const Vector3& v) {
		Vector3 h(v.x, 0.0f, v.z);
		if (h.LengthSquared() > 1e-8f) {
			h.Normalize();
			return h;
		}
		if (m_carCamHeadingValid) {
			return m_carCamHeading;
		}
		h = Vector3(-m_targetUp.x, 0.0f, -m_targetUp.z);
		if (h.LengthSquared() < 1e-6f) {
			return Vector3(0.0f, 0.0f, 1.0f);
		}
		h.Normalize();
		return h;
	};
	const float el0 = std::asin(std::clamp(v0.y, -1.0f, 1.0f));
	const Vector3 h0 = horizontalOf(v0);
	const Vector3 screenUp = worldUp * std::cos(el0) - h0 * std::sin(el0);	// ロールなしのカメラの画面の上方向
	const float absElevDeg = std::fabs(DirectX::XMConvertToDegrees(el0));
	const float u = std::clamp((absElevDeg - kLookAxisBlendStartDeg) / (kLookAxisBlendEndDeg - kLookAxisBlendStartDeg), 0.0f, 1.0f);
	const float w = u * u * (3.0f - 2.0f * u);	// smoothstep
	Vector3 axis = worldUp * (1.0f - w) + screenUp * w;	// 2つの内積は cos(el0)≧0 なので、和は0にならない
	axis.Normalize();
	const Quaternion yawRot = Quaternion::CreateFromAxisAngle(axis, m_manualYawOffset);
	const Vector3 v1 = Vector3::Transform(v0, yawRot);
	const Vector3 arm1 = Vector3::Transform(idealPosition - m_targetPosition, yawRot);

	const float maxElevation = DirectX::XMConvertToRadians(kLookMaxElevationDeg);
	const float el1 = std::clamp(std::asin(std::clamp(v1.y, -1.0f, 1.0f)) + DirectX::XMConvertToRadians(m_manualPitchOffsetDegrees), -maxElevation, maxElevation);
	const Vector3 h1 = horizontalOf(v1);
	Vector3 view = h1 * std::cos(el1) + worldUp * std::sin(el1);

	const Vector3 lookIdeal = m_targetPosition + arm1;
	Vector3 lookPosition = lookIdeal;
	ClampToArenaBounds(lookPosition);
	// 見回しで増えた押し戻し = 回した腕の押し戻し − 見回し0の押し戻しを腕と一緒に回したもの(見回し→0で0へ連続に近づく)。
	const Vector3 extraPush = (lookPosition - lookIdeal) - Vector3::Transform(ioPosition - idealPosition, yawRot);
	float reaimDegrees = 0.0f;
	if (extraPush.LengthSquared() > 1e-10f) {
		// 増えた押し戻しが無かったときの位置から見た車の向き → 実際の位置から見た車の向き、の回転を視線にも掛ける(車が画面の同じあたりに残る)。
		Vector3 fromDir = m_targetPosition - (lookPosition - extraPush);
		Vector3 toDir = m_targetPosition - lookPosition;
		if (fromDir.LengthSquared() > 1e-6f && toDir.LengthSquared() > 1e-6f) {
			fromDir.Normalize();
			toDir.Normalize();
			Vector3 rotAxis = fromDir.Cross(toDir);
			const float s = rotAxis.Length();
			if (s > 1e-6f) {
				rotAxis /= s;
				const float angle = std::atan2(s, fromDir.Dot(toDir));
				view = Vector3::Transform(view, Quaternion::CreateFromAxisAngle(rotAxis, angle));
				reaimDegrees = DirectX::XMConvertToDegrees(angle);
			}
		}
	}
	view.Normalize();
	ioPosition = lookPosition;
	ioView = view;
	m_lookDbgAxisWeight = w;
	m_lookDbgExtraPush = extraPush.Length();
	m_lookDbgReaimDeg = reaimDegrees;
}

namespace {
	// 姿勢基準(前方向と上方向)からフレーム全体の回転を作る/戻す(行ベクトル規約: 行=右・上・前)。
	Quaternion QuatFromBasis(const Vector3& forward, const Vector3& up)
	{
		Vector3 f = forward; if (f.LengthSquared() < 1e-8f) f = Vector3(0.0f, 0.0f, 1.0f); f.Normalize();
		Vector3 right = up.Cross(f);
		if (right.LengthSquared() < 1e-8f) right = Vector3(1.0f, 0.0f, 0.0f);
		right.Normalize();
		const Vector3 u = f.Cross(right);
		Matrix4x4 m = Matrix4x4::Identity;
		m._11 = right.x; m._12 = right.y; m._13 = right.z;
		m._21 = u.x;     m._22 = u.y;     m._23 = u.z;
		m._31 = f.x;     m._32 = f.y;     m._33 = f.z;
		Quaternion q = Quaternion::CreateFromRotationMatrix(m);
		q.Normalize();
		return q;
	}
}

bool CameraChase::UpdateAirReturnBasis(float deltaSeconds)
{
	const bool airborne = m_isAirborne;
	if (!m_airReturnActive) {
		if (!(airborne && !m_airPrevAirborne)) {
			m_airPrevAirborne = airborne;
			return false;
		}
		// 面を離れた瞬間: 今の(平滑化済みの)基準を保存し、そこから地上の基準を作る。
		// 地上の基準の前方向は、面の前方向の水平成分(壁を登る車のように垂直に近いときは、壁へ向かう向き=面の上方向の水平成分の逆)。
		// 天井なら前方向は変わらず上方向だけ反転するので、車の前方向の軸まわりに回る(下へ潜り込まない)。
		const Vector3 hF(m_targetForward.x, 0.0f, m_targetForward.z);
		const Vector3 hU(m_targetUp.x, 0.0f, m_targetUp.z);
		const float a = hF.Length();
		Vector3 fw = hF * a - hU * (1.0f - a);
		if (fw.LengthSquared() < 1e-6f) {
			const Matrix4x4 yawRot = Matrix4x4::CreateRotationY(m_targetYaw);
			fw = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), yawRot);
		}
		fw.Normalize();
		m_airQs = QuatFromBasis(m_targetForward, m_targetUp);
		m_airQw = QuatFromBasis(fw, Vector3(0.0f, 1.0f, 0.0f));
		if (m_airQs.Dot(m_airQw) < 0.0f) {
			m_airQw = Quaternion(-m_airQw.x, -m_airQw.y, -m_airQw.z, -m_airQw.w);	// 最短経路側
		}
		m_airT = 0.0f;
		m_airReturnActive = true;
	}
	m_airPrevAirborne = airborne;

	// 戻し具合 w(0=離れた面の基準、1=地上の基準)。時間は1次遅れ(時定数kAirReturnTau)。離れた瞬間から進める。
	const float tau = std::max(kAirReturnTau, 0.01f);
	m_airT += deltaSeconds;
	const float w = 1.0f - std::exp(-m_airT / tau);
	if (!airborne && w >= 0.98f) {
		m_airReturnActive = false;	// 戻り終わって着地済み: 車の実際の基準へ引き継ぐ(従来の平滑化)
		return false;
	}

	const Quaternion target = Quaternion::Slerp(m_airQs, m_airQw, w);
	const Quaternion cur = QuatFromBasis(m_targetForward, m_targetUp);
	const float t = 1.0f - std::exp(-kBasisSmoothingRate * deltaSeconds);
	const float maxAngle = kMaxBasisRotationSpeed * deltaSeconds;
	const float d = std::min(1.0f, std::fabs(cur.Dot(target)));
	const float angle = 2.0f * std::acos(d);
	float fraction = t;
	if (angle * fraction > maxAngle && angle > 1e-6f) fraction = maxAngle / angle;
	const Quaternion next = Quaternion::Slerp(cur, target, fraction);
	m_targetForward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), next);
	m_targetUp = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), next);
	m_targetForward.Normalize();
	m_targetUp.Normalize();
	return true;
}

void CameraChase::ApplyNoRollView(const Vector3& dir, float deltaSeconds, Vector3& outDir, Vector3& outUp)
{
	const Vector3 worldUp(0.0f, 1.0f, 0.0f);
	Vector3 d = dir;
	if (d.LengthSquared() < 1e-8f) d = Vector3(0.0f, 0.0f, 1.0f); else d.Normalize();
	const float elevation = std::asin(std::clamp(d.y, -1.0f, 1.0f));
	const float horizontalLength = std::sqrt(d.x * d.x + d.z * d.z);

	if (!m_carCamHeadingValid) {
		// 初回: 視線の水平成分があればそれ、無ければ壁へ向かう向き(車の上方向の水平成分の逆)、それも無ければ+Z。
		Vector3 h(d.x, 0.0f, d.z);
		if (horizontalLength <= kNoRollHeadingMinHorizontal) {
			h = Vector3(-m_targetUp.x, 0.0f, -m_targetUp.z);
		}
		if (h.LengthSquared() < 1e-6f) h = Vector3(0.0f, 0.0f, 1.0f);
		h.Normalize();
		m_carCamHeading = h;
		m_carCamHeadingValid = true;
	} else if (horizontalLength > kNoRollHeadingMinHorizontal) {
		// 目標の向きへ、最大回転速度で回る。視線が真上に近い間(水平成分が小さい間)は、向きが不安定なので回る量も小さくする。
		const float weight = std::clamp((horizontalLength - kNoRollHeadingMinHorizontal)
			/ (kNoRollHeadingFullHorizontal - kNoRollHeadingMinHorizontal), 0.0f, 1.0f);
		const float current = std::atan2(m_carCamHeading.x, m_carCamHeading.z);
		const float target = std::atan2(d.x, d.z);
		constexpr float kPi = 3.14159265f;
		float diff = target - current;
		while (diff > kPi) diff -= 2.0f * kPi;
		while (diff <= -kPi) diff += 2.0f * kPi;
		const float maxStep = kCarCamMaxHeadingRate * deltaSeconds * weight;
		diff = std::clamp(diff, -maxStep, maxStep);
		const float next = current + diff;
		m_carCamHeading = Vector3(std::sin(next), 0.0f, std::cos(next));
	}

	const float maxElevation = DirectX::XMConvertToRadians(kNoRollMaxElevationDegrees);
	const float phi = std::clamp(elevation, -maxElevation, maxElevation);
	outDir = m_carCamHeading * std::cos(phi) + worldUp * std::sin(phi);
	outUp = worldUp * std::cos(phi) - m_carCamHeading * std::sin(phi);
}

void CameraChase::UpdateBallCamHeading()
{
	if (!m_hasBall) {
		return;
	}
	Vector3 horizontal(m_ballPosition.x - m_targetPosition.x, 0.0f, m_ballPosition.z - m_targetPosition.z);
	const float length = horizontal.Length();
	if (length <= kBallCamHeadingMinDistance) {
		return;	// ボールがほぼ真上/真下: 水平の向きが定まらないので直前の向きを保つ
	}
	horizontal /= length;
	// 水平距離が小さい間は新しい向きの重みを下げて、真上付近でのボールの小さな動きで向きが振られないようにする。
	const float weight = std::clamp((length - kBallCamHeadingMinDistance) / (kBallCamHeadingFullDistance - kBallCamHeadingMinDistance), 0.0f, 1.0f);
	Vector3 blended = Vector3::Lerp(m_ballCamHeading, horizontal, weight);
	if (blended.LengthSquared() > 1e-6f) {
		blended.Normalize();
		m_ballCamHeading = blended;
	} else {
		m_ballCamHeading = horizontal;
	}
}

namespace {
	// ボールカム(型6)の確定値。決め方と計測は docs/experiments/camera/ballcam_investigation.md。
	// 向きと仰角の追従(UpdateBallOrbitAngles): 目標までの角度dに比例した速度(gain×d)を、最大速度でtanhによりなめらかに頭打ちしたものを
	// 「目標の角速度」とし、実際の角速度をkAccelRateで追わせる(2次追従)。打ち切りだと角速度が1フレームで0→上限→0になり、角加速度が
	// 400〜650rad/s²のスパイクになって「急にボールの方を向く」と感じられたため(第4版で測定)。
	constexpr float kFollowRate = 12.0f;		// 仰角の追従の強さ(1/s)
	constexpr float kMaxRate = 7.0f;			// 仰角の最大回転速度(rad/s)
	constexpr float kHeadingGain = 12.0f;		// 水平の向きの追従の強さ(1/s)
	constexpr float kHeadingRate = 12.0f;		// 水平の向きの最大回転速度(rad/s)。ボールが車の真上を越えて反対側へ反転する速さ(約0.26秒で180度)
	constexpr float kAccelRate = 30.0f;			// 角速度が目標の角速度へ追いつく速さ(1/s)
	constexpr float kMaxPitchDeg = 89.0f;		// 見上げの上限(度)
	constexpr float kMinPitchDeg = -89.0f;		// 見下ろしの上限(度)。ボールが車より下のときは見下ろす(2026-12-02、実機で採用。以前は -10 度で、下向きの目標が無かった)
	// 下向きの腕を球面へ移す仰角の範囲(度。この間で smoothstep)。始まりを0より少し下にするのは、上のボールから戻るときの
	// 仰角の追従の小さな行き過ぎ(計測で最大約0.4度)で、床の上の腕が変わらないように。
	constexpr float kDownArmBlendStartDeg = 2.0f;
	constexpr float kDownArmBlendEndDeg = 10.0f;
	// 見上げ/下降の判定: 車の中心からの相対高さに不感帯を設け、超えた分だけで仰角を測る(屋根に乗ったボール=約1.5m上では見上げない)。
	constexpr float kDropDeadband = 1.8f;
	// 見下ろしの判定の不感帯(m)。ボールの中心が車の中心よりこの値以上下なら、超えた分で下向きの仰角にする。実機で0に決めた(2026-12-02。保存しない)。
	// 床の上では、ボールの中心(0.93m以上)が車の中心(約0.29m)より必ず上なので、ふだんの床のプレーでは働かない。
	constexpr float kDownDeadband = 0.0f;
	constexpr float kElevMinDist = 1.0f;		// 仰角を測るときの水平距離の下限(m)。真上付近で仰角が急に90度へ跳ばないように。
	// ドリブル域(車の中心からボールまでの水平距離がkHoldDist以下、かつ高さがkHoldHeight以下): 水平の向きを保持する(境界の1.5倍までなめらかに弱める)。
	constexpr float kHoldDist = 1.5f;
	constexpr float kHoldHeight = 2.5f;
	constexpr float kHoldMinRamp = 0.2f;	// 保持の高さの下限(m_ballHoldMinHeight)の手前で、重みが0から1へ立ち上がる幅(m)
	// カメラの腕: 水平方向の後ろの距離はDistanceのまま保ち(kHorizontalKeep=1)、高さは球面と同じ下がり方(kDropGain=1)。
	constexpr float kHorizontalKeep = 1.0f;
	constexpr float kDropGain = 1.0f;
	constexpr float kGroundClearance = 0.3f;	// カメラの最低の高さ(m)。足りない分は腕の高さを上げる(水平方向は寄らない)。
	// 視線の仰角: 腕の仰角から、カメラ→ボールの仰角へ(腕の仰角がkViewRampStartDeg〜kViewRampEndDegの間でなめらかに)寄せ、kPitchGainを掛ける。
	// ボールが低く近いときは車→ボールの軸(車が画面の縦63%付近に残る)、高いときはカメラ→ボールの仰角(本家の高いボールのコマ)。
	constexpr float kViewToBall = 1.0f;
	constexpr float kViewRampStartDeg = 15.0f;
	constexpr float kViewRampEndDeg = 45.0f;
	constexpr float kPitchGain = 0.9f;
	// 回り込み止め(壁・天井でカメラをアリーナの内側に置く。本家の壁の映像との比較は未実施): 理想の腕のままでは外へ出るとき、腕を車の周りに
	// 回して内側へ入れる最小の角(最大kInsideMaxSwingDeg)を求め、角は2次追従(kInsideSwingGain)。回せない分は腕を車へ縮める(kInsideMinArmまで)。
	constexpr float kInsideMaxSwingDeg = 120.0f;
	constexpr float kInsideSwingGain = 8.0f;
	constexpr float kInsidePullDist = 1.5f;		// 腕の先が内側の範囲の外へ出ている距離(m)がこの値になったとき、腕をkInsideMinArmまで縮める
	constexpr float kInsideMinArm = 0.3f;
	constexpr float kInsideRaise = 0.7f;		// 縮めた割合に応じてカメラを上げる量(m)
	// リアルタイム追従(m_ballViewLag<1。ComputeBallCamDesired): 視線は毎フレームのカメラ→ボールの向きへ、ほぼ遅れなく(1次遅れ。kViewFollowGainの逆数=約11ms)合わせる。
	// ボールがカメラの近く(水平距離kViewCloseMin以下)を通るときは、カメラ→ボールの向きが急に回る(角速度=速さ/距離)ので、kViewCloseMax→kViewCloseMinで平滑化した向きへ戻す。
	// 角速度・角加速度の上限(m_ballViewCap): 通常の追従では届かない(第8版の計測)が、ボールが車の真上・カメラのすぐ脇を通る瞬間などの飛びを抑える。
	constexpr float kViewCloseMin = 1.0f;
	constexpr float kViewCloseMax = 3.0f;
	// 視線が平滑化した向きから先へ出てよい量(rad。tanhでなめらかに頭打ち)。ボールがカメラの後ろへ回ったときに視線が反転しないように。
	constexpr float kViewMaxLead = 0.9f;
	// カメラが車から水平にこの距離以上離れている間(キックオフのリセットや瞬間移動の直後で、位置の遅れが大きいとき)は、視線は従来の平滑化した向きのまま(kViewFarMin→kViewFarMaxでなめらかに戻す)。
	constexpr float kViewFarMin = 6.0f;
	constexpr float kViewFarMax = 10.0f;
	constexpr float kViewFollowGain = 90.0f;		// 1/s
	float WrapPi(float a) { constexpr float kPi = 3.14159265f; while (a > kPi) a -= 2.0f * kPi; while (a <= -kPi) a += 2.0f * kPi; return a; }
	// 角度thetaを目標へ、1次遅れ(rate gain)で追わせる。capのとき、角速度をvMax、角加速度をaMaxで抑える。
	void StepAngleFollower(float& theta, float& vel, float target, float dt, float gain, bool cap, float vMax, float aMax)
	{
		const float diff = WrapPi(target - theta);
		float wanted = diff * (1.0f - std::exp(-gain * dt)) / dt;
		if (cap) {
			wanted = std::clamp(wanted, -vMax, vMax);
			vel += std::clamp(wanted - vel, -aMax * dt, aMax * dt);
		} else {
			vel = wanted;
		}
		theta += vel * dt;
	}
}

float CameraChase::ComputeBallHoldWeight(const Vector3& carPos, const Vector3& ballPos) const
{
	// ドリブル域(車の中心からボールまでの水平距離がkHoldDist以下、かつ高さがkHoldHeight以下。境界の1.5倍までなめらかに弱める)の重み。
	// さらに、車の中心からの相対高さがm_ballHoldMinHeight未満(地上のボール)では保持しない: 重みは相対高さが(m_ballHoldMinHeight - kHoldMinRamp)以下で0、m_ballHoldMinHeight以上で1(間はなめらか)。m_ballHoldMinHeightが0なら従来どおり高さの下限なし。
	auto smoothstep = [](float a, float b, float x) { const float u = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return u * u * (3.0f - 2.0f * u); };
	const Vector3 d = ballPos - carPos;
	const float hD = std::sqrt(d.x * d.x + d.z * d.z);
	float w = (1.0f - smoothstep(kHoldDist, kHoldDist * 1.5f, hD)) * (1.0f - smoothstep(kHoldHeight, kHoldHeight * 1.5f, d.y));
	if (m_ballHoldMinHeight > 0.0f) {
		w *= smoothstep(m_ballHoldMinHeight - kHoldMinRamp, m_ballHoldMinHeight, d.y);
	}
	return w;
}

void CameraChase::UpdateBallOrbitAngles(float deltaSeconds, const Vector3& toBall)
{
	// 水平の向き(heading)と仰角(elevation)を別々に平滑化する。向きが反転するとき(ボールが車の真上を越える)、3D球面の最短経路で回すと
	// 真上を通って(カメラが地面へ下がり、真上を向いて)しまうので、仰角は変えずに水平の向きだけ回す。
	const Vector3 worldUp(0.0f, 1.0f, 0.0f);
	const float hD = std::sqrt(toBall.x * toBall.x + toBall.z * toBall.z);
	const bool hasHorizontal = hD > 1e-3f;
	const Vector3 heldHeading = m_ballOrbitHeadingValid ? m_ballOrbitHeading : m_ballCamHeading;
	const Vector3 trueHeading = hasHorizontal ? Vector3(toBall.x / hD, 0.0f, toBall.z / hD) : heldHeading;

	// ドリブル域では、水平の向きを保持する(屋根に乗ったボールが車の真上を前後にまたいでも、向きが反転しない)。
	Vector3 targetHeading = trueHeading;
	if (m_ballOrbitHeadingValid) {
		const float w = ComputeBallHoldWeight(Vector3::Zero, toBall);
		if (w > 0.0f) {
			Vector3 blended = Vector3::Lerp(trueHeading, heldHeading, w);
			targetHeading = (blended.LengthSquared() > 1e-6f) ? blended : heldHeading;
			targetHeading.Normalize();
		}
	}

	// 目標の仰角(見上げ/下降の判定に使う仰角)。不感帯を超えた分だけで測る。
	// 下のボール: 車の中心より kDownDeadband 以上下なら、超えた分で下向きの仰角にする(上の不感帯と対称。
	// 間(-kDownDeadband〜kDropDeadband)は0なので、目標は相対高さの連続関数で、不感帯の出入りで跳ばない)。
	float rise = std::max(0.0f, toBall.y - kDropDeadband);
	if (toBall.y < -kDownDeadband) {
		rise = toBall.y + kDownDeadband;
	}
	float targetElevation = std::atan2(rise, std::max(hD, std::max(kElevMinDist, 1e-3f)));
	targetElevation = std::clamp(targetElevation, DirectX::XMConvertToRadians(kMinPitchDeg), DirectX::XMConvertToRadians(kMaxPitchDeg));
	m_ballOrbitElevInstant = targetElevation;

	if (!m_ballOrbitHeadingValid || !m_ballOrbitValid) {
		m_ballOrbitHeading = targetHeading;
		m_ballOrbitElev = targetElevation;
		m_ballOrbitHeadingVel = 0.0f;
		m_ballOrbitElevVel = 0.0f;
		m_insideSwing = 0.0f;
		m_insideSwingVel = 0.0f;
		m_ballOrbitHeadingValid = true;
	} else {
		// ボールが車の真上に近い(水平距離が小さい)間は、水平の向きが不安定なので回る量を小さくする。
		const float weight = hasHorizontal ? std::clamp((hD - 0.05f) / 0.2f, 0.0f, 1.0f) : 0.0f;
		const float current = std::atan2(m_ballOrbitHeading.x, m_ballOrbitHeading.z);
		const float target = std::atan2(targetHeading.x, targetHeading.z);
		constexpr float kPi = 3.14159265f;
		float diff = target - current;
		while (diff > kPi) diff -= 2.0f * kPi;
		while (diff <= -kPi) diff += 2.0f * kPi;
		// 不感帯(既定0=オフ): 目標の向きとの差が不感帯の角以内なら動かさず、超えた分だけ追う(差は連続)。
		if (m_ballHeadingDeadZoneDeg > 0.0f) {
			const float dz = DirectX::XMConvertToRadians(m_ballHeadingDeadZoneDeg);
			const float a = std::fabs(diff);
			diff = (a > dz) ? std::copysign(a - dz, diff) : 0.0f;
		}
		const float relax = 1.0f - std::exp(-kAccelRate * deltaSeconds);
		auto softVelocity = [](float d, float gain, float vmax) { return vmax * std::tanh(gain * d / vmax); };
		const float headingTarget = softVelocity(diff, m_ballHeadingGain, kHeadingRate) * weight;
		m_ballOrbitHeadingVel += (headingTarget - m_ballOrbitHeadingVel) * relax;
		const float next = current + m_ballOrbitHeadingVel * deltaSeconds;
		m_ballOrbitHeading = Vector3(std::sin(next), 0.0f, std::cos(next));
		const float elevTarget = softVelocity(targetElevation - m_ballOrbitElev, kFollowRate, kMaxRate);
		m_ballOrbitElevVel += (elevTarget - m_ballOrbitElevVel) * relax;
		m_ballOrbitElev += m_ballOrbitElevVel * deltaSeconds;
	}
	m_ballOrbitDir = m_ballOrbitHeading * std::cos(m_ballOrbitElev) + worldUp * std::sin(m_ballOrbitElev);
	m_ballOrbitValid = true;
}

void CameraChase::UpdateBallOrbit(float deltaSeconds)
{
	if (!m_hasBall) {
		return;
	}
	// 車の位置の遅れ(Stiffness)。軌道の回転とは別に、並進の遅れだけを残す。
	const float stiff = std::clamp(m_stiffness, 0.0f, 0.999f);
	const float lagT = 1.0f - std::pow(1.0f - stiff, deltaSeconds * 60.0f);
	const bool carWasValid = m_ballOrbitCarValid;
	if (!m_ballOrbitCarValid) {
		m_ballOrbitCarPos = m_targetPosition;
		m_ballOrbitCarValid = true;
	} else {
		m_ballOrbitCarPos = Vector3::Lerp(m_ballOrbitCarPos, m_targetPosition, std::min(lagT, 1.0f));
	}
	// 空中の腕の混ぜ具合: 走行不可(空中)なら1へ、走行可なら0へ、kAirArmBlendSeconds かけて直線に進める(使うときに smoothstep)。
	// 軌道を始め直したフレーム(モードの切り替え・観戦の対象の切り替え)は、今の状態にそろえる(切り替えの直後に混ぜ始めない)。
	{
		const float airTarget = m_isAirborne ? 1.0f : 0.0f;
		if (!carWasValid) {
			m_ballAirArmLin = airTarget;
		} else {
			const float step = deltaSeconds / kAirArmBlendSeconds;
			m_ballAirArmLin += std::clamp(airTarget - m_ballAirArmLin, -step, step);
		}
	}

	const Vector3 rawToBall = m_ballPosition - m_targetPosition;
	const float length = rawToBall.Length();
	if (length < 0.05f) {
		return;	// ボールが車の中心とほぼ同じ位置: 向きは直前のまま
	}
	UpdateBallOrbitAngles(deltaSeconds, rawToBall);
	UpdateInsideSwing(deltaSeconds);
}

Vector3 CameraChase::BallOrbitArm(const Vector3& heading, float elevationClamped) const
{
	const Vector3 worldUp(0.0f, 1.0f, 0.0f);
	const float sa = std::sin(elevationClamped);
	const float ca = std::cos(elevationClamped);
	// 球面の腕 = -軸*Distance + リグの上*Height。水平方向の後ろの距離(Distance*cos+Height*sin)と、高さ(Height*cos-Distance*sin)に分けて、
	// 後ろの距離はkHorizontalKeepでDistanceのまま保てるように、高さの下がり方はkDropGainで強められるようにしてある。
	const float backSpherical = m_distance * ca + m_height * sa;
	// 水平の後ろの距離を Distance のまま保つ割合。空中(車が走行不可)は混ぜ具合だけ球面へ、下向きも球面へ。
	// 下向きは仰角 -kDownArmBlendStartDeg〜-kDownArmBlendEndDeg でなめらかに球面へ移す(仰角の追従が0の少し下へ行き過ぎる程度=床の上のふだんの場面では、従来と同じ腕のまま)。
	float keep = std::clamp(kHorizontalKeep, 0.0f, 1.0f) * (1.0f - BallAirArmBlend());
	if (elevationClamped < 0.0f) {
		const float t = std::clamp((-DirectX::XMConvertToDegrees(elevationClamped) - kDownArmBlendStartDeg) / (kDownArmBlendEndDeg - kDownArmBlendStartDeg), 0.0f, 1.0f);
		keep *= 1.0f - t * t * (3.0f - 2.0f * t);
	}
	const float back = backSpherical + (m_distance - backSpherical) * keep;
	const float vertical = m_height * ca - m_distance * sa * kDropGain;
	Vector3 arm = -heading * back + worldUp * vertical;
	// 地面クランプ: カメラの高さを最低kGroundClearanceにする(足りない分は腕の高さを上げるだけで、水平方向には車へ寄らない)。
	const Vector3 carPos = m_ballOrbitCarValid ? m_ballOrbitCarPos : m_targetPosition;
	if (carPos.y + arm.y < kGroundClearance) {
		arm = Vector3(arm.x, kGroundClearance - carPos.y, arm.z);
	}
	return arm;
}

float CameraChase::BallAirArmBlend() const
{
	const float u = std::clamp(m_ballAirArmLin, 0.0f, 1.0f);
	return u * u * (3.0f - 2.0f * u);
}

bool CameraChase::IsCameraInsideArena(const Vector3& position) const
{
	Vector3 q = position;
	ClampToArenaBounds(q);
	return (q - position).LengthSquared() < 1e-6f;
}

Vector3 CameraChase::PullCameraInside(const Vector3& carPos, const Vector3& arm) const
{
	// カメラ = 車 + 腕*s + 上*kInsideRaise*(1-s)。腕の先(s=1)が内側の範囲の外へ出ている距離eに応じて、s = 1 - (1-kInsideMinArm)*clamp(e/kInsidePullDist, 0, 1) とする。
	// eは位置にも腕の向きにも連続なので、sも連続(内側に入るかどうかの判定で場合分けすると、壁・天井に張り付いた車の周りで腕が回るときに、カメラが車の位置へ飛ぶ)。
	if (!m_hasArenaBounds) {
		return carPos + arm;
	}
	Vector3 clamped = carPos + arm;
	ClampToArenaBounds(clamped);
	const float outside = (clamped - (carPos + arm)).Length();
	const float pull = std::clamp(outside / std::max(kInsidePullDist, 1e-3f), 0.0f, 1.0f);
	const float sMin = std::clamp(kInsideMinArm, 0.0f, 1.0f);
	const float s = 1.0f - (1.0f - sMin) * pull;
	return carPos + arm * s + Vector3(0.0f, kInsideRaise * (1.0f - s), 0.0f);
}

void CameraChase::UpdateInsideSwing(float deltaSeconds)
{
	// 回り込み止め: 理想の水平の向き(ボールの反対側に腕)のままではカメラが壁・天井の裏へ出るとき、腕を車の周りに
	// 回して内側へ入れる最小の角を求める(符号は、前回の向きの側を優先=ヒステリシス。両側ともほぼ同じ角のときに左右へ飛ばないため)。
	// 角自体は2次追従(臨界減衰)で追わせ、符号が反転しても、必要な角が急に変わる(壁から離れる瞬間は、必要な角が平方根の形で0へ落ちる)ときも、カメラが急に動かないようにする。
	// 追従が遅れる間にカメラが壁の外へ出る分は、ComputeBallCamDesiredの最後のクランプで内側へ戻る。
	float needed = 0.0f;
	if (m_hasArenaBounds && m_ballOrbitHeadingValid && m_ballCamOutsideMargin <= 0.0f) {
		const Vector3 worldUp(0.0f, 1.0f, 0.0f);
		const float elev = std::clamp(m_ballOrbitElev, DirectX::XMConvertToRadians(kMinPitchDeg), DirectX::XMConvertToRadians(kMaxPitchDeg));
		const Vector3 carPos = m_ballOrbitCarValid ? m_ballOrbitCarPos : m_targetPosition;
		Vector3 heading = Vector3::Transform(m_ballOrbitHeading, Quaternion::CreateFromAxisAngle(worldUp, m_manualYawOffset));
		heading.Normalize();
		const float maxSwing = DirectX::XMConvertToRadians(kInsideMaxSwingDeg);
		auto insideAt = [&](float angle) {
			Vector3 h = Vector3::Transform(heading, Quaternion::CreateFromAxisAngle(worldUp, angle));
			return IsCameraInsideArena(carPos + BallOrbitArm(h, elev));
		};
		// 符号ごとに、内側に入る最小の角を探す(2度刻みで走査してから二分法)。入らなければmaxSwing。
		auto minAngle = [&](float sign) {
			if (insideAt(0.0f)) return 0.0f;
			constexpr float kStep = 0.035f;
			float prev = 0.0f;
			for (float a = kStep; a <= maxSwing + 1e-4f; a += kStep) {
				if (insideAt(sign * a)) {
					float lo = prev, hi = a;
					for (int i = 0; i < 10; ++i) { const float mid = 0.5f * (lo + hi); (insideAt(sign * mid) ? hi : lo) = mid; }
					return hi;
				}
				prev = a;
			}
			return maxSwing;
		};
		const float aPlus = minAngle(1.0f);
		const float aMinus = minAngle(-1.0f);
		// 側の選び方: すでに回っている(|角|が小さくない)ときは、反対側がkSwitchMargin(rad)以上小さい角で済むときだけ替える。理想の向きが車の周りを
		// 一周するとき(ボールが車の周りを回る)、最短の側が入れ替わる点で、カメラが車の周りを反対側へ約240度回ってしまうのを避けるため(大きく取ってある)。
		// 回っていない(|角|が小さい)ときは、必要な角が小さい側を選ぶ。
		constexpr float kSwitchMargin = 2.0f;
		constexpr float kUndecided = 0.2f;
		float preferred;
		if (std::fabs(m_insideSwing) < kUndecided) {
			preferred = (aPlus <= aMinus) ? 1.0f : -1.0f;
		} else {
			preferred = (m_insideSwing >= 0.0f) ? 1.0f : -1.0f;
		}
		const float other = -preferred;
		const float aPreferred = (preferred > 0.0f) ? aPlus : aMinus;
		const float aOther = (preferred > 0.0f) ? aMinus : aPlus;
		needed = (aOther + kSwitchMargin < aPreferred) ? other * aOther : preferred * aPreferred;
	}
	const float gain = std::max(kInsideSwingGain, 0.1f);
	const float relax = 1.0f - std::exp(-4.0f * gain * deltaSeconds);
	m_insideSwingVel += (gain * (needed - m_insideSwing) - m_insideSwingVel) * relax;
	m_insideSwing += m_insideSwingVel * deltaSeconds;
}

void CameraChase::ComputeBallCamDesired(Vector3& outPosition, Vector3& outLookat, Vector3& outUp)
{
	// ボールカム: カメラは車を中心とした腕の先の、ボールの反対側(平滑化した向きの逆)にある。位置も視線も同じ向きから決めるので、
	// 向きが回る間も車は画面の同じ位置に残る。高さの変化(見上げ)は軌道の結果として生じる。
	const Vector3 worldUp(0.0f, 1.0f, 0.0f);
	Vector3 orbit = m_ballOrbitValid ? m_ballOrbitDir : (m_ballPosition - m_targetPosition);
	if (orbit.LengthSquared() < 1e-8f) orbit = Vector3(0.0f, 0.0f, 1.0f);
	orbit.Normalize();
	orbit = Vector3::Transform(orbit, Quaternion::CreateFromAxisAngle(worldUp, m_manualYawOffset));

	const float elevation = std::asin(std::clamp(orbit.y, -1.0f, 1.0f));
	const float elevationClamped = std::clamp(elevation,
		DirectX::XMConvertToRadians(kMinPitchDeg), DirectX::XMConvertToRadians(kMaxPitchDeg));
	// 水平の向き: UpdateBallOrbitAnglesが平滑化した向き(まだ無ければ軌道の水平成分、それも無ければ直前のボールカムの向き)。
	Vector3 heading = m_ballCamHeading;
	if (m_ballOrbitHeadingValid) {
		heading = Vector3::Transform(m_ballOrbitHeading, Quaternion::CreateFromAxisAngle(worldUp, m_manualYawOffset));
	} else if (orbit.x * orbit.x + orbit.z * orbit.z > 1e-6f) {
		heading = Vector3(orbit.x, 0.0f, orbit.z);
	}
	heading.Normalize();

	const Vector3 carPos = m_ballOrbitCarValid ? m_ballOrbitCarPos : m_targetPosition;
	// 回り込み止め: 車の周りに回した角m_insideSwingだけ、水平の向きを回してから腕を求める(視線の向きも同じ向きに回る)。
	if (m_insideSwing != 0.0f) {
		heading = Vector3::Transform(heading, Quaternion::CreateFromAxisAngle(worldUp, m_insideSwing));
		heading.Normalize();
	}
	// 壁・天井の裏へ出る分は、腕を車へ寄せて内側へ戻す。最後に、念のため内側へクランプする。
	Vector3 position = (m_ballCamOutsideMargin > 0.0f) ? (carPos + BallOrbitArm(heading, elevationClamped)) : PullCameraInside(carPos, BallOrbitArm(heading, elevationClamped));
	ClampToArenaBounds(position, m_ballCamOutsideMargin);
	outPosition = position;

	// リアルタイム追従(第8版): 位置は上のなめらかな軌道のまま、視線の向き・仰角だけを毎フレームのボールへ合わせる(m_ballViewLagが1なら何もしない=従来と完全に同じ)。
	Vector3 viewHeading = heading;
	float elevForView = elevationClamped;
	const float viewLive = 1.0f - std::clamp(m_ballViewLag, 0.0f, 1.0f);
	if (viewLive > 0.0f && m_hasBall) {
		auto smoothstep = [](float a, float b, float x) { const float u = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return u * u * (3.0f - 2.0f * u); };
		const float dt = std::max(m_ballFrameDelta, 1e-4f);
		const Vector3 toBallFromCam = m_ballPosition - position;
		const float hdCam = std::sqrt(toBallFromCam.x * toBallFromCam.x + toBallFromCam.z * toBallFromCam.z);
		const float wClose = smoothstep(kViewCloseMin, kViewCloseMax, hdCam);
		const float carDx = position.x - m_targetPosition.x;
		const float carDz = position.z - m_targetPosition.z;
		const float wFar = 1.0f - smoothstep(kViewFarMin, kViewFarMax, std::sqrt(carDx * carDx + carDz * carDz));
		const float wSwing = 1.0f - std::clamp(std::fabs(m_insideSwing) / 0.1f, 0.0f, 1.0f);	// 回り込み止めで腕を回している間はボールが画面の外なので使わない
		const float smoothedAngle = std::atan2(heading.x, heading.z);
		float targetAngle = smoothedAngle;
		if (hdCam > 1e-3f) {
			const float liveAngle = std::atan2(toBallFromCam.x, toBallFromCam.z) + m_manualYawOffset;
			const float lead = kViewMaxLead * std::tanh(WrapPi(liveAngle - smoothedAngle) / kViewMaxLead);
			targetAngle = smoothedAngle + viewLive * wClose * wSwing * wFar * lead;
		}
		const float liveElev = std::clamp(m_ballOrbitElevInstant, DirectX::XMConvertToRadians(kMinPitchDeg), DirectX::XMConvertToRadians(kMaxPitchDeg));
		const float targetElev = elevationClamped + viewLive * (liveElev - elevationClamped);
		if (!m_ballViewValid) {
			m_ballViewAngle = targetAngle; m_ballViewAngleVel = 0.0f; m_ballViewElev = targetElev; m_ballViewElevVel = 0.0f; m_ballViewValid = true;
		} else {
			StepAngleFollower(m_ballViewAngle, m_ballViewAngleVel, targetAngle, dt, kViewFollowGain, m_ballViewCap, m_ballViewMaxRate, m_ballViewMaxAccel);
			StepAngleFollower(m_ballViewElev, m_ballViewElevVel, targetElev, dt, kViewFollowGain, m_ballViewCap, m_ballViewMaxRate, m_ballViewMaxAccel);
		}
		viewHeading = Vector3(std::sin(m_ballViewAngle), 0.0f, std::cos(m_ballViewAngle));
		elevForView = m_ballViewElev;
	} else {
		m_ballViewValid = false;
	}

	float viewPitch = elevForView;
	float viewWeight = std::clamp(kViewToBall, 0.0f, 1.0f);
	{
		// 仰角の絶対値で寄せる(下のボールで下向きの腕のときも、上向きと対称にカメラ→ボールの仰角へ寄せる)。
		const float rampDeg = std::fabs(DirectX::XMConvertToDegrees(elevForView));
		const float x = std::clamp((rampDeg - kViewRampStartDeg) / (kViewRampEndDeg - kViewRampStartDeg), 0.0f, 1.0f);
		viewWeight *= x * x * (3.0f - 2.0f * x);	// smoothstep
	}
	if (viewWeight > 0.0f) {
		const Vector3 toBall = m_ballPosition - position;
		const float hd = std::sqrt(toBall.x * toBall.x + toBall.z * toBall.z);
		const float camToBall = std::atan2(toBall.y, std::max(hd, 0.01f));
		viewPitch = elevForView + (camToBall - elevForView) * viewWeight;
	}
	viewPitch *= kPitchGain;
	const float pitchDegrees = std::clamp(DirectX::XMConvertToDegrees(viewPitch) + m_pitchAngleDegrees + m_manualPitchOffsetDegrees,
		-kBallCamMaxPitchDegrees, kBallCamMaxPitchDegrees);
	const float pitchRad = DirectX::XMConvertToRadians(pitchDegrees);
	const Vector3 viewDirection = viewHeading * std::cos(pitchRad) + worldUp * std::sin(pitchRad);
	constexpr float kLookatDistance = 10.0f;
	outLookat = position + viewDirection * kLookatDistance;
	// ボールカムは水平線が水平のまま(ロールしない)。
	outUp = worldUp;
}

void CameraChase::ClampToArenaBounds(Vector3& position, float extraOutside) const
{
	if (!m_hasArenaBounds) {
		return;
	}
	const float margin = m_arenaMargin - extraOutside;	// 試作: extraOutside>0なら壁・天井の外へ出てよい(下限のy以外)
	// NOTE(追加):
	// カメラがアリーナの壁/床/天井の外側に出てしまわないようにする(これが重要な
	// 理由についてはヘッダーのSetArenaBounds()のコメントを参照)。床の上面はワールド
	// Y=0の位置にある(Arena::Init()参照)ため、下限はそこからmarginだけ上、
	// 上限は天井からmarginだけ下となる。
	const float fieldZLimit = m_arenaHalfDepth - margin;

	// NOTE(追加・ゴール内部の走行への追従): 車がゴール開口部の内側(ネット内)にいるときは、
	// カメラの奥行き方向の限界をゴールネットの奥までに広げる。以前は常にfieldZLimit
	// (フィールド端の壁)でクランプしていたため、車がゴールへ入るとカメラだけ手前に取り残されて
	// 車から離れていった。車がゴールの外にいる間は従来のクランプのまま(フィールド端の壁の
	// 外へカメラが出ない)。判定はカメラではなく車の位置で行う: カメラ位置で判定すると、
	// 壁際でカメラが開口部の横幅に出入りするたびに限界が切り替わってカメラが振られるため。
	// 限界は車の奥行き位置に連続に追従させる(車の後方kCameraSlack先まで許可): 「ゴールの中/外」
	// の境目で限界が飛ぶと、ゴールから出るときカメラの目標が一気に手前へ飛んで振られてしまう。
	const bool targetInOpening = m_hasGoalBounds
		&& std::fabs(m_targetPosition.x) < m_goalHalfWidth
		&& m_targetPosition.y < m_goalHeight;
	constexpr float kCameraSlack = 3.5f;

	float zLimit = fieldZLimit;
	if (targetInOpening) {
		const float goalZLimit = m_arenaHalfDepth + m_goalDepth - margin;
		zLimit = std::clamp(std::fabs(m_targetPosition.z) + kCameraSlack, fieldZLimit, std::max(fieldZLimit, goalZLimit));
	}
	position.z = std::clamp(position.z, -zLimit, zLimit);

	// NOTE(修正・実機確認「ゴールポストから離れるとき車がフレームアウトする」対応): 以前は
	// targetInOpening(車のX/Yだけで判定、車のZ位置は見ていない)を使っていたため、車が
	// ネットから出た直後(車のZはもうフィールド内に戻っているが、後方に追従するカメラの
	// Zはまだ一瞬だけネット側に残っている)でも、この下のゴール断面幅へのクランプが
	// かかり続けていた。車自身はもう筒(ネット)の断面幅に縛られていない(フィールドの
	// 好きな位置へ向かえる)のに、カメラのX/Yだけをゴールの断面幅(左右±7.4m程度)へ
	// 強制的に押し込めるため、車の向き次第でカメラの望ましい位置とのズレが大きくなり、
	// 車が画面外へ外れることがあった。
	//
	// NOTE(修正・実機動画で再現「ゴールポスト付近で壁を登ると終始カメラが低く・近くなる」
	// 対応): 上のfieldZLimit(=m_arenaHalfDepth-margin、壁面より1.5m手前)を境界に
	// 使っていたが、これは壁のごく近く(ネットの中に入っていなくても、ポストのすぐ脇の
	// 壁を登っているだけでも車のZは壁面(m_arenaHalfDepth)近くまで達するため、
	// fieldZLimitは容易に超えてしまう)というだけで断面幅クランプが発動してしまっていた。
	// 車がポスト脇の通常の壁を登っているだけ(ネットの中には入っていない)のに、カメラの
	// X/Yがゴール開口部の狭い断面(左右±7.4m・上4.9mまで)へ押し込められ、カメラが車の
	// すぐ近く・低い位置へ引き寄せられて、実機動画で報告された「終始カメラが低く・車に
	// 近すぎる」症状になっていた——一度この状態になると、Stiffnessによる位置の平滑化が
	// 効いているため、壁を降りてしばらく経っても(車は既にただの床の上にいても)なかなか
	// 元の距離まで戻ってこない、という尾を引く形でも現れる。車のZが実際に壁面そのもの
	// (m_arenaHalfDepth)を越えて初めて(=本当にネットの中へ入って初めて)この断面幅
	// クランプを適用するように変更した——壁を登っているだけの間は一切発動しない。
	const bool targetInsideNet = targetInOpening && std::fabs(m_targetPosition.z) > m_arenaHalfDepth;
	if (targetInsideNet && std::fabs(position.z) > fieldZLimit) {
		// フィールド端の壁より奥(ネットの中)にあるカメラは、ネットの寸法内へ収める。
		const float goalXLimit = std::max(0.5f, m_goalHalfWidth - margin);
		const float goalYLimit = std::max(margin + 0.5f, m_goalHeight - margin);
		position.x = std::clamp(position.x, -goalXLimit, goalXLimit);
		position.y = std::clamp(position.y, margin, goalYLimit);
		return;
	}
	position.x = std::clamp(position.x, -m_arenaHalfWidth + margin, m_arenaHalfWidth - margin);
	position.y = std::clamp(position.y, m_arenaMargin, m_arenaCeilingHeight - margin);
}

void CameraChase::SetPoseOverride(bool active, const Vector3& position, const Vector3& lookAt, const Vector3& up, float fovHorizontal)
{
	m_poseOverride = active;
	m_poseOvPosition = position;
	m_poseOvLookAt = lookAt;
	m_poseOvUp = up;
	m_poseOvFov = fovHorizontal;
	if (active) {
		ApplyPoseOverrideNow();
	} else if (m_poseApplied) {
		RestoreChasePose();
		Camera::Update();
	}
}

void CameraChase::ApplyPoseOverrideNow()
{
	if (!m_poseApplied) {
		m_chaseSavedPosition = m_position;
		m_chaseSavedLookAt = m_lookat;
		m_chaseSavedUp = m_up;
		m_chaseSavedFov = GetFov();
	}
	SetPosition(m_poseOvPosition);
	SetLookat(m_poseOvLookAt);
	SetUP(m_poseOvUp);
	SetFov(m_poseOvFov);
	m_poseApplied = true;
	Camera::Update();
}

void CameraChase::RestoreChasePose()
{
	if (!m_poseApplied) {
		return;
	}
	SetPosition(m_chaseSavedPosition);
	SetLookat(m_chaseSavedLookAt);
	SetUP(m_chaseSavedUp);
	SetFov(m_chaseSavedFov);
	m_poseApplied = false;
}

void CameraChase::Update(float deltaSeconds)
{
	// ディレクターの上書き(タイトルの背景だけ): 前のフレームに差し替えていたら、追うカメラの値へ戻してから計算する(ふだんは何もしない)。
	if (m_poseApplied) {
		RestoreChasePose();
	}
	if (!m_hasTarget) {
		Camera::Update();
		if (m_poseOverride) {
			ApplyPoseOverrideNow();
		}
		return;
	}

	// NOTE(追加・壁走行中のカメラ揺れ対策): CameraChase.hのm_rawTargetForwardコメント参照。
	// 生の姿勢基準を、フレームレート非依存の指数平滑化で滑らかに追従させる。
	// NOTE(修正・実機確認「ゴールポストから離れるとき車がフレームアウトする」対応): 以前は
	// Vector3::Lerp(直線補間)+再正規化を使っていたが、車の実際の姿勢が1フレームで大きく
	// 変化する場面(ゴールネットの曲面区間から平らな床へ戻る際、一瞬wheels-groundedを失って
	// 転倒し、着地した瞬間に姿勢が大きく飛ぶことがある——Car側のセルフライト/接地判定自体は
	// 正常に機能している)で、直線補間が数値的に不安定になっていた: 2つの単位ベクトルの
	// なす角が大きいほど、その間を直線的に補間した経路はゼロ長に近づき(90度なら√2/2倍、
	// 180度に近いほどさらに短くなる)、正規化後の向きがわずかな誤差で大きくぶれる
	// (最悪ほぼ任意の方向に飛びうる)——これがカメラの一瞬の暴れ(車が画面外へ出る)の
	// 原因だった。軸回転による補間(球面線形補間相当)に置き換えることで、なす角がどれだけ
	// 大きくても経路の長さが不当に短くならず、安定して最短経路をたどるようにする。
	// NOTE(追加・実機確認「着地/横フリップ着地でカメラが瞬間移動する」対応): 姿勢用と
	// 視線方向用の両方で使うため、maxAngleを引数化してこのスコープへ出した(以前は
	// m_hasTargetOrientationBasisブロック内のローカルラムダで、姿勢の平滑化にしか
	// 使えなかった)。
	auto RotateTowards = [](const Vector3& from, const Vector3& to, float fraction, float maxAngle) {
		Vector3 f = from;
		if (f.LengthSquared() > 1e-8f) f.Normalize(); else f = Vector3(0.0f, 1.0f, 0.0f);
		Vector3 tt = to;
		if (tt.LengthSquared() > 1e-8f) tt.Normalize(); else tt = f;
		const float cosAngle = std::clamp(f.Dot(tt), -1.0f, 1.0f);
		if (cosAngle > 0.99999f) {
			return tt;	// ほぼ同じ向き: そのまま(軸が定まらず回転が不要なケース)
		}
		Vector3 axis = f.Cross(tt);
		const float axisLen = axis.Length();
		if (axisLen < 1e-6f) {
			// ほぼ正反対(回転軸が定まらない): 任意の垂直な軸を選んで回転する。
			Vector3 arbitrary = (std::fabs(f.x) < 0.9f) ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 1.0f, 0.0f);
			axis = f.Cross(arbitrary);
			if (axis.LengthSquared() < 1e-8f) {
				axis = Vector3(0.0f, 0.0f, 1.0f);
			} else {
				axis.Normalize();
			}
		} else {
			axis /= axisLen;
		}
		const float angle = std::min(std::acos(cosAngle) * fraction, maxAngle);
		Vector3 result = Vector3::Transform(f, Quaternion::CreateFromAxisAngle(axis, angle));
		if (result.LengthSquared() > 1e-8f) result.Normalize(); else result = tt;
		return result;
	};

	// 空中の基準の戻し。戻し中は、下の従来の平滑化の代わりにこちらが基準を更新する。
	// ドリフト中・急旋回中のCarCamの重み(0〜1)。CarCamで、地上の床の上(車の上方向がほぼ上)にいて、空中の基準の戻し中でないときだけ。それ以外は0=従来と完全に同じ。
	//   driftWeight: パワースライド量。 turnWeight: 車のヨー角速度(平滑化した絶対値)が kTurnYawRateStart から kTurnYawRateFull までで0〜1(m_turnRateBoostが0のときは計算しない)。
	m_driftYawRateFiltered += (m_driftYawRateRaw - m_driftYawRateFiltered) * (1.0f - std::exp(-kDriftYawRateFilterRate * deltaSeconds));
	float driftWeight = 0.0f;
	float turnWeight = 0.0f;
	if (m_mode == Mode::CarCam && !m_isAirborne && !m_airReturnActive && (m_driftAmount > 0.0f || m_turnRateBoost > 0.0f)) {
		const float onFloor = std::clamp((m_targetUp.y - 0.7f) / 0.3f, 0.0f, 1.0f);
		if (m_driftAmount > 0.0f) {
			driftWeight = std::clamp(m_driftAmount, 0.0f, 1.0f) * onFloor;
		}
		if (m_turnRateBoost > 0.0f) {
			turnWeight = std::clamp((std::fabs(m_driftYawRateFiltered) - kTurnYawRateStart) / (kTurnYawRateFull - kTurnYawRateStart), 0.0f, 1.0f) * onFloor;
		}
	}
	// レートへ足す分(1/s)。0なら従来のレートそのまま(下の式は足し算を通さない)。
	const float basisRateExtra = m_driftBasisRateBoost * driftWeight + m_turnRateBoost * turnWeight;
	const float viewRateExtra = m_driftViewRateBoost * driftWeight + m_turnRateBoost * turnWeight;

	const bool airReturnHandled = m_hasTargetOrientationBasis && UpdateAirReturnBasis(deltaSeconds);
	if (m_hasTargetOrientationBasis && !airReturnHandled) {
		const float basisRate = (basisRateExtra > 0.0f) ? (kBasisSmoothingRate + basisRateExtra) : kBasisSmoothingRate;
		const float t = 1.0f - std::exp(-basisRate * deltaSeconds);
		const float maxAngleThisFrame = kMaxBasisRotationSpeed * deltaSeconds;
		// NOTE(追加・実機確認「天井から落ちるときの落下が不自然」対応): 空中では平滑化の
		// 目標(m_rawTargetForward/Up)そのものを、地上の実際の姿勢ではなく「地上のカメラ角度」
		// (ヨーのみ・ワールドUp基準——ComputeCarCamDesiredの通常時と同じ組み立て)に差し替える。
		// 以前はComputeCarCamDesired側で(平滑化された)m_targetForward/Upと
		// (未平滑な)ヨーのみ構成とを瞬時に切り替えていたため、壁・天井を離れた瞬間に
		// カメラの位置オフセット(baseUp*Height項)が1フレームで丸ごと切り替わり、
		// カメラが一瞬で大きく飛んでいた(壁のケースで通常の5〜7倍のフレーム間移動量を計測。
		// 天井は壁よりUpの反転量が大きい=ほぼ180度のため、症状はさらに顕著になる——
		// 「天井から落ちるとき一気に落ちすぎる」という報告はこれが原因)。目標側を差し替えて
		// この同じ回転補間(RotateTowards)に乗せることで、瞬時切り替えではなく数フレームかけて
		// 滑らかに地上角度へ戻るようになる。
		Vector3 rawTargetUp = m_rawTargetUp;
		Vector3 rawTargetForward = m_rawTargetForward;
		if (m_isAirborne) {
			const Matrix4x4 yawRot = Matrix4x4::CreateRotationY(m_targetYaw);
			rawTargetForward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), yawRot);
			rawTargetUp = Vector3(0.0f, 1.0f, 0.0f);
		}
		m_targetUp = RotateTowards(m_targetUp, rawTargetUp, t, maxAngleThisFrame);
		// forward側もrawForwardへ同じ考え方で回転補間してから、直交性を保つためupへ射影し直す
		// (以前と同じ最終ステップ。回転補間なので、forwardだけが単独で大きく変化する場合
		// -- その場旋回など -- にも同様に安定する)。
		Vector3 smoothedForward = RotateTowards(m_targetForward, rawTargetForward, t, maxAngleThisFrame);
		smoothedForward -= m_targetUp * smoothedForward.Dot(m_targetUp);
		if (smoothedForward.LengthSquared() > 1e-6f) {
			smoothedForward.Normalize();
			m_targetForward = smoothedForward;
		}
	}

	// NOTE(追加):
	// 手動見回しの自動再センタリング。下記のStiffnessによるスムージングと同じ、
	// フレームレートに依存しない「60fps基準で残り差分のうちこの割合を毎フレーム
	// 詰める」形だが、カメラを目標へ近づけるのではなく、手動オフセットを0へ
	// 引き戻すという違いがある。ComputeCarCamDesired/ComputeBallCamDesiredより前に
	// 実行するため、このフレームの目標位置/注視点には、前フレームのオフセットでは
	// なく、(わずかに)再センタリングされた後のオフセットが既に反映される。
	const float recenterRate = std::clamp(m_manualLookRecenterRate, 0.0f, 0.999f);
	const float recenterFactor = 1.0f - std::pow(1.0f - recenterRate, deltaSeconds * 60.0f);
	m_manualYawOffset -= m_manualYawOffset * recenterFactor;
	m_manualPitchOffsetDegrees -= m_manualPitchOffsetDegrees * recenterFactor;

	// NOTE(変更・実機確認「ジャンプでカメラの角度を変えるのではなく高さを上げてほしい」対応、
	// および「車が常にこの位置に来るように」対応): 以前はここで空中中の向き(速度の向きへ
	// 追従するm_airForward)や、高さブーストの滑らかな遷移(m_airBlend)を更新していたが、
	// 前者はComputeCarCamDesiredから角度ブレンドを撤去したのに伴い、後者は高さブースト自体を
	// 二値切り替えに変更した(Update()呼び出し元のStiffness平滑化に任せる)のに伴い、どちらも
	// 不要になった。

	// ボールカムの水平の向きと軌道は、モードによらず毎フレーム更新しておく(切り替え直後に古い向きにならない)。
	UpdateBallCamHeading();
	UpdateBallOrbit(deltaSeconds);

	Vector3 desiredPosition;
	Vector3 desiredLookat;
	Vector3 desiredUp;
	m_ballFrameDelta = deltaSeconds;
	// (観戦のボール単独の公転は、2026-12-15 に観戦の作り直しで削除した)
	if (m_mode == Mode::BallCam && m_hasBall) {
		ComputeBallCamDesired(desiredPosition, desiredLookat, desiredUp);
	} else {
		ComputeCarCamDesired(desiredPosition, desiredLookat, desiredUp);
	}

	// 車を中心に回す切り替えでカーカムへ切り替えた最初のフレーム: 平滑化の状態(位置の Stiffness・視線の向きと距離・カーカムの水平の向き)を
	// 目標にそろえる。そろえないと、平滑化がボールカムの位置・向きから追いかけ始め、ブレンドの終わった後も遅れが残る(従来は約0.2秒)。
	if (m_swActive && m_swSnapCarCam && m_mode == Mode::CarCam) {
		m_swSpringPosition = desiredPosition;
		const Vector3 off = desiredLookat - desiredPosition;
		const float len = off.Length();
		if (len > 1e-4f) {
			m_viewDirection = off / len;
			m_viewDistance = len;
		}
		m_carCamHeadingValid = false;	// ApplyNoRollView が今の視線から水平の向きを決め直す
		m_swSnapCarCam = false;
	}

	// NOTE: 目標位置/注視点へ向かう、フレームレートに依存しない指数関数的な
	// スムージング。m_stiffnessは、*60fps基準のフレームレートで*1フレームに詰める
	// 残り距離の割合であり、これを(deltaSeconds * 60)乗することで、実際のフレーム
	// レートに関わらず同じ実効スムージングを維持する。車が加速している間は目標
	// 位置が素早く動くため、カメラの実際の(スムージングされた)位置はその間遅れて
	// 追従し(距離が伸びる)、車が減速すると追いつく(距離が縮む)-- これが、実際の
	// バネの速度状態をシミュレートすることなく実現している、仕様書にある
	// 「バネのような」体感である。
	const float clampedStiffness = std::clamp(m_stiffness, 0.0f, 0.999f);
	const float smoothing = 1.0f - std::pow(1.0f - clampedStiffness, deltaSeconds * 60.0f);
	// ボールカムは、位置も視線も平滑化済みの軌道の向きから決まっているので、ここでの位置・視線の平滑化は掛けない。
	const bool directBallCam = ((m_mode == Mode::BallCam) && m_hasBall);
	// 車を中心に回す切り替えの間のカーカムは、ブレンドした実際の位置(m_position)ではなく、平滑化だけの位置(m_swSpringPosition)から追う。
	const bool swCarCamSpring = m_swActive && !directBallCam;
	Vector3 smoothedPosition = directBallCam ? desiredPosition : Vector3::Lerp(swCarCamSpring ? m_swSpringPosition : m_position, desiredPosition, smoothing);
	if (swCarCamSpring) {
		m_swSpringPosition = smoothedPosition;
	}
	// NOTE(修正・実機確認「ゴールポストから離れるとき車がフレームアウトする」対応、続き):
	// 以前はここも位置(m_lookat)から独立にLerpしていた(Vector3::Lerp(m_lookat, desiredLookat,
	// smoothing))。desiredLookatはdesiredPosition基準で「視線の向き*10」として組み立てられて
	// いる(ComputeCarCamDesired参照)ため、position側とlookat側を別々に(=異なる起点から、
	// 別々に遅れて)Lerpすると、両者の遅れ方がずれて、結果として得られる実際の視線方向
	// (smoothedLookat - smoothedPosition)が、車の向きに対応する本来の視線方向からずれてしまう
	// ことがあった。通常の直進中はdesiredPosition/desiredLookatがほぼ同じ量だけ平行移動する
	// ので目立たないが、車の姿勢が(着地の瞬間などに)短時間で大きく変わる場面では、
	// 位置側の遅れと向き側の遅れが食い違い、実際にはカメラが車の方を向いていないのに
	// 「たまたまその一瞬だけ向いていた」座標へ視線が固定される、という揺れ方をしていた。
	// 位置(smoothedPosition、バネのような遅れは維持したい)はそのままLerpし、視線の向き
	// 自体は毎フレーム最新の(既に姿勢側で平滑化済みの)desiredLookat-desiredPositionを
	// そのまま使い、その向きをsmoothedPositionから改めて伸ばす形にする——こうすることで、
	// 位置がどれだけ遅れていても、視線は常にその位置から見て「今向くべき方向」を向く。
	// NOTE(追加・実機確認「着地/横フリップ着地でカメラの向きが一瞬で切り替わる」対応):
	// 上記の「視線の向きは毎フレーム生のdesired値をそのまま使う」方針は、位置とのズレは
	// 解消したが、向きそのものの飛びは何も抑えていなかった。ComputeCarCamDesired内の
	// 仰角クランプ(m_carCamMaxElevationDegrees)やupPerpの縮退フォールバックは、条件を
	// 跨いだ瞬間に別の式へ切り替わる作りのため、着地でbaseUp/baseForwardが短時間で
	// 大きく変わる場面(特に横フリップ着地の直後、セルフライトで姿勢が急変する間)に、
	// 視線の向きが1フレームで数十度も飛ぶことがあった(ヘッドレス計測で確認: 通常
	// フレーム間の注視点移動量が約0.2m程度のところ、着地直後の1フレームだけ約6m
	// (角度にして約36度)飛んでいた)。姿勢側(m_targetForward/Up)と同じ回転軸補間+
	// 最大回転速度クランプ(RotateTowards、上で引数化したもの)を視線の向きにも適用し、
	// 距離もStiffnessと同じ割合でLerpすることで、desired側がどれだけ急に切り替わっても
	// 実際に見える視線の動きは滑らかに追いつくようにする。
	Vector3 desiredViewOffset = desiredLookat - desiredPosition;
	const float desiredViewDistance = desiredViewOffset.Length();
	const Vector3 desiredViewDir = (desiredViewDistance > 1e-4f) ? (desiredViewOffset / desiredViewDistance) : m_viewDirection;
	// ドリフト中・急旋回中: 視線の追従を速くする(重みに比例)。重み0では従来のレートそのまま。
	const float viewRate = (viewRateExtra > 0.0f) ? (kViewDirectionSmoothingRate + viewRateExtra) : kViewDirectionSmoothingRate;
	const float viewT = 1.0f - std::exp(-viewRate * deltaSeconds);
	const float maxViewAngleThisFrame = kMaxViewRotationSpeed * deltaSeconds;
	if (directBallCam) {
		m_viewDirection = desiredViewDir;
		m_viewDistance = std::max(0.01f, desiredViewDistance);
	} else {
		m_viewDirection = RotateTowards(m_viewDirection, desiredViewDir, viewT, maxViewAngleThisFrame);
		m_viewDistance = std::max(0.01f, m_viewDistance + (desiredViewDistance - m_viewDistance) * smoothing);
	}
	// カーカム: 視線をロール0の向きへ直し、上方向も同時に決める(ApplyNoRollView参照)。
	const bool noRollCarCam = !(m_mode == Mode::BallCam && m_hasBall);
	Vector3 finalViewDirection = m_viewDirection;
	Vector3 noRollUp(0.0f, 1.0f, 0.0f);
	if (noRollCarCam) {
		ApplyNoRollView(m_viewDirection, deltaSeconds, finalViewDirection, noRollUp);
	}
	Vector3 smoothedLookat = smoothedPosition + finalViewDirection * m_viewDistance;

	// NOTE: 上記のStiffnessによるスムージングに加えて行う、モード遷移のブレンド。
	// 切り替えのブレンドがまだ進行中の間は、切り替え前のカメラ状態から、この
	// フレームの(既にスムージング済みの)状態へ向けて補間する。これにより、
	// CarCam<->BallCamの切り替えが瞬時に切り替わるのではなく、m_transitionSpeed秒
	// かけてイーズインするようになる。
	// 車を中心に回す切り替え(ToggleMode)の間は、下の従来の直線補間の代わりにこちらで位置・注視点・上方向を決める。
	bool swBlended = false;
	Vector3 swUp(0.0f, 1.0f, 0.0f);
	if (m_swActive) {
		ApplySwitchBlend(deltaSeconds, smoothedPosition, smoothedLookat, noRollCarCam ? noRollUp : desiredUp, swUp);
		swBlended = true;
	} else if (m_modeBlendT < 1.0f) {
		// 切り替え時間 = m_transitionSecondsAt1 / m_transitionSpeed [秒]
		m_modeBlendT = std::min(1.0f, m_modeBlendT + (m_transitionSpeed / std::max(m_transitionSecondsAt1, 0.001f)) * deltaSeconds);
		smoothedPosition = Vector3::Lerp(m_blendFromPosition, smoothedPosition, m_modeBlendT);
		smoothedLookat = Vector3::Lerp(m_blendFromLookat, smoothedLookat, m_modeBlendT);
	}

	SetPosition(smoothedPosition);
	SetLookat(smoothedLookat);

	// カメラの上方向(壁・天井走行では走行面に合わせて傾き、空中/ボールカメラではワールドUp)。
	// 位置/注視点と同じ平滑化で追従させ、モード切り替えや走行面の変化で画面が急に回らないようにする。
	if (swBlended) {
		m_camUp = swUp;	// 回す切り替えの視線から決めたロールなしの上方向
	} else if (noRollCarCam && m_modeBlendT >= 1.0f) {
		m_camUp = noRollUp;	// 視線と同時に決めた上方向(平滑化は視線側で済んでいる)
	} else {
		Vector3 smoothedUp = Vector3::Lerp(m_camUp, desiredUp, smoothing);
		if (smoothedUp.LengthSquared() > 1e-6f) {
			smoothedUp.Normalize();
			m_camUp = smoothedUp;
		}
	}
	SetUP(m_camUp);

	// 実際のビュー・プロジェクション行列の計算は基底クラスに任せる
	Camera::Update();
	// ディレクターの上書き(タイトルの背景だけ。ふだんは偽): 計算した追うカメラの値を保存して、上書きの値で行列を作り直す。
	if (m_poseOverride) {
		ApplyPoseOverrideNow();
	}
}

void CameraChase::ApplySwitchBlend(float deltaSeconds, Vector3& ioPosition, Vector3& ioLookat, const Vector3& toUp, Vector3& outUp)
{
	// 車を中心に回す切り替え(ToggleMode)。始点=切り替えた瞬間のカメラ(車の中心からの相対位置と視線)、終点=新しいモードの今フレームの結果(ioPosition/ioLookat)。
	// どちらも今の車の中心(m_targetPosition)からの相対で扱うので、車が走っていても始点が置き去りにならない(従来の「引く」の原因)。
	constexpr float kPi = 3.14159265f;
	const Vector3 worldUp(0.0f, 1.0f, 0.0f);
	auto smoothstep = [](float a, float b, float x) { const float u = std::clamp((x - a) / (b - a), 0.0f, 1.0f); return u * u * (3.0f - 2.0f * u); };

	m_swElapsed += deltaSeconds;
	const float u = std::clamp(m_swElapsed / kSwitchSeconds, 0.0f, 1.0f);
	const float e = 1.0f - std::pow(1.0f - u, kSwitchEasePower);	// イーズアウト

	const Vector3 car = m_targetPosition;
	const Vector3 toOffset = ioPosition - car;
	const Vector3 fromOffset = m_swFromOffset;
	Vector3 toView = ioLookat - ioPosition;
	float toViewDist = toView.Length();
	if (toViewDist > 1e-4f) toView /= toViewDist; else { toView = m_swFromViewDir; toViewDist = m_swFromViewDist; }
	const Vector3 fromView = m_swFromViewDir;

	// 方位(車→カメラの水平の向き)と、視線の水平の向き。回る量は近い側。
	const float rFrom = std::sqrt(fromOffset.x * fromOffset.x + fromOffset.z * fromOffset.z);
	const float rTo = std::sqrt(toOffset.x * toOffset.x + toOffset.z * toOffset.z);
	const float bFrom = std::atan2(fromOffset.x, fromOffset.z);
	const float bTo = std::atan2(toOffset.x, toOffset.z);
	const float hvFrom = std::sqrt(fromView.x * fromView.x + fromView.z * fromView.z);
	const float hvTo = std::sqrt(toView.x * toView.x + toView.z * toView.z);
	const float vyFrom = std::atan2(fromView.x, fromView.z);
	const float vyTo = std::atan2(toView.x, toView.z);
	float db = WrapPi(bTo - bFrom);
	float dv = WrapPi(vyTo - vyFrom);
	if (!m_swHavePrev) {
		// 180度の切り替え(どちらも半周を超える)は、方位と視線を同じ向きに回す(視線の向きに合わせる)。
		if (std::fabs(db) > 0.5f * kPi && std::fabs(dv) > 0.5f * kPi && db * dv < 0.0f) {
			db += (dv > 0.0f) ? 2.0f * kPi : -2.0f * kPi;
		}
		m_swHavePrev = true;
	} else {
		// 2フレーム目以降は前のフレームの回る量から連続に選ぶ(目標が動いて ±180度をまたいでも、回る向きが急に反転しない)。
		db = m_swPrevBearingDiff + WrapPi(db - m_swPrevBearingDiff);
		dv = m_swPrevViewYawDiff + WrapPi(dv - m_swPrevViewYawDiff);
	}
	m_swPrevBearingDiff = db;
	m_swPrevViewYawDiff = dv;

	// 単位ベクトル a を b へ、角度の割合 t だけ回す(ほぼ正反対で軸が定まらないときは、fallbackAxis に垂直な軸で回す)。
	auto rotateToward = [](const Vector3& a, const Vector3& b, float t, const Vector3& fallbackAxis, Quaternion* outQ) {
		const float c = std::clamp(a.Dot(b), -1.0f, 1.0f);
		Quaternion q = Quaternion::Identity;
		if (c < 0.99999f) {
			Vector3 axis = a.Cross(b);
			float len = axis.Length();
			if (len < 1e-5f) {
				axis = a.Cross(fallbackAxis);
				len = axis.Length();
				if (len < 1e-5f) { axis = a.Cross(Vector3(1.0f, 0.0f, 0.0f)); len = axis.Length(); }
				if (len < 1e-5f) { axis = Vector3(0.0f, 0.0f, 1.0f); len = 1.0f; }
			}
			axis /= len;
			q = Quaternion::CreateFromAxisAngle(axis, std::acos(c) * t);
		}
		if (outQ) *outQ = q;
		Vector3 r = Vector3::Transform(a, q);
		if (r.LengthSquared() > 1e-8f) r.Normalize(); else r = b;
		return r;
	};

	// (1) 水平に回す形(床の上など。位置も視線もほぼ水平のとき): 方位で回し、水平の距離と高さは直線。視線は水平の向きと仰角で回す。
	const float r = rFrom + (rTo - rFrom) * e;
	const float b = bFrom + db * e;
	const float h = fromOffset.y + (toOffset.y - fromOffset.y) * e;
	const Vector3 cylOffset(std::sin(b) * r, h, std::cos(b) * r);
	const float pFrom = std::asin(std::clamp(fromView.y, -1.0f, 1.0f));
	const float pTo = std::asin(std::clamp(toView.y, -1.0f, 1.0f));
	const float vy = vyFrom + dv * e;
	const float vp = pFrom + (pTo - pFrom) * e;
	const Vector3 cylView(std::sin(vy) * std::cos(vp), std::sin(vp), std::cos(vy) * std::cos(vp));

	// (2) 3次元で回す形(壁・天井のカーカムで、カメラが車の真下・真上に近いときや、視線がほぼ真上・真下のとき。水平の方位や視線の水平の向きが
	//     定まらない/意味を持たない): 車の中心のまわりで、相対位置の向きを最短の回転で回し(距離は直線)、視線も同じ回転で回してから終点の視線へ寄せる
	//     (位置と視線が同じ回転で回るので、車は画面の同じ位置に残る)。
	//     視線と上方向は、カメラの向きの組(回転)として扱う(別々に回すと途中で平行になり、画面の上下が1フレームで反転する)。
	const float lenFrom = fromOffset.Length();
	const float lenTo = toOffset.Length();
	Vector3 tu = toUp;
	if (tu.LengthSquared() > 1e-8f) tu.Normalize(); else tu = worldUp;
	Vector3 fu = m_swFromUp;
	if (fu.LengthSquared() > 1e-8f) fu.Normalize(); else fu = worldUp;
	Vector3 rotOffset = Vector3::Lerp(fromOffset, toOffset, e);
	Quaternion qCarry = Quaternion::Identity;
	if (lenFrom > 0.3f && lenTo > 0.3f) {
		const Vector3 dirOff = rotateToward(fromOffset / lenFrom, toOffset / lenTo, e, worldUp, &qCarry);
		rotOffset = dirOff * (lenFrom + (lenTo - lenFrom) * e);
	}	// else: カメラが車にほぼ重なる(通常は起きない): 相対位置は直線、向きは始点から終点への回転だけ
	Vector3 carriedF = Vector3::Transform(fromView, qCarry);
	Vector3 carriedU = Vector3::Transform(fu, qCarry);
	const Quaternion qFrom = QuatFromBasis(carriedF, carriedU);
	Quaternion qTo = QuatFromBasis(toView, tu);
	if (qFrom.Dot(qTo) < 0.0f) qTo = Quaternion(-qTo.x, -qTo.y, -qTo.z, -qTo.w);	// 最短の側
	const Quaternion qRot = Quaternion::Slerp(qFrom, qTo, e);
	Vector3 rotView = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), qRot);
	Vector3 rotUp = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), qRot);

	// どちらの形を使うか: 相対位置の水平の割合(水平の距離÷距離)と視線の水平成分の、始点・終点の小さい方からなめらかに決める(1=水平に回す)。
	const float horizFracFrom = (lenFrom > 1e-3f) ? (rFrom / lenFrom) : 0.0f;
	const float horizFracTo = (lenTo > 1e-3f) ? (rTo / lenTo) : 0.0f;
	const float posCylW = smoothstep(kSwitchCylMinHorizFrac, kSwitchCylFullHorizFrac, std::min(horizFracFrom, horizFracTo));
	const float viewCylW = smoothstep(kSwitchCylMinViewHoriz, kSwitchCylFullViewHoriz, std::min(hvFrom, hvTo));
	const float cylW = posCylW * viewCylW;

	Vector3 position = car + Vector3::Lerp(rotOffset, cylOffset, cylW);
	ClampToArenaBounds(position, m_swExtraOutside);
	Vector3 dir = Vector3::Lerp(rotView, cylView, cylW);
	if (dir.LengthSquared() > 1e-8f) dir.Normalize(); else dir = toView;
	const float dist = std::max(0.01f, m_swFromViewDist + (toViewDist - m_swFromViewDist) * e);

	// 上方向: 水平に回す形はロールなし(画面の上はワールドの上の側。視線の水平成分が十分ある範囲でしか使わない)、3次元で回す形は上の回転の上方向。
	// 混ぜてから視線に直交させる。終点(e=1)では新しいモードの上方向と同じ向き。
	{
		Vector3 cylUp = worldUp;
		Vector3 hd(cylView.x, 0.0f, cylView.z);
		const float hl = hd.Length();
		if (hl > 1e-4f) {
			hd /= hl;
			const float phi = std::asin(std::clamp(cylView.y, -1.0f, 1.0f));
			cylUp = worldUp * std::cos(phi) - hd * std::sin(phi);
		}
		Vector3 up = Vector3::Lerp(rotUp, cylUp, cylW);
		up -= dir * up.Dot(dir);
		if (up.LengthSquared() > 1e-6f) {
			up.Normalize();
			outUp = up;
		} else {
			outUp = rotUp;
		}
	}

	// 3次元で回す形の補正: 車が画面に見える向き(カメラから見た車の向きをカメラの座標で表したもの)を、始点と終点の間で補間し、
	// その向きに車が見えるように、上で決めた向きを最小の回転だけ直す(壁の上の切り替えで、始点と終点の視線が車の向きとずれている分を、
	// 途中で車が画面の端へ流れないようにする)。水平に回す形(cylW=1)には掛けない(ロールなしを保つ。床の上では元からほぼ中央に残る)。
	// 終点(e=1)では補正は恒等(新しいモードの向きそのもの)。
	if (cylW < 1.0f && lenFrom > 0.3f && lenTo > 0.3f) {
		auto conj = [](const Quaternion& q) { return Quaternion(-q.x, -q.y, -q.z, q.w); };
		const Quaternion qFrame0 = QuatFromBasis(fromView, fu);
		const Quaternion qFrame1 = QuatFromBasis(toView, tu);
		const Vector3 cFrom = Vector3::Transform(-fromOffset / lenFrom, conj(qFrame0));
		const Vector3 cTo = Vector3::Transform(-toOffset / lenTo, conj(qFrame1));
		const Vector3 cWant = rotateToward(cFrom, cTo, e, Vector3(0.0f, 1.0f, 0.0f), nullptr);
		const Quaternion qNow = QuatFromBasis(dir, outUp);
		Vector3 toCar = car - position;
		const float toCarLen = toCar.Length();
		if (toCarLen > 0.05f) {
			const Vector3 cNow = Vector3::Transform(toCar / toCarLen, conj(qNow));
			Quaternion qCorr;
			rotateToward(cWant, cNow, 1.0f - cylW, Vector3(0.0f, 1.0f, 0.0f), &qCorr);	// cWant を cNow へ運ぶ回転(の 1−cylW の割合)
			Vector3 nd = Vector3::Transform(Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), qCorr), qNow);
			Vector3 nu = Vector3::Transform(Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), qCorr), qNow);
			if (nd.LengthSquared() > 1e-8f && nu.LengthSquared() > 1e-8f) {
				nd.Normalize();
				nu.Normalize();
				dir = nd;
				outUp = nu;
			}
		}
	}

	ioPosition = position;
	ioLookat = position + dir * dist;
	m_swLastU = u;
	m_swLastArcW = posCylW;
	m_swLastViewArcW = viewCylW;
	if (u >= 1.0f) {
		m_swActive = false;		// このフレームは e=1 なので終点(新しいモードの結果)そのもの。次のフレームから通常の処理
	}
}
