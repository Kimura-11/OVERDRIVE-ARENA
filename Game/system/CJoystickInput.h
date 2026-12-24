#pragma once
//==============================================================================
// CJoystickInput.h
//
//   XInputに対応しないコントローラ(DualShock4/DualSenseなど)をDirectInputの
//   汎用ジョイスティックデバイスとして扱うためのラッパーです。CDirectInputとは
//   別に自前のIDirectInput8インスタンスを持つ、独立したシングルトンです
//   (CDirectInput.hはShift-JISファイルで直接編集がやや危険なため、既存クラスを
//   拡張せず新規ファイルとして切り出しています)。
//
//   接続されている最初のゲームコントローラ1台だけを対象にします(複数台の
//   同時使用は非対応)。XInput対応機(Xboxコントローラ)もDirectInput経由で
//   列挙されることがありますが、Xboxコントローラは精度・互換性の高いXInput側
//   (CXInput.h)を優先して使う想定のため、こちらはXInputが未接続の場合の
//   フォールバックとして使ってください。
//
//   [重要: 未検証の注意]
//   軸/ボタンの並び順はDirectInputデバイスの一般的な規約に基づく推測です
//   (実機のDualShock4/DualSenseで動作確認が取れていません)。実機で軸が
//   入れ替わっている/反応しない場合は、GetRawAxis()/GetRawButtonCount()等の
//   生値をデバッグ表示しながらGetLeftStickX()等の対応付けを調整してください。
//==============================================================================
#define DIRECTINPUT_VERSION 0x0800
#include <dinput.h>
#include <cmath>

#pragma comment(lib, "dinput8.lib")
#pragma comment(lib, "dxguid.lib")

class CJoystickInput {
private:
	LPDIRECTINPUT8 m_dinput{};
	LPDIRECTINPUTDEVICE8 m_dijoystick{};
	DIJOYSTATE2 m_state{};
	DIJOYSTATE2 m_prevState{};
	bool m_connected = false;

	// EnumDevices()から呼ばれる。最初に見つかったゲームコントローラを1台だけ採用する
	static BOOL CALLBACK EnumJoystickCallback(const DIDEVICEINSTANCE* instance, VOID* context) {
		CJoystickInput* self = reinterpret_cast<CJoystickInput*>(context);
		const HRESULT hr = self->m_dinput->CreateDevice(instance->guidInstance, &self->m_dijoystick, nullptr);
		if (FAILED(hr)) {
			return DIENUM_CONTINUE;
		}
		return DIENUM_STOP;
	}

	// EnumObjects()から呼ばれる。各軸の入力範囲を-1000〜1000へ揃える
	static BOOL CALLBACK EnumAxesCallback(const DIDEVICEOBJECTINSTANCE* instance, VOID* context) {
		LPDIRECTINPUTDEVICE8 device = reinterpret_cast<LPDIRECTINPUTDEVICE8>(context);
		DIPROPRANGE range;
		range.diph.dwSize = sizeof(DIPROPRANGE);
		range.diph.dwHeaderSize = sizeof(DIPROPHEADER);
		range.diph.dwObj = instance->dwType;
		range.diph.dwHow = DIPH_BYID;
		range.lMin = -1000;
		range.lMax = 1000;
		device->SetProperty(DIPROP_RANGE, &range.diph);
		return DIENUM_CONTINUE;
	}

	static float NormalizeAxis(LONG raw) {
		float value = static_cast<float>(raw) / 1000.0f;
		if (value > 1.0f) value = 1.0f;
		if (value < -1.0f) value = -1.0f;
		return value;
	}

	CJoystickInput() = default;

public:
	CJoystickInput(const CJoystickInput&) = delete;
	CJoystickInput& operator=(const CJoystickInput&) = delete;
	CJoystickInput(CJoystickInput&&) = delete;
	CJoystickInput& operator=(CJoystickInput&&) = delete;

	static CJoystickInput& GetInstance() {
		static CJoystickInput instance;
		return instance;
	}

	~CJoystickInput() {
		Dispose();
	}

	//----------------------------------
	// 初期化。接続中のゲームコントローラを1台探して確保する
	// (見つからなくても失敗扱いにはしない。IsConnected()がfalseのまま動作を継続する)
	//----------------------------------
	bool Init(HINSTANCE hInst, HWND hwnd) {
		HRESULT hr = DirectInput8Create(hInst, DIRECTINPUT_VERSION, IID_IDirectInput8, reinterpret_cast<void**>(&m_dinput), nullptr);
		if (FAILED(hr)) {
			return false;
		}

		m_dinput->EnumDevices(DI8DEVCLASS_GAMECTRL, EnumJoystickCallback, this, DIEDFL_ATTACHEDONLY);
		if (m_dijoystick == nullptr) {
			// コントローラ未接続。エラーではなく、単に未接続状態として扱う
			return true;
		}

		hr = m_dijoystick->SetDataFormat(&c_dfDIJoystick2);
		if (FAILED(hr)) {
			return false;
		}

		hr = m_dijoystick->SetCooperativeLevel(hwnd, DISCL_FOREGROUND | DISCL_NONEXCLUSIVE);
		if (FAILED(hr)) {
			return false;
		}

		m_dijoystick->EnumObjects(EnumAxesCallback, m_dijoystick, DIDFT_AXIS);

		return true;
	}

	//----------------------------------
	// 毎フレーム先頭で呼ぶ更新処理
	//----------------------------------
	void Update() {
		if (m_dijoystick == nullptr) {
			m_connected = false;
			return;
		}

		m_prevState = m_state;

		HRESULT hr = m_dijoystick->Poll();
		if (FAILED(hr)) {
			hr = m_dijoystick->Acquire();
			while (hr == DIERR_INPUTLOST) {
				hr = m_dijoystick->Acquire();
			}
		}

		DIJOYSTATE2 newState{};
		hr = m_dijoystick->GetDeviceState(sizeof(DIJOYSTATE2), &newState);
		m_connected = SUCCEEDED(hr);
		if (m_connected) {
			m_state = newState;
		}
	}

	bool IsConnected() const { return m_connected; }

	// --- 想定マッピング(DualShock4/DualSenseのDirectInput一般的配置に基づく推測) -----
	// 左スティック: X/Y軸、右スティック: Z/Rz軸、L2/R2アナログ: Rx/Ry軸
	float GetLeftStickX() const { return NormalizeAxis(m_state.lX); }
	float GetLeftStickY() const { return NormalizeAxis(m_state.lY); }
	float GetRightStickX() const { return NormalizeAxis(m_state.lZ); }
	float GetRightStickY() const { return NormalizeAxis(m_state.lRz); }
	float GetLeftTrigger() const { return (NormalizeAxis(m_state.lRx) + 1.0f) * 0.5f; }
	float GetRightTrigger() const { return (NormalizeAxis(m_state.lRy) + 1.0f) * 0.5f; }

	bool IsButtonPressed(int buttonIndex) const {
		if (buttonIndex < 0 || buttonIndex >= 128) return false;
		return (m_state.rgbButtons[buttonIndex] & 0x80) != 0;
	}
	bool IsButtonTriggered(int buttonIndex) const {
		if (buttonIndex < 0 || buttonIndex >= 128) return false;
		return ((m_state.rgbButtons[buttonIndex] & 0x80) != 0) && ((m_prevState.rgbButtons[buttonIndex] & 0x80) == 0);
	}

	// 十字キー(POVハット)。未入力時は-1(DirectInputの規約通り)
	LONG GetDPadAngle() const { return m_state.rgdwPOV[0]; }
	bool IsDPadLeft() const { return GetDPadAngle() != -1 && GetDPadAngle() > 20250 && GetDPadAngle() < 33750; }
	bool IsDPadRight() const { return GetDPadAngle() != -1 && GetDPadAngle() > 2250 && GetDPadAngle() < 15750; }

	// 生値。実機での軸割り当て確認・調整用
	LONG GetRawAxisX() const { return m_state.lX; }
	LONG GetRawAxisY() const { return m_state.lY; }
	LONG GetRawAxisZ() const { return m_state.lZ; }
	LONG GetRawAxisRx() const { return m_state.lRx; }
	LONG GetRawAxisRy() const { return m_state.lRy; }
	LONG GetRawAxisRz() const { return m_state.lRz; }

	void Dispose() {
		if (m_dijoystick != nullptr) {
			m_dijoystick->Unacquire();
			m_dijoystick->Release();
			m_dijoystick = nullptr;
		}
		if (m_dinput != nullptr) {
			m_dinput->Release();
			m_dinput = nullptr;
		}
	}
};
