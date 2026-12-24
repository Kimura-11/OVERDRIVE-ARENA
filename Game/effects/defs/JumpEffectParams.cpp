#include "JumpEffectParams.h"
#include "../../system/TuningStore.h"

JumpEffectParams& JumpEffectParams::Get()
{
	static JumpEffectParams instance;
	return instance;
}

void DrawJumpEffectTuningUI()
{
	JumpEffectParams& p = JumpEffectParams::Get();
	if (Tune::TreeNode("ジャンプの演出")) {
		Tune::Checkbox("JumpFxEnabled", &p.enabled);
		Tune::SliderFloat("RingSize(地上ジャンプの光の直径 m)", &p.ringSize, 0.3f, 4.0f);
		Tune::SliderFloat("RingLife(光の寿命 秒)", &p.ringLife, 0.05f, 0.6f);
		Tune::ColorEdit3("RingColor(光の色)", p.ringColor);
		Tune::SliderFloat("RingStrength(光の強さ)", &p.ringStrength, 0.0f, 3.0f);
		Tune::SliderInt("DustCount(土ぼこりの粒数)", &p.dustCount, 0, 20);
		Tune::SliderFloat("DustSize(土ぼこり1粒の直径 m)", &p.dustSize, 0.1f, 2.0f);
		Tune::SliderFloat("DustLife(土ぼこりの寿命 秒)", &p.dustLife, 0.1f, 2.0f);
		Tune::ColorEdit3("DustColor(土ぼこりの色)", p.dustColor);
		Tune::SliderFloat("DustAlpha(土ぼこりの不透明度)", &p.dustAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("DustRise(土ぼこりの昇る速さ m/s)", &p.dustRise, 0.0f, 3.0f);
		Tune::SliderFloat("DustRadius(土ぼこりの出る半径 m)", &p.dustRadius, 0.0f, 1.5f);
		Tune::SliderInt("AirPuffCount(空中ジャンプ・フリップの粒数)", &p.airPuffCount, 0, 16);
		Tune::SliderFloat("AirPuffSize(空中の煙1粒の直径 m)", &p.airPuffSize, 0.1f, 1.5f);
		Tune::SliderFloat("AirPuffLife(空中の煙の寿命 秒)", &p.airPuffLife, 0.1f, 1.0f);
		Tune::ColorEdit3("AirPuffColorA(空中の煙 出始めの色)", p.airPuffColorA);
		Tune::ColorEdit3("AirPuffColorB(空中の煙 消える頃の色)", p.airPuffColorB);
		Tune::TreePop();
	}
}
