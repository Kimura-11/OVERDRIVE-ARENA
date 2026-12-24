#include "SceneTarget.h"
#include "Logger.h"
#include "../post/PostProcess.h"
#include "ParticleRenderer.h"
#include "GlowTarget.h"
#include "GpuProfiler.h"

namespace {
	int SampleIndex(int samples)
	{
		return samples >= 8 ? 3 : samples >= 4 ? 2 : samples >= 2 ? 1 : 0;
	}

	// 発光のバッファにその形式を使えるか(そのサンプル数で描画先・ブレンド・読み込みができ、品質レベルが1以上)。
	bool GlowFormatUsable(ID3D11Device* device, DXGI_FORMAT format, int samples)
	{
		UINT support = 0;
		if (FAILED(device->CheckFormatSupport(format, &support))) return false;
		UINT need = D3D11_FORMAT_SUPPORT_RENDER_TARGET | D3D11_FORMAT_SUPPORT_BLENDABLE;
		if (samples > 1) {
			need |= D3D11_FORMAT_SUPPORT_MULTISAMPLE_RENDERTARGET | D3D11_FORMAT_SUPPORT_MULTISAMPLE_LOAD;
		} else {
			need |= D3D11_FORMAT_SUPPORT_SHADER_LOAD;
		}
		if ((support & need) != need) return false;
		if (samples > 1) {
			UINT quality = 0;
			if (FAILED(device->CheckMultisampleQualityLevels(format, static_cast<UINT>(samples), &quality)) || quality == 0) return false;
		}
		return true;
	}
}

SceneTarget& SceneTarget::Get()
{
	static SceneTarget instance;
	return instance;
}

int SceneTarget::NormalizeSamples(int samples)
{
	if (samples >= 8) return 8;
	if (samples >= 4) return 4;
	if (samples >= 2) return 2;
	return 1;
}

void SceneTarget::Request(int samples, bool forceOffscreen)
{
	m_requestedSamples = NormalizeSamples(samples);
	m_requestedOffscreen = forceOffscreen || m_requestedSamples > 1;
}

void SceneTarget::SetSampleCap(int cap)
{
	m_sampleCap = NormalizeSamples(cap);
}

SceneTarget::Info SceneTarget::GetInfo() const
{
	Info info;
	info.createdSamples = m_activeSamples;
	info.sampleCap = m_sampleCap;
	info.requestedSamples = m_requestedSamples;
	info.requestedOffscreen = m_requestedOffscreen;
	info.activeSamples = m_offscreenNow ? m_activeSamples : 0;
	info.offscreen = m_offscreenNow;
	info.postPasses = (m_offscreenNow && m_postNow) ? PostProcess::Get().GetInfo().ran : 0;
	info.failed = m_failed;
	info.frames = m_frames;
	info.width = m_width;
	info.height = m_height;
	info.glowPublished = m_offscreenNow && m_glowPublished;
	info.glowFormat = !m_glow ? 0 : (m_glowFormat == DXGI_FORMAT_R11G11B10_FLOAT ? 1 : 2);
	for (int i = 0; i < 4; ++i) info.glowSupport[i] = m_glowSupport[i];
	return info;
}

DXGI_FORMAT SceneTarget::GlowFormatFor(ID3D11Device* device, int samples)
{
	int& decided = m_glowSupport[SampleIndex(samples)];
	if (decided == 0) {
		if (GlowFormatUsable(device, DXGI_FORMAT_R11G11B10_FLOAT, samples)) {
			decided = 1;
		} else if (GlowFormatUsable(device, DXGI_FORMAT_R8G8B8A8_UNORM, samples)) {
			decided = 2;
			LOG_WARN("Render", "glow buffer: R11G11B10_FLOAT is not usable with %d sample(s); using R8G8B8A8_UNORM (overlapping glow stops at 1.0)", samples);
		} else {
			decided = 3;
			LOG_WARN("Render", "glow buffer: no usable format with %d sample(s); bloom is off for this setting", samples);
		}
	}
	return decided == 1 ? DXGI_FORMAT_R11G11B10_FLOAT : decided == 2 ? DXGI_FORMAT_R8G8B8A8_UNORM : DXGI_FORMAT_UNKNOWN;
}

void SceneTarget::DestroyGlow()
{
	Fx::ClearGlowTarget();	// 公開しているビューを先に手放す
	m_glowSrv.Reset();
	m_glowRtv.Reset();
	m_glow.Reset();
	m_glowFormat = DXGI_FORMAT_UNKNOWN;
	m_glowPublished = false;
}

bool SceneTarget::EnsureGlow(ID3D11Device* device)
{
	if (!m_color || m_activeSamples <= 0) return false;
	// 判定は今のサンプル数で行う(使えなければ作らない)。描画先と同じ大きさ・サンプル数なら作り直さない。
	for (int s = 1; s <= 8; s *= 2) GlowFormatFor(device, s);	// 1/2/4/8 の全部を最初に判定しておく(GET_RENDER で一覧を見るため)
	const DXGI_FORMAT format = GlowFormatFor(device, m_activeSamples);
	if (format == DXGI_FORMAT_UNKNOWN) {
		DestroyGlow();
		return false;
	}
	if (m_glow) {
		D3D11_TEXTURE2D_DESC cur{};
		m_glow->GetDesc(&cur);
		if (cur.Width == m_width && cur.Height == m_height && static_cast<int>(cur.SampleDesc.Count) == m_activeSamples && cur.Format == format) {
			return true;
		}
		DestroyGlow();
	}
	D3D11_TEXTURE2D_DESC desc{};
	desc.Width = m_width;
	desc.Height = m_height;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = format;
	desc.SampleDesc.Count = static_cast<UINT>(m_activeSamples);
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(device->CreateTexture2D(&desc, nullptr, m_glow.GetAddressOf())) ||
		FAILED(device->CreateRenderTargetView(m_glow.Get(), nullptr, m_glowRtv.GetAddressOf())) ||
		FAILED(device->CreateShaderResourceView(m_glow.Get(), nullptr, m_glowSrv.GetAddressOf()))) {
		LOG_WARN("Render", "glow buffer creation failed (%ux%u, samples=%d); bloom is off", m_width, m_height, m_activeSamples);
		DestroyGlow();
		return false;
	}
	m_glowFormat = format;
	LOG_INFO("Render", "glow buffer created: %ux%u samples=%d format=%s", m_width, m_height, m_activeSamples,
		format == DXGI_FORMAT_R11G11B10_FLOAT ? "R11G11B10_FLOAT" : "R8G8B8A8_UNORM");
	return true;
}

void SceneTarget::DestroyTargets()
{
	DestroyGlow();
	m_resolvedSrv.Reset();
	m_resolved.Reset();
	m_colorSrv.Reset();
	m_colorRtv.Reset();
	m_color.Reset();
	Fx::ClearSoftDepthSource();	// the published views are about to be destroyed
	m_depthRoDsv.Reset();
	m_depthSrv.Reset();
	m_depthDsv.Reset();
	m_depth.Reset();
	m_activeSamples = 0;
}

void SceneTarget::Release()
{
	DestroyTargets();
	m_offscreenNow = false;
	m_postNow = false;
	m_needRebindBackbuffer = false;
	PostProcess::Get().Release();
}

bool SceneTarget::EnsureResolved(ID3D11Device* device)
{
	if (m_resolved && m_resolvedSrv) return true;
	m_resolvedSrv.Reset();
	m_resolved.Reset();
	D3D11_TEXTURE2D_DESC desc{};
	desc.Width = m_width;
	desc.Height = m_height;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.SampleDesc.Count = 1;
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(device->CreateTexture2D(&desc, nullptr, m_resolved.GetAddressOf())) ||
		FAILED(device->CreateShaderResourceView(m_resolved.Get(), nullptr, m_resolvedSrv.GetAddressOf()))) {
		LOG_WARN("Render", "resolve target for post-processing could not be created (%ux%u)", m_width, m_height);
		m_resolvedSrv.Reset();
		m_resolved.Reset();
		return false;
	}
	return true;
}

bool SceneTarget::Create(ID3D11Device* device, int samples, uint32_t width, uint32_t height)
{
	// 使えるサンプル数まで下げる(色と深度の両方で品質レベルが1以上あること)。
	int use = samples;
	while (use > 1) {
		if (use > m_sampleCap) {
			use /= 2;
			continue;
		}
		UINT colorQuality = 0, depthQuality = 0;
		const bool colorOk = SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_R8G8B8A8_UNORM, static_cast<UINT>(use), &colorQuality)) && colorQuality > 0;
		const bool depthOk = SUCCEEDED(device->CheckMultisampleQualityLevels(DXGI_FORMAT_D32_FLOAT, static_cast<UINT>(use), &depthQuality)) && depthQuality > 0;
		if (colorOk && depthOk) break;
		use /= 2;
	}
	if (use != samples) {
		LOG_WARN("Render", "MSAA %dx is not supported by the device; using %dx", samples, use);
	}

	DestroyTargets();

	D3D11_TEXTURE2D_DESC desc{};
	desc.Width = width;
	desc.Height = height;
	desc.MipLevels = 1;
	desc.ArraySize = 1;
	desc.SampleDesc.Count = static_cast<UINT>(use);
	desc.SampleDesc.Quality = 0;
	desc.Usage = D3D11_USAGE_DEFAULT;

	// 色: バックバッファと同じ形式(R8G8B8A8_UNORM。ガンマ空間のまま=今のブレンド結果を変えない)。
	// 単一サンプルのときは、後処理が読めるようにSRVにもできる形にしておく。
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.BindFlags = D3D11_BIND_RENDER_TARGET | (use == 1 ? D3D11_BIND_SHADER_RESOURCE : 0u);
	HRESULT hr = device->CreateTexture2D(&desc, nullptr, m_color.GetAddressOf());
	if (FAILED(hr)) {
		LOG_WARN("Render", "scene color target creation failed (hr=0x%08X, %dx%d, samples=%d)", static_cast<unsigned>(hr), static_cast<int>(width), static_cast<int>(height), use);
		DestroyTargets();
		return false;
	}
	D3D11_RENDER_TARGET_VIEW_DESC rtvDesc{};
	rtvDesc.Format = desc.Format;
	rtvDesc.ViewDimension = use > 1 ? D3D11_RTV_DIMENSION_TEXTURE2DMS : D3D11_RTV_DIMENSION_TEXTURE2D;
	hr = device->CreateRenderTargetView(m_color.Get(), &rtvDesc, m_colorRtv.GetAddressOf());
	if (FAILED(hr)) {
		LOG_WARN("Render", "scene color view creation failed (hr=0x%08X)", static_cast<unsigned>(hr));
		DestroyTargets();
		return false;
	}

	if (use == 1) {
		// 後処理の入力として読めるようにする(N>1は、解決先の別のテクスチャを使う)。
		hr = device->CreateShaderResourceView(m_color.Get(), nullptr, m_colorSrv.GetAddressOf());
		if (FAILED(hr)) {
			LOG_WARN("Render", "scene color SRV creation failed (hr=0x%08X)", static_cast<unsigned>(hr));
			DestroyTargets();
			return false;
		}
	}

	// 深度: 今のバックバッファ用と同じD32_FLOAT(サンプル数だけ色と合わせる)。
	// Typeless so that the same texture can also be read by the particle pixel shader (soft particles).
	desc.Format = DXGI_FORMAT_R32_TYPELESS;
	desc.BindFlags = D3D11_BIND_DEPTH_STENCIL | D3D11_BIND_SHADER_RESOURCE;
	hr = device->CreateTexture2D(&desc, nullptr, m_depth.GetAddressOf());
	if (FAILED(hr)) {
		LOG_WARN("Render", "scene depth target creation failed (hr=0x%08X)", static_cast<unsigned>(hr));
		DestroyTargets();
		return false;
	}
	D3D11_DEPTH_STENCIL_VIEW_DESC dsvDesc{};
	dsvDesc.Format = DXGI_FORMAT_D32_FLOAT;
	dsvDesc.ViewDimension = use > 1 ? D3D11_DSV_DIMENSION_TEXTURE2DMS : D3D11_DSV_DIMENSION_TEXTURE2D;
	hr = device->CreateDepthStencilView(m_depth.Get(), &dsvDesc, m_depthDsv.GetAddressOf());
	if (FAILED(hr)) {
		LOG_WARN("Render", "scene depth view creation failed (hr=0x%08X)", static_cast<unsigned>(hr));
		DestroyTargets();
		return false;
	}

	// Soft particles (optional): a read-only depth view (so the depth test still works while the depth is sampled) and an SRV. A failure here
	// only turns soft particles off; the scene target itself is still usable.
	dsvDesc.Flags = D3D11_DSV_READ_ONLY_DEPTH;
	D3D11_SHADER_RESOURCE_VIEW_DESC srvDesc{};
	srvDesc.Format = DXGI_FORMAT_R32_FLOAT;
	if (use > 1) {
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2DMS;
	} else {
		srvDesc.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		srvDesc.Texture2D.MipLevels = 1;
	}
	if (FAILED(device->CreateDepthStencilView(m_depth.Get(), &dsvDesc, m_depthRoDsv.GetAddressOf())) ||
		FAILED(device->CreateShaderResourceView(m_depth.Get(), &srvDesc, m_depthSrv.GetAddressOf()))) {
		LOG_WARN("Render", "scene depth SRV / read-only view creation failed; soft particles are off");
		m_depthRoDsv.Reset();
		m_depthSrv.Reset();
	}

	m_activeSamples = use;
	m_width = width;
	m_height = height;
	LOG_INFO("Render", "scene target created: %dx%d samples=%d (requested %d)", static_cast<int>(width), static_cast<int>(height), use, samples);
	return true;
}

SceneTarget::Views SceneTarget::BeginFrame(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* backRtv,
	ID3D11DepthStencilView* backDsv, uint32_t width, uint32_t height)
{
	m_offscreenNow = false;

	// 後処理のパス(FXAAなど)が有効なら、MSAAなし(要求がオフ)でもオフスクリーンに描く。
	m_postNow = PostProcess::Get().AnyActive(device, m_requestedOffscreen);
	m_postPasses = m_postNow ? PostProcess::Get().GetInfo().active : 0;
	const bool wantOffscreen = m_requestedOffscreen || m_postNow;

	if (wantOffscreen) {
		// 要求が変わった(または画面サイズが変わった)ときだけ作り直す。失敗した要求は、要求が変わるまで再試行しない。
		const bool sameFailedRequest = m_failed && m_failedSamples == m_requestedSamples && m_failedOffscreen == wantOffscreen;
		const bool haveTargets = m_color && m_activeSamples > 0;
		const bool needCreate = !sameFailedRequest && (!haveTargets || m_width != width || m_height != height || m_creationSamples != m_requestedSamples || m_creationCap != m_sampleCap);
		if (needCreate) {
			m_failed = false;
			if (Create(device, m_requestedSamples, width, height)) {
				m_creationSamples = m_requestedSamples;
				m_creationCap = m_sampleCap;
			} else {
				m_failed = true;
				m_failedSamples = m_requestedSamples;
				m_failedOffscreen = wantOffscreen;
			}
		}
		if (m_color && m_activeSamples > 0 && !(m_failed && sameFailedRequest)) {
			m_offscreenNow = true;
			Fx::SetSoftDepthSource(m_depthSrv.Get(), m_depthRoDsv.Get(), m_depth.Get(), m_activeSamples);	// soft particles read this frame's scene depth
			// Glow buffer (bloom): published only while a pass that uses it (bloom) runs this frame; otherwise it is released so it costs no memory.
			m_glowPublished = false;
			if (PostProcess::Get().WantsGlowBuffer() && EnsureGlow(device)) {
				Fx::PublishGlowTarget(m_glowRtv.Get(), m_glowSrv.Get(), m_depth.Get(), m_activeSamples);
				m_glowPublished = true;
			} else {
				if (m_glow) DestroyGlow();
				Fx::ClearGlowTarget();
			}
			ID3D11RenderTargetView* rtv = m_colorRtv.Get();
			context->OMSetRenderTargets(1, &rtv, m_depthDsv.Get());
			GpuProfiler::FrameBegin(device, context);	// GPU の計測(Debug の道具。既定はオフ)
			GpuProfiler::Begin(GpuProfiler::Scene);
			return Views{ m_colorRtv.Get(), m_depthDsv.Get() };
		}
	} else {
		m_failed = false;
		if (m_color) {
			DestroyTargets();
		}
	}

	// No scene depth to sample on the direct path (the back buffer's depth is not an SRV): soft particles stay off there.
	Fx::ClearSoftDepthSource();
	Fx::ClearGlowTarget();
	m_glowPublished = false;
	// オフ(または作成失敗): 今まで通りバックバッファ+Rendererの深度へ直接描く。
	// オフスクリーンから戻った直後だけ、バインドを戻す(HUDのためにバックバッファ(深度なし)のままになっているため)。
	if (m_needRebindBackbuffer) {
		ID3D11RenderTargetView* rtv = backRtv;
		context->OMSetRenderTargets(1, &rtv, backDsv);
		m_needRebindBackbuffer = false;
	}
	return Views{ backRtv, backDsv };
}

void SceneTarget::EndScene(ID3D11DeviceContext* context, IDXGISwapChain* swapChain, ID3D11RenderTargetView* backRtv)
{
	if (!m_offscreenNow || !m_color) {
		return;
	}
	GpuProfiler::End(GpuProfiler::Scene);

	Microsoft::WRL::ComPtr<ID3D11Texture2D> backBuffer;
	if (SUCCEEDED(swapChain->GetBuffer(0, IID_PPV_ARGS(backBuffer.GetAddressOf()))) && backBuffer) {
		// 解決(コピー)の対象が今の描画先にならないよう、いったん全部外してから行う。
		context->OMSetRenderTargets(0, nullptr, nullptr);

		// ---- 後処理の入口 ----------------------------------------------------------------------------------
		// 有効なパス(post/PostProcess。FXAAなど)があれば、解決後の1サンプルの色(SRVつき)を入力にしてパスを順に通し、
		// 最後の結果をバックバッファへ書く。パスが無い、またはパスを通せなかったときは、従来どおり直接解決する。
		// HUD(ImGui・Hud2D)はこの後で描くので、後処理は掛からない。
		// ---------------------------------------------------------------------------------------------------
		// MSAAは、スワップチェーンの画像へ直接ではなく、いったん自前の1サンプルのテクスチャへ解決してからコピーする
		// (実測: このGPU(AMD Radeon Graphics)ではスワップチェーンへの直接の解決が約1.9ms、自前のテクスチャへの解決+コピーが約0.5ms。画素は同じ)。
		Microsoft::WRL::ComPtr<ID3D11Device> device;
		context->GetDevice(device.GetAddressOf());
		ID3D11ShaderResourceView* source = nullptr;	// 解決後の1サンプルの色(後処理の入力・バックバッファへのコピー元)
		ID3D11Texture2D* sourceTexture = nullptr;
		if (m_activeSamples > 1) {
			if (device && EnsureResolved(device.Get())) {
				context->ResolveSubresource(m_resolved.Get(), 0, m_color.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);
				source = m_resolvedSrv.Get();
				sourceTexture = m_resolved.Get();
			}
		} else {
			source = m_colorSrv.Get();
			sourceTexture = m_color.Get();
		}
		bool postDone = false;
		if (m_postNow && device && source) {
			postDone = PostProcess::Get().Run(device.Get(), context, source, backRtv, m_width, m_height);
		}
		if (!postDone) {
			if (sourceTexture) {
				context->CopyResource(backBuffer.Get(), sourceTexture);
			} else {
				// 解決用のテクスチャを作れなかったときだけ、直接解決する。
				context->ResolveSubresource(backBuffer.Get(), 0, m_color.Get(), 0, DXGI_FORMAT_R8G8B8A8_UNORM);
			}
		}
		++m_frames;
	}

	// HUD(ImGui)は、バックバッファ(深度なし)へ描く。次のBeginFrameで、直描きに戻るならバインドし直す。
	ID3D11RenderTargetView* rtv = backRtv;
	context->OMSetRenderTargets(1, &rtv, nullptr);
	m_needRebindBackbuffer = true;
	GpuProfiler::FrameEnd();
}
