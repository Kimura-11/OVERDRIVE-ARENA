#pragma once
//==============================================================================
// ArenaMesh.h
//
//   ArenaGeometry.h(GenerateArenaGeometry())が返す頂点・インデックス配列を、
//   描画パイプラインが要求するCMesh(VERTEX_3D配列)へそのまま変換するだけの
//   薄いラッパーです。物理コライダー(BulletPhysicsWorld側)も同じ
//   ArenaGeometryの結果を直接使うため、見た目と当たり判定は常に一致します。
//==============================================================================
#include "../system/CMesh.h"
#include "ArenaGeometry.h"

class ArenaMesh : public CMesh {
public:
	void Init(const ArenaGeometry& geometry) {
		InitFrom(geometry.vertices, geometry.indices);
	}

	// NOTE(追加): ゴールポスト(発光チューブ、別メッシュ)用。ArenaGeometry::goalPostVertices/
	// goalPostIndicesは本体(床/壁/天井/ゴールトンネル)とは別の頂点・インデックス配列なので、
	// 同じArenaMesh型を使い回して別インスタンスに読み込む。
	void InitFromGoalPost(const ArenaGeometry& geometry) {
		InitFrom(geometry.goalPostVertices, geometry.goalPostIndices);
	}

	// ゴールの開口部の色の帯(gameplay/GoalFrameBand。2026-12-01)用。ArenaGeometry の外で作った頂点・インデックスから読み込む。
	void InitFromVertices(const std::vector<ArenaVertex>& vertices, const std::vector<uint32_t>& indices) {
		InitFrom(vertices, indices);
	}

private:
	void InitFrom(const std::vector<ArenaVertex>& vertices, const std::vector<uint32_t>& indices) {
		m_vertices.clear();
		m_vertices.reserve(vertices.size());
		for (const auto& v : vertices) {
			VERTEX_3D vertex{};
			vertex.Position = v.position;
			vertex.Normal = v.normal;
			vertex.Diffuse = v.color;
			vertex.TexCoord = Vector2(v.grass, 0.0f);	// x=芝フラグ(ArenaVertex::grass)。他のアリーナシェーダーはTexCoordを使わない
			m_vertices.push_back(vertex);
		}

		m_indices = indices;
	}
};
