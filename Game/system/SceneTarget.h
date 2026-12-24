#pragma once
//==============================================================================
// SceneTarget.h
//
//   シーン(3D・タイトル等の背景)を、バックバッファへ直接ではなく「別の描画先」に描くための土台。
//   アンチエイリアシング(MSAA)と、後から足す後処理(FXAA、超音速のポストエフェクトなど)が共有する。
//   見た目を変える処理はここには無い(描画先の作成・切り替え・解決だけ)。
//
//   [フレームの流れ]  Renderer::Begin → (シーンの描画) → Renderer::EndScene → HUD(ImGui) → Renderer::End(Present)
//     オフ(既定): 何もしない。シーンは今まで通りバックバッファ+Renderer::m_DepthStencilViewへ直接描く(=従来と同じ経路)。
//     オフスクリーン: 色(R8G8B8A8_UNORM、サンプル数N)と深度(D32_FLOAT、同じN)の別の描画先に描き、EndSceneで
//       バックバッファへ解決(N>1: 自前の1サンプルのテクスチャへResolveSubresourceしてからCopyResource、N=1: CopyResource)してから、
//       HUD用にバックバッファ(深度なし)をバインドし直す。(スワップチェーンへ直接解決すると、このGPUでは約1.9ms遅い。段階2cで変更)
//       → HUD(ImGuiの文字・Hud2D)は解決の後に描くので、MSAAでも後処理でも影響を受けない。
//   [後処理(段階2c)]  post/PostProcess の有効なパス(FXAAなど)が1つでもあれば、MSAAなしでもオフスクリーンに描く。EndSceneで、
//       解決後の1サンプルの色(N>1は専用のテクスチャへ解決、N=1は描画先の色そのもの。どちらもSRVつき)を入力にして、パスを登録順に通し、
//       最後の出力をバックバッファへ書く。パスの追加は post/PostRegistry.cpp に1行(このクラスは変えない)。
//       有効なパスが無い、またはパスの読み込みに失敗したときは、後処理なしの今までの解決(ResolveSubresource/CopyResource)のまま。
//   [ヘッドレス] Renderer::Beginが呼ばれない(描画しない)ので、描画先は作られない。Requestだけは受け付ける(GET_RENDERで確認できる)。
//   [サンプル数] 要求の値は1/2/4/8に丸め、デバイスが使えない値は自動で下げてログ([Render])に出す。
//==============================================================================
#include <cstdint>
#include <d3d11.h>
#include <dxgi.h>
#include <wrl/client.h>

class SceneTarget {
public:
	static SceneTarget& Get();

	// 描画先の要求。メインスレッドから呼ぶ。実際の作り直しは次のBeginFrame()で行う(描画の途中では切り替えない)。
	// samples: 1=MSAAなし、2/4/8=MSAA(1,2,4,8以外は近い値へ丸める)。
	// forceOffscreen: samples=1でもオフスクリーン(単一サンプル)に描く。後処理だけを使う場合と、土台の検証用。
	// samples>1 のときは常にオフスクリーン。samples=1・forceOffscreen=false が「オフ」(従来と同じ直描き)。
	void Request(int samples, bool forceOffscreen);

	// 検証用: 「デバイスが使えるサンプル数の上限」を人工的に下げる(1/2/4/8。既定8=デバイスの問い合わせだけに従う)。
	// 上限を超える要求は、使えない値として自動で下げる経路(ログ付き)を通る。次のBeginFrame()で作り直す。
	void SetSampleCap(int cap);

	struct Views {
		ID3D11RenderTargetView* rtv;
		ID3D11DepthStencilView* dsv;
	};
	// Renderer::Beginから。このフレームのシーンの描画先をバインドし、クリア用のビューを返す。
	// オフのときは何もバインドせず、渡されたバックバッファ側のビューをそのまま返す(従来と同じ)。
	Views BeginFrame(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11RenderTargetView* backRtv,
		ID3D11DepthStencilView* backDsv, uint32_t width, uint32_t height);

	// Renderer::EndSceneから(gamedraw、HUDを描く直前)。オフスクリーンのときだけ、バックバッファへ解決し、
	// HUDのためにバックバッファ(深度なし)をバインドする。オフのときは何もしない。
	void EndScene(ID3D11DeviceContext* context, IDXGISwapChain* swapChain, ID3D11RenderTargetView* backRtv);

	// 描画先を解放する(Renderer::Dispose、デバイスを解放する前)。
	void Release();

	struct Info {
		int requestedSamples = 1;		// 要求(丸めた後)
		bool requestedOffscreen = false;	// 要求(forceOffscreen または samples>1)
		int activeSamples = 0;			// 実際に使っているサンプル数(0=オフ=直描き)
		int createdSamples = 0;			// 作ってある描画先のサンプル数(要求より小さければ、使えない値を自動で下げた結果)
		int sampleCap = 8;				// 検証用の上限(SetSampleCap)
		bool offscreen = false;			// 今オフスクリーンに描いているか(要求がオフでも、後処理のパスが有効ならtrue)
		int postPasses = 0;				// 今フレーム、通している後処理のパスの数(0=後処理なし)
		bool failed = false;			// 作成に失敗してオフ(直描き)に戻しているか
		uint32_t frames = 0;			// オフスクリーンで描いて解決したフレーム数
		uint32_t width = 0;
		uint32_t height = 0;
		// 発光のバッファ(system/GlowTarget。ブルーム用。2026-11-25)
		bool glowPublished = false;		// 今フレーム公開しているか(オフスクリーンで、発光のバッファを使うパス(ブルーム)が通るときだけ)
		int glowFormat = 0;				// 作ってある発光のバッファの形式。0=無し、1=R11G11B10_FLOAT、2=R8G8B8A8_UNORM
		int glowSupport[4] = {};		// サンプル数1/2/4/8ごとの判定。0=未判定、1=R11G11B10_FLOAT、2=R8G8B8A8_UNORM(切り替え)、3=どちらも不可
	};
	Info GetInfo() const;

private:
	SceneTarget() = default;

	bool Create(ID3D11Device* device, int samples, uint32_t width, uint32_t height);
	void DestroyTargets();
	bool EnsureResolved(ID3D11Device* device);
	static int NormalizeSamples(int samples);
	// 発光のバッファ(ブルーム用)。形式はサンプル数ごとに1回だけ判定して覚える(R11G11B10_FLOAT が使えなければ R8G8B8A8_UNORM)。
	DXGI_FORMAT GlowFormatFor(ID3D11Device* device, int samples);
	bool EnsureGlow(ID3D11Device* device);
	void DestroyGlow();

	int m_requestedSamples = 1;
	bool m_requestedOffscreen = false;

	Microsoft::WRL::ComPtr<ID3D11Texture2D> m_color;
	Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_colorRtv;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_colorSrv;	// N=1のときだけ(後処理の入力に使う)
	Microsoft::WRL::ComPtr<ID3D11Texture2D> m_resolved;			// N>1のとき、後処理のために解決する先(1サンプル。最初の後処理フレームで作る)
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_resolvedSrv;
	Microsoft::WRL::ComPtr<ID3D11Texture2D> m_depth;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_depthDsv;
	// Soft particles: the depth texture is R32_TYPELESS (DSV = D32_FLOAT, SRV = R32_FLOAT). m_depthRoDsv is the same texture with
	// D3D11_DSV_READ_ONLY_DEPTH. Either may be null if its creation failed (then soft particles are simply off). Published to Fx::ParticleRenderer in BeginFrame.
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_depthSrv;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_depthRoDsv;
	// 発光のバッファ(シーンと同じ大きさ・同じサンプル数。ブルームが通るフレームだけ公開する)。
	Microsoft::WRL::ComPtr<ID3D11Texture2D> m_glow;
	Microsoft::WRL::ComPtr<ID3D11RenderTargetView> m_glowRtv;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_glowSrv;
	DXGI_FORMAT m_glowFormat = DXGI_FORMAT_UNKNOWN;
	int m_glowSupport[4] = {};		// サンプル数1/2/4/8ごとの判定(Info::glowSupport と同じ値)
	bool m_glowPublished = false;
	int m_activeSamples = 0;		// 作ってある描画先のサンプル数(0=無い)
	int m_creationSamples = 0;		// 作ったときに要求していたサンプル数(デバイスが下げた場合でも、要求が同じなら作り直さない)
	int m_creationCap = 8;			// 作ったときの検証用の上限
	int m_sampleCap = 8;			// 検証用の上限(SetSampleCap)
	uint32_t m_width = 0;
	uint32_t m_height = 0;
	bool m_failed = false;			// 直近の作成に失敗した(同じ要求では作り直さない。要求が変わったら再試行する)
	int m_failedSamples = 0;
	bool m_failedOffscreen = false;
	bool m_offscreenNow = false;		// BeginFrameで今フレームはオフスクリーンにしたか(EndSceneが見る)
	bool m_postNow = false;			// BeginFrameで今フレームは後処理を通すことにしたか(EndSceneが見る)
	int m_postPasses = 0;
	bool m_needRebindBackbuffer = false;	// オフスクリーン→直描きに戻った直後、バックバッファ+深度を1回バインドし直す
	uint32_t m_frames = 0;
};
