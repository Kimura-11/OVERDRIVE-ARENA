#include "GlowTarget.h"
#include <wrl/client.h>

namespace Fx {

	namespace {
		struct GlowState {
			Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
			Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
			ID3D11Resource* depthTexture = nullptr;	// 照合用(所有しない)。発光を描くとき、結ばれている深度がシーンの深度かを確かめる
			int samples = 0;
			bool used = false;	// このフレームに発光を描いた(=消去済み)
		} g_glow;
	}

	void PublishGlowTarget(ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* srv, ID3D11Resource* depthTexture, int samples)
	{
		g_glow.rtv = rtv;
		g_glow.srv = srv;
		g_glow.depthTexture = depthTexture;
		g_glow.samples = samples;
		g_glow.used = false;
	}

	void ClearGlowTarget()
	{
		g_glow = GlowState{};
	}

	ID3D11RenderTargetView* AcquireGlowTargetForDraw(ID3D11DeviceContext* context, ID3D11Resource* boundDepthTexture)
	{
		if (!g_glow.rtv || !context || !boundDepthTexture || boundDepthTexture != g_glow.depthTexture) {
			return nullptr;
		}
		if (!g_glow.used) {
			const float zero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
			context->ClearRenderTargetView(g_glow.rtv.Get(), zero);
			g_glow.used = true;
		}
		return g_glow.rtv.Get();
	}

	bool IsGlowTargetPublished()
	{
		return g_glow.rtv != nullptr;
	}

	bool GlowUsedThisFrame()
	{
		return g_glow.rtv != nullptr && g_glow.used;
	}

	bool GetGlowSource(ID3D11ShaderResourceView** outSrv, int* outSamples)
	{
		if (outSrv) *outSrv = g_glow.srv.Get();
		if (outSamples) *outSamples = g_glow.samples;
		return g_glow.srv != nullptr && g_glow.samples > 0;
	}

} // namespace Fx
