#include "GoalExplosionPrefs.h"
#include <cstdlib>
#include <map>
#include <string>
#include "GoalExplosionStyle.h"
#include "../system/TuningStore.h"

// このファイルの文字列は英数字だけなので、文字コードの個別設定は要らない。

namespace GoalExplosionPrefs {

	namespace {
		int g_saveCount = 0;
	}

	bool LoadSetting()
	{
		std::map<std::string, std::string> values;
		if (!Tune::ReadValues("Effect", values)) {
			return false;
		}
		const auto it = values.find(kKey);
		if (it == values.end() || it->second.empty()) {
			return false;
		}
		char* end = nullptr;
		const long v = std::strtol(it->second.c_str(), &end, 10);
		if (end == it->second.c_str() || v < 0 || v > GoalExplosionStyle::kRandomSetting) {
			return false;
		}
		GoalExplosionStyle::SetSetting(static_cast<int>(v));
		return true;
	}

	bool SaveSetting(int setting)
	{
		GoalExplosionStyle::SetSetting(setting);
		const bool ok = Tune::WriteValue("Effect", kKey, std::to_string(GoalExplosionStyle::Setting()));
		if (ok) {
			++g_saveCount;
		}
		return ok;
	}

	int SaveCount() { return g_saveCount; }

} // namespace GoalExplosionPrefs
