#pragma once
//==============================================================================
// NullPhysicsWorld.h
//
//   IPhysicsWorld の「何もしない」プレースホルダー実装です。
//   剛体の生成は受け付けますが、シミュレーションは一切行わず、
//   生成時に渡された位置をそのまま返し続けるだけのダミーです。
//
//   この実装のおかげで、Car / Ball / Arena は「物理エンジンが存在する前提」の
//   コードを今のうちから書くことができ、Bullet Physics 導入時は
//   BulletPhysicsWorld に差し替えるだけで済みます。
//==============================================================================
#include <unordered_map>
#include "IPhysicsWorld.h"

class NullPhysicsWorld : public IPhysicsWorld {
public:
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

	// 何もシミュレーションしないため、角速度・角度制限・質量を受け取っても何もしない
	void SetAngularVelocity(RigidBodyHandle handle, const Vector3& angularVelocity) override {}
	Vector3 GetAngularVelocity(RigidBodyHandle handle) const override { return Vector3(0.0f, 0.0f, 0.0f); }
	void ApplyImpulseAtPoint(RigidBodyHandle handle, const Vector3& impulse, const Vector3& worldPoint) override {}
	void SetAngularFactor(RigidBodyHandle handle, const Vector3& factor) override {}
	void SetMass(RigidBodyHandle handle, float mass) override {}
	void SetSphereRadius(RigidBodyHandle handle, float radius) override {}

	// 何もシミュレーションしないため、常に「何にも当たらなかった」ことにする
	bool Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, RigidBodyHandle excludeHandle = INVALID_RIGID_BODY, Vector3* outNormal = nullptr, float* outDistance = nullptr) const override { return false; }

	bool IsUsingRealPhysics() const override { return false; }

	// 何もシミュレーションしないため、常に「接触なし」を返す
	float GetMaxPenetrationDepth(RigidBodyHandle handle, Vector3* outNormal = nullptr) const override { return 0.0f; }

private:
	// ダミーの剛体情報(実際の物理計算はしない)
	struct DummyBody {
		Vector3 position{};
		Quaternion rotation = Quaternion::Identity;
		Vector3 linearVelocity{};
	};

	std::unordered_map<RigidBodyHandle, DummyBody> m_bodies;
	RigidBodyHandle m_nextHandle = 1;
};
