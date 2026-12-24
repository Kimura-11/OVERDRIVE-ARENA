#pragma once
//==============================================================================
// GoalExplosionSim.h
//
//   GOALEXP_SIM(検証用 RPC。2026-11-25): ゴール爆発を GPU なしで、決まった位置・チーム・ボールの速さ・種と固定 dt(1/65秒)で動かし、
//   粒子と描画用インスタンス列・画面フラッシュのビット単位のハッシュと、最大の数・上限超え・NaN・3.4秒で見えている数を返す。
//   ヘッドレスでは演出システムが作られないので、10種類の確認はこれで行う(BoostFxSim と同じ考え方)。動いている演出・ほかの乱数には触れない。
//==============================================================================
#include <cstdint>
#include <string>

namespace GoalExplosionSim {
	// kind: fire など / 0〜9 / all。frames=0 なら3.6秒ぶん。speed はボールの速さ[m/s](20=強さ1.0)。
	// camX/camY/camZ: camera position (2026-11-26, stage 7b: near fade checks). Default (0, 5, 25) = about 27 m from the explosion.
	// letter: GOAL文字のばね(強さ・減衰・引き寄せ始める時刻)と点の大きさの倍率(DotSize)を、この実行の間だけ差し替える
	// (2026-12-07。負の値=調整項目の値のまま。保存しない)。
	struct LetterArgs { float k = -1.0f; float c = -1.0f; float start = -1.0f; float dotSize = -1.0f; };
	std::string Run(const std::string& kind, uint32_t seed, int frames, float speed, float camX = 0.0f, float camY = 5.0f, float camZ = 25.0f, const LetterArgs& letter = LetterArgs());
}
