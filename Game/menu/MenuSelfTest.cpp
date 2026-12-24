#include "MenuSelfTest.h"
#include "MenuSystem.h"
#include "MenuView.h"
#include "SettingsPages.h"
#include "MenuInputFilter.h"
#include "../ui/UiTheme.h"
#include "../system/InputDevice.h"
#include <cmath>

namespace Menu {

	namespace {
		struct Tally {
			int pass = 0;
			int fail = 0;
			std::string failed;
			void Check(const char* name, bool ok) {
				if (ok) {
					++pass;
				} else {
					++fail;
					failed += " FAIL:";
					failed += name;
				}
			}
		};

		MenuInput In(bool up, bool down, bool left, bool right, bool confirm, bool cancel, bool close) {
			MenuInput m;
			m.up = up; m.down = down; m.left = left; m.right = right; m.confirm = confirm; m.cancel = cancel; m.close = close;
			return m;
		}
		MenuInput Up() { return In(true, false, false, false, false, false, false); }
		MenuInput Left() { return In(false, false, true, false, false, false, false); }
		MenuInput Right() { return In(false, false, false, true, false, false, false); }
		MenuInput Down() { return In(false, true, false, false, false, false, false); }
		MenuInput Confirm() { return In(false, false, false, false, true, false, false); }
		MenuInput Cancel() { return In(false, false, false, false, false, true, false); }
		MenuInput Close() { return In(false, false, false, false, false, false, true); }

		MenuItem MakeChoice(std::vector<std::string> choices, int* index, std::vector<bool> enabled) {
			MenuItem item;
			item.kind = ItemKind::Choice;
			item.label = "choice";
			item.choices = std::move(choices);
			item.getIndex = [index]() { return *index; };
			item.setIndex = [index](int i) { *index = i; };
			item.choiceEnabled = [enabled](int i) { return i >= 0 && i < static_cast<int>(enabled.size()) && enabled[i]; };
			return item;
		}
	}

	std::string RunSelfTest()
	{
		Tally t;

		// 1. Choice: 先頭だけ有効(1v1だけ選べる)。左右で動かない。
		{
			int idx = 0;
			MenuPage page;
			page.id = "p";
			page.items.push_back(MakeChoice({ "a", "b", "c" }, &idx, { true, false, false }));
			MenuSystem m;
			m.AddPage(page);
			m.Open("p");
			MenuUpdateResult r = m.Update(Right());
			t.Check("choice_only_first_right", idx == 0 && !r.changed);
			r = m.Update(Left());
			t.Check("choice_only_first_left", idx == 0 && !r.changed);
		}
		// 2. Choice: 真ん中だけ無効。飛ばして動く。端で止まる(回り込まない)。
		{
			int idx = 0;
			MenuPage page;
			page.id = "p";
			page.items.push_back(MakeChoice({ "a", "b", "c" }, &idx, { true, false, true }));
			MenuSystem m;
			m.AddPage(page);
			m.Open("p");
			MenuUpdateResult r = m.Update(Right());
			t.Check("choice_skip_disabled_right", idx == 2 && r.changed);
			r = m.Update(Right());
			t.Check("choice_no_wrap_right", idx == 2 && !r.changed);
			r = m.Update(Left());
			t.Check("choice_skip_disabled_left", idx == 0 && r.changed);
			r = m.Update(Left());
			t.Check("choice_no_wrap_left", idx == 0 && !r.changed);
		}
		// 3. Choice の項目自体が無効のとき、左右で動かない。
		{
			int idx = 0;
			bool on = false;
			MenuPage page;
			page.id = "p";
			MenuItem c = MakeChoice({ "a", "b" }, &idx, { true, true });
			c.enabled = [&on]() { return on; };
			page.items.push_back(c);
			MenuItem other;
			other.label = "other";
			page.items.push_back(other);
			MenuSystem m;
			m.AddPage(page);
			m.Open("p");
			t.Check("disabled_choice_cursor_skipped", m.Cursor() == 1);
			m.Update(Right());
			t.Check("disabled_choice_not_changed", idx == 0);
		}
		// 4. 無効な項目: 下でカーソルが飛ばし、決定しても動作が呼ばれない。
		{
			int calls = 0;
			MenuPage page;
			page.id = "p";
			MenuItem a; a.label = "a"; a.onConfirm = [&calls]() { calls += 1; };
			MenuItem b; b.label = "b"; b.enabled = []() { return false; }; b.onConfirm = [&calls]() { calls += 100; };
			MenuItem c; c.label = "c"; c.onConfirm = [&calls]() { calls += 10; };
			page.items = { a, b, c };
			MenuSystem m;
			m.AddPage(page);
			m.Open("p");
			m.Update(Down());
			t.Check("down_skips_disabled", m.Cursor() == 2);
			m.Update(Confirm());
			t.Check("confirm_runs_enabled_only", calls == 10);
		}
		// 5. persistentRoot: キャンセル・閉じるでも閉じない。積んだページは1つ戻る。
		{
			MenuPage root;
			root.id = "root";
			root.persistentRoot = true;
			MenuItem sub; sub.kind = ItemKind::Submenu; sub.label = "sub"; sub.submenuPageId = "sub";
			root.items.push_back(sub);
			MenuPage subPage;
			subPage.id = "sub";
			MenuItem leaf; leaf.label = "leaf";
			subPage.items.push_back(leaf);
			MenuSystem m;
			m.AddPage(root);
			m.AddPage(subPage);
			m.Open("root");
			MenuUpdateResult r = m.Update(Cancel());
			t.Check("persistent_cancel_keeps_open", m.IsOpen() && r.cancelledAtRoot && !r.closed);
			r = m.Update(Close());
			t.Check("persistent_close_ignored", m.IsOpen() && !r.closed);
			m.Update(Confirm());
			t.Check("persistent_submenu_pushed", m.Depth() == 2);
			r = m.Update(Cancel());
			t.Check("persistent_pop_to_root", m.IsOpen() && m.Depth() == 1 && r.popped && !r.cancelledAtRoot);
		}
		// 6. 既存の挙動: persistentRoot でないページは、ルートのキャンセルで閉じる。
		{
			MenuPage root;
			root.id = "root";
			MenuItem a; a.label = "a";
			root.items.push_back(a);
			MenuSystem m;
			m.AddPage(root);
			m.Open("root");
			const MenuUpdateResult r = m.Update(Cancel());
			t.Check("normal_cancel_closes", !m.IsOpen() && r.closed && !r.cancelledAtRoot);
		}

		// 7. 右クリック・サイドボタンは B(キャンセル)と同じ結果になる(閉じる / persistentRoot では閉じない / 積んだページは1つ戻る)。
		{
			for (int kind = 0; kind < 2; ++kind) {
				MenuInput click;
				if (kind == 0) click.rightClick = true; else click.sideClick = true;
				const char* tag = (kind == 0) ? "rclick" : "xbutton";
				// 閉じるページ
				MenuPage root;
				root.id = "root";
				MenuItem a; a.label = "a";
				root.items.push_back(a);
				MenuSystem m;
				m.AddPage(root);
				m.Open("root");
				MenuUpdateResult r = m.Update(click);
				t.Check((std::string(tag) + "_closes_like_cancel").c_str(), !m.IsOpen() && r.closed && !r.cancelledAtRoot);
				// persistentRoot + 積んだページ
				MenuPage proot;
				proot.id = "proot";
				proot.persistentRoot = true;
				MenuItem sub; sub.kind = ItemKind::Submenu; sub.label = "sub"; sub.submenuPageId = "sub";
				proot.items.push_back(sub);
				MenuPage subPage;
				subPage.id = "sub";
				MenuItem leaf; leaf.label = "leaf";
				subPage.items.push_back(leaf);
				MenuSystem m2;
				m2.AddPage(proot);
				m2.AddPage(subPage);
				m2.Open("proot");
				r = m2.Update(click);
				t.Check((std::string(tag) + "_persistent_root_stays").c_str(), m2.IsOpen() && r.cancelledAtRoot && !r.closed);
				m2.Update(Confirm());
				r = m2.Update(click);
				t.Check((std::string(tag) + "_pops_like_cancel").c_str(), m2.IsOpen() && m2.Depth() == 1 && r.popped);
			}
		}
		// 8. ボタンガイドのクリック: A=選択中の項目を決定(灰色は動かない)、B=キャンセル、LB/RB=タブ。ページに出ていないボタンは何も起こさない。
		{
			int calls = 0;
			MenuPage page;
			page.id = "g";
			page.guide = { { "A", "a" }, { "B", "b" } };
			MenuItem a; a.label = "a"; a.onConfirm = [&calls]() { calls += 1; };
			MenuItem b; b.label = "b"; b.enabled = []() { return false; }; b.onConfirm = [&calls]() { calls += 100; };
			page.items = { a, b };
			MenuSystem m;
			m.AddPage(page);
			m.Open("g");
			MenuInput clickA; clickA.guideClickKey = "A";
			m.Update(clickA);
			t.Check("guide_A_confirms_cursor_item", calls == 1);
			MenuInput clickLb; clickLb.guideClickKey = "LB";
			MenuUpdateResult r = m.Update(clickLb);
			t.Check("guide_not_on_page_is_ignored", !r.tabChanged && m.IsOpen() && calls == 1);
			MenuInput clickB; clickB.guideClickKey = "B";
			r = m.Update(clickB);
			t.Check("guide_B_cancels", !m.IsOpen() && r.closed);

			// 設定の枠: LB=前のタブ、RB=次のタブ(端で回る)。B で閉じる。ガイドに無い"A"は効かない(項目が無いので何も起きない)
			MenuSystem s;
			s.AddPage(MakeSettingsPage());
			s.Open(kSettingsPageId);
			MenuInput clickRb; clickRb.guideClickKey = "RB";
			r = s.Update(clickRb);
			t.Check("guide_RB_next_tab", r.tabChanged && s.Tab() == 1);
			r = s.Update(clickLb);
			t.Check("guide_LB_prev_tab", r.tabChanged && s.Tab() == 0);
			r = s.Update(clickLb);
			t.Check("guide_LB_wraps", r.tabChanged && s.Tab() == 4);	// wraps to the last tab (5 tabs since the assist tab, 2026-12-05; was 3 with 4 tabs)
		}
		// 8b. 設定の枠のタブ(2026-12-05。アシストのタブで5つ): タブの幅はタブの数から決まり(最大 kSettingsTabWidth)、全部が箱の左右の余白の内側に入る。
		//     アシストのタブ(4)は Toggle の行だけ。4つまでのタブなら幅は今までと同じ300。
		{
			namespace T = Ui::Theme;
			const MenuPage settings = MakeSettingsPage();
			const ViewLayout lay = ComputeLayout(settings, Style::SettingsBox);
			const float innerLeft = lay.panelMin.x + T::kSettingsPad - 0.01f;
			const float innerRight = lay.panelMax.x - T::kSettingsPad + 0.01f;
			bool inside = lay.tabRects.size() == 5;
			bool sameWidth = true;
			for (size_t i = 0; i < lay.tabRects.size(); ++i) {
				inside = inside && lay.tabRects[i].first.x >= innerLeft && lay.tabRects[i].second.x <= innerRight;
				const float w = lay.tabRects[i].second.x - lay.tabRects[i].first.x;
				sameWidth = sameWidth && std::fabs(w - (lay.tabRects[0].second.x - lay.tabRects[0].first.x)) < 0.01f && w <= T::kSettingsTabWidth + 0.01f;
			}
			t.Check("settings_5_tabs_inside_box", inside && sameWidth);
			MenuPage four = settings;
			four.tabs.resize(4);
			const ViewLayout l4 = ComputeLayout(four, Style::SettingsBox);
			t.Check("settings_4_tabs_keep_width_300", l4.tabRects.size() == 4 && std::fabs((l4.tabRects[0].second.x - l4.tabRects[0].first.x) - T::kSettingsTabWidth) < 0.01f);
			const std::vector<MenuItem>& assistRows = settings.ItemsAt(4);
			bool toggles = !assistRows.empty();
			for (const MenuItem& item : assistRows) {
				toggles = toggles && item.kind == ItemKind::Toggle && item.choices.size() == 2 && item.getBool && item.setBool && !item.description.empty();
			}
			t.Check("settings_assist_tab_toggle_rows", toggles);
		}
		// 9. ボタンガイドの当たり判定: 描画と同じ配置の矩形。設定の枠は LB・RB・B の3つ、セレクトのルート相当(ScreenList・A だけ)は1つ、CenterList は無い。
		{
			const MenuPage settings = MakeSettingsPage();
			const ViewLayout ls = ComputeLayout(settings, Style::SettingsBox);
			t.Check("guide_rects_settings_5", ls.guideRects.size() == 5);	// A 調整・X 初期値に戻す・B 戻る・LB・RB(5aで3→5)
			bool hitsOk = ls.guideRects.size() == 5;
			for (size_t i = 0; hitsOk && i < ls.guideRects.size(); ++i) {
				const Vector2 c((ls.guideRects[i].min.x + ls.guideRects[i].max.x) * 0.5f, (ls.guideRects[i].min.y + ls.guideRects[i].max.y) * 0.5f);
				hitsOk = (HitTestGuide(settings, c, Style::SettingsBox) == static_cast<int>(i));
			}
			t.Check("guide_hit_centres_settings", hitsOk);
			t.Check("guide_hit_outside_none", HitTestGuide(settings, Vector2(5.0f, 5.0f), Style::SettingsBox) == -1);
			MenuPage select;
			select.id = "sel";
			select.guide = { { "A", "a" } };
			MenuItem a; a.label = "a";
			select.items.push_back(a);
			t.Check("guide_rects_screenlist_1", ComputeLayout(select, Style::ScreenList).guideRects.size() == 1);
			t.Check("guide_rects_centerlist_none", ComputeLayout(select, Style::CenterList).guideRects.empty());
		}
		// 9b. ボタンガイドの表記(2026-12-15、観戦カメラの作り直しの段階4): 描く名前は直前に入力した機械で替わるが、クリックで起きる操作
		//     (GuideEntry::key)は替わらない。両方の表記で、設定の枠の5つの丸の中心を当てると同じ番号の丸=同じ操作になり、
		//     キーボードの表記では「Enter」「Esc」の長丸のぶん丸の幅が広がる(当たり判定も描いた名前で計る)。
		{
			const int savedOverride = InputDevice::Override();
			const MenuPage settings = MakeSettingsPage();
			static const char* const kActions[] = { "A", "X", "B", "LB", "RB" };
			bool labelsOk = true;
			labelsOk = labelsOk && std::string(GuideKeyLabel("A", 0)) == "Enter" && std::string(GuideKeyLabel("B", 0)) == "Esc";
			labelsOk = labelsOk && std::string(GuideKeyLabel("X", 0)) == "X" && std::string(GuideKeyLabel("LB", 0)) == "Q" && std::string(GuideKeyLabel("RB", 0)) == "E";
			labelsOk = labelsOk && std::string(GuideKeyLabel("Esc", 0)) == "Esc" && std::string(GuideKeyLabel("Esc", 1)) == "START";
			labelsOk = labelsOk && std::string(GuideKeyLabel("A", 1)) == "A" && std::string(GuideKeyLabel("B", 1)) == "B" && std::string(GuideKeyLabel("LB", 1)) == "LB";
			t.Check("guide_labels_keyboard_and_pad", labelsOk);
			float firstWidth[2] = {};
			for (int dev = 0; dev < 2; ++dev) {
				InputDevice::SetOverride(dev);
				const ViewLayout ls = ComputeLayout(settings, Style::SettingsBox);
				bool ok = ls.guideRects.size() == 5 && settings.guide.size() == 5;
				for (size_t i = 0; ok && i < ls.guideRects.size(); ++i) {
					const Vector2 c((ls.guideRects[i].min.x + ls.guideRects[i].max.x) * 0.5f, (ls.guideRects[i].min.y + ls.guideRects[i].max.y) * 0.5f);
					const int hit = HitTestGuide(settings, c, Style::SettingsBox);
					ok = (hit == static_cast<int>(i)) && settings.guide[hit].key == kActions[i];
				}
				if (!ls.guideRects.empty()) firstWidth[dev] = ls.guideRects[0].max.x - ls.guideRects[0].min.x;
				t.Check(dev == 0 ? "guide_hit_same_action_keyboard" : "guide_hit_same_action_pad", ok);
			}
			t.Check("guide_keyboard_enter_is_wider", firstWidth[0] > firstWidth[1] + 10.0f);
			// クリックで起きる操作は表記に依らない(MenuSystem は GuideEntry::key で決める)。キーボードの表記でも guideClickKey="A" が決定。
			{
				InputDevice::SetOverride(0);
				MenuSystem m;
				MenuPage page;
				page.id = "root";
				page.guide = { { "A", "a" }, { "B", "b" } };
				int calls = 0;
				MenuItem it; it.label = "x"; it.onConfirm = [&calls]() { ++calls; };
				page.items.push_back(it);
				m.AddPage(page);
				m.Open("root");
				MenuInput clickA; clickA.guideClickKey = "A";
				m.Update(clickA);
				t.Check("guide_click_action_not_label_keyboard", calls == 1);
			}
			InputDevice::SetOverride(savedOverride);
		}
		// 9c. 左右で横の項目へカーソルを移す(MenuItem::leftTo / rightTo。2026-12-15、VS ボット設定のモードの行 ⇔ 試合開始)。
		//     Choice の左右は今までどおり値を動かし、leftTo / rightTo の無い Button の左右は何もしない。無効な行へは移らない。
		{
			int choice = 0;
			bool disabledTarget = false;
			MenuPage page;
			page.id = "side";
			MenuItem c; c.kind = ItemKind::Choice; c.label = "c"; c.choices = { "a", "b", "c" };
			c.getIndex = [&choice]() { return choice; }; c.setIndex = [&choice](int i) { choice = i; };
			MenuItem a; a.label = "a"; a.rightTo = []() { return 3; };
			MenuItem b; b.label = "b"; b.rightTo = [&disabledTarget]() { return disabledTarget ? 4 : 3; };
			MenuItem s; s.label = "s"; s.leftTo = []() { return 2; };
			MenuItem off; off.label = "off"; off.enabled = []() { return false; };
			page.items = { c, a, b, s, off };
			MenuSystem m;
			m.AddPage(page);
			m.Open("side");
			MenuInput right; right.right = true;
			MenuInput left; left.left = true;
			MenuInput down; down.down = true;
			MenuUpdateResult r = m.Update(right);
			t.Check("side_choice_right_still_steps", choice == 1 && m.Cursor() == 0 && r.changed && !r.moved);
			m.Update(down);	// cursor 1 (a)
			r = m.Update(right);
			const bool toStart = (m.Cursor() == 3) && r.moved;
			r = m.Update(left);
			t.Check("side_right_moves_and_left_returns", toStart && m.Cursor() == 2 && r.moved);
			r = m.Update(right);	// b -> 3
			MenuUpdateResult r2 = m.Update(right);	// s has no rightTo: nothing
			disabledTarget = true;
			m.Update(left);		// s -> 2 (b)
			MenuUpdateResult r3 = m.Update(right);	// b -> 4 is disabled: stays on b
			t.Check("side_no_target_or_disabled_does_nothing", m.Cursor() == 2 && !r2.moved && !r2.changed && !r3.moved);
		}
		// 9d. 左スティック(MenuStick。2026-12-16): 倒した瞬間だけ1回、離したと見なす値との差でがたつかない、斜めは大きい方の向き、開いたときは動かない。
		{
			MenuStick s;
			s.Update(0.45f, 0.0f);
			const bool belowPress = (s.triggered == MenuStick::None && s.dir == MenuStick::None);
			s.Update(0.55f, 0.0f);
			const bool pressed = (s.triggered == MenuStick::Right && s.dir == MenuStick::Right);
			s.Update(0.9f, 0.0f);
			const bool heldNoRetrigger = (s.triggered == MenuStick::None && s.dir == MenuStick::Right);
			t.Check("stick_threshold_once", belowPress && pressed && heldNoRetrigger);
			// 0.5 と 0.3 の間で揺れても、もう一度押したことにならない。0.3 を切ってから 0.5 を越えると、もう一度。
			s.Update(0.35f, 0.0f); const bool a = (s.triggered == MenuStick::None && s.dir == MenuStick::Right);
			s.Update(0.52f, 0.0f); const bool b = (s.triggered == MenuStick::None);
			s.Update(0.25f, 0.0f); const bool c = (s.dir == MenuStick::None);
			s.Update(0.52f, 0.0f); const bool d = (s.triggered == MenuStick::Right);
			t.Check("stick_hysteresis", a && b && c && d);
			// 斜め: 大きい方の向きだけ。保っている向きは、もう一方が 0.15 以上大きくなるまで替えない。
			MenuStick g;
			g.Update(0.5f, 0.7f); const bool up = (g.triggered == MenuStick::Up);
			g.Update(0.75f, 0.7f); const bool keepUp = (g.dir == MenuStick::Up && g.triggered == MenuStick::None);
			g.Update(0.9f, 0.7f); const bool switched = (g.dir == MenuStick::Right && g.triggered == MenuStick::Right);
			MenuStick dn; dn.Update(-0.2f, -0.8f);
			MenuStick lf; lf.Update(-0.8f, 0.3f);
			t.Check("stick_diagonal_dominant_axis", up && keepUp && switched && dn.triggered == MenuStick::Down && lf.triggered == MenuStick::Left);
			// 開いたとき(Reset)に倒していた向きは、倒した瞬間に数えない(十字キーを押したまま開いたのと同じ)。離してから倒し直すと数える。
			MenuStick r;
			r.Reset(0.0f, -0.9f); r.Update(0.0f, -0.9f);
			const bool noTriggerOnOpen = (r.triggered == MenuStick::None && r.dir == MenuStick::Down);
			r.Update(0.0f, 0.0f); r.Update(0.0f, -0.9f);
			t.Check("stick_reset_on_open", noTriggerOnOpen && r.triggered == MenuStick::Down);
		}
		// 10. 設定の枠を開いているとき、下に透けて見える親画面のガイドの位置は、一番上のページ(設定)のガイドの当たり判定に入らない。
		{
			const MenuPage settings = MakeSettingsPage();
			MenuPage parentScreen;		// セレクトのルート相当(ScreenList。ガイドはAだけ)
			parentScreen.id = "parent_screen";
			parentScreen.guide = { { "A", "a" } };
			MenuPage parentPause;		// ポーズ相当(PauseBox。ガイドはAとB)
			parentPause.id = "parent_pause";
			parentPause.guide = { { "A", "a" }, { "B", "b" } };
			bool noneHit = true;
			for (int k = 0; k < 2; ++k) {
				const MenuPage& parent = (k == 0) ? parentScreen : parentPause;
				const Style ps = (k == 0) ? Style::ScreenList : Style::PauseBox;
				const ViewLayout pl = ComputeLayout(parent, ps);
				for (const ViewLayout::Rect& r : pl.guideRects) {
					const Vector2 c((r.min.x + r.max.x) * 0.5f, (r.min.y + r.max.y) * 0.5f);
					if (HitTestGuide(settings, c, Style::SettingsBox) != -1) {
						noneHit = false;
					}
				}
			}
			t.Check("parent_guide_position_not_hit_by_settings", noneHit);
		}
		// 11. Slider / Toggle / Choice の操作・リピート・ドラッグ(段階5a)。
		{
			auto Near = [](float a, float b) { return std::fabs(a - b) < 1e-4f; };
			float v = 0.0f;
			bool flag = false;
			int idx = 0;
			MenuPage page;
			page.id = "sl";
			MenuItem s;
			s.kind = ItemKind::Slider; s.label = "s"; s.minValue = 0.0f; s.maxValue = 1.0f; s.step = 0.1f;
			s.getFloat = [&v]() { return v; };
			s.setFloat = [&v](float x) { v = x; };
			page.items.push_back(s);
			MenuItem tg;
			tg.kind = ItemKind::Toggle; tg.label = "t";
			tg.getBool = [&flag]() { return flag; };
			tg.setBool = [&flag](bool b) { flag = b; };
			page.items.push_back(tg);
			page.items.push_back(MakeChoice({ "a", "b", "c" }, &idx, { true, true, true }));
			MenuSystem m;
			m.AddPage(page);
			m.Open("sl");

			MenuUpdateResult r = m.Update(Right());
			t.Check("slider_right_step", Near(v, 0.1f) && r.changed);
			r = m.Update(Left());
			r = m.Update(Left());
			t.Check("slider_clamp_min", Near(v, 0.0f) && !r.changed);
			v = 0.95f;
			m.Update(Right());
			t.Check("slider_clamp_max", Near(v, 1.0f));
			r = m.Update(Right());
			t.Check("slider_no_change_at_max", Near(v, 1.0f) && !r.changed);
			v = 0.33f;
			m.Update(Right());
			const bool offUp = Near(v, 0.4f);
			v = 0.33f;
			m.Update(Left());
			t.Check("slider_off_grid_neighbour", offUp && Near(v, 0.3f));
			v = 0.5f;
			m.Update(Confirm());
			t.Check("slider_confirm_does_nothing", Near(v, 0.5f));

			// リピート: 押した更新で1段、0.4秒を越える更新でもう1段(dt 0.11 なら4更新目)。
			v = 0.0f;
			MenuInput press = Right();
			press.rightHeld = true; press.dt = 0.016f;
			m.Update(press);
			MenuInput hold;
			hold.rightHeld = true; hold.dt = 0.11f;
			m.Update(hold); m.Update(hold); m.Update(hold);
			const bool beforeStart = Near(v, 0.1f);
			m.Update(hold);
			t.Check("slider_repeat_waits_then_steps", beforeStart && Near(v, 0.2f));
			MenuInput release; release.dt = 0.11f;
			m.Update(release);
			const float afterRelease = v;
			m.Update(release);
			t.Check("slider_repeat_stops_on_release", Near(v, afterRelease));

			// ドラッグ: バー上のクリックで値が入り、押している間は追従、離すと止まる。
			v = 0.0f;
			MenuInput clk;
			clk.click = true; clk.mouseDown = true; clk.pointerMoved = true; clk.hoverIndex = 0; clk.hoverBarFrac = 0.5f; clk.cursorBarFrac = 0.5f;
			m.Update(clk);
			t.Check("slider_click_sets_value", Near(v, 0.5f));
			MenuInput drag;
			drag.mouseDown = true; drag.cursorBarFrac = 1.0f;
			m.Update(drag);
			t.Check("slider_drag_follows", Near(v, 1.0f));
			drag.cursorBarFrac = 0.0f;
			m.Update(drag);
			const bool toMin = Near(v, 0.0f);
			MenuInput up; up.mouseDown = false; up.cursorBarFrac = 1.0f;
			m.Update(up);
			t.Check("slider_drag_stops_on_release", toMin && Near(v, 0.0f));

			// Toggle: 決定と左右で反転。Choice: 左右で動く。
			m.Update(Down());
			m.Update(Confirm());
			t.Check("toggle_confirm_flips", flag);
			m.Update(Left());
			t.Check("toggle_left_toggles", !flag);
			m.Update(Down());
			m.Update(Right());
			t.Check("choice_right_steps", idx == 1);
		}
		// 12. 「このタブを初期値に戻す」: X で確認ページが積まれ(初期カーソル=キャンセル)、キャンセルで何もせず戻り、「戻す」で動作が呼ばれて戻る。
		{
			int resetTab = -1;
			int resets = 0;
			MenuPage page;
			page.id = "rp";
			page.resetPageId = "rc";
			page.onReset = [&resetTab](int tab) { resetTab = tab; };
			MenuItem a; a.label = "a";
			page.items.push_back(a);
			MenuPage confirm;
			confirm.id = "rc";
			confirm.message = "m";
			confirm.defaultCursor = 0;
			MenuItem cancel; cancel.label = "c"; cancel.popAfterConfirm = true;
			MenuItem go; go.label = "g"; go.popAfterConfirm = true; go.onConfirm = [&resets]() { ++resets; };
			confirm.items = { cancel, go };
			MenuSystem m;
			m.AddPage(page);
			m.AddPage(confirm);
			m.Open("rp");
			MenuInput x; x.reset = true;
			m.Update(x);
			t.Check("reset_pushes_confirm_page", m.Depth() == 2 && m.CurrentPage() && m.CurrentPage()->id == "rc" && m.Cursor() == 0 && resetTab == 0);
			m.Update(Cancel());
			t.Check("reset_cancel_by_B", m.Depth() == 1 && resets == 0);
			m.Update(x);
			m.Update(Confirm());
			t.Check("reset_cancel_item_does_nothing", m.Depth() == 1 && resets == 0);
			m.Update(x);
			m.Update(Down());
			m.Update(Confirm());
			t.Check("reset_confirm_runs_and_pops", m.Depth() == 1 && resets == 1);
		}
		// 13. 割り当て行(Binding): セルの左右移動・灰色セル・割り当て待ち・スクロール・候補にできないキー。
		{
			int assigned = -1;
			int lastCell = -1;
			MenuPage page;
			page.id = "bp";
			page.tabs = { "t" };
			page.bindingVisibleRows = 3;
			page.captureGuide = { { "Esc", "x" } };
			std::vector<MenuItem> rows;
			for (int i = 0; i < 6; ++i) {
				MenuItem b;
				b.kind = ItemKind::Binding;
				b.label = "r";
				b.cellEnabled = [i](int cell) { return !(i == 1 && cell == 1); };	// 行1のセル1は灰色
				b.cellAssign = [&assigned, &lastCell](int cell, int code) {
					if (code == 99) return false;	// 候補にできない
					assigned = code; lastCell = cell; return true;
				};
				rows.push_back(b);
			}
			page.tabItems = { rows };
			MenuSystem m;
			m.AddPage(page);
			m.Open("bp");
			t.Check("bind_start_cell0", m.Cell() == 0 && !m.Capturing());
			m.Update(Right());
			t.Check("bind_right_to_cell1", m.Cell() == 1);
			m.Update(Right());
			t.Check("bind_right_no_wrap", m.Cell() == 1);
			m.Update(Down());
			t.Check("bind_gray_cell_rounds_to_enabled", m.Cursor() == 1 && m.Cell() == 0);
			m.Update(Down());
			t.Check("bind_cell_wish_returns", m.Cursor() == 2 && m.Cell() == 1);
			m.Update(Up()); m.Update(Up()); m.Update(Left());	// row 0, keyboard cell
			// 割り当て待ちに入る。入った押下そのものは候補にならない。
			MenuInput enter = Confirm();
			enter.bindKey = 30;
			MenuUpdateResult r = m.Update(enter);
			t.Check("bind_confirm_enters_capture", m.Capturing() && r.captureStarted && assigned == -1);
			MenuInput other = Down(); other.tabNext = true; other.cancel = true; other.confirm = true; other.reset = true;	// close (Start) is a cancel of the capture, so it is not here
			m.Update(other);
			t.Check("bind_capture_discards_other_input", m.Capturing() && m.Cursor() == 0 && m.Depth() == 1 && m.IsOpen());
			MenuInput bad; bad.bindKey = 99;
			m.Update(bad);
			t.Check("bind_excluded_candidate_stays_waiting", m.Capturing() && assigned == -1);
			MenuInput good; good.bindKey = 30;
			r = m.Update(good);
			t.Check("bind_assign_ends_capture", !m.Capturing() && r.bound && assigned == 30 && lastCell == 0);
			m.Update(Confirm());
			MenuInput esc; esc.bindEscape = true;
			r = m.Update(esc);
			t.Check("bind_escape_cancels_only_capture", !m.Capturing() && r.captureCancelled && m.IsOpen() && assigned == 30);
			// スクロール(3行見える)。下へ4回でカーソル4、先頭は2。
			for (int i = 0; i < 4; ++i) m.Update(Down());
			t.Check("bind_scroll_follows_cursor", m.Cursor() == 4 && m.Scroll() == 2);
			for (int i = 0; i < 4; ++i) m.Update(Up());
			t.Check("bind_scroll_returns", m.Cursor() == 0 && m.Scroll() == 0);
			// 画面の枠: 割り当て行のタブは広い左の枠・見える行数が決まる。
			const ViewLayout lay = ComputeLayout(page, Style::SettingsBox, 0, 0);
			t.Check("bind_layout_visible_rows", lay.bindingTab && lay.visibleCount == 3 && lay.totalRows == 6);
		}
		// 12. ゴール爆発の種類を選ぶ画面の配置(KindList。2026-11-26): 11行が下のガイド帯(984)より上に収まり、各行の中心の当たり判定がその行、
		//     ガイドは A・B の2つ。セレクト(ScreenList)の5行も、ガイド帯より上に収まる(ボタンを110・間隔14に縮めた)。
		{
			MenuPage kinds;
			kinds.id = "kinds";
			kinds.guide = { { "A", "a" }, { "B", "b" } };
			for (int i = 0; i < 11; ++i) { MenuItem it; it.label = "k"; kinds.items.push_back(it); }
			const ViewLayout lk = ComputeLayout(kinds, Style::KindList);
			t.Check("kindlist_11_rows_above_guide_band", lk.ItemMax(10).y <= 984.0f && lk.ItemMin(0).y > lk.headingCenterY);
			bool hits = true;
			for (int i = 0; hits && i < 11; ++i) {
				const Vector2 c((lk.ItemMin(i).x + lk.ItemMax(i).x) * 0.5f, (lk.ItemMin(i).y + lk.ItemMax(i).y) * 0.5f);
				hits = (HitTest(kinds, c, Style::KindList) == i);
			}
			t.Check("kindlist_hit_centres", hits);
			t.Check("kindlist_guide_rects_2", lk.guideRects.size() == 2);
			MenuPage select5;
			select5.id = "sel5";
			for (int i = 0; i < 5; ++i) { MenuItem it; it.label = "s"; select5.items.push_back(it); }
			const ViewLayout l5 = ComputeLayout(select5, Style::ScreenList);
			t.Check("select_5_rows_above_guide_band", l5.ItemMax(4).y <= 984.0f);
		}
		// 13. ImGui の分を外す(MenuInputFilter。2026-12-14): マウスを使っている間はマウスの分、文字の入力中はキーボードの分だけを外し、
		//     コントローラーの分は残す。何も外さないときは変えない。
		{
			auto full = []() {
				MenuInput m;
				m.up = m.down = m.left = m.right = true;
				m.confirm = m.cancel = m.close = true;
				m.tabPrev = m.tabNext = m.reset = m.leftHeld = m.rightHeld = true;
				m.bindKey = 30; m.bindPad = 0x1000; m.bindEscape = true;
				m.pointer = Vector2(500.0f, 400.0f); m.pointerMoved = true;
				m.click = m.rightClick = m.sideClick = m.mouseDown = true;
				m.any = true; m.dt = 0.016f;
				return m;
			};
			auto same = [](const MenuInput& a, const MenuInput& b) {
				return a.up == b.up && a.down == b.down && a.left == b.left && a.right == b.right && a.confirm == b.confirm
					&& a.cancel == b.cancel && a.close == b.close && a.tabPrev == b.tabPrev && a.tabNext == b.tabNext && a.reset == b.reset
					&& a.leftHeld == b.leftHeld && a.rightHeld == b.rightHeld && a.bindKey == b.bindKey && a.bindPad == b.bindPad
					&& a.bindEscape == b.bindEscape && a.pointer == b.pointer && a.pointerMoved == b.pointerMoved && a.click == b.click
					&& a.rightClick == b.rightClick && a.sideClick == b.sideClick && a.mouseDown == b.mouseDown && a.any == b.any && a.dt == b.dt;
			};
			InputParts keyOnly;	// 入力はキーボードとマウスから来た(コントローラーの分は無い)
			keyOnly.anyKeyboard = true;
			keyOnly.anyMouse = true;

			MenuInput m0 = full();
			ApplyInputBlock(m0, keyOnly, true, InputBlock{});
			t.Check("filter_no_block_unchanged", same(m0, full()));

			InputBlock mouse; mouse.imguiMouse = true;
			MenuInput m1 = full();
			ApplyInputBlock(m1, keyOnly, true, mouse);
			t.Check("filter_mouse_clears_mouse", !m1.click && !m1.rightClick && !m1.sideClick && !m1.mouseDown && !m1.pointerMoved
				&& m1.pointer.x < 0.0f && m1.pointer.y < 0.0f);
			t.Check("filter_mouse_keeps_keyboard", m1.up && m1.confirm && m1.cancel && m1.tabPrev && m1.reset && m1.bindKey == 30 && m1.bindEscape && m1.dt == 0.016f);
			t.Check("filter_mouse_any_keeps_keyboard", m1.any);
			InputParts mouseOnly; mouseOnly.anyMouse = true;
			MenuInput m2 = full();
			ApplyInputBlock(m2, mouseOnly, true, mouse);
			t.Check("filter_mouse_any_drops_mouse", !m2.any);

			InputBlock text; text.imguiText = true;
			MenuInput m3 = full();
			ApplyInputBlock(m3, mouseOnly, true, text);
			t.Check("filter_text_clears_keyboard", !m3.up && !m3.down && !m3.left && !m3.right && !m3.confirm && !m3.cancel && !m3.tabPrev
				&& !m3.tabNext && !m3.reset && !m3.leftHeld && !m3.rightHeld && m3.bindKey == -1 && !m3.bindEscape);
			t.Check("filter_text_keeps_mouse_and_pad", m3.click && m3.rightClick && m3.mouseDown && m3.pointerMoved && m3.close && m3.bindPad == 0x1000);
			t.Check("filter_text_any_keeps_mouse", m3.any);
			InputParts kbOnly; kbOnly.anyKeyboard = true;
			MenuInput m4 = full();
			ApplyInputBlock(m4, kbOnly, true, text);
			t.Check("filter_text_any_drops_keyboard", !m4.any);

			InputParts pad;	// コントローラーの分は、どちらを外しても残る
			pad.padUp = pad.padConfirm = pad.padCancel = pad.padTabNext = pad.padRightHeld = true;
			pad.anyPad = true;
			InputBlock both; both.imguiMouse = true; both.imguiText = true;
			MenuInput m5 = full();
			ApplyInputBlock(m5, pad, true, both);
			t.Check("filter_pad_survives", m5.up && !m5.down && m5.confirm && m5.cancel && !m5.tabPrev && m5.tabNext && m5.rightHeld && !m5.leftHeld
				&& m5.any && !m5.click);

			MenuInput m6 = full();
			m6.any = false;
			ApplyInputBlock(m6, kbOnly, false, mouse);	// screen=false(ポーズ)は「何かボタン」を集めない
			t.Check("filter_pause_any_untouched", !m6.any);
		}
		// 14. ゲームの窓の外の押下を数えない(MousePressGate。案B。2026-12-14): 押し始めの位置で決め、押している間は保ち、離すと忘れる。
		{
			const bool none[3] = { false, false, false };
			const bool left[3] = { true, false, false };
			MousePressGate g;
			g.Update(left, left, true);	// 窓の中で押した
			t.Check("gate_inside_press_counts", g.Triggered(0, true) && g.Pressed(0, true));
			g.Update(left, none, false);	// 押したまま窓の外へ(ドラッグ)
			t.Check("gate_inside_drag_outside_keeps", g.Pressed(0, true));
			g.Update(left, none, false);
			g.Update(left, none, false);	// 同じフレームに何度呼んでも同じ
			t.Check("gate_update_idempotent", g.Pressed(0, true));
			g.Update(none, none, false);	// 離した
			t.Check("gate_release_forgets", !g.Pressed(0, true) && !g.Triggered(0, true));
			g.Update(left, left, false);	// 窓の外(または重なった別の窓の上)で押した
			t.Check("gate_outside_press_dropped", !g.Triggered(0, true) && !g.Pressed(0, true));
			g.Update(left, none, true);	// 押したまま窓の中へ入っても数えない
			t.Check("gate_outside_drag_inside_dropped", !g.Pressed(0, true));
			g.Update(none, none, true);
			const bool right[3] = { false, true, false };
			g.Update(right, right, true);	// ボタンごとに別(右だけ押した)
			t.Check("gate_per_button", g.Triggered(1, true) && !g.Triggered(0, true) && !g.Triggered(2, true));
			MousePressGate held;
			held.Update(left, none, true);	// 押されたまま初めて見たボタンは、そのときの位置で決める(今までどおり数える)
			t.Check("gate_first_seen_held_inside", held.Pressed(0, true));
			t.Check("gate_raw_false_is_false", !held.Pressed(0, false) && !held.Triggered(0, false));
		}
		// 15. 上下の押し続けの繰り返し(2026-12-16): 0.4秒より前は押した瞬間の1段だけ、0.4秒で1段、そこから0.12秒ごとに1段。
		//     繰り返しは端で止まり(moved を立てない=音なし)、灰色の項目を飛ばす。押した瞬間の1段は今までどおり回り込む。
		{
			auto vin = [](int dir, bool press, float dt) {
				MenuInput m;
				m.down = press && dir > 0; m.up = press && dir < 0;
				m.downHeld = dir > 0; m.upHeld = dir < 0;
				m.dt = dt;
				return m;
			};
			MenuPage page;
			page.id = "v";
			for (int i = 0; i < 5; ++i) {
				MenuItem b; b.kind = ItemKind::Button; b.label = "b";
				if (i == 2) b.enabled = []() { return false; };
				page.items.push_back(b);
			}
			MenuSystem m;
			m.AddPage(page);
			m.Open("v");
			MenuUpdateResult r = m.Update(vin(+1, true, 0.0f));
			bool quiet = true;
			for (int i = 0; i < 6; ++i) {	// 0.375秒まで
				const MenuUpdateResult q = m.Update(vin(+1, false, 0.0625f));
				quiet = quiet && !q.moved && m.Cursor() == 1;
			}
			t.Check("vrep_press_one_step_then_wait", r.moved && m.Cursor() == 1 && quiet);
			r = m.Update(vin(+1, false, 0.0625f));	// 0.4375秒(0.4 を越えた): 1段(灰色の2を飛ばして3)
			t.Check("vrep_start_at_0_4_skips_disabled", r.moved && m.Cursor() == 3);
			const MenuUpdateResult a = m.Update(vin(+1, false, 0.0625f));	// 0.5 (0.10 after the 0.4 mark: not yet)
			const MenuUpdateResult c = m.Update(vin(+1, false, 0.0625f));	// 0.5625 (0.1625 after: one step at 0.52)
			t.Check("vrep_period_0_12", !a.moved && c.moved && m.Cursor() == 4);
			bool stopped = true;
			for (int i = 0; i < 20; ++i) {	// 端: 1秒押し続けても動かない・moved なし
				const MenuUpdateResult q = m.Update(vin(+1, false, 0.0625f));
				stopped = stopped && !q.moved && m.Cursor() == 4;
			}
			t.Check("vrep_stops_at_end_no_move", stopped);
			m.Update(vin(0, false, 0.0625f));	// 離す
			r = m.Update(vin(+1, true, 0.0f));	// 押し直し: 押した瞬間の1段は回り込む
			t.Check("vrep_repress_wraps", r.moved && m.Cursor() == 0);
			m.Update(vin(0, false, 0.0625f));
			r = m.Update(vin(-1, true, 0.0f));	// 上の押した瞬間(0 から回り込んで 4)
			for (int i = 0; i < 7; ++i) m.Update(vin(-1, false, 0.0625f));	// 0.4375秒: 3
			const int afterUp = m.Cursor();
			for (int i = 0; i < 2; ++i) m.Update(vin(-1, false, 0.0625f));	// 0.5625秒: 1(灰色の2を飛ばす)
			t.Check("vrep_up_wraps_then_repeats", r.moved && afterUp == 3 && m.Cursor() == 1);
			m.Update(vin(0, false, 0.0625f));
			for (int i = 0; i < 20; ++i) m.Update(vin(+1, false, 0.0625f));	// 押した瞬間を見ていない押し続け(開く前から押していた)は繰り返さない
			t.Check("vrep_needs_press", m.Cursor() == 1);
			m.Update(vin(0, false, 0.0625f));
			m.Update(vin(+1, true, 0.0f));	// 1 -> 3
			for (int i = 0; i < 4; ++i) m.Update(vin(+1, false, 0.0625f));	// 0.25秒
			m.Update(vin(-1, true, 0.0f));	// 向きを替えた: 3 -> 1、数え直し
			for (int i = 0; i < 6; ++i) m.Update(vin(-1, false, 0.0625f));	// 0.375秒
			t.Check("vrep_direction_change_restarts", m.Cursor() == 1);
		}
		{
			// 割り当て待ちの間は、上下の押し続けで動かない(待ちの後も、押し直すまで繰り返さない)。
			MenuPage page;
			page.id = "bind";
			for (int i = 0; i < 4; ++i) {
				MenuItem b; b.kind = ItemKind::Binding; b.label = "row"; b.cellCount = 2;
				b.cellAssign = [](int, int) { return true; };
				page.items.push_back(b);
			}
			MenuSystem m;
			m.AddPage(page);
			m.Open("bind");
			MenuInput d; d.down = true; d.downHeld = true;
			m.Update(d);	// 0 -> 1(押した瞬間)
			MenuInput hold; hold.downHeld = true; hold.dt = 0.0625f;
			m.Update(hold);
			MenuInput conf = hold; conf.confirm = true;
			const MenuUpdateResult s = m.Update(conf);	// 押したまま決定 -> 割り当て待ち
			bool still = true;
			for (int i = 0; i < 20; ++i) { m.Update(hold); still = still && m.Capturing() && m.Cursor() == 1; }
			MenuInput esc = hold; esc.bindEscape = true;
			m.Update(esc);	// 取り消し
			for (int i = 0; i < 20; ++i) m.Update(hold);
			t.Check("vrep_capture_does_not_move", s.captureStarted && still && !m.Capturing() && m.Cursor() == 1);
		}
		{
			// 文字の入力中(キーボードを外す)でも、コントローラーの上下の押し続けは残る。キーボードの分は外れる。
			MenuInput k; k.upHeld = true; k.downHeld = true;
			InputParts pad; pad.padDownHeld = true;
			InputBlock text; text.imguiText = true;
			ApplyInputBlock(k, pad, false, text);
			t.Check("filter_text_vertical_hold", !k.upHeld && k.downHeld);
		}
		return "OK pass=" + std::to_string(t.pass) + " fail=" + std::to_string(t.fail) + t.failed;
	}

} // namespace Menu
