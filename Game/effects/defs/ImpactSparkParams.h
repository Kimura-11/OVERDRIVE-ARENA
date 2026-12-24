#pragma once
//==============================================================================
// ImpactSparkParams.h
//
//   車の「衝突の火花」の調整値。保存グループ「Effect」(settings/Effect.ini)の一部で、ImGui(Tune::)の調整項目は
//   DrawImpactSparkTuningUI()。次の3つのツリーがある(ラベル=保存キーは最初に決めたら変えないこと):
//     「衝突の検出」   ... どのぶつかり方を衝突として通知するか(物理側のしきい値。段階2a)
//     「衝突の火花」   ... 衝突・ボールへの接触で同じ見た目の火花(段階2b。段階2b-3で「面に沿った光+細い筋」に作り直した。
//                          SparkEnabled 以外は新しいキー。古いキー(SparkWidth など)は使わず、Effect.ini に残っていても読まれない)
//     「ボールの火花」 ... ボールへの接触でも出すか(BallSparkEnabled)、出す最小の強さ(BallSparkMinStrength)
//   段階1(本家の動画に寄せる)で、「衝突の火花」へ14項目を足し、StreakLength は筋の長さを速さで決めるようにしたため画面から外した
//   (キーは未使用。Effect.ini に残っていても読まれない)。
//   演出の本体(ImpactSparkEffect)は EffectSystem が作って持つが、EffectSystem はヘッドレスでは作られない。
//   一方、設定の保存・読み込み(Effect グループ)はヘッドレスでも動くので、調整値はここに静的に1つだけ持つ
//   (BoostEffectParams と同じ)。
//==============================================================================
#include "../../physics/IPhysicsWorld.h"

struct ImpactSparkParams {
	// --- 衝突の検出(物理側のしきい値) ---
	float surfaceMinApproach = 2.5f;	// 床・壁・天井で通知する最小の接近速さ[m/s]
	float carMinApproach = 3.0f;		// 車同士で通知する最小の接近速さ[m/s]
	float cooldownSeconds = 0.13f;		// 同じ組(車と相手と面の種類)の再通知までの間隔[s]。1回の衝突の連続tickの重複(約0.11秒まで)を1件にまとめる
	float undersideDot = 0.7f;			// 車の上方向と法線の内積がこれ以上なら、車体の下側(着地・車輪側)の接触として通知しない
	float roofMinApproach = 4.0f;		// 屋根側の接触(内積が-これ以下)で床・壁・天井へ当たったとき、surfaceMinApproachの代わりに使う最小の接近速さ[m/s]

	// --- 衝突の火花(車↔壁・床・天井・他の車、車↔ボール。同じ見た目) ---
	bool sparkEnabled = true;
	// 面に沿った平たい光(面の法線へ寝かせた板)。黄色→橙→赤へ変わりながら小さくなって消える。
	float flashSize = 1.4f;				// 光の長径[m](強さの中間の基準。段階2bで0.7→1.4。「ぶつかった感」を優先して大きくした)
	float flashAspect = 0.45f;			// 短径÷長径
	float flashLife = 0.3f;				// 光の寿命[s](0.15→0.3)
	float flashPeakTime = 0.03f;		// いちばん明るい時刻[s]
	float flashShrink = 0.4f;			// 消えるときの大きさ(1で縮まない。寿命の終わりでこの倍率)
	float flashStrength = 1.0f;			// 光の強さ
	float flashLift = 0.02f;			// 面からの浮き[m](面と同じ高さのちらつきを避ける)
	float flashCameraFacing = 0.6f;		// 0=面に沿う、1=カメラへ向ける(ボールに触れたとき車に隠れるときの保険。段階1で既定を0→0.6にした。保存済みの値があればそちら)
	float flashColorBright[3] = { 1.00f, 0.90f, 0.24f };	// 最初の黄色
	float flashColorMid[3] = { 1.00f, 0.47f, 0.00f };		// 橙
	float flashColorEnd[3] = { 0.78f, 0.12f, 0.04f };		// 赤
	// --- 段階1(本家の動画に寄せる)で足した項目 ---
	float flashFirstColor[3] = { 1.00f, 0.98f, 0.75f };	// 最初の1〜2コマの、白に近い黄色
	float flashFirstTime = 0.1f;		// 白寄りの黄色でいる時間[s](0.045→0.1)
	// 強さ(接近の速さ/ボールとの相対速度[m/s])と、光の大きさ・明るさ・筋の粒数の対応。mapLow以下が「弱い」、mapHigh以上が「強い」で、間は直線で補う。
	float flashMapLow = 2.5f;			// 最小になる強さ[m/s]
	float flashMapHigh = 20.0f;			// 最大になる強さ[m/s](これ以上は最大のまま)
	// 0〜1に直した強さを、さらに[strengthRangeMin, strengthRangeMax]へ縮めてから使う(強さで変わる見た目すべて=光の大きさ・明るさ、筋の本数・初速)。
	// 0〜10の目盛りでは、一番弱い衝突が4、一番強い衝突が8(0.4〜0.8)。変化の幅を狭め、弱い衝突でも見え、強い衝突でも大きすぎないようにする。
	float strengthRangeMin = 0.4f;		// 一番弱い衝突の値(下限)
	float strengthRangeMax = 0.8f;		// 一番強い衝突の値(上限)
	float flashSizeWeak = 0.4f;			// 弱い衝突の光の大きさ倍率(flashSizeに掛ける。0.5→0.4)
	float flashSizeStrong = 2.2f;		// 強い衝突の光の大きさ倍率(1.5→2.2)
	float flashBrightWeak = 0.5f;		// 弱い衝突の光の明るさ倍率(flashStrengthに掛ける。0.6→0.5)
	float flashBrightStrong = 1.6f;		// 強い衝突の光の明るさ倍率(1.3→1.6)
	// 光は2層: 色の層(通常ブレンド。白いボール・青いガラス・緑の床の上でも見える)と明るい芯(加算。強く光る)。段階2bで追加。
	float flashBaseAlpha = 0.85f;		// 色の層の不透明度(0〜1)
	float flashCoreSize = 0.45f;		// 明るい芯の大きさ(光の長径に対する割合)
	float flashCoreStrength = 1.0f;		// 明るい芯の強さ(0で芯なし)
	// 細い火花の筋(黄色。少なく、速く、重力で落ちる)。長さは固定でなく、そのときの速さに比例する。
	int streakCountMin = 10;			// 粒数(強さが弱いとき。5→10)
	int streakCountMax = 20;			// 粒数(強さが強いとき。10→20)
	float streakColorTip[3] = { 1.00f, 0.97f, 0.70f };	// 筋の先端(頭)の白寄りの黄
	float streakTipRatio = 0.3f;		// 先端の明るい部分の長さ(筋の全長に対する割合)
	float streakLengthPerSpeed = 0.04f;	// 筋の長さ[m]=速さ[m/s]×この値(下限・上限で挟む)
	float streakLengthMin = 0.04f;		// 筋の長さの下限[m]
	float streakLengthMax = 0.5f;		// 筋の長さの上限[m]
	float streakAwayBias = 0.8f;		// 面から離れる(面で跳ね返る)向きへの偏り。0=段階1より前と同じ
	float streakWidth = 0.02f;			// 筋の太さ[m]
	float streakLife = 0.35f;			// 寿命[s](0.2→0.35)
	float streakSpeed = 8.0f;			// 初速[m/s](5→8)
	float streakGravity = -9.8f;		// y方向の加速度
	float streakSpread = 0.7f;			// 散る向きの広さ(0.6→0.7)(0〜1。0は面から離れる向き・面に沿った速度の向きへの偏りそのまま、1は広く散らす)
	float streakColorHead[3] = { 1.00f, 0.86f, 0.28f };		// 黄
	float streakColorTail[3] = { 1.00f, 0.47f, 0.00f };		// 橙(消えるころ)

	// --- ボールへの接触(同じ火花を出すか) ---
	bool ballSparkEnabled = true;
	float ballSparkMinStrength = 0.0f;	// BallHitの強さ(相対速度[m/s])がこれ以上のときだけ出す
	// (BallFlashOnTop は段階2cで廃止。光は常に深度テストを通し、手前のボール・車に隠れる。キーは未使用で、Effect.iniに残っていても読まれない)

	// 物理側(IPhysicsWorld::SetCarImpactSettings)へ渡す形にする。
	CarImpactSettings ToSettings() const
	{
		CarImpactSettings s;
		s.surfaceMinApproach = surfaceMinApproach;
		s.carMinApproach = carMinApproach;
		s.cooldownSeconds = cooldownSeconds;
		s.undersideDot = undersideDot;
		s.roofMinApproach = roofMinApproach;
		return s;
	}

	// 静的に1つだけ(プロセスの間ずっと残る)。
	static ImpactSparkParams& Get();
};

// ImGui(Tune::)の調整項目。Draw/Collect/Applyの3通りに使い回す(system/TuningStore.h)。
void DrawImpactSparkTuningUI();
