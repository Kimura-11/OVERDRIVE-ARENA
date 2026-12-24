#pragma once
//==============================================================================
// CInputManager.h
//   CDirectInput をラップした初心者向け入力システム
//
//   できること：
//     ・キー/マウスボタンが「押されているか」を調べる
//     ・キー/マウスボタンが「押し続けられている時間（ミリ秒）」を取得
//     ・「押下トリガー」（押した瞬間）の検知
//     ・「離されたトリガー」（離した瞬間）の検知 + その時の押下時間
//
//   使い方：
//     1) ゲーム初期化時に CDirectInput::GetInstance().Init(...) を呼ぶ
//     2) 毎フレーム先頭で CInputManager::GetInstance().Update() を呼ぶ
//     3) あとは IsKeyPressed / IsKeyTriggered などを自由に呼ぶだけ！
//==============================================================================
#include "CDirectInput.h"
#include "CXInput.h"
#include "CJoystickInput.h"
#include <windows.h>

// NOTE(追加・トリガーの割り当て): Xboxコントローラの操作割り当てで使うコード(int)。
// 通常のボタンはXINPUT_GAMEPAD_*(16bit)の値そのもの。LT/RTはボタンのビットに無いので、
// 16bitを超える仮想コードで表す(InputBindings.hのXboxBindingsが保持する)。
constexpr int kXboxBindLeftTrigger = 0x10000;
constexpr int kXboxBindRightTrigger = 0x20000;

class CInputManager {
public:
	//--------------------------------------------------------------------------
	// マウスボタン識別子（初心者が数字で迷わないように enum で用意）
	//--------------------------------------------------------------------------
	enum MouseButton {
		MOUSE_LEFT = 0,	// マウス左ボタン
		MOUSE_RIGHT = 1,	// マウス右ボタン
		MOUSE_CENTER = 2,	// マウス中央ボタン（ホイールクリック）
		MOUSE_X1 = 3,		// マウスのサイドボタン(戻る。DirectInputのボタン番号3)
	};

private:
	//--------------------------------------------------------------------------
	// 1 つのキー or ボタンの状態をまとめた構造体
	//--------------------------------------------------------------------------
	struct KeyInfo {
		bool  isPressed = false;	// 現在押されているか
		bool  wasPressed = false;	// 1 フレーム前に押されていたか
		DWORD pressStartTime = 0;		// 押し始めた時刻 (ミリ秒)
		DWORD pressDuration = 0;		// 現在押され続けている時間 (ミリ秒)
		DWORD lastHoldTime = 0;		// 最後に離された時、何ミリ秒押されていたか
	};

	KeyInfo m_keys[256]{};			// キーボード 256 個分
	KeyInfo m_mouseButtons[8]{};	// マウスボタン 8 個分（使うのは左右中の 3 個）

	// シングルトンなので外からの生成は禁止
	CInputManager() = default;

	//--------------------------------------------------------------------------
	// 1 つのキー情報を更新する内部処理
	//--------------------------------------------------------------------------
	void UpdateKeyInfo(KeyInfo& info, bool nowPressed, DWORD currentTime) {
		// 前フレームの押下状態を保存
		info.wasPressed = info.isPressed;

		if (nowPressed) {
			if (!info.isPressed) {
				// ----- 押された瞬間（押下トリガー） -----
				info.pressStartTime = currentTime;
				info.pressDuration = 0;
			}
			else {
				// ----- 押され続けている -----
				info.pressDuration = currentTime - info.pressStartTime;
			}
			info.isPressed = true;
		}
		else {
			if (info.isPressed) {
				// ----- 離された瞬間（離しトリガー） -----
				info.lastHoldTime = currentTime - info.pressStartTime;
				info.pressDuration = 0;
			}
			info.isPressed = false;
		}
	}

public:
	// コピー・ムーブ禁止
	CInputManager(const CInputManager&) = delete;
	CInputManager& operator=(const CInputManager&) = delete;
	CInputManager(CInputManager&&) = delete;
	CInputManager& operator=(CInputManager&&) = delete;

	//--------------------------------------------------------------------------
	// インスタンス取得
	//--------------------------------------------------------------------------
	static CInputManager& GetInstance() {
		static CInputManager instance;
		return instance;
	}

	//==========================================================================
	// 毎フレーム先頭で必ず呼ぶ更新処理
	//==========================================================================
	void Update() {
		CDirectInput& di = CDirectInput::GetInstance();

		// DirectInput からキー/マウス状態を取得
		di.GetKeyBuffer();
		di.GetMouseState();

		// コントローラ状態を取得(Xbox系はXInput、DualShock4/DualSenseなどはDirectInput
		// 経由の汎用ジョイスティックとして、それぞれ独立に毎フレーム更新する)
		CXInput::GetInstance().Update();
		CJoystickInput::GetInstance().Update();

		const DWORD now = GetTickCount();

		// ----- キーボード 256 個の状態を一括更新 -----
		for (int i = 0; i < 256; ++i) {
			bool pressed = di.CheckKeyBuffer(i);
			UpdateKeyInfo(m_keys[i], pressed, now);
		}

		// ----- マウス左右中 3 ボタンを更新 -----
		UpdateKeyInfo(m_mouseButtons[MOUSE_LEFT], di.GetMouseLButtonCheck(), now);
		UpdateKeyInfo(m_mouseButtons[MOUSE_RIGHT], di.GetMouseRButtonCheck(), now);
		UpdateKeyInfo(m_mouseButtons[MOUSE_CENTER], di.GetMouseCButtonCheck(), now);
		UpdateKeyInfo(m_mouseButtons[MOUSE_X1], di.GetMouseButtonCheck(3), now);	// サイドボタン(戻る)
	}

	//==========================================================================
	// 【キーボード】判定関数
	//   keyCode には DIK_A, DIK_SPACE, DIK_RETURN などの DirectInput キー定数を渡す
	//==========================================================================

	// キーが押されているか（押しっぱなし状態で true を返し続ける）
	bool IsKeyPressed(int keyCode) const {
		if (keyCode < 0 || keyCode >= 256) return false;
		return m_keys[keyCode].isPressed;
	}

	// 押した瞬間だけ true（押下トリガー）
	bool IsKeyTriggered(int keyCode) const {
		if (keyCode < 0 || keyCode >= 256) return false;
		return m_keys[keyCode].isPressed && !m_keys[keyCode].wasPressed;
	}

	// 離した瞬間だけ true（離しトリガー）
	bool IsKeyReleased(int keyCode) const {
		if (keyCode < 0 || keyCode >= 256) return false;
		return !m_keys[keyCode].isPressed && m_keys[keyCode].wasPressed;
	}

	// 現在何ミリ秒押され続けているか
	//   押されていない時は 0
	DWORD GetKeyHoldTime(int keyCode) const {
		if (keyCode < 0 || keyCode >= 256) return 0;
		return m_keys[keyCode].pressDuration;
	}

	// 最後に離された時、何ミリ秒押されていたか
	//   （IsKeyReleased() が true のフレームで使うと「その押下時間」が取れる）
	DWORD GetKeyLastHoldTime(int keyCode) const {
		if (keyCode < 0 || keyCode >= 256) return 0;
		return m_keys[keyCode].lastHoldTime;
	}

	//==========================================================================
	// 【マウスボタン】判定関数
	//==========================================================================
	bool  IsMousePressed(MouseButton btn) const { return  m_mouseButtons[btn].isPressed && true; }
	bool  IsMouseTriggered(MouseButton btn) const { return  m_mouseButtons[btn].isPressed && !m_mouseButtons[btn].wasPressed; }
	bool  IsMouseReleased(MouseButton btn) const { return !m_mouseButtons[btn].isPressed && m_mouseButtons[btn].wasPressed; }
	DWORD GetMouseHoldTime(MouseButton btn) const { return m_mouseButtons[btn].pressDuration; }
	DWORD GetMouseLastHoldTime(MouseButton btn) const { return m_mouseButtons[btn].lastHoldTime; }

	//==========================================================================
	// 【マウス座標】（CDirectInput に丸投げするだけのラッパー）
	//==========================================================================
	int GetMouseX() const { return CDirectInput::GetInstance().GetMousePosX(); }
	int GetMouseY() const { return CDirectInput::GetInstance().GetMousePosY(); }

	// マウスの「今フレームの移動量」(相対値)。カメラの手動操作(見回し)など、
	// 画面端で止まってほしくない用途はこちらを使う(GetMouseX/Yは絶対座標なので
	// 画面端でクランプされてしまう)。
	int GetMouseDeltaX() const { return CDirectInput::GetInstance().GetMouseDeltaX(); }
	int GetMouseDeltaY() const { return CDirectInput::GetInstance().GetMouseDeltaY(); }

	//==========================================================================
	// 【コントローラ】判定関数
	//   Xbox系(XInput)とDualShock4/DualSenseなど(DirectInput経由の汎用
	//   ジョイスティック)を、それぞれ別APIとして公開する。ボタン配置が機器ごとに
	//   異なるため、どちらの入力として扱うかは呼び出し側(ArenaSceneなど)で
	//   IsXboxControllerConnected()/IsGenericJoystickConnected()を見て選ぶ想定。
	//==========================================================================
	bool IsXboxControllerConnected() const { return CXInput::GetInstance().IsConnected(); }
	bool IsGenericJoystickConnected() const { return CJoystickInput::GetInstance().IsConnected(); }
	bool IsAnyControllerConnected() const { return IsXboxControllerConnected() || IsGenericJoystickConnected(); }

	// --- Xbox系(XInput) ---
	float GetXboxLeftStickX() const { return CXInput::GetInstance().GetLeftStickX(); }
	float GetXboxLeftStickY() const { return CXInput::GetInstance().GetLeftStickY(); }
	float GetXboxRightStickX() const { return CXInput::GetInstance().GetRightStickX(); }
	float GetXboxRightStickY() const { return CXInput::GetInstance().GetRightStickY(); }
	float GetXboxLeftTrigger() const { return CXInput::GetInstance().GetLeftTrigger(); }
	float GetXboxRightTrigger() const { return CXInput::GetInstance().GetRightTrigger(); }
	// button引数にはXINPUT_GAMEPAD_A / _X / _LEFT_SHOULDER / _RIGHT_SHOULDER / _DPAD_LEFT / _DPAD_RIGHT などを渡す
	bool IsXboxButtonPressed(WORD button) const { return CXInput::GetInstance().IsButtonPressed(button); }
	bool IsXboxButtonTriggered(WORD button) const { return CXInput::GetInstance().IsButtonTriggered(button); }

	// --- 割り当てコード(ボタン or LT/RT)で問い合わせる版 ---
	// codeはXINPUT_GAMEPAD_*、または kXboxBindLeftTrigger / kXboxBindRightTrigger。
	// 0 は「未割り当て」(常に0 / false)。
	// GetXboxBindingValue: ボタンは0/1、トリガーはアナログ値(0〜1)。アクセル/ブレーキに使う。
	float GetXboxBindingValue(int code) const {
		if (code == kXboxBindLeftTrigger) return CXInput::GetInstance().GetLeftTrigger();
		if (code == kXboxBindRightTrigger) return CXInput::GetInstance().GetRightTrigger();
		if (code <= 0 || code > 0xFFFF) return 0.0f;
		return CXInput::GetInstance().IsButtonPressed(static_cast<WORD>(code)) ? 1.0f : 0.0f;
	}
	bool IsXboxBindingPressed(int code) const {
		if (code == kXboxBindLeftTrigger) return CXInput::GetInstance().IsLeftTriggerPressed();
		if (code == kXboxBindRightTrigger) return CXInput::GetInstance().IsRightTriggerPressed();
		if (code <= 0 || code > 0xFFFF) return false;
		return CXInput::GetInstance().IsButtonPressed(static_cast<WORD>(code));
	}
	bool IsXboxBindingTriggered(int code) const {
		if (code == kXboxBindLeftTrigger) return CXInput::GetInstance().IsLeftTriggerTriggered();
		if (code == kXboxBindRightTrigger) return CXInput::GetInstance().IsRightTriggerTriggered();
		if (code <= 0 || code > 0xFFFF) return false;
		return CXInput::GetInstance().IsButtonTriggered(static_cast<WORD>(code));
	}

	// --- DualShock4/DualSenseなど(DirectInput経由の汎用ジョイスティック。マッピング未検証) ---
	float GetJoystickLeftStickX() const { return CJoystickInput::GetInstance().GetLeftStickX(); }
	float GetJoystickLeftStickY() const { return CJoystickInput::GetInstance().GetLeftStickY(); }
	float GetJoystickRightStickX() const { return CJoystickInput::GetInstance().GetRightStickX(); }
	float GetJoystickRightStickY() const { return CJoystickInput::GetInstance().GetRightStickY(); }
	float GetJoystickLeftTrigger() const { return CJoystickInput::GetInstance().GetLeftTrigger(); }
	float GetJoystickRightTrigger() const { return CJoystickInput::GetInstance().GetRightTrigger(); }
	bool IsJoystickButtonPressed(int buttonIndex) const { return CJoystickInput::GetInstance().IsButtonPressed(buttonIndex); }
	bool IsJoystickButtonTriggered(int buttonIndex) const { return CJoystickInput::GetInstance().IsButtonTriggered(buttonIndex); }
	bool IsJoystickDPadLeft() const { return CJoystickInput::GetInstance().IsDPadLeft(); }
	bool IsJoystickDPadRight() const { return CJoystickInput::GetInstance().IsDPadRight(); }
};