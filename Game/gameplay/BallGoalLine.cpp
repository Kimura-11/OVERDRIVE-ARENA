#include "BallGoalLine.h"
#include <algorithm>
#include <cmath>

// ボールのゴールラインの面で切った灰色の表示(見た目だけ)。説明は BallGoalLine.h の先頭。
namespace {
	BallGoalLine::Plane s_plane;
}

BallGoalLineParams& BallGoalLineParams::Get()
{
	static BallGoalLineParams params;
	return params;
}

void BallGoalLine::SetPlane(const Plane& plane)
{
	s_plane = plane;
}

const BallGoalLine::Plane& BallGoalLine::CurrentPlane()
{
	return s_plane;
}

BallGoalLine::DebugOverrides& BallGoalLine::Debug()
{
	static DebugOverrides d;
	return d;
}

BallGoalLine::Stats& BallGoalLine::MutableStats()
{
	static Stats s;
	return s;
}

const char* BallGoalLine::FaultName(int fault)
{
	switch (fault) {
	case 1: return "plane";
	case 2: return "side";
	case 3: return "nodraw";
	default: return "none";
	}
}

BallGoalLine::Gate BallGoalLine::Evaluate(const Vector3& center, float radius, const Plane& plane, const BallGoalLineParams& p, int fault)
{
	Gate g;
	const float r = std::max(radius, 0.0f);
	const float lineZ = plane.lineZ + ((fault == 1) ? r : 0.0f);
	g.lineHalfWidth = std::max(0.0f, p.lineWidth) * 0.5f;
	g.side = (center.z >= 0.0f) ? 1.0f : -1.0f;
	g.planeZ = g.side * lineZ;
	const float depth = std::fabs(center.z);
	if (r > 0.0f) {
		g.fraction = std::clamp((depth + r - lineZ) / (2.0f * r), 0.0f, 1.0f);
	}
	g.active = p.enabled && plane.valid && r > 0.0f
		&& std::fabs(center.x) < plane.halfWidth + r
		&& center.y < plane.topY + r
		&& depth + r > lineZ - g.lineHalfWidth;
	if (fault == 2) {
		g.side = -g.side;
	}
	return g;
}
