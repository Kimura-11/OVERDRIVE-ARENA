#pragma once
//==============================================================================
// BallMarker.h(2026-11-29)
//
//   ボールの高さが分かる床の目印(見た目だけ。当たり判定・物理・ボールの挙動には一切触れない)。
//   本家の録画(docs/reference/ball_marker/ringseq.png。git 管理外)を参考にした3つの要素を、
//   床に水平な四角形1枚(三角形2つ)の上に、専用のピクセルシェーダー(shader/ballMarkerPS.hlsl)が手続き生成で描く。
//     外の輪   … 細い白い線。ボールの高さに関係なく大きさは一定(ボールの直径より少し大きい)
//     内側の輪 … 外の輪より太い白い線。接地で外の輪とほぼ同じ大きさ、高くなるほど小さくなり、ほぼ点になる
//     円盤     … 薄い白の半透明。外の輪の少し内側まで、高さに関係なくほぼ一定の大きさ
//     柔らかい縁 … 輪のまわりの薄いぼかし(ブルームは使わない。シェーダーの中で描く)
//   置くのは床だけ(壁・天井には出さない。2026-11-29 のユーザー決定、案A)。壁際ではカーブの面の下に一部が隠れる(今の丸影と同じ)。
//
//   描き方: アルファブレンド、深度テストあり・深度は書かない(ソフトパーティクル・名札の欠け方に影響しない)、両面。
//   高さは床+kLift(0.06m)。ブーストパッドの一番高い面(大パッドの光る円盤の上面 0.048m)より上、床より6cm上なので、
//   床の芝・ライン・パッドと深度が食い違わない(z ファイティングしない)。
//   描く前の状態(シェーダー・入力レイアウト・トポロジー・ブレンド・深度・ラスタライザー・PS の b10)を保存し、描いた後に戻す。
//   GPU 資源は最初の Draw で作る(ヘッドレスは draw を呼ばないので何も作られない)。ピクセルシェーダーが読めなければ
//   ログに警告を出して Draw が false を返し、呼び出し側(Ball::Draw)は今の丸影で描く。
//
//   調整値は静的な BallMarkerParams(ヘッドレスでも保存・読み込みできるように描画のクラスと分けてある)。
//   保存は Ball グループ(settings/Ball.ini)のツリー「BallMarker」(Ball::DrawTuningUI)。ラベル(=保存キー)は英語。後から変えないこと。
//==============================================================================
#include <memory>
#include <string>
#include <wrl/client.h>
#include <d3d11.h>
#include "../system/commontypes.h"
#include "../system/ShaderCache.h"	// CachedShader(コンパイル結果をプロセスの中で使い回す)
#include "../system/CMeshRenderer.h"

struct BallMarkerParams {
	int style = 1;					// 0=今の丸影(外の白い丸+高さで広がる灰色の丸)、1=新しい目印
	float outerRadiusScale = 1.10f;	// 外の輪の半径 = ボールの半径 × これ(線の中心)
	float outerWidth = 0.03f;		// 外の輪の太さ[m]
	float outerOpacity = 0.85f;
	float innerWidth = 0.06f;		// 内側の輪の太さ[m]
	float innerOpacity = 0.95f;
	float innerStartRatio = 0.90f;	// 接地したときの内側の輪の半径 = 外の輪の半径 × これ
	float innerMinRadius = 0.05f;	// 内側の輪のいちばん小さい半径[m](高さ heightRange 以上)
	float heightRange = 10.0f;		// 内側の輪が最小になる高さ[m](ボールの底面から床まで)
	float curvePower = 2.0f;		// 縮み方: 半径 = 最小 + (開始 − 最小) × (1 − h/H)^p。1=直線、2=低いところで大きく変わる
	float diskRadiusRatio = 0.88f;	// 円盤の半径 = 外の輪の半径 × これ(高さに関係なく一定)
	float diskOpacity = 0.22f;
	float glowWidth = 0.10f;		// 柔らかい縁の幅[m](0=なし)
	float glowOpacity = 0.30f;
	float color[3] = { 1.0f, 1.0f, 1.0f };
	float minPixelWidth = 1.0f;		// 線の画面での最小の太さ[px]。これより細くなる距離では太さを保ち、そのぶん薄くする
	bool dashed = false;			// 外の輪の奥側(カメラから遠い半分)を点線にする
	int dashCount = 24;				// 点線の数(輪の1周あたり)

	static BallMarkerParams& Get();
};

// 目印の大きさ(床の目印の計算だけ。GPU を使わない純粋な関数の結果。ヘッドレスの RPC とテストもこれを使う)。
struct BallMarkerShape {
	float height = 0.0f;		// ボールの底面の床からの高さ[m](0 未満は 0)
	float t = 0.0f;				// height / heightRange を 0〜1 に収めた値
	float outerRadius = 0.0f;	// 外の輪の半径[m]
	float innerRadius = 0.0f;	// 内側の輪の半径[m]
	float diskRadius = 0.0f;	// 円盤の半径[m]
};

class BallMarker {
public:
	static BallMarker& Get();

	// 高さから大きさを求める(ballCenterY はボールの中心の高さ)。fault はテストが FAIL を出せることの確認用(0=なし)。
	//   1=curve(曲線の p を無視して直線) 2=height(底面ではなく中心の高さを使う) 3=disk(円盤が内側の輪と一緒に縮む)
	static BallMarkerShape ComputeShape(float ballCenterY, float ballRadius, float groundY, const BallMarkerParams& p, int fault = 0);

	// 描画で使うカメラの位置(点線の「奥側」を決めるため)。ArenaScene::draw がボールを描く前に渡す。
	static void SetCameraPosition(const Vector3& pos);

	// 目印を描く。描けたら true。シェーダーが無い・作れないときは false(呼び出し側は今の丸影で描く)。
	bool Draw(const Vector3& ballPos, float ballRadius, float groundY);
	// GPU 資源を解放する(何度呼んでも安全。次の Draw で作り直す)。ArenaScene::dispose から呼ぶ。
	void Release();

	// 検証用の一時の上書き(保存しない)。色の上書き(撮影の検査用)、1つの要素だけを濃さ1で描く(only)、fault。
	//   only: 0=全部(設定どおり)、1=外の輪だけ、2=内側の輪だけ、3=円盤だけ(どれも濃さ1・柔らかい縁なし。撮影で大きさを画素で数えるため)
	//   fault 4=nodraw: 描いたことにして(draws は数える)実際には描かない(撮影のテストが FAIL を出せることの確認用)
	struct DebugOverrides {
		bool colorOverride = false;
		float color[3] = { 1.0f, 0.0f, 1.0f };
		int only = 0;
		int fault = 0;
	};
	static DebugOverrides& Debug();

	struct Stats {
		int gpuCreated = 0;
		int released = 0;
		bool shaderFailed = false;
		int draws = 0;			// 新しい目印を描いた回数
	};
	static Stats GetStats();

	static constexpr float kLift = 0.06f;	// 床からの高さ[m]
	static const char* FaultName(int fault);

private:
	BallMarker() = default;
	bool EnsureGpu();

	bool m_gpuTried = false;
	bool m_gpuReady = false;
	std::unique_ptr<CachedShader> m_shader;		// 頂点シェーダー(unlitTextureVS)と入力レイアウトに使う
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_ps;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_cb;
	Microsoft::WRL::ComPtr<ID3D11BlendState> m_blend;
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_depth;
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_raster;
	std::unique_ptr<CMeshRenderer> m_quad;		// (-1,0,-1)〜(1,0,1) の四角形。テクスチャ座標 = (x, z)
	Stats m_stats;
};
