#pragma once
//==============================================================================
// ArenaGeometry.h
//
//   ロケットリーグ風アリーナの「面取り(コーナー)・カーブ(床-壁-天井の継ぎ目)」
//   形状を手続き的に生成する、純粋なジオメトリ生成関数です。
//   DirectXやBullet Physicsのヘッダーには依存せず、頂点座標・法線・色・
//   インデックスの配列だけを返します(物理コライダー用のメッシュにも、
//   描画用のメッシュにも、同じこの1つの結果をそのまま使うことで、見た目と
//   当たり判定が完全に一致することを保証しています)。
//
//   [形状の考え方(実際のロケットリーグの構造に準拠)]
//   ・四隅のコーナー: 円弧ではなく、実際のロケットリーグと同様に「平らな斜め面
//     (八角形状のベベル)」でカットしています。CornerBevelがその面取り幅。
//   ・床→壁、壁→天井の継ぎ目: 四分円弧をFloorRampSegments/CeilingRampSegments
//     枚の平面で分割近似した、実際に丸まったカーブ形状にしています
//     (これが本タスクの主目的である「減速せず壁を登れる」滑らかな継ぎ目です)。
//     この円弧は、8角形の外周全体(直線の壁4面+斜めコーナー4面)に沿って
//     一周スイープします。
//
//   [円弧の数式(floorランプの場合。ceilingランプは上下対称)]
//   壁からの内向きオフセットをoffset、床からの高さをheightとすると、
//   パラメータθ = 180°〜270°の四分円で
//     offset(θ) = R + R*cos(θ)   (θ=180°で0=壁面、θ=270°でR=床面)
//     height(θ) = R + R*sin(θ)   (θ=180°でR=壁面、θ=270°で0=床面)
//   実際に室内側を向く法線は (-cosθ, -sinθ) (offset成分, height成分)。
//   (このファイルの実装コメント欄に、この式の幾何学的な導出根拠を残しています。
//    壁の外向き法線をN(水平・XZ平面)とすると、3D法線は
//    normalize(normalOffsetComp * (-N) + normalHeightComp * (0,1,0)) で求まります)
//==============================================================================
#include <vector>
#include <cstdint>
#include "../system/commontypes.h"

// 生成されたアリーナメッシュの1頂点。物理・描画どちらもこの座標をそのまま使う。
struct ArenaVertex {
	Vector3 position;
	Vector3 normal;
	Color color;
	// 見た目専用の芝フラグ(1=床の芝を描く面、0=それ以外)。ArenaMeshが頂点の未使用の
	// テクスチャ座標xへ入れる(shader/floorGrassPS.hlsl)。物理コライダーは位置・インデックス
	// しか使わないので、この値は当たり判定に一切影響しない。
	float grass = 0.0f;
};

struct ArenaGeometry {
	std::vector<ArenaVertex> vertices;
	std::vector<uint32_t> indices;	// 3個ずつで1三角形(TRIANGLELIST)

	// NOTE(追加): ゴール開口部の実際の上端の高さ(goalHalfWidth<=0の場合は0のまま)。
	// 壁面スイープの穴あけ判定が階層境界単位でしか切れないため、要求したgoalHeightと
	// 厳密に一致するとは限らない(ArenaGeometry.hの下記コメント、および.cpp側の
	// BuildRampProfile参照)——ゲームプレイ側(ArenaScene::CheckGoalAndRespawn()の
	// ゴール判定)は、渡したgoalHeightそのものではなく、必ずこの値を当たり判定の基準に
	// 使うこと。そうしないと、要求値より実際の開口部が高くなるケースで、ボールが
	// 見た目上・物理的には開口部を正当に通過しているのに、判定側だけが古い(低い)
	// 高さを基準にしていて「ゴールと認識されないままネットの中に閉じ込められる」
	// という不整合が起こる。
	float goalTopY = 0.0f;

	// NOTE(追加): 光る縁取りのゴールポスト(左右ポスト+クロスバー、上部だけ丸めた「コ」の字
	// 型の円形断面チューブ)。goalHalfWidth<=0(ゴール無し)なら空のまま。壁・床・天井本体の
	// vertices/indicesとは別の頂点バッファ・インデックスバッファにしてある——ポストは
	// 常に不透明で描画したい(Arena::DrawTransparentの床/ガラス2パス分割とは無関係)ため、
	// 呼び出し側(Arena::Regenerate)が別のCMeshRenderer/マテリアルへ渡す。
	std::vector<ArenaVertex> goalPostVertices;
	std::vector<uint32_t> goalPostIndices;
};

// アリーナの手続き生成メッシュを作る。
//   fieldWidth/fieldHeight/fieldDepth : フィールドの内寸(X/Y/Z)
//   cornerBevel                       : 四隅の面取り幅(この値だけ各カーディナル
//                                        方向から斜めにカットする。0で直角のまま)
//   floorRampRadius/ceilingRampRadius : 床-壁、壁-天井の継ぎ目カーブの半径
//   floorRampSegments/ceilingRampSegments : 各カーブを何枚の平面で近似するか
//                                        (大きいほど滑らかだが頂点数が増える)
//
// NOTE(追加): goalHalfWidth/goalHeight/goalDepthは、(単なる論理的な得点判定用トリガーではなく)
// +Z壁・-Z壁(辺インデックス2/6——なぜこの2つのインデックスなのかはBuildOctagon自身の
// コメントを参照)に、X=0を中心とし床から始まる実際の矩形の開口部を追加する。加えて、
// 各開口部から外側へ伸びる箱形の「ネット」空洞も追加し、ボールが何もない空間へ
// 抜けてしまうのではなく、行き場を持てるようにしている。goalHalfWidth=0を渡すと
// (開口部なしの、壁がふさがったままの)後方互換の状態に無効化できる。
//
// NOTE(修正): 以前は「goalHeight以上となる直近の*RampSegmentsの階層境界にスナップする」
// という単純化のせいで、goalHeightが(床ランプの終端と天井ランプの始端に挟まれた)平らな
// 壁の区間に収まる、ごく普通のケースで、次に見つかる階層が天井ランプの始端まで一気に
// 飛んでしまい、要求したより遥かに高い位置(最悪、天井近くまで)で開口部が切られてしまう
// バグがあった(「ゴールの高さが高すぎる」という不具合として報告された)。BuildRampProfile
// に平らな壁の区間の途中(ちょうどgoalHeightの高さ)へ1点だけ余分な階層を挿入する
// ことで、この区間ではスナップ誤差なくgoalHeightちょうどで切れるようにした
// (床ランプ/天井ランプ自体のカーブ区間にgoalHeightが収まる場合は、依然として直近の
// 階層境界へのスナップになるが、その場合のずれは元々ごくわずかで済む)。
//
// goalDepth(ネットの空洞がどこまで奥に伸びるか)については、この特定の寸法について
// 確度の高い実際のRLの値が見つからなかったため、このプロジェクト独自の妥当な推定値と
// している。
//
// goalTunnelRadius/goalTunnelSegments: ネット空洞を「直方体に面取り」ではなく、
// 断面が角丸長方形(半径が高さの半分に達するとカプセル状)になるトンネルとして生成する
// ための半径・分割数。手前側(ポスト/クロスバー側)の断面は半径0(アリーナ本体の壁面
// スイープの穴の縁と厳密に一致する矩形)から始まり、奥へ進むにつれてgoalTunnelRadiusまで
// 滑らかに広がる(手前で急に丸めると、アリーナ本体の壁の穴の縁との間に隙間ができるため)。
// さらに奥壁は平らな板ではなく、半球状のドームとして閉じる(車やボールがどこに
// 突入しても自然に前方へ押し出されるように)。0にすると角ばった箱に戻る。
// goalPostTubeRadius/goalPostTubeSegments: 光る縁取りポスト(上記goalPostVertices参照)の
// 円形断面の半径・分割数。goalPostForwardOffsetは、壁の開口部の縁からフィールド側へどれだけ
// 手前に出すか(0だと壁面ちょうど、実物の目に見える手前立体感を出すため少し正の値にする)。
// goalPostColorHome/Awayは、それぞれ自陣(-Z)/敵陣(+Z)側ポストの発光色。
// goalPostTubeRadius<=0またはgoalHalfWidth<=0ならゴールポストは生成しない。
ArenaGeometry GenerateArenaGeometry(
	float fieldWidth, float fieldHeight, float fieldDepth,
	float cornerBevel, float floorRampRadius, float ceilingRampRadius,
	int floorRampSegments, int ceilingRampSegments,
	float goalHalfWidth, float goalHeight, float goalDepth,
	float goalTunnelRadius, int goalTunnelSegments,
	float goalPostTubeRadius, int goalPostTubeSegments, float goalPostForwardOffset,
	const Color& goalPostColorHome, const Color& goalPostColorAway);

// 見た目の装飾(gameplay/ArenaDeco。縁の線・根元の光の位置)向けに、形の寸法を読む関数(2026-11-26)。
// GenerateArenaGeometry と同じ式をそのまま呼ぶだけで、メッシュ・物理コライダーには使わない。
//   ArenaOctagonAtOffset: 壁面から inwardOffset だけ内側の八角形の8頂点(y=0)と、各辺の外向きの法線(水平)。
//     辺 i は outCorners[i]→outCorners[(i+1)%8]。辺2=+Z の壁(敵陣のゴール)、辺6=-Z の壁(自陣のゴール)。
//   ArenaFloorRampOffsetAtHeight: 床→壁のカーブの、高さ height(0〜半径)での壁面からの内向きの距離。
//   ArenaCeilingRampOffsetAtHeight: 壁→天井のカーブの、カーブの始まりからの高さ(0〜半径)での内向きの距離。
void ArenaOctagonAtOffset(float fieldWidth, float fieldDepth, float cornerBevel, float inwardOffset,
	Vector3 outCorners[8], Vector3 outEdgeNormals[8]);
float ArenaFloorRampOffsetAtHeight(float height, float floorRampRadius);
float ArenaCeilingRampOffsetAtHeight(float heightAboveWallTop, float ceilingRampRadius);
// ボットのボールの予測(gameplay/BotDrive。2026-12-10、段階D)向けに、ゴールの口(壁の穴)の上下の角の丸めの半径を読む関数。
// GenerateArenaGeometry の topR / bottomR と同じ式(goalMouthArcEnabled・goalMouthCornerRadius・goalMouthBottomCornerRadius・fullR)を
// そのまま写したもの。メッシュ・物理コライダーには使わない。式を変えるときは GenerateArenaGeometry と両方を変えること。
void ArenaGoalMouthCornerRadii(float fieldHeight, float floorRampRadius, float ceilingRampRadius,
	float goalHalfWidth, float goalHeight, float goalTunnelRadius, float* outTopRadius, float* outBottomRadius);
