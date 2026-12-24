#include "GoalFrameBand.h"
#include <algorithm>
#include <cmath>

namespace {
	constexpr float kPi = 3.14159265358979f;
	constexpr float kGroundSink = 0.05f;	// 床との継ぎ目の隙間を隠すため、床の下へ埋める量(管の appendGoalPost と同じ)

	// その高さでの、壁の面の内向きのずれ(床→壁・壁→天井のカーブ)。ArenaGeometry.cpp の RampOffsetAtHeight と同じ式。
	float RampOffset(float height, float fieldHeight, float floorR, float ceilR)
	{
		if (floorR > 0.0f && height < floorR) {
			return ArenaFloorRampOffsetAtHeight(height, floorR);
		}
		if (ceilR > 0.0f && height > fieldHeight - ceilR) {
			return ArenaCeilingRampOffsetAtHeight(height - (fieldHeight - ceilR), ceilR);
		}
		return 0.0f;
	}

	// その高さでの壁の面の法線(フィールド側)。s=+1 は +Z のゴール(壁は z=+hd)。
	Vector3 SurfaceNormal(float height, float fieldHeight, float floorR, float ceilR, float s)
	{
		float up = 0.0f;
		if (floorR > 0.0f && height < floorR) {
			const float h = std::max(height, 0.0f);
			up = (floorR - h) / floorR;
		} else if (ceilR > 0.0f && height > fieldHeight - ceilR) {
			up = -std::clamp((height - (fieldHeight - ceilR)) / ceilR, 0.0f, 1.0f);
		}
		const float inward = std::sqrt(std::max(0.0f, 1.0f - up * up));
		return Vector3(0.0f, up, -s * inward);
	}

	// 壁の面(床→壁・壁→天井のカーブを含む)の上の点 (x, y) から lift だけフィールド側へ浮かせた頂点。帯(BuildGoalFrameBand)と
	// 床の線のつなぎ(BuildGoalFloorLine)が同じこの関数で頂点を作るので、同じ (x, y) からはビット単位で同じ位置になる(2026-12-07に帯の中から切り出した。式は同じ)。
	ArenaVertex MakeSurfaceVertex(const GoalFrameBandParams& p, float wallZ, float s, float lift, float x, float y, const Color& color)
	{
		ArenaVertex v{};
		const float z = wallZ - s * RampOffset(std::max(y, 0.0f), p.fieldHeight, p.floorRampRadius, p.ceilingRampRadius) - s * lift;
		v.position = Vector3(x, y, z);
		v.normal = SurfaceNormal(y, p.fieldHeight, p.floorRampRadius, p.ceilingRampRadius, s);
		v.color = color;
		return v;
	}

	struct PathPoint {
		float x, y;		// 開口部のふちの点(壁の面の中の座標)
		float nx, ny;	// 開口部の外側への向き(壁の面の中)
	};

	// 開口部(下は開いている、上の2つの角が半径 r の角丸の長方形)からの符号つき距離。外側が正。
	float OpeningDistance(float x, float y, float x1, float y1, float r)
	{
		const float qx = std::fabs(x) - x1 + r;
		const float qy = y - y1 + r;
		const float ox = std::max(qx, 0.0f);
		const float oy = std::max(qy, 0.0f);
		return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
	}

	// 開口部のふちの線(管の中心線と同じ点の並び)を作る。帯(BuildGoalFrameBand)と、ポストに当たったかの判定(MeasureGoalFrameRim)が
	// 同じ線を使うための共通の関数(2026-12-01に BuildGoalFrameBand から切り出した。点の並び・値は切り出す前と同じ)。
	// 戻り値: 線を作れたか(開口部の寸法が0以下なら false)。outR=使った上の角の半径、outX1/outY1=開口部の半幅・上端。
	bool BuildRimPath(const GoalFrameBandParams& p, std::vector<PathPoint>& path, float& outR, float& outX1, float& outY1)
	{
		path.clear();
		if (p.goalHalfWidth <= 0.0f || p.goalTopY <= 0.0f) {
			return false;
		}
		// 上の角の半径: ArenaGeometry.cpp の goalMouthCornerRadius / fullR / topR と、appendGoalPost の r と同じ式。
		const float hw = p.goalHalfWidth;
		const bool arcEnabled = p.goalHeight > p.floorRampRadius && p.goalHeight < p.fieldHeight - p.ceilingRampRadius;
		const float limit = std::min(hw * 0.95f, p.goalHeight * 0.5f);
		const float mouthR = arcEnabled ? std::clamp(p.goalTunnelRadius, 0.0f, limit) : 0.0f;
		const float fullR = std::clamp(p.goalTunnelRadius, 0.0f, limit);
		const float topR = std::min(mouthR, fullR);
		const float x1 = hw;
		const float y1 = p.goalTopY;
		const float r = std::min(topR, std::min(x1, y1));
		const int segs = std::max(1, p.goalTunnelSegments);
		outR = r;
		outX1 = x1;
		outY1 = y1;

		const float curveTop = std::min(p.floorRampRadius, y1 - r);
		path.push_back({ -x1, -kGroundSink, -1.0f, 0.0f });
		for (int i = 1; i <= segs; ++i) {
			path.push_back({ -x1, curveTop * static_cast<float>(i) / segs, -1.0f, 0.0f });
		}
		if (curveTop < y1 - r - 1e-4f) {
			path.push_back({ -x1, y1 - r, -1.0f, 0.0f });
		}
		for (int i = 1; i <= segs; ++i) {
			const float rad = (180.0f - 90.0f * static_cast<float>(i) / segs) * kPi / 180.0f;
			path.push_back({ -x1 + r + r * std::cos(rad), (y1 - r) + r * std::sin(rad), std::cos(rad), std::sin(rad) });
		}
		path.push_back({ x1 - r, y1, 0.0f, 1.0f });
		for (int i = 1; i <= segs; ++i) {
			const float rad = (90.0f - 90.0f * static_cast<float>(i) / segs) * kPi / 180.0f;
			path.push_back({ x1 - r + r * std::cos(rad), (y1 - r) + r * std::sin(rad), std::cos(rad), std::sin(rad) });
		}
		if (curveTop < y1 - r - 1e-4f) {
			path.push_back({ x1, y1 - r, 1.0f, 0.0f });
		}
		for (int i = segs - 1; i >= 0; --i) {
			path.push_back({ x1, curveTop * static_cast<float>(i) / segs, 1.0f, 0.0f });
		}
		path.push_back({ x1, -kGroundSink, 1.0f, 0.0f });
		return true;
	}
}

void BuildGoalFrameBand(const GoalFrameBandParams& p, std::vector<ArenaVertex>& vertices, std::vector<uint32_t>& indices,
	GoalFrameBandStats* stats, GoalFrameBandFault fault)
{
	vertices.clear();
	indices.clear();
	GoalFrameBandStats st;
	if (p.goalHalfWidth <= 0.0f || p.goalTopY <= 0.0f || p.width <= 0.0f) {
		if (stats) *stats = st;
		return;
	}

	// 開口部のふちの線(管の中心線と同じ点の並び。BuildRimPath)。
	std::vector<PathPoint> path;
	float r = 0.0f, x1 = 0.0f, y1 = 0.0f;
	BuildRimPath(p, path, r, x1, y1);
	st.cornerRadius = r;
	st.pathPoints = static_cast<int>(path.size());

	const float width = (fault == GoalFrameBandFault::Width) ? p.width * 1.5f : p.width;
	const float shift = (fault == GoalFrameBandFault::Inside) ? -p.width * 0.5f : 0.0f;
	const float lift = (fault == GoalFrameBandFault::Lift) ? p.lift + 0.3f : p.lift;

	// 三角形を1つ足す(ArenaGeometry の emitTriangle と同じ規則: 面の向きが頂点の法線と同じになるよう巻き方を直す。面積0は捨てる)。
	auto emit = [&](const ArenaVertex& a, const ArenaVertex& b, const ArenaVertex& c) {
		const Vector3 geomNormal = (b.position - a.position).Cross(c.position - a.position);
		if (geomNormal.LengthSquared() < 1e-10f) {
			return;
		}
		const Vector3 avgNormal = a.normal + b.normal + c.normal;
		const uint32_t base = static_cast<uint32_t>(vertices.size());
		vertices.push_back(a);
		if (geomNormal.Dot(avgNormal) < 0.0f) {
			vertices.push_back(c);
			vertices.push_back(b);
		} else {
			vertices.push_back(b);
			vertices.push_back(c);
		}
		indices.push_back(base);
		indices.push_back(base + 1);
		indices.push_back(base + 2);
		st.triangles++;
	};

	auto appendBand = [&](float wallZ, float s, const Color& color) {
		auto makeVertex = [&](float x, float y) {
			return MakeSurfaceVertex(p, wallZ, s, lift, x, y, color);
		};
		std::vector<ArenaVertex> inner, outer;
		inner.reserve(path.size());
		outer.reserve(path.size());
		for (const PathPoint& q : path) {
			const float ix = q.x + q.nx * shift, iy = q.y + q.ny * shift;
			inner.push_back(makeVertex(ix, iy));
			outer.push_back(makeVertex(ix + q.nx * width, iy + q.ny * width));
		}
		for (size_t i = 0; i + 1 < path.size(); ++i) {
			emit(inner[i], outer[i], outer[i + 1]);
			emit(inner[i], outer[i + 1], inner[i + 1]);
		}
		// 検査(帯を作った式とは別の、開口部の距離関数と壁の面の式で測る)。
		auto check = [&](const ArenaVertex& v, bool isOuter) {
			const float d = OpeningDistance(v.position.x, v.position.y, x1, y1, r);
			if (d < -1e-3f) st.insideOpening++;
			if (isOuter) st.outerWidthError = std::max(st.outerWidthError, std::fabs(d - p.width));
			else st.innerEdgeError = std::max(st.innerEdgeError, std::fabs(d));
			const float expectZ = wallZ - s * RampOffset(std::max(v.position.y, 0.0f), p.fieldHeight, p.floorRampRadius, p.ceilingRampRadius) - s * p.lift;
			st.surfaceError = std::max(st.surfaceError, std::fabs(v.position.z - expectZ));
		};
		for (const ArenaVertex& v : inner) check(v, false);
		for (const ArenaVertex& v : outer) check(v, true);
	};

	const float hd = p.fieldDepth * 0.5f;
	appendBand(hd, 1.0f, p.colorAway);		// 敵陣(+Z)
	appendBand(-hd, -1.0f, p.colorHome);	// 自陣(-Z)
	st.vertices = static_cast<int>(vertices.size());
	if (stats) *stats = st;
}

void BuildGoalFloorLine(const GoalFrameBandParams& p, float floorLift, std::vector<ArenaVertex>& vertices, std::vector<uint32_t>& indices,
	GoalFloorLineStats* stats, GoalFloorLineFault fault)
{
	vertices.clear();
	indices.clear();
	GoalFloorLineStats st;
	std::vector<PathPoint> path;
	float r = 0.0f, x1 = 0.0f, y1 = 0.0f;
	if (p.width <= 0.0f || !BuildRimPath(p, path, r, x1, y1) || path.size() < 3) {
		if (stats) *stats = st;
		return;
	}
	// 帯と同じ値で作る(帯の BuildGoalFrameBand の width / shift / lift と同じ。shift は帯の fault 用で、通常は 0)。
	const float width = p.width;
	const float shift = 0.0f;
	const float lift = p.lift;
	const float y0 = (fault == GoalFloorLineFault::Lift) ? floorLift + 0.3f : floorLift;
	const float gap = (fault == GoalFloorLineFault::Gap) ? 0.1f : 0.0f;
	const Vector3 up(0.0f, 1.0f, 0.0f);

	// 三角形を1つ足す(帯の emit と同じ規則: 面の向きが頂点の法線と同じになるよう巻き方を直す。面積0は捨てる)。
	auto emit = [&](const ArenaVertex& a, const ArenaVertex& b, const ArenaVertex& c) {
		const Vector3 geomNormal = (b.position - a.position).Cross(c.position - a.position);
		if (geomNormal.LengthSquared() < 1e-10f) {
			return;
		}
		const Vector3 avgNormal = a.normal + b.normal + c.normal;
		const uint32_t base = static_cast<uint32_t>(vertices.size());
		vertices.push_back(a);
		if (geomNormal.Dot(avgNormal) < 0.0f) {
			vertices.push_back(c);
			vertices.push_back(b);
		} else {
			vertices.push_back(b);
			vertices.push_back(c);
		}
		indices.push_back(base);
		indices.push_back(base + 1);
		indices.push_back(base + 2);
		st.triangles++;
	};
	auto quad = [&](const ArenaVertex& a, const ArenaVertex& b, const ArenaVertex& c, const ArenaVertex& d) {
		emit(a, b, c);
		emit(a, c, d);
	};

	auto appendLine = [&](float wallZ, float s, const Color& color) {
		auto floorVertex = [&](float x, float z) {
			ArenaVertex v{};
			v.position = Vector3(x, y0, z);
			v.normal = up;
			v.color = color;
			return v;
		};
		// 左右の帯の足元(ふちの線の最初と最後の点)と、その次の点(床→壁のカーブの最初の点)。x と y は帯と同じ式。
		struct Side { float ix, iy, ox, oy; };
		auto sideAt = [&](const PathPoint& q) {
			const float ix = q.x + q.nx * shift, iy = q.y + q.ny * shift;
			return Side{ ix, iy, ix + q.nx * width, iy + q.ny * width };
		};
		// 「次の点」は、足元から内側へたどって最初に床より上(y>0)にある点(床→壁のカーブの最初の点)。
		// ふちの線は左右で点の並びが非対称(右の辺だけ y=0 の点がある。BuildRimPath)なので、添字ではなく高さで探す。
		size_t iL = 1;
		while (iL + 1 < path.size() && path[iL].y <= 1e-6f) ++iL;
		size_t iR = path.size() - 2;
		while (iR > 0 && path[iR].y <= 1e-6f) --iR;
		const Side footL = sideAt(path.front()), footR = sideAt(path.back());
		const Side nextL = sideAt(path[iL]), nextR = sideAt(path[iR]);
		// 奥側の縁の z = 帯の足元の頂点の z(同じ関数で作る)。fault=floorgap はフィールド側へ 0.1m ずらしてすき間を作る。
		const float footZ = MakeSurfaceVertex(p, wallZ, s, lift, footL.ix, footL.iy, color).position.z;
		const float backZ = footZ - s * gap;
		const float frontZ = backZ - s * width;

		// 床の線(直角の角。左の角・真ん中・右の角の3枚に分け、角の頂点をつなぎの下の端と同じ位置にする)。
		const float xs[4] = { footL.ox, footL.ix, footR.ix, footR.ox };
		const size_t stripStart = vertices.size();
		for (int i = 0; i < 3; ++i) {
			quad(floorVertex(xs[i], frontZ), floorVertex(xs[i + 1], frontZ), floorVertex(xs[i + 1], backZ), floorVertex(xs[i], backZ));
		}
		const size_t stripEnd = vertices.size();
		for (float x : xs) st.footCorners.push_back(Vector3(x, y0, backZ));

		// つなぎ(J1): 床の線の角 → 帯の線の次の点。上の端は帯の頂点と同じ関数・同じ (x, y)。fault=floorgap では作らない。
		if (fault != GoalFloorLineFault::Gap) {
			auto joint = [&](const Side& foot, const Side& next) {
				const ArenaVertex topI = MakeSurfaceVertex(p, wallZ, s, lift, next.ix, next.iy, color);
				const ArenaVertex topO = MakeSurfaceVertex(p, wallZ, s, lift, next.ox, next.oy, color);
				quad(floorVertex(foot.ix, backZ), floorVertex(foot.ox, backZ), topO, topI);
				st.jointTops.push_back(topI.position);
				st.jointTops.push_back(topO.position);
				// つなぎの線分が床→壁のカーブ(円弧)の下へ潜らないか(帯を作った式とは別の、カーブの高さの式で測る)。
				const float R = p.floorRampRadius;
				for (int k = 0; k <= 100; ++k) {
					const float t = static_cast<float>(k) / 100.0f;
					const float z = backZ + (topI.position.z - backZ) * t;
					const float y = y0 + (topI.position.y - y0) * t;
					const float inward = s * (wallZ - z);	// 壁からフィールド側への距離
					float rampY = 0.0f;
					if (R > 0.0f && inward < R) {
						const float a = R - std::max(inward, 0.0f);
						rampY = R - std::sqrt(std::max(0.0f, R * R - a * a));
					}
					st.jointClearance = std::min(st.jointClearance, y - rampY);
				}
			};
			joint(footL, nextL);
			joint(footR, nextR);
		}

		// 検査(床の線の部分だけ): 高さ、手前と奥の縁の距離、左右の端、帯の足元より奥へ出ていないか。
		float zMin = 1e9f, zMax = -1e9f, xAbsMax = 0.0f;
		for (size_t i = stripStart; i < stripEnd; ++i) {
			const Vector3& q = vertices[i].position;
			st.liftError = std::max(st.liftError, std::fabs(q.y - floorLift));
			zMin = std::min(zMin, q.z);
			zMax = std::max(zMax, q.z);
			xAbsMax = std::max(xAbsMax, std::fabs(q.x));
			if (s * q.z > s * footZ + 1e-5f) st.intoOpening++;
		}
		st.widthError = std::max(st.widthError, std::fabs((zMax - zMin) - p.width));
		st.extentError = std::max(st.extentError, std::fabs(xAbsMax - (x1 + p.width)));
	};

	const float hd = p.fieldDepth * 0.5f;
	appendLine(hd, 1.0f, p.colorAway);		// 敵陣(+Z)
	appendLine(-hd, -1.0f, p.colorHome);	// 自陣(-Z)
	st.vertices = static_cast<int>(vertices.size());
	if (stats) *stats = st;
}

GoalFrameRimHit MeasureGoalFrameRim(const GoalFrameBandParams& p, const Vector3& point)
{
	GoalFrameRimHit out;
	std::vector<PathPoint> path;
	float r = 0.0f, x1 = 0.0f, y1 = 0.0f;
	if (!BuildRimPath(p, path, r, x1, y1) || path.size() < 2) {
		return out;
	}
	// 点に近い側のゴールだけを測る(z<0 は自陣 -Z、それ以外は敵陣 +Z)。
	const float hd = p.fieldDepth * 0.5f;
	const int goal = (point.z < 0.0f) ? 0 : 1;
	const float s = (goal == 0) ? -1.0f : 1.0f;
	const float wallZ = s * hd;
	// ふちの線の点を、その高さでの壁の面(床→壁・壁→天井のカーブを含む)の上に置く(帯と違い、lift で浮かせない=物理のメッシュのふち)。
	auto rimPoint = [&](const PathPoint& q) {
		const float z = wallZ - s * RampOffset(std::max(q.y, 0.0f), p.fieldHeight, p.floorRampRadius, p.ceilingRampRadius);
		return Vector3(q.x, q.y, z);
	};
	Vector3 a = rimPoint(path[0]);
	for (size_t i = 0; i + 1 < path.size(); ++i) {
		const Vector3 b = rimPoint(path[i + 1]);
		const Vector3 ab = b - a;
		const float lenSq = ab.LengthSquared();
		float t = 0.0f;
		if (lenSq > 1e-10f) {
			t = std::clamp((point - a).Dot(ab) / lenSq, 0.0f, 1.0f);
		}
		const Vector3 c = a + ab * t;
		const float d = (point - c).Length();
		if (d < out.distance) {
			out.distance = d;
			out.closest = c;
		}
		a = b;
	}
	out.goal = goal;
	// 部位は、いちばん近いふちの点の位置で決める(上の辺の直線部分=クロスバー、上の角の円弧=上の角、それ以外=縦の辺)。
	const float eps = 1e-3f;
	if (out.closest.y >= y1 - eps && std::fabs(out.closest.x) <= x1 - r + eps) {
		out.part = 2;
	} else if (out.closest.y > y1 - r + eps) {
		out.part = 1;
	} else {
		out.part = 0;
	}
	return out;
}
