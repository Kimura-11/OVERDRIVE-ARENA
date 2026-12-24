#include "CarModel.h"
#include "../system/ShadowMap.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>

CarModel& CarModel::Get()
{
	static CarModel instance;
	return instance;
}

// OBJ(v/vt/vn/f、usemtl、o、"# pivot")を読み込む。インデックスは次の順に並べる:
//   車体(Texture_Atlas) -> ライト(Lights) -> タイヤ(oグループ名に"Wheel"を含むもの、1本ずつ)
// 多角形は扇状に三角形化する。
bool CarModel::ModelMesh::LoadObj(const std::string& path, unsigned int& atlasIndexCount, unsigned int& lightsIndexCount, Vector3& size,
	std::vector<Wheel>& wheels)
{
	std::ifstream ifs(path);
	if (!ifs) {
		std::cerr << "CarModel: failed to open " << path << std::endl;
		return false;
	}

	std::vector<Vector3> positions;
	std::vector<Vector2> uvs;
	std::vector<Vector3> normals;
	std::vector<VERTEX_3D> atlasVertices, lightsVertices;
	std::vector<std::vector<VERTEX_3D>> wheelVertices;
	wheels.clear();
	bool inLights = false;
	int currentWheel = -1;			// -1: 車体

	// 先頭からn個のfloatを読む(strtofを使い、MSVCの非推奨警告を避ける)。
	auto parseFloats = [](const char* s, float* out, int n) {
		char* end = nullptr;
		for (int i = 0; i < n; ++i) {
			out[i] = std::strtof(s, &end);
			s = end;
		}
	};

	auto makeVertex = [&](int vi, int ti, int ni) {
		VERTEX_3D v{};
		v.Position = positions[vi];
		v.TexCoord = (ti >= 0) ? uvs[ti] : Vector2(0.0f, 0.0f);
		v.Normal = (ni >= 0) ? normals[ni] : Vector3(0.0f, 1.0f, 0.0f);
		v.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
		for (int i = 0; i < 4; ++i) { v.BoneIndex[i] = 0; v.BoneWeight[i] = 0.0f; }
		return v;
	};

	std::string line;
	while (std::getline(ifs, line)) {
		if (line.size() < 2) continue;
		if (line[0] == '#') {
			// "# pivot <name> x y z radius": 直前のoグループ(タイヤ)の中心と半径。
			if (line.compare(0, 8, "# pivot ") == 0 && currentWheel >= 0) {
				std::istringstream iss(line.substr(8));
				std::string name;
				float f[4] = { 0, 0, 0, 0 };
				iss >> name >> f[0] >> f[1] >> f[2] >> f[3];
				wheels[currentWheel].pivot = Vector3(f[0], f[1], f[2]);
				wheels[currentWheel].radius = f[3];
			}
			continue;
		}
		if (line.compare(0, 2, "o ") == 0) {
			if (line.find("Wheel") != std::string::npos) {
				Wheel w;
				w.front = (line.find("Front") != std::string::npos);
				wheels.push_back(w);
				wheelVertices.emplace_back();
				currentWheel = static_cast<int>(wheels.size()) - 1;
			} else {
				currentWheel = -1;
			}
		} else if (line.compare(0, 7, "usemtl ") == 0) {
			inLights = (line.find("Lights") != std::string::npos);
		} else if (line.compare(0, 3, "vt ") == 0) {
			float f[2] = { 0, 0 };
			parseFloats(line.c_str() + 3, f, 2);
			uvs.emplace_back(f[0], f[1]);
		} else if (line.compare(0, 3, "vn ") == 0) {
			float f[3] = { 0, 0, 0 };
			parseFloats(line.c_str() + 3, f, 3);
			normals.emplace_back(f[0], f[1], f[2]);
		} else if (line.compare(0, 2, "v ") == 0) {
			float f[3] = { 0, 0, 0 };
			parseFloats(line.c_str() + 2, f, 3);
			positions.emplace_back(f[0], f[1], f[2]);
		} else if (line.compare(0, 2, "f ") == 0) {
			std::istringstream iss(line.substr(2));
			std::string token;
			std::vector<VERTEX_3D> face;
			while (iss >> token) {
				// "v/vt/vn" 形式のトークンを3つの整数へ分解する(欠けている要素は0)。
				int idx[3] = { 0, 0, 0 };
				const char* s = token.c_str();
				for (int k = 0; k < 3 && *s; ++k) {
					char* end = nullptr;
					idx[k] = static_cast<int>(std::strtol(s, &end, 10));
					s = (*end == '/') ? end + 1 : end;
				}
				const int vi = idx[0], ti = idx[1], ni = idx[2];
				if (vi < 1 || vi > static_cast<int>(positions.size())) continue;
				face.push_back(makeVertex(vi - 1,
					(ti >= 1 && ti <= static_cast<int>(uvs.size())) ? ti - 1 : -1,
					(ni >= 1 && ni <= static_cast<int>(normals.size())) ? ni - 1 : -1));
			}
			auto& dst = (currentWheel >= 0) ? wheelVertices[currentWheel] : (inLights ? lightsVertices : atlasVertices);
			for (size_t i = 1; i + 1 < face.size(); ++i) {
				dst.push_back(face[0]);
				dst.push_back(face[i]);
				dst.push_back(face[i + 1]);
			}
		}
	}

	if (atlasVertices.empty() && lightsVertices.empty() && wheelVertices.empty()) {
		std::cerr << "CarModel: no triangles in " << path << std::endl;
		return false;
	}

	m_vertices.clear();
	m_indices.clear();
	m_vertices.insert(m_vertices.end(), atlasVertices.begin(), atlasVertices.end());
	m_vertices.insert(m_vertices.end(), lightsVertices.begin(), lightsVertices.end());
	atlasIndexCount = static_cast<unsigned int>(atlasVertices.size());
	lightsIndexCount = static_cast<unsigned int>(lightsVertices.size());
	for (size_t i = 0; i < wheels.size(); ++i) {
		wheels[i].startIndex = static_cast<unsigned int>(m_vertices.size());
		wheels[i].indexCount = static_cast<unsigned int>(wheelVertices[i].size());
		m_vertices.insert(m_vertices.end(), wheelVertices[i].begin(), wheelVertices[i].end());
	}
	for (uint32_t i = 0; i < m_vertices.size(); ++i) {
		m_indices.push_back(i);
	}

	Vector3 mn(1e9f, 1e9f, 1e9f), mx(-1e9f, -1e9f, -1e9f);
	for (const auto& v : m_vertices) {
		mn = Vector3::Min(mn, v.Position);
		mx = Vector3::Max(mx, v.Position);
	}
	size = mx - mn;
	return true;
}

bool CarModel::EnsureLoaded()
{
	if (m_attempted) {
		return m_ready;
	}
	m_attempted = true;

	if (!m_mesh.LoadObj("assets/model/car.obj", m_atlasIndexCount, m_lightsIndexCount, m_modelSize, m_wheels)) {
		return false;
	}
	for (int i = 0; i < kVariantCount; ++i) {
		const std::string path = "assets/texture/car_atlas_" + std::to_string(i + 1) + ".png";
		if (!m_atlasTextures[i].Load(path)) {
			std::cerr << "CarModel: failed to load " << path << std::endl;
			return false;
		}
	}
	if (!m_emissionTexture.Load(std::string("assets/texture/car_emission.png"))) {
		std::cerr << "CarModel: failed to load car_emission.png" << std::endl;
		return false;
	}

	m_renderer.Init(m_mesh);
	m_shader.Create("shader/vertexLightingVS.hlsl", "shader/vertexLightingPS.hlsl");

	// テクスチャ色(パレット画像)をそのまま使うので、頂点色/マテリアル色は白寄り。シーンの光源は
	// vertexLightingVSの単純な平行光+環境光(0.2)で、Material.Ambientで環境光を底上げして影側が
	// 潰れないようにする。ライト部分は自己発光を足して明るく見せる。
	MATERIAL atlas{};
	atlas.Ambient = Color(1.6f, 1.6f, 1.6f, 1.0f);
	atlas.Diffuse = Color(0.95f, 0.95f, 0.95f, 1.0f);
	atlas.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
	atlas.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
	atlas.Shiness = 0.0f;
	atlas.TextureEnable = TRUE;
	m_atlasMaterial.Create(atlas);

	MATERIAL lights = atlas;
	lights.Emission = Color(0.55f, 0.55f, 0.55f, 0.0f);
	m_lightsMaterial.Create(lights);

	m_ready = true;
	return true;
}

//==============================================================================
// 車種(CarType.h)に合わせた描き方。
//   ・車体: 縦横比を保った一様スケール。屋根=当たり判定の上端、タイヤの底=地面(静止時)になる高さにする。
//     前後は、モデルのアーチ(前後のタイヤ中心の中点)が、車種の前後の車輪位置の中点に来るよう動かす。
//     幅と長さは当たり判定に合わせない(モデルは当たり判定より少し細く、長い)。
//   ・タイヤ: 車種のRocketSimの半径で丸く(一様スケールで)描き、前後の車輪位置に置く。底が地面に着く。
//     左右の位置はモデルのアーチに合わせる(車体の一様スケール後のモデルのタイヤ位置)。
// 見た目だけで、物理・接地判定には影響しない。
//==============================================================================
namespace {
	constexpr float kExhaustModelY = 0.40f;	// モデル座標(スケール前)での排気口(2本のマフラーの中心)の高さ。画像(後ろ・横)で見て合わせた(READMEの段階A)
}

CarModel::FitLayout CarModel::ComputeFitLayout(const CarTypeConfig& type) const
{
	FitLayout L;
	const float my = std::max(m_modelSize.y, 1e-4f);
	const float mz = std::max(m_modelSize.z, 1e-4f);
	const float drop = type.restCentre - type.height * 0.5f;	// 当たり判定の底から地面(静止時)まで
	const float s = (type.height + drop) / my;				// 屋根(当たり判定の上端)から地面まで
	L.bodyScale = s;
	L.bodyOffsetY = -(type.height * 0.5f + drop);
	L.groundY = L.bodyOffsetY;
	// アーチの中点: モデルの前後のタイヤ中心の中点(スケール前)。
	float frontZ = 0.0f, backZ = 0.0f;
	int frontCount = 0, backCount = 0;
	for (const Wheel& w : m_wheels) {
		if (w.front) { frontZ += w.pivot.z; ++frontCount; } else { backZ += w.pivot.z; ++backCount; }
	}
	if (frontCount > 0 && backCount > 0) {
		frontZ /= static_cast<float>(frontCount);
		backZ /= static_cast<float>(backCount);
		L.bodyOffsetZ = 0.5f * ((type.frontFwd + type.backFwd) - (frontZ + backZ) * s);
	}
	L.exhaust = Vector3(0.0f, L.bodyOffsetY + kExhaustModelY * s, -0.5f * mz * s + L.bodyOffsetZ);
	return L;
}

float CarModel::GetWheelVisualRadius(const CarTypeConfig& type) const
{
	if (!m_ready || m_wheels.empty()) {
		return 0.1f;
	}
	return 0.5f * (type.frontRadius + type.backRadius);
}

Vector3 CarModel::GetExhaustLocal(const CarTypeConfig& type) const
{
	return ComputeFitLayout(type).exhaust;
}

void CarModel::Draw(const Matrix4x4& carRotationAndPosition, const CarTypeConfig& type, int variant, float steerAngle, float spinAngle)
{
	if (!m_ready) {
		return;
	}
	variant = std::clamp(variant, 0, kVariantCount - 1);

	const FitLayout L = ComputeFitLayout(type);
	const Matrix4x4 bodyBase = Matrix4x4::CreateTranslation(0.0f, L.bodyOffsetY, L.bodyOffsetZ) * carRotationAndPosition;
	Matrix4x4 world = Matrix4x4::CreateScale(L.bodyScale) * bodyBase;

	m_shader.SetGPU();
	m_renderer.BeforeDraw();

	// 車体(タイヤとは別のサブセット。同じテクスチャ/マテリアル)
	m_atlasTextures[variant].SetGPU();
	m_atlasMaterial.Update();
	m_atlasMaterial.SetGPU();
	if (m_atlasIndexCount > 0) {
		Renderer::SetWorldMatrix(&world);
		m_renderer.DrawSubset(m_atlasIndexCount, 0, 0);
	}
	// タイヤ: タイヤ中心を原点にして、車軸(X)周りに転がし(spin)、前輪は縦(Y)軸周りに切る(steer)。
	// 一様スケールなので丸いまま。底が地面(L.groundY)に着くよう、中心は groundY + 半径。
	for (const Wheel& w : m_wheels) {
		if (w.indexCount == 0) continue;
		const float radius = w.front ? type.frontRadius : type.backRadius;
		const float f = radius / std::max(w.radius, 1e-4f);
		const float centreZ = w.front ? type.frontFwd : type.backFwd;
		const Vector3 centre(w.pivot.x * L.bodyScale, L.groundY + radius, centreZ);
		Matrix4x4 wheelWorld = Matrix4x4::CreateTranslation(-w.pivot) * Matrix4x4::CreateScale(f) * Matrix4x4::CreateRotationX(spinAngle);
		if (w.front) {
			wheelWorld = wheelWorld * Matrix4x4::CreateRotationY(steerAngle);
		}
		wheelWorld = wheelWorld * Matrix4x4::CreateTranslation(centre) * carRotationAndPosition;
		Renderer::SetWorldMatrix(&wheelWorld);
		m_renderer.DrawSubset(w.indexCount, w.startIndex, 0);
	}
	// ライト
	if (m_lightsIndexCount > 0) {
		Renderer::SetWorldMatrix(&world);
		m_emissionTexture.SetGPU();
		m_lightsMaterial.Update();
		m_lightsMaterial.SetGPU();
		m_renderer.DrawSubset(m_lightsIndexCount, m_atlasIndexCount, 0);
	}
}

bool CarModel::DrawDepth(const Matrix4x4& carRotationAndPosition, const CarTypeConfig& type, float steerAngle, float spinAngle)
{
	if (!m_ready) {
		return false;
	}
	// 行列は Draw と同じ式(変えるときは両方を同じに直すこと)。車体とライトは同じ行列で続けて描く。
	const FitLayout L = ComputeFitLayout(type);
	const Matrix4x4 bodyBase = Matrix4x4::CreateTranslation(0.0f, L.bodyOffsetY, L.bodyOffsetZ) * carRotationAndPosition;
	Matrix4x4 world = Matrix4x4::CreateScale(L.bodyScale) * bodyBase;

	m_renderer.BeforeDraw();
	int calls = 0;
	if (m_atlasIndexCount > 0) {
		Renderer::SetWorldMatrix(&world);
		m_renderer.DrawSubset(m_atlasIndexCount, 0, 0);
		++calls;
	}
	if (m_lightsIndexCount > 0) {
		Renderer::SetWorldMatrix(&world);
		m_renderer.DrawSubset(m_lightsIndexCount, m_atlasIndexCount, 0);
		++calls;
	}
	for (const Wheel& w : m_wheels) {
		if (w.indexCount == 0) continue;
		const float radius = w.front ? type.frontRadius : type.backRadius;
		const float f = radius / std::max(w.radius, 1e-4f);
		const float centreZ = w.front ? type.frontFwd : type.backFwd;
		const Vector3 centre(w.pivot.x * L.bodyScale, L.groundY + radius, centreZ);
		Matrix4x4 wheelWorld = Matrix4x4::CreateTranslation(-w.pivot) * Matrix4x4::CreateScale(f) * Matrix4x4::CreateRotationX(spinAngle);
		if (w.front) {
			wheelWorld = wheelWorld * Matrix4x4::CreateRotationY(steerAngle);
		}
		wheelWorld = wheelWorld * Matrix4x4::CreateTranslation(centre) * carRotationAndPosition;
		Renderer::SetWorldMatrix(&wheelWorld);
		m_renderer.DrawSubset(w.indexCount, w.startIndex, 0);
		++calls;
	}
	ShadowMap::Get().NoteCaster(calls);
	return calls > 0;
}
