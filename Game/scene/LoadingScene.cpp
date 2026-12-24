#include "LoadingScene.h"
#include "LoadingScreen.h"
#include "../system/SceneClassFactory.h"
#include "../system/DebugUI.h"
#include "../system/scenemanager.h"
#include "../AppConfig.h"
#include "../gameplay/MenuStage.h"

// このファイルは日本語の文字列を持たない(コメントだけ。画面の文字は scene/LoadingScreen.cpp)ので、文字コードの個別設定は付けていない。

// "LoadingScene" という文字列で SceneManager::SetCurrentScene() から生成できるように登録する
REGISTER_CLASS(LoadingScene)

void LoadingScene::init()
{
	m_drawn = false;
	LoadingScreen::BeginScreen();
	// HUD と同じく ImGui のフレームの中で描く(Release でも出る。F1 の影響を受けない)。
	DebugUI::RedistHUDFunction([]() { LoadingScreen::Draw(0.0f); });
}

void LoadingScene::update(uint64_t deltaMicroseconds)
{
	LoadingScreen::AddElapsed(deltaMicroseconds);
	// 描いたフレームが出た後にアリーナを読み込む(読み込みの間はこの画面が出たまま止まる)。ヘッドレス(強制のときだけここへ来る)は描かないので、最初の update で進む。
	if (m_drawn || GetAppConfig().headless) {
		LoadingScreen::MarkHandoff();
		SceneManager::SetCurrentScene("ArenaScene");
	}
}

void LoadingScene::draw(uint64_t /*deltaMicroseconds*/)
{
	// 背景: メニューの背景(タイトルのプリセット)。暗くするのは LoadingScreen::Draw。
	MenuStage::Get().Draw(MenuStage::Screen::Title);
	m_drawn = true;
}

void LoadingScene::dispose()
{
	MenuStage::Get().Release();	// 2回呼んでも安全(終了時に Renderer::Dispose より先に GPU 資源を解放する)
}
