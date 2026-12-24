#include "SettingsPages.h"
#include <cmath>
#include <cstdio>
#include "SettingsStore.h"
#include "../system/InputBindingStore.h"
#include "../system/InputBindings.h"
#include "../ui/UiTheme.h"

// このファイルは日本語の文字列(タブ・行の名前・説明・ボタンガイドの文言)を持つので、Game.vcxproj で /execution-charset:utf-8 と PCH なしの設定を付けている
// (付けないと、文字列がShift-JISでコンパイルされ、Hud2D(ImGui)で文字化けする)。
// 画面に出す漢字は Hud2D.cpp の BuildJapaneseRanges の kanji[] に焼いてある字だけ描ける。ここに新しい漢字を足したら、そちらにも足すこと。

namespace Menu {

	const char* const kSettingsPageId = "settings";
	const char* const kSettingsResetPageId = "settings_reset";

	namespace {
		int s_resetTab = 0;		// X を押したタブ(確認ページの「戻す」が使う)

		using SettingsStore::Row;

		// 値の見せ方。数字と単位はASCIIだけ(Russo One で描くため。度の記号は使わず "deg")。
		std::string FormatDeg(float v) { char b[32]; std::snprintf(b, sizeof(b), "%d deg", static_cast<int>(std::lround(v))); return b; }
		std::string FormatUu(float meters) { char b[32]; std::snprintf(b, sizeof(b), "%d uu", static_cast<int>(std::lround(meters * 100.0f))); return b; }
		std::string FormatFixed2(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.2f", v); return b; }
		std::string FormatFixed1(float v) { char b[32]; std::snprintf(b, sizeof(b), "%.1f", v); return b; }
		std::string FormatPercent(float v) { char b[32]; std::snprintf(b, sizeof(b), "%d %%", static_cast<int>(std::lround(v * 100.0f))); return b; }

		// メニューに出す Xbox のボタン名(短く)。トリガーは LT / RT。
		std::string XboxButtonShortName(int button)
		{
			switch (button) {
			case kXboxBindLeftTrigger:           return "LT";
			case kXboxBindRightTrigger:          return "RT";
			case XINPUT_GAMEPAD_DPAD_UP:         return "十字↑";
			case XINPUT_GAMEPAD_DPAD_DOWN:       return "十字↓";
			case XINPUT_GAMEPAD_DPAD_LEFT:       return "十字←";
			case XINPUT_GAMEPAD_DPAD_RIGHT:      return "十字→";
			case XINPUT_GAMEPAD_START:           return "Start";
			case XINPUT_GAMEPAD_BACK:            return "Back";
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

		MenuItem MakeSliderRow(Row row, const char* label, const char* description, std::string (*format)(float))
		{
			const SettingsStore::RowInfo& info = SettingsStore::Info(row);
			MenuItem item;
			item.kind = ItemKind::Slider;
			item.label = label;
			item.description = description;
			item.minValue = info.minValue;
			item.maxValue = info.maxValue;
			item.step = info.step;
			item.getFloat = [row]() { return SettingsStore::Get(row); };
			item.setFloat = [row](float v) { SettingsStore::Set(row, v); };
			item.valueText = [row, format]() { return format(SettingsStore::Get(row)); };
			item.isDefault = [row]() { return std::fabs(SettingsStore::Get(row) - SettingsStore::Default(row)) < 1.0e-6f; };
			return item;
		}
	}

	MenuPage MakeSettingsPage()
	{
		MenuPage page;
		page.id = kSettingsPageId;
		page.heading = "SETTINGS";
		page.tabs = { "カメラ", "操作", "サウンド", "グラフィック", "アシスト" };	// タブの幅はタブの数から決まる(MenuView。最大 kSettingsTabWidth)
		// A=調整(左右・バーで動かす行の決定)、X=このタブを初期値に戻す、B=戻る、LB/RB=タブ。LB と RB は別々の項目(クリックでそれぞれ前・次のタブ)。
		page.guide = { { "A", "調整" }, { "X", "このタブを初期値に戻す" }, { "B", "戻る" }, { "LB", "前のタブ" }, { "RB", "次のタブ" } };
		page.resetPageId = kSettingsResetPageId;
		page.onReset = [](int tab) { s_resetTab = tab; };

		// 説明文の改行(\n)は手で入れる(MenuView は自動で折り返さない)。右の説明欄の1行に入る全角の文字数は、カメラ・サウンドのタブで約37文字、
		// 操作のタブ(左の枠が広い)で約22文字(30px の全角が約20仮想px。2026-11-18の撮影から)。1行をできるだけ使い、句点・読点のあとで改行する
		// (「。」「、」「」」を行の頭に置かない)。空行(\n\n)は MenuView が半分の高さで描く。

		// カメラのタブ(順番がカーソルの順番)。
		std::vector<MenuItem> camera;
		camera.push_back(MakeSliderRow(Row::CamFov, "視野角",
			"画面に映る範囲の広さです。大きいほど広く見え、\n小さいほど中央のものが大きく見えます。", FormatDeg));
		camera.push_back(MakeSliderRow(Row::CamDistance, "距離",
			"カメラが車からどれだけ離れるかです。数字が大きいほど、\n車が小さく見えます。", FormatUu));
		camera.push_back(MakeSliderRow(Row::CamHeight, "高さ",
			"カメラの高さです。見やすい高さに合わせてください。", FormatUu));
		camera.push_back(MakeSliderRow(Row::CamAngle, "角度",
			"カメラの上下の向きです。試合で見やすい角度に合わせてください。", FormatDeg));
		camera.push_back(MakeSliderRow(Row::CamStiffness, "追従の固さ",
			"車の動きにカメラがどれだけ素早くついていくかです。\n主にカーカムで効きます。", FormatFixed2));
		camera.push_back(MakeSliderRow(Row::CamSwivel, "見回しの速さ",
			"右スティックやマウスで見回すときの速さです。", FormatFixed1));

		// 操作のタブ(キーの割り当て。段階5b)。1行に2つのセル(キーボード / Xbox)。順番は InputBindingStore の行の順番。
		std::vector<MenuItem> controls;
		{
			struct Spec { const char* label; const char* supplement; };
			static const Spec kSpecs[InputBindingStore::kRowCount] = {
				{ "アクセル", "前に進みます。" },
				{ "ブレーキ・バック", "ブレーキと、後ろへ進むときに使います。" },
				{ "ステアリング左", "キーボードだけです。\nXbox は左スティックで固定です。" },
				{ "ステアリング右", "キーボードだけです。\nXbox は左スティックで固定です。" },
				{ "ジャンプ", "ジャンプ・2段目・フリップに使います。" },
				{ "ブースト", "押している間、ブーストを使います。" },
				{ "パワースライド", "押している間、車が横に滑ります。" },
				{ "ボールカメラ", "ボールカメラとカーカメラを切り替えます。" },
				{ "エアロール", "押しながら左右に入れると、\n空中で車がロールします。" },
				{ "エアロール左", "押している間、空中で左へロールします。" },
				{ "エアロール右", "押している間、空中で右へロールします。" },
			};
			// 1行目「「○○」に使うキーとボタンです。」は、操作の名前が8文字以上(「ブレーキ・バック」)だと約22文字の幅に収まらないので、「使う」のあとで改行する。
			auto CharCount = [](const char* utf8) { int n = 0; for (const char* p = utf8; *p; ++p) { if ((static_cast<unsigned char>(*p) & 0xC0) != 0x80) ++n; } return n; };
			for (int row = 0; row < InputBindingStore::kRowCount; ++row) {
				MenuItem item;
				item.kind = ItemKind::Binding;
				item.label = kSpecs[row].label;
				item.description = std::string("「") + kSpecs[row].label + (CharCount(kSpecs[row].label) >= 8 ? "」に使う\nキーとボタンです。" : "」に使うキーとボタンです。")
					+ "\nA で割り当て直します。\n\n" + kSpecs[row].supplement;
				item.cellCount = 2;
				item.cellText = [row](int cell) -> std::string {
					if (cell == InputBindingStore::kCellKeyboard) {
						return GetKeyDisplayName(InputBindingStore::GetKey(row));
					}
					return InputBindingStore::HasXboxCell(row) ? XboxButtonShortName(InputBindingStore::GetXbox(row)) : std::string("左スティック(固定)");
				};
				item.cellEnabled = [row](int cell) { return cell != InputBindingStore::kCellXbox || InputBindingStore::HasXboxCell(row); };
				item.cellDuplicate = [row](int cell) { return InputBindingStore::IsDuplicate(row, cell); };
				item.cellAssign = [row](int cell, int code) {
					const bool ok = (cell == InputBindingStore::kCellKeyboard) ? InputBindingStore::AssignKey(row, code) : InputBindingStore::AssignXbox(row, code);
					if (ok) {
						SettingsStore::MarkControlsChanged();
					}
					return ok;
				};
				controls.push_back(item);
			}
		}

		// サウンドのタブ。
		std::vector<MenuItem> sound;
		sound.push_back(MakeSliderRow(Row::SndMaster, "全体",
			"すべての音の大きさです。", FormatPercent));
		sound.push_back(MakeSliderRow(Row::SndBgm, "BGM",
			"メニューの画面の音楽の大きさです。試合中は鳴りません。", FormatPercent));
		sound.push_back(MakeSliderRow(Row::SndSfx, "ゲーム中の効果音",
			"試合中の効果音の大きさです。ポーズ中は鳴りません。", FormatPercent));
		sound.push_back(MakeSliderRow(Row::SndUi, "メニューの効果音",
			"メニューを操作するときの音の大きさです。", FormatPercent));

		// グラフィックのタブ(2026-12-01)。影の品質(Choice)。値は RenderSettings の ShadowQuality(Render.ini の1行。保存は SettingsStore の遅延保存)。
		std::vector<MenuItem> graphics;
		{
			MenuItem item;
			item.kind = ItemKind::Choice;
			item.label = "影";
			item.description = "車とボールの影を床に映します。高いほどくっきり見えますが、重くなります。";
			item.choices = { "オフ", "低", "中", "高" };
			item.getIndex = []() { return static_cast<int>(std::lround(SettingsStore::Get(Row::GfxShadow))); };
			item.setIndex = [](int index) { SettingsStore::Set(Row::GfxShadow, static_cast<float>(index)); };
			item.isDefault = []() { return std::fabs(SettingsStore::Get(Row::GfxShadow) - SettingsStore::Default(Row::GfxShadow)) < 1.0e-6f; };
			graphics.push_back(item);
		}

		// アシストのタブ(2026-12-05)。アシストごとのオン・オフ(Toggle。左=オフ・右=オン・A で切り替え)。値は AssistSystem の Enabled
		// (SettingsStore → assist/AssistSettings)。保存は Assist.ini の「<アシスト名>/Enabled」の行だけ(遅延保存はほかのタブと同じ)。
		// 画面に出すアシストはこの表だけで決まる(表に無いアシスト=NoopAssist などは出さない)。アシストを足すときは、SettingsStore の行と、この表に1行足す。
		// 強さ(Strength)・対象(Target)・全体のオン・オフ(Master)は出さない(ユーザー決定)。
		std::vector<MenuItem> assist;
		{
			struct Spec { Row row; const char* label; const char* description; };
			static const Spec kSpecs[] = {
				{ Row::AstSteerSlow, "ハンドル操作のスローダウン",
					"ボールの方を向いて走っているとき、ボールからそれる向きの\nハンドル操作の効きを小さくして、ボールに当てやすくします。\n\n"
					"それる向きへしばらく押したままにすると、ふだんの効き方に戻ります。\n床の上を前に走っているときだけ効きます。\n空中・壁の上・パワースライド中は効きません。" },
			};
			for (const Spec& spec : kSpecs) {
				const Row row = spec.row;
				MenuItem item;
				item.kind = ItemKind::Toggle;
				item.label = spec.label;
				item.description = spec.description;
				item.choices = { "オフ", "オン" };	// Toggle は choices[0]=偽、choices[1]=真
				item.getBool = [row]() { return SettingsStore::Get(row) > 0.5f; };
				item.setBool = [row](bool on) { SettingsStore::Set(row, on ? 1.0f : 0.0f); };
				item.isDefault = [row]() { return std::fabs(SettingsStore::Get(row) - SettingsStore::Default(row)) < 1.0e-6f; };
				assist.push_back(item);
			}
		}

		page.tabItems = { camera, controls, sound, graphics, assist };

		// 操作タブだけ、A の説明が「割り当て直し」(ほかは「調整」)。ボタン名の並びは page.guide と同じ。
		page.tabGuide = { {}, { { "A", "割り当て直し" }, { "X", "このタブを初期値に戻す" }, { "B", "戻る" }, { "LB", "前のタブ" }, { "RB", "次のタブ" } }, {}, {}, {} };
		page.bindingVisibleRows = Ui::Theme::kSettingsBindVisibleRows;
		// 割り当て待ち: 待ちのセルの文字・右の枠の案内・ボタンガイド(Esc の取り消しだけ)。Xbox の B は取り消しではなく候補。
		page.captureCellText = { "キー待ち…", "ボタン待ち…" };
		page.captureHint = { "割り当てるキーを押してください", "割り当てるボタンを押してください" };
		page.captureGuide = { { "Esc", "取り消し" } };
		page.bindingHeaders = { "キーボード", "Xbox" };	// 列の見出し(MenuView が描く)
		page.duplicateText = "重複";						// 重複したセルの赤い印
		return page;
	}

	MenuPage MakeSettingsResetPage()
	{
		// 「このタブを初期値に戻す」の確認。初期カーソルは「キャンセル」。B / Esc / 右クリックで1つ戻る=キャンセル。
		MenuPage page;
		page.id = kSettingsResetPageId;
		page.title = "初期値に戻しますか？";
		page.message = "このタブの設定を、すべて初期値に戻します。";
		page.defaultCursor = 0;
		page.guide = { { "A", "決定" }, { "B", "戻る" } };
		MenuItem cancel;
		cancel.kind = ItemKind::Button;
		cancel.label = "キャンセル";
		cancel.popAfterConfirm = true;
		page.items.push_back(cancel);
		MenuItem yes;
		yes.kind = ItemKind::Button;
		yes.label = "戻す";
		yes.onConfirm = []() { SettingsStore::ResetTab(s_resetTab); };
		yes.popAfterConfirm = true;
		page.items.push_back(yes);
		return page;
	}

} // namespace Menu
