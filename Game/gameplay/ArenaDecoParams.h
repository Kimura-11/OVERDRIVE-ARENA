#pragma once
//==============================================================================
// ArenaDecoParams.h(2026-11-26)
//
//   アリーナの壁・天井を見やすくする装飾(見た目だけ。当たり判定・物理には一切触れない)の調整値。
//     ① ガラスの六角形の網目      … Arena のガラスのシェーダー(shader/arenaLightingPS.hlsl)が描く
//     ③ 壁の根元の暗い帯          … 同上
//     ② 縁の線・③ 根元の小さな光 … gameplay/ArenaDeco が筋の板(Fx::ParticleRenderer)で描く
//     ⑤ 天井の梁(と光の棒)        … gameplay/ArenaDeco が箱のメッシュで描く(④ 柱は 2026-11-27 に削除)
//   保存グループ「ArenaDeco」(settings/ArenaDeco.ini)。ラベル(=保存キー)は英語。後から変えないこと
//   (変えると保存済みの値が読まれなくなる)。英数字だけなので、vcxproj の文字コードの個別設定は要らない。
//   ヘッドレスでも保存・読み込みできるように、描画のクラスとは別の静的な構造体にしてある(SupersonicWindParams と同じ形)。
//   既定値は本家のスクリーンショット2枚(2026-11-26)から読み取った推測の値(docs/handoff/03 の「壁・天井の装飾」)。
//==============================================================================

struct ArenaDecoParams {
	bool enabled = true;				// 装飾全体。オフ=今までと同じ見た目(ガラスは正方格子)

	// --- ① ガラスの模様 ---
	int glassPattern = 1;				// 0=格子(今までの正方格子。Arena の「ガラス(壁・天井)」の値で描く)、1=六角形、2=両方
	float hexSize = 0.5f;				// 六角形の向かい合う辺の間隔[m]
	float hexLineWidthPx = 1.2f;		// 線の太さ[画面のpx]
	float hexAlpha = 0.20f;				// 線の濃さ(近くで)
	float hexColor[3] = { 0.72f, 0.82f, 0.96f };
	float hexFadeNear = 25.0f;			// この距離[m]までは濃さそのまま
	float hexFadeFar = 90.0f;			// この距離[m]で hexFarAlpha 倍
	float hexFarAlpha = 0.4f;
	float hexFadeCellPxMin = 4.0f;		// 1つの六角形が画面でこれ[px]より小さいと線を描かない(遠くのちらつき防止)
	float hexFadeCellPxFull = 10.0f;	// これ[px]以上で濃さそのまま

	// --- ③ 壁の根元の帯(ガラスのシェーダー) ---
	bool bandEnabled = true;
	float bandTop = 1.1f;				// 帯の上端の高さ[m](帯はガラスの始まり=床のパスの上からここまで)
	float bandColor[3] = { 0.13f, 0.14f, 0.17f };
	float bandAlpha = 0.85f;

	// --- ③ 帯の小さな光(筋の板) ---
	bool bandLightsEnabled = true;
	float bandLightSpacing = 4.0f;		// 間隔[m](壁の向きに沿って)
	float bandLightHeight = 0.95f;		// 高さ[m]
	float bandLightRadius = 0.07f;		// 半径[m]
	float bandLightMinPx = 2.0f;		// 遠くでもこれ[px]より小さくしない(半径)
	float bandLightColor[3] = { 1.0f, 1.0f, 1.0f };
	float bandLightAlpha = 0.9f;
	float bandLightGlow = 0.0f;			// ブルームの強さ(0=光らない。既定0=演出が無いフレームはブルームのパスを飛ばす。2026-11-27 ユーザー決定)

	// --- ② 縁の線(筋の板) ---
	bool rimEnabled = true;
	bool rimWallTop = true;				// 壁の上端(壁→天井のカーブの始まり)
	bool rimCeilingEdge = true;			// 天井の平らな面の縁(カーブの終わり)
	bool rimBevel = true;				// 四隅の面取りの縦の稜線
	bool rimFloorRampTop = true;		// 床→壁のカーブの終わり(ゴールの開口部は除く)
	float rimWidth = 0.12f;				// 太さ[m]
	float rimMinPx = 1.5f;				// 遠くでもこれ[px]より細くしない
	float rimColor[3] = { 0.88f, 0.92f, 0.98f };
	float rimAlpha = 0.45f;
	float rimGlow = 0.0f;				// ブルームの強さ(本家の画像の縁の線は光っていないので既定0)

	// (④ 柱と柱の上の照明は 2026-11-27 に削除した。ユーザー決定。保存済みの ArenaDeco.ini に Pillars/ のキーが残っていても読まれないだけ)

	// --- ⑤ 天井の梁 ---
	bool beamsEnabled = true;
	float beamSpacing = 24.0f;			// 梁の間隔[m](z=0 から。|z|<=壁-3m の範囲。既定は z=0, ±24, ±48。柱を消す前と同じ位置)
	float beamGap = 3.5f;				// 天井から梁の下面までの高さ[m](カメラが出られる高さ=天井+2.2mより上)
	float beamHeight = 1.2f;			// 梁の厚さ[m]
	float beamWidth = 0.8f;				// 梁の幅[m]
	float beamColor[3] = { 0.30f, 0.31f, 0.35f };
	bool beamLightsEnabled = true;		// 梁の下の光の棒
	float beamLightColor[3] = { 1.0f, 0.98f, 0.92f };	// 光の棒の色(以前は柱の照明の LampColor を共用。同じ既定値)
	float beamLightIntensity = 1.5f;	// 光の棒の箱の明るさ(以前は柱の照明の LampIntensity を共用。同じ既定値)
	float beamLightHalfLength = 28.0f;	// 光の棒の半分の長さ[m](x=0 を中心に)
	float beamLightAlpha = 0.30f;		// 光の棒のにじみの、シーンへの濃さ(加算)
	float beamLightGlow = 0.0f;			// ブルームの強さ(既定0。上と同じ理由)

	float ambient = 1.6f;				// 梁の環境光の底上げ(スタジアムと同じ考え方。Light.Ambient に掛かる)

	static ArenaDecoParams& Get();
};

// ImGui(Tune::)の調整項目。Draw/Collect/Applyの3通りに使い回す(system/TuningStore.h)。保存グループ「ArenaDeco」。
void DrawArenaDecoTuningUI();
