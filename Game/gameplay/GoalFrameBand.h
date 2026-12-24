#pragma once
//==============================================================================
// GoalFrameBand.h(2026-12-01)
//
//   ゴールの開口部のふちに沿った「色の帯」(見た目だけ)の頂点を作る、GPU を使わない純粋な関数。
//   立体のゴールポスト(ArenaGeometry.cpp の appendGoalPost が作る管)の代わりに、Arena::DrawGoalPosts が
//   GoalPostStyle=1 のときに描く。物理(GenerateArenaGeometry の頂点)・管の頂点には一切触れない
//   (appendGoalPost と GenerateArenaGeometry は変えず、開口部のふちの線をここで同じ式で組み立てる)。
//
//   [形]
//     開口部のふちの線(左の辺の下端 → 床→壁のカーブに沿って上へ → 左上の角の円弧 → 上の辺 → 右上の角の円弧 → 右の辺を下へ)を、
//     管の中心線と同じ点の並びで作る(角の半径・カーブの分割数・床へ埋める量 0.05m も同じ)。
//     帯はふちの線を内側の辺とし、開口部の外側へ(壁の面の中で)幅 width だけ広げた平らな帯。開口部の内側(ネットの中)には描かない。
//     帯の各点の奥行き(z)は、その高さでの壁の面(床→壁・壁→天井のカーブを含む)からフィールド側へ lift だけ手前。
//     三角形の向きは ArenaGeometry と同じ規則(法線=フィールド側)で、管と同じシェーダー・同じ巻き方の決まりで描ける。
//   [色] 自陣(-Z)=colorHome、敵陣(+Z)=colorAway(管と同じ調整項目の色を Arena が渡す)。
//==============================================================================
#include <vector>
#include <cstdint>
#include "ArenaGeometry.h"

struct GoalFrameBandParams {
	float fieldHeight = 20.0f;
	float fieldDepth = 102.0f;
	float floorRampRadius = 2.56f;
	float ceilingRampRadius = 2.0f;
	float goalHalfWidth = 8.93f;
	float goalHeight = 6.4275f;		// 要求の高さ(角の半径の制限に使う。ArenaGeometry と同じ式)
	float goalTopY = 6.4275f;		// 実際の開口部の上端(Arena::GetEffectiveGoalHeight)
	float goalTunnelRadius = 2.1f;	// 上の角の半径のもと(ArenaGeometry と同じ式で制限する)
	int goalTunnelSegments = 6;		// 角の円弧と、床→壁のカーブの区間の分割数(管と同じ)
	float width = 0.35f;			// 帯の幅[m](開口部のふちから外側へ)
	float lift = 0.03f;				// 壁の面からフィールド側へ浮かせる量[m](床のカーブとの継ぎ目のちらつき対策)
	Color colorHome = Color(0.15f, 0.55f, 1.0f, 1.0f);
	Color colorAway = Color(1.0f, 0.45f, 0.05f, 1.0f);
};

// 検査用の情報(RPC GET_GOAL_FRAME)。帯を作るのと同じ式とは別の、開口部の距離関数で測る。
struct GoalFrameBandStats {
	int vertices = 0;
	int triangles = 0;
	int pathPoints = 0;					// 1つのゴールのふちの線の点の数
	float cornerRadius = 0.0f;			// 使った上の角の半径
	float innerEdgeError = 0.0f;		// 内側の辺の点の、開口部のふちからの距離の最大(0のはず)
	float outerWidthError = 0.0f;		// 外側の辺の点の、ふちからの距離と width の差の最大(0のはず。床の下に埋めた点は除く)
	int insideOpening = 0;				// 開口部の内側(ネットの中)に入っている点の数(0のはず)
	float surfaceError = 0.0f;			// 点の奥行きと「壁の面 - lift」の差の最大(0のはず)
};

// わざと形を間違える(テストが FAIL を出せることの確認用。RPC SET_GOAL_FRAME fault=)。
enum class GoalFrameBandFault { None = 0, Width, Inside, Lift };

void BuildGoalFrameBand(const GoalFrameBandParams& p, std::vector<ArenaVertex>& vertices, std::vector<uint32_t>& indices,
	GoalFrameBandStats* stats = nullptr, GoalFrameBandFault fault = GoalFrameBandFault::None);

// ゴールの前の床の線(2026-12-07。見た目だけ)。左右の帯の足元どうしを、平らな床の上の線でつないで、開口部を囲む閉じた枠にする。
//   [形] (+Z のゴール。-Z は z の符号が逆)
//     床の線: x = -(半幅+幅) 〜 +(半幅+幅)、奥側の縁 = 帯の足元の頂点と同じ z(壁 − 床のカーブのずれ − BandLift。BandLift を変えると一緒に動く)、
//             手前の縁 = 奥側の縁から幅(BandWidth)だけフィールド側、高さ = floorLift(床から浮かせる量)。角は直角。
//     つなぎ(J1): 床の線の角(奥側の縁の、帯の内側・外側の x)から、帯の線の次の点(床→壁のカーブの最初の点)まで、左右に1枚ずつの四角形。
//             上の端の頂点は帯と同じ BuildRimPath・同じ頂点の式で作るので、帯の頂点とビット単位で同じ位置になる。
//             帯の最初の線分(床の下に埋めた足元から登る区間)は、つなぎの下に隠れる(同じ色・同じシェーダーなので見分けられない)。帯の頂点は変えない。
//   [色] 帯と同じ(自陣 = colorHome、敵陣 = colorAway)。
struct GoalFloorLineStats {
	int vertices = 0;
	int triangles = 0;
	float liftError = 0.0f;			// 床の線の頂点の高さと floorLift の差の最大(0のはず)
	float widthError = 0.0f;		// 手前の縁と奥側の縁の距離と BandWidth の差の最大(0のはず)
	float extentError = 0.0f;		// 左右の端の x と(半幅+幅)の差の最大(0のはず)
	int intoOpening = 0;			// 床の線の頂点のうち、帯の足元より奥(ゴール側)にあるもの(0のはず。つなぎの頂点は数えない)
	float jointClearance = 1e9f;	// つなぎの線分の、床→壁のカーブ(円弧)からの高さの最小(正のはず。カーブの下に潜らない)
	// 帯と突き合わせる点(Arena が帯の頂点とビット単位で比べる)。
	std::vector<Vector3> footCorners;	// 床の線の奥側の縁の角(帯の内側・外側の x)。x・z が帯の足元の頂点と同じのはず
	std::vector<Vector3> jointTops;		// つなぎの上の端。帯の頂点のどれかと位置がビット単位で同じのはず
};

// わざと形を間違える(テストが FAIL を出せることの確認用。RPC SET_GOAL_FRAME fault=floorgap|floorlift)。
enum class GoalFloorLineFault { None = 0, Gap, Lift };

void BuildGoalFloorLine(const GoalFrameBandParams& p, float floorLift, std::vector<ArenaVertex>& vertices, std::vector<uint32_t>& indices,
	GoalFloorLineStats* stats = nullptr, GoalFloorLineFault fault = GoalFloorLineFault::None);

// 点から、開口部のふちの線(帯を作るのと同じ線。壁の面の上に置き、lift で浮かせない=物理のメッシュのふち)までの3次元の距離(2026-12-01)。
// ボール・車の接触点が「ゴールの枠(ポスト・上の角・クロスバー)」の近くかを決めるのに使う(gameplay/GoalPostHit)。
// 帯の上(壁の面)に当たった点はふちから帯の幅の方向の距離、トンネルの内側の手前に当たった点はふちから奥への距離、ふちの折れ目に当たった点はほぼ0になる。
// 点に近い側のゴール(z<0 は自陣)だけを測る。width / lift / 色は使わない。
struct GoalFrameRimHit {
	float distance = 1e9f;	// ふちの線までの距離[m]
	int goal = -1;			// 0=自陣(-Z)、1=敵陣(+Z)。線を作れなければ -1
	int part = -1;			// いちばん近いふちの部位: 0=縦の辺(床のカーブの所を含む)、1=上の角の円弧、2=クロスバー(上の辺の直線)
	Vector3 closest{};		// ふちの線の上の、いちばん近い点
};
GoalFrameRimHit MeasureGoalFrameRim(const GoalFrameBandParams& p, const Vector3& point);
