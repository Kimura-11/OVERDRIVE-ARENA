#include "ImpactSparkParams.h"
#include "../../system/TuningStore.h"

ImpactSparkParams& ImpactSparkParams::Get()
{
	static ImpactSparkParams instance;
	return instance;
}

void DrawImpactSparkTuningUI()
{
	ImpactSparkParams& p = ImpactSparkParams::Get();
	if (Tune::TreeNode("衝突の検出")) {
		Tune::SliderFloat("SurfaceMinApproach(床・壁・天井の最小の接近速さ m/s)", &p.surfaceMinApproach, 0.5f, 10.0f);
		Tune::SliderFloat("CarMinApproach(車同士の最小の接近速さ m/s)", &p.carMinApproach, 0.5f, 10.0f);
		Tune::SliderFloat("ImpactCooldown(同じ組の再通知までの秒)", &p.cooldownSeconds, 0.0f, 1.0f);
		Tune::SliderFloat("UndersideDot(車の下側の接触を除く内積のしきい値)", &p.undersideDot, 0.3f, 1.0f);
		Tune::SliderFloat("RoofMinApproach(屋根が面に当たったときの最小の接近速さ m/s)", &p.roofMinApproach, 0.5f, 15.0f);
		Tune::TreePop();
	}
	if (Tune::TreeNode("衝突の火花")) {
		Tune::Checkbox("SparkEnabled", &p.sparkEnabled);
		Tune::SliderFloat("FlashSize(光の長径 m)", &p.flashSize, 0.1f, 3.0f);
		Tune::SliderFloat("FlashAspect(光の短径÷長径)", &p.flashAspect, 0.1f, 1.0f);
		Tune::SliderFloat("FlashLife(光の寿命 秒)", &p.flashLife, 0.05f, 0.6f);
		Tune::SliderFloat("FlashPeakTime(いちばん明るい時刻 秒)", &p.flashPeakTime, 0.0f, 0.2f);
		Tune::SliderFloat("FlashShrink(消えるときの大きさ。1で縮まない)", &p.flashShrink, 0.1f, 1.5f);
		Tune::SliderFloat("FlashStrength(光の強さ)", &p.flashStrength, 0.0f, 3.0f);
		Tune::SliderFloat("FlashLift(面からの浮き m)", &p.flashLift, 0.0f, 0.2f);
		Tune::SliderFloat("FlashCameraFacing(0=面に沿う、1=カメラへ向ける)", &p.flashCameraFacing, 0.0f, 1.0f);
		Tune::ColorEdit3("FlashColorBright(最初の黄色)", p.flashColorBright);
		Tune::ColorEdit3("FlashColorMid(橙)", p.flashColorMid);
		Tune::ColorEdit3("FlashColorEnd(赤)", p.flashColorEnd);
		Tune::ColorEdit3("FlashFirstColor(最初の白寄りの黄)", p.flashFirstColor);
		Tune::SliderFloat("FlashFirstTime(白寄りの黄でいる時間 秒)", &p.flashFirstTime, 0.0f, 0.15f);
		Tune::SliderFloat("FlashMapLow(光の大きさ・明るさが最小になる強さ m/s)", &p.flashMapLow, 0.5f, 30.0f);
		Tune::SliderFloat("FlashMapHigh(光の大きさ・明るさが最大になる強さ m/s)", &p.flashMapHigh, 1.0f, 50.0f);
		Tune::SliderFloat("StrengthRangeMin(強さによる変化の下限 0〜1。0.4が目盛り4)", &p.strengthRangeMin, 0.0f, 1.0f);
		Tune::SliderFloat("StrengthRangeMax(強さによる変化の上限 0〜1。0.8が目盛り8)", &p.strengthRangeMax, 0.0f, 1.0f);
		Tune::SliderFloat("FlashSizeWeak(弱い衝突の光の大きさ倍率)", &p.flashSizeWeak, 0.1f, 3.0f);
		Tune::SliderFloat("FlashSizeStrong(強い衝突の光の大きさ倍率)", &p.flashSizeStrong, 0.1f, 4.0f);
		Tune::SliderFloat("FlashBrightWeak(弱い衝突の光の明るさ倍率)", &p.flashBrightWeak, 0.0f, 3.0f);
		Tune::SliderFloat("FlashBrightStrong(強い衝突の光の明るさ倍率)", &p.flashBrightStrong, 0.0f, 4.0f);
		Tune::SliderFloat("FlashBaseAlpha(色の層の不透明度 0〜1)", &p.flashBaseAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("FlashCoreSize(明るい芯の大きさ 光の長径に対する割合)", &p.flashCoreSize, 0.1f, 1.0f);
		Tune::SliderFloat("FlashCoreStrength(明るい芯の強さ)", &p.flashCoreStrength, 0.0f, 3.0f);
		Tune::SliderInt("StreakCountMin(筋の粒数 弱いとき)", &p.streakCountMin, 0, 40);
		Tune::SliderInt("StreakCountMax(筋の粒数 強いとき)", &p.streakCountMax, 0, 40);
		Tune::SliderFloat("StreakLengthPerSpeed(筋の長さ 速さ1m/sあたり m)", &p.streakLengthPerSpeed, 0.005f, 0.2f);
		Tune::SliderFloat("StreakLengthMin(筋の長さの下限 m)", &p.streakLengthMin, 0.01f, 0.3f);
		Tune::SliderFloat("StreakLengthMax(筋の長さの上限 m)", &p.streakLengthMax, 0.05f, 2.0f);
		Tune::SliderFloat("StreakAwayBias(面から離れる向きへの偏り 0〜1)", &p.streakAwayBias, 0.0f, 1.0f);
		Tune::SliderFloat("StreakWidth(筋の太さ m)", &p.streakWidth, 0.005f, 0.1f);
		Tune::SliderFloat("StreakLife(筋の寿命 秒)", &p.streakLife, 0.05f, 0.8f);
		Tune::SliderFloat("StreakSpeed(筋の初速 m/s)", &p.streakSpeed, 0.5f, 20.0f);
		Tune::SliderFloat("StreakGravity(筋の重力)", &p.streakGravity, -30.0f, 0.0f);
		Tune::SliderFloat("StreakSpread(散る向きの広さ。0=偏りそのまま、1=広く散らす)", &p.streakSpread, 0.0f, 1.0f);
		Tune::ColorEdit3("StreakColorHead(黄)", p.streakColorHead);
		Tune::ColorEdit3("StreakColorTail(橙)", p.streakColorTail);
		Tune::ColorEdit3("StreakColorTip(筋の先端の白寄りの黄)", p.streakColorTip);
		Tune::SliderFloat("StreakTipRatio(筋の先端の明るい部分の長さの割合)", &p.streakTipRatio, 0.0f, 1.0f);
		Tune::TreePop();
	}
	if (Tune::TreeNode("ボールの火花")) {
		Tune::Checkbox("BallSparkEnabled", &p.ballSparkEnabled);
		Tune::SliderFloat("BallSparkMinStrength(BallHitの強さのしきい値 m/s)", &p.ballSparkMinStrength, 0.0f, 30.0f);
		Tune::TreePop();
	}
}
