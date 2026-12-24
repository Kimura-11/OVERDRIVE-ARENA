#include "InputBindingStore.h"
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "Logger.h"
#include "TuningStore.h"

// 保存先のキー名は ArenaScene が持っていたものと同じ(KeyBindings.ini の形式・キー名は変えない)。

namespace InputBindingStore {

	namespace {
		KeyBindings s_keys;
		XboxBindings s_xbox;
		JoystickBindings s_joystick;
		bool s_loaded = false;

		const char* const kKeyboardActionNames[] = {
			"ThrottleForward", "ThrottleBack", "SteerLeft", "SteerRight", "Powerslide", "Jump",
			"AirRoll", "AirRollLeft", "AirRollRight", "Boost", "CameraToggle",
		};
		const char* const kXboxActionNames[] = {
			"Accelerate", "Reverse", "Jump", "Boost", "Powerslide", "AirRoll", "AirRollLeft", "AirRollRight", "CameraToggle",
		};
		const char* const kJoystickActionNames[] = {
			"Jump", "Boost", "Powerslide", "AirRoll",
		};
		static_assert(sizeof(kKeyboardActionNames) / sizeof(kKeyboardActionNames[0]) == static_cast<size_t>(CarAction::Count), "keyboard action names");
		static_assert(sizeof(kXboxActionNames) / sizeof(kXboxActionNames[0]) == static_cast<size_t>(XboxAction::Count), "xbox action names");
		static_assert(sizeof(kJoystickActionNames) / sizeof(kJoystickActionNames[0]) == static_cast<size_t>(JoystickAction::Count), "joystick action names");

		// 画面の行の順番(操作タブ)。Xbox の -1 は左スティック固定(セルなし)。
		const RowInfo kRows[kRowCount] = {
			{ "throttle",      CarAction::ThrottleForward, static_cast<int>(XboxAction::Accelerate) },
			{ "brake",         CarAction::ThrottleBack,    static_cast<int>(XboxAction::Reverse) },
			{ "steer_left",    CarAction::SteerLeft,       -1 },
			{ "steer_right",   CarAction::SteerRight,      -1 },
			{ "jump",          CarAction::Jump,            static_cast<int>(XboxAction::Jump) },
			{ "boost",         CarAction::Boost,           static_cast<int>(XboxAction::Boost) },
			{ "powerslide",    CarAction::Powerslide,      static_cast<int>(XboxAction::Powerslide) },
			{ "ball_camera",   CarAction::CameraToggle,    static_cast<int>(XboxAction::CameraToggle) },
			{ "air_roll",      CarAction::AirRoll,         static_cast<int>(XboxAction::AirRoll) },
			{ "air_roll_left", CarAction::AirRollLeft,     static_cast<int>(XboxAction::AirRollLeft) },
			{ "air_roll_right",CarAction::AirRollRight,    static_cast<int>(XboxAction::AirRollRight) },
		};

		bool InRange(int row) { return row >= 0 && row < kRowCount; }

		// パワースライドとエアロール(スティック型)の組は、同じキー・ボタンを割り当てても重複とみなさない(地上と空中で使い分けられる)。
		bool IsExemptPair(CarAction a, CarAction b)
		{
			return (a == CarAction::Powerslide && b == CarAction::AirRoll) || (a == CarAction::AirRoll && b == CarAction::Powerslide);
		}

		void EnsureLoaded()
		{
			if (!s_loaded) {
				s_loaded = true;	// Load の中から Keys() などを呼ばない(再帰しない)ので、先に立てて構わない
				Load();
			}
		}
	}

	KeyBindings& Keys() { EnsureLoaded(); return s_keys; }
	XboxBindings& Xbox() { EnsureLoaded(); return s_xbox; }
	JoystickBindings& Joystick() { EnsureLoaded(); return s_joystick; }

	bool Load(int* applied, bool* ignoredReservedOut)
	{
		s_loaded = true;
		if (applied) *applied = 0;
		if (ignoredReservedOut) *ignoredReservedOut = false;
		std::map<std::string, std::string> values;
		if (!Tune::ReadValues("KeyBindings", values)) {
			return false;
		}
		auto find = [&values](const std::string& key, int& out) {
			auto it = values.find(key);
			if (it == values.end()) return false;
			out = static_cast<int>(std::strtol(it->second.c_str(), nullptr, 10));
			return true;
		};
		int count = 0;
		bool ignoredReserved = false;	// RキーかBackボタンが入っていた(トレーニングのリセット専用なので無視する)
		std::string ignoredNames;
		for (int i = 0; i < static_cast<int>(CarAction::Count); ++i) {
			int v = 0;
			if (find(std::string("Keyboard/") + kKeyboardActionNames[i], v) && v >= 0 && v < 256) {
				if (IsReservedKeyboardKey(v)) {
					ignoredReserved = true;
					ignoredNames += std::string(" Keyboard/") + kKeyboardActionNames[i];
					continue;
				}
				s_keys.keys[i] = v;
				++count;
			}
		}
		for (int i = 0; i < static_cast<int>(XboxAction::Count); ++i) {
			int v = 0;
			if (find(std::string("Xbox/") + kXboxActionNames[i], v) && v > 0) {
				if (IsReservedXboxButton(v)) {
					ignoredReserved = true;
					ignoredNames += std::string(" Xbox/") + kXboxActionNames[i];
					continue;
				}
				s_xbox.buttons[i] = v;
				++count;
			}
		}
		// The warning is printed once per content: the store is loaded lazily on first use and again by ArenaScene::init, so the same file would otherwise warn twice.
		static std::string s_lastWarned;
		if (ignoredReserved && ignoredNames != s_lastWarned) {
			s_lastWarned = ignoredNames;
			LOG_WARN("Input", "KeyBindings: R / Back are reserved for the training reset; ignored entries (defaults kept):%s", ignoredNames.c_str());
		}
		for (int i = 0; i < static_cast<int>(JoystickAction::Count); ++i) {
			int v = 0;
			if (find(std::string("Joystick/") + kJoystickActionNames[i], v) && v >= 0) {
				s_joystick.buttons[i] = v;
				++count;
			}
		}
		if (applied) *applied = count;
		if (ignoredReservedOut) *ignoredReservedOut = ignoredReserved;
		return true;
	}

	bool Save(int* countOut)
	{
		std::vector<std::pair<std::string, std::string>> values;
		for (int i = 0; i < static_cast<int>(CarAction::Count); ++i) {
			values.emplace_back(std::string("Keyboard/") + kKeyboardActionNames[i], std::to_string(s_keys.keys[i]));
		}
		for (int i = 0; i < static_cast<int>(XboxAction::Count); ++i) {
			values.emplace_back(std::string("Xbox/") + kXboxActionNames[i], std::to_string(static_cast<int>(s_xbox.buttons[i])));
		}
		for (int i = 0; i < static_cast<int>(JoystickAction::Count); ++i) {
			values.emplace_back(std::string("Joystick/") + kJoystickActionNames[i], std::to_string(s_joystick.buttons[i]));
		}
		if (countOut) *countOut = static_cast<int>(values.size());
		return Tune::WriteValues("KeyBindings", values);
	}

	const RowInfo& Info(int row)
	{
		return kRows[InRange(row) ? row : 0];
	}

	bool FromId(const char* id, int& row)
	{
		if (!id) return false;
		for (int i = 0; i < kRowCount; ++i) {
			if (std::strcmp(kRows[i].id, id) == 0) {
				row = i;
				return true;
			}
		}
		return false;
	}

	bool HasXboxCell(int row)
	{
		return InRange(row) && kRows[row].xboxAction >= 0;
	}

	int GetKey(int row)
	{
		return InRange(row) ? Keys().Get(kRows[row].key) : -1;
	}

	int GetXbox(int row)
	{
		return HasXboxCell(row) ? Xbox().Get(static_cast<XboxAction>(kRows[row].xboxAction)) : 0;
	}

	bool AssignKey(int row, int dikCode)
	{
		if (!InRange(row) || dikCode < 0 || dikCode >= 256 || IsKeyboardKeyExcludedFromMenuBinding(dikCode)) {
			return false;
		}
		Keys().Set(kRows[row].key, dikCode);
		return true;
	}

	bool AssignXbox(int row, int button)
	{
		if (!HasXboxCell(row) || button <= 0 || IsXboxButtonExcludedFromMenuBinding(button)) {
			return false;
		}
		Xbox().Set(static_cast<XboxAction>(kRows[row].xboxAction), button);
		return true;
	}

	bool IsDuplicate(int row, int cell)
	{
		if (!InRange(row)) return false;
		if (cell == kCellKeyboard) {
			const int mine = GetKey(row);
			for (int other = 0; other < kRowCount; ++other) {
				if (other == row || IsExemptPair(kRows[row].key, kRows[other].key)) continue;
				if (GetKey(other) == mine) return true;
			}
			return false;
		}
		if (cell == kCellXbox && HasXboxCell(row)) {
			const int mine = GetXbox(row);
			for (int other = 0; other < kRowCount; ++other) {
				if (other == row || !HasXboxCell(other) || IsExemptPair(kRows[row].key, kRows[other].key)) continue;
				if (GetXbox(other) == mine) return true;
			}
		}
		return false;
	}

	void ResetKeyboardAndXbox()
	{
		Keys() = KeyBindings{};
		Xbox() = XboxBindings{};
	}

} // namespace InputBindingStore
