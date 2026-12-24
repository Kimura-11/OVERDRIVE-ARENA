#include "ArenaGeometry.h"
#include <cmath>
#include <array>
#include <algorithm>

namespace {
	// XZ平面上の2D点(内部計算専用。Vector3をそのまま使うとY成分の扱いが紛らわしいため、
	// このファイル内だけ小さな専用の型を用意している)
	struct Pt2 {
		float x = 0.0f;
		float z = 0.0f;
	};

	Pt2 operator-(const Pt2& a, const Pt2& b) { return Pt2{ a.x - b.x, a.z - b.z }; }
	Pt2 operator+(const Pt2& a, const Pt2& b) { return Pt2{ a.x + b.x, a.z + b.z }; }
	Pt2 operator*(const Pt2& a, float s) { return Pt2{ a.x * s, a.z * s }; }

	Pt2 Normalize2(const Pt2& v) {
		const float len = std::sqrt(v.x * v.x + v.z * v.z);
		if (len < 1e-6f) return Pt2{ 0.0f, 0.0f };
		return Pt2{ v.x / len, v.z / len };
	}

	// 8角形(直線の壁4面+斜めコーナー4面)の頂点を生成する。
	// 頂点順はA→B→C→...→H→A(時計回り。Arena::Init()側のゴール壁の色分けとも
	// 対応するよう、辺インデックス2=+Z壁、6=-Z壁になるよう並べている)
	std::array<Pt2, 8> BuildOctagon(float halfWidth, float halfDepth, float bevel) {
		return {
			Pt2{ -halfWidth, -halfDepth + bevel },	// A
			Pt2{ -halfWidth,  halfDepth - bevel },	// B
			Pt2{ -halfWidth + bevel,  halfDepth },	// C (辺2の始点: +Z壁)
			Pt2{  halfWidth - bevel,  halfDepth },	// D
			Pt2{  halfWidth,  halfDepth - bevel },	// E
			Pt2{  halfWidth, -halfDepth + bevel },	// F
			Pt2{  halfWidth - bevel, -halfDepth },	// G (辺6の始点: -Z壁)
			Pt2{ -halfWidth + bevel, -halfDepth },	// H
		};
	}

	// 各辺(corners[i]→corners[(i+1)%8])の「外向き単位法線」を求める。
	// 巻き順(時計回り/反時計回り)を仮定せず、多角形の重心から見て外側を向く方を
	// 自動的に選ぶ(内積の符号で判定)ので、頂点順の取り違えに対して頑健。
	std::array<Pt2, 8> ComputeEdgeOutwardNormals(const std::array<Pt2, 8>& corners) {
		Pt2 centroid{ 0.0f, 0.0f };
		for (const auto& c : corners) centroid = centroid + c;
		centroid = centroid * (1.0f / 8.0f);

		std::array<Pt2, 8> normals{};
		for (int i = 0; i < 8; ++i) {
			const Pt2& p0 = corners[i];
			const Pt2& p1 = corners[(i + 1) % 8];
			const Pt2 dir = Normalize2(p1 - p0);
			Pt2 normal{ -dir.z, dir.x };	// directを90度回転(向きは次の行で補正)
			const Pt2 mid = (p0 + p1) * 0.5f;
			const Pt2 toMid = mid - centroid;
			if (normal.x * toMid.x + normal.z * toMid.z < 0.0f) {
				normal = normal * -1.0f;
			}
			normals[i] = normal;
		}
		return normals;
	}

	// baseCornersの8角形を、各辺の法線方向にoffsetだけ内側へオフセットした
	// 新しい8角形を求める(各辺を平行移動し、隣り合う辺同士の交点を新頂点とする、
	// 一般的な凸多角形のインセット計算)。offset=0なら元の頂点をそのまま返す。
	std::array<Pt2, 8> InsetOctagon(const std::array<Pt2, 8>& baseCorners, const std::array<Pt2, 8>& edgeNormals, float offset) {
		std::array<Pt2, 8> linePoint{};
		std::array<Pt2, 8> lineDir{};
		for (int i = 0; i < 8; ++i) {
			const Pt2& p0 = baseCorners[i];
			const Pt2& p1 = baseCorners[(i + 1) % 8];
			lineDir[i] = Normalize2(p1 - p0);
			linePoint[i] = p0 - edgeNormals[i] * offset;
		}

		std::array<Pt2, 8> result{};
		for (int j = 0; j < 8; ++j) {
			const int prev = (j + 7) % 8;
			// line(prev): linePoint[prev] + t*lineDir[prev]
			// line(j)   : linePoint[j]    + s*lineDir[j]
			const Pt2& p1 = linePoint[prev];
			const Pt2& d1 = lineDir[prev];
			const Pt2& p2 = linePoint[j];
			const Pt2& d2 = lineDir[j];
			const float denom = d1.x * d2.z - d1.z * d2.x;
			if (std::fabs(denom) < 1e-8f) {
				// 隣り合う2辺が平行(このアリーナ形状では起こらない想定)。
				// 保険としてlinePoint[j]をそのまま使う。
				result[j] = p2;
				continue;
			}
			const float t = ((p2.x - p1.x) * d2.z - (p2.z - p1.z) * d2.x) / denom;
			result[j] = p1 + d1 * t;
		}
		return result;
	}

	// ---- 床→壁・壁→天井のランプ曲線(円弧) ----
	//
	// NOTE(2026-10-21確定): ランプ断面は円弧(曲率が区間全体で一定、半径=FloorRampRadius/CeilingRampRadius)。
	// 以前は、平らな床から円弧へ曲率が一瞬で切り替わる継ぎ目の求心加速度(R=2.5m・13m/sで約67.6m/s^2)が
	// 「カーブ入口で止まっては動く」症状の原因とされ、両端の曲率が0の「曲率イーズ版」(接線角
	// φ(u)=(π/2)*smootherstep(u)、曲率ピークは円の約1.73倍)にしていた。しかしその後、車の制御(先読み回頭・
	// 吸着・FF)が変わり、計測(docs/experiments/curve_lag/README.md)では、イーズ版の曲率ピークがブースト
	// (22m/s)での速度の回しすぎ→車輪が浮く→壁へ衝突の原因で、円弧にするとブーストの床カーブの衝突が
	// 10/10→0/10になり、カーブ入口の「止まっては動く」も再発しなかった。実機での乗り比べでも床→壁は円弧で
	// 違和感が無かったため、円弧に戻した(イーズ版・中間案は削除済み)。
	//
	// 実装: 円弧の閉じた式。床ランプは壁面からの内向きオフセット offset = R*(1-sinφ)、高さ height = R*(1-cosφ)、
	// 法線 (sinφ, cosφ)(φ=0が床面、φ=π/2が壁面)。天井ランプは offset = R*(1-cosφ)、
	// height = (fieldHeight-R) + R*sinφ、法線 (cosφ, -sinφ)(φ=0が壁面、φ=π/2が天井面)。階層は角度φを
	// 均等に分割して生成する(以前の数値積分テーブルは、イーズ版のために必要だった。円弧では不要)。
	//
	// 高さ→オフセットの共通関数(FloorRampOffsetAtHeight/CeilingRampOffsetAtHeight)は、BuildRampProfile本体の
	// 床・天井ランプに加え、RampOffsetAtHeight(ゴールトンネル側のnearZAtが参照)や、ゴール下部アーチの
	// 階層挿入からも共通で参照する——3箇所が別々の式を使うと、以前直した「壁とゴールトンネルの継ぎ目が
	// 食い違う」不具合(段差不具合)が同じ理由で再発するため。
	constexpr float kArenaPi = 3.14159265358979323846f;
	constexpr float kArenaHalfPi = kArenaPi * 0.5f;

	// 床-壁ランプを、任意の高さ(0..floorR)について直接評価する版(円弧: height=R(1-cosφ) → offset=R(1-sinφ)
	// =R-sqrt(h(2R-h)))。
	float FloorRampOffsetAtHeight(float height, float floorR) {
		if (floorR <= 0.0f) return 0.0f;
		const float h = std::clamp(height, 0.0f, floorR);
		return floorR - std::sqrt(std::max(0.0f, h * (2.0f * floorR - h)));
	}

	// 壁-天井ランプの同じ考え方の版(heightAboveWallTopは「壁-天井ランプ開始点からの相対高さ」、0..ceilR。
	// 円弧: height=R*sinφ → offset=R(1-cosφ)=R-sqrt(R^2-height^2))。
	float CeilingRampOffsetAtHeight(float heightAboveWallTop, float ceilR) {
		if (ceilR <= 0.0f) return 0.0f;
		const float t = std::clamp(heightAboveWallTop, 0.0f, ceilR);
		return ceilR - std::sqrt(std::max(0.0f, ceilR * ceilR - t * t));
	}

	// 床/天井ランプ(四分円弧)1点分のデータ
	struct ProfilePoint {
		float offset = 0.0f;		// 壁面からの内向きオフセット(0=壁面上)
		float height = 0.0f;		// Y座標
		float normalOffsetComp = 0.0f;	// 法線の「内向きオフセット」成分
		float normalHeightComp = 0.0f;	// 法線の「高さ(Y)」成分
	};

	// 床(Y=0)から天井(Y=fieldHeight)まで、床-壁の四分円弧+壁-天井の四分円弧を
	// つないだ縦断プロファイルを生成する(このプロファイルを8角形の全周へ
	// スイープしたものが、最終的なアリーナのカーブ形状になる)。
	//
	// NOTE(追加): goalHeightが0より大きく、かつ床ランプの終端(height=floorR)と
	// 天井ランプの始端(height=fieldHeight-ceilR)に挟まれた平らな壁の区間に収まる
	// 場合、その区間のちょうどgoalHeightの高さに1点だけ余分な階層を挿入する
	// (GenerateArenaGeometry側のゴール開口部の高さスナップ処理が、この区間では
	// 誤差なくgoalHeightちょうどで切れるようにするため。詳細はArenaGeometry.hの
	// コメント参照)。goalHeight<=0(ゴール無し)の場合は何も挿入しない。この区間は
	// 元々どこで切っても幾何学的に同じ平らな壁面なので、他の辺(ゴールが無い辺)への
	// 影響は無害(単に三角形が1段分余分に増えるだけ)。
	// NOTE(追加): goalMouthTopArcRadius/goalMouthArcSegmentsは、ゴール開口部の「上部」
	// 2角だけをアーチ状に丸めるための追加階層(問題1: 開口部の端が角ばったまま、への対応)。
	// goalHeightちょうどの1点だけでは、床ランプ終端(floorR)〜goalHeightの間が完全に平らな
	// 1枚の壁面のままで、壁の穴あけ(GenerateArenaGeometry側のisGoalEdge)が四分円弧に沿って
	// X方向を狭める余地(=階層の解像度)が無かった。goalHeightの手前goalMouthTopArcRadius分
	// の区間にgoalMouthArcSegments個の階層を追加で挿入することで、その解像度を確保する。
	// ゴールが無い辺(isGoalEdge以外の6辺)にとっては、既存のgoalHeightスナップ点と同様、
	// 平らな壁面の途中に階層が増えるだけで無害(見た目にも当たり判定にも変化はない)。
	// goalMouthTopArcRadius<=0の場合は何も挿入しない(既定で無効化できる安全弁)。
	//
	// NOTE(修正・ゴール柱付近すり抜け不具合対応): 以前はこの追加階層の高さをarcStart〜
	// goalHeightの間で単純に線形補間していた(t=i/Nに対しheight=arcStart+(goalHeight-
	// arcStart)*t)。しかし実際にゴール開口部の縁を作るappendGoalBox側(buildRoundedRectLoop
	// の角の円弧)は、高さではなく「角度」を線形に分割している(deg=90*i/N、height=中心Y+
	// 半径*sin(deg))——sinにより高さ方向には均等ではない分布になる。両者は区間の両端点
	// (arcStart, goalHeight)でこそ一致するものの、中間の階層の高さがまったく別の分布に
	// なっており、独立に生成された2つの曲面(壁側とゴール側)が同じ円弧を別々の折れ線で
	// 近似する形になっていた。実機で「壁のカーブ部分とゴールの境目を通過できない(左右・
	// バックは動くが前進だけ塞がれる)」という報告があり、ヘッドレス環境で該当座標の実
	// メッシュを直接ダンプして調べたところ、この2つの折れ線の間にくさび状の隙間(車体が
	// 入り込むと抜け出せないポケット)ができていることが判明した。修正として、壁側も
	// appendGoalBoxの角の円弧とまったく同じ「角度線形」の式で高さをサンプリングするように
	// 変更し、両者が同じ点で厳密に一致するようにした(下部アーチについても同様、下記参照)。
	// 併せて、半径引数には(呼び出し側で)fullRクランプ済みの値を渡すよう変更している——
	// 以前は生のGoalTunnelRadius/FloorRampRadiusをそのまま渡しており、既定値
	// (GoalTunnelRadius=2.1 < FloorRampRadius=2.5)では下部アーチの半径自体が
	// appendGoalBox側(fullRクランプ済み)と2.5 vs 2.1で食い違っていた——分割方法の違い
	// よりさらに大きなズレの原因だった。
	std::vector<ProfilePoint> BuildRampProfile(float fieldHeight, float floorR, float ceilR, int floorSegs, int ceilSegs, float goalHeight, float goalMouthTopArcRadius, float goalMouthBottomArcRadius, int goalMouthArcSegments) {
		std::vector<ProfilePoint> points;
		points.reserve(floorSegs + ceilSegs + goalMouthArcSegments * 2 + 3);

		constexpr float kPi = 3.14159265358979323846f;
		constexpr float kHalfPi = kPi * 0.5f;

		// 床ランプ: i=0(床面)→i=floorSegs(壁面)。円弧(角度均等、上のNOTE参照)。
		for (int i = 0; i <= floorSegs; ++i) {
			const float phi = kArenaHalfPi * (static_cast<float>(i) / static_cast<float>(floorSegs));
			ProfilePoint pt{};
			if (i == 0) {
				pt.offset = floorR;
				pt.height = 0.0f;
			} else if (i == floorSegs) {	// 端点は式の丸め誤差(cos(π/2)≠0)を避けて厳密な値にする
				pt.offset = 0.0f;
				pt.height = floorR;
			} else {
				pt.offset = floorR * (1.0f - std::sin(phi));
				pt.height = floorR * (1.0f - std::cos(phi));
			}
			pt.normalOffsetComp = std::sin(phi);
			pt.normalHeightComp = std::cos(phi);
			points.push_back(pt);
		}

		// NOTE(追加・ゴール柱付近すり抜け不具合対応): ゴール開口部の「下部」2角
		// (床に接する側)のアーチ区間(高さ0〜goalMouthBottomArcRadius)にも、上部と
		// 同じ「角度線形」の式で中間階層を追加する。この区間はもともと床ランプ(floorR
		// 基準・角度線形)の分割がすでに存在する範囲と重なるが、その分割はfloorR基準
		// であり、ここで挿入するgoalMouthBottomArcRadius基準の分割とは一般に一致しない。
		// 壁面としてのオフセット(=実際の壁面位置)はあくまでfloorR基準のランプの式で
		// 評価し、高さだけをgoalMouthBottomArcRadius基準の円弧(appendGoalBox側の下部
		// コーナー円弧とまったく同じ式)に合わせる。goalHalfWidthAt側は高さだけを見て
		// 連続的に評価するため、この高さがappendGoalBox側と厳密に一致してさえいれば、
		// 壁面自体の形状(floorRampRadiusのカーブ)は変えずに済む。挿入した点は末尾で
		// height昇順にソートし直すため、既存の床ランプ点と範囲が重なっていても正しい
		// 順序に整列される。
		//
		// 壁面としてのオフセットは、床ランプ本体と同じ円弧の式(FloorRampOffsetAtHeight)で評価する。
		// 別の式を使うと、床ランプ本体とここで挿入する点とで別の曲線を参照することになり、以前直した
		// 「カーブに段差ができる」不具合と同じ種類のズレが再発してしまう。
		if (goalMouthBottomArcRadius > 0.0f) {
			for (int i = 1; i <= goalMouthArcSegments; ++i) {
				const float t = static_cast<float>(i) / static_cast<float>(goalMouthArcSegments);
				const float deg = -kHalfPi + kHalfPi * t;
				const float h = goalMouthBottomArcRadius + goalMouthBottomArcRadius * std::sin(deg);
				// 高さhでの円弧の法線: cosφ = 1 - h/floorR、sinφ = sqrt(1 - cos^2φ)(floorR<=0ならφ=0)
				const float cosPhi = (floorR > 0.0f) ? (1.0f - std::clamp(h, 0.0f, floorR) / floorR) : 1.0f;
				ProfilePoint pt{};
				pt.height = h;
				pt.offset = FloorRampOffsetAtHeight(h, floorR);
				pt.normalOffsetComp = std::sqrt(std::max(0.0f, 1.0f - cosPhi * cosPhi));
				pt.normalHeightComp = cosPhi;
				points.push_back(pt);
			}
		}

		if (goalHeight > floorR && goalHeight < fieldHeight - ceilR) {
			// NOTE(追加): 上のBuildRampProfileコメント参照。goalHeightちょうどの点の「手前」に、
			// アーチの解像度を確保するための中間階層を先に挿入する。
			const float arcStart = goalHeight - goalMouthTopArcRadius;
			if (goalMouthTopArcRadius > 0.0f) {
				for (int i = 0; i < goalMouthArcSegments; ++i) {
					const float t = static_cast<float>(i) / static_cast<float>(goalMouthArcSegments);
					const float deg = kHalfPi * t;
					ProfilePoint pt{};
					pt.offset = 0.0f;
					pt.height = arcStart + goalMouthTopArcRadius * std::sin(deg);
					pt.normalOffsetComp = 1.0f;
					pt.normalHeightComp = 0.0f;
					points.push_back(pt);
				}
			}
			ProfilePoint pt{};
			pt.offset = 0.0f;
			pt.height = goalHeight;
			pt.normalOffsetComp = 1.0f;	// 床ランプ終端/天井ランプ始端と同じ、平らな壁面の法線
			pt.normalHeightComp = 0.0f;
			points.push_back(pt);
		}

		// 天井ランプ: j=0(壁面)→j=ceilSegs(天井面)。円弧(角度均等)。床ランプと違い、壁面(接線は垂直)
		// から天井面(接線は水平)へ向かうので、接線・法線ともx/yの役割が床ランプ側と入れ替わる
		// (tangent=(sinφ,cosφ)、normal=(cosφ,-sinφ))。
		for (int j = 0; j <= ceilSegs; ++j) {
			const float phi = kArenaHalfPi * (static_cast<float>(j) / static_cast<float>(ceilSegs));
			ProfilePoint pt{};
			if (j == 0) {
				pt.offset = 0.0f;
				pt.height = fieldHeight - ceilR;
			} else if (j == ceilSegs) {	// 端点は式の丸め誤差(cos(π/2)≠0)を避けて厳密な値にする
				pt.offset = ceilR;
				pt.height = fieldHeight;
			} else {
				pt.offset = ceilR * (1.0f - std::cos(phi));
				pt.height = (fieldHeight - ceilR) + ceilR * std::sin(phi);
			}
			pt.normalOffsetComp = std::cos(phi);
			pt.normalHeightComp = -std::sin(phi);
			points.push_back(pt);
		}

		// NOTE(追加・ゴール柱付近すり抜け不具合対応): 上で挿入した下部アーチの点は、
		// 既存の床ランプ点と高さの範囲が重なる(どちらも0〜floorR付近)ため、単純に
		// push_backしただけでは高さ昇順になっていない。以降の処理(insetPerLevel、
		// 壁パネル生成)はプロファイルが高さ昇順に並んでいることを前提にしているため、
		// ここで高さ昇順に安定ソートし直す。
		std::stable_sort(points.begin(), points.end(), [](const ProfilePoint& a, const ProfilePoint& b) {
			return a.height < b.height;
		});

		return points;
	}

	Vector3 ToWorld(const Pt2& xz, float y) {
		return Vector3(xz.x, y, xz.z);
	}

	// BuildRampProfileと同じ円弧ランプ(床-壁・壁-天井)の式を、離散的なprofile点からではなく、
	// 任意の高さについて直接評価する版。ゴールネット空洞の内壁フィレット(appendGoalBox参照)で、
	// アリーナ本体のランプ(floorRampSegments等で分割された階層)とは無関係な、専用の(通常より小さい)
	// 半径・任意の高さでオフセットを求める必要があるために用意した。
	//
	// FloorRampOffsetAtHeight/CeilingRampOffsetAtHeight(BuildRampProfile本体と同じ式を使う共通関数)を
	// 呼ぶだけにしている。この関数はappendGoalBox側のnearZAt(ゴールネット全体の手前側の縁の位置)が
	// 高さ全域で常に呼んでおり、BuildRampProfile側と別の式(以前は誤った線形近似、その後イーズ曲線)を
	// 使うと、以前直した「壁のカーブにゴールの縁だけ段差ができる」不具合と同じ種類のズレが再発する。
	float RampOffsetAtHeight(float height, float topHeight, float floorR, float ceilR) {
		if (floorR > 0.0f && height < floorR) {
			return FloorRampOffsetAtHeight(height, floorR);
		}
		if (ceilR > 0.0f && height > topHeight - ceilR) {
			return CeilingRampOffsetAtHeight(height - (topHeight - ceilR), ceilR);
		}
		return 0.0f;
	}
}

ArenaGeometry GenerateArenaGeometry(
	float fieldWidth, float fieldHeight, float fieldDepth,
	float cornerBevel, float floorRampRadius, float ceilingRampRadius,
	int floorRampSegments, int ceilingRampSegments,
	float goalHalfWidth, float goalHeight, float goalDepth,
	float goalTunnelRadius, int goalTunnelSegments,
	float goalPostTubeRadius, int goalPostTubeSegments, float goalPostForwardOffset,
	const Color& goalPostColorHome, const Color& goalPostColorAway)
{
	ArenaGeometry geometry;

	const float hw = fieldWidth * 0.5f;
	const float hd = fieldDepth * 0.5f;

	const std::array<Pt2, 8> baseCorners = BuildOctagon(hw, hd, cornerBevel);
	const std::array<Pt2, 8> edgeNormals = ComputeEdgeOutwardNormals(baseCorners);

	// NOTE(追加): ゴール開口部の「上部」2角だけをアーチ状に丸めるための半径(問題1対応、
	// BuildRampProfile/appendGoalBox両方のコメント参照)。壁側の穴あけ(isGoalEdge)と
	// ゴールネット側(appendGoalBox)の両方が、この同じ値・同じ条件式を参照することで、
	// 手前(depth=0)の断面が厳密に一致し続けるようにしている(過去の「浮いて見える」
	// バグの再発防止という既存の設計方針を維持するため)。goalHeightがランプの曲面区間
	// (floorRampRadius未満、またはfieldHeight-ceilingRampRadius以上)に収まる場合は、
	// 平らな壁面の前提が崩れるため無効化し、以前と同じ(角ばった)挙動にフォールバックする。
	const bool goalMouthArcEnabled = goalHalfWidth > 0.0f && goalHeight > floorRampRadius && goalHeight < fieldHeight - ceilingRampRadius;
	const float goalMouthCornerRadius = goalMouthArcEnabled
		? std::clamp(goalTunnelRadius, 0.0f, std::min(goalHalfWidth * 0.95f, goalHeight * 0.5f))
		: 0.0f;
	const int goalMouthCornerSegments = goalTunnelSegments;

	// NOTE(追加・ゴール下端対応): ゴール開口部の「下部」2角(床に接する側)を、
	// アリーナ本体の床→壁カーブ(FloorRampRadius)の延長として丸めるための半径。
	// ユーザーからの明確な指定により、上部(goalMouthCornerRadius、GoalTunnelRadius基準)
	// とは意図的に基準を変えている——下部は「本物の床-壁カーブがゴールの手前で
	// 途切れず、そのままゴールの中まで続いて見える」ことが目的なので、GoalTunnelRadius
	// ではなくFloorRampRadiusそのものを使う。goalHalfWidthに対して大きすぎる場合、
	// および上部アーチ(goalMouthCornerRadius)と高さ方向で重なってしまう場合の
	// 安全なクランプを、上のgoalMouthCornerRadiusと同じ考え方で適用する。
	const float goalMouthBottomCornerRadius = goalMouthArcEnabled
		? std::clamp(floorRampRadius, 0.0f, std::min(goalHalfWidth * 0.95f, std::min(goalHeight - goalMouthCornerRadius, goalHeight * 0.5f)))
		: 0.0f;

	// NOTE(移動・ゴール柱付近すり抜け不具合対応): 以前はfullR/bottomRをBuildRampProfile
	// 呼び出しの後(goalTopY確定後)で計算していたが、BuildRampProfile自体に「上部・下部
	// アーチの高さサンプリングをappendGoalBox側(buildRoundedRectLoop)とまったく同じ角度
	// 線形の式に合わせる」変更(下記BuildRampProfile呼び出し、および同関数のコメント参照)
	// を加えたことで、fullRでクランプ済みの半径(topR/bottomR)をBuildRampProfile呼び出し
	// 自体に渡す必要が生じたため、ここへ引き上げた。fullRの計算にはgoalTopY(profileを
	// 舐めて求める値)の代わりにgoalHeightを直接使うよう変更しているが、
	// goalMouthArcEnabled==trueの場合、BuildRampProfileは必ずheight==goalHeightちょうど
	// の点を挿入する(下記の条件分岐参照)ためgoalTopYは常にgoalHeightと厳密に一致し、
	// 結果は変わらない(goalMouthArcEnabled==falseの場合はgoalMouthCornerRadius/
	// goalMouthBottomCornerRadiusが既に0なので、fullRの値自体が下記の計算に影響しない)。
	// goalHalfWidth<=0の場合はゴール自体が存在しない(goalHalfWidth*0.95fが0以下になり
	// 得る)ため、std::clampのlo>hiによる未定義動作を避けて0.0fにフォールバックする。
	const float fullR = (goalHalfWidth > 0.0f)
		? std::clamp(goalTunnelRadius, 0.0f, std::min(goalHalfWidth * 0.95f, goalHeight * 0.5f))
		: 0.0f;
	// NOTE(追加・床キャップ整合対応): goalHalfWidthAt/appendGoalBox(topRadiusAtDepth/
	// bottomRadiusAtDepth/mouthArcStart/mouthArcBottomEnd)が共通で必要とする、fullRで
	// クランプ済みの上部・下部コーナー半径。二重計算・値のズレの再発を防ぐためここへ
	// 1箇所にまとめた。
	const float topR = std::min(goalMouthCornerRadius, fullR);
	const float bottomR = std::min(goalMouthBottomCornerRadius, fullR);

	// NOTE(修正・ゴール柱付近すり抜け不具合対応): 上部・下部アーチとも、壁側の
	// プロファイルにfullRクランプ済みの半径(topR/bottomR)で、appendGoalBox側の
	// buildRoundedRectLoopとまったく同じ「角度線形」サンプリングの中間階層を追加する
	// ようBuildRampProfile自体を変更した(詳細はBuildRampProfile直前のNOTE参照)。
	// 以前は下部アーチについて中間階層を追加しておらず、既存の床ランプ(FloorRampRadius
	// 基準・角度線形)の分割をそのまま流用していたが、これは半径も分割の基準も
	// goalMouthBottomCornerRadius/appendGoalBox側の下部コーナー円弧とは別物であり、
	// 実機で「壁のカーブ部分とゴールの境目を通過できない」報告のあった、両者の間に
	// 車が嵌まり込む隙間ができる不具合の原因だった。
	const std::vector<ProfilePoint> profile = BuildRampProfile(fieldHeight, floorRampRadius, ceilingRampRadius, floorRampSegments, ceilingRampSegments, goalHalfWidth > 0.0f ? goalHeight : -1.0f, topR, bottomR, goalMouthCornerSegments);

	// NOTE(追加・ゴール下端対応バグ修正): ゴール開口部の実際の上端(goalTopY)。
	// goalHalfWidth<=0(ゴールなし)の場合はArenaGeometry.hに記載の既存仕様通り
	// geometry.goalTopYを0のままにしたいので、その代入自体は従来通り下の
	// if(goalHalfWidth > 0.0f)ブロック内で行う。
	float goalTopY = profile.back().height;
	if (goalHalfWidth > 0.0f) {
		for (const auto& p : profile) {
			if (p.height >= goalHeight) {
				goalTopY = p.height;
				break;
			}
		}
	}

	// NOTE(追加): 壁の穴あけ(isGoalEdge、下記)が使う、高さ依存の開口部半幅。
	// goalMouthCornerRadiusの区間(goalHeightの直下)だけ、appendGoalBoxの
	// buildRoundedRectLoopが描く上部コーナーの四分円弧とまったく同じ式でX方向を
	// 狭める——中心(goalHalfWidth-r, goalHeight-r)、半径rの円の右半分の式そのもの。
	// それ以外の高さでは従来通り一定のgoalHalfWidthを返す(既存の見た目・当たり判定を
	// 変えない)。
	// NOTE(追加・ゴール下端対応): 同じ考え方で、goalMouthBottomCornerRadiusの区間
	// (床の直上、高さ0〜goalMouthBottomCornerRadius)でも、appendGoalBoxの
	// buildRoundedRectLoopが描く下部コーナーの四分円弧(中心(goalHalfWidth-r, r)、
	// 半径rの円)と同じ式でX方向を狭める。この対応をしないと、appendGoalBox側の
	// 断面(bottomRadiusAtDepth)だけが丸まり、壁側の穴は従来通り矩形のまま
	// (X=goalHalfWidthで直角に切られたまま)になってしまい、両者の間に隙間
	// (床付近で壁にもゴールにも属さない三角形の欠け)ができる——過去に直した
	// 「ゴール正面の床が欠けている」不具合と同じ種類の不整合。
	// NOTE(修正・床キャップ整合対応): 円弧の半径には上でGenerateArenaGeometryの外側
	// スコープに引き上げたfullRクランプ済みのtopR/bottomRをそのまま使う(appendGoalBox側
	// のtopRadiusAtDepth/bottomRadiusAtDepthと同じ値——二重計算・値のズレの再発防止)。
	auto goalHalfWidthAt = [&](float height) {
		float halfWidth = goalHalfWidth;
		if (topR > 0.0f) {
			// 円の中心はgoalHeightからtopRぶん下。ただし床ランプの終端(floorRampRadius)
			// より下まで弧を伸ばすと床ランプ区間と衝突するため、実際に弧として評価する
			// 高さの下限はfloorRampRadiusでクランプする(下のBuildRampProfile呼び出し側の
			// arcStartと同じクランプ——弧そのものの半径・中心は変えず、評価する範囲だけを
			// 安全側に狭める)。
			const float circleCenterY = goalHeight - topR;
			const float arcStart = std::max(floorRampRadius, circleCenterY);
			if (height > arcStart) {
				const float dy = std::min(height, goalHeight) - circleCenterY; // 0..topR
				const float inside = topR * topR - dy * dy;
				halfWidth = std::min(halfWidth, (goalHalfWidth - topR) + std::sqrt(std::max(0.0f, inside)));
			}
		}
		// NOTE(修正・床キャップ整合対応): 以前はここでbottomRをローカルに再計算していたが、
		// 上でGenerateArenaGeometryの外側スコープに引き上げたbottomRをそのまま使うように
		// 変更した(値は変わらない。床キャップ生成でも同じ値を参照する必要ができたための
		// 引き上げ——二重計算・値のズレの再発防止)。
		if (bottomR > 0.0f && height < bottomR) {
			// 円の中心は床(高さ0)からbottomRぶん上。上のアーチと上下対称の式
			// (dyの向きだけが逆)。
			const float dy = bottomR - std::max(height, 0.0f); // 0..bottomR
			const float inside = bottomR * bottomR - dy * dy;
			halfWidth = std::min(halfWidth, (goalHalfWidth - bottomR) + std::sqrt(std::max(0.0f, inside)));
		}
		return halfWidth;
	};

	std::vector<std::array<Pt2, 8>> insetPerLevel;
	insetPerLevel.reserve(profile.size());
	for (const auto& p : profile) {
		insetPerLevel.push_back(InsetOctagon(baseCorners, edgeNormals, p.offset));
	}

	// 色分け: 辺2(+Z壁, C-D)は敵陣ゴール側=オレンジ、辺6(-Z壁, G-H)は自陣ゴール側=青
	// (ゴールポストと同じチームカラー。値はポストの色の0.8倍で、元の赤/青の最大チャンネル0.8に合わせた)、
	// それ以外は通常の壁グレー。床/天井は別途キャップ生成時に指定する。
	const Color colorWallDefault(0.6f, 0.6f, 0.65f, 1.0f);
	const Color colorWallHome(0.12f, 0.44f, 0.80f, 1.0f);
	const Color colorWallAway(0.80f, 0.36f, 0.04f, 1.0f);
	const Color colorFloor(0.15f, 0.55f, 0.2f, 1.0f);
	const Color colorCeiling(0.5f, 0.7f, 0.9f, 0.3f);

	// 三角形を1つ追加する。三角形が実際に向くべき法線(interior向き)と
	// 幾何学的なcross積の向きを突き合わせ、逆向きならa,b,cの巻き順を
	// 入れ替えてから登録する(このプロジェクトの描画パイプラインは
	// FrontCounterClockwise=FALSE、つまりcross(b-a,c-a)が向く方向が
	// カメラから見える表面になるため)。
	auto emitTriangle = [&geometry](const ArenaVertex& a, const ArenaVertex& b, const ArenaVertex& c) {
		const Vector3 e1 = b.position - a.position;
		const Vector3 e2 = c.position - a.position;
		Vector3 geomNormal = e1.Cross(e2);
		// NOTE(修正): ゴールネットのトンネル/ドーム生成(手前の半径0の矩形や、奥のドーム先端で
		// 断面が1点に収縮する部分)では、面積がほぼゼロの縮退三角形が意図的に大量に発生する
		// (レンダリング上は無害だったため、以前は個別のスキップ処理を各所に散らして放置していた)。
		// この頂点データはそのまま物理コライダー(btBvhTriangleMeshShape)にもなるが、Bulletは
		// 三角形の法線を cross→normalize で計算するため、面積ゼロの三角形(cross積がゼロベクトル)
		// に接触するとゼロ除算でNaNが法線・接触インパルスに混入し、車がその領域に触れた際の
		// 物理シミュレーション破綻(位置・速度がNaNになり、最終的にクラッシュする)につながって
		// いた。生成箇所ごとに個別対応するのではなく、三角形生成の唯一の経路であるここで
		// 一律にスキップすることで、レンダリング・物理コライダー双方から縮退三角形を根本的に
		// 排除する。
		if (geomNormal.LengthSquared() < 1e-10f) {
			return;
		}
		const Vector3 avgNormal = a.normal + b.normal + c.normal;
		const uint32_t base = static_cast<uint32_t>(geometry.vertices.size());
		if (geomNormal.Dot(avgNormal) < 0.0f) {
			geometry.vertices.push_back(a);
			geometry.vertices.push_back(c);
			geometry.vertices.push_back(b);
		} else {
			geometry.vertices.push_back(a);
			geometry.vertices.push_back(b);
			geometry.vertices.push_back(c);
		}
		geometry.indices.push_back(base);
		geometry.indices.push_back(base + 1);
		geometry.indices.push_back(base + 2);
	};

	// --- 8辺 x 縦断プロファイルのスイープ(床-壁-天井のカーブ+平らな壁面) ---
	for (int edge = 0; edge < 8; ++edge) {
		const int next = (edge + 1) % 8;
		const Vector3 outwardNormal3D(edgeNormals[edge].x, 0.0f, edgeNormals[edge].z);

		Color wallColor = colorWallDefault;
		if (edge == 2) wallColor = colorWallAway;
		else if (edge == 6) wallColor = colorWallHome;

		// NOTE(追加):
		// ゴール開口部について。穴が開くのは辺2(+Z、敵陣)と辺6(-Z、自陣)のみ——この2辺は
		// BuildOctagonが意図的にZ座標を一定にして配置した直線の壁(辺に沿った方向はX成分のみが
		// 変化する)であり、そのおかげで、任意の辺ローカル座標を新たに導出し直すことなく、
		// 「この辺からX方向の矩形の窓を切り出す」という処理が扱いやすくなっている。任意の階層に
		// おいて、InsetOctagonの直線交点による構成上、corners0[edge].zとcorners0[next].zは
		// 必ず等しくなる(両コーナーとも同じ「z = hd - offset」というインセット直線上に乗る)ため、
		// その同じZ座標を持ち、間の任意のXを取る点は、すべてこの辺上の有効な点になる。
		const bool isGoalEdge = (goalHalfWidth > 0.0f) && (edge == 2 || edge == 6);

		for (size_t level = 0; level + 1 < profile.size(); ++level) {
			const ProfilePoint& p0 = profile[level];
			const ProfilePoint& p1 = profile[level + 1];
			const auto& corners0 = insetPerLevel[level];
			const auto& corners1 = insetPerLevel[level + 1];

			// 芝フラグ(ArenaVertex::grass): 床→壁カーブの下の帯(法線Yが0.5超の階層と、その1つ上の階層)。
			// 床パス(法線Yが0.9超。Arena::GlassFloorNormalYの最小値は0.5)に入るピクセルを含む三角形は、
			// 3頂点ともフラグが1になる。見た目専用で、位置・法線・色・インデックスには触れない。
			auto grassAtLevel = [&](size_t lv) {
				const bool low = profile[lv].normalHeightComp > 0.5f;
				const bool lowBelow = (lv > 0) && (profile[lv - 1].normalHeightComp > 0.5f);
				return (low || lowBelow) ? 1.0f : 0.0f;
			};

			auto makeVertex = [&](const Pt2& xz, const ProfilePoint& p, size_t lv) {
				ArenaVertex v{};
				v.position = ToWorld(xz, p.height);
				Vector3 n = outwardNormal3D * -p.normalOffsetComp + Vector3(0.0f, 1.0f, 0.0f) * p.normalHeightComp;
				n.Normalize();
				v.normal = n;
				v.color = wallColor;
				v.grass = grassAtLevel(lv);
				return v;
			};

			// NOTE(追加):
			// ある階層ペアが穴あき処理の対象になるのは、その「下側」の高さがまだgoalHeight未満の
			// 場合——つまり、開口部の実際の上端は、要求されたちょうどの高さでクリップされるのではなく、
			// goalHeight以上となる最も近いランプ/壁の階層境界にスナップされる。FloorRampSegmentsで
			// カーブを細かく分割している限り、これは高々1階層分の余分な高さにしかならない
			// (軽微な、意図的な簡略化。詳細はArenaGeometry.h参照)。
			if (isGoalEdge && p0.height < goalHeight) {
				// Edges 2/6 run in opposite X directions (edge 2: low-X to high-X; edge 6:
				// high-X to low-X, per BuildOctagon's vertex order) -- figure out which hole
				// boundary is on the corners0[edge] side vs. the corners0[next] side so the two
				// remaining (non-hole) spans stay correctly ordered either way.
				const bool increasingX = corners0[edge].x < corners0[next].x;

				// NOTE(修正): CornerBevel/FloorRampRadiusを極端に大きくすると、この階層での
				// インセット後の辺の実際の幅が、要求されたgoalHalfWidth*2より狭くなることが
				// ある(ImGuiの調整可能範囲内で到達しうる)。その場合に-goalHalfWidth/
				// +goalHalfWidthをそのまま使うと、実際の辺の外側に飛び出した点になり、
				// near/far側の三角形が反転して隣接するコーナー面取りパネルへ食い込む
				// 不具合があった。この階層(level0・level1それぞれ)で実際に使える範囲へ
				// 個別にクランプすることで、そのような極端な組み合わせでも安全側に倒す
				// (見た目上は、その階層だけ開口部が少し狭くなる程度で済む)。
				// NOTE(修正): 定数のgoalHalfWidthではなく、上のgoalHalfWidthAt()を使う
				// ように変更(問題1対応)。goalMouthCornerRadiusの区間内(goalHeightの直下)
				// だけ、高さに応じて開口部の半幅が四分円弧に沿って狭まり、appendGoalBox側の
				// 丸めた手前断面(depth=0でも上部だけ半径を持つ)とちょうど一致する。
				// NOTE(修正・ゴール下端対応): 上記に続けて、goalHalfWidthAt()はgoalMouth
				// BottomCornerRadiusの区間(床の直上)でも同様にX方向を狭めるようになった
				// (床→壁カーブの延長をゴールの中まで見せるため)。そのためこの2つの区間
				// (床直上・goalHeight直下)以外では従来通り定数のgoalHalfWidthのままだが、
				// 床付近は「影響なし」ではなくなっている——appendGoalBox側のbottomRadiusAt
				// Depthが手前(depth=0)でgoalMouthBottomCornerRadiusから始まるのと厳密に
				// 一致させるための意図的な変更。
				const float halfWidth0 = goalHalfWidthAt(p0.height);
				const float halfWidth1 = goalHalfWidthAt(p1.height);
				const float lo0 = std::min(corners0[edge].x, corners0[next].x);
				const float hi0 = std::max(corners0[edge].x, corners0[next].x);
				const float lo1 = std::min(corners1[edge].x, corners1[next].x);
				const float hi1 = std::max(corners1[edge].x, corners1[next].x);
				const float clampedLeftX0 = std::clamp(-halfWidth0, lo0, 0.0f);
				const float clampedRightX0 = std::clamp(halfWidth0, 0.0f, hi0);
				const float clampedLeftX1 = std::clamp(-halfWidth1, lo1, 0.0f);
				const float clampedRightX1 = std::clamp(halfWidth1, 0.0f, hi1);

				const Pt2 goalLeft0{ clampedLeftX0, corners0[edge].z };
				const Pt2 goalRight0{ clampedRightX0, corners0[edge].z };
				const Pt2 goalLeft1{ clampedLeftX1, corners1[edge].z };
				const Pt2 goalRight1{ clampedRightX1, corners1[edge].z };
				const Pt2& near0 = increasingX ? goalLeft0 : goalRight0;
				const Pt2& near1 = increasingX ? goalLeft1 : goalRight1;
				const Pt2& far0 = increasingX ? goalRight0 : goalLeft0;
				const Pt2& far1 = increasingX ? goalRight1 : goalLeft1;

				// corners0[edge]..near (span outside the hole, on the edge-start side)
				{
					const ArenaVertex v00 = makeVertex(corners0[edge], p0, level);
					const ArenaVertex v01 = makeVertex(near0, p0, level);
					const ArenaVertex v10 = makeVertex(corners1[edge], p1, level + 1);
					const ArenaVertex v11 = makeVertex(near1, p1, level + 1);
					emitTriangle(v00, v01, v11);
					emitTriangle(v00, v11, v10);
				}
				// far..corners0[next] (span outside the hole, on the edge-end side)
				{
					const ArenaVertex v00 = makeVertex(far0, p0, level);
					const ArenaVertex v01 = makeVertex(corners0[next], p0, level);
					const ArenaVertex v10 = makeVertex(far1, p1, level + 1);
					const ArenaVertex v11 = makeVertex(corners1[next], p1, level + 1);
					emitTriangle(v00, v01, v11);
					emitTriangle(v00, v11, v10);
				}
				// near..far (the hole itself) intentionally skipped.
				continue;
			}

			const ArenaVertex v00 = makeVertex(corners0[edge], p0, level);
			const ArenaVertex v01 = makeVertex(corners0[next], p0, level);
			const ArenaVertex v10 = makeVertex(corners1[edge], p1, level + 1);
			const ArenaVertex v11 = makeVertex(corners1[next], p1, level + 1);

			emitTriangle(v00, v01, v11);
			emitTriangle(v00, v11, v10);
		}
	}

	// --- 床キャップ(プロファイル最初の階層=床面。8角形の内側を扇状に三角形分割) ---
	// NOTE(追加・ゴール下端対応・検討結果): appendGoalBoxのbottomRadiusAtDepthに
	// goalMouthBottomCornerRadius(FloorRampRadius基準)を導入した際、「床キャップは
	// ゴールの存在を知らないまま、ゴール幅の範囲でも常にX=goalHalfWidthの位置まで
	// 平らに広がっている」という食い違いが起きないか検討した。結論(当時): 変更不要。
	// 理由(当時)——床キャップは下のinsetPerLevel.front()を8角形全周でそのまま扇状に
	// 三角形分割しているだけで、そもそもゴール幅(goalHalfWidth)にもgoalMouthBottom-
	// CornerRadiusにも一切依存せず、フィールド全幅(floorRampRadiusぶん壁からインセット
	// した範囲)を無条件にカバーする1枚のポリゴンである。ゴール開口部の幅はこの全幅より
	// 大幅に狭い(GoalHalfWidth=8.93 vs 床キャップの実効半幅≈38.5)ため、床の「欠け」は
	// 発生しない、という判断だった。
	// NOTE(修正・結論の撤回、のち再撤回): 上の判断は、当時bottomRadiusAtDepth(0)が
	// 常に0(直角)だった時点のものであり、その後goalMouthBottomCornerRadius
	// (fullRクランプ済み、既定値では2.1)を導入して手前(depth=0)の下部コーナーが
	// 0ではない半径から始まるように変更した結果、古くなっていた——と判断し、一時期
	// このブロックにbuildGoalPostArcCapという追加処理(床キャップのゴール辺だけ、
	// 柱の付け根をappendGoalBox側の下部コーナー弧に合わせて丸める)を実装していた。
	// しかしこれは以下の2点で誤りだったため、完全に削除して元のシンプルな扇形分割に
	// 戻した:
	// 1. 実際に切り分け実験(buildGoalPostArcCapの分岐を強制的に無効化してヘッドレス
	//    検証)を行った結果、「goal mouth FLOOR-LEVEL(height=0)境界一致チェック」
	//    「floor-cap post-arc vs. goal-tunnel near-ring一致チェック」は、
	//    buildGoalPostArcCapの有無に関わらずどちらも0件不一致だった。つまり壁側の穴
	//    あけ(isGoalEdge/goalHalfWidthAt)とゴールトンネル側(appendGoalBox)は、
	//    その2つを整合させた前回の修正(goalHalfWidthAt/bottomRadiusAtDepthが同じ
	//    fullRクランプ済み半径bottomRを参照するようにした対応)だけで既に厳密に一致
	//    しており、床キャップ側の追加対応は幾何学的には不要だった(appendGoalBox側の
	//    トンネル近接リングはZ≧nearZAt(y)側=ネット方向にしか面を持たない1次元境界線
	//    であり、床キャップの三角形はZ≦nearZAt(y)側=フィールド内側にしか面を持たない
	//    ため、両者が重なる面積はそもそもゼロだった)。柱の付け根の段差(車が引っかかる
	//    不具合)は、buildGoalPostArcCapを追加する前の、goalHalfWidthAt/fullR統一
	//    修正だけの時点で既に解消されていた可能性が高い。
	// 2. buildGoalPostArcCapの実装自体にも問題があった——柱の弧の頂点を、床全体で
	//    共有される遠いhub頂点(floorCorners[0]、辺の反対側のコーナーまで数十単位
	//    離れている)に直接つないで三角形化していたため、本来「柱のごく近くだけ」に
	//    閉じ込めたかった高さ(Y)・法線の変化が、hubまでの長い距離全体で線形補間
	//    されてしまい、緑の地面にゴール開口部を起点とした扇状(放射状)の明暗の筋・
	//    地面が盛り上がって見える回帰を引き起こした。
	// 対応: buildGoalPostArcCapおよびそれを使う分岐を削除し、床キャップは元の
	// (goalHalfWidth/goalMouthBottomCornerRadiusに一切依存しない)単純な扇形分割
	// だけに戻した。壁側の穴あけ(isGoalEdge/goalHalfWidthAt)・ゴールトンネル
	// (appendGoalBox)側は今回一切変更していない。
	{
		const auto& floorCorners = insetPerLevel.front();
		const float floorY = profile.front().height;
		ArenaVertex hub{};
		hub.position = ToWorld(floorCorners[0], floorY);
		hub.normal = Vector3(0.0f, 1.0f, 0.0f);
		hub.color = colorFloor;
		hub.grass = 1.0f;
		for (int i = 1; i + 1 < 8; ++i) {
			ArenaVertex vi{};
			vi.position = ToWorld(floorCorners[i], floorY);
			vi.normal = Vector3(0.0f, 1.0f, 0.0f);
			vi.color = colorFloor;
			vi.grass = 1.0f;
			ArenaVertex vi1{};
			vi1.position = ToWorld(floorCorners[i + 1], floorY);
			vi1.normal = Vector3(0.0f, 1.0f, 0.0f);
			vi1.color = colorFloor;
			vi1.grass = 1.0f;
			emitTriangle(hub, vi, vi1);
		}
	}

	// --- 天井キャップ(プロファイル最後の階層=天井面) ---
	{
		const auto& ceilCorners = insetPerLevel.back();
		const float ceilY = profile.back().height;
		ArenaVertex hub{};
		hub.position = ToWorld(ceilCorners[0], ceilY);
		hub.normal = Vector3(0.0f, -1.0f, 0.0f);
		hub.color = colorCeiling;
		for (int i = 1; i + 1 < 8; ++i) {
			ArenaVertex vi{};
			vi.position = ToWorld(ceilCorners[i], ceilY);
			vi.normal = Vector3(0.0f, -1.0f, 0.0f);
			vi.color = colorCeiling;
			ArenaVertex vi1{};
			vi1.position = ToWorld(ceilCorners[i + 1], ceilY);
			vi1.normal = Vector3(0.0f, -1.0f, 0.0f);
			vi1.color = colorCeiling;
			emitTriangle(hub, vi, vi1);
		}
	}

	// --- ゴールネット(穴の奥に伸びる空洞) ---
	// NOTE(修正):
	// 各ゴール開口部から外側へ伸びる空洞(床/天井/左右の側壁/面取りされた奥の2角/奥壁)。
	// ボールが何もない空間へ抜けてしまうのではなく、行き場を持てるようにするためのもの。
	// 上の壁面スイープで開けた穴は、goalHeight未満の階層範囲を丸ごと取り除いてしまう。
	// これには床→壁の曲面セグメント(高さ0..floorRampRadiusの範囲)も含まれる——さらに
	// 床キャップ自体も、壁面からfloorRampRadiusぶん内側にインセットされている
	// (insetPerLevel[0]から扇状に広がっており、そのoffsetがfloorRampRadiusになっているため)。
	// そのため、ゴール幅の範囲内では、床キャップの縁から壁面までの帯状の領域を覆うものが
	// 何もなくなってしまっていた——ゲーム内では、ゴール正面の床が目に見えて欠けている、
	// という不具合として報告された。この空洞の手前側の縁を、壁面そのものではなく床キャップの
	// 境界(wallZ - extendSign*floorRampRadius)から始めるように修正し、床/天井/側壁すべてが
	// 内側へ延びて床キャップと接続し、この帯状の隙間をふさぐようにした。
	//
	// NOTE(修正): 以前は奥の2つの縦の角が直角のままで、アリーナ本体の面取りされた
	// コーナーと比べて「角張っている」という指摘があった。上から見た断面を単純な矩形
	// ではなく、goalCornerBevelぶん面取りした6角形(手前側=ゴールマウス側は開いたまま)
	// にすることで、アリーナ本体のCornerBevelと同じ見た目の言語に揃えている。
	if (goalHalfWidth > 0.0f) {
		// NOTE(修正・ゴール下端対応バグ修正): 以前はここでgoalTopYをローカルに再計算して
		// いたが、上のfullR計算のために既に関数冒頭でgoalTopYを計算済みなので、二重計算を
		// 避けるためそちらをそのまま使うように変更した(値は変わらない——このifブロック自体
		// goalHalfWidth>0.0fの場合にしか実行されず、冒頭の計算もgoalHalfWidth>0.0fの場合のみ
		// goalHeight基準の値を求めているため)。
		// NOTE(追加): geometry.goalTopYは呼び出し側(Arena::Regenerate())が保持し、
		// ゲームプレイ側のゴール判定に使えるようにする(ArenaGeometry.hのArenaGeometry::
		// goalTopYコメント参照)。
		geometry.goalTopY = goalTopY;

		// wallZ: 穴がある壁面のZ座標(+hdまたは-hd)。extendSign: そこからネットが伸びる向き(+1/-1)。
		//
		// NOTE(修正): 以前は「直方体の角にフィレットを足す」実装だったが、それでも継ぎ目の
		// 曲率が小さく、車が床→側面→天井とループ走行できないという指摘があった。
		// 「角の面取り」ではなく、断面そのものを角丸長方形(半径がgoalTunnelRadiusまで
		// 育つと事実上カプセル状)にして奥行き方向へスイープする、トンネル構造として
		// 根本から作り直した。奥壁もフラットな板ではなく、半球状のドームとして閉じる。
		//
		// 生成の考え方:
		//   1. 断面(X-Y平面、Xは幅方向、Yは高さ方向)を「角丸長方形」として表現する
		//      (buildRoundedRectLoop)。半径0で普通の長方形、半径=高さの半分でカプセルに
		//      連続的に変化する。
		//   2. 手前(ポスト/クロスバー側、depth=0)の断面の4角は、アリーナ本体の壁面
		//      スイープが開けている穴の縁(floorRampRadius/ceilingRampRadiusに沿って
		//      曲がる)と厳密に一致する半径から始める(浮いて見えるバグの再発防止)。
		//      NOTE(修正・問題1対応): 以前は4角とも手前でr=0だったが、本家ロケットリーグの
		//      ゴール開口部は上部だけアーチ状に丸まっている(下部は直角のまま)ため、上部2角は
		//      手前(depth=0)の時点で既にgoalMouthCornerRadiusを持つよう変更した。壁側の
		//      穴あけ(isGoalEdge)も、GenerateArenaGeometry冒頭で計算するgoalHalfWidthAt()
		//      経由で同じ半径・同じ式の四分円弧に沿ってX方向を狭めており、両者は厳密に一致する
		//      (ヘッドレス検証ツールの「goal mouth ARCH region coincidence check」で確認済み)。
		//      NOTE(修正・ゴール下端対応): 続けて、下部2角も手前でr=0(直角)のままだと、
		//      アリーナ本体の実際の床→壁カーブ(FloorRampRadius)がゴールのすぐ手前まで
		//      続いているのに、ゴールの中に入った途端に直角へ戻ってしまい「カーブが
		//      途切れる」ように見える、という指摘があった。上部と同じ考え方で、下部2角も
		//      手前(depth=0)の時点でgoalMouthBottomCornerRadius(GoalTunnelRadiusではなく
		//      FloorRampRadius基準——床-壁カーブそのものの延長として見せるため)を持つよう
		//      変更した。壁側の穴あけも同じgoalHalfWidthAt()経由で下部にも対称な四分円弧を
		//      追加しており、両者は上部と同様に厳密に一致する。
		//      奥へ進む(depthが増える)につれて、上部・下部とも半径をgoalTunnelRadiusまで
		//      滑らかに広げ、トンネル状に変化させる(この奥行き方向のブレンド自体は従来通り)。
		//   3. トンネルの終端から、断面を中心へ向けて縮小させながら奥へ押し出す
		//      (半球ドームの緯線に相当)ことで、奥壁を丸いお椀状に閉じる。
		//   4. 各「輪切り(リング)」は同じ点数・同じ順序を持つので、隣接するリング同士を
		//      単純に三角形で繋ぐだけでチューブ全体(床・側面・天井・奥壁を区別しない、
		//      継ぎ目のない1枚の曲面)が組み上がる。
		//
		// NOTE(追加・診断・問題2「壁とゴールが繋がって見えない」): buildRoundedRectLoopの
		// 4隅は、それぞれgoalTunnelSegments+1個の点を持つ円弧として生成され、隣り合う2つの
		// 円弧の間(角と角の間の直線区間)は単純に2点(片方の円弧の最後の点ともう片方の最初の
		// 点)を結ぶ1本の直線として扱われる。一方、壁面側(isGoalEdge)の穴の縁は、床-壁の
		// カーブ区間(高さ0〜floorRampRadius)をFloorRampSegments分割の実際の円弧として
		// 生成している。つまりdepth=0のこの区間では、壁側は「実際に湾曲した階段状の縁」、
		// ゴール側は「その両端点だけを結んだ直線の弦」になっており、区間の両端点自体は
		// 一致する(浮いてはいない)ものの、両端点の間ではゴール側の面が壁のカーブより
		// わずかに内側を通る形状の食い違いが生じていた(=「壁とゴールが別オブジェクトの
		// ように見える」印象の一因)。クラック(隙間)ではなく、同じ境界に対する分割密度の
		// 違いによる形状のズレ。
		// NOTE(修正・問題2対応): 壁側のFloorRampSegments分割(見た目・車の走行に直結する
		// 既存のカーブ)は一切変更せず、代わりにゴール側(buildRoundedRectLoop)の
		// 左右の直線区間に、壁面と同じ高さの中間点を追加する方向で解決した。具体的には、
		// 下のextraFracsで「下部アーチ終了位置〜上部アーチ開始位置」の区間を、実際のprofile
		// (壁面が使っているのとまったく同じ床-壁カーブの階層)の高さ比率で分割し、
		// buildRoundedRectLoopの左右の直線区間にその比率で中間点を挿入する。奥のリング
		// (depth>0、既に壁面から離れた純粋なトンネル内壁)では同じ比率をそのリング自身の
		// 角の高さ区間に当てはめるだけなので、形状には影響せず単に頂点数が揃う
		// (sweepRingsが隣接リング同士を同じ点数で1対1に繋ぐ実装のため、全リングで
		// 点数を揃える必要がある)。
		// NOTE(修正・ゴール下端対応): 以前は「下部アーチ終了位置」が常に床(高さ0)
		// だったが、goalMouthBottomCornerRadiusの導入で下部にもアーチ区間ができたため、
		// その終了位置(mouthArcBottomEnd)からに変更した(下記extraFracs参照)。
		//
		// NOTE(追加・診断・問題3「ゴール内部が浅く見える」): tunnelEndDepth/blendDepth/
		// domeDepthの配分(下記)を見る限り、断面サイズ(x1=goalHalfWidth, y1=goalTopY)は
		// 奥行き方向で一切変化せず(半径の丸みだけがblendDepthの短い区間で完成し、それ以降は
		// ドームの直前まで完全に同じ太さの直線トンネルが続く)、その後domeDepth区間で急に
		// すぼまってドームに閉じる、という2段階の構成になっている。「奥へ向かって形が
		// しっかり続いている」印象を出すには、直線トンネル区間(tunnelEndDepth-blendDepth
		// の長さ)そのものを長くする(=GoalDepthを増やす、ただし今回はこれを安易にしない
		// よう指示されている)のではなく、直線区間の途中でも断面が(半径ではなく)幅・高さ
		// 方向にごくわずかにテーパーする(奥へ行くほど少しすぼまる)ようにする方が、
		// 単純な奥行き数値の増加よりも「奥行きが感じられる」効果が大きいと考えられる。
		// ただしこれは筆者の推測であり、実際にどちらが「浅く見える」の正体なのか
		// (絶対量なのか、形の変化の乏しさなのか)は、まず今の形状をレンダリングして
		// 参考画像と見比べてから判断すべき(ユーザー指示の通り)。
		auto appendGoalBox = [&](float wallZ, float extendSign, const Color& color) {
			constexpr float kPi = 3.14159265358979323846f;
			const float x1 = goalHalfWidth;
			const float y1 = goalTopY;

			// 手前側(ポスト/クロスバー側)の縁のZ座標。アリーナ本体の壁面スイープが開けている
			// 穴の縁と厳密に一致させる(浮いて見えるバグの再発防止)。
			auto nearZAt = [&](float height) {
				return wallZ - extendSign * RampOffsetAtHeight(height, fieldHeight, floorRampRadius, ceilingRampRadius);
			};

			// NOTE(修正): 以前はこの少し下(ブレンド区間の計算のすぐ手前)で宣言していたが、
			// 直後のextraFracs計算(問題2対応)でも同じ値が必要になったため、ここへ引き上げた。
			// NOTE(修正・ゴール下端シワ不具合対応): さらにその後、goalHalfWidthAt()
			// (壁側の穴あけが使う開口部半幅、GenerateArenaGeometry冒頭)も同じfullRで
			// クランプした値を必要とすることが判明したため、appendGoalBox内のローカル変数
			// ではなく、GenerateArenaGeometryの外側スコープで1箇所だけ計算したものを
			// そのまま参照するように変更した(壁側とゴール側で値がズレて床付近にシワが
			// できる不具合の修正——詳細はgoalHalfWidthAt直前のNOTE参照)。値・意味は
			// 変えていない(トンネルが奥で最終的に到達する丸め半径)。

			// NOTE(追加・問題2対応): 手前(depth=0)の下部直線区間(高さ0〜上部アーチ開始位置)
			// に挿入する中間点の「比率」を、壁面が実際に使っているprofileの床-壁カーブ区間の
			// 高さから求めておく。0(床)〜1(アーチ開始位置)に正規化した比率のリストなので、
			// depth=0以外のリング(まだ下部の丸みがrBottom=0になっていない、より奥のリング)
			// にもそのまま使い回せる——奥のリングでは「壁面のカーブに合わせる」意味はもう
			// 無いが、同じ比率を単純にその時点の角の高さ区間へ当てはめるだけなので、形状を
			// 歪めることなく全リングの頂点数を揃えられる(sweepRingsが隣接リングを同じ点数で
			// 1対1に繋ぐ実装のため)。
			const float mouthArcStart = y1 - topR;
			// NOTE(追加・ゴール下端対応): 下部にもgoalMouthBottomCornerRadius由来の
			// アーチ(手前0の直線区間ではなくなった)が加わったため、中間点を挿入すべき
			// 「まっすぐな区間」の下端も、床(高さ0)ではなくこのmouthArcBottomEndからに
			// 変更した。frac(0..1)の正規化もこの区間(mouthArcBottomEnd〜mouthArcStart)
			// 基準に直しており、fracの意味(=depth=0の直線区間上の相対位置。奥のリングでは
			// そのリング自身のrTop/rBottomの区間へ同じ比率で当てはめ直す)自体は変えていない。
			const float mouthArcBottomEnd = bottomR;
			std::vector<float> extraFracs;
			if (mouthArcStart > mouthArcBottomEnd + 1e-4f) {
				for (const auto& p : profile) {
					if (p.height > mouthArcBottomEnd + 1e-4f && p.height < mouthArcStart - 1e-4f) {
						extraFracs.push_back((p.height - mouthArcBottomEnd) / (mouthArcStart - mouthArcBottomEnd));
					}
				}
			}

			// 断面(角丸長方形)の1点。position=(X,高さ)、normal=断面内でのおおよその
			// 外向き方向(円弧部分では中心からの方向そのもの、半径0の縮退した角でも
			// 破綻しない)。
			// NOTE(修正): 以前は4角とも同じ半径rだった。本家ロケットリーグのゴール開口部は
			// 上部2角(クロスバー側)だけがアーチ状に丸まっており、下部2角(床に接する側)は
			// 直角のままなので、上下で別々の半径(rTop/rBottom)を指定できるようにした
			// (問題1対応)。rTop==rBottomを渡せば以前と完全に同じ形状になる。
			// NOTE(追加・問題2対応): 左右の直線区間(角と角の間、上のcorners配列でいうと
			// corners[0]の終端〜corners[1]の先頭、およびcorners[2]の終端〜corners[3]の先頭)
			// は、rTop/rBottomの値に関わらずX座標が常にちょうど+-x1になる(角の半径によらず、
			// 直線区間の始点・終点のX座標は必ずx1/-x1に一致するため)。そのため、
			// extraFracsで指定した比率をそのままその区間の高さへ線形補間して中間点を
			// 追加できる。
			struct RingPoint2D { float x, y, nx, ny; };
			auto buildRoundedRectLoop = [&](float rTop, float rBottom, const std::vector<float>& extraFracsForRing) {
				struct Corner { float cx, cy, r, startDeg; };
				const std::array<Corner, 4> corners = {
					Corner{  x1 - rBottom,        rBottom, rBottom, -90.0f },
					Corner{  x1 - rTop,      y1 - rTop,    rTop,      0.0f },
					Corner{ -(x1 - rTop),    y1 - rTop,    rTop,     90.0f },
					Corner{ -(x1 - rBottom),      rBottom, rBottom, 180.0f },
				};
				std::vector<RingPoint2D> pts;
				pts.reserve(4 * (goalTunnelSegments + 1) + 2 * extraFracsForRing.size());
				for (const auto& c : corners) {
					for (int i = 0; i <= goalTunnelSegments; ++i) {
						const float deg = c.startDeg + 90.0f * static_cast<float>(i) / static_cast<float>(goalTunnelSegments);
						const float rad = deg * kPi / 180.0f;
						const float nx = std::cos(rad);
						const float ny = std::sin(rad);
						pts.push_back({ c.cx + c.r * nx, c.cy + c.r * ny, nx, ny });
					}
					// 右側の直線区間(corners[0]の直後)だけ、ここで中間点を挿入する
					// (下部→上部へ高さが増える向きなので、比率をそのまま昇順で使う)。
					if (&c == &corners[0]) {
						for (float frac : extraFracsForRing) {
							const float h = rBottom + (y1 - rTop - rBottom) * frac;
							pts.push_back({ x1, h, 1.0f, 0.0f });
						}
					}
					// 左側の直線区間(corners[2]の直後)は、上部→下部へ高さが減る向きなので
					// 比率を降順で使う。
					if (&c == &corners[2]) {
						for (auto it = extraFracsForRing.rbegin(); it != extraFracsForRing.rend(); ++it) {
							const float h = rBottom + (y1 - rTop - rBottom) * (*it);
							pts.push_back({ -x1, h, -1.0f, 0.0f });
						}
					}
				}
				return pts;
			};

			// NOTE(追加): 開口部の縁を、本家ロケットリーグのポスト/クロスバーのような
			// 明るいチームカラーの縁取りにする(発光マテリアル自体は導入していないが、
			// 通常のネット壁より大きく彩度・明度を上げた色にすることで、それに近い
			// 視覚的アクセントを頂点カラーだけで再現する)。
			const Color frameColor(
				std::min(1.0f, color.x * 1.15f + 0.35f),
				std::min(1.0f, color.y * 1.15f + 0.35f),
				std::min(1.0f, color.z * 1.15f + 0.35f),
				1.0f);

			// 断面半径(上部rTop・下部rBottom)の輪切りリングを、手前からの距離depthの位置に
			// 生成する。
			auto makeRing = [&](float rTop, float rBottom, float depth, const Color& ringColor) {
				const auto pts2d = buildRoundedRectLoop(rTop, rBottom, extraFracs);
				std::vector<ArenaVertex> ring;
				ring.reserve(pts2d.size());
				for (const auto& p : pts2d) {
					ArenaVertex v{};
					const float z = nearZAt(p.y) + extendSign * depth;
					v.position = Vector3(p.x, p.y, z);
					v.normal = Vector3(-p.nx, -p.ny, 0.0f);
					v.normal.Normalize();
					v.color = ringColor;
					ring.push_back(v);
				}
				return ring;
			};

			// 隣接する2つのリング(点数・順序が同じ)を、周方向に1周ぶんつなぐ
			// (末尾の点から先頭の点へ戻る「閉じ」の辺も含む)。
			auto sweepRings = [&](const std::vector<ArenaVertex>& ringA, const std::vector<ArenaVertex>& ringB) {
				const size_t n = ringA.size();
				for (size_t k = 0; k < n; ++k) {
					const size_t k1 = (k + 1) % n;
					emitTriangle(ringA[k], ringA[k1], ringB[k1]);
					emitTriangle(ringA[k], ringB[k1], ringB[k]);
				}
			};

			// トンネル半径・ブレンド区間・ドーム区間の奥行き配分を、goalDepthを超えない
			// 安全な範囲に収める。
			// NOTE(修正): 以前はブレンド距離(半径0の手前矩形から丸みが full に育つまでの
			// 奥行き)が奥行き全体の最大45%まで取れる式だったため、開口部そのものはまだ
			// 角ばって見え、丸みは奥まで進まないと現れなかった。本家ロケットリーグは
			// ゴール開口部そのもの(ポスト/クロスバーのすぐ内側)が既にアーチ状に丸まって
			// 見えるため、手前側の穴の縁とのアラインメント(手前は半径0が必須)は保ったまま、
			// ブレンド距離を大きく短縮し、開口部のごく手前で素早く丸みが完成するようにした。
			// (fullR自体は上のextraFracs計算で既に使うため、そちらの手前で宣言済み)
			float blendDepth = std::clamp(std::max(fullR, 0.5f) * 0.4f, 0.25f, goalDepth * 0.2f);
			float domeDepth = std::clamp(std::max(fullR, 0.5f), 0.3f, goalDepth * 0.45f);
			if (blendDepth + domeDepth > goalDepth * 0.95f) {
				const float scale = (goalDepth * 0.95f) / (blendDepth + domeDepth);
				blendDepth *= scale;
				domeDepth *= scale;
			}
			const float tunnelEndDepth = goalDepth - domeDepth;

			// --- トンネル区間: depth=0(半径0、手前の矩形)からdepth=tunnelEndDepth
			//     (半径fullR)まで、断面を滑らかに広げながらスイープする ---
			std::vector<float> depths;
			constexpr int kBlendSteps = 4;
			for (int i = 0; i <= kBlendSteps; ++i) {
				depths.push_back(blendDepth * (static_cast<float>(i) / static_cast<float>(kBlendSteps)));
			}
			if (tunnelEndDepth > blendDepth + 1e-4f) {
				depths.push_back(tunnelEndDepth);
			}

			// NOTE(修正): 下部2角(床側)は従来通りdepth=0で半径0から始まりfullRへブレンドする。
			// 上部2角(クロスバー側)はdepth=0の時点で既にgoalMouthCornerRadius
			// (壁側の穴あけがgoalHalfWidthAt()で狭めているのとまったく同じ半径、
			// GenerateArenaGeometry冒頭のNOTE参照)から始め、そこからfullRへブレンドする
			// ——手前の断面(depth=0)が壁側の開口部の形と厳密に一致するようにするため
			// (問題1対応。一致させないと「浮いて見える」バグが再発する)。
			auto topRadiusAtDepth = [&](float depth) {
				const float startR = topR;
				if (blendDepth <= 1e-6f) return std::max(startR, fullR);
				const float t = std::clamp(depth / blendDepth, 0.0f, 1.0f);
				return startR + (fullR - startR) * t;
			};
			// NOTE(修正・ゴール下端対応): 以前はdepth=0で常に半径0(直角)から始まっていたが、
			// これだとアリーナ本体の床→壁カーブ(FloorRampRadius)がゴールの手前(壁の穴の
			// 縁、goalHalfWidthAt側)では続いているのに、ゴール側の断面だけ直角に戻って
			// しまい、「カーブが途中で途切れる」ように見える不具合があった。topRadiusAtDepth
			// と同じパターンで、depth=0の時点で既にgoalMouthBottomCornerRadius(壁側の
			// 穴あけがgoalHalfWidthAt()で狭めているのと同じ半径)から始めるように変更した。
			const auto bottomRadiusAtDepth = [&](float depth) {
				const float startR = bottomR;
				if (blendDepth <= 1e-6f) return std::max(startR, fullR);
				const float t = std::clamp(depth / blendDepth, 0.0f, 1.0f);
				return startR + (fullR - startR) * t;
			};

			// NOTE(追加): 最初の2階層(手前の矩形〜ブレンド開始直後)だけ明るいフレーム色を
			// 使い、そこから先は通常のネット色にフェードさせる。同じ三角形の中で頂点ごとに
			// 異なる色を使うと自動的に補間されるため、追加のジオメトリ無しで「開口部の
			// 縁だけ明るく縁取られ、奥へ行くほど通常色へ滑らかに溶け込む」見た目になる。
			auto colorAtStep = [&](size_t i) { return i <= 1 ? frameColor : color; };

			std::vector<ArenaVertex> prevRing = makeRing(topRadiusAtDepth(depths[0]), bottomRadiusAtDepth(depths[0]), depths[0], colorAtStep(0));
			for (size_t i = 1; i < depths.size(); ++i) {
				std::vector<ArenaVertex> ring = makeRing(topRadiusAtDepth(depths[i]), bottomRadiusAtDepth(depths[i]), depths[i], colorAtStep(i));
				sweepRings(prevRing, ring);
				prevRing = std::move(ring);
			}

			// --- ドーム区間: トンネル終端の断面を、中心へ向けて縮小させながらさらに奥へ
			//     押し出すことで、奥壁を半球状のお椀に閉じる(緯線をdomeSegs分割) ---
			const auto domeBaseLoop = buildRoundedRectLoop(fullR, fullR, extraFracs);
			const float domeCenterY = y1 * 0.5f;
			const int domeSegs = std::max(2, goalTunnelSegments / 2);
			auto domeRingAt = [&](float phiDeg) {
				const float phi = phiDeg * kPi / 180.0f;
				const float scale = std::cos(phi);
				const float extra = domeDepth * std::sin(phi);
				std::vector<ArenaVertex> ring;
				ring.reserve(domeBaseLoop.size());
				for (const auto& p : domeBaseLoop) {
					const float px = p.x * scale;
					const float py = domeCenterY + (p.y - domeCenterY) * scale;
					ArenaVertex v{};
					const float z = nearZAt(py) + extendSign * (tunnelEndDepth + extra);
					v.position = Vector3(px, py, z);
					Vector3 n(p.nx * scale, p.ny * scale, extendSign * std::sin(phi));
					n.Normalize();
					v.normal = n * -1.0f;
					v.color = color;
					ring.push_back(v);
				}
				return ring;
			};

			std::vector<ArenaVertex> prevDomeRing = prevRing; // phi=0はトンネル終端リングそのもの
			for (int i = 1; i <= domeSegs; ++i) {
				const float phiDeg = 90.0f * static_cast<float>(i) / static_cast<float>(domeSegs);
				std::vector<ArenaVertex> ring = domeRingAt(phiDeg);
				sweepRings(prevDomeRing, ring);
				prevDomeRing = std::move(ring);
			}
		};

		appendGoalBox(hd, 1.0f, colorWallAway);
		appendGoalBox(-hd, -1.0f, colorWallHome);

		// --- ゴールポスト(光る縁取りフレーム、参考画像のネオン管状の見た目用) ---
		// NOTE(追加): 開口部の上部2角を丸めた「コ」の字型(左ポスト-クロスバー-右ポスト、
		// 底は床に開いたまま。実物のサッカーゴール/ロケットリーグのゴールと同じく下辺は無い)の
		// 円形断面チューブを、壁の開口部の縁(nearZAt、appendGoalBoxが使っているのとまったく
		// 同じ式)のすぐ手前(フィールド側)に生成する。見た目専用の別メッシュで、上のwalls/
		// floor/ceiling/goal-tunnelの頂点バッファ(geometry.vertices)には一切混ぜない——
		// Arena::Draw/DrawTransparentの床/ガラス2パス分割(法線Yで判定)に巻き込まれず、常に
		// 不透明・発光色で描画したいため(呼び出し側Arena::Regenerateが別のCMeshRenderer/
		// 発光マテリアルへ渡す)。物理コライダーは持たない(見た目のみ。ボールが実際に
		// ポストへ当たって跳ね返る挙動は未実装)。
		if (goalPostTubeRadius > 0.0f && goalPostTubeSegments >= 3) {
			auto appendGoalPost = [&](float wallZ, float extendSign, const Color& color) {
				auto nearZAt = [&](float height) {
					return wallZ - extendSign * RampOffsetAtHeight(height, fieldHeight, floorRampRadius, ceilingRampRadius);
				};
				const float x1 = goalHalfWidth;
				const float y1 = goalTopY;
				const float r = std::min(topR, std::min(x1, y1));	// 半径0でも直角のポストとして機能する

				// センターラインをパス(3D点列)として構築する: 左ポスト下端(床にわずかに
				// 埋める)→左上コーナー弧→クロスバー→右上コーナー弧→右ポスト下端。
				//
				// NOTE(修正・実機確認「一部が浮いて見える」対応): 床-壁カーブの区間
				// (高さ0〜floorRampRadius)では、nearZAt(壁の開口部の縁のZ座標)が高さに応じて
				// 連続的に変化する(カーブの分だけフィールド側へ湾曲する)。以前はこの区間の
				// 始点(高さ0)と終点(高さfloorRampRadius付近)の2点だけを直線で結んでいたため、
				// ポストの根元がそのカーブをまっすぐ突っ切ってしまい、実際の壁・床のカーブ面から
				// 離れて浮いて見えていた。カーブ区間を細分して各高さのnearZAtへ沿わせることで
				// 解消する(goalTunnelSegmentsを流用——上部コーナー弧と同じ分割密度)。
				constexpr float kGroundSink = 0.05f;	// 床との継ぎ目の隙間を隠すため、床下へわずかに埋める
				std::vector<Vector3> path;
				auto addPathPoint = [&](float x, float y) {
					const float z = nearZAt(std::max(y, 0.0f)) - extendSign * goalPostForwardOffset;
					path.push_back(Vector3(x, y, z));
				};
				// 床-壁カーブに沿わせる区間の上端(ポスト上端y1-rを超えない)。
				const float curveTop = std::min(floorRampRadius, y1 - r);
				auto addCurvedBase = [&](float x, bool ascending) {
					if (ascending) {
						addPathPoint(x, -kGroundSink);
						for (int i = 1; i <= goalTunnelSegments; ++i) {
							addPathPoint(x, curveTop * static_cast<float>(i) / static_cast<float>(goalTunnelSegments));
						}
					} else {
						for (int i = goalTunnelSegments - 1; i >= 0; --i) {
							addPathPoint(x, curveTop * static_cast<float>(i) / static_cast<float>(goalTunnelSegments));
						}
						addPathPoint(x, -kGroundSink);
					}
				};

				addCurvedBase(-x1, true);
				if (curveTop < y1 - r - 1e-4f) {
					addPathPoint(-x1, y1 - r);
				}
				for (int i = 1; i <= goalTunnelSegments; ++i) {
					const float deg = 180.0f - 90.0f * static_cast<float>(i) / static_cast<float>(goalTunnelSegments);
					const float rad = deg * kArenaPi / 180.0f;
					addPathPoint(-x1 + r + r * std::cos(rad), (y1 - r) + r * std::sin(rad));
				}
				addPathPoint(x1 - r, y1);
				for (int i = 1; i <= goalTunnelSegments; ++i) {
					const float deg = 90.0f - 90.0f * static_cast<float>(i) / static_cast<float>(goalTunnelSegments);
					const float rad = deg * kArenaPi / 180.0f;
					addPathPoint(x1 - r + r * std::cos(rad), (y1 - r) + r * std::sin(rad));
				}
				if (curveTop < y1 - r - 1e-4f) {
					addPathPoint(x1, y1 - r);
				}
				addCurvedBase(x1, false);
				if (path.size() < 2) return;

				// 各パス点の接線(中心差分。両端は片側差分)を先に求めておく。
				std::vector<Vector3> tangents(path.size());
				for (size_t i = 0; i < path.size(); ++i) {
					const Vector3& prev = path[i > 0 ? i - 1 : i];
					const Vector3& next = path[i + 1 < path.size() ? i + 1 : i];
					Vector3 t = next - prev;
					if (t.LengthSquared() < 1e-8f) t = Vector3(0.0f, 1.0f, 0.0f);
					t.Normalize();
					tangents[i] = t;
				}

				// NOTE(修正・実機確認「ポストに切れ目がある」不具合対応): 以前は各リングの断面の
				// 向き(side/binormal基底)を、接線のY成分がしきい値(0.95)を超えるかどうかで
				// upRef=(1,0,0)と(0,1,0)を切り替えて毎回作り直していた。円対称な断面なので
				// 「ねじれ」自体は見た目に影響しないと考えていたが、床-壁カーブの下端付近では
				// 接線がほぼ垂直→ほぼ水平へ連続的に変化するため、その途中でこのしきい値をまたいだ
				// 瞬間、隣接する2つのリングの断面の向き(周方向のどこが角度0かという基準)が
				// 不連続にジャンプする——その2つのリングをそのままインデックスkで繋ぐと、
				// 繋ぐべき点同士がずれてねじれた(蝶ネクタイ状に自己交差する)三角形になり、
				// 見た目にはチューブの表面が裂けたような切れ目として現れていた(報告の症状と
				// 位置が一致)。対策として、しきい値による作り直しをやめ、最初のリングだけ
				// 基準ベクトルを決め、以降は隣の接線への「最小回転」で基準ベクトルを引き継ぐ
				// 平行移動フレーム(Rotation-Minimizing Frame)にする——基準が連続的にしか
				// 変化しないため、しきい値をまたぐような不連続は原理的に起こらない。
				const int segs = goalPostTubeSegments;
				std::vector<Vector3> sides(path.size());
				{
					const Vector3 upRef0 = (std::fabs(tangents[0].y) > 0.9f) ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 1.0f, 0.0f);
					Vector3 side0 = upRef0.Cross(tangents[0]);
					if (side0.LengthSquared() < 1e-8f) side0 = Vector3(1.0f, 0.0f, 0.0f);
					side0.Normalize();
					sides[0] = side0;
					for (size_t i = 1; i < path.size(); ++i) {
						const Vector3& t0 = tangents[i - 1];
						const Vector3& t1 = tangents[i];
						Vector3 next = sides[i - 1];
						const Vector3 axis = t0.Cross(t1);
						const float axisLen = axis.Length();
						if (axisLen > 1e-6f) {
							const float cosAngle = std::clamp(t0.Dot(t1), -1.0f, 1.0f);
							const float angle = std::atan2(axisLen, cosAngle);
							const Quaternion rot = Quaternion::CreateFromAxisAngle(axis / axisLen, angle);
							next = Vector3::Transform(next, rot);
						}
						// 接線と厳密に垂直な状態を保つよう、接線方向の成分を取り除いて正規化し直す
						// (回転のたびにわずかに蓄積する誤差の補正)。
						next -= t1 * next.Dot(t1);
						if (next.LengthSquared() < 1e-8f) {
							const Vector3 upRef = (std::fabs(t1.y) > 0.9f) ? Vector3(1.0f, 0.0f, 0.0f) : Vector3(0.0f, 1.0f, 0.0f);
							next = upRef.Cross(t1);
						}
						next.Normalize();
						sides[i] = next;
					}
				}

				std::vector<std::vector<ArenaVertex>> rings;
				rings.reserve(path.size());
				for (size_t i = 0; i < path.size(); ++i) {
					const Vector3& tangent = tangents[i];
					const Vector3& side = sides[i];
					const Vector3 binormal = tangent.Cross(side);
					std::vector<ArenaVertex> ring;
					ring.reserve(segs);
					for (int k = 0; k < segs; ++k) {
						const float ang = 2.0f * kArenaPi * static_cast<float>(k) / static_cast<float>(segs);
						Vector3 dir = side * std::cos(ang) + binormal * std::sin(ang);
						dir.Normalize();
						ArenaVertex v{};
						v.position = path[i] + dir * goalPostTubeRadius;
						v.normal = dir;
						v.color = color;
						ring.push_back(v);
					}
					rings.push_back(std::move(ring));
				}

				// このポスト専用の、巻き順を自動補正するemitTriangle(上のemitTriangleと同じ
				// 考え方だが、書き込み先がgeometry.goalPostVertices/Indicesである点だけが違う)。
				auto emitPostTriangle = [&](const ArenaVertex& a, const ArenaVertex& b, const ArenaVertex& c) {
					const Vector3 e1 = b.position - a.position;
					const Vector3 e2 = c.position - a.position;
					Vector3 geomNormal = e1.Cross(e2);
					if (geomNormal.LengthSquared() < 1e-10f) {
						return;
					}
					const Vector3 avgNormal = a.normal + b.normal + c.normal;
					const uint32_t base = static_cast<uint32_t>(geometry.goalPostVertices.size());
					if (geomNormal.Dot(avgNormal) < 0.0f) {
						geometry.goalPostVertices.push_back(a);
						geometry.goalPostVertices.push_back(c);
						geometry.goalPostVertices.push_back(b);
					} else {
						geometry.goalPostVertices.push_back(a);
						geometry.goalPostVertices.push_back(b);
						geometry.goalPostVertices.push_back(c);
					}
					geometry.goalPostIndices.push_back(base);
					geometry.goalPostIndices.push_back(base + 1);
					geometry.goalPostIndices.push_back(base + 2);
				};

				for (size_t i = 0; i + 1 < rings.size(); ++i) {
					const auto& ringA = rings[i];
					const auto& ringB = rings[i + 1];
					for (int k = 0; k < segs; ++k) {
						const int k1 = (k + 1) % segs;
						emitPostTriangle(ringA[k], ringA[k1], ringB[k1]);
						emitPostTriangle(ringA[k], ringB[k1], ringB[k]);
					}
				}

				// 両端(床に埋まる側)に簡易キャップをつけて、チューブの内部が見えないようにする。
				auto capRing = [&](const std::vector<ArenaVertex>& ring, const Vector3& normal, bool flip) {
					Vector3 center = Vector3::Zero;
					for (const auto& v : ring) center += v.position;
					center /= static_cast<float>(ring.size());
					ArenaVertex hub{};
					hub.position = center;
					hub.normal = normal;
					hub.color = ring.front().color;
					for (int k = 0; k < segs; ++k) {
						const int k1 = (k + 1) % segs;
						ArenaVertex a = ring[k]; a.normal = normal;
						ArenaVertex b = ring[k1]; b.normal = normal;
						if (flip) emitPostTriangle(hub, b, a);
						else emitPostTriangle(hub, a, b);
					}
				};
				Vector3 startTangent = path[1] - path[0];
				if (startTangent.LengthSquared() > 1e-8f) startTangent.Normalize(); else startTangent = Vector3(0.0f, -1.0f, 0.0f);
				Vector3 endTangent = path.back() - path[path.size() - 2];
				if (endTangent.LengthSquared() > 1e-8f) endTangent.Normalize(); else endTangent = Vector3(0.0f, 1.0f, 0.0f);
				capRing(rings.front(), startTangent * -1.0f, false);
				capRing(rings.back(), endTangent, true);
			};

			appendGoalPost(hd, 1.0f, goalPostColorAway);
			appendGoalPost(-hd, -1.0f, goalPostColorHome);
		}
	}

	return geometry;
}

// ---- 見た目の装飾(gameplay/ArenaDeco)向けの、形の寸法の読み取り(2026-11-26)----
// GenerateArenaGeometry と同じ関数(BuildOctagon / ComputeEdgeOutwardNormals / InsetOctagon / ランプの式)を呼ぶだけ。
// メッシュ・物理コライダーの生成には使わず、GenerateArenaGeometry の結果は変わらない。
void ArenaOctagonAtOffset(float fieldWidth, float fieldDepth, float cornerBevel, float inwardOffset,
	Vector3 outCorners[8], Vector3 outEdgeNormals[8])
{
	const std::array<Pt2, 8> base = BuildOctagon(fieldWidth * 0.5f, fieldDepth * 0.5f, cornerBevel);
	const std::array<Pt2, 8> normals = ComputeEdgeOutwardNormals(base);
	const std::array<Pt2, 8> inset = InsetOctagon(base, normals, inwardOffset);
	for (int i = 0; i < 8; ++i) {
		outCorners[i] = Vector3(inset[i].x, 0.0f, inset[i].z);
		outEdgeNormals[i] = Vector3(normals[i].x, 0.0f, normals[i].z);
	}
}

float ArenaFloorRampOffsetAtHeight(float height, float floorRampRadius)
{
	return FloorRampOffsetAtHeight(height, floorRampRadius);
}

float ArenaCeilingRampOffsetAtHeight(float heightAboveWallTop, float ceilingRampRadius)
{
	return CeilingRampOffsetAtHeight(heightAboveWallTop, ceilingRampRadius);
}

// ---- ボットのボールの予測(gameplay/BotDrive。2026-12-10、段階D)向けの、ゴールの口の角の半径の読み取り ----
// GenerateArenaGeometry の goalMouthArcEnabled / goalMouthCornerRadius / goalMouthBottomCornerRadius / fullR / topR / bottomR と同じ式。
void ArenaGoalMouthCornerRadii(float fieldHeight, float floorRampRadius, float ceilingRampRadius,
	float goalHalfWidth, float goalHeight, float goalTunnelRadius, float* outTopRadius, float* outBottomRadius)
{
	const bool goalMouthArcEnabled = goalHalfWidth > 0.0f && goalHeight > floorRampRadius && goalHeight < fieldHeight - ceilingRampRadius;
	const float goalMouthCornerRadius = goalMouthArcEnabled
		? std::clamp(goalTunnelRadius, 0.0f, std::min(goalHalfWidth * 0.95f, goalHeight * 0.5f))
		: 0.0f;
	const float goalMouthBottomCornerRadius = goalMouthArcEnabled
		? std::clamp(floorRampRadius, 0.0f, std::min(goalHalfWidth * 0.95f, std::min(goalHeight - goalMouthCornerRadius, goalHeight * 0.5f)))
		: 0.0f;
	const float fullR = (goalHalfWidth > 0.0f)
		? std::clamp(goalTunnelRadius, 0.0f, std::min(goalHalfWidth * 0.95f, goalHeight * 0.5f))
		: 0.0f;
	if (outTopRadius) *outTopRadius = std::min(goalMouthCornerRadius, fullR);
	if (outBottomRadius) *outBottomRadius = std::min(goalMouthBottomCornerRadius, fullR);
}
