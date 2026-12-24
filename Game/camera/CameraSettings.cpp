#include "CameraSettings.h"
#include <cmath>
#include "CameraChase.h"
#include "../system/TuningStore.h"

// このファイルの文字列は英数字だけ(保存キーは CameraChase::DrawTuningUI が持つ)。使い捨ての CameraChase を作る・Tune で読み書きするだけで、
// GPU資源・ImGuiのフレームには触れない(Collect / Apply は ImGui を呼ばない)。

namespace CameraSettings {

	namespace {
		Values s_values;
		bool s_loaded = false;
		unsigned s_revision = 0;
		int s_suppress = 0;		// 使い捨ての CameraChase を読み込み・保存している間は NoteChanged を無視する(値が混ざらないように)

		Values ReadFrom(const CameraChase& c)
		{
			Values v;
			v.distance = c.GetDistance();
			v.height = c.GetHeight();
			v.fov = c.GetFov();
			v.angle = c.GetPitchAngleDegrees();
			v.stiffness = c.GetStiffness();
			v.swivel = c.GetSwivel();
			return v;
		}

		bool Same(const Values& a, const Values& b)
		{
			return a.distance == b.distance && a.height == b.height && a.fov == b.fov && a.angle == b.angle
				&& a.stiffness == b.stiffness && a.swivel == b.swivel;
		}

		void EnsureLoaded()
		{
			if (s_loaded) {
				return;
			}
			++s_suppress;
			CameraChase c;	// 既定値を持つ使い捨て。Camera.ini があれば、その値で上書きされる
			Tune::LoadGroup("Camera", [&c]() { c.DrawTuningUI(); });
			s_values = ReadFrom(c);
			--s_suppress;
			s_loaded = true;
		}
	}

	const Values& Get()
	{
		EnsureLoaded();
		return s_values;
	}

	Values Defaults()
	{
		const CameraChase c;
		return ReadFrom(c);
	}

	void Set(const Values& values)
	{
		EnsureLoaded();
		if (!Same(s_values, values)) {
			s_values = values;
			++s_revision;
		}
	}

	unsigned Revision()
	{
		return s_revision;
	}

	void ApplyTo(CameraChase& camera)
	{
		EnsureLoaded();
		camera.SetDistance(s_values.distance);
		camera.SetHeight(s_values.height);
		camera.SetFovDegrees(s_values.fov);
		camera.SetPitchAngleDegrees(s_values.angle);
		camera.SetStiffness(s_values.stiffness);
		camera.SetSwivel(s_values.swivel);
	}

	bool Save()
	{
		EnsureLoaded();
		++s_suppress;
		CameraChase c;
		Tune::LoadGroup("Camera", [&c]() { c.DrawTuningUI(); });	// ほかの項目は、今のファイルの値のまま残す
		ApplyTo(c);
		const bool ok = Tune::SaveGroup("Camera", [&c]() { c.DrawTuningUI(); });
		--s_suppress;
		return ok;
	}

	void NoteChanged(Field field, float value)
	{
		if (s_suppress > 0 || !s_loaded) {
			return;		// まだ読み込んでいない(ArenaScene::init が先に Get() で読む)・読み込み中は何もしない
		}
		Values v = s_values;
		switch (field) {
		case Field::Distance: v.distance = value; break;
		case Field::Height: v.height = value; break;
		case Field::Fov: v.fov = value; break;
		case Field::Angle: v.angle = value; break;
		case Field::Stiffness: v.stiffness = value; break;
		case Field::Swivel: v.swivel = value; break;
		}
		if (!Same(s_values, v)) {
			s_values = v;
			++s_revision;
		}
	}

} // namespace CameraSettings
