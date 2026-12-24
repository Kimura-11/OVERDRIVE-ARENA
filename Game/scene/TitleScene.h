#pragma once
//==============================================================================
// TitleScene.h
//
//   タイトル画面です。何かボタン(キーボード・Xbox・ジョイスティック・マウスの左クリック。Esc・Altの単独押し・F1・F9・F11・
//   Alt+何かは除く)を押すとSelectScene(モード選択画面)へ遷移します。見た目は仮(Hud2Dの簡易な表示)。
//
//   シーン遷移ループ: TitleScene → SelectScene → ArenaScene → (ボット戦のみ)ResultScene
//   → SelectScene → ...(トレーニングはポーズ画面の「セレクトに戻る」でSelectSceneへ戻る。ArenaScene.h参照)
//   (リザルトの行き先は、以前はTitleSceneだった。2026-11-16からSelectScene。タイトルは起動時だけ)
//
//   起動演出(2026-12-07、段階①。scene/TitleIntro): 窓のある通常の起動の、プロセスの最初のタイトルだけ、黒 → アイコン → 黒 → アリーナ →
//   ロゴの順に出す。演出の途中の「何かボタン」は最後の状態へ飛ばす(その入力ではセレクトへ進まない)。演出が無いとき(--rpc・ヘッドレスの既定、
//   GOTO_SCENE で戻ったとき)は、今までと同じ静止したタイトルから始まる。
//==============================================================================
#include "../system/IScene.h"
#include "../menu/IMenuScene.h"
#include "TitleIntro.h"
#include <memory>

class IEffect;

class TitleScene : public IScene, public Menu::IMenuScene {
public:
	~TitleScene();
	void init() override;
	void update(uint64_t deltaMicroseconds) override;
	void draw(uint64_t deltaMicroseconds) override;
	void dispose() override;

	Menu::ScreenMenu& GetScreenMenu() override { return m_menu; }
	const char* GetScreenName() const override { return "title"; }
	// メニューの BGM(2026-12-08、段階②・③): 起動演出の時計が始まる(Boot・Preload が終わる)までは始めない=時計の0で曲の頭から流れる。
	// サビが早すぎて曲の始まりを遅らせるときは、その時刻まで待つ(段階③)。曲が始まる前に演出を飛ばしたときだけ、サビの位置から始める。
	// 別の画面からタイトルへ入ったときは、曲の頭から流し直す(静止したタイトルから始まるとき)。
	bool BgmReady() const override { return m_intro.BgmReady(); }
	bool RestartsBgmOnEnter() const override { return true; }
	double BgmStartSeconds() const override { return m_intro.BgmStartSeconds(); }

	// 検証用(RPC GET_TITLE_INTRO / SET_TITLE_INTRO)。
	TitleIntro::Controller& Intro() { return m_intro; }
	void RestartIntro();				// mode=play: 演出を最初(Boot)から流し直す
	// 起動演出の爆発の種類がランダムのときの乱数(タイトル専用。試合の GoalExplosionStyle::Pick・直前の種類には触れない)。RPC SET_TITLE_INTRO exp_seed= で固定できる。
	static void SetExplosionSeed(uint32_t seed);
	// タイトルの点滅する文言(2026-12-15、段階4)。直前に入力した機械がキーボード(マウスを含む)なら "PRESS ANY KEY"、コントローラーなら "PRESS ANY BUTTON"。
	// device: 0=キーボード、1=コントローラー、-1=今の InputDevice::Current()。描画と RPC の GET_TITLE_INTRO(prompt=)が使う。
	static const char* PromptText(int device = -1);
	// 調整用のウインドウ「Menu Flow」(固定ID MenuFlow)を TuningWindows に足す(タイトルの init と、ほかのメニューの画面の RegisterMenuTuningWindows から)。
	static void AddMenuFlowWindow();
	// Debug だけ(2026-12-16、⑥の段階1): セレクト・VS ボット設定・ゴール爆発の種類を選ぶ画面・リザルトの init から呼び、メニューバーの Tuning に
	// ウインドウ「Menu Flow」を出す(TuningWindows を作り直して DebugUI に登録する)。Release では何もしない。
	static void RegisterMenuTuningWindows();
	bool ExplosionAlive() const { return m_explosion != nullptr; }
	const TitleIntro::BallPose& LastBall() const { return m_ball; }
	const TitleIntro::CameraPose& LastCamera() const { return m_cam; }
	int SeeksIssued() const { return m_seeksIssued; }
	double WarmMs() const { return m_warmMs; }
	int PlannedKind() const { return m_plannedKind; }
	// タイトルの背景のボット戦(2026-12-13、段階④の①。gameplay/TitleBackdropMatch)。RPC SET_TITLE_BG mode= が、今のタイトルで作り直す(作る条件を満たさなければ片付ける)。
	void RestartBackdrop(const char* reason);
	bool BackdropWanted() const { return m_backdropWanted; }

private:
	void DrawIntroOverlay();			// 演出の途中の黒・アイコン(ロゴより前の段階)
	void UpdateIntroStage(float dt);	// 段階③: 暗さの倍率・ボール・演出のカメラを MenuStage へ渡し、爆発を始めて進める
	void StartExplosion();			// 段階③: ゴール爆発を1つ作り、同じ種類の音を鳴らす(試合の流れは通さない)
	void PlanExplosion();			// 爆発の種類と seed を先に決める(演出の始まり。下の暖機と本番で同じ種類にする)
	void WarmExplosion();			// 黒の下(Preload の描画)で同じ種類の爆発を1回だけ描いて捨て、シェーダーと画像を先に読む(サビの瞬間に引っかからないように)
	void LeaveTitle(bool flowStarted = false);	// タイトルを出る(MenuStage の上書きを消す。背景のボット戦は、セレクトへの切り替わりが始まったら渡し、そうでなければ片付ける)
	void UpdateBackdrop(uint64_t deltaMicroseconds);	// 背景のボット戦を作る・キックオフを始める・見せずに進める(段階④の①)

	Menu::ScreenMenu m_menu;
	TitleIntro::Controller m_intro;
	float m_blinkSeconds = 0.0f;	// "PRESS ANY BUTTON" の点滅の時間(updateの経過時間を積算。1フレームの上限あり)
	std::unique_ptr<IEffect> m_explosion;	// 起動演出のゴール爆発(段階③。ゴール爆発の種類を選ぶ画面のプレビューと同じ専用の入口)
	TitleIntro::BallPose m_ball;
	TitleIntro::CameraPose m_cam;
	bool m_seekIssued = false;
	int m_seeksIssued = 0;
	int m_plannedKind = -1;
	uint32_t m_plannedSeed = 0;
	bool m_warmed = false;
	double m_warmMs = -1.0;
	// タイトルの背景のボット戦(段階④の①)。作るのは起動演出の Preload(黒の下)、キックオフはロゴが出た瞬間。段階①は見せない。
	bool m_backdropWanted = false;		// このタイトルで背景を作るか(TitleBackdropMatch::ShouldCreate)
	bool m_backdropCreated = false;		// このタイトルで作った
	bool m_backdropKickoffIssued = false;	// キックオフを始めた
	double m_backdropStaticSeconds = 0.0;	// 演出の無いタイトル(RPC の mode=on)で、キックオフからの秒(見せる時間割の時計の代わり)
	bool m_backdropWarmed = false;		// 黒の下で背景の試合を1回描いた(GPU 資源を作るため)
	bool m_lastDrawnMatch = false;		// 直近に描いたのが背景の試合の絵か(セレクトへの切り替わりの始まりの絵)
	float BackdropBrightness() const;	// 背景の試合に掛ける暗さ(-1=タイトルの暗さ)
};
