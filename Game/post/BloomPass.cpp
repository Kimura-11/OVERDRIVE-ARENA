#include "BloomPass.h"
#include "PostProcess.h"
#include "../system/GlowTarget.h"
#include "../system/Logger.h"
#include "../system/RenderSettings.h"
#include <algorithm>

namespace {
	uint32_t g_runCount = 0;

	// 各ピクセルシェーダーの定数バッファ b0(float4 を2つ。使うのは最初の1つ)。
	struct BloomConstants {
		float a[4];
		float unused[4];
	};
}

uint32_t BloomPassRunCount()
{
	return g_runCount;
}

bool BloomPass::IsEnabled() const
{
	return RenderSettings::IsBloomEnabled();
}

bool BloomPass::ActiveThisFrame() const
{
	return Fx::GlowUsedThisFrame();
}

bool BloomPass::Prepare(ID3D11Device* device)
{
	struct Entry { const wchar_t* path; Microsoft::WRL::ComPtr<ID3D11PixelShader>* out; };
	const Entry entries[] = {
		{ L"shader/bloomPrefilterPS.hlsl", &m_prefilterPS },
		{ L"shader/bloomDownPS.hlsl", &m_downPS },
		{ L"shader/bloomUpPS.hlsl", &m_upPS },
		{ L"shader/bloomCompositePS.hlsl", &m_compositePS },
	};
	for (const Entry& e : entries) {
		Microsoft::WRL::ComPtr<ID3DBlob> code;
		if (!PostCompileShader(e.path, "ps_5_0", code) ||
			FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, e.out->GetAddressOf()))) {
			Release();
			return false;
		}
	}
	D3D11_BUFFER_DESC bd{};
	bd.ByteWidth = sizeof(BloomConstants);
	bd.Usage = D3D11_USAGE_DEFAULT;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (FAILED(device->CreateBuffer(&bd, nullptr, m_cb.GetAddressOf()))) {
		Release();
		return false;
	}
	// 段の形式: R11G11B10_FLOAT(1サンプルの描画先・読み取り)が使えなければ R8G8B8A8_UNORM。
	UINT support = 0;
	const UINT need = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE;
	m_levelFormat = (SUCCEEDED(device->CheckFormatSupport(DXGI_FORMAT_R11G11B10_FLOAT, &support)) && (support & need) == need)
		? DXGI_FORMAT_R11G11B10_FLOAT : DXGI_FORMAT_R8G8B8A8_UNORM;
	return true;
}

void BloomPass::ReleaseLevels()
{
	for (Level& l : m_down) l = Level{};
	for (Level& l : m_up) l = Level{};
	m_levelCount = 0;
	m_srcWidth = m_srcHeight = 0;
}

void BloomPass::Release()
{
	ReleaseLevels();
	m_prefilterPS.Reset();
	m_downPS.Reset();
	m_upPS.Reset();
	m_compositePS.Reset();
	m_cb.Reset();
}

bool BloomPass::EnsureLevels(ID3D11Device* device, uint32_t width, uint32_t height)
{
	if (m_levelCount > 0 && m_srcWidth == width && m_srcHeight == height) return true;
	ReleaseLevels();
	auto create = [&](Level& l, uint32_t w, uint32_t h) {
		D3D11_TEXTURE2D_DESC td{};
		td.Width = w;
		td.Height = h;
		td.MipLevels = 1;
		td.ArraySize = 1;
		td.Format = m_levelFormat;
		td.SampleDesc.Count = 1;
		td.Usage = D3D11_USAGE_DEFAULT;
		td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
		l.width = w;
		l.height = h;
		return SUCCEEDED(device->CreateTexture2D(&td, nullptr, l.texture.GetAddressOf())) &&
			SUCCEEDED(device->CreateRenderTargetView(l.texture.Get(), nullptr, l.rtv.GetAddressOf())) &&
			SUCCEEDED(device->CreateShaderResourceView(l.texture.Get(), nullptr, l.srv.GetAddressOf()));
	};
	uint32_t w = width, h = height;
	int count = 0;
	for (int i = 0; i < kLevels; ++i) {
		w = std::max<uint32_t>(1, (w + 1) / 2);
		h = std::max<uint32_t>(1, (h + 1) / 2);
		if (i > 0 && (w < 2 || h < 2)) break;	// 小さすぎる段は作らない
		if (!create(m_down[i], w, h) || (i < kLevels - 1 && !create(m_up[i], w, h))) {
			LOG_WARN("Post", "bloom: level %d (%ux%u) creation failed; bloom is skipped", i, w, h);
			ReleaseLevels();
			return false;
		}
		++count;
	}
	m_levelCount = count;
	m_srcWidth = width;
	m_srcHeight = height;
	return true;
}

void BloomPass::SetConstants(ID3D11DeviceContext* ctx, const float a[4])
{
	BloomConstants k{};
	for (int i = 0; i < 4; ++i) k.a[i] = a[i];
	ctx->UpdateSubresource(m_cb.Get(), 0, nullptr, &k, 0, 0);
	ID3D11Buffer* cb = m_cb.Get();
	ctx->PSSetConstantBuffers(0, 1, &cb);
}

void BloomPass::DrawTo(ID3D11DeviceContext* ctx, const Level& out)
{
	ID3D11RenderTargetView* rtv = out.rtv.Get();
	ctx->OMSetRenderTargets(1, &rtv, nullptr);
	D3D11_VIEWPORT vp{};
	vp.Width = static_cast<float>(out.width);
	vp.Height = static_cast<float>(out.height);
	vp.MaxDepth = 1.0f;
	ctx->RSSetViewports(1, &vp);
	ctx->Draw(3, 0);
	ctx->OMSetRenderTargets(0, nullptr, nullptr);
	ID3D11ShaderResourceView* none[3] = { nullptr, nullptr, nullptr };
	ctx->PSSetShaderResources(0, 3, none);
}

void BloomPass::PreDraw(const PostPassContext& c)
{
	ID3D11DeviceContext* ctx = c.context;
	ID3D11ShaderResourceView* glow = nullptr;
	int samples = 0;
	if (!Fx::GetGlowSource(&glow, &samples) || !glow || !EnsureLevels(c.device, c.width, c.height)) {
		m_frameOk = false;
		return;
	}
	m_frameOk = true;
	++g_runCount;

	// 1) 発光のバッファ → 1/2(2×2のピクセルと、MSAAの全サンプルの平均)
	{
		const float k[4] = { static_cast<float>(c.width), static_cast<float>(c.height), static_cast<float>(samples), samples > 1 ? 1.0f : 0.0f };
		SetConstants(ctx, k);
		ctx->PSSetShader(m_prefilterPS.Get(), nullptr, 0);
		ID3D11ShaderResourceView* none = nullptr;
		ctx->PSSetShaderResources(samples > 1 ? 1 : 2, 1, &glow);
		ctx->PSSetShaderResources(samples > 1 ? 2 : 1, 1, &none);
		DrawTo(ctx, m_down[0]);
	}
	// 2) 縮小を重ねる(1/4〜)
	ctx->PSSetShader(m_downPS.Get(), nullptr, 0);
	for (int i = 1; i < m_levelCount; ++i) {
		const Level& src = m_down[i - 1];
		const float k[4] = { 1.0f / static_cast<float>(src.width), 1.0f / static_cast<float>(src.height), 0.0f, 0.0f };
		SetConstants(ctx, k);
		ID3D11ShaderResourceView* s = src.srv.Get();
		ctx->PSSetShaderResources(0, 1, &s);
		DrawTo(ctx, m_down[i]);
	}
	// 3) 広げながら混ぜる(いちばん小さい段から、m_up[0] まで)
	const float radius = RenderSettings::GetBloomRadius();
	ctx->PSSetShader(m_upPS.Get(), nullptr, 0);
	for (int i = m_levelCount - 2; i >= 0; --i) {
		const Level& lower = (i == m_levelCount - 2) ? m_down[i + 1] : m_up[i + 1];
		const float k[4] = { 1.0f / static_cast<float>(lower.width), 1.0f / static_cast<float>(lower.height), radius, 0.0f };
		SetConstants(ctx, k);
		ID3D11ShaderResourceView* srv[2] = { lower.srv.Get(), m_down[i].srv.Get() };
		ctx->PSSetShaderResources(0, 2, srv);
		DrawTo(ctx, m_up[i]);
	}
}

void BloomPass::Setup(const PostPassContext& c)
{
	ID3D11DeviceContext* ctx = c.context;
	ctx->PSSetShader(m_compositePS.Get(), nullptr, 0);
	// 段が1つしか作れなかった(極端に小さい画面)ときは、1/2の段をそのままぼかしとして使う。
	const Level& bloom = (m_levelCount >= 2) ? m_up[0] : m_down[0];
	const bool haveBloom = m_frameOk && m_levelCount > 0 && bloom.srv;
	const float mode = RenderSettings::IsGlowBufferView() ? 1.0f : 0.0f;	// 発光のバッファだけを出す表示(Debug の道具)
	const float k[4] = { haveBloom ? RenderSettings::GetBloomIntensity() : 0.0f, mode,
		haveBloom ? 1.0f / static_cast<float>(bloom.width) : 0.0f, haveBloom ? 1.0f / static_cast<float>(bloom.height) : 0.0f };
	SetConstants(ctx, k);
	ID3D11ShaderResourceView* srv[2] = { haveBloom ? bloom.srv.Get() : nullptr, m_levelCount > 0 ? m_down[0].srv.Get() : nullptr };
	ctx->PSSetShaderResources(1, 2, srv);
}

std::unique_ptr<IPostPass> MakeBloomPass()
{
	return std::make_unique<BloomPass>();
}
