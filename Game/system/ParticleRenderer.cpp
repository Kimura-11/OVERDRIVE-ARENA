#include "ParticleRenderer.h"
#include <cstring>
#include <iostream>
#include <iterator>
#include "renderer.h"
#include "dx11helper.h"
#include "ShaderCache.h"
#include "GlowTarget.h"
#include "GpuProfiler.h"	// GPU の計測(Debug の道具。発光の2回目の描画の区間)

namespace Fx {

	namespace {
		// Scene depth published by SceneTarget (see ParticleRenderer.h).
		struct SoftDepth {
			Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
			Microsoft::WRL::ComPtr<ID3D11DepthStencilView> readOnlyDsv;
			ID3D11Resource* texture = nullptr;	// identity only (not owned); used to check that the bound DSV belongs to this texture
			int samples = 0;
		} g_softDepth;
		SoftParticleSwitches g_softSwitches;
	}

	void SetSoftDepthSource(ID3D11ShaderResourceView* srv, ID3D11DepthStencilView* readOnlyDsv, ID3D11Resource* depthTexture, int samples)
	{
		g_softDepth.srv = srv;
		g_softDepth.readOnlyDsv = readOnlyDsv;
		g_softDepth.texture = depthTexture;
		g_softDepth.samples = samples;
	}

	void ClearSoftDepthSource()
	{
		g_softDepth = SoftDepth{};
	}

	bool GetSoftDepthSource(ID3D11ShaderResourceView** outSrv, int* outSamples)
	{
		if (outSrv) {
			*outSrv = g_softDepth.srv.Get();
		}
		if (outSamples) {
			*outSamples = g_softDepth.samples;
		}
		return g_softDepth.srv != nullptr && g_softDepth.samples > 0;
	}

	SoftParticleSwitches& GetSoftParticleSwitches()
	{
		return g_softSwitches;
	}

	bool ParticleRenderer::Create(int maxInstances)
	{
		Release();
		ID3D11Device* device = Renderer::GetDevice();
		if (!device || maxInstances <= 0) {
			return false;
		}

		// 頂点データはインスタンスごとの1本(スロット0)だけ。4隅はVSがSV_VertexIDから作る。
		D3D11_INPUT_ELEMENT_DESC layout[] = {
			{ "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0,  0, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
			{ "TEXCOORD", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 16, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
			{ "COLOR",    0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 32, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
			{ "TEXCOORD", 1, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 48, D3D11_INPUT_PER_INSTANCE_DATA, 1 },
		};
		// コンパイルは ShaderCache を通す(dx11helper と同じ引数・フラグ)。使い回しの側で失敗したら、今までの dx11helper の関数を
		// そのまま呼び直す(ダイアログ・エラー出力・その後の状態を今と同じにする)。
		if (!ShaderCache::CreateVertexShader(device, "shader/particleVS.hlsl", "main", "vs_5_0",
				layout, static_cast<unsigned int>(std::size(layout)), m_vs.GetAddressOf(), m_layout.GetAddressOf())
			&& !CreateVertexShader(device, "shader/particleVS.hlsl", "main", "vs_5_0",
				layout, static_cast<unsigned int>(std::size(layout)), m_vs.GetAddressOf(), m_layout.GetAddressOf())) {
			std::cerr << "ParticleRenderer: failed to create particleVS" << std::endl;
			Release();
			return false;
		}
		if (!ShaderCache::CreatePixelShader(device, "shader/particlePS.hlsl", "main", "ps_5_0", m_ps.GetAddressOf())
			&& !CreatePixelShader(device, "shader/particlePS.hlsl", "main", "ps_5_0", m_ps.GetAddressOf())) {
			std::cerr << "ParticleRenderer: failed to create particlePS" << std::endl;
			Release();
			return false;
		}

		D3D11_BUFFER_DESC bd{};
		bd.ByteWidth = static_cast<UINT>(sizeof(ParticleInstance)) * static_cast<UINT>(maxInstances);
		bd.Usage = D3D11_USAGE_DYNAMIC;
		bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
		bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		if (FAILED(device->CreateBuffer(&bd, nullptr, m_instanceBuffer.GetAddressOf()))) {
			Release();
			return false;
		}

		// PSのb7(バッチごとの定数)。BatchParamsを16バイトで持つ。
		D3D11_BUFFER_DESC pd{};
		pd.ByteWidth = 32;	// float4 (rgbMix, alphaScale, 0, 0) + float4 (softWidth, samples, isMsaa, sample0Only)
		pd.Usage = D3D11_USAGE_DYNAMIC;
		pd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
		pd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
		if (FAILED(device->CreateBuffer(&pd, nullptr, m_paramsBuffer.GetAddressOf()))) {
			Release();
			return false;
		}

		// ブレンド: PSがアルファ乗算済みの色を出すので、加算は(ONE,ONE)、通常は(ONE,INV_SRC_ALPHA)。
		D3D11_BLEND_DESC blend{};
		blend.RenderTarget[0].BlendEnable = TRUE;
		blend.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
		blend.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
		blend.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
		blend.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ZERO;
		blend.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
		blend.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
		blend.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
		device->CreateBlendState(&blend, m_blendAdditive.GetAddressOf());
		blend.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
		device->CreateBlendState(&blend, m_blendAlpha.GetAddressOf());

		// 深度: テストはする(車・ボール・床に隠れる)が書き込まない(粒子同士で欠けない)。
		D3D11_DEPTH_STENCIL_DESC depth{};
		depth.DepthEnable = TRUE;
		depth.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
		depth.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
		depth.StencilEnable = FALSE;
		device->CreateDepthStencilState(&depth, m_depthState.GetAddressOf());
		// 深度テストなし(BatchParams::depthTest=falseのバッチだけ使う。書き込みもしない)。
		depth.DepthEnable = FALSE;
		device->CreateDepthStencilState(&depth, m_depthStateNoTest.GetAddressOf());

		D3D11_RASTERIZER_DESC raster{};
		raster.FillMode = D3D11_FILL_SOLID;
		raster.CullMode = D3D11_CULL_NONE;
		raster.DepthClipEnable = TRUE;
		device->CreateRasterizerState(&raster, m_rasterState.GetAddressOf());

		if (!m_blendAdditive || !m_blendAlpha || !m_depthState || !m_depthStateNoTest || !m_rasterState) {
			Release();
			return false;
		}
		m_capacity = maxInstances;
		m_cursor = 0;
		m_ready = true;
		return true;
	}

	void ParticleRenderer::Release()
	{
		m_ready = false;
		m_inFrame = false;
		m_capacity = 0;
		m_cursor = 0;
		m_saved = Saved{};
		m_vs.Reset();
		m_ps.Reset();
		m_layout.Reset();
		m_instanceBuffer.Reset();
		m_paramsBuffer.Reset();
		m_blendAdditive.Reset();
		m_blendAlpha.Reset();
		m_depthState.Reset();
		m_depthStateNoTest.Reset();
		m_rasterState.Reset();
	}

	void ParticleRenderer::Begin()
	{
		if (!m_ready || m_inFrame) {
			return;
		}
		ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
		Saved& s = m_saved;
		s = Saved{};
		ctx->OMGetBlendState(s.blend.GetAddressOf(), s.blendFactor, &s.sampleMask);
		ctx->OMGetDepthStencilState(s.depth.GetAddressOf(), &s.stencilRef);
		ctx->RSGetState(s.raster.GetAddressOf());
		ctx->IAGetInputLayout(s.layout.GetAddressOf());
		ctx->IAGetPrimitiveTopology(&s.topology);
		ctx->VSGetShader(s.vs.GetAddressOf(), nullptr, nullptr);
		ctx->PSGetShader(s.ps.GetAddressOf(), nullptr, nullptr);
		ctx->GSGetShader(s.gs.GetAddressOf(), nullptr, nullptr);
		ctx->IAGetVertexBuffers(0, 1, s.vertexBuffer.GetAddressOf(), &s.vertexStride, &s.vertexOffset);
		ctx->VSGetConstantBuffers(7, 1, s.vsConstant7.GetAddressOf());
		ctx->PSGetConstantBuffers(7, 1, s.psConstant7.GetAddressOf());
		ctx->PSGetShaderResources(0, 1, s.psSrv0.GetAddressOf());
		ctx->OMGetRenderTargets(1, s.rtv.GetAddressOf(), s.dsv.GetAddressOf());

		ctx->OMSetDepthStencilState(m_depthState.Get(), 0);
		ctx->RSSetState(m_rasterState.Get());
		ctx->IASetInputLayout(m_layout.Get());
		ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP);
		ctx->VSSetShader(m_vs.Get(), nullptr, 0);
		ctx->PSSetShader(m_ps.Get(), nullptr, 0);
		ctx->GSSetShader(nullptr, nullptr, 0);
		m_inFrame = true;
	}

	void ParticleRenderer::DrawBatch(const ParticleInstance* instances, int count, ID3D11ShaderResourceView* texture, bool additive,
		const BatchParams& params)
	{
		if (!m_ready || !m_inFrame || count <= 0 || !texture) {
			return;
		}
		if (count > m_capacity) {
			count = m_capacity;
		}
		ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();

		// リング書き込み: 末尾まで書いたらDISCARDで先頭へ戻る(GPUが使用中の範囲は上書きしない)。
		D3D11_MAP mapType = D3D11_MAP_WRITE_NO_OVERWRITE;
		if (m_cursor + count > m_capacity) {
			mapType = D3D11_MAP_WRITE_DISCARD;
			m_cursor = 0;
		} else if (m_cursor == 0) {
			mapType = D3D11_MAP_WRITE_DISCARD;
		}
		D3D11_MAPPED_SUBRESOURCE mapped{};
		if (FAILED(ctx->Map(m_instanceBuffer.Get(), 0, mapType, 0, &mapped))) {
			return;
		}
		std::memcpy(static_cast<ParticleInstance*>(mapped.pData) + m_cursor, instances, sizeof(ParticleInstance) * static_cast<size_t>(count));
		ctx->Unmap(m_instanceBuffer.Get(), 0);

		// バッチごとのPS定数(b7)。
		D3D11_MAPPED_SUBRESOURCE paramMapped{};
		if (FAILED(ctx->Map(m_paramsBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &paramMapped))) {
			return;
		}
		// Soft particles: only when this batch asks for it, the switch is on and the scene depth is published. The first such batch swaps in the
		// read-only depth view and binds the depth SRVs (t1 = multisampled, t2 = single sample; the unused one stays null). With every width 0
		// nothing below changes the pipeline, so the output is the same as before.
		const SoftParticleSwitches& sw = g_softSwitches;
		const bool wantSoft = sw.enabled && params.softWidth > 0.0f && g_softDepth.srv && g_softDepth.readOnlyDsv;
		if (wantSoft && !m_saved.softBound) {
			// Only valid when the depth view bound now belongs to the published depth texture (otherwise reading it could be a stale / other frame).
			Microsoft::WRL::ComPtr<ID3D11Resource> boundTexture;
			if (m_saved.dsv) {
				m_saved.dsv->GetResource(boundTexture.GetAddressOf());
			}
			if (boundTexture.Get() == g_softDepth.texture && m_saved.rtv) {
				ID3D11RenderTargetView* rtv = m_saved.rtv.Get();
				ctx->OMSetRenderTargets(1, &rtv, g_softDepth.readOnlyDsv.Get());
				ID3D11ShaderResourceView* depthSrv = g_softDepth.srv.Get();
				ID3D11ShaderResourceView* none = nullptr;
				ctx->PSSetShaderResources(g_softDepth.samples > 1 ? 1 : 2, 1, &depthSrv);
				ctx->PSSetShaderResources(g_softDepth.samples > 1 ? 2 : 1, 1, &none);
				m_saved.softBound = true;
			}
		}
		const bool softActive = wantSoft && m_saved.softBound;
		float* paramData = static_cast<float*>(paramMapped.pData);
		paramData[0] = params.rgbMix;
		paramData[1] = params.alphaScale;
		paramData[2] = 0.0f;
		paramData[3] = 0.0f;
		paramData[4] = softActive ? params.softWidth : 0.0f;
		paramData[5] = static_cast<float>(g_softDepth.samples);
		paramData[6] = g_softDepth.samples > 1 ? 1.0f : 0.0f;
		paramData[7] = sw.sample0Only ? 1.0f : 0.0f;
		ctx->Unmap(m_paramsBuffer.Get(), 0);
		ID3D11Buffer* paramCb = m_paramsBuffer.Get();
		ctx->PSSetConstantBuffers(7, 1, &paramCb);

		const float blendFactor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
		ctx->OMSetBlendState(additive ? m_blendAdditive.Get() : m_blendAlpha.Get(), blendFactor, 0xffffffff);
		// 深度: 既定(テストする)はBegin()で設定したものと同じ状態を毎回設定し直すだけなので、従来の描画と変わらない。
		ctx->OMSetDepthStencilState(params.depthTest ? m_depthState.Get() : m_depthStateNoTest.Get(), 0);
		ctx->PSSetShaderResources(0, 1, &texture);
		ID3D11Buffer* vb = m_instanceBuffer.Get();
		const UINT stride = sizeof(ParticleInstance);
		const UINT offset = 0;
		ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
		ctx->DrawInstanced(4, static_cast<UINT>(count), 0, static_cast<UINT>(m_cursor));

		// Bloom (2026-11-25): a glowing batch is drawn once more, additively, into the glow buffer (system/GlowTarget), with the same instances,
		// the same depth view (so opaque geometry hides it) and the same soft width. The scene draw above is unchanged by this.
		if (params.glow > 0.0f && m_saved.rtv) {
			if (!m_saved.glowChecked) {
				m_saved.glowChecked = true;
				Microsoft::WRL::ComPtr<ID3D11Resource> boundTexture;
				if (m_saved.dsv) {
					m_saved.dsv->GetResource(boundTexture.GetAddressOf());
				}
				m_saved.glowRtv = AcquireGlowTargetForDraw(ctx, boundTexture.Get());
			}
			if (m_saved.glowRtv) {
				D3D11_MAPPED_SUBRESOURCE glowMapped{};
				if (SUCCEEDED(ctx->Map(m_paramsBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &glowMapped))) {
					float* g = static_cast<float*>(glowMapped.pData);
					g[0] = params.rgbMix;
					g[1] = params.alphaScale;
					g[2] = params.glow;	// colour multiplier (particlePS: g_glowScale)
					g[3] = 0.0f;
					g[4] = softActive ? params.softWidth : 0.0f;
					g[5] = static_cast<float>(g_softDepth.samples);
					g[6] = g_softDepth.samples > 1 ? 1.0f : 0.0f;
					g[7] = sw.sample0Only ? 1.0f : 0.0f;
					ctx->Unmap(m_paramsBuffer.Get(), 0);
					ID3D11DepthStencilView* dsv = m_saved.softBound ? g_softDepth.readOnlyDsv.Get() : m_saved.dsv.Get();
					ID3D11RenderTargetView* glowRtv = m_saved.glowRtv.Get();
					ctx->OMSetRenderTargets(1, &glowRtv, dsv);
					ctx->OMSetBlendState(m_blendAdditive.Get(), blendFactor, 0xffffffff);
					GpuProfiler::Begin(GpuProfiler::Glow);
					ctx->DrawInstanced(4, static_cast<UINT>(count), 0, static_cast<UINT>(m_cursor));
					GpuProfiler::End(GpuProfiler::Glow);
					ID3D11RenderTargetView* sceneRtv = m_saved.rtv.Get();
					ctx->OMSetRenderTargets(1, &sceneRtv, dsv);
				}
			}
		}
		m_cursor += count;
	}

	void ParticleRenderer::End()
	{
		if (!m_ready || !m_inFrame) {
			return;
		}
		ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
		const Saved& s = m_saved;
		if (s.softBound) {
			// Unbind the depth SRVs first, then put back the original (writable) depth view.
			ID3D11ShaderResourceView* none[2] = { nullptr, nullptr };
			ctx->PSSetShaderResources(1, 2, none);
			ID3D11RenderTargetView* rtv = s.rtv.Get();
			ctx->OMSetRenderTargets(1, &rtv, s.dsv.Get());
		}
		ctx->OMSetBlendState(s.blend.Get(), s.blendFactor, s.sampleMask);
		ctx->OMSetDepthStencilState(s.depth.Get(), s.stencilRef);
		ctx->RSSetState(s.raster.Get());
		ctx->IASetInputLayout(s.layout.Get());
		ctx->IASetPrimitiveTopology(s.topology);
		ctx->VSSetShader(s.vs.Get(), nullptr, 0);
		ctx->PSSetShader(s.ps.Get(), nullptr, 0);
		ctx->GSSetShader(s.gs.Get(), nullptr, 0);
		ID3D11Buffer* vb = s.vertexBuffer.Get();
		ctx->IASetVertexBuffers(0, 1, &vb, &s.vertexStride, &s.vertexOffset);
		ID3D11Buffer* cb7 = s.vsConstant7.Get();
		ctx->VSSetConstantBuffers(7, 1, &cb7);
		ID3D11Buffer* psCb7 = s.psConstant7.Get();
		ctx->PSSetConstantBuffers(7, 1, &psCb7);
		ID3D11ShaderResourceView* srv0 = s.psSrv0.Get();
		ctx->PSSetShaderResources(0, 1, &srv0);
		m_saved = Saved{};
		m_inFrame = false;
	}

} // namespace Fx
