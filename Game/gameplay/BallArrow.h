#pragma once
//==============================================================================
// BallArrow.h
//
//   ロケットリーグの「ボールの矢印(Ball Arrow)」にあたる、見た目だけの表示。
//   カーカムのとき、車を中心にした球面の上に小さな白い3Dの矢印を置き、
//   常にボールの方向を指す。物理・入力・カメラ・ボール・アリーナ・ボットAIには一切触れない
//   (Carはこのクラスを知らない。ArenaScene::drawが、車とボールの位置を渡す)。
//
//   [位置と向き]
//     球の中心 = 車の位置(当たり判定の中心) + 上方向 * CenterHeight
//       上方向は「車の上(Car::GetTrueUp)」か「ワールドの上」(CenterUpBasis)。
//     矢印の向き = 球の中心からボールの中心へ向かう単位ベクトル。
//     矢印の中心 = 球の中心 + 向き * Radius(矢印は中心を球面に置き、根元はその内側、先端は外側)。
//     矢印の全長 = SizeRatio * 車の幅。
//     向きの平滑化(DirSmoothing、時定数[秒]。0=即時)は既定でオフ。
//
//   [描き方]
//     矢印本体: 小さな固定メッシュ(円柱の軸+円錐の頭。頂点色で根元ほど明るい)を、
//       既存の unlitTextureVS/PS(頂点色 * Material.Diffuse をそのまま出す。Arenaのゴールポストと同じ)で描く。
//     根元の発光: 既存のFx::ParticleRendererを1つ(1インスタンス)使い、柔らかい円のテクスチャを加算で重ねる。
//     生成・更新は描画側(実時間のdt)で行うので、ヘッドレスでは何も作られない(GET_STATEの値だけ更新する)。
//
//   調整項目は DrawTuningUI()(Tune::。保存グループ「Effect」=settings/Effect.ini の末尾に追加)。
//==============================================================================
#include <wrl/client.h>
#include <d3d11.h>
#include "../system/CommonTypes.h"
#include "../system/CMaterial.h"
#include "../system/CMeshRenderer.h"
#include "../system/ShaderCache.h"	// CachedShader(CShader と同じ使い方。コンパイル結果をプロセスの中で使い回す)
#include "../system/ParticleRenderer.h"

class BallArrow {
public:
	static BallArrow& Get();

	// 1フレーム分の入力(読むだけ)。
	struct Input {
		bool carCam = true;			// カメラがカーカムか(表示条件「カーカムのみ」の判定に使う)
		Vector3 carPos;				// 車の位置(当たり判定の中心)
		Vector3 carUp;				// 車の上(単位ベクトル)
		Vector3 carRight;			// 車の右(単位ベクトル)
		Vector3 carForward;			// 車の前(単位ベクトル)
		float carWidth = 0.83f;		// 車の幅[m]
		Vector3 ballPos;			// ボールの中心
	};

	// 検証用(GET_STATE)。ヘッドレスでも値は更新される。
	struct State {
		bool visible = false;
		Vector3 pos;				// 矢印の中心
		Vector3 dir;				// 矢印の向き(単位ベクトル)
		Vector3 center;				// 球の中心
		float length = 0.0f;		// 全長
		Vector3 rootLocal;			// 根元(車のローカル座標。X右・Y上・Z前)
		Vector3 tipLocal;			// 先端(同上)
	};

	bool IsEnabled() const { return m_p.enabled; }

	// 初回呼び出しでメッシュ・シェーダー・テクスチャ・バッファを作る。作れていればtrue(失敗したら以後falseを返し続ける)。
	// 描画側からだけ呼ぶ(ヘッドレスでは呼ばない)。
	bool EnsureLoaded();
	void Release();
	// 入場時のリセット: 向きの履歴と公開用の状態だけ捨てる。GPUリソース・調整値は残す(Release との違い)。
	void ResetState();

	void Update(float deltaSeconds, const Input& in);
	void Draw();

	const State& GetState() const { return m_state; }

	// ImGui(Tune::)の調整項目。Draw/Collect/Applyの3通りに使い回す(system/TuningStore.h)。
	void DrawTuningUI();

private:
	BallArrow() = default;
	BallArrow(const BallArrow&) = delete;
	BallArrow& operator=(const BallArrow&) = delete;

	struct Params {
		bool enabled = true;
		int showCondition = 0;			// 0=カーカムのみ、1=常に
		float centerHeight = 0.25f;		// 球の中心の、車の位置からの高さ[m]
		int centerUpBasis = 0;			// 0=車の上、1=ワールドの上
		float radius = 1.07f;			// 球の半径[m]
		float sizeRatio = 0.25f;		// 矢印の全長 / 車の幅
		int shape = 0;					// 0=軸+頭、1=頭だけ
		float color[3] = { 1.0f, 1.0f, 1.0f };
		float glowStrength = 0.0f;		// 根元の発光の濃さ(0=なし)
		float glowSize = 0.5f;			// 発光の直径 / 矢印の全長
		float dirSmoothing = 0.0f;		// 向きの平滑化の時定数[s]。0=即時
		bool alwaysOnTop = false;		// 常に手前(深度テストなし。矢印本体だけ。発光は深度テストされる)
		float alpha = 0.75f;			// 矢印全体(本体と発光)の不透明度。1=不透明
	};

	void BuildMeshes();

	Params m_p;
	bool m_loaded = false;
	bool m_failed = false;

	// 計算結果
	State m_state;
	Vector3 m_dirPrev = Vector3(0.0f, 0.0f, 1.0f);
	bool m_hasDirPrev = false;
	Vector3 m_upHint = Vector3(0.0f, 1.0f, 0.0f);	// 描画時に矢印の「上」を決める基準
	Vector3 m_rightHint = Vector3(1.0f, 0.0f, 0.0f);

	// 描画
	CMeshRenderer m_rendererFull;		// 軸+頭
	CMeshRenderer m_rendererHead;		// 頭だけ
	CMaterial m_material;
	CachedShader m_shader;
	Fx::ParticleRenderer m_glow;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_texGlow;
};
