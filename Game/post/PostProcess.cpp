#include "PostProcess.h"
#include "../system/Logger.h"
#include "../system/GpuProfiler.h"
#include <cstring>
#include <d3dcompiler.h>

bool PostCompileShader(const wchar_t* path, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& out)
{
	Microsoft::WRL::ComPtr<ID3DBlob> errors;
	out.Reset();
	const HRESULT hr = D3DCompileFromFile(path, nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, "main", target,
		D3DCOMPILE_ENABLE_STRICTNESS, 0, out.GetAddressOf(), errors.GetAddressOf());
	if (FAILED(hr)) {
		LOG_WARN("Post", "shader load failed (%ls, %s, hr=0x%08X)%s%s", path, target, static_cast<unsigned>(hr),
			errors ? ": " : "", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
		out.Reset();
		return false;
	}
	return true;
}

namespace {
	// パスが変えるパイプラインの状態を、実行後に元へ戻すための保存。
	// (シーンの描画コードは状態を毎回設定するとは限らないので、後処理が状態を残さないようにする。)
	struct PipelineStateGuard {
		ID3D11DeviceContext* ctx;
		Microsoft::WRL::ComPtr<ID3D11VertexShader> vs;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> ps;
		Microsoft::WRL::ComPtr<ID3D11InputLayout> layout;
		D3D_PRIMITIVE_TOPOLOGY topology = D3D_PRIMITIVE_TOPOLOGY_UNDEFINED;
		Microsoft::WRL::ComPtr<ID3D11BlendState> blend;
		FLOAT blendFactor[4] = {};
		UINT sampleMask = 0xffffffff;
		Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth;
		UINT stencilRef = 0;
		Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster;
		Microsoft::WRL::ComPtr<ID3D11SamplerState> sampler0;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv0;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv1;	// t1・t2: 追加の入力を使うパス(ブルーム)のため(2026-11-25)
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv2;
		Microsoft::WRL::ComPtr<ID3D11Buffer> psCb0;
		D3D11_VIEWPORT viewport{};
		UINT viewportCount = 1;

		explicit PipelineStateGuard(ID3D11DeviceContext* c) : ctx(c)
		{
			ctx->VSGetShader(vs.GetAddressOf(), nullptr, nullptr);
			ctx->PSGetShader(ps.GetAddressOf(), nullptr, nullptr);
			ctx->IAGetInputLayout(layout.GetAddressOf());
			ctx->IAGetPrimitiveTopology(&topology);
			ctx->OMGetBlendState(blend.GetAddressOf(), blendFactor, &sampleMask);
			ctx->OMGetDepthStencilState(depth.GetAddressOf(), &stencilRef);
			ctx->RSGetState(raster.GetAddressOf());
			ctx->PSGetSamplers(0, 1, sampler0.GetAddressOf());
			ctx->PSGetShaderResources(0, 1, srv0.GetAddressOf());
			ctx->PSGetShaderResources(1, 1, srv1.GetAddressOf());
			ctx->PSGetShaderResources(2, 1, srv2.GetAddressOf());
			ctx->PSGetConstantBuffers(0, 1, psCb0.GetAddressOf());
			ctx->RSGetViewports(&viewportCount, &viewport);
		}
		~PipelineStateGuard()
		{
			ctx->VSSetShader(vs.Get(), nullptr, 0);
			ctx->PSSetShader(ps.Get(), nullptr, 0);
			ctx->IASetInputLayout(layout.Get());
			ctx->IASetPrimitiveTopology(topology);
			ctx->OMSetBlendState(blend.Get(), blendFactor, sampleMask);
			ctx->OMSetDepthStencilState(depth.Get(), stencilRef);
			ctx->RSSetState(raster.Get());
			ID3D11SamplerState* smp = sampler0.Get();
			ctx->PSSetSamplers(0, 1, &smp);
			ID3D11ShaderResourceView* srv = srv0.Get();
			ctx->PSSetShaderResources(0, 1, &srv);
			ID3D11ShaderResourceView* srvExtra[2] = { srv1.Get(), srv2.Get() };
			ctx->PSSetShaderResources(1, 2, srvExtra);
			ID3D11Buffer* cb = psCb0.Get();
			ctx->PSSetConstantBuffers(0, 1, &cb);
			if (viewportCount > 0) ctx->RSSetViewports(1, &viewport);
		}
	};
}

PostProcess& PostProcess::Get()
{
	static PostProcess instance;
	return instance;
}

void PostProcess::Add(std::unique_ptr<IPostPass> pass)
{
	if (!pass) return;
	Slot slot;
	slot.pass = std::move(pass);
	m_slots.push_back(std::move(slot));
}

void PostProcess::EnsureRegistered()
{
	if (m_registered) return;
	m_registered = true;
	RegisterAllPostPasses(*this);
}

PostProcess::Info PostProcess::GetInfo() const
{
	Info info;
	info.registered = static_cast<int>(m_slots.size());
	info.active = static_cast<int>(m_active.size());
	info.ran = m_ran;
	info.commonFailed = m_commonFailed;
	info.frames = m_frames;
	return info;
}

int PostProcess::PassState(const char* name) const
{
	for (const Slot& s : m_slots) {
		if (std::strcmp(s.pass->Name(), name) != 0) continue;
		if (s.failed) return 3;
		return s.pass->IsEnabled() ? 2 : 1;
	}
	return 0;
}

bool PostProcess::EnsureCommon(ID3D11Device* device)
{
	if (m_commonReady) return true;
	if (m_commonFailed) return false;

	Microsoft::WRL::ComPtr<ID3DBlob> code;
	if (!PostCompileShader(L"shader/postFullscreenVS.hlsl", "vs_5_0", code) ||
		FAILED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, m_vs.GetAddressOf()))) {
		LOG_WARN("Post", "fullscreen vertex shader unavailable; post-processing is disabled (drawing without it)");
		m_commonFailed = true;
		m_vs.Reset();
		return false;
	}

	D3D11_SAMPLER_DESC sd{};
	sd.Filter = D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
	sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
	sd.ComparisonFunc = D3D11_COMPARISON_NEVER;
	sd.MaxLOD = D3D11_FLOAT32_MAX;
	D3D11_BLEND_DESC bd{};
	bd.RenderTarget[0].BlendEnable = FALSE;
	bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	D3D11_DEPTH_STENCIL_DESC dd{};
	dd.DepthEnable = FALSE;
	dd.StencilEnable = FALSE;
	D3D11_RASTERIZER_DESC rd{};
	rd.FillMode = D3D11_FILL_SOLID;
	rd.CullMode = D3D11_CULL_NONE;
	rd.DepthClipEnable = TRUE;
	if (FAILED(device->CreateSamplerState(&sd, m_sampler.GetAddressOf())) || FAILED(device->CreateBlendState(&bd, m_blendOff.GetAddressOf())) ||
		FAILED(device->CreateDepthStencilState(&dd, m_depthOff.GetAddressOf())) || FAILED(device->CreateRasterizerState(&rd, m_rasterNoCull.GetAddressOf()))) {
		LOG_WARN("Post", "pipeline state creation failed; post-processing is disabled (drawing without it)");
		m_commonFailed = true;
		return false;
	}
	m_commonReady = true;
	return true;
}

bool PostProcess::EnsureIntermediate(ID3D11Device* device, uint32_t width, uint32_t height, int count)
{
	if (m_interWidth != width || m_interHeight != height) {
		for (Intermediate& i : m_inter) {
			i.srv.Reset();
			i.rtv.Reset();
			i.texture.Reset();
		}
		m_interWidth = width;
		m_interHeight = height;
	}
	for (int n = 0; n < count; ++n) {
		Intermediate& i = m_inter[n];
		if (i.texture) continue;
		D3D11_TEXTURE2D_DESC td{};
		td.Width = width;
		td.Height = height;
		td.MipLevels = 1;
		td.ArraySize = 1;
		td.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		td.SampleDesc.Count = 1;
		td.Usage = D3D11_USAGE_DEFAULT;
		td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		if (FAILED(device->CreateTexture2D(&td, nullptr, i.texture.GetAddressOf())) ||
			FAILED(device->CreateRenderTargetView(i.texture.Get(), nullptr, i.rtv.GetAddressOf())) ||
			FAILED(device->CreateShaderResourceView(i.texture.Get(), nullptr, i.srv.GetAddressOf()))) {
			LOG_WARN("Post", "intermediate target creation failed (%ux%u)", width, height);
			i.srv.Reset();
			i.rtv.Reset();
			i.texture.Reset();
			return false;
		}
	}
	return true;
}

bool PostProcess::AnyActive(ID3D11Device* device, bool offscreenRequested)
{
	EnsureRegistered();
	m_active.clear();
	m_wantsGlow = false;
	// NeedsOffscreenFromOthers のパス(ブルーム)は、要求でオフスクリーンになるか、そうでないパス(FXAAなど)が1つでも通るときだけ通す。
	bool othersMakeOffscreen = offscreenRequested;
	for (const Slot& s : m_slots) {
		if (!s.failed && s.pass->IsEnabled() && !s.pass->NeedsOffscreenFromOthers()) {
			othersMakeOffscreen = true;
			break;
		}
	}
	for (Slot& s : m_slots) {
		if (s.failed || !s.pass->IsEnabled()) continue;
		if (s.pass->NeedsOffscreenFromOthers() && !othersMakeOffscreen) continue;
		if (!EnsureCommon(device)) {
			m_active.clear();
			return false;
		}
		if (!s.prepared) {
			s.prepared = true;
			if (!s.pass->Prepare(device)) {
				LOG_WARN("Post", "pass '%s' could not be prepared; it is skipped (drawing without it)", s.pass->Name());
				s.failed = true;
				continue;
			}
		}
		m_active.push_back(s.pass.get());
		if (s.pass->UsesGlowBuffer()) m_wantsGlow = true;
	}
	return !m_active.empty();
}

bool PostProcess::Run(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11ShaderResourceView* source,
	ID3D11RenderTargetView* finalRtv, uint32_t width, uint32_t height)
{
	m_ran = 0;
	if (m_active.empty() || !m_commonReady || !source || !finalRtv || width == 0 || height == 0) return false;
	// 今フレーム通すパスに絞る(発光が1つも描かれなかったフレームのブルームなどを飛ばす)。全部飛ばしたら、呼び出し側が従来どおり解決する。
	m_run.clear();
	for (IPostPass* p : m_active) {
		if (p->ActiveThisFrame()) m_run.push_back(p);
	}
	const int n = static_cast<int>(m_run.size());
	if (n == 0) return false;
	if (n > 1 && !EnsureIntermediate(device, width, height, n > 2 ? 2 : 1)) return false;

	PipelineStateGuard guard(context);

	ID3D11SamplerState* smp = m_sampler.Get();
	const FLOAT blendFactor[4] = { 0, 0, 0, 0 };
	D3D11_VIEWPORT vp{};
	vp.Width = static_cast<float>(width);
	vp.Height = static_cast<float>(height);
	vp.MaxDepth = 1.0f;
	// 共通の状態(全画面の頂点シェーダー・サンプラ・ブレンドなし・深度なし・カリングなし・全画面のビューポート)。
	// PreDraw で自分の描画先へ描いたパスの後にも、これを設定し直す。
	auto bindCommon = [&]() {
		context->IASetInputLayout(nullptr);
		context->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
		context->VSSetShader(m_vs.Get(), nullptr, 0);
		context->PSSetSamplers(0, 1, &smp);
		context->OMSetBlendState(m_blendOff.Get(), blendFactor, 0xffffffff);
		context->OMSetDepthStencilState(m_depthOff.Get(), 0);
		context->RSSetState(m_rasterNoCull.Get());
		context->RSSetViewports(1, &vp);
	};
	bindCommon();

	ID3D11ShaderResourceView* src = source;
	for (int i = 0; i < n; ++i) {
		const bool last = (i == n - 1);
		Intermediate* out = last ? nullptr : &m_inter[i % 2];
		ID3D11RenderTargetView* rtv = last ? finalRtv : out->rtv.Get();

		PostPassContext pc;
		pc.device = device;
		pc.context = context;
		pc.source = src;
		pc.width = width;
		pc.height = height;

		// GPU の計測(Debug の道具)はブルームのパスだけを測る(FXAA などほかのパスは測らない。2026-11-26)。
		const bool profBloom = std::strcmp(m_run[i]->Name(), "bloom") == 0;
		if (profBloom) GpuProfiler::Begin(GpuProfiler::Bloom);
		// 何回も描くパス: 自分の描画先へ描いてから、共通の状態と出力先・入力を設定し直す。
		context->OMSetRenderTargets(0, nullptr, nullptr);
		context->PSSetShaderResources(0, 1, &src);
		m_run[i]->PreDraw(pc);
		ID3D11ShaderResourceView* noneExtra[3] = { nullptr, nullptr, nullptr };
		context->PSSetShaderResources(0, 3, noneExtra);
		bindCommon();

		context->OMSetRenderTargets(1, &rtv, nullptr);
		context->PSSetShaderResources(0, 1, &src);
		m_run[i]->Setup(pc);
		context->Draw(3, 0);
		if (profBloom) GpuProfiler::End(GpuProfiler::Bloom);

		// 次のパスがこの出力を読む(または、このあと出力先として再び使う)ので、入力のバインドを外す(t1・t2 は追加の入力を使うパスのため)。
		ID3D11ShaderResourceView* none[3] = { nullptr, nullptr, nullptr };
		context->PSSetShaderResources(0, 3, none);
		if (out) src = out->srv.Get();
	}
	m_ran = n;
	// 描画先は呼び出し側(SceneTarget::EndScene)が、HUDのためにバックバッファへ戻す。
	context->OMSetRenderTargets(0, nullptr, nullptr);
	++m_frames;
	return true;
}

void PostProcess::Release()
{
	for (Slot& s : m_slots) {
		s.pass->Release();
		s.prepared = false;
		s.failed = false;
	}
	m_active.clear();
	m_run.clear();
	m_wantsGlow = false;
	m_ran = 0;
	for (Intermediate& i : m_inter) {
		i.srv.Reset();
		i.rtv.Reset();
		i.texture.Reset();
	}
	m_interWidth = m_interHeight = 0;
	m_vs.Reset();
	m_sampler.Reset();
	m_blendOff.Reset();
	m_depthOff.Reset();
	m_rasterNoCull.Reset();
	m_commonReady = false;
	m_commonFailed = false;
}
