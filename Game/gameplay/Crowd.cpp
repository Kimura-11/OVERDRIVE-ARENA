#include "Crowd.h"
#include "CrowdParams.h"
#include "Arena.h"
#include "ArenaBackdrop.h"
#include "GameEvents.h"
#include "../system/renderer.h"
#include "../system/Logger.h"
#include "../system/ShaderCache.h"
#include "../system/SceneTarget.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>

namespace {
	// shader/crowdVS.hlsl / crowdPS.hlsl の CrowdBuffer(b11)と同じ並び。
	struct CrowdCB {
		float camPos[3]; float time;
		float level[4];				// x=青のファン, y=オレンジのファン, z=どちらでもない
		float viewportH; float lodPixels; float minPixels; float brightness;
		float swayRad; float jumpHeight; float jumpRate; float idleArmRate;
		float facingClamp; float a2c; float farBlend; float colorOverride;
		float overrideColor[3]; float pad0;
		float avgColor[3]; float pad1;
		float sunDir[3]; float pad2;
	};
	static_assert(sizeof(CrowdCB) % 16 == 0, "constant buffer size must be a multiple of 16 bytes");

	constexpr int kCbSlot = 11;
	constexpr int kSrvSlot = 0;
	constexpr float kPi = 3.14159265f;

	// 乱数(xorshift32。種は固定なので、同じ入力なら毎回同じ並びになる)。
	struct Rng {
		uint32_t s;
		explicit Rng(uint32_t seed) : s(seed ? seed : 1u) {}
		float Next() {
			s ^= s << 13; s ^= s >> 17; s ^= s << 5;
			return static_cast<float>(s & 0xffffffu) / 16777216.0f;
		}
	};

	// 服の色(どれも少しくすませて、試合の画面より目立たないようにする)。
	const float kBluePalette[][3] = { { 0.10f, 0.36f, 0.78f }, { 0.18f, 0.48f, 0.86f }, { 0.08f, 0.24f, 0.58f }, { 0.30f, 0.56f, 0.88f } };
	const float kOrangePalette[][3] = { { 0.92f, 0.44f, 0.10f }, { 0.96f, 0.56f, 0.18f }, { 0.78f, 0.32f, 0.06f }, { 0.90f, 0.62f, 0.30f } };
	const float kNeutralPalette[][3] = {
		{ 0.82f, 0.82f, 0.80f }, { 0.45f, 0.45f, 0.47f }, { 0.12f, 0.12f, 0.13f }, { 0.66f, 0.13f, 0.13f },
		{ 0.16f, 0.46f, 0.22f }, { 0.82f, 0.72f, 0.18f }, { 0.38f, 0.20f, 0.52f }, { 0.13f, 0.17f, 0.30f },
	};
	template <size_t N>
	const float* Pick(const float (&palette)[N][3], float r) {
		const size_t i = std::min(static_cast<size_t>(r * N), N - 1);
		return palette[i];
	}
}

Crowd& Crowd::Get()
{
	static Crowd instance;
	return instance;
}

Crowd::LayoutInput Crowd::LayoutFromBackdrop(const ArenaBackdrop& backdrop, float goalDepth)
{
	LayoutInput in;
	in.gap = backdrop.StadiumGap;
	in.tiers = backdrop.StadiumTiers;
	in.rise = backdrop.StadiumTierRise;
	in.run = backdrop.StadiumTierRun;
	in.goalDepth = goalDepth;
	return in;
}

Crowd::LayoutStats Crowd::BuildLayout(const LayoutInput& in, const CrowdParams& p, std::vector<Person>& out)
{
	out.clear();
	LayoutStats st;
	// ArenaBackdrop::RebuildStadiumMesh と同じ式(段iの内側の半幅 base+i*run、上面の高さ (i+1)*rise)。
	const float baseX = Arena::FieldWidth * 0.5f + std::max(in.gap, 1.0f);
	const float baseZ = Arena::FieldDepth * 0.5f + std::max(in.goalDepth, 0.0f) + std::max(in.gap, 1.0f);
	const int tiers = std::clamp(in.tiers, 1, 16);
	const float rise = std::max(in.rise, 0.1f);
	const float run = std::max(in.run, 0.1f);
	const int rows = std::clamp(p.rowsPerTier, 1, 2);
	const float spacing = std::max(p.spacing, 0.2f);
	const float emptyRatio = std::clamp(p.emptySeatRatio, 0.0f, 0.95f);
	const float hMin = std::min(p.heightMin, p.heightMax);
	const float hMax = std::max(p.heightMin, p.heightMax);
	const float ratio = std::clamp(p.teamColorRatio, 0.0f, 1.0f);
	const float variation = std::clamp(p.colorVariation, 0.0f, 0.5f);

	Rng rng(20261130u);
	double colorSum[3] = {};
	bool first = true;
	for (int i = 0; i < tiers; ++i) {
		const float y = rise * (i + 1);
		for (int r = 0; r < rows; ++r) {
			const float depth = run * (0.1f + 0.8f * (r + 0.5f) / rows);	// 段の前の端からの距離
			const float a = baseX + run * i + depth;
			const float b = baseZ + run * i + depth;
			const float perim = 4.0f * (a + b);
			const int n = std::max(1, static_cast<int>(perim / spacing));
			const float step = perim / n;
			for (int k = 0; k < n; ++k) {
				const float jAlong = rng.Next();
				const float jDepth = rng.Next();
				const float rEmpty = rng.Next();
				const float rTeam = rng.Next();
				const float rColor = rng.Next();
				const float rBright = rng.Next();
				const float rHeight = rng.Next();
				const float rSeed = rng.Next();
				const float rThresh = rng.Next();
				const float rPhase = rng.Next();
				if (rEmpty < emptyRatio) {
					continue;
				}
				// 長方形の周を (a,-b)→(a,b)→(-a,b)→(-a,-b)→(a,-b) の順に回る。
				float u = (k + 0.5f + (jAlong - 0.5f) * 0.3f) * step;
				u = std::fmod(u + perim, perim);
				float x, z, nx, nz;	// nx,nz = 内向き(フィールド側)
				if (u < 2.0f * b) { x = a; z = -b + u; nx = -1.0f; nz = 0.0f; }
				else if ((u -= 2.0f * b) < 2.0f * a) { x = a - u; z = b; nx = 0.0f; nz = -1.0f; }
				else if ((u -= 2.0f * a) < 2.0f * b) { x = -a; z = b - u; nx = 1.0f; nz = 0.0f; }
				else { u -= 2.0f * b; x = -a + u; z = -b; nx = 0.0f; nz = 1.0f; }
				// 奥行きのずれ(段の上からはみ出さない範囲)。
				const float dj = std::clamp((jDepth - 0.5f) * 0.3f, 0.15f - depth, run - 0.15f - depth);
				x -= nx * dj;
				z -= nz * dj;
				// 向き: 辺の上はフィールドの方(内向き)、四隅の角の部分はアリーナの中心の方。
				float fx = nx, fz = nz;
				if (std::fabs(x) > baseX + run * i && std::fabs(z) > baseZ + run * i) {
					const float len = std::sqrt(x * x + z * z);
					fx = -x / len;
					fz = -z / len;
				}
				Person pr{};
				pr.pos[0] = x; pr.pos[1] = y; pr.pos[2] = z;
				pr.faceYaw = std::atan2(fx, fz);
				// チーム: 自陣(-Z)のゴール裏は青、+Z はオレンジが ratio の割合。サイドは z に沿って混ざる。
				const float bz = std::clamp(z / baseZ, -1.0f, 1.0f);
				const float pBlue = ratio * (1.0f - bz) * 0.5f;
				const float pOrange = ratio * (1.0f + bz) * 0.5f;
				int team = 2;
				if (rTeam < pBlue) team = 0;
				else if (rTeam < pBlue + pOrange) team = 1;
				const float* c = team == 0 ? Pick(kBluePalette, rColor) : (team == 1 ? Pick(kOrangePalette, rColor) : Pick(kNeutralPalette, rColor));
				const float bright = 1.0f + variation * (2.0f * rBright - 1.0f);
				for (int ch = 0; ch < 3; ++ch) {
					pr.color[ch] = std::clamp(c[ch] * bright, 0.0f, 1.0f);
					colorSum[ch] += pr.color[ch];
				}
				pr.height = hMin + (hMax - hMin) * rHeight;
				pr.seed = rSeed;
				pr.team = static_cast<float>(team);
				pr.threshold = 0.05f + 0.75f * rThresh;
				pr.phase = rPhase;
				out.push_back(pr);

				st.teamCount[team]++;
				const float ax = std::fabs(x), az = std::fabs(z);
				if (first) {
					st.minAbsX = st.maxAbsX = ax; st.minAbsZ = st.maxAbsZ = az; st.minY = st.maxY = y;
					first = false;
				} else {
					st.minAbsX = std::min(st.minAbsX, ax); st.maxAbsX = std::max(st.maxAbsX, ax);
					st.minAbsZ = std::min(st.minAbsZ, az); st.maxAbsZ = std::max(st.maxAbsZ, az);
					st.minY = std::min(st.minY, y); st.maxY = std::max(st.maxY, y);
				}
				if (ax < baseX && az < baseZ) {
					st.insideStands++;
				}
				// 足元の高さは、その人のいる段(内側の半幅から求める)の上面と同じはず。
				const float over = std::max(ax - baseX, az - baseZ);
				const int tierHere = std::clamp(static_cast<int>(std::floor(over / run)), 0, tiers - 1);
				if (std::fabs(y - rise * (tierHere + 1)) > 1e-3f) {
					st.offTier++;
				}
			}
		}
	}
	st.count = static_cast<int>(out.size());
	for (int ch = 0; ch < 3; ++ch) {
		st.avgColor[ch] = st.count > 0 ? static_cast<float>(colorSum[ch] / st.count) : 0.4f;
	}
	return st;
}

bool Crowd::EnsureGpu()
{
	if (m_gpuTried) {
		return m_gpuReady;
	}
	m_gpuTried = true;
	ID3D11Device* device = Renderer::GetDevice();
	if (!device) {
		m_stats.failed = true;
		return false;
	}
	// ダイアログを出さない経路で読む(ShaderCache。失敗は覚えず、次に作り直すときにもう一度試す)。
	auto compile = [](const wchar_t* path, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& code) {
		Microsoft::WRL::ComPtr<ID3DBlob> errors;
		if (!ShaderCache::Compile(path, "main", target, D3DCOMPILE_ENABLE_STRICTNESS, code, &errors)) {
			LOG_WARN("Crowd", "crowd shader load failed (%ls)%s%s; the crowd is not drawn", path, errors ? ": " : "",
				errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
			return false;
		}
		return true;
	};
	Microsoft::WRL::ComPtr<ID3DBlob> vsCode, psCode;
	bool ok = compile(L"shader/crowdVS.hlsl", "vs_5_0", vsCode) && compile(L"shader/crowdPS.hlsl", "ps_5_0", psCode)
		&& SUCCEEDED(device->CreateVertexShader(vsCode->GetBufferPointer(), vsCode->GetBufferSize(), nullptr, m_vs.GetAddressOf()))
		&& SUCCEEDED(device->CreatePixelShader(psCode->GetBufferPointer(), psCode->GetBufferSize(), nullptr, m_ps.GetAddressOf()));
	if (ok) {
		D3D11_BUFFER_DESC cbDesc{};
		cbDesc.ByteWidth = sizeof(CrowdCB);
		cbDesc.Usage = D3D11_USAGE_DEFAULT;
		cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		ok = SUCCEEDED(device->CreateBuffer(&cbDesc, nullptr, m_cb.GetAddressOf()));

		D3D11_BLEND_DESC blend{};
		blend.RenderTarget[0].BlendEnable = FALSE;
		blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		ok = ok && SUCCEEDED(device->CreateBlendState(&blend, m_blendOpaque.GetAddressOf()));
		blend.AlphaToCoverageEnable = TRUE;
		ok = ok && SUCCEEDED(device->CreateBlendState(&blend, m_blendA2C.GetAddressOf()));

		D3D11_DEPTH_STENCIL_DESC depth{};
		depth.DepthEnable = TRUE;
		depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
		ok = ok && SUCCEEDED(device->CreateDepthStencilState(&depth, m_depth.GetAddressOf()));

		D3D11_RASTERIZER_DESC raster{};
		raster.FillMode = D3D11_FILL_SOLID;
		raster.CullMode = D3D11_CULL_NONE;
		raster.DepthClipEnable = TRUE;
		ok = ok && SUCCEEDED(device->CreateRasterizerState(&raster, m_raster.GetAddressOf()));
	}
	if (!ok) {
		LOG_WARN("Crowd", "crowd is disabled (resource creation failed)");
		m_stats.failed = true;
		m_gpuReady = false;
		return false;
	}
	m_stats.gpuCreated++;
	m_stats.failed = false;
	m_gpuReady = true;
	return true;
}

void Crowd::RebuildIfNeeded(const LayoutInput& in)
{
	const CrowdParams& p = CrowdParams::Get();
	const std::vector<float> key = {
		in.gap, static_cast<float>(in.tiers), in.rise, in.run, in.goalDepth,
		p.spacing, static_cast<float>(p.rowsPerTier), p.emptySeatRatio, p.heightMin, p.heightMax, p.teamColorRatio, p.colorVariation,
	};
	if (key == m_builtKey && m_peopleSrv) {
		return;
	}
	m_builtKey = key;
	const LayoutStats st = BuildLayout(in, p, m_people);
	for (int ch = 0; ch < 3; ++ch) {
		m_avgColor[ch] = st.avgColor[ch];
	}
	m_peopleBuffer.Reset();
	m_peopleSrv.Reset();
	m_stats.people = st.count;
	m_stats.rebuilds++;
	if (m_people.empty()) {
		return;
	}
	ID3D11Device* device = Renderer::GetDevice();
	D3D11_BUFFER_DESC desc{};
	desc.ByteWidth = static_cast<UINT>(sizeof(Person) * m_people.size());
	desc.Usage = D3D11_USAGE_IMMUTABLE;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	desc.MiscFlags = D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;
	desc.StructureByteStride = sizeof(Person);
	D3D11_SUBRESOURCE_DATA init{};
	init.pSysMem = m_people.data();
	D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
	srv.Format = DXGI_FORMAT_UNKNOWN;
	srv.ViewDimension = D3D11_SRV_DIMENSION_BUFFER;
	srv.Buffer.FirstElement = 0;
	srv.Buffer.NumElements = static_cast<UINT>(m_people.size());
	if (FAILED(device->CreateBuffer(&desc, &init, m_peopleBuffer.GetAddressOf()))
		|| FAILED(device->CreateShaderResourceView(m_peopleBuffer.Get(), &srv, m_peopleSrv.GetAddressOf()))) {
		LOG_WARN("Crowd", "crowd instance buffer creation failed (%d people)", st.count);
		m_peopleBuffer.Reset();
		m_peopleSrv.Reset();
	}
}

void Crowd::Update(float deltaSeconds)
{
	if (m_reader < 0) {
		m_reader = GameEvents::AddReader();
		if (m_reader < 0) {
			LOG_WARN("Crowd", "no GameEvents reader left; the crowd does not react to events");
			m_reader = -2;	// 2度目以降は試さない
		}
	}
	const CrowdMood::Settings s = CrowdMood::Settings::FromParams(CrowdParams::Get());
	if (m_reader >= 0) {
		GameEvents::Event e;
		while (GameEvents::Pop(m_reader, e)) {
			m_mood.OnEvent(e, s);
			m_stats.eventsPopped++;
		}
	}
	m_mood.Advance(deltaSeconds, s);
	AdvanceClock(deltaSeconds);
}

float Crowd::LoudestLevel() const
{
	return std::max(m_mood.Level(0), std::max(m_mood.Level(1), m_mood.Level(2)));
}

void Crowd::AdvanceClock(float deltaSeconds)
{
	m_clock += std::clamp(deltaSeconds, 0.0f, 0.1f);
	if (m_clock > 86400.0) {
		m_clock -= 86400.0;
	}
}

void Crowd::ResetForNewScene()
{
	Crowd& c = Get();
	c.m_mood.Reset();
	if (c.m_reader >= 0) {
		GameEvents::Event e;
		while (GameEvents::Pop(c.m_reader, e)) {
		}
	}
}

void Crowd::Draw(const ArenaBackdrop& backdrop, float goalDepth, const Vector3& cameraPosition, float viewportHeight, bool idleOnly)
{
	const CrowdParams& p = CrowdParams::Get();
	if (!p.enabled || !backdrop.Enabled || !backdrop.StadiumEnabled) {
		return;
	}
	if (!EnsureGpu()) {
		return;
	}
	RebuildIfNeeded(LayoutFromBackdrop(backdrop, goalDepth));
	if (!m_peopleSrv) {
		return;
	}
	m_stats.draws++;
	if (idleOnly) {
		m_stats.idleDraws++;
	}

	CrowdCB cb{};
	cb.camPos[0] = cameraPosition.x; cb.camPos[1] = cameraPosition.y; cb.camPos[2] = cameraPosition.z;
	cb.time = static_cast<float>(m_clock);
	for (int g = 0; g < 3; ++g) {
		cb.level[g] = idleOnly ? 0.0f : m_mood.Level(g);
		m_stats.drawnLevel[g] = cb.level[g];
	}
	cb.viewportH = std::max(viewportHeight, 1.0f);
	cb.lodPixels = std::max(p.lodPixels, 0.5f);
	cb.minPixels = std::max(p.minPixels, 0.0f);
	cb.brightness = std::max(p.brightness, 0.0f);
	cb.swayRad = p.swayDegrees * kPi / 180.0f;
	cb.jumpHeight = std::max(p.jumpHeight, 0.0f);
	cb.jumpRate = std::max(p.jumpRateHz, 0.0f);
	cb.idleArmRate = std::clamp(p.idleArmRate, 0.0f, 1.0f);
	cb.facingClamp = std::clamp(p.facingClampDegrees, 0.0f, 90.0f) * kPi / 180.0f;
	const bool a2c = SceneTarget::Get().GetInfo().activeSamples > 1;
	m_stats.a2c = a2c;
	cb.a2c = a2c ? 1.0f : 0.0f;
	cb.farBlend = std::clamp(p.farColorBlend, 0.0f, 1.0f);
	cb.colorOverride = m_debug.colorOverride ? 1.0f : 0.0f;
	for (int ch = 0; ch < 3; ++ch) {
		cb.overrideColor[ch] = m_debug.color[ch];
		cb.avgColor[ch] = m_avgColor[ch];
	}
	const LIGHT light = Renderer::GetLight();
	Vector3 sun(-light.Direction.x, -light.Direction.y, -light.Direction.z);
	if (sun.LengthSquared() < 1e-8f) {
		sun = Vector3(0.0f, 1.0f, 0.0f);
	}
	sun.Normalize();
	cb.sunDir[0] = sun.x; cb.sunDir[1] = sun.y; cb.sunDir[2] = sun.z;

	if (m_debug.noDraw) {
		return;	// 描いたことにして描かない(テストが FAIL を出せることの確認用)
	}

	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	ctx->UpdateSubresource(m_cb.Get(), 0, nullptr, &cb, 0, 0);

	// 描画前の状態を保存し、描画後に必ず戻す(他の描画が使っている状態を壊さない)。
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
	Microsoft::WRL::ComPtr<ID3D11GeometryShader> savedGS;
	ctx->GSGetShader(savedGS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11Buffer> savedVsCb, savedPsCb;
	ctx->VSGetConstantBuffers(kCbSlot, 1, savedVsCb.GetAddressOf());
	ctx->PSGetConstantBuffers(kCbSlot, 1, savedPsCb.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> savedVsSrv;
	ctx->VSGetShaderResources(kSrvSlot, 1, savedVsSrv.GetAddressOf());

	ctx->IASetInputLayout(nullptr);
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
	ctx->VSSetShader(m_vs.Get(), nullptr, 0);
	ctx->PSSetShader(m_ps.Get(), nullptr, 0);
	ctx->GSSetShader(nullptr, nullptr, 0);
	ctx->VSSetConstantBuffers(kCbSlot, 1, m_cb.GetAddressOf());
	ctx->PSSetConstantBuffers(kCbSlot, 1, m_cb.GetAddressOf());
	ctx->VSSetShaderResources(kSrvSlot, 1, m_peopleSrv.GetAddressOf());
	ctx->OMSetBlendState(a2c ? m_blendA2C.Get() : m_blendOpaque.Get(), nullptr, 0xffffffff);
	ctx->OMSetDepthStencilState(m_depth.Get(), 0);
	ctx->RSSetState(m_raster.Get());
	ctx->DrawInstanced(4, static_cast<UINT>(m_people.size()), 0, 0);
	m_stats.drawCalls++;

	ctx->OMSetBlendState(savedBlend.Get(), savedBlendFactor, savedSampleMask);
	ctx->OMSetDepthStencilState(savedDepth.Get(), savedStencilRef);
	ctx->RSSetState(savedRaster.Get());
	ctx->IASetPrimitiveTopology(savedTopology);
	ctx->IASetInputLayout(savedLayout.Get());
	ctx->VSSetShader(savedVS.Get(), nullptr, 0);
	ctx->PSSetShader(savedPS.Get(), nullptr, 0);
	ctx->GSSetShader(savedGS.Get(), nullptr, 0);
	ctx->VSSetConstantBuffers(kCbSlot, 1, savedVsCb.GetAddressOf());
	ctx->PSSetConstantBuffers(kCbSlot, 1, savedPsCb.GetAddressOf());
	ctx->VSSetShaderResources(kSrvSlot, 1, savedVsSrv.GetAddressOf());
}

void Crowd::Release()
{
	if (!m_gpuTried) {
		return;
	}
	m_vs.Reset();
	m_ps.Reset();
	m_cb.Reset();
	m_peopleBuffer.Reset();
	m_peopleSrv.Reset();
	m_blendA2C.Reset();
	m_blendOpaque.Reset();
	m_depth.Reset();
	m_raster.Reset();
	m_builtKey.clear();
	m_gpuTried = false;
	m_gpuReady = false;
	m_stats.released++;
}

Crowd::Stats Crowd::GetStats() const
{
	Stats s = m_stats;
	s.reader = m_reader;
	s.clock = static_cast<float>(m_clock);
	return s;
}
