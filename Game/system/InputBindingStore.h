#pragma once
//==============================================================================
// InputBindingStore.h
//
//   キーボード・Xbox・汎用ジョイスティックの割り当て(InputBindings.h の KeyBindings / XboxBindings / JoystickBindings)の実体を、
//   シーンの外の静的な置き場に1つだけ持つ(段階5b)。
//   以前は ArenaScene のメンバーだったので、アリーナに入るまで(セレクト・ポーズの設定画面)は触れなかった。
//   今は ArenaScene のメンバーはこの実体への参照で、車を操作するコードとDebugの「Key Bindings」窓は、今までどおり
//   m_keyBindings などを読み書きする(= この実体を触る)。設定の「操作」タブ(menu/)も同じ実体を触るので、食い違わない。
//
//   保存先は settings/KeyBindings.ini(形式・キー名は従来のまま。Keyboard/〜・Xbox/〜・Joystick/〜)。
//   遅延保存(変更の0.5秒後・設定のページを閉じたとき)の時計は menu/SettingsStore が持ち、ここは読み書きだけ。
//
//   このファイルの文字列は英数字だけ(画面に出す日本語は menu/SettingsPages.cpp に集める)。
//==============================================================================
#include "InputBindings.h"

namespace InputBindingStore {

	// 実体への参照(初回に settings/KeyBindings.ini から読む)。
	KeyBindings& Keys();
	XboxBindings& Xbox();
	JoystickBindings& Joystick();

	// settings/KeyBindings.ini を読み直す(ファイルにある項目だけ上書きする。R・Back が入っていたら無視して警告を1回出す)。
	// ファイルが無ければ false。applied には反映した項目数、ignoredReserved には無視した項目があったかを入れる(どちらも nullptr 可)。
	bool Load(int* applied = nullptr, bool* ignoredReserved = nullptr);
	// settings/KeyBindings.ini へ全項目(キーボード・Xbox・ジョイスティック)を書く。書けたら true。項目数は count に入れる(nullptr 可)。
	bool Save(int* count = nullptr);

	// ---- メニュー(設定の「操作」タブ)の行 ----
	// 行の順番は画面の順番。1行 = 1つの操作で、キーボードのセル(cell 0)と Xbox のセル(cell 1)を持つ。
	// ステアリング左右の Xbox は左スティック固定なので、セルが無い(HasXboxCell が偽)。
	constexpr int kRowCount = 11;
	constexpr int kCellKeyboard = 0;
	constexpr int kCellXbox = 1;

	struct RowInfo {
		const char* id;			// RPC の名前(throttle など)
		CarAction key;			// キーボード側の操作
		int xboxAction;			// Xbox 側の操作(XboxAction の値)。固定(セルなし)なら -1
	};
	const RowInfo& Info(int row);
	bool FromId(const char* id, int& row);

	bool HasXboxCell(int row);
	int GetKey(int row);		// DIK_*
	int GetXbox(int row);		// XINPUT_GAMEPAD_* か kXboxBind*Trigger。セルが無い行は 0

	// 割り当てる。候補にできないキー/ボタン(InputBindings.h の IsKeyboardKeyExcludedFromMenuBinding など)・範囲外・セルが無い行は false(何も変えない)。
	bool AssignKey(int row, int dikCode);
	bool AssignXbox(int row, int button);

	// 重複の印(行 row の cell のキー/ボタンが、同じ列の別の行と同じか)。パワースライドとエアロール(スティック型)の組は、重複とみなさない。
	bool IsDuplicate(int row, int cell);

	// 「操作」タブの初期値に戻す: KeyBindings{} と XboxBindings{} の既定値へ。ジョイスティックの割り当ては触らない。
	void ResetKeyboardAndXbox();

} // namespace InputBindingStore
