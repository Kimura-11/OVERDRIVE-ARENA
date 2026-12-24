#pragma once
//==============================================================================
// BloomPass.h(2026-11-25)
//
//   ブルーム(光るものの周りに、にじんだ光彩を足す後処理)。光らせたいもの(加算の粒子など)だけを描いた「発光のバッファ」
//   (system/GlowTarget。ParticleRenderer が BatchParams::glow > 0 のバッチをもう一度描く)をぼかして、シーンの色へ足す。
//   シーンは R8G8B8A8_UNORM(ガンマ空間・HDRではない)のまま。明るさのしきい値で光らせる方式ではないので、ボール・床のライン・
//   ゴールポスト・太陽など、もともと明るい物は光らない。
//
//   [流れ] PreDraw: 発光のバッファ → 1/2(MSAAのサンプルもここで平均)→ 1/4 → 1/8 → 1/16 → 1/32 と縮め、逆の順に3×3のテントで広げながら
//          同じ大きさの段と混ぜる(混ぜる割合=BloomRadius)。Setup: シーン+ぼかした発光×BloomIntensity を出力する(最後の1回)。
//   [働く条件] Bloom(Render グループ)がオンで、MSAA か FXAA でオフスクリーンになっているとき(NeedsOffscreenFromOthers)。
//          AAと後処理を全部切った直描きの経路では働かず、発光のバッファも作られない。
//          発光が1つも描かれなかったフレームは、パスごと飛ばす(ActiveThisFrame)。
//   [順番] post/PostRegistry.cpp で FXAA の前(解決後のシーンに光彩を足し、そのあとFXAA)。HUD は後処理の後なので掛からない。
//==============================================================================
#include "IPostPass.h"
#include <cstdint>
#include <memory>
#include <wrl/client.h>

class BloomPass : public IPostPass {
public:
	const char* Name() const override { return "bloom"; }
	bool IsEnabled() const override;
	bool Prepare(ID3D11Device* device) override;
	void Setup(const PostPassContext& c) override;
	void Release() override;
	bool NeedsOffscreenFromOthers() const override { return true; }
	bool UsesGlowBuffer() const override { return true; }
	bool ActiveThisFrame() const override;
	void PreDraw(const PostPassContext& c) override;

	static constexpr int kLevels = 5;	// 縮小の段の数(1/2〜1/32)

private:
	struct Level {
		Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
		Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
		uint32_t width = 0;
		uint32_t height = 0;
	};
	bool EnsureLevels(ID3D11Device* device, uint32_t width, uint32_t height);
	void ReleaseLevels();
	void SetConstants(ID3D11DeviceContext* ctx, const float a[4]);
	void DrawTo(ID3D11DeviceContext* ctx, const Level& out);

	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_prefilterPS;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_downPS;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_upPS;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_compositePS;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb;
	DXGI_FORMAT m_levelFormat = DXGI_FORMAT_UNKNOWN;
	Level m_down[kLevels];			// 1/2, 1/4, ... (m_down[0] は発光のバッファの半分の大きさの平均)
	Level m_up[kLevels - 1];		// m_up[i] は m_down[i] と同じ大きさ。m_up[0] が最後のぼかし
	int m_levelCount = 0;			// 実際に作った段の数(小さい画面では減る)
	bool m_frameOk = false;			// 今フレームの PreDraw でぼかしを作れたか(作れなければ Setup はシーンをそのまま出す)
	uint32_t m_srcWidth = 0;
	uint32_t m_srcHeight = 0;
};

std::unique_ptr<IPostPass> MakeBloomPass();

// 検証用(GET_RENDER): ブルームのパスを実際に通した回数(起動からの累計)。
uint32_t BloomPassRunCount();
