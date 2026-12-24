#include "FxaaPass.h"
#include "PostProcess.h"
#include "../system/RenderSettings.h"

namespace {
	// shader/fxaaPS.hlsl の定数バッファb0(16バイト境界)。
	struct FxaaConstants {
		float rcpFrame[2];		// 1/幅, 1/高さ(UV単位の1ピクセル)
		float subpixel;			// 孤立した点・細い線をどれだけ周囲となじませるか(0=なし、1=最大)
		float edgeThreshold;	// 縁とみなす明るさの差の下限(周囲の最大の明るさに対する割合。小さいほど弱い縁まで処理する)
		float edgeThresholdMin;	// 暗い所で縁を無視する絶対値の下限
		float pad[3];
	};
	// 強さ(subpixel・edgeThreshold)はRenderSettings(保存グループRender。FxaaSubpixel / FxaaEdgeThreshold)から毎フレーム読む。
	// 暗い所の下限だけは固定。
	constexpr float kEdgeThresholdMin = 0.0312f;
}

bool FxaaPass::IsEnabled() const
{
	return RenderSettings::IsFxaaEnabled();
}

bool FxaaPass::Prepare(ID3D11Device* device)
{
	Microsoft::WRL::ComPtr<ID3DBlob> code;
	if (!PostCompileShader(L"shader/fxaaPS.hlsl", "ps_5_0", code)) return false;
	if (FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, m_ps.GetAddressOf()))) {
		m_ps.Reset();
		return false;
	}
	D3D11_BUFFER_DESC bd{};
	bd.ByteWidth = sizeof(FxaaConstants);
	bd.Usage = D3D11_USAGE_DEFAULT;
	bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (FAILED(device->CreateBuffer(&bd, nullptr, m_cb.GetAddressOf()))) {
		m_ps.Reset();
		return false;
	}
	return true;
}

void FxaaPass::Setup(const PostPassContext& c)
{
	FxaaConstants k{};
	k.rcpFrame[0] = 1.0f / static_cast<float>(c.width);
	k.rcpFrame[1] = 1.0f / static_cast<float>(c.height);
	k.subpixel = RenderSettings::GetFxaaSubpixel();
	k.edgeThreshold = RenderSettings::GetFxaaEdgeThreshold();
	k.edgeThresholdMin = kEdgeThresholdMin;
	c.context->UpdateSubresource(m_cb.Get(), 0, nullptr, &k, 0, 0);
	ID3D11Buffer* cb = m_cb.Get();
	c.context->PSSetConstantBuffers(0, 1, &cb);
	c.context->PSSetShader(m_ps.Get(), nullptr, 0);
}

void FxaaPass::Release()
{
	m_ps.Reset();
	m_cb.Reset();
}

std::unique_ptr<IPostPass> MakeFxaaPass()
{
	return std::make_unique<FxaaPass>();
}
