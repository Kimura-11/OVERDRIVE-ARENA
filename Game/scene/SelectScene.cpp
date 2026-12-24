#include "SelectScene.h"
#include "../system/SceneClassFactory.h"
#include "../system/DebugUI.h"
#include "../system/Hud2D.h"
#include "../system/scenemanager.h"
#include "../Application.h"
#include "../gameplay/GameMode.h"
#include "../sound/SoundSystem.h"
#include "../sound/SoundRegistry.h"
#include "../menu/SettingsPages.h"
#include "../gameplay/MenuStage.h"
#include "../ui/UiParts.h"
#include "LoadingScreen.h"
#include "TitleIntro.h"
#include "TitleScene.h"
#include "../AppConfig.h"
#include "../menu/MenuInput.h"
#include "../system/InputManager.h"
#include <cstring>

// このファイルは日本語の文字列(画面に出すラベル)を持つので、Game.vcxproj で /execution-charset:utf-8 と PCH なしの設定を付けている。

// "SelectScene" という文字列で SceneManager::SetCurrentScene() から生成できるように登録する
REGISTER_CLASS(SelectScene)

namespace {
	const char* const kPageRoot = "root";
	const char* const kPageQuitConfirm = "quit_confirm";
	int g_pendingCursor = -1;	// RememberCursor で覚えたカーソル(-1=なし)。次の init で1回だけ使って消す
}

void SelectScene::RememberCursor(int item)
{
	g_pendingCursor = item;
}

void SelectScene::ReturnToSelect()
{
	if (!GetAppConfig().headless) {
		TitleIntro::EnsureSettingsLoaded();	// タイトルを通らずに来たとき(--arena など)も、保存した MenuReturn の値を使う(プロセスで1回)
		MenuStage::Get().BeginReturnToSelect();
		MenuStage::Get().BeginScreenFade(MenuStage::Screen::Select);	// 入るときのフェード(段階2=E。画面名は出さない)
	}
	SceneManager::SetCurrentScene("SelectScene");
}

void SelectScene::EnterMenuScreen(const char* sceneName, int stageScreen)
{
	if (!GetAppConfig().headless) {
		TitleIntro::EnsureSettingsLoaded();	// タイトルを通らずに来たとき(--arena など)も、保存した MenuScreenFade の値を使う(プロセスで1回)
		MenuStage::Get().BeginScreenFade(static_cast<MenuStage::Screen>(stageScreen));
	}
	SceneManager::SetCurrentScene(sceneName);
}

void SelectScene::init()
{
	// ゴール爆発の種類を選ぶ画面のプレビューの音が、出口を通らずに切り替わった場合(RPC の GOTO_SCENE など)でも残らないように止める
	// (SceneManager は前のシーンの dispose() を呼ばない。CLAUDE.md 既知の問題(H))。鳴っていなければ何もしない。
	Sound::StopSoundsByName(Sound::kGoalVariantGroup, 0.15f);

	Menu::MenuPage root;
	root.id = kPageRoot;
	root.title = "モード選択";
	root.heading = "SELECT MODE";
	root.guide = { { "A", "決定" } };	// ルートでは B(右クリック・サイドボタン)を押しても何も起きないので、ガイドには出さない
	root.persistentRoot = true;	// 画面なので、Esc/Bで閉じない
	root.defaultCursor = (g_pendingCursor >= 0) ? g_pendingCursor : 0;
	g_pendingCursor = -1;
	{
		Menu::MenuItem training;
		training.label = "トレーニング";
		training.subLabel = "フリープレイ";
		training.onConfirm = []() {
			GameModeState::GetInstance().SetMode(GameMode::Training);
			LoadingScreen::EnterArena();	// 窓のある起動ではロード画面(LoadingScene)を通る。ヘッドレスは今までどおり直接 ArenaScene
		};
		root.items.push_back(training);

		Menu::MenuItem vsBot;
		vsBot.label = "VS ボット";
		vsBot.subLabel = "1対1の試合";
		vsBot.onConfirm = []() {
			// 試合へは直接入らず、VS ボット設定の画面で人数とモードを選んでから始める。
			EnterMenuScreen("VsBotSetupScene", static_cast<int>(MenuStage::Screen::VsBotSetup));
		};
		root.items.push_back(vsBot);

		Menu::MenuItem settings;
		settings.label = "設定";
		settings.subLabel = "カメラ / 操作 / サウンド";
		settings.kind = Menu::ItemKind::Submenu;
		settings.submenuPageId = Menu::kSettingsPageId;
		root.items.push_back(settings);

		// ゴール爆発の種類を選ぶ画面(2026-11-26)。番号は kItemGoalExplosion(=3)。
		Menu::MenuItem goalExplosion;
		goalExplosion.label = "ゴール爆発";
		goalExplosion.subLabel = "爆発の種類を選ぶ";
		goalExplosion.onConfirm = []() {
			EnterMenuScreen("GoalExplosionSelectScene", static_cast<int>(MenuStage::Screen::GoalExplosion));
		};
		root.items.push_back(goalExplosion);

		Menu::MenuItem quit;
		quit.kind = Menu::ItemKind::Submenu;
		quit.label = "ゲーム終了";
		quit.subLabel = "デスクトップに戻る";
		quit.submenuPageId = kPageQuitConfirm;
		root.items.push_back(quit);
	}
	m_menu.AddPage(root);

	// 確認ダイアログ(ポーズの確認と同じ作り)。初期カーソルはキャンセル、B(キャンセル)でもキャンセル(1つ戻る)。
	Menu::MenuPage confirm;
	confirm.id = kPageQuitConfirm;
	confirm.message = "ゲームを終了しますか？";
	confirm.defaultCursor = 0;
	confirm.guide = { { "A", "決定" }, { "B", "戻る" } };
	{
		Menu::MenuItem cancel;
		cancel.label = "キャンセル";
		cancel.onConfirm = [this]() {
			m_menu.System().Pop();
			m_menu.SkipConfirmSound();
			Sound::PlayUi(Sound::UiSound::Back);
		};
		confirm.items.push_back(cancel);

		Menu::MenuItem quit;
		quit.label = "終了する";
		quit.onConfirm = []() { Application::RequestQuit(); };
		confirm.items.push_back(quit);
	}
	m_menu.AddPage(confirm);

	// Settings frame (tabs; contents are built in stage 5). Cancel returns here with the cursor on the Settings item.
	m_menu.AddPage(Menu::MakeSettingsPage());
	m_menu.AddPage(Menu::MakeSettingsResetPage());

	m_menu.SetStyle(Menu::Style::ScreenList);
	m_menu.Open(kPageRoot);
	// セレクトでカメラを車の周りに回す(段階3=D): 入ってきたら回した角度を忘れる(前のセレクトの値を持ち越さない)。何も無い所のドラッグは update が毎フレーム有効・無効を決める。
	MenuStage::Get().ResetSelectOrbit();
	m_menu.SetEmptyDragEnabled(false);

	// 背景(アリーナと車。常駐のMenuStageを3画面で使い回す)。保存値(Arena.ini / Backdrop.ini)を次のDrawで読み直す。
	MenuStage::Get().MarkSettingsStale();
#ifdef _DEBUG
	MenuStage::RegisterDebugPanel();
	TitleScene::RegisterMenuTuningWindows();	// メニューバーの Tuning → ウインドウ「Menu Flow」(2026-12-16)
#endif

	// NOTE: TitleScene::init()と同じ理由で、DebugUI::RedistHUDFunction経由で描画している。
	// タイトルから来た切り替わりの途中(段階⑤)は、メニュー全体(項目・暗い帯・ガイド)をフェードインする(MenuStage::FlowUiAlpha)。
	// セレクトへ戻ってきたときは、入るときのフェード(段階2=E。3D の背景に暗い紺、UI のフェードイン。画面名は出さない)も掛ける。
	DebugUI::RedistHUDFunction([this]() {
		MenuStage::Get().DrawScreenHud(MenuStage::Screen::Select, [this]() { m_menu.Draw(); }, MenuStage::Get().FlowUiAlpha());
	});
}

void SelectScene::update(uint64_t deltaMicroseconds)
{
	MenuStage::Get().AdvanceFlow(static_cast<float>(deltaMicroseconds * 1e-6));
	MenuStage::Get().AdvanceScreenFade(static_cast<float>(deltaMicroseconds * 1e-6));	// 入るときのフェードの時刻(段階2=E)	// 切り替わりの動きの時刻(動いていなければ何もしない)
	// カメラを車の周りに回す(段階3=D)。読まないとき: ルートのページ以外(設定の枠・終了の確認)を開いている間と、画面の切り替わり(タイトル → セレクト・戻るときの寄り)の途中。
	MenuStage& stage = MenuStage::Get();
	const bool atRoot = (std::strcmp(m_menu.PageId(), kPageRoot) == 0) && m_menu.Depth() == 1;
	const bool orbitBlocked = !atRoot || stage.GetFlowStats().active;
	m_menu.SetEmptyDragEnabled(!orbitBlocked && MenuFlow::GetOrbit().enabled);
	const Menu::MenuUpdateResult menuResult = m_menu.Update();
	MenuFlow::OrbitInput orbitIn;
	Menu::ReadRightStick(CInputManager::GetInstance(), orbitIn.stickX, orbitIn.stickY);
	const Vector2 drag = m_menu.ConsumeDragDelta();
	orbitIn.dragDx = drag.x;
	orbitIn.dragDy = drag.y;
	orbitIn.blocked = orbitBlocked;
	orbitIn.otherInput = menuResult.moved || menuResult.confirmed || menuResult.popped || menuResult.changed || menuResult.tabChanged;
	if (SceneManager::GetCurrentScene() == this) {	// the confirm may have switched to another screen in this update
		stage.UpdateSelectOrbit(orbitIn, static_cast<float>(deltaMicroseconds * 1e-6));
	}
#ifdef _DEBUG
	MenuStage::ApplyDebugRequest();	// 調整パネルの「リザルトを開く」ボタン(Debugだけ)
#endif
}

void SelectScene::draw(uint64_t /*deltaMicroseconds*/)
{
	// 背景の3Dアリーナと車(Hud2Dの表示はこの後、ImGuiのフレームで重なる)。
	MenuStage::Get().Draw(MenuStage::Screen::Select);
}

void SelectScene::dispose()
{
	Ui::ReleaseLogo();	// 2回呼んでも安全(Renderer::Disposeより先にGPU資源を解放する)
	MenuStage::Get().Release();	// 2回呼んでも安全。終了時に全シーンのdispose()から呼ばれ、Renderer::Disposeより先にGPU資源を解放する
}
