#include "AssistSystem.h"
#include "../AppConfig.h"
#include "../system/TuningStore.h"
#include "../system/imgui/imgui.h"
#ifdef _DEBUG
#include "../system/DebugDraw3D.h"
#endif
#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
	AssistSystem* g_instance = nullptr;
	int g_masterOverride = -1;		// -1=自動、0=オフ、1=オン(保存しない)

	std::string Lower(const std::string& s)
	{
		std::string r = s;
		for (char& c : r) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
		return r;
	}

	bool ParseBool(const std::string& v, bool& out)
	{
		if (v == "1" || v == "true" || v == "on") { out = true; return true; }
		if (v == "0" || v == "false" || v == "off") { out = false; return true; }
		return false;
	}

	std::string InputCsv(const CarInput& in)
	{
		char buf[160];
		std::snprintf(buf, sizeof(buf), "%.4f,%.4f,%.4f,%d,%d,%d,%d,%d,%d",
			in.throttle, in.steering, in.aerialPitch,
			in.powerslide ? 1 : 0, in.jump ? 1 : 0, in.airRoll ? 1 : 0,
			in.directionalAirRollLeft ? 1 : 0, in.directionalAirRollRight ? 1 : 0, in.boost ? 1 : 0);
		return buf;
	}

	std::string Vec3Csv(const Vector3& v)
	{
		char buf[96];
		std::snprintf(buf, sizeof(buf), "%.5f,%.5f,%.5f", v.x, v.y, v.z);
		return buf;
	}

	const char* kSlotNames[Assist::kSlotCount] = { "player", "bot" };
	const char* kTargetNames[] = { "Player", "Bot", "Both" };
}

namespace Assist {

	const char* SurfaceName(SurfaceKind kind)
	{
		switch (kind) {
		case SurfaceKind::Floor: return "floor";
		case SurfaceKind::Wall: return "wall";
		case SurfaceKind::Ceiling: return "ceiling";
		default: return "air";
		}
	}

	bool TargetIncludes(int targetIndex, int slot)
	{
		switch (targetIndex) {
		case static_cast<int>(Target::Player): return slot == kSlotPlayer;
		case static_cast<int>(Target::Bot): return slot == kSlotBot;
		case static_cast<int>(Target::Both): return slot == kSlotPlayer || slot == kSlotBot;
		default: return false;
		}
	}

	bool InputsEqual(const CarInput& a, const CarInput& b)
	{
		return a.throttle == b.throttle && a.steering == b.steering && a.aerialPitch == b.aerialPitch
			&& a.powerslide == b.powerslide && a.jump == b.jump && a.airRoll == b.airRoll
			&& a.directionalAirRollLeft == b.directionalAirRollLeft && a.directionalAirRollRight == b.directionalAirRollRight
			&& a.boost == b.boost;
	}

} // namespace Assist

AssistSystem::AssistSystem()
{
	RegisterAllAssists(*this);
}

AssistSystem& AssistSystem::Get()
{
	if (!g_instance) {
		g_instance = new AssistSystem();
	}
	return *g_instance;
}

bool AssistSystem::Exists() { return g_instance != nullptr; }

void AssistSystem::Release()
{
	delete g_instance;
	g_instance = nullptr;
}

void AssistSystem::ResetState()
{
	if (!g_instance) return;
	for (Assist::SlotReport& rep : g_instance->m_reports) rep = Assist::SlotReport();
	for (Entry& e : g_instance->m_entries) {
		if (e.assist) e.assist->ResetState();
	}
}

void AssistSystem::SetMasterOverride(int value) { g_masterOverride = (value < 0) ? -1 : (value != 0 ? 1 : 0); }
int AssistSystem::GetMasterOverride() { return g_masterOverride; }
void AssistSystem::ResetOverrideFromCommandLine() { SetMasterOverride(GetAppConfig().assist); }

void AssistSystem::Add(std::unique_ptr<Assist::IAssist> assist, bool defaultEnabled)
{
	if (assist && static_cast<int>(m_entries.size()) < Assist::kMaxAssists) {
		Entry e;
		e.assist = std::move(assist);
		e.settings.enabled = defaultEnabled;
		e.defaultEnabled = defaultEnabled;
		m_entries.push_back(std::move(e));
	}
}

bool AssistSystem::IsMasterEnabled() const
{
	return (g_masterOverride >= 0) ? (g_masterOverride != 0) : m_masterEnabled;
}

bool AssistSystem::Runs(const Entry& entry, int slot) const
{
	return entry.settings.enabled && entry.settings.strength > 0.0f && Assist::TargetIncludes(entry.settings.target, slot);
}

bool AssistSystem::AnyActiveFor(int slot) const
{
	if (slot < 0 || slot >= Assist::kSlotCount || !IsMasterEnabled()) return false;
	for (const Entry& e : m_entries) {
		if (Runs(e, slot)) return true;
	}
	return false;
}

void AssistSystem::ClearReport(int slot)
{
	if (slot < 0 || slot >= Assist::kSlotCount) return;
	Assist::SlotReport& rep = m_reports[slot];
	if (!rep.valid) return;		// すでに空(毎フレーム呼ばれるので、何もしない場合を軽くする)
	rep.valid = false;
	rep.deltaV = Vector3::Zero;
	rep.deltaW = Vector3::Zero;
	for (Assist::EntryReport& er : rep.entries) er = Assist::EntryReport();
}

void AssistSystem::ApplyInput(const Assist::Context& ctx, CarInput& input)
{
	if (ctx.slot < 0 || ctx.slot >= Assist::kSlotCount) return;
	Assist::SlotReport& rep = m_reports[ctx.slot];
	rep.valid = true;
	++rep.frame;
	rep.raw = input;
	rep.deltaV = Vector3::Zero;
	rep.deltaW = Vector3::Zero;
	for (Assist::EntryReport& er : rep.entries) er = Assist::EntryReport();

	if (IsMasterEnabled()) {
		for (size_t i = 0; i < m_entries.size(); ++i) {
			Entry& e = m_entries[i];
			if (!Runs(e, ctx.slot)) continue;
			Assist::EntryReport& er = rep.entries[i];
			er.ran = true;
			er.before = input;
			e.assist->ModifyInput(ctx, std::clamp(e.settings.strength, 0.0f, 1.0f), input);
			er.after = input;
			er.changed = !Assist::InputsEqual(er.before, er.after);
		}
		// 入力の範囲(ArenaSceneが集めた直後と同じ)。範囲内の値は変わらない。
		input.throttle = std::clamp(input.throttle, -1.0f, 1.0f);
		input.steering = std::clamp(input.steering, -1.0f, 1.0f);
		input.aerialPitch = std::clamp(input.aerialPitch, -1.0f, 1.0f);
	}
	rep.final = input;
}

void AssistSystem::ApplyAcceleration(const Assist::Context& ctx, const CarInput& finalInput, Vector3& outDeltaV, Vector3& outDeltaW)
{
	outDeltaV = Vector3::Zero;
	outDeltaW = Vector3::Zero;
	if (ctx.slot < 0 || ctx.slot >= Assist::kSlotCount || !IsMasterEnabled()) return;
	Assist::SlotReport& rep = m_reports[ctx.slot];
	for (size_t i = 0; i < m_entries.size(); ++i) {
		Entry& e = m_entries[i];
		if (!Runs(e, ctx.slot)) continue;
		Assist::Actuator actuator(ctx.dt);
		e.assist->AddAcceleration(ctx, std::clamp(e.settings.strength, 0.0f, 1.0f), finalInput, actuator);
		Assist::EntryReport& er = rep.entries[i];
		er.ran = true;
		er.deltaV = actuator.DeltaV();
		er.deltaW = actuator.DeltaW();
		outDeltaV += actuator.DeltaV();
		outDeltaW += actuator.DeltaW();
	}
	rep.deltaV = outDeltaV;
	rep.deltaW = outDeltaW;
}

const char* AssistSystem::NameAt(int index) const
{
	if (index < 0 || index >= Count()) return "";
	return m_entries[static_cast<size_t>(index)].assist->Name();
}

const Assist::SlotReport& AssistSystem::GetReport(int slot) const
{
	static const Assist::SlotReport kEmpty;
	if (slot < 0 || slot >= Assist::kSlotCount) return kEmpty;
	return m_reports[slot];
}

int AssistSystem::IndexOf(const char* name) const
{
	if (!name) return -1;
	const std::string key = Lower(name);
	for (int i = 0; i < Count(); ++i) {
		if (Lower(m_entries[static_cast<size_t>(i)].assist->Name()) == key) return i;
	}
	return -1;
}

bool AssistSystem::DefaultEnabledAt(int index) const
{
	if (index < 0 || index >= Count()) return false;
	return m_entries[static_cast<size_t>(index)].defaultEnabled;
}

void AssistSystem::SetEnabledAt(int index, bool enabled)
{
	if (index < 0 || index >= Count()) return;
	m_entries[static_cast<size_t>(index)].settings.enabled = enabled;
}

AssistSystem::Entry* AssistSystem::Find(const std::string& name)
{
	const std::string key = Lower(name);
	for (Entry& e : m_entries) {
		if (Lower(e.assist->Name()) == key) return &e;
	}
	return nullptr;
}

void AssistSystem::DrawTuningUI()
{
	// ツリー名・ラベル(=保存キー)は変えないこと。ASCIIだけ。
	if (Tune::TreeNode("Master")) {
		Tune::Checkbox("Enabled", &m_masterEnabled);
		Tune::TextDisabled("Enabled: master switch for all assists (ON by default; each assist below has its own default, see its Enabled). --assist=on|off overrides it for one run");
		Tune::TreePop();
	}
	for (Entry& e : m_entries) {
		if (Tune::TreeNode(e.assist->Name())) {
			Tune::Checkbox("Enabled", &e.settings.enabled);
			Tune::SliderFloat("Strength", &e.settings.strength, 0.0f, 1.0f);
			Tune::Combo("Target", &e.settings.target, kTargetNames, 3);
			e.assist->DrawTuningUI();
			Tune::TreePop();
		}
	}
}

void AssistSystem::DrawDebugUI()
{
	// 全体の状態と一時の上書き(保存しない)。
	ImGui::Text("Master: %s  (saved setting: %s, override: %s)", IsMasterEnabled() ? "ON" : "OFF", m_masterEnabled ? "ON" : "OFF",
		g_masterOverride < 0 ? "auto" : (g_masterOverride ? "ON" : "OFF"));
	int ov = g_masterOverride;
	bool changed = false;
	changed |= ImGui::RadioButton("auto##assistOv", &ov, -1); ImGui::SameLine();
	changed |= ImGui::RadioButton("force OFF##assistOv", &ov, 0); ImGui::SameLine();
	changed |= ImGui::RadioButton("force ON##assistOv", &ov, 1);
	if (changed) SetMasterOverride(ov);
	ImGui::TextDisabled("override is not saved (also set by --assist=on|off and RPC SET_ASSIST master=)");

	// 3D表示(判定の中身。Debugビルドだけ。保存しない。F1で全部のデバッグ表示と一緒に消える)。
	ImGui::Separator();
	ImGui::Checkbox("3D overlay (assist decision details)##assistOverlay", &m_overlay.enabled);
	if (m_overlay.enabled) {
		ImGui::Indent();
		ImGui::Checkbox("lines and floor shapes##assistOverlay", &m_overlay.lines);
		ImGui::Checkbox("numbers (text at world positions)##assistOverlay", &m_overlay.numbers);
		ImGui::Checkbox("draw in front of the windows##assistOverlay", &m_overlay.foreground);
		ImGui::Checkbox("bot car too##assistOverlay", &m_overlay.botToo);
		ImGui::Unindent();
	}
	ImGui::TextDisabled("overlay switches are not saved (RPC SET_ASSIST overlay= overlay_lines= overlay_numbers= overlay_fg= overlay_bot=)");

	// 車ごと・アシストごとの、書き換え前後の入力と足した速度。
	for (int slot = 0; slot < Assist::kSlotCount; ++slot) {
		const Assist::SlotReport& rep = m_reports[slot];
		ImGui::Separator();
		ImGui::Text("[%s] chain ran this frame: %s  (count %u)", kSlotNames[slot], rep.valid ? "yes" : "no", rep.frame);
		if (!rep.valid) continue;
		ImGui::Text("  raw : %s", InputCsv(rep.raw).c_str());
		ImGui::Text("  final: %s", InputCsv(rep.final).c_str());
		ImGui::TextDisabled("  (throttle, steering, aerialPitch, powerslide, jump, airRoll, darL, darR, boost)");
		for (int i = 0; i < Count(); ++i) {
			const Assist::EntryReport& er = rep.entries[i];
			if (!er.ran) continue;
			ImGui::Text("  %s: input %s", NameAt(i), er.changed ? "CHANGED" : "unchanged");
			if (er.changed) {
				ImGui::Text("    before: %s", InputCsv(er.before).c_str());
				ImGui::Text("    after : %s", InputCsv(er.after).c_str());
			}
			if (er.deltaV.LengthSquared() > 0.0f || er.deltaW.LengthSquared() > 0.0f) {
				ImGui::Text("    +dv %s m/s  +dw %s rad/s", Vec3Csv(er.deltaV).c_str(), Vec3Csv(er.deltaW).c_str());
			}
		}
	}

	// アシスト固有のデバッグ表示(判定の途中の値など)。有効なアシストだけ、各アシストが自分で出す。
	for (Entry& e : m_entries) {
		if (!e.settings.enabled) continue;
		ImGui::Separator();
		ImGui::Text("[%s] details", e.assist->Name());
		e.assist->DrawDebugUI();
	}
}

#ifdef _DEBUG
void AssistSystem::DrawDebugOverlay()
{
	if (!m_overlay.enabled || !IsMasterEnabled()) return;
	if (!DebugDraw3D::Begin(m_overlay.foreground)) return;
	for (int slot = 0; slot < Assist::kSlotCount; ++slot) {
		if (slot != Assist::kSlotPlayer && !m_overlay.botToo) continue;
		const Assist::SlotReport& rep = m_reports[slot];
		if (!rep.valid) continue;	// このフレームに連鎖が動いていない(操作ロック中・対象外など)
		for (int i = 0; i < Count(); ++i) {
			Entry& e = m_entries[static_cast<size_t>(i)];
			if (!e.settings.enabled || !rep.entries[i].ran) continue;
			e.assist->DrawDebugOverlay(slot, m_overlay);
		}
	}
	DebugDraw3D::End();
}
#endif

std::string AssistSystem::RpcSet(const std::vector<std::pair<std::string, std::string>>& keyValues)
{
	Entry* entry = nullptr;
	for (const auto& kv : keyValues) {
		if (kv.first == "name") {
			entry = Find(kv.second);
			if (!entry) return "ERR unknown_assist name=" + kv.second;
		}
	}
	for (const auto& kv : keyValues) {
		const std::string& k = kv.first;
		const std::string& v = kv.second;
		if (k == "name") continue;
		if (k == "master") {
			if (v == "auto" || v == "default") { SetMasterOverride(-1); continue; }
			bool b = false;
			if (!ParseBool(v, b)) return "ERR bad_value master=" + v;
			SetMasterOverride(b ? 1 : 0);
			continue;
		}
		// Debugの3D表示のオン・オフ(アシスト名は不要。保存しない。Releaseでは受け付けるが何も描かない)。
		if (k == "overlay" || k == "overlay_lines" || k == "overlay_numbers" || k == "overlay_fg" || k == "overlay_bot") {
			bool b = false;
			if (!ParseBool(v, b)) return "ERR bad_value " + k + "=" + v;
			if (k == "overlay") m_overlay.enabled = b;
			else if (k == "overlay_lines") m_overlay.lines = b;
			else if (k == "overlay_numbers") m_overlay.numbers = b;
			else if (k == "overlay_fg") m_overlay.foreground = b;
			else m_overlay.botToo = b;
			continue;
		}
		if (!entry) return "ERR name_required key=" + k;
		if (k == "enabled") {
			bool b = false;
			if (!ParseBool(v, b)) return "ERR bad_value enabled=" + v;
			entry->settings.enabled = b;
		} else if (k == "strength") {
			entry->settings.strength = std::clamp(std::strtof(v.c_str(), nullptr), 0.0f, 1.0f);
		} else if (k == "target") {
			const std::string t = Lower(v);
			if (t == "player" || t == "0") entry->settings.target = 0;
			else if (t == "bot" || t == "1") entry->settings.target = 1;
			else if (t == "both" || t == "2") entry->settings.target = 2;
			else return "ERR bad_value target=" + v;
		} else if (!entry->assist->SetParam(k.c_str(), std::strtof(v.c_str(), nullptr))) {
			return "ERR unknown_param key=" + k;
		}
	}
	return "OK";
}

std::string AssistSystem::RpcGet() const
{
	std::string out = "OK";
	char buf[192];
	std::snprintf(buf, sizeof(buf), " assist_master=%d assist_master_setting=%d assist_override=%d assist_count=%d",
		IsMasterEnabled() ? 1 : 0, m_masterEnabled ? 1 : 0, g_masterOverride, Count());
	out += buf;
	std::snprintf(buf, sizeof(buf), " assist_overlay=%d assist_overlay_lines=%d assist_overlay_numbers=%d assist_overlay_fg=%d assist_overlay_bot=%d",
		m_overlay.enabled ? 1 : 0, m_overlay.lines ? 1 : 0, m_overlay.numbers ? 1 : 0, m_overlay.foreground ? 1 : 0, m_overlay.botToo ? 1 : 0);
	out += buf;
	out += " assist_names=";
	for (int i = 0; i < Count(); ++i) {
		if (i) out += ",";
		out += Lower(NameAt(i));
	}
	// 車(スロット)ごとの連鎖の記録。raw / final は (throttle, steering, aerialPitch, powerslide, jump, airRoll, darL, darR, boost)。
	for (int slot = 0; slot < Assist::kSlotCount; ++slot) {
		const Assist::SlotReport& rep = m_reports[slot];
		std::snprintf(buf, sizeof(buf), " assist_valid%d=%d assist_frame%d=%u assist_active%d=%d", slot, rep.valid ? 1 : 0, slot, rep.frame, slot, AnyActiveFor(slot) ? 1 : 0);
		out += buf;
		out += " assist_raw" + std::to_string(slot) + "=" + InputCsv(rep.raw);
		out += " assist_final" + std::to_string(slot) + "=" + InputCsv(rep.final);
		out += " assist_dv" + std::to_string(slot) + "=" + Vec3Csv(rep.deltaV);
		out += " assist_dw" + std::to_string(slot) + "=" + Vec3Csv(rep.deltaW);
	}
	// アシストごと(登録順の連鎖の中の個別の前後の値)。
	for (int i = 0; i < Count(); ++i) {
		const std::string name = Lower(NameAt(i));
		const Assist::Settings& s = SettingsAt(i);
		std::snprintf(buf, sizeof(buf), " assist_%s_enabled=%d assist_%s_strength=%.3f assist_%s_target=%d", name.c_str(), s.enabled ? 1 : 0, name.c_str(), s.strength, name.c_str(), s.target);
		out += buf;
		for (int slot = 0; slot < Assist::kSlotCount; ++slot) {
			const Assist::EntryReport& er = m_reports[slot].entries[i];
			const std::string p = " assist_" + name + "_";
			const std::string sfx = std::to_string(slot) + "=";
			out += p + "ran" + sfx + (er.ran ? "1" : "0");
			out += p + "chg" + sfx + (er.changed ? "1" : "0");
			out += p + "in" + sfx + InputCsv(er.before);
			out += p + "out" + sfx + InputCsv(er.after);
			out += p + "dv" + sfx + Vec3Csv(er.deltaV);
			out += p + "dw" + sfx + Vec3Csv(er.deltaW);
		}
		m_entries[static_cast<size_t>(i)].assist->AppendRpcState(out);
	}
	return out;
}
