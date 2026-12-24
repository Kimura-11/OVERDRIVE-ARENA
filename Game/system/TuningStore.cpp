#include "TuningStore.h"
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace Tune {

	namespace {
		Mode g_mode = Mode::Draw;

		// Collect/Apply中のキー生成用状態
		std::vector<std::string> g_path;				// TreeNodeの階層
		std::string g_header;							// 直近のCollapsingHeader
		std::map<std::string, int> g_keyCount;			// 同名キーの重複カウント
		std::vector<std::pair<std::string, std::string>>* g_collected = nullptr;
		const std::map<std::string, std::string>* g_applyValues = nullptr;

		std::map<std::string, std::string> g_status;
		const std::string kEmptyStatus;

		std::string MakeKey(const char* label)
		{
			std::string key;
			if (!g_header.empty()) { key += g_header; key += '/'; }
			for (const std::string& p : g_path) { key += p; key += '/'; }
			key += label;
			const int n = ++g_keyCount[key];
			if (n > 1) { key += "#" + std::to_string(n); }
			return key;
		}

		void ResetKeyState()
		{
			g_path.clear();
			g_header.clear();
			g_keyCount.clear();
		}

		std::string GroupFilePath(const char* group)
		{
			return std::string("settings/") + group + ".ini";
		}

		std::string FloatToString(float v)
		{
			char buf[48];
			std::snprintf(buf, sizeof(buf), "%.9g", static_cast<double>(v));
			return buf;
		}

		// Collect中: 値を記録する。Apply中: 保存値を探す(あればtrue)。
		const std::string* FindApplyValue(const std::string& key)
		{
			if (!g_applyValues) return nullptr;
			auto it = g_applyValues->find(key);
			return (it != g_applyValues->end()) ? &it->second : nullptr;
		}

		// RAIIでモードを切り替え、抜けるときに元へ戻す
		struct ModeScope {
			Mode prevMode;
			std::vector<std::string> prevPath;
			std::string prevHeader;
			std::map<std::string, int> prevCount;
			std::vector<std::pair<std::string, std::string>>* prevCollected;
			const std::map<std::string, std::string>* prevApply;
			ModeScope(Mode m, std::vector<std::pair<std::string, std::string>>* collected, const std::map<std::string, std::string>* apply)
				: prevMode(g_mode), prevPath(g_path), prevHeader(g_header), prevCount(g_keyCount),
				  prevCollected(g_collected), prevApply(g_applyValues)
			{
				g_mode = m;
				g_collected = collected;
				g_applyValues = apply;
				ResetKeyState();
			}
			~ModeScope()
			{
				g_mode = prevMode;
				g_path = prevPath;
				g_header = prevHeader;
				g_keyCount = prevCount;
				g_collected = prevCollected;
				g_applyValues = prevApply;
			}
		};

		std::string NowText()
		{
			const std::time_t t = std::time(nullptr);
			std::tm tmv{};
			localtime_s(&tmv, &t);
			char buf[32];
			std::strftime(buf, sizeof(buf), "%H:%M:%S", &tmv);
			return buf;
		}
	}

	Mode GetMode() { return g_mode; }

	//--------------------------------------------------------------------------
	// 階層
	//--------------------------------------------------------------------------
	bool TreeNode(const char* label)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::TreeNode(label);
		}
		g_path.push_back(label);
		return true;
	}

	bool TreeNodeEx(const char* label, ImGuiTreeNodeFlags flags)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::TreeNodeEx(label, flags);
		}
		g_path.push_back(label);
		return true;
	}

	void TreePop()
	{
		if (g_mode == Mode::Draw) {
			ImGui::TreePop();
			return;
		}
		if (!g_path.empty()) g_path.pop_back();
	}

	bool CollapsingHeader(const char* label, ImGuiTreeNodeFlags flags)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::CollapsingHeader(label, flags);
		}
		g_header = label;
		g_path.clear();
		return true;
	}

	//--------------------------------------------------------------------------
	// 値のウィジェット
	//--------------------------------------------------------------------------
	bool SliderFloat(const char* label, float* v, float vMin, float vMax, const char* format, ImGuiSliderFlags flags)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::SliderFloat(label, v, vMin, vMax, format, flags);
		}
		const std::string key = MakeKey(label);
		if (g_mode == Mode::Collect) {
			if (g_collected) g_collected->emplace_back(key, FloatToString(*v));
			return false;
		}
		if (const std::string* s = FindApplyValue(key)) {
			*v = std::strtof(s->c_str(), nullptr);
			return true;
		}
		return false;
	}

	bool SliderInt(const char* label, int* v, int vMin, int vMax, const char* format, ImGuiSliderFlags flags)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::SliderInt(label, v, vMin, vMax, format, flags);
		}
		const std::string key = MakeKey(label);
		if (g_mode == Mode::Collect) {
			if (g_collected) g_collected->emplace_back(key, std::to_string(*v));
			return false;
		}
		if (const std::string* s = FindApplyValue(key)) {
			*v = static_cast<int>(std::strtol(s->c_str(), nullptr, 10));
			return true;
		}
		return false;
	}

	bool Checkbox(const char* label, bool* v)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::Checkbox(label, v);
		}
		const std::string key = MakeKey(label);
		if (g_mode == Mode::Collect) {
			if (g_collected) g_collected->emplace_back(key, *v ? "1" : "0");
			return false;
		}
		if (const std::string* s = FindApplyValue(key)) {
			*v = (*s == "1" || *s == "true");
			return true;
		}
		return false;
	}

	bool ColorEdit3(const char* label, float col[3], ImGuiColorEditFlags flags)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::ColorEdit3(label, col, flags);
		}
		const std::string key = MakeKey(label);
		if (g_mode == Mode::Collect) {
			if (g_collected) {
				g_collected->emplace_back(key, FloatToString(col[0]) + "," + FloatToString(col[1]) + "," + FloatToString(col[2]));
			}
			return false;
		}
		if (const std::string* s = FindApplyValue(key)) {
			float parsed[3] = { col[0], col[1], col[2] };
			const char* p = s->c_str();
			for (int i = 0; i < 3; ++i) {
				char* end = nullptr;
				parsed[i] = std::strtof(p, &end);
				if (end == p) break;
				p = (*end == ',') ? end + 1 : end;
			}
			col[0] = parsed[0]; col[1] = parsed[1]; col[2] = parsed[2];
			return true;
		}
		return false;
	}

	bool Combo(const char* label, int* current, const char* const items[], int itemCount)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::Combo(label, current, items, itemCount);
		}
		const std::string key = MakeKey(label);
		if (g_mode == Mode::Collect) {
			if (g_collected) g_collected->emplace_back(key, std::to_string(*current));
			return false;
		}
		if (const std::string* s = FindApplyValue(key)) {
			const int value = static_cast<int>(std::strtol(s->c_str(), nullptr, 10));
			if (value >= 0 && value < itemCount) {
				*current = value;
				return true;
			}
		}
		return false;
	}

	bool SliderFloatTransient(const char* label, float* v, float vMin, float vMax, const char* format, ImGuiSliderFlags flags)
	{
		if (g_mode == Mode::Draw) {
			return ImGui::SliderFloat(label, v, vMin, vMax, format, flags);
		}
		return false;
	}

	//--------------------------------------------------------------------------
	// 表示だけの部品
	//--------------------------------------------------------------------------
	void Text(const char* fmt, ...)
	{
		if (g_mode != Mode::Draw) return;
		va_list args;
		va_start(args, fmt);
		ImGui::TextV(fmt, args);
		va_end(args);
	}

	void TextDisabled(const char* fmt, ...)
	{
		if (g_mode != Mode::Draw) return;
		va_list args;
		va_start(args, fmt);
		ImGui::TextDisabledV(fmt, args);
		va_end(args);
	}

	void Separator()
	{
		if (g_mode == Mode::Draw) ImGui::Separator();
	}

	void SameLine(float offsetFromStartX, float spacing)
	{
		if (g_mode == Mode::Draw) ImGui::SameLine(offsetFromStartX, spacing);
	}

	bool Button(const char* label, const ImVec2& size)
	{
		if (g_mode == Mode::Draw) return ImGui::Button(label, size);
		return false;
	}

	//--------------------------------------------------------------------------
	// ファイル入出力
	//--------------------------------------------------------------------------
	bool WriteValues(const char* group, const std::vector<std::pair<std::string, std::string>>& values)
	{
		std::error_code ec;
		std::filesystem::create_directories("settings", ec);

		const std::string path = GroupFilePath(group);
		std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
		if (!ofs) {
			SetStatusText(group, "保存に失敗しました(ファイルを開けません)");
			return false;
		}
		ofs << "# RocketLeagueFramework settings: " << group << "\n";
		ofs << "# saved: " << NowText() << "\n";
		for (const auto& kv : values) {
			ofs << kv.first << "=" << kv.second << "\n";
		}
		ofs.flush();
		return static_cast<bool>(ofs);
	}

	bool ReadValues(const char* group, std::map<std::string, std::string>& values)
	{
		std::ifstream ifs(GroupFilePath(group), std::ios::binary);
		if (!ifs) return false;
		values.clear();
		std::string line;
		while (std::getline(ifs, line)) {
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line.empty() || line[0] == '#') continue;
			const size_t eq = line.rfind('=');	// 値に'='は含まれないので、最後の'='で分ける
			if (eq == std::string::npos || eq == 0) continue;
			values[line.substr(0, eq)] = line.substr(eq + 1);
		}
		return true;
	}

	bool WriteValue(const char* group, const std::string& key, const std::string& value)
	{
		if (key.empty()) return false;
		const std::string path = GroupFilePath(group);
		std::string data;
		{
			std::ifstream ifs(path, std::ios::binary);
			if (ifs) {
				std::ostringstream ss;
				ss << ifs.rdbuf();
				data = ss.str();
			}
		}
		const std::string prefix = key + "=";
		std::string out;
		bool replaced = false;
		size_t pos = 0;
		while (pos < data.size()) {
			size_t end = data.find('\n', pos);
			const bool hasNewline = (end != std::string::npos);
			if (!hasNewline) end = data.size();
			std::string line = data.substr(pos, end - pos);
			const bool hasCr = !line.empty() && line.back() == '\r';
			const std::string body = hasCr ? line.substr(0, line.size() - 1) : line;
			if (!replaced && body.compare(0, prefix.size(), prefix) == 0) {
				line = prefix + value + (hasCr ? "\r" : "");
				replaced = true;
			}
			out += line;
			if (hasNewline) out += '\n';
			pos = end + (hasNewline ? 1 : 0);
		}
		if (!replaced) {
			if (data.empty()) {
				out = std::string("# RocketLeagueFramework settings: ") + group + "\n# saved: " + NowText() + "\n";
			} else if (out.back() != '\n') {
				out += '\n';
			}
			out += prefix + value + "\n";
		}
		std::error_code ec;
		std::filesystem::create_directories("settings", ec);
		std::ofstream ofs(path, std::ios::binary | std::ios::trunc);
		if (!ofs) return false;
		ofs << out;
		ofs.flush();
		return static_cast<bool>(ofs);
	}

	bool HasSavedFile(const char* group)
	{
		std::error_code ec;
		return std::filesystem::exists(GroupFilePath(group), ec);
	}

	bool SaveGroup(const char* group, const std::function<void()>& ui)
	{
		std::vector<std::pair<std::string, std::string>> values;
		{
			ModeScope scope(Mode::Collect, &values, nullptr);
			ui();
		}
		const bool ok = WriteValues(group, values);
		if (ok) {
			SetStatusText(group, "保存しました(" + std::to_string(values.size()) + "項目 " + NowText() + ")");
		}
		return ok;
	}

	bool LoadGroup(const char* group, const std::function<void()>& ui)
	{
		std::map<std::string, std::string> values;
		if (!ReadValues(group, values)) {
			SetStatusText(group, "保存ファイルがありません");
			return false;
		}
		{
			ModeScope scope(Mode::Apply, nullptr, &values);
			ui();
		}
		SetStatusText(group, "読み込みました(" + std::to_string(values.size()) + "項目 " + NowText() + ")");
		return true;
	}

	const std::string& StatusText(const char* group)
	{
		auto it = g_status.find(group);
		return (it != g_status.end()) ? it->second : kEmptyStatus;
	}

	void SetStatusText(const char* group, const std::string& text)
	{
		g_status[group] = text;
	}

} // namespace Tune
