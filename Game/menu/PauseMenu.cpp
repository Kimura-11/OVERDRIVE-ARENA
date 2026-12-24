#include "PauseMenu.h"
#include "MenuInput.h"
#include "MenuView.h"
#include "SettingsPages.h"
#include "SettingsStore.h"
#include "../system/InputManager.h"
#include "../sound/SoundSystem.h"

// このファイルは日本語の文字列(画面に出すラベル)を持つので、Game.vcxproj で /execution-charset:utf-8 と PCH なしの設定を付けている
// (付けないと、ラベルがShift-JISでコンパイルされ、Hud2D(ImGui)で文字化けする)。

namespace Menu {

	namespace {
		const char* const kPageRoot = "root";
		const char* const kPageConfirm = "confirm";
	}

	void PauseMenu::Init(const Config& config)
	{
		m_config = config;

		const auto leave = [this]() {
			m_suppressCloseSound = true;
			if (m_config.leaveToSelect) {
				m_config.leaveToSelect();
			}
		};

		MenuPage root;
		root.id = kPageRoot;
		root.title = "ポーズ";
		root.heading = "PAUSED";
		root.guide = { { "A", "決定" }, { "B", "再開" } };
		{
			MenuItem resume;
			resume.kind = ItemKind::Button;
			resume.label = "ゲームに戻る";
			resume.onConfirm = [this]() { m_menu.Close(); };
			root.items.push_back(resume);

			MenuItem settings;
			settings.kind = ItemKind::Submenu;
			settings.label = "設定";
			settings.submenuPageId = kSettingsPageId;
			root.items.push_back(settings);

			MenuItem toSelect;
			// VS ボットは「試合をやめる」(確認あり)、トレーニングは「セレクトに戻る」(確認なし)。
			toSelect.label = m_config.confirmBeforeLeave ? "試合をやめる" : "セレクトに戻る";
			if (m_config.confirmBeforeLeave) {
				toSelect.kind = ItemKind::Submenu;
				toSelect.submenuPageId = kPageConfirm;
			} else {
				toSelect.kind = ItemKind::Button;
				toSelect.onConfirm = leave;
			}
			root.items.push_back(toSelect);
		}
		m_menu.AddPage(root);

		MenuPage confirm;
		confirm.id = kPageConfirm;
		confirm.title = "試合をやめますか？";
		confirm.message = "試合の進行は失われます。";
		confirm.defaultCursor = 0;	// 初期カーソルは「キャンセル」
		confirm.guide = { { "A", "決定" }, { "B", "戻る" } };	// Bは1つ戻る(確認を閉じる)
		{
			MenuItem cancel;
			cancel.kind = ItemKind::Button;
			cancel.label = "キャンセル";
			cancel.onConfirm = [this]() {
				m_menu.Pop();
				Sound::PlayUi(Sound::UiSound::Back);
			};
			confirm.items.push_back(cancel);

			MenuItem yes;
			yes.kind = ItemKind::Button;
			yes.label = "やめる";
			yes.onConfirm = leave;
			confirm.items.push_back(yes);
		}
		m_menu.AddPage(confirm);

		// 設定の枠(タブ)。セレクトと同じ定義。キャンセルでポーズのルートへ戻る。
		m_menu.AddPage(MakeSettingsPage());
		m_menu.AddPage(MakeSettingsResetPage());
	}

	void PauseMenu::Open()
	{
		if (m_menu.IsOpen()) {
			return;
		}
		if (m_menu.Open(kPageRoot)) {
			ResetPointerBaseline(CInputManager::GetInstance());
			Sound::PlayUi(Sound::UiSound::Select);
		}
	}

	void PauseMenu::Close()
	{
		m_menu.Close();
	}

	void PauseMenu::Update(const MenuInput* injected)
	{
		if (!m_menu.IsOpen()) {
			return;
		}
		MenuInput input;
		if (injected) {
			input = *injected;
			m_hoverGuide = -1;
			m_hoverTab = m_menu.Capturing() ? -1 : input.hoverTab;	// RPC の hover_tab=N(撮影用)
			m_hoverTabInjected = (input.hoverTab >= 0);	// 実際のマウスが動くまで、この表示を保つ(撮影のため。RPC を使わない限り効かない)
		} else {
			input = CollectMenuInput(CInputManager::GetInstance());
			if (const MenuPage* page = m_menu.CurrentPage()) {
				input.hoverIndex = HitTest(*page, input.pointer, Style::PauseBox, m_menu.Tab(), m_menu.Scroll());
					FillSettingsPointerInfo(input, *page, m_menu.Cursor(), m_menu.Tab(), m_menu.Scroll());
					input.hoverChoice = HitTestChoice(*page, input.pointer, Style::PauseBox, m_menu.Tab(), m_menu.Scroll());
				m_hoverGuide = m_menu.Capturing() ? -1 : HitTestGuide(*page, input.pointer, Style::PauseBox, m_menu.Tab());
				// 設定の枠のタブ: 乗っているタブ(表示用)と、クリックしたタブ(MenuSystem が切り替える)。割り当て待ちの間は無視する。
				if (m_hoverTabInjected && !input.pointerMoved && !m_menu.Capturing()) {
					input.hoverTab = m_hoverTab;	// RPC で注入した表示を保つ(クリックには使わない)
				} else {
					m_hoverTabInjected = false;
					m_hoverTab = m_menu.Capturing() ? -1 : HitTestTab(*page, input.pointer, Style::PauseBox, m_menu.Tab());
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

		m_suppressCloseSound = false;
		const MenuUpdateResult result = m_menu.Update(input);
		// 設定の値の遅延保存: 最後の変更から0.5秒たったら書く。ページを戻った・メニューを閉じたときは、すぐ書く。
		SettingsStore::Poll();
		if (result.popped || result.closed) {
			SettingsStore::Flush();
		}
		if ((result.moved || result.tabChanged || result.changed) && !result.bound) {
			Sound::PlayUi(Sound::UiSound::Select);
		}
		if (result.pushed) {
			Sound::PlayUi(Sound::UiSound::Confirm);
		}
		if (result.bound) {
			Sound::PlayUi(Sound::UiSound::Confirm);
		}
		if (result.captureCancelled) {
			Sound::PlayUi(Sound::UiSound::Back);
		}
		if (result.popped) {
			Sound::PlayUi(Sound::UiSound::Back);
		}
		if (result.closed && !m_suppressCloseSound) {
			// 「ゲームに戻る」を決定して閉じたら決定音、Esc/B/Start で閉じたら戻る音。
			Sound::PlayUi(result.confirmed ? Sound::UiSound::Confirm : Sound::UiSound::Back);
		}
	}

	void PauseMenu::Draw() const
	{
		if (const MenuPage* page = m_menu.CurrentPage()) {
			ViewOptions options;
			options.parentPage = m_menu.ParentPage();	// 設定の枠のとき、ポーズの箱を下に描く
			options.parentCursor = m_menu.ParentCursor();
			options.tab = m_menu.Tab();
			options.hoverGuide = m_menu.Capturing() ? -1 : m_hoverGuide;
			options.hoverTab = m_menu.Capturing() ? -1 : m_hoverTab;
				options.scroll = m_menu.Scroll();
				options.cell = m_menu.Cell();
				options.capturing = m_menu.Capturing();
				options.captureCell = m_menu.CaptureCell();
			Menu::Draw(page, m_menu.Cursor(), options);
		}
	}

	const char* PauseMenu::PageId() const
	{
		const MenuPage* page = m_menu.CurrentPage();
		return page ? page->id.c_str() : "none";
	}

} // namespace Menu
