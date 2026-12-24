#pragma once
//==============================================================================
// Crowd.h(2026-11-30)
//
//   スタジアムの客席(gameplay/ArenaBackdrop の段々)に並ぶ観客(見た目だけ)。物理・当たり判定・入力・カメラ・試合の進行には
//   一切触れない(Bullet のワールドへ剛体を足さない)。ArenaBackdrop には手を入れず、公開の値(段の数・高さ・奥行き・すき間)を読むだけ。
//
//   [描き方]
//     一人ひとりは2Dの板(テクスチャ素材なし)。shader/crowdPS.hlsl が、頭の円・胴・脚・腕を距離関数で描く。
//     人の位置・向き・服の色・背の高さ・種は、形が変わったときだけ CPU で1回決めて StructuredBuffer に入れ、
//     DrawInstanced の1回でまとめて描く(頂点バッファ・入力レイアウトは使わない)。揺れ・ジャンプ・手を上げる動きは、
//     shader/crowdVS.hlsl が「観客の時計」と盛り上がり度から計算する(CPU で1人ずつ動かさない)。
//     板は縦の軸だけでカメラの方を向き、客席の正面から FacingClamp 度まで回る。
//     MSAA が効いているときはアルファ・トゥ・カバレッジで縁をなめらかにし(深度を書く。並べ替え不要)、無いときは0.5で切り捨てる。
//     遠くでは形を1つの塊に単純化し、板の幅を最低の画素数に保ち(そのぶん薄く)、服の色を平均の色へ寄せる(ちらつき防止)。
//     ブルーム(発光のバッファ)には描かない。
//
//   [盛り上がり度]
//     自分の出来事の読み手(GameEvents::AddReader。演出=0番、サウンド=1番の次)を持ち、Update で取り出して CrowdMood へ渡す。
//     ゲーム側には観客の分岐を書かない(ArenaScene は Update と Draw を呼ぶだけ)。
//
//   [時計]
//     Update(dt) / AdvanceClock(dt) で進む。ArenaScene は描画側の dt(ポーズ中とロード画面の待ちの間は0)を渡すので、
//     ポーズで止まり、リプレイ中は進む。メニューの背景(MenuStage)は AdvanceClock だけを呼び、平常の動きで描く(idleOnly)。
//
//   [描く順] 背景(ArenaBackdrop::Draw)の直後(ガラス・粒子より前)。ガラス越しに見える。
//   GPU 資源は最初の Draw で作る(ヘッドレスは draw を呼ばないので何も作られない)。試合とメニューの背景で共有する1つの実体。
//==============================================================================
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>
#include <cstdint>
#include "../system/commontypes.h"
#include "CrowdMood.h"

class ArenaBackdrop;
struct CrowdParams;

class Crowd {
public:
	static Crowd& Get();

	// 1人分のデータ(StructuredBuffer の1要素。shader/crowdVS.hlsl の Person と同じ並び)。
	struct Person {
		float pos[3];		// 足元(段の上面)
		float faceYaw;		// 客席の正面の向き[rad](0=+Z、正が+X側。ゲームの yaw と同じ)
		float color[3];		// 服の色
		float height;		// 背の高さ[m]
		float seed;			// 0〜1
		float team;			// 0=青のファン、1=オレンジのファン、2=どちらでもない
		float threshold;	// 跳び始める盛り上がり度
		float phase;		// 動きの位相 0〜1
	};
	static_assert(sizeof(Person) == 48, "Person must match the HLSL struct");

	// 客席の寸法(ArenaBackdrop::RebuildStadiumMesh と同じ式で使う値)。
	struct LayoutInput {
		float gap = 8.0f;
		int tiers = 7;
		float rise = 2.2f;
		float run = 2.4f;
		float goalDepth = 8.8f;
	};
	static LayoutInput LayoutFromBackdrop(const ArenaBackdrop& backdrop, float goalDepth);

	struct LayoutStats {
		int count = 0;
		int teamCount[3] = {};
		int offTier = 0;		// 足元の高さが、どの段の上面とも合わない人の数(0のはず)
		int insideStands = 0;	// 最初の段より内側(アリーナ側)にいる人の数(0のはず)
		float minAbsX = 0.0f, maxAbsX = 0.0f, minAbsZ = 0.0f, maxAbsZ = 0.0f, minY = 0.0f, maxY = 0.0f;
		float avgColor[3] = {};
	};
	// 人の並びを決める(GPU を使わない純粋な関数。乱数の種は固定なので、同じ入力なら同じ結果)。
	static LayoutStats BuildLayout(const LayoutInput& in, const CrowdParams& p, std::vector<Person>& out);

	// 試合(ArenaScene::draw)から毎フレーム: 出来事を取り出して盛り上がり度を進め、時計を進める。
	void Update(float deltaSeconds);
	// メニューの背景(MenuStage::Draw)から: 時計だけを進める(出来事は読まない)。
	void AdvanceClock(float deltaSeconds);
	// 背景の直後に描く。idleOnly=true なら盛り上がり度を使わず平常の動きで描く(メニューの背景)。
	void Draw(const ArenaBackdrop& backdrop, float goalDepth, const Vector3& cameraPosition, float viewportHeight, bool idleOnly);
	// GPU 資源を解放する(何度呼んでも安全。次の Draw で作り直す)。ArenaScene::dispose と MenuStage::Release から呼ぶ。
	void Release();
	// アリーナに入るとき(ArenaScene::ResetPersistentState): 盛り上がり度を平常に戻し、読み手に溜まった出来事を捨てる。設定・GPU 資源・時計は残す。
	static void ResetForNewScene();

	CrowdMood& Mood() { return m_mood; }
	const CrowdMood& Mood() const { return m_mood; }

	// サウンドへ渡す値(段階2。ArenaScene が SoundFrameState に入れる。観客はサウンドを知らない)。
	// 盛り上がり度: 3つの組のうちいちばん盛り上がっている組の値(0〜1)。
	float LoudestLevel() const;
	// 歓声のきっかけ(CrowdMood::CheerSerial / CheerVolume をそのまま渡す)。
	uint32_t CheerSerial() const { return m_mood.CheerSerial(); }
	float CheerVolume() const { return m_mood.CheerVolume(); }

	// 検証用の一時の上書き(RPC SET_CROWD。保存しない)。
	struct DebugOverrides {
		bool colorOverride = false;		// 全員をこの色(光なし)で描く(撮影のテストで画素を数えるため)
		float color[3] = { 1.0f, 0.0f, 1.0f };
		bool noDraw = false;			// 描いたことにして実際には描かない(撮影のテストが FAIL を出せることの確認用)
	};
	DebugOverrides& Debug() { return m_debug; }
	const DebugOverrides& Debug() const { return m_debug; }

	struct Stats {
		int gpuCreated = 0;
		int released = 0;
		bool failed = false;
		int draws = 0;			// Draw で描こうとした回数(noDraw でも数える)
		int drawCalls = 0;		// 実際に DrawInstanced を呼んだ回数
		int idleDraws = 0;		// そのうち idleOnly だった回数
		int rebuilds = 0;
		int people = 0;
		bool a2c = false;		// 直前の描画でアルファ・トゥ・カバレッジを使ったか
		int reader = -1;		// 出来事の読み手の番号(まだ無ければ-1)
		uint32_t eventsPopped = 0;
		float clock = 0.0f;
		float drawnLevel[3] = {};	// 直前の描画でシェーダーへ渡した盛り上がり度
	};
	Stats GetStats() const;

private:
	Crowd() = default;
	bool EnsureGpu();
	void RebuildIfNeeded(const LayoutInput& in);

	bool m_gpuTried = false;
	bool m_gpuReady = false;
	Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_ps;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_peopleBuffer;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_peopleSrv;
	Microsoft::WRL::ComPtr<ID3D11BlendState> m_blendA2C;
	Microsoft::WRL::ComPtr<ID3D11BlendState> m_blendOpaque;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depth;
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_raster;

	std::vector<float> m_builtKey;
	std::vector<Person> m_people;
	float m_avgColor[3] = { 0.4f, 0.4f, 0.4f };

	int m_reader = -1;
	double m_clock = 0.0;
	CrowdMood m_mood;
	DebugOverrides m_debug;
	Stats m_stats;
};
