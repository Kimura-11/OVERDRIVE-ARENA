#pragma once
//==============================================================================
// CXInput.h
//
//   Xbox系コントローラ(Xbox 360/One/Series、およびXInput互換のコントローラ)を
//   XInput APIで扱うためのラッパーです。CDirectInputと同じくシングルトンで、
//   1P分のスティック/トリガー/ボタン状態を保持します。
//
//   PS4/PS5コントローラなど非XInput機器はこのクラスでは扱えません
//   (Windowsは素のDualShock4/DualSenseをXInputデバイスとして認識しないため)。
//   そちらはCJoystickInput.h(DirectInput経由の汎用ジョイスティック)側で扱います。
//==============================================================================
#include <Xinput.h>
#include <cmath>

#pragma comment(lib, "xinput.lib")

class CXInput {
private:
	static const DWORD kPlayerIndex = 0;	// このプロジェクトは1P専用

	XINPUT_STATE m_state{};
	XINPUT_STATE m_prevState{};
	bool m_connected = false;

	// スティックの生値(-32768〜32767)をデッドゾーンを差し引いた-1.0〜1.0へ正規化する
	static float NormalizeStick(SHORT raw, SHORT deadzone) {
		if (raw > -deadzone && raw < deadzone) {
			return 0.0f;
		}
		const float magnitude = static_cast<float>(std::abs(static_cast<int>(raw)));
		const float normalized = (magnitude - static_cast<float>(deadzone)) / (32767.0f - static_cast<float>(deadzone));
		const float clamped = normalized > 1.0f ? 1.0f : normalized;
		return (raw > 0) ? clamped : -clamped;
	}

	// トリガーの生値(0〜255)をしきい値を差し引いた0.0〜1.0へ正規化する
	static float NormalizeTrigger(BYTE raw, BYTE threshold) {
		if (raw < threshold) {
			return 0.0f;
		}
		return static_cast<float>(raw - threshold) / static_cast<float>(255 - threshold);
	}

	CXInput() = default;

public:
	CXInput(const CXInput&) = delete;
	CXInput& operator=(const CXInput&) = delete;
	CXInput(CXInput&&) = delete;
	CXInput& operator=(CXInput&&) = delete;

	static CXInput& GetInstance() {
		static CXInput instance;
		return instance;
	}

	//----------------------------------
	// 毎フレーム先頭で呼ぶ更新処理(XInputはInit不要で、これだけで使える)
	//----------------------------------
	void Update() {
		m_prevState = m_state;
		XINPUT_STATE newState{};
		const DWORD result = XInputGetState(kPlayerIndex, &newState);
		m_connected = (result == ERROR_SUCCESS);
		m_state = m_connected ? newState : XINPUT_STATE{};
	}

	bool IsConnected() const { return m_connected; }

	// NOTE(追加・トリガーの割り当て): LT/RTをボタンのように「押した/離した」で扱うためのしきい値
	// (正規化後の0〜1)。操作割り当て(InputBindings.h)でLT/RTを任意の操作に割り当てられるようにするため。
	static constexpr float kTriggerButtonThreshold = 0.5f;

	bool IsLeftTriggerPressed() const { return m_connected && GetLeftTrigger() >= kTriggerButtonThreshold; }
	bool IsRightTriggerPressed() const { return m_connected && GetRightTrigger() >= kTriggerButtonThreshold; }
	bool IsLeftTriggerTriggered() const {
		return IsLeftTriggerPressed()
			&& NormalizeTrigger(m_prevState.Gamepad.bLeftTrigger, XINPUT_GAMEPAD_TRIGGER_THRESHOLD) < kTriggerButtonThreshold;
	}
	bool IsRightTriggerTriggered() const {
		return IsRightTriggerPressed()
			&& NormalizeTrigger(m_prevState.Gamepad.bRightTrigger, XINPUT_GAMEPAD_TRIGGER_THRESHOLD) < kTriggerButtonThreshold;
	}

	float GetLeftStickX() const { return NormalizeStick(m_state.Gamepad.sThumbLX, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE); }
	float GetLeftStickY() const { return NormalizeStick(m_state.Gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE); }
	float GetRightStickX() const { return NormalizeStick(m_state.Gamepad.sThumbRX, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE); }
	float GetRightStickY() const { return NormalizeStick(m_state.Gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE); }

	float GetLeftTrigger() const { return NormalizeTrigger(m_state.Gamepad.bLeftTrigger, XINPUT_GAMEPAD_TRIGGER_THRESHOLD); }
	float GetRightTrigger() const { return NormalizeTrigger(m_state.Gamepad.bRightTrigger, XINPUT_GAMEPAD_TRIGGER_THRESHOLD); }

	// button引数にはXINPUT_GAMEPAD_A / _B / _X / _Y / _LEFT_SHOULDER / _RIGHT_SHOULDER /
	// _DPAD_LEFT / _DPAD_RIGHT / _START / _BACK / _LEFT_THUMB / _RIGHT_THUMB などを渡す
	bool IsButtonPressed(WORD button) const {
		return m_connected && (m_state.Gamepad.wButtons & button) != 0;
	}
	bool IsButtonTriggered(WORD button) const {
		return m_connected
			&& (m_state.Gamepad.wButtons & button) != 0
			&& (m_prevState.Gamepad.wButtons & button) == 0;
	}
};
