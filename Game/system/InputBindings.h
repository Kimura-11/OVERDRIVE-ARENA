#pragma once
//==============================================================================
// InputBindings.h
//
//   車の操作(キーボード/Xboxコントローラ/汎用ジョイスティック)を、デバッグ実行中に
//   ImGuiから変更できるようにするための仕組み。ArenaScene::update()で
//   DIK_W等のキー定数やXINPUT_GAMEPAD_A等のボタン定数を直接ハードコードする代わりに、
//   ここで定義した各Bindings構造体のメンバーとして保持し、実行時に書き換えられる
//   ようにしている。
//
//   3つのデバイスは、それぞれ別の割り当てとして管理する(以下の理由による):
//     ・キーボード: デジタルなキー入力なので、前進/後退/左右ステアリングも
//       含めた全操作がリバインド対象になる(CarAction)。
//     ・Xboxコントローラ: スティック/トリガーはアナログ入力のため固定のままとし、
//       デジタルなボタン操作のみリバインド対象になる(XboxAction)。
//     ・汎用ジョイスティック(DualShock4/DualSenseなど、DirectInput経由):
//       ボタン配置自体が未検証の推測値(CJoystickInput.h参照)のため、
//       ボタン番号でリバインドできるようにしておくと実機での調整もしやすい
//       (JoystickAction)。十字キー(POVハット)はボタンではなく別方式のため対象外。
//==============================================================================
#include "InputManager.h"
#include <string>
#include <cstdio>

//------------------------------------------------------------------------------
// 固定のキー/ボタン(割り当て直しの候補にしない): トレーニングのリセット。
// キーボードのRとXboxのBackで、トレーニングのときだけ車とボールを初期位置へ戻す(ArenaScene::update)。
// 車の操作への割り当て(Keyboard/〜・Xbox/〜)に使わせないため、リバインドの検知(ScanAny〜)から外し、
// 保存ファイルにこの値が入っていても読み込まない(ArenaScene::LoadKeyBindingsが警告を1回出して無視する)。
//------------------------------------------------------------------------------
constexpr int kTrainingResetKey = DIK_R;
constexpr int kTrainingResetXboxButton = XINPUT_GAMEPAD_BACK;
inline bool IsReservedKeyboardKey(int dikCode) { return dikCode == kTrainingResetKey; }
inline bool IsReservedXboxButton(int button) { return button == kTrainingResetXboxButton; }

//------------------------------------------------------------------------------
// キーボードでリバインド可能な操作項目
//------------------------------------------------------------------------------
enum class CarAction {
	ThrottleForward,	// 前進 (デフォルト: W)
	ThrottleBack,		// 後退 (デフォルト: S)
	SteerLeft,			// 左ステアリング (デフォルト: A)
	SteerRight,			// 右ステアリング (デフォルト: D)
	Powerslide,			// パワースライド (デフォルト: 左Shift)
	Jump,				// ジャンプ (デフォルト: Space)
	AirRoll,			// エアロール・スティック型 (デフォルト: 左Ctrl)
	AirRollLeft,		// 方向指定エアロール・左 (デフォルト: Q)
	AirRollRight,		// 方向指定エアロール・右 (デフォルト: E)
	Boost,				// ブースト (デフォルト: 右Shift)
	CameraToggle,		// カメラ切替 CarCam/BallCam (デフォルト: C)
	Count
};

struct KeyBindings {
	int keys[static_cast<int>(CarAction::Count)] = {
		DIK_W, DIK_S, DIK_A, DIK_D, DIK_LSHIFT, DIK_SPACE,
		DIK_LCONTROL, DIK_Q, DIK_E, DIK_RSHIFT, DIK_C,
	};

	int Get(CarAction action) const { return keys[static_cast<int>(action)]; }
	void Set(CarAction action, int dikCode) { keys[static_cast<int>(action)] = dikCode; }
};

//------------------------------------------------------------------------------
// Xboxコントローラでリバインド可能な操作項目(ボタンのみ。スティック/トリガーは対象外)
//------------------------------------------------------------------------------
enum class XboxAction {
	Accelerate,		// アクセル(前進)。デフォルト: RT(アナログ。ボタンに割り当てた場合は0/1)
	Reverse,		// 後退/ブレーキ。デフォルト: LT(同上)
	Jump,			// デフォルト: A
	Boost,			// デフォルト: X
	Powerslide,		// デフォルト: LB
	AirRoll,		// デフォルト: RB
	AirRollLeft,	// デフォルト: 十字キー←
	AirRollRight,	// デフォルト: 十字キー→
	CameraToggle,	// デフォルト: Y
	Count
};

struct XboxBindings {
	// NOTE(更新・トリガーの割り当て): 値はXINPUT_GAMEPAD_*のボタン、または
	// kXboxBindLeftTrigger/kXboxBindRightTrigger(InputManager.h)。16bitを超える値を持てるようint。
	int buttons[static_cast<int>(XboxAction::Count)] = {
		kXboxBindRightTrigger, kXboxBindLeftTrigger,
		XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_X,
		XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER,
		XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT,
		XINPUT_GAMEPAD_Y,
	};

	int Get(XboxAction action) const { return buttons[static_cast<int>(action)]; }
	void Set(XboxAction action, int button) { buttons[static_cast<int>(action)] = button; }
};

//------------------------------------------------------------------------------
// 汎用ジョイスティック(DualShock4/DualSenseなど)でリバインド可能な操作項目
// (ボタン番号方式。十字キーはPOVハット方式のため対象外)
//------------------------------------------------------------------------------
enum class JoystickAction {
	Jump,			// デフォルト: ボタン1
	Boost,			// デフォルト: ボタン3
	Powerslide,		// デフォルト: ボタン4
	AirRoll,		// デフォルト: ボタン5
	Count
};

struct JoystickBindings {
	int buttons[static_cast<int>(JoystickAction::Count)] = { 1, 3, 4, 5 };

	int Get(JoystickAction action) const { return buttons[static_cast<int>(action)]; }
	void Set(JoystickAction action, int buttonIndex) { buttons[static_cast<int>(action)] = buttonIndex; }
};

//------------------------------------------------------------------------------
// 表示用ラベル
//------------------------------------------------------------------------------
inline const char* GetCarActionLabel(CarAction action) {
	switch (action) {
	case CarAction::ThrottleForward: return "前進";
	case CarAction::ThrottleBack:    return "後退";
	case CarAction::SteerLeft:       return "左ステアリング";
	case CarAction::SteerRight:      return "右ステアリング";
	case CarAction::Powerslide:      return "パワースライド";
	case CarAction::Jump:            return "ジャンプ";
	case CarAction::AirRoll:         return "エアロール(スティック型)";
	case CarAction::AirRollLeft:     return "方向指定エアロール・左";
	case CarAction::AirRollRight:    return "方向指定エアロール・右";
	case CarAction::Boost:           return "ブースト";
	case CarAction::CameraToggle:    return "カメラ切替(CarCam/BallCam)";
	default:                         return "?";
	}
}

inline const char* GetXboxActionLabel(XboxAction action) {
	switch (action) {
	case XboxAction::Accelerate:    return "アクセル(前進)";
	case XboxAction::Reverse:       return "後退/ブレーキ";
	case XboxAction::Jump:          return "ジャンプ";
	case XboxAction::Boost:         return "ブースト";
	case XboxAction::Powerslide:    return "パワースライド";
	case XboxAction::AirRoll:       return "エアロール(スティック型)";
	case XboxAction::AirRollLeft:   return "方向指定エアロール・左";
	case XboxAction::AirRollRight:  return "方向指定エアロール・右";
	case XboxAction::CameraToggle:  return "カメラ切替(CarCam/BallCam)";
	default:                        return "?";
	}
}

inline const char* GetJoystickActionLabel(JoystickAction action) {
	switch (action) {
	case JoystickAction::Jump:       return "ジャンプ";
	case JoystickAction::Boost:      return "ブースト";
	case JoystickAction::Powerslide: return "パワースライド";
	case JoystickAction::AirRoll:    return "エアロール(スティック型)";
	default:                         return "?";
	}
}

// NOTE: DIK_*コードを画面表示用の文字列に変換する。ここに無いキーはコード値を
// 16進数でそのまま表示する(リバインド自体は正常に機能する)。
inline std::string GetKeyDisplayName(int dikCode) {
	switch (dikCode) {
	case DIK_ESCAPE: return "Esc";
	case DIK_1: return "1"; case DIK_2: return "2"; case DIK_3: return "3";
	case DIK_4: return "4"; case DIK_5: return "5"; case DIK_6: return "6";
	case DIK_7: return "7"; case DIK_8: return "8"; case DIK_9: return "9";
	case DIK_0: return "0";
	case DIK_MINUS: return "-"; case DIK_EQUALS: return "=";
	case DIK_BACK: return "Backspace"; case DIK_TAB: return "Tab";
	case DIK_Q: return "Q"; case DIK_W: return "W"; case DIK_E: return "E";
	case DIK_R: return "R"; case DIK_T: return "T"; case DIK_Y: return "Y";
	case DIK_U: return "U"; case DIK_I: return "I"; case DIK_O: return "O";
	case DIK_P: return "P";
	case DIK_LBRACKET: return "["; case DIK_RBRACKET: return "]";
	case DIK_RETURN: return "Enter";
	case DIK_LCONTROL: return "左Ctrl"; case DIK_RCONTROL: return "右Ctrl";
	case DIK_A: return "A"; case DIK_S: return "S"; case DIK_D: return "D";
	case DIK_F: return "F"; case DIK_G: return "G"; case DIK_H: return "H";
	case DIK_J: return "J"; case DIK_K: return "K"; case DIK_L: return "L";
	case DIK_SEMICOLON: return ";"; case DIK_APOSTROPHE: return "'";
	case DIK_GRAVE: return "`";
	case DIK_LSHIFT: return "左Shift"; case DIK_RSHIFT: return "右Shift";
	case DIK_BACKSLASH: return "\\";
	case DIK_Z: return "Z"; case DIK_X: return "X"; case DIK_C: return "C";
	case DIK_V: return "V"; case DIK_B: return "B"; case DIK_N: return "N";
	case DIK_M: return "M";
	case DIK_COMMA: return ","; case DIK_PERIOD: return "."; case DIK_SLASH: return "/";
	case DIK_MULTIPLY: return "テンキー*";
	case DIK_LMENU: return "左Alt"; case DIK_RMENU: return "右Alt";
	case DIK_SPACE: return "Space";
	case DIK_CAPITAL: return "CapsLock";
	case DIK_F1: return "F1"; case DIK_F2: return "F2"; case DIK_F3: return "F3";
	case DIK_F4: return "F4"; case DIK_F5: return "F5"; case DIK_F6: return "F6";
	case DIK_F7: return "F7"; case DIK_F8: return "F8"; case DIK_F9: return "F9";
	case DIK_F10: return "F10"; case DIK_F11: return "F11"; case DIK_F12: return "F12";
	case DIK_NUMLOCK: return "NumLock"; case DIK_SCROLL: return "ScrollLock";
	case DIK_NUMPAD7: return "テンキー7"; case DIK_NUMPAD8: return "テンキー8"; case DIK_NUMPAD9: return "テンキー9";
	case DIK_SUBTRACT: return "テンキー-";
	case DIK_NUMPAD4: return "テンキー4"; case DIK_NUMPAD5: return "テンキー5"; case DIK_NUMPAD6: return "テンキー6";
	case DIK_ADD: return "テンキー+";
	case DIK_NUMPAD1: return "テンキー1"; case DIK_NUMPAD2: return "テンキー2"; case DIK_NUMPAD3: return "テンキー3";
	case DIK_NUMPAD0: return "テンキー0"; case DIK_DECIMAL: return "テンキー.";
	case DIK_NUMPADENTER: return "テンキーEnter"; case DIK_DIVIDE: return "テンキー/";
	case DIK_UP: return "↑"; case DIK_DOWN: return "↓";
	case DIK_LEFT: return "←"; case DIK_RIGHT: return "→";
	case DIK_HOME: return "Home"; case DIK_END: return "End";
	case DIK_PRIOR: return "PageUp"; case DIK_NEXT: return "PageDown";
	case DIK_INSERT: return "Insert"; case DIK_DELETE: return "Delete";
	case DIK_LWIN: return "左Win"; case DIK_RWIN: return "右Win";
	case DIK_APPS: return "メニューキー";
	default: {
		char buf[32];
		std::snprintf(buf, sizeof(buf), "Key(0x%02X)", dikCode);
		return std::string(buf);
	}
	}
}

inline const char* GetXboxButtonDisplayName(int button) {
	switch (button) {
	case kXboxBindLeftTrigger:           return "LT(左トリガー)";
	case kXboxBindRightTrigger:          return "RT(右トリガー)";
	case XINPUT_GAMEPAD_DPAD_UP:         return "十字キー↑";
	case XINPUT_GAMEPAD_DPAD_DOWN:       return "十字キー↓";
	case XINPUT_GAMEPAD_DPAD_LEFT:       return "十字キー←";
	case XINPUT_GAMEPAD_DPAD_RIGHT:      return "十字キー→";
	case XINPUT_GAMEPAD_START:           return "Start";
	case XINPUT_GAMEPAD_BACK:            return "Back";
	case XINPUT_GAMEPAD_LEFT_THUMB:      return "左スティック押込み";
	case XINPUT_GAMEPAD_RIGHT_THUMB:     return "右スティック押込み";
	case XINPUT_GAMEPAD_LEFT_SHOULDER:   return "LB";
	case XINPUT_GAMEPAD_RIGHT_SHOULDER:  return "RB";
	case XINPUT_GAMEPAD_A:               return "A";
	case XINPUT_GAMEPAD_B:               return "B";
	case XINPUT_GAMEPAD_X:               return "X";
	case XINPUT_GAMEPAD_Y:               return "Y";
	default:                             return "(未設定)";
	}
}

// キーアイコン(白い丸・長丸の中の暗い文字。Ui::DrawGuideKeyCap)に描く短い名前(2026-12-15、観戦カメラの作り直しの段階4)。
// アイコンの文字は英字のフォント(Russo One。英数字と記号だけ)で描くので、英数字だけの名前にする(上の GetKeyDisplayName は日本語を含むので、
// 設定の画面などのためにそのまま残す)。矢印は "<UP>" "<DOWN>" "<LEFT>" "<RIGHT>" で、Ui::DrawGuideKeyCap が丸の中の三角形として描く。
// 文字列は英数字だけなので、呼ぶ .cpp に文字コードの設定は要らない。
inline std::string GetKeyCapName(int dikCode) {
	switch (dikCode) {
	case DIK_LCONTROL: return "L-Ctrl"; case DIK_RCONTROL: return "R-Ctrl";
	case DIK_LSHIFT: return "L-Shift"; case DIK_RSHIFT: return "R-Shift";
	case DIK_LMENU: return "L-Alt"; case DIK_RMENU: return "R-Alt";
	case DIK_LWIN: return "L-Win"; case DIK_RWIN: return "R-Win";
	case DIK_APPS: return "Menu";
	case DIK_MULTIPLY: return "Num*"; case DIK_SUBTRACT: return "Num-"; case DIK_ADD: return "Num+";
	case DIK_DECIMAL: return "Num."; case DIK_DIVIDE: return "Num/"; case DIK_NUMPADENTER: return "NumEnter";
	case DIK_NUMPAD0: return "Num0"; case DIK_NUMPAD1: return "Num1"; case DIK_NUMPAD2: return "Num2";
	case DIK_NUMPAD3: return "Num3"; case DIK_NUMPAD4: return "Num4"; case DIK_NUMPAD5: return "Num5";
	case DIK_NUMPAD6: return "Num6"; case DIK_NUMPAD7: return "Num7"; case DIK_NUMPAD8: return "Num8";
	case DIK_NUMPAD9: return "Num9";
	case DIK_UP: return "<UP>"; case DIK_DOWN: return "<DOWN>";
	case DIK_LEFT: return "<LEFT>"; case DIK_RIGHT: return "<RIGHT>";
	default: return GetKeyDisplayName(dikCode);	// ほかのキーの名前は英数字だけ(Esc・Enter・Space・Tab・F1・Key(0x..) など)
	}
}

inline const char* GetXboxButtonCapName(int button) {
	switch (button) {
	case kXboxBindLeftTrigger:           return "LT";
	case kXboxBindRightTrigger:          return "RT";
	case XINPUT_GAMEPAD_DPAD_UP:         return "<UP>";
	case XINPUT_GAMEPAD_DPAD_DOWN:       return "<DOWN>";
	case XINPUT_GAMEPAD_DPAD_LEFT:       return "<LEFT>";
	case XINPUT_GAMEPAD_DPAD_RIGHT:      return "<RIGHT>";
	case XINPUT_GAMEPAD_START:           return "START";
	case XINPUT_GAMEPAD_BACK:            return "BACK";
	case XINPUT_GAMEPAD_LEFT_THUMB:      return "L3";
	case XINPUT_GAMEPAD_RIGHT_THUMB:     return "R3";
	case XINPUT_GAMEPAD_LEFT_SHOULDER:   return "LB";
	case XINPUT_GAMEPAD_RIGHT_SHOULDER:  return "RB";
	case XINPUT_GAMEPAD_A:               return "A";
	case XINPUT_GAMEPAD_B:               return "B";
	case XINPUT_GAMEPAD_X:               return "X";
	case XINPUT_GAMEPAD_Y:               return "Y";
	default:                             return "?";
	}
}

//------------------------------------------------------------------------------
// リバインド用: 「変更」ボタンが押された後、次に押されたキー/ボタンを検知する。
// 何も押されていなければキーボード版は-1、Xbox版は0(有効なボタンビットは必ず
// 非ゼロのため)、ジョイスティック版は-1を返す。
// キーボード版はEsc(リバインドのキャンセル専用キー)自体を検知対象から除外している。
//------------------------------------------------------------------------------
inline int ScanAnyKeyTriggered(CInputManager& input) {
	for (int code = 0; code < 256; ++code) {
		if (code == DIK_ESCAPE) continue;
		if (IsReservedKeyboardKey(code)) continue;	// R: トレーニングのリセット専用
		if (input.IsKeyTriggered(code)) {
			return code;
		}
	}
	return -1;
}

inline int ScanAnyXboxButtonTriggered(CInputManager& input) {
	// NOTE(追加): LT/RTも割り当て対象(押し込みがしきい値を超えた瞬間を検知する)。
	if (input.IsXboxBindingTriggered(kXboxBindLeftTrigger)) return kXboxBindLeftTrigger;
	if (input.IsXboxBindingTriggered(kXboxBindRightTrigger)) return kXboxBindRightTrigger;
	static const WORD kAllButtons[] = {
		XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT,
		XINPUT_GAMEPAD_START,	// Back(トレーニングのリセット専用)は候補に含めない
		XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
		XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER,
		XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
	};
	for (WORD button : kAllButtons) {
		if (input.IsXboxButtonTriggered(button)) {
			return button;
		}
	}
	return 0;
}

//------------------------------------------------------------------------------
// メニュー(設定の「操作」タブ。段階5b)の割り当て待ちで、候補にしないキー/ボタン。
//   キーボード: Esc(取り消し用)、R(トレーニングのリセット専用)、F1・F9・F11(画面・RPCの操作)、Windowsキー、Alt。
//               Alt を押している間は、どのキーも候補にしない(Alt+Enter=全画面などの組み合わせが入らないように)。
//   Xbox: Back(トレーニングのリセット専用)、Start(ポーズ・取り消し用)。
//   マウスのボタンは割り当ての対象にしない(スキャンしない)。
// Debugの「Key Bindings」窓の ScanAny〜 は変えていない(上の R / Back だけを除く。この窓は Esc でキャンセルする)。
//------------------------------------------------------------------------------
inline bool IsKeyboardKeyExcludedFromMenuBinding(int dikCode) {
	return dikCode == DIK_ESCAPE || IsReservedKeyboardKey(dikCode)
		|| dikCode == DIK_F1 || dikCode == DIK_F9 || dikCode == DIK_F11
		|| dikCode == DIK_LWIN || dikCode == DIK_RWIN || dikCode == DIK_LMENU || dikCode == DIK_RMENU;
}
inline bool IsXboxButtonExcludedFromMenuBinding(int button) {
	return IsReservedXboxButton(button) || button == XINPUT_GAMEPAD_START;
}

// この瞬間に押された、メニューで割り当てできるキー(無ければ-1)。Alt を押している間は常に-1。
inline int ScanBindableKey(const CInputManager& input) {
	if (input.IsKeyPressed(DIK_LMENU) || input.IsKeyPressed(DIK_RMENU)) return -1;
	for (int code = 0; code < 256; ++code) {
		if (IsKeyboardKeyExcludedFromMenuBinding(code)) continue;
		if (input.IsKeyTriggered(code)) return code;
	}
	return -1;
}

// この瞬間に押された、メニューで割り当てできるXboxのボタン・トリガー(無ければ0)。
inline int ScanBindableXboxButton(const CInputManager& input) {
	if (input.IsXboxBindingTriggered(kXboxBindLeftTrigger)) return kXboxBindLeftTrigger;
	if (input.IsXboxBindingTriggered(kXboxBindRightTrigger)) return kXboxBindRightTrigger;
	static const WORD kButtons[] = {
		XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT,
		XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
		XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER,
		XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
	};
	for (WORD button : kButtons) {
		if (input.IsXboxButtonTriggered(button)) return button;
	}
	return 0;
}

inline int ScanAnyJoystickButtonTriggered(CInputManager& input) {
	for (int index = 0; index < 16; ++index) {
		if (input.IsJoystickButtonTriggered(index)) {
			return index;
		}
	}
	return -1;
}
