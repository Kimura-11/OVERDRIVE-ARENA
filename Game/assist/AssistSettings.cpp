#include "AssistSettings.h"
#include <string>
#include <utility>
#include <vector>
#include "AssistSystem.h"
#include "../system/TuningStore.h"

// 文字列は英数字だけ(保存キーは AssistSystem::DrawTuningUI と同じ「<アシスト名>/Enabled」)。Tune の Apply / WriteValues は ImGui を呼ばない。

namespace AssistSettings {

	void EnsureLoaded()
	{
		AssistSystem& system = AssistSystem::Get();
		if (system.IsSavedFileLoaded()) {
			return;
		}
		Tune::LoadGroup("Assist", [&system]() { system.DrawTuningUI(); });	// ファイルが無ければ何もしない(既定値のまま)
		system.MarkSavedFileLoaded();
	}

	bool IsEnabled(const char* name)
	{
		EnsureLoaded();
		AssistSystem& system = AssistSystem::Get();
		const int index = system.IndexOf(name);
		return index >= 0 && system.SettingsAt(index).enabled;
	}

	bool DefaultEnabled(const char* name)
	{
		AssistSystem& system = AssistSystem::Get();
		return system.DefaultEnabledAt(system.IndexOf(name));
	}

	bool SetEnabled(const char* name, bool enabled)
	{
		EnsureLoaded();
		AssistSystem& system = AssistSystem::Get();
		const int index = system.IndexOf(name);
		if (index < 0 || system.SettingsAt(index).enabled == enabled) {
			return false;
		}
		system.SetEnabledAt(index, enabled);
		return true;
	}

	bool SaveEnabled(const char* const* names, int count)
	{
		EnsureLoaded();
		AssistSystem& system = AssistSystem::Get();
		std::vector<std::pair<std::string, std::string>> values;
		for (int i = 0; i < count; ++i) {
			const int index = system.IndexOf(names[i]);
			if (index < 0) {
				continue;
			}
			values.emplace_back(std::string(system.NameAt(index)) + "/Enabled", system.SettingsAt(index).enabled ? "1" : "0");
		}
		if (values.empty()) {
			return false;
		}
		bool ok = true;
		for (const auto& kv : values) {
			ok = Tune::WriteValue("Assist", kv.first, kv.second) && ok;	// 1行ずつ差し替える(ほかの行・コメント・並び順はそのまま)
		}
		return ok;
	}

} // namespace AssistSettings
