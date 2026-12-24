#include "BallModel.h"
#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <vector>
#include "../system/renderer.h"
#include "../system/MipTexture.h"
#include "../system/Logger.h"
#include "../system/ShadowMap.h"
#include <d3dcompiler.h>

namespace {
	// SphereDrawer.cppのkSphereAmbientと同じ値。shadingStrength=1のとき、手続き生成の球と同じ明るさの配分になる。
	constexpr float kBallAmbient = 2.5f;

	// shader/ballGoalLinePS.hlsl の BallGoalLineBuffer(b13)と同じ並び。
	struct alignas(16) GoalLineCB {
		float plane[4];		// x: 面の z(符号つき), y: 灰色にする側(+1/-1)
		float grey[4];		// x: 混ぜる割合, y: 灰色の中心の明るさ, z: コントラスト, w: 検査用の1色で塗る(1)/塗らない(0)
		float line[4];		// x: 線の太さの半分[m], y: 濃さ, w: 最小の太さ[px]
		float lineColor[4];
		float testColor[4];
	};
	constexpr UINT kGoalLineCbSlot = 13;
}

BallModel& BallModel::Get()
{
	static BallModel instance;
	return instance;
}

bool BallModel::ModelMesh::LoadObj(const std::string& path)
{
	std::ifstream ifs(path);
	if (!ifs) {
		std::cerr << "BallModel: failed to open " << path << std::endl;
		return false;
	}

	std::vector<Vector3> positions;
	std::vector<Vector2> uvs;
	std::vector<Vector3> normals;

	auto parseFloats = [](const char* s, float* out, int n) {
		char* end = nullptr;
		for (int i = 0; i < n; ++i) {
			out[i] = std::strtof(s, &end);
			s = end;
		}
	};

	m_vertices.clear();
	m_indices.clear();

	std::string line;
	while (std::getline(ifs, line)) {
		if (line.size() < 2 || line[0] == '#') continue;
		if (line.compare(0, 3, "vt ") == 0) {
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
				if (idx[0] < 1 || idx[0] > static_cast<int>(positions.size())) continue;
				VERTEX_3D v{};
				v.Position = positions[idx[0] - 1];
				v.TexCoord = (idx[1] >= 1 && idx[1] <= static_cast<int>(uvs.size())) ? uvs[idx[1] - 1] : Vector2(0.0f, 0.0f);
				v.Normal = (idx[2] >= 1 && idx[2] <= static_cast<int>(normals.size())) ? normals[idx[2] - 1] : Vector3(0.0f, 1.0f, 0.0f);
				v.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
				for (int i = 0; i < 4; ++i) { v.BoneIndex[i] = 0; v.BoneWeight[i] = 0.0f; }
				face.push_back(v);
			}
			for (size_t i = 1; i + 1 < face.size(); ++i) {
				m_vertices.push_back(face[0]);
				m_vertices.push_back(face[i]);
				m_vertices.push_back(face[i + 1]);
			}
		}
	}

	if (m_vertices.empty()) {
		std::cerr << "BallModel: no triangles in " << path << std::endl;
		return false;
	}
	for (uint32_t i = 0; i < m_vertices.size(); ++i) {
		m_indices.push_back(i);
	}
	return true;
}

bool BallModel::EnsureLoaded()
{
	if (m_attempted) {
		return m_ready;
	}
	m_attempted = true;

	if (!m_mesh.LoadObj("assets/model/ball.obj")) {
		return false;
	}
	// ミップマップつきで読む(共通のCTextureは触らず、system/MipTexture.hの関数を使う)。
	MipTextureInfo texInfo;
	if (!LoadTextureWithMips("assets/texture/ball_albedo.png", m_srv, &texInfo)) {
		return false;
	}
	m_texWidth = texInfo.width;
	m_texHeight = texInfo.height;
	m_mipLevels = texInfo.mipLevels;

	m_renderer.Init(m_mesh);
	m_vertexCount = static_cast<unsigned int>(m_mesh.GetVertices().size());
	LOG_INFO("BallModel", "loaded: %u vertices, texture %dx%d, %d mip levels", m_vertexCount, m_texWidth, m_texHeight, m_mipLevels);
	m_shader.Create("shader/vertexLightingVS.hlsl", "shader/vertexLightingPS.hlsl");

	MATERIAL mtrl{};
	mtrl.Ambient = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Shiness = 0.0f;
	mtrl.TextureEnable = TRUE;
	m_material.Create(mtrl);

	m_ready = true;
	return true;
}

bool BallModel::EnsureSplitGpu()
{
	if (m_splitTried) {
		return m_splitReady;
	}
	m_splitTried = true;
	BallGoalLine::Stats& st = BallGoalLine::MutableStats();
	ID3D11Device* device = Renderer::GetDevice();

	// ダイアログを出さない経路で読む(ShaderCache。床の芝・BallMarker と同じ)。失敗したら警告を1回出し、今の描き方のまま。
	Microsoft::WRL::ComPtr<ID3DBlob> vsCode;
	Microsoft::WRL::ComPtr<ID3DBlob> psCode;
	Microsoft::WRL::ComPtr<ID3DBlob> errors;
	bool ok = ShaderCache::Compile(L"shader/ballGoalLineVS.hlsl", "main", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, vsCode, &errors)
		&& SUCCEEDED(device->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, m_splitVS.GetAddressOf()));
	if (ok) {
		errors.Reset();
		ok = ShaderCache::Compile(L"shader/ballGoalLinePS.hlsl", "main", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, psCode, &errors)
			&& SUCCEEDED(device->CreatePixelShader(psCode->GetBufferPointer(), psCode->GetBufferSize(), nullptr, m_splitPS.GetAddressOf()));
	}
	if (ok) {
		D3D11_BUFFER_DESC cbDesc{};
		cbDesc.ByteWidth = sizeof(GoalLineCB);
		cbDesc.Usage = D3D11_USAGE_DEFAULT;
		cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		ok = SUCCEEDED(device->CreateBuffer(&cbDesc, nullptr, m_splitCB.GetAddressOf()));
	}
	if (!ok) {
		LOG_WARN("BallModel", "ball goal line shader load failed (shader/ballGoalLineVS.hlsl / ballGoalLinePS.hlsl); drawing the ball as before%s%s",
			errors ? ": " : "", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
		m_splitVS.Reset();
		m_splitPS.Reset();
		m_splitCB.Reset();
		st.shaderFailed = true;
		m_splitReady = false;
		return false;
	}
	st.gpuCreated++;
	LOG_INFO("BallModel", "created the ball goal line shaders (#%d)", st.gpuCreated);
	m_splitReady = true;
	return true;
}

void BallModel::Draw(float radius, const Vector3& position, const Quaternion& rotation, Color tint, float shadingStrength,
	const BallGoalLine::Gate* split)
{
	if (!m_ready) {
		return;
	}

	// 陰影の強さの式はSphereDrawerDrawShadedと同じ。vertexLightingVSの色は
	//   頂点色*Material.Diffuse*(平行光の当たり具合*Light.Diffuse) + 頂点色*Material.Ambient*Light.Ambient
	// なので、平行光の項をs倍し、環境光の項で「(1-s)の一様な色」を補えば、s=0で全面が同じ明るさ(テクスチャ色そのまま)、
	// s=1で平行光の陰影つきになる(ピクセルシェーダーはその明るさにテクスチャ色を掛ける)。
	const float s = std::clamp(shadingStrength, 0.0f, 1.0f);
	const float lightAmbient = std::max(Renderer::GetLight().Ambient.x, 0.01f);
	const float flat = (1.0f - s) / lightAmbient;

	Matrix4x4 world = Matrix4x4::CreateScale(radius) * Matrix4x4::CreateFromQuaternion(rotation) * Matrix4x4::CreateTranslation(position);
	Renderer::SetWorldMatrix(&world);

	m_material.SetDiffuse(Color(tint.x * s, tint.y * s, tint.z * s, tint.w));
	m_material.SetAmbient(Color(tint.x * flat + s * kBallAmbient, tint.y * flat + s * kBallAmbient, tint.z * flat + s * kBallAmbient, 1.0f));
	m_material.Update();

	m_shader.SetGPU();
	m_material.SetGPU();
	Renderer::GetDeviceContext()->PSSetShaderResources(0, 1, m_srv.GetAddressOf());
	if (split == nullptr || !EnsureSplitGpu()) {
		if (split != nullptr) {
			BallGoalLine::MutableStats().fallbackDraws++;
		}
		m_renderer.Draw();	// 今までの描き方(ゴールラインに触れていないとき・シェーダーが無いとき)
		return;
	}

	// ゴールラインの面で切った灰色の表示(2026-12-07)。入力レイアウト・マテリアル・テクスチャは上の今の設定のまま、
	// 頂点・ピクセルシェーダーだけを差し替えて描き、描いた後に元へ戻す(PS の b13 も)。
	const BallGoalLineParams& p = BallGoalLineParams::Get();
	const BallGoalLine::DebugOverrides& dbg = BallGoalLine::Debug();
	GoalLineCB cb{};
	cb.plane[0] = split->planeZ;
	cb.plane[1] = split->side;
	cb.grey[0] = std::clamp(p.greyAmount, 0.0f, 1.0f);
	cb.grey[1] = p.greyLevel;
	cb.grey[2] = p.greyContrast;
	cb.grey[3] = dbg.greyColorOverride ? 1.0f : 0.0f;
	cb.line[0] = split->lineHalfWidth;
	cb.line[1] = std::clamp(p.lineOpacity, 0.0f, 1.0f);
	cb.line[3] = std::max(0.0f, p.lineMinPixels);
	const float* lineCol = dbg.lineColorOverride ? dbg.lineColor : p.lineColor;
	for (int i = 0; i < 3; ++i) {
		cb.lineColor[i] = lineCol[i];
		cb.testColor[i] = dbg.greyColor[i];
	}
	cb.lineColor[3] = 1.0f;
	cb.testColor[3] = 1.0f;

	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	Microsoft::WRL::ComPtr<ID3D11VertexShader> savedVS;
	ctx->VSGetShader(savedVS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11PixelShader> savedPS;
	ctx->PSGetShader(savedPS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11Buffer> savedCb;
	ctx->PSGetConstantBuffers(kGoalLineCbSlot, 1, savedCb.GetAddressOf());

	ctx->UpdateSubresource(m_splitCB.Get(), 0, nullptr, &cb, 0, 0);
	ctx->VSSetShader(m_splitVS.Get(), nullptr, 0);
	ctx->PSSetShader(m_splitPS.Get(), nullptr, 0);
	ctx->PSSetConstantBuffers(kGoalLineCbSlot, 1, m_splitCB.GetAddressOf());
	m_renderer.Draw();
	BallGoalLine::MutableStats().splitDraws++;

	ctx->VSSetShader(savedVS.Get(), nullptr, 0);
	ctx->PSSetShader(savedPS.Get(), nullptr, 0);
	ctx->PSSetConstantBuffers(kGoalLineCbSlot, 1, savedCb.GetAddressOf());
}

void BallModel::DrawDepth(float radius, const Vector3& position, const Quaternion& rotation)
{
	if (!m_ready) {
		return;
	}
	Matrix4x4 world = Matrix4x4::CreateScale(radius) * Matrix4x4::CreateFromQuaternion(rotation) * Matrix4x4::CreateTranslation(position);	// Draw と同じ式
	Renderer::SetWorldMatrix(&world);
	m_renderer.Draw();
	ShadowMap::Get().NoteCaster(1);
}
