#include "VsBotSetupScene.h"
#include "SelectScene.h"
#include "TitleScene.h"
#include "../system/SceneClassFactory.h"
#include "../system/DebugUI.h"
#include "../system/scenemanager.h"
#include "../gameplay/GameMode.h"
#include "../sound/SoundSystem.h"
#include "../gameplay/MenuStage.h"
#include "../system/Hud2D.h"
#include "../ui/UiParts.h"
#include "LoadingScreen.h"
#include <algorithm>
#include <cstdio>

// このファイルは日本語の文字列(画面に出すラベル)を持つので、Game.vcxproj で /execution-charset:utf-8 と PCH なしの設定を付けている。

// "VsBotSetupScene" という文字列で SceneManager::SetCurrentScene() から生成できるように登録する
REGISTER_CLASS(VsBotSetupScene)

namespace {
	const char* const kPageSetup = "setup";
	// 項目の番号(並びの順。上下のカーソルの順番): チーム人数・プレイ・観戦・試合開始。
	constexpr int kItemPlay = 1;
	constexpr int kItemSpectate = 2;
	constexpr int kItemStart = 3;
}

namespace {
	// (2026-12-16、⑧ H)人数とモードの覚え(保存しない、起動している間だけ)。画面で選び直すたびと、試合をやめて戻るときに書く。
	int g_rememberedTeam = 0;	// 0=1v1、1=2v2、2=3v3
	int g_rememberedMode = 0;	// 0=プレイ、1=観戦
	bool g_cursorOnStart = false;	// 次の init でカーソルを「試合開始」に置く(試合をやめて戻ったとき。1回だけ使って消す)
}

void VsBotSetupScene::ReturnFromMatch(int teamSize, bool spectate)
{
	g_rememberedTeam = std::clamp(teamSize, 1, 3) - 1;
	g_rememberedMode = spectate ? 1 : 0;
	g_cursorOnStart = true;
	SelectScene::EnterMenuScreen("VsBotSetupScene", static_cast<int>(MenuStage::Screen::VsBotSetup));	// 入るときのフェード(E)と画面名。F の寄りは使わない
}

void VsBotSetupScene::init()
{
	// 前回の人数とモード(起動している間だけ覚える。2026-12-16、⑧ H)。
	m_teamIndex = std::clamp(g_rememberedTeam, 0, 2);
	m_modeIndex = (g_rememberedMode == 1) ? 1 : 0;

	Menu::MenuPage page;
	page.id = kPageSetup;
	page.title = "VS ボット設定";
	page.heading = "VS BOT";
	page.guide = { { "A", "決定" }, { "B", "戻る" } };
	page.persistentRoot = true;	// 画面なので、Esc/Bで閉じない(キャンセルは cancelledAtRoot で受けてセレクトへ戻る)
	{
		Menu::MenuItem team;
		team.kind = Menu::ItemKind::Choice;
		team.label = "チーム人数";
		team.sectionLabel = "TEAM SIZE";
		team.choices = { "1v1", "2v2", "3v3" };
		team.getIndex = [this]() { return m_teamIndex; };
		team.setIndex = [this](int i) { m_teamIndex = i; g_rememberedTeam = i; };
		page.items.push_back(team);

		// モード: 縦に並ぶ大きなボタン2つ(ラジオボタンの動き。決定でそのモードを選ぶ。選ばれている方は、カーソルが別の行にあっても青い地)。
		Menu::MenuItem play;
		play.label = "プレイ";
		play.subLabel = "青チームで参加";
		play.sectionLabel = "MODE";
		play.onConfirm = [this]() { m_modeIndex = 0; g_rememberedMode = 0; };
		play.isChosen = [this]() { return m_modeIndex == 0; };
		// 右で横の「試合開始」へ(2026-12-15)。左は今までどおり何もしない。
		play.rightTo = []() { return kItemStart; };
		page.items.push_back(play);

		Menu::MenuItem spectate;
		spectate.label = "観戦";
		spectate.subLabel = "ボットだけの試合を見る";
		spectate.onConfirm = [this]() { m_modeIndex = 1; g_rememberedMode = 1; };
		spectate.isChosen = [this]() { return m_modeIndex == 1; };
		spectate.rightTo = []() { return kItemStart; };
		page.items.push_back(spectate);

		Menu::MenuItem start;
		start.label = "試合開始";
		start.accent = true;
		// 左で、今選ばれているモードの行(プレイ / 観戦)へ戻る(2026-12-15)。右は今までどおり何もしない。
		start.leftTo = [this]() { return m_modeIndex == 1 ? kItemSpectate : kItemPlay; };
		start.onConfirm = [this]() {
			GameModeState& state = GameModeState::GetInstance();
			state.SetMode(GameMode::VsBot);
			state.SetTeamSize(m_teamIndex + 1);
			state.SetPlayStyle(m_modeIndex == 1 ? VsBotPlayStyle::Spectate : VsBotPlayStyle::Play);
			LoadingScreen::EnterArena();	// 窓のある起動ではロード画面(LoadingScene)を通る。ヘッドレスは今までどおり直接 ArenaScene
		};
		page.items.push_back(start);
	}
	page.defaultCursor = g_cursorOnStart ? kItemStart : 0;	// 試合をやめて戻ったときは「試合開始」(もう1試合を始めやすく)
	g_cursorOnStart = false;
	m_menu.AddPage(page);
	m_menu.SetStyle(Menu::Style::SetupList);
	m_menu.SetBackground([this]() { DrawBackground(); });
	m_menu.Open(kPageSetup);

	// 背景(アリーナ。常駐のMenuStageを3画面で使い回す)。保存値(Arena.ini / Backdrop.ini)を次のDrawで読み直す。
	MenuStage::Get().MarkSettingsStale();
#ifdef _DEBUG
	MenuStage::RegisterDebugPanel();
	TitleScene::RegisterMenuTuningWindows();	// メニューバーの Tuning → ウインドウ「Menu Flow」(2026-12-16)
#endif

	// NOTE: TitleScene::init()と同じ理由で、DebugUI::RedistHUDFunction経由で描画している。
	// 入るときのフェードと大きな薄い画面名(2026-12-16、⑥の段階2=E。MenuStage::DrawScreenHud)。
	DebugUI::RedistHUDFunction([this]() { MenuStage::Get().DrawScreenHud(MenuStage::Screen::VsBotSetup, [this]() { m_menu.Draw(); }); });
}

void VsBotSetupScene::DrawBackground() const
{
	namespace T = Ui::Theme;
	const Color dark(0.0f, 0.055f, 0.133f, 1.0f);	// kDark(0x000E22)
	const auto withA = [&](float a) { return Color(dark.x, dark.y, dark.z, a); };

	// 暗くするのは、左のメニューの下と、右のメンバー表の下だけ(全体は暗くしない)。
	Hud2D::FillBoxGradientH(Vector2(0.0f, 0.0f), Vector2(T::kSetupLeftDimWidth, Hud2D::kCanvasHeight), withA(T::kSetupDimAlpha), withA(0.0f));
	Hud2D::FillBoxGradientH(Vector2(T::kSetupRightDimStart, 0.0f), Vector2(T::kSetupRightDimFull, Hud2D::kCanvasHeight), withA(0.0f), withA(T::kSetupDimAlpha));
	Hud2D::FillBox(Vector2(T::kSetupRightDimFull, 0.0f), Vector2(Hud2D::kCanvasWidth, Hud2D::kCanvasHeight), withA(T::kSetupDimAlpha));

	// メンバー表: 人数に合わせて行が増える。プレイなら青の先頭が「あなた」、ほかは「ボット N」(青、オレンジの順に番号)。観戦なら全員ボット。
	const int size = m_teamIndex + 1;
	const bool play = (m_modeIndex == 0);
	char names[6][32];
	int botNumber = 1;
	for (int i = 0; i < size * 2; ++i) {
		if (play && i == 0) {
			std::snprintf(names[i], sizeof(names[i]), "あなた");
		} else {
			std::snprintf(names[i], sizeof(names[i]), "ボット %d", botNumber++);
		}
	}
	char title[16];
	std::snprintf(title, sizeof(title), "%d ON %d", size, size);
	Ui::MemberTableDesc desc;
	desc.title = title;
	desc.blueCount = size;
	desc.orangeCount = size;
	for (int i = 0; i < size; ++i) {
		desc.blueNames[i] = names[i];
		desc.orangeNames[i] = names[size + i];
	}
	Ui::DrawMemberTable(desc);
}

void VsBotSetupScene::update(uint64_t deltaMicroseconds)
{
	MenuStage::Get().AdvanceScreenFade(static_cast<float>(deltaMicroseconds * 1e-6));	// 入るときのフェードの時刻(段階2=E)
	const Menu::MenuUpdateResult result = m_menu.Update();
	if (result.cancelledAtRoot) {
		// キャンセル(B / Esc): セレクトへ戻る。セレクトのカーソルは「VS ボット」にする(戻る音は、ここで鳴らす)。
		Sound::PlayUi(Sound::UiSound::Back);
		SelectScene::RememberCursor(SelectScene::kItemVsBot);
		SelectScene::ReturnToSelect();	// 戻るときの寄り(2026-12-16)を始めてからセレクトへ
		return;
	}
#ifdef _DEBUG
	MenuStage::ApplyDebugRequest();	// 調整パネルの「リザルトを開く」ボタン(Debugだけ)
#endif
}

void VsBotSetupScene::draw(uint64_t /*deltaMicroseconds*/)
{
	// 背景の3Dアリーナ(Hud2Dの表示はこの後、ImGuiのフレームで重なる)。
	MenuStage::Get().Draw(MenuStage::Screen::VsBotSetup);
}

void VsBotSetupScene::dispose()
{
	MenuStage::Get().Release();	// 2回呼んでも安全。終了時に全シーンのdispose()から呼ばれ、Renderer::Disposeより先にGPU資源を解放する
}
