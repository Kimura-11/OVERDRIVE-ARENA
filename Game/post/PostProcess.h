#pragma once
//==============================================================================
// PostProcess.h
//
//   後処理のパスの一覧と、実行(全画面の三角形を順に描く)を受け持つ。SceneTarget::EndScene が呼ぶ。
//   見た目だけの仕組みで、物理・入力・試合の進行には触れない。ヘッドレスは描画しないので何も作られない。
//
//   [使い方]
//     パスを足す: post/IPostPass を実装したクラスを作り、post/PostRegistry.cpp の RegisterAllPostPasses に1行足す(登録順=実行順)。
//     SceneTarget は、有効なパスが1つでもあればシーンをオフスクリーンに描き(MSAAなしでも)、EndSceneでパスを通してバックバッファへ書く。
//     有効なパスが無い(または共通の部品・パスのシェーダーの読み込みに失敗した)ときは、後処理なしの従来の描画のまま。
//   [HUD] パスはバックバッファへ書く。HUD(ImGui・Hud2D)はその後に描くので、後処理の影響を受けない。
//   [状態] パスが変えるパイプラインの状態(シェーダー・ブレンド・深度・ラスタライザ・サンプラ・SRV・定数バッファ)は、実行後に元へ戻す。
//==============================================================================
#include <cstdint>
#include <d3d11.h>
#include <memory>
#include <vector>
#include <wrl/client.h>
#include "IPostPass.h"

class PostProcess {
public:
	static PostProcess& Get();

	// 登録(PostRegistry.cppの RegisterAllPostPasses から。登録順に実行する)。
	void Add(std::unique_ptr<IPostPass> pass);

	// 今フレーム、通すパスがあるか。有効なパスを集め、初めて有効になったパスのPrepareを呼ぶ。
	// SceneTarget::BeginFrame から毎フレーム呼ぶ(戻り値がtrueなら、MSAAなしでもオフスクリーンに描く)。
	// offscreenRequested: SceneTarget が要求(MSAA など)でオフスクリーンにするか。false のとき、NeedsOffscreenFromOthers() が true のパス(ブルーム)は、
	// ほかのパス(FXAA など)が通るときだけ通す(そのパスだけではオフスクリーンにしない)。
	bool AnyActive(ID3D11Device* device, bool offscreenRequested);
	// 直前の AnyActive で通すことにしたパスに、発光のバッファを使うもの(UsesGlowBuffer)があるか。
	bool WantsGlowBuffer() const { return m_wantsGlow; }

	// 有効なパス(直前のAnyActiveの結果)を登録順に通す。source=シーンの解決後の色(1サンプル、SRVつき)、finalRtv=バックバッファ。
	// 通せたらtrue。falseのときは何も書いていないので、呼び出し側が従来どおり解決する。
	bool Run(ID3D11Device* device, ID3D11DeviceContext* context, ID3D11ShaderResourceView* source,
		ID3D11RenderTargetView* finalRtv, uint32_t width, uint32_t height);

	// GPUリソースを解放する(Renderer::Dispose、デバイスを解放する前。SceneTarget::Releaseから)。登録は残す。
	void Release();

	struct Info {
		int registered = 0;			// 登録されたパスの数
		int active = 0;				// 直前のAnyActiveで通すことにしたパスの数
		int ran = 0;				// 直前の Run で実際に通したパスの数(ActiveThisFrame が false のパスは数えない。Run を通さなかったら0)
		bool commonFailed = false;	// 共通の部品(頂点シェーダーなど)の作成に失敗した
		uint32_t frames = 0;		// 後処理を通したフレーム数
	};
	Info GetInfo() const;

	// 検証用: 名前でパスの状態を問い合わせる(0=登録なし、1=無効、2=有効、3=読み込み失敗)。
	int PassState(const char* name) const;

private:
	PostProcess() = default;

	struct Slot {
		std::unique_ptr<IPostPass> pass;
		bool prepared = false;
		bool failed = false;
	};

	void EnsureRegistered();
	bool EnsureCommon(ID3D11Device* device);
	bool EnsureIntermediate(ID3D11Device* device, uint32_t width, uint32_t height, int count);

	struct Intermediate {
		Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
		Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rtv;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
	};

	std::vector<Slot> m_slots;
	std::vector<IPostPass*> m_active;
	std::vector<IPostPass*> m_run;	// Run の中で、ActiveThisFrame で絞った今フレームのパス
	bool m_wantsGlow = false;
	int m_ran = 0;
	bool m_registered = false;

	// 共通の部品(最初に有効なパスが出たときに作る)。
	bool m_commonReady = false;
	bool m_commonFailed = false;
	Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;				// 全画面の三角形(頂点バッファなし)
	Microsoft::WRL::ComPtr<ID3D11SamplerState> m_sampler;			// 線形・クランプ
	Microsoft::WRL::ComPtr<ID3D11BlendState> m_blendOff;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthOff;
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_rasterNoCull;

	// パスが2つ以上のときの中間の出力(ping-pong)。
	Intermediate m_inter[2];
	uint32_t m_interWidth = 0;
	uint32_t m_interHeight = 0;

	uint32_t m_frames = 0;
};

// post/PostRegistry.cpp。パスの定義を1行ずつ並べる。
void RegisterAllPostPasses(PostProcess& chain);

// シェーダーのコンパイル(パスのPrepareから使う)。床の芝と同じ方式で、D3DCompileFromFileを直接呼ぶ(共通のCompileShaderFromFileは
// HLSLのエラーでダイアログを出すので使わない)。失敗したらダイアログを出さずログ([Post])に警告を出してfalseを返す。
// path は作業ディレクトリ基準(例: L"shader/fxaaPS.hlsl")、target は "vs_5_0" / "ps_5_0"、エントリは "main"。
bool PostCompileShader(const wchar_t* path, const char* target, Microsoft::WRL::ComPtr<ID3DBlob>& out);
