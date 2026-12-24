//==============================================================================
// BulletPhysicsWorldCarBall.cpp
//
//   Car<->ball contact events for BulletPhysicsWorld (kept in its own file so
//   BulletPhysicsWorld.cpp, which is Shift-JIS, needs only tiny edits).
//
//   Flow per physics substep (fixed 1/120 s, same tick rate as Rocket League):
//     OnPreTick  : ++tick, snapshot the car/ball bodies (= RocketSim's GetState()
//                  taken at the end of the previous tick), clear recorded contacts
//     (Bullet)   : contact-added callback -> RecordCarBallContact
//     OnPostTick : for each recorded car/ball pair, notify the handler
//                  (Ball::OnCarBallContact adds the extra impulse after Bullet's
//                  own resolution, like RocketSim's _velocityImpulseCache)
//==============================================================================
#include "BulletPhysicsWorld.h"
#include "CarBallContactHook.h"
#include <btBulletDynamicsCommon.h>
#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace {
	// RocketSim RLConst.h values.
	constexpr float kCarBallFriction = 2.0f;
	constexpr float kCarBallRestitution = 0.0f;
	// Must match the fixed substep passed to stepSimulation in BulletPhysicsWorld::Step.
	constexpr float kPhysicsTickRate = 120.0f;

	// Single global list, like gContactAddedCallback itself (one world per process).
	std::vector<PendingCarBallContact> gPendingCarBall;

	// Car body vs static arena contacts seen during the current substep (RocketSim: worldContact).
	struct PendingCarWorldContact { const btCollisionObject* car; btVector3 normalTowardCar; };
	std::vector<PendingCarWorldContact> gPendingCarWorld;

	Vector3 FromBtVec(const btVector3& v) { return Vector3(v.x(), v.y(), v.z()); }

	// Car impact recording (visual effects only). Every contact point of a car vs arena / car vs car pair seen
	// during the current substep is copied here (values only: nothing in Bullet is written) and evaluated in
	// OnPostTick (BulletPhysicsWorld::EvaluateCarImpacts). other == nullptr means the static arena.
	struct PendingCarImpact {
		const btCollisionObject* car = nullptr;
		const btCollisionObject* other = nullptr;
		btVector3 point{ 0.0f, 0.0f, 0.0f };
		btVector3 normalTowardCar{ 0.0f, 0.0f, 0.0f };	// from the other body (or arena) toward `car`
	};
	std::vector<PendingCarImpact> gPendingCarImpact;
	bool gCarImpactRecording = false;	// true while a handler is installed
	constexpr size_t kMaxPendingCarImpacts = 128;

	void RecordCarImpactPoint(const btManifoldPoint& cp, const btCollisionObject* a, const btCollisionObject* car, const btCollisionObject* other)
	{
		if (gPendingCarImpact.size() >= kMaxPendingCarImpacts) return;
		PendingCarImpact c;
		c.car = car;
		c.other = other->isStaticObject() ? nullptr : other;
		c.point = (cp.getPositionWorldOnA() + cp.getPositionWorldOnB()) * 0.5f;
		// m_normalWorldOnB points from body1 toward body0.
		c.normalTowardCar = (car == a) ? cp.m_normalWorldOnB : -cp.m_normalWorldOnB;
		gPendingCarImpact.push_back(c);
	}

	// Ball bounce recording (sound only). Every contact point of the ball vs the static arena seen during the current
	// substep is copied here (values only: nothing in Bullet is written) and evaluated in OnPostTick
	// (BulletPhysicsWorld::EvaluateBallBounces).
	struct PendingBallBounce {
		const btCollisionObject* ball = nullptr;
		btVector3 point{ 0.0f, 0.0f, 0.0f };
		btVector3 normalTowardBall{ 0.0f, 0.0f, 0.0f };	// from the arena toward the ball
		float distance = 0.0f;	// Bullet contact distance (negative = penetration). Used by the floor touch record.
	};
	std::vector<PendingBallBounce> gPendingBallBounce;
	bool gBallBounceRecording = false;	// true while a handler is installed
	bool gBallFloorRecording = true;	// ball floor touches (match flow, 2026-12-06) are always recorded
	constexpr size_t kMaxPendingBallBounces = 64;

	void RecordBallBouncePoint(const btManifoldPoint& cp, const btCollisionObject* a, const btCollisionObject* ball)
	{
		if (gPendingBallBounce.size() >= kMaxPendingBallBounces) return;
		PendingBallBounce c;
		c.ball = ball;
		c.point = (cp.getPositionWorldOnA() + cp.getPositionWorldOnB()) * 0.5f;
		// m_normalWorldOnB points from body1 toward body0.
		c.normalTowardBall = (ball == a) ? cp.m_normalWorldOnB : -cp.m_normalWorldOnB;
		c.distance = cp.getDistance();
		gPendingBallBounce.push_back(c);
	}

	void PreTickThunk(btDynamicsWorld* world, btScalar) {
		static_cast<BulletPhysicsWorld*>(world->getWorldUserInfo())->OnPreTick();
	}
	void PostTickThunk(btDynamicsWorld* world, btScalar) {
		static_cast<BulletPhysicsWorld*>(world->getWorldUserInfo())->OnPostTick();
	}
}

void RecordCarBallContact(btManifoldPoint& cp, const btCollisionObject* a, const btCollisionObject* b)
{
	const btCollisionObject* car = nullptr;
	const btCollisionObject* ball = nullptr;
	if (a->getUserIndex() == kBodyTypeCar && b->getUserIndex() == kBodyTypeBall) { car = a; ball = b; }
	else if (b->getUserIndex() == kBodyTypeCar && a->getUserIndex() == kBodyTypeBall) { car = b; ball = a; }
	else {
		// Not a car/ball pair: remember car body vs static arena contacts (used by Car::ApplyAutoRoll).
		const btCollisionObject* carObj = nullptr;
		const btCollisionObject* otherObj = nullptr;
		if (a->getUserIndex() == kBodyTypeCar) { carObj = a; otherObj = b; }
		else if (b->getUserIndex() == kBodyTypeCar) { carObj = b; otherObj = a; }
		if (carObj && otherObj->isStaticObject()) {
			// m_normalWorldOnB points from body1 toward body0; we want 'from the world toward the car'.
			const btVector3 n = (carObj == a) ? cp.m_normalWorldOnB : -cp.m_normalWorldOnB;
			bool found = false;
			for (auto& p : gPendingCarWorld) { if (p.car == carObj) { p.normalTowardCar = n; found = true; break; } }
			if (!found) { gPendingCarWorld.push_back({ carObj, n }); }
		}
		if (gCarImpactRecording && carObj && (otherObj->isStaticObject() || otherObj->getUserIndex() == kBodyTypeCar)) {
			RecordCarImpactPoint(cp, a, carObj, otherObj);
		}
		if (gBallBounceRecording || gBallFloorRecording) {
			// Ball vs the static arena (floor / walls / ceiling / goal net: one mesh). Values are only copied.
			const btCollisionObject* ballObj = nullptr;
			const btCollisionObject* arenaObj = nullptr;
			if (a->getUserIndex() == kBodyTypeBall) { ballObj = a; arenaObj = b; }
			else if (b->getUserIndex() == kBodyTypeBall) { ballObj = b; arenaObj = a; }
			if (ballObj && arenaObj->isStaticObject()) {
				RecordBallBouncePoint(cp, a, ballObj);
			}
		}
		return;
	}

	cp.m_combinedFriction = kCarBallFriction;
	cp.m_combinedRestitution = kCarBallRestitution;

	// m_normalWorldOnB points from body1 toward body0; convert to "car toward ball".
	const btVector3 carToBall = (car == a) ? -cp.m_normalWorldOnB : cp.m_normalWorldOnB;
	const btVector3 point = (cp.getPositionWorldOnA() + cp.getPositionWorldOnB()) * 0.5f;

	// Keep only the deepest point per car/ball pair.
	PendingCarBallContact* entry = nullptr;
	for (auto& p : gPendingCarBall) {
		if (p.car == car && p.ball == ball) { entry = &p; break; }
	}
	if (!entry) {
		gPendingCarBall.emplace_back();
		entry = &gPendingCarBall.back();
		entry->car = car;
		entry->ball = ball;
		entry->distance = cp.getDistance() + 1.0f;	// force the first point to be taken
	}
	if (cp.getDistance() < entry->distance) {
		entry->distance = cp.getDistance();
		entry->point[0] = point.x(); entry->point[1] = point.y(); entry->point[2] = point.z();
		entry->normal[0] = carToBall.x(); entry->normal[1] = carToBall.y(); entry->normal[2] = carToBall.z();
	}
}

std::vector<PendingCarBallContact> TakePendingCarBallContacts()
{
	std::vector<PendingCarBallContact> out;
	out.swap(gPendingCarBall);
	return out;
}

void ClearPendingCarBallContacts()
{
	gPendingCarBall.clear();
}

void BulletPhysicsWorld::InstallCarBallHooks()
{
	m_world->setWorldUserInfo(this);
	m_world->setInternalTickCallback(&PreTickThunk, this, true);
	m_world->setInternalTickCallback(&PostTickThunk, this, false);
}

void BulletPhysicsWorld::SetCarBallContactHandler(CarBallContactHandler handler)
{
	m_carBallHandler = std::move(handler);
}

void BulletPhysicsWorld::SetCarImpactHandler(CarImpactHandler handler)
{
	m_carImpactHandler = std::move(handler);
	gCarImpactRecording = static_cast<bool>(m_carImpactHandler);
	gPendingCarImpact.clear();
}

void BulletPhysicsWorld::SetCarImpactSettings(const CarImpactSettings& settings)
{
	m_carImpactSettings = settings;
}

void BulletPhysicsWorld::SetBallBounceHandler(BallBounceHandler handler)
{
	m_ballBounceHandler = std::move(handler);
	gBallBounceRecording = static_cast<bool>(m_ballBounceHandler);
	gPendingBallBounce.clear();
}

void BulletPhysicsWorld::SetBallBounceSettings(const BallBounceSettings& settings)
{
	m_ballBounceSettings = settings;
}

bool BulletPhysicsWorld::GetRecentCarWorldContact(RigidBodyHandle car, float withinSeconds, Vector3* outNormalTowardCar) const
{
	auto it = m_lastCarWorldContact.find(car);
	if (it == m_lastCarWorldContact.end()) return false;
	if (static_cast<float>(m_tickCount - it->second.tick) > withinSeconds * kPhysicsTickRate) return false;
	if (outNormalTowardCar) *outNormalTowardCar = it->second.normal;
	return true;
}

bool BulletPhysicsWorld::HasRecentCarBallContact(RigidBodyHandle car, float withinSeconds) const
{
	auto it = m_lastCarBallContactTick.find(car);
	if (it == m_lastCarBallContactTick.end()) return false;
	return static_cast<float>(m_tickCount - it->second) <= withinSeconds * kPhysicsTickRate;
}

void BulletPhysicsWorld::OnPreTick()
{
	++m_tickCount;
	gPendingCarWorld.clear();
	gPendingCarImpact.clear();
	gPendingBallBounce.clear();
	ClearPendingCarBallContacts();

	// Only the car(s) and the ball can take part in a car/ball contact.
	for (auto& [handle, entry] : m_bodies) {
		const btRigidBody* body = entry.body.get();
		if (body->getUserIndex() == kBodyTypeNone) continue;
		BodyStateSnapshot& s = m_preTickStates[handle];
		const btTransform& t = body->getWorldTransform();
		s.position = FromBtVec(t.getOrigin());
		s.rotation = Quaternion(t.getRotation().x(), t.getRotation().y(), t.getRotation().z(), t.getRotation().w());
		s.linearVelocity = FromBtVec(body->getLinearVelocity());
	}
}

void BulletPhysicsWorld::OnPostTick()
{
	for (const PendingCarWorldContact& w : gPendingCarWorld) {
		for (auto& [handle, entry] : m_bodies) {
			if (entry.body.get() == w.car) {
				m_lastCarWorldContact[handle] = { m_tickCount, Vector3(w.normalTowardCar.x(), w.normalTowardCar.y(), w.normalTowardCar.z()) };
				break;
			}
		}
	}
	gPendingCarWorld.clear();

	EvaluateCarImpacts();
	RecordBallFloorTouches();
	EvaluateBallBounces();

	const std::vector<PendingCarBallContact> pending = TakePendingCarBallContacts();
	if (pending.empty()) return;

	auto findHandle = [this](const btCollisionObject* o) {
		for (auto& [handle, entry] : m_bodies) {
			if (entry.body.get() == o) return handle;
		}
		return INVALID_RIGID_BODY;
	};

	for (const PendingCarBallContact& c : pending) {
		const RigidBodyHandle car = findHandle(c.car);
		const RigidBodyHandle ball = findHandle(c.ball);
		if (car == INVALID_RIGID_BODY || ball == INVALID_RIGID_BODY) continue;

		m_lastCarBallContactTick[car] = m_tickCount;

		if (!m_carBallHandler) continue;
		auto carIt = m_preTickStates.find(car);
		auto ballIt = m_preTickStates.find(ball);
		if (carIt == m_preTickStates.end() || ballIt == m_preTickStates.end()) continue;

		CarBallContactPoint contact;
		contact.point = Vector3(c.point[0], c.point[1], c.point[2]);
		contact.normal = Vector3(c.normal[0], c.normal[1], c.normal[2]);
		m_carBallHandler(car, ball, m_tickCount, carIt->second, ballIt->second, contact);
	}
}

// Turns the contact points recorded during this substep into at most one CarImpactInfo per (car, other, surface).
// Reads recorded values and the pre-tick snapshots only; it never touches Bullet objects.
//   approach = -dot(carPreVelocity - otherPreVelocity, normalTowardCar)   (the arena does not move)
// Skipped: contacts where the car's underside faces the other body (landings, wheel side of the hull:
// dot(car up, normalTowardCar) >= undersideDot), approach below the threshold, and repeats inside the cooldown.
void BulletPhysicsWorld::EvaluateCarImpacts()
{
	if (gPendingCarImpact.empty()) return;
	std::vector<PendingCarImpact> pending;
	pending.swap(gPendingCarImpact);
	if (!m_carImpactHandler) return;

	auto findHandle = [this](const btCollisionObject* o) {
		for (auto& [handle, entry] : m_bodies) {
			if (entry.body.get() == o) return handle;
		}
		return INVALID_RIGID_BODY;
	};

	struct Candidate { uint64_t key; CarImpactInfo info; };
	std::vector<Candidate> best;

	for (const PendingCarImpact& c : pending) {
		RigidBodyHandle car = findHandle(c.car);
		RigidBodyHandle other = c.other ? findHandle(c.other) : INVALID_RIGID_BODY;
		if (car == INVALID_RIGID_BODY || (c.other && other == INVALID_RIGID_BODY)) continue;

		Vector3 n(c.normalTowardCar.x(), c.normalTowardCar.y(), c.normalTowardCar.z());
		if (c.other && car > other) {	// car/car: the lower handle is always `car`, so one event per pair
			std::swap(car, other);
			n = -n;
		}
		auto carIt = m_preTickStates.find(car);
		if (carIt == m_preTickStates.end()) continue;
		Vector3 relVel = carIt->second.linearVelocity;
		bool undersideHit = Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), carIt->second.rotation).Dot(n) >= m_carImpactSettings.undersideDot;
		if (c.other) {
			auto otherIt = m_preTickStates.find(other);
			if (otherIt == m_preTickStates.end()) continue;
			relVel -= otherIt->second.linearVelocity;
			if (Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), otherIt->second.rotation).Dot(-n) >= m_carImpactSettings.undersideDot) undersideHit = true;
		}
		if (undersideHit) continue;

		const float approach = -relVel.Dot(n);
		CarImpactSurface surface = CarImpactSurface::Car;
		if (!c.other) {
			surface = (n.y > 0.7f) ? CarImpactSurface::Floor : (n.y < -0.7f) ? CarImpactSurface::Ceiling : CarImpactSurface::Wall;
		}
		// Roof contacts against the arena (dot(car up, normalTowardCar) <= -undersideDot) use their own, higher threshold, so that sliding upside down
		// (small bounces of 2.5..4 m/s) does not notify. Only a threshold is read here; recording and physics are untouched.
		const bool roofHit = !c.other && Vector3::Transform(Vector3(0.0f, 1.0f, 0.0f), carIt->second.rotation).Dot(n) <= -m_carImpactSettings.undersideDot;
		const float minApproach = c.other ? m_carImpactSettings.carMinApproach : (roofHit ? m_carImpactSettings.roofMinApproach : m_carImpactSettings.surfaceMinApproach);
		if (approach < minApproach) continue;

		const uint64_t key = (static_cast<uint64_t>(car) << 40) | (static_cast<uint64_t>(other) << 8) | static_cast<uint64_t>(surface);
		Candidate* slot = nullptr;
		for (auto& b : best) { if (b.key == key) { slot = &b; break; } }
		if (!slot) { best.push_back({ key, CarImpactInfo{} }); slot = &best.back(); slot->info.approach = -1.0f; }
		if (approach > slot->info.approach) {
			CarImpactInfo& i = slot->info;
			i.car = car; i.other = other; i.surface = surface;
			i.point = Vector3(c.point.x(), c.point.y(), c.point.z());
			i.normal = n; i.approach = approach; i.tick = m_tickCount;
			i.slideVelocity = relVel + n * approach;	// relVel - n * dot(relVel, n), with dot = -approach
		}
	}

	const uint64_t cooldownTicks = static_cast<uint64_t>(std::max(0.0f, std::round(m_carImpactSettings.cooldownSeconds * kPhysicsTickRate)));
	for (const Candidate& b : best) {
		auto last = m_lastCarImpactTick.find(b.key);
		if (last != m_lastCarImpactTick.end() && m_tickCount - last->second < cooldownTicks) continue;
		m_lastCarImpactTick[b.key] = m_tickCount;
		m_carImpactHandler(b.info);
	}
}

// Turns the ball vs arena contact points recorded during this substep into at most one BallBounceInfo per (ball, surface).
// Reads recorded values and the pre-tick snapshots only; it never touches Bullet objects.
//   approach = -dot(ballPreVelocity, normalTowardBall)   (the arena does not move)
// Skipped: approach below the threshold (rolling, seam ghost contacts) and repeats inside the cooldown.
void BulletPhysicsWorld::EvaluateBallBounces()
{
	if (gPendingBallBounce.empty()) return;
	std::vector<PendingBallBounce> pending;
	pending.swap(gPendingBallBounce);
	if (!m_ballBounceHandler) return;

	auto findHandle = [this](const btCollisionObject* o) {
		for (auto& [handle, entry] : m_bodies) {
			if (entry.body.get() == o) return handle;
		}
		return INVALID_RIGID_BODY;
	};

	struct Candidate { uint64_t key; BallBounceInfo info; };
	std::vector<Candidate> best;

	for (const PendingBallBounce& c : pending) {
		const RigidBodyHandle ball = findHandle(c.ball);
		if (ball == INVALID_RIGID_BODY) continue;
		auto ballIt = m_preTickStates.find(ball);
		if (ballIt == m_preTickStates.end()) continue;

		const Vector3 n(c.normalTowardBall.x(), c.normalTowardBall.y(), c.normalTowardBall.z());
		const float approach = -ballIt->second.linearVelocity.Dot(n);
		if (approach < m_ballBounceSettings.minApproach) continue;
		// Seam ghost contacts: the recorded normal is the raw one (before btAdjustInternalEdgeContacts), tilted ~13 degrees
		// on the fan-shaped floor triangles, so a ball rolling fast looks like it "approaches" the floor. The solver uses the
		// corrected normal and the velocity hardly changes along the raw one. A real bounce changes the velocity along the
		// normal by at least `approach` (restitution >= 0), so require at least half of it. Read-only (velocity is only read).
		if (const btRigidBody* ballBody = btRigidBody::upcast(c.ball)) {
			const btVector3 post = ballBody->getLinearVelocity();
			const Vector3 pre = ballIt->second.linearVelocity;
			const float deltaAlongNormal = (post.x() - pre.x) * n.x + (post.y() - pre.y) * n.y + (post.z() - pre.z) * n.z;
			if (deltaAlongNormal < approach * 0.5f) continue;
		}

		const BallBounceSurface surface = (n.y > 0.7f) ? BallBounceSurface::Floor : (n.y < -0.7f) ? BallBounceSurface::Ceiling : BallBounceSurface::Wall;
		const uint64_t key = (static_cast<uint64_t>(ball) << 8) | static_cast<uint64_t>(surface);
		Candidate* slot = nullptr;
		for (auto& b : best) { if (b.key == key) { slot = &b; break; } }
		if (!slot) { best.push_back({ key, BallBounceInfo{} }); slot = &best.back(); slot->info.approach = -1.0f; }
		if (approach > slot->info.approach) {
			BallBounceInfo& i = slot->info;
			i.ball = ball; i.surface = surface;
			i.point = Vector3(c.point.x(), c.point.y(), c.point.z());
			i.normal = n; i.approach = approach; i.tick = m_tickCount;
		}
	}

	const uint64_t cooldownTicks = static_cast<uint64_t>(std::max(0.0f, std::round(m_ballBounceSettings.cooldownSeconds * kPhysicsTickRate)));
	for (const Candidate& b : best) {
		auto last = m_lastBallBounceTick.find(b.key);
		if (last != m_lastBallBounceTick.end() && m_tickCount - last->second < cooldownTicks) continue;
		m_lastBallBounceTick[b.key] = m_tickCount;
		m_ballBounceHandler(b.info);
	}
}

// Ball floor touch record (match flow: the match ends at 0 seconds when the ball touches the floor, 2026-12-06).
// Keeps, per substep and per ball, the lowest ball vs arena contact point with a floor-like normal (normal.y > 0.7).
// Values are only copied from the contact points recorded this substep; nothing in Bullet is written and the
// bounce notification (EvaluateBallBounces, which runs right after this) sees the same list as before.
void BulletPhysicsWorld::RecordBallFloorTouches()
{
	if (gPendingBallBounce.empty()) return;
	const btCollisionObject* bestBall = nullptr;
	const PendingBallBounce* best = nullptr;
	for (const PendingBallBounce& c : gPendingBallBounce) {
		if (c.normalTowardBall.y() <= 0.7f) continue;
		if (bestBall && c.ball != bestBall) continue;	// one ball per world in this game; keep the first ball seen
		if (!best || c.point.y() < best->point.y()) {
			best = &c;
			bestBall = c.ball;
		}
	}
	if (!best) return;
	RigidBodyHandle handle = INVALID_RIGID_BODY;
	for (auto& [h, entry] : m_bodies) {
		if (entry.body.get() == bestBall) { handle = h; break; }
	}
	BallFloorTouch t;
	t.ball = handle;
	t.tick = m_tickCount;
	t.point = Vector3(best->point.x(), best->point.y(), best->point.z());
	t.normal = Vector3(best->normalTowardBall.x(), best->normalTowardBall.y(), best->normalTowardBall.z());
	t.distance = best->distance;
	m_ballFloorTouches.push_back(t);
	while (static_cast<int>(m_ballFloorTouches.size()) > kBallFloorTouchHistory) {
		m_ballFloorTouches.pop_front();
	}
}

uint64_t BulletPhysicsWorld::GetPhysicsTick() const
{
	return m_tickCount;
}

int BulletPhysicsWorld::GetBallFloorTouchesSince(uint64_t sinceTick, BallFloorTouch* out, int maxCount) const
{
	int n = 0;
	for (const BallFloorTouch& t : m_ballFloorTouches) {
		if (t.tick <= sinceTick) continue;
		if (n >= maxCount || !out) break;
		out[n++] = t;
	}
	return n;
}
