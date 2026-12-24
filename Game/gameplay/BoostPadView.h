#pragma once
//==============================================================================
// BoostPadView.h(2026-11-28)
//
//   ブーストパッドの見た目だけ(最小限)。判定と状態は gameplay/BoostPads。物理・入力・試合には触れない。
//     小パッド: 床に置いた低い円盤(台座)と、その上の光る円盤(取れる間だけ自己発光。再出現待ちは暗い色)
//     大パッド: 台座と光る円盤と、浮かぶ光る球(再出現待ちの間は球を描かない)
//   台座は上面が床より3〜4cm高い立体なので、床・ハーフライン・センターサークルとは深度が食い違わない(z ファイティングは起きない)。
//   既存の vertexLighting シェーダー(スタジアム・アリーナの装飾の梁と同じ)で、単位の円柱と球のメッシュを、パッドごとに
//   ワールド行列(拡大+移動)とマテリアルを替えて描く。ブルームは使わない(メッシュは発光のバッファに描かれない)。
//   GPU 資源は最初の Draw で作る(ヘッドレスは draw を呼ばないので何も作られない)。試合とメニューの背景で共有する1つの実体。
//   寸法・色は推測の値(本家の見た目から)。保存しない定数(BoostPadView.cpp)。
//==============================================================================
#include <memory>
#include "../system/commontypes.h"
#include "../system/CMaterial.h"
#include "../system/ShaderCache.h"	// CachedShader(CShader と同じ使い方。コンパイル結果をプロセスの中で使い回す)
#include "../system/CMeshRenderer.h"

namespace BoostPads { class Field; }

class BoostPadView {
public:
	static BoostPadView& Get();

	// 不透明のパスで描く(床・ゴールポストの後)。field が nullptr なら全パッドを取れる状態で描く(メニューの背景)。
	// BoostPadParams::enabled が偽なら何もしない。
	void Draw(const BoostPads::Field* field);
	// GPU 資源を解放する(何度呼んでも安全。次の Draw で作り直す)。ArenaScene::dispose と MenuStage::Release から呼ぶ。
	void Release();

	struct Stats {
		int gpuCreated = 0;
		int released = 0;
		bool failed = false;
		int draws = 0;			// 実際に描いた回数
		int lastDrawCalls = 0;	// 直前の Draw の描画呼び出しの数
	};
	static Stats GetStats();

private:
	BoostPadView() = default;
	bool EnsureGpu();

	bool m_gpuTried = false;
	bool m_gpuReady = false;
	std::unique_ptr<CachedShader> m_shader;
	std::unique_ptr<CMaterial> m_material;
	std::unique_ptr<CMeshRenderer> m_cylinder;	// 半径1・高さ1(y=0〜1)の円柱(上面・側面・底面)
	std::unique_ptr<CMeshRenderer> m_sphere;	// 半径1の球
	Stats m_stats;
};
