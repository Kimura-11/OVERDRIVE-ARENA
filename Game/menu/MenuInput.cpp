#include "MenuInput.h"
#include "../system/InputManager.h"
#include "../system/Hud2D.h"
#include "../system/InputBindings.h"
#include "../AppConfig.h"
#include "MenuInputFilter.h"
#include "../Application.h"
#include <algorithm>
#include <cmath>
#ifdef _DEBUG
#include "../system/imgui/imgui.h"
#endif

namespace Menu {

	namespace {
		float g_lastPointerX = -1.0e6f;
		float g_lastPointerY = -1.0e6f;

		// 画面全体(スクリーン)座標のカーソル位置。ウィンドウの移動・大きさの変更・全画面の切り替えで変わらない(クライアント座標は変わる)。
		bool GetScreenCursor(float& x, float& y)
		{
			POINT p = {};
			if (!GetCursorPos(&p)) {
				return false;
			}
			x = static_cast<float>(p.x);
			y = static_cast<float>(p.y);
			return true;
		}

		bool AltHeld(const CInputManager& in)
		{
			return in.IsKeyPressed(DIK_LMENU) || in.IsKeyPressed(DIK_RMENU);
		}

		// 案B(2026-12-14): カーソルの下の窓がゲームの窓か。ゲームの窓の外のクリックと、ゲームの窓の上に重なった別の窓のクリックを
		// 数えないため(ゲームの窓が前面のまま押した瞬間は DirectInput がボタンを読むので、位置で見分ける)。窓の中かを矩形で見るのではなく
		// 「カーソルの下の窓」で見るのは、重なった別の窓の上を除けるため。窓が分からないとき(作る前など)は今までどおり数える。
		bool CursorOverGameWindow()
		{
			const HWND game = Application::GetWindow();
			POINT p = {};
			if (game == nullptr || !GetCursorPos(&p)) {
				return true;
			}
			const HWND hit = WindowFromPoint(p);
			return hit != nullptr && GetAncestor(hit, GA_ROOT) == GetAncestor(game, GA_ROOT);
		}

		// 押し始めがゲームの窓の上だったマウスの押下だけを数える(MenuInputFilter.h の MousePressGate)。同じフレームに何度呼んでもよい。
		MousePressGate g_mouseGate;
		void UpdateMouseGate(const CInputManager& in)
		{
			const bool pressed[MousePressGate::kButtons] = {
				in.IsMousePressed(CInputManager::MOUSE_LEFT), in.IsMousePressed(CInputManager::MOUSE_RIGHT), in.IsMousePressed(CInputManager::MOUSE_X1) };
			const bool triggered[MousePressGate::kButtons] = {
				in.IsMouseTriggered(CInputManager::MOUSE_LEFT), in.IsMouseTriggered(CInputManager::MOUSE_RIGHT), in.IsMouseTriggered(CInputManager::MOUSE_X1) };
			const bool any = pressed[0] || pressed[1] || pressed[2];
			g_mouseGate.Update(pressed, triggered, any ? CursorOverGameWindow() : true);
		}
		bool GateTriggered(const CInputManager& in, int button, CInputManager::MouseButton b) { return g_mouseGate.Triggered(button, in.IsMouseTriggered(b)); }
		bool GatePressed(const CInputManager& in, int button, CInputManager::MouseButton b) { return g_mouseGate.Pressed(button, in.IsMousePressed(b)); }

		// 左スティック(2026-12-16): 十字キーと同じに扱う。メニューを開いている間だけ読む(CollectMenuInput と ResetPointerBaseline だけが呼ぶ)。
		// Xbox だけ(汎用ジョイスティックは、メニューで十字キーも読んでいないので同じく読まない)。ヘッドレスは実機を読まない(RPC の値だけ)。
		MenuStick g_stick;
		bool g_stickInjected = false;
		float g_stickInjX = 0.0f, g_stickInjY = 0.0f, g_stickInjDt = 0.0f;
		float g_stickX = 0.0f, g_stickY = 0.0f;
		void ReadMenuStick(const CInputManager& in, float& x, float& y)
		{
			x = y = 0.0f;
			if (g_stickInjected) {
				x = g_stickInjX;
				y = g_stickInjY;
			} else if (!GetAppConfig().headless && in.IsXboxControllerConnected()) {
				x = in.GetXboxLeftStickX();
				y = in.GetXboxLeftStickY();
			}
			g_stickX = x;
			g_stickY = y;
		}
	}

	static bool AnyButtonTriggered(const CInputManager& in)
	{
		// キーボード: Alt を押している間は何も数えない(Alt+Enter=全画面、Alt+Tab、Altの単独押し)。Esc・F1・F9・F11・Windowsキーも除く。
		if (!AltHeld(in)) {
			for (int code = 0; code < 256; ++code) {
				if (code == DIK_ESCAPE || code == DIK_LMENU || code == DIK_RMENU || code == DIK_F1 || code == DIK_F9 || code == DIK_F11
					|| code == DIK_LWIN || code == DIK_RWIN) {
					continue;
				}
				if (in.IsKeyTriggered(code)) {
					return true;
				}
			}
		}
		static const WORD kXboxButtons[] = {
			XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT,
			XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
			XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
		};
		for (WORD button : kXboxButtons) {
			if (in.IsXboxButtonTriggered(button)) {
				return true;
			}
		}
		if (in.IsXboxBindingTriggered(kXboxBindLeftTrigger) || in.IsXboxBindingTriggered(kXboxBindRightTrigger)) {
			return true;
		}
		if (in.IsGenericJoystickConnected()) {
			for (int i = 0; i < 16; ++i) {
				if (in.IsJoystickButtonTriggered(i)) {
					return true;
				}
			}
		}
		return GateTriggered(in, 0, CInputManager::MOUSE_LEFT) || GateTriggered(in, 1, CInputManager::MOUSE_RIGHT)
			|| GateTriggered(in, 2, CInputManager::MOUSE_X1);
	}

	bool AnyButtonHeld(const CInputManager& in)
	{
		// AnyButtonTriggered と同じ集め方の「押している」版(タイトルの起動演出を飛ばした後、全部離されるまで次を受け付けないため)。
		// Alt を押している間のキーボードは数えない(Alt 自体も数えない)。Esc・F1・F9・F11・Windowsキーも除く。
		UpdateMouseGate(in);	// マウスはゲームの窓の上で押し始めたものだけ(案B)
		if (!AltHeld(in)) {
			for (int code = 0; code < 256; ++code) {
				if (code == DIK_ESCAPE || code == DIK_LMENU || code == DIK_RMENU || code == DIK_F1 || code == DIK_F9 || code == DIK_F11
					|| code == DIK_LWIN || code == DIK_RWIN) {
					continue;
				}
				if (in.IsKeyPressed(code)) {
					return true;
				}
			}
		}
		static const WORD kXboxButtons[] = {
			XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT,
			XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
			XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
		};
		for (WORD button : kXboxButtons) {
			if (in.IsXboxButtonPressed(button)) {
				return true;
			}
		}
		if (in.IsXboxBindingPressed(kXboxBindLeftTrigger) || in.IsXboxBindingPressed(kXboxBindRightTrigger)) {
			return true;
		}
		if (in.IsGenericJoystickConnected()) {
			for (int i = 0; i < 16; ++i) {
				if (in.IsJoystickButtonPressed(i)) {
					return true;
				}
			}
		}
		return GatePressed(in, 0, CInputManager::MOUSE_LEFT) || GatePressed(in, 1, CInputManager::MOUSE_RIGHT)
			|| GatePressed(in, 2, CInputManager::MOUSE_X1);
	}

#ifdef _DEBUG
	// Debug だけ: ImGui の分を外すときに、入力を組み直すためのデバイスごとの分(AnyButtonTriggered と同じ集め方を、デバイスで分けたもの)。
	static InputParts CollectInputPartsDebug(const CInputManager& in, bool screen)
	{
		InputParts p;
		// 左スティックはコントローラーの分(文字の入力中も十字キーと同じく残す)。g_stick はこのフレームの CollectMenuInput で更新済み。
		p.padUp = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_DPAD_UP) || g_stick.triggered == MenuStick::Up;
		p.padDown = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_DPAD_DOWN) || g_stick.triggered == MenuStick::Down;
		p.padLeft = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_DPAD_LEFT) || g_stick.triggered == MenuStick::Left;
		p.padRight = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_DPAD_RIGHT) || g_stick.triggered == MenuStick::Right;
		p.padConfirm = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_A)
			|| (screen && in.IsGenericJoystickConnected() && in.IsJoystickButtonTriggered(1));
		p.padCancel = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_B);
		p.padTabPrev = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_LEFT_SHOULDER);
		p.padTabNext = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_RIGHT_SHOULDER);
		p.padReset = in.IsXboxButtonTriggered(XINPUT_GAMEPAD_X);
		p.padLeftHeld = in.IsXboxButtonPressed(XINPUT_GAMEPAD_DPAD_LEFT) || g_stick.dir == MenuStick::Left;
		p.padRightHeld = in.IsXboxButtonPressed(XINPUT_GAMEPAD_DPAD_RIGHT) || g_stick.dir == MenuStick::Right;
		p.padUpHeld = in.IsXboxButtonPressed(XINPUT_GAMEPAD_DPAD_UP) || g_stick.dir == MenuStick::Up;
		p.padDownHeld = in.IsXboxButtonPressed(XINPUT_GAMEPAD_DPAD_DOWN) || g_stick.dir == MenuStick::Down;

		if (!AltHeld(in)) {
			for (int code = 0; code < 256 && !p.anyKeyboard; ++code) {
				if (code == DIK_ESCAPE || code == DIK_LMENU || code == DIK_RMENU || code == DIK_F1 || code == DIK_F9 || code == DIK_F11
					|| code == DIK_LWIN || code == DIK_RWIN) {
					continue;
				}
				p.anyKeyboard = in.IsKeyTriggered(code);
			}
		}
		static const WORD kXboxButtons[] = {
			XINPUT_GAMEPAD_DPAD_UP, XINPUT_GAMEPAD_DPAD_DOWN, XINPUT_GAMEPAD_DPAD_LEFT, XINPUT_GAMEPAD_DPAD_RIGHT,
			XINPUT_GAMEPAD_START, XINPUT_GAMEPAD_BACK, XINPUT_GAMEPAD_LEFT_THUMB, XINPUT_GAMEPAD_RIGHT_THUMB,
			XINPUT_GAMEPAD_LEFT_SHOULDER, XINPUT_GAMEPAD_RIGHT_SHOULDER, XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_X, XINPUT_GAMEPAD_Y,
		};
		for (WORD button : kXboxButtons) {
			p.anyPad = p.anyPad || in.IsXboxButtonTriggered(button);
		}
		p.anyPad = p.anyPad || in.IsXboxBindingTriggered(kXboxBindLeftTrigger) || in.IsXboxBindingTriggered(kXboxBindRightTrigger);
		if (in.IsGenericJoystickConnected()) {
			for (int i = 0; i < 16; ++i) {
				p.anyPad = p.anyPad || in.IsJoystickButtonTriggered(i);
			}
		}
		p.anyMouse = GateTriggered(in, 0, CInputManager::MOUSE_LEFT) || GateTriggered(in, 1, CInputManager::MOUSE_RIGHT)
			|| GateTriggered(in, 2, CInputManager::MOUSE_X1);
		return p;
	}
#endif

	bool IsOpenTriggered(const CInputManager& input)
	{
		return input.IsKeyTriggered(DIK_ESCAPE) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_START);
	}

	void ResetPointerBaseline(const CInputManager& input)
	{
		(void)input;
		if (!GetScreenCursor(g_lastPointerX, g_lastPointerY)) {
			g_lastPointerX = g_lastPointerY = -1.0e6f;
		}
		// 左スティックも、開いたときの倒し方を「前から倒していた」にする(十字キーを押したまま開いても動かないのと同じ)。
		float sx = 0.0f, sy = 0.0f;
		ReadMenuStick(input, sx, sy);
		g_stick.Reset(sx, sy);
	}

	void SetInjectedStick(bool active, float x, float y, float dt)
	{
		g_stickInjected = active;
		g_stickInjX = active ? x : 0.0f;
		g_stickInjY = active ? y : 0.0f;
		g_stickInjDt = active ? dt : 0.0f;
	}

	MenuStickInfo GetMenuStickInfo()
	{
		return MenuStickInfo{ g_stickInjected, g_stickX, g_stickY, static_cast<int>(g_stick.dir), static_cast<int>(g_stick.triggered) };
	}

	MenuInput CollectMenuInput(const CInputManager& input, bool screen)
	{
		MenuInput m;
		UpdateMouseGate(input);	// マウスの押下は、ゲームの窓の上で押し始めたものだけを数える(案B。下の click・rightClick・sideClick・mouseDown・何かボタン)
		// 左スティック(2026-12-16): 倒した瞬間を十字キーの押した瞬間と同じに数える(MenuStick。しきい値・離したと見なす値・斜めの決め方はそこ)。
		{
			float sx = 0.0f, sy = 0.0f;
			ReadMenuStick(input, sx, sy);
			g_stick.Update(sx, sy);
		}
		m.up = input.IsKeyTriggered(DIK_UP) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_DPAD_UP) || g_stick.triggered == MenuStick::Up;
		m.down = input.IsKeyTriggered(DIK_DOWN) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_DPAD_DOWN) || g_stick.triggered == MenuStick::Down;
		m.left = input.IsKeyTriggered(DIK_LEFT) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_DPAD_LEFT) || g_stick.triggered == MenuStick::Left;
		m.right = input.IsKeyTriggered(DIK_RIGHT) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_DPAD_RIGHT) || g_stick.triggered == MenuStick::Right;

		// 決定: Alt が押されている間のキーボードの Enter は無視する(Alt+Enter=全画面の切り替え)。
		const bool enter = input.IsKeyTriggered(DIK_RETURN) || input.IsKeyTriggered(DIK_NUMPADENTER);
		m.confirm = (enter && !AltHeld(input)) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_A);

		m.cancel = input.IsKeyTriggered(DIK_ESCAPE) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_B);
		m.close = input.IsXboxButtonTriggered(XINPUT_GAMEPAD_START);

		// キーの割り当て待ち用(段階5b): 候補にできるキー・ボタンと、取り消しの Esc。Alt 押下中・Esc・R・F1・F9・F11・Winキー・Back・Start は候補にならない。
		m.bindKey = ScanBindableKey(input);
		m.bindPad = ScanBindableXboxButton(input);
		m.bindEscape = input.IsKeyTriggered(DIK_ESCAPE);

		// Tabs: LB / Q = previous, RB / E = next (only pages with tabs use them). Alt held ignores the keyboard.
		m.tabPrev = (!AltHeld(input) && input.IsKeyTriggered(DIK_Q)) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_LEFT_SHOULDER);
		m.tabNext = (!AltHeld(input) && input.IsKeyTriggered(DIK_E)) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_RIGHT_SHOULDER);

		// マウス: クライアント座標(画面のピクセル)を仮想キャンバスの座標へ戻す(16:9以外の余白の分も含む)。
		const float px = static_cast<float>(input.GetMouseX());
		const float py = static_cast<float>(input.GetMouseY());
		m.pointer = Hud2D::ToVirtual(Vector2(px, py));
		const bool headlessNoPointer = GetAppConfig().headless;	// headless never reads the real mouse (a real cursor over the hidden window made hover-select flaky in tests)
		if (headlessNoPointer) {
			m.pointer = Vector2(-1.0f, -1.0f);
		}
		// 「動いた」は画面全体の座標の差で判定する(ウィンドウの移動・拡縮・全画面の切り替えでクライアント座標だけが変わっても、動いたと見なさない)。
		float sx = 0.0f, sy = 0.0f;
		if (!headlessNoPointer && GetScreenCursor(sx, sy)) {
			m.pointerMoved = std::fabs(sx - g_lastPointerX) > 0.5f || std::fabs(sy - g_lastPointerY) > 0.5f;
			g_lastPointerX = sx;
			g_lastPointerY = sy;
		}
		m.click = GateTriggered(input, 0, CInputManager::MOUSE_LEFT);
		m.rightClick = GateTriggered(input, 1, CInputManager::MOUSE_RIGHT);	// 右クリック・サイドボタンは「戻る」(B と同じ)。メニューを開いているときだけここへ来る
		m.sideClick = GateTriggered(input, 2, CInputManager::MOUSE_X1);
		m.mouseDown = GatePressed(input, 0, CInputManager::MOUSE_LEFT);	// バーのドラッグ用

		// 設定の行の操作: X(キーボードのX・XboxのX)=このタブを初期値に戻す。←→を押し続けている間はリピート用に leftHeld / rightHeld を立て、dt を渡す。
		m.reset = (!AltHeld(input) && input.IsKeyTriggered(DIK_X)) || input.IsXboxButtonTriggered(XINPUT_GAMEPAD_X);
		m.leftHeld = input.IsKeyPressed(DIK_LEFT) || input.IsXboxButtonPressed(XINPUT_GAMEPAD_DPAD_LEFT) || g_stick.dir == MenuStick::Left;
		m.rightHeld = input.IsKeyPressed(DIK_RIGHT) || input.IsXboxButtonPressed(XINPUT_GAMEPAD_DPAD_RIGHT) || g_stick.dir == MenuStick::Right;
		// 上下の押し続けの繰り返し用(2026-12-16。MenuSystem が 0.4 秒後から 0.12 秒ごとに1段動かす)。
		m.upHeld = input.IsKeyPressed(DIK_UP) || input.IsXboxButtonPressed(XINPUT_GAMEPAD_DPAD_UP) || g_stick.dir == MenuStick::Up;
		m.downHeld = input.IsKeyPressed(DIK_DOWN) || input.IsXboxButtonPressed(XINPUT_GAMEPAD_DPAD_DOWN) || g_stick.dir == MenuStick::Down;
		{
			// 前の収集からの実時間(メニューは物理を止めていてもこの関数を毎フレーム呼ぶ)。長い停止の後の1回は上限で切る。
			static LARGE_INTEGER s_last = {};
			static double s_invFreq = 0.0;
			LARGE_INTEGER now = {};
			QueryPerformanceCounter(&now);
			if (s_invFreq == 0.0) {
				LARGE_INTEGER f = {};
				QueryPerformanceFrequency(&f);
				s_invFreq = (f.QuadPart > 0) ? 1.0 / static_cast<double>(f.QuadPart) : 0.0;
			}
			double seconds = (s_last.QuadPart != 0) ? static_cast<double>(now.QuadPart - s_last.QuadPart) * s_invFreq : 0.0;
			s_last = now;
			m.dt = static_cast<float>(std::clamp(seconds, 0.0, 0.1));
			if (g_stickInjected && g_stickInjDt > 0.0f) {
				m.dt = g_stickInjDt;	// RPC の stick_dt=(ヘッドレスの押し続けのテスト用)
			}
		}

		if (screen) {
			// 汎用ジョイスティック(PS系)のボタン1を決定にする。以前のImGui版のタイトル・セレクト・リザルトと同じ仮定(1=Cross。未検証)。上下の移動は未対応。
			if (input.IsGenericJoystickConnected() && input.IsJoystickButtonTriggered(1)) {
				m.confirm = true;
			}
			m.any = AnyButtonTriggered(input);
		}
#ifdef _DEBUG
		// Debug だけ(2026-12-14): ImGui(メニューバー Tuning・調整の窓)がマウスを使っている間と、ImGui の文字の入力欄に打っている間は、
		// その分をメニューの入力に数えない(ImGui の窓をクリックしたらタイトルがセレクトへ進んだ・下の項目が選ばれた、を防ぐ)。
		// 判定は ImGui 自身の WantCaptureMouse / WantTextInput(前のフレームの ImGui の更新で決まった値なので1フレーム遅れる。ユーザー了承)。
		// WantCaptureKeyboard は使わない(窓にフォーカスが付いただけで真になり続け、キーボードでメニューを動かせなくなるため)。
		if (ImGui::GetCurrentContext() != nullptr) {
			const ImGuiIO& io = ImGui::GetIO();
			InputBlock block;
			block.imguiMouse = io.WantCaptureMouse;
			block.imguiText = io.WantTextInput;
			if (block.imguiMouse || block.imguiText) {
				ApplyInputBlock(m, CollectInputPartsDebug(input, screen), screen, block);
			}
		}
#endif
		return m;
	}

	bool IsMenuButtonHeld(const CInputManager& input)
	{
		return input.IsKeyPressed(DIK_RETURN) || input.IsKeyPressed(DIK_NUMPADENTER) || input.IsKeyPressed(DIK_ESCAPE)
			|| input.IsXboxButtonPressed(XINPUT_GAMEPAD_A) || input.IsXboxButtonPressed(XINPUT_GAMEPAD_B)
			|| input.IsXboxButtonPressed(XINPUT_GAMEPAD_START)
			|| input.IsXboxButtonPressed(XINPUT_GAMEPAD_LEFT_SHOULDER) || input.IsXboxButtonPressed(XINPUT_GAMEPAD_RIGHT_SHOULDER)
			|| input.IsKeyPressed(DIK_Q) || input.IsKeyPressed(DIK_E) || input.IsKeyPressed(DIK_X) || input.IsXboxButtonPressed(XINPUT_GAMEPAD_X)
			|| input.IsMousePressed(CInputManager::MOUSE_LEFT);
	}

	namespace {
		bool g_rstickInjected = false;
		float g_rstickX = 0.0f, g_rstickY = 0.0f;
	}
	void SetInjectedRightStick(bool active, float x, float y)
	{
		g_rstickInjected = active;
		g_rstickX = active ? std::clamp(x, -1.0f, 1.0f) : 0.0f;
		g_rstickY = active ? std::clamp(y, -1.0f, 1.0f) : 0.0f;
	}
	bool RightStickInjected() { return g_rstickInjected; }
	void ReadRightStick(const CInputManager& input, float& x, float& y)
	{
		if (g_rstickInjected) {
			x = g_rstickX;
			y = g_rstickY;
			return;
		}
		x = input.GetXboxRightStickX();	// CXInput がデッドゾーン(XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE=8689)を除いて0〜1にした値。つながっていなければ0
		y = input.GetXboxRightStickY();
	}

} // namespace Menu