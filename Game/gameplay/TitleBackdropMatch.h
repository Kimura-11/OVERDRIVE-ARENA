#pragma once
//==============================================================================
// TitleBackdropMatch.h
//
//   タイトルの背景のボット戦(2026-12-13、タイトルの起動演出の段階④の①=土台と片付け)。
//   シーンの切り替えには使わない ArenaScene(ボットだけの試合。観戦と同じ組み方)を1つだけ持つ、シーンの外の持ち主。
//
//   [なぜシーンの外に持つか]
//     SceneManager::SetCurrentScene は古いシーンを片付けずに表の中へ残し、同じ名前のシーンでは新しい init が古い実体の破棄より先に動く
//     (CLAUDE.md の既知の問題(H))。TitleScene のメンバーにすると、タイトルを出た後も物理世界ごと残り、次にタイトルへ入ると2つ並ぶ。
//     そこで MenuStage と同じく常駐の1つの持ち主にし、片付けは明示的に行う(ReleaseIfAlive)。
//   [消音] 背景の作成・更新・片付けの間は GameEvents の消音を掛ける(積まない・数えない)。車の体とスロットの対応表は背景の車で作る
//     (ボールの接触の記録=ボットの判断が使うため)。
//   [片付ける場所] タイトルを出るとき(TitleScene::LeaveTitle・dispose)、RPC の GOTO_SCENE でタイトルを出るとき、
//     メニューの背景を描くときに持ち主のシーンが今のシーンでなくなっていたとき(MenuStage::Draw)、安全網として ArenaScene::init の先頭。
//     Bullet の接触の一覧などは「1つのプロセスに物理世界は1つ」前提の共有の変数なので、ほかの物理世界を作る前に必ず片付ける。
//   [作る時機](TitleScene が決める) 起動演出の Preload(黒の下。演出の時計が始まる前)に作り、ロゴが出た瞬間にキックオフ。
//     段階①は見せずに動かすだけ(描画しない)。段階③(2026-12-14)で見せる: ロゴから Delay 秒後に FadeOut 秒で黒へ、背景の試合の絵で FadeIn 秒で戻る
//     (時刻は TitleScene が演出の時計で決めて SetShow で渡す)。描くのは Draw(ArenaScene::draw を StageDim の暗さで挟む)。
//   [セレクトへの切り替わり] 何かボタンで HandOverToFlow。MenuFlow の UI が先に出る間は MenuStage が DrawFrozen(更新しない・時間0)で
//     止めた絵を描き、低いカメラへのカットの後(寄りが終わった最初のフレーム)か、途中で別の画面へ進んだときに ReleaseHandedOver で片付ける。
//   [作る条件] 窓のある通常の起動(ヘッドレス・--rpc・--arena でない)で起動演出を流したタイトルだけ。RPC SET_TITLE_BG mode=on で強制できる。
//
//   文字列は英数字だけ(ログと RPC)なので、文字コードの個別設定は付けていない。
//==============================================================================
#include <cstdint>
#include <memory>
#include <string>
#include "../system/renderer.h"
#include "DirectorCamera.h"

class ArenaScene;
class IEffect;

class TitleBackdropMatch {
public:
	// RPC の上書き(保存しない。プロセスが終わるまで残る)。Default = 上の「作る条件」。
	enum class Mode { Default = 0, On = 1, Off = 2 };
	static void SetMode(Mode mode);
	static Mode GetMode();
	static const char* ModeName(Mode mode);
	// 乱数の種の上書き(RPC seed=。テスト用)。has=false で起動時の環境から決める(既定)。
	static void SetSeedOverride(bool has, uint32_t seed);
	// 人数の上書き(RPC team=。-1=既定の kDefaultTeamSize)。
	static void SetTeamSizeOverride(int teamSize);
	static int TeamSize();

	static constexpr int kDefaultTeamSize = 2;			// 2v2(既定値。調整項目 TeamSize)
	static constexpr float kCelebrationSeconds = 2.5f;	// 背景のゴールの後、キックオフへ戻るまで[秒](既定値。調整項目 CelebrationSeconds)

	// 調整項目(段階③。保存グループ Menu のツリー TitleBackdrop。ウィンドウ「Title Background」。ラベル=保存キーは英語で、変えないこと)。
	struct Params {
		float delay = 4.0f;		// ロゴが出てから黒へ消え始めるまで[秒]
		float fadeOut = 0.3f;		// 黒へ消える[秒]
		float fadeIn = 0.3f;		// 背景の試合の絵で黒から戻る[秒]
		// 背景の試合の暗さの倍率(-1=タイトルの暗いアリーナ ArenaBrightness と同じ)。既定 1=試合と同じ明るさ
		// (2026-12-14、ユーザーが実機で見て -1 から 1 に決めた)。
		float brightness = 1.0f;
		int teamSize = kDefaultTeamSize;
		float celebrationSeconds = kCelebrationSeconds;
		// ロゴの周りの暗い帯の濃さ(2026-12-14)。帯の縦の範囲とぼかしは ui/UiTheme.h の定数のまま。
		float bandAlphaBackdrop = -1.0f;	// 背景の試合が見えている間(ツリー TitleBackdrop。-1=静かなタイトルの値と同じ)
		float bandAlphaTitle = 0.25f;		// 静かなタイトル(ツリー TitleBand。既定は ui/UiTheme.h の kTitleBandAlpha と同じ値。2026-12-14 に 0.58→0.25、ユーザーの決定)
	};
	static Params& GetParams();
	static void DrawTuningUI();	// Tune:: の部品だけ(TitleIntro::SaveSettings などの Menu グループの読み書きから呼ぶ)

	// 見せる段階(段階③)。Hidden=背景なし、Wait=ロゴの後の暗いタイトルの絵、FadeOut=その絵の上に黒が濃くなる、
	// FadeIn=背景の試合の絵の上の黒が薄くなる、Live=背景の試合の絵。
	enum class ShowPhase { Hidden = 0, Wait = 1, FadeOut = 2, FadeIn = 3, Live = 4 };
	struct Show {
		ShowPhase phase = ShowPhase::Hidden;
		float black = 0.0f;		// ロゴ・PRESS ANY BUTTON・VER の下に重ねる黒の濃さ
		bool drawMatch = false;	// 背景の試合の絵を描くか(偽ならメニューの背景を描く)
	};
	// ロゴが出てからの秒(sinceLogo。負=まだ)から段階を決める(純粋な関数。演出の時計から決まる)。
	static Show ComputeShow(const Params& p, double sinceLogo);
	// 今描く帯の濃さ(純粋な関数)。backdropShown=この画面の背景の試合が生きているか。黒へ切り替わる間(FadeOut)は黒の濃さで
	// 静かなタイトルの値から背景の試合の値へ混ぜ、真っ黒になった瞬間に背景の試合の値になる(黒の中で値が跳ばない)。
	static float BandAlpha(const Params& p, const Show& show, bool backdropShown);
	static const char* ShowPhaseName(ShowPhase phase);
	void SetShow(const Show& show, double sinceLogo) { m_show = show; m_sinceLogo = sinceLogo; }
	const Show& CurrentShow() const { return m_show; }

	// 背景の試合を描く(ArenaScene::draw を暗さで挟む)。brightness<0 ならタイトルの暗さ(呼ぶ側が渡す)。warm=黒の下で資源を作るだけの1回。
	void Draw(uint64_t deltaMicroseconds, float brightness, bool warm);
	// 止めた絵(更新しない・時間0)。セレクトへの切り替わりの UI が先に出る間(MenuStage::Draw から)。
	void DrawFrozen(float brightness);
	// 背景のゴール爆発の画面フラッシュ(HUD のフレームの中。ロゴより先に描く)。
	void DrawGoalFlash();
	// 直近に描いた絵のカメラと暗さ(セレクトへの切り替わりの始まりの絵)。
	struct FramePose { bool valid = false; Vector3 position; Vector3 lookAt; float fovHorizontal = 90.0f; float brightness = 1.0f; };
	const FramePose& LastFrame() const { return m_lastFrame; }

	// セレクトへの切り替わりへ渡す(持ち主のシーンを外れても片付けない)。drawFrozen=止めた絵を描くか(タイトルの最後の絵が背景の試合だったとき)。
	void HandOverToFlow(bool drawFrozen);
	bool HandedOver() const { return m_handedOver; }
	bool WantsFrozenDraw() const { return m_handedOver && m_frozenWanted && m_scene != nullptr; }
	// 渡してあれば片付ける(MenuStage::Draw: 寄りが終わった最初のフレーム・途中で別の画面へ進んだとき)。片付けたら true。
	static bool ReleaseHandedOver(const char* reason);

	// 今タイトルに入るとき、背景を作るか(introPlaying = このタイトルで起動演出を流すか)。
	static bool ShouldCreate(bool introPlaying);

	static TitleBackdropMatch& Get();

	// 作る(持っていれば先に片付ける)。startNow=true ならすぐキックオフ、false なら StartKickoff を待つ(止めたまま)。owner = 持ち主のシーン。
	bool Create(const void* owner, bool startNow, const char* reason);
	// キックオフから始める(ロゴが出た瞬間)。持っていない・始まっていれば何もしない。
	void StartKickoff();
	// 見せずに1フレーム進める(TitleScene::update から。消音の中)。
	void Update(uint64_t deltaMicroseconds);
	// 持っていれば片付ける(2回呼んでも安全)。reason はログと RPC 用。
	static void ReleaseIfAlive(const char* reason);
	// 持ち主のシーンが今のシーンでなければ片付ける(MenuStage::Draw から毎フレーム。窓のある起動だけ)。
	static void ReleaseIfOwnerNotCurrent();

	bool Alive() const { return m_scene != nullptr; }
	bool Started() const;
	ArenaScene* Scene() { return m_scene.get(); }
	const ArenaScene* Scene() const { return m_scene.get(); }
	const void* Owner() const { return m_owner; }
	double LastReleaseMs() const { return m_lastReleaseMs; }

	// RPC GET_TITLE_BG の本体(「OK alive=...」)。
	std::string DescribeForRpc() const;
	const DirectorCamera& Director() const { return m_director; }

private:
	TitleBackdropMatch() = default;
	~TitleBackdropMatch();
	TitleBackdropMatch(const TitleBackdropMatch&) = delete;
	TitleBackdropMatch& operator=(const TitleBackdropMatch&) = delete;
	void Release(const char* reason);

	std::unique_ptr<ArenaScene> m_scene;
	const void* m_owner = nullptr;
	// 検証用の数(RPC GET_TITLE_BG)
	int m_creates = 0;
	int m_releases = 0;
	double m_lastCreateMs = -1.0;
	double m_lastReleaseMs = -1.0;
	double m_maxReleaseMs = 0.0;
	std::string m_lastCreateReason = "none";
	std::string m_lastReleaseReason = "none";
	uint32_t m_lastKickoffSeed = 0;
	DirectorCamera m_director;		// 段階④の④: ディレクターのカメラ(背景の試合の update の後に ArenaScene::ApplyDirectorCamera で反映)
	DirectorCamera::Output m_directorOut;
	uint64_t m_updates = 0;			// 今の背景で進めたフレームの数
	Show m_show;
	double m_sinceLogo = -1.0;
	FramePose m_lastFrame;
	bool m_handedOver = false;
	bool m_frozenWanted = false;
	std::unique_ptr<IEffect> m_goalFx;	// 背景のゴール爆発(見た目だけ。音は鳴らさない=背景の試合はゲームの音を入れない決定(2026-12-14))
	int m_goalsSeen = 0;
	int m_goalFxCount = 0;
	int m_draws = 0;
	int m_warmDraws = 0;
	int m_frozenDraws = 0;
	double m_lastDrawMs = 0.0;
	double m_maxDrawMs = 0.0;
	double m_warmDrawMs = -1.0;
	double m_updateSumUs = 0.0;
	double m_updateMaxUs = 0.0;
};
