#include "ScreenMenu.h"
#include "MenuInput.h"
#include "SettingsStore.h"
#include "../system/InputManager.h"
#include "../sound/SoundSystem.h"

namespace Menu {

	bool ScreenMenu::Open(const std::string& rootPageId)
	{
		const bool ok = m_menu.Open(rootPageId);
		if (ok) {
			ResetPointerBaseline(CInputManager::GetInstance());
			m_opened = true;
		}
		return ok;
	}

	MenuUpdateResult ScreenMenu::Update()
	{
		MenuUpdateResult result;
		if (!m_menu.IsOpen()) {
			return result;
		}

		MenuInput input;
		bool hitTest = true;
		if (m_injected) {
			input = *m_injected;
			m_injected.reset();
			hitTest = input.pointerHitTest;	// RPC の pointer=x,y は本物の入力と同じ当たり判定を通す(2026-12-16)
			if (!hitTest) {
				m_hoverGuide = -1;
				m_hoverTab = m_menu.Capturing() ? -1 : input.hoverTab;	// RPC の hover_tab=N(撮影用)
				m_hoverTabInjected = (input.hoverTab >= 0);	// 実際のマウスが動くまで、この表示を保つ(撮影のため。RPC を使わない限り効かない)
			}
		} else {
			input = CollectMenuInput(CInputManager::GetInstance(), true);
		}
		if (hitTest) {
			if (const MenuPage* page = m_menu.CurrentPage()) {
				input.hoverIndex = HitTest(*page, input.pointer, m_options.style, m_menu.Tab(), m_menu.Scroll());
					FillSettingsPointerInfo(input, *page, m_menu.Cursor(), m_menu.Tab(), m_menu.Scroll());
				input.hoverChoice = HitTestChoice(*page, input.pointer, m_options.style, m_menu.Tab(), m_menu.Scroll());
				m_hoverGuide = m_menu.Capturing() ? -1 : HitTestGuide(*page, input.pointer, m_options.style, m_menu.Tab());
				// 設定の枠のタブ: 乗っているタブ(表示用)と、クリックしたタブ(MenuSystem が切り替える)。割り当て待ちの間は無視する。
				if (m_hoverTabInjected && !input.pointerMoved && !m_menu.Capturing()) {
					input.hoverTab = m_hoverTab;	// RPC で注入した表示を保つ(クリックには使わない)
				} else {
					m_hoverTabInjected = false;
					m_hoverTab = m_menu.Capturing() ? -1 : HitTestTab(*page, input.pointer, m_options.style, m_menu.Tab());
					input.hoverTab = m_hoverTab;
					if (input.click && m_hoverTab >= 0) {
						input.clickTab = m_hoverTab;
					}
				}
				if (input.click && m_hoverGuide >= 0 && m_hoverGuide < static_cast<int>(page->guide.size())) {
					input.guideClickKey = page->guide[m_hoverGuide].key;	// ガイドのクリックは、そのボタンを押したのと同じ(MenuSystem が直す)
				}
			}
		}

		// 何も無い所で押し始めたドラッグ(段階3=D)。押し始めの場所で決まり、ドラッグの間はホバーの選択と決定を起こさない。
		if (m_dragging && (!m_emptyDragEnabled || (!input.mouseDown && !input.click) || m_menu.Capturing())) {
			m_dragging = false;	// 離した・無効になった
		}
		if (!m_dragging && m_emptyDragEnabled && input.click && !m_menu.Capturing() && input.pointer.x >= 0.0f && input.pointer.y >= 0.0f
			&& input.hoverIndex < 0 && input.hoverChoice < 0 && m_hoverGuide < 0 && input.hoverTab < 0 && input.clickTab < 0 && input.guideClickKey.empty()) {
			m_dragging = true;
			m_dragLast = input.pointer;
			m_dragStarts++;
		}
		if (m_dragging) {
			m_dragDelta += input.pointer - m_dragLast;
			m_dragLast = input.pointer;
			input.click = false;
			input.pointerMoved = false;
			input.hoverIndex = -1;
			input.hoverChoice = -1;
			input.hoverBarFrac = -1.0f;
			input.hoverArrow = 0;
			input.clickTab = -1;
			input.hoverTab = -1;
			input.guideClickKey.clear();
			m_hoverGuide = -1;
			m_hoverTab = -1;
		}

		m_skipConfirmSound = false;
		result = m_menu.Update(input);
		// 設定の値の遅延保存(PauseMenu と同じ)。
		SettingsStore::Poll();
		if (result.popped || result.closed) {
			SettingsStore::Flush();
		}

		// 「何かボタン」: 項目が決定・移動・戻るなどで反応しなかったときだけ(タイトルは項目が無い)。
		if (input.any && m_onAny && !result.confirmed && !result.moved && !result.popped) {
			m_onAny();
			return result;
		}

		// 項目の動作でシーンが切り替わっても、ここで鳴らす音は画面操作の音(Uiバス)なので影響しない。
		if ((result.moved || result.changed || result.tabChanged) && !result.bound) {	// (設定の Slider のリピートでも Select 音が鳴る)
			Sound::PlayUi(Sound::UiSound::Select);
		}
		if (result.popped) {
			Sound::PlayUi(Sound::UiSound::Back);
		}
		if (result.bound) {
			Sound::PlayUi(Sound::UiSound::Confirm);
		}
		if (result.captureCancelled) {
			Sound::PlayUi(Sound::UiSound::Back);
		}
		if (result.confirmed && !m_skipConfirmSound) {
			Sound::PlayUi(Sound::UiSound::Confirm);
		}
		return result;
	}

	void ScreenMenu::Draw() const
	{
		ViewOptions options = m_options;
		options.parentPage = m_menu.ParentPage();	// 設定の枠のとき、これを下に描く
		options.parentCursor = m_menu.ParentCursor();
		options.tab = m_menu.Tab();
		options.hoverGuide = m_menu.Capturing() ? -1 : m_hoverGuide;
		options.hoverTab = m_menu.Capturing() ? -1 : m_hoverTab;
		options.scroll = m_menu.Scroll();
		options.cell = m_menu.Cell();
		options.capturing = m_menu.Capturing();
		options.captureCell = m_menu.CaptureCell();
		Menu::Draw(m_menu.CurrentPage(), m_menu.Cursor(), options);
	}

	const char* ScreenMenu::PageId() const
	{
		const MenuPage* page = m_menu.CurrentPage();
		return page ? page->id.c_str() : "none";
	}

} // namespace Menu
