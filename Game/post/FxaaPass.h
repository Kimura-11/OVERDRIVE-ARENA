#pragma once
//==============================================================================
// FxaaPass.h
//
//   FXAA(画面の色だけを見て、明るさの差が大きい縁をぼかして階段状のギザギザを減らす後処理)。
//   MSAAが効かない、シェーダーで描いた線(ガラスの格子線・床の芝のライン)のギザギザ・ちらつきを減らすのが目的。
//   シェーダー: shader/fxaaPS.hlsl(自作。出典・ライセンスはそのコメント)。
//   オン/オフ: RenderSettings::IsFxaaEnabled()(設定のRenderグループ「Fxaa」)。
//   読み込みに失敗したら(ファイルが無い・HLSLのエラー)、ダイアログを出さずログ([Post])に警告を出し、後処理なしの今の描画に戻る。
//==============================================================================
#include "IPostPass.h"
#include <memory>
#include <wrl/client.h>

class FxaaPass : public IPostPass {
public:
	const char* Name() const override { return "fxaa"; }
	bool IsEnabled() const override;
	bool Prepare(ID3D11Device* device) override;
	void Setup(const PostPassContext& c) override;
	void Release() override;

private:
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_ps;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb;
};

std::unique_ptr<IPostPass> MakeFxaaPass();
