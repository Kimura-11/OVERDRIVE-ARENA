#pragma once
//==============================================================================
// CarBallContactHook.h
//
//   Declarations for the Bullet-side car/ball contact detection used by the
//   Psyonix-style extra hit impulse (see Ball::OnCarBallContact).
//   Mirrors RocketSim's Arena::_BulletContactAddedCallback: the contact-added
//   callback only RECORDS that a real car<->ball contact happened during the
//   current substep; BulletPhysicsWorld::OnPostTick reports it afterwards.
//==============================================================================
#include <vector>

class btManifoldPoint;
class btCollisionObject;

// Explicit body-type tags stored in btCollisionObject::setUserIndex() by
// BulletPhysicsWorld::CreateRigidBody (Box = car, Sphere = ball). Contact
// detection must not depend on side effects such as collision flags.
constexpr int kBodyTypeNone = 0;
constexpr int kBodyTypeCar = 1;
constexpr int kBodyTypeBall = 2;

// Deepest contact point reported for one car/ball pair during one substep.
struct PendingCarBallContact {
	const btCollisionObject* car = nullptr;
	const btCollisionObject* ball = nullptr;
	float point[3] = { 0.0f, 0.0f, 0.0f };
	float normal[3] = { 0.0f, 0.0f, 0.0f };	// car -> ball
	float distance = 0.0f;
};

// Called from the global gContactAddedCallback for every contact point.
// If (a,b) is a car/ball pair it records the pair for this substep and
// overrides the contact's combined friction / restitution
// (RocketSim RLConst: CARBALL_COLLISION_FRICTION = 2.0, CARBALL_COLLISION_RESTITUTION = 0.0).
void RecordCarBallContact(btManifoldPoint& cp, const btCollisionObject* a, const btCollisionObject* b);

// Returns and clears the contacts recorded since the last call.
std::vector<PendingCarBallContact> TakePendingCarBallContacts();
void ClearPendingCarBallContacts();
