#include "NullPhysicsWorld.h"

void NullPhysicsWorld::Init()
{
	// 何もしない(将来 Bullet の btDiscreteDynamicsWorld 等を初期化する場所)
}

void NullPhysicsWorld::Dispose()
{
	m_bodies.clear();
}

void NullPhysicsWorld::Step(float /*deltaSeconds*/)
{
	// 何もしない(将来 btDiscreteDynamicsWorld::stepSimulation を呼ぶ場所)
	// NOTE: あえて位置の積分すら行っていません。
	//       Bullet導入前に見た目上の「動き」を実装したい場合は、
	//       ここで m_bodies の position += linearVelocity * deltaSeconds を
	//       行う簡易実装に差し替えても構いません。
}

RigidBodyHandle NullPhysicsWorld::CreateRigidBody(const RigidBodyDesc& desc)
{
	RigidBodyHandle handle = m_nextHandle++;

	DummyBody body{};
	body.position = desc.position;
	body.rotation = Quaternion::Identity;
	body.linearVelocity = Vector3(0.0f, 0.0f, 0.0f);

	m_bodies[handle] = body;
	return handle;
}

void NullPhysicsWorld::DestroyRigidBody(RigidBodyHandle handle)
{
	m_bodies.erase(handle);
}

Vector3 NullPhysicsWorld::GetPosition(RigidBodyHandle handle) const
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return Vector3(0.0f, 0.0f, 0.0f);
	return it->second.position;
}

Quaternion NullPhysicsWorld::GetRotation(RigidBodyHandle handle) const
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return Quaternion::Identity;
	return it->second.rotation;
}

void NullPhysicsWorld::SetTransform(RigidBodyHandle handle, const Vector3& position, const Quaternion& rotation)
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return;
	it->second.position = position;
	it->second.rotation = rotation;
}

void NullPhysicsWorld::SetRotation(RigidBodyHandle handle, const Quaternion& rotation)
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return;
	it->second.rotation = rotation;
}

void NullPhysicsWorld::SetLinearVelocity(RigidBodyHandle handle, const Vector3& velocity)
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return;
	it->second.linearVelocity = velocity;
}

Vector3 NullPhysicsWorld::GetLinearVelocity(RigidBodyHandle handle) const
{
	auto it = m_bodies.find(handle);
	if (it == m_bodies.end()) return Vector3(0.0f, 0.0f, 0.0f);
	return it->second.linearVelocity;
}

void NullPhysicsWorld::ApplyImpulse(RigidBodyHandle /*handle*/, const Vector3& /*impulse*/)
{
	// 何もしない(将来 btRigidBody::applyCentralImpulse 等を呼ぶ場所)
}
