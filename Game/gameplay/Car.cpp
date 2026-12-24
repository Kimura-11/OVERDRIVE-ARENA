#include "Car.h"
#include "CarModel.h"
#include "GameEvents.h"
#include "../system/BoxDrawer.h"
#include "../system/CylinderDrawer.h"
#include "../system/ConeDrawer.h"
#include "../system/imgui/imgui.h"
#include "../system/TuningStore.h"
#include <cmath>
#include <algorithm>

// NOTE: Vector3/QuaternionはDirectX::SimpleMathの型なので、
//       回転適用(Vector3::Transform)・内積(Vector3::Dot)・長さ(Vector3::Length)は
//       自前で用意せずSimpleMathの機能をそのまま使う。

namespace {
	// 演出システムへの知らせ(gameplay/GameEvents.h)。出来事をデータとして積むだけで、物理の状態は一切変えない。
	// quietSeconds>0のときは「立ち上がりだけ」積む(同じ出来事が quietSeconds 以内にまた起きても積まない)。
	// 機首から急角度で着地すると、接地が1フレーム途切れて着地が連続で検出されるため、着地に使う。
	void PublishCarEvent(GameEvents::Type type, uint32_t bodyId, const Vector3& position, const Vector3& direction, float strength, float quietSeconds = 0.0f)
	{
		GameEvents::Event e;
		e.type = type;
		e.bodyId = bodyId;
		e.position = position;
		e.normal = direction;
		e.strength = strength;
		if (quietSeconds > 0.0f) {
			GameEvents::PublishOnset(e, bodyId ^ 0x4C414E44u, quietSeconds);
		} else {
			GameEvents::Publish(e);
		}
	}
	constexpr float kLandEventQuietSeconds = 0.3f;

	// Non-sticky friction factor (coasting on walls, see Car.h m_downhillSlipWeight). Piecewise-linear in the surface normal's world-up component.
	// Source: RocketSim src/RLConst.h NON_STICKY_FRICTION_FACTOR_CURVE {0: 0.1, 0.7075: 0.5, 1: 1.0}, applied in src/Sim/Car/Car.cpp _UpdateWheels
	// to the lateral and longitudinal friction when throttle is 0 (RocketSim is a community reverse-engineering of Rocket League, not official).
	// These are the reference game's values: do not tune them and do not make them saved settings.
	constexpr float kNonStickyFrictionAtZero = 0.1f;	// normal.y = 0 (vertical wall) and below
	constexpr float kNonStickyFrictionKneeNy = 0.7075f;
	constexpr float kNonStickyFrictionAtKnee = 0.5f;
	constexpr float kNonStickyFrictionAtOne = 1.0f;		// normal.y = 1 (flat floor)

	float NonStickyFrictionFactor(float normalY)
	{
		const float ny = std::clamp(normalY, 0.0f, 1.0f);
		if (ny < kNonStickyFrictionKneeNy) {
			return kNonStickyFrictionAtZero + (kNonStickyFrictionAtKnee - kNonStickyFrictionAtZero) * (ny / kNonStickyFrictionKneeNy);
		}
		return kNonStickyFrictionAtKnee + (kNonStickyFrictionAtOne - kNonStickyFrictionAtKnee) * (ny - kNonStickyFrictionKneeNy) / (1.0f - kNonStickyFrictionKneeNy);
	}
}

void Car::Init(IPhysicsWorld* physicsWorld, const Vector3& spawnPos)
{
	m_physicsWorld = physicsWorld;
	m_transform.pos = spawnPos;

	// NOTE(追加): Car::Draw()はSRTベースのBoxDrawerDrawオーバーロード(下記参照)を使うようになった。
	// これはwidth/height/depthを直接行列へ焼き込むのではなく、SRT::scale/rot/posから行列を
	// 構築する方式。ここで一度スケールを設定しておくことで、描画されるボックスが正しい車体サイズを
	// 保つようにしている。
	m_transform.scale = m_size;

	RigidBodyDesc desc{};
	desc.shape = RigidBodyShape::Box;
	desc.position = spawnPos;
	desc.halfExtents = Vector3(m_size.x * 0.5f, m_size.y * 0.5f, m_size.z * 0.5f);
	desc.mass = m_mass;		// TODO: Bulletを実際に妥当な質量へ調整する
	desc.isStatic = false;
	// NOTE(追加・カーブ入口の急停止対策): 底面の前後下端を面取りする(詳細はBulletPhysicsWorld.cppの
	// btConvexHullShape生成部のNOTE参照)。約25.6度のスロープで、床→壁カーブの入口で鼻先が
	// 上向きの法線で乗り上げる。
	desc.bevelDepth = 0.25f;
	desc.bevelHeight = 0.12f;
	// 車体をY軸(左右向き)以外の回転をロックする(スピン等の衝突でゴロゴロ転がらないように)。
	// この判断はBulletPhysicsWorld側ではなく、ここ(Car::Init)で行っている。
	// 将来ジャンプ・空中回転(Phase3/Phase6)を実装する際は、Grounded/Airborneの状態に応じて
	// この値を(1,1,1)へ切り替える(IPhysicsWorldへSetAngularFactor追加など)が必要になるが、
	// 今回は該当Phase実装時の課題とし、今回は生成時のデフォルト値としてのみ設定する。
	desc.angularFactor = Vector3(0.0f, 1.0f, 0.0f);

	m_body = m_physicsWorld->CreateRigidBody(desc);
}

void Car::Dispose()
{
	if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
		m_physicsWorld->DestroyRigidBody(m_body);
	}
	m_body = INVALID_RIGID_BODY;
	m_physicsWorld = nullptr;
}

void Car::DebugSetVelocity(const Vector3& linearVelocity, const Vector3& angularVelocity)
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return;
	}
	m_physicsWorld->SetLinearVelocity(m_body, linearVelocity);
	m_physicsWorld->SetAngularVelocity(m_body, angularVelocity);
}

void Car::DebugSetAttitude(float pitchNoseUpRadians, float rollRadians)
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return;
	}
	// 現在のヨーを保ち、ローカルX軸(右)周りのピッチ(機首上げ=負の回転)とZ軸(前)周りのロールを掛ける。
	const Quaternion yaw = m_physicsWorld->GetRotation(m_body);
	const Quaternion pitch = Quaternion::CreateFromAxisAngle(Vector3(1.0f, 0.0f, 0.0f), -pitchNoseUpRadians);
	const Quaternion roll = Quaternion::CreateFromAxisAngle(Vector3(0.0f, 0.0f, 1.0f), rollRadians);
	m_physicsWorld->SetRotation(m_body, roll * pitch * yaw);
	m_physicsWorld->SetAngularFactor(m_body, Vector3(1.0f, 1.0f, 1.0f));
}

void Car::ResetTo(const Vector3& position, float yawRadians)
{
	// NOTE(追加): ゴールリスポーン/キックオフ用。物理ボディをテレポートさせ
	// (IPhysicsWorld::SetTransformは速度もゼロにする)、このクラスがプレイ中に蓄積する状態を
	// すべてInit()直後と全く同じ状態にリセットする -- ブースト、ジャンプ/フリップ/セルフライトの
	// 全タイマー、壁/天井の面法線キャッシュ、スムージングされたオートレベルのコマンド、その他全て。
	// これをしないと、フリップタイムアウトの途中やブースト消費の途中でリスポーンした車が、
	// その状態をスポーン地点での新しいライフへそのまま持ち越してしまい、奇妙なキックオフ体験に
	// なってしまう(例: 少し前のブーストが空のままリスポーンする、ダブルジャンプが既に消費済みの
	// 状態でリスポーンする、など)。
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return;
	}

	const Quaternion rotation = Quaternion::CreateFromAxisAngle(Vector3(0.0f, 1.0f, 0.0f), yawRadians);
	m_physicsWorld->SetTransform(m_body, position, rotation);
	m_physicsWorld->SetAngularFactor(m_body, Vector3(0.0f, 1.0f, 0.0f));

	m_transform.pos = position;
	m_transform.rot = Vector3(0.0f, yawRadians, 0.0f);
	m_rotation = rotation;

	m_boostAmount = m_boostCapacity;
	m_boostRegenTimer = 0.0f;
	m_boosting = false;
	m_boostThrusting = false;	// 最低持続時間の状態も戻す(リセット前のブーストの持続がリスポーン後に続かないように)
	m_boostingTime = 0.0f;
	m_boostHeldWithFuel = false;
	m_hasLastFramePosition = false;	// トンネリング防止ガードがテレポートを跨いで誤作動しないように

	m_jumpHoldTimer = -1.0f;
	m_groundJumpHoldActive = false;
	m_doubleJumpAvailable = true;
	m_flipTimeoutTimer = -1.0f;
	m_flipTimer = -1.0f;
	m_flipCancelling = false;
	m_pitchLockTimer = -1.0f;

	m_selfRightTimer = -1.0f;
	m_stuckTimer = -1.0f;
	m_powerslideAmount = 0.0f;
	m_steerReversed = false;
	m_lastSteerFwdSign = 1.0f;
	m_steerMismatchFrames = 0;
	m_powerslideHeld = false;
	m_steerCmd = 0.0f; m_steerCmdTarget = 0.0f; m_steerCmdValid = false;

	m_wheelsGroundedGraceTimer = 0.0f;
	m_recentJumpTimer = -1.0f;
	m_launchTimer = -1.0f;
	m_canDriveDuration = 0.0f;
	m_lastCanDrive = false;

	m_lastSurfaceNormal = Vector3(0.0f, 1.0f, 0.0f);
	m_lastAutoLevelCommand = Vector3::Zero;
	m_lastTrueForward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rotation);
	m_lastTrueRight = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), rotation);
	m_lastTrueUp = Vector3(0.0f, 1.0f, 0.0f);
	m_lastTouchingGround = false;
	m_lastWheelsGroundedCount = 0;

	ClearAirControlReferenceFrame();
}

float Car::ComputeForwardSpeed(const Vector3& velocity, const Vector3& forward, const Vector3& surfaceNormal) const
{
	// surfaceNormal方向の成分(床では重力・上下方向。壁・天井走行中はその面の法線方向)は
	// 無視し、面に沿った速度だけをForward軸に射影する
	const Vector3 tangentialVel = velocity - surfaceNormal * velocity.Dot(surfaceNormal);
	return tangentialVel.Dot(forward);
}

float Car::UpdateSteerDirection(float forwardSpeed)
{
	// NOTE(追加・後退中のステアの向き): 本家(RocketSim)は前輪のステア角を速度の絶対値で決め、タイヤの横力が車体を回すので、
	// 後退中は車体の回る向きが前進と逆になる(後退で左に切ると、お尻が左・鼻先が右へ回る)。ここでは地上のステア指令の符号を
	// 「後退中か」の状態(m_steerReversed)で反転して合わせる。
	// 状態を更新するのは、次の2つが両方成り立つフレームだけ:
	//  (1) 前進成分の絶対値が kSteerDirectionWindow 未満。ステアのスケール(ComputeSteeringScale)は前進速度の絶対値の表で決まり、
	//      0m/sで0なので、速度0付近で向きを替えてもヨー角速度に段差が出ない。前進成分が大きいときに替えると段差になる
	//      (前進→ブレーキ→後退では、速度0を過ぎて横滑り角が150°を超えた時点まで待つと約1.6rad/sの段差になる)。
	//  (2) パワースライドのボタンを押していない。押している間は向きを凍結する。長いドリフトで横滑り角が
	//      90°を超えると前進成分が負になるが、そこで向きを替えると、押している間にステアの向きが切り替わる(ハンドルを持ったまま逆に回る)ため。
	//      後退中のパワースライドも、押す前の向きのまま回る(回る向きが反転しない)。
	//      NOTE(2026-11-10。実機で確定): 凍結の終わりは、ボタンを離した時点にする。以前は「離してから量m_powerslideAmountが0へ戻る0.5秒」まで凍結していて、
	//      その間に前進成分の符号が替わると、窓も保険(量0が条件)も働かず、ステアが逆向きのまま回った(headlessの計測で、状態のずれのフレームが
	//      s3/s4/s8/s9の合計で約600→0。保険の発動も減る。経緯は docs/experiments/steering/README.md)。
	//      代わりに、離した直後の量が下がっていく間に向きが切り替わりうる(解除後に横向きで這うフレームが、後退から始めるケースで約+15%。最長は同じ。実機で許容)。
	// 更新先は前進成分の符号(窓内は不感帯 kSteerDirectionDeadband のヒステリシス)。窓内の横滑り角は前進成分が0なので約90°で、
	// 角度は後退の判定の助けにならない(前進→ブレーキ→後退の窓内は76〜120°、長いドリフトの終盤の窓内は64〜123°で重なる)ため使わない。
	// 窓だけだと、全開ブレーキ(1ステップで前進成分が約0.3〜0.5m/s変わる)が不感帯つきの窓(幅0.3m/s)を1ステップで飛び越え、
	// 後退に入っても向きが前進のまま残る(前進5m/sからのブレーキで確認)。そこで、前フレームから前進成分の符号が替わったとき
	// (速度0を通過した)も、窓の外で向きを更新する。通過直後の前進成分は小さく(ブレーキで最大約0.5m/s)、段差は小さい。
	// 空中・フリップ中・セルフライト中は呼ばれない(凍結)。着地後の最初の呼び出しも、離陸前の符号との比較になる(後ろ向きに着地すれば替わる)。
	// NOTE(修正・2026-11-10): 符号の通過は「前フレームとの符号の積が負」ではなく「最後に0でなかった前進成分の符号との比較」で検出する。
	// 前の版は、停止した車(前進成分が正確に0)がボールなどに押されて、0から一気に-3m/sなどへ跳ぶと、積が0なので通過と見なさず、窓(|前進成分|<0.4)も
	// 飛び越え、保険の10フレームを待つ間(約7〜11フレーム)ステアの向きが逆のままだった(docs/experiments/steering/steer_flip_search.ps1 のs5・s10)。
	// 向きの状態は最後の符号の通過(または窓の更新)で決まるので、最後の非0の符号が状態の符号と一致する(パワースライドの凍結中を除く)。リセット直後は+1(状態の初期値=前進)。
	// 「1フレームの変化が大きいとき即時合わせる」方式は、走行中の衝突でも発動しうるので採らない。
	const bool crossedZero = (forwardSpeed != 0.0f) && ((forwardSpeed < 0.0f) != (m_lastSteerFwdSign < 0.0f));
	if (forwardSpeed != 0.0f) {
		m_lastSteerFwdSign = (forwardSpeed < 0.0f) ? -1.0f : 1.0f;
	}
	const bool psFrozen = m_powerslideHeld;
	if (!psFrozen) {
		if (crossedZero) {
			m_steerReversed = (forwardSpeed < 0.0f);
		} else if (std::fabs(forwardSpeed) < kSteerDirectionWindow) {
			if (forwardSpeed < -kSteerDirectionDeadband) {
				m_steerReversed = true;
			} else if (forwardSpeed > kSteerDirectionDeadband) {
				m_steerReversed = false;
			}
		}
	}
	// 保険: パワースライドで車が回ると、凍結中に前進成分の符号が替わり、離した後も向きが逆のまま残る(窓も符号の通過も来ないため)。
	// パワースライドのボタンを押していないまま、前進成分の符号が向きと食い違う状態(絶対値がkSteerInsuranceMinSpeed以上)が、
	// kSteerInsuranceFramesフレーム(評価したフレームで連続)続いたら、向きを前進成分の符号に合わせる。
	// 長さ(kSteerInsuranceFrames=10): 長いほど、食い違いに気づくまで逆向きに回る時間が延びる(ランダム入力で逆向きに回る最長は、保険4で7フレーム、保険10で13フレーム。上限30のとき)。
	// 実機で4と10を比べて10に決めた(ユーザー判断。経緯と計測はdocs/experiments/steering/README.md 12章)。
	if (psFrozen) {
		m_steerMismatchFrames = 0;
	} else {
		const bool mismatch = (m_steerReversed && forwardSpeed > kSteerInsuranceMinSpeed) || (!m_steerReversed && forwardSpeed < -kSteerInsuranceMinSpeed);
		if (!mismatch) {
			m_steerMismatchFrames = 0;
		} else if (++m_steerMismatchFrames >= kSteerInsuranceFrames) {
			m_steerReversed = (forwardSpeed < 0.0f);
			m_steerMismatchFrames = 0;
			++m_steerInsuranceFireCount;
			m_steerInsuranceLastFwd = forwardSpeed;
		}
	}
	return m_steerReversed ? -1.0f : 1.0f;
}

bool Car::IsGrounded() const
{
	// NOTE(修正): 最初のバージョンでは自己交差を避けるため、車体自身の底面のすぐ下からレイを
	// 開始していたが、これは車が実際に床の上に静止した瞬間に破綻した。隙間がゼロ(あるいは通常の
	// 静止接触が落ち着く先であるごくわずかな負の隙間)の場合、その「車のすぐ下」の点は既に床の
	// 衝突ボックスの内部に入ってしまっており、これはヒットとして検出されない -- そのため、
	// 実際には接地しているにもかかわらずIsGrounded()は常にfalseになっていた。
	// IPhysicsWorld::Raycastが特定のボディを除外できるようになった今は、代わりに車自身の
	// 中心から真っすぐレイを飛ばし、車自身を無視するよう指定すればよい。もろいイプシロン値は
	// もう不要。
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return false;
	}

	const Vector3 pos = m_physicsWorld->GetPosition(m_body);
	const float halfHeight = m_size.y * 0.5f;
	return m_physicsWorld->Raycast(pos, Vector3(0.0f, -1.0f, 0.0f), halfHeight + m_groundCheckDistance, m_body);
}

void Car::GetSuspensionRayOffsets(Vector3 offsets[4]) const
{
	// 車種(CarType.h)の車輪接続点(RocketSimのCarConfig.cpp)を、ヒットボックス中心基準の車体ローカル座標(m)にしたもの。
	// 高さは車体中心(レイは車体中心の高さから真下へ出る)。Breakoutは前(±0.267, +0.390)、後(±0.350, -0.483)m。
	// 並び順は 0=右前, 1=左前, 2=右後, 3=左後。
	const CarTypeConfig& type = CarTypes::Current();
	offsets[0] = Vector3(+type.frontLat, 0.0f, +type.frontFwd);
	offsets[1] = Vector3(-type.frontLat, 0.0f, +type.frontFwd);
	offsets[2] = Vector3(+type.backLat, 0.0f, type.backFwd);
	offsets[3] = Vector3(-type.backLat, 0.0f, type.backFwd);
}

int Car::CountWheelsGrounded(Vector3* outSurfaceNormal) const
{
	// NOTE(追加): ボックスの底面の各角から1本ずつレイを飛ばす(この車には独立したホイールの
	// ジオメトリがないため、4つのホイール位置の代わりとしている)。それぞれ車の*ローカル*-Up方向
	// (ワールド-Yではなく)に沿って飛ばす -- ここが重要で、ローカル-Upなら車の実際の傾きに合わせて
	// レイが正しく扇状に広がる。そのため、片方の縁/角だけで静止している車は、実際に触れている
	// 角からのみヒットが得られ、4つ全部からは得られないようになる。
	//
	// NOTE(修正): 最初のバージョンでは各レイをホイールの角ちょうどから開始していた。通常の
	// 静止状態では、その角は地面の表面にほぼぴったり乗っている -- これはまさにIsGrounded()が
	// 最初に踏んだ「レイの原点が既にターゲット表面上/内部にあり、ヒットとして検出される進入交差が
	// 発生しない」という問題と同じもの(上記のIsGrounded()自身のNOTEを参照)。そのため、
	// CountWheelsGrounded()は4つの角すべてで平らかつ直立している車に対してさえ0/4を報告して
	// いた。各レイを角より少し上のマージン(m_wheelRayStartMargin)から開始させることで、
	// 地面の外側に確実にある実際の開始点を与える。これはIsGrounded()が既に使っている修正
	// (地面の上にある点からレイキャストする、地面上の点からではなく)と同じ考え方。
	// m_wheelRayStartMarginとm_wheelRayCheckDistanceは、IsGrounded()自身の
	// m_groundCheckDistanceよりも意図的にタイトにしてある -- この判定は、わずかにでも傾いている
	// 車(4つの角すべてが本当には接地していない状態)を捉えるために存在するものなので、ここで
	// 寛容な許容値を設定してしまうとその目的が台無しになる。
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return 0;
	}

	const Vector3 pos = m_physicsWorld->GetPosition(m_body);
	const Quaternion rot = m_physicsWorld->GetRotation(m_body);
	const Vector3 localDown = Vector3::Transform(Vector3(0.0f, -1.0f, 0.0f), rot);

	// NOTE(変更・力ベースの面追従、段階1、2026-10-24): レイの位置と長さはRocketSimのもの(GetSuspensionRayOffsets/GetRsRayLength。値は車種=CarType.h)。
	// レイは車体中心の高さから出る(余白0)ので、上のコメントの「地面の上にある点から撃つ」条件は、車体中心が常に地面より高い
	// (静止時にBreakoutで約0.29m)ことで満たされる。
	Vector3 wheelLocalOffsets[4];
	GetSuspensionRayOffsets(wheelLocalOffsets);

	int count = 0;
	Vector3 normalSum = Vector3::Zero;
	for (int wi = 0; wi < 4; ++wi) {
		const Vector3 rayOrigin = pos + Vector3::Transform(wheelLocalOffsets[wi], rot);
		Vector3 hitNormal;
		if (m_physicsWorld->Raycast(rayOrigin, localDown, GetRsRayLength(wi), m_body, &hitNormal)) {
			count++;
			normalSum += hitNormal;
		}
	}

	// NOTE(追加): 上のヘッダコメント参照 -- 各ホイールのヒット法線を平均することで、一部の
	// ホイールしか接地していない場合(例えば湾曲したランプの遷移中で、4つのホイールが曲がり角を
	// またいでそれぞれわずかに異なる法線を見ている場合など)でも「これはどんな面か」の妥当な
	// 推定が得られる。
	if (outSurfaceNormal && count > 0 && normalSum.LengthSquared() > 0.0001f) {
		normalSum.Normalize();
		*outSurfaceNormal = normalSum;
	}

	return count;
}

void Car::ApplySuspension(float deltaSeconds)
{
	if (!m_suspensionEnabled || !m_physicsWorld || m_body == INVALID_RIGID_BODY || deltaSeconds <= 0.0f) {
		return;
	}

	const Vector3 pos = m_physicsWorld->GetPosition(m_body);
	const Quaternion rot = m_physicsWorld->GetRotation(m_body);
	const Vector3 localDown = Vector3::Transform(Vector3(0.0f, -1.0f, 0.0f), rot);
	const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
	const Vector3 angVel = m_physicsWorld->GetAngularVelocity(m_body);

	// NOTE(全面更新・力ベースの面追従、段階1、2026-10-24): ばね・ダンパーと押し付け力をRocketSimの式にした
	// (btVehicleRL::updateSuspension btVehicleRL.cpp:270-303、Car::_UpdateWheels Car.cpp:485-496。RLの有志による逆解析で、公式ではない)。
	// 旧実装(静止長0.015m・剛性800・ダンパー30・上限60m/s^2、押し付けは2輪以上でmin(1,輪数/3)倍)は削除した。
	// ・レイはGetSuspensionRayOffsets()の4点から、車体のローカル下方向へGetRsRayLength(wi)(Breakoutは前0.407m・後0.422m)。
	// ・トレース長(レイの原点から路面まで)がGetRsRestTrace(wi)(Breakoutは前0.312m・後0.327m)未満になった分が圧縮。力 = 圧縮 x 剛性 x invContactDot
	//   (invContactDot = 1 / (路面法線と車体のUpの内積)、0.1以下なら10)。ダンパーは接触点の速度の法線成分(invContactDot倍)に、
	//   近づくとき圧縮用(25)、離れるとき伸び用(40)。車輪ごとの荷重配分は前0.1986・後0.3015(RocketSimの前35.75/後54.265を質量180で割った値)。
	//   下向き(路面を引く)の力は出さない。接触点にインパルスとして加える。
	//   式はRocketSimと同じ形で、長さをm(RocketSimはBT単位=0.5m)で扱う。BT単位の剛性500・ダンパー25/40・配分は、
	//   m単位でもそのまま同じ値になる(加速度[m/s^2] = 配分 x (剛性 x 圧縮[m] - ダンパー x 速度[m/s]) と計算できるため)。
	// ・押し付け力: 1輪でも接地していれば、接地輪の法線の平均方向(路面へ向かう向き)に、重力相当(m_stickyAccel=6.5)の
	//   (0.5 + (スロットルあり、または|前進速度|>0.25m/s のとき 1-|法線y|))倍。
	// RocketSimの追加の押し戻し(m_extraPushback)は試作で改善が限定的だったため入れていない。
	Vector3 wheelLocalOffsets[4];
	GetSuspensionRayOffsets(wheelLocalOffsets);

	int hits = 0;
	Vector3 normalSum = Vector3::Zero;
	Vector3 stickyImpulse = Vector3::Zero;
	for (int wi = 0; wi < 4; ++wi) {
		const Vector3 rayOrigin = pos + Vector3::Transform(wheelLocalOffsets[wi], rot);
		Vector3 hitNormal;
		float hitDistance = 0.0f;
		if (!m_physicsWorld->Raycast(rayOrigin, localDown, GetRsRayLength(wi), m_body, &hitNormal, &hitDistance)) {
			continue;
		}
		hits++;
		normalSum += hitNormal;

		const float compression = GetRsRestTrace(wi) - hitDistance;
		if (compression <= 0.0f) {
			continue;
		}
		const Vector3 contactPoint = rayOrigin + localDown * hitDistance;
		const Vector3 velocityAtContact = vel + angVel.Cross(contactPoint - pos);
		const float contactDot = hitNormal.Dot(-localDown);
		const float invContactDot = (contactDot > 0.1f) ? (1.0f / contactDot) : 10.0f;
		const float relativeVelocity = hitNormal.Dot(velocityAtContact) * invContactDot;	// 負 = 路面へ近づいている
		const float share = (wi < 2) ? kRsFrontShare : kRsRearShare;
		const float damping = (relativeVelocity < 0.0f) ? m_rsDampingCompression : m_rsDampingRelaxation;
		float accel = share * (m_rsStiffness * compression * invContactDot - damping * relativeVelocity);
		accel = std::max(0.0f, accel);	// 路面を引っ張る方向の力は出さない
		// NOTE(修正・1輪だけで車体を支えて傾いたまま浮く不具合): ばねの力は重心ではなく接触点へ加える。
		// 重心へ加えると、傾いて1輪だけがレイに当たった車が、その1輪のばねで重力を打ち消したままトルクが生じず、
		// 倒れることなく空中に固定される(ヘッドレスで確認)。接触点へ加えれば、片側だけを支える力が自然に車体を傾けて倒す。
		m_physicsWorld->ApplyImpulseAtPoint(m_body, hitNormal * (accel * m_mass * deltaSeconds), contactPoint);
	}

	if (hits >= 1 && normalSum.LengthSquared() > 1e-4f) {
		normalSum.Normalize();
		const Vector3 forward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rot);
		const bool fullStick = m_stickyThrottleHeld || std::fabs(vel.Dot(forward)) > kRsStoppingForwardSpeed;
		const float stickyScale = 0.5f + (fullStick ? (1.0f - std::fabs(normalSum.y)) : 0.0f);
		stickyImpulse = -normalSum * (m_stickyAccel * stickyScale * m_mass * deltaSeconds);
	}

	if (stickyImpulse.LengthSquared() > 0.0f) {
		m_physicsWorld->ApplyImpulse(m_body, stickyImpulse);
	}
}

Vector3 Car::ComputeSteerFeedforward(const Vector3& currentNormal, const Vector3& lateralAxis)
{
	// 理由コードと診断値を残して0を返す(Car.hのComputeSteerFeedforwardのコメント参照)。
	auto finish = [this](int reason, float angleDeg, float distance) {
		m_steerFFReason = reason;
		m_steerFFAngleDeg = angleDeg;
		m_steerFFDistance = distance;
		m_steerFFRate = 0.0f;
		if (reason >= 0 && reason < 6) {
			++m_steerFFCounts[reason];
		}
		return Vector3::Zero;
	};

	if (!m_steerFFEnabled || !m_physicsWorld || m_body == INVALID_RIGID_BODY || currentNormal.LengthSquared() < 1e-6f) {
		return finish(5, 0.0f, 0.0f);
	}
	Vector3 n = currentNormal;
	n.Normalize();

	// 面に沿った(接線方向の)速度。進む向き(後退中は後ろ向き)へ先読みする。
	const Vector3 velocity = m_physicsWorld->GetLinearVelocity(m_body);
	const Vector3 tangential = velocity - n * velocity.Dot(n);
	const float tangentialSpeed = tangential.Length();
	if (tangentialSpeed < m_steerFFMinSpeed || tangentialSpeed < 1e-4f) {
		return finish(3, 0.0f, 0.0f);
	}
	const Vector3 direction = tangential / tangentialSpeed;

	// 実際の先読み距離。回る速さは「角度差 / (この距離 / 接線速度)」で求める(上限で頭打ちになっても
	// 距離と時間の対応が崩れないように、先読み時間ではなく実際の距離から時間を逆算する)。
	const float distance = std::min(tangentialSpeed * m_steerFFLookAheadTime, m_steerFFMaxDistance);
	if (distance < 0.02f) {
		return finish(3, 0.0f, distance);
	}

	// 凹んだカーブでは、接線方向 d 先の面は接線から約 d^2/(2R) 上にある(曲率ピークのR=1.15〜1.45mで、
	// d=0.8mなら約0.22〜0.28m)。始点を面の手前に置くため、車体中心(接地面の約0.19m上)から
	// m_steerFFRayLift だけ持ち上げる(既定0.6m => 面から約0.79m上。上の約0.28mを十分に上回る)。
	const Vector3 origin = m_physicsWorld->GetPosition(m_body) + direction * distance + n * m_steerFFRayLift;
	Vector3 hitNormal = Vector3::Zero;
	if (!m_physicsWorld->Raycast(origin, -n, m_steerFFRayLength, m_body, &hitNormal, nullptr) || hitNormal.LengthSquared() < 1e-6f) {
		return finish(1, 0.0f, distance);
	}
	hitNormal.Normalize();
	if (hitNormal.Dot(n) < 0.0f) {
		hitNormal = -hitNormal;	// レイは面の表側から当たる想定。裏向きに返された場合は現在の面と同じ側へ揃える
	}

	const float angle = std::acos(std::clamp(n.Dot(hitNormal), -1.0f, 1.0f));
	const float angleDeg = angle * (180.0f / PI);
	if (angleDeg > m_steerFFMaxAngleDeg) {
		return finish(2, angleDeg, distance);	// 正面の壁・ゴール穴の縁・ボールなど。カーブの続きではない
	}
	if (angleDeg < m_steerFFDeadZoneDeg) {
		return finish(4, angleDeg, distance);
	}
	Vector3 axis = n.Cross(hitNormal);
	const float axisLength = axis.Length();
	if (axisLength < 1e-5f) {
		return finish(4, angleDeg, distance);
	}
	axis /= axisLength;

	// 面の法線が回る速さ[rad/s]のうち、車体の横軸まわりの成分だけを使う。
	const float rate = angle * tangentialSpeed / distance;
	const float lateralRate = axis.Dot(lateralAxis) * rate * m_steerFFGain;
	m_steerFFReason = 0;
	m_steerFFAngleDeg = angleDeg;
	m_steerFFDistance = distance;
	m_steerFFRate = lateralRate;
	++m_steerFFCounts[0];
	return lateralAxis * lateralRate;
}

void Car::ApplyLookAheadDeflection(float deltaSeconds)
{
	m_lookAheadNormal = Vector3::Zero;
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY || deltaSeconds <= 0.0f) {
		return;
	}

	const Vector3 velocity = m_physicsWorld->GetLinearVelocity(m_body);
	const float speed = velocity.Length();
	if (speed < m_lookAheadMinSpeed) {
		return;
	}
	const Vector3 direction = velocity / speed;

	// 前輪の少し先(m_lookAheadOriginAheadOfFrontWheel)から、走行面から一定の高さ(m_lookAheadRayHeight)で進行方向へレイを飛ばす(Car.hの該当コメント参照)。
	const CarTypeConfig& type = CarTypes::Current();
	const Vector3 origin = m_physicsWorld->GetPosition(m_body)
		+ direction * (type.frontFwd + m_lookAheadOriginAheadOfFrontWheel) - m_adhesionRefNormal * std::max(0.0f, type.restCentre - m_lookAheadRayHeight);
	Vector3 hitNormal = Vector3::Zero;
	float hitDistance = 0.0f;
	if (!m_physicsWorld->Raycast(origin, direction, m_lookAheadDistance, m_body, &hitNormal, &hitDistance)) {
		return;
	}
	if (hitNormal.Dot(direction) > 0.0f) {
		hitNormal = -hitNormal;	// 進行方向と逆(=車側)を向かせる
	}
	// 現在の走行面から大きく傾いた面(正面の壁・ボール・ゴール柱など)は、ランプの継ぎ目ではないので
	// 対象外にする(約60度以内のカーブの続きだけを扱う)。
	if (hitNormal.Dot(m_adhesionRefNormal) < 0.5f) {
		return;
	}
	const float approach = -direction.Dot(hitNormal);
	if (approach <= 0.02f) {
		return;
	}

	// 衝突までの時間で割った分だけ今フレームで回す(毎フレーム再計算するので、衝突の瞬間に
	// ちょうど面に沿う向きへ収束する)。
	m_lookAheadNormal = hitNormal;	// 車体の向きの目標にも使う(ApplySteeringへ渡す目標。Update()参照)
	const float timeToHit = std::max(hitDistance / speed, deltaSeconds);
	const float fraction = std::min(1.0f, m_lookAheadGain * deltaSeconds / timeToHit);
	Vector3 newDirection = direction + hitNormal * (approach * fraction);
	if (newDirection.LengthSquared() < 1e-6f) {
		return;
	}
	newDirection.Normalize();
	m_physicsWorld->SetLinearVelocity(m_body, newDirection * speed);

	// 速度を回した分だけ「速度が揃っている面法線」も回す(この後の吸着処理での二重回頭の防止)。
	const Vector3 axis = direction.Cross(newDirection);
	const float axisLength = axis.Length();
	if (axisLength > 1e-6f) {
		const float angle = std::acos(std::clamp(direction.Dot(newDirection), -1.0f, 1.0f));
		const Quaternion rotation = Quaternion::CreateFromAxisAngle(axis / axisLength, angle);
		m_adhesionRefNormal = Vector3::Transform(m_adhesionRefNormal, rotation);
		m_adhesionRefNormal.Normalize();
	}
}

bool Car::AreWheelsGrounded() const
{
	// NOTE(追加): 実物のRLでは、フルグリップでの走行およびダブルジャンプの補充には4つの
	// ホイールすべての接地が必要。それより少ない場合(「車体自体が縁/角の上に乗っていて、
	// 4つの角のレイのどれもヒットしていない」場合も含む)は、走行中ではなく滑走中とみなす。
	// CountWheelsGrounded()を参照。
	return CountWheelsGrounded() == 4;
}

bool Car::IsWheelsDown(const Vector3& referenceUp) const
{
	// NOTE(追加): Phase 6 エアロール。なぜ厳密な「正立しているか」のテストではなく内積ベースの
	// チェックを使うのかはm_wheelsDownThresholdを参照 -- 多少の傾きでも「走行できる程度には
	// ホイールが下を向いている」とみなす。referenceUpは以前は常にワールドUpだった
	// (このメソッドについてのCar.hのNOTEを参照)が、今は壁/天井でも機能するよう一般化した。
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return false;
	}
	const Quaternion rot = m_physicsWorld->GetRotation(m_body);
	const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);
	return up.Dot(referenceUp) > m_wheelsDownThreshold;
}

void Car::ApplyJump(const CarInput& input, float deltaSeconds, const Vector3& forward, const Vector3& right, const Vector3& up)
{
	// NOTE(更新): 実物のRLに合わせた可変高度の地上/空中ジャンプ+ダブルジャンプ:
	// スペースキーを軽くタップすると初期の m_jumpSpeed による「ポン」という一発だけ発生する。
	// 押し続けると、ジャンプ開始から最大 m_jumpMaxHoldDuration 秒まで追加の上向きの力
	// (m_jumpHoldForce)が加わり続けるため、長く押し続けるほどその上限まで高くジャンプできる。
	// m_jumpHoldTimerがこれを追跡する: -1は「現在ジャンプ中でない」ことを意味し、ジャンプが
	// 開始すると0からカウントアップする。
	//
	// ダブルジャンプ: 実物のRLでは「空中にいる一区間」につき合計2回までジャンプ可能で、地上・
	// 空中を問わずどんな組み合わせでも使える(例えば足場から一度もスペースを押さずに歩いて
	// 落ちた場合でも、空中でのジャンプが1回分残っている)。これは車が再び地面に触れた瞬間に
	// 補充される。m_doubleJumpAvailableがそれをモデル化しており、AreWheelsGrounded()が
	// trueである(単なるIsGrounded()ではない -- そのメソッド自身のコメント参照。縁/角の上に
	// 乗っている車は補充されるべきではない)フレームでは毎フレーム補充され、ホイール接地して
	// いない状態でのいずれかの押下によって消費される。地上ジャンプと異なり、ダブルジャンプは
	// ホールドによるブーストのない固定の一発ジャンプ -- m_jumpHoldTimerは即座に上限値に
	// セットされるため、下記のホールド力分岐は決して発火しない。これは実物のRLのダブルジャンプ
	// にも可変高度がないことと一致する。
	//
	// NOTE(追加): フリップ/ドッジ。実物のRLでは、この同じ空中2回目のジャンプが、押された
	// 瞬間に方向入力(前後左右、あるいは斜めの組み合わせ)が保持されていれば単なる一発ではなく
	// フリップになる。方向が何も保持されていなければ、下記の通り単なるダブルジャンプの一発と
	// なる。ここで発生する実際のダッシュ+回転についてはApplyFlip()を参照。
	const bool jumpHeld = input.jump;
	// NOTE(追加): touchingGroundは「ボディが何らかの形で地面の上/近くに乗っている」という
	// 一般的なチェック(中心からワールド空間で真下にレイを飛ばすため、逆さまでも機能する) --
	// これは下記のセルフライト分岐のゲート用にのみ使う。wheelsGroundedは厳密な4輪チェック
	// (AreWheelsGrounded()参照)で、それ以外のすべて -- ダブルジャンプの補充や、通常の地上
	// ジャンプかダブルジャンプ/フリップかの選択 -- に使う。
	const bool touchingGround = IsGrounded();
	const bool wheelsGrounded = AreWheelsGrounded();
	if (wheelsGrounded) {
		m_doubleJumpAvailable = true;
		// NOTE(追加): フリップタイムアウトのリセット。4輪すべてで着地する(床、天井、あるいは
		// ホイールのレイがヒットしうるその他の何か -- AreWheelsGrounded()参照)ことは
		// まっさらな状態への区切りとなる: それ以前に走っていたカウントダウンは、この新しい
		// 空中区間にはもはや適用されない。
		// NOTE(修正・フリップ猶予1.25秒が機能していなかった不具合): 地上ジャンプの直後は、車がまだ
		// 浮き上がり切っておらず車輪のレイが路面を捉えているため、この条件が数フレーム真になる。
		// 以前はその間も無条件にm_groundJumpHoldActiveをfalseへ戻していたため、ホールド上限/リリース時に
		// 「猶予カウントダウンを開始する」処理(下記)が一度も実行されず、フリップ猶予が決して始まらなかった
		// (実測: 0.2秒ジャンプの1.35秒後・空中でもフリップが出ていた)。ジャンプ直後(m_recentJumpTimer
		// が動いている間)は、この区切りとしてのリセットを行わない。
		if (m_recentJumpTimer < 0.0f) {
			m_flipTimeoutTimer = -1.0f;
			m_groundJumpHoldActive = false;
		}
	}

	if (!jumpHeld) {
		// NOTE(追加): フリップタイムアウト。実物のRLでは、ダブルジャンプ/フリップは無期限に
		// 使えるわけではない -- *地上*ジャンプを押して離すとカウントダウン
		// (m_flipTimeoutDuration)が開始し、それが切れると未使用でもダブルジャンプが失効する。
		// ここでのリリースはまさにそのリリースの瞬間だが、実際に地上ジャンプのホールドウィンドウが
		// 進行中だった場合(m_groundJumpHoldActive)に限る -- 足場から歩いて落ちた場合や
		// ジャンプを一度も押さずに空中へ弾き飛ばされた場合はこのカウントダウンを開始する
		// べきではなく、これは「受動的に落下している間はタイムアウトしない」という例外と
		// 一致する。m_groundJumpHoldActiveは下記の地上ジャンプ分岐からしかtrueにならないため、
		// この例外は個別に追跡する必要なく自然に成立している。
		if (m_groundJumpHoldActive) {
			m_flipTimeoutTimer = m_flipTimeoutDuration;
			m_groundJumpHoldActive = false;
		}
		// リリースされた(あるいは一度も押されていない): 進行中のホールドウィンドウがあれば
		// 終了させる。以降の押下で新しいジャンプが始まる(ホイール接地していれば地上ジャンプ、
		// そうでなければ利用可能な場合にダブルジャンプ/フリップ)。
		m_jumpHoldTimer = -1.0f;
		return;
	}

	if (m_jumpHoldTimer < 0.0f) {
		// このフレームで新しく押された(m_jumpHoldTimerはリリースによってリセットされたか、
		// あるいはこれが本当に最初のフレーム)。
		if (touchingGround && !IsWheelsDown(Vector3(0.0f, 1.0f, 0.0f))) {
			// NOTE(追加): 地面の上で逆さまあるいは横倒しの状態でスタックしている場合
			// (IsWheelsDown()参照): ジャンプは代わりに直立へ向けたセルフライトの回転を
			// トリガーする。touchingGroundを使う(wheelsGroundedではなく)のは、逆さまの車の
			// ホイールレイは地面から離れる方向を向いており(反転時、ローカル-Upはワールド+Yに
			// なる)、決して接地として検出されないため。(touchingGroundでさえ接触を検出
			// できないケースのために、この同じリカバリの完全自動版も存在する -- Update()の
			// スタックタイマーチェックを参照。)
			//
			// NOTE(追加): ここでは意図的にワールドUpを渡している。Update()が他の箇所で今使って
			// いる壁/天井対応の面法線ではない -- このチェックが意味するのは「車が壊れた姿勢で
			// 着地したか」(ワールド相対の概念で、セルフライト自身のワールドUpによる停止条件と
			// 一致する)であり、「今触れている面で走行可能な状態か」ではない。
			StartSelfRight(forward, up);
			m_jumpHoldTimer = m_jumpMaxHoldDuration;
		} else if (wheelsGrounded) {
			// NOTE(修正): 以前は `Vector3(vel.x, m_jumpSpeed, vel.z)` だった -- 車が実際に
			// どちらを「上」として向いているかに関わらず、速度の*ワールド*Y成分をm_jumpSpeedへ
			// 決め打ちで置き換えていた。床の上では正しい(そこではup == ワールドYだから)が、
			// それ以外の場所ではすべて誤りだった: 壁の上では壁から離れる方向ではなくワールド
			// 空間で上向きに車を発射してしまい、天井の上では*正の*ワールドY速度を加えてしまう
			// -- つまり天井にさらに食い込む方向で、天井ジャンプが本来すべきことの正反対になる。
			// velを車の実際の`up`に沿った成分へ分解し、その成分だけを置き換える(接線方向の
			// 残りはそのまま保持する、以前と同様)ことで、正しく一般化されており、床の上では
			// 完全な無変化となる。
			const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
			const Vector3 tangentialVel = vel - up * vel.Dot(up);
			m_physicsWorld->SetLinearVelocity(m_body, tangentialVel + up * m_jumpSpeed);
			m_jumpHoldTimer = 0.0f;
			// *地上*ジャンプのホールドウィンドウが現在アクティブであることを示すマーク。これに
			// より、それが終了した時点(リリースまたはホールド上限 -- 下記の両方の箇所を参照)で
			// フリップタイムアウトのカウントダウンが開始する。
			m_groundJumpHoldActive = true;

			// NOTE(修正): m_recentJumpTimerを開始する(Update()でのその使用箇所を参照)ことで、
			// ホイールのレイキャストが何を報告していようと、次の数フレームはcanDriveを強制的に
			// falseにする。
			//
			// これは以前、代わりにm_wheelsGroundedGraceTimerを既に「期限切れ」であるかのように
			// 強制する方式を取っていたが、実際にはうまく機能しなかった: Update()自身の
			// グレースタイマーのブロックは毎フレームApplyJumpより*前に*実行され、そのフレームで
			// 生のwheelsGroundedレイキャストがまだtrueであれば無条件にタイマーを0へリセットする
			// -- これはジャンプ直後の数フレームでは典型的にまだtrueのままである(車が
			// m_rsRayLength(旧m_wheelRayCheckDistance)をクリアするほどまだ十分に上昇していないため)。そのため、
			// 強制した値はそれが効果を発揮する前に静かに捨てられてしまい、canDrive/
			// ApplySteeringは意図した抑制ウィンドウのほぼ全期間、あるいは全期間にわたって回転を
			// 制御し続けてしまっていた(これが修正しようとしていた「ジャンプ直後にエアピッチが
			// 争われる」という症状)。m_recentJumpTimerはそのリセットロジックが実行される
			// *前に*チェック・消費される(Update()を参照)ため、同じようにつぶされることはない。
			m_recentJumpTimer = 0.0f;
			PublishCarEvent(GameEvents::Type::CarJump, m_body, m_physicsWorld->GetPosition(m_body), up, m_jumpSpeed);
		} else if (m_doubleJumpAvailable) {
			m_doubleJumpAvailable = false;
			m_jumpHoldTimer = m_jumpMaxHoldDuration;
			// ダブルジャンプ/フリップのチャージは消費された -- 失効に向けて走っていた
			// カウントダウンはもはや何の意味も持たないので、失効させるものが何も残っていない
			// 期限に向けてカウントダウンさせ続けるのではなく、停止させる。
			m_flipTimeoutTimer = -1.0f;

			// NOTE(更新): フリップの方向/軸は、保持されているスロットル/ステアリングの値から
			// (単なる符号だけでなく)直接ブレンドする。これにより、斜めのWASD組み合わせ
			// (例: W+D)は、単純にどちらか一方の軸が強く押されたほうへスナップするのではなく、
			// 適切にブレンドされたダッシュ方向と回転軸を生み出す。実物のRLのドッジ方向は
			// 連続的な0-360度のアナログスティック角度から来るが、実戦的には8つの基本方向
			// (前後・左右・斜め)に帰着する。WASDはデジタル入力なので、2つのキーを同時に
			// 押すことで、下記で正規化した後にはそれらと同じ45度の斜め方向にちょうど乗る
			// ため、これは真のアナログ入力を必要とせずにその8方向システムを再現している。
			// NOTE(修正): ここでは以前input.throttleを使っていた -- しかし
			// CarInput::aerialPitch(コントローラーの加速/後退トリガーをエア回転から分離する
			// ために追加された。その専用コメントを参照)により、throttleはスティックが中央でも
			// トリガーの保持だけでゼロでなくなり得るし、逆にトリガーなしでスティックを倒す
			// ことも起こり得る。ここでthrottleを使うと、コントローラーのフリップ方向検出/
			// ブレンドが全く誤った入力を追いかけてしまっていた: ダブルジャンプ中にトリガーを
			// 保持している(スティック入力なし)と意図せず方向性のドッジが発生し、逆にトリガー
			// なしでスティックを押すと単なる一発のポップしか発生しなかった。aerialPitchは
			// エアリアルに関するあらゆる場面での正しい「前後」信号であり、ApplyAirControlが
			// 既にそれをそのために読んでいるのと一致する。
			const float absAerialPitch = std::fabs(input.aerialPitch);
			const float absSteering = std::fabs(input.steering);
			if (absAerialPitch < 0.1f && absSteering < 0.1f) {
				// 方向が何も保持されていない: 単なるダブルジャンプ。地上ジャンプと同じ初速(m_jumpSpeed)を、
				// 現在の速度へ車のupに沿って加算する(置き換えではない。下のNOTE参照)。
				// NOTE(修正・調査対応): 方向入力なしのダブルジャンプも、垂直速度を置き換えず*加算*する
				// (RocketSim: applyCentralImpulse(up * JUMP_IMMEDIATE_FORCE))。落下中(例: vy=-2.5)に
				// 押すと、旧実装は+3.3へ置き換えて+5.8m/s上向きに加速していたが、本来は+0.4程度まで
				// 落下が弱まるだけ。
				const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
				m_physicsWorld->SetLinearVelocity(m_body, vel + up * m_jumpSpeed);
				PublishCarEvent(GameEvents::Type::CarDoubleJump, m_body, m_physicsWorld->GetPosition(m_body), up, m_jumpSpeed);
			} else {
				// NOTE(全面更新・STEP5/6「フリップ回転とキャンセルをRocketSim準拠へ」): 入力(前後=aerialPitch、
				// 左右=steering)を単位ベクトル化したdodgeFwd/dodgeSideから、ダッシュ(水平速度の加算)と回転
				// (ApplyFlipの角加速度)の両方を作る。少なくとも片方は0.1以上(上の分岐条件)なので長さは0にならない。
				const float inputLength = std::sqrt(input.aerialPitch * input.aerialPitch + input.steering * input.steering);
				const float rawDodgeFwd = input.aerialPitch / inputLength;
				const float rawDodgeSide = input.steering / inputLength;

				// --- ダッシュ(速度への水平加算。詳細は下記) ---
				// NOTE(全面修正・調査「フリップで上方向に加速する/その場に留まらない」対応): ロケット
				// リーグのフリップ(ドッジ)の移動は水平方向のみ。RocketSim(Car::_UpdateDoubleJumpOrFlip、
				// RLの有志による逆解析)に合わせ、(1)現在速度の置き換えではなく水平面上の速度を
				// *加算*する、(2)方向は車の前方向を水平面へ潰したもの(機首が上を向いていても上へは
				// 飛ばない。垂直方向の速度には一切触れない)、(3)大きさは前方5m/s・横5〜9.5m/s
				// (車速で増加)・後方5.3〜10.2m/s(同)にする。旧実装は`up`に垂直な面内の速度を
				// 12m/sへ置き換えていたため、停止状態で本家の約2.4倍、車速14m/sで前方フリップすると
				// 逆に減速し、さらに機首上げ時は前方向の鉛直成分で上へ飛んでいた(実測)。
				const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
				Vector3 forward2D(forward.x, 0.0f, forward.z);
				Vector3 dodgeDelta = Vector3::Zero;
				if (forward2D.LengthSquared() > 1e-6f) {
					forward2D.Normalize();
					const Vector3 right2D(forward2D.z, 0.0f, -forward2D.x);	// 左手系Y-up: up x forward
					float dodgeFwd = rawDodgeFwd;
					float dodgeSide = rawDodgeSide;
					if (std::fabs(dodgeFwd) < 0.1f) dodgeFwd = 0.0f;
					if (std::fabs(dodgeSide) < 0.1f) dodgeSide = 0.0f;

					const float forwardSpeed = vel.Dot(forward);
					const float speedRatio = std::fabs(forwardSpeed) / m_flipReferenceMaxSpeed;
					// 車の進行方向と逆向きのドッジを「後方」とみなす(ほぼ停止中は入力の符号で判定)。
					const bool dodgeBackwards = (std::fabs(forwardSpeed) < 1.0f)
						? (dodgeFwd < 0.0f)
						: ((dodgeFwd >= 0.0f) != (forwardSpeed >= 0.0f));
					float impulseFwd = dodgeFwd * m_flipImpulseSpeed;
					float impulseSide = dodgeSide * m_flipImpulseSpeed;
					const float forwardMaxScale = dodgeBackwards ? m_flipBackwardSpeedScale : 1.0f;
					impulseFwd *= (forwardMaxScale - 1.0f) * speedRatio + 1.0f;
					impulseSide *= (m_flipSideSpeedScale - 1.0f) * speedRatio + 1.0f;
					if (dodgeBackwards) {
						impulseFwd *= m_flipBackwardScaleX;
					}
					dodgeDelta = forward2D * impulseFwd + right2D * impulseSide;
				}
				m_physicsWorld->SetLinearVelocity(m_body, vel + dodgeDelta);
				m_dodgeCount++;
				m_lastDodgeVelocityBefore = vel;
				m_lastDodgeDelta = dodgeDelta;
				m_lastDodgeForwardY = forward.y;

				// --- 回転(ApplyFlipが角加速度として毎フレーム加える) ---
				// ピッチ成分は前後入力(+右軸周り)、ロール成分は左右入力(-前方軸周り、旧実装の
				// flipAxis = right*pitch + forward*(-steering)と同じ符号)。RocketSimはデッドゾーン
				// 適用前の単位ベクトルを使うため、ここでもrawの値を保持する。
				m_flipPitchWeight = rawDodgeFwd;
				m_flipRollWeight = -rawDodgeSide;
				// キャンセル判定の基準(開始時の前後方向)。前後成分が0(純粋な横フリップ)ならキャンセル不可。
				m_flipInitialPitch = rawDodgeFwd;
				m_flipTimer = 0.0f;
				PublishCarEvent(GameEvents::Type::CarFlip, m_body, m_physicsWorld->GetPosition(m_body),
					Vector3(rawDodgeSide, 0.0f, rawDodgeFwd), dodgeDelta.Length());
			}
		}
		return;
	}

	if (m_jumpHoldTimer < m_jumpMaxHoldDuration) {
		// 既に開始している地上ジャンプのホールドウィンドウ内: ジャンプがそこから始まった面から
		// 離れる方向へ力を加え続ける(初期の一発自身のNOTEを参照 -- 同じ修正、同じ理由: 以前は
		// ワールドYに決め打ちされていたため、壁の上では誤った方向へ、天井の上では全く逆方向へ
		// 押していた)。(ダブルジャンプ/フリップ/セルフライトではここには到達しない。それらは
		// すぐ上でm_jumpHoldTimerを上限へセットしているため。)
		m_jumpHoldTimer += deltaSeconds;
		m_physicsWorld->ApplyImpulse(m_body, up * (m_jumpHoldForce * deltaSeconds));
	} else if (m_groundJumpHoldActive) {
		// NOTE(追加): フリップタイムアウトの別トリガー: 地上ジャンプのホールドウィンドウが
		// (早期にリリースされるのではなく)スペースを保持したままちょうど上限に達した --
		// 仕様の「あるいはホールド上限が経過した後」という代替条件に従い、ここでも
		// カウントダウンを開始する。m_groundJumpHoldActiveによって、これが一度だけ
		// (上限を超えた最初のフレームでのみ)発火し、スペースが保持され続けているその後の
		// フレームでは発火しないようガードされている。
		m_flipTimeoutTimer = m_flipTimeoutDuration;
		m_groundJumpHoldActive = false;
	}
	// else: まだm_jumpMaxHoldDurationを超えて保持されている -- このジャンプ(あるいは
	// ダブルジャンプ/フリップ/セルフライト)は既に「上限一杯」になっているので、スペースが
	// リリースされるまで(上記のjumpHeld == false分岐を参照)これ以上何もしない。
}

void Car::ApplyFlip(float deltaSeconds, const CarInput& input)
{
	// NOTE(全面更新・STEP5/6/10「フリップ回転とキャンセルをRocketSim準拠へ」): RocketSim
	// (Car::_UpdateAirTorque、RLの有志による逆解析。公式値ではない)に合わせ、フリップの回転を
	// 「角速度の固定値の上書き」から「角加速度の積算」へ変更した。
	//  - ピッチ(前後入力)はm_flipPitchAccel(224)、ロール(左右入力)はm_flipRollAccel(260) [rad/s^2]
	//    を、毎フレーム「現在の車の軸」へ加える(開始時固定ではない)。角速度は空中制御と同じ
	//    m_airMaxAngularSpeed(5.5rad/s)で頭打ちになり、約25msで上限に達する。
	//  - 加速は0.65秒(m_flipDuration=FLIP_TORQUE_TIME)で止まり、終了時に角速度はゼロにしない。
	//    以降は通常の空中制御の減衰(ApplyAirControl)で自然に減る。旧実装は10.47rad/sの固定値
	//    (約360度)を0.6秒書き込み、終了時に0へ急停止させていた。
	//  - 現在の角速度を読んで加算するため、着地などの接触で生じた回転を上書きして消さない。
	//  - 車輪が3本以上接地した時点でフリップを終了する(Update()側。RocketSim: isOnGround=3本以上)。
	if (m_flipTimer >= m_flipDuration) {
		m_flipTimer = -1.0f;
		m_flipCancelling = false;
		m_pitchLockTimer = m_flipPitchLockExtraTime;	// 終了後もしばらくピッチ入力を受け付けない
		return;
	}

	const Quaternion rot = m_physicsWorld->GetRotation(m_body);
	const Vector3 right = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), rot);
	const Vector3 forward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rot);
	const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);

	// フリップキャンセル(RocketSim): 開始時の前後方向と逆向きにピッチ入力すると、ピッチ加速度だけが
	// (1 - |入力|)倍になる(アナログ比例。閾値も時間窓も無い)。ロール成分はそのまま。キャンセル
	// 中は空中制御の減衰が有効になり、既に付いたピッチの角速度は減衰して止まっていく。
	// 早く入力するほど、(25msで上限に達する)ピッチ回転が積算される前に止められる。
	const float currentPitchInput = input.aerialPitch;
	float pitchScale = 1.0f;
	m_flipCancelling = false;
	if (m_flipInitialPitch != 0.0f && currentPitchInput != 0.0f
		&& ((m_flipInitialPitch > 0.0f) != (currentPitchInput > 0.0f))) {
		pitchScale = 1.0f - std::min(std::fabs(currentPitchInput), 1.0f);
		m_flipCancelling = true;
	}

	Vector3 angularVelocity = m_physicsWorld->GetAngularVelocity(m_body);
	Vector3 angularAccel = right * (m_flipPitchWeight * m_flipPitchAccel * pitchScale)
		+ forward * (m_flipRollWeight * m_flipRollAccel);
	if (m_flipCancelling) {
		// キャンセル中は空中制御が有効になる(RocketSim: doAirControl)。ヨー/ロールの入力トルクと、軸ごとの減衰を
		// 加える。ピッチは入力トルクが0(pitchTorqueScale=0)なので、ピッチ軸の減衰は常にフルで効く。
		float darDirection = 0.0f;
		if (input.directionalAirRollLeft) { darDirection += 1.0f; }
		if (input.directionalAirRollRight) { darDirection -= 1.0f; }
		const float yawInput = std::clamp(input.airRoll ? 0.0f : input.steering, -1.0f, 1.0f);
		const float rollInput = std::clamp((input.airRoll ? -input.steering : 0.0f) + darDirection, -1.0f, 1.0f);
		angularAccel += up * (yawInput * m_airYawAccel) + forward * (rollInput * m_airRollAccel);
		angularAccel -= right * (m_airPitchDamping * angularVelocity.Dot(right));
		angularAccel -= up * (m_airYawDamping * (1.0f - std::fabs(yawInput)) * angularVelocity.Dot(up));
		angularAccel -= forward * (m_airRollDamping * angularVelocity.Dot(forward));
	}
	angularVelocity += angularAccel * deltaSeconds;
	const float angularSpeed = angularVelocity.Length();
	if (angularSpeed > m_flipMaxAngularSpeed) {
		angularVelocity *= (m_flipMaxAngularSpeed / angularSpeed);
	}
	m_physicsWorld->SetAngularVelocity(m_body, angularVelocity);

	// フリップ中の垂直速度の減衰(Car.hのm_flipZDampのNOTE参照)。RocketSimは物理tick(1/120秒)ごとに
	// 掛けるため、フレーム時間へはべき乗で換算する(フレームレート非依存)。
	if (m_flipTimer >= m_flipZDampStart) {
		Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
		if (vel.y < 0.0f || m_flipTimer < m_flipZDampEnd) {
			vel.y *= std::pow(1.0f - m_flipZDamp, deltaSeconds * 120.0f);
			m_physicsWorld->SetLinearVelocity(m_body, vel);
		}
	}
	m_flipTimer += deltaSeconds;
}

void Car::ApplyAutoRoll(float deltaSeconds, const CarInput& input, int wheelsGroundedCount, const Vector3& wheelSurfaceNormal)
{
	if (!m_autoRollEnabled || !m_physicsWorld || m_body == INVALID_RIGID_BODY || deltaSeconds <= 0.0f) {
		return;
	}
	const bool throttleHeld = std::fabs(input.throttle) > 0.001f || (input.boost && m_boostAmount > 0.0f);
	if (m_autoRollRequiresThrottle && !throttleHeld) {
		return;
	}

	// 揃える先の法線: 車輪が接地していればその計測値、無ければ車体とアリーナの接触法線(世界から車へ向かう向き)。
	Vector3 groundUp;
	if (wheelsGroundedCount > 0) {
		groundUp = wheelSurfaceNormal;
	} else if (!m_physicsWorld->GetRecentCarWorldContact(m_body, m_autoRollContactWindow, &groundUp)) {
		return;
	}
	if (groundUp.LengthSquared() < 1e-6f) {
		return;
	}
	groundUp.Normalize();

	const Quaternion rot = m_physicsWorld->GetRotation(m_body);
	const Vector3 right = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), rot);
	const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);
	const Vector3 forward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rot);

	// 接地面の法線を車のローカル座標で見る。gx/gzは車のUpからどちらへ傾いているか、gyは車のUp方向の成分。
	const float gx = groundUp.Dot(right);
	const float gy = groundUp.Dot(up);
	const float gz = groundUp.Dot(forward);
	// ロール(前方軸周り)とピッチ(右軸周り)を別々に、RocketSimと同じ「1 - cos(傾き)」(90度以上は1)の強さで揃える。
	const float rollLen = std::sqrt(gx * gx + gy * gy);
	const float pitchLen = std::sqrt(gz * gz + gy * gy);
	const float cosRoll = rollLen > 1e-4f ? gy / rollLen : 1.0f;
	const float cosPitch = pitchLen > 1e-4f ? gy / pitchLen : 1.0f;
	const float rollFactor = 1.0f - std::clamp(cosRoll, 0.0f, 1.0f);
	const float pitchFactor = 1.0f - std::clamp(cosPitch, 0.0f, 1.0f);
	// 回転の向き: 角速度wによる点の速度は w x r。前方軸周りの正の回転はUpを-右方向へ、右軸周りの正の回転はUpを前方向へ動かす。
	const float rollSign = (gx > 0.0f) ? -1.0f : 1.0f;
	const float pitchSign = (gz > 0.0f) ? 1.0f : -1.0f;

	Vector3 angularVelocity = m_physicsWorld->GetAngularVelocity(m_body);
	angularVelocity += (forward * (rollSign * rollFactor) + right * (pitchSign * pitchFactor)) * (m_autoRollTorque * deltaSeconds);
	// 行き過ぎ防止: 揃える2軸(前方/右)の角速度成分を減衰させる(ヨー軸は触らない)。
	angularVelocity -= (forward * angularVelocity.Dot(forward) + right * angularVelocity.Dot(right)) * std::min(1.0f, m_autoRollDamping * deltaSeconds);
	const float angularSpeed = angularVelocity.Length();
	if (angularSpeed > m_airMaxAngularSpeed) {
		angularVelocity *= (m_airMaxAngularSpeed / angularSpeed);
	}
	m_physicsWorld->SetAngularVelocity(m_body, angularVelocity);

	// 面へ向かう力(RocketSim: groundDownDir * CAR_AUTOROLL_FORCE)。
	m_physicsWorld->SetLinearVelocity(m_body, m_physicsWorld->GetLinearVelocity(m_body) - groundUp * (m_autoRollForce * deltaSeconds));
}

void Car::UpdateWheelVisuals(float deltaSeconds, const CarInput& input, bool canDrive)
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY || deltaSeconds <= 0.0f) {
		return;
	}
	const Vector3 velocity = m_physicsWorld->GetLinearVelocity(m_body);
	const float forwardSpeed = velocity.Dot(m_lastTrueForward);

	// 前輪の切れ角: 入力(左右)に比例し、速度が上がるほど小さく(最大速度で半分)、走行可能でない間は0へ戻る。
	// 符号は車自身のステアリングと同じ(+入力=右へ旋回=前輪も右へ切る)。
	float targetSteer = 0.0f;
	if (m_wheelSteerVisualEnabled && canDrive) {
		const float speedRatio = std::clamp(std::fabs(forwardSpeed) / std::max(m_maxForwardSpeed, 1.0f), 0.0f, 1.0f);
		targetSteer = std::clamp(input.steering, -1.0f, 1.0f) * m_wheelMaxSteerAngle * (1.0f - 0.5f * speedRatio);
	}
	const float follow = 1.0f - std::exp(-m_wheelSteerSmoothing * deltaSeconds);	// フレームレートに依存しない追従
	m_wheelSteerAngle += (targetSteer - m_wheelSteerAngle) * follow;

	// 転がり: 前進方向の速度/半径[rad/s]。+で前進方向へ転がる(CarModel::DrawのRotationX参照)。
	if (m_wheelSpinVisualEnabled) {
		constexpr float kTwoPi = 6.28318530718f;
		// 1フレームの転がり量は±0.9radで頭打ち(高速でタイヤが逆回転して見える錯視を避ける)。
		const float spinDelta = std::clamp(forwardSpeed / std::max(m_wheelVisualRadius, 0.01f) * deltaSeconds, -0.9f, 0.9f);
		m_wheelSpinAngle = std::fmod(m_wheelSpinAngle + spinDelta, kTwoPi);
	} else {
		m_wheelSpinAngle = 0.0f;
	}
}

void Car::StartSelfRight(const Vector3& forward, const Vector3& up)
{
	// NOTE(修正): ApplyJumpのジャンプトリガーによるリカバリと、Update()の自動スタック検出
	// リカバリの両方から共有されている。生の最短経路軸(up x worldUp、ピッチ成分を含みうる
	// -- 代わりにRight軸周りの回転になる)よりも、車自身のForward軸周りのロールを優先する。
	// この車は幅(m_size.x)よりも長さ(m_size.z)がかなり長いため、ロールはピッチよりも小さい
	// 半径を掃引する -- そのため、回転の途中で角が地面をかすめて、下記のクランプされたホップに
	// 意図しない余分なバウンドが加わる可能性が低くなる。符号は、ロールが実際にUpをワールドUpへ
	// 近づける方向へ動くように選ばれる(一般的な最短経路軸と同じ「up x worldUpのどちら側が
	// Forwardに沿っているか」というロジックを、Forward軸に限定して使っている)。
	const Vector3 idealAxis = up.Cross(Vector3(0.0f, 1.0f, 0.0f));
	Vector3 axis;
	if (idealAxis.LengthSquared() < 0.0001f) {
		// ちょうど真逆さまの状態: どちらのロール方向でも同じように回復する(まっすぐな180度
		// ロール)ので、一貫した方向を選ぶだけでよい。
		axis = forward;
	} else if (std::fabs(forward.y) > m_selfRightForwardVerticalThreshold) {
		// NOTE(追加): 車が鼻先/尾部でバランスを取っている状態(forward自体がほぼ垂直)では、
		// forward軸でのロールは完全に破綻する -- そこではUpは既に水平(垂直なForwardに
		// 直交する)なので、垂直軸周りの回転はUpを水平方向の円で回すだけで、決してワールドUpへ
		// 持ち上げることができない。「車が勝手に回転し続けて実際には全く回復しない」と報告
		// された症状: この軸の選び方は、タイマー付きのセルフライトの回転をその全期間無意味に
		// 空回りさせ、(まだ端で立ったまま)停止し、自動スタックタイマーが再び気づき、同じ
		// 効果のない回転をループで再開させてしまっていた。idealAxis自体はここでは常に
		// well-definedであり(上の分岐が唯一degenerateするケースを既に処理している)、実際に
		// 傾きを減らすことが保証されているため、ロールが役に立たないほどForwardが垂直に
		// 近いときはこちらへフォールバックする。
		axis = idealAxis;
	} else {
		const float rollSign = (idealAxis.Dot(forward) >= 0.0f) ? 1.0f : -1.0f;
		axis = forward * rollSign;
	}
	axis.Normalize();
	m_selfRightAxis = axis;
	m_selfRightTimer = 0.0f;

	// NOTE(修正): m_selfRightJumpSpeed(通常のm_jumpSpeedより弱い)を使う -- このホップは
	// 車が自由に回転できるだけ持ち上げれば十分で、高くジャンプする必要はない。
	//
	// 以前は `Vector3(vel.x, m_selfRightJumpSpeed, vel.z)` -- ワールドYのみのホップだった。
	// 元々の「床の上で逆さま/横倒しで着地した」ケースではそれで問題ない(そこではワールドYが
	// 本当に「床から離れる」方向だから)が、*壁*に対して横倒しで静止している車は、その壁の面から
	// 実際には決して離れることなく、壁の面に沿って上へ滑るだけになってしまい、(上記の軸ロジック
	// によって今は正しく選ばれている)回転がその面に対して無意味に空回りする間、壁に押し付け
	// られたままになりかねない。m_lastSurfaceNormalは、ホイールが最後に実際に触れていた面の
	// 直近に計測された法線(Car.h内のその専用コメント参照)であり、ここでこれを使うことで
	// その面から特に離れる方向へホップし、一般的な床のケース(そこではm_lastSurfaceNormal ==
	// ワールドUp)では厳密に無変化となる。
	const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
	const Vector3 tangentialVel = vel - m_lastSurfaceNormal * vel.Dot(m_lastSurfaceNormal);
	m_physicsWorld->SetLinearVelocity(m_body, tangentialVel + m_lastSurfaceNormal * m_selfRightJumpSpeed);
}

void Car::ApplySelfRight(float deltaSeconds)
{
	// NOTE(更新): ApplyFlip()のように常に固定された全期間を実行するのではなく、車が十分に
	// 直立に近づいたら(m_selfRightStopThreshold)、あるいは安全上限としてm_selfRightMaxDuration
	// が経過したら停止する -- ここでの目標は固定の回転量ではなく「ホイールの上に着地し直す」
	// ことなので、行き過ぎるのは誤りになる。IsWheelsDown()自身の(ずっと緩い、60度の)
	// m_wheelsDownThresholdではなくm_selfRightStopThresholdを使う -- あのしきい値は「走行
	// できる程度に十分直立している」ことだけを必要とするものなので、ここで再利用すると、車が
	// まだ明らかに傾いて見える段階で回転が止まってしまっていた。
	const Quaternion rot = m_physicsWorld->GetRotation(m_body);
	const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);
	if (up.y > m_selfRightStopThreshold || m_selfRightTimer >= m_selfRightMaxDuration) {
		m_physicsWorld->SetAngularVelocity(m_body, Vector3::Zero);
		m_selfRightTimer = -1.0f;
		return;
	}

	// NOTE(修正): 速く回転しながら面の近くにいるとき、ボックスの角が回転の途中でその面を
	// かすめて、最初のm_selfRightJumpSpeedによるホップに加えて、その面から離れる余分な
	// 「バウンド」を拾ってしまうことがある -- これによりセルフライトが意図したより明らかに
	// 高く/速くなってしまう。m_lastSurfaceNormalに沿った速度成分を毎フレームクランプして
	// 抑える(意図したホップ速度を決して超えさせない -- 以前はワールドYのみだった。理由は
	// 上のStartSelfRightの対応する修正を参照)ことで、回転そのものと戦う必要なく、その
	// 蓄積を防いでいる。
	const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
	const float alongNormalSpeed = vel.Dot(m_lastSurfaceNormal);
	if (alongNormalSpeed > m_selfRightJumpSpeed) {
		m_physicsWorld->SetLinearVelocity(m_body, vel - m_lastSurfaceNormal * (alongNormalSpeed - m_selfRightJumpSpeed));
	}

	// NOTE(追加): いきなりフルのm_flipAngularSpeedへスナップし、上記のしきい値を超えた瞬間に
	// ゼロへ切り落とすのではなく、開始時はm_selfRightRampDurationをかけて回転をイーズイン
	// させ、終了間際はm_selfRightStopThresholdの手前m_selfRightEaseOutWindow分の「up.y距離」
	// をかけてイーズアウトさせる -- 「動きが唐突に感じる」「もっと滑らかに収まってほしい」と
	// 報告された。rampDownFactorは0まで完全にではなくm_selfRightMinSpeedFractionへ向けて
	// イーズするため、最後の一区間が這うように遅くなりすぎない。実際の終了は上のハードストップ
	// が引き続き処理する。min()と組み合わせることで、開始と終了のどちらか制約の厳しいほうの
	// エンベロープが優先される、標準的なアタック/リリースエンベロープと同じ考え方。
	const float rampUpFactor = (m_selfRightRampDuration > 0.0f)
		? std::clamp(m_selfRightTimer / m_selfRightRampDuration, 0.0f, 1.0f)
		: 1.0f;
	float rampDownFactor = 1.0f;
	if (m_selfRightEaseOutWindow > 0.0f) {
		const float easeOutStart = m_selfRightStopThreshold - m_selfRightEaseOutWindow;
		if (up.y > easeOutStart) {
			const float t = std::clamp((up.y - easeOutStart) / m_selfRightEaseOutWindow, 0.0f, 1.0f);
			rampDownFactor = 1.0f - t * (1.0f - m_selfRightMinSpeedFraction);
		}
	}
	const float speedFactor = std::min(rampUpFactor, rampDownFactor);

	m_physicsWorld->SetAngularVelocity(m_body, m_selfRightAxis * (m_flipAngularSpeed * speedFactor));
	m_selfRightTimer += deltaSeconds;
}

void Car::ApplyThrottle(float deltaSeconds, float throttleInput, const Vector3& forward, float currentForwardSpeed, float coastDragScale, float coastAcrossScale)
{
	// パワースライドのボタンを押している間は、惰行ブレーキも逆入力のブレーキも飛ばし、スロットルを入力のまま駆動に使う(2026-11-11に確定。実機でA〜Dを比べてDに決定)。
	// 出典: 本家RocketSimの`Car::_UpdateWheels`が、ハンドブレーキのボタンを押している間はブレーキ・惰行の分岐に入らない
	// (「Real throttle is unchanged from the input throttle when powersliding」)。逆入力は逆向きの駆動として効き、ボタンを離した後はこれまでどおり。
	// 本家のもう一つの規則(駆動力・ブレーキ・惰行に縦摩擦の係数0.5〜0.9を掛ける)は入れない: 実機で比べると、係数が加速の重さの原因だった
	// (停止からの発進が0.5秒で約35%遅い)。本家の実機では係数を確かめていない。docs/experiments/powerslide_drive/README.md 9章。
	const bool powerslideHeldNoBrake = m_powerslideHeld;

	if (throttleInput == 0.0f) {
		if (powerslideHeldNoBrake) {
			return;	// ボタンを押している間はスロットル0でも惰行ブレーキ・全ブレーキ無し(横摩擦だけが速度を削る)
		}
		// NOTE(追加): コーストドラッグ: スロットルが保持されていない状態では、一般的なBulletの
		// 地面摩擦だけでは、車を信じられる速さで停止させるには弱すぎた(摩擦力 = 摩擦係数 *
		// 垂直抗力 =~ 0.3 * 300 * 6.5 =~ 585N -> 減速度はわずか約1.95 m/s^2)。これは
		// Bulletの接触摩擦だけで純粋に対処しようとする代わりに、明示的で調整可能なドラッグ
		// インパルスを加えるもの。文書化されたRLの定数に基づくものではない(RL固有のコースト
		// ダウン率について確度の高い参照元がない) -- 意図的に調整可能な値であり、m_brakePower
		// (能動的なブレーキ)よりは弱いが、地面摩擦だけの場合よりは強い。
		//
		// NOTE(修正): 下記のインパルスの大きさは、currentForwardSpeedが小さくなっても
		// スケールダウンしないため、本当に停止間際になると0を行き過ぎて符号が反転する
		// ことがあった -- そしてこれが毎フレーム再適用されるため、車が完全に静止しているはずの
		// 間も小さな持続的な前後の「アイドルジッタ」速度を生んでいた(デバッグオーバーレイでは
		// 静止中にわずかに非ゼロのSpeedとして見えていた)。インパルスを、このフレームで
		// currentForwardSpeedをちょうど0にするために必要な量(インパルス = 質量 * 速度変化)を
		// 超えないようクランプすることで、実際の速度域での通常のコーストダウンは変えずに
		// これを修正する。
		//
		// NOTE(削除・2026-11-09): ここにあった「ブースト中はコーストドラッグを完全にスキップする」分岐は、呼び出し側
		// (Update())がブーストの効いているフレームのスロットルを+1にして渡すようになったので、ブースト中にこの分岐へ
		// 来ることが無くなり、削除した。(以前は、ブーストだけを押すとコーストドラッグの力積がブースト自身の推力を
		// 打ち消して車がほとんど動かなかったため、スキップしていた。)
		if (currentForwardSpeed != 0.0f) {
			const float sign = (currentForwardSpeed > 0.0f) ? -1.0f : 1.0f;
			// NOTE(修正・壁/カーブ中腹で停止したまま降りられない不具合): ヘッドレスRPCで
			// 壁を登った後にアクセルを離すと、急なカーブ面(up.y=0.35、勾配約69度)の上で
			// 4輪接地・速度ほぼ0のまま300フレーム以上固着し続けることを確認した。原因は
			// このコーストドラッグ(約10m/s^2)が、面に沿った重力成分(最大6.5m/s^2)を
			// 毎フレーム打ち消し、車を斜面に「駐車ブレーキ」のように固定していたこと。
			// 転がり抵抗は垂直抗力に比例するので、coastDragScale(面法線のワールドUp成分)
			// を掛け、床では従来通り・壁や急斜面ではほぼ0にして重力で滑り降りられるようにする。
			// 速度の修正(2026-10-24): RocketSimの惰行に合わせる。前進速度が0.25m/s以上なら惰行ブレーキ(全ブレーキの0.15倍=5.25m/s^2)、
			// 0.25m/s未満なら全ブレーキ(Car.h m_coastingBrakeFactor参照)。停止を超えないクランプ(下)はそのまま。
			const float coastBrakeFactor = (std::fabs(currentForwardSpeed) < m_stoppingForwardSpeed) ? 1.0f : m_coastingBrakeFactor;
			// 壁の上の惰行(2026-12-01。Car.hのm_downhillSlipWeightの上のコメント参照): 惰行ブレーキ(0.25m/s以上)だけ、進む向きが落ちる向きに対して
			// 横を向いている分は弱めない。止まる寸前の全ブレーキは今の面の倍率のまま(上り切って止まった車を壁に固定しないため)。
			if (std::fabs(currentForwardSpeed) >= m_stoppingForwardSpeed) {
				coastDragScale = std::max(coastDragScale, coastAcrossScale);
			}
			const float nominalImpulseMagnitude = m_brakePower * coastBrakeFactor * deltaSeconds * coastDragScale;
			const float stopImpulseMagnitude = std::fabs(currentForwardSpeed) * m_mass;
			const float impulseMagnitude = std::min(nominalImpulseMagnitude, stopImpulseMagnitude);
			const Vector3 dragImpulse = forward * (sign * impulseMagnitude);
			m_physicsWorld->ApplyImpulse(m_body, dragImpulse);
		}
		return;
	}

	// NOTE(追加): 要求された方向が車の現在の前進速度の方向と逆の場合、これは加速ではなく
	// ブレーキである。以前はこの関数が両方のケースで同じm_accelPowerカーブを使っていたため、
	// 後退へ切り替える際に緩やかなコーストダウンのように感じられてしまっていた(実際に
	// 後退し始めるまでしばらく前進方向へ滑り続けていた)。ブレーキは今は専用の、より強い
	// m_brakePowerを直接適用する(0へ向けて減速しているのであって最高速度へ近づいている
	// のではないため、飽和カーブは使わない)。
	// NOTE(追加): しきい値をヘアトリガーのイプシロンからm_brakeEngageThreshold(Car.h参照)
	// へ広げた -- 旋回中、ApplyLateralGripは車の向きと実際の速度方向の間の毎フレームの
	// ずれを部分的にしか補正しないため、Wを押し続けていてもcurrentForwardSpeedが1フレーム
	// だけわずかに負に振れることがあり、それがこの分岐を誤発火させて、そのフレームの前進
	// 加速を落としてしまっていた(「A/Dを離すと車が時々止まる」という症状)。
	const bool isBraking = !powerslideHeldNoBrake && ((throttleInput > 0.0f && currentForwardSpeed < -m_brakeEngageThreshold)
		|| (throttleInput < 0.0f && currentForwardSpeed > m_brakeEngageThreshold));

	if (isBraking) {
		const float brakeDirection = (currentForwardSpeed > 0.0f) ? -1.0f : 1.0f;
		const Vector3 brakeImpulse = forward * (brakeDirection * m_brakePower * deltaSeconds);
		m_physicsWorld->ApplyImpulse(m_body, brakeImpulse);
		return;
	}

	// 進みたい方向(前進 or 後退)に応じた最高速度を選ぶ。
	const float targetMaxSpeed = (throttleInput > 0.0f) ? m_maxForwardSpeed : m_maxReverseSpeed;

	// 駆動力の大きさは、本家(RocketSim)の曲線で決める(2026-11-10に確定。実機で旧カーブと比べて本家に決めた)。
	// 出典: RocketSim `RLConst.h`の`DRIVE_SPEED_TORQUE_FACTOR_CURVE`({0:1.0, 1400:0.1, 1410:0.0} [uu/s])と、
	// `Car.cpp`の`_UpdateWheels`(駆動力 = 4輪 x 400uu/s^2 x scale(|前進速度|) = 1600uu/s^2 x scale)。
	// このゲームの単位(1uu=1cm)では 16m/s^2 x scale で、scaleは 速さ0 -> 1.0、(最高速-0.1m/s) -> 0.1、最高速 -> 0 の折れ線(最高速以上は0)。
	// 入力は前進速度の絶対値。最高速は前進がm_maxForwardSpeed、後退がm_maxReverseSpeed。本家の値なので形は変えず、保存項目にもしない。
	// (旧: 最高速の60%までは一定の満額で、そこから線形に下げる形だった。8.5m/s以上は本家より強かった。)
	const float absSpeed = std::fabs(currentForwardSpeed);
	const float endSpeed = std::max(targetMaxSpeed, 0.0f);
	const float kneeSpeed = std::max(endSpeed - kDriveCurveEndWidth, 1e-3f);
	float accelScale;
	if (absSpeed >= endSpeed) {
		accelScale = 0.0f;
	} else if (absSpeed <= kneeSpeed) {
		accelScale = 1.0f + (kDriveCurveKneeScale - 1.0f) * (absSpeed / kneeSpeed);
	} else {
		accelScale = kDriveCurveKneeScale * (endSpeed - absSpeed) / (endSpeed - kneeSpeed);
	}

	const Vector3 impulse = forward * (throttleInput * m_accelPower * accelScale * deltaSeconds);
	m_physicsWorld->ApplyImpulse(m_body, impulse);
}

void Car::ApplyLateralGrip(float deltaSeconds, const Vector3& forward, const Vector3& right, float powerslideAmount, const Vector3& surfaceNormal)
{
	// NOTE(更新): このステップがないと、ステアリングは車の見た目上の向き(Yaw角速度)を
	// 回転させるだけで、線形速度には一切触れない。ApplyThrottleでの前進インパルスは
	// *その瞬間の*forwardベクトルに沿って適用されるため、移動しながら旋回すると、
	// それまでに積み上がった速度は古い向きのまま残り、ボックスは今向いている方向へ走る
	// のではなく、目に見えて横滑りしてしまう。これは、速度*の方向*を車のforward軸
	// (あるいは車が既に後退中ならその逆方向)へ、両者の間の角度差のうちgripFactor分だけ
	// 毎フレーム回転させることでタイヤのグリップをシミュレートする。速度自体はそのまま
	// (回転はベクトルの長さを変えられない)。
	//
	// NOTE(修正): 以前のバージョンはRight軸成分をゼロにし、Forward軸成分はそのまま保持した
	// 上で、結果を元の速度まで再スケールしていた。それはForward成分がそれなりに大きく正の
	// 場合はうまく機能するが、(ステアリングによる)速いヨーがグリップが速度ベクトルを
	// 引きずる速さを追い越すと破綻する: あるフレームでForward速度が小さい、あるいは
	// 負にさえなる場合(向きが実際の進行方向を追い越して振れている場合)、Rightをゼロに
	// して元の速度いっぱいへ再スケールすると、車は新しい向きに対して滑らかに前方へ
	// 再整列するのではなく、フルスピードで*後退*しているかのようにスナップしてしまう
	// -- これは旋回中にスロットルを離すと「逆方向に曲がる」と報告される症状だった。方向
	// 空間でのLerpならそのような符号反転の不連続は起こり得ず、車が既に大まかに向いていた
	// +forwardか-forwardのどちらかへ滑らかに寄っていくだけになる。
	//
	// NOTE(修正): 以前は `Vector3(vel.x, 0.0f, vel.z)` -- 常に特にワールドYだけを取り除いて
	// いた。これは、Update()が壁/天井走行のために(ワールド水平ではなく)面接線方向の
	// forward/rightを渡すようになった時点で、静かに破綻していた: 壁を登っている間は実際の
	// 移動速度の大部分がワールドYに存在するため、それをゼロにすると`speed`がほぼゼロと
	// 読み取られ、下記の早期リターンに引っかかり、グリップ補正が静かに無効化されて
	// しまっていた。代わりにsurfaceNormalに沿った成分を取り除くことで、床の上では厳密に
	// 無変化となる(そこではsurfaceNormal == ワールドUp)。
	const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
	const float normalVel = vel.Dot(surfaceNormal);
	Vector3 tangentialVel = vel - surfaceNormal * normalVel;
	// 壁の上の惰行(2026-12-01。Car.hのm_downhillSlipWeightの上のコメント参照): 惰行を弱めている面でスロットル0のとき(Update()がm_downhillSlipWeightを決める)、
	// 横の速度のうち落ちる向きの成分を、下の「向きを回す」グリップから外し、向きを回さずにm_downhillSlipRate[1/s]で減らす(前向きの速さへ回さない)。
	// 重みは、落ちる向きを横軸へ射影した長さ(=重力の横向きの分の割合)を掛けて、縦向きの走行では0へ連続的に下げる。
	Vector3 heldSlip = Vector3::Zero;
	if (m_downhillSlipWeight > 0.0f && powerslideAmount <= 0.0f) {
		Vector3 slipForward = forward - surfaceNormal * forward.Dot(surfaceNormal);
		if (slipForward.LengthSquared() > 1e-6f) {
			slipForward.Normalize();
			Vector3 lateralDown = m_downhillSlipDir - slipForward * m_downhillSlipDir.Dot(slipForward);
			lateralDown -= surfaceNormal * lateralDown.Dot(surfaceNormal);
			const float lateralDownLength = lateralDown.Length();
			if (lateralDownLength > 1e-4f) {
				lateralDown /= lateralDownLength;
				const float slip = tangentialVel.Dot(lateralDown);
				if (slip > 0.0f) {
					const Vector3 part = lateralDown * (slip * m_downhillSlipWeight * std::min(1.0f, lateralDownLength));
					tangentialVel -= part;
					heldSlip = part * std::max(0.0f, 1.0f - m_downhillSlipRate * deltaSeconds);
				}
			}
		}
	}
	const float speed = tangentialVel.Length();
	if (speed < 0.0001f) {
		if (heldSlip.LengthSquared() > 0.0f) {
			m_physicsWorld->SetLinearVelocity(m_body, tangentialVel + heldSlip + surfaceNormal * normalVel);
		}
		return;
	}

	// NOTE(追加): Phase 5 パワースライド -- 保持している間は通常のグリップのごく一部だけを
	// 残すことで、車の速度が毎フレーム向きへスナップし直すのではなく、向きよりも大きく
	// 遅れる(目に見えるドリフト)ようにする。
	// powerslideAmount=0なら従来の通常グリップそのまま、1なら従来のパワースライド(m_lateralGrip*m_powerslideGripMultiplier)、間は線形(本家と同じ形)。
	float gripMultiplier = 1.0f;
	if (powerslideAmount >= 1.0f) {
		gripMultiplier = m_powerslideGripMultiplier;
	} else if (powerslideAmount > 0.0f) {
		gripMultiplier = 1.0f + (m_powerslideGripMultiplier - 1.0f) * powerslideAmount;
	}
	const float effectiveGrip = (powerslideAmount > 0.0f) ? (m_lateralGrip * gripMultiplier) : m_lateralGrip;
	m_lastLateralGripUsed = effectiveGrip;
	const float gripFactor = std::clamp(effectiveGrip * deltaSeconds, 0.0f, 1.0f);
	if (gripFactor <= 0.0f) {
		return;
	}

	const Vector3 currentDir = tangentialVel * (1.0f / speed);
	// forwardは呼び出し側で平滑化済み法線に射影されているため、ここで使う法線(surfaceNormal)に
	// 対して再射影して面内へ揃える(法線が違うと目標方向が面外の成分を持ってしまう)。
	Vector3 gripForward = forward - surfaceNormal * forward.Dot(surfaceNormal);
	if (gripForward.LengthSquared() > 1e-6f) {
		gripForward.Normalize();
	} else {
		gripForward = forward;
	}
	const float forwardSpeed = tangentialVel.Dot(gripForward);
	const Vector3 targetDir = (forwardSpeed >= 0.0f) ? gripForward : -gripForward;

	Vector3 newDir = Vector3::Lerp(currentDir, targetDir, gripFactor);
	if (newDir.LengthSquared() < 0.0001f) {
		// 縮退ケース(currentDirとtargetDirがほぼ厳密に正反対で、平均するとほぼゼロになる):
		// 下で~0による除算を行うのではなく、単にtargetDirへスナップする。
		newDir = targetDir;
	} else {
		newDir.Normalize();
	}

	// ドリフト中(量に比例)だけ、本家の横摩擦から見積もった速さの減少を足す(m_powerslideLatDragRateのコメント参照)。量0では何もしない(従来と同じ)。
	float outSpeed = speed;
	if (powerslideAmount > 0.0f && m_powerslideLatDragRate > 0.0f) {
		const float forwardAbs = std::fabs(forwardSpeed);
		const float lateralAbs = std::sqrt(std::max(0.0f, speed * speed - forwardSpeed * forwardSpeed));
		const float slipRatio = (lateralAbs + forwardAbs > 1e-4f) ? (lateralAbs / (lateralAbs + forwardAbs)) : 0.0f;
		const float latCurve = 1.0f + (0.2f - 1.0f) * slipRatio;		// LAT_FRICTION_CURVE {0,1.0},{1,0.2}
		const float sinSquared = (lateralAbs * lateralAbs) / (speed * speed);
		const float decay = powerslideAmount * m_powerslideLatDragRate * m_powerslideHandbrakeLatFactor * latCurve * sinSquared;
		outSpeed = speed * std::max(0.0f, 1.0f - decay * deltaSeconds);
	}

	const Vector3 newTangential = newDir * outSpeed + heldSlip;	// heldSlip: 壁の上の惰行で、向きを回さずに残した落ちる向きの横滑り(それ以外では0)
	m_physicsWorld->SetLinearVelocity(m_body, newTangential + surfaceNormal * normalVel);
}

bool Car::ApplyBoost(float deltaSeconds, bool boostHeld, const Vector3& forward, bool canDrive)
{
	// NOTE(追加): Phase 4 ブースト。throttleInputとは独立している -- 実物のRLのブーストは、
	// W/Sに関わらず常にその瞬間車が向いている方向へ推力をかける。これがまさに、リカバリー/
	// エアリアルのための空中ブーストが機能する理由(空中でもWを追加で押し続ける必要がない)。
	// 推力そのものはcanDriveでゲートされておらず、地上・空中どちらでも、車の実際の(平坦化
	// されていない)forwardを使って機能する。
	// NOTE(修正): ボタンを離した瞬間に「使い切った」ラッチを解除する(Car.hの
	// m_boostExhaustedコメント参照)。これにより、残量0でボタンを離さず押しっぱなしに
	// している間は、パッシブリジェネがわずかに残量を戻しても再開させない
	// (=1フレームだけの「無料のブースト」が周期的に発生する不具合を防ぐ)一方、
	// 一度離せば通常通りすぐ再開できる。
	if (!boostHeld) {
		m_boostExhausted = false;
	}

	// NOTE(追加): m_unlimitedBoostがtrueの間は残量チェックを素通りさせ、ブーストが常に
	// 使える状態にする(下の消費処理自体もスキップする。詳細はCar.hのm_unlimitedBoost参照)。
	// 実際に効く無限ブースト(ボット戦の「有限に強制」やRPCの上書きを含む。IsUnlimitedBoost()参照。m_unlimitedBoostそのものではない)。
	const bool unlimitedBoost = IsUnlimitedBoost();
	const bool hasFuel = unlimitedBoost || (m_boostAmount > 0.0f && !m_boostExhausted);
	const bool wantsToBoost = boostHeld && hasFuel;
	m_boostButtonLast = boostHeld;
	m_boostHeldWithFuel = wantsToBoost;	// スロットル+1の条件(Update()のeffectiveThrottle)。最低持続時間の間は含まない(RocketSimの_UpdateWheelsと同じ)

	// 最低持続時間(2026-11-10。RocketSimの`Car::_UpdateBoost`(src/Sim/Car/Car.cpp)と同じ規則): 前フレームに推力がかかっていて、
	// 連続時間が最低持続時間に届いていなければ、ボタンを離していても推力・消費を続ける。残量が0以下ならその場で止める
	// (RocketSimのhasBoost=boost>0。最低持続時間は残量0より優先されない)。判定は、今フレームの時間を足す前の値で行う。
	// 押し直しは連続時間をリセットしない(=同じ持続の続き)。ボタンを離して持続が終わった後に押すと新しい持続が始まる。
	// 最低持続時間kBoostMinTime(Car.h)は0.1秒。1フレーム分の超過は許容する(秒で数えるため)。
	const bool minTimeTail = !wantsToBoost && m_boostThrusting && m_boostingTime < kBoostMinTime
		&& (unlimitedBoost || m_boostAmount > 0.0f);
	const bool thrusting = wantsToBoost || minTimeTail;
	if (!thrusting) {
		m_boostThrusting = false;
		m_boostingTime = 0.0f;
		// NOTE(修正): 残量を使い切った(0以下になった)状態でまだボタンを押し続けている
		// 場合はラッチを立てる。上のhasFuelがこれを見ているため、以後パッシブリジェネで
		// 残量がわずかに戻っても、ボタンを離すまではブーストが再開しない。
		if (boostHeld && !unlimitedBoost && m_boostAmount <= 0.0f) {
			m_boostExhausted = true;
		}

		// NOTE(追加): パッシブリジェネ: 実物のRLにはこのようなメカニクスはない(ブーストは
		// パッドからしか得られない)。ブーストパッド(gameplay/BoostPads。2026-11-28)を入れたので、
		// ボット戦では既定で止める(m_boostRegenEnabled。ArenaScene が毎フレーム決める)。トレーニングは従来どおり。地上状態に関わらずカウント
		// アップする(そのため空中で過ごした時間もディレイに向けてカウントされ続ける)が、
		// 実際に補充されるのはcanDrive(接地)も同時にtrueの間だけ。
		m_boostRegenTimer += deltaSeconds;
		if (m_boostRegenEnabled && canDrive && m_boostRegenTimer >= m_boostRegenDelay) {	// 2026-11-28: ボット戦はブーストパッドの設定で止まる(既定)
			m_boostAmount = std::min(m_boostCapacity, m_boostAmount + m_boostRegenRate * deltaSeconds);
		}
		return false;
	}

	m_boostThrusting = true;
	m_boostingTime += deltaSeconds;
	m_boostRegenTimer = 0.0f;	// 持続中も回復しない(回復までの待ちを0に戻し続ける)
	if (!unlimitedBoost) {
		m_boostAmount = std::max(0.0f, m_boostAmount - m_boostDrainRate * deltaSeconds);
	}

	// NOTE(追加): forward方向の速度は(水平のみではなく)フルの値を使う。ブーストは地上走行
	// だけでなく3Dの空中移動にとっても重要なため。m_boostMaxSpeed以上になると推力の追加を
	// 停止する -- これは*近づく速さ*だけを自己制限するもので暴走はしないが、
	// ClampForwardSpeedと異なり既存のオーバーシュートを引き戻すことはしない。そもそも
	// このキャップを超えて速度を押し上げる要素は他にないので、それで問題ない。
	const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
	const float currentSpeed = vel.Dot(forward);
	if (currentSpeed < m_boostMaxSpeed) {
		m_physicsWorld->ApplyImpulse(m_body, forward * (m_boostAccelPower * deltaSeconds));
	}
	return true;
}

void Car::ClampForwardSpeed(const Vector3& forward, const Vector3& right, float maxForwardSpeed, const Vector3& surfaceNormal)
{
	// NOTE(修正): 以前は `Vector3(vel.x, 0.0f, vel.z)` で、下の再構築では`vel.y`をそのまま
	// 保持していた -- 床の上では正しい(そこではワールドYが本当に「もう一方の」軸だから)が、
	// forward/rightがワールド水平でなくなった瞬間(壁/天井走行)には誤りとなる: 壁を登って
	// いる間の実際の前進速度の大部分はワールドYに存在するため、これはほとんど何も計測/
	// クランプせず、`vel.y`をそのまま通すことで実際の(クランプされていない)速度を静かに
	// 温存してしまっていた。代わりにsurfaceNormalに接する平面内で処理することで、床の上では
	// 厳密に無変化となる。
	const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
	const float normalVel = vel.Dot(surfaceNormal);
	const Vector3 tangentialVel = vel - surfaceNormal * normalVel;

	// Forward成分とRight成分に分解する。Right成分(横滑り)はここでは一切変更しない。
	// RigidBodyの速度全体をクランプするのではなく、Forward成分だけを制限するための分解。
	const float forwardSpeed = tangentialVel.Dot(forward);
	const float rightSpeed = tangentialVel.Dot(right);

	// 前進はmaxForwardSpeedまで、後退はmaxReverseSpeedまでとするForward成分だけをクランプする
	const float clampedForwardSpeed = std::clamp(forwardSpeed, -m_maxReverseSpeed, maxForwardSpeed);

	if (clampedForwardSpeed != forwardSpeed) {
		const Vector3 newTangential = forward * clampedForwardSpeed + right * rightSpeed;
		m_physicsWorld->SetLinearVelocity(m_body, newTangential + surfaceNormal * normalVel);
	}
}

void Car::ClampTotalSpeed()
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return;
	}
	const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
	const float speed = vel.Length();
	if (speed > m_boostMaxSpeed && speed > 1e-6f) {
		m_physicsWorld->SetLinearVelocity(m_body, vel * (m_boostMaxSpeed / speed));
	}
}

namespace {
	// RocketSimの STEER_ANGLE_FROM_SPEED_CURVE(src/RLConst.h:418-427。入力は前進速度[uu/s]、出力は前輪のステア角[rad])。
	// 本家の値なのでこのゲーム側の都合で変えない(Tune::にも出さない)。1uu=1cmとみなして速度は m/s x 100 で引く。
	constexpr float kRsSteerCurveSpeedUU[6] = { 0.0f, 500.0f, 1000.0f, 1500.0f, 1750.0f, 3000.0f };
	constexpr float kRsSteerCurveAngle[6] = { 0.53356f, 0.31930f, 0.18203f, 0.10570f, 0.08507f, 0.03454f };
}

float Car::ComputeRocketSimYawRate(float absForwardSpeed) const
{
	// ステア角を表から直線補間する(両端より外は端の値)。
	const float speedUU = absForwardSpeed * 100.0f;
	float steerAngle = kRsSteerCurveAngle[5];
	if (speedUU <= kRsSteerCurveSpeedUU[0]) {
		steerAngle = kRsSteerCurveAngle[0];
	} else {
		for (int i = 1; i < 6; ++i) {
			if (speedUU <= kRsSteerCurveSpeedUU[i]) {
				const float t = (speedUU - kRsSteerCurveSpeedUU[i - 1]) / (kRsSteerCurveSpeedUU[i] - kRsSteerCurveSpeedUU[i - 1]);
				steerAngle = kRsSteerCurveAngle[i - 1] + (kRsSteerCurveAngle[i] - kRsSteerCurveAngle[i - 1]) * t;
				break;
			}
		}
	}
	// 自転車モデル(すべりなし): ヨー角速度 = 速度 x tan(ステア角) / 軸距。速度0では0(停止中は回らない)。
	const CarTypeConfig& type = CarTypes::Current();
	const float wheelBase = type.frontFwd - type.backFwd;
	return (wheelBase > 1e-4f) ? (absForwardSpeed * std::tan(steerAngle) / wheelBase) : 0.0f;
}

float Car::ComputeSteeringScale(float forwardSpeed) const
{
	const float legacy = ComputeLegacySteeringScale(forwardSpeed);
	if (m_turnSpeed <= 1e-4f) {
		return legacy;
	}
	// 前進速度がBlendEnd以上は従来の値そのまま(14m/s以上の旋回を変えない)。Start>=Endなら境目だけ(幅0.01m/s)にする。
	const float absSpeed = std::fabs(forwardSpeed);
	const float blendEnd = std::max(m_lowSpeedYawBlendEnd, m_lowSpeedYawBlendStart + 0.01f);
	if (absSpeed >= blendEnd) {
		return legacy;
	}
	// 本家の表のヨー角速度を、ApplySteeringが掛けるm_turnSpeedで割ってスケールにする(m_turnSpeedを変えても低速のヨー角速度は変わらない)。
	const float tableScale = ComputeRocketSimYawRate(absSpeed) * m_lowSpeedYawGain / m_turnSpeed;
	if (absSpeed <= m_lowSpeedYawBlendStart) {
		return tableScale;
	}
	const float t = (absSpeed - m_lowSpeedYawBlendStart) / (blendEnd - m_lowSpeedYawBlendStart);
	const float s = t * t * (3.0f - 2.0f * t);
	return tableScale + (legacy - tableScale) * s;
}

float Car::ComputeLegacySteeringScale(float forwardSpeed) const
{
	const float absSpeed = std::fabs(forwardSpeed);

	// 停止付近: 速度0に近いほど旋回を弱める(その場での左右回転を防ぐ)。
	// 0まで落とし切らず m_minSteeringScaleAtRest までは残すことで、
	// 「発進前に少し切っておく」操作性は保つ。
	if (absSpeed <= m_lowSpeedFullSteerThreshold) {
		const float t = (m_lowSpeedFullSteerThreshold > 0.0f) ? (absSpeed / m_lowSpeedFullSteerThreshold) : 1.0f;
		return m_minSteeringScaleAtRest + (1.0f - m_minSteeringScaleAtRest) * t;
	}

	// 高速域: ある速度を超えたら、最高速度に近づくにつれて旋回性能を落とす。
	const float referenceMaxSpeed = (forwardSpeed >= 0.0f) ? m_maxForwardSpeed : m_maxReverseSpeed;
	if (absSpeed >= m_highSpeedSteerFalloffStart && referenceMaxSpeed > m_highSpeedSteerFalloffStart) {
		const float t = std::clamp(
			(absSpeed - m_highSpeedSteerFalloffStart) / (referenceMaxSpeed - m_highSpeedSteerFalloffStart),
			0.0f, 1.0f);
		return 1.0f + (m_minSteeringScaleAtMaxSpeed - 1.0f) * t;
	}

	// 中間域: 制限なし
	return 1.0f;
}

void Car::ApplySteering(float steeringInput, float steeringScale, const Vector3& up, const Vector3& targetUp, const Vector3& feedforwardAngularVelocity, float continuousDriveDuration, float deltaSeconds)
{
	// NOTE(追加): オートレベル: up x targetUpは、その方向/大きさが目標targetUpからの車の
	// 現在の傾きにおおよそ対応する軸を与える(そしてこれは常にtargetUpと厳密に直交する
	// ため、下記のtargetUp軸周りのステアリングと衝突せず綺麗に組み合わさる)。canDriveが
	// trueの間、angularFactorは回転をロックする(Update()参照)ため、バンプ/接触で車が
	// スピンアウトすることはない -- しかしその同じロックは、targetUpからの傾きがあっても
	// それが自己修正の手段なく「そのまま固定」されてしまうことも意味する。これは時間をかけて
	// targetUpへ向けて少しずつ戻す。m_autoLevelMaxSpeedは*速度*を上限で抑えるが、それ以外の
	// 点では最終的に完全な90度補正(targetUpが面法線となる壁/天井のランプを走行中に必要
	// -- Update()参照)に到達することを妨げない。
	//
	// NOTE(修正): continuousDriveDurationはこの項を、m_autoLevelRampUpDuration秒かけて
	// 0からフルの強さへスケールする。これがないと、何らかの残留傾き(例えば着地直前まで
	// エアリアル操作の途中で回転していた場合など)を伴ってジャンプから着地したとき、
	// canDriveがtrueになった瞬間にほぼ即座に完全水平へ引き戻されてしまっていた -- ここでの
	// ゲインは、高速な壁/天井ランプの遷移を追従できるほど強く、それは一回きりの着地が
	// 単一の瞬間に必要とする補正よりもはるかに大きい。これは新しい着地の直後の一瞬にのみ
	// 影響する: 通常の連続走行中(ランプへの進入を含む)では、continuousDriveDurationは
	// 既にランプアップウィンドウをとうに過ぎているため、壁/天井の追従速度には影響しない。
	const float autoLevelStrength = (m_autoLevelRampUpDuration > 0.0f)
		? std::clamp(continuousDriveDuration / m_autoLevelRampUpDuration, 0.0f, 1.0f)
		: 1.0f;
	Vector3 autoLevel = up.Cross(targetUp) * (m_autoLevelGain * autoLevelStrength);
	const float autoLevelSpeed = autoLevel.Length();
	if (autoLevelSpeed > m_autoLevelMaxSpeed) {
		autoLevel *= (m_autoLevelMaxSpeed / autoLevelSpeed);
	}

	// NOTE(追加): オートレベルのコマンド自体を平滑化する(理由はm_autoLevelOutputSmoothingRate
	// 自身のコメントを参照) -- フレームレートに依存せず、他の箇所(m_stiffness、
	// m_surfaceNormalSmoothingRate)で使っているのと同じ「60fps基準で残りのギャップの
	// この割合を毎フレーム詰める」という形。平滑化されるのはオートレベル項だけで、下の
	// steeringVelocityは平滑化しない -- 意図的なステアリング入力は即座に反応し続けるべき
	// なので。
	const float outputSmoothing = 1.0f - std::pow(1.0f - m_autoLevelOutputSmoothingRate, deltaSeconds * 60.0f);
	m_lastAutoLevelCommand = Vector3::Lerp(m_lastAutoLevelCommand, autoLevel, outputSmoothing);

	// NOTE(追加): ステアリング自体も、同じ理由で常にワールドYではなくtargetUpの周りで
	// 回転するようになった -- 壁の上を走行しながらの旋回は、車が実際に乗っている面とは
	// 何の関係もないワールド軸ではなく、その壁自身の法線の周りで回転する必要がある。
	// 意図的にautoLevelStrengthではスケールしていない -- プレイヤーは着地した瞬間から
	// 即座にステアリングできるべきで、イーズインするのは自動の傾き補正だけでよい。
	// NOTE(追加・ステアの回る加速度の上限): ステア項(入力×m_turnSpeed×スケール)の1フレームあたりの変化量に、上限(m_steerYawAccel[rad/s^2]×dt)を掛ける。
	// 本家(RocketSim)の旋回はタイヤの横力で車体が回るので、ステア入力を急に替えても、ヨー角速度は一気には替わらない(慣性)。ここでは目標の値をそのまま設定していたので、
	// 左全開→右全開が1フレームで反転していた。パワースライド中はさらに遅く(量m_powerslideAmountで通常の上限とm_steerPsYawAccelの間を混ぜる。押すと0.2秒、離すと0.5秒で切り替わる)。
	// 上限に掛からない動きは目標をそのまま通す(定常旋回・ゆっくりした操作は変わらない)。着地・フリップ後・セルフライト後の最初の1フレーム(m_steerCmdValidが偽)も目標へ直接設定する。
	// ゲームのフレームごと(dt=deltaSeconds)に1回だけ掛ける。物理の1/120秒ステップ(Bulletのstepsimulation内)ごとではない: 角速度はこの関数で1フレームに1回設定し、
	// 続く1〜2回の物理ステップの間は指令を替えない(地上は回転ロック付きなので、ステップ間でヨー角速度は動かない)。上限は rad/s^2 なので、フレームレートが変わっても傾きは同じ。
	// m_steerYawAccelが0以下なら上限なし(パワースライド中も)。決めた経緯と計測はdocs/experiments/steering/README.md。
	const float steerTarget = steeringInput * m_turnSpeed * steeringScale;
	float steerCmd = steerTarget;
	if (m_steerCmdValid && deltaSeconds > 0.0f && m_steerYawAccel > 0.0f) {
		float yawAccelLimit = m_steerYawAccel;
		if (m_steerPsYawAccel > 0.0f && m_powerslideAmount > 0.0f) {
			const float psAmount = std::min(m_powerslideAmount, 1.0f);
			yawAccelLimit = m_steerYawAccel + (m_steerPsYawAccel - m_steerYawAccel) * psAmount;
		}
		const float maxStep = yawAccelLimit * deltaSeconds;
		const float stepWanted = steerTarget - m_steerCmd;
		if (stepWanted > maxStep) { steerCmd = m_steerCmd + maxStep; }
		else if (stepWanted < -maxStep) { steerCmd = m_steerCmd - maxStep; }	// 上限に掛からないときは目標そのもの(丸め誤差を出さない)
	}
	m_steerCmd = steerCmd;
	m_steerCmdTarget = steerTarget;
	m_steerCmdValid = true;
	const Vector3 steeringVelocity = targetUp * steerCmd;
	// NOTE(追加・カーブ先読みFF): 比例制御(オートレベル)は、回り続けるカーブ面に対して ω/ゲイン の定常遅れが残る。
	// その分を、前方の面の法線が回る速さ(feedforwardAngularVelocity)で先回りして補う。FFを含めた値を
	// m_lastCommandedAngularVelocityに入れるので、回転スパイク棄却の基準にもFFが含まれる(FFで正規に回った分を
	// 異常な回転と誤判定しない)。
	m_lastCommandedAngularVelocity = m_lastAutoLevelCommand + steeringVelocity + feedforwardAngularVelocity;
	m_physicsWorld->SetAngularVelocity(m_body, m_lastCommandedAngularVelocity);
}

void Car::ApplyAirControl(const CarInput& input, const Vector3& forward, const Vector3& right, const Vector3& up, bool grounded, float deltaSeconds)
{
	// NOTE(追加): Phase 6 エアロール。ピッチ(前後入力、ローカルRight軸周り)はこの関数が
	// 実行される間は常にアクティブ。ステアリング入力はinput.airRollに応じて、ヨー
	// (ローカルUp軸周り)かロール(ローカルForward軸周り)のどちらかを駆動する
	// (「ノーマル」/スティック型エアロール -- 加算ではなく*切り替え*: ステアリングは
	// ヨーかロールのどちらか一方を意味し、両方が同時になることはない)。全軸で
	// m_turnSpeedを再利用する -- 実物のRLは、どの操作が回転を駆動しているかに関わらず
	// 車に対して単一のグローバルな最大角速度(5.5 rad/s)を使うため、ここで別の、根拠の
	// 薄い定数を新たに考案する必要はない。
	//
	// NOTE(追加): ディレクショナルエアロール(DAR、ボタン型): input.directionalAirRollLeft/
	// Rightは、ステアリングとは完全に独立して、ローカルForward軸周りの一定速度のロールを
	// 加える -- 上記のスティック型ロール(ヨーを置き換えるもの)と異なり、これはプレイヤーが
	// 既に行っているピッチ/ヨーに*加算される*ため、3軸すべてを同時に駆動できる(エア
	// ドリブル、トルネードスピン、ストールなど)。左右が両方保持されている場合は相殺される。
	float darDirection = 0.0f;
	if (input.directionalAirRollLeft) { darDirection += 1.0f; }
	if (input.directionalAirRollRight) { darDirection -= 1.0f; }

	// NOTE(修正): 角速度に一切触れないのは(重力/衝突トルクが自由に働くのを許す --
	// Update()でのangularFactorのアンロックを参照)、接地していてかつ入力が全くない
	// (今はDARも含む)場合だけに限定する: それはまさに「バランスを崩して着地したので、
	// 自然に倒れさせる」というケース。本当に空中にいる間は、ゼロを含め常に明示的な角速度を
	// 指令する -- そうしないと、空中でエアロールを離した瞬間、他に何もそれをゼロにする
	// 要素がないため、車は停止する代わりに最後に指令された回転速度のままずっと惰性で
	// 回り続けてしまう。ここではthrottleではなくaerialPitchをチェックして下記のピッチ
	// 計算と一致させる -- なぜ両者が別フィールドなのかはCarInput::aerialPitchのコメントを
	// 参照。
	if (grounded && input.aerialPitch == 0.0f && input.steering == 0.0f && darDirection == 0.0f) {
		return;
	}
	// NOTE(修正・RL型の空中回転): 以前は入力から求めた目標角速度を毎フレーム直接SetAngularVelocityして
	// いたため、入力した瞬間に4.3rad/sへ跳ね上がり、離した瞬間に0へ止まる(回転が急に始まり急に
	// 止まる)不自然な動きだった。実物のロケットリーグは、各軸に角加速度(ヨー9.11、ピッチ12.46、
	// ロール38.34 rad/s^2)を与え、入力が無い軸は減衰させ、全体を最大角速度5.5rad/sで頭打ち
	// にする。同じ形で現在の角速度を滑らかに更新する。
	const float axisInput[3] = {
		input.aerialPitch,											// right軸(ピッチ)
		input.airRoll ? 0.0f : input.steering,						// up軸(ヨー)
		(input.airRoll ? -input.steering : 0.0f) + darDirection,	// forward軸(ロール)
	};
	const Vector3 axes[3] = { right, up, forward };
	const float axisAccel[3] = { m_airPitchAccel, m_airYawAccel, m_airRollAccel };
	const float axisDamping[3] = { m_airPitchDamping, m_airYawDamping, m_airRollDamping };

	Vector3 angularVelocity = m_physicsWorld->GetAngularVelocity(m_body);
	for (int i = 0; i < 3; ++i) {
		const float inputAmount = std::clamp(axisInput[i], -1.0f, 1.0f);
		const float current = angularVelocity.Dot(axes[i]);
		// 軸ごとの減衰(RocketSim: CAR_AIR_CONTROL_DAMPING=(30,20,50)*CAR_TORQUE_SCALE)。ピッチ/ヨーは入力が
		// あるほど弱まり、ロールは入力に関わらず一定(RocketSimのdampRollには入力係数が無い)。
		const float inputFactor = (i == 2) ? 1.0f : (1.0f - std::fabs(inputAmount));
		const float damping = axisDamping[i] * inputFactor * current;
		const float delta = (inputAmount * axisAccel[i] - damping) * deltaSeconds;
		angularVelocity += axes[i] * delta;
	}
	const float angularSpeed = angularVelocity.Length();
	if (angularSpeed > m_airMaxAngularSpeed) {
		angularVelocity *= (m_airMaxAngularSpeed / angularSpeed);
	}
	m_physicsWorld->SetAngularVelocity(m_body, angularVelocity);
}

void Car::Update(float deltaSeconds, const CarInput& input)
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return;
	}
	m_lastSteeringScaleUsed = 0.0f;
	m_lastLateralGripUsed = 0.0f;
	m_lastSteerDirection = 1.0f;
	m_lastForwardSpeedForSteering = 0.0f;
	// パワースライドのアナログ量(m_powerslideAmountのコメント参照): 押している間は上昇、離すと下降。空中でも時間は進める(本家と同じ)。
	m_powerslideHeld = input.powerslide;
	if (input.powerslide) {
		m_powerslideAmount += m_powerslideRiseRate * deltaSeconds;
	} else {
		m_powerslideAmount -= m_powerslideFallRate * deltaSeconds;
	}
	m_powerslideAmount = std::clamp(m_powerslideAmount, 0.0f, 1.0f);

	// NOTE(追加・トンネリング防止ガード): アリーナは厚みのない三角形メッシュなので、曲面へ
	// 高速(ブースト全開など)で斜めに突入すると、接触解決が間に合わず車体中心が面の反対側へ
	// 抜け、その後は(面の裏側に出た接触は押し戻されず)低速のままアリーナ外まで
	// すり抜けることがヘッドレス検証で再現した。正常な走行では車体中心は面から必ず
	// 0.1m以上離れているため、前フレーム->現フレームの中心移動線分がアリーナ面と交差する
	// ことは起こらない。交差した場合だけ前フレームの位置へ戻し、面へ向かう速度成分を消す。
	// 移動量がm_tunnelGuardMaxStep以上のフレームはテレポートとみなして対象外にする。
	{
		const Vector3 currentPos = m_physicsWorld->GetPosition(m_body);
		// NOTE(更新・ゴール屋根/奥壁からのアリーナ外脱出対応): 連続して救済したフレーム数がm_tunnelRescueMaxStreakに
		// 達しても、以前は「1フレーム休む」だけだった。ブースト全開で面(例: ゴールの屋根)へ押し付け続けて
		// いる車は、その1フレームで中心が面の反対側へ抜け、そのままアリーナ外まで出てしまった
		// (escape_test: ゴール奥の壁を駆け上がって屋根に挟まり、屋根の上へ抜けて場外へ落下)。
		// 休む代わりに、有効側(crossedNormal)へm_tunnelBackoffDistanceだけ後退させて連続カウントをリセット
		// する。面のすぐ裏側で止まったままになる(永久固定)ことも、面を抜けてしまうことも無い。
		bool rescuedThisFrame = false;
		if (m_hasLastFramePosition) {
			const Vector3 stepDelta = currentPos - m_lastFramePosition;
			const float stepDist = stepDelta.Length();
			if (stepDist > 1e-4f && stepDist < m_tunnelGuardMaxStep) {
				const Vector3 stepDir = stepDelta / stepDist;
				Vector3 crossedNormal = Vector3::Zero;
				if (m_physicsWorld->Raycast(m_lastFramePosition, stepDir, stepDist, m_body, &crossedNormal)) {
					if (crossedNormal.Dot(stepDir) > 0.0f) {
						crossedNormal = -crossedNormal;	// 進行方向と逆(=有効側)を向かせる
					}
					Vector3 safePosition = m_lastFramePosition;
					if (m_tunnelRescueStreak >= m_tunnelRescueMaxStreak) {
						// 長く押し付けられている: 有効側へ少し後退させる(後退先が別の面なら、その手前まで)。
						float backoff = m_tunnelBackoffDistance;
						float hitDistance = 0.0f;
						if (m_physicsWorld->Raycast(m_lastFramePosition, crossedNormal, backoff + 0.05f, m_body, nullptr, &hitDistance)) {
							backoff = std::max(0.0f, hitDistance - 0.05f);
						}
						safePosition += crossedNormal * backoff;
					} else {
						rescuedThisFrame = true;
					}
					// NOTE: SetTransformは速度もゼロにするため、先に速度を退避して、面へ向かう成分だけ
					// 取り除いた速度を戻す。
					Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
					const Vector3 angVel = m_physicsWorld->GetAngularVelocity(m_body);
					m_physicsWorld->SetTransform(m_body, safePosition, m_physicsWorld->GetRotation(m_body));
					const float intoSurface = vel.Dot(crossedNormal);
					if (intoSurface < 0.0f) {
						vel -= crossedNormal * intoSurface;
					}
					m_physicsWorld->SetLinearVelocity(m_body, vel);
					m_physicsWorld->SetAngularVelocity(m_body, angVel);
				}
			}
		}
		m_tunnelRescueStreak = rescuedThisFrame ? (m_tunnelRescueStreak + 1) : 0;
		m_lastFramePosition = m_physicsWorld->GetPosition(m_body);
		m_hasLastFramePosition = true;
	}

	// NOTE(削除・力ベースの面追従、段階1、2026-10-24): ここにあった「回転スパイク棄却」(ランプのセグメント境界でBulletが
	// 注入する異常な角速度を、指令した角速度との差が3rad/s超のときに姿勢を前フレームへ戻して打ち消す処理)を削除した。
	// 試作の計測(125車線)で、外しても衝突0・速度落ちの悪化なし(斜め進入は改善)。RocketSimにも無い処理で、発動すると
	// 向きが固まって遅れを広げ、ボールを打った反動の回転も打ち消す副作用があった。経緯: docs/experiments/curve_lag/README.md。

	// 速度の修正(2026-10-24): 車全体の速度の大きさ(3D)の上限。RocketSimの`_FinishPhysicsTick`(Car.cpp:195-196)と同じく、地上・空中を問わず毎フレーム。
	ClampTotalSpeed();

	const Quaternion rot = m_physicsWorld->GetRotation(m_body);
	Vector3 forward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rot);
	Vector3 right = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), rot);

	// NOTE(追加): Phase 6 エアロール。下記で平坦化する前に、実際の(平坦化していない)
	// forward/rightとupを保持しておく -- エアリアルのピッチ/ヨー/ロール(ApplyAirControl)
	// とwheels-downチェックには、地上走行が使う水平のみの向きではなく、車の実際の向きが
	// 必要。
	const Vector3 trueForward = forward;
	const Vector3 trueRight = right;
	const Vector3 up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);

	// GetTrueForward/Right/Up()向けにキャッシュしておく(canDriveの状態に関わらず毎フレーム)。
	// 空中中に凍結するかどうかは呼び出し側(ArenaScene、CanDrive()参照)の判断に委ねる。
	m_lastTrueForward = trueForward;
	m_lastTrueRight = trueRight;
	m_lastTrueUp = up;

	// NOTE(修正): 壁/天井走行。surfaceNormalは、ホイールのレイが現在触れている面の計測された
	// 法線(4つのうちヒットした本数だけ平均する -- CountWheelsGrounded()参照)。これは下記の
	// forward/rightの平坦化とcanDriveのチェックより前に計算される。なぜなら両者とも、
	// 決め打ちのワールドUpではなくこれを対象とするようになったため -- これが「床」から
	// 「ホイールが実際に乗っているあらゆる面」へ走行を一般化する部分であり、車が平らな床の
	// 上にいるか空中にいる場合は下記のすべての箇所で厳密に無変化となる(どちらのケースでも
	// surfaceNormal == ワールドUpであり、以前と同じ)。
	//
	// 以前は、車が実際にどんな面にいるかに関わらず、毎フレーム新たにワールドUpへシードして
	// いた -- 床の上では無害(そこでは実際にそれが正しいデフォルトだから)だが、4つの
	// ホイールレイすべてが瞬間的に外れるフレーム(壁/ランプの上のバンプ -- まさに下記の
	// m_wheelsGroundedGracePeriodが均すために存在するケース)では、その新しいワールドUpの
	// デフォルトが、壁の実際の法線の代わりにIsWheelsDown()のチェックに使われてしまい、
	// 巨大なずれとして読み取られ、壁/天井走行中に限ってグレース期間を無効化してしまって
	// いた。代わりに保持されているm_lastSurfaceNormalからシードすることで、瞬間的な
	// 全ミスのフレームでも、グレースタイマー自体と同じ精神で、最後に*実際に計測された*
	// 法線を使い続けることになる。
	const Vector3 previousSurfaceNormal = m_lastSurfaceNormal;
	Vector3 measuredSurfaceNormal = m_lastSurfaceNormal;
	const int rawWheelsGroundedCount = CountWheelsGrounded(&measuredSurfaceNormal);

	// NOTE(追加・壁走り誤発動対策): ゴール柱の角のような急なジオメトリ変化に高速で
	// 衝突すると車が転倒し、その転倒した姿勢のままたまたま壁側を向いたホイールレイが
	// 「接地」と誤検出されてしまう(詳細な経緯・原因はCar.hのm_wallRideRejectMaxNormalDot
	// コメント参照)。計測された面法線が直前フレームからm_wallRideRejectMaxNormalDotを
	// 超えて急変し、かつ車速がm_wallRideRejectMinSpeedを超えている場合、その計測を
	// 疑わしいものとして棄却する——wheelsGroundedCountを0扱いにすることで、以降の
	// 面法線の平滑化・canDrive判定・「スタック検知」によるセルフライト(下記
	// wheelsGroundedCount == 0の分岐参照)まで、通常の「接地を完全に失った」ケースと
	// 同じ経路でまとめて正しく処理される(個別に特殊対応を追加していない)。
	const float speedForWallRideCheck = m_physicsWorld->GetLinearVelocity(m_body).Length();
	// NOTE(修正・接地判定が戻らない不具合): previousSurfaceNormalは「最後に接地していた面」の法線。
	// 壁/天井から落ちた後は長時間これが古い値(壁/天井の法線)のままになり、着地した床の計測を
	// 毎フレーム「急変」と誤って棄却し続けた -- 棄却された間は接地カウントが0扱いで
	// m_lastSurfaceNormalも更新されないため、速度が閾値を下回るまで永久にこの状態から
	// 抜けられず、直立して床の上を滑っているのに接地なし(コーストドラッグも効かない)になっていた。
	// 接地を失ってから猶予時間(m_wheelsGroundedGracePeriod)を超えた場合は古い基準とみなして棄却しない。
	const bool previousSurfaceStillValid = m_wheelsGroundedGraceTimer < m_wheelsGroundedGracePeriod;
	const bool suppressGroundedForViolentReorientation = rawWheelsGroundedCount > 0
		&& previousSurfaceStillValid
		&& speedForWallRideCheck > m_wallRideRejectMinSpeed
		&& measuredSurfaceNormal.Dot(previousSurfaceNormal) < m_wallRideRejectMaxNormalDot;
	if (suppressGroundedForViolentReorientation) {
		// 疑わしい計測はそのまま採用せず、変化前の面法線を維持する(measuredSurfaceNormal
		// 自体もCountWheelsGrounded()呼び出し前の値へ戻しておく——これは下のスタック検知の
		// StartSelfRight()には使われないが、将来この値を他所で読む場合に備えて一貫させる)。
		measuredSurfaceNormal = previousSurfaceNormal;
	}
	const int wheelsGroundedCount = suppressGroundedForViolentReorientation ? 0 : rawWheelsGroundedCount;

	// NOTE(修正・天井/壁から落ちて着地した瞬間に跳ね上がる不具合): 長く空中にいた後の「最初の
	// 接地フレーム」では、previousSurfaceNormal(=m_lastSurfaceNormal)は最後に接地していた
	// 天井/壁の古い法線のままである。下のカーブ吸着処理は「前フレーム法線->今の法線」の回転を
	// 速度ベクトルにそのまま適用するため、天井の法線(真下)から床の法線(真上)への約180度の
	// 回転が着地速度(下向き)に適用され、下向きの着地速度が「上向き」に反転して跳ね返っていた
	// (タイヤが地面を向いていても起こる)。空中にいた間の法線は基準として無意味なので、
	// 着地の瞬間は計測値へスナップし、吸着の回転もスキップする。
	const bool freshLanding = rawWheelsGroundedCount > 0 && !previousSurfaceStillValid;
	if (freshLanding) {
		m_lastSurfaceNormal = measuredSurfaceNormal;
		// 空中から着地した。強さは、この時点の速さ(接触で解決された後の値。着地直前の速度ではない近似)。
		PublishCarEvent(GameEvents::Type::CarLand, m_body, m_physicsWorld->GetPosition(m_body), measuredSurfaceNormal, speedForWallRideCheck, kLandEventQuietSeconds);
	}
	// NOTE(修正・カーブ接地判定の緩和、Car.hのm_minWheelsGroundedForDrivingコメント参照):
	// 以前は`wheelsGroundedCount == 4`(4輪すべて)を要求していたが、実際のロケットリーグの
	// 「車輪ごとに独立してグリップする」という設計に近づけるため、この本数以上へ緩和した。
	const bool wheelsGrounded = (wheelsGroundedCount >= m_minWheelsGroundedForDriving);
	m_lastWheelsGroundedCount = wheelsGroundedCount;	// GetDebugInfo()用にキャッシュ。専用のNOTE参照

	// NOTE(追加): 面法線を、そのフレームの生のホイールレイキャスト平均がたまたま計測した値へ
	// 直接スナップするのではなく、時間をかけて平滑化する。よく細分化されたランプメッシュ
	// (Arena::FloorRampSegments/CeilingRampSegments参照)であっても、フレームごとの生の
	// 計測にはある程度固有のノイズがある -- どのホイールがどの三角形にヒットしているか、
	// Bullet自身の接触ソルバーによるわずかな整定振動など -- そしてApplySteeringのオートレベル
	// は、高速なランプの遷移を追従できるようにするため、まさにこの値に対して大きなゲイン
	// (m_autoLevelGain)で反応する。その同じ高いゲインが、目標値のフレームごとのノイズを
	// 増幅し、目に見えてジッタリした/ぎこちない補正になってしまう。
	// m_surfaceNormalSmoothingRateは意図的に速く(おおよそ0.1〜0.2秒で収束する)設定されて
	// おり、実際にはもっと遅いカーブ追従の動き(ランプ全体を横断するにはその何倍もの時間が
	// かかる)に意味のある遅れを生じさせることなく、この高周波ノイズを取り除く。
	if (wheelsGroundedCount > 0) {
		const float smoothing = 1.0f - std::pow(1.0f - m_surfaceNormalSmoothingRate, deltaSeconds * 60.0f);
		Vector3 smoothedNormal = Vector3::Lerp(m_lastSurfaceNormal, measuredSurfaceNormal, smoothing);
		if (smoothedNormal.LengthSquared() > 0.0001f) {
			smoothedNormal.Normalize();
			m_lastSurfaceNormal = smoothedNormal;
		} else {
			// 縮退ケース(旧法線と新法線がほぼ厳密に正反対): Normalize()内で~0による除算を
			// 行うのではなくスナップする。
			m_lastSurfaceNormal = measuredSurfaceNormal;
		}
	}
	const Vector3 surfaceNormal = m_lastSurfaceNormal;

	// NOTE(修正): Bulletの接触解決は完全に正確というわけではないため、angularFactorが角速度の
	// 一部をロックしていても、車の向きにはごくわずかな残留傾きが生じうる。ApplyThrottleは
	// `forward`から直接インパルスを構築するため、そこに含まれるsurfaceNormal成分はそのまま
	// その軸に沿った車の速度へ漏れ込んでしまう -- しかもスロットル入力が保持されている間だけ
	// で、そこが生のforwardスケールインパルスが適用される唯一の箇所だから。ここで(常にYを
	// ゼロにするのではなく)surfaceNormal成分を射影で取り除くことで、地上走行の力は、床で
	// あろうと他の面であろうと、車が乗っている面に対して平行なままに保たれる。
	forward -= surfaceNormal * forward.Dot(surfaceNormal);
	right -= surfaceNormal * right.Dot(surfaceNormal);
	forward.Normalize();
	right.Normalize();

	// NOTE(追加): touchingGround(一般的な、中心からの単一レイで、逆さまでも機能する)対
	// wheelsGrounded(厳密な、4つの角すべてのレイ -- CountWheelsGrounded()参照)。canDriveは
	// 意図的に厳密なチェックを使う: 実物のRLでは、ボディのどこかが何かに触れているだけでは
	// なく、4つのホイールすべてが接地している場合にのみ車の走行を許可する。
	const bool touchingGround = IsGrounded();
	m_lastTouchingGround = touchingGround;	// GetDebugInfo()用にキャッシュ。専用のNOTE参照

	// NOTE(追加): サスペンションのない剛体ボックスは、実際には何もおかしくなくても、完全に
	// 通常の走行中に1〜2フレームだけ瞬間的に4輪すべての接触を失うことがある(小さなバウンス、
	// Bulletの離散的な衝突検出が接触を取りこぼす、など)。それを即座に「走行していない」と
	// 扱うのは、聞こえる以上に厄介だった: canDriveがたった1フレームでもfalseになると、
	// angularFactorが全軸でアンロックされ、かつ制御がApplyAirControl()へ渡ってしまう。
	// これはthrottle/steeringをピッチ/ヨー/ロールとして再解釈するため、通常のW/A/Dの押下が、
	// そのたった1フレームの間に本当に車を回転させ始めてしまうことがあり、時にはそれが
	// 何もないところから本物の転倒へと雪だるま式に発展することもあった。
	// m_wheelsGroundedGraceTimerは短い接触喪失を吸収する: canDriveは、接触の喪失が
	// m_wheelsGroundedGracePeriodより長く続いた場合にのみ、車を「wheels-groundedでない」
	// と扱う。一方で接触が復帰した瞬間には即座に反応する。
	//
	// NOTE(修正): 意図的な地上ジャンプ(m_recentJumpTimerを0にセットするApplyJump参照)の
	// 直後の短いウィンドウの間、生のwheelsGroundedレイキャストが何を報告していようと
	// wheelsGroundedForDrivingを抑制する必要がある -- ジャンプ直後の最初の数フレームは、
	// 車がm_rsRayLength(旧m_wheelRayCheckDistance)をクリアするほどまだ十分上昇していないため、典型的には
	// まだtrueと読み取られる。この判定(suppressGroundedForRecentJump)は、すぐ下の
	// グレースタイマーのリセット判定より*前に*計算する必要がある -- なぜなら、生の
	// レイキャストがまだ接地と読み取っている間にグレースタイマーを毎フレーム0へリセット
	// させてしまうと、m_recentJumpTimerによる抑制ウィンドウが終わる頃には、グレー
	// タイマー自体はまだ0付近からほとんど進んでいない状態になってしまうため。その結果、
	// 抑制ウィンドウが終わった直後から「m_wheelsGroundedGracePeriodに達するまでのわずかな
	// 期間」が新たに生まれ、その間はwheelsGroundedForDrivingが(実際には車がまだ完全に
	// 空中にあるにもかかわらず)グレー猶予だけを根拠にtrueへ戻ってしまう-- ジャンプ直後に
	// すぐエア操作で機体を傾けると(例: すぐ下を向く)、この隙間でcanDriveが一瞬だけ誤って
	// trueに戻り、ArenaSceneがカメラの姿勢基準をその傾いた向きへ更新してしまい、「ジャンプ
	// して即座に下を向くとカメラも下を向いてしまう」という症状として現れていた。
	//
	// 対策として、(1)抑制中はグレータイマーの0リセット自体も止めて素通りで進行させ続け、
	// (2)抑制ウィンドウの長さをm_recentJumpSuppressionDurationとm_wheelsGroundedGracePeriod
	// の長い方に合わせることで、抑制が終わる時点でグレータイマーが既にm_wheelsGroundedGracePeriod
	// を超えているようにし、隙間が生まれないようにしている。値がどちらも実行時にImGuiで
	// 変更されうるため、固定の大小関係を仮定せずstd::maxで動的に揃える。
	const float recentJumpSuppressionWindow = std::max(m_recentJumpSuppressionDuration, m_wheelsGroundedGracePeriod);
	const bool suppressGroundedForJumpOnly = (m_recentJumpTimer >= 0.0f && m_recentJumpTimer < recentJumpSuppressionWindow);
	// 外から打ち上げられた(ゴールの爆風。NotifyLaunched)直後も、ジャンプと同じ窓だけ地上の扱いを止める。ジャンプのタイマーとは別
	// (ApplyJumpの着地でフリップの時間切れを戻す処理はジャンプのタイマーだけを見る)。以下の「地上の扱いを止める」判定は両方の和。
	const bool suppressGroundedForLaunch = (m_launchTimer >= 0.0f && m_launchTimer < recentJumpSuppressionWindow);
	const bool suppressGroundedForRecentJump = suppressGroundedForJumpOnly || suppressGroundedForLaunch;

	if (m_launchTimer >= 0.0f) {
		m_launchTimer += deltaSeconds;
		if (m_launchTimer >= recentJumpSuppressionWindow) {
			m_launchTimer = -1.0f;
		}
	}

	if (wheelsGrounded && !suppressGroundedForRecentJump) {
		m_wheelsGroundedGraceTimer = 0.0f;
	} else {
		m_wheelsGroundedGraceTimer += deltaSeconds;
	}

	if (m_recentJumpTimer >= 0.0f) {
		m_recentJumpTimer += deltaSeconds;
		if (m_recentJumpTimer >= recentJumpSuppressionWindow) {
			m_recentJumpTimer = -1.0f;
		}
	}

	const bool wheelsGroundedForDriving = !suppressGroundedForRecentJump
		&& (wheelsGrounded || (m_wheelsGroundedGraceTimer < m_wheelsGroundedGracePeriod));

	// NOTE(追加): フリップタイムアウトのカウントダウン(m_flipTimeoutTimerがどこで開始/
	// 停止/リセットされるかはApplyJumpを参照)。実際にカウントダウンするのは開始されている
	// 間だけ(>= 0 -- ApplyJumpの「受動的に落下している間はタイムアウトしない」という例外を
	// 参照)。0に達すると、ダブルジャンプ/フリップのチャージは一度も使われていなくても失効
	// する。
	if (m_flipTimeoutTimer >= 0.0f) {
		m_flipTimeoutTimer -= deltaSeconds;
		if (m_flipTimeoutTimer <= 0.0f) {
			m_flipTimeoutTimer = -1.0f;
			m_doubleJumpAvailable = false;
		}
	}

	// NOTE(修正): Phase 6 エアロール/wheels-down。実物のRLでは、車がフルにwheels-grounded
	// *かつ*触れている面に対しておおよそ直立している間だけ、走行(スロットル、ステアリング、
	// 横方向グリップ)を許可する -- 屋根や側面(あるいは縁/角だけ)で着地すると、ホイールは
	// 有用な向きにないため、車が自力で立て直す(ジャンプしてからエアロールで戻すか、接地した
	// ままエアロールする)までそれらは何も反応しない。IsWheelsDown()を参照。以前は決め打ちの
	// ワールドUpに対してチェックしており、そのため壁/天井の上でどれだけ正しく車が乗っていても
	// これは常にfalseになってしまっていた -- 今は代わりに計測されたsurfaceNormalに対して
	// チェックする。
	const bool wheelsDown = IsWheelsDown(surfaceNormal);
	const bool canDrive = wheelsGroundedForDriving && wheelsDown;
	m_lastCanDrive = canDrive;	// CanDrive()用にキャッシュ。呼び出し元(例: ArenaSceneのカメラヨー)はこのフレームのローカル`canDrive`を見られないため

	// NOTE(修正): 車が(単なるcanDriveではなく)継続的にwheels-groundedであった時間を追跡し、
	// 接触が本当に失われた瞬間(新規着地)に0へリセットする。ApplySteering()のオートレベルの
	// ランプアップに供給される -- なぜ新規着地でこれを和らげる必要があるのかは、その専用
	// コメントとm_autoLevelRampUpDurationを参照。
	//
	// 以前は`canDrive`(wheelsDownも要求する、それ自体にはグレース期間のない瞬間的な向きの
	// チェック -- すぐ上のwheelsGroundedForDrivingとは異なる)を基準にしていた。ランプの
	// 途中(急カーブやバンプ)でup.Dot(surfaceNormal)が1フレームだけm_wheelsDownThresholdを
	// 下回ると、このランプアップが0にリセットされ、高速なカーブの追従にまさにフルの強さが
	// 必要なときにオートレベル補正が絞られてしまい、別の経路を通って「カーブの途中で接地を
	// 失う」という同じ症状のリスクがあった。代わりにwheelsGroundedForDrivingを基準にする
	// ことで、実際に面へ触れ続けている間の瞬間的な向きのちらつきではなく、グレース期間を
	// 尊重した本当の接触喪失でのみリセットされるようになる。
	m_canDriveDuration = wheelsGroundedForDriving ? (m_canDriveDuration + deltaSeconds) : 0.0f;

	// NOTE(修正): Phase 6 エアロール。RigidBodyDesc::angularFactorは生成時の*初期*値のみを
	// 設定する(Car::Init()参照)ため、canDriveに基づいてここでライブに切り替える。床の上を
	// 走行中はY軸のみにロックする(エアロールが存在する前と変わらない -- 接地中はバンプ/
	// 接触で車がスピンアウトしないようにする)。それ以外の場合は(1,1,1)へアンロックし、
	// 本物の衝突/重力トルクが、(wheels-downでない、あるいは縁の上に乗っているなどで)
	// バランスを崩して着地した車を、傾いたまま永遠に凍結させておくのではなく自然に転倒
	// させられるようにする -- これはエアロール以前は到達不可能だった。そもそも車が軸外れの
	// 状態になることがなかったため。
	//
	// 特に*ワールド*Y軸へロックすることが意味を持つのは、走行面自身の法線がワールドUp
	// (床)である間だけだった -- Bulletのsetangularfactorはワールド空間の軸ロックであり、
	// 壁/天井のsurfaceNormalのような「このひとつの任意に傾いた軸周りの回転以外すべてを
	// ロックする」という表現をする方法がない。代わりに、それ以外の面を走行中は(1,1,1)へ
	// アンロックしたままにする: ApplySteering()は既に、このロックとは無関係に毎フレーム
	// 直接SetAngularVelocity()経由で角速度を完全に上書きしている(その専用コメント参照)
	// ため、ここでロックすることの実質的な効果は、それらのフレーム*の間*での減衰だけで
	// あり、それはロック軸(ワールドY)が実際に走行している面と一致する場合にのみ価値がある。
	// NOTE(追加・調査「フリップの回転が遅い/始まりが遅れる」対応): フリップ中はX/Z軸の回転ロックをかけない。
	// 走行可能(canDrive)はジャンプやランプから離れた後もm_wheelsGroundedGracePeriod(0.3秒)の間trueのままで、
	// その間にフリップすると、ロックによりフリップの回転が毎ステップ0へ戻され、開始から最大0.3秒回らなかった
	// (実測: 自由落下中でも最初の約0.06秒で理論値の1/6しか回らない)。
	const bool onFlatFloor = canDrive && !IsFlipping() && surfaceNormal.Dot(Vector3(0.0f, 1.0f, 0.0f)) > 0.999f;
	m_physicsWorld->SetAngularFactor(m_body, onFlatFloor ? Vector3(0.0f, 1.0f, 0.0f) : Vector3(1.0f, 1.0f, 1.0f));

	// 1. ジャンプ/フリップ(Phase 3): 地上ジャンプ、ダブルジャンプ、そしてフリップ/ドッジ
	//    (方向性を持ったダブルジャンプ)はすべてApplyJump()にある。使用している要素については
	//    IsGrounded()/AreWheelsGrounded()とApplyFlip()を参照。
	//
	// NOTE(修正): trueForward/trueRight(下記の地上走行で使う平坦化されたforward/right
	// ではなく)を渡す -- ApplyJumpはこれらをフリップ/ドッジのダッシュ方向/軸と、セルフ
	// ライトの回転軸に使っており、どちらも車の実際の3D方向を必要とする。平坦化(Yをゼロに
	// して再正規化)は車がおおよそ直立している場合には問題ないが、まさに最も重要な場面で
	// 不安定/誤解を招くものになる: 鼻先/尾部を下にして静止している車(セルフライトが存在
	// する理由そのものであるケース)は、実際のforwardがほぼ垂直であり、それを無理やり
	// 平坦化すると任意の、ほぼ縮退した水平方向が生成されてしまう。
	ApplyJump(input, deltaSeconds, trueForward, trueRight, up);
	if (IsFlipping()) {
		// このフレームで開始したフリップの最初のステップからロックを外す(上のonFlatFloorは前フレームの状態で判定済み)。
		m_physicsWorld->SetAngularFactor(m_body, Vector3(1.0f, 1.0f, 1.0f));
	}

	// 2. ブースト(Phase 4): スロットル入力やcanDriveとは独立している -- 地上・空中どちらでも
	//    機能し、車の実際の(平坦化されていない)forwardを使うことで、空中でのブーストが
	//    車が実際に3D空間で向いている方向へ推力をかける。燃料/速度上限の詳細はApplyBoost()を
	//    参照。`boosting`(このフレームで実際に何か効果があったか)は、下記のステップ4の
	//    地上速度クランプに供給されるため、ブースト中の車がブーストなしの通常の最高速度へ
	//    即座に引き戻されることはない。
	const bool boosting = ApplyBoost(deltaSeconds, input.boost, trueForward, canDrive);
	m_boosting = boosting;	// Draw()用にキャッシュ。このフレームのローカル`boosting`を見られないため(推力がかかったか。最低持続時間の間も真)

	// 3. スロットル: Forward方向に沿った前進/後退のインパルス。canDriveの間のみ -- 上記の
	//    wheels-downのNOTE参照(スロットル入力は代わりにエアピッチとして再利用される。
	//    ステップ6参照)。
	m_downhillSlipWeight = 0.0f;	// 壁の上の惰行: 下で条件を満たしたフレームだけ決める
	if (canDrive) {
		const float forwardSpeedBeforeThrottle = ComputeForwardSpeed(m_physicsWorld->GetLinearVelocity(m_body), forward, surfaceNormal);
		// NOTE(修正): 以前はsurfaceNormal.yそのものを掛けていたが、約42度の斜面(normal.y=0.74)でも
		// 約7.4m/s^2のドラッグが残り、面に沿った重力成分(約4.4m/s^2)に勝って車がカーブ下部で
		// 止まったまま動かなくなっていた(ヘッドレスで再現)。約10度以下の緩い勾配では従来通り、
		// 約25度を超える勾配では0になるよう滑らかに減らす。
		float coastDragScale = std::clamp((surfaceNormal.y - 0.906f) / (0.985f - 0.906f), 0.0f, 1.0f);
		const float surfaceCoastScale = coastDragScale;	// 壁の上の惰行用: 面だけで決まる倍率(下の上り方向の例外を掛ける前)
		// NOTE(修正・壁でアクセルを離しても減速せず反対側の壁まで飛んでいく不具合): 上の
		// スケールは「急斜面で速度0のまま駐車ブレーキのように固着する」のを避けるため壁では
		// ほぼ0だが、そのせいで壁を登っている最中にアクセルを離しても重力分しか減速せず、
		// 天井や壁の上端から高速のまま放り出されていた。固着が起きるのは(速度が0付近から)下り方向
		// の時だけなので、上り方向(世界のY速度が正)に動いている間は床と同じ転がり抵抗を
		// かける。下りの挙動は従来通り。
		if (m_physicsWorld->GetLinearVelocity(m_body).y > 0.5f) {
			coastDragScale = 1.0f;
		}
		// NOTE(修正・2026-11-09): ブーストが実際にかかったフレームは、アクセルを前進の全開(+1)として扱う。
		// RocketSimの`Car::_UpdateWheels`(src/Sim/Car/Car.cpp)は、ブーストを押していて残量があると`realThrottle = 1`にして
		// 入力のスロットルを上書きする(後退の入力を押していても前進になる)。以前はここで入力のスロットルをそのまま渡していたので、
		// 後退+ブーストを押すとブーストの推力(+9.92m/s^2)と後退の力(-16m/s^2)が打ち消し合い、後退が優先されて前に進まなかった。
		// ブーストが効いていない(残量0・使い切りラッチ中)フレームは、入力どおり後退のままにする。
		// 最低持続時間(2026-11-10): +1にするのは「ボタンを押していて燃料がある」フレームだけ(m_boostHeldWithFuel)。ボタンを離した後の持続中は、
		// 推力はかかっても、スロットルは入力どおり(RocketSimの`_UpdateWheels`は`controls.boost && boost > 0`で判定し、isBoostingは見ない)。
		const float effectiveThrottle = m_boostHeldWithFuel ? 1.0f : input.throttle;
		// 壁の上の惰行(2026-12-01。Car.hのm_downhillSlipWeightの上のコメント参照): スロットル0・パワースライドのボタンを押していないときだけ。
		// 落ちる向き = 世界の下向きを面へ射影した向き。床・平らな天井では向きが決まらないので、面の傾きが小さい間(射影の長さ0.05〜0.15)は効きを0へ下げる。
		float coastAcrossScale = 0.0f;
		if (effectiveThrottle == 0.0f && !m_powerslideHeld) {
			Vector3 downhill = Vector3(0.0f, -1.0f, 0.0f) + surfaceNormal * surfaceNormal.y;
			const float downhillLength = downhill.Length();
			const float tiltWeight = std::clamp((downhillLength - 0.05f) / 0.10f, 0.0f, 1.0f);
			if (tiltWeight > 0.0f) {
				downhill /= downhillLength;
				coastAcrossScale = tiltWeight * (1.0f - std::fabs(forward.Dot(downhill)));
				if (m_powerslideAmount <= 0.0f) {
					m_downhillSlipWeight = tiltWeight * (1.0f - surfaceCoastScale);	// 惰行を弱めている面だけ(床の倍率1では0)
					m_downhillSlipDir = downhill;
					m_downhillSlipRate = m_lateralGrip * NonStickyFrictionFactor(surfaceNormal.y);
				}
			}
		}
		ApplyThrottle(deltaSeconds, effectiveThrottle, forward, forwardSpeedBeforeThrottle, coastDragScale, coastAcrossScale);
	}

	// 4. 横方向グリップ: 横方向の速度を逃がすことで、旋回中に滑るのではなく、車が向いている
	//    方向へ進むようにする(Phase 5 パワースライドは保持している間これを緩める)。
	//    canDriveの間のみ -- タイヤは4つすべてが正しい向きで接地しているときだけ道路をグリップ
	//    するし、それ以外だと空中グリップがフリップ/ドッジの横方向ダッシュ(ApplyFlip参照)を
	//    何もできないうちに消してしまう。詳細はApplyLateralGrip()を参照。
	if (canDrive) {
		ApplyLateralGrip(deltaSeconds, forward, right, m_powerslideAmount, surfaceNormal);
	}

	// 5. 最高速度クランプ: Forward軸方向の速度を前進/後退の最高速度まで制限する(Right軸とY
	//    軸はここでは一切変更しない)。canDriveの間のみ -- 空中の速度は地上の最高速度で
	//    キャップされるべきではない。
	//    速度の修正(2026-10-24): 上限は、ブーストの有無によらず常にm_boostMaxSpeed(車全体の最高速23m/s)。以前はブーストを離した
	//    瞬間に14.1m/sへ1フレームで切り詰めていて(22.1->14.1)、速度が一瞬で戻される感覚があった。RocketSimには14.1m/s超を
	//    切り詰める処理は無く、アクセルの力が0になるだけ(Car.cpp:377,409、RLConst.h:446-452)。
	if (canDrive) {
		ClampForwardSpeed(forward, right, m_boostMaxSpeed, surfaceNormal);
	}

	// NOTE(修正): 壁/天井走行、その2。重力は常にワールド-Yであり、この車には実物のRLの
	// レイキャストホイールのような本物の対抗力を生む機構(サスペンション)がない -- これが
	// ないと、重力は壁や天井への加速を止めた瞬間に車をそのまま引き剥がしてしまう。これは
	// 走行中、毎フレーム現在の面から*離れる*方向(+surfaceNormalに沿う方向)の速度成分だけを
	// 打ち消し、それ以外(静止中に重力で「壁を滑り落ちる」ような、現実的な挙動を含む)は
	// 一切手を付けない。床の上では厳密に無変化: そこでは重力のsurfaceNormalに沿った成分は
	// 既に負(床へ「食い込む」方向 -- 通常の、想定内の挙動で、補正は不要)であり、正/外向きに
	// なることはない。ジャンプフレームではスキップされ、壁ジャンプの外向きの押し出しがこの
	// 同じチェックによって即座に打ち消されてしまわないようにしている。
	//
	// 以前はwheelsGroundedForDrivingだけでなくcanDrive(wheelsDownも要求する)でゲート
	// されていた -- 一度もジャンプを押していないのに車が壁から落ちると報告された。面へ
	// 張り付くことは純粋に接触の問題(重力に対抗すべき何かが近くにあるかどうか)であって
	// 向きの問題ではない。ここでwheelsDownを要求すると、傾きが走行向きの許容範囲からわずかに
	// 外れていた車(ApplySteeringのランプされたオートレベル、m_autoLevelRampUpDuration参照、
	// がランプに着地した直後にまさに追いついている最中であっても)は、重力への対抗が最も
	// 必要とされるまさにその瞬間に張り付く力を取り上げられてしまい、短い自己修正のぐらつき
	// ではなく本当の引き剥がしへと拡大してしまっていた。
	// NOTE(追加・カーブ吸着/向心力アシスト、Car.hのm_adhesionStrengthMultiplierコメント
	// 参照、修正版): 最初はa=v*ω分の押し付けインパルスを追加する力ベースの案だったが、
	// ヘッドレスRPCでの実測で逆効果(貫通深度が-0.026から-0.11へ悪化)と判明したため、
	// 力を追加するのではなく、速度ベクトルを面法線の実測回転量だけ一緒に回転させる方式に
	// 変更した。大きさ(速さ)は一切変えない純粋な回転なので、新たなめり込みを作らない。
	// 平らな床・直線区間では回転角がほぼ0になるため、このブロックもほぼ無効化される。
	// NOTE(修正・横倒し着地で降りられない不具合対応): wheelsGroundedForDrivingだけでなく
	// canDrive(wheelsDownも要求する)でゲートする。すぐ下のアンチ・ピールオフ処理は
	// 「面への貼り付きは向きに関係ない接触の問題」という理由で意図的にwheelsDownを
	// 要求していないが、このカーブ追従処理は逆に「車体の向きがある程度まともな時だけ
	// 速度を面へ追従させたい」処理であり、m_minWheelsGroundedForDrivingを4輪未満へ緩和
	// したことで、壁から落ちて横倒しのまま床に一部の車輪だけ触れて静止した車を、この
	// 処理が誤って「カーブに追従中」とみなして速度をその向きへ固定し続け、
	// wheelsGroundedCount==0を条件とするスタック検知・セルフライトが発動できないまま
	// 降りられなくなる、という新しい不具合の原因になっていた。
	// NOTE(修正・壁から床への降下でカーブ手前から急減速する不具合): 壁を高速で降りてカーブに入るとき、
	// 車体の後端(進行方向の先頭)がカーブの面へ先に触れるのに、4輪の計測法線はまだ壁のまま(実測で
	// 後端が面に当たる直前でも1.6度しか傾いていなかった。本当は約27度)で、速度がまだ壁沿い(真下)の
	// まま後端が面へ衝突し、13m/sが約4m/sまで一気に削られて跳ねていた。
	// 対策は2段: (1)下の先読み回頭で、進行方向の先(車体先端から)へレイを飛ばし、これから当たる面
	// までの距離と法線から、衝突までの時間で割った分ずつ速度を(速さは変えず)回して、当たる瞬間に
	// 速度がその面に沿うようにする。(2)速度を回した分は、m_adhesionRefNormal(速度が今揃っている
	// 面法線)も同じ回転で回すことで、この後ホイールが同じ面の変化を検知したときに二重に回さない。
	if (canDrive && !input.jump && !freshLanding) {
		ApplyLookAheadDeflection(deltaSeconds);
		Vector3 targetNormal = measuredSurfaceNormal;
		if (wheelsGroundedCount == 0) {
			// 車輪のレイが全部外れている間は、measuredSurfaceNormalが古い値のまま。車体中心から今の面の向きへ
			// レイを撃ち、当たった面の法線を目標にする(Car.hのm_adhesionNoWheelRayDistance参照)。
			Vector3 rayNormal = Vector3::Zero;
			if (m_physicsWorld->Raycast(m_physicsWorld->GetPosition(m_body), -m_adhesionRefNormal, m_adhesionNoWheelRayDistance, m_body, &rayNormal, nullptr)
				&& rayNormal.LengthSquared() > 1e-6f) {
				targetNormal = rayNormal;
			}
		}
		// NOTE(変更・力ベースの面追従、段階1、2026-10-24): 以前はここで、面の法線が変わった分(上限0.15rad/フレーム)だけ
		// 速度ベクトルを回していた(吸着)。削除した。速度を面に沿わせるのは先読み回頭(ApplyLookAheadDeflection)と
		// RocketSim式のサスペンションに任せ、ここは「速度が今揃っている面」の基準法線(m_adhesionRefNormal)を
		// 計測した面へ更新するだけにする。試作の計測で、吸着の回転を外しても衝突0のまま、直接書き換える回転量が約半分になった。
		m_adhesionRefNormal = targetNormal;
	} else {
		m_adhesionRefNormal = measuredSurfaceNormal;
		m_lookAheadNormal = Vector3::Zero;
	}

	// NOTE(追加・RL型サスペンション): ジャンプ直後・フリップ・セルフライト中は、車輪のレイが
	// まだ路面に触れていても押し戻し/押し付けの力を加えない(離陸を妨げないため)。
	if (!input.jump && !suppressGroundedForRecentJump && !IsFlipping() && !IsSelfRighting()) {
		// RocketSimの押し付け力は、スロットル(ブースト残量があればブーストも)を入れている間は面の傾きに応じて強くなる(ApplySuspension参照)。
		m_stickyThrottleHeld = input.throttle != 0.0f || (input.boost && m_boostAmount > 0.0f);
		ApplySuspension(deltaSeconds);
	}

	if (wheelsGroundedForDriving && !input.jump) {
		const Vector3 preStickVel = m_physicsWorld->GetLinearVelocity(m_body);
		// NOTE(修正・壁から床への降下でカーブ手前から急減速する不具合): 速度が今揃っている面の法線
		// (m_adhesionRefNormal)基準で離脱成分を判定する。平滑化済みの法線(surfaceNormal)基準だと、
		// 先読み回頭/吸着で(これから触れるカーブの面へ)回した速度が「面から離れる成分」とみなされ、
		// このブロックが毎フレーム打ち消して(実測で13m/sの降下が約4m/sまで)速度を失っていた。
		const float awaySpeed = preStickVel.Dot(m_adhesionRefNormal);
		// NOTE(修正・カーブ区間「停止しては動く」不具合対応): 以前はawaySpeedを毎フレーム
		// 全部(100%)即座に取り除いていた。カーブ(床→壁ランプ)に速度を持ったまま
		// 進入した瞬間、車の実際の速度ベクトルはまだ新しい面の接線方向へ回頭しきって
		// いない——ApplyLateralGrip(上記ステップ4)は速度の向きをm_lateralGrip
		// (8.0/s、1フレームでは残り角度のごく一部しか詰めない)というペースで徐々に
		// 回頭させ、大きさは保つ。しかしこのawaySpeed成分は、その回頭が追いつくのを
		// 待たずに、この処理だけが毎フレーム100%即座に削除していた——実測で最大4.6m/s
		// もの正当な速度成分が、Bulletのめり込みとは無関係(FloorRampSegments引き上げ後、
		// 貫通量はほぼ0まで下がっている)に1フレームで消えていることを確認した。回転で
		// 解消すればエネルギー(速度の大きさ)は保たれるが、削除では失われる——この2つの
		// 速さのミスマッチが、カーブ進入直後に速度の大部分を失う主因だった。
		// m_wallStickRemovalRateをm_lateralGripと同程度の速さにすることで、重力による
		// 壁からの「剥がれ」(1フレームあたり最大でも重力加速度×deltaSecondsのごく小さい
		// 量)は引き続き素早く抑えつつ、カーブ進入時の一時的な大きな不整合には
		// ApplyLateralGripが速度の向きを回頭させて追いつくだけの時間を与える。
		// NOTE(追加・天井から離れるときの落下が唐突になる不具合): 面が下向き(法線y<0。壁->天井のカーブの上半分と天井)で、
		// 猶予時間中に接地輪が0本になったあとは、この除去を止める。除去を続けると、車が面に沿ったまま0.3秒間
		// 面の近くに留まり、猶予が切れた瞬間に重力で急に落ちて、ハルが天井にぶつかっていた(ヘッドレスで、離れ始めまで
		// 0.28秒・加速度の段差+5 m/s^2・天井でのぶつかり16回)。除去を止めると、車輪を失った時点から滑らかに離れる
		// (0.08秒・段差0・ぶつかり0)。天井->壁へ降りるブースト22m/sの衝突(車がランプの末端で面に沿わされたまま壁へ
		// 突っ込む)も同時に消える。床・壁(法線y>=0)は従来どおり(128車線で完全一致)。
		// 検証: docs/experiments/curve_lag/ceiling_ride.ps1、README「壁→天井カーブの浮きと天井からの離脱」。
		// NOTE(追加・力ベースの面追従、段階1、2026-10-24): 平らな天井(基準法線y < m_flatCeilingAwayStopNormalY=-0.7)では、
		// 接地輪が残っていてもこの除去を止める。除去を続けると、車が天井へ押し付けられたまま本家より長く(1.5秒)乗り続けた。
		// 止めると、RocketSimの押し付け力(重力の0.5倍で、重力に負ける)だけが働き、ブーストありで約0.5秒で離れる。
		// 壁・カーブ(法線y >= -0.7)では従来どおり除去する(止めるとカーブ途中で車輪が浮く: 試作の計測でライド10/20)。
		// 検証: docs/experiments/curve_lag/README.md「『力で面に沿わせる方式』(B案)の試作と計測」(H4c)。
		const bool flatCeiling = m_adhesionRefNormal.y < m_flatCeilingAwayStopNormalY;
		const bool ceilingSideNoWheels = wheelsGroundedCount == 0 && m_lastSurfaceNormal.y < kCeilingSideNormalY;
		if (awaySpeed > 0.0f && !ceilingSideNoWheels && !flatCeiling) {
			const float removalFactor = std::clamp(m_wallStickRemovalRate * deltaSeconds, 0.0f, 1.0f);
			m_physicsWorld->SetLinearVelocity(m_body, preStickVel - m_adhesionRefNormal * (awaySpeed * removalFactor));
		}
	}

	// NOTE(修正): 自動スタックリカバリ。ApplyJump内のジャンプトリガーによるセルフライトは、
	// 車が実際に何かの上に乗っていることを検出するためにtouchingGround(車の中心からの
	// 単一レイ)を必要とする -- しかし、鼻先/尾部や側面で立っている車は、その中心レイでさえ
	// 完全に地面を外してしまうほど(中心が遠すぎる)傾くことがあり、その場合touchingGroundは
	// falseのままとなり、プレイヤーは何を押してもリカバリをトリガーできなくなってしまう。
	// そのレイとは独立に、車がwheels-groundedでなく、既にフリップ/セルフライト中でもなく、
	// m_stuckDuration秒間ほぼ静止状態(m_stuckSpeedThreshold)に落ち着いている場合は、
	// *何か*(床、壁、あるいは自分自身の縁)に対してスタックしていると安全に見なし、車の
	// 実際の現在の傾きを使ってとにかくセルフライトを開始する -- StartSelfRight()が既に
	// 提供しているのと全く同じリカバリを、プレイヤーがスペースを押す必要なく単にトリガー
	// するだけ。
	//
	// 以前は`wheelsGroundedCount == 0`(何も触れていない)ではなく`!wheelsGrounded`
	// (4輪すべての接地ではない)でゲートされていた -- 壁/天井走行が存在する前は無害だった。
	// 通常の床走行では、通り過ぎる一瞬にだけ1〜3輪を失うことはあっても(上記の
	// m_wheelsGroundedGracePeriod参照)、丸1秒間ということは決してなかったため。しかし、
	// このアリーナの湾曲した床-壁ランプのジオメトリを横切る際には、持続的な瞬間の間、4つの
	// ホイールレイのうち実際に1〜3本しかヒットしない状態が本当に起こりうる(ホイールが
	// 曲がり角をまたいでいる状態)。そして、その区間をゆっくり慎重に登る動き(速度が
	// m_stuckSpeedThreshold未満)が、m_stuckDurationを超えてその状態に留まってしまうことが
	// あった -- それが、実際にはまだ正当に走行できていた壁から車を引き剥がしてしまう、
	// ワールドUp相対のセルフライトを誤ってトリガーしていた。ゼロ輪接地を要求することで、
	// これを、本当に使える接触が全くない状態で何かに対して静止している場合だけに絞り込む
	// ことができ、これが書かれた本来の目的である鼻先/尾部/縁のケース(その場合、4つの
	// ホイール角レイのどれも何ら有用な方向を指していない)はそれでも引き続きカバーされる。
	if (wheelsGroundedCount == 0 && !IsFlipping() && !IsSelfRighting()) {
		const float speed = m_physicsWorld->GetLinearVelocity(m_body).Length();
		// NOTE(追加・壁/天井から落ちて逆さまに着地したまま滑り続ける不具合対応): 逆さま/横倒しで
		// 床(ワールド下方向の中心レイが当たる面)に乗っている車は、速度が残って滑り続けている間は
		// 上記の「ほぼ静止」条件を満たさず、ヘッドレスで数十m滑って反対側の壁まで到達しても
		// セルフライトが発動しなかった。この状態(ワールドUp基準で車輪が下を向いていない+床の上)
		// では、速度に関係なく同じ猶予(m_stuckDuration)でセルフライトを開始する。壁/天井走行中は
		// 中心レイが床を捉えないため、この条件には該当しない。
		// 着地後に大きく傾いたまま(up.y<m_selfRightStopThreshold、約26度超)4輪とも接地せず床の上に
		// 留まる状態も同様に扱う(ヘッドレスで、着地後に車輪0本のまま傾いて滑り続ける状態を確認した)。
		const Vector3 bodyUpForStuck = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), m_physicsWorld->GetRotation(m_body));
		// 中心からのレイ(IsGrounded)は許容距離が短く、鼻先や縁で立った車(中心が床から0.3〜0.6m)を
		// 捉えられないため、車体の最大半径(約0.7m)以内に床があるかどうかで判定する。
		// NOTE: 傾きのしきい値はセルフライトの終了条件(m_selfRightStopThreshold、既定0.9)より
		// 大きくしてはならない(終了直後にまた発動して1秒ごとに跳ね続けるため)。
		const bool invertedOnFloor = bodyUpForStuck.y < m_selfRightStopThreshold
			&& (IsGrounded() || m_physicsWorld->Raycast(m_physicsWorld->GetPosition(m_body), Vector3(0.0f, -1.0f, 0.0f), 0.7f, m_body));
		if (speed < m_stuckSpeedThreshold || invertedOnFloor) {
			m_stuckTimer = (m_stuckTimer < 0.0f) ? 0.0f : (m_stuckTimer + deltaSeconds);
			if (m_stuckTimer >= m_stuckDuration) {
				StartSelfRight(trueForward, up);
				m_stuckTimer = -1.0f;
			}
		} else {
			m_stuckTimer = -1.0f;
		}
	} else {
		m_stuckTimer = -1.0f;
	}

	// 6. 回転: フリップ/ドッジ(Phase 3)とセルフライト(ApplyJump参照)は、それぞれ自身の
	//    速い固定軸の回転で一時的に制御を奪う。接地+直立している車は通常の速度ベースの
	//    Y軸ステアリングを得る。それ以外の現在走行できない車(空中、あるいは接地しているが
	//    wheels-down/wheels-groundedでなく、セルフライトも進行中でない)は、フルの
	//    ピッチ/ヨー/ロールのエアコントロール(ApplyAirControl()、Phase 6 エアロール)を
	//    得る。
	// NOTE(追加・STEP10/12): 車輪が3本以上接地したらフリップとピッチロックを終了する(RocketSim: 接地3本以上で
	// isFlipping/hasFlippedをリセット)。旧実装は着地後もタイマーが切れるまで回転を強制し続けていた。
	// m_flipTimer > 0は、フリップ開始と同じフレーム(まだ0)に誤って終了しないためのガード。
	// 「走行可能」(canDrive、車輪m_minWheelsGroundedForDriving本以上が実際に接地、グレース期間は含めない)
	// になるとangularFactorがY軸のみへロックされ、フリップの角加速度では車体が回らなくなる(実測: 鼻先と
	// 2輪で着地すると、フリップが続いたまま約0.6秒傾いて固まった)。RocketSimの3本以上に加え、この
	// ロック条件でも終了する。
	const bool landedForFlip = wheelsGroundedCount >= 3
		|| (canDrive && wheelsGroundedCount >= m_minWheelsGroundedForDriving);
	if (landedForFlip) {
		if (IsFlipping() && m_flipTimer > 0.0f) {
			m_flipTimer = -1.0f;
			m_flipCancelling = false;
		}
		m_pitchLockTimer = -1.0f;
	} else if (m_pitchLockTimer >= 0.0f) {
		m_pitchLockTimer -= deltaSeconds;
	}
	if (IsFlipping() || IsSelfRighting() || !canDrive) { m_steerCmdValid = false; }	// 地上のステア分岐を通らないフレームの次は、上限なしで目標へ直接設定する(ApplySteering)
	m_steerFFReason = 5;	// カーブ先読みFFは走行可能なフレームだけ評価する(下のcanDriveの分岐)。それ以外は「評価していない」
	m_steerFFRate = 0.0f;
	if (IsFlipping()) {
		// ApplyFlipへは「開始時のピッチ方向と逆か」を判定するためのaerialPitchをそのまま渡す。
		ApplyFlip(deltaSeconds, input);
	} else if (IsSelfRighting()) {
		ApplySelfRight(deltaSeconds);
	} else if (canDrive) {
		const float forwardSpeedForSteering = ComputeForwardSpeed(m_physicsWorld->GetLinearVelocity(m_body), forward, surfaceNormal);
		// パワースライド中はステアのスケール1.0(速度で弱めない)。アナログ量で通常のスケールと連続的に切り替える(離した瞬間にヨー角速度が落ちない)。
		const float baseSteeringScale = ComputeSteeringScale(forwardSpeedForSteering);
		const float steeringScale = (m_powerslideAmount <= 0.0f) ? baseSteeringScale
			: ((m_powerslideAmount >= 1.0f) ? 1.0f : baseSteeringScale + (1.0f - baseSteeringScale) * m_powerslideAmount);
		m_lastSteeringScaleUsed = steeringScale;
		const float steerDirection = UpdateSteerDirection(forwardSpeedForSteering);
		m_lastSteerDirection = steerDirection;
		m_lastForwardSpeedForSteering = forwardSpeedForSteering;
		// NOTE(修正・壁から床への降下でカーブ手前から急減速する不具合): 速度だけ先に回しても、車体の向きの
		// 目標が4輪平均の平滑化法線のままだと車体が遅れ、(横グリップが速度を車体の向きへ引き戻し、車体
		// 先端も面へ先に当たって)速度が削られる。先読みで見つけた面の法線も車体の向きの目標へ混ぜる。
		Vector3 steeringTargetUp = surfaceNormal;
		if (m_lookAheadBodyWeight > 0.0f && m_lookAheadNormal.LengthSquared() > 0.25f) {
			steeringTargetUp = surfaceNormal + m_lookAheadNormal * m_lookAheadBodyWeight;
			steeringTargetUp.Normalize();
		}
		// NOTE(追加・カーブ先読みFF): 今いる位置の面の法線は、今フレームの車輪レイの生の平均を使う
		// (車輪が接地していないフレームだけ、平滑化済みの前回値)。上の steeringTargetUp(先読みの
		// 法線を混ぜ込んだ後の目標の向き)や、平滑化で遅れる surfaceNormal は使わない。
		const Vector3 steerFFCurrentNormal = (wheelsGroundedCount > 0) ? measuredSurfaceNormal : surfaceNormal;
		const Vector3 steerFeedforward = ComputeSteerFeedforward(steerFFCurrentNormal, right);
		ApplySteering(input.steering * steerDirection, steeringScale, up, steeringTargetUp, steerFeedforward, m_canDriveDuration, deltaSeconds);
	} else {
		// NOTE(追加): Phase 6 エアロール、ボールカム相対入力。SetAirControlReferenceFrame()の
		// コメント参照 -- ArenaSceneはボールカム中はカメラ自身のforward/right/upを供給する
		// ため、エアリアル入力はプレイヤーが画面上で見ているものに対して相対的に読み取られる。
		// それ以外の場合(カーカム、あるいは一度もこれが呼ばれていない場合)は、以前通り
		// 車自身の実際の軸へフォールバックする。
		const Vector3& airForward = m_hasAirControlReferenceFrame ? m_airControlReferenceForward : trueForward;
		const Vector3& airRight = m_hasAirControlReferenceFrame ? m_airControlReferenceRight : trueRight;
		const Vector3& airUp = m_hasAirControlReferenceFrame ? m_airControlReferenceUp : up;
		// NOTE(修正・着地後に傾いたまま浮いて動かなくなる不具合): ApplyAirControlは「接地していない
		// 空中」では入力がなくても角速度を毎フレーム0へ指令し直す(回り続けないようにするため)。
		// 渡すgroundedが車の中心からのレイ(touchingGround、許容距離が短い)だけだと、鼻先や
		// 縁で立った車(中心が床から0.3〜0.6m浮いた姿勢)が空中扱いされ、角速度が0に固定され
		// 続けて倒れることができず、傾いたまま滑り続けたり立ったまま静止していた(ヘッドレスで
		// 着地の約3割で再現、角速度が正確に0.000のまま)。車体の最大半径(約0.7m)以内に
		// 床がある間は「空中」とみなさず、接触トルクで自然に倒れられるようにする。
		const bool nearGroundForAirControl = touchingGround || wheelsGroundedCount > 0
			|| m_physicsWorld->Raycast(m_physicsWorld->GetPosition(m_body), Vector3(0.0f, -1.0f, 0.0f), 0.7f, m_body);
		// 着地補助(RocketSimのオートロール): 車輪が走行可能になっていない接地(空中/1輪/横倒し・逆さ)でスロットルを入れていると、
		// 車体のUpを接地面の法線へ揃える。空中制御より前に適用する(空中制御は現在の角速度を読んで更新するため)。
		ApplyAutoRoll(deltaSeconds, input, wheelsGroundedCount, measuredSurfaceNormal);
		// RocketSimのFLIP_PITCHLOCK_EXTRA_TIME: フリップ終了後しばらくはピッチ入力を受け付けない(減衰は効く)。
		CarInput airInput = input;
		if (m_pitchLockTimer > 0.0f) {
			airInput.aerialPitch = 0.0f;
		}
		ApplyAirControl(airInput, airForward, airRight, airUp, nearGroundForAirControl, deltaSeconds);
	}

	UpdateWheelVisuals(deltaSeconds, input, canDrive);

	// 7. 見た目へ反映
	m_transform.pos = m_physicsWorld->GetPosition(m_body);

	// NOTE(修正): m_transform.rotはヨーだけを追跡する(SRT::rotはオイラー角のVector3であり、
	// GetYaw()/チェイスカメラが欲しいのは常に車の向いている方向であって、フリップ中の
	// タンブルではないため)。車の完全な3D方向 -- フリップ/ドッジやセルフライト中は今や
	// 本当に軸外れになる(ApplyFlip/ApplySelfRight参照) -- はm_rotationに別途保持され、
	// Draw()によって(オイラー角を経由せず、クォータニオンとして)直接使われる。これにより、
	// 描画されるボックスが常にY軸周りに回転しているように見えるだけでなく、実際にピッチ/
	// ロールを示すようになる。
	//
	// 以前は `2.0f * atan2(rot.y, rot.w)` だった -- これはクォータニオンが純粋なY軸回転で
	// あるときにしか実際にはきれいなヨーを抽出できない。車に本物のピッチ/ロールが少しでも
	// ある瞬間(フリップ中、セルフライト中、逆さま、あるいは本当にタンブルしている場合)、
	// その式は車の実際の水平方向の向きに対応しなくなり、フレームごとに激しく振れることが
	// ある -- そしてCameraChaseはこれを軌道ヨー(SetTargetYaw)へ直接供給しているため、
	// それがフリップ中にチェイスカメラが「暴れる」という形で現れていた(実際にそう報告
	// された)のであって、カメラ自体に何か問題があったわけではなかった。代わりに
	// trueForward自身の水平(XZ)射影からヨーを導出することで、どんな向きでもwell-definedと
	// なり、車がタンブルする間も滑らかに変化する。これはこの関数の他の箇所で実際にforward
	// がどう計算されているかとも一致する。trueForwardがほぼ真上/真下を向いている場合
	// (フリップの途中で一瞬起こりうる)だけは本当に不定になる -- その狭いウィンドウでは
	// そもそも計算すべき意味のある「向いている方向」が存在しないため、その特異点付近で
	// 数値的にノイズの多いatan2の結果へスナップするのではなく、前のフレームのヨーをそのまま
	// 残す。
	const float horizontalForwardLenSq = trueForward.x * trueForward.x + trueForward.z * trueForward.z;
	if (horizontalForwardLenSq > m_yawSingularityThresholdSq) {
		const float yaw = std::atan2(trueForward.x, trueForward.z);
		m_transform.rot = Vector3(0.0f, yaw, 0.0f);
	}
	m_rotation = rot;
}

CarDebugInfo Car::GetDebugInfo(const CarInput& lastInput) const
{
	CarDebugInfo info{};
	info.throttle = lastInput.throttle;
	info.steering = lastInput.steering;
	info.maxForwardSpeed = m_maxForwardSpeed;
	info.maxReverseSpeed = m_maxReverseSpeed;
	info.accelPower = m_accelPower;
	info.turnSpeed = m_turnSpeed;
	info.brakePower = m_brakePower;
	info.lateralGrip = m_lateralGrip;
	info.powersliding = lastInput.powerslide;
	info.effectiveLateralGrip = (m_powerslideAmount > 0.0f) ? (m_lateralGrip * (1.0f + (m_powerslideGripMultiplier - 1.0f) * m_powerslideAmount)) : m_lateralGrip;
	info.powerslideAmount = m_powerslideAmount;
	info.steeringScaleUsed = m_lastSteeringScaleUsed;
	info.lateralGripUsed = m_lastLateralGripUsed;
	info.steerDirectionUsed = m_lastSteerDirection;
	info.forwardSpeedForSteering = m_lastForwardSpeedForSteering;
	info.steerInsuranceCount = m_steerInsuranceFireCount;
	info.steerInsuranceLastFwd = m_steerInsuranceLastFwd;
	info.steerCmd = m_steerCmd;
	info.steerCmdTarget = m_steerCmdTarget;
	// NOTE(修正): grounded/wheelsTouchingCount/wheelsGrounded/wheelsDownは、以前はそれぞれが
	// Update()とは独立に自前でレイキャスト(IsGrounded() + CountWheelsGrounded()、合計5本の
	// レイ)を再実行していた。しかしUpdate()は同じこのフレームの少し前に、同じ物理状態を
	// 使ってまさに同じことを既に計算していた。これは以前はデバッグビューが開いている間だけ
	// 余分なコストがかかるものだったが、ArenaSceneが無条件に1フレームにつき一度
	// CarDebugInfoをキャッシュするようになった時点で(m_lastCarDebugInfo、デバッグパネルと
	// ブーストHUDの両方が2回ではなく1回の呼び出しを共有できるように)、デバッグUIが表示
	// されているかどうかに関わらずこれが毎フレーム実行されるようになり、Carの1フレームあたり
	// のレイキャスト数が倍になっていた。代わりにUpdate()自身のキャッシュ済みの結果
	// (m_lastTouchingGround、m_lastWheelsGroundedCount、m_lastSurfaceNormal -- すべて
	// m_lastCanDrive/m_lastTrueForwardなどと同じ方法で既にキャッシュされている)を読むことで、
	// 重複したレイキャストを完全に取り除く。
	// NOTE(修正): 表示上の「接地」は、中心レイだけでなく車輪のレイが1本でも路面に触れていれば
	// trueとする(壁やカーブでは中心レイ(ワールド下向き)が路面を捉えず、車輪は接地していても
	// 「Grounded: no」と表示され、実際の走行判定とも食い違っていた)。
	info.grounded = m_lastTouchingGround || m_lastWheelsGroundedCount > 0;
	info.doubleJumpAvailable = m_doubleJumpAvailable;
	info.flipTimeoutTimer = m_flipTimeoutTimer;
	info.flipping = IsFlipping();
	info.flipCancelling = m_flipCancelling;
	info.dodgeCount = m_dodgeCount;
	info.dodgeVelocityBefore = m_lastDodgeVelocityBefore;
	info.dodgeDelta = m_lastDodgeDelta;
	info.dodgeVelocityAfter = m_lastDodgeVelocityBefore + m_lastDodgeDelta;
	info.dodgeForwardY = m_lastDodgeForwardY;
	info.wheelSteerAngle = m_wheelSteerAngle;
	info.wheelSpinAngle = m_wheelSpinAngle;
	info.wheelsTouchingCount = m_lastWheelsGroundedCount;
	info.wheelsGrounded = (info.wheelsTouchingCount == 4);
	info.wheelsDown = IsWheelsDown(m_lastSurfaceNormal);
	info.selfRighting = IsSelfRighting();
	info.stuckTimer = m_stuckTimer;
	info.boostAmount = m_boostAmount;
	info.boostCapacity = m_boostCapacity;
	info.boosting = lastInput.boost && m_boostAmount > 0.0f;
	info.boostRegenTimer = m_boostRegenTimer;

	if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
		const Quaternion rot = m_physicsWorld->GetRotation(m_body);
		info.forward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), rot);
		info.right = Vector3::Transform(Vector3(1.0f, 0.0f, 0.0f), rot);
		info.up = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), rot);

		const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
		const Vector3 horizontalVel(vel.x, 0.0f, vel.z);
		info.speed = horizontalVel.Length();
		info.forwardSpeed = horizontalVel.Dot(info.forward);
		info.supersonic = info.speed >= m_supersonicThreshold;

		info.penetrationDepth = m_physicsWorld->GetMaxPenetrationDepth(m_body, &info.penetrationNormal);
		info.canDrive = m_lastCanDrive;
		info.angularSpeed = m_physicsWorld->GetAngularVelocity(m_body).Length();
		info.angularVelocity = m_physicsWorld->GetAngularVelocity(m_body);
		info.surfaceNormal = m_lastSurfaceNormal;
		info.steerFFReason = m_steerFFReason;
		info.steerFFRate = m_steerFFRate;
		info.steerFFAngleDeg = m_steerFFAngleDeg;
		info.steerFFDistance = m_steerFFDistance;
		for (int i = 0; i < 6; ++i) {
			info.steerFFCounts[i] = m_steerFFCounts[i];
		}
	}

	return info;
}

void Car::Draw()
{
	// NOTE(更新): 以前はSRT::GetMatrix()を使うBoxDrawerDraw(m_transform, m_color)だった。
	// これはオイラー角(Yaw/Pitch/Roll)から回転を再構築するが、m_transform.rotは常にヨーしか
	// 保持しない(Update()参照)ため、フリップ/ドッジが物理ボディを実際に軸外れへ回転させ
	// 始めても、ボックスは視覚的には決してピッチ/ロールしなかった。代わりに、Matrix4x4
	// オーバーロード経由で物理クォータニオン(m_rotation)から直接ワールド行列を構築する
	// ことで、フリップが正しく描画されるようにする。
	// NOTE(追加・車のモデル変更): 見た目は3Dモデル(CarModel)で描く。物理形状(m_size)は変えず、モデルは一様スケールで
	// ヒットボックスに収まる大きさになる。ロードできなかった場合だけ、従来のボックス+円柱へフォールバックする。
	// リプレイ(⑧)の間は、描画の上書き(SetDrawOverride)の値で描く。物理・Update の値には触れない(見た目だけ)。
	const Vector3 drawPos = m_hasDrawOverride ? m_drawOverridePose.position : m_transform.pos;
	const Quaternion drawRot = m_hasDrawOverride ? m_drawOverridePose.rotation : m_rotation;
	const float drawWheelSteer = m_hasDrawOverride ? m_drawOverridePose.wheelSteer : m_wheelSteerAngle;
	const float drawWheelSpin = m_hasDrawOverride ? m_drawOverridePose.wheelSpin : m_wheelSpinAngle;
	const bool drawBoosting = m_hasDrawOverride ? m_drawOverridePose.boosting : m_boosting;
	const bool usingModel = m_useModel && CarModel::Get().EnsureLoaded();
	const CarTypeConfig& type = CarTypes::Current();
	if (usingModel) {
		const Matrix4x4 modelBase = Matrix4x4::CreateFromQuaternion(drawRot) * Matrix4x4::CreateTranslation(drawPos);
		CarModel::Get().Draw(modelBase, type, m_modelVariant, drawWheelSteer, drawWheelSpin);
		m_wheelVisualRadius = CarModel::Get().GetWheelVisualRadius(type);
	}

	const Matrix4x4 world = Matrix4x4::CreateScale(m_size)
		* Matrix4x4::CreateFromQuaternion(drawRot)
		* Matrix4x4::CreateTranslation(drawPos);
	if (!usingModel) {
		BoxDrawerDraw(world, m_color);
	}

	// NOTE(追加): タイヤ: 純粋に見た目だけのもの(物理形状は今も単一のボックスのまま。
	// Car::Init()参照)で、GetWheelLocalOffsets()が接地判定用にCountWheelsGrounded()へ
	// 渡すのと同じ位置に描画される。そのため、表示されているものは常に実際にチェックされて
	// いるものと一致する。CylinderDrawerのメッシュはデフォルトでは高さがローカルYに沿って
	// 直立している(CylinderDrawer.cpp参照)。RotationZ(90度)でそれを横に倒すことで、
	// オフセットと車自身のワールド回転/位置が(上のボディと同じScale -> Rotate -> Translate
	// の順序で)適用される前に、本物のホイール/車軸のように車のローカルRight(X)軸周りに
	// 回転するようになる。
	constexpr float kHalfPi = 1.57079632679f;
	const Matrix4x4 carRotation = Matrix4x4::CreateFromQuaternion(drawRot);
	Vector3 wheelLocalOffsets[4];
	GetSuspensionRayOffsets(wheelLocalOffsets);
	for (int wi = 0; wi < 4 && !usingModel; ++wi) {	// モデルを使っている間は、モデルにタイヤが含まれている
		// タイヤは当たり判定の底ではなく、地面(静止時)に着くように描く。箱は当たり判定そのものなので下げない。
		const float wheelRadius = (wi < 2) ? type.frontRadius : type.backRadius;
		const Vector3 groundedOffset(wheelLocalOffsets[wi].x, -(m_size.y * 0.5f + m_visualDrop) + wheelRadius, wheelLocalOffsets[wi].z);
		const Matrix4x4 wheelWorld = Matrix4x4::CreateScale(wheelRadius, m_wheelWidth, wheelRadius)
			* Matrix4x4::CreateRotationZ(kHalfPi)
			* Matrix4x4::CreateTranslation(groundedOffset)
			* carRotation
			* Matrix4x4::CreateTranslation(drawPos);
		CylinderDrawerDraw(wheelWorld, m_wheelColor);
	}

	// NOTE(追加): Phase 4 ブーストの炎。純粋に見た目だけのもので、m_boosting中のみ描画される
	// (Update()参照)。実物のOctaneのヒットボックスの比率に合わせて、この車は高さ/幅よりも
	// (m_size.zで)明らかに長いため、炎はリアバンパーの後ろ(-Forward)に位置し、車から
	// さらに後方へ向けて伸びる -- 吸気口ではなくロケットの噴射口に合わせた形。
	// ConeDrawerInit(true)(game.cpp参照)は、円錐の頂点をローカル+Y、底面をローカル-Yに
	// して構築する(CConeMesh::Initの`bottomup`コメントの通り)。RotationX(-90度)はその
	// +Yの頂点をローカル-Z(後方)へマッピングするため、炎の先端は車から離れる方向へ
	// 伸びる。この符号はメッシュ自身のコメントからのベストゲスであり、この環境では目視で
	// 確認できていない -- 見てみて向きが逆だった場合は符号を反転させること(代わりに
	// +kHalfPiを使う)。
	if (drawBoosting && m_drawConeFlame) {
		const float halfLength = m_size.z * 0.5f;
		Vector3 flameLocalOffset(0.0f, 0.0f, -(halfLength + m_boostFlameLength * 0.5f));
		if (usingModel) {
			// モデルの排気口(車体の後ろ端)から後ろへ伸ばす。
			const Vector3 exhaust = CarModel::Get().GetExhaustLocal(type);
			flameLocalOffset = Vector3(exhaust.x, exhaust.y, exhaust.z - m_boostFlameLength * 0.5f);
		}
		const Matrix4x4 flameWorld = Matrix4x4::CreateScale(m_boostFlameRadius, m_boostFlameLength, m_boostFlameRadius)
			* Matrix4x4::CreateRotationX(-kHalfPi)
			* Matrix4x4::CreateTranslation(flameLocalOffset)
			* carRotation
			* Matrix4x4::CreateTranslation(drawPos);
		ConeDrawerDraw(flameWorld, m_boostFlameColor);
	}
}

void Car::DrawShadowCaster() const
{
	// 描く姿勢は Draw と同じ(リプレイの間は描画の上書きの値)。予備の箱・円錐の炎は影を落とさない。
	const Vector3 drawPos = m_hasDrawOverride ? m_drawOverridePose.position : m_transform.pos;
	const Quaternion drawRot = m_hasDrawOverride ? m_drawOverridePose.rotation : m_rotation;
	const float drawWheelSteer = m_hasDrawOverride ? m_drawOverridePose.wheelSteer : m_wheelSteerAngle;
	const float drawWheelSpin = m_hasDrawOverride ? m_drawOverridePose.wheelSpin : m_wheelSpinAngle;
	if (!(m_useModel && CarModel::Get().EnsureLoaded())) {
		return;
	}
	const Matrix4x4 modelBase = Matrix4x4::CreateFromQuaternion(drawRot) * Matrix4x4::CreateTranslation(drawPos);
	CarModel::Get().DrawDepth(modelBase, CarTypes::Current(), drawWheelSteer, drawWheelSpin);
}

// NOTE(追加): チューニング値をImGuiのスライダーとしてまとめて描画する(Car.hのDrawTuningUI
// 宣言のコメント参照)。上限・下限は、それぞれの値の元々のデフォルト値を基準に「常識的に
// 動かしそうな範囲」を目分量で設定したものであり、実際のロケットリーグの資料に基づくもの
// ではない。カテゴリごとにTreeNodeでまとめ、パネル全体が縦に長くなりすぎないようにしている。
void Car::DrawTuningUI()
{
	if (Tune::TreeNode("質量")) {
		if (Tune::SliderFloat("Mass", &m_mass, 50.0f, 1000.0f)) {
			// NOTE: m_massを書き換えただけではBullet側の実際の質量・慣性テンソルは
			// 古いままなので、SetMass()で明示的に同期する(IPhysicsWorld::SetMassの
			// コメント参照)。
			if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
				m_physicsWorld->SetMass(m_body, m_mass);
			}
		}
		Tune::TreePop();
	}

	if (Tune::TreeNode("移動")) {
		Tune::SliderFloat("MaxForwardSpeed", &m_maxForwardSpeed, 5.0f, 60.0f);
		Tune::SliderFloat("MaxReverseSpeed", &m_maxReverseSpeed, 5.0f, 40.0f);
		Tune::SliderFloat("AccelPower", &m_accelPower, 500.0f, 15000.0f);
		Tune::SliderFloat("TurnSpeed", &m_turnSpeed, 0.5f, 15.0f);
		Tune::SliderFloat("BrakePower", &m_brakePower, 1000.0f, 30000.0f);
		Tune::SliderFloatTransient("RS CoastingBrakeFactor(保存しない)", &m_coastingBrakeFactor, 0.0f, 1.0f);
		Tune::SliderFloatTransient("RS StoppingForwardSpeed(保存しない)", &m_stoppingForwardSpeed, 0.0f, 2.0f);
		Tune::SliderFloat("BrakeEngageThreshold", &m_brakeEngageThreshold, 0.0f, 5.0f);
		Tune::SliderFloat("LateralGrip", &m_lateralGrip, 0.0f, 30.0f);
		Tune::SliderFloat("PowerslideGripMultiplier", &m_powerslideGripMultiplier, 0.0f, 1.0f);
		Tune::SliderFloatTransient("RS PowerslideRiseRate(保存しない)", &m_powerslideRiseRate, 0.5f, 1000.0f);
		Tune::SliderFloatTransient("RS PowerslideLatDragRate(1/s。0=速さを保つ従来。保存しない)", &m_powerslideLatDragRate, 0.0f, 60.0f);
		Tune::SliderFloatTransient("RS HandbrakeLatFactor(保存しない)", &m_powerslideHandbrakeLatFactor, 0.0f, 1.0f);
		Tune::SliderFloatTransient("RS PowerslideFallRate(保存しない)", &m_powerslideFallRate, 0.5f, 1000.0f);
		Tune::SliderFloat("LowSpeedFullSteerThreshold", &m_lowSpeedFullSteerThreshold, 0.0f, 10.0f);
		Tune::SliderFloat("MinSteeringScaleAtRest", &m_minSteeringScaleAtRest, 0.0f, 1.0f);
		Tune::SliderFloat("HighSpeedSteerFalloffStart", &m_highSpeedSteerFalloffStart, 0.0f, 40.0f);
		Tune::SliderFloat("MinSteeringScaleAtMaxSpeed", &m_minSteeringScaleAtMaxSpeed, 0.0f, 1.0f);
		Tune::SliderFloat("LowSpeedYawBlendStart", &m_lowSpeedYawBlendStart, 0.0f, 20.0f);
		Tune::SliderFloat("LowSpeedYawBlendEnd", &m_lowSpeedYawBlendEnd, 0.0f, 20.0f);
		Tune::SliderFloat("LowSpeedYawGain", &m_lowSpeedYawGain, 0.5f, 1.5f);
		Tune::SliderFloat("SteerYawAccel", &m_steerYawAccel, 0.0f, 300.0f);	// ステア項の変化量の上限[rad/s^2](0=上限なし)
		Tune::SliderFloat("SteerPsYawAccel", &m_steerPsYawAccel, 0.5f, 60.0f);	// パワースライド量1のときの上限[rad/s^2]
		Tune::TreePop();
	}

	if (Tune::TreeNode("ブースト")) {
		Tune::Checkbox("UnlimitedBoost", &m_unlimitedBoost);
		Tune::TextDisabled("  ※ボット戦では無効(常に有限)。この項目はトレーニングにだけ効く");	// 表示だけ(保存しない)
		Tune::SliderFloat("BoostCapacity", &m_boostCapacity, 10.0f, 300.0f);
		Tune::SliderFloatTransient("BoostAmount", &m_boostAmount, 0.0f, 300.0f);
		Tune::SliderFloat("BoostDrainRate", &m_boostDrainRate, 1.0f, 100.0f);
		Tune::SliderFloat("BoostAccelPower", &m_boostAccelPower, 100.0f, 10000.0f);
		Tune::SliderFloat("BoostMaxSpeed", &m_boostMaxSpeed, 10.0f, 100.0f);
		Tune::SliderFloat("SupersonicThreshold", &m_supersonicThreshold, 5.0f, 100.0f);
		Tune::SliderFloat("BoostRegenDelay", &m_boostRegenDelay, 0.0f, 20.0f);
		Tune::SliderFloat("BoostRegenRate", &m_boostRegenRate, 0.0f, 100.0f);
		Tune::SliderFloat("BoostFlameLength", &m_boostFlameLength, 0.0f, 2.0f);
		Tune::SliderFloat("BoostFlameRadius", &m_boostFlameRadius, 0.0f, 1.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("ジャンプ")) {
		Tune::SliderFloat("JumpSpeed", &m_jumpSpeed, 0.5f, 10.0f);
		Tune::SliderFloat("JumpMaxHoldDuration", &m_jumpMaxHoldDuration, 0.0f, 1.0f);
		Tune::SliderFloat("JumpHoldForce", &m_jumpHoldForce, 0.0f, 15000.0f);
		Tune::SliderFloat("SelfRightJumpSpeed", &m_selfRightJumpSpeed, 0.0f, 5.0f);
		Tune::SliderFloat("SelfRightForwardVerticalThreshold", &m_selfRightForwardVerticalThreshold, 0.0f, 1.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("フリップ")) {
		Tune::SliderFloat("FlipTimeoutDuration", &m_flipTimeoutDuration, 0.1f, 5.0f);
		Tune::SliderFloat("FlipImpulseSpeed", &m_flipImpulseSpeed, 1.0f, 40.0f);
		Tune::Checkbox("UseCarModel", &m_useModel);
		Tune::SliderInt("ModelColor", &m_modelVariant, 0, 4);
		Tune::Checkbox("WheelSteerVisual", &m_wheelSteerVisualEnabled);
		Tune::Checkbox("WheelSpinVisual", &m_wheelSpinVisualEnabled);
		Tune::SliderFloat("WheelMaxSteerAngle", &m_wheelMaxSteerAngle, 0.0f, 0.9f);
		Tune::SliderFloat("FlipZDamp", &m_flipZDamp, 0.0f, 0.9f);
		Tune::SliderFloat("FlipMaxAngularSpeed", &m_flipMaxAngularSpeed, 1.0f, 20.0f);
		Tune::SliderFloat("FlipPitchAccel", &m_flipPitchAccel, 0.0f, 400.0f);
		Tune::SliderFloat("FlipRollAccel", &m_flipRollAccel, 0.0f, 400.0f);
		Tune::SliderFloat("FlipPitchLockExtra", &m_flipPitchLockExtraTime, 0.0f, 1.0f);
		Tune::Checkbox("AutoRollEnabled", &m_autoRollEnabled);
		Tune::Checkbox("AutoRollRequiresThrottle", &m_autoRollRequiresThrottle);
		Tune::SliderFloat("AutoRollTorque", &m_autoRollTorque, 0.0f, 200.0f);
		Tune::SliderFloat("AutoRollDamping", &m_autoRollDamping, 0.0f, 30.0f);
		Tune::SliderFloat("FlipDuration", &m_flipDuration, 0.1f, 2.0f);
		Tune::SliderFloat("FlipAngularSpeed", &m_flipAngularSpeed, 1.0f, 30.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("セルフライト")) {
		Tune::SliderFloat("WheelsDownThreshold", &m_wheelsDownThreshold, 0.0f, 1.0f);
		Tune::SliderFloat("SelfRightMaxDuration", &m_selfRightMaxDuration, 0.1f, 5.0f);
		Tune::SliderFloat("SelfRightStopThreshold", &m_selfRightStopThreshold, 0.0f, 1.0f);
		Tune::SliderFloat("SelfRightRampDuration", &m_selfRightRampDuration, 0.0f, 1.0f);
		Tune::SliderFloat("SelfRightEaseOutWindow", &m_selfRightEaseOutWindow, 0.0f, 1.0f);
		Tune::SliderFloat("SelfRightMinSpeedFraction", &m_selfRightMinSpeedFraction, 0.0f, 1.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("接地判定・ホイール")) {
		Tune::SliderFloatTransient("GroundCheckDistance(保存しない)", &m_groundCheckDistance, 0.01f, 1.0f);
		Tune::SliderFloatTransient("VisualDrop(見た目のみ・保存しない)", &m_visualDrop, 0.0f, 0.4f);
		Tune::SliderFloat("WheelWidth(見た目のみ)", &m_wheelWidth, 0.01f, 0.3f);
		Tune::SliderFloat("WheelsGroundedGracePeriod", &m_wheelsGroundedGracePeriod, 0.0f, 1.0f);
		Tune::SliderInt("MinWheelsGroundedForDriving", &m_minWheelsGroundedForDriving, 1, 4);
		Tune::Checkbox("SuspensionEnabled", &m_suspensionEnabled);
		// RocketSimの値(段階1、2026-10-24)。保存しない項目: 保存すると、後でコードの既定値を変えても古い保存値で
		// 動き続けてしまうため。本家の値から変える場合は、Car.hの既定値を変えて、理由をREADMEに記録する。
		Tune::SliderFloatTransient("RS RayLength(m)", &m_rsRayLength, 0.1f, 1.0f);
		Tune::SliderFloatTransient("RS RestTrace(m)", &m_rsRestTrace, 0.1f, 1.0f);
		Tune::SliderFloatTransient("RS Stiffness", &m_rsStiffness, 0.0f, 3000.0f);
		Tune::SliderFloatTransient("RS DampingCompression", &m_rsDampingCompression, 0.0f, 200.0f);
		Tune::SliderFloatTransient("RS DampingRelaxation", &m_rsDampingRelaxation, 0.0f, 200.0f);
		Tune::SliderFloatTransient("RS StickyAccel(重力相当)", &m_stickyAccel, 0.0f, 30.0f);
		Tune::SliderFloatTransient("RS FlatCeilingAwayStopNormalY", &m_flatCeilingAwayStopNormalY, -1.0f, 0.0f);
		Tune::SliderFloat("AirYawAccel", &m_airYawAccel, 0.0f, 60.0f);
		Tune::SliderFloat("AirPitchAccel", &m_airPitchAccel, 0.0f, 60.0f);
		Tune::SliderFloat("AirRollAccel", &m_airRollAccel, 0.0f, 100.0f);
		Tune::SliderFloat("AirMaxAngularSpeed", &m_airMaxAngularSpeed, 0.0f, 15.0f);
		Tune::SliderFloat("AirPitchDamping", &m_airPitchDamping, 0.0f, 20.0f);
		Tune::SliderFloat("AirYawDamping", &m_airYawDamping, 0.0f, 20.0f);
		Tune::SliderFloat("AirRollDamping", &m_airRollDamping, 0.0f, 20.0f);
		Tune::SliderFloat("RecentJumpSuppressionDuration", &m_recentJumpSuppressionDuration, 0.0f, 1.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("壁・天井走行 / オートレベル")) {
		// NOTE: m_yawSingularityThresholdSqはstatic constexprのためここでは調整不可
		// (コンパイル時定数。実行時に書き換える必要が出た場合は通常のメンバー変数へ変更すること)。
		Tune::SliderFloat("SurfaceNormalSmoothingRate", &m_surfaceNormalSmoothingRate, 0.0f, 1.0f);
		Tune::SliderFloat("WallRideRejectMaxNormalDot", &m_wallRideRejectMaxNormalDot, 0.0f, 1.0f);
		Tune::SliderFloat("WallRideRejectMinSpeed", &m_wallRideRejectMinSpeed, 0.0f, 30.0f);
		Tune::SliderFloat("AutoLevelGain", &m_autoLevelGain, 0.0f, 30.0f);
		Tune::SliderFloat("AutoLevelMaxSpeed", &m_autoLevelMaxSpeed, 0.0f, 30.0f);
		Tune::SliderFloat("AutoLevelOutputSmoothingRate", &m_autoLevelOutputSmoothingRate, 0.0f, 1.0f);
		Tune::SliderFloat("AutoLevelRampUpDuration", &m_autoLevelRampUpDuration, 0.0f, 1.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("カーブ先読みFF")) {
		// Car::ComputeSteerFeedforwardのコメント参照。比例制御(オートレベル)に足す、前方の面の法線が回る速さ。
		Tune::Checkbox("SteerFFEnabled", &m_steerFFEnabled);
		Tune::SliderFloat("SteerFFLookAheadTime", &m_steerFFLookAheadTime, 0.0f, 0.3f);
		Tune::SliderFloat("SteerFFMaxDistance", &m_steerFFMaxDistance, 0.1f, 3.0f);
		Tune::SliderFloat("SteerFFGain", &m_steerFFGain, 0.0f, 2.0f);
		Tune::SliderFloat("SteerFFMinSpeed", &m_steerFFMinSpeed, 0.0f, 10.0f);
		Tune::SliderFloat("SteerFFMaxAngleDeg", &m_steerFFMaxAngleDeg, 5.0f, 90.0f);
		Tune::SliderFloat("SteerFFDeadZoneDeg", &m_steerFFDeadZoneDeg, 0.0f, 5.0f);
		Tune::SliderFloat("SteerFFRayLift", &m_steerFFRayLift, 0.1f, 2.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("スタック検知")) {
		Tune::SliderFloat("StuckSpeedThreshold", &m_stuckSpeedThreshold, 0.0f, 3.0f);
		Tune::SliderFloat("StuckDuration", &m_stuckDuration, 0.1f, 5.0f);
		Tune::TreePop();
	}
}
