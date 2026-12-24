#pragma once
//==============================================================================
// IPostPass.h
//
//   後処理(ポストエフェクト)の1パスのインターフェース。FXAA、後から足す超音速のポストエフェクトなどが実装する。
//   パスは post/PostProcess が順に呼ぶ。登録は post/PostRegistry.cpp の RegisterAllPostPasses に1行ずつ並べる(自動登録は使わない)。
//
//   [1フレームの流れ]  PostProcess::AnyActive(device)  : 有効なパスを集める(初めて有効になったパスのPrepareを呼ぶ)
//                      PostProcess::Run(...)            : 有効なパスを登録順に通す。各パスの入力は直前のパスの出力
//                                                         (最初のパスはシーンの解決後の色、最後のパスの出力はバックバッファ)。
//   [パスがやること] Setup() でピクセルシェーダーと定数バッファを設定するだけ。全画面の三角形の頂点シェーダー、
//                      出力先・ビューポート・ブレンド(なし)・深度(なし)・サンプラ(s0=線形・クランプ)・入力のSRV(t0)は
//                      PostProcess が設定し、Draw(3)も PostProcess が呼ぶ。パスが変えた状態は PostProcess が元に戻す。
//   [何回も描くパス] PreDraw() で自分の描画先へ描いてから、Setup() で最後の1回(出力先への描画)の設定をする(ブルーム。2026-11-25)。
//==============================================================================
#include <cstdint>
#include <d3d11.h>

struct PostPassContext {
	ID3D11Device* device = nullptr;
	ID3D11DeviceContext* context = nullptr;
	ID3D11ShaderResourceView* source = nullptr;	// このパスの入力(t0にバインド済み)
	uint32_t width = 0;
	uint32_t height = 0;
};

class IPostPass {
public:
	virtual ~IPostPass() = default;

	// ログや検証用の名前。
	virtual const char* Name() const = 0;

	// 今フレーム、このパスを通すか(設定のオン/オフ)。毎フレーム呼ばれるので軽くすること。
	virtual bool IsEnabled() const = 0;

	// シェーダー・定数バッファの作成。初めて有効になったときに1回だけ呼ばれる(失敗したら二度と呼ばれず、パスは使われない)。
	// 失敗はダイアログを出さずログに残してfalseを返す(その場合、後処理なしの今の描画に戻る)。
	virtual bool Prepare(ID3D11Device* device) = 0;

	// ピクセルシェーダーと定数バッファの設定。Draw(3)は呼ばない。
	// 追加の入力が要るパスは t1・t2 に結んでよい(PostProcess が描画の後に外し、実行の後に元へ戻す)。
	virtual void Setup(const PostPassContext& c) = 0;

	// ---- 2026-11-25(ブルーム)で追加。既定の値は今までの動き(FXAAはこれらを上書きしない) ----
	// true = このパスだけではオフスクリーンにしない。要求(MSAA)か、ほかの true でないパス(FXAAなど)でオフスクリーンになっているときだけ通す。
	// (AAと後処理を全部切った直描きの経路を、このパスが有効でも今のまま残すため。ブルームが使う)
	virtual bool NeedsOffscreenFromOthers() const { return false; }
	// true = シーンの発光のバッファ(system/GlowTarget)を使う。こういうパスが今フレーム通るときだけ、SceneTarget が発光のバッファを作って公開する。
	virtual bool UsesGlowBuffer() const { return false; }
	// シーンを描いた後(Run の直前)に呼ぶ。false なら今フレームはこのパスを飛ばす(発光が1つも描かれなかったフレームのブルームなど)。
	virtual bool ActiveThisFrame() const { return true; }
	// Setup の前に呼ぶ。何回も描くパス(縮小を重ねるぼかしなど)が、自分の描画先へ描くための入口。
	// ここで変えた描画先・ビューポート・シェーダー・SRV(t0〜t2)・定数バッファ(b0)は、PostProcess が呼んだ後に設定し直す
	// (全画面の頂点シェーダー・サンプラ s0・ブレンドなし・深度なし・カリングなしは結ばれたまま渡すので、そのまま使ってよい)。
	virtual void PreDraw(const PostPassContext& c) { (void)c; }

	// GPUリソースの解放(デバイスを解放する前)。Releaseの後に再びPrepareが呼ばれることがある。
	virtual void Release() {}
};
