#pragma once
//==============================================================================
// CarType.h
//
//   車種(RocketSimの「ヒットボックスの型」)ごとの、当たり判定・車輪・サスペンションの値。
//   今は Breakout だけ。ほかの車種を足すときは、kBreakout と同じ形でこの表に1つ足し、Current() の返す先を変える。
//
//   出典: RocketSim(RLの有志による逆解析。公式ではない) src/Sim/Car/CarConfig.cpp(行番号は同ファイル)
//     HITBOX_SIZES 20-29(長さx 幅y 高さz[uu])、HITBOX_OFFSETS 31-40(原点からヒットボックス中心までの前方x/上z)、
//     FRONT/BACK_WHEEL_RADS 42-50、FRONT/BACK_WHEEL_SUS_REST 52-60、FRONT/BACK_WHEELS_OFFSET 62-82
//     (取り付け点: 前方x、横y、上z。原点基準)。レイの出発点の高さはどの車種でもヒットボックス中心の高さ。
//   レイの長さとばねが効き始める距離(Car.cpp:277-286、btVehicleRL.cpp:126):
//     静止トレース[uu] = (suspensionRestLength - 12) + radius、レイ長 = 静止トレース + 12 - 2.5 (= + 0.095m)。
//   スケール: 1uu = 1cm とみなして ÷100 し、このプロジェクトの1単位=1mにしている。
//   座標: ゲームは x=幅(右)、y=高さ(上)、z=長さ(前)。
//   Breakoutを選んだ理由と比較は docs/experiments/curve_lag/README.md の「車種(当たり判定の型)の比較」を参照。
//   これらの値は本家のものなので、このゲーム側の都合で変えない(変える場合は理由と計測をREADMEに記録する)。
//==============================================================================

struct CarTypeConfig {
	const char* name;
	// 当たり判定の寸法[m]: 幅(x)、高さ(y)、長さ(z)。
	float width, height, length;
	// 原点(RocketSimの剛体の原点)から見たヒットボックス中心の前方・上方[m]。車→ボールのインパルスの基準点の計算に使う。
	float offsetForward, offsetUp;
	// 車輪の取り付け点: ヒットボックス中心から見た前後位置[m](前輪は+、後輪は-)、左右の位置(中心から片側)[m]。
	float frontFwd, backFwd, frontLat, backLat;
	// 見た目のタイヤ半径[m]、静止トレース[m](ばねが効き始める距離)、レイ長[m]。
	float frontRadius, backRadius, frontRestTrace, backRestTrace, frontRay, backRay;
	// 静止時のヒットボックス中心の高さ[m]。見た目を地面に合わせるために使う(物理には影響しない)。
	// FromRsは平均静止トレース - 0.030(RocketSimのOctaneの実測0.366と静止トレース0.393の差から求めた推定)で仮置きし、実測値で上書きする。
	float restCentre;
};

namespace CarTypes {
	// RocketSimのCarConfig.cppのuu値から作る。
	//   sx=長さ, sy=幅, sz=高さ, off=(前方,上), 前輪(半径,静止長,前方,横), 後輪(半径,静止長,後方,横)
	constexpr CarTypeConfig FromRs(const char* name, float sx, float sy, float sz, float offX, float offZ,
		float fr, float frest, float fx, float fy, float br, float brest, float bx, float by)
	{
		CarTypeConfig c{};
		c.name = name;
		c.length = sx / 100.0f; c.width = sy / 100.0f; c.height = sz / 100.0f;
		c.offsetForward = offX / 100.0f; c.offsetUp = offZ / 100.0f;
		c.frontFwd = (fx - offX) / 100.0f; c.backFwd = (bx - offX) / 100.0f;
		c.frontLat = fy / 100.0f; c.backLat = by / 100.0f;
		c.frontRadius = fr / 100.0f; c.backRadius = br / 100.0f;
		c.frontRestTrace = ((frest - 12.0f) + fr) / 100.0f; c.backRestTrace = ((brest - 12.0f) + br) / 100.0f;
		c.frontRay = c.frontRestTrace + 0.095f; c.backRay = c.backRestTrace + 0.095f;
		c.restCentre = 0.5f * (c.frontRestTrace + c.backRestTrace) - 0.030f;
		return c;
	}

	constexpr CarTypeConfig WithRestCentre(CarTypeConfig c, float restCentre)
	{
		c.restCentre = restCentre;
		return c;
	}

	// Breakout: ヒットボックス 133.992 x 83.021 x 32.8 uu、原点から前12.5/上11.75uu。
	// 前輪 半径13.5 静止長29.7 取り付け(51.5, 26.67)、後輪 半径15 静止長29.666 取り付け(-35.75, 35.0)。
	// restCentreは、このゲームのばね(RocketSimの式。Car.cpp)で静止したときの車体中心の高さの実測値(0.293m、ヘッドレスのGET_STATE)。
	// 推定値(平均静止トレース-0.030 = 0.2895m)より3.5mm高い。見た目を地面に合わせるのに使う。
	inline constexpr CarTypeConfig kBreakout = WithRestCentre(
		FromRs("breakout", 133.992f, 83.021f, 32.8f, 12.5f, 11.75f, 13.5f, 29.7f, 51.50f, 26.67f, 15.0f, 29.666f, -35.75f, 35.00f), 0.293f);

	inline const CarTypeConfig& Current() { return kBreakout; }
}
