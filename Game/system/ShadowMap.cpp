#include "ShadowMap.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <d3dcompiler.h>
#include "renderer.h"
#include "ShaderCache.h"
#include "TuningStore.h"
#include "GpuProfiler.h"
#include "RenderSettings.h"
#include "Logger.h"
#include "imgui/imgui.h"
#ifdef _DEBUG
#include "DebugDraw3D.h"
#endif

// このファイルの文字列(Tune:: のラベル・ログ・ImGui の表示)は英数字だけ。Game.vcxproj のファイル単位の文字コードの設定は要らない。
// Debug の道具(PCF off・シャドウマップの表示・光源の範囲の線)は Debug ビルドだけ効き、保存しない(ブルームの ShowGlowBuffer と同じ扱い)。

using namespace DirectX;

namespace {
	ShadowMap::Params s_params;
	ShadowMap::DebugTools s_tools;		// Debug の道具(保存しない。Debug ビルドだけ効く)
	bool s_settingsLoaded = false;

	// 影のパスの頂点の形式(CShader / CachedShader と同じ6要素。影の頂点シェーダーは位置だけを読む)。
	const D3D11_INPUT_ELEMENT_DESC kLayout[] = {
		{ "POSITION",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "NORMAL",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "COLOR",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "TEXCOORD",   0, DXGI_FORMAT_R32G32_FLOAT,       0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "BONEINDEX",  0, DXGI_FORMAT_R32G32B32A32_SINT,  0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		{ "BONEWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
	};

	// shader/shadowReceive.hlsl の ShadowBuffer(b12)と同じ並び。
	struct ShadowCB {
		Matrix4x4 viewProj;		// 転置して入れる(Renderer の行列と同じ)
		float params[4];		// x: 1/大きさ、y: 濃さ、z: 3×3 か(0/1)、w: 法線方向のずらし
		float params2[4];		// x: 使わない(0)、y: 検証用の色(0/1)
		float debugColor[4];
	};
	static_assert(sizeof(ShadowCB) % 16 == 0, "constant buffer size must be a multiple of 16");

	constexpr int kCbSlot = 12;
	constexpr int kSrvSlot = 3;
	constexpr int kSamplerSlot = 1;
	constexpr float kEyeDistance = 1000.0f;	// 光源のカメラの位置(アリーナの中心から光の来る向きへ)。平行投影なので値は範囲に影響しない

	Vector3 Transform(const Vector3& p, const Matrix4x4& m)
	{
		return Vector3::Transform(p, m);
	}

#ifdef _DEBUG
	// デバッグ表示(シャドウマップの灰色の濃淡)。ImGui の画像の前後で、ピクセルシェーダーを差し替える(名札と同じやり方)。
	float s_debugLow = 0.0f;
	float s_debugHigh = 1.0f;
	ID3D11PixelShader* s_debugPS = nullptr;
	ID3D11Buffer* s_debugCb = nullptr;
	ID3D11Buffer* s_debugPrevCb = nullptr;

	void DebugBeginCallback(const ImDrawList*, const ImDrawCmd*)
	{
		ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
		if (!ctx || !s_debugPS || !s_debugCb) {
			return;
		}
		D3D11_MAPPED_SUBRESOURCE mapped;
		if (FAILED(ctx->Map(s_debugCb, 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
			return;
		}
		float* p = static_cast<float*>(mapped.pData);
		p[0] = s_debugLow;
		p[1] = s_debugHigh;
		p[2] = 0.0f;
		p[3] = 0.0f;
		ctx->Unmap(s_debugCb, 0);
		ctx->PSGetConstantBuffers(0, 1, &s_debugPrevCb);
		ctx->PSSetConstantBuffers(0, 1, &s_debugCb);
		ctx->PSSetShader(s_debugPS, nullptr, 0);
	}

	void DebugEndCallback(const ImDrawList*, const ImDrawCmd*)
	{
		ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
		if (!ctx) {
			return;
		}
		ctx->PSSetConstantBuffers(0, 1, &s_debugPrevCb);
		if (s_debugPrevCb) {
			s_debugPrevCb->Release();
			s_debugPrevCb = nullptr;
		}
	}
#endif
}

ShadowMap& ShadowMap::Get()
{
	static ShadowMap s_instance;
	return s_instance;
}

ShadowMap::Params& ShadowMap::Settings()
{
	return s_params;
}

ShadowMap::DebugTools& ShadowMap::Tools()
{
	return s_tools;
}

int ShadowMap::SizeForQuality(int quality)
{
	switch (quality) {
	case 1: return 1024;
	case 2: return 2048;
	case 3: return 4096;
	default: return 0;
	}
}

bool ShadowMap::Enabled() const
{
	return RenderSettings::GetShadowQuality() > 0;
}

void ShadowMap::DrawTuningUI()
{
	// 保存する項目(Shadow.ini。キーは「Shadow/ラベル」)。ラベル(=保存キー)は変えないこと。
	if (Tune::TreeNodeEx("Shadow", ImGuiTreeNodeFlags_DefaultOpen)) {
		Tune::SliderFloat("RangeMargin (m)", &s_params.rangeMargin, 0.0f, 5.0f, "%.2f");
		Tune::SliderInt("DepthBias", &s_params.depthBias, 0, 5000);
		Tune::SliderFloat("SlopeScaledDepthBias", &s_params.slopeBias, 0.0f, 8.0f, "%.2f");
		Tune::SliderFloat("NormalOffset (m)", &s_params.normalOffset, 0.0f, 0.3f, "%.3f");
		Tune::SliderFloat("Strength", &s_params.strength, 0.0f, 1.0f, "%.2f");
		Tune::TreePop();
	}
	// 品質は設定画面(グラフィックのタブ「影」)の値。ここでは今の値を出すだけ。Debug の道具は Draw のときだけ ImGui で直接描く(保存・読み込みの対象にならない)。
	if (Tune::GetMode() == Tune::Mode::Draw) {
		ImGui::TextDisabled("Quality: settings screen (Graphics tab), now %d (0 off, 1 low, 2 mid, 3 high)", RenderSettings::GetShadowQuality());
#ifdef _DEBUG
		if (ImGui::TreeNodeEx("Debug tools (not saved)", ImGuiTreeNodeFlags_DefaultOpen)) {
			ImGui::Checkbox("PCF off (class method: point 1 tap)", &s_tools.pcfOff);
			ImGui::Checkbox("Show shadow map", &s_tools.showMap);
			ImGui::Checkbox("Show light bounds", &s_tools.showBounds);
			ImGui::TreePop();
		}
#endif
	}
}

void ShadowMap::EnsureSettingsLoaded()
{
	if (s_settingsLoaded) {
		return;
	}
	s_settingsLoaded = true;
	Tune::LoadGroup("Shadow", []() { DrawTuningUI(); });
}

ShadowMap::ArenaBox ShadowMap::BoxFromArena(float fieldWidth, float fieldDepth, float fieldHeight, float goalDepth)
{
	ArenaBox b;
	b.halfWidth = fieldWidth * 0.5f;
	b.halfDepthWithGoal = fieldDepth * 0.5f + std::max(goalDepth, 0.0f);
	b.casterTop = fieldHeight + 1.0f;
	return b;
}

ShadowMap::LightSetup ShadowMap::ComputeLight(const Vector3& lightDirection, const ArenaBox& box, float margin)
{
	LightSetup L;
	Vector3 dir = lightDirection;
	if (dir.LengthSquared() < 1e-8f) {
		dir = Vector3(0.0f, -1.0f, 0.0f);
	}
	dir.Normalize();
	L.dir = dir;

	const Vector3 centre(0.0f, 0.0f, 0.0f);
	const Vector3 eye = centre - dir * kEyeDistance;
	const Vector3 up = (std::fabs(dir.y) > 0.99f) ? Vector3(0.0f, 0.0f, 1.0f) : Vector3(0.0f, 1.0f, 0.0f);
	L.view = XMMatrixLookAtLH(XMVectorSet(eye.x, eye.y, eye.z, 1.0f), XMVectorSet(centre.x, centre.y, centre.z, 1.0f), XMVectorSet(up.x, up.y, up.z, 0.0f));

	// xy: 影を受ける床の箱(余白つき)。
	float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f, minZ = 1e30f, maxZ = -1e30f;
	const float hx = box.halfWidth + margin;
	const float hz = box.halfDepthWithGoal + margin;
	for (int i = 0; i < 8; ++i) {
		const Vector3 c((i & 1) ? hx : -hx, (i & 2) ? box.receiverMaxY : box.receiverMinY, (i & 4) ? hz : -hz);
		const Vector3 v = Transform(c, L.view);
		minX = std::min(minX, v.x); maxX = std::max(maxX, v.x);
		minY = std::min(minY, v.y); maxY = std::max(maxY, v.y);
		minZ = std::min(minZ, v.z); maxZ = std::max(maxZ, v.z);
	}
	// z: 影を落とすもの(アリーナの中の車・ボール)が入るまで光の側へ広げる(天井まで)。
	const float cx = box.halfWidth;
	const float cz = box.halfDepthWithGoal;
	const float cyTop = box.casterTop;
	for (int i = 0; i < 8; ++i) {
		const Vector3 c((i & 1) ? cx : -cx, (i & 2) ? cyTop : box.receiverMinY, (i & 4) ? cz : -cz);
		const Vector3 v = Transform(c, L.view);
		minZ = std::min(minZ, v.z);
	}
	L.minX = minX; L.maxX = maxX; L.minY = minY; L.maxY = maxY;
	L.nearZ = minZ - 1.0f;
	L.farZ = maxZ + 1.0f;
	L.proj = XMMatrixOrthographicOffCenterLH(L.minX, L.maxX, L.minY, L.maxY, L.nearZ, L.farZ);
	L.viewProj = L.view * L.proj;
	return L;
}

bool ShadowMap::EnsureGpu(int size)
{
	ID3D11Device* device = Renderer::GetDevice();
	if (!device) {
		return false;
	}
	if (!m_pipelineTried) {
		m_pipelineTried = true;
		bool ok = ShaderCache::CreateVertexShader(device, "shader/shadowDepthVS.hlsl", "main", "vs_5_0",
			kLayout, static_cast<unsigned int>(ARRAYSIZE(kLayout)), m_vs.GetAddressOf(), m_layout.GetAddressOf());
		D3D11_DEPTH_STENCIL_DESC dd{};
		dd.DepthEnable = TRUE;
		dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ALL;
		dd.DepthFunc = D3D11_COMPARISON_LESS;
		dd.StencilEnable = FALSE;
		ok = ok && SUCCEEDED(device->CreateDepthStencilState(&dd, m_depthState.GetAddressOf()));
		// 比較サンプラー: 線形(ハードウェアの2×2の PCF)と point(A の比べる用)。範囲外は境界色1.0=比較が通る=影なし。
		D3D11_SAMPLER_DESC sd{};
		sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_LINEAR_MIP_POINT;
		sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_BORDER;
		sd.BorderColor[0] = sd.BorderColor[1] = sd.BorderColor[2] = sd.BorderColor[3] = 1.0f;
		sd.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
		sd.MaxLOD = 0.0f;
		ok = ok && SUCCEEDED(device->CreateSamplerState(&sd, m_samplerLinear.GetAddressOf()));
		sd.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_POINT;
		ok = ok && SUCCEEDED(device->CreateSamplerState(&sd, m_samplerPoint.GetAddressOf()));
		D3D11_BUFFER_DESC bd{};
		bd.ByteWidth = sizeof(ShadowCB);
		bd.Usage = D3D11_USAGE_DEFAULT;
		bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		ok = ok && SUCCEEDED(device->CreateBuffer(&bd, nullptr, m_cb.GetAddressOf()));
		m_pipelineReady = ok;
		if (!ok) {
			LOG_WARN("ShadowMap", "shadow pass setup failed (shader/shadowDepthVS.hlsl or states); shadows are off");
			m_stats.failed = true;
		}
		++m_stats.gpuCreated;
	}
	if (!m_pipelineReady) {
		return false;
	}
	// ラスタライザー(バイアスが変わったら作り直す)。両面を描く(モデルが閉じていなくても影に穴が開かない)。
	const int bias = (m_debug.biasOverride >= 0) ? m_debug.biasOverride : s_params.depthBias;
	if (!m_raster || bias != m_rasterBias || s_params.slopeBias != m_rasterSlope) {
		D3D11_RASTERIZER_DESC rd{};
		rd.FillMode = D3D11_FILL_SOLID;
		rd.CullMode = D3D11_CULL_NONE;
		rd.FrontCounterClockwise = FALSE;
		rd.DepthBias = bias;
		rd.SlopeScaledDepthBias = s_params.slopeBias;
		rd.DepthBiasClamp = 0.0f;
		rd.DepthClipEnable = FALSE;		// 光の側の範囲より手前の物も、手前の面に押し付けて描く(影が欠けない)
		m_raster.Reset();
		if (FAILED(device->CreateRasterizerState(&rd, m_raster.GetAddressOf()))) {
			return false;
		}
		m_rasterBias = bias;
		m_rasterSlope = s_params.slopeBias;
	}
	if (m_size == size && m_tex) {
		return true;
	}
	ReleaseTargets();
	D3D11_TEXTURE2D_DESC td{};
	td.Width = static_cast<UINT>(size);
	td.Height = static_cast<UINT>(size);
	td.MipLevels = 1;
	td.ArraySize = 1;
	td.Format = DXGI_FORMAT_R32_TYPELESS;
	td.SampleDesc.Count = 1;
	td.Usage = D3D11_USAGE_DEFAULT;
	td.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(device->CreateTexture2D(&td, nullptr, m_tex.GetAddressOf()))) {
		LOG_WARN("ShadowMap", "shadow map texture create failed (%dx%d)", size, size);
		m_stats.failed = true;
		return false;
	}
	D3D11_DEPTH_STENCIL_VIEW_DESC dsvd{};
	dsvd.Format = DXGI_FORMAT_D32_FLOAT;
	dsvd.ViewDimension = D3D11_DSV_DIMENSION_TEXTURE2D;
	D3D11_SHADER_RESOURCE_VIEW_DESC srvd{};
	srvd.Format = DXGI_FORMAT_R32_FLOAT;
	srvd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
	srvd.Texture2D.MipLevels = 1;
	if (FAILED(device->CreateDepthStencilView(m_tex.Get(), &dsvd, m_dsv.GetAddressOf()))
		|| FAILED(device->CreateShaderResourceView(m_tex.Get(), &srvd, m_srv.GetAddressOf()))) {
		LOG_WARN("ShadowMap", "shadow map views create failed");
		ReleaseTargets();
		m_stats.failed = true;
		return false;
	}
	m_size = size;
	LOG_INFO("ShadowMap", "shadow map created %dx%d", size, size);
	return true;
}

bool ShadowMap::EnsureReceiverShaders()
{
	if (m_receiverTried) {
		return m_floorGrassPS || m_plainFloorPS;
	}
	m_receiverTried = true;
	ID3D11Device* device = Renderer::GetDevice();
	if (!device) {
		return false;
	}
	const auto load = [device](const wchar_t* path, Microsoft::WRL::ComPtr<ID3D11PixelShader>& out) {
		Microsoft::WRL::ComPtr<ID3DBlob> code;
		Microsoft::WRL::ComPtr<ID3DBlob> errors;
		if (!ShaderCache::Compile(path, "main", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, code, &errors)
			|| FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, out.GetAddressOf()))) {
			LOG_WARN("ShadowMap", "shadow receiver shader load failed (%ls); the floor is drawn without shadows%s%s", path,
				errors ? ": " : "", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
			out.Reset();
		}
	};
	load(L"shader/floorGrassShadowPS.hlsl", m_floorGrassPS);
	load(L"shader/arenaLightingShadowPS.hlsl", m_plainFloorPS);
	return m_floorGrassPS || m_plainFloorPS;
}

ID3D11PixelShader* ShadowMap::FloorGrassShadowPS()
{
	EnsureReceiverShaders();
	return m_floorGrassPS.Get();
}

ID3D11PixelShader* ShadowMap::PlainFloorShadowPS()
{
	EnsureReceiverShaders();
	return m_plainFloorPS.Get();
}

bool ShadowMap::RenderPass(const ArenaBox& box, const std::function<void()>& drawCasters)
{
	EnsureSettingsLoaded();
	m_activeThisFrame = false;
	const int quality = RenderSettings::GetShadowQuality();	// 設定画面(グラフィックのタブ「影」)の値
	if (quality <= 0) {
		if (m_tex || m_pipelineTried) {
			Release();		// オフにしたら資源を返す(次にオンにしたとき作り直す)
		}
		return false;
	}
	const int size = SizeForQuality(quality);
	if (!EnsureGpu(size)) {
		return false;
	}
	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

	const LIGHT light = Renderer::GetLight();
	const LightSetup L = ComputeLight(Vector3(light.Direction.x, light.Direction.y, light.Direction.z), box, std::max(s_params.rangeMargin, 0.0f));
	m_stats.light = L;
	m_stats.lightValid = true;
	m_stats.size = size;
	m_stats.quality = quality;

	// 描く前の状態を覚える(描画先・ビューポート・ステート・シェーダー・入力レイアウト・トポロジー)。b1/b2(ビュー・射影)は呼んだ側がカメラの Draw で戻す。
	Microsoft::WRL::ComPtr<ID3D11RenderTargetView> savedRtv;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilView> savedDsv;
	ctx->OMGetRenderTargets(1, savedRtv.GetAddressOf(), savedDsv.GetAddressOf());
	UINT viewportCount = D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE;
	D3D11_VIEWPORT savedViewports[D3D11_VIEWPORT_AND_SCISSORRECT_OBJECT_COUNT_PER_PIPELINE];
	ctx->RSGetViewports(&viewportCount, savedViewports);
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> savedRaster;
	ctx->RSGetState(savedRaster.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> savedDepth;
	UINT savedStencilRef = 0;
	ctx->OMGetDepthStencilState(savedDepth.GetAddressOf(), &savedStencilRef);
	Microsoft::WRL::ComPtr<ID3D11VertexShader> savedVS;
	ctx->VSGetShader(savedVS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11PixelShader> savedPS;
	ctx->PSGetShader(savedPS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11GeometryShader> savedGS;
	ctx->GSGetShader(savedGS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11InputLayout> savedLayout;
	ctx->IAGetInputLayout(savedLayout.GetAddressOf());
	D3D11_PRIMITIVE_TOPOLOGY savedTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	ctx->IAGetPrimitiveTopology(&savedTopology);

	// シャドウマップを深度として結ぶ前に、受ける側の t3 から外しておく(同じ資源を読みと書きに同時に使わない)。
	ID3D11ShaderResourceView* nullSrv = nullptr;
	ctx->PSSetShaderResources(kSrvSlot, 1, &nullSrv);
	ctx->OMSetRenderTargets(0, nullptr, m_dsv.Get());
	ctx->ClearDepthStencilView(m_dsv.Get(), D3D11_CLEAR_DEPTH, 1.0f, 0);
	D3D11_VIEWPORT vp{};
	vp.Width = static_cast<float>(size);
	vp.Height = static_cast<float>(size);
	vp.MinDepth = 0.0f;
	vp.MaxDepth = 1.0f;
	ctx->RSSetViewports(1, &vp);
	ctx->RSSetState(m_raster.Get());
	ctx->OMSetDepthStencilState(m_depthState.Get(), 0);
	ctx->VSSetShader(m_vs.Get(), nullptr, 0);
	ctx->PSSetShader(nullptr, nullptr, 0);		// 深度だけ(ピクセルシェーダーなし)
	ctx->GSSetShader(nullptr, nullptr, 0);
	ctx->IASetInputLayout(m_layout.Get());
	Matrix4x4 view = L.view;
	Matrix4x4 proj = L.proj;
	Renderer::SetViewMatrix(&view);
	Renderer::SetProjectionMatrix(&proj);

	GpuProfiler::Begin(GpuProfiler::Shadow);
	m_casterCalls = 0;
	m_casters = 0;
	if (!m_debug.noDraw) {
		drawCasters();
	}
	GpuProfiler::End(GpuProfiler::Shadow);

	ctx->OMSetRenderTargets(1, savedRtv.GetAddressOf(), savedDsv.Get());
	ctx->RSSetViewports(viewportCount, savedViewports);
	ctx->RSSetState(savedRaster.Get());
	ctx->OMSetDepthStencilState(savedDepth.Get(), savedStencilRef);
	ctx->VSSetShader(savedVS.Get(), nullptr, 0);
	ctx->PSSetShader(savedPS.Get(), nullptr, 0);
	ctx->GSSetShader(savedGS.Get(), nullptr, 0);
	ctx->IASetInputLayout(savedLayout.Get());
	ctx->IASetPrimitiveTopology(savedTopology);
	Matrix4x4 identity = Matrix4x4::Identity;
	Renderer::SetWorldMatrix(&identity);

	m_stats.passes++;
	m_stats.lastCasterCalls = m_casterCalls;
	m_stats.lastCasters = m_casters;
	m_activeThisFrame = true;
	return true;
}

void ShadowMap::NoteCaster(int drawCalls)
{
	m_casterCalls += drawCalls;
	++m_casters;
}

bool ShadowMap::ReceiveActive() const
{
	return m_activeThisFrame && m_srv;
}

bool ShadowMap::BindReceiver()
{
	if (!ReceiveActive() || m_debug.noBind || m_receiverBound) {
		return false;
	}
	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	ShadowCB cb{};
	cb.viewProj = m_stats.light.viewProj.Transpose();
#ifdef _DEBUG
	const bool pointOnly = s_tools.pcfOff;	// Debug の道具: 授業の方式(point の比較1回)。Release では効かない
#else
	const bool pointOnly = false;
#endif
	cb.params[0] = 1.0f / static_cast<float>(std::max(m_size, 1));
	cb.params[1] = std::clamp(s_params.strength, 0.0f, 1.0f);
	cb.params[2] = (!pointOnly && RenderSettings::GetShadowQuality() >= 2) ? 1.0f : 0.0f;
	cb.params[3] = std::max(s_params.normalOffset, 0.0f);
	cb.params2[0] = 0.0f;
	cb.params2[1] = m_debug.colorOn ? 1.0f : 0.0f;
	cb.debugColor[0] = m_debug.color[0];
	cb.debugColor[1] = m_debug.color[1];
	cb.debugColor[2] = m_debug.color[2];
	cb.debugColor[3] = 1.0f;
	ctx->UpdateSubresource(m_cb.Get(), 0, nullptr, &cb, 0, 0);

	ctx->PSGetConstantBuffers(kCbSlot, 1, &m_prevCb);
	ctx->PSGetShaderResources(kSrvSlot, 1, &m_prevSrv);
	ctx->PSGetSamplers(kSamplerSlot, 1, &m_prevSampler);
	ID3D11Buffer* cbs = m_cb.Get();
	ID3D11ShaderResourceView* srv = m_srv.Get();
	ID3D11SamplerState* sampler = pointOnly ? m_samplerPoint.Get() : m_samplerLinear.Get();
	ctx->PSSetConstantBuffers(kCbSlot, 1, &cbs);
	ctx->PSSetShaderResources(kSrvSlot, 1, &srv);
	ctx->PSSetSamplers(kSamplerSlot, 1, &sampler);
	m_receiverBound = true;
	m_stats.receiverBinds++;
	return true;
}

void ShadowMap::UnbindReceiver()
{
	if (!m_receiverBound) {
		return;
	}
	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	ctx->PSSetConstantBuffers(kCbSlot, 1, &m_prevCb);
	ctx->PSSetShaderResources(kSrvSlot, 1, &m_prevSrv);
	ctx->PSSetSamplers(kSamplerSlot, 1, &m_prevSampler);
	if (m_prevCb) { m_prevCb->Release(); m_prevCb = nullptr; }
	if (m_prevSrv) { m_prevSrv->Release(); m_prevSrv = nullptr; }
	if (m_prevSampler) { m_prevSampler->Release(); m_prevSampler = nullptr; }
	m_receiverBound = false;
}

void ShadowMap::EndFrame()
{
	m_activeThisFrame = false;
}

void ShadowMap::ReleaseTargets()
{
	m_srv.Reset();
	m_dsv.Reset();
	m_tex.Reset();
	m_size = 0;
}

void ShadowMap::Release()
{
	const bool had = m_tex || m_pipelineTried || m_receiverTried || m_debugTried;
	UnbindReceiver();
	ReleaseTargets();
	m_vs.Reset();
	m_layout.Reset();
	m_depthState.Reset();
	m_raster.Reset();
	m_rasterBias = 0x7fffffff;
	m_rasterSlope = -1.0f;
	m_samplerLinear.Reset();
	m_samplerPoint.Reset();
	m_cb.Reset();
	m_pipelineTried = false;
	m_pipelineReady = false;
	m_floorGrassPS.Reset();
	m_plainFloorPS.Reset();
	m_receiverTried = false;
	m_debugPS.Reset();
	m_debugCb.Reset();
	m_debugTried = false;
	m_activeThisFrame = false;
	if (had) {
		m_stats.released++;
		LOG_INFO("ShadowMap", "shadow map resources released (release #%d)", m_stats.released);
	}
}

void ShadowMap::DrawDebugOverlay()
{
#ifdef _DEBUG
	if (!s_tools.showMap && !s_tools.showBounds) {
		return;
	}
	if (s_tools.showBounds && m_stats.lightValid && Enabled()) {
		const LightSetup& L = m_stats.light;
		const Matrix4x4 inv = L.view.Invert();
		Vector3 c[8];
		for (int i = 0; i < 8; ++i) {
			const Vector3 v((i & 1) ? L.maxX : L.minX, (i & 2) ? L.maxY : L.minY, (i & 4) ? L.farZ : L.nearZ);
			c[i] = Vector3::Transform(v, inv);
		}
		if (DebugDraw3D::Begin(false)) {
			const Color col(1.0f, 0.85f, 0.1f, 1.0f);
			const int edges[12][2] = { {0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7} };
			for (const auto& e : edges) {
				DebugDraw3D::Line(c[e[0]], c[e[1]], col, 1.5f);
			}
			DebugDraw3D::End();
		}
	}
	if (s_tools.showMap && m_srv && Enabled()) {
		if (!m_debugTried) {
			m_debugTried = true;
			ID3D11Device* device = Renderer::GetDevice();
			Microsoft::WRL::ComPtr<ID3DBlob> code;
			if (device && ShaderCache::Compile(L"shader/shadowDebugPS.hlsl", "main", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, code)) {
				device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, m_debugPS.GetAddressOf());
				D3D11_BUFFER_DESC bd{};
				bd.ByteWidth = 16;
				bd.Usage = D3D11_USAGE_DYNAMIC;
				bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
				bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
				device->CreateBuffer(&bd, nullptr, m_debugCb.GetAddressOf());
			}
		}
		// コントラスト: 天井の高さの点(白)から床の点(暗い灰色)まで。何も無い所(1.0)は黒。
		const LightSetup& L = m_stats.light;
		const auto depthOf = [&L](const Vector3& p) {
			const Vector3 v = Vector3::Transform(p, L.viewProj);
			return v.z;
		};
		s_debugLow = depthOf(Vector3(0.0f, 21.0f, 0.0f));
		float floorMax = 0.0f;
		for (int i = 0; i < 4; ++i) {
			floorMax = std::max(floorMax, depthOf(Vector3((i & 1) ? 41.0f : -41.0f, 0.0f, (i & 2) ? 60.0f : -60.0f)));
		}
		s_debugHigh = floorMax + 0.02f;
		s_debugPS = m_debugPS.Get();
		s_debugCb = m_debugCb.Get();

		const ImGuiViewport* vpt = ImGui::GetMainViewport();
		const float side = 320.0f;
		ImGui::SetNextWindowPos(ImVec2(vpt->WorkPos.x + 10.0f, vpt->WorkPos.y + vpt->WorkSize.y - side - 40.0f), ImGuiCond_Always);
		ImGui::SetNextWindowBgAlpha(0.6f);
		const ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoInputs | ImGuiWindowFlags_AlwaysAutoResize
			| ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
		if (ImGui::Begin("Shadow map (debug)##ShadowMapView", nullptr, flags)) {
			ImGui::Text("shadow map %dx%d  (white = high, grey = on the floor, black = empty)", m_size, m_size);
			ImDrawList* dl = ImGui::GetWindowDrawList();
			if (s_debugPS && s_debugCb) {
				dl->AddCallback(&DebugBeginCallback, nullptr);
			}
			ImGui::Image(static_cast<ImTextureID>(m_srv.Get()), ImVec2(side, side));
			if (s_debugPS && s_debugCb) {
				dl->AddCallback(&DebugEndCallback, nullptr);
				dl->AddCallback(ImDrawCallback_ResetRenderState, nullptr);
			}
		}
		ImGui::End();
	}
#endif
}

std::string ShadowMap::SelfTest()
{
	int checked = 0;
	int fail = 0;
	std::string failures;
	const auto check = [&](bool ok, const char* name) {
		++checked;
		if (!ok) {
			++fail;
			failures += failures.empty() ? "" : ",";
			failures += name;
		}
	};

	// 光の向きは Renderer::Init と同じ normalize(0.5, -1, 0.8)。アリーナの寸法は既定値(幅82・奥行き102・高さ20・ゴールの奥行き8.8)。
	const Vector3 lightDir(0.5f, -1.0f, 0.8f);
	const ArenaBox box = BoxFromArena(82.0f, 102.0f, 20.0f, 8.8f);
	const LightSetup L = ComputeLight(lightDir, box, 1.0f);
	Vector3 nd = lightDir;
	nd.Normalize();
	check(std::fabs(L.dir.x - nd.x) < 1e-5f && std::fabs(L.dir.y - nd.y) < 1e-5f && std::fabs(L.dir.z - nd.z) < 1e-5f, "dir");
	const float elevationDeg = std::asin(-L.dir.y) * 57.2957795f;
	check(elevationDeg > 46.0f && elevationDeg < 47.5f, "elevation");

	const auto project = [&L](const Vector3& p) { return Vector3::Transform(p, L.viewProj); };
	const auto toUv = [](const Vector3& ndc) { return Vector2(ndc.x * 0.5f + 0.5f, -ndc.y * 0.5f + 0.5f); };

	// 床の四隅(ゴールの奥まで)が、シャドウマップの内側に入る。
	bool cornersInside = true;
	for (int i = 0; i < 4; ++i) {
		const Vector3 c((i & 1) ? 41.0f : -41.0f, 0.0f, (i & 2) ? 59.8f : -59.8f);
		const Vector3 n = project(c);
		const Vector2 uv = toUv(n);
		cornersInside = cornersInside && uv.x > 0.0f && uv.x < 1.0f && uv.y > 0.0f && uv.y < 1.0f && n.z > 0.0f && n.z < 1.0f;
	}
	check(cornersInside, "floor_corners_inside");

	// ボールの位置から: 影の中心(光線と床 y=0 の交点)は、ボールと同じ UV に写り、ボールより奥(深度が大きい)。
	const Vector3 balls[] = { Vector3(0.0f, 0.93f, 0.0f), Vector3(20.0f, 5.0f, 30.0f), Vector3(-35.0f, 15.0f, -50.0f), Vector3(0.0f, 19.0f, 0.0f), Vector3(38.0f, 2.0f, 55.0f) };
	bool sameUv = true, deeper = true, offsetOk = true, inRange = true;
	for (const Vector3& b : balls) {
		const float t = -b.y / L.dir.y;
		const Vector3 shadow = b + L.dir * t;
		const Vector3 nb = project(b);
		const Vector3 ns = project(shadow);
		const Vector2 ub = toUv(nb), us = toUv(ns);
		sameUv = sameUv && std::fabs(ub.x - us.x) < 1e-4f && std::fabs(ub.y - us.y) < 1e-4f;
		deeper = deeper && (nb.z < ns.z);
		inRange = inRange && nb.z > 0.0f && nb.z < 1.0f;
		const float horiz = std::sqrt((shadow.x - b.x) * (shadow.x - b.x) + (shadow.z - b.z) * (shadow.z - b.z));
		const float expected = b.y / std::tan(std::asin(-L.dir.y));
		offsetOk = offsetOk && std::fabs(horiz - expected) < 1e-3f * std::max(1.0f, expected);
	}
	check(sameUv, "ball_shadow_same_uv");
	check(deeper, "ball_nearer_than_shadow");
	check(offsetOk, "shadow_offset_h_over_tan_elev");
	check(inRange, "ball_depth_in_range");

	// 天井を走る車(y=19.7)も奥行きの範囲に入る。
	const Vector3 ceilingCar = project(Vector3(10.0f, 19.7f, -20.0f));
	check(ceilingCar.z > 0.0f && ceilingCar.z < 1.0f, "ceiling_car_in_range");

	// テクセルの大きさ(2048 で 7cm 未満の見込み)。
	const float spanX = L.maxX - L.minX, spanY = L.maxY - L.minY;
	check(spanX / 2048.0f < 0.07f && spanY / 2048.0f < 0.07f, "texel_2048_under_7cm");

	// アリーナの外の床の点は範囲の外(境界色=影なし)。
	const Vector2 outUv = toUv(project(Vector3(120.0f, 0.0f, 0.0f)));
	check(outUv.x > 1.0f || outUv.x < 0.0f || outUv.y > 1.0f || outUv.y < 0.0f, "outside_floor_outside_map");

	check(SizeForQuality(1) == 1024 && SizeForQuality(2) == 2048 && SizeForQuality(3) == 4096 && SizeForQuality(0) == 0, "sizes");

	char buf[512];
	std::snprintf(buf, sizeof(buf), "OK checked=%d fail=%d span=%.2fx%.2f depth_range=%.2f texel2048=%.4fx%.4f elevation=%.2f failures=%s",
		checked, fail, spanX, spanY, L.farZ - L.nearZ, spanX / 2048.0f, spanY / 2048.0f, elevationDeg, failures.empty() ? "none" : failures.c_str());
	return buf;
}
