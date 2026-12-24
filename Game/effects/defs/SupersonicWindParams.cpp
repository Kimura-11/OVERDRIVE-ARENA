#include "SupersonicWindParams.h"
#include "SupersonicWindEffect.h"
#include "../../system/TuningStore.h"

SupersonicWindParams& SupersonicWindParams::Get()
{
	static SupersonicWindParams instance;
	return instance;
}

void DrawSupersonicWindTuningUI()
{
	SupersonicWindParams& p = SupersonicWindParams::Get();
	if (Tune::TreeNode("SupersonicWind")) {
		Tune::Checkbox("Enabled", &p.enabled);
		Tune::SliderFloat("Lines Per Second", &p.linesPerSecond, 0.0f, 80.0f);
		Tune::SliderInt("Max Lines", &p.maxLines, 1, SupersonicWindEffect::kLineCap);
		Tune::SliderFloat("Lifetime Min (s)", &p.lifetimeMin, 0.05f, 1.0f);
		Tune::SliderFloat("Lifetime Max (s)", &p.lifetimeMax, 0.05f, 1.0f);
		Tune::SliderFloat("Length (m)", &p.length, 0.5f, 12.0f);
		Tune::SliderFloat("Length Jitter", &p.lengthJitter, 0.0f, 0.8f);
		Tune::SliderFloat("Width (px)", &p.widthPx, 0.5f, 6.0f);
		Tune::SliderFloat("Opacity", &p.opacity, 0.0f, 1.0f);
		Tune::ColorEdit3("Color", p.color);
		Tune::SliderFloat("Fade In (s)", &p.fadeIn, 0.0f, 0.2f);
		Tune::SliderFloat("Ahead Min (m)", &p.aheadMin, -4.0f, 10.0f);
		Tune::SliderFloat("Ahead Max (m)", &p.aheadMax, -4.0f, 10.0f);
		Tune::SliderFloat("Radius Min (m)", &p.radiusMin, 0.5f, 6.0f);
		Tune::SliderFloat("Radius Max (m)", &p.radiusMax, 0.5f, 8.0f);
		Tune::SliderFloat("Height Max (m)", &p.heightMax, 0.1f, 4.0f);
		Tune::SliderFloat("Soft Particle Width (m, 0 = off)", &p.softWidth, 0.0f, 1.0f);
		Tune::SliderFloat("Glow Strength (0 = off)", &p.glow, 0.0f, 10.0f);

		const SupersonicWindEffect::Stats st = SupersonicWindEffect::PeekStats();
		Tune::Text("ready=%d  lines=%d  focus=%d  gate=%d  env=%.2f  spawned=%u", st.ready ? 1 : 0, st.lines, st.focusSlot,
			st.focusGate ? 1 : 0, st.focusEnv, st.spawned);
		Tune::TreePop();
	}
}
