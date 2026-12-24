#pragma once
//==============================================================================
// BulletPhysicsWorld.h
//
//   IPhysicsWorld を Bullet Physics (btDiscreteDynamicsWorld) で実装したクラスです。
//   ArenaScene.cpp の
//     m_physicsWorld = std::make_unique<NullPhysicsWorld>();
//   を
//     m_physicsWorld = std::make_unique<BulletPhysicsWorld>();
//   に差し替えるだけで、Car / Ball / Arena のコードを一切変更せずに
//   実際の物理シミュレーションへ移行します。
//
//   NOTE: Bullet本体のヘッダー(btBulletDynamicsCommon.h等)は重いため、
//         このヘッダーには持ち込まず前方宣言だけにしています。
//         実際のinclude(#include <btBulletDynamicsCommon.h>)は.cpp側だけで
//         行うので、このヘッダーをincludeするだけの他ファイル(ArenaScene.cpp等)の
//         ビルド時間には影響しません(PCH運用の考え方と同じ理由です)。
//==============================================================================
#include <unordered_map>
#include <memory>
#include <vector>
#include <deque>
#include "IPhysicsWorld.h"

class btDefaultCollisionConfiguration;
class btCollisionDispatcher;
class btBroadphaseInterface;
class btSequentialImpulseConstraintSolver;
class btDiscreteDynamicsWorld;
class btRigidBody;
class btCollisionShape;
class btMotionState;
class btStridingMeshInterface;
struct btTriangleInfoMap;

class BulletPhysicsWorld : public IPhysicsWorld {
public:
	// Lifetime check (RPC GET_SCENE, read only): number of live worlds and its peak, and the body count of this world.
	struct LifeCounter { static inline int alive = 0; static inline int peak = 0; LifeCounter() { if (++alive > peak) peak = alive; } LifeCounter(const LifeCounter&) : LifeCounter() {} ~LifeCounter() { --alive; } };
	static int AliveCount() { return LifeCounter::alive; }
	static int AlivePeak() { return LifeCounter::peak; }
	int BodyCount() const { return static_cast<int>(m_bodies.size()); }
	BulletPhysicsWorld();
	~BulletPhysicsWorld() override;

	void Init() override;
	void Dispose() override;

	void Step(float deltaSeconds) override;

	RigidBodyHandle CreateRigidBody(const RigidBodyDesc& desc) override;
	void DestroyRigidBody(RigidBodyHandle handle) override;

	Vector3 GetPosition(RigidBodyHandle handle) const override;
	Quaternion GetRotation(RigidBodyHandle handle) const override;

	void SetTransform(RigidBodyHandle handle, const Vector3& position, const Quaternion& rotation) override;
	void SetRotation(RigidBodyHandle handle, const Quaternion& rotation) override;
	void SetLinearVelocity(RigidBodyHandle handle, const Vector3& velocity) override;
	Vector3 GetLinearVelocity(RigidBodyHandle handle) const override;
	void ApplyImpulse(RigidBodyHandle handle, const Vector3& impulse) override;
	void SetAngularVelocity(RigidBodyHandle handle, const Vector3& angularVelocity) override;
	Vector3 GetAngularVelocity(RigidBodyHandle handle) const override;
	void ApplyImpulseAtPoint(RigidBodyHandle handle, const Vector3& impulse, const Vector3& worldPoint) override;
	void SetAngularFactor(RigidBodyHandle handle, const Vector3& factor) override;
	void SetMass(RigidBodyHandle handle, float mass) override;
	void SetSphereRadius(RigidBodyHandle handle, float radius) override;
	// Temporarily remove a body from / re-add it to the world (the ball during the goal celebration). See IPhysicsWorld.h.
	bool SetBodyInWorld(RigidBodyHandle handle, bool inWorld) override;
	bool IsBodyInWorld(RigidBodyHandle handle) const override;
	bool GetBodyCollisionInfo(RigidBodyHandle handle, BodyCollisionInfo* out) const override;
	bool Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, RigidBodyHandle excludeHandle = INVALID_RIGID_BODY, Vector3* outNormal = nullptr, float* outDistance = nullptr) const override;

	bool IsUsingRealPhysics() const override { return true; }

	// NOTE(added, diagnostic): added to investigate the reported curved-ramp "judder"
	// bug. Returns the deepest (most negative) contact distance currently involving
	// this body against any other collision object, and (optionally) that contact's
	// world-space normal. Returns 0.0f if there is no active contact. Read-only --
	// does not affect the simulation.
	float GetMaxPenetrationDepth(RigidBodyHandle handle, Vector3* outNormal = nullptr) const override;

	// NOTE(added): car<->ball contact events (see BulletPhysicsWorldCarBall.cpp).
	void SetCarBallContactHandler(CarBallContactHandler handler) override;
	bool HasRecentCarBallContact(RigidBodyHandle car, float withinSeconds) const override;
	bool GetRecentCarWorldContact(RigidBodyHandle car, float withinSeconds, Vector3* outNormalTowardCar) const override;
	// NOTE(added): car impact notifications for visual effects (read-only; see EvaluateCarImpacts).
	void SetCarImpactHandler(CarImpactHandler handler) override;
	void SetCarImpactSettings(const CarImpactSettings& settings) override;
	// NOTE(added): ball bounce notifications for sound (read-only; see EvaluateBallBounces).
	void SetBallBounceHandler(BallBounceHandler handler) override;
	void SetBallBounceSettings(const BallBounceSettings& settings) override;
	// Internal-tick hooks, called by Bullet via thunks once per 1/120 s substep.
	void OnPreTick();
	void OnPostTick();
	void EvaluateCarImpacts();	// called from OnPostTick
	void EvaluateBallBounces();	// called from OnPostTick
	void RecordBallFloorTouches();	// called from OnPostTick (match flow, 2026-12-06)
	// NOTE(added): ball floor touch record for the match flow (read-only; see RecordBallFloorTouches).
	uint64_t GetPhysicsTick() const override;
	int GetBallFloorTouchesSince(uint64_t sinceTick, BallFloorTouch* out, int maxCount) const override;

	// NOTE(追加): 重力・反発係数・摩擦係数をImGuiのチューニングUIから調整できるようにする
	// ため、以前は無名namespace内のconstexprだった定数をメンバー変数へ変更した(Car/Ball/
	// Arenaと同じ考え方)。重力はワールド全体の設定なのでDrawTuningUI()内でm_world->
	// setGravity()を呼び直すだけで済むが、反発係数・摩擦係数は剛体ごとの設定のため、
	// 既存の全剛体を走査してsetRestitution/setFrictionを呼び直す(DrawTuningUI()参照)。
	void DrawTuningUI();

private:
	// 実際のロケットリーグ風のチューニング値の出発点です。実際の重力(-9.8)そのものではなく、
	// 「ボールが軽やかにバウンドする」印象に寄せた目安値なので、実際に動かしながら調整して
	// ください。以前は-13.0fだった(これはRLで意識される値ではあったが、実際の数値ではない
	// らしい)。実際のRLの生の重力定数は一般に-650 uu/s^2と言われており、このプロジェクトの
	// /100スケール変換(RLの生の単位を1cmとみなし、このゲームでは対応する単位を1mとする)を
	// 通すと-650/100 = -6.5になる。
	float m_gravity = -6.5f;
	float m_ballRestitution = 0.6f;   // ボールはよく弾む
	float m_ballFriction = 0.35f;
	// NOTE(確認済み): この2つの値は、実際のRLのボール対ワールドの定数として一般的に言われて
	// いる値(例: RLをビット単位で忠実に再現するコミュニティ実装であるRocketSimなど)と概ね
	// 一致している。ボール対ワールドの反発係数0.6、摩擦係数0.35と概ね一致している。当面は
	// 変更不要。
	float m_carRestitution = 0.05f;  // 車はほぼ弾まない
	// NOTE(意図的にRLの実際の数値とは変えている): 実際のRLの車対ワールドの反発係数として
	// 一般に言われている値(RocketSim系の情報)は0.3前後であり、ここまで低くはない。実際の
	// RLはホイール/サスペンションのレイキャストモデルで地面の衝撃を吸収しているため、この
	// プロジェクトのCarはサスペンションを持たない単純な剛体ボックスであり、Arena.cppが
	// 床・壁・天井すべてに同一のマテリアルを与えているため、ここに実際の反発係数を設定すると
	// どこであっても着地のたびに車が派手に弾んでしまう。床と壁の接触判定が別でできるように
	// なるまでは、意図的に低い値のままにしてある(これはあくまでPhase 7のウォールライディングを
	// 実装する必要がある可能性がある)。
	// NOTE(変更): 以前は0.25fで、これは以前に感覚で調整した値だった(その再調整に関する
	// 経緯も参照)。実際のRLの車対ワールドの摩擦係数として一般に言われている値(RocketSim系の
	// 情報)に合わせて、0.3fへわずかに引き上げた。反発係数と違い、摩擦係数は上記の「サスペンションが
	// ない」問題とぶつからないため、これは実際の数値からあえて外す理由がない。
	// 以前は0.1fで、「W/Sを離すと減速が強すぎる」感を直すために一時的に0.02fまで下げたことも
	// あった -- しかしこれは実際にはこの摩擦係数の値ではなく、ApplyLateralGripが旋回のたびに
	// 気づかない方向に速度を残していたことが原因だった(現在はCar.cppのApplyLateralGripが
	// 進行方向速度を保存するように修正済み)。その後、この数値だけではまだ滑走感の過剰さが
	// 大きいと感じたため0.25fへ引き上げた。
	float m_carFriction = 0.3f;
	float m_arenaRestitution = 0.3f;   // 床・壁の弾み
	float m_arenaFriction = 0.6f;

	struct BodyEntry {
		// TriangleMesh形状専用。btBvhTriangleMeshShapeはこれへの生ポインタを保持し続けており、
		// shape自身が生存している間はこれも生かしておく必要がある -- そのため最初に宣言している
		// (C++はメンバーを宣言と逆順で破棄するため、最初に宣言すれば最後に破棄される)。
		// これにより、常に下のshapeより長生きすることを保証している。
		std::unique_ptr<btStridingMeshInterface> meshInterface;
		// btGenerateInternalEdgeInfo's map: the shape keeps a raw pointer to it, so declare it before `shape`
		// (members are destroyed in reverse order) to make sure it outlives the shape.
		std::unique_ptr<btTriangleInfoMap> triangleInfoMap;
		std::unique_ptr<btCollisionShape> shape;
		std::unique_ptr<btMotionState> motionState;
		std::unique_ptr<btRigidBody> body;
		// Taking the body out of the world (SetBodyInWorld): the filter group/mask it had are saved here and used to re-add it (addRigidBody without them would reset to the defaults).
		bool inWorld = true;
		int savedFilterGroup = 0;
		int savedFilterMask = 0;
	};

	btRigidBody* FindBody(RigidBodyHandle handle) const;

	std::unique_ptr<btDefaultCollisionConfiguration> m_collisionConfig;
	std::unique_ptr<btCollisionDispatcher> m_dispatcher;
	std::unique_ptr<btBroadphaseInterface> m_broadphase;
	std::unique_ptr<btSequentialImpulseConstraintSolver> m_solver;
	std::unique_ptr<btDiscreteDynamicsWorld> m_world;

	// NOTE: the per-triangle connectivity info used by the internal-edge fix is now owned by
	// BodyEntry::triangleInfoMap (see CreateRigidBody), so it is freed with the body.

	std::unordered_map<RigidBodyHandle, BodyEntry> m_bodies;
	LifeCounter m_lifeCounter;
	void InstallCarBallHooks();
	CarBallContactHandler m_carBallHandler;
	uint64_t m_tickCount = 0;
	// Tick of the most recent real Bullet car<->ball contact per car (see HasRecentCarBallContact).
	std::unordered_map<RigidBodyHandle, uint64_t> m_lastCarBallContactTick;
	// Latest car body vs static arena contact per car (tick + normal pointing from the world toward the car).
	struct CarWorldContactEntry { uint64_t tick = 0; Vector3 normal{}; };
	std::unordered_map<RigidBodyHandle, CarWorldContactEntry> m_lastCarWorldContact;
	std::unordered_map<RigidBodyHandle, BodyStateSnapshot> m_preTickStates;
	CarImpactHandler m_carImpactHandler;
	CarImpactSettings m_carImpactSettings;
	// Cooldown for impact notifications: key (car, other, surface) -> tick of the last notification.
	std::unordered_map<uint64_t, uint64_t> m_lastCarImpactTick;
	BallBounceHandler m_ballBounceHandler;
	BallBounceSettings m_ballBounceSettings;
	// Cooldown for ball bounce notifications: key (ball, surface) -> tick of the last notification.
	std::unordered_map<uint64_t, uint64_t> m_lastBallBounceTick;
	// Ball floor touches of the last substeps (oldest first, at most kBallFloorTouchHistory).
	std::deque<BallFloorTouch> m_ballFloorTouches;
	RigidBodyHandle m_nextHandle = 1;
};
