#pragma once
//==============================================================================
// SoundSystem.h
//
//   サウンドシステムの窓口(全体で1つ)。演出システム(EffectSystem)と同じ考え方で、ゲーム側は出来事を積むだけ
//   (GameEvents)で、音を鳴らす側のこのクラスをゲーム本体(Car・Ball・物理)は知らない。
//   物理・試合の進行・カメラ・入力・描画には触れない(読み取りだけ)。
//
//   [流れ]  Sound::Init()   ... gameinit() で1回。ヘッドレスでは何も作らない(保存値の読み込みだけ)
//           Sound::Update() ... gameloop() の gamedraw の後に毎フレーム(実時間のdt)
//           Sound::Shutdown() ... gamedispose() で Renderer::Dispose() の前に
//   [音が出せないとき] 音声デバイスが無い・初期化に失敗・--nosound のときは、NullBackend(音は出ないが声の寿命・数は同じに動く)で
//           動く。失敗したときは警告ログ([Sound])に理由を出し、ImGuiのSoundパネルと GET_SOUND に出る。ゲームは止まらない。
//   [起動引数]  --nosound ... NullBackendで動かす(ヘッドレスとは別)。--sound-simulate-failure ... 初期化の失敗を模擬して、NullBackendへ落ちる道筋を試す。
//   [カタログ]  Game/assets/sound/sounds.csv(SoundBank.h)。音声ファイルが無い音はコードで作る仮の音で鳴る。
//==============================================================================
#include "SoundTypes.h"
#include "SoundFrameState.h"
#include <string>

namespace Sound {

	// 画面操作の音(タイトル・選択・結果・Esc)。3-3で各シーンから呼ぶ。カタログの ui_select / ui_confirm / ui_back を鳴らす。
	enum class UiSound { Select, Confirm, Back };

	void Init();
	void Update(float deltaSeconds);
	void Shutdown();
	bool IsInitialized();

	// --- 鳴らす ---
	SoundId FindSound(const char* name);									// 無ければ kInvalidSound
	bool PlayOneShot(SoundId id, const PlayParams& params = PlayParams());	// 鳴らしたらtrue(間隔・優先度・数の規則で鳴らさないこともある)
	bool PlayOneShot(const char* name, const PlayParams& params = PlayParams());
	LoopHandle StartLoop(SoundId id, const PlayParams& params = PlayParams());
	bool UpdateLoop(LoopHandle handle, const PlayParams& params);
	void StopLoop(LoopHandle handle, float fadeSeconds = -1.0f);
	bool IsLoopActive(LoopHandle handle);									// 札のループが今鳴っているか(奪われた・止めたならfalse)
	void PlayBgm(const char* name, float fadeSeconds = 1.0f);				// BGM(bgmバスのループ)。鳴っていれば、フェードで入れ替える
	void StopBgm(float fadeSeconds = 1.0f);
	void PlayUi(UiSound sound);
	// 画面操作の音を鳴らそうとした回数(EventSoundsEnabled を通った分。音の無いヘッドレスでも数える)。検証用(RPC の GET_MENU_REPEAT)。
	int UiRequestCount(UiSound sound);

	// --- 出来事・車の状態(3-3) ---
	// 出来事(GameEvents)は、Sound::Update が自分の読み手(GameEvents::AddReader)から取り出し、SoundRegistry の規則で鳴らす。
	// 車ごとのループ(エンジン・ブースト・超音速・パワースライド)は、ArenaScene::draw が毎フレーム渡す SoundFrameState で動かす。
	// どちらも Volume/EventSoundsEnabled がオンのときだけ鳴る(既定はオン。仮の音のままの行は sounds.csv の音量0で無効にしてある)。画面操作の音(PlayUi)も同じ。
	void SetFrameState(const SoundFrameState& state);
	// アリーナのシーンの終わりに呼ぶ(ArenaScene の2つの出口で PlayUi(Back) より前に。dispose() でも呼ぶ):
	// Ui バス以外の声を全部、短いフェード(0.08秒)で止め、車の状態を空にし、サウンドの読み手の未処理の出来事を捨てる。
	// 演出システム(読み手0番)の読む位置と統計は変えない。
	void ResetScene();
	// ポーズ画面の開閉で呼ぶ。true の間、Sfx バスだけを無音にする(0.05秒のフェード。声は止めず、解除すると続きから聞こえる)。
	// Ui バス(画面操作の音)と Bgm バスは影響を受けない。ResetScene() も解除する。初期化前・ヘッドレスでも状態だけ覚える(GET_STATE の sound_paused 用)。
	void SetPaused(bool paused);
	bool IsPaused();
	// 鳴っている指定の音(組でなく、音の名前)を、fadeSeconds のフェードアウトで止める。止めた声の数を返す。出来事の規則の「止める」が使う。
	int StopSoundsByName(const char* name, float fadeSeconds);

	// --- 聞き手 ---
	// ArenaScene::draw が毎フレーム呼ぶ(読み取りだけ)。向き・上はカメラ、位置は Listener/ListenerAtCar(ON=自分の車、OFF=カメラ)。
	void SetListenerFromScene(const Vector3& cameraPosition, const Vector3& cameraFront, const Vector3& cameraUp, const Vector3& carPosition);

	// --- ImGui(Debugビルドのパネル「Sound」) ---
	void DrawTuningUI();	// 保存する項目(SoundSettings。ツリーVolume/Voices/Fade/Focus/Listener/Engine/Detection)
	void DrawTestUI();		// 確認用。保存しない(ツリー「Test」)。音を選び、リスナーからの相対位置・ピッチ・音量を決めて鳴らす

	// --- メニューの BGM(2026-12-08、段階②) ---
	// 曲は1曲(sounds.csv の bgm_menu。file 列に WAV の名前)。いつ流す・止めるかは scene/MenuBgmDirector が決め、鳴らすのはここ(シーンの外)。
	// 曲のファイルが無いときは鳴らさない(仮の音は鳴らさない)。確認用の仮の音 bgm_sync_test(BgmSyncTest.h)は、明示的に有効にしたときだけ曲の代わりに鳴る。
	// 優先度は10(sounds.csv)。ゴール爆発の音(組 goal_variant。種類を選ぶ画面のプレビュー)が鳴っている間は DuckVolume 倍に下げる。
	enum class BgmSource { None = 0, Song = 1, SyncTest = 2 };
	// 曲の頭から流す(fadeInSeconds=0 ならいきなり)。鳴っていれば短いフェードで止めてから。鳴らせる音が無くても「流したい」状態は覚える。
	void StartMenuBgm(float fadeInSeconds);
	// fadeOutSeconds のフェードアウトで止める(「流したい」状態も下ろす)。
	void StopMenuBgm(float fadeOutSeconds);
	// 途中の位置から流す(2026-12-08、段階③)。positionSeconds が曲の長さ以上なら頭から。ループは最後まで鳴ったら頭へ戻る。
	// 使うのはタイトルの起動演出を飛ばしたとき(サビの位置)だけ。試合から戻ったとき・起動演出の始まりは頭から(StartMenuBgm)。
	void StartMenuBgmAt(double positionSeconds, float fadeInSeconds);
	// 鳴っている BGM を、positionSeconds の位置へ crossfadeSeconds のクロスフェードで飛ばす(段階③。演出をサビより前で飛ばしたとき 0.15 秒)。
	// 「流したい」状態でなければ何もしないで false。
	bool SeekMenuBgm(double positionSeconds, float crossfadeSeconds);
	// 再生位置[秒]を曲の長さで割らずに返す(鳴らし始めた位置+鳴らした長さ)。鳴っていなければ -1。起動演出の時計が読む(段階③)。
	double MenuBgmRawPositionSeconds();
	// BGM の声を鳴らし始めた回数(流し直し・飛ばしたときに増える)。起動演出の時計が「別の声に替わった」ことを知るため(段階③)。
	uint32_t MenuBgmStartSerial();
	// 音が実際には出ない(NullBackend=--nosound・初期化の失敗・ヘッドレス)なら true。起動演出の時計は、このとき BGM の位置を使わない(段階③)。
	bool IsNullBackend();
	bool IsMenuBgmWanted();
	BgmSource MenuBgmSource();				// 今鳴らしている音(止めた・鳴らせないなら None)
	// 再生位置[秒](ループしても曲の長さで割った余り)。鳴っていなければ -1。段階③で、起動演出の時計がこれを読む。
	double MenuBgmPositionSeconds();
	double MenuBgmLengthSeconds();			// 鳴らしている音の長さ[秒](鳴っていなければ0)
	// 確認用(保存しない。起動のたびに無効)。Debug のウィンドウ「BGM」と RPC SET_BGM から。
	void SetBgmSyncTestEnabled(bool enabled);
	bool IsBgmSyncTestEnabled();
	void SetMenuBgmEnabled(bool enabled);	// false の間は鳴らさない(RPC SET_BGM enabled=0。保存しない)
	bool IsMenuBgmEnabled();
	void DrawBgmDebugUI();					// ウィンドウ「BGM」の状態の表示と確認用のチェック(ImGui を直接使う。保存しない)
	std::string DescribeBgmForRpc();		// GET_BGM の応答の本体(「OK bgm_...」)

	// --- 検証用RPC ---
	// GET_SOUND の応答(「OK key=value ...」)。ヘッドレスでも呼べる(sound_initialized=0)。
	std::string DescribeStateForRpc();
	// SOUND_PLAY の実処理。name=音の名前。位置があればワールド座標。strengthは0以上で音量に変換(仮の規則: 0.25+0.75*min(strength/20,1))。
	// ループの音は鳴らし始め、stop=trueでその名前のループを止める。
	std::string RpcPlay(const std::string& name, bool hasPosition, float x, float y, float z, float volume, float pitch, float strength, bool stop);

} // namespace Sound

// メニューの BGM の流れを決める小さな部品(定義は scene/MenuBgmDirector.cpp)。gameloop() が Sound::Update の直前に毎フレーム呼ぶ
// (game.cpp は Shift-JIS で、足したのは呼び出しの1行だけ。ここで宣言しておくので game.cpp に include を足さずに済む)。
namespace MenuBgmDirector {
	void Update(float deltaSeconds);
}
