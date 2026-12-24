#pragma once
//==============================================================================
// CarModel.h
//
//   車の見た目用3Dモデル(tools/export_car_model.pyがFBXから変換した
//   assets/model/car.obj)の読み込みと描画。物理コライダー(Car::Initのハル形状)には
//   一切関与せず、見た目だけを担当する。モデルの大きさ・位置は車種(CarType.h)の
//   ヒットボックス・車輪位置に合わせて、ここで決まる(Draw参照)。
//
//   プレイヤー車とボット車で同じモデルを使うため、メッシュ/テクスチャ/シェーダーは
//   1つだけ生成して共有する(Get()の関数内static)。初回のEnsureLoaded()でロードし、
//   失敗した場合(ファイルが無い等)はfalseを返し続けるので、呼び出し側は従来の
//   ボックス+円柱の描画へフォールバックできる。
//==============================================================================
#include <array>
#include <string>
#include <vector>
#include "../system/CMesh.h"
#include "../system/CMeshRenderer.h"
#include "../system/CMaterial.h"
#include "../system/ShaderCache.h"	// CachedShader(CShader と同じ使い方。コンパイル結果をプロセスの中で使い回す)
#include "../system/CTexture.h"
#include "CarType.h"

class CarModel {
public:
	static constexpr int kVariantCount = 5;	// 車体色テクスチャの数(黄/青/赤/灰/紫)

	static CarModel& Get();

	// 初回呼び出しでOBJ/テクスチャ/シェーダーをロードする。ロードできていればtrue。
	bool EnsureLoaded();

	// OBJの元の大きさ(メートル、スケール前)。x=幅 y=高さ z=長さ(前方)。
	Vector3 GetModelSize() const { return m_modelSize; }

	// carRotationAndPositionは「当たり判定の中心の回転・位置」を表す行列(スケール無し)。typeは車種(CarType.h)。
	// 車体は縦横比を保った一様スケールで、屋根=当たり判定の上端、タイヤの底=地面(静止時)に合わせる(モデルは当たり判定より少し細く長い)。
	// タイヤは車種のRocketSimの半径で丸く描き、車種の前後の車輪位置に置く。
	// variantは車体色(0〜4)。steerAngleは前輪の切れ角[rad、+で右]、spinAngleはタイヤの回転角[rad、+で前進方向]。
	void Draw(const Matrix4x4& carRotationAndPosition, const CarTypeConfig& type, int variant,
		float steerAngle = 0.0f, float spinAngle = 0.0f);
	// 影のパス(system/ShadowMap::RenderPass の中)から: 深度だけを描く。行列は Draw と同じ式(車体・ライト・タイヤ)。シェーダー・テクスチャ・マテリアルは
	// 結ばない(影のパスが深度用の頂点シェーダーを結んでいる)。描いたら true。
	bool DrawDepth(const Matrix4x4& carRotationAndPosition, const CarTypeConfig& type, float steerAngle, float spinAngle);

	// タイヤの見た目の半径(前後の平均)。タイヤの回転角の計算(速度/半径)に使う。
	float GetWheelVisualRadius(const CarTypeConfig& type) const;
	// 排気口(炎の付け根)の位置。当たり判定の中心基準のローカル座標。
	Vector3 GetExhaustLocal(const CarTypeConfig& type) const;

private:
	struct FitLayout {
		float bodyScale = 1.0f;		// モデル全体の一様スケール
		float bodyOffsetY = 0.0f;	// モデルの最下点(y=0)を置く、当たり判定の中心からの高さ(=地面の高さ)
		float bodyOffsetZ = 0.0f;	// モデルの前後位置の補正(アーチを車輪位置の中点に合わせる)
		float groundY = 0.0f;		// 地面(静止時)の、当たり判定の中心からの高さ
		Vector3 exhaust{};
	};
	FitLayout ComputeFitLayout(const CarTypeConfig& type) const;

	CarModel() = default;
	CarModel(const CarModel&) = delete;
	CarModel& operator=(const CarModel&) = delete;


	// タイヤ(FrontLeft/FrontRight/RearLeft/RearRight)。インデックスバッファではライトの直後に1本ずつ並ぶ。
	// pivotはタイヤ中心(モデル座標・スケール前)、radiusはその半径(車軸=X周り)。
	struct Wheel {
		Vector3 pivot{};
		float radius = 0.0f;
		bool front = false;
		unsigned int startIndex = 0;
		unsigned int indexCount = 0;
	};

	class ModelMesh : public CMesh {
	public:
		// atlasIndexCount/lightsIndexCountはマテリアルごとのインデックス数、sizeはモデルの外形寸法。
		bool LoadObj(const std::string& path, unsigned int& atlasIndexCount, unsigned int& lightsIndexCount, Vector3& size,
			std::vector<Wheel>& wheels);
	};

	bool m_attempted = false;
	bool m_ready = false;
	Vector3 m_modelSize{ 1.0f, 1.0f, 1.0f };
	unsigned int m_atlasIndexCount = 0;		// インデックスバッファ先頭からm_atlasIndexCount個が車体(Texture_Atlas)
	unsigned int m_lightsIndexCount = 0;	// その直後からm_lightsIndexCount個がライト(Lights)

	std::vector<Wheel> m_wheels;
	ModelMesh m_mesh;
	CMeshRenderer m_renderer;
	CachedShader m_shader;
	CMaterial m_atlasMaterial;
	CMaterial m_lightsMaterial;
	std::array<CTexture, kVariantCount> m_atlasTextures;
	CTexture m_emissionTexture;
};
