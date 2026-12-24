#include "TuningWindows.h"
#include <map>
#include <utility>
#include <vector>
#include "TuningStore.h"

namespace TuningWindows {

	namespace {
		struct Entry {
			std::string title;
			std::string id;
			std::function<void()> draw;
			std::string menu;
			ImVec2 pos;
			ImVec2 size;
			bool open = false;
			bool savedOpen = false;	// 最後に保存(または読み込み)した状態
		};

		std::vector<Entry> g_entries;

		const char* const kGroup = "Windows";

		Entry* Find(const char* id)
		{
			for (Entry& e : g_entries) {
				if (e.id == id) return &e;
			}
			return nullptr;
		}
	}

	void Clear()
	{
		g_entries.clear();
	}

	void Add(const char* title, const char* id, std::function<void()> draw, bool defaultOpen,
	         const char* menu, ImVec2 pos, ImVec2 size)
	{
		if (Find(id)) return;	// 同じ固定IDは1つだけ
		Entry e;
		e.title = title;
		e.id = id;
		e.draw = std::move(draw);
		e.menu = menu;
		if (pos.x < 0.0f) {
			const int step = static_cast<int>(g_entries.size()) % 8;
			pos = ImVec2(360.0f + 28.0f * step, 60.0f + 28.0f * step);
		}
		e.pos = pos;
		e.size = size;
		e.open = defaultOpen;
		e.savedOpen = defaultOpen;
		g_entries.push_back(std::move(e));
	}

	bool Save()
	{
		// 一覧(今のシーンが登録したウインドウ)の行を、登録順に書く。ファイルにある、一覧に無い固定IDの行は残す(後ろに付ける)。
		// 2026-12-07: タイトルも自分のウインドウ(Title Intro)を登録するようになったので、タイトルで保存しても
		// アリーナのウインドウの開閉状態が消えないようにした。一覧に無い行が無ければ、書く中身は以前と同じ。
		std::map<std::string, std::string> existing;
		Tune::ReadValues(kGroup, existing);
		std::vector<std::pair<std::string, std::string>> values;
		for (Entry& e : g_entries) {
			values.emplace_back(e.id, e.open ? "1" : "0");
			existing.erase(e.id);
		}
		for (const auto& kv : existing) {
			values.emplace_back(kv.first, kv.second);
		}
		const bool ok = Tune::WriteValues(kGroup, values);
		if (ok) {
			for (Entry& e : g_entries) e.savedOpen = e.open;
		}
		return ok;
	}

	bool Load()
	{
		std::map<std::string, std::string> values;
		if (!Tune::ReadValues(kGroup, values)) return false;
		for (Entry& e : g_entries) {
			auto it = values.find(e.id);
			if (it != values.end()) {
				e.open = (it->second == "1" || it->second == "true");
			}
			e.savedOpen = e.open;
		}
		return true;
	}

	void Draw()
	{
		// --- メニューバー(画面上端)。メニューは最初に現れた順 ---
		if (ImGui::BeginMainMenuBar()) {
			std::vector<std::string> menus;
			for (const Entry& e : g_entries) {
				bool known = false;
				for (const std::string& m : menus) known = known || (m == e.menu);
				if (!known) menus.push_back(e.menu);
			}
			for (const std::string& m : menus) {
				if (ImGui::BeginMenu(m.c_str())) {
					for (Entry& e : g_entries) {
						if (e.menu != m) continue;
						ImGui::MenuItem(e.title.c_str(), nullptr, &e.open);
					}
					ImGui::EndMenu();
				}
			}
			ImGui::EndMainMenuBar();
		}

		// --- 開いているウインドウ。×で閉じると e.open が false になりメニューのチェックも外れる ---
		for (Entry& e : g_entries) {
			if (!e.open) continue;
			ImGui::SetNextWindowPos(e.pos, ImGuiCond_FirstUseEver);
			ImGui::SetNextWindowSize(e.size, ImGuiCond_FirstUseEver);
			const std::string label = e.title + "###" + e.id;
			if (ImGui::Begin(label.c_str(), &e.open)) {
				if (e.draw) e.draw();
			}
			ImGui::End();
		}

		// --- 開閉状態が変わったフレームだけ保存 ---
		bool changed = false;
		for (const Entry& e : g_entries) changed = changed || (e.open != e.savedOpen);
		if (changed) Save();
	}

	int Count()
	{
		return static_cast<int>(g_entries.size());
	}

	bool IsOpen(const char* id)
	{
		const Entry* e = Find(id);
		return e && e->open;
	}

	void SetOpen(const char* id, bool open)
	{
		if (Entry* e = Find(id)) e->open = open;
	}

} // namespace TuningWindows
