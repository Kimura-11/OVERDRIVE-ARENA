#include "GoalExplosionSelectScene.h"
#include <algorithm>
#include <string>
#include "SelectScene.h"
#include "TitleScene.h"
#include "../system/SceneClassFactory.h"
#include "../system/DebugUI.h"
#include "../system/scenemanager.h"
#include "../system/Hud2D.h"
#include "../gameplay/GoalExplosionStyle.h"
#include "../gameplay/GoalExplosionPrefs.h"
#include "../gameplay/MenuStage.h"
#include "../sound/SoundSystem.h"
#include "../ui/UiParts.h"
#include "../ui/UiTheme.h"

// このファイルは日本語の文字列(画面に出す文言)を持つので、Game.vcxproj で /execution-charset:utf-8・PCH なし・ForcedInclude 空の設定を付けている。
// 種類の名前は GoalExplosionStyle::DisplayName(同じ設定のファイル)から取る。

// "GoalExplosionSelectScene" という文字列で SceneManager::SetCurrentScene() から生成できるように登録する
REGISTER_CLASS(GoalExplosionSelectScene)

namespace {
	const char* const kPageKinds = "goalexp";
}

void GoalExplosionSelectScene::init()
{
	// 保存値(settings/Effect.ini の GoalExplosion/GoalExplosionType)を読む。無ければ今の値(既定は炎)のまま。
	GoalExplosionPrefs::LoadSetting();
	m_cursorSetting = -1;	// 最初の update で、カーソルの種類のプレビューを始める

	Menu::MenuPage page;
	page.id = kPageKinds;
	page.title = "ゴール爆発";
	page.heading = "GOAL EXPLOSION";
	page.guide = { { "A", "決定" }, { "B", "戻る" } };
	page.persistentRoot = true;	// 画面なので、Esc/Bで閉じない(キャンセルは cancelledAtRoot で受けてセレクトへ戻る)
	page.defaultCursor = std::clamp(GoalExplosionStyle::Setting(), 0, static_cast<int>(GoalExplosionStyle::kRandomSetting));
	for (int k = 0; k <= GoalExplosionStyle::kRandomSetting; ++k) {
		Menu::MenuItem item;
		item.label = GoalExplosionStyle::DisplayName(k);
		item.onConfirm = [k]() { GoalExplosionPrefs::SaveSetting(k); };	// その種類にして、Effect.ini の1行だけを書く(画面には残る)
		item.isChosen = [k]() { return GoalExplosionStyle::Setting() == k; };
		page.items.push_back(item);
	}
	m_menu.AddPage(page);
	m_menu.SetStyle(Menu::Style::KindList);
	m_menu.SetBackground([this]() { DrawBackground(); });
	m_menu.Open(kPageKinds);

	// 背景(アリーナ。常駐の MenuStage を使い回す)。保存値(Arena.ini / Backdrop.ini)を次の Draw で読み直す。
	MenuStage::Get().MarkSettingsStale();
#ifdef _DEBUG
	MenuStage::RegisterDebugPanel();
	TitleScene::RegisterMenuTuningWindows();	// メニューバーの Tuning → ウインドウ「Menu Flow」(2026-12-16)
#endif

	// NOTE: TitleScene::init()と同じ理由で、DebugUI::RedistHUDFunction経由で描画している。
	// 画面フラッシュ(プレビューの Draw2D)を先に描き、メニューの文字をその上に描く(文字は光らない)。
	DebugUI::RedistHUDFunction([this]() {
		// 入るときのフェードと大きな薄い画面名(2026-12-16、⑥の段階2=E)。画面フラッシュは暗い紺の後・UI のフェードの外。
		MenuStage::Get().DrawScreenHud(MenuStage::Screen::GoalExplosion, [this]() { m_menu.Draw(); }, 1.0f, [this]() { m_preview.Draw2D(); });
	});
}

void GoalExplosionSelectScene::DrawBackground() const
{
	namespace T = Ui::Theme;
	const Color dark(0.0f, 0.055f, 0.133f, 1.0f);	// kDark(0x000E22)
	const auto withA = [&](float a) { return Color(dark.x, dark.y, dark.z, a); };

	// 左の一覧の下だけ暗くする(右側のプレビューは暗くしない)。
	Hud2D::FillBoxGradientH(Vector2(0.0f, 0.0f), Vector2(T::kKindDimWidth, Hud2D::kCanvasHeight), withA(T::kKindDimAlpha), withA(0.0f));
	// 右上の文字の下の暗い帯(左端は透明)。
	Hud2D::FillBoxGradientH(Vector2(T::kKindNowDimLeft, T::kKindNowDimTop), Vector2(Hud2D::kCanvasWidth, T::kKindNowDimBottom), withA(0.0f), withA(T::kKindNowDimAlpha));

	// 「再生中:○○」。ランダムのときは「ランダム → ○○」(今のカーソルで1回でも始まっていれば、その種類)。
	std::string text;
	const int cursor = m_cursorSetting;
	if (cursor == GoalExplosionStyle::kRandomSetting) {
		text = GoalExplosionStyle::DisplayName(GoalExplosionStyle::kRandomSetting);
		if (m_preview.Target() == cursor && m_preview.Loops() > 0 && m_preview.PlayingKind() >= 0) {
			text += " → ";
			text += GoalExplosionStyle::DisplayName(m_preview.PlayingKind());
		}
	} else if (cursor >= 0) {
		text = "再生中：";
		text += GoalExplosionStyle::DisplayName(cursor);
	}
	Ui::DrawHeading("NOW PLAYING", Vector2(T::kKindNowRight, T::kKindNowLabelY), T::kKindNowLabelSize,
		Ui::HeadingKind::BrightBlue, Hud2D::HAlign::Right, T::kSetupSectionLabelSpacing);
	if (!text.empty()) {
		Hud2D::TextStyle ts;
		ts.japanese = true;
		ts.bold = true;
		ts.topColor = Hud2D::White();
		ts.bottomColor = Hud2D::FromRgb(T::kMetalShadow);
		ts.outlineColor = Hud2D::Blue(0.9f);
		ts.outlineWidth = 4.0f;
		Hud2D::DrawString(text.c_str(), Vector2(T::kKindNowRight, T::kKindNowNameY), T::kKindNowNameSize, ts, Hud2D::HAlign::Right, 0.5f);
	}
}

void GoalExplosionSelectScene::Leave()
{
	m_preview.Stop();
	Sound::PlayUi(Sound::UiSound::Back);
	SelectScene::RememberCursor(SelectScene::kItemGoalExplosion);
	SelectScene::ReturnToSelect();	// 戻るときの寄り(2026-12-16)を始めてからセレクトへ
}

void GoalExplosionSelectScene::update(uint64_t deltaMicroseconds)
{
	MenuStage::Get().AdvanceScreenFade(static_cast<float>(deltaMicroseconds * 1e-6));	// 入るときのフェードの時刻(段階2=E)
	const Menu::MenuUpdateResult result = m_menu.Update();
	if (result.cancelledAtRoot) {
		// キャンセル(B / Esc / 右クリック / サイドボタン): プレビューを止めてセレクトへ戻る(戻る音はここで鳴らす)。
		Leave();
		return;
	}
	// カーソルが替わったら、今の再生を止めて新しい種類の待ちに入る(0.25秒止まったら始まる)。
	const int cursor = m_menu.Cursor();
	if (cursor != m_cursorSetting) {
		m_cursorSetting = cursor;
		m_preview.SetTarget(cursor);
	}
	m_preview.Update(static_cast<float>(deltaMicroseconds) * 1.0e-6f);
#ifdef _DEBUG
	MenuStage::ApplyDebugRequest();	// 調整パネルの「リザルトを開く」ボタン(Debugだけ)
#endif
}

void GoalExplosionSelectScene::draw(uint64_t /*deltaMicroseconds*/)
{
	// 背景の3Dアリーナ → アリーナの寸法を演出へ渡す → プレビューの爆発(ガラスの後。試合と同じ順)。Hud2D の表示はこの後、ImGuiのフレームで重なる。
	MenuStage& stage = MenuStage::Get();
	stage.Draw(MenuStage::Screen::GoalExplosion);
	stage.PublishEffectArenaInfo();
	m_preview.Draw3D(stage.CameraPosition());
}

void GoalExplosionSelectScene::dispose()
{
	m_preview.Stop();
	GoalExplosionPreview::ReleaseSharedGpu();	// 何度呼んでもよい。終了時に Renderer::Dispose より先に、ゴール爆発の共有の GPU 資源を解放する
	MenuStage::Get().Release();					// 2回呼んでも安全
}
