#pragma once
//==============================================================================
// MenuInputFilter.h
//
//   メニューの入力(MenuInput)から、このフレームに数えてはいけない分を外す部品(2026-12-14)。
//   GPU・ImGui・ウィンドウを知らない純粋な関数だけ。何を外すか(InputBlock)は MenuInput.cpp が決めて渡す。
//   MENU_SELFTEST(MenuSelfTest.cpp)がこの関数を直接確かめる。
//
//   外すもの:
//   - imguiMouse(Debug だけ。ImGui の WantCaptureMouse): マウスの位置・動き・左右とサイドボタンの押した瞬間・押している状態、
//     「何かボタン」のマウスの分。ImGui の窓・メニューバーの上、ImGui の上で押し始めたドラッグの間、ImGui の一覧が開いている間。
//   - imguiText(Debug だけ。ImGui の WantTextInput): キーボードの分(上下左右・決定・戻る・タブ・初期値に戻す・リピート・
//     割り当て待ちの候補と取り消し・「何かボタン」のキーボードの分)。ImGui の文字の入力欄に打っている間。
//   コントローラー(Xbox・汎用ジョイスティック)の分は外さない(ImGui はゲームパッドを使わない設定)。
//==============================================================================
#include "MenuTypes.h"

namespace Menu {

	// このフレームのメニューの入力から外すもの。
	struct InputBlock {
		bool imguiMouse = false;	// ImGui がマウスを使っている(WantCaptureMouse)
		bool imguiText = false;		// ImGui の文字の入力欄に打っている(WantTextInput)
	};

	// 入力を組み直すのに要る、デバイスごとの分(キーボードを外すときはコントローラーの分だけで作り直す)。
	struct InputParts {
		bool padUp = false;			// 十字キー
		bool padDown = false;
		bool padLeft = false;
		bool padRight = false;
		bool padConfirm = false;	// A(screen なら汎用ジョイスティックのボタン1も)
		bool padCancel = false;		// B
		bool padTabPrev = false;	// LB
		bool padTabNext = false;	// RB
		bool padReset = false;		// X
		bool padLeftHeld = false;	// 十字キーの左を押し続けている
		bool padRightHeld = false;
		bool padUpHeld = false;		// 十字キーの上(と左スティックの上)を押し続けている(上下の押し続けの繰り返し用)
		bool padDownHeld = false;
		bool anyKeyboard = false;	// 「何かボタン」のキーボードの分
		bool anyPad = false;		// 「何かボタン」のコントローラーの分(Xbox のボタンとトリガー・汎用ジョイスティック)
		bool anyMouse = false;		// 「何かボタン」のマウスの分(左・右・サイドボタン)
	};

	// m から block の分を外す。screen は CollectMenuInput の screen(「何かボタン」を集めるか)。
	// block が何も外さないときは m を変えない。
	void ApplyInputBlock(MenuInput& m, const InputParts& parts, bool screen, const InputBlock& block);

	// ゲームの窓の外のクリックを数えない(案B。2026-12-14。Debug・Release とも)。
	// マウスのボタン(左・右・サイドボタン)ごとに、「押し始めたとき、カーソルの下の窓がゲームの窓だったか」を覚え、
	// そうだった押下だけを数える(押した瞬間も、押している状態も)。押し始めが窓の中なら、押したまま窓の外へ出ても数え続ける
	// (設定のバーのドラッグが途切れない)。押し始めが窓の外なら、押したまま窓の中へ入っても数えない。離すと忘れる。
	// カーソルの下の窓を調べるのは MenuInput.cpp(overGame を渡す)。ここはウィンドウを知らない。
	struct MousePressGate {
		static constexpr int kButtons = 3;	// 0=左、1=右、2=サイドボタン(戻る)
		bool allowed[kButtons] = {};		// 今の押下を数えるか
		bool seen[kButtons] = {};			// 前に Update を呼んだとき押されていたか(押されたまま初めて見たボタンも、そのときの位置で決める)

		// 毎フレーム(同じフレームに何度呼んでも同じ結果)。pressed / triggered はそのフレームの生の状態。
		void Update(const bool pressed[kButtons], const bool triggered[kButtons], bool overGame);
		bool Triggered(int button, bool rawTriggered) const { return rawTriggered && allowed[button]; }
		bool Pressed(int button, bool rawPressed) const { return rawPressed && allowed[button]; }
	};

	// 左スティックを十字キーと同じに扱う(2026-12-16)。メニューを開いている間だけ、毎フレーム1回 Update を呼ぶ(MenuInput.cpp)。
	// - 倒したと見なす: 大きく倒している方の軸の大きさが kPress 以上。離したと見なす: その軸が kRelease 未満(差を付けて境目でがたつかない)。
	// - 斜め: 大きく倒している方の向きだけ。倒している向きは、その軸が kRelease 以上で、もう一方の軸が kSwitchMargin 以上大きくならない間は保つ
	//   (45度の近くで向きが入れ替わり続けないように)。
	// - 十字キーと同じ: 倒した瞬間が「押した瞬間」(上下左右の1段の移動)、倒している間が「押している」(左右は設定のバーの押し続けのリピート)。
	//   十字キーの上下は押し続けても繰り返さないので、スティックの上下も繰り返さない。
	// - Reset: メニューを開いたときの今の倒し方を「前から倒していた」にする(十字キーを押したまま開いても動かないのと同じ)。
	// 値はすべて推測(実機で未検証)。x は右が正、y は上が正(XInput と同じ)。
	struct MenuStick {
		static constexpr float kPress = 0.5f;			// 倒したと見なす大きさ(XInput のデッドゾーンを引いて 0〜1 にした値)
		static constexpr float kRelease = 0.3f;			// 離したと見なす大きさ
		static constexpr float kSwitchMargin = 0.15f;	// 斜めのとき、向きを替えるには、もう一方の軸がこれだけ大きくなる
		enum Dir { None = 0, Up, Down, Left, Right };
		Dir dir = None;			// 今倒している向き
		Dir triggered = None;	// このフレームに倒した向き(押した瞬間)

		void Update(float x, float y);
		void Reset(float x, float y);
		static Dir DominantDir(float x, float y, float threshold);	// 大きく倒している方の軸が threshold 以上ならその向き
	};
} // namespace Menu
