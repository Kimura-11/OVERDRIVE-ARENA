#include "MenuInputFilter.h"
#include <cmath>

// このファイルは日本語の文字列リテラルを持たない(コメントだけ)ので、文字コードの個別設定は要らない。

namespace Menu {

	void ApplyInputBlock(MenuInput& m, const InputParts& parts, bool screen, const InputBlock& block)
	{
		if (!block.imguiMouse && !block.imguiText) {
			return;
		}
		if (block.imguiText) {
			// キーボードの分を外し、コントローラーの分だけで作り直す(Start=閉じる は元からコントローラーだけ)。
			m.up = parts.padUp;
			m.down = parts.padDown;
			m.left = parts.padLeft;
			m.right = parts.padRight;
			m.confirm = parts.padConfirm;
			m.cancel = parts.padCancel;
			m.tabPrev = parts.padTabPrev;
			m.tabNext = parts.padTabNext;
			m.reset = parts.padReset;
			m.leftHeld = parts.padLeftHeld;
			m.rightHeld = parts.padRightHeld;
			m.upHeld = parts.padUpHeld;
			m.downHeld = parts.padDownHeld;
			m.bindKey = -1;
			m.bindEscape = false;
		}
		if (block.imguiMouse) {
			// マウスの位置を「無し」にする(ホバーで選ばない。ヘッドレスと同じ値)。押した瞬間と押している状態も外す。
			m.pointer = Vector2(-1.0f, -1.0f);
			m.pointerMoved = false;
			m.click = false;
			m.rightClick = false;
			m.sideClick = false;
			m.mouseDown = false;
		}
		if (screen) {
			m.any = (!block.imguiText && parts.anyKeyboard) || parts.anyPad || (!block.imguiMouse && parts.anyMouse);
		}
	}

	void MousePressGate::Update(const bool pressed[kButtons], const bool triggered[kButtons], bool overGame)
	{
		for (int i = 0; i < kButtons; ++i) {
			if (!pressed[i]) {
				allowed[i] = false;
				seen[i] = false;
				continue;
			}
			if (triggered[i] || !seen[i]) {
				allowed[i] = overGame;	// 押し始め(または押されたまま初めて見た)ときの位置で決める
			}
			seen[i] = true;
		}
	}

	MenuStick::Dir MenuStick::DominantDir(float x, float y, float threshold)
	{
		const float ax = std::fabs(x), ay = std::fabs(y);
		if (ax >= ay) {
			return (ax >= threshold) ? (x > 0.0f ? Right : Left) : None;
		}
		return (ay >= threshold) ? (y > 0.0f ? Up : Down) : None;
	}

	void MenuStick::Update(float x, float y)
	{
		triggered = None;
		if (dir != None) {
			// 今の向きを保つか: その軸が kRelease 以上で、もう一方の軸が kSwitchMargin 以上大きくなっていない間。
			const bool horizontal = (dir == Left || dir == Right);
			const float along = horizontal ? x : y;
			const float other = horizontal ? std::fabs(y) : std::fabs(x);
			const bool sameSign = (dir == Right || dir == Up) ? (along > 0.0f) : (along < 0.0f);
			if (sameSign && std::fabs(along) >= kRelease && other < std::fabs(along) + kSwitchMargin) {
				return;
			}
			dir = None;
		}
		const Dir next = DominantDir(x, y, kPress);
		if (next != None) {
			dir = next;
			triggered = next;
		}
	}

	void MenuStick::Reset(float x, float y)
	{
		dir = DominantDir(x, y, kRelease);
		triggered = None;
	}
} // namespace Menu
