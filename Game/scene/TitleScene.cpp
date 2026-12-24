#include "TitleScene.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../system/SceneClassFactory.h"
#include "../system/DebugUI.h"
#include "../system/Hud2D.h"
#include "../system/scenemanager.h"
#include "../AppConfig.h"
#include "../gameplay/GameMode.h"
#include "../sound/SoundSystem.h"
#include "../sound/SoundSettings.h"
#include "../ui/UiParts.h"
#include "../gameplay/MenuStage.h"
#include "../menu/MenuInput.h"
#include "../system/InputDevice.h"
#include "../system/InputManager.h"
#include "../system/TuningStore.h"
#include "../system/TuningWindows.h"
#include "../system/imgui/imgui.h"
#include <chrono>
#include <random>
#include <thread>
#include "../system/Logger.h"
#include "../gameplay/GameEvents.h"
#include "../gameplay/GoalExplosionStyle.h"
#include "../gameplay/GoalExplosionPrefs.h"
#include "../gameplay/GoalExplosionPreview.h"
#include "../gameplay/MenuStageParams.h"
#include "../effects/IEffect.h"
#include "../effects/EffectArenaInfo.h"
#include "../effects/defs/goalexplosion/GoalExplosionEffect.h"
#include "../gameplay/TitleBackdropMatch.h"
#include "../system/renderer.h"

// このファイルは日本語の文字列(画面に出すラベル)を持つので、Game.vcxproj で /execution-charset:utf-8 と PCH なしの設定を付けている。

// "TitleScene" という文字列で SceneManager::SetCurrentScene() から生成できるように登録する
REGISTER_CLASS(TitleScene)

namespace {
	// 起動演出の爆発の種類がランダムのときの乱数(タイトル専用。試合の GoalExplosionStyle::Pick / NextSeed の乱数・直前の種類には触れない)。
	std::mt19937& TitleRng()
	{
		static std::mt19937 rng(std::random_device{}());
		return rng;
	}
	int g_lastTitleRandomKind = -1;	// 直前にランダムで選んだ種類(同じ種類が続かないように。タイトル専用)
	constexpr float kSkipCrossfadeSeconds = 0.15f;	// 演出をサビより前で飛ばしたとき、曲をサビの位置へ飛ばすクロスフェード
}

TitleScene::~TitleScene() = default;

void TitleScene::SetExplosionSeed(uint32_t seed)
{
	TitleRng().seed(seed);
	g_lastTitleRandomKind = -1;
}

void TitleScene::init()
{
	// 起動演出(scene/TitleIntro)の調整値(settings/Menu.ini)をプロセスで1回読み、このタイトルで演出を流すかを決める。
	TitleIntro::EnsureSettingsLoaded();
	// 起動演出の爆発の種類(段階③): プレイヤーが選んだ種類(settings/Effect.ini の GoalExplosion/GoalExplosionType。ゴール爆発の種類を選ぶ画面と同じキー)を読む。
	GoalExplosionPrefs::LoadSetting();
	m_explosion.reset();
	m_seekIssued = false;
	m_warmed = false;
	m_plannedKind = -1;
	const bool introPlaying = TitleIntro::ShouldPlayOnEnter();
	if (introPlaying) {
		m_intro.BeginIntro();
		PlanExplosion();
	} else {
		m_intro.BeginStatic();
	}
	// タイトルの背景のボット戦(段階④の①): 作る条件は TitleBackdropMatch::ShouldCreate(窓のある通常の起動で起動演出を流したタイトル、か RPC の mode=on)。
	// 演出を流すときは Preload(黒の下)で作る(UpdateBackdrop)。演出の無い静止したタイトル(RPC の mode=on のときだけ)は、ここで作ってすぐキックオフ。
	m_backdropWanted = TitleBackdropMatch::ShouldCreate(introPlaying);
	m_backdropCreated = false;
	m_backdropKickoffIssued = false;
	m_backdropStaticSeconds = 0.0;
	m_backdropWarmed = false;
	m_lastDrawnMatch = false;
	if (m_backdropWanted && !introPlaying) {
		m_backdropCreated = TitleBackdropMatch::Get().Create(static_cast<IScene*>(this), true, "title_static");
		m_backdropKickoffIssued = m_backdropCreated;
	} else if (!m_backdropWanted) {
		TitleBackdropMatch::ReleaseIfAlive("title_no_backdrop");	// 前のタイトルの分が残っていれば(ふだんは無い)
	}

	// 何かボタンで進む(項目は無いので、ページは空で、パネルは描かない)。
	// 演出の途中なら最後の状態へ飛ばすだけ(その入力ではセレクトへ進まない)。最後の状態でも、飛ばした後の離し待ちと、ロゴの後の受け付けない時間の間は何もしない。
	Menu::MenuPage page;
	page.id = "title";
	page.persistentRoot = true;
	m_menu.AddPage(page);
	m_menu.SetPanelVisible(false);
	m_menu.SetAnyHandler([this]() {
		if (m_intro.Skip()) {
			return;
		}
		if (!m_intro.AcceptsAny()) {
			m_intro.NoteIgnoredAny();
			return;
		}
		Sound::PlayUi(Sound::UiSound::Confirm);	// 画面操作の音(EventSoundsEnabledがオンのときだけ鳴る)
		// セレクトへの切り替わりの動き(段階⑤。UI が先に出て、カメラが低い位置へ切り替わってから車へ寄る)。始まりの絵は直前の Draw(このタイトルの最後の絵)。
		// ヘッドレスは背景を描かないので始めない(MenuStage は描画が進める)。
		// タイトルの背景のボット戦(段階③): 最後に描いたのが背景の試合なら、その絵のカメラと暗さを切り替わりの始まりにする。
		bool flowStarted = false;
		if (!GetAppConfig().headless) {
			const TitleBackdropMatch& bg = TitleBackdropMatch::Get();
			if (m_lastDrawnMatch && bg.Alive() && bg.LastFrame().valid) {
				const TitleBackdropMatch::FramePose& f = bg.LastFrame();
				MenuStage::Get().SetTitleLastFrame(f.position, f.lookAt, f.fovHorizontal, f.brightness);
			}
			flowStarted = MenuStage::Get().BeginTitleToSelect();
		}
		LeaveTitle(flowStarted);
		SceneManager::SetCurrentScene("SelectScene");
	});
	m_menu.SetBackground([this]() {
		// 起動演出の途中(ロゴより前)は、黒とアイコンだけ(アリーナの段階は黒のフェード)。ロゴ以降は下の今までの描画そのまま。
		if (!m_intro.IsFinal()) {
			DrawIntroOverlay();
			return;
		}
		// タイトルの背景のボット戦(段階③): 黒への切り替えの黒は、ロゴ・PRESS ANY BUTTON・VER の下(ここが最初)。文字は出したまま。
		{
			const TitleBackdropMatch& bg = TitleBackdropMatch::Get();
			if (bg.Alive() && bg.Owner() == static_cast<const void*>(static_cast<IScene*>(this)) && bg.CurrentShow().black > 0.0f) {
				Hud2D::FillScreen(Color(0.0f, 0.0f, 0.0f, bg.CurrentShow().black));
			}
		}
		namespace T = Ui::Theme;
		const float cx = Hud2D::kCanvasWidth * 0.5f;
		const Color dark(0.0f, 0.055f, 0.133f, 1.0f);	// kDark(0x000E22)
		const auto withA = [&](float a) { return Color(dark.x, dark.y, dark.z, a); };

		// 中央の暗転(横に広がる帯。上下はなめらかに消える)。濃さは調整項目(2026-12-14。Menu.ini の TitleBand/BandAlpha と
		// TitleBackdrop/BandAlpha (-1 = title)。既定は kTitleBandAlpha と同じ 0.25、背景の試合の間も同じ値)。縦の範囲とぼかしは定数のまま。
		const TitleBackdropMatch& band = TitleBackdropMatch::Get();
		const bool bandBackdrop = band.Alive() && band.Owner() == static_cast<const void*>(static_cast<IScene*>(this));
		const float bandAlpha = TitleBackdropMatch::BandAlpha(TitleBackdropMatch::GetParams(), band.CurrentShow(), bandBackdrop);
		const float top = T::kTitleBandTop, bottom = T::kTitleBandBottom, fade = T::kTitleBandFade;
		Hud2D::FillBoxGradientV(Vector2(0.0f, top), Vector2(Hud2D::kCanvasWidth, top + fade), withA(0.0f), withA(bandAlpha));
		Hud2D::FillBox(Vector2(0.0f, top + fade), Vector2(Hud2D::kCanvasWidth, bottom - fade), withA(bandAlpha));
		Hud2D::FillBoxGradientV(Vector2(0.0f, bottom - fade), Vector2(Hud2D::kCanvasWidth, bottom), withA(bandAlpha), withA(0.0f));

		// ロゴの左右のスピード線 → ロゴ
		Ui::DrawSpeedLines(T::kTitleSpeedLines, static_cast<int>(sizeof(T::kTitleSpeedLines) / sizeof(T::kTitleSpeedLines[0])));
		Ui::DrawLogo(Vector2(cx, T::kTitleLogoTop), T::kTitleLogoWidth, Hud2D::HAlign::Center);

		// 点滅する文字(なめらかなcos。下限〜上限の明るさ) と、その下の青→オレンジの細い飾り線
		const float wave = 0.5f + 0.5f * std::cos(6.2831853f * m_blinkSeconds / T::kTitleBlinkPeriod);
		const float blink = T::kTitleBlinkMin + (T::kTitleBlinkMax - T::kTitleBlinkMin) * wave;
		// 文言は直前に入力した機械で替わる(2026-12-15、段階4): キーボード(マウスを含む)は PRESS ANY KEY、コントローラーは PRESS ANY BUTTON。
		// 短い PRESS ANY KEY も同じ中心・大きさ・点滅で描くので、PRESS ANY BUTTON の矩形の内側に収まる。
		Ui::DrawHeading(PromptText(), Vector2(cx, T::kTitlePromptY), T::kTitlePromptSize, Ui::HeadingKind::Metal,
			Hud2D::HAlign::Center, T::kTitlePromptSpacing, blink);
		const float half = T::kTitleDecoWidth * 0.5f, hy = T::kTitleDecoThickness * 0.5f;
		const Color blue = Hud2D::FromRgb(T::kBrightBlue, 0.0f), blueOn = Hud2D::FromRgb(T::kBlue, 0.9f);
		const Color orangeOn = Hud2D::FromRgb(T::kOrange, 0.9f), orangeOff = Hud2D::FromRgb(T::kOrange, 0.0f);
		const float y = T::kTitleDecoY;
		Hud2D::FillQuad(Vector2(cx - half, y - hy), Vector2(cx, y - hy), Vector2(cx, y + hy), Vector2(cx - half, y + hy), blue, blueOn, blueOn, blue);
		Hud2D::FillQuad(Vector2(cx, y - hy), Vector2(cx + half, y - hy), Vector2(cx + half, y + hy), Vector2(cx, y + hy), orangeOn, orangeOff, orangeOff, orangeOn);

		// バージョン(右下)
		char ver[32];
		std::snprintf(ver, sizeof(ver), "VER %s", kGameVersion);
		Hud2D::TextStyle vs;
		vs.alpha = T::kVersionAlpha;
		Hud2D::DrawString(ver, Vector2(Hud2D::kCanvasWidth - T::kVersionRightMargin, Hud2D::kCanvasHeight - T::kVersionBottomMargin),
			T::kVersionSize, vs, Hud2D::HAlign::Right, 1.0f);
	});
	m_menu.Open("title");

	// 背景(アリーナ。常駐のMenuStageを3画面で使い回す)。保存値(Arena.ini / Backdrop.ini)を次のDrawで読み直す。
	MenuStage::Get().MarkSettingsStale();
#ifdef _DEBUG
	MenuStage::RegisterDebugPanel();
#endif

	// 調整用のウインドウ「Title Intro」(メニューバーの Tuning から開く。Debug ビルドだけ描かれる)。保存グループは Menu(settings/Menu.ini)。
	// 固定ID "TitleIntro" は imgui.ini と Windows.ini のキーなので変えないこと。開閉状態は TuningWindows が Windows.ini へ保存する
	// (保存は既存の行を残して差し替える=アリーナのウインドウの開閉状態は消えない)。
	TuningWindows::Clear();
	TuningWindows::Add("Title Intro", "TitleIntro", [this]() {
		if (ImGui::Button("保存")) {
			TitleIntro::SaveSettings();
		}
		ImGui::SameLine();
		if (ImGui::Button("保存値を読み込む")) {
			TitleIntro::LoadSettings();
		}
		ImGui::SameLine();
		const std::string& status = Tune::StatusText("Menu");
		ImGui::TextDisabled("%s", !status.empty() ? status.c_str() : (Tune::HasSavedFile("Menu") ? "保存ファイルあり" : "未保存(初期値)"));
		TitleIntro::DrawTuningUI();
		ImGui::Separator();
		ImGui::Text("段階: %s  時計: %.3f 秒", TitleIntro::PhaseName(m_intro.GetPhase()), m_intro.Time());
		ImGui::Text("受け付けない残り: %.2f 秒  離し待ち: %s", m_intro.LockRemaining(), m_intro.WaitingRelease() ? "はい" : "いいえ");
		if (ImGui::Button("演出を流し直す(保存しない)")) {
			RestartIntro();
		}
		ImGui::TextDisabled("時間割を変えたら、流し直すと反映されます(流れている演出は始めた時点の値)。");
	});
	// 調整用のウインドウ「Menu Flow」(2026-12-08、段階⑤。タイトル → セレクトの切り替わりの動き。2026-12-16 から戻るときの寄りも)。
	AddMenuFlowWindow();
	// 調整用のウインドウ「BGM」(2026-12-08、段階②。メニューバーの Tuning から開く。Debug ビルドだけ描かれる)。保存は Sound.ini のツリー Bgm
	// (「保存」は Sound グループ全体を書く=アリーナのウインドウ「Sound」の保存と同じ内容)。確認用の仮の音のチェックは保存しない。固定ID "Bgm" は変えないこと。
	TuningWindows::Add("BGM", "Bgm", []() {
		if (ImGui::Button("保存")) {
			SoundSettings::Save();
		}
		ImGui::SameLine();
		if (ImGui::Button("保存値を読み込む")) {
			SoundSettings::LoadSaved();
		}
		ImGui::SameLine();
		const std::string& status = Tune::StatusText("Sound");
		ImGui::TextDisabled("%s", !status.empty() ? status.c_str() : (Tune::HasSavedFile("Sound") ? "保存ファイルあり" : "未保存(初期値)"));
		SoundSettings::DrawBgmTuningUI();
		ImGui::Separator();
		Sound::DrawBgmDebugUI();
		ImGui::TextDisabled("BGM の音量は設定画面のサウンドのタブ(Sound.ini の Volume/BgmVolume)。");
	});

	// 調整用のウインドウ「Title Background」(2026-12-14、タイトルの背景のボット戦の段階③)。保存グループは Title Intro と同じ Menu(ツリー TitleBackdrop)。
	// 固定ID "TitleBackground" は imgui.ini と Windows.ini のキーなので変えないこと。人数・ゴールの後の長さは、次に背景を作るときから効く。
	TuningWindows::Add("Title Background", "TitleBackground", [this]() {
		if (ImGui::Button("保存")) {
			TitleIntro::SaveSettings();
		}
		ImGui::SameLine();
		if (ImGui::Button("保存値を読み込む")) {
			TitleIntro::LoadSettings();
		}
		ImGui::SameLine();
		const std::string& status = Tune::StatusText("Menu");
		ImGui::TextDisabled("%s", !status.empty() ? status.c_str() : (Tune::HasSavedFile("Menu") ? "保存ファイルあり" : "未保存(初期値)"));
		TitleBackdropMatch::DrawTuningUI();
		ImGui::Separator();
		const TitleBackdropMatch& bg = TitleBackdropMatch::Get();
		ImGui::Text("背景: %s  段階: %s  黒: %.2f", bg.Alive() ? "あり" : "なし", TitleBackdropMatch::ShowPhaseName(bg.CurrentShow().phase), bg.CurrentShow().black);
		if (ImGui::Button("演出を流し直す(保存しない)")) {
			RestartIntro();
		}
	});

	TuningWindows::Load();
#ifdef _DEBUG
	DebugUI::RedistDebugFunction([]() { TuningWindows::Draw(); });
#endif

	// NOTE: この表示はDebugUI::RedistHUDFunction経由で描画している。DebugUI::Render()のImGui::NewFrame()〜Render()の枠内でしか
	// Hud2Dは呼べず(TitleScene::draw()はその枠の外で呼ばれる)、F1キーによるデバッグUIの表示/非表示トグルの影響を受けず、
	// Releaseビルドでも出るため。
	// 起動演出の爆発の画面フラッシュ(段階③)を先に描き、メニュー(ロゴ・文字)をその上に描く(ゴール爆発の種類を選ぶ画面と同じ順番)。
	DebugUI::RedistHUDFunction([this]() {
		if (m_explosion) {
			m_explosion->Draw2D();
		}
		TitleBackdropMatch::Get().DrawGoalFlash();	// 背景の試合のゴール爆発の画面フラッシュ(背景の試合を見せている間だけ)
		m_menu.Draw();
	});
}

void TitleScene::update(uint64_t deltaMicroseconds)
{
	// 点滅の時間を積算する。止まっていた後(ウィンドウのドラッグなど)に急に進まないよう、1フレームの上限を設ける。
	m_blinkSeconds += std::min(static_cast<float>(deltaMicroseconds) * 1e-6f, Ui::Theme::kTitleBlinkMaxDelta);

	// NOTE(追加): --arena[=Training|VsBot]で起動した場合は、キー入力を待たずに直接ArenaSceneへ遷移する
	// (ヘッドレスRPCのLOAD_ARENA_SCENEと同じ手順。目視確認・スクリーンショット用)。
	if (GetAppConfig().startInArena) {
		GameModeState::GetInstance().SetMode(GetAppConfig().startArenaTraining ? GameMode::Training : GameMode::VsBot);
		LeaveTitle();
		SceneManager::SetCurrentScene("ArenaScene");
		return;
	}

	// 起動演出の段階を進める(時計を読むのはこの中の1か所)。「何かボタン」を押しているかは、飛ばした後の離し待ちに使う
	// (ヘッドレスは実デバイスを読まないので常に偽。RPC の SET_TITLE_INTRO held= で注入できる)。
	// 検証用(RPC SET_TITLE_INTRO stall_ms=): このフレームをわざと止める(フレームが止まった後、絵が音へ追いつくかを確かめる)。
	if (const int stall = m_intro.ConsumeStall()) {
		std::this_thread::sleep_for(std::chrono::milliseconds(stall));
	}

	m_intro.Update(deltaMicroseconds, GetAppConfig().headless, Menu::AnyButtonHeld(CInputManager::GetInstance()));

	// タイトルの背景のボット戦(段階④の①): 作る・ロゴの瞬間にキックオフ・見せずに進める(「何かボタン」でタイトルを出る前に進める)。
	UpdateBackdrop(deltaMicroseconds);

	m_menu.Update();

	// 段階③: 演出をサビより前で飛ばしたら、曲をサビの位置へ 0.15 秒のクロスフェードで飛ばす(サビを過ぎていればそのまま)。
	if (!m_seekIssued && m_intro.SkipSeekTarget() >= 0.0) {
		m_seekIssued = true;
		if (Sound::SeekMenuBgm(m_intro.SkipSeekTarget(), kSkipCrossfadeSeconds)) {
			++m_seeksIssued;
		}
	}
	UpdateIntroStage(static_cast<float>(deltaMicroseconds) * 1.0e-6f);

	// ロゴが出た瞬間(自然に出たときも、飛ばしたときも)は、点滅を明るい所から始める。
	if (m_intro.IntroActive() && m_intro.LogoJustShown()) {
		m_blinkSeconds = 0.0f;
	}
#ifdef _DEBUG
	MenuStage::ApplyDebugRequest();	// 調整パネルの「リザルトを開く」ボタン(Debugだけ)
#endif
}

void TitleScene::draw(uint64_t deltaMicroseconds)
{
	// 起動演出の最初のフレームは黒だけ(背景を作らない。次の update で作る)。アイコンの間も背景は描かない(黒で覆われるため)。
	if (m_intro.GetPhase() == TitleIntro::Phase::Boot) {
		m_intro.NoteBootDrawn();
		return;
	}
	if (!m_intro.WantsStage()) {
		return;
	}
	// 背景の3Dアリーナ(Hud2Dの文字はこの後、ImGuiのフレームで重なる)。Preload の段階は、残りの GPU 資源を作るために黒の下で1回描く。
	// タイトルの背景のボット戦(段階③): 見せる段階が「背景の試合」なら、メニューの背景の代わりに背景の試合を描く(暗さは外から掛ける)。
	MenuStage& stage = MenuStage::Get();
	TitleBackdropMatch& bg = TitleBackdropMatch::Get();
	const bool ownBackdrop = bg.Alive() && bg.Owner() == static_cast<const void*>(static_cast<IScene*>(this));
	const bool drawMatch = ownBackdrop && bg.CurrentShow().drawMatch;
	if (drawMatch) {
		bg.Draw(deltaMicroseconds, BackdropBrightness(), false);
	} else {
		stage.Draw(MenuStage::Screen::Title);
	}
	m_lastDrawnMatch = drawMatch;
	if (m_intro.GetPhase() == TitleIntro::Phase::Preload && m_intro.IntroActive() && !m_warmed) {
		WarmExplosion();
	}
	// 背景の試合の GPU 資源(空・スタジアムのシェーダーなど)を、見せる前に黒の下で1回描いて作る(起動演出の Preload。飛ばしたときはロゴの後の最初の描画で)。
	// 描いた絵はメニューの背景の上に重なるが、Preload では黒が全体を覆い、ロゴの後は次のフレームから描き直される。
	if (ownBackdrop && !drawMatch && !m_backdropWarmed) {
		m_backdropWarmed = true;
		bg.Draw(0, BackdropBrightness(), true);
		if (m_intro.GetPhase() != TitleIntro::Phase::Preload) {
			// 黒の下でない(Preload より前に飛ばした・静止したタイトル)ので、奥行きだけを消してメニューの背景を描き直す
			// (ArenaScene::draw のロード画面の待ちと同じやり方。メニューの背景の空は画面全体を最も奥で塗るので、背景の試合の絵は全部上書きされる)。
			ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
			ID3D11RenderTargetView* rtv = nullptr;
			ID3D11DepthStencilView* dsv = nullptr;
			ctx->OMGetRenderTargets(1, &rtv, &dsv);
			if (dsv) {
				ctx->ClearDepthStencilView(dsv, D3D11_CLEAR_DEPTH | D3D11_CLEAR_STENCIL, 1.0f, 0);
				dsv->Release();
			}
			if (rtv) {
				rtv->Release();
			}
			stage.Draw(MenuStage::Screen::Title);
		}
	}
	m_intro.NoteStageDrawn();
	// 起動演出の爆発(段階③): 背景の後(ガラスの後。試合と同じ順)。アリーナの寸法を演出へ渡してから描く。
	if (m_explosion) {
		if (drawMatch) {
			m_explosion->Draw3D(bg.LastFrame().position);	// 背景の試合の draw がアリーナの寸法を渡してある
		} else {
			stage.PublishEffectArenaInfo();
			m_explosion->Draw3D(stage.CameraPosition());
		}
	}
}

void TitleScene::RestartIntro()
{
	m_explosion.reset();
	m_seekIssued = false;
	m_warmed = false;
	m_intro.BeginIntro();
	PlanExplosion();
	// 背景のボット戦も演出の始まりから作り直す(Preload で作り、ロゴの瞬間にキックオフ)。
	TitleBackdropMatch::ReleaseIfAlive("restart_intro");
	m_backdropWanted = TitleBackdropMatch::ShouldCreate(true);
	m_backdropCreated = false;
	m_backdropKickoffIssued = false;
	m_backdropStaticSeconds = 0.0;
	m_backdropWarmed = false;
	m_lastDrawnMatch = false;
}

void TitleScene::RestartBackdrop(const char* reason)
{
	m_backdropWanted = TitleBackdropMatch::ShouldCreate(m_intro.IntroActive());
	m_backdropCreated = false;
	m_backdropKickoffIssued = false;
	m_backdropStaticSeconds = 0.0;
	m_backdropWarmed = false;
	m_lastDrawnMatch = false;
	if (!m_backdropWanted) {
		TitleBackdropMatch::ReleaseIfAlive(reason);
		return;
	}
	// 演出の Preload より前なら、Preload で作る(UpdateBackdrop)。それ以降なら今作り、ロゴの後ならすぐキックオフ。
	if (m_intro.GetPhase() != TitleIntro::Phase::Boot) {
		m_backdropCreated = TitleBackdropMatch::Get().Create(static_cast<IScene*>(this), m_intro.IsFinal(), reason);
		m_backdropKickoffIssued = m_backdropCreated && m_intro.IsFinal();
	} else {
		TitleBackdropMatch::ReleaseIfAlive(reason);
	}
}

void TitleScene::UpdateBackdrop(uint64_t deltaMicroseconds)
{
	if (!m_backdropWanted) {
		return;
	}
	TitleBackdropMatch& bg = TitleBackdropMatch::Get();
	// 作る: 起動演出の Preload(MenuStage::Preload の後、黒の下。演出の時計が始まる前)。Preload を通らずに飛ばしたときは、ロゴが出た最初のフレーム。
	if (!m_backdropCreated && m_intro.GetPhase() != TitleIntro::Phase::Boot) {
		m_backdropCreated = bg.Create(static_cast<IScene*>(this), false, m_intro.IsFinal() ? "title_final" : "title_preload");
	}
	if (!m_backdropCreated || bg.Owner() != static_cast<const void*>(static_cast<IScene*>(this))) {
		return;	// 作れなかった・RPC などで片付けられた
	}
	// ロゴが出た瞬間(自然に出たときも、飛ばしたときも)にキックオフから始める。
	if (!m_backdropKickoffIssued && m_intro.IsFinal()) {
		bg.StartKickoff();
		m_backdropKickoffIssued = true;
	}
	bg.Update(deltaMicroseconds);
	// 見せる段階(段階③): ロゴが出てからの秒は演出の時計から(ヘッドレスは1フレーム固定の dt の合計=決定的)。演出の無いタイトル(RPC の mode=on)は
	// キックオフからの秒を数える。
	double sinceLogo = -1.0;
	if (m_intro.IntroActive()) {
		if (m_intro.IsFinal() && m_intro.LogoShownAt() >= 0.0) {
			sinceLogo = std::max(0.0, m_intro.Time() - m_intro.LogoShownAt());
		}
	} else if (m_backdropKickoffIssued) {
		sinceLogo = m_backdropStaticSeconds;
		m_backdropStaticSeconds += static_cast<double>(deltaMicroseconds) * 1.0e-6;
	}
	bg.SetShow(TitleBackdropMatch::ComputeShow(TitleBackdropMatch::GetParams(), sinceLogo), sinceLogo);
}

void TitleScene::PlanExplosion()
{
	// 種類: プレイヤーが選んだ種類。ランダムなら、タイトル専用の乱数で直前と違う種類を選ぶ(試合の Pick・直前の種類には触れない)。
	const int setting = GoalExplosionStyle::Setting();
	int kind = setting;
	if (setting < 0 || setting >= GoalExplosionStyle::Count) {
		const int n = (g_lastTitleRandomKind >= 0) ? GoalExplosionStyle::Count - 1 : GoalExplosionStyle::Count;
		kind = std::uniform_int_distribution<int>(0, n - 1)(TitleRng());
		if (g_lastTitleRandomKind >= 0 && kind >= g_lastTitleRandomKind) ++kind;
		g_lastTitleRandomKind = kind;
	}
	uint32_t seed = static_cast<uint32_t>(TitleRng()());
	if (seed == 0) seed = 0x9E3779B9u;
	m_plannedKind = kind;
	m_plannedSeed = seed;
}

namespace {
	// 起動演出の爆発の出来事の値(出来事の型を値の入れ物として使うだけ。GameEvents には積まない)。
	GameEvents::Event MakeTitleExplosionEvent(int kind, uint32_t seed, float speed)
	{
		GameEvents::Event e;
		e.type = GameEvents::Type::GoalScored;
		e.team = 0;
		e.value = 0;
		e.position = Vector3(0.0f, 1.2f, EffectArenaInfo::Current().goalLineZ + 0.9f);
		e.strength = speed;
		e.variant = kind;
		e.seed = seed;
		return e;
	}
	float MidSpeed()
	{
		const float low = GoalExplosionStyle::IntensitySpeedLow();
		const float high = GoalExplosionStyle::IntensitySpeedHigh();
		return low + 0.5f * (high - low);	// 強さ I=1.0(プレビューと同じ)
	}
}

void TitleScene::WarmExplosion()
{
	m_warmed = true;
	if (m_plannedKind < 0) PlanExplosion();
	const EffectDef& def = GoalExplosionDef();
	if (!def.create) return;
	const auto t0 = std::chrono::steady_clock::now();
	MenuStage& stage = MenuStage::Get();
	stage.PublishEffectArenaInfo();
	std::unique_ptr<IEffect> warm = def.create(MakeTitleExplosionEvent(m_plannedKind, m_plannedSeed, MidSpeed()));
	if (warm) {
		warm->Update(1.0f / 65.0f);
		warm->Draw3D(stage.CameraPosition());	// 黒の下で1回だけ(見えない)。画面フラッシュ(Draw2D)は呼ばない
	}
	m_warmMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
	LOG_INFO("Title", "title intro: warmed up the goal explosion (%s) under the black screen in %.1f ms", GoalExplosionStyle::Id(m_plannedKind), m_warmMs);
}

float TitleScene::BackdropBrightness() const
{
	const float p = TitleBackdropMatch::GetParams().brightness;
	return (p < 0.0f) ? m_intro.StageBrightness() : std::clamp(p, 0.0f, 1.0f);
}

void TitleScene::LeaveTitle(bool flowStarted)
{
	MenuStage::Get().ClearTitleIntro();	// 暗さの倍率を1へ(MenuStage も、今のシーンがタイトルでなくなったフレームに自分で消す)
	// 背景のボット戦(段階③): セレクトへの切り替わりが始まったら渡す(UI が先に出る間は止めた絵で描き、寄りが終わった最初のフレームか、
	// 途中で別の画面へ進んだときに MenuStage が片付ける=押したフレームで片付けない)。始まらなかったら(ヘッドレス・MenuFlow がオフ・--arena)ここで片付ける。
	TitleBackdropMatch& bg = TitleBackdropMatch::Get();
	if (flowStarted && bg.Alive() && bg.Owner() == static_cast<const void*>(static_cast<IScene*>(this))) {
		bg.HandOverToFlow(m_lastDrawnMatch);
	} else {
		TitleBackdropMatch::ReleaseIfAlive("leave_title");
	}
}

void TitleScene::UpdateIntroStage(float dt)
{
	const float step = std::clamp(dt, 0.0f, 0.1f);
	const double t = m_intro.Time();
	const TitleIntro::Schedule& sched = m_intro.GetSchedule();
	const TitleIntro::Params& tl = m_intro.Timeline();
	const float goalLineZ = EffectArenaInfo::Current().goalLineZ;

	// 爆発: 時刻がサビを過ぎた最初のフレーム(か飛ばしたフレーム)に1回だけ始める。
	if (m_intro.ConsumeExplosionDue()) {
		StartExplosion();
	}
	if (m_explosion) {
		m_explosion->Update(step);
		if (m_explosion->IsFinished()) {
			m_explosion.reset();
		}
	}

	// ボールは暗いアリーナの間だけ。演出のカメラは、演出を流したタイトルでは暗いアリーナからずっと(ロゴの後・飛ばした後は Goal のまま止める)。
	// 演出を流さずに始まった静止したタイトル(IntroActive が偽)は上書きしない=今までの構図(MenuStageParams::kTitle)。
	const bool arena = (m_intro.GetPhase() == TitleIntro::Phase::Arena) || (m_intro.IntroActive() && m_intro.GetPhase() == TitleIntro::Phase::Preload);
	m_ball = arena ? TitleIntro::ComputeBall(tl, sched, t, goalLineZ) : TitleIntro::BallPose{};
	const bool atGoal = m_intro.IsFinal() && m_intro.IntroActive();
	m_cam = (arena || atGoal) ? TitleIntro::ComputeCamera(tl, sched, t, atGoal) : TitleIntro::CameraPose{};

	if (GetAppConfig().headless) {
		return;	// ヘッドレスは描画しないので、背景(MenuStage)を作らない・触らない(値は RPC で読める)
	}
	const float bright = m_intro.StageBrightness();
	if (!arena && !m_cam.active && bright >= 0.9999f) {
		MenuStage::Get().ClearTitleIntro();	// 上書きなし=今までの静止したタイトルと同じ描画
		return;
	}
	MenuStage::TitleIntroOverlay o;
	o.brightness = bright;
	o.cameraOverride = m_cam.active;
	o.camPos = m_cam.position;
	o.camLookAt = m_cam.lookAt;
	o.fovHorizontal = m_cam.fovHorizontal;
	o.showBall = m_ball.visible;
	o.ballPos = m_ball.position;
	o.ballRot = Quaternion::CreateFromAxisAngle(m_ball.spinAxis, m_ball.spinAngle);
	o.ballRadius = TitleIntro::kBallRadius;
	o.ballTint = std::sqrt(std::max(bright, 0.0f));	// 暗いアリーナでもボールが見えるよう、明るさの倍率より明るく(0.30 → 約0.55)
	MenuStage::Get().SetTitleIntro(static_cast<IScene*>(this), o);
}

void TitleScene::StartExplosion()
{
	// 種類と seed は演出の始まりに決めてある(PlanExplosion。黒の下の暖機と同じ種類)。
	if (m_plannedKind < 0) PlanExplosion();
	const int kind = m_plannedKind;
	const uint32_t seed = m_plannedSeed;
	m_plannedKind = -1;

	// 強さは I=1.0(プレビューと同じ。強さの式の真ん中の速さ)。位置はプレビューと同じ(オレンジのゴール=+Z の、ゴールラインの0.9m奥・高さ1.2m。青が得点した形)。
	// 出来事の型を値の入れ物として使うだけで、GameEvents には積まない(得点・リプレイ・GOAL! の文字・観客の歓声・出来事の数に触れない)。
	const float speed = MidSpeed();
	const EffectDef& def = GoalExplosionDef();
	m_explosion = def.create ? def.create(MakeTitleExplosionEvent(kind, seed, speed)) : nullptr;

	// 音: 種類の行の名前で鳴らす(組 goal_variant の名前では鳴らさない)。音量はプレビューと同じ式 × ExplosionVolume。
	// noDuck: この声はメニューの BGM のダッキングに数えない(タイトルでは BGM を下げない。プレビューのダッキングはそのまま)。
	bool played = false;
	if (SoundSettings::EventSoundsEnabled()) {
		Sound::PlayParams gp;
		gp.hasPosition = false;
		gp.volume = GoalExplosionStyle::VolumeScale(GoalExplosionStyle::Intensity(speed)) * std::max(0.0f, m_intro.Timeline().explosionVolume);
		gp.pitch = 1.0f;
		gp.noDuck = true;
		played = Sound::PlayOneShot(GoalExplosionStyle::SoundName(kind), gp);
	}
	m_intro.NoteExplosionStarted(kind, seed, played);
	LOG_INFO("Title", "title intro: goal explosion %s (seed %u, sound %s)", GoalExplosionStyle::Id(kind), seed, played ? "played" : "not played");
}

void TitleScene::DrawIntroOverlay()
{
	// 画面全体(16:9以外の余白も含む)を黒で覆い、アイコンの段階はその上にアイコンを重ねる。アリーナの段階は黒が薄くなって消える。
	const float black = m_intro.BlackAlpha();
	if (black > 0.0f) {
		Hud2D::FillScreen(Color(0.0f, 0.0f, 0.0f, black));
	}
	const float icon = m_intro.IconAlpha();
	if (icon > 0.0f) {
		Ui::DrawIcon(Vector2(Ui::Theme::kTitleIconCenterX, Ui::Theme::kTitleIconCenterY), icon);
	}
}

void TitleScene::dispose()
{
	TitleBackdropMatch::ReleaseIfAlive("title_dispose");	// 終了時(SceneManager::Dispose)に、Renderer より先に
	m_explosion.reset();
	MenuStage::Get().ClearTitleIntro();
	GoalExplosionPreview::ReleaseSharedGpu();	// 起動演出の爆発の共有の GPU 資源(何度呼んでもよい。終了時に Renderer より先に)
	Ui::ReleaseLogo();	// 2回呼んでも安全
	Ui::ReleaseIcon();	// 2回呼んでも安全
	MenuStage::Get().Release();	// 2回呼んでも安全。終了時に全シーンのdispose()から呼ばれ、Renderer::Disposeより先にGPU資源を解放する
}

const char* TitleScene::PromptText(int device)
{
	const InputDevice::Kind kind = (device == 0) ? InputDevice::Kind::Keyboard : (device == 1) ? InputDevice::Kind::Pad : InputDevice::Current();
	return (kind == InputDevice::Kind::Pad) ? "PRESS ANY BUTTON" : "PRESS ANY KEY";
}

void TitleScene::AddMenuFlowWindow()
{
	// 保存グループは Title Intro と同じ Menu(「保存」は Menu.ini 全体=Title Intro・Title Background の項目も一緒に書く)。固定ID "MenuFlow" は変えないこと。
	// ツリー MenuFlow=タイトル → セレクトの切り替わり、ツリー MenuReturn=セレクトへ戻るときの寄り(2026-12-16、⑥の段階1)。
	TuningWindows::Add("Menu Flow", "MenuFlow", []() {
		if (ImGui::Button("保存")) {
			TitleIntro::SaveSettings();
		}
		ImGui::SameLine();
		if (ImGui::Button("保存値を読み込む")) {
			TitleIntro::LoadSettings();
		}
		ImGui::SameLine();
		const std::string& status = Tune::StatusText("Menu");
		ImGui::TextDisabled("%s", !status.empty() ? status.c_str() : (Tune::HasSavedFile("Menu") ? "保存ファイルあり" : "未保存(初期値)"));
		MenuFlow::DrawTuningUI();
		ImGui::Separator();
		const MenuStage::FlowStats fs = MenuStage::Get().GetFlowStats();
		ImGui::Text("種類: %s  段階: %s  経過: %.3f 秒", (fs.active && fs.kind == 1) ? "戻るときの寄り" : (fs.active ? "タイトル → セレクト" : "なし"),
			MenuFlow::PhaseName(static_cast<MenuFlow::Phase>(fs.phase)), fs.time);
		ImGui::Text("タイトル → セレクト: 始めた %d  終わった %d  途中で終えた %d", fs.starts, fs.finished, fs.cancelled);
		ImGui::Text("戻るときの寄り: 始めた %d  終わった %d  途中で終えた %d", fs.retStarts, fs.retFinished, fs.retCancelled);
		ImGui::TextDisabled("タイトルで何かボタンを押すとタイトル → セレクト、ほかの画面からセレクトへ戻ると戻るときの寄りが流れます。");
	});
}

void TitleScene::RegisterMenuTuningWindows()
{
#ifdef _DEBUG
	TitleIntro::EnsureSettingsLoaded();	// Menu.ini をまだ読んでいなければ読む(タイトルを通らずに入ったとき。プロセスで1回)
	TuningWindows::Clear();
	AddMenuFlowWindow();
	TuningWindows::Load();
	DebugUI::RedistDebugFunction([]() { TuningWindows::Draw(); });
#endif
}
