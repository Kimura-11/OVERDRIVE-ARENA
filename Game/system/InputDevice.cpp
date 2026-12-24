#include "InputDevice.h"
#include <cmath>
#include <cstdlib>
#include "InputManager.h"

// 直前に入力した機械(2026-12-15)。決まりは InputDevice.h の先頭のコメント。

namespace InputDevice {

	namespace {
		bool g_initialized = false;
		Kind g_kind = Kind::Keyboard;
		int g_override = -1;
		int g_switches = 0;
		const char* g_reason = "none";
		// アナログの「越えた瞬間」を見るための前のフレームの値
		bool g_prevAnalog[10] = {};

		void Set(Kind kind, const char* reason)
		{
			if (!g_initialized) {
				g_initialized = true;
				g_kind = kind;
				g_reason = reason;
				return;
			}
			if (kind != g_kind) {
				g_kind = kind;
				++g_switches;
				g_reason = reason;
			}
		}

		// 越えた瞬間だけ真(index は g_prevAnalog の場所)
		bool Crossed(int index, float value)
		{
			const bool now = std::fabs(value) >= kAnalogThreshold;
			const bool crossed = now && !g_prevAnalog[index];
			g_prevAnalog[index] = now;
			return crossed;
		}
	}

	void Update(CInputManager& input)
	{
		const bool connected = input.IsAnyControllerConnected();
		if (!g_initialized) {
			Set(connected ? Kind::Pad : Kind::Keyboard, connected ? "start_connected" : "start_no_controller");
		}
		// コントローラー
		bool pad = false;
		const char* padReason = nullptr;
		if (input.IsXboxControllerConnected()) {
			for (int b = 0; b < 16 && !pad; ++b) {
				if (input.IsXboxButtonTriggered(static_cast<WORD>(1u << b))) { pad = true; padReason = "pad_button"; }
			}
			const float lsx = input.GetXboxLeftStickX(), lsy = input.GetXboxLeftStickY();
			const float rsx = input.GetXboxRightStickX(), rsy = input.GetXboxRightStickY();
			const bool c0 = Crossed(0, std::sqrt(lsx * lsx + lsy * lsy));
			const bool c1 = Crossed(1, std::sqrt(rsx * rsx + rsy * rsy));
			const bool c2 = Crossed(2, input.GetXboxLeftTrigger());
			const bool c3 = Crossed(3, input.GetXboxRightTrigger());
			if (!pad && (c0 || c1)) { pad = true; padReason = "pad_stick"; }
			if (!pad && (c2 || c3)) { pad = true; padReason = "pad_trigger"; }
		}
		if (input.IsGenericJoystickConnected()) {
			for (int b = 0; b < 32 && !pad; ++b) {
				if (input.IsJoystickButtonTriggered(b)) { pad = true; padReason = "joystick_button"; }
			}
			const float lsx = input.GetJoystickLeftStickX(), lsy = input.GetJoystickLeftStickY();
			const float rsx = input.GetJoystickRightStickX(), rsy = input.GetJoystickRightStickY();
			const bool c4 = Crossed(4, std::sqrt(lsx * lsx + lsy * lsy));
			const bool c5 = Crossed(5, std::sqrt(rsx * rsx + rsy * rsy));
			if (!pad && (c4 || c5)) { pad = true; padReason = "joystick_stick"; }
		}
		// キーボード・マウス
		bool keyboard = false;
		const char* kbReason = nullptr;
		for (int k = 1; k < 256 && !keyboard; ++k) {
			if (input.IsKeyTriggered(k)) { keyboard = true; kbReason = "key"; }
		}
		if (!keyboard && (input.IsMouseTriggered(CInputManager::MOUSE_LEFT) || input.IsMouseTriggered(CInputManager::MOUSE_RIGHT) || input.IsMouseTriggered(CInputManager::MOUSE_CENTER) || input.IsMouseTriggered(CInputManager::MOUSE_X1))) {
			keyboard = true;
			kbReason = "mouse_button";
		}
		if (!keyboard && std::abs(input.GetMouseDeltaX()) + std::abs(input.GetMouseDeltaY()) >= kMouseMovePixels) {
			keyboard = true;
			kbReason = "mouse_move";
		}
		if (pad) {
			Set(Kind::Pad, padReason);
		} else if (keyboard) {
			Set(Kind::Keyboard, kbReason);
		} else if (g_kind == Kind::Pad && !connected) {
			Set(Kind::Keyboard, "controller_disconnected");
		}
	}

	Kind Current()
	{
		if (g_override == 0) return Kind::Keyboard;
		if (g_override == 1) return Kind::Pad;
		return g_kind;
	}

	const char* Name(Kind kind) { return (kind == Kind::Pad) ? "pad" : "keyboard"; }

	void SetOverride(int kind) { g_override = (kind == 0 || kind == 1) ? kind : -1; }
	int Override() { return g_override; }

	void NoteUse(Kind kind, const char* reason) { Set(kind, reason); }

	void Restart(bool controllerConnected)
	{
		g_initialized = false;
		for (bool& b : g_prevAnalog) b = false;
		Set(controllerConnected ? Kind::Pad : Kind::Keyboard, controllerConnected ? "start_connected" : "start_no_controller");
	}

	int Switches() { return g_switches; }
	const char* LastReason() { return g_reason; }
	bool Initialized() { return g_initialized; }

} // namespace InputDevice
