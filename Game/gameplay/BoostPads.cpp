#include "BoostPads.h"
#include "CarType.h"
#include "../system/TuningStore.h"
#include <algorithm>
#include <cmath>

BoostPadParams& BoostPadParams::Get()
{
	static BoostPadParams params;
	return params;
}

// ラベル(=保存キー)は英語。後から変えないこと(BoostPads.h の先頭)。
void DrawBoostPadTuningUI()
{
	BoostPadParams& p = BoostPadParams::Get();
	if (Tune::TreeNode("BoostPads")) {
		Tune::Checkbox("PadsEnabled", &p.enabled);
		Tune::SliderFloat("SmallAmount", &p.smallAmount, 0.0f, 100.0f);
		Tune::SliderFloat("BigAmount", &p.bigAmount, 0.0f, 100.0f);
		Tune::SliderFloat("SmallCooldown (s)", &p.smallCooldown, 0.1f, 30.0f);
		Tune::SliderFloat("BigCooldown (s)", &p.bigCooldown, 0.1f, 60.0f);
		Tune::SliderFloat("KickoffBoost", &p.kickoffBoost, 0.0f, 100.0f);
		Tune::Checkbox("RegenInMatch", &p.regenInMatch);
		Tune::TreePop();
	}
}

namespace BoostPads {

	namespace {
		// Pickup volume of a pad (uu / 100 = m). Source: RocketSim src/RLConst.h, namespace RLConst::BoostPads.
		constexpr float kCylHeight = 0.95f;		// CYL_HEIGHT = 95
		constexpr float kCylRadBig = 2.08f;		// CYL_RAD_BIG = 208
		constexpr float kCylRadSmall = 1.44f;	// CYL_RAD_SMALL = 144
		constexpr float kBoxHeight = 0.64f;		// BOX_HEIGHT = 64 (box test for the car locked on the pad last tick, src/Sim/BoostPad/BoostPad.cpp)
		constexpr float kBoxRadBig = 1.60f;		// BOX_RAD_BIG = 160
		constexpr float kBoxRadSmall = 1.20f;	// BOX_RAD_SMALL = 120

		// Pad locations, RocketSim src/RLConst.h LOCS_BIG_SOCCAR / LOCS_SMALL_SOCCAR, as (x, y, z) in uu.
		// RocketSim x -> this game's X, RocketSim y -> this game's Z, RocketSim z (height above the floor) -> this game's Y. All / 100.
		// RocketSim's blue goal is at -y; this game's home (blue) goal is at -Z. The layout is symmetric in x and y.
		struct Loc { float x, y, z; };
		constexpr Loc kBigLocs[kBigCount] = {
			{ -3584.0f, 0.0f, 73.0f }, { 3584.0f, 0.0f, 73.0f },
			{ -3072.0f, 4096.0f, 73.0f }, { 3072.0f, 4096.0f, 73.0f },
			{ -3072.0f, -4096.0f, 73.0f }, { 3072.0f, -4096.0f, 73.0f },
		};
		constexpr Loc kSmallLocs[kSmallCount] = {
			{ 0.0f, -4240.0f, 70.0f }, { -1792.0f, -4184.0f, 70.0f }, { 1792.0f, -4184.0f, 70.0f },
			{ -940.0f, -3308.0f, 70.0f }, { 940.0f, -3308.0f, 70.0f }, { 0.0f, -2816.0f, 70.0f },
			{ -3584.0f, -2484.0f, 70.0f }, { 3584.0f, -2484.0f, 70.0f }, { -1788.0f, -2300.0f, 70.0f },
			{ 1788.0f, -2300.0f, 70.0f }, { -2048.0f, -1036.0f, 70.0f }, { 0.0f, -1024.0f, 70.0f },
			{ 2048.0f, -1036.0f, 70.0f }, { -1024.0f, 0.0f, 70.0f }, { 1024.0f, 0.0f, 70.0f },
			{ -2048.0f, 1036.0f, 70.0f }, { 0.0f, 1024.0f, 70.0f }, { 2048.0f, 1036.0f, 70.0f },
			{ -1788.0f, 2300.0f, 70.0f }, { 1788.0f, 2300.0f, 70.0f }, { -3584.0f, 2484.0f, 70.0f },
			{ 3584.0f, 2484.0f, 70.0f }, { 0.0f, 2816.0f, 70.0f }, { -940.0f, 3308.0f, 70.0f },
			{ 940.0f, 3308.0f, 70.0f }, { -1792.0f, 4184.0f, 70.0f }, { 1792.0f, 4184.0f, 70.0f },
			{ 0.0f, 4240.0f, 70.0f },
		};
	}

	float CylinderRadius(bool big) { return big ? kCylRadBig : kCylRadSmall; }
	float CylinderHeight() { return kCylHeight; }
	float BoxHalfWidth(bool big) { return big ? kBoxRadBig : kBoxRadSmall; }
	float BoxHeight() { return kBoxHeight; }

	Field::Field()
	{
		for (int i = 0; i < kBigCount; ++i) {
			m_pads[i].position = Vector3(kBigLocs[i].x, kBigLocs[i].z, kBigLocs[i].y) / 100.0f;
			m_pads[i].big = true;
		}
		for (int i = 0; i < kSmallCount; ++i) {
			m_pads[kBigCount + i].position = Vector3(kSmallLocs[i].x, kSmallLocs[i].z, kSmallLocs[i].y) / 100.0f;
			m_pads[kBigCount + i].big = false;
		}
		Reset();
		m_resets = 0;
	}

	void Field::Reset()
	{
		for (Pad& pad : m_pads) {
			pad.active = true;
			pad.cooldown = 0.0f;
			pad.prevLockedSlot = -1;
		}
		++m_resets;
	}

	CarSample MakeSample(int slot, const Vector3& centre, const Vector3& right, const Vector3& up, const Vector3& forward,
		const Vector3& size, float boost, float capacity)
	{
		CarSample s;
		s.slot = slot;
		const CarTypeConfig& type = CarTypes::Current();
		s.origin = centre - forward * type.offsetForward - up * type.offsetUp;
		const Vector3 h = size * 0.5f;
		const Vector3 ext(
			std::fabs(right.x) * h.x + std::fabs(up.x) * h.y + std::fabs(forward.x) * h.z,
			std::fabs(right.y) * h.x + std::fabs(up.y) * h.y + std::fabs(forward.y) * h.z,
			std::fabs(right.z) * h.x + std::fabs(up.z) * h.y + std::fabs(forward.z) * h.z);
		s.aabbMin = centre - ext;
		s.aabbMax = centre + ext;
		s.boost = boost;
		s.capacity = capacity;
		return s;
	}

	void Field::Update(float dt, const CarSample* cars, int carCount, std::vector<Pickup>& out)
	{
		const BoostPadParams& p = BoostPadParams::Get();
		if (!p.enabled) {
			return;
		}
		int curLocked[kPadCount];
		// 1) Pre-tick: cooldown, active, clear the current lock (RocketSim BoostPad::_PreTickUpdate).
		for (int i = 0; i < kPadCount; ++i) {
			Pad& pad = m_pads[i];
			if (pad.cooldown > 0.0f) {
				pad.cooldown = std::max(pad.cooldown - dt, 0.0f);
			}
			pad.active = (pad.cooldown == 0.0f);
			curLocked[i] = -1;
		}
		// 2) Collision per car (RocketSim BoostPadGrid::CheckCollision -> BoostPad::_CheckCollide).
		//    Cars at full boost are skipped. The later car in the loop wins a pad (same as RocketSim, curLockedCar is overwritten).
		for (int c = 0; c < carCount; ++c) {
			const CarSample& car = cars[c];
			if (car.boost >= car.capacity) {
				continue;
			}
			for (int i = 0; i < kPadCount; ++i) {
				const Pad& pad = m_pads[i];
				bool colliding = false;
				if (pad.prevLockedSlot == car.slot) {
					const float b = BoxHalfWidth(pad.big);
					const Vector3 boxMin(pad.position.x - b, pad.position.y, pad.position.z - b);
					const Vector3 boxMax(pad.position.x + b, pad.position.y + kBoxHeight, pad.position.z + b);
					colliding = boxMax.x > car.aabbMin.x && boxMax.y > car.aabbMin.y && boxMax.z > car.aabbMin.z
						&& boxMin.x < car.aabbMax.x && boxMin.y < car.aabbMax.y && boxMin.z < car.aabbMax.z;
				} else {
					const float dx = car.origin.x - pad.position.x;
					const float dz = car.origin.z - pad.position.z;
					const float r = CylinderRadius(pad.big);
					if (dx * dx + dz * dz < r * r) {
						colliding = std::fabs(car.origin.y - pad.position.y) < kCylHeight;
					}
				}
				if (colliding) {
					curLocked[i] = car.slot;
				}
			}
		}
		// 3) Post-tick: pick up and start the cooldown (RocketSim BoostPad::_PostTickUpdate).
		for (int i = 0; i < kPadCount; ++i) {
			Pad& pad = m_pads[i];
			if (curLocked[i] >= 0 && pad.active) {
				Pickup pk;
				pk.slot = curLocked[i];
				pk.pad = i;
				pk.amount = pad.big ? p.bigAmount : p.smallAmount;
				out.push_back(pk);
				pad.active = false;
				pad.cooldown = std::max(pad.big ? p.bigCooldown : p.smallCooldown, 0.0f);
				++pad.pickups;
				++m_totalPickups;
				m_lastSlot = pk.slot;
				m_lastPad = i;
			}
			pad.prevLockedSlot = curLocked[i];
		}
	}

} // namespace BoostPads
