#pragma once
//==============================================================================
// MenuStage.h
//
//   メニューの画面(タイトル・セレクト・VS ボット設定・リザルト・ゴール爆発の種類を選ぶ画面)の背景。アリーナ(床・壁・ガラス・ゴールポスト)と空・スタジアム(ArenaBackdrop)、
//   セレクトでは車(CarModel)を、画面ごとの固定カメラで描く。見た目だけで、物理は動かさない(Arena が物理世界を要求するので、
//   何もしない NullPhysicsWorld を渡して使う)。試合中の描画(ArenaScene)・Arena・ArenaBackdrop・CarModel の中身は変えていない。
//
//   [資源の寿命(CLAUDE.md 既知の問題(H)との関係)]
//     SceneManager は同名シーンの再入場で古いインスタンスを dispose() なしで捨てるので、各メニューシーンが背景を持つと、
//     入るたびにメッシュ生成・シェーダーのコンパイルをやり直し、切り替えの瞬間は2つ生きる。
//     そこで背景は常駐のシングルトンにして、最初の Draw で1回だけ作り、3画面とすべての出入りで使い回す。
//     ヘッドレスは draw を呼ばないので何も作られない。解放は Release()(2回呼んでも安全)で、各メニューシーンの dispose() から呼ぶ。
//     SceneManager::Dispose は終了時に全シーンの dispose() を呼び、game.cpp はその後に Renderer::Dispose を呼ぶので、
//     GPU資源は Renderer より先に解放される。
//
//   [試合と見た目をそろえる]
//     アリーナ(芝の色・ガラス・照明など)と背景(空・太陽・スタジアム)の見た目は、試合と同じ Tune の保存値
//     (settings/Arena.ini と settings/Backdrop.ini)を、試合と同じ DrawTuningUI+Tune::LoadGroup で読む。作ったときと、
//     メニューシーンに入るたび(MarkSettingsStale。試合で保存した値を拾うため)に読む。値が変わらなければ何も作り直さない。
//==============================================================================
#include <memory>
#include <functional>
#include "../system/camera.h"
#include "MenuStageParams.h"
#include "MenuFlow.h"
#include <chrono>

class NullPhysicsWorld;
class Arena;
class ArenaBackdrop;

class MenuStage {
public:
	enum class Screen { Title = 0, Select = 1, VsBotSetup = 2, Result = 3, GoalExplosion = 4 };
	static constexpr int kScreenCount = 5;

	static MenuStage& Get();

	// 背景を描く(各メニューシーンの draw から)。最初の呼び出しで資源を作る。カメラの行列もここで設定する。
	void Draw(Screen screen);

	// 資源を解放する(各メニューシーンの dispose() から。2回呼んでも安全。解放後に Draw すると作り直す)。
	void Release();

	// 資源を先に作る(タイトルの起動演出が、黒い画面の間に update から呼ぶ。2026-12-07)。作ってあれば何もしない。
	// 空・スタジアムなど最初の Draw で作る GPU 資源は残るので、演出はこの後の1回の Draw を黒の下で済ませてから時計を始める。
	void Preload() { EnsureCreated(); }

	// 次の Draw で、保存値(Arena.ini / Backdrop.ini)を読み直す(各メニューシーンの init から)。
	void MarkSettingsStale() { m_settingsStale = true; }

	// タイトルの起動演出(2026-12-08、段階③)だけが使う上書き。TitleScene が毎フレーム SetTitleIntro で渡す。
	// ・brightness: 自分のアリーナ(床・壁の照明)と背景(空・太陽・スタジアム・観客)と天井の梁の明るさの倍率(1=いつもの見た目)。
	//   試合と共有の値(Arena・ArenaBackdrop の照明の色、Renderer の平行光、CrowdParams の明るさ)を、この Draw の間だけ掛けて、描いた後に元へ戻す。
	//   保存値の読み込み(MarkSettingsStale → ReloadSettings)の後に掛けるので、読み込みで消えない。自己発光の飾り(縁の線・根元の光・梁の光の棒・
	//   ゴールの枠・ブーストパッド・スタジアムの照明)は明るいまま。ブルームは足さない。
	// ・camera: 演出のカメラ(暗いアリーナの間)。・ball: ボール(BallModel)と床の目印(BallMarker)を描く。
	// 効くのは、渡したシーンが今のシーンで、画面が Title のときだけ(ロード画面はタイトルのカメラを使うが、暗くしない)。
	// 今のシーンが owner でなくなったフレーム(タイトルを出たフレーム)に、自動で消える(倍率は1へ)。ClearTitleIntro でも消せる。
	struct TitleIntroOverlay {
		float brightness = 1.0f;
		bool cameraOverride = false;
		Vector3 camPos = Vector3::Zero;
		Vector3 camLookAt = Vector3::Zero;
		float fovHorizontal = 90.0f;
		bool showBall = false;
		Vector3 ballPos = Vector3::Zero;
		Quaternion ballRot = Quaternion::Identity;
		float ballRadius = 0.9175f;
		float ballTint = 1.0f;		// ボールの色に掛ける明るさ(暗いアリーナでも見えるよう、明るさの倍率より明るくする)
	};
	void SetTitleIntro(const void* owner, const TitleIntroOverlay& overlay);
	void ClearTitleIntro();
	bool TitleIntroActive() const { return m_introOwner != nullptr; }
	float LastBrightness() const { return m_lastBrightness; }	// 直近の Draw で掛けた明るさの倍率(RPC。1=掛けていない)

	// 画面どうしの切り替わりの動き(2026-12-08、段階⑤。gameplay/MenuFlow)。今はタイトル → セレクトだけ。
	// TitleScene が「何かボタン」でセレクトへ進むとき(SetCurrentScene の直前)に BeginTitleToSelect を呼ぶ。始まりの絵は、直前の Draw で使った
	// カメラと暗さの倍率(タイトルの最後の絵)。最初にセレクトを描いたシーンに結びつき、そのシーンが今のシーンでなくなるか、セレクト以外の画面を
	// 描いたら(決定して次の画面へ進んだ・ロード画面)、そこで終わる。時刻は SelectScene::update が AdvanceFlow で進める。状態をシーンの外に
	// 持つのは、シーンの dispose() が呼ばれない既知の問題(H)の影響を受けないため(F「セレクトへ戻るときの寄り」でも使う予定)。
	// 始めたら true(MenuFlow がオフなら false=今までのカット)。
	bool BeginTitleToSelect();
	// タイトルの最後の絵を外から渡す(2026-12-14、タイトルの背景のボット戦の段階③。最後に描いたのが背景の試合だったとき、
	// その絵のカメラと暗さを切り替わりの始まりにする)。BeginTitleToSelect の直前に呼ぶ。
	void SetTitleLastFrame(const Vector3& position, const Vector3& lookAt, float fovHorizontal, float brightness);
	// セレクトへ戻るときの寄り(2026-12-16、⑥の段階1=F。MenuFlow::ComputeReturn)。セレクトへ戻る出口の4つ(VS ボット設定の戻る・ゴール爆発の種類を選ぶ画面の戻る・
	// リザルトの「セレクトに戻る」・試合からセレクト)が、SetCurrentScene("SelectScene") の直前に呼ぶ(SelectScene::ReturnToSelect)。
	// 始まりは前の画面の絵に関係なく「車から見た決まった広い位置」。結びつけ方・途中で終える決まり・時刻の進め方はタイトル → セレクトと同じ
	// (最初にセレクトを描いたシーンに結びつき、セレクト以外を描くか、そのシーンが今のシーンでなくなったら終わる。SelectScene::update の AdvanceFlow)。
	// ヘッドレス(背景を描かない)と MenuReturn の Enabled がオフのときは何もせず false(=今までのカット)。
	bool BeginReturnToSelect();
	void AdvanceFlow(float dt);
	float FlowUiAlpha() const;		// セレクトの UI に掛ける不透明度(動いていなければ1)
	struct FlowStats {
		bool active = false;
		int phase = 0;				// 0=none 1=ui 2=glide
		double time = 0.0;			// 押してからの経過[s]
		double remaining = 0.0;
		float uiAlpha = 1.0f;
		float glideU = 0.0f;
		float brightness = 1.0f;
		int frozenDraws = 0;		// UI が先に出る間に、タイトルの背景の試合の止めた絵を描いた回数
		double bgReleaseFrameMs = -1.0;	// タイトルの背景を片付けたフレームの長さ(その Draw の始まりから次の Draw の始まりまで[ミリ秒])
		double bgReleaseMs = -1.0;		// 片付けそのものの時間[ミリ秒]
		double flowMaxFrameMs = 0.0;	// 切り替わりの間(片付けのフレームを含む)の Draw の間隔の最大[ミリ秒]
		int bgReleases = 0;
		int starts = 0, finished = 0, cancelled = 0;	// タイトル → セレクトの回数(戻るときの寄りは数えない)
		int kind = 0;									// 動いている切り替わりの種類(0=title=タイトル → セレクト、1=return=セレクトへ戻るときの寄り)
		int retStarts = 0, retFinished = 0, retCancelled = 0;	// セレクトへ戻るときの寄りの回数
	};
	FlowStats GetFlowStats() const;

	// 画面に入るときのフェード(2026-12-16、⑥の段階2=E。MenuFlow::FadeAt)。本物の入口(セレクトの「VS ボット」「ゴール爆発」、試合の終わりのリザルト、
	// セレクトへ戻る4つの出口)が SetCurrentScene の直前に BeginScreenFade を呼ぶ。その画面を最初に描いたシーンに結びつき、そこが t=0。
	// ほかの画面を描くか、そのシーンが今のシーンでなくなったら終わる(途中で次の画面へ進んだ)。時刻は各画面の update が AdvanceScreenFade で進める。
	// 状態をシーンの外に持つのは、シーンの dispose() が呼ばれないため(CLAUDE.md 既知の問題 (H))。
	// ヘッドレス(背景を描かない)と MenuScreenFade の Enabled がオフのときは何もせず false。RPC の GOTO_SCENE はここを通らない(フェードなし)。
	bool BeginScreenFade(Screen screen);
	void AdvanceScreenFade(float dt);
	// 各画面の HUD の関数(DebugUI::RedistHUDFunction)の中で使う。DrawScreenFadeBackdrop は UI より先(3D の背景に暗い紺を重ねる)、
	// ScreenFadeUiAlpha は UI に掛ける不透明度(フェードしていなければ1)、DrawScreenName は UI のフェードの中で UI より先(=UI の一番下)。
	void DrawScreenFadeBackdrop(Screen screen) const;
	float ScreenFadeUiAlpha(Screen screen) const;
	void DrawScreenName(Screen screen) const;
	static const char* ScreenName(Screen screen);	// VS BOT・GOAL EXPLOSION・RESULTS。ほかの画面は nullptr(画面名なし)
	// 上の3つをまとめて使う: 暗い紺 → beforeUi(フェードを掛けない。ゴール爆発の画面の画面フラッシュ)→ UI のフェードの中で画面名 → drawUi。
	// extraUiAlpha は UI にさらに掛ける不透明度(セレクトのタイトル → セレクトの UI のフェード)。不透明度が1なら今までどおりそのまま描く。
	void DrawScreenHud(Screen screen, const std::function<void()>& drawUi, float extraUiAlpha = 1.0f, const std::function<void()>& beforeUi = nullptr) const;
	struct FadeStats {
		bool active = false;		// 結びついたシーンが今のシーンでフェードしている
		int screen = -1;			// フェードする画面(Screen の番号。動いていなければ -1)
		double time = 0.0;
		float uiAlpha = 1.0f;
		float backdropAlpha = 0.0f;
		int starts = 0, finished = 0, cancelled = 0;
		int nameDraws = 0;			// 画面名を描いた回数(累計)
		float nameSize = 0.0f;		// 直近に描いた画面名の大きさ[仮想px](幅に収めるため小さくしたときはその値)
		float nameX0 = 0.0f, nameY0 = 0.0f, nameX1 = 0.0f, nameY1 = 0.0f;	// 直近に描いた画面名の外接矩形[仮想px](行の高さで)
	};
	FadeStats GetFadeStats() const;
	// セレクトでカメラを車の周りに回す(2026-12-16、⑥の段階3=D。MenuFlow::OrbitStep / OrbitPose)。SelectScene::update が毎フレーム呼ぶ。
	// 状態はそのフレームの今のシーン(セレクト)に結びつけ、ほかのシーンになっていたら忘れる(セレクトを出たら忘れる)。セレクト以外の画面を描いたときも忘れる。
	// セレクトを描くとき、切り替わり(MenuFlow)の途中でなく、回していればそのカメラで描く(回していなければプリセットそのまま=今までの絵)。
	void UpdateSelectOrbit(const MenuFlow::OrbitInput& in, float dt);
	void ResetSelectOrbit();
	struct OrbitStats {
		bool live = false;			// 今のシーンに結びついている
		bool identity = true;		// 回していない
		float yawDeg = 0.0f, pitchDeg = 0.0f, basePitchDeg = 0.0f;
		float idle = 0.0f;
		bool stickNeedsRelease = true, autoRotating = false, lastBlocked = false;
		int updates = 0, resets = 0, orbitDraws = 0;
	};
	OrbitStats GetOrbitStats() const;	// テスト用(RPC SET_MENU_FADE。保存しない): 画面名の色と不透明度を一時的に替える(撮影で画面名の場所を数えるため)。alpha<0 で調整値に戻す。
	void SetNameTestOverride(bool colorOn, float r, float g, float b, float alpha);
	// 今使っているプリセット(Debug の調整パネルと同じ値。保存しない)。RPC SET_MENU_STAGE(構図の計測・テスト用)が読み書きする。
	MenuStageParams::Preset GetLivePreset(Screen s) const { return m_live[static_cast<int>(s)]; }
	// (2026-12-16) the Select preset pulled back by MenuFlow::GetFraming().distanceScale and the car moved sideways by carShiftX (what Select actually uses;
	// 1.0 and 0 = the live preset itself).
	MenuStageParams::Preset SelectFramed() const { return MenuFlow::FramedSelect(m_live[static_cast<int>(Screen::Select)], MenuFlow::GetFraming().distanceScale, MenuFlow::GetFraming().carShiftX); }
	void SetLivePreset(Screen s, const MenuStageParams::Preset& p) { m_live[static_cast<int>(s)] = p; }
	void ResetLivePreset(Screen s);
	// 直近の Draw のカメラ(RPC GET_MENU_STAGE の cam_*)。
	Vector3 LastCameraLook() const { return m_lastCamLook; }
	Vector3 LastCameraUp() const { return m_lastCamUp; }	// the up vector of the last Draw (world up unless the Select orbit is turned)
	float LastCameraFov() const { return m_lastCamFov; }

	// 直近の Draw で使ったカメラの位置(ゴール爆発のプレビューの Draw3D に渡す。2026-11-26)。
	Vector3 CameraPosition() const;
	// 演出が読むアリーナの寸法(EffectArenaInfo)を、背景のアリーナから渡す(ArenaScene::draw と同じ式。ゴール爆発のプレビュー用)。
	// まだ作られていなければ(ヘッドレス・最初の Draw の前)何もしない。
	void PublishEffectArenaInfo() const;

	// 検証用の数(RPC GET_MENU_STAGE)。
	struct Stats {
		bool exists = false;
		int created = 0;			// 資源を作った回数(Arena::Init を呼んだ回数と同じ)
		int released = 0;			// 解放した回数
		int draws = 0;				// Draw の回数
		int settingsReloads = 0;	// 保存値の読み込み(作ったときを含む)の回数
		int screen = -1;			// 最後に描いた画面(0=title 1=select 2=vsbot_setup 3=result 4=goal_explosion)
		int screenSwitches = 0;		// 画面が替わった回数
		double createMs = 0.0;		// 最初の作成にかかったCPU時間[ms]
		double lastSwitchDrawMs = 0.0;	// 画面が替わった最初の Draw のCPU時間[ms]
		double lastDrawMs = 0.0;	// 直近の Draw のCPU時間[ms](描画命令の発行まで。GPU時間ではない)
		double maxDrawMs = 0.0;		// 作成した回を除く Draw のCPU時間の最大[ms]
	};
	static Stats GetStats();

#ifdef _DEBUG
	// Debugビルドだけ: 調整パネル「Menu Stage」(スライダーは保存しない。「C++の定数としてコピー」ボタン)を、各メニューシーンの init から登録する。
	static void RegisterDebugPanel();
	// Debugビルドだけ: パネルの「リザルトを開く」ボタンの要求を実行する(各メニューシーンの update から。ImGuiの描画中にシーンを切り替えると
	// DebugUIの関数の一覧を回している最中に消えるので、ボタンは要求を覚えるだけにして、切り替えは update の中で行う)。
	static void ApplyDebugRequest();
#endif

private:
	MenuStage();
	~MenuStage();
	MenuStage(const MenuStage&) = delete;
	MenuStage& operator=(const MenuStage&) = delete;

	bool EnsureCreated();
	void ReloadSettings();
	void ReleaseHandedOverBackdrop(const char* reason);	// タイトルの背景(切り替わりへ渡されたもの)を片付ける
#ifdef _DEBUG
	void DrawDebugPanel();
#endif

	std::unique_ptr<NullPhysicsWorld> m_world;
	std::unique_ptr<Arena> m_arena;
	std::unique_ptr<ArenaBackdrop> m_backdrop;
	Camera m_camera;

	MenuStageParams::Preset m_live[kScreenCount];	// 今使っている値(起動時は MenuStageParams の定数。Debugの調整パネルがここを動かす)
	bool m_settingsStale = false;
	Stats m_stats;
	Screen m_lastScreen = Screen::Title;
	const void* m_introOwner = nullptr;	// タイトルの起動演出の上書きを渡したシーン(nullptr=上書きなし)
	TitleIntroOverlay m_intro;
	float m_lastBrightness = 1.0f;
	bool m_lastCamValid = false;
	Vector3 m_lastCamPos = Vector3::Zero;
	Vector3 m_lastCamLook = Vector3::Zero;
	Vector3 m_lastCamUp = Vector3(0.0f, 1.0f, 0.0f);
	float m_lastCamFov = 90.0f;

	// 切り替わりの動き(段階⑤)
	bool m_flowActive = false;
	const void* m_flowOwner = nullptr;	// 最初にセレクトを描いたシーン(nullptr=まだ描いていない)
	double m_flowTime = 0.0;
	MenuFlow::StartPose m_flowStart;
	MenuFlow::Pose m_flowLast;
	int m_flowFrozenDraws = 0;
	bool m_bgReleasePending = false;	// 前の Draw で背景を片付けた(このフレームの長さを次の Draw で測る)
	std::chrono::steady_clock::time_point m_prevDrawStart{};
	bool m_prevDrawValid = false;
	bool m_prevDrawInFlow = false;
	double m_bgReleaseFrameMs = -1.0;
	double m_bgReleaseMs = -1.0;
	double m_flowMaxFrameMs = 0.0;
	int m_bgReleases = 0;
	int m_flowStarts = 0, m_flowFinished = 0, m_flowCancelled = 0;
	bool m_flowReturn = false;			// 動いている切り替わりが「セレクトへ戻るときの寄り」(false=タイトル → セレクト)
	int m_retStarts = 0, m_retFinished = 0, m_retCancelled = 0;
	// 画面に入るときのフェード(段階2=E)
	bool FadeLive(Screen screen) const;
	bool m_fadeActive = false;
	Screen m_fadeScreen = Screen::Title;
	const void* m_fadeOwner = nullptr;	// 最初にその画面を描いたシーン(nullptr=まだ描いていない)
	double m_fadeTime = 0.0;
	int m_fadeStarts = 0, m_fadeFinished = 0, m_fadeCancelled = 0;
	mutable int m_nameDraws = 0;
	mutable float m_nameSize = 0.0f, m_nameX0 = 0.0f, m_nameY0 = 0.0f, m_nameX1 = 0.0f, m_nameY1 = 0.0f;
	// セレクトでカメラを回す(段階3=D)
	bool OrbitLive() const;
	MenuFlow::OrbitState m_orbit;
	const void* m_orbitOwner = nullptr;
	bool m_orbitLastBlocked = false;
	int m_orbitUpdates = 0, m_orbitResets = 0, m_orbitDraws = 0;	bool m_nameColorTest = false;
	float m_nameTestR = 1.0f, m_nameTestG = 1.0f, m_nameTestB = 1.0f, m_nameTestAlpha = -1.0f;
};
