#pragma once
//==============================================================================
// TitleIntro.h
//
//   タイトルの起動演出(2026-12-07、段階①)。真っ暗な画面にアイコンを出し、黒を挟んでアリーナを見せ、
//   「爆発の時刻」にロゴ・PRESS ANY BUTTON・バージョン表記を出す(=今の静止したタイトル)。
//   この部品は時間割・段階・入力の受け付け・調整値(保存グループ Menu = settings/Menu.ini)だけを持ち、描画は TitleScene が行う。
//   文字列は英数字だけ(Tune のラベル=保存キー)なので、文字コードの個別設定は付けていない。
//
//   [時間割](t=時計の秒。t=0 は「MenuStage を作り終えた次のフレーム」。2026-12-08、段階③で作り直した)
//     前の黒(PreBlack) → アイコンのフェードイン(IconFadeIn) → 出す(IconHold) → フェードアウト(IconFadeOut) → 後の黒(PostBlack)
//     → 暗いアリーナ(ArenaFadeIn で黒から現れ、ボールがゴールへ飛ぶ) → 爆発の時刻=サビの時刻にロゴ(Final)と爆発。
//     爆発の時刻は Sound.ini の Bgm/DropSeconds(曲の中のサビの位置 D)から決める(ComputeSchedule):
//       サビが遅い → 暗いアリーナを長くする。サビが早い → アイコンを出す時間を最短 kIconHoldMin(1.5秒)まで縮める。
//       それでも足りなければ、曲を鳴らし始めるのを遅らせる(songStart 秒待ってから曲の頭から。途中からは始めない)。
//     ロゴの時刻 = songStart + D(曲が始まってから D 秒)。
//     その前に2つの準備の段階がある: Boot(最初のフレームは黒だけを描く) → Preload(次の update で MenuStage を作り、
//     その次の描画で残りの GPU 資源を黒の下で作る)。読み込みで止まった時間は時計が始まる前なので、フェードには入らない。
//   [時計] 時間割は Controller::SampleClock の1か所で読む。3種類(段階③):
//     Bgm   = BGM の再生位置(t = songStart + 再生位置 − AvOffsetMs/1000)。曲(か確認用の仮の音)が実際に鳴っていて、
//             音が本当に出るとき(XAudio2)だけ。音と絵がそろう(フレームが止まっても、次のフレームで音の位置へ追いつく)。
//     Wall  = 実際の経過時間(steady_clock)。BGM が使えないとき(曲が無く仮の音もオフ・--nosound・BGM の無効・曲が始まる前・ロゴの後)。
//             切り替わるときは時刻が跳ばないよう、差を覚えてつなぐ。時刻は戻らない(前の値より小さくしない)。
//     Frame = update の dt の合計(上限で切らない)。ヘッドレス(STEP は 1/65 秒ずつで決定的)。
//   [入力] 演出の途中の「何かボタン」は最後の状態へ飛ばす(その入力は消費する)。飛ばした後は、全部のボタンが離されるまで次の
//     「何かボタン」を受け付けない。ロゴが出てから InputLockAfterLogo 秒も受け付けない(飛ばしたときも、自然に出たときも)。
//     演出が無い(静止したタイトル)ときは、今までどおりすぐ受け付ける。
//   [流す条件] 窓のある通常の起動(--rpc・ヘッドレス・--arena でない)で、プロセスの最初のタイトルだけ。
//     RPC の SET_TITLE_INTRO mode=play で強制できる(mode=off で止める、mode=default で既定の決まりへ戻す)。
//==============================================================================
#include <cstdint>
#include <string>
#include "../system/CommonTypes.h"

namespace TitleIntro {

	enum class Phase { Boot = 0, Preload = 1, PreBlack = 2, IconIn = 3, IconHold = 4, IconOut = 5, PostBlack = 6, Arena = 7, Final = 8 };
	const char* PhaseName(Phase phase);

	// RPC の上書き(保存しない。プロセスが終わるまで残る)。Default=既定の決まり(上の「流す条件」)。
	enum class Mode { Default = 0, Off = 1, Play = 2 };
	Mode GetMode();
	void SetMode(Mode mode);
	const char* ModeName(Mode mode);

	// 調整値(保存グループ Menu。メニューバーの Tuning → ウィンドウ「Title Intro」)。
	// 段階③で ExplosionAt(仮の爆発の時刻)をやめ、ArenaMinimum(暗いアリーナの最短の長さ)に置き換えた。爆発の時刻は Sound.ini の Bgm/DropSeconds。
	struct Params {
		float preBlack = 0.5f;			// 前の黒[秒]
		float iconFadeIn = 0.4f;		// アイコンのフェードイン[秒]
		float iconHold = 3.0f;			// アイコンを出す時間[秒](最長。サビが早いときは kIconHoldMin まで縮める)
		float iconFadeOut = 0.3f;		// アイコンのフェードアウト[秒]
		float postBlack = 0.3f;			// 後の黒[秒]
		float arenaFadeIn = 0.6f;		// アリーナが黒から現れる時間[秒](0=カット)
		float arenaMinimum = 2.0f;		// 暗いアリーナを見せる最短の時間[秒](サビが早くても、これだけはボールが飛ぶのを見せる)
		float inputLockAfterLogo = 0.4f;	// ロゴが出てから「何かボタン」を受け付けない時間[秒]
		float arenaBrightness = 0.30f;	// 暗いアリーナの明るさの倍率(1=いつもの明るさ。MenuStage の自分のアリーナと背景だけに掛ける)
		float lightsUp = 0.5f;			// 今は使っていない(2026-12-08: 演出を流したタイトルはロゴの後も暗いまま。明るくするのはセレクトへの切り替わり=MenuFlow)。保存キーは残す
		float explosionVolume = 1.0f;	// 爆発の音の大きさ(ゴール爆発の種類を選ぶ画面のプレビューと同じ音量を1とする倍率)
		// ボール(ツリー Ball)。座標はゲームと同じ(1単位=1m)。ゴールラインを越える(ボール全体が z=ゴールライン+半径に来る)のが爆発の時刻ちょうど。
		float ballFlight = 1.4f;		// 蹴ってからゴールラインを越えるまで[秒](その前は出発点の床に止まっている)
		float ballStartX = -6.0f;		// 出発点(床の上)
		float ballStartZ = 18.0f;
		float ballEndX = 1.5f;			// ゴールラインを越える点(z はゴールライン+半径で固定)
		float ballEndY = 2.6f;
		float ballSpin = 1.0f;			// 転がる回転の倍率(1=水平の速さ÷半径)
		// 演出だけのカメラ(ツリー Camera)。暗いアリーナの間は Start から見て、爆発の CameraMove 秒前から Goal(ゴールの近く。爆発の瞬間の構図)へ動く。
		// ロゴが出た後も Goal のまま止める(2026-12-08の見直し。演出を飛ばしたときも Goal)。演出を流さずに始まる静止したタイトルは今までの構図(MenuStageParams::kTitle)。
		float camStartX = -12.0f, camStartY = 2.5f, camStartZ = 4.0f;
		float camStartLookX = -2.0f, camStartLookY = 1.8f, camStartLookZ = 40.0f;
		float camStartFov = 80.0f;		// 水平FOV[度]
		float camGoalX = -9.0f, camGoalY = 3.0f, camGoalZ = 30.0f;
		float camGoalLookX = 0.5f, camGoalLookY = 2.6f, camGoalLookZ = 50.0f;
		float camGoalFov = 85.0f;
		float cameraMove = 1.6f;		// Start から Goal へ動く時間[秒](爆発の時刻に Goal に着く)
	};
	constexpr float kIconHoldMin = 1.5f;	// アイコンを出す時間の最短[秒](サビが早いとき、ここまで縮める)
	constexpr float kBallRadius = 0.9175f;	// ボールの半径[m](Ball::m_radius の既定値と同じ。タイトルでは Ball.ini を読まない)

	// 時間割(ComputeSchedule)。時刻は演出の時計の秒。
	struct Schedule {
		double drop = 0.0;			// サビの位置 D(曲の中の秒。Sound.ini の Bgm/DropSeconds)
		double iconHold = 0.0;		// 実際にアイコンを出す時間
		double arenaSeconds = 0.0;	// 暗いアリーナを見せる時間(アリーナの始まりからロゴまで)
		double songStart = 0.0;		// 曲を鳴らし始める時刻(0=演出の始まり。サビが早すぎるときだけ遅らせる)
		double arenaStart = 0.0;	// アリーナの始まり
		double logoTime = 0.0;		// ロゴ・爆発の時刻(= songStart + drop)
		bool holdShortened = false;	// アイコンの時間を縮めたか
		bool songDelayed = false;	// 曲の始まりを遅らせたか
	};
	Schedule ComputeSchedule(const Params& p, double dropSeconds);

	// ボールとカメラ(演出の時計の値から決まる閉じた式。物理は使わない)。
	struct BallPose { bool visible = false; Vector3 position = Vector3::Zero; Vector3 velocity = Vector3::Zero; float spinAngle = 0.0f; Vector3 spinAxis = Vector3(1.0f, 0.0f, 0.0f); };
	BallPose ComputeBall(const Params& p, const Schedule& s, double t, float goalLineZ);
	// active=false なら上書きしない(静止したカメラそのもの)。blend=0〜1 は Start→Goal(1=Goal)。
	// atGoal=true(ロゴの後・飛ばした後)なら時刻に関係なく Goal。演出を流していないタイトルでは呼ばない(静止したカメラのまま)。
	struct CameraPose { bool active = false; Vector3 position = Vector3::Zero; Vector3 lookAt = Vector3::Zero; float fovHorizontal = 90.0f; float blend = 0.0f; };
	CameraPose ComputeCamera(const Params& p, const Schedule& s, double t, bool atGoal);
	Params& GetParams();
	void DrawTuningUI();				// Tune:: の部品だけ(Collect / Apply にも使う)。ImGui を直接呼ばない
	void EnsureSettingsLoaded();		// プロセスで1回だけ settings/Menu.ini を読む(TitleScene::init から)
	bool SaveSettings();				// settings/Menu.ini へ保存(ImGui の「保存」と RPC SAVE_SETTINGS group=Menu)
	bool LoadSettings();				// settings/Menu.ini を読む(ImGui の「保存値を読み込む」と RPC LOAD_SETTINGS group=Menu)

	// 今の起動・上書きで、次に入るタイトルが演出を流すか。
	bool ShouldPlayOnEnter();
	bool PlayedOnce();					// このプロセスで演出を始めたことがあるか

	// 土台の時計(Wall か Frame)。Seconds() を読むのは Controller::SampleClock の1か所だけ(Update と、飛ばしたときの GoFinal から呼ぶ)。
	// BGM の再生位置を使うかは SampleClock が毎回決める(下の ClockKind)。
	class Clock {
	public:
		enum class Source { Wall = 0, Frame = 1 };
		void Start(Source source);
		void Advance(uint64_t deltaMicroseconds);	// Frame のときだけ進む(上限で切らない)
		double Seconds() const;						// 始めてからの秒。始めていなければ0
		bool Started() const { return m_started; }
		Source GetSource() const { return m_source; }
		static const char* SourceName(Source source);
	private:
		bool m_started = false;
		Source m_source = Source::Wall;
		int64_t m_startTicks = 0;
		double m_frameSeconds = 0.0;
	};

	// SampleClock が実際に使った時計の種類(RPC の clock_src)。
	enum class ClockKind { Frame = 0, Wall = 1, Bgm = 2 };
	const char* ClockKindName(ClockKind kind);

	// タイトル1つ分の演出の状態(TitleScene が持つ)。
	class Controller {
	public:
		void BeginIntro();					// Boot から始める(PlayedOnce を立てる)
		void BeginStatic();					// 最後の状態(今の静止したタイトル)から始める。入力はすぐ受け付ける

		// 毎フレーム(TitleScene::update)。anyHeld=今「何かボタン」に数えるボタンのどれかが押されているか。
		void Update(uint64_t deltaMicroseconds, bool headless, bool anyHeld);

		// 描画から: この段階で背景(MenuStage)を描くか。描いたら NoteStageDrawn を呼ぶ。Boot の描画は NoteBootDrawn。
		bool WantsStage() const;
		void NoteBootDrawn() { m_bootDrawn = true; }
		void NoteStageDrawn() { if (m_phase == Phase::Preload) m_warmDrawn = true; }

		// 曲を始めてよいか(TitleScene::BgmReady)。Boot・Preload の間と、曲の始まりを遅らせている間(時刻 < songStart)は false。
		bool BgmReady() const;
		// 曲を鳴らし始める位置[秒](TitleScene::BgmStartSeconds)。曲が始まる前に飛ばしたときだけサビの位置 D、それ以外は0(頭)。
		double BgmStartSeconds() const { return m_skipSongStart; }
		// 飛ばしたとき、曲がサビより前を鳴らしていたら、サビの位置(曲の中の秒)を返す(TitleScene がクロスフェードで飛ばす)。それ以外は -1。
		double SkipSeekTarget() const { return m_skipSeekTarget; }
		// 爆発を始めるフレームか(このフレームの Update で、時刻がサビを過ぎた・飛ばした)。TitleScene が1回だけ読んで消す。
		bool ConsumeExplosionDue() { const bool d = m_explosionDue; m_explosionDue = false; return d; }
		void NoteExplosionStarted(int kind, uint32_t seed, bool soundPlayed) { m_expKind = kind; m_expSeed = seed; m_expSound = soundPlayed; ++m_expCount; }
		// 明るさの倍率(MenuStage の自分のアリーナと背景に掛ける。1=いつも)。演出を流したタイトルは、暗いアリーナからロゴの後(飛ばした後も)ボタンを押すまでずっと arenaBrightness。演出なしは1。
		float StageBrightness() const;
		const Schedule& GetSchedule() const { return m_sched; }
		const Params& Timeline() const { return m_timeline; }
		ClockKind GetClockKind() const { return m_clockKind; }
		void RequestStall(int ms) { m_stallMs = ms; }		// 検証用(RPC stall_ms=): 次の update で1回だけ、その時間だけ止める
		int ConsumeStall() { const int ms = m_stallMs; m_stallMs = 0; if (ms > 0) ++m_stalls; return ms; }

		// 「何かボタン」。演出の途中なら最後の状態へ飛ばして true(入力は消費)。最後の状態なら false。
		bool Skip(bool countAsInput = true);
		// 最後の状態で、今「何かボタン」を受け付けるか(飛ばした後の離し待ち・ロゴの後の受け付けない時間を見る)。
		bool AcceptsAny() const;
		void NoteIgnoredAny() { ++m_ignored; }
		// RPC の mode=off: 演出を止めて、受け付けない時間なしの最後の状態にする。
		void StopToStatic();

		Phase GetPhase() const { return m_phase; }
		bool IsFinal() const { return m_phase == Phase::Final; }
		bool IntroActive() const { return m_intro; }
		bool LogoJustShown() const { return m_logoJustShown; }	// このフレームの Update で Final に入ったか
		double Time() const { return m_time; }					// 直近の Update で読んだ時計の秒
		float BlackAlpha() const;			// 画面全体に重ねる黒の濃さ(Boot〜PostBlack は1、Arena はフェード、Final は0)
		float IconAlpha() const;			// アイコンの濃さ
		float LockRemaining() const;		// ロゴの後の受け付けない残り時間[秒]
		bool WaitingRelease() const { return m_waitRelease; }
		bool Skipped() const { return m_skipped; }
		double LogoShownAt() const { return m_logoShownAt; }
		void SetInjectedHeld(int held) { m_injectedHeld = held; }	// RPC の held=0|1(-1=使わない)。ヘッドレスは実デバイスを読まないので

		std::string DescribeForRpc() const;

	private:
		void GoFinal(bool lock);
		double SampleClock();			// 時計を読む唯一の場所(m_time を更新して返す)
		double ArenaStart() const;
		double LogoTime() const;
		const char* BgmClockBlocker(double& rawPosition) const;	// BGM の位置を使えないときの理由(使えれば nullptr)
		void MarkExplosion();			// 爆発の時刻を過ぎた・飛ばしたフレームの記録
		void ResetSync();				// 時計・爆発・曲の飛ばし方の状態を空にする

		Phase m_phase = Phase::Final;
		bool m_intro = false;
		bool m_bootDrawn = false;
		bool m_warmDrawn = false;
		bool m_skipped = false;
		bool m_waitRelease = false;
		bool m_lockActive = false;
		bool m_logoJustShown = false;
		int m_injectedHeld = -1;
		int m_ignored = 0;
		int m_skips = 0;
		double m_time = 0.0;
		double m_logoShownAt = -1.0;	// Final に入った時計の秒(受け付けない時間の起点)
		double m_preloadMs = -1.0;		// MenuStage を作るのにかかった時間[ms](計測の表示用)
		Clock m_clock;
		Params m_timeline;				// BeginIntro の時点の時間割(途中で調整値を変えても、流れている演出は揺れない)
		Schedule m_sched;				// BeginIntro の時点の DropSeconds から作った時間割
		ClockKind m_clockKind = ClockKind::Wall;
		const char* m_clockReason = "none";	// 今の時計を使っている理由(RPC の clock_reason)
		double m_wallOffset = 0.0;		// BGM の位置から土台の時計へ戻るとき、時刻が跳ばないようにつなぐ差
		double m_lastRaw = -1.0;		// 直近に読んだ BGM の再生位置(曲の中の秒。-1=鳴っていない)
		uint32_t m_bgmSerial = 0;		// 時計に使っている BGM の声の番号(Sound::MenuBgmStartSerial)
		bool m_bgmUnreliable = false;	// BGM が流し直されて位置が戻った: この演出の残りは実際の経過時間で進める
		int m_bgmSamples = 0;			// BGM の位置を使ったフレームの数
		double m_skipSongStart = 0.0;
		double m_skipSeekTarget = -1.0;
		bool m_explosionDue = false;
		double m_expTime = -1.0;		// 爆発を始めたフレームの時刻(演出の時計)
		double m_expRaw = -1.0;			// そのフレームの BGM の再生位置(曲の中の秒。-1=使っていない)
		ClockKind m_expClock = ClockKind::Wall;
		bool m_expBySkip = false;
		int m_expKind = -1;
		uint32_t m_expSeed = 0;
		bool m_expSound = false;
		int m_expCount = 0;
		int m_stallMs = 0;
		int m_stalls = 0;
	};

} // namespace TitleIntro
