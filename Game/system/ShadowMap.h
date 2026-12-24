#pragma once
//==============================================================================
// ShadowMap.h(2026-12-01、影の段階2=試作)
//
//   Renderer::GetLight() の平行光(太陽)から見た深度だけを描いて、床に落ち影を付ける(見た目だけ。物理・入力・カメラ・試合には触れない)。
//
//   [方式]
//     アリーナ全体を固定の1枚で覆うシャドウマップ。光源のカメラは授業と同じく LookAtLH と平行投影。
//     授業の方式(R32_FLOAT の色の描画先+専用の深度)から変えた点: 深度バッファだけを使う(R32_TYPELESS で作り、DSV は D32_FLOAT、
//     SRV は R32_FLOAT、1サンプル)。影のパスはピクセルシェーダーなしで描き、受ける側は比較サンプラー(SampleCmpLevelZero、
//     COMPARISON_LESS_EQUAL、線形、BORDER の境界色1.0=範囲外は影なし)で読む。線形の比較サンプラーはハードウェアが2×2の PCF をする。
//     光源の向きもアリーナも動かないので、範囲を動かさない=影がちらつかない。
//
//   [範囲]
//     光源の座標の xy は「影を受ける床(ゴールの中を含む)」の箱だけを覆う(影を落とすものの影が床に届くなら、その光線は必ず床の点を通るので、
//     床の xy の範囲で足りる)。奥行き(z)は影を落とすもの(アリーナの中の車・ボール、比べるための梁・スタジアム)が入るまで広げる。
//
//   [影を落とすもの・受けるもの]
//     落とす: 車(全台)とボール(既定)。比べるための一時スイッチで、天井の梁・スタジアム・ブーストパッドも足せる。観客とアリーナの殻は落とさない。
//     受ける: 床のパスだけ(Arena::Draw。カーブの下とゴールの中の床を含む)。ガラスのパスは受けない。弱めるのは平行光の項だけ。
//
//   [オフのとき]
//     影のパスを呼ばず、b12 / t3 / s1 に触れず、GPU 資源も作らない(作ってあれば解放する)。既存のシェーダーと状態はそのまま=今と同じ画素。
//
//   [資源]
//     影がオンで最初に描くときに作り、オフにしたら解放する。ヘッドレスは draw を呼ばないので何も作られない。
//     解放は ArenaScene::dispose と MenuStage::Release から呼ぶ(何度呼んでも安全)。試合とメニューの背景で共有する1つの実体。
//
//   [設定]
//     保存する調整項目は保存グループ Shadow(settings/Shadow.ini)。最初に使うときに読む(メニューの背景でも使えるように)。
//     品質(オフ・低・中・高)は設定画面のグラフィックのタブ「影」の値(RenderSettings::GetShadowQuality。Render.ini の ShadowQuality)。
//     Debug の道具(Debug ビルドだけ・保存しない): PCF off(授業の方式の point の比較1回)、シャドウマップを画面の隅に出す、光源の範囲の箱の線。
//==============================================================================
#include <d3d11.h>
#include <wrl/client.h>
#include <functional>
#include <string>
#include "commontypes.h"

class ShadowMap {
public:
	static ShadowMap& Get();

	// 保存する調整項目(Shadow.ini)。
	struct Params {
		float rangeMargin = 1.0f;		// 光源の範囲の余白 [m](床の箱の外側へ広げる量。PCF の3×3がはみ出さないため)
		int depthBias = 50;				// 影のパスのラスタライザーの DepthBias(D32_FLOAT の単位)
		float slopeBias = 1.5f;			// 影のパスのラスタライザーの SlopeScaledDepthBias
		float normalOffset = 0.0f;		// 受ける側で、法線の方向へずらしてから比べる量 [m]
		float strength = 1.0f;			// 影の濃さ(0〜1。影の中で平行光の項をどれだけ消すか。1=全部消す)
	};
	// Debug の道具(Debug ビルドだけ効く・保存しない。審査会で授業の方式との違いと、光源から見た深度を見せるため)。
	struct DebugTools {
		bool pcfOff = false;			// true = 授業の方式(point の比較1回・PCF なし。縁がギザギザ)。Release では効かない
		bool showMap = false;			// シャドウマップを画面の隅に出す(Debug ビルドだけ)
		bool showBounds = false;		// 光源の範囲の箱を線で描く(Debug ビルドだけ)
	};
	// 検証用の上書き(RPC SET_SHADOW。保存しない)。
	struct DebugOverrides {
		bool colorOn = false;			// 影の部分をこの色で塗る(撮影のテストで画素を数える)
		float color[3] = { 1.0f, 0.0f, 1.0f };
		bool noDraw = false;			// fault=nodraw: 影のパスで影を落とすものを描かない
		bool noBind = false;			// fault=nobind: 受ける側でシャドウマップを結ばない(影なしの床で描く)
		int biasOverride = -1;			// bias=: -1 なら Params::depthBias を使う
	};

	// 光源の行列と範囲(GPU を使わない計算。SHADOW_SELFTEST とテストも使う)。
	struct LightSetup {
		Matrix4x4 view;
		Matrix4x4 proj;
		Matrix4x4 viewProj;
		Vector3 dir;					// 光の進む向き(正規化)
		float minX = 0, maxX = 0, minY = 0, maxY = 0, nearZ = 0, farZ = 0;	// 光源の座標での範囲
	};
	struct ArenaBox {
		float halfWidth = 41.0f;		// 床の半幅 x [m]
		float halfDepthWithGoal = 59.8f;// 床の半分の奥行き z(ゴールの奥まで)[m]
		float receiverMinY = -0.5f;
		float receiverMaxY = 0.5f;		// 床のパスに入る面(カーブの下の部分を含む)の高さの上限の目安 [m]
		float casterTop = 20.0f;		// アリーナの中の影を落とすものの高さの上限(天井)[m]
	};
	static LightSetup ComputeLight(const Vector3& lightDirection, const ArenaBox& box, float margin);
	static ArenaBox BoxFromArena(float fieldWidth, float fieldDepth, float fieldHeight, float goalDepth);
	static int SizeForQuality(int quality);

	// 調整項目(Tune::。保存グループ Shadow)。Debug の調整ウィンドウ「影」と、保存・読み込みに使う。
	static void DrawTuningUI();
	// Shadow.ini を最初の1回だけ読む(ArenaScene::init と MenuStage からも、使う前に呼ばれる)。
	static void EnsureSettingsLoaded();

	static Params& Settings();
	static DebugTools& Tools();
	DebugOverrides& Debug() { return m_debug; }
	const DebugOverrides& Debug() const { return m_debug; }

	bool Enabled() const;		// 品質がオフでない

	// 影のパス。オフなら何もしない(資源があれば解放する)。drawCasters は、影を落とすものを描く(各クラスの DrawDepth を呼ぶ)。
	// 光源の行列を b1/b2 に入れたまま戻るので、呼んだ側はこの後でカメラの Draw を呼ぶこと。描画先・ビューポート・ステート・シェーダーは戻す。
	bool RenderPass(const ArenaBox& box, const std::function<void()>& drawCasters);
	// 影を落とすものの入口が描いたときに呼ぶ(統計)。
	void NoteCaster(int drawCalls);
	// 今フレームの影のパスが済んでいて、受ける側が使えるか。
	bool ReceiveActive() const;
	// 受ける側(床のパス)の前後。Bind が false なら何も結んでいない(影なしで描く)。
	bool BindReceiver();
	void UnbindReceiver();
	// 受ける側のピクセルシェーダー(影ありの版。最初に使うときにコンパイルする。読めなければ nullptr)。
	ID3D11PixelShader* FloorGrassShadowPS();
	ID3D11PixelShader* PlainFloorShadowPS();
	// 1フレームの描画の終わり(ArenaScene::draw・MenuStage::Draw の最後)。次のフレームは影のパスが済むまで受けない。
	void EndFrame();

	// GPU 資源を解放する(何度呼んでも安全)。
	void Release();

	// Debug ビルドだけ: シャドウマップを画面の隅に出す・光源の範囲の箱の線(ImGui のフレームの中で呼ぶ)。
	void DrawDebugOverlay();

	// CPU だけの自己検査(SHADOW_SELFTEST)。結果の文字列("OK checked=N fail=M ...")。
	static std::string SelfTest();

	struct Stats {
		int gpuCreated = 0;
		int released = 0;
		bool failed = false;
		int passes = 0;
		int lastCasterCalls = 0;		// 直前の影のパスで描いた呼び出しの数
		int lastCasters = 0;			// 直前の影のパスで描いた物の数
		int receiverBinds = 0;
		int size = 0;
		int quality = 0;
		LightSetup light;
		bool lightValid = false;
	};
	const Stats& GetStats() const { return m_stats; }

private:
	ShadowMap() = default;
	bool EnsureGpu(int size);
	bool EnsureReceiverShaders();
	void ReleaseTargets();

	Microsoft::WRL::ComPtr<ID3D11Texture2D> m_tex;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilView> m_dsv;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_srv;
	int m_size = 0;
	bool m_pipelineTried = false;
	bool m_pipelineReady = false;
	Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;
	Microsoft::WRL::ComPtr<ID3D11InputLayout> m_layout;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depthState;
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_raster;
	int m_rasterBias = 0x7fffffff;
	float m_rasterSlope = -1.0f;
	Microsoft::WRL::ComPtr<ID3D11SamplerState> m_samplerLinear;
	Microsoft::WRL::ComPtr<ID3D11SamplerState> m_samplerPoint;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb;
	bool m_receiverTried = false;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_floorGrassPS;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_plainFloorPS;
	bool m_debugTried = false;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_debugPS;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_debugCb;

	bool m_activeThisFrame = false;
	bool m_receiverBound = false;
	ID3D11Buffer* m_prevCb = nullptr;
	ID3D11ShaderResourceView* m_prevSrv = nullptr;
	ID3D11SamplerState* m_prevSampler = nullptr;
	int m_casterCalls = 0;
	int m_casters = 0;

	DebugOverrides m_debug;
	Stats m_stats;
};
