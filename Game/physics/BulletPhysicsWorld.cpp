#include "BulletPhysicsWorld.h"
#include <btBulletDynamicsCommon.h>
#include "BulletCollision/CollisionDispatch/btInternalEdgeUtility.h"
#include <algorithm>
#include "../system/imgui/imgui.h"
#include "../system/TuningStore.h"
#include "CarBallContactHook.h"

namespace {
	btVector3 ToBt(const Vector3& v) { return btVector3(v.x, v.y, v.z); }
	Vector3 FromBt(const btVector3& v) { return Vector3(v.x(), v.y(), v.z()); }
	btQuaternion ToBt(const Quaternion& q) { return btQuaternion(q.x, q.y, q.z, q.w); }
	Quaternion FromBt(const btQuaternion& q) { return Quaternion(q.x(), q.y(), q.z(), q.w()); }

	// NOTE(追加):
	// 特定の衝突オブジェクトを1つだけ無視するClosestRayResultCallback。Raycast()のexcludeHandleから
	// 使われており、ある剛体(例: Car::IsGrounded()内の車)が自分自身の中心からレイを飛ばしても、
	// そのレイが即座に自分自身へ「命中」してしまわないようにするためのもの。
	class ClosestRayResultExcluding : public btCollisionWorld::ClosestRayResultCallback {
	public:
		ClosestRayResultExcluding(const btVector3& from, const btVector3& to, const btCollisionObject* excludeObject)
			: btCollisionWorld::ClosestRayResultCallback(from, to), m_excludeObject(excludeObject) {
		}

		bool needsCollision(btBroadphaseProxy* proxy0) const override {
			// Only static geometry (the arena mesh) counts as a surface. Dynamic bodies (ball,
			// other cars) must not be mistaken for ground by the wheel / look-ahead / tunnel rays.
			const btCollisionObject* candidate = static_cast<const btCollisionObject*>(proxy0->m_clientObject);
			if (candidate && !candidate->isStaticObject()) {
				return false;
			}
			if (m_excludeObject && proxy0->m_clientObject == m_excludeObject) {
				return false;
			}
			return btCollisionWorld::ClosestRayResultCallback::needsCollision(proxy0);
		}

	private:
		const btCollisionObject* m_excludeObject;
	};

	// NOTE: 調整値(重力・反発係数・摩擦係数)はBulletPhysicsWorld.hのメンバー変数(m_gravity等)へ移行済み。
	// NOTE(added, curved-ramp "stop and go" investigation): the car reported getting
	// visibly stuck/slowed ("stop and go") crossing the seams between adjacent flat
	// panels of the low-poly floor-to-wall ramp mesh. Direct measurement (temporary
	// diagnostic logging in Car::Update, via IPhysicsWorld::GetMaxPenetrationDepth and
	// GetLinearVelocity) confirmed: on flat ground, penetration stays under ~0.005 and
	// decays smoothly; at a ramp segment seam it measured up to ~0.02-0.03, and in the
	// same frame the car's forward velocity dropped by up to ~96% (e.g. 1.005 -> 0.043
	// m/s) -- far more than gravity or normal rolling friction could remove in one
	// 1/120s substep. The mechanism: Bullet's contact solver, resolving an abnormally
	// deep penetration (an artifact of the low-poly seam, not a real collision) in one
	// step, produces a correspondingly large normal-direction correction impulse; since
	// friction is a coefficient of that same normal impulse, the coupled friction impulse
	// spikes too and kills tangential (forward) velocity as a side effect. Three earlier
	// attempts at a *global* fix (larger collision margin, lower solver ERP, angular
	// damping) each either made things worse or had no clear effect, because they all
	// change the same knobs for every contact in the world, not just the anomalous ones.
	// A separate attempt to directly restore the car's linear velocity every frame it
	// dropped unexpectedly caused a runaway feedback loop with ApplyThrottle's additive
	// impulse (each restore let another frame's throttle stack on top, uncapped) and was
	// reverted.
	//
	// This instead uses Bullet's per-contact material callback (gContactAddedCallback,
	// registered in BulletPhysicsWorld::Init) to reduce *only* the combined friction of a
	// contact point that itself shows this abnormal penetration depth -- ordinary resting/
	// driving contacts (penetration well under kPenetrationThreshold) are completely
	// unaffected, so normal driving friction/feel does not change. This does not touch
	// velocity, position, or global friction/margin/ERP at all; it only changes the
	// friction *input* Bullet's own solver uses for this one contact, for this one step.
	bool CarContactAddedCallback(btManifoldPoint& cp,
		const btCollisionObjectWrapper* colObj0Wrap, int partId0, int index0,
		const btCollisionObjectWrapper* colObj1Wrap, int partId1, int index1)
	{
		// NOTE(added): record real car<->ball contacts (and apply RL's car-ball friction/restitution).
		RecordCarBallContact(cp, colObj0Wrap->getCollisionObject(), colObj1Wrap->getCollisionObject());
		// NOTE(added, curved-ramp "stop and go" investigation, round 3): rounds 1-2 below
		// (friction/ERP softening) treated the SYMPTOM of an abnormally deep penetration, not
		// its cause. Direct inspection (GetMaxPenetrationDepth, temporarily exposed via
		// GET_STATE) showed the real trigger: the car's box corner/edge catches on an
		// "internal edge" between two adjacent flat triangles of the low-poly curved ramp mesh
		// -- the mesh is meant to approximate a smooth curve, but each triangle pair still has
		// a real dihedral angle between them, and Bullet's narrowphase sometimes reports that
		// triangle-pair boundary's own edge normal as the contact normal instead of the
		// intended smooth surface normal, producing a spurious near-horizontal push-out
		// impulse that cancels forward speed. This is a known Bullet issue with exactly this
		// class of geometry (a low-poly mesh approximating a smooth surface), with a built-in
		// fix: btAdjustInternalEdgeContacts uses the mesh's own triangle-adjacency info
		// (btGenerateInternalEdgeInfo, called once on the arena mesh in CreateRigidBody) to
		// detect this case and correct cp.m_normalWorldOnB back to the smooth, correct
		// direction before the solver ever sees it.
		// NOTE(ball hop fix): the ball rolling over a triangle seam of the flat floor produced a ghost
		// contact (normal tilted ~10-15 deg from the face normal, measured with ball_roll_hop.ps1: vy up to
		// 0.7 m/s, 8 hops on 8 test lines) that btAdjustInternalEdgeContacts did NOT correct with the
		// BT_TRIANGLE_CONVEX_BACKFACE_MODE flag used for the car's convex hull. With flags=0 the ball's
		// contact normal is snapped to the face normal and the hops disappear (0 hops). So the ball uses 0.
		const bool involvesBall = (colObj0Wrap->getCollisionObject()->getUserIndex() == kBodyTypeBall
			|| colObj1Wrap->getCollisionObject()->getUserIndex() == kBodyTypeBall);
		const int edgeAdjustFlags = involvesBall ? 0 : BT_TRIANGLE_CONVEX_BACKFACE_MODE;
		if (colObj0Wrap->getCollisionShape()->getShapeType() == TRIANGLE_SHAPE_PROXYTYPE) {
			btAdjustInternalEdgeContacts(cp, colObj0Wrap, colObj1Wrap, partId0, index0, edgeAdjustFlags);
		} else if (colObj1Wrap->getCollisionShape()->getShapeType() == TRIANGLE_SHAPE_PROXYTYPE) {
			btAdjustInternalEdgeContacts(cp, colObj1Wrap, colObj0Wrap, partId1, index1, edgeAdjustFlags);
		}
		// NOTE(removed, frictionless-hover fix): a depth-based reduction of cp.m_combinedFriction used to be here
		// (a workaround from the curve stop-and-go investigation). gContactAddedCallback only runs when a contact
		// point is CREATED, and Bullet keeps that point's combined friction for as long as it persists, so a car
		// that touched down hard kept ~5% friction and slid across the arena at constant speed without ever
		// settling (verified: constant velocity for hundreds of frames). The real causes of the curve stalls were
		// fixed elsewhere (hull shape, CCD radius), so the reduction is gone.
		return true;
	}

	// NOTE(added, ball-bounce investigation): Bullet's default combined-restitution
	// formula multiplies the two bodies' restitution values together (the project does
	// not register a custom gCalculateCombinedRestitutionCallback, so this default was
	// in effect). With m_ballRestitution=0.6 (the commonly-cited real-RL ball-vs-world
	// value) and m_arenaRestitution=0.3, a ball dropped onto the floor combined to
	// 0.6*0.3=0.18 -- measured directly via headless RPC (dropped from y=10, landed at
	// ~10.9 m/s, bounced back at only ~1.9 m/s, almost no bounce at all; matches the
	// 0.18 prediction closely). m_ballRestitution's own comment already documents it as
	// the intended *combined* ball-vs-world value, not a per-body value meant to be
	// multiplied down further by whatever it hits.
	//
		// Fix: use the ball's own restitution whenever the ball (Sphere shape) is touching anything
		// -- the floor/walls/ceiling (all one TriangleMesh body). Car-vs-ball contacts are overridden
		// afterwards by RecordCarBallContact (RocketSim values), and car-vs-arena contacts stay on
		// Bullet's multiplicative default. (The car is a chamfered convex hull, not a Box, so shape
		// checks for 'the car' must not be used here.)
	btScalar CalculateCombinedRestitutionBallAware(const btCollisionObject* body0, const btCollisionObject* body1)
	{
		if (body0->getCollisionShape()->getShapeType() == SPHERE_SHAPE_PROXYTYPE) {
			return body0->getRestitution();
		}
		if (body1->getCollisionShape()->getShapeType() == SPHERE_SHAPE_PROXYTYPE) {
			return body1->getRestitution();
		}
		return body0->getRestitution() * body1->getRestitution();
	}

}

BulletPhysicsWorld::BulletPhysicsWorld() = default;
BulletPhysicsWorld::~BulletPhysicsWorld() { Dispose(); }

void BulletPhysicsWorld::Init()
{
	// Bulletの「お決まりの4点セット」: 衝突設定 → ディスパッチャ → ブロードフェーズ → ソルバー
	// の順に組み立てて、最後にそれらをまとめた btDiscreteDynamicsWorld を作ります。
	m_collisionConfig = std::make_unique<btDefaultCollisionConfiguration>();
	m_dispatcher = std::make_unique<btCollisionDispatcher>(m_collisionConfig.get());
	m_broadphase = std::make_unique<btDbvtBroadphase>();
	m_solver = std::make_unique<btSequentialImpulseConstraintSolver>();
	m_world = std::make_unique<btDiscreteDynamicsWorld>(
		m_dispatcher.get(), m_broadphase.get(), m_solver.get(), m_collisionConfig.get());

	m_world->setGravity(btVector3(0.0f, m_gravity, 0.0f));

	// NOTE(added, curved-ramp "stop and go" investigation): see CarContactAddedCallback
	// (top of this file) for the full rationale. gContactAddedCallback is a single global
	// Bullet-wide function pointer (not per-world), so this assignment affects every
	// btDiscreteDynamicsWorld in the process -- fine here since this project creates only
	// one. Bullet only invokes it for contacts where at least one collision object has
	// CF_CUSTOM_MATERIAL_CALLBACK set (see CreateRigidBody, where only the car's Box
	// shape gets that flag), so this has no effect on Ball-Arena or other contacts.
	gContactAddedCallback = &CarContactAddedCallback;

	// NOTE(added, ball-bounce investigation): see CalculateCombinedRestitutionBallAware
	// (top of this file) for the full rationale. Like gContactAddedCallback above, this
	// is a single Bullet-wide global, fine here since this project creates only one world.
	gCalculateCombinedRestitutionCallback = &CalculateCombinedRestitutionBallAware;
	InstallCarBallHooks();
}

void BulletPhysicsWorld::Dispose()
{
	if (m_world) {
		for (auto& [handle, entry] : m_bodies) {
			if (entry.inWorld) { m_world->removeRigidBody(entry.body.get()); }
		}
	}
	m_bodies.clear();

	// 依存関係の逆順(World → Solver → Broadphase → Dispatcher → CollisionConfig)で破棄する
	m_world.reset();
	m_solver.reset();
	m_broadphase.reset();
	m_dispatcher.reset();
	m_collisionConfig.reset();
}

void BulletPhysicsWorld::Step(float deltaSeconds)
{
	if (!m_world) return;
	// 第2引数(maxSubSteps=10)・第3引数(fixedTimeStep=1/120)で内部を細かく刻むことで、
	// フレームレートが多少揺れてもボールの挙動が安定します。
	m_world->stepSimulation(deltaSeconds, 10, 1.0f / 120.0f);
}

RigidBodyHandle BulletPhysicsWorld::CreateRigidBody(const RigidBodyDesc& desc)
{
	if (!m_world) return INVALID_RIGID_BODY;

	// 1. 形状: Carはボックス、Ballは球、Arenaは三角形メッシュ(床・壁・天井・角を1つの
	//    静的メッシュにまとめたもの -- ArenaGeometry.h/Arena.cppを参照)。
	std::unique_ptr<btCollisionShape> shape;
	std::unique_ptr<btStridingMeshInterface> meshInterface;
	std::unique_ptr<btTriangleInfoMap> triangleInfoMap;	// owned by the BodyEntry (freed with the body)
	if (desc.shape == RigidBodyShape::Sphere) {
		shape = std::make_unique<btSphereShape>(desc.radius);
	} else if (desc.shape == RigidBodyShape::TriangleMesh) {
		// btTriangleMeshは渡された頂点データをコピーするため、desc.meshVertices/meshIndicesは
		// この呼び出しの間だけ生存していればよい。ただし、生成されたメッシュインターフェース自体は、
		// それを参照するbtBvhTriangleMeshShapeより長生きする必要がある -- BodyEntry::meshInterfaceを参照。
		auto triMesh = std::make_unique<btTriangleMesh>();
		for (uint32_t i = 0; i + 2 < desc.meshIndexCount; i += 3) {
			const Vector3& v0 = desc.meshVertices[desc.meshIndices[i]];
			const Vector3& v1 = desc.meshVertices[desc.meshIndices[i + 1]];
			const Vector3& v2 = desc.meshVertices[desc.meshIndices[i + 2]];
			triMesh->addTriangle(ToBt(v0), ToBt(v1), ToBt(v2));
		}
		shape = std::make_unique<btBvhTriangleMeshShape>(triMesh.get(), true);
		meshInterface = std::move(triMesh);
		// The triangle info map (btGenerateInternalEdgeInfo) is owned by this body's BodyEntry, declared
		// so that it is destroyed AFTER the shape that holds a raw pointer to it, and freed together with
		// the body (it used to be appended to a never-shrinking vector: ~2.9 MB leaked per Arena::Regenerate).
		{
			auto* trimeshShape = static_cast<btBvhTriangleMeshShape*>(shape.get());
			triangleInfoMap = std::make_unique<btTriangleInfoMap>();
			btGenerateInternalEdgeInfo(trimeshShape, triangleInfoMap.get());
		}
	} else {
		if (desc.bevelDepth > 0.0f && desc.bevelHeight > 0.0f) {
			// NOTE(added, curve-entry sudden-stop fix): a plain box hits the thin arena mesh edge with its
			// flat NOSE FACE at the start of the floor-to-wall curve. Bullet then reports a purely
			// horizontal (-X) contact normal and the car stops dead (13 -> 0.3 m/s in one physics step,
			// verified with per-step velocity logging). Chamfering the bottom front/back edges makes the
			// contact normal point up-and-back so the nose climbs the ramp. The hull is inset by its margin
			// so the overall size matches the box.
			constexpr float kHullMargin = 0.04f;
			const float hx = desc.halfExtents.x - kHullMargin;
			const float hy = desc.halfExtents.y - kHullMargin;
			const float hz = desc.halfExtents.z - kHullMargin;
			const float bd = std::min(desc.bevelDepth, hz * 1.5f);
			const float bh = std::min(desc.bevelHeight, hy * 1.5f);
			auto hull = std::make_unique<btConvexHullShape>();
			for (int sx = -1; sx <= 1; sx += 2) {
				for (int sz = -1; sz <= 1; sz += 2) {
					hull->addPoint(btVector3(sx * hx, hy, sz * hz), false);
					hull->addPoint(btVector3(sx * hx, -hy, sz * (hz - bd)), false);
					hull->addPoint(btVector3(sx * hx, -hy + bh, sz * hz), false);
				}
			}
			hull->recalcLocalAabb();
			hull->setMargin(kHullMargin);
			// NOTE: a convex hull tunneled through the floor after long falls (19 m) with the default CCD
			// threshold; a lower ccdMotionThreshold (see setCcdMotionThreshold below) fixes it.
			shape = std::move(hull);
		} else {
			shape = std::make_unique<btBoxShape>(ToBt(desc.halfExtents));
		}
	}

	// 2. 質量と慣性テンソルを決める(静的オブジェクトは質量0=動かない)
	const btScalar mass = desc.isStatic ? 0.0f : desc.mass;
	btVector3 localInertia(0, 0, 0);
	if (mass > 0.0f) {
		shape->calculateLocalInertia(mass, localInertia);
	}

	// 3. 初期位置を設定
	btTransform startTransform;
	startTransform.setIdentity();
	startTransform.setOrigin(ToBt(desc.position));
	auto motionState = std::make_unique<btDefaultMotionState>(startTransform);

	// 4. 剛体を組み立てる。反発係数・摩擦係数はRL風の見た目に合わせて種類ごとに変える
	btRigidBody::btRigidBodyConstructionInfo rbInfo(mass, motionState.get(), shape.get(), localInertia);
	if (desc.shape == RigidBodyShape::Sphere) {
		rbInfo.m_restitution = m_ballRestitution;
		rbInfo.m_friction = m_ballFriction;
	} else if (desc.isStatic) {
		rbInfo.m_restitution = m_arenaRestitution;
		rbInfo.m_friction = m_arenaFriction;
	} else {
		rbInfo.m_restitution = m_carRestitution;
		rbInfo.m_friction = m_carFriction;
	}

	auto body = std::make_unique<btRigidBody>(rbInfo);
	if (!desc.isStatic) {
		// Car/Ballは静止していてもアクティブ状態を維持する(スリープ状態の剛体は衝突判定の更新が止まるため)。
		body->setActivationState(DISABLE_DEACTIVATION);

		// NOTE(追加):
		// 連続衝突判定(CCD)。Bulletのデフォルトの離散的な衝突判定は、各サブステップの開始時と
		// 終了時にのみ重なりをチェックする -- そのため、十分に速い剛体は1回のサブステップ内で
		// 薄いジオメトリを衝突判定に一度も引っかからずにすり抜けてしまうことがある(いわゆる
		// 「トンネリング」)。アリーナの壁・天井は実際の厚みを持たない単層の三角形メッシュであり
		// (ArenaGeometry.cppを参照)、Carはブースト中に約37.5 m/sまで達することがある -- これは
		// このプロジェクトの1/120秒固定サブステップにおいてすり抜けるのに十分な速度であり、
		// 高速で衝突した後にアリーナの外に出てしまうという報告があった。CCDは、剛体が1回の
		// サブステップでccdMotionThresholdを超えて移動した場合にBulletがスウェプトスフィアによる
		// スイープテストへフォールバックするようにするもので、まさにこのケースを捉えるためのもの。
		//
		// NOTE(修正):
		// 以前はccdSweptSphereRadiusも形状の最小半径(最小の辺の半分)を使っていた --
		// ほぼ立方体/球状の剛体であればそれで妥当だが、Carは細長い形状であり
		// (半径はおよそ0.42/0.18/0.59)、そこまで小さい球ではボックスの実際の大きさの
		// 一部しかカバーできない。CCDのスイープテストは、移動経路に沿って*中心*がこの球の
		// 外側に留まっているかどうかしかチェックしないため -- 球よりずっと外側にある角
		// (ボックスの対角線の半分の長さまで届きうる)は、スイープテスト自体は問題なしと
		// 判定していても、ジオメトリに部分的にめり込んでしまうことがあった。これは、
		// 強い落下の後に車が床にめり込んだまま動かなくなるという報告として現れていた。
		// 代わりにボックス自体の外接球半径(halfExtents.Length())を使うことで、どの角も
		// スウェプトスフィアの外にはみ出さないことを保証できる。ccdMotionThresholdは
		// これまで通り最小半径のままにしている(Bulletが通常推奨している値でもあり、
		// しきい値の方にもこの大きい外接球半径を使ってしまうと、CCDが発動するタイミングが
		// 不必要に遅くなってしまうため)。
		float ccdMotionThreshold;
		float ccdSweptSphereRadius;
		if (desc.shape == RigidBodyShape::Sphere) {
			ccdMotionThreshold = desc.radius;
			ccdSweptSphereRadius = desc.radius;
		} else {
			ccdMotionThreshold = std::min(std::min(desc.halfExtents.x, desc.halfExtents.y), desc.halfExtents.z);
			// NOTE(修正): 以前はボックスの外接球半径(halfExtents.Length()、Carではおよそ0.75 --
			// どの半径よりも大きい)を使っていた。それによって落下後に床へめり込む問題は
			// 直ったが、車の実際の断面よりもかなり大きい球を使うと、壁やランプに沿って
			// 通常どおり滑っているだけの時にも、不必要に保守的なスイープ補正が発動して
			// しまう可能性がある(「壁の上でカクつく」という別の報告の一因ではないかと
			// 疑われている -- 同じ症状に対して別の角度から対処するために追加された、
			// Car.hのm_surfaceNormalSmoothingRateを参照)。3辺の半径の平均値を使うのは
			// 中間的な折衷案であり、以前の値のおよそ4倍(角のカバー範囲が以前より
			// 明確に改善する)でありながら、外接球半径よりは十分に小さい
			// (通常の滑り接触の際に過剰発動しにくい)。
			// NOTE(fix, sudden bounces/stops while driving): the swept sphere is centred on the body, so its radius must stay
			// inside the box's smallest half extent. The old mean-of-half-extents radius (0.397) is larger than the car's
			// half height (0.18): the sphere overlapped the floor and walls at all times, and once the CCD threshold was
			// lowered (see below) every substep was clamped/bounced by the sweep test (measured: flat driving bounced,
			// the car stalled on the curve). 80% of the smallest half extent keeps the sphere clear of the surface.
			ccdSweptSphereRadius = std::min(std::min(desc.halfExtents.x, desc.halfExtents.y), desc.halfExtents.z) * 0.8f;
		}
		body->setCcdMotionThreshold((desc.bevelDepth > 0.0f ? 0.03f : ccdMotionThreshold));
		body->setCcdSweptSphereRadius(ccdSweptSphereRadius);

		// NOTE(added, curved-ramp "stop and go" investigation): see the
		// CarContactAddedCallback comment (top of this file) and BulletPhysicsWorld::Init
		// for the full rationale. Only the car's Box shape needs per-contact custom
		// material handling -- flag it so Bullet actually invokes gContactAddedCallback
		// for contacts involving this body (Bullet skips the callback entirely unless at
		// least one of the two colliding objects has this flag set).
		if (desc.shape == RigidBodyShape::Box || desc.shape == RigidBodyShape::Sphere) {
			body->setCollisionFlags(body->getCollisionFlags() | btCollisionObject::CF_CUSTOM_MATERIAL_CALLBACK);
		}

		// Explicit body-type tags for contact detection (see CarBallContactHook.h).
		if (desc.shape == RigidBodyShape::Box) {
			body->setUserIndex(kBodyTypeCar);
		} else if (desc.shape == RigidBodyShape::Sphere) {
			body->setUserIndex(kBodyTypeBall);
		}
	}

	// 各軸の回転をどれだけ反映するか(desc.angularFactor)をそのまま適用する。
	// どの剛体をどの軸までロックするか(例: CarはY軸のみ)はゲームプレイ側(Car::Init()等)が決める。
	// デフォルト値は(1,1,1)=制限なしなので、これを指定しないBall/Arenaの挙動は従来どおり変わらない。
	body->setAngularFactor(ToBt(desc.angularFactor));

	btRigidBody* bodyPtr = body.get();
	m_world->addRigidBody(bodyPtr);

	const RigidBodyHandle handle = m_nextHandle++;
	BodyEntry entry;
	entry.shape = std::move(shape);
	entry.meshInterface = std::move(meshInterface);
	entry.triangleInfoMap = std::move(triangleInfoMap);
	entry.motionState = std::move(motionState);
	entry.body = std::move(body);
	m_bodies.emplace(handle, std::move(entry));

	return handle;
}

void BulletPhysicsWorld::DestroyRigidBody(RigidBodyHandle handle)
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return;

	if (m_world) {
		if (it->second.inWorld) { m_world->removeRigidBody(it->second.body.get()); }
	}
	m_preTickStates.erase(handle);
	m_lastCarBallContactTick.erase(handle);
	m_lastCarWorldContact.erase(handle);
	m_bodies.erase(it);
}

bool BulletPhysicsWorld::SetBodyInWorld(RigidBodyHandle handle, bool inWorld)
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end() || !m_world) return false;
	BodyEntry& entry = it->second;
	if (entry.inWorld == inWorld) return false;
	btRigidBody* body = entry.body.get();
	if (!inWorld) {
		// Save the broadphase filter group/mask first: removeRigidBody clears the broadphase handle.
		const btBroadphaseProxy* proxy = body->getBroadphaseHandle();
		entry.savedFilterGroup = proxy ? proxy->m_collisionFilterGroup : static_cast<int>(btBroadphaseProxy::DefaultFilter);
		entry.savedFilterMask = proxy ? proxy->m_collisionFilterMask : static_cast<int>(btBroadphaseProxy::AllFilter);
		m_world->removeRigidBody(body);
		entry.inWorld = false;
	} else {
		// Re-add with the saved group/mask (the no-argument addRigidBody would pick the defaults). Collision flags, the user index and the
		// activation state live on the body itself and are kept.
		m_world->addRigidBody(body, entry.savedFilterGroup, entry.savedFilterMask);
		body->activate(true);
		entry.inWorld = true;
	}
	return true;
}

bool BulletPhysicsWorld::IsBodyInWorld(RigidBodyHandle handle) const
{
	auto it = m_bodies.find(handle);
	return it != m_bodies.end() && it->second.inWorld;
}

bool BulletPhysicsWorld::GetBodyCollisionInfo(RigidBodyHandle handle, BodyCollisionInfo* out) const
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return false;
	if (!out) return true;
	const BodyEntry& entry = it->second;
	const btRigidBody* body = entry.body.get();
	const btBroadphaseProxy* proxy = body->getBroadphaseHandle();
	out->inWorld = entry.inWorld;
	out->filterGroup = (entry.inWorld && proxy) ? proxy->m_collisionFilterGroup : entry.savedFilterGroup;
	out->filterMask = (entry.inWorld && proxy) ? proxy->m_collisionFilterMask : entry.savedFilterMask;
	out->collisionFlags = body->getCollisionFlags();
	out->userIndex = body->getUserIndex();
	out->activationState = body->getActivationState();
	return true;
}

btRigidBody* BulletPhysicsWorld::FindBody(RigidBodyHandle handle) const
{
	auto it = m_bodies.find(handle);
	return it != m_bodies.end() ? it->second.body.get() : nullptr;
}

Vector3 BulletPhysicsWorld::GetPosition(RigidBodyHandle handle) const
{
	btRigidBody* body = FindBody(handle);
	if (!body) return Vector3(0.0f, 0.0f, 0.0f);
	btTransform t;
	body->getMotionState()->getWorldTransform(t);
	return FromBt(t.getOrigin());
}

Quaternion BulletPhysicsWorld::GetRotation(RigidBodyHandle handle) const
{
	btRigidBody* body = FindBody(handle);
	if (!body) return Quaternion::Identity;
	btTransform t;
	body->getMotionState()->getWorldTransform(t);
	return FromBt(t.getRotation());
}

void BulletPhysicsWorld::SetTransform(RigidBodyHandle handle, const Vector3& position, const Quaternion& rotation)
{
	btRigidBody* body = FindBody(handle);
	if (!body) return;

	btTransform t;
	t.setOrigin(ToBt(position));
	t.setRotation(ToBt(rotation));
	body->setWorldTransform(t);
	if (body->getMotionState()) {
		// GetPosition/GetRotationは剛体自身のtransformではなくmotion stateから読み取っている
		// -- そのため両方を一致させないと、テレポートさせても呼び出し側からは実際には反映されて見えないことになる。
		body->getMotionState()->setWorldTransform(t);
	}

	// テレポート前の残留速度・力をクリアし、スリープ状態になっていた剛体であっても
	// 次のステップで確実に目覚めて新しいtransformを反映するようにする。こうしないと
	// ソルバーが古い位置のままそこで静止していると扱ってしまう。
	body->clearForces();
	body->setLinearVelocity(btVector3(0, 0, 0));
	body->setAngularVelocity(btVector3(0, 0, 0));
	body->activate(true);
}

// NOTE(added, curved-ramp judder investigation): see IPhysicsWorld.h's SetRotation
// comment. Unlike SetTransform, this leaves position, linear velocity, angular
// velocity, and forces completely untouched -- only the orientation is replaced.
void BulletPhysicsWorld::SetRotation(RigidBodyHandle handle, const Quaternion& rotation)
{
	btRigidBody* body = FindBody(handle);
	if (!body) return;

	btTransform t = body->getWorldTransform();
	t.setRotation(ToBt(rotation));
	body->setWorldTransform(t);
	if (body->getMotionState()) {
		body->getMotionState()->setWorldTransform(t);
	}
}

void BulletPhysicsWorld::SetLinearVelocity(RigidBodyHandle handle, const Vector3& velocity)
{
	btRigidBody* body = FindBody(handle);
	if (!body) return;
	body->activate(true);
	body->setLinearVelocity(ToBt(velocity));
}

Vector3 BulletPhysicsWorld::GetLinearVelocity(RigidBodyHandle handle) const
{
	btRigidBody* body = FindBody(handle);
	if (!body) return Vector3(0.0f, 0.0f, 0.0f);
	return FromBt(body->getLinearVelocity());
}

void BulletPhysicsWorld::ApplyImpulse(RigidBodyHandle handle, const Vector3& impulse)
{
	btRigidBody* body = FindBody(handle);
	if (!body) return;
	body->activate(true);
	body->applyCentralImpulse(ToBt(impulse));
}

void BulletPhysicsWorld::SetAngularVelocity(RigidBodyHandle handle, const Vector3& angularVelocity)
{
	btRigidBody* body = FindBody(handle);
	if (!body) return;
	body->activate(true);
	body->setAngularVelocity(ToBt(angularVelocity));
}

Vector3 BulletPhysicsWorld::GetAngularVelocity(RigidBodyHandle handle) const
{
	btRigidBody* body = FindBody(handle);
	if (!body) return Vector3(0.0f, 0.0f, 0.0f);
	return FromBt(body->getAngularVelocity());
}

// NOTE(追加): 中心以外の点に力積を加える(ApplyImpulseは常に重心に加わるためトルクが
// 発生しない)。btRigidBody::applyImpulse()の第2引数は「重心からの相対位置」であり、
// worldPointそのものではないため、現在のワールド変換を取得して差分を求めてから渡す。
// これによりworldPointが重心からずれているほど、自然に大きなトルク(スピン)が生まれる。
void BulletPhysicsWorld::ApplyImpulseAtPoint(RigidBodyHandle handle, const Vector3& impulse, const Vector3& worldPoint)
{
	btRigidBody* body = FindBody(handle);
	if (!body) return;
	body->activate(true);
	btTransform t;
	// NOTE(修正): SetTransform()と同じくmotionStateのnullガードを入れる。CreateRigidBody()は
	// 常にbtDefaultMotionStateを生成するため現状nullになることはないが、ガード無しの
	// 直接参照は将来motionStateを持たない剛体が追加された場合に無条件にクラッシュする
	// 危険な不整合だったため、無い場合は剛体自身のワールド変換にフォールバックする。
	if (body->getMotionState()) {
		body->getMotionState()->getWorldTransform(t);
	} else {
		t = body->getWorldTransform();
	}
	const btVector3 relPos = ToBt(worldPoint) - t.getOrigin();
	body->applyImpulse(ToBt(impulse), relPos);
}

void BulletPhysicsWorld::SetAngularFactor(RigidBodyHandle handle, const Vector3& factor)
{
	btRigidBody* body = FindBody(handle);
	if (!body) return;
	body->setAngularFactor(ToBt(factor));
}

// NOTE(追加): 質量を実行時に変更する。ImGuiのチューニングUI(Car::DrawTuningUI参照)から
// 車の質量をリアルタイムに調整できるようにするために追加した。単に質量の数値を変えるだけ
// では、Bulletは古い慣性テンソルを使い続けてしまう(回転しにくさが質量と食い違ったままに
// なる)ため、calculateLocalInertiaで慣性テンソルも新しい質量に合わせて再計算している。
void BulletPhysicsWorld::SetMass(RigidBodyHandle handle, float mass)
{
	btRigidBody* body = FindBody(handle);
	if (!body) return;
	btVector3 localInertia(0, 0, 0);
	if (mass > 0.0f) {
		body->getCollisionShape()->calculateLocalInertia(mass, localInertia);
	}
	body->setMassProps(mass, localInertia);
	body->updateInertiaTensor();
	body->activate(true);
}

// NOTE(追加): Sphere形状の剛体の半径を実行時に変更する。ImGuiのチューニングUI
// (Ball::DrawTuningUI参照)からボールの半径をリアルタイムに調整できるようにするために
// 追加した。btSphereShape::setUnscaledRadius()で形状そのものを直接リサイズし、
// SetMassと同じ理由で慣性テンソルも新しい半径に合わせて再計算している(質量自体は
// 変えない)。Sphere以外の形状(Box/TriangleMesh)に対して呼ばれた場合は、
// dynamic_castが失敗して何もしない(呼び出し側の誤用に対する安全策)。
void BulletPhysicsWorld::SetSphereRadius(RigidBodyHandle handle, float radius)
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return;

	btSphereShape* sphere = (it->second.shape && it->second.shape->getShapeType() == SPHERE_SHAPE_PROXYTYPE) ? static_cast<btSphereShape*>(it->second.shape.get()) : nullptr;
	if (!sphere) return;
	sphere->setUnscaledRadius(radius);

	btRigidBody* body = it->second.body.get();
	const btScalar invMass = body->getInvMass();
	const btScalar mass = (invMass > 0.0f) ? (1.0f / invMass) : 0.0f;
	btVector3 localInertia(0, 0, 0);
	if (mass > 0.0f) {
		sphere->calculateLocalInertia(mass, localInertia);
	}
	body->setMassProps(mass, localInertia);
	body->updateInertiaTensor();
	body->activate(true);
}

bool BulletPhysicsWorld::Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, RigidBodyHandle excludeHandle, Vector3* outNormal, float* outDistance) const
{
	if (!m_world) return false;

	const btVector3 from = ToBt(origin);
	const btVector3 to = ToBt(origin + direction * maxDistance);
	const btRigidBody* excludeBody = (excludeHandle != INVALID_RIGID_BODY) ? FindBody(excludeHandle) : nullptr;

	ClosestRayResultExcluding callback(from, to, excludeBody);
	m_world->rayTest(from, to, callback);

	if (callback.hasHit() && outNormal) {
		*outNormal = FromBt(callback.m_hitNormalWorld);
	}
	if (callback.hasHit() && outDistance) {
		*outDistance = callback.m_closestHitFraction * maxDistance;
	}

	return callback.hasHit();
}

// NOTE(added, diagnostic): added to investigate the reported curved-ramp "judder" bug
// (the car visually stutters when driving through the floor-to-wall / wall-to-ceiling
// ramp curve). Walks every active contact manifold involving this body and returns the
// deepest (most negative) contact distance found -- a negative value means the two
// shapes are currently overlapping by that many units. Read-only: does not change any
// contact response, velocity, or position.
float BulletPhysicsWorld::GetMaxPenetrationDepth(RigidBodyHandle handle, Vector3* outNormal) const
{
	if (!m_world || !m_dispatcher) return 0.0f;
	const btRigidBody* body = FindBody(handle);
	if (!body) return 0.0f;

	bool found = false;
	float deepest = 0.0f;
	btVector3 deepestNormal(0.0f, 0.0f, 0.0f);

	const int numManifolds = m_dispatcher->getNumManifolds();
	for (int i = 0; i < numManifolds; ++i) {
		btPersistentManifold* manifold = m_dispatcher->getManifoldByIndexInternal(i);
		const btCollisionObject* obA = manifold->getBody0();
		const btCollisionObject* obB = manifold->getBody1();
		if (obA != body && obB != body) continue;

		const int numContacts = manifold->getNumContacts();
		for (int j = 0; j < numContacts; ++j) {
			const btManifoldPoint& pt = manifold->getContactPoint(j);
			const float dist = pt.getDistance();
			if (!found || dist < deepest) {
				found = true;
				deepest = dist;
				// m_normalWorldOnB points from body1(B) toward body0(A) by Bullet's convention;
				// flip it when our body is B, so the returned normal always points away from
				// the other object toward this body (i.e. the direction a push-out would go).
				deepestNormal = pt.m_normalWorldOnB;
				if (obB == body) {
					deepestNormal = -deepestNormal;
				}
			}
		}
	}

	if (found && outNormal) {
		*outNormal = FromBt(deepestNormal);
	}
	return found ? deepest : 0.0f;
}

// NOTE(追加): 重力・反発係数・摩擦係数をImGuiのスライダーとしてまとめて描画する
// (BulletPhysicsWorld.hのDrawTuningUI宣言のコメント参照)。重力はワールド全体の設定なので
// setGravity()を呼び直すだけでよいが、反発係数・摩擦係数は剛体ごとにBulletが保持している
// 値のため、既存の全剛体を走査してsetRestitution/setFrictionを直接書き換える(静的か
// どうか、Sphere形状かどうかで、車・ボール・アリーナのどれに該当するか判定している --
// CreateRigidBody()が新規生成時に行っている判定と同じロジック)。
void BulletPhysicsWorld::DrawTuningUI()
{
	if (Tune::TreeNode("重力")) {
		if (Tune::SliderFloat("Gravity", &m_gravity, -20.0f, -1.0f)) {
			if (m_world) {
				m_world->setGravity(btVector3(0.0f, m_gravity, 0.0f));
			}
		}
		Tune::TreePop();
	}

	if (Tune::TreeNode("反発係数・摩擦係数")) {
		const bool ballChanged =
			Tune::SliderFloat("BallRestitution", &m_ballRestitution, 0.0f, 1.0f) |
			Tune::SliderFloat("BallFriction", &m_ballFriction, 0.0f, 1.0f);
		const bool carChanged =
			Tune::SliderFloat("CarRestitution", &m_carRestitution, 0.0f, 1.0f) |
			Tune::SliderFloat("CarFriction", &m_carFriction, 0.0f, 1.0f);
		const bool arenaChanged =
			Tune::SliderFloat("ArenaRestitution", &m_arenaRestitution, 0.0f, 1.0f) |
			Tune::SliderFloat("ArenaFriction", &m_arenaFriction, 0.0f, 1.0f);

		if (ballChanged || carChanged || arenaChanged) {
			for (auto& [handle, entry] : m_bodies) {
				btRigidBody* body = entry.body.get();
				if (!body) continue;
				if (body->isStaticObject()) {
					if (arenaChanged) {
						body->setRestitution(m_arenaRestitution);
						body->setFriction(m_arenaFriction);
					}
				} else if (entry.shape && entry.shape->getShapeType() == SPHERE_SHAPE_PROXYTYPE) {
					if (ballChanged) {
						body->setRestitution(m_ballRestitution);
						body->setFriction(m_ballFriction);
					}
				} else if (carChanged) {
					body->setRestitution(m_carRestitution);
					body->setFriction(m_carFriction);
				}
			}
		}
		Tune::TreePop();
	}
}
