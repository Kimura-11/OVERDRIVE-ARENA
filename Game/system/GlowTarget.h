#pragma once
//==============================================================================
// GlowTarget.h(2026-11-25、ブルーム)
//
//   シーンの「発光のバッファ」の受け渡し口。光らせたいもの(加算の粒子など)だけを、シーンとは別にここへもう一度描き、
//   後処理のブルーム(post/BloomPass)がそれをぼかしてシーンへ足す。見た目だけの仕組みで、物理・入力・試合の進行には触れない。
//
//   [作るのは SceneTarget] シーンと同じ大きさ・同じサンプル数のテクスチャ(R11G11B10_FLOAT。そのサンプル数で使えなければ R8G8B8A8_UNORM)。
//     ブルームが今フレーム通るとき(=オフスクリーンで、ブルームが有効)だけ、BeginFrame で公開する。それ以外(直描き・ブルームが無効)は公開しない。
//   [描くのは ParticleRenderer] BatchParams::glow > 0 のバッチを、シーンへ描いた直後に、このバッファへ加算でもう一度描く(同じ深度でテストするので、
//     不透明な物(車・ボール・柱・床)の後ろは隠れる。煙やガラスは深度を書かないので、その後ろの発光は透けて見える)。
//     公開されていないときは何もしない(2回目の描画も起きない)。
//   [消去] そのフレームで最初に発光を描くときだけ消去する(発光の無いフレームは消去もしない)。
//   [読むのは BloomPass] GlowUsedThisFrame() が偽のフレームは、ブルームのパスごと飛ばす。
//==============================================================================
#include <d3d11.h>

namespace Fx {

	// SceneTarget::BeginFrame から(毎フレーム、どちらか一方)。Publish は「このフレームはまだ何も描いていない」状態にする。
	void PublishGlowTarget(ID3D11RenderTargetView* rtv, ID3D11ShaderResourceView* srv, ID3D11Resource* depthTexture, int samples);
	void ClearGlowTarget();

	// 発光を描く側(ParticleRenderer)から。公開されていて、いま結ばれている深度のテクスチャ(boundDepthTexture)がシーンの深度なら、
	// 発光のバッファの描画先を返す(そのフレームで最初の呼び出しなら、先に消去する)。使えなければ nullptr。
	ID3D11RenderTargetView* AcquireGlowTargetForDraw(ID3D11DeviceContext* context, ID3D11Resource* boundDepthTexture);

	// ブルーム(post/BloomPass)から。公開中か・このフレームに発光が描かれたか・読み取り用のビュー(samples>1 は Texture2DMS)。
	bool IsGlowTargetPublished();
	bool GlowUsedThisFrame();
	bool GetGlowSource(ID3D11ShaderResourceView** outSrv, int* outSamples);

} // namespace Fx
