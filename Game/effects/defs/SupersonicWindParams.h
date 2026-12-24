#pragma once
//==============================================================================
// SupersonicWindParams.h
//
//   超音速の風の線(effects/defs/SupersonicWindEffect、2026-11-26)の調整値。
//   保存グループ「Effect」(settings/Effect.ini)のツリー「SupersonicWind」。ラベル(=保存キー)は略さない英語にしてある。後から変えないこと
//   (変えると保存済みの値が読まれなくなる)。英数字だけなので、vcxproj の文字コードの個別設定は要らない。
//   ヘッドレスでも保存・読み込みできるように、演出のインスタンスとは別の静的な構造体にしてある(BoostEffectParams と同じ形)。
//   既定値は実機で確認して確定した値(2026-11-26。出す範囲は車の周り・線は世界に止める・抜けるときは超音速の筋と同じ強さ)。
//==============================================================================

struct SupersonicWindParams {
	bool enabled = true;			// Debug の確認用(プレイヤー向けのオン/オフではない)
	float linesPerSecond = 18.0f;	// 1秒に出す本数(強さを掛ける)
	int maxLines = 10;				// 同時に生きている本数の上限
	float lifetimeMin = 0.12f;		// 1本の寿命[秒](この範囲の一様乱数)
	float lifetimeMax = 0.28f;
	float length = 4.0f;			// 全長[m]
	float lengthJitter = 0.35f;		// 全長のばらつき(±この割合)
	float widthPx = 1.5f;			// 見える太さ[画面のpx](線の中心の距離で決める。1px未満は太さ1pxのまま濃さを下げる)
	float opacity = 0.55f;			// 最大の濃さ
	float color[3] = { 1.0f, 1.0f, 1.0f };
	float fadeIn = 0.03f;			// 出た瞬間から濃さが最大になるまで[秒]
	float aheadMin = 1.0f;			// 出す範囲: 起点(車かカメラ)から速度の向きへの距離[m]
	float aheadMax = 8.0f;
	float radiusMin = 1.0f;			// 出す範囲: 速度の向きの軸からの距離[m](車体に重ならない)
	float radiusMax = 4.0f;
	float heightMax = 1.5f;			// 出す範囲: 車の走る面からの高さの上限[m]
	float softWidth = 0.0f;			// ソフトパーティクルの幅[m](0=オフ)
	float glow = 0.0f;				// 発光(ブルーム)の強さ(0=オフ)

	static SupersonicWindParams& Get();
};

// ImGui(Tune::)の調整項目。Draw/Collect/Applyの3通りに使い回す(system/TuningStore.h)。保存グループ「Effect」。
void DrawSupersonicWindTuningUI();
