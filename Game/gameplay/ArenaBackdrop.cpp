#include "ArenaBackdrop.h"
#include "Arena.h"
#include "../system/renderer.h"
#include "../system/TuningStore.h"
#include "../system/Logger.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
	// 空のピクセルシェーダーの定数バッファ(b9)。shader/skyPS.hlsl の SkyBuffer と同じ並び。
	struct SkyConstants {
		float zenith[4];		// rgb, w: 勾配の指数
		float horizon[4];		// rgb, w: 地平線→地面の幅
		float ground[4];		// rgb
		float sunDirection[4];	// xyz: 太陽へ向かう単位ベクトル, w: 円盤の角半径のcos
		float sunColor[4];		// rgb: 円盤の色(強さ込み), w: グローの強さ
		float sunParams[4];		// x: グローの絞り, y: 太陽の有無, z: 縁のやわらかさ
	};
	static_assert(sizeof(SkyConstants) % 16 == 0, "constant buffer size must be a multiple of 16 bytes");

	// スタジアムの頂点を組み立てる。法線は面ごとに一定(フラットシェーディング)、頂点色は白(色はマテリアルで掛ける)。
	// 部品ごと(Group)にインデックスを分けておき、描画時にグループごとにマテリアルを替える。
	struct StadiumBuilder : CMesh {
		std::vector<uint32_t> groupIndices[5];

		// 4頂点の面。頂点の並びが時計回りでも反時計回りでも、法線nと合うように巻き方向を直す
		// (左手系・時計回りが表面。表から見て時計回りの三角形は、(p1-p0)x(p2-p0)が表側を向く)。
		void Quad(int group, const Vector3& a, const Vector3& b, const Vector3& c, const Vector3& d, const Vector3& n)
		{
			const uint32_t base = static_cast<uint32_t>(m_vertices.size());
			for (const Vector3* p : { &a, &b, &c, &d }) {
				VERTEX_3D v{};
				v.Position = *p;
				v.Normal = n;
				v.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
				v.TexCoord = Vector2(0.0f, 0.0f);
				m_vertices.push_back(v);
			}
			const bool flip = (b - a).Cross(c - a).Dot(n) < 0.0f;
			std::vector<uint32_t>& idx = groupIndices[group];
			if (!flip) {
				idx.insert(idx.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
			} else {
				idx.insert(idx.end(), { base, base + 2, base + 1, base, base + 3, base + 2 });
			}
		}

		// 箱(底面は描かない)。側面4つは sideGroup、上面は topGroup。
		void Box(int sideGroup, int topGroup, float x0, float y0, float z0, float x1, float y1, float z1)
		{
			if (x1 <= x0 || y1 <= y0 || z1 <= z0) {
				return;
			}
			Quad(sideGroup, Vector3(x1, y0, z0), Vector3(x1, y1, z0), Vector3(x1, y1, z1), Vector3(x1, y0, z1), Vector3(1, 0, 0));
			Quad(sideGroup, Vector3(x0, y0, z0), Vector3(x0, y0, z1), Vector3(x0, y1, z1), Vector3(x0, y1, z0), Vector3(-1, 0, 0));
			Quad(sideGroup, Vector3(x0, y0, z1), Vector3(x1, y0, z1), Vector3(x1, y1, z1), Vector3(x0, y1, z1), Vector3(0, 0, 1));
			Quad(sideGroup, Vector3(x0, y0, z0), Vector3(x0, y1, z0), Vector3(x1, y1, z0), Vector3(x1, y0, z0), Vector3(0, 0, -1));
			Quad(topGroup, Vector3(x0, y1, z0), Vector3(x0, y1, z1), Vector3(x1, y1, z1), Vector3(x1, y1, z0), Vector3(0, 1, 0));
		}

		// 長方形の輪(内側の半幅inX,inZ〜外側の半幅outX,outZ)を、重ならない4つの箱で作る。
		void Ring(int sideGroup, int topGroup, float inX, float inZ, float outX, float outZ, float y0, float y1)
		{
			Box(sideGroup, topGroup, inX, y0, -outZ, outX, y1, outZ);		// +X側(角を含む)
			Box(sideGroup, topGroup, -outX, y0, -outZ, -inX, y1, outZ);		// -X側(角を含む)
			Box(sideGroup, topGroup, -inX, y0, inZ, inX, y1, outZ);			// +Z側(角を除く)
			Box(sideGroup, topGroup, -inX, y0, -outZ, inX, y1, -inZ);		// -Z側(角を除く)
		}
	};
}

bool ArenaBackdrop::CreateGpuResources()
{
	ID3D11Device* device = Renderer::GetDevice();
	if (!device) {
		return false;
	}

	// --- 空 ---
	// 読み込みに失敗してもダイアログは出さず、ログに残して空だけ描かない(D3DCompileFromFileを直接呼ぶ。floorGrassPSと同じ方針)。
	// コンパイルは ShaderCache を通す(引数は D3DCompileFromFile を直接呼んでいたときと同じ。失敗は覚えない)。
	auto compile = [](const wchar_t* path, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& code) {
		Microsoft::WRL::ComPtr<ID3DBlob> errors;
		const HRESULT hr = ShaderCache::Compile(path, "main", target, D3DCOMPILE_ENABLE_STRICTNESS, code, &errors) ? S_OK : E_FAIL;
		if (FAILED(hr)) {
			LOG_WARN("Backdrop", "sky shader load failed (%ls)%s%s", path, errors ? ": " : "",
				errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
			return false;
		}
		return true;
	};
	Microsoft::WRL::ComPtr<ID3DBlob> vsCode;
	Microsoft::WRL::ComPtr<ID3DBlob> psCode;
	if (compile(L"shader/skyVS.hlsl", "vs_5_0", vsCode) && compile(L"shader/skyPS.hlsl", "ps_5_0", psCode)
		&& SUCCEEDED(device->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, m_skyVS.GetAddressOf()))
		&& SUCCEEDED(device->CreatePixelShader(psCode->GetBufferPointer(), psCode->GetBufferSize(), nullptr, m_skyPS.GetAddressOf()))) {
		D3D11_BUFFER_DESC cbDesc{};
		cbDesc.ByteWidth = sizeof(SkyConstants);
		cbDesc.Usage = D3D11_USAGE_DEFAULT;
		cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		D3D11_DEPTH_STENCIL_DESC depthDesc{};
		depthDesc.DepthEnable = TRUE;
		depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
		depthDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
		D3D11_RASTERIZER_DESC rasterDesc{};
		rasterDesc.FillMode = D3D11_FILL_SOLID;
		rasterDesc.CullMode = D3D11_CULL_NONE;
		rasterDesc.DepthClipEnable = TRUE;
		m_skyReady = SUCCEEDED(device->CreateBuffer(&cbDesc, nullptr, m_skyCB.GetAddressOf()))
			&& SUCCEEDED(device->CreateDepthStencilState(&depthDesc, m_skyDepth.GetAddressOf()))
			&& SUCCEEDED(device->CreateRasterizerState(&rasterDesc, m_skyRaster.GetAddressOf()));
	}
	if (!m_skyReady) {
		LOG_WARN("Backdrop", "sky is disabled (resource creation failed)");
	}

	// --- スタジアム(既存のvertexLightingシェーダー。マテリアルは自前) ---
	m_stadiumShader.Create("shader/vertexLightingVS.hlsl", "shader/vertexLightingPS.hlsl");
	MATERIAL mtrl{};
	mtrl.Ambient = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Shiness = 0.0f;
	mtrl.TextureEnable = FALSE;
	m_stadiumReady = m_stadiumMaterial.Create(mtrl);
	return true;
}

void ArenaBackdrop::RebuildStadiumMesh(float goalDepth)
{
	// アリーナの外形: X方向の半幅=FieldWidth/2、Z方向の半幅=FieldDepth/2 + ゴールネットの奥行き。その外側にStadiumGapだけ空けて最初の段を置く。
	const float baseX = Arena::FieldWidth * 0.5f + std::max(StadiumGap, 1.0f);
	const float baseZ = Arena::FieldDepth * 0.5f + std::max(goalDepth, 0.0f) + std::max(StadiumGap, 1.0f);
	const int tiers = std::clamp(StadiumTiers, 1, 16);
	const float rise = std::max(StadiumTierRise, 0.1f);
	const float run = std::max(StadiumTierRun, 0.1f);
	const float groundY = -2.0f;	// 地面より下まで伸ばして、斜めから見ても隙間を作らない(底面は描かない)

	StadiumBuilder b;

	// 段々の客席: 段iは内側の半幅 base+i*run〜base+(i+1)*run、高さは (i+1)*rise。側面=コンクリート、上面=座席。
	for (int i = 0; i < tiers; ++i) {
		b.Ring(kConcrete, kSeats, baseX + run * i, baseZ + run * i, baseX + run * (i + 1), baseZ + run * (i + 1), groundY, rise * (i + 1));
	}
	const float tierOutX = baseX + run * tiers;
	const float tierOutZ = baseZ + run * tiers;
	const float wallTop = rise * tiers + std::max(StadiumWallExtra, 0.0f);

	// 外壁(最上段の外側)。
	const float wallThickness = 1.5f;
	b.Ring(kConcrete, kConcrete, tierOutX, tierOutZ, tierOutX + wallThickness, tierOutZ + wallThickness, groundY, wallTop);

	// 屋根の縁: 外壁の上に載り、フィールド側へStadiumRoofOverhangだけ張り出す(薄い板)。
	const float overhang = std::clamp(StadiumRoofOverhang, 0.0f, run * tiers);
	b.Ring(kRoof, kRoof, tierOutX - overhang, tierOutZ - overhang, tierOutX + wallThickness, tierOutZ + wallThickness, wallTop, wallTop + 0.8f);

	// 四隅の照明塔: 柱+発光する照明の箱。
	const float towerX = tierOutX + wallThickness + 7.0f;
	const float towerZ = tierOutZ + wallThickness + 7.0f;
	const float towerH = std::max(StadiumTowerHeight, 5.0f);
	for (int sx = -1; sx <= 1; sx += 2) {
		for (int sz = -1; sz <= 1; sz += 2) {
			const float cx = towerX * sx;
			const float cz = towerZ * sz;
			b.Box(kTower, kTower, cx - 0.6f, groundY, cz - 0.6f, cx + 0.6f, towerH, cz + 0.6f);
			b.Box(kLamp, kLamp, cx - 3.5f, towerH, cz - 3.5f, cx + 3.5f, towerH + 3.0f, cz + 3.5f);
		}
	}

	// 全グループのインデックスを1本にまとめ、グループごとの範囲を覚える。
	std::vector<unsigned int> all;
	for (int g = 0; g < kGroupCount; ++g) {
		m_groupStart[g] = static_cast<unsigned int>(all.size());
		m_groupCount[g] = static_cast<unsigned int>(b.groupIndices[g].size());
		all.insert(all.end(), b.groupIndices[g].begin(), b.groupIndices[g].end());
	}
	struct Upload : CMesh {
		void Set(const std::vector<VERTEX_3D>& v, const std::vector<unsigned int>& i) { m_vertices = v; m_indices = i; }
	} upload;
	upload.Set(b.GetVertices(), all);
	m_stadiumMesh.Init(upload);
}

void ArenaBackdrop::DrawSky()
{
	if (!m_skyReady) {
		return;
	}
	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

	// 太陽の方向は平行光源の逆向き(光の進む向きの反対=太陽のある向き)。
	const LIGHT light = Renderer::GetLight();
	Vector3 sunDir(-light.Direction.x, -light.Direction.y, -light.Direction.z);
	if (sunDir.LengthSquared() < 1e-8f) {
		sunDir = Vector3(0.0f, 1.0f, 0.0f);
	}
	sunDir.Normalize();

	const float radius = std::clamp(SunSizeDegrees, 0.05f, 30.0f) * 3.14159265f / 180.0f;
	SkyConstants cb{};
	for (int i = 0; i < 3; ++i) {
		cb.zenith[i] = SkyZenithColor[i];
		cb.horizon[i] = SkyHorizonColor[i];
		cb.ground[i] = SkyGroundColor[i];
		cb.sunColor[i] = SunColor[i] * SunIntensity;
	}
	cb.zenith[3] = SkyZenithPower;
	cb.horizon[3] = SkyHorizonBlend;
	cb.sunDirection[0] = sunDir.x;
	cb.sunDirection[1] = sunDir.y;
	cb.sunDirection[2] = sunDir.z;
	cb.sunDirection[3] = std::cos(radius);
	cb.sunColor[3] = SunGlowIntensity;
	cb.sunParams[0] = SunGlowPower;
	cb.sunParams[1] = SunEnabled ? 1.0f : 0.0f;
	cb.sunParams[2] = 0.0005f;
	ctx->UpdateSubresource(m_skyCB.Get(), 0, nullptr, &cb, 0, 0);

	ctx->IASetInputLayout(nullptr);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	ctx->VSSetShader(m_skyVS.Get(), nullptr, 0);
	ctx->PSSetShader(m_skyPS.Get(), nullptr, 0);
	ctx->PSSetConstantBuffers(9, 1, m_skyCB.GetAddressOf());
	ctx->OMSetDepthStencilState(m_skyDepth.Get(), 0);
	ctx->RSSetState(m_skyRaster.Get());
	ctx->OMSetBlendState(nullptr, nullptr, 0xffffffff);	// ブレンドなし(上書き)
	ctx->Draw(3, 0);
}

void ArenaBackdrop::Draw(float goalDepth)
{
	if (!Enabled) {
		return;
	}
	if (!m_gpuTried) {
		m_gpuTried = true;
		CreateGpuResources();
	}
	const bool drawStadium = StadiumEnabled && m_stadiumReady;
	if (!drawStadium && !m_skyReady) {
		return;
	}

	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

	// 描画前の状態を保存し、描画後に必ず戻す(他の描画が使っている状態・マテリアルを壊さない)。
	Microsoft::WRL::ComPtr<ID3D11BlendState> savedBlend;
	float savedBlendFactor[4] = {};
	UINT savedSampleMask = 0xffffffff;
	ctx->OMGetBlendState(savedBlend.GetAddressOf(), savedBlendFactor, &savedSampleMask);
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> savedDepth;
	UINT savedStencilRef = 0;
	ctx->OMGetDepthStencilState(savedDepth.GetAddressOf(), &savedStencilRef);
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> savedRaster;
	ctx->RSGetState(savedRaster.GetAddressOf());
	D3D11_PRIMITIVE_TOPOLOGY savedTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	ctx->IAGetPrimitiveTopology(&savedTopology);
	Microsoft::WRL::ComPtr<ID3D11InputLayout> savedLayout;
	ctx->IAGetInputLayout(savedLayout.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11VertexShader> savedVS;
	ctx->VSGetShader(savedVS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11PixelShader> savedPS;
	ctx->PSGetShader(savedPS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11Buffer> savedVsMaterial;	// マテリアルの定数バッファ(b3)
	ctx->VSGetConstantBuffers(3, 1, savedVsMaterial.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11Buffer> savedPsMaterial;
	ctx->PSGetConstantBuffers(3, 1, savedPsMaterial.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11Buffer> savedPsSky;		// b9(空で使う。ほかに使う描画は無いが念のため戻す)
	ctx->PSGetConstantBuffers(9, 1, savedPsSky.GetAddressOf());

	if (drawStadium) {
		// スタジアム(不透明。深度を書く)。形が変わるときだけメッシュを作り直す。
		GeometryKey key;
		key.goalDepth = goalDepth;
		key.gap = StadiumGap;
		key.tiers = StadiumTiers;
		key.rise = StadiumTierRise;
		key.run = StadiumTierRun;
		key.wallExtra = StadiumWallExtra;
		key.roofOverhang = StadiumRoofOverhang;
		key.towerHeight = StadiumTowerHeight;
		if (!(key == m_builtKey)) {
			RebuildStadiumMesh(goalDepth);
			m_builtKey = key;
		}

		Matrix4x4 identity = Matrix4x4::Identity;
		Renderer::SetWorldMatrix(&identity);
		m_stadiumShader.SetGPU();
		m_stadiumMesh.BeforeDraw();

		// 環境光の底上げは、このスタジアム専用のマテリアルのAmbientだけで行う(Light.Ambientは触らない)。
		const float ambient = std::max(StadiumAmbient, 0.0f);
		const auto setMaterial = [&](const float color[3], bool lamp) {
			MATERIAL m{};
			if (lamp) {
				m.Ambient = Color(0.0f, 0.0f, 0.0f, 1.0f);
				m.Diffuse = Color(0.0f, 0.0f, 0.0f, 1.0f);
				m.Emission = Color(color[0] * StadiumLampIntensity, color[1] * StadiumLampIntensity, color[2] * StadiumLampIntensity, 0.0f);
			} else {
				m.Ambient = Color(color[0] * ambient, color[1] * ambient, color[2] * ambient, 1.0f);
				m.Diffuse = Color(color[0], color[1], color[2], 1.0f);
				m.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
			}
			m.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
			m.Shiness = 0.0f;
			m.TextureEnable = FALSE;
			m_stadiumMaterial.SetMaterial(m);
		};
		const float* colors[kGroupCount] = { StadiumConcreteColor, StadiumSeatColor, StadiumRoofColor, StadiumTowerColor, StadiumLampColor };
		for (int g = 0; g < kGroupCount; ++g) {
			if (m_groupCount[g] == 0) {
				continue;
			}
			setMaterial(colors[g], g == kLamp);
			m_stadiumMesh.DrawSubset(m_groupCount[g], m_groupStart[g], 0);
		}
	}

	// 空(最遠。隠れていない画素だけ)。スタジアムの後に描くので、スタジアムに隠れた画素はearly-Zで省かれる。
	DrawSky();

	// 状態を戻す。
	ctx->OMSetBlendState(savedBlend.Get(), savedBlendFactor, savedSampleMask);
	ctx->OMSetDepthStencilState(savedDepth.Get(), savedStencilRef);
	ctx->RSSetState(savedRaster.Get());
	ctx->IASetPrimitiveTopology(savedTopology);
	ctx->IASetInputLayout(savedLayout.Get());
	ctx->VSSetShader(savedVS.Get(), nullptr, 0);
	ctx->PSSetShader(savedPS.Get(), nullptr, 0);
	ctx->VSSetConstantBuffers(3, 1, savedVsMaterial.GetAddressOf());
	ctx->PSSetConstantBuffers(3, 1, savedPsMaterial.GetAddressOf());
	ctx->PSSetConstantBuffers(9, 1, savedPsSky.GetAddressOf());
}

void ArenaBackdrop::DrawTuningUI()
{
	Tune::Checkbox("BackdropEnabled(背景全体。オフなら従来と同じ)", &Enabled);

	if (Tune::TreeNode("空")) {
		Tune::ColorEdit3("ZenithColor(真上)", SkyZenithColor);
		Tune::ColorEdit3("HorizonColor(地平線)", SkyHorizonColor);
		Tune::ColorEdit3("GroundColor(地平線より下)", SkyGroundColor);
		Tune::SliderFloat("ZenithPower", &SkyZenithPower, 0.1f, 2.0f);
		Tune::SliderFloat("HorizonBlend", &SkyHorizonBlend, 0.01f, 0.5f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("太陽")) {
		Tune::Text("方向はシーンの平行光源の逆向き(連動。ここでは変えない)");
		Tune::Checkbox("SunEnabled", &SunEnabled);
		Tune::SliderFloat("SunSize(度)", &SunSizeDegrees, 0.3f, 12.0f);
		Tune::SliderFloat("SunIntensity", &SunIntensity, 0.0f, 3.0f);
		Tune::ColorEdit3("SunColor", SunColor);
		Tune::SliderFloat("SunGlowIntensity", &SunGlowIntensity, 0.0f, 2.0f);
		Tune::SliderFloat("SunGlowPower", &SunGlowPower, 2.0f, 200.0f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("スタジアム")) {
		Tune::Checkbox("StadiumEnabled", &StadiumEnabled);
		Tune::SliderFloat("Gap(アリーナから最初の段まで)", &StadiumGap, 4.0f, 30.0f);
		Tune::SliderInt("Tiers(段数)", &StadiumTiers, 1, 16);
		Tune::SliderFloat("TierRise(1段の高さ)", &StadiumTierRise, 0.5f, 5.0f);
		Tune::SliderFloat("TierRun(1段の奥行き)", &StadiumTierRun, 0.5f, 6.0f);
		Tune::SliderFloat("WallExtra(外壁の追加の高さ)", &StadiumWallExtra, 0.0f, 20.0f);
		Tune::SliderFloat("RoofOverhang(屋根の張り出し)", &StadiumRoofOverhang, 0.0f, 20.0f);
		Tune::SliderFloat("TowerHeight(照明塔の高さ)", &StadiumTowerHeight, 10.0f, 80.0f);
		Tune::SliderFloat("Ambient(環境光の底上げ)", &StadiumAmbient, 0.0f, 5.0f);
		Tune::ColorEdit3("ConcreteColor", StadiumConcreteColor);
		Tune::ColorEdit3("SeatColor", StadiumSeatColor);
		Tune::ColorEdit3("RoofColor", StadiumRoofColor);
		Tune::ColorEdit3("TowerColor", StadiumTowerColor);
		Tune::ColorEdit3("LampColor", StadiumLampColor);
		Tune::SliderFloat("LampIntensity", &StadiumLampIntensity, 0.0f, 3.0f);
		Tune::TreePop();
	}
}
