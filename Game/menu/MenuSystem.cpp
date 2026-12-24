#include "MenuSystem.h"
#include <algorithm>
#include <cmath>

namespace Menu {

	void MenuSystem::AddPage(const MenuPage& page)
	{
		const int existing = FindPage(page.id);
		if (existing >= 0) {
			m_pages[existing] = page;
		} else {
			m_pages.push_back(page);
		}
	}

	int MenuSystem::FindPage(const std::string& id) const
	{
		for (size_t i = 0; i < m_pages.size(); ++i) {
			if (m_pages[i].id == id) {
				return static_cast<int>(i);
			}
		}
		return -1;
	}

	// start から direction(+1/-1)へ、選べる(有効な)項目を探す。start自身も候補。無ければ-1。
	int MenuSystem::FirstEnabled(const std::vector<MenuItem>& items, int start, int direction) const
	{
		const int n = static_cast<int>(items.size());
		if (n == 0) {
			return -1;
		}
		int i = ((start % n) + n) % n;
		for (int count = 0; count < n; ++count) {
			if (items[i].IsEnabled()) {
				return i;
			}
			i = ((i + direction) % n + n) % n;
		}
		return -1;
	}

	bool MenuSystem::Open(const std::string& rootPageId)
	{
		const int index = FindPage(rootPageId);
		if (index < 0) {
			return false;
		}
		m_stack.clear();
		Frame f;
		f.pageIndex = index;
		const int c = FirstEnabled(m_pages[index].ItemsAt(0), m_pages[index].defaultCursor, +1);
		f.cursor = c >= 0 ? c : 0;
		m_stack.push_back(f);
		m_open = true;
		ResetHold();
		return true;
	}

	void MenuSystem::Close()
	{
		m_stack.clear();
		m_open = false;
		ResetHold();
	}

	namespace {
		MenuSystem::RepeatStats g_repeatStats;
	}

	const MenuSystem::RepeatStats& MenuSystem::GetRepeatStats()
	{
		return g_repeatStats;
	}

	void MenuSystem::ResetHold()
	{
		ResetRowHold();
		ResetVerticalHold();
	}

	void MenuSystem::ResetVerticalHold()
	{
		m_vHoldDir = 0;
		m_vHoldTime = 0.0f;
		m_vRepeatTimer = 0.0f;
	}

	bool MenuSystem::RepeatStepVertical(const std::vector<MenuItem>& items, int dir, MenuUpdateResult& result)
	{
		const int n = static_cast<int>(items.size());
		for (int i = m_stack.back().cursor + dir; i >= 0 && i < n; i += dir) {
			if (items[i].IsEnabled()) {
				m_stack.back().cursor = i;
				result.moved = true;	// 押した瞬間の1段と同じ見た目・選択の音
				ResetRowHold();
				++g_repeatStats.verticalSteps;
				return true;
			}
		}
		++g_repeatStats.verticalBlocked;	// 端: 動かず、音も鳴らさない(moved を立てない)
		return false;
	}

	void MenuSystem::ResetRowHold()
	{
		m_holdDir = 0;
		m_holdTime = 0.0f;
		m_repeatTimer = 0.0f;
		m_dragging = false;
		m_capturing = false;	// ページの積み・戻し・開閉・移動で、割り当て待ちは終わる
	}

	int MenuSystem::EffectiveCell(const MenuItem& item) const
	{
		if (item.kind != ItemKind::Binding) {
			return 0;
		}
		if (item.IsCellEnabled(m_cellWant)) {
			return m_cellWant;
		}
		for (int c = 0; c < item.cellCount; ++c) {
			if (item.IsCellEnabled(c)) {
				return c;
			}
		}
		return 0;
	}

	int MenuSystem::Cell() const
	{
		const std::vector<MenuItem>* items = CurrentItems();
		if (!items || items->empty()) {
			return 0;
		}
		const int cursor = m_stack.back().cursor;
		if (cursor < 0 || cursor >= static_cast<int>(items->size())) {
			return 0;
		}
		return EffectiveCell((*items)[cursor]);
	}

	int MenuSystem::Scroll() const
	{
		return (m_open && !m_stack.empty()) ? m_stack.back().scroll : 0;
	}

	// 今のタブが Binding の行で、いちどに見える行数が決まっているときだけ、その行数。それ以外は0(スクロールなし)。
	int MenuSystem::VisibleRows() const
	{
		const MenuPage* page = CurrentPage();
		const std::vector<MenuItem>* items = CurrentItems();
		if (!page || !items || items->empty() || (*items)[0].kind != ItemKind::Binding) {
			return 0;
		}
		return page->bindingVisibleRows;
	}

	// カーソルの行が見える範囲に入るようにスクロールする(上へ出たら上端に、下へ出たら下端に合わせる)。
	void MenuSystem::KeepCursorVisible()
	{
		if (!m_open || m_stack.empty()) {
			return;
		}
		Frame& f = m_stack.back();
		const int visible = VisibleRows();
		const std::vector<MenuItem>* items = CurrentItems();
		if (visible <= 0 || !items) {
			f.scroll = 0;
			return;
		}
		const int n = static_cast<int>(items->size());
		if (f.cursor < f.scroll) {
			f.scroll = f.cursor;
		} else if (f.cursor >= f.scroll + visible) {
			f.scroll = f.cursor - visible + 1;
		}
		f.scroll = std::clamp(f.scroll, 0, std::max(0, n - visible));
	}

	const std::vector<MenuItem>* MenuSystem::CurrentItems() const
	{
		if (!m_open || m_stack.empty()) {
			return nullptr;
		}
		return &m_pages[m_stack.back().pageIndex].ItemsAt(m_stack.back().tab);
	}

	bool MenuSystem::Push(const std::string& pageId)
	{
		const int index = FindPage(pageId);
		if (!m_open || index < 0) {
			return false;
		}
		Frame f;
		f.pageIndex = index;
		const int c = FirstEnabled(m_pages[index].ItemsAt(0), m_pages[index].defaultCursor, +1);
		f.cursor = c >= 0 ? c : 0;
		m_stack.push_back(f);
		ResetHold();
		return true;
	}

	void MenuSystem::Pop()
	{
		ResetHold();
		if (m_stack.size() <= 1) {
			Close();
			return;
		}
		m_stack.pop_back();
	}

	const MenuPage* MenuSystem::CurrentPage() const
	{
		if (!m_open || m_stack.empty()) {
			return nullptr;
		}
		return &m_pages[m_stack.back().pageIndex];
	}

	int MenuSystem::Cursor() const
	{
		return (m_open && !m_stack.empty()) ? m_stack.back().cursor : 0;
	}

	const MenuPage* MenuSystem::ParentPage() const
	{
		if (!m_open || m_stack.size() < 2) {
			return nullptr;
		}
		return &m_pages[m_stack[m_stack.size() - 2].pageIndex];
	}

	int MenuSystem::ParentCursor() const
	{
		return (m_open && m_stack.size() >= 2) ? m_stack[m_stack.size() - 2].cursor : 0;
	}

	int MenuSystem::Tab() const
	{
		return (m_open && !m_stack.empty()) ? m_stack.back().tab : 0;
	}

	bool MenuSystem::SetSliderFromFraction(const MenuItem& item, float fraction) const
	{
		if (item.kind != ItemKind::Slider || !item.getFloat || !item.setFloat || item.step <= 0.0f) {
			return false;
		}
		const float f = std::clamp(fraction, 0.0f, 1.0f);
		const float range = item.maxValue - item.minValue;
		const float idx = std::floor((f * range) / item.step + 0.5f);
		const float value = std::clamp(item.minValue + idx * item.step, item.minValue, item.maxValue);
		if (std::fabs(value - item.getFloat()) < 1.0e-6f) {
			return false;
		}
		item.setFloat(value);
		return true;
	}

	bool MenuSystem::StepItem(const MenuItem& item, int dir) const
	{
		if (!item.IsEnabled()) {
			return false;
		}
		switch (item.kind) {
		case ItemKind::Slider: {
			if (!item.getFloat || !item.setFloat || item.step <= 0.0f) {
				return false;
			}
			const float v = item.getFloat();
			// 目盛りに乗っていない値(保存ファイルを手で書き換えた値など)からは、まず隣の目盛りへ合わせる。
			const float pos = (v - item.minValue) / item.step;
			float idx = (dir > 0) ? std::floor(pos + 1.0e-4f) + 1.0f : std::ceil(pos - 1.0e-4f) - 1.0f;
			float value = std::clamp(item.minValue + idx * item.step, item.minValue, item.maxValue);
			if (std::fabs(value - v) < 1.0e-6f) {
				return false;
			}
			item.setFloat(value);
			return true;
		}
		case ItemKind::Toggle: {
			if (!item.getBool || !item.setBool) {
				return false;
			}
			const bool want = dir > 0;	// 左=オフ、右=オン
			if (item.getBool() == want) {
				return false;
			}
			item.setBool(want);
			return true;
		}
		case ItemKind::Choice: {
			if (!item.getIndex || !item.setIndex) {
				return false;
			}
			const int count = static_cast<int>(item.choices.size());
			const int current = item.getIndex();
			for (int i = current + dir; i >= 0 && i < count; i += dir) {
				if (item.IsChoiceEnabled(i)) {
					item.setIndex(i);
					return true;
				}
			}
			return false;
		}
		default:
			return false;
		}
	}

	void MenuSystem::Activate(int index, MenuUpdateResult& result)
	{
		const MenuPage* page = CurrentPage();
		const std::vector<MenuItem>* items = CurrentItems();
		if (!page || !items || index < 0 || index >= static_cast<int>(items->size())) {
			return;
		}
		const MenuItem& item = (*items)[index];
		if (!item.IsEnabled()) {
			return;
		}
		// Slider の決定は何もしない(左右・バーで動かす)。Toggle の決定はオン・オフの切り替え。
		if (item.kind == ItemKind::Slider) {
			return;
		}
		result.confirmed = true;
		// onConfirm の中で Close / Push / Pop / シーン切り替えが起きても安全なよう、呼ぶ前にコピーする。
		switch (item.kind) {
		case ItemKind::Button: {
			const std::function<void()> action = item.onConfirm;
			const bool popAfter = item.popAfterConfirm;
			if (action) {
				action();
			}
			if (popAfter && m_open) {
				Pop();
				result.popped = m_open;
			}
			break;
		}
		case ItemKind::Submenu: {
			const std::string target = item.submenuPageId;
			if (Push(target)) {
				result.pushed = true;
			}
			break;
		}
		case ItemKind::Toggle: {
			if (item.getBool && item.setBool) {
				item.setBool(!item.getBool());
				result.changed = true;
			}
			break;
		}
		case ItemKind::Binding: {
			// 決定: 選ばれているセルの割り当て待ちに入る(選べるセルが無ければ何もしない)。この更新で押されたキーは候補にしない(次の更新から)。
			const int cell = EffectiveCell(item);
			if (item.IsCellEnabled(cell) && item.cellAssign) {
				m_capturing = true;
				m_captureCell = cell;
				m_cellWant = cell;
				m_dragging = false;
				ResetVerticalHold();	// 割り当て待ちの前から押していた ↑↓ は、待ちが終わった後も繰り返さない(押し直しから)
				result.captureStarted = true;
			} else {
				result.confirmed = false;
			}
			break;
		}
		default:
			break;	// Choice の決定は何もしない(左右・クリックで選ぶ)
		}
		if (!m_open) {
			result.closed = true;
		}
	}

	namespace {
		bool PageHasGuide(const MenuPage* page, const std::string& key)
		{
			if (!page || key.empty()) {
				return false;
			}
			for (const GuideEntry& g : page->guide) {
				if (g.key == key) {
					return true;
				}
			}
			return false;
		}
	}

	MenuUpdateResult MenuSystem::Update(const MenuInput& rawInput)
	{
		MenuUpdateResult result = m_capturing ? UpdateCapture(rawInput) : UpdateImpl(rawInput);
		KeepCursorVisible();
		return result;
	}

	// 割り当て待ち: 取り消し(Esc・右クリック・サイドボタン・Xbox の Start)か、割り当て(キー/ボタン)だけを受け付ける。
	// それ以外の操作(決定・戻る・閉じる・タブの切り替え・上下左右・マウスのクリックやガイド)は捨てる。
	// 候補にできないキー・ボタン(R・Back・Esc など)は入力の収集の時点で bindKey / bindPad に入らず、入ってもストアが断る(待ちのまま)。
	MenuUpdateResult MenuSystem::UpdateCapture(const MenuInput& input)
	{
		MenuUpdateResult result;
		const std::vector<MenuItem>* items = CurrentItems();
		if (!m_open || !items || m_stack.empty() || m_stack.back().cursor < 0 || m_stack.back().cursor >= static_cast<int>(items->size())) {
			m_capturing = false;
			return result;
		}
		const MenuItem& item = (*items)[m_stack.back().cursor];
		if (input.bindEscape || input.rightClick || input.sideClick || input.close) {
			m_capturing = false;
			result.captureCancelled = true;
			return result;
		}
		const bool isKey = (m_captureCell == 0);
		const int code = isKey ? input.bindKey : input.bindPad;
		const bool has = isKey ? (code >= 0) : (code > 0);
		if (has && item.cellAssign && item.cellAssign(m_captureCell, code)) {
			m_capturing = false;
			result.bound = true;
			result.changed = true;
		}
		return result;
	}

	MenuUpdateResult MenuSystem::UpdateImpl(const MenuInput& rawInput)
	{
		MenuUpdateResult result;
		if (!m_open) {
			return result;
		}

		// 右クリック・サイドボタン・ボタンガイドのクリックは、対応するキー/ボタンの入力に直して、以降は同じ処理を通す
		// (戻ったあとの動きは B と同じ)。ガイドは、そのページに出ているボタンだけが効く。
		MenuInput input = rawInput;
		if (input.rightClick || input.sideClick) {
			input.cancel = true;
		}
		if (PageHasGuide(CurrentPage(), input.guideClickKey)) {
			if (input.guideClickKey == "A") input.confirm = true;
			else if (input.guideClickKey == "B") input.cancel = true;
			else if (input.guideClickKey == "X") input.reset = true;
			else if (input.guideClickKey == "LB") input.tabPrev = true;
			else if (input.guideClickKey == "RB") input.tabNext = true;
		}

		// 最下層が persistentRoot のページ(画面用)は、閉じる操作で閉じない。キャンセルは、積んだページがあれば1つ戻り、最下層なら cancelledAtRoot を返す。
		const bool rootPersistent = !m_stack.empty() && m_pages[m_stack.front().pageIndex].persistentRoot;
		if (input.close) {
			if (rootPersistent) {
				return result;
			}
			Close();
			result.closed = true;
			return result;
		}
		if (input.cancel) {
			const bool wasRoot = (m_stack.size() <= 1);
			if (wasRoot && rootPersistent) {
				result.cancelledAtRoot = true;
				return result;
			}
			Pop();
			if (wasRoot) {
				result.closed = true;
			} else {
				result.popped = true;
			}
			return result;
		}

		const MenuPage* page = CurrentPage();

		// タブ: 項目が0個のページでも切り替える。端では反対の端へ回る。切り替えたら、そのタブの最初の有効な項目へカーソルを置く。
		if (page && !page->tabs.empty() && (input.tabPrev || input.tabNext) && input.tabPrev != input.tabNext) {
			const int count = static_cast<int>(page->tabs.size());
			int& tab = m_stack.back().tab;
			tab = ((tab + (input.tabNext ? 1 : -1)) % count + count) % count;
			result.tabChanged = true;
			const int first = FirstEnabled(page->ItemsAt(tab), 0, +1);
			m_stack.back().cursor = first >= 0 ? first : 0;
			m_stack.back().scroll = 0;
			ResetHold();
		}
		// タブのクリック: クリックしたタブへ直接切り替える。後処理(カーソル・スクロール・リピート)は LB / RB と同じ。
		// 今のタブのクリックは何もしない。クリックの瞬間はほかの操作を見ずに返す(タブはどの項目の上にも無いので、項目のクリックと重ならない)。
		if (page && !page->tabs.empty() && input.clickTab >= 0 && input.clickTab < static_cast<int>(page->tabs.size())
			&& input.clickTab != m_stack.back().tab) {
			m_stack.back().tab = input.clickTab;
			result.tabChanged = true;
			const int first = FirstEnabled(page->ItemsAt(input.clickTab), 0, +1);
			m_stack.back().cursor = first >= 0 ? first : 0;
			m_stack.back().scroll = 0;
			ResetHold();
			return result;
		}

		const std::vector<MenuItem>* itemsPtr = CurrentItems();
		if (!page || !itemsPtr || itemsPtr->empty()) {
			ResetHold();
			return result;
		}
		const std::vector<MenuItem>& items = *itemsPtr;
		const int n = static_cast<int>(items.size());

		// X: このタブを初期値に戻す(確認ページを積む)。確認ページの名前があるページの、項目のあるタブだけ。
		if (input.reset && !page->resetPageId.empty()) {
			if (page->onReset) {
				page->onReset(m_stack.back().tab);
			}
			if (Push(page->resetPageId)) {
				result.pushed = true;
			}
			return result;
		}

		// 上下の押した瞬間の1段: 端では反対の端へ回る(今までどおり)。この押下から上下の押し続けの繰り返しを数え始める。
		bool vArmedNow = false;
		if (input.up || input.down) {
			const int dir = input.down ? +1 : -1;
			const int next = FirstEnabled(items, m_stack.back().cursor + dir, dir);
			if (next >= 0 && next != m_stack.back().cursor) {
				m_stack.back().cursor = next;
				result.moved = true;
				ResetRowHold();	// 左右の繰り返し・ドラッグは止める(上下の繰り返しは下で数え始める)
			}
			if (input.up != input.down) {
				m_vHoldDir = dir;
				m_vHoldTime = 0.0f;
				m_vRepeatTimer = 0.0f;
				vArmedNow = true;
			}
		}

		// 上下の押し続けの繰り返し(2026-12-16): 押した瞬間から kVerticalRepeatStart(0.4秒)押し続けたら1段、そこから kVerticalRepeatPeriod(0.12秒)ごとに1段。
		// 繰り返しの1段だけは端で止まる(回り込まない。押し続けて一周しないように)。端で止まった後も押している間は何も起きず、
		// 離して押し直すと、押した瞬間の1段で反対の端へ回る。押す向きが変わる・離す・ページが替わる(ResetHold)と数え直す。
		// 押した瞬間を見ていない押し続け(メニューを開く前・ページが替わる前から押していた分)では繰り返さない。
		{
			const int vDir = (input.upHeld != input.downHeld) ? (input.downHeld ? +1 : -1) : 0;
			if (vDir == 0 || vDir != m_vHoldDir) {
				ResetVerticalHold();
			} else if (!vArmedNow) {
				const float before = m_vHoldTime;
				m_vHoldTime += input.dt;
				if (before < kVerticalRepeatStart && m_vHoldTime >= kVerticalRepeatStart) {
					// 0.4秒を越えた更新で1段進め、周期の数え直しを始める(越えた分は周期から引く。左右の繰り返しと同じ数え方)。
					RepeatStepVertical(items, m_vHoldDir, result);
					m_vRepeatTimer = kVerticalRepeatPeriod - (m_vHoldTime - kVerticalRepeatStart);
				} else if (before >= kVerticalRepeatStart) {
					m_vRepeatTimer -= input.dt;
					while (m_vRepeatTimer <= 0.0f) {
						RepeatStepVertical(items, m_vHoldDir, result);
						m_vRepeatTimer += kVerticalRepeatPeriod;
					}
				}
			}
			g_repeatStats.lastHoldDir = m_vHoldDir;
			g_repeatStats.lastHoldTime = m_vHoldTime;
		}

		// 左右: カーソルの行の Slider / Toggle / Choice を1段動かす(端で止まる。Choice の無効な選択肢は飛ばす)。
		if (input.left || input.right) {
			const MenuItem& item = items[m_stack.back().cursor];
			const int dir = input.right ? +1 : -1;
			const std::function<int()>& sideTo = input.right ? item.rightTo : item.leftTo;
			if (sideTo) {
				// 横の項目へカーソルを移す(VS ボット設定のモードの行 ⇔ 試合開始。2026-12-15)。上下の移動と同じく moved(同じ見た目・選択の音)。
				const int target = sideTo();
				if (target >= 0 && target < n && target != m_stack.back().cursor && items[target].IsEnabled()) {
					m_stack.back().cursor = target;
					result.moved = true;
					ResetHold();
				}
			} else if (item.kind == ItemKind::Binding) {
				// キーの割り当て行: 左右でセル(キーボード / Xbox)を動かす。選べないセルは飛ばし、端で止まる。
				const int current = EffectiveCell(item);
				for (int c = current + dir; c >= 0 && c < item.cellCount; c += dir) {
					if (item.IsCellEnabled(c)) {
						m_cellWant = c;
						result.moved = true;
						break;
					}
				}
			} else if (StepItem(item, dir)) {
				result.changed = true;
			}
		}

		// 押し続けのリピート(Slider だけ): 0.4秒押し続けたら0.1秒ごとに1段、1.5秒を超えたら0.05秒ごとに1段。押す向きが変わる・離す・行や画面が変わると数え直す。
		{
			const int heldDir = (input.leftHeld != input.rightHeld) ? (input.rightHeld ? +1 : -1) : 0;
			const MenuItem& cur = items[m_stack.back().cursor];
			if (heldDir == 0 || cur.kind != ItemKind::Slider || !cur.IsEnabled()) {
				m_holdDir = 0;
				m_holdTime = 0.0f;
				m_repeatTimer = 0.0f;
			} else if (heldDir != m_holdDir) {
				m_holdDir = heldDir;
				m_holdTime = 0.0f;		// この更新の1段は left / right の立ち上がりが動かす。リピートは次の更新から数える
				m_repeatTimer = 0.0f;
			} else {
				const float before = m_holdTime;
				m_holdTime += input.dt;
				constexpr float kStart = 0.4f, kPeriod = 0.1f, kFastAfter = 1.5f;
				float remaining = input.dt;
				if (before < kStart && m_holdTime >= kStart) {
					// 0.4秒を越えた更新で1段進め、周期の数え直しを始める(越えた分は周期から引く)。
					if (StepItem(cur, heldDir)) { result.changed = true; ++g_repeatStats.horizontalSteps; }
					m_repeatTimer = kPeriod - (m_holdTime - kStart);
					remaining = 0.0f;
				} else if (before >= kStart) {
					m_repeatTimer -= remaining;
				}
				while (before >= kStart && m_repeatTimer <= 0.0f) {
					if (StepItem(cur, heldDir)) { result.changed = true; ++g_repeatStats.horizontalSteps; }
					m_repeatTimer += (m_holdTime >= kFastAfter) ? kPeriod * 0.5f : kPeriod;
				}
			}
		}

		// ドラッグ中: 左ボタンを押している間、カーソルの行の Slider の値をポインターの位置へ合わせる。離したら終わり。
		if (m_dragging) {
			const MenuItem& cur = items[m_stack.back().cursor];
			if (!input.mouseDown || cur.kind != ItemKind::Slider) {
				m_dragging = false;
			} else {
				if (input.cursorBarFrac >= 0.0f && SetSliderFromFraction(cur, input.cursorBarFrac)) {
					result.changed = true;
				}
				return result;	// ドラッグ中はホバー・クリックの処理をしない
			}
		}

		// マウス: ホバーは「動いたとき」だけカーソルを移す。クリックは、その項目を決定する。
		if (input.hoverIndex >= 0 && input.hoverIndex < n && items[input.hoverIndex].IsEnabled()) {
			const MenuItem& hovered = items[input.hoverIndex];
			if (hovered.kind == ItemKind::Binding) {
				// キーの割り当て行: ホバーで行とセルを選ぶ(選べないセルの上では動かさない)。クリックはそのセルの割り当て待ちに入る。行の外側の部分のクリックは行を選ぶだけ。
				const bool onCell = input.hoverChoice >= 0 && input.hoverChoice < hovered.cellCount;
				const bool cellOk = onCell && hovered.IsCellEnabled(input.hoverChoice);
				if (!onCell || cellOk) {
					if (input.pointerMoved && (m_stack.back().cursor != input.hoverIndex || (cellOk && m_cellWant != input.hoverChoice))) {
						m_stack.back().cursor = input.hoverIndex;
						if (cellOk) m_cellWant = input.hoverChoice;
						result.moved = true;
					}
					if (input.click) {
						m_stack.back().cursor = input.hoverIndex;
						if (cellOk) {
							m_cellWant = input.hoverChoice;
							Activate(input.hoverIndex, result);
						}
						return result;
					}
				}
				if (input.click) {
					return result;	// 灰色のセルのクリックは何もしない
				}
			}
			const bool isChoice = (hovered.kind == ItemKind::Choice);
			const bool onChoiceOption = isChoice && input.hoverChoice >= 0 && input.hoverChoice < static_cast<int>(hovered.choices.size());
			// 無効な選択肢の上では、カーソルも値も動かさない(灰色は選べない)。
			const bool onDisabledOption = onChoiceOption && !hovered.IsChoiceEnabled(input.hoverChoice);
			if (!onDisabledOption) {
				if (input.pointerMoved && m_stack.back().cursor != input.hoverIndex) {
					m_stack.back().cursor = input.hoverIndex;
					result.moved = true;
				}
				if (input.click) {
					m_stack.back().cursor = input.hoverIndex;
					if (isChoice && !hovered.choices.empty() && input.hoverChoice >= -1 && input.hoverArrow == 0) {
						// Choice のクリック: 選択肢の上なら、その選択肢を選ぶ(有効なものだけ。ここへ来る時点で有効)。選択肢の外(隙間)は何もしない。
						if (onChoiceOption && hovered.getIndex && hovered.setIndex && hovered.getIndex() != input.hoverChoice) {
							hovered.setIndex(input.hoverChoice);
							result.changed = true;
						}
					} else if (hovered.kind == ItemKind::Slider) {
						// バーの帯のクリック: その位置へ動かして、ドラッグを始める。バーの外(ラベルの部分)は選ぶだけ。
						if (input.hoverBarFrac >= 0.0f) {
							if (SetSliderFromFraction(hovered, input.hoverBarFrac)) {
								result.changed = true;
							}
							m_dragging = true;
						}
					} else if ((hovered.kind == ItemKind::Toggle || isChoice) && input.hoverArrow != 0) {
						if (StepItem(hovered, input.hoverArrow)) {
							result.changed = true;
						}
					} else {
						Activate(input.hoverIndex, result);
					}
					return result;
				}
			}
		}

		if (input.confirm) {
			Activate(m_stack.back().cursor, result);
		}
		return result;
	}

} // namespace Menu
