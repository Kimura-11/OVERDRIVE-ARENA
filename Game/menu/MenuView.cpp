#include "MenuView.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <vector>
#include "../system/Hud2D.h"
#include "../system/InputDevice.h"
#include "../ui/UiParts.h"
#include "../ui/UiTheme.h"

namespace Menu {

	namespace {
		constexpr float kDimAlpha = 0.62f;			// 画面全体の暗転(黒の不透明度)

		// 説明文のあるページ(確認ダイアログ)は、どの配置の指定でも箱で描く。
		Style EffectiveStyle(const MenuPage& page, Style style)
		{
			if (!page.tabs.empty()) {
				return Style::SettingsBox;
			}
			return page.message.empty() ? style : Style::PauseBox;
		}

		// ------------------------------------------------------------------ 新しい見た目の配置
		ViewLayout ComputeLayoutBase(const MenuPage& page, Style style, int tab, int scroll)
		{
			namespace T = Ui::Theme;
			ViewLayout l;
			const int n = static_cast<int>(page.items.size());
			const float cx = Hud2D::kCanvasWidth * 0.5f;
			const float cy = Hud2D::kCanvasHeight * 0.5f;

			if (style == Style::ScreenList) {
				l.itemHeight = T::kScreenButtonHeight;
				l.itemGap = T::kScreenButtonGap;
				l.itemLeft = T::kScreenLeft;
				l.itemRight = T::kScreenLeft + T::kScreenButtonWidth;
				l.firstItemTop = T::kScreenListTop;
				l.headingCenterY = T::kScreenHeadingY;
				l.guideCenter = Vector2(cx, Hud2D::kCanvasHeight - T::kGuideBandHeight * 0.5f);
				return l;
			}
			if (style == Style::SettingsBox) {
				// 設定の枠: 大きな箱の中に、見出し・タブ・左の枠(項目)・右の枠(説明)・下部のボタンガイド。中身は段階5で作る(今は枠だけ)。
				const float w = T::kSettingsBoxWidth;
				const float h = T::kSettingsBoxHeight;
				l.panelMin = Vector2(cx - w * 0.5f, cy - h * 0.5f);
				l.panelMax = Vector2(cx + w * 0.5f, cy + h * 0.5f);
				l.headingCenterY = l.panelMin.y + T::kSettingsHeadingY;
				const float left = l.panelMin.x + T::kSettingsPad;
				const float tabTop = l.panelMin.y + T::kSettingsTabTop;
				// タブの幅はタブの数から決める(2026-12-05。アシストのタブで5つになり、300の幅では箱の内側(左右の余白の内側)に入らなくなったため)。
				// 最大 kSettingsTabWidth(4つまでは今までと同じ300)。間隔は kSettingsTabGap のまま。5つなら (1532 - 18x4) / 5 = 292。
				const int tabCount = static_cast<int>(page.tabs.size());
				const float tabInner = w - 2.0f * T::kSettingsPad;
				const float tabWidth = (tabCount > 0)
					? std::min(T::kSettingsTabWidth, (tabInner - T::kSettingsTabGap * static_cast<float>(tabCount - 1)) / static_cast<float>(tabCount))
					: T::kSettingsTabWidth;
				for (int i = 0; i < tabCount; ++i) {
					const float x0 = left + static_cast<float>(i) * (tabWidth + T::kSettingsTabGap);
					l.tabRects.push_back({ Vector2(x0, tabTop), Vector2(x0 + tabWidth, tabTop + T::kSettingsTabHeight) });
				}
				const float frameTop = l.panelMin.y + T::kSettingsFrameTop;
				const float frameBottom = l.panelMax.y - T::kSettingsFrameBottomPad;
				const float right = l.panelMax.x - T::kSettingsPad;
				// 「操作」タブ(Binding の行)は左の枠を広げる(キーボードと Xbox のセルが入る幅)。右の枠の説明は残りの幅。
				const std::vector<MenuItem>& tabRows = page.ItemsAt(tab);
				l.bindingTab = !tabRows.empty() && tabRows[0].kind == ItemKind::Binding;
				const float leftWidth = l.bindingTab ? T::kSettingsBindLeftWidth : T::kSettingsLeftWidth;
				l.leftFrameMin = Vector2(left, frameTop);
				l.leftFrameMax = Vector2(left + leftWidth, frameBottom);
				l.rightFrameMin = Vector2(left + leftWidth + T::kSettingsFrameGap, frameTop);
				l.rightFrameMax = Vector2(right, frameBottom);
				l.guideCenter = Vector2(cx, l.panelMax.y - 62.0f);

				// 左の枠の行(段階5a): 今のタブの項目を上から詰めて並べる。Slider はラベル+値+バー、Toggle/Choice はラベル+‹ 値 ›。
				const std::vector<MenuItem>& rows = page.ItemsAt(tab);
				if (l.bindingTab) {
					// キーの割り当て行(段階5b): 列の見出しの下に、行を visible 行ぶんだけ並べる(scroll 行目から)。見えない行は画面の外の矩形。
					const float x0 = l.leftFrameMin.x + T::kSettingsRowSidePad;
					const float x1 = l.leftFrameMax.x - T::kSettingsRowSidePad - T::kSettingsBindScrollBarWidth - 8.0f;
					const float headerTop = l.leftFrameMin.y + T::kSettingsRowTopPad;
					l.bindHeader0 = { Vector2(x0 + T::kSettingsBindCellOffset0, headerTop), Vector2(x0 + T::kSettingsBindCellOffset0 + T::kSettingsBindCellWidth, headerTop + T::kSettingsBindHeaderHeight) };
					l.bindHeader1 = { Vector2(x0 + T::kSettingsBindCellOffset1, headerTop), Vector2(x0 + T::kSettingsBindCellOffset1 + T::kSettingsBindCellWidth, headerTop + T::kSettingsBindHeaderHeight) };
					const int total = static_cast<int>(rows.size());
					const int visible = (page.bindingVisibleRows > 0) ? std::min(page.bindingVisibleRows, total) : total;
					const int first = std::clamp(scroll, 0, std::max(0, total - visible));
					l.totalRows = total;
					l.visibleCount = visible;
					l.firstVisible = first;
					const float rowsTop = headerTop + T::kSettingsBindHeaderHeight;
					const float pitch = T::kSettingsBindRowHeight + T::kSettingsBindRowGap;
					for (int i = 0; i < total; ++i) {
						ViewLayout::ItemGeom g;
						if (i >= first && i < first + visible) {
							const float y = rowsTop + static_cast<float>(i - first) * pitch;
							g.rect = { Vector2(x0, y), Vector2(x1, y + T::kSettingsBindRowHeight) };
							g.labelCenterY = y + T::kSettingsBindRowHeight * 0.5f;
							const float cy0 = y + T::kSettingsBindCellPad;
							const float cy1 = y + T::kSettingsBindRowHeight - T::kSettingsBindCellPad;
							g.choices.push_back({ Vector2(x0 + T::kSettingsBindCellOffset0, cy0), Vector2(x0 + T::kSettingsBindCellOffset0 + T::kSettingsBindCellWidth, cy1) });
							g.choices.push_back({ Vector2(x0 + T::kSettingsBindCellOffset1, cy0), Vector2(x0 + T::kSettingsBindCellOffset1 + T::kSettingsBindCellWidth, cy1) });
						} else {
							// 画面の外(当たり判定に掛からない)
							g.rect = { Vector2(-10000.0f, -10000.0f), Vector2(-9999.0f, -9999.0f) };
							g.labelCenterY = -10000.0f;
							g.choices.push_back(g.rect);
							g.choices.push_back(g.rect);
						}
						l.geoms.push_back(g);
					}
					if (visible < total) {
						const float trackTop = rowsTop;
						const float trackBottom = rowsTop + static_cast<float>(visible) * pitch - T::kSettingsBindRowGap;
						const float tx1 = l.leftFrameMax.x - T::kSettingsRowSidePad;
						l.scrollTrack = { Vector2(tx1 - T::kSettingsBindScrollBarWidth, trackTop), Vector2(tx1, trackBottom) };
					}
					return l;
				}
				float y = l.leftFrameMin.y + T::kSettingsRowTopPad;
				for (const MenuItem& item : rows) {
					ViewLayout::ItemGeom g;
					const float x0 = l.leftFrameMin.x + T::kSettingsRowSidePad;
					const float x1 = l.leftFrameMax.x - T::kSettingsRowSidePad;
					g.rect = { Vector2(x0, y), Vector2(x1, y + T::kSettingsRowHeight) };
					g.labelCenterY = y + ((item.kind == ItemKind::Slider) ? 28.0f : T::kSettingsRowHeight * 0.5f);
					if (item.kind == ItemKind::Slider) {
						const float barBottom = y + T::kSettingsRowHeight - T::kSettingsRowBarBottomPad;
						const float barTop = barBottom - T::kSettingsRowBarHeight;
						g.bar = { Vector2(x0 + T::kSettingsRowTextPad, barTop), Vector2(x1 - T::kSettingsRowTextPad, barBottom) };
						g.barBand = { Vector2(g.bar.min.x - 8.0f, barTop - T::kSettingsRowBarHitPad), Vector2(g.bar.max.x + 8.0f, y + T::kSettingsRowHeight) };
					} else if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Choice) {
						const float right = x1 - 14.0f;
						g.arrowRight = { Vector2(right - T::kSettingsRowArrowWidth, y), Vector2(right, y + T::kSettingsRowHeight) };
						g.valueRect = { Vector2(g.arrowRight.min.x - T::kSettingsRowChoiceValueWidth, y), Vector2(g.arrowRight.min.x, y + T::kSettingsRowHeight) };
						g.arrowLeft = { Vector2(g.valueRect.min.x - T::kSettingsRowArrowWidth, y), Vector2(g.valueRect.min.x, y + T::kSettingsRowHeight) };
					}
					l.geoms.push_back(g);
					y += T::kSettingsRowHeight + T::kSettingsRowGap;
				}
				return l;
			}
			if (style == Style::SetupList) {
				// VS ボット設定(段階2c): 左に、小見出し(sectionLabel)+Choice(横並びの斜めのボタン)、小見出し+Button(縦に並ぶ大きなボタン)。
				// accent の Button(試合開始)は、右側のメンバー表の下の固定の位置。右側のメンバー表そのものはシーンが背景として描く。
				l.headingCenterY = T::kScreenHeadingY;
				l.guideCenter = Vector2(cx, Hud2D::kCanvasHeight - T::kGuideBandHeight * 0.5f);
				float y = T::kSetupFirstTop;
				for (const MenuItem& item : page.items) {
					ViewLayout::ItemGeom g;
					if (item.accent) {
						const float x0 = T::kSetupStartCenterX - T::kSetupStartWidth * 0.5f;
						g.rect = { Vector2(x0, T::kSetupStartTop), Vector2(x0 + T::kSetupStartWidth, T::kSetupStartTop + T::kSetupStartHeight) };
						l.geoms.push_back(g);
						continue;
					}
					if (!item.sectionLabel.empty()) {
						g.labelCenterY = y + T::kSetupSectionLabelOffset;
						y += T::kSetupSectionHeight;
					}
					if (item.kind == ItemKind::Choice && !item.choices.empty()) {
						const int count = static_cast<int>(item.choices.size());
						const float top = y;
						const float bottom = top + T::kSetupTeamButtonHeight;
						for (int k = 0; k < count; ++k) {
							const float x0 = T::kSetupLeft + static_cast<float>(k) * (T::kSetupTeamButtonWidth + T::kSetupTeamButtonGap);
							g.choices.push_back({ Vector2(x0, top), Vector2(x0 + T::kSetupTeamButtonWidth, bottom) });
						}
						const float right = T::kSetupLeft + static_cast<float>(count) * T::kSetupTeamButtonWidth + static_cast<float>(count - 1) * T::kSetupTeamButtonGap;
						g.rect = { Vector2(T::kSetupLeft, top), Vector2(right, bottom) };
						y = bottom + T::kSetupSectionGap;
					} else {
						g.rect = { Vector2(T::kSetupLeft, y), Vector2(T::kSetupLeft + T::kSetupModeWidth, y + T::kSetupModeHeight) };
						y += T::kSetupModeHeight + T::kSetupModeGap;
					}
					l.geoms.push_back(g);
				}
				return l;
			}
			if (style == Style::KindList) {
				// ゴール爆発の種類を選ぶ画面: 左に等間隔の縦並び(11行)。見出しは上へ寄せた位置。
				l.itemHeight = T::kKindButtonHeight;
				l.itemGap = T::kKindButtonGap;
				l.itemLeft = T::kKindLeft;
				l.itemRight = T::kKindLeft + T::kKindButtonWidth;
				l.firstItemTop = T::kKindListTop;
				l.headingCenterY = T::kKindHeadingY;
				l.guideCenter = Vector2(cx, Hud2D::kCanvasHeight - T::kGuideBandHeight * 0.5f);
				return l;
			}
			if (style == Style::CenterList) {
				l.itemHeight = T::kCenterListButtonHeight;
				l.itemGap = T::kScreenButtonGap;
				l.itemLeft = cx - T::kCenterListButtonWidth * 0.5f;
				l.itemRight = cx + T::kCenterListButtonWidth * 0.5f;
				l.firstItemTop = T::kCenterListTop;
				return l;
			}

			// PauseBox: 箱の高さは中身から決める。英語の見出しのあるページは最低でも kPauseBoxMinHeight。余った高さはボタンの上に配る。
			const bool hasHeading = !page.heading.empty();
			const bool hasTitle = !hasHeading && !page.title.empty();
			const bool hasMessage = !page.message.empty();
			const bool hasGuide = !page.guide.empty();
			float head = 0.0f;
			if (hasHeading) head = T::kPauseHeadingBlock;
			else if (hasTitle) head = T::kPauseHeadingBlock * 0.8f;
			const float messageBlock = hasMessage ? T::kPauseMessageBlock : 0.0f;
			const float itemsHeight = (n > 0) ? static_cast<float>(n) * T::kPauseButtonHeight + static_cast<float>(n - 1) * T::kPauseButtonGap : 0.0f;
			const float guideBlock = hasGuide ? T::kPauseGuideBlock : 0.0f;
			const float content = T::kPauseTopPad + head + messageBlock + itemsHeight + guideBlock + 36.0f;
			const float height = std::max(content, hasHeading ? T::kPauseBoxMinHeight : 0.0f);
			const float extra = height - content;

			l.panelMin = Vector2(cx - T::kPauseBoxWidth * 0.5f, cy - height * 0.5f);
			l.panelMax = Vector2(cx + T::kPauseBoxWidth * 0.5f, cy + height * 0.5f);

			float y = l.panelMin.y + T::kPauseTopPad;
			if (hasHeading) {
				l.headingCenterY = y + 46.0f;
				l.chevronTopY = y + 104.0f;
			} else if (hasTitle) {
				l.titleCenterY = y + head * 0.5f;
			}
			y += head;
			if (hasMessage) {
				l.messageCenterY = y + messageBlock * 0.5f;
				y += messageBlock;
			}
			l.firstItemTop = y + extra * 0.45f;
			l.itemHeight = T::kPauseButtonHeight;
			l.itemGap = T::kPauseButtonGap;
			l.itemLeft = cx - T::kPauseButtonWidth * 0.5f;
			l.itemRight = cx + T::kPauseButtonWidth * 0.5f;
			l.guideCenter = Vector2(cx, l.panelMax.y - 28.0f - T::kPauseGuideBlock * 0.5f + 10.0f);
			return l;
		}

		// 配置(上の ComputeLayoutBase)に、ボタンガイドのクリック範囲を足す。ガイドを描く配置(CenterList以外)で、ガイドのあるページだけ。
		ViewLayout ComputeLayoutNew(const MenuPage& page, Style style, int tab, int scroll)
		{
			ViewLayout l = ComputeLayoutBase(page, style, tab, scroll);
			if (!page.GuideAt(tab).empty() && style != Style::CenterList) {
				std::vector<Ui::GuideItem> guide;
				for (const GuideEntry& g : page.GuideAt(tab)) {
					guide.push_back(Ui::GuideItem{ GuideKeyLabel(g.key), g.text.c_str() });	// 描く名前は直前に入力した機械で替わる(段階4)
				}
				const int n = std::min(static_cast<int>(guide.size()), 8);
				Ui::GuideRect rects[8];
				Ui::LayoutButtonGuide(guide.data(), n, l.guideCenter, rects);
				for (int i = 0; i < n; ++i) {
					l.guideRects.push_back({ rects[i].min, rects[i].max });
				}
			}
			return l;
		}

		// ------------------------------------------------------------------ 設定の行・説明の描画(段階5a)
			bool HasNonAscii(const std::string& s)
			{
				for (unsigned char c : s) {
					if (c >= 0x80) return true;
				}
				return false;
			}

			// 現在の値の文字: valueText があればそれ、無ければ Toggle=choices[0/1]、Choice=choices[index]。
			std::string RowValueText(const MenuItem& item)
			{
				if (item.valueText) return item.valueText();
				if (item.kind == ItemKind::Toggle && item.choices.size() >= 2 && item.getBool) return item.choices[item.getBool() ? 1 : 0];
				if (item.kind == ItemKind::Choice && item.getIndex) {
					const int i = item.getIndex();
					if (i >= 0 && i < static_cast<int>(item.choices.size())) return item.choices[i];
				}
				return std::string();
			}

			// 設定の枠の「操作」タブ(Binding の行。段階5b): 列の見出し、行(ラベル+2つのセル)、スクロールの目印。
			// セル: 選ばれているセル=青の地+オレンジの枠、割り当て待ちのセル=オレンジで点滅+待ちの文字、選べないセル=灰色、重複=右上に赤い「重複」。
			void DrawBindingRows(const MenuPage& page, const ViewLayout& l, int cursor, int tab, const ViewOptions* vo)
			{
				namespace T = Ui::Theme;
				const std::vector<MenuItem>& rows = page.ItemsAt(tab);
				const int selectedCell = vo ? vo->cell : 0;
				const bool capturing = vo && vo->capturing;
				const int captureCell = vo ? vo->captureCell : 0;

				// 割り当て待ちの点滅(0.55〜1.0)。
				float blink = 1.0f;
				if (capturing) {
					const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
					blink = 0.775f + 0.225f * static_cast<float>(std::cos(seconds * 6.2831853 / static_cast<double>(T::kSettingsBindBlinkPeriod)));
				}

				// 列の見出し(文言はページの定義 page.bindingHeaders が持つ。このファイルには日本語の文字列を書かない:
				// MenuView.cpp は /execution-charset:utf-8 の設定が無いので、日本語のリテラルは Shift-JIS でビルドされて化ける)
				const ViewLayout::Rect* headerRects[2] = { &l.bindHeader0, &l.bindHeader1 };
				for (int h = 0; h < 2 && h < static_cast<int>(page.bindingHeaders.size()); ++h) {
					const std::string& headerText = page.bindingHeaders[h];
					Hud2D::TextStyle hs;
					hs.japanese = HasNonAscii(headerText);
					hs.bold = hs.japanese;
					hs.alpha = 0.85f;
					const ViewLayout::Rect& hr = *headerRects[h];
					Hud2D::DrawString(headerText.c_str(), Vector2((hr.min.x + hr.max.x) * 0.5f, (hr.min.y + hr.max.y) * 0.5f), T::kSettingsBindHeaderTextSize, hs, Hud2D::HAlign::Center, 0.5f);
				}

				for (size_t i = 0; i < rows.size() && i < l.geoms.size(); ++i) {
					const ViewLayout::ItemGeom& g = l.geoms[i];
					if (g.rect.max.x < 0.0f) {
						continue;	// スクロールで見えない行
					}
					const MenuItem& item = rows[i];
					const bool rowSelected = (static_cast<int>(i) == cursor);
					// 行の地: 選択中の行は薄い青+左端のオレンジの印。非選択は暗い地。
					if (rowSelected) {
						Hud2D::FillBoxGradientH(g.rect.min, g.rect.max, Hud2D::FromRgb(T::kBlue, 0.55f), Hud2D::FromRgb(T::kBlue, 0.20f));
						Hud2D::FillBox(g.rect.min, Vector2(g.rect.min.x + T::kSettingsRowAccentWidth, g.rect.max.y), Hud2D::FromRgb(T::kOrange, 1.0f));
					} else {
						Hud2D::FillBox(g.rect.min, g.rect.max, Hud2D::FromRgb(T::kDark, 0.55f));
					}
					Hud2D::TextStyle ls;
					ls.japanese = true;
					ls.bold = true;
					Hud2D::DrawString(item.label.c_str(), Vector2(g.rect.min.x + T::kSettingsRowTextPad, g.labelCenterY), T::kSettingsRowLabelSize, ls, Hud2D::HAlign::Left, 0.5f);

					for (int c = 0; c < item.cellCount && c < static_cast<int>(g.choices.size()); ++c) {
						const ViewLayout::Rect& r = g.choices[c];
						const bool cellEnabled = item.IsCellEnabled(c);
						const bool cellSelected = rowSelected && (c == selectedCell) && cellEnabled;
						const bool waiting = capturing && rowSelected && c == captureCell;
						const float alpha = cellEnabled ? 1.0f : 0.4f;
						// セルの地
						if (waiting) {
							Hud2D::FillBox(r.min, r.max, Hud2D::FromRgb(T::kOrange, 0.35f + 0.45f * blink));
							Hud2D::StrokeBox(r.min, r.max, Hud2D::FromRgb(T::kOrange, 0.5f + 0.5f * blink), 3.0f);
						} else if (cellSelected) {
							Hud2D::FillBox(r.min, r.max, Hud2D::FromRgb(T::kBlue, 0.92f));
							Hud2D::StrokeBox(r.min, r.max, Hud2D::FromRgb(T::kOrange, 1.0f), 3.0f);
						} else {
							Hud2D::FillBox(r.min, r.max, Hud2D::FromRgb(T::kSettingsBarTrack, 0.85f * alpha));
							Hud2D::StrokeBox(r.min, r.max, Hud2D::FromRgb(T::kBlue, 0.45f * alpha), 2.0f);
						}
						// セルの文字
						std::string text;
						if (waiting) {
							text = (c >= 0 && c < static_cast<int>(page.captureCellText.size())) ? page.captureCellText[c] : std::string();
						} else if (item.cellText) {
							text = item.cellText(c);
						}
						Hud2D::TextStyle cs;
						cs.japanese = HasNonAscii(text);
						cs.bold = cs.japanese;
						cs.alpha = alpha;
						Hud2D::DrawString(text.c_str(), Vector2((r.min.x + r.max.x) * 0.5f, (r.min.y + r.max.y) * 0.5f), T::kSettingsBindCellTextSize, cs, Hud2D::HAlign::Center, 0.5f);
						// 重複の印
						if (!waiting && cellEnabled && !page.duplicateText.empty() && item.cellDuplicate && item.cellDuplicate(c)) {
							Hud2D::TextStyle ds;
							ds.japanese = true;
							ds.bold = true;
							ds.outlineColor = Hud2D::FromRgb(T::kDark, 0.9f);
							ds.outlineWidth = 3.0f;
							// 赤い文字(kSettingsBindDuplicate)。縦は、縁取りを含めてセルの上端の内側に収まる位置(上端+縁取り+1px+文字の半分)。
							ds.topColor = Hud2D::FromRgb(T::kSettingsBindDuplicate, 1.0f);
							ds.bottomColor = ds.topColor;
							Hud2D::DrawString(page.duplicateText.c_str(), Vector2(r.max.x - 8.0f, r.min.y + ds.outlineWidth + 1.0f + T::kSettingsBindDuplicateSize * 0.5f), T::kSettingsBindDuplicateSize, ds, Hud2D::HAlign::Right, 0.5f);
						}
					}
				}

				// スクロールの目印(溝と、見えている範囲のつまみ)
				if (l.scrollTrack.max.x > l.scrollTrack.min.x && l.totalRows > 0 && l.visibleCount > 0 && l.visibleCount < l.totalRows) {
					Hud2D::FillBox(l.scrollTrack.min, l.scrollTrack.max, Hud2D::FromRgb(T::kSettingsBarTrack, 0.9f));
					const float h = l.scrollTrack.max.y - l.scrollTrack.min.y;
					const float t0 = h * static_cast<float>(l.firstVisible) / static_cast<float>(l.totalRows);
					const float t1 = h * static_cast<float>(l.firstVisible + l.visibleCount) / static_cast<float>(l.totalRows);
					Hud2D::FillBox(Vector2(l.scrollTrack.min.x, l.scrollTrack.min.y + t0), Vector2(l.scrollTrack.max.x, l.scrollTrack.min.y + t1), Hud2D::FromRgb(T::kOrange, 0.95f));
				}
			}

			void DrawSettingsRows(const MenuPage& page, const ViewLayout& l, int cursor, int tab, const ViewOptions* vo)
			{
				namespace T = Ui::Theme;
				const std::vector<MenuItem>& rows = page.ItemsAt(tab);
				if (l.bindingTab) {
					DrawBindingRows(page, l, cursor, tab, vo);
				}
				for (size_t i = 0; !l.bindingTab && i < rows.size() && i < l.geoms.size(); ++i) {
					const MenuItem& item = rows[i];
					const ViewLayout::ItemGeom& g = l.geoms[i];
					const bool selected = (static_cast<int>(i) == cursor);
					const bool enabled = item.IsEnabled();
					const float alpha = enabled ? 1.0f : 0.4f;

					// 行の地: 選択中は青のグラデーション+左端のオレンジの印。非選択は暗い地。
					if (selected) {
						Hud2D::FillBoxGradientH(g.rect.min, g.rect.max, Hud2D::FromRgb(T::kBlue, 0.92f), Hud2D::FromRgb(T::kBlue, 0.45f));
						Hud2D::FillBox(g.rect.min, Vector2(g.rect.min.x + T::kSettingsRowAccentWidth, g.rect.max.y), Hud2D::FromRgb(T::kOrange, 1.0f));
					} else {
						Hud2D::FillBox(g.rect.min, g.rect.max, Hud2D::FromRgb(T::kDark, 0.55f * alpha));
					}

					// ラベル
					Hud2D::TextStyle ls;
					ls.japanese = true;
					ls.bold = true;
					ls.alpha = alpha;
					const std::string valueText = RowValueText(item);
					// ラベルが幅に入らないときだけ文字を小さくする(2026-12-05。下限 kSettingsRowLabelMinSize)。入るラベル(今あるラベルはすべて)は今までと同じ大きさ。
					// 使える幅: ラベルの左端から、Toggle / Choice は ‹ の手前まで、Slider は右端の値の手前まで(それぞれ kSettingsRowLabelGap だけ空ける)。
					const float labelLeft = g.rect.min.x + T::kSettingsRowTextPad;
					float labelRight = g.rect.max.x - T::kSettingsRowTextPad;
					if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Choice) {
						labelRight = g.arrowLeft.min.x;
					} else if (item.kind == ItemKind::Slider) {
						labelRight -= Hud2D::MeasureString(valueText.c_str(), T::kSettingsRowValueSize, HasNonAscii(valueText)).x;
					}
					labelRight -= T::kSettingsRowLabelGap;
					float labelSize = T::kSettingsRowLabelSize;
					const float labelWidth = Hud2D::MeasureString(item.label.c_str(), labelSize, true, true).x;
					if (labelWidth > labelRight - labelLeft && labelWidth > 0.0f) {
						labelSize = std::max(T::kSettingsRowLabelMinSize, labelSize * (labelRight - labelLeft) / labelWidth);
					}
					Hud2D::DrawString(item.label.c_str(), Vector2(labelLeft, g.labelCenterY), labelSize, ls, Hud2D::HAlign::Left, 0.5f);

					if (item.kind == ItemKind::Slider) {
						// 値(右端)とバー
						Hud2D::TextStyle vs;
						vs.japanese = HasNonAscii(valueText);
						vs.alpha = alpha;
						Hud2D::DrawString(valueText.c_str(), Vector2(g.rect.max.x - T::kSettingsRowTextPad, g.labelCenterY), T::kSettingsRowValueSize, vs, Hud2D::HAlign::Right, 0.5f);
						float fraction = 0.0f;
						if (item.getFloat && item.maxValue > item.minValue) {
							fraction = std::clamp((item.getFloat() - item.minValue) / (item.maxValue - item.minValue), 0.0f, 1.0f);
						}
						Hud2D::FillBox(g.bar.min, g.bar.max, Hud2D::FromRgb(T::kSettingsBarTrack, 0.95f * alpha));
						const float fillRight = g.bar.min.x + (g.bar.max.x - g.bar.min.x) * fraction;
						if (fillRight > g.bar.min.x) {
							// 選択中はオレンジ寄り(青い行の地の上でも見える)、非選択は青
							Hud2D::FillBox(g.bar.min, Vector2(fillRight, g.bar.max.y), selected ? Hud2D::FromRgb(T::kOrange, alpha) : Hud2D::FromRgb(T::kBlue, alpha));
						}
					} else if (item.kind == ItemKind::Toggle || item.kind == ItemKind::Choice) {
						// ‹ 値 ›
						Hud2D::TextStyle as;
						as.alpha = alpha;
						const float cy = (g.rect.min.y + g.rect.max.y) * 0.5f;
						Hud2D::DrawString("<", Vector2((g.arrowLeft.min.x + g.arrowLeft.max.x) * 0.5f, cy), T::kSettingsRowValueSize, as, Hud2D::HAlign::Center, 0.5f);
						Hud2D::DrawString(">", Vector2((g.arrowRight.min.x + g.arrowRight.max.x) * 0.5f, cy), T::kSettingsRowValueSize, as, Hud2D::HAlign::Center, 0.5f);
						Hud2D::TextStyle vs;
						vs.japanese = HasNonAscii(valueText);
						vs.bold = vs.japanese;
						vs.alpha = alpha;
						Hud2D::DrawString(valueText.c_str(), Vector2((g.valueRect.min.x + g.valueRect.max.x) * 0.5f, cy), T::kSettingsRowLabelSize, vs, Hud2D::HAlign::Center, 0.5f);
					}
				}

				// 右の枠: 選択中の行の見出し(label)・オレンジの短い線・説明(\n で改行)。
				if (cursor >= 0 && cursor < static_cast<int>(rows.size())) {
					const MenuItem& item = rows[cursor];
					const float x = l.rightFrameMin.x + T::kSettingsDescPad;
					float y = l.rightFrameMin.y + T::kSettingsDescPad + T::kSettingsDescHeadingSize * 0.5f;
					Hud2D::TextStyle hs;
					hs.japanese = true;
					hs.bold = true;
					Hud2D::DrawString(item.label.c_str(), Vector2(x, y), T::kSettingsDescHeadingSize, hs, Hud2D::HAlign::Left, 0.5f);
					y += T::kSettingsDescHeadingSize * 0.5f + 14.0f;
					Hud2D::FillBox(Vector2(x, y), Vector2(x + T::kSettingsDescLineWidth, y + T::kSettingsDescLineThickness), Hud2D::FromRgb(T::kOrange, 1.0f));
					y += T::kSettingsDescLineThickness + 26.0f;
					Hud2D::TextStyle ds;
					ds.japanese = true;
					size_t start = 0;
					const bool capturingHere = vo && vo->capturing && l.bindingTab;
					static const std::string kEmptyText;
					const std::string& text = capturingHere ? ((vo->captureCell >= 0 && vo->captureCell < static_cast<int>(page.captureHint.size())) ? page.captureHint[vo->captureCell] : kEmptyText) : item.description;
					while (start <= text.size()) {
						size_t end = text.find('\n', start);
						if (end == std::string::npos) end = text.size();
						const std::string line = text.substr(start, end - start);
						if (!line.empty()) {
							Hud2D::DrawString(line.c_str(), Vector2(x, y + T::kSettingsDescLineHeight * 0.5f), T::kSettingsDescTextSize, ds, Hud2D::HAlign::Left, 0.5f);
							y += T::kSettingsDescLineHeight;
						} else {
							y += T::kSettingsDescLineHeight * 0.5f;	// 空行(段落の区切り。操作のタブの補足の前)は半分の高さ
						}
						if (end >= text.size()) break;
						start = end + 1;
					}
				}
			}

			// ------------------------------------------------------------------ 新しい見た目の描画(Ui部品)
		void DrawPageNew(const MenuPage& page, int cursor, Style requestedStyle, int tab = 0, int hoverGuide = -1, bool drawGuide = true, const ViewOptions* vo = nullptr)
		{
			namespace T = Ui::Theme;
			const Style style = EffectiveStyle(page, requestedStyle);
			const ViewLayout l = ComputeLayoutNew(page, style, tab, vo ? vo->scroll : 0);
			const float cx = Hud2D::kCanvasWidth * 0.5f;

			std::vector<Ui::GuideItem> guide;
			const std::vector<GuideEntry>& guideSource = (vo && vo->capturing && !page.captureGuide.empty()) ? page.captureGuide : page.GuideAt(tab);
			for (const GuideEntry& g : guideSource) {
				guide.push_back(Ui::GuideItem{ GuideKeyLabel(g.key), g.text.c_str() });	// 描く名前は直前に入力した機械で替わる(段階4)
			}
			const Vector2 guideCenter = l.guideCenter;

			if (style == Style::ScreenList || style == Style::SetupList || style == Style::KindList) {
				// セレクト・VS ボット設定・ゴール爆発の種類: 背景の飾り → ロゴの置き場所 → 見出し → ボタン → ガイド帯
				if (style == Style::ScreenList) {
					// セレクト(段階2b): 左側だけを暗くする(左端が濃く、右へ消える)。右側の車はそのまま。
					const Color dimLeft(0.0f, 0.055f, 0.133f, T::kSelectDimAlpha);	// kDark(0x000E22)
					const Color dimRight(0.0f, 0.055f, 0.133f, 0.0f);
					Hud2D::FillBoxGradientH(Vector2(0.0f, 0.0f), Vector2(T::kSelectDimWidth, Hud2D::kCanvasHeight), dimLeft, dimRight);
				}
				if (style != Style::KindList) {
					Ui::DrawSpeedLines();	// ゴール爆発の種類の画面は、右側がプレビューなので描かない
				}
				Ui::DrawGuideBand(Hud2D::kCanvasHeight - T::kGuideBandHeight, T::kGuideBandHeight);
				if (style == Style::ScreenList) {
					Ui::DrawLogo(Vector2(T::kLogoLeft, T::kLogoTop), T::kSelectLogoWidth);
				} else {
					// VS ボット設定: ロゴは無い(デザイン)。見出しの上に、青とオレンジの細い飾り線が画面の左端から伸びる。
					const Color blue = Hud2D::FromRgb(T::kBlue, 0.85f), blueEnd = Hud2D::FromRgb(T::kBlue, 0.0f);
					const Color orange = Hud2D::FromRgb(T::kOrange, 0.85f), orangeEnd = Hud2D::FromRgb(T::kOrange, 0.0f);
					// ゴール爆発の種類(KindList)は、見出しを上へ寄せたぶんだけ飾り線もずらす(VS ボット設定は0)。
					const float decoY = (style == Style::KindList) ? T::kKindDecoOffsetY : 0.0f;
					Hud2D::FillBoxGradientH(Vector2(0.0f, T::kSetupDecoBlueY + decoY), Vector2(T::kSetupDecoBlueLength, T::kSetupDecoBlueY + decoY + T::kSetupDecoBlueThickness), blue, blueEnd);
					Hud2D::FillBoxGradientH(Vector2(0.0f, T::kSetupDecoOrangeY + decoY), Vector2(T::kSetupDecoOrangeLength, T::kSetupDecoOrangeY + decoY + T::kSetupDecoOrangeThickness), orange, orangeEnd);
				}
				if (!page.heading.empty()) {
					Ui::DrawHeading(page.heading.c_str(), Vector2(T::kScreenHeadingX, l.headingCenterY), T::kScreenHeadingSize,
						Ui::HeadingKind::BrightBlue, Hud2D::HAlign::Left, T::kScreenHeadingSpacing);
				}
			} else if (style == Style::SettingsBox) {
				// 設定の枠: 箱 → 見出し(左) → タブ → 左右の枠(中身は空。段階5で作る)
				Ui::DrawCutBox(l.panelMin, l.panelMax, Ui::BoxKind::Blue);
				if (!page.heading.empty()) {
					Ui::DrawHeading(page.heading.c_str(), Vector2(l.panelMin.x + T::kSettingsPad, l.headingCenterY), T::kSettingsHeadingSize,
						Ui::HeadingKind::Metal, Hud2D::HAlign::Left);
				}
				for (size_t i = 0; i < page.tabs.size() && i < l.tabRects.size(); ++i) {
					Ui::ButtonDesc td;
					td.label = page.tabs[i].c_str();
					td.centered = true;
					td.state = (static_cast<int>(i) == tab) ? Ui::ButtonState::Selected : Ui::ButtonState::Normal;
					td.hover = (static_cast<int>(i) != tab) && vo && vo->hoverTab == static_cast<int>(i);	// 選ばれていないタブにマウスが乗っている
					Ui::DrawSlantButton(l.tabRects[i].first, l.tabRects[i].second, td);
				}
				const Color frameFill = Hud2D::FromRgb(T::kDark, T::kSettingsFrameAlpha);
				const Color frameLine = Hud2D::FromRgb(T::kBlue, 0.85f);
				Hud2D::FillBox(l.leftFrameMin, l.leftFrameMax, frameFill);
				Hud2D::StrokeBox(l.leftFrameMin, l.leftFrameMax, frameLine, T::kSettingsFrameLine);
				Hud2D::FillBox(l.rightFrameMin, l.rightFrameMax, frameFill);
				Hud2D::StrokeBox(l.rightFrameMin, l.rightFrameMax, frameLine, T::kSettingsFrameLine);
				DrawSettingsRows(page, l, cursor, tab, vo);
			} else if (style == Style::PauseBox) {
				Ui::DrawCutBox(l.panelMin, l.panelMax, page.message.empty() ? Ui::BoxKind::Blue : Ui::BoxKind::Orange);
				if (!page.heading.empty()) {
					Ui::DrawHeading(page.heading.c_str(), Vector2(cx, l.headingCenterY), T::kPauseHeadingSize, Ui::HeadingKind::Metal);
					Ui::DrawChevron(cx, l.chevronTopY, T::kChevronWidth);
				} else if (!page.title.empty()) {
					// 英語の見出しが無いページの日本語の見出し(従来の表示)。
					Hud2D::TextStyle ts;
					ts.japanese = true;
					ts.topColor = Hud2D::White();
					ts.bottomColor = Hud2D::FromRgb(Ui::Theme::kMetalShadow);
					ts.outlineColor = Hud2D::Blue(0.9f);
					ts.outlineWidth = 4.0f;
					Hud2D::DrawString(page.title.c_str(), Vector2(cx, l.titleCenterY), T::kPauseTitleSize, ts, Hud2D::HAlign::Center, 0.5f);
				}
				if (!page.message.empty()) {
					Hud2D::TextStyle ms;
					ms.japanese = true;
					Hud2D::DrawString(page.message.c_str(), Vector2(cx, l.messageCenterY), T::kPauseMessageSize, ms, Hud2D::HAlign::Center, 0.5f);
				}
			}

			for (int i = 0; style != Style::SettingsBox && i < static_cast<int>(page.items.size()); ++i) {
				const MenuItem& item = page.items[i];
				const bool enabled = item.IsEnabled();
				if (style == Style::SetupList && !item.sectionLabel.empty() && static_cast<int>(l.geoms.size()) > i && l.geoms[i].labelCenterY >= 0.0f) {
					Ui::DrawHeading(item.sectionLabel.c_str(), Vector2(T::kScreenHeadingX, l.geoms[i].labelCenterY), T::kSetupSectionLabelSize,
						Ui::HeadingKind::BrightBlue, Hud2D::HAlign::Left, T::kSetupSectionLabelSpacing);
				}
				if (item.kind == ItemKind::Choice && !item.choices.empty() && static_cast<int>(l.geoms.size()) > i) {
					// Choice の行: ラベル、横に並ぶ選択肢(選ばれている=青、無効=灰色)、選択中の選択肢の説明の1行。
					const ViewLayout::ItemGeom& g = l.geoms[i];
					const int current = item.getIndex ? item.getIndex() : 0;
					for (size_t k = 0; k < item.choices.size() && k < g.choices.size(); ++k) {
						Ui::ButtonDesc od;
						od.label = item.choices[k].c_str();
						od.centered = true;
						const int ki = static_cast<int>(k);
						if (!enabled || !item.IsChoiceEnabled(ki)) od.state = Ui::ButtonState::Disabled;
						else if (ki == current) od.state = (i == cursor) ? Ui::ButtonState::Selected : Ui::ButtonState::Chosen;
						else od.state = Ui::ButtonState::Normal;
						Ui::DrawSlantButton(g.choices[k].min, g.choices[k].max, od);
					}
					continue;
				}
				Ui::ButtonDesc desc;
				desc.label = item.label.c_str();
				desc.subLabel = item.subLabel.empty() ? nullptr : item.subLabel.c_str();
				desc.state = !enabled ? Ui::ButtonState::Disabled : (i == cursor ? Ui::ButtonState::Selected : (item.IsChosen() ? Ui::ButtonState::Chosen : Ui::ButtonState::Normal));
				// 左寄せ: セレクトのボタンと、VS ボット設定のモードの大きなボタン(試合開始は中央)
				desc.centered = (style != Style::ScreenList) && (style != Style::KindList) && !(style == Style::SetupList && !item.accent);
				desc.orange = item.accent;
				desc.keyIcon = item.keyIcon.empty() ? nullptr : GuideKeyLabel(item.keyIcon);	// リザルトの A → キーボードでは Enter(段階4)
				// NOTE: Choice 項目の専用の見た目は、設定ページを作るときに足す(今の画面に Choice は無い)。ここではラベルだけを描く。
				Ui::DrawSlantButton(l.ItemMin(i), l.ItemMax(i), desc);
			}

			if (drawGuide && !guide.empty() && style != Style::CenterList) {
				Ui::DrawButtonGuide(guide.data(), static_cast<int>(guide.size()), guideCenter, hoverGuide);
			}
		}
	}

	ViewLayout ComputeLayout(const MenuPage& page, Style style, int tab, int scroll)
	{
		return ComputeLayoutNew(page, EffectiveStyle(page, style), tab, scroll);
	}

	int HitTest(const MenuPage& page, const Vector2& pointer, Style style, int tab, int scroll)
	{
		// 当たり判定は、斜めのボタンでも外接矩形のまま(描画と同じ配置を使う)。
		const ViewLayout l = ComputeLayout(page, style, tab, scroll);
		const int rowCount = static_cast<int>(page.tabs.empty() ? page.items.size() : page.ItemsAt(tab).size());
		for (int i = 0; i < rowCount; ++i) {
			const Vector2 a = l.ItemMin(i);
			const Vector2 b = l.ItemMax(i);
			if (pointer.x >= a.x && pointer.x <= b.x && pointer.y >= a.y && pointer.y <= b.y) {
				return i;
			}
		}
		return -1;
	}

	const char* GuideKeyLabel(const std::string& action, int device)
	{
		const InputDevice::Kind kind = (device == 0) ? InputDevice::Kind::Keyboard : (device == 1) ? InputDevice::Kind::Pad : InputDevice::Current();
		if (kind == InputDevice::Kind::Pad) {
			if (action == "Esc") return "START";	// 割り当て待ちの取り消し(コントローラーでは Start が取り消す。B は割り当ての候補)
			return action.c_str();
		}
		if (action == "A") return "Enter";
		if (action == "B") return "Esc";
		if (action == "LB") return "Q";
		if (action == "RB") return "E";
		return action.c_str();	// "X" → X、"Esc" → Esc
	}
	int HitTestGuide(const MenuPage& page, const Vector2& pointer, Style style, int tab)
	{
		const ViewLayout l = ComputeLayout(page, style, tab);
		for (int i = 0; i < static_cast<int>(l.guideRects.size()); ++i) {
			const ViewLayout::Rect& r = l.guideRects[i];
			if (pointer.x >= r.min.x && pointer.x <= r.max.x && pointer.y >= r.min.y && pointer.y <= r.max.y) {
				return i;
			}
		}
		return -1;
	}

	int HitTestTab(const MenuPage& page, const Vector2& pointer, Style style, int tab)
	{
		if (page.tabs.empty()) {
			return -1;
		}
		const ViewLayout l = ComputeLayout(page, style, tab);
		for (int i = 0; i < static_cast<int>(l.tabRects.size()); ++i) {
			const Vector2& mn = l.tabRects[i].first;
			const Vector2& mx = l.tabRects[i].second;
			if (pointer.x >= mn.x && pointer.x <= mx.x && pointer.y >= mn.y && pointer.y <= mx.y) {
				return i;
			}
		}
		return -1;
	}

	float HitTestBar(const MenuPage& page, int index, const Vector2& pointer, int tab, int scroll)
	{
		const ViewLayout l = ComputeLayout(page, Style::SettingsBox, tab, scroll);
		if (index < 0 || index >= static_cast<int>(l.geoms.size())) {
			return -1.0f;
		}
		const ViewLayout::ItemGeom& g = l.geoms[index];
		if (g.bar.max.x <= g.bar.min.x) {
			return -1.0f;
		}
		if (pointer.x < g.barBand.min.x || pointer.x > g.barBand.max.x || pointer.y < g.barBand.min.y || pointer.y > g.barBand.max.y) {
			return -1.0f;
		}
		return std::clamp((pointer.x - g.bar.min.x) / (g.bar.max.x - g.bar.min.x), 0.0f, 1.0f);
	}

	float BarFractionAt(const MenuPage& page, int index, const Vector2& pointer, int tab, int scroll)
	{
		const ViewLayout l = ComputeLayout(page, Style::SettingsBox, tab, scroll);
		if (index < 0 || index >= static_cast<int>(l.geoms.size())) {
			return -1.0f;
		}
		const ViewLayout::ItemGeom& g = l.geoms[index];
		if (g.bar.max.x <= g.bar.min.x) {
			return -1.0f;
		}
		return std::clamp((pointer.x - g.bar.min.x) / (g.bar.max.x - g.bar.min.x), 0.0f, 1.0f);
	}

	int HitTestArrow(const MenuPage& page, int index, const Vector2& pointer, int tab, int scroll)
	{
		const ViewLayout l = ComputeLayout(page, Style::SettingsBox, tab, scroll);
		if (index < 0 || index >= static_cast<int>(l.geoms.size())) {
			return 0;
		}
		const ViewLayout::ItemGeom& g = l.geoms[index];
		const auto inside = [&pointer](const ViewLayout::Rect& r) {
			return r.max.x > r.min.x && pointer.x >= r.min.x && pointer.x <= r.max.x && pointer.y >= r.min.y && pointer.y <= r.max.y;
		};
		if (inside(g.arrowLeft)) return -1;
		if (inside(g.arrowRight)) return +1;
		return 0;
	}

	int HitTestChoice(const MenuPage& page, const Vector2& pointer, Style style, int tab, int scroll)
	{
		const ViewLayout l = ComputeLayout(page, style, tab, scroll);
		const int item = HitTest(page, pointer, style, tab, scroll);
		if (item < 0 || (page.ItemsAt(tab)[item].kind != ItemKind::Choice && page.ItemsAt(tab)[item].kind != ItemKind::Binding) || static_cast<int>(l.geoms.size()) <= item) {
			return -1;
		}
		const std::vector<ViewLayout::Rect>& rects = l.geoms[item].choices;
		for (int k = 0; k < static_cast<int>(rects.size()); ++k) {
			if (pointer.x >= rects[k].min.x && pointer.x <= rects[k].max.x && pointer.y >= rects[k].min.y && pointer.y <= rects[k].max.y) {
				return k;
			}
		}
		return -1;
	}

	void FillSettingsPointerInfo(MenuInput& input, const MenuPage& page, int cursor, int tab, int scroll)
	{
		if (page.tabs.empty()) {
			return;
		}
		const std::vector<MenuItem>& rows = page.ItemsAt(tab);
		if (input.hoverIndex >= 0 && input.hoverIndex < static_cast<int>(rows.size())) {
			input.hoverBarFrac = HitTestBar(page, input.hoverIndex, input.pointer, tab, scroll);
			input.hoverArrow = HitTestArrow(page, input.hoverIndex, input.pointer, tab, scroll);
		}
		if (cursor >= 0 && cursor < static_cast<int>(rows.size()) && rows[cursor].kind == ItemKind::Slider) {
			input.cursorBarFrac = BarFractionAt(page, cursor, input.pointer, tab, scroll);
		}
	}

	void Draw(const MenuPage& page, int cursor)
	{
		Draw(&page, cursor, ViewOptions());
	}

	void Draw(const MenuPage* pagePtr, int cursor, const ViewOptions& options)
	{
		const Hud2D::Layer previousLayer = Hud2D::GetLayer();
		Hud2D::SetLayer(Hud2D::Layer::Foreground);

		if (options.background) {
			options.background();
		}

		// 暗転: 画面全体(16:9以外の余白も含む)。
		if (options.dim) {
			Hud2D::FillScreen(Color(0.0f, 0.0f, 0.0f, kDimAlpha));
		}

		if (!pagePtr || !options.panel) {
			Hud2D::SetLayer(previousLayer);
			return;
		}

		if (!pagePtr->tabs.empty() && options.parentPage) {
			// 設定の枠: 親ページ(セレクト・ポーズ)を先に描き、暗くしてから、設定の箱を重ねる。
			DrawPageNew(*options.parentPage, options.parentCursor, options.style, 0, -1, false);	// 親のボタンガイドは描かない(一番上のページのガイドだけ)
			Hud2D::FillScreen(Color(0.0f, 0.0f, 0.0f, Ui::Theme::kSettingsUnderDim));
		}
		DrawPageNew(*pagePtr, cursor, options.style, options.tab, options.hoverGuide, true, &options);

		Hud2D::SetLayer(previousLayer);
	}

} // namespace Menu
