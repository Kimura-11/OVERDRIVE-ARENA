#include "Ball.h"
#include "CarType.h"
#include "BallModel.h"
#include "GameEvents.h"
#include "BallTouchHistory.h"
#include "BallMarker.h"
#include "BallGoalLine.h"
#include "../system/SphereDrawer.h"
#include "../system/imgui/imgui.h"
#include "../system/TuningStore.h"
#include <algorithm>
#include <cmath>

namespace {
	// 車とボールの接触がこの時間(秒)途切れたら、次の接触を新しいBallHit(接触の立ち上がり)として演出システムへ知らせる。
	// これより短い途切れ(ドリブルのわずかな接触のちらつき)は、同じ接触が続いているものとして扱う。
	constexpr float kHitEventQuietSeconds = 0.1f;
}

void Ball::Init(IPhysicsWorld* physicsWorld, const Vector3& spawnPos)
{
	m_physicsWorld = physicsWorld;
	m_position = spawnPos;

	RigidBodyDesc desc{};
	desc.shape = RigidBodyShape::Sphere;
	desc.position = spawnPos;
	desc.radius = m_radius;
	desc.mass = m_mass;			// TODO: Bullet導入後に妥当な質量へ調整する
	desc.isStatic = false;

	m_body = m_physicsWorld->CreateRigidBody(desc);
	m_inWorld = true;

	// Bulletが車とボールの実接触を検出した物理サブステップの終了時に、追加インパルスを計算する
	// (OnCarBallContact参照)。再初期化時に古い適用tickが残らないようクリアする。
	m_lastExtraImpulseTick.clear();
	m_physicsWorld->SetCarBallContactHandler(
		[this](RigidBodyHandle car, RigidBodyHandle ball, uint64_t tick,
			const BodyStateSnapshot& carPre, const BodyStateSnapshot& ballPre, const CarBallContactPoint& contact) {
			OnCarBallContact(car, ball, tick, carPre, ballPre, contact);
		});
}

void Ball::Dispose()
{
	if (m_physicsWorld) {
		m_physicsWorld->SetCarBallContactHandler(nullptr);
	}
	if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
		m_physicsWorld->DestroyRigidBody(m_body);
	}
	m_body = INVALID_RIGID_BODY;
	m_inWorld = true;
	m_physicsWorld = nullptr;
}

bool Ball::SetInWorld(bool inWorld)
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY || m_inWorld == inWorld) {
		return false;
	}
	if (!inWorld) {
		// 外す前に動きを止める(外れている間に読む速度が、ゴール時の速いままにならないように)。
		m_physicsWorld->SetLinearVelocity(m_body, Vector3::Zero);
		m_physicsWorld->SetAngularVelocity(m_body, Vector3::Zero);
	}
	if (!m_physicsWorld->SetBodyInWorld(m_body, inWorld)) {
		return false;
	}
	m_inWorld = inWorld;
	return true;
}

bool Ball::GetCollisionInfo(IPhysicsWorld::BodyCollisionInfo* out) const
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return false;
	}
	return m_physicsWorld->GetBodyCollisionInfo(m_body, out);
}

void Ball::ResetTo(const Vector3& position)
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return;
	}
	m_physicsWorld->SetTransform(m_body, position, Quaternion::Identity);
	m_position = position;
	m_rotation = Quaternion::Identity;
}

void Ball::Update(float deltaSeconds)
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY) {
		return;
	}
	m_position = m_physicsWorld->GetPosition(m_body);
	m_rotation = m_physicsWorld->GetRotation(m_body);	// 見た目(BallModel)用。読むだけ

	// NOTE(追加): 速度の暴走を防ぐ上限クランプ。強いヒットの力積(ApplyCarHit())や
	// Bullet自身の衝突解決の組み合わせで非現実的な速度になることを防ぐ、m_maxSpinSpeed
	// と同じ考え方の処理。
	const Vector3 vel = m_physicsWorld->GetLinearVelocity(m_body);
	const float speed = vel.Length();
	if (speed > m_maxSpeed) {
		m_physicsWorld->SetLinearVelocity(m_body, vel * (m_maxSpeed / speed));
	}

	// NOTE(追加): スピンの後処理。ApplyCarHit()が加えた角速度(あるいは接触摩擦由来の
	// 角速度)を、毎フレーム上限クランプ+時間経過での減衰にかける。Bullet自身の
	// ダンピング設定(setDamping)を使わず、既存のGet/SetAngularVelocityだけで完結させる
	// ことで、IPhysicsWorldインターフェースを不必要に増やさずに済んでいる。
	Vector3 spin = m_physicsWorld->GetAngularVelocity(m_body);
	const float spinSpeed = spin.Length();
	if (spinSpeed > m_maxSpinSpeed) {
		spin *= (m_maxSpinSpeed / spinSpeed);
	}
	const float damping = std::clamp(m_angularDamping * deltaSeconds, 0.0f, 1.0f);
	spin *= (1.0f - damping);
	m_physicsWorld->SetAngularVelocity(m_body, spin);
}

// NOTE(全面更新・診断「近接球+固定遅延ではBulletの実接触とずれる」対応): 実際のRocket Leagueの
// 車→ボール衝突は2系統が合成されている。
//   (1) 通常の剛体衝突 -- BulletPhysicsWorld自身がbtConvexHullShape(車)とbtSphereShape(ボール)の
//       間で行う(この関数は一切関与しない。スピンもこちらの摩擦から自然に生まれる)。
//   (2) Psyonix独自の追加インパルス -- ボール中心へ直接加え、車には反作用を与えない。この関数は
//       こちらの再現。
//
// [VERIFIED(RocketSimのソース: https://github.com/ZealanL/RocketSim の Ball::_OnHit /
//  Arena::_BulletContactAddedCallback / RLConst.h を直接確認。RocketSimはRLの有志による逆解析で、
//  Psyonix公式ではない)] 以下はすべてそのコードに合わせた:
//   - 発動条件: 近接判定ではなく、Bulletの実接触(contact-addedコールバック)。BulletPhysicsWorldが
//     物理サブステップ(1/120秒=RLと同じtickレート)ごとに検出し、そのtickの終了時に呼ぶ。
//   - 使う状態: tick開始時点(=前tick終了時点)の車・ボールの位置/速度/姿勢(carPre/ballPre)。
//   - 再適用の間隔: 前回の適用tickの「+1より後」(= 2tick以上あけて)。tick番号は1/120秒刻みなので
//     RLと同じ時間間隔になる。
//   - 方向: relPos = ballPre.pos - 車の原点(車の中心ではなく、ヒットボックス中心から
//     offset(前方0.1388, 上0.2076)戻した点=RocketSimのOctane hitboxPosOffset 13.8757/20.755 uuを
//     /100したもの。RocketSimではrigid bodyの原点がヒットボックスのoffset分手前・下にあるため)。
//     hitDir = normalize(relPos with y*=0.35); hitDir -= fwd*dot(hitDir,fwd)*(1-0.65); normalize。
//   - 大きさ: relSpeed = min(|ballPre.vel - carPre.vel|, 46m/s)、
//     addedVel = hitDir * relSpeed * curve(relSpeed) * m_hitImpulseMultiplier、
//     curve = (0,0.65)(5,0.65)(23,0.55)(46,0.30)の区間線形(uu/s÷100)。
//   - 加算: Bulletの1tickの解決が終わった後のボール速度へ足す(RocketSimの_velocityImpulseCache)。
//   - 接近速度ゲート(closingSpeed)は無い(relSpeed>0なら適用)。
// [APPROXIMATION] このプロジェクトの車ヒットボックス(1.18x0.84x0.36)はRLの公称値(118x84.2x36.2uu)
// に合わせてあるが、RocketSimの値(120.5x86.7x38.7uu)とは約2%違う。
void Ball::OnCarBallContact(RigidBodyHandle carBody, RigidBodyHandle ballBody, uint64_t tick,
	const BodyStateSnapshot& carPre, const BodyStateSnapshot& ballPre, const CarBallContactPoint& contact)
{
	if (!m_physicsWorld || m_body == INVALID_RIGID_BODY || ballBody != m_body) {
		return;
	}

	// 演出システムへの知らせ(gameplay/GameEvents.h。見た目だけで、ここでは物理の状態を変えない)。
	// 接触が続く間(ドリブルなど)は毎tickここに来るので、「接触の立ち上がり」だけを積む(PublishOnset)。
	// 追加インパルスの再適用ルール(下)で早期returnする前に、止められたtickも含めて毎回呼ぶ。
	{
		GameEvents::Event hit;
		hit.type = GameEvents::Type::BallHit;
		hit.bodyId = carBody;
		hit.position = contact.point;
		hit.normal = contact.normal;
		hit.strength = (ballPre.linearVelocity - carPre.linearVelocity).Length();
		GameEvents::PublishOnset(hit, carBody, kHitEventQuietSeconds);
	}

	// 接触の履歴(gameplay/BallTouchHistory.h。記録だけで物理は変えない)。追加インパルスが止められる弱い接触も、ここで毎tick記録する。
	// 速度変化はこのtickのBulletの衝突解決の分(追加インパルスは下でかけたときに足す)。
	bool touchRecorded = false;
	if (m_touchHistory && m_touchHistory->IsEnabled()) {
		const int touchSlot = GameEvents::SlotOfBody(carBody);
		if (touchSlot >= 0) {
			const Vector3 ballVelocityAtTouch = m_physicsWorld->GetLinearVelocity(m_body);
			m_touchHistory->Record(touchSlot, tick, contact.point, ballVelocityAtTouch - ballPre.linearVelocity,
				(ballPre.linearVelocity - carPre.linearVelocity).Length());
			touchRecorded = true;
		}
	}

	// 同じ車からの再適用は、前回の適用tickより2tick以上後だけ(RocketSim: tick > last + 1)。
	// 前回値がtickより大きい(物理ワールド再生成など)場合も許可する。
	auto lastIt = m_lastExtraImpulseTick.find(carBody);
	if (lastIt != m_lastExtraImpulseTick.end() && !(tick > lastIt->second + 1 || lastIt->second > tick)) {
		return;
	}
	m_lastExtraImpulseTick[carBody] = tick;

	// 現在のボール速度 = Bulletがこのtickで解決した後の値。tick開始時点(ballPre)との差が
	// Bullet自身の衝突が生んだ変化(デバッグ表示用)。
	const Vector3 ballVelocityNow = m_physicsWorld->GetLinearVelocity(m_body);

	const Vector3 carForward = Vector3::Transform(Vector3(0.0f, 0.0f, 1.0f), carPre.rotation);
	const Vector3 carUp = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), carPre.rotation);
	// RocketSim hitboxPosOffset of the car type (CarType.h; Breakout 12.5, 0, 11.75 uu) / 100: how far the hitbox centre is in front of /
	// above the car rigid-body origin. This project body origin IS the hitbox centre, so the RL origin used
	// for the hit direction is centre - forward*offsetForward - up*offsetUp.
	const CarTypeConfig& carType = CarTypes::Current();
	const Vector3 carOrigin = carPre.position - carForward * carType.offsetForward - carUp * carType.offsetUp;

	const Vector3 relPos = ballPre.position - carOrigin;
	const Vector3 relVel = ballPre.linearVelocity - carPre.linearVelocity;
	const float relSpeed = std::min(relVel.Length(), kExtraImpulseMaxRelSpeed);

	m_lastHitDebugInfo.hasContact = true;
	m_lastHitDebugInfo.carPosition = carPre.position;
	m_lastHitDebugInfo.carVelocity = carPre.linearVelocity;
	const Vector3 carAngularVelocity = m_physicsWorld->GetAngularVelocity(carBody);
	m_lastHitDebugInfo.carAngularVelocity = carAngularVelocity;
	m_lastHitDebugInfo.ballVelocity = ballVelocityNow;
	m_lastHitDebugInfo.relativeVelocity = relVel;
	// Bulletが報告した実際の接触点・法線(車→ボール向き)。接触点の速度は参考値
	// (車の線速度 + 角速度 x (接触点 - 車の中心))で、追加インパルスの計算には使わない。
	m_lastHitDebugInfo.contactPoint = contact.point;
	m_lastHitDebugInfo.contactNormal = contact.normal;
	m_lastHitDebugInfo.contactPointVelocity = carPre.linearVelocity + carAngularVelocity.Cross(contact.point - carPre.position);
	m_lastHitDebugInfo.impulseApplied = false;
	m_lastHitDebugInfo.ballVelocityBefore = ballPre.linearVelocity;
	m_lastHitDebugInfo.ballVelocityAfter = ballVelocityNow;
	m_lastHitDebugInfo.bulletDeltaV = ballVelocityNow - ballPre.linearVelocity;
	m_lastHitDebugInfo.additionalDeltaV = Vector3::Zero;
	m_lastHitDebugInfo.relSpeed = relSpeed;

	if (relSpeed <= 0.0f || relPos.LengthSquared() < 1e-8f) {
		return;
	}

	Vector3 hitDir = relPos;
	hitDir.y *= m_impulseVerticalScale;
	hitDir.Normalize();
	hitDir -= carForward * (hitDir.Dot(carForward) * m_impulseForwardWeight);
	if (hitDir.LengthSquared() < 1e-8f) {
		return;
	}
	hitDir.Normalize();

	// 速度係数s: RocketSimのBALL_CAR_EXTRA_IMPULSE_FACTOR_CURVE (0,0.65)(500,0.65)(2300,0.55)(4600,0.30)
	// [uu/s] を÷100したもの。区間線形補間。
	float speedFactor;
	if (relSpeed <= 5.0f) {
		speedFactor = 0.65f;
	} else if (relSpeed <= 23.0f) {
		speedFactor = 0.65f + (0.55f - 0.65f) * ((relSpeed - 5.0f) / (23.0f - 5.0f));
	} else {
		speedFactor = 0.55f + (0.30f - 0.55f) * ((relSpeed - 23.0f) / (kExtraImpulseMaxRelSpeed - 23.0f));
	}

	const Vector3 additionalDeltaV = hitDir * (relSpeed * speedFactor * m_hitImpulseMultiplier);
	// 質量を掛けた力積をボール中心(オフセット無し)へ加える。車への反作用は無い。
	m_physicsWorld->ApplyImpulse(m_body, additionalDeltaV * m_mass);

	if (touchRecorded) {
		m_touchHistory->AddExtraDeltaV(additionalDeltaV);	// 履歴の最新の件(この車の接触)へ、追加インパルスの分を足す
	}

	m_lastHitDebugInfo.impulseApplied = true;
	m_lastHitDebugInfo.impulseDir = hitDir;
	m_lastHitDebugInfo.impulseMagnitude = additionalDeltaV.Length() * m_mass;
	m_lastHitDebugInfo.speedFactor = speedFactor;
	m_lastHitDebugInfo.additionalDeltaV = additionalDeltaV;
	m_lastHitDebugInfo.ballVelocityAfter = ballVelocityNow + additionalDeltaV;
	++m_lastHitDebugInfo.hitCount;
}


void Ball::Draw()
{
	// ゴール演出中は物理ワールドから外していて、ボールは爆発して消えた扱い(影も含めて描かない)。
	// リプレイ(⑧)の間は、描画の上書き(SetDrawOverride)の値で描く(見えるかも記録の値。物理の値には触れない)。
	const bool drawVisible = m_hasDrawOverride ? m_drawOverridePose.visible : m_inWorld;
	const Vector3 drawPos = m_hasDrawOverride ? m_drawOverridePose.position : m_position;
	const Quaternion drawRot = m_hasDrawOverride ? m_drawOverridePose.rotation : m_rotation;
	if (!drawVisible) {
		return;
	}
	// NOTE(追加): 影(Ball.hの各メンバコメント参照)。ボールの実際の高さ(m_position.y)は
	// 使わず、XZ位置だけを床面(m_shadowGroundY)へそのまま投影する——実際のロケット
	// リーグと同じ、高さによって大きさ・濃さが変わらない単純な丸影にするため。
	// ボール本体より先に描画しても後に描画してもどちらでも良い(このシェーダーは
	// 半透明合成を行わない不透明描画のため、重なり順による見た目の違いは無い)。
	// NOTE(追加・2026-11-29): 高さが分かる床の目印(gameplay/BallMarker)。MarkerStyle=1 で目印を描けたら、下の今の丸影は描かない。
	// MarkerStyle=0、またはシェーダーが読めなかったときは、今の丸影の処理(下の if の中。書き換えていない)をそのまま通る。
	if (m_shadowEnabled && !(BallMarkerParams::Get().style == 1 && BallMarker::Get().Draw(drawPos, m_radius, m_shadowGroundY))) {
		const float outerRadius = m_radius * m_shadowRadiusScale;
		SphereDrawerDrawShadow(outerRadius, m_shadowGroundY, drawPos.x, drawPos.z, m_shadowColor);
	
		// NOTE(追加・実機確認「影を二重丸にして高さを判断できるように」対応): 内側の丸。
		// ボールの底面(m_position.y - m_radius)が床からどれだけ離れているかをheightFractionへ
		// 0(接地)〜1(m_shadowHeightReference以上)で正規化し、それを外側と同じ半径に掛けた
		// ものを内側の丸の半径にする。接地時は半径0(=中心の点に潰れて見えなくなる)、
		// 高いところでは外側いっぱいまで広がる。外側と完全に同じ高さだとZファイティングする
		// ため、SphereDrawerDrawShadowの内部オフセット(+0.01)1回分だけ余分にgroundYを
		// 上げて、内側を外側のわずかに上に描く。
		const float heightAboveGround = std::max(0.0f, (drawPos.y - m_radius) - m_shadowGroundY);
		const float heightFraction = std::clamp(heightAboveGround / std::max(0.01f, m_shadowHeightReference), 0.0f, 1.0f);
		const float innerRadius = outerRadius * heightFraction;
		if (innerRadius > 0.001f) {
			SphereDrawerDrawShadow(innerRadius, m_shadowGroundY + 0.01f, drawPos.x, drawPos.z, m_shadowInnerColor);
		}
	}

	// 見た目: サッカーボールのモデル(BallModel)を、物理の位置・回転・半径のまま描く(ワールド行列はScale*Rotate*Translate)。
	// OFF、またはモデル/テクスチャが読めないときは従来の手続き生成の球(単色)。丸影・接触点・矢印は別の描画で、どちらでも変わらない。
	if (m_useModel && BallModel::Get().EnsureLoaded()) {
		// ゴールラインの面で切った灰色の表示(2026-12-07。gameplay/BallGoalLine。見た目だけ)。ボールの表面が面に触れているときだけ
		// BallModel へ渡す(触れていなければ nullptr = 今の描き方そのまま)。面は ArenaScene::draw が判定と同じ値で毎フレーム渡している。
		const BallGoalLine::Gate gate = BallGoalLine::Evaluate(drawPos, m_radius, BallGoalLine::CurrentPlane(), BallGoalLineParams::Get(), BallGoalLine::Debug().fault);
		BallGoalLine::Stats& gst = BallGoalLine::MutableStats();
		gst.evaluations++;
		gst.lastActive = gate.active;
		gst.lastFraction = gate.fraction;
		gst.lastSide = gate.side;
		gst.lastPlaneZ = gate.planeZ;
		if (gate.active) {
			gst.activeFrames++;
		}
		// fault 3=nodraw: 触れていても今の描き方で描く(撮影のテストが FAIL を出せることの確認用)
		const bool useSplit = gate.active && BallGoalLine::Debug().fault != 3;
		if (gate.active && !useSplit) {
			gst.fallbackDraws++;
		}
		BallModel::Get().Draw(m_radius, drawPos, drawRot, m_color, m_shadingStrength, useSplit ? &gate : nullptr);
	} else {
		SphereDrawerDrawShaded(m_radius, m_color, drawPos.x, drawPos.y, drawPos.z, m_shadingStrength);
	}

	if (!m_hasDrawOverride) {
		DrawHitDebug();	// 接触のデバッグ表示は今の物理の値なので、リプレイ中は描かない
	}
}

void Ball::DrawShadowCaster() const
{
	// 描く条件と姿勢は Draw と同じ(ゴール演出中は描かない、リプレイの間は描画の上書きの値)。
	const bool drawVisible = m_hasDrawOverride ? m_drawOverridePose.visible : m_inWorld;
	const Vector3 drawPos = m_hasDrawOverride ? m_drawOverridePose.position : m_position;
	const Quaternion drawRot = m_hasDrawOverride ? m_drawOverridePose.rotation : m_rotation;
	if (!drawVisible) {
		return;
	}
	if (m_useModel && BallModel::Get().EnsureLoaded()) {
		BallModel::Get().DrawDepth(m_radius, drawPos, drawRot);
	}
}

namespace {
	// NOTE(追加・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応、デバッグ
	// 可視化用): 専用の3Dライン描画機構(シェーダー/頂点バッファ)をこのプロジェクトは
	// 持っていないため、新規に追加する代わりに既存のSphereDrawerDraw(Matrix4x4, Color)を
	// 再利用する。単位球を非一様スケール(半径, 半径, 長さ)した上でorigin->origin+dir*length
	// へ向くよう回転・平行移動させることで、細長い「棒」(矢印の軸)として見せる——
	// 新しい描画パイプラインを増やさずに済む、最小限の実装。
	void DrawDebugStick(const Vector3& origin, const Vector3& dir, float length, Color color, float thickness = 0.04f)
	{
		if (dir.LengthSquared() < 1e-8f || length < 1e-4f) {
			return;
		}
		Vector3 forward = dir;
		forward.Normalize();
		Vector3 upHint = (std::fabs(forward.y) > 0.95f) ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 1.0f, 0.0f);
		// 球(半径1、原点中心)をorigin起点にするため、中心をlength/2だけforward方向へずらす。
		const Vector3 center = origin + forward * (length * 0.5f);
		const Matrix4x4 world = Matrix4x4::CreateScale(thickness, thickness, length) * Matrix4x4::CreateWorld(center, forward, upHint);
		SphereDrawerDraw(world, color);
	}
}

// NOTE(追加・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応): 直近の
// ApplyCarHit()が記録した接触点・接触法線・相対速度・Contact Point Velocityを3Dシーン上に
// 描く(Ball.hのDrawHitDebug宣言のコメント参照)。色分け: 接触点=白い小球、接触法線=赤、
// 相対速度(Δv)=緑、Contact Point Velocity(参考値)=青。m_showHitDebugがfalse、または
// 直近に有効な接触が無い場合は何も描かない。
void Ball::DrawHitDebug() const
{
	if (!m_showHitDebug || !m_lastHitDebugInfo.hasContact) {
		return;
	}
	const CarHitDebugInfo& info = m_lastHitDebugInfo;
	SphereDrawerDraw(0.08f, Color(1.0f, 1.0f, 1.0f, 1.0f), info.contactPoint.x, info.contactPoint.y, info.contactPoint.z);
	DrawDebugStick(info.contactPoint, info.contactNormal, 1.0f, Color(1.0f, 0.1f, 0.1f, 1.0f));
	// 速度ベクトルは見やすいよう長さを0.2倍に縮小して表示する(速度の単位をそのままメートルの
	// 長さにすると、高速な当たりでアリーナからはみ出すほど長くなってしまうため)。
	DrawDebugStick(info.contactPoint, info.relativeVelocity, info.relativeVelocity.Length() * 0.2f, Color(0.1f, 1.0f, 0.1f, 1.0f));
	DrawDebugStick(info.contactPoint, info.contactPointVelocity, info.contactPointVelocity.Length() * 0.2f, Color(0.2f, 0.4f, 1.0f, 1.0f));
	// NOTE(追加・実機確認「Bullet由来と追加インパルス由来を分けて診断できるように」対応):
	// 黄=Bullet自身の衝突が生んだ速度変化、マゼンタ=この関数の追加インパルスによる変化。
	// 始点をボール本体からずらす(接触点からボール半径分オフセット)ことで、上の4本と
	// 重ならないようにする。
	const Vector3 deltaOrigin = info.contactPoint + Vector3(0.0f, m_radius * 0.5f, 0.0f);
	DrawDebugStick(deltaOrigin, info.bulletDeltaV, info.bulletDeltaV.Length() * 0.2f, Color(1.0f, 0.9f, 0.1f, 1.0f));
	DrawDebugStick(deltaOrigin, info.additionalDeltaV, info.additionalDeltaV.Length() * 0.2f, Color(1.0f, 0.1f, 1.0f, 1.0f));
}

// NOTE(追加): チューニング値(半径・質量)をImGuiのスライダーとしてまとめて描画する
// (Ball.hのDrawTuningUI宣言のコメント参照)。上限・下限は現在のデフォルト値を基準にした
// 目安の範囲。
void Ball::DrawTuningUI()
{
	if (Tune::SliderFloat("Radius", &m_radius, 0.3f, 3.0f)) {
		if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
			m_physicsWorld->SetSphereRadius(m_body, m_radius);
		}
	}
	// ボール自体の陰影(0=なし/一様な色、1=従来のライティング)。形が分かりにくい場合は少し上げる。
	Tune::SliderFloat("ShadingStrength(ボールの陰影。0=なし)", &m_shadingStrength, 0.0f, 1.0f);
	Tune::Checkbox("UseBallModel(サッカーボールのモデルで描く。OFFで従来の単色の球)", &m_useModel);
	if (Tune::SliderFloat("Mass", &m_mass, 1.0f, 200.0f)) {
		if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
			m_physicsWorld->SetMass(m_body, m_mass);
		}
	}

	if (Tune::TreeNode("ヒット(Psyonix追加インパルス)")) {
		Tune::SliderFloat("HitImpulseMultiplier", &m_hitImpulseMultiplier, 0.0f, 8.0f);
		// NOTE(更新・実機確認「前に飛ぶ力が強すぎる」対応): RL公開解析式(Smish氏)の
		// n.y *= VerticalDirectionScale; n -= f * (ForwardDirectionWeight * dot(n,f));
		// に対応するパラメータ(ApplyCarHitのNOTE参照)。ForwardDirectionWeightは
		// 「車の前進方向成分をどれだけ除去するか」(0=除去しない、1=完全除去)であり、
		// 以前のような「前進方向への単純なブレンド比率」ではない点に注意。
		Tune::SliderFloat("VerticalDirectionScale", &m_impulseVerticalScale, 0.0f, 1.0f);
		Tune::SliderFloat("ForwardDirectionWeight(前進成分の除去率)", &m_impulseForwardWeight, 0.0f, 1.0f);
		Tune::SliderFloat("MaxSpinSpeed", &m_maxSpinSpeed, 0.0f, 60.0f);
		Tune::SliderFloat("MaxSpeed", &m_maxSpeed, 0.0f, 100.0f);
		Tune::SliderFloat("AngularDamping", &m_angularDamping, 0.0f, 2.0f);

		// NOTE(追加・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応):
		// ユーザー要望の「Car Velocity/Ball Velocity/Car Angular Velocity/Contact Point/
		// Contact Normal/Contact Point Velocity/Relative Velocityを画面表示」に対応した
		// デバッグパネル。直近にApplyCarHit()が有効な接触を検出した時の値を表示する
		// (接触が途切れても、次の接触があるまでは最後の値を表示し続ける)。
		Tune::Checkbox("3D可視化(接触点/法線/速度)を表示", &m_showHitDebug);
		const CarHitDebugInfo& info = m_lastHitDebugInfo;
		Tune::Text("HasContact: %s  ImpulseApplied(直近): %s",
			info.hasContact ? "yes" : "no", info.impulseApplied ? "yes" : "no");
		Tune::Text("ContactPoint: (%.2f, %.2f, %.2f)", info.contactPoint.x, info.contactPoint.y, info.contactPoint.z);
		Tune::Text("ContactNormal: (%.2f, %.2f, %.2f)", info.contactNormal.x, info.contactNormal.y, info.contactNormal.z);
		Tune::Text("CarVelocity: (%.2f, %.2f, %.2f)", info.carVelocity.x, info.carVelocity.y, info.carVelocity.z);
		Tune::Text("CarAngularVelocity: (%.2f, %.2f, %.2f)", info.carAngularVelocity.x, info.carAngularVelocity.y, info.carAngularVelocity.z);
		Tune::Text("BallVelocity: (%.2f, %.2f, %.2f)", info.ballVelocity.x, info.ballVelocity.y, info.ballVelocity.z);
		Tune::Text("RelativeVelocity(ball-car): (%.2f, %.2f, %.2f) |%.2f|",
			info.relativeVelocity.x, info.relativeVelocity.y, info.relativeVelocity.z, info.relativeVelocity.Length());
		Tune::Text("ContactPointVelocity(参考値): (%.2f, %.2f, %.2f) |%.2f|",
			info.contactPointVelocity.x, info.contactPointVelocity.y, info.contactPointVelocity.z, info.contactPointVelocity.Length());
		Tune::Text("appliedImpulseDir: (%.2f, %.2f, %.2f)  magnitude: %.2f",
			info.impulseDir.x, info.impulseDir.y, info.impulseDir.z, info.impulseMagnitude);
		Tune::Text("relSpeed: %.3f  speedFactor: %.3f", info.relSpeed, info.speedFactor);
		Tune::Separator();
		Tune::Text("--- Bullet由来 vs 追加インパルス由来の分離 ---");
		Tune::Text("BallVelocityBefore(接触直前): (%.2f, %.2f, %.2f)",
			info.ballVelocityBefore.x, info.ballVelocityBefore.y, info.ballVelocityBefore.z);
		Tune::Text("BulletDeltaV(標準衝突のみ): (%.2f, %.2f, %.2f) |%.2f|",
			info.bulletDeltaV.x, info.bulletDeltaV.y, info.bulletDeltaV.z, info.bulletDeltaV.Length());
		Tune::Text("AdditionalDeltaV(この関数のみ): (%.2f, %.2f, %.2f) |%.2f|",
			info.additionalDeltaV.x, info.additionalDeltaV.y, info.additionalDeltaV.z, info.additionalDeltaV.Length());
		Tune::Text("BallVelocityAfter(両方適用後): (%.2f, %.2f, %.2f)",
			info.ballVelocityAfter.x, info.ballVelocityAfter.y, info.ballVelocityAfter.z);
		Tune::TreePop();
	}

	if (Tune::TreeNode("影")) {
		Tune::Checkbox("ShadowEnabled(丸影を表示)", &m_shadowEnabled);
		Tune::SliderFloat("ShadowRadiusScale", &m_shadowRadiusScale, 0.5f, 2.0f);
		Tune::ColorEdit3("ShadowColor", &m_shadowColor.x);
		Tune::SliderFloat("ShadowGroundY", &m_shadowGroundY, -1.0f, 1.0f);
		Tune::ColorEdit3("ShadowInnerColor", &m_shadowInnerColor.x);
		Tune::SliderFloat("ShadowHeightReference", &m_shadowHeightReference, 1.0f, 20.0f);
		Tune::TreePop();
	}

	// 高さが分かる床の目印(2026-11-29。gameplay/BallMarker)。ラベル(=保存キー)は英語。後から変えないこと。
	// 「影」ツリーの ShadowEnabled がオフなら、目印も今の丸影も描かない。
	if (Tune::TreeNode("BallMarker")) {
		BallMarkerParams& mp = BallMarkerParams::Get();
		static const char* const kStyles[] = { "0: old round shadow", "1: height marker" };
		Tune::Combo("MarkerStyle", &mp.style, kStyles, 2);
		Tune::SliderFloat("OuterRadiusScale", &mp.outerRadiusScale, 0.8f, 1.6f);
		Tune::SliderFloat("OuterWidth (m)", &mp.outerWidth, 0.005f, 0.15f);
		Tune::SliderFloat("OuterOpacity", &mp.outerOpacity, 0.0f, 1.0f);
		Tune::SliderFloat("InnerWidth (m)", &mp.innerWidth, 0.005f, 0.2f);
		Tune::SliderFloat("InnerOpacity", &mp.innerOpacity, 0.0f, 1.0f);
		Tune::SliderFloat("InnerStartRatio", &mp.innerStartRatio, 0.5f, 1.2f);
		Tune::SliderFloat("InnerMinRadius (m)", &mp.innerMinRadius, 0.0f, 0.5f);
		Tune::SliderFloat("HeightRange (m)", &mp.heightRange, 1.0f, 20.0f);
		Tune::SliderFloat("CurvePower", &mp.curvePower, 0.5f, 4.0f);
		Tune::SliderFloat("DiskRadiusRatio", &mp.diskRadiusRatio, 0.0f, 1.2f);
		Tune::SliderFloat("DiskOpacity", &mp.diskOpacity, 0.0f, 1.0f);
		Tune::SliderFloat("GlowWidth (m)", &mp.glowWidth, 0.0f, 0.5f);
		Tune::SliderFloat("GlowOpacity", &mp.glowOpacity, 0.0f, 1.0f);
		Tune::ColorEdit3("Color", mp.color);
		Tune::SliderFloat("MinPixelWidth (px)", &mp.minPixelWidth, 0.0f, 3.0f);
		Tune::Checkbox("DashedFarSide", &mp.dashed);
		Tune::SliderInt("DashCount", &mp.dashCount, 4, 64);
		const BallMarkerShape s = BallMarker::ComputeShape(m_position.y, m_radius, m_shadowGroundY, mp);
		Tune::Text("now: height %.2f m  outer %.3f m  inner %.3f m  disk %.3f m", s.height, s.outerRadius, s.innerRadius, s.diskRadius);
		const BallMarker::Stats st = BallMarker::GetStats();
		Tune::Text("gpu created %d  draws %d  shader failed %d", st.gpuCreated, st.draws, st.shaderFailed ? 1 : 0);
		Tune::TreePop();
	}

	// ゴールラインの面で切った灰色の表示(2026-12-07。gameplay/BallGoalLine)。ラベル(=保存キー)は英語。後から変えないこと。
	if (Tune::TreeNode("GoalLineSplit")) {
		BallGoalLineParams& gp = BallGoalLineParams::Get();
		Tune::Checkbox("Enabled", &gp.enabled);
		Tune::SliderFloat("GreyAmount", &gp.greyAmount, 0.0f, 1.0f);
		Tune::SliderFloat("GreyLevel", &gp.greyLevel, 0.0f, 1.0f);
		Tune::SliderFloat("GreyContrast", &gp.greyContrast, 0.0f, 1.5f);
		Tune::SliderFloat("LineWidth (m)", &gp.lineWidth, 0.0f, 0.06f);
		Tune::SliderFloat("LineOpacity", &gp.lineOpacity, 0.0f, 1.0f);
		Tune::SliderFloat("LineMinPixels (px)", &gp.lineMinPixels, 0.0f, 4.0f);
		Tune::ColorEdit3("LineColor", gp.lineColor);
		const BallGoalLine::Stats& gs = BallGoalLine::MutableStats();
		Tune::Text("now: active %d  in goal %.0f%%  split draws %d  shader failed %d", gs.lastActive ? 1 : 0, gs.lastFraction * 100.0f,
			gs.splitDraws, gs.shaderFailed ? 1 : 0);
		Tune::TreePop();
	}
}
