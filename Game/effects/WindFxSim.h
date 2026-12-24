#pragma once
//==============================================================================
// WindFxSim.h
//
//   WIND_SIM(検証用の RPC コマンド)の本体。超音速の風の線(effects/defs/SupersonicWindEffect)を、決まった車の動き(シナリオ)で
//   固定の dt だけ進め、線の状態と描くインスタンス列のハッシュ・判定の切り替わり・本数・範囲・太さの誤差などを返す。
//   同じ車の動きで BoostEffect(超音速の筋)の作業用インスタンスも動かし、両者の超音速の判定が1フレームごとに一致するかを数える
//   (BoostEffect は FX_SIM と同じ SimSession で動かすので、ゲームの粒子・共有の乱数は退避して元に戻る)。
//   GPU を使わないのでヘッドレスでも動く。動いている演出には触れない(作業用のインスタンスで動かす)。
//
//   [コマンド] WIND_SIM scenario=<名前|list> [frames=N] [widthpx=X]
//              [fault=none|threshold|hysteresis|focus|noclear|width|exit|region|pause|nospawn]
//              widthpx/fault はこの実行の間だけ変え、終わったら元に戻す。
//==============================================================================
#include <string>

namespace WindFxSim {

	struct Options {
		float widthPx = -1.0f;	// <0 = 今の設定のまま
		std::string fault = "none";
	};

	// 応答の本文("OK ..." か "ERR ...")を返す。frames<=0 ならシナリオの既定のフレーム数。
	std::string Run(const std::string& scenario, int frames, const Options& options);

} // namespace WindFxSim
