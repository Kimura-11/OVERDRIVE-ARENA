#include "NoopAssist.h"
#include "../../system/TuningStore.h"
#include <cstring>

void NoopAssist::ModifyInput(const Assist::Context& ctx, float strength, CarInput& input)
{
	(void)ctx;
	// 値が0のときは何も計算しない(入力のビットも変えない)。
	if (m_probeSteer != 0.0f) {
		input.steering += m_probeSteer * strength;
	}
}

void NoopAssist::AddAcceleration(const Assist::Context& ctx, float strength, const CarInput& finalInput, Assist::Actuator& actuator)
{
	(void)finalInput;
	if (m_probeAccel != 0.0f) {
		actuator.AddAcceleration(ctx.carForward * (m_probeAccel * strength));
	}
	if (m_probeYawAccel != 0.0f) {
		actuator.AddAngularAcceleration(ctx.carUp * (m_probeYawAccel * strength));
	}
}

void NoopAssist::DrawTuningUI()
{
	// 保存しない(Transient)。ラベルは変えない。
	Tune::SliderFloatTransient("ProbeSteer", &m_probeSteer, -1.0f, 1.0f);
	Tune::SliderFloatTransient("ProbeAccel", &m_probeAccel, -20.0f, 20.0f);
	Tune::SliderFloatTransient("ProbeYawAccel", &m_probeYawAccel, -20.0f, 20.0f);
	Tune::TextDisabled("Noop does nothing. The Probe values are for tests only (not saved, 0 = nothing): they add to steering / forward acceleration / yaw acceleration");
}

bool NoopAssist::SetParam(const char* key, float value)
{
	if (std::strcmp(key, "probe_steer") == 0) { m_probeSteer = value; return true; }
	if (std::strcmp(key, "probe_accel") == 0) { m_probeAccel = value; return true; }
	if (std::strcmp(key, "probe_yaw") == 0) { m_probeYawAccel = value; return true; }
	return false;
}
