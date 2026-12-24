#pragma once
//==============================================================================
// ArenaBackdrop.h
//
//   アリーナの外側の背景(見た目だけ)。空(手続きシェーダー)・太陽・スタジアムの外観。
//   物理・当たり判定・入力・カメラには一切触れない。Bulletのワールドへ剛体も足さない。
//
//   [描画順(ArenaScene::draw)]
//     床 → ゴールポスト → 車・ボット・ボール → 【ここで Backdrop::Draw】 → ボール矢印 → ブーストの粒子
//     → ガラス(壁・天井) → …
//     不透明物の後に描くので、空は隠れた画素がearly-Zで捨てられて安い。ガラスと粒子より前なので、
//     ガラス越しにも、粒子の後ろにも空とスタジアムが見える。
//
//   [空と太陽]
//     全画面三角形+手続きのピクセルシェーダー(shader/skyVS.hlsl, skyPS.hlsl)。頂点のz=wで深度は最遠に固定し、
//     深度テストはするが書き込まない。太陽の方向は Renderer::GetLight().Direction の逆向きを毎フレーム読むので、
//     平行光源(車・ボール・スタジアムを照らす光)と必ず一致する。ライトを変えなくても済む。
//
//   [スタジアム]
//     アリーナの外側に、箱を組み合わせて手続き生成する(段々の客席・外壁・屋根の縁・四隅の照明塔)。
//     既存の vertexLighting シェーダー(shader/vertexLightingVS/PS.hlsl)で描く。陰影は本物の平行光で付く。
//     環境光の底上げは自前のマテリアル(CMaterial)のAmbientだけで行い、シーン共通のライト(Light.Ambient)は
//     書き換えない。描画後に、描画前に結ばれていたマテリアル用の定数バッファ(b3)・シェーダー・各種ステートを戻す。
//
//   GPUリソースは最初のDraw()で作る(ヘッドレスはdrawを呼ばないので何も作られない)。
//==============================================================================
#include <d3d11.h>
#include <wrl/client.h>
#include "../system/commontypes.h"
#include "../system/CMaterial.h"
#include "../system/ShaderCache.h"	// CachedShader(CShader と同じ使い方。コンパイル結果をプロセスの中で使い回す)
#include "../system/CMeshRenderer.h"

class ArenaBackdrop {
public:
	// 調整項目(Tune::で保存する。settings/Backdrop.ini)。
	bool Enabled = true;				// 背景全体(空・太陽・スタジアム)。オフなら何も描かない=従来と同じ

	// --- 空 ---
	float SkyZenithColor[3]  = { 0.10f, 0.33f, 0.78f };	// 真上の色
	float SkyHorizonColor[3] = { 0.72f, 0.86f, 0.98f };	// 地平線の色
	float SkyGroundColor[3]  = { 0.34f, 0.42f, 0.38f };	// 地平線より下の色
	float SkyZenithPower = 0.55f;		// 小さいほど、低い高さから天頂の色に近づく
	float SkyHorizonBlend = 0.12f;		// 地平線から地面の色へなじませる幅

	// --- 太陽(方向はシーンの平行光源の逆向き。調整できるのは見た目だけ) ---
	bool  SunEnabled = true;
	float SunSizeDegrees = 3.0f;		// 円盤の見かけの半径[度](実際の太陽は約0.27度。様式化して大きめ)
	float SunIntensity = 1.4f;			// 円盤の明るさ(色に掛ける倍率。1超は白飛び)
	float SunColor[3] = { 1.0f, 0.96f, 0.82f };
	float SunGlowIntensity = 0.55f;		// にじみ(グロー)の強さ
	float SunGlowPower = 28.0f;			// にじみの絞り。大きいほど狭い

	// --- スタジアム ---
	bool  StadiumEnabled = true;
	float StadiumGap = 8.0f;			// アリーナ(ゴールネットの奥を含む)の外側から、最初の段までの距離[m]
	int   StadiumTiers = 7;				// 客席の段数
	float StadiumTierRise = 2.2f;		// 1段の高さ[m]
	float StadiumTierRun = 2.4f;		// 1段の奥行き[m]
	float StadiumWallExtra = 5.0f;		// 最上段より上へ伸びる外壁の高さ[m]
	float StadiumRoofOverhang = 5.0f;	// 屋根の縁がフィールド側へ張り出す幅[m]
	float StadiumTowerHeight = 42.0f;	// 照明塔の高さ[m]
	float StadiumAmbient = 1.6f;		// 環境光の底上げ(スタジアムのマテリアルのAmbient。Light.Ambient 0.2に掛かる)
	float StadiumConcreteColor[3] = { 0.50f, 0.50f, 0.54f };	// 段の側面・外壁
	float StadiumSeatColor[3]     = { 0.16f, 0.30f, 0.62f };	// 段の上面(座席)
	float StadiumRoofColor[3]     = { 0.70f, 0.70f, 0.74f };	// 屋根の縁
	float StadiumTowerColor[3]    = { 0.36f, 0.36f, 0.40f };	// 照明塔の柱
	float StadiumLampColor[3]     = { 1.00f, 0.95f, 0.80f };	// 照明(自己発光)
	float StadiumLampIntensity = 1.2f;	// 照明の発光の強さ

	// 背景を描く。goalDepth=Arena::GoalDepth(ゴールネットの奥行き。スタジアムをネットの外側に置くために使う)。
	// ArenaScene::draw から、車・ボールを描いた後・ガラスより前に呼ぶ。
	void Draw(float goalDepth);

	// 調整UI(Tune::を使うので、描画・保存・読み込みで同じ関数を使い回す)。
	void DrawTuningUI();

private:
	enum Group { kConcrete, kSeats, kRoof, kTower, kLamp, kGroupCount };

	struct GeometryKey {		// これが変わったらスタジアムのメッシュを作り直す
		float goalDepth = -1.0f;
		float gap = -1.0f;
		int   tiers = -1;
		float rise = -1.0f;
		float run = -1.0f;
		float wallExtra = -1.0f;
		float roofOverhang = -1.0f;
		float towerHeight = -1.0f;
		bool operator==(const GeometryKey& o) const {
			return goalDepth == o.goalDepth && gap == o.gap && tiers == o.tiers && rise == o.rise && run == o.run
				&& wallExtra == o.wallExtra && roofOverhang == o.roofOverhang && towerHeight == o.towerHeight;
		}
	};

	bool CreateGpuResources();
	void RebuildStadiumMesh(float goalDepth);
	void DrawSky();

	bool m_gpuTried = false;
	bool m_skyReady = false;
	bool m_stadiumReady = false;

	// 空
	Microsoft::WRL::ComPtr<ID3D11VertexShader> m_skyVS;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_skyPS;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_skyCB;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_skyDepth;		// 深度テストあり・書き込みなし
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_skyRaster;		// カリングなし

	// スタジアム
	CachedShader m_stadiumShader;
	CMaterial m_stadiumMaterial;
	CMeshRenderer m_stadiumMesh;
	GeometryKey m_builtKey;
	unsigned int m_groupStart[kGroupCount] = {};
	unsigned int m_groupCount[kGroupCount] = {};
};
