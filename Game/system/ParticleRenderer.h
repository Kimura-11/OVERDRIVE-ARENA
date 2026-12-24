#pragma once
//==============================================================================
// ParticleRenderer.h
//
//   ブーストエフェクト(effects/defs/BoostEffect)用の、粒子(板ポリ)をインスタンス描画する部品。
//   1粒子=1インスタンス(64バイト)。頂点バッファは無く、VSがSV_VertexIDから4隅を作り、
//   Viewの行列からカメラの右・上を取り出して板をカメラへ向ける(particleVS.hlsl)。
//   加算/通常(煙)の2通りのブレンドは、PSが「アルファ乗算済み」の色を出力するので
//   ブレンドステートだけで切り替わる(particlePS.hlsl)。
//
//   他の描画へ影響しないよう、Begin()で現在のパイプライン状態(ブレンド/深度/ラスタライザー/
//   入力レイアウト/トポロジー/シェーダー/頂点バッファ/b7/PSのt0)を保存し、End()で必ず元に戻す
//   (Arena::DrawTransparentと同じ考え方)。深度は「テストするが書き込まない」、カリングなし。
//==============================================================================
#include <d3d11.h>
#include <wrl/client.h>
#include "CommonTypes.h"

namespace Fx {

	// 1粒子の描画データ(GPUへ渡す。64バイト)。
	struct ParticleInstance {
		float center[3];	// ワールド座標の中心
		float halfWidth;	// 半幅[m]
		float axis[3];		// 筋(ストリーク)の長軸(単位ベクトル)。halfLength<=0なら使わない
		float halfLength;	// 半長[m]。0以下=カメラを向く板(ビルボード)
		float color[4];		// RGBA(アルファ乗算前)
		float rotation;		// ビルボードの板内の回転[rad]
		// 面に寝かせる板の法線(単位ベクトル)。0(既定)なら使わず、従来のビルボード/筋のまま。0でないとき、板は法線の面の上に寝て、
		// 長軸=axisを面へ射影した向き(半長halfLength。0以下なら半幅と同じ=円)、短軸=法線×長軸(半幅halfWidth)になる。
		// BoostEffectなどが書く pad[0..2]=0 は、この領域を0にすることと同じ。
		union {
			float pad[3];
			float normal[3];
		};
	};
	static_assert(sizeof(ParticleInstance) == 64, "ParticleInstance must be 64 bytes");

	// バッチ(1回のDrawBatch)ごとのPS定数(b7。particlePS.hlslのParticleParams)。既定値(1, 1)は元の式そのもの(火花など)。
	struct BatchParams {
		float rgbMix = 1.0f;		// 画像のRGB(明暗)をどれだけ使うか。1=そのまま、0=使わず形(アルファ)だけ
		float alphaScale = 1.0f;	// 最終アルファへの倍率(結果は1で頭打ち)
		bool depthTest = true;		// false=深度テストなしで手前に描く(ボールの接触の光など)。既定のtrueは従来どおり(テストする・書き込まない)
		// Soft particle fade width [m] (0 = off): alpha *= saturate((sceneDepth - fragmentDepth) / softWidth), both in linear view depth.
		// Treated as 0 while no depth source is published or SoftParticleSwitches::enabled is false.
		float softWidth = 0.0f;
		// 発光の強さ(ブルーム。2026-11-25)。0(既定)=光らない(今までどおり)。0より大きいと、シーンへ描いた直後に同じ粒子を
		// 発光のバッファ(system/GlowTarget)へ加算でもう一度描く(色×この値)。後処理のブルームがそれをぼかしてシーンへ足す。
		// 発光のバッファが公開されていないとき(直描き・ブルームが無効)は何もしない。シーンへの描画はこの値に関係なく今と同じ。
		float glow = 0.0f;
	};

	// Scene depth for soft particles. SceneTarget publishes it every frame while the scene is drawn offscreen (and clears it otherwise).
	// srv: the depth texture (R32_FLOAT view; Texture2DMS when samples > 1). readOnlyDsv: a DSV of the same texture created with
	// D3D11_DSV_READ_ONLY_DEPTH. ParticleRenderer binds it while the depth is sampled, so depth testing keeps working without a read/write hazard.
	void SetSoftDepthSource(ID3D11ShaderResourceView* srv, ID3D11DepthStencilView* readOnlyDsv, ID3D11Resource* depthTexture, int samples);
	void ClearSoftDepthSource();
	// Read-only access to the published scene depth for other readers (2026-11-24: the name tags of hud/elements/NameTagHud compare against it after the
	// scene, see Hud2D::BeginDepthOcclusion). False (and outSrv null) when nothing is published (the direct path with AA and post process off).
	// Does not change how the particles use it.
	bool GetSoftDepthSource(ID3D11ShaderResourceView** outSrv, int* outSamples);

	// Comparison switches (not saved; edited from the Effect tuning window).
	struct SoftParticleSwitches {
		bool enabled = true;		// false = every softWidth is treated as 0 (the old look)
		bool sample0Only = false;	// true = read MSAA sample 0 only instead of averaging the linearised depth of every sample
	};
	SoftParticleSwitches& GetSoftParticleSwitches();

	class ParticleRenderer {
	public:
		// シェーダー・ステート・インスタンスバッファを作る。失敗(シェーダーのファイルが無い等)でfalse。
		bool Create(int maxInstances);
		void Release();
		bool IsReady() const { return m_ready; }

		// 描画の開始・終了。Begin/Endの間にDrawBatchを呼ぶ。Endで状態を元に戻す。
		void Begin();
		// paramsを省略すると既定値(1, 1)=画像のRGBをそのまま使い、アルファは倍率なし。
		void DrawBatch(const ParticleInstance* instances, int count, ID3D11ShaderResourceView* texture, bool additive,
			const BatchParams& params = BatchParams());
		void End();

	private:
		bool m_ready = false;
		bool m_inFrame = false;
		int m_capacity = 0;
		int m_cursor = 0;

		Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;
		Microsoft::WRL::ComPtr<ID3D11PixelShader> m_ps;
		Microsoft::WRL::ComPtr<ID3D11InputLayout> m_layout;
		Microsoft::WRL::ComPtr<ID3D11Buffer> m_instanceBuffer;
		Microsoft::WRL::ComPtr<ID3D11Buffer> m_paramsBuffer;	// PS b7 (BatchParams + soft particle settings, 32 bytes)
		Microsoft::WRL::ComPtr<ID3D11BlendState> m_blendAdditive;
		Microsoft::WRL::ComPtr<ID3D11BlendState> m_blendAlpha;
		Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthState;
		Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthStateNoTest;	// 深度テストなし(BatchParams::depthTest=false のバッチだけ)
		Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_rasterState;

		// Begin()で保存する、描画前の状態。
		struct Saved {
			Microsoft::WRL::ComPtr<ID3D11BlendState> blend;
			float blendFactor[4] = {};
			UINT sampleMask = 0xffffffff;
			Microsoft::WRL::ComPtr<ID3D11DepthStencilState> depth;
			UINT stencilRef = 0;
			Microsoft::WRL::ComPtr<ID3D11RasterizerState> raster;
			Microsoft::WRL::ComPtr<ID3D11InputLayout> layout;
			D3D11_PRIMITIVE_TOPOLOGY topology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
			Microsoft::WRL::ComPtr<ID3D11VertexShader> vs;
			Microsoft::WRL::ComPtr<ID3D11PixelShader> ps;
			Microsoft::WRL::ComPtr<ID3D11GeometryShader> gs;
			Microsoft::WRL::ComPtr<ID3D11Buffer> vertexBuffer;
			UINT vertexStride = 0;
			UINT vertexOffset = 0;
			Microsoft::WRL::ComPtr<ID3D11Buffer> vsConstant7;
			Microsoft::WRL::ComPtr<ID3D11Buffer> psConstant7;
			Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> psSrv0;
			Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;	// bound at Begin(); restored at End() if the depth view was swapped
			Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsv;
			bool softBound = false;		// the read-only depth view and the depth SRVs are currently bound
			bool glowChecked = false;	// AcquireGlowTargetForDraw was asked once in this Begin..End (glowRtv is the answer)
			Microsoft::WRL::ComPtr<ID3D11RenderTargetView> glowRtv;	// the glow buffer (bloom), or null when it is not available
		} m_saved;
	};

} // namespace Fx
