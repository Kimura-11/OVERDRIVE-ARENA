#pragma once
//==============================================================================
// IHudElement.h
//
//   HUD(画面に常に出す表示)1つ分のインターフェース。HudSystem が登録された要素を並べて持ち、
//   毎フレーム Update(描画側の実時間dt + ゲーム側の読み取り専用スナップショット)と Draw を呼ぶ。
//   effects/(出来事に反応して出る演出)とは別に、「ゲームの状態を見せ続ける表示」をここに置く
//   (ブーストメーター。あとから得点・時間、画面外のボール表示、ボール矢印なども同じ形で足せる)。
//
//   HUDは見た目だけ。ゲームの状態(Car・Ball・MatchState)は読み書きしない。必要な値は HudSnapshot として
//   ゲーム側(ArenaScene)が毎フレーム詰めて渡す。描画は Hud2D(system/Hud2D.h)の窓口だけを使う。
//   新しい要素の足し方: hud/elements/ に要素のファイルを作り、hud/HudRegistry.cpp の
//   RegisterAllHudElements に1行足す(システム本体は変えない)。
//==============================================================================

#include "../system/CommonTypes.h"

// 車の上の名札(⑦の B。hud/elements/NameTagHud)の元になる車1台の値。
struct HudNameTagCar {
	bool valid = false;		// この枠に車があるか
	int slot = -1;			// 車のスロット(0=青の1台目。プレイでは slot 0 が人)
	int team = -1;			// 0=青、1=オレンジ
	Vector3 position = Vector3::Zero;	// 当たり判定の中心(世界座標)。リプレイ中は記録から補間した値
};

// ゲーム側が毎フレーム詰めて渡す、HUDが読む値(読み取り専用の写し)。新しい要素が必要な値は、ここに足す。
struct HudSnapshot {
	// ブースト(プレイヤー車)
	float boostAmount = 0.0f;		// 残量
	float boostCapacity = 100.0f;	// 容量
	bool boosting = false;			// 押していて、かつ燃料がある(Car::IsBoosting)
	bool boostUnlimited = false;	// 無限ブースト(Car::IsUnlimitedBoost。残量は減らない)

	// 試合(スコアボード)。値を作る側(ArenaScene)が決める: トレーニングは matchActive=偽・得点0・残り0(MatchState は読まない。直前の試合の得点が残っているため)。
	bool matchActive = false;			// VS ボットの試合中の表示か(偽=トレーニング)
	int scoreBlue = 0;					// 青(ホーム)の得点
	int scoreOrange = 0;				// オレンジ(アウェイ)の得点
	float matchRemainingSeconds = 0.0f;	// 残り時間[秒]
	// 試合時間0秒の扱いとオーバータイム(2026-12-06、⑧。VS ボットだけ。トレーニングは偽・0)。スコアボードの見た目は今は変えていない(⑦が使う)。
	bool matchZeroWait = false;			// 0秒でボールが床に触れるのを待っている(時計は0:00のまま)
	bool matchOvertime = false;			// オーバータイム中(時計の「+0:12」の表示・告知に使う)
	float matchOvertimeSeconds = 0.0f;	// オーバータイムの経過時間[秒](演出・リプレイ・キックオフ・ポーズの間は止まる)
	bool spectate = false;				// 観戦(モード札の文字が変わり、凡例は出ない)
	int teamSize = 1;					// 1チームの人数(1〜3。VS ボットのモード札「N ON N / BOTS」に使う。トレーニングは1)

	// 観戦カメラ(camera/SpectateCameraRig。2026-12-15 に作り直した)。観戦でないときは既定値のまま(0・-1・0・0・0・真)。
	// 観戦では、上の boostAmount / boostCapacity / boosting / boostUnlimited は「映している車」(ディレクターの追う車・寄りの絵の車・特定のボット)の値になる
	// (ディレクターの真上の絵のときは最後に映した車の値。boostVisible が偽)。
	int spectateCamState = 0;			// 0=観戦ではない、1=車を映している(追う車のボールカメラ・寄りの絵)、2=車でない絵(ディレクターの真上の絵)
	int spectateFollowTeam = -1;		// 映している車のチーム(0=青、1=オレンジ)。真上の絵・観戦でないときは -1
	int spectateFollowNumber = 0;		// 映している車の番号(1始まり。メンバー表・リザルトの「ボット N」と同じ)。真上の絵・観戦でないときは 0
	int spectateMode = 0;				// 観戦カメラの種類(0=観戦ではない、1=ディレクター、2=オートカム、3=特定のボット)。
	// 観戦の帯(2026-12-15、段階3。下の中央の横一列の札): 並び=青のボット(番号順)→ オレンジのボット → ディレクター → オートカム。
	static constexpr int kSpectateMaxEntries = 8;
	int spectateEntryCount = 0;					// 並びの数(台数+2。観戦でなければ0)
	int spectateEntryTeam[kSpectateMaxEntries] = { -1, -1, -1, -1, -1, -1, -1, -1 };	// ボットの札のチーム(0=青、1=オレンジ)。ディレクター・オートカムは -1
	int spectateSelected = -1;					// 選んでいる札の番号(0〜台数-1=ボット、台数=ディレクター、台数+1=オートカム)
	int spectateInputDevice = 0;				// キーの表記: 0=キーボード(札の下に数字キー)、1=コントローラー(帯の両端に LB・RB)。system/InputDevice
	// キーの表記(2026-12-15、段階4): 0=キーボード(マウスを含む)、1=コントローラー。system/InputDevice の直前に入力した機械。トレーニングのリセットのキー表示などが読む。
	int inputDevice = 0;
	// リプレイを飛ばすキーアイコンの名前(段階4): キーボードの表記なら今のジャンプのキー(既定 Space)、コントローラーなら Xbox のジャンプのボタン(既定 A)。
	// 英数字の短い名前(InputBindings.h の GetKeyCapName / GetXboxButtonCapName)。
	char replaySkipKey[16] = "A";
	unsigned spectateTargetSerial = 0;	// 映しているもの(車・絵・種類)が変わるたびに増える番号(ブーストメーターの表示値を即座に合わせる)
	bool boostVisible = true;			// ブーストUIを出すか(真上の絵のときだけ偽。隠すのは HUD 側)

	// ゴール後のリプレイ(⑧。2026-11-23)。⑦が「リプレイ」の表示・飛ばす操作の案内・暗転に使う値(今はどの HUD も読まない)。
	bool replayActive = false;			// 再生中か
	float replayElapsed = 0.0f;			// 再生を始めてからの時間[秒]
	float replayLength = 0.0f;			// 再生の長さ[秒](始まりから終わりまで)
	float replayGoalOffset = 0.0f;		// 再生の始まりからゴールの瞬間までの時間[秒]

	// キックオフのカウントダウン(⑦。2026-11-24。hud/elements/KickoffCountdownHud)。ボット戦(観戦を含む)だけ。トレーニングは既定値のまま(何も出ない)。
	bool kickoffActive = false;			// カウントダウン中か(ArenaScene::m_kickoffActive)
	float kickoffRemaining = 0.0f;		// カウントダウンの残り[秒](3.0から減る。ArenaScene::m_kickoffTimer)
	float kickoffGoAge = -1.0f;			// カウントダウンが終わり車が動けるようになってからの時間[秒](試合中だけ進む。ポーズ中は止まる)。-1=まだ/表示に関係ない
	float kickoffElapsed = 0.0f;		// カウントダウンが始まってからの時間[秒](カウントダウン中だけ。リプレイの後の暗転が明ける計算に使う)
	bool kickoffAfterReplay = false;	// このキックオフがリプレイの後か(リプレイの後だけ、キックオフの最初に黒から明ける)

	// リプレイ中の画面(⑦の A。2026-11-24。hud/elements/ReplayHud)。ボット戦(観戦を含む)だけ。トレーニングは既定値のまま。
	bool goalCelebrationActive = false;		// ゴールの演出中か
	float goalCelebrationRemaining = 0.0f;	// 演出の残り[秒](演出中だけ)
	bool replayPending = false;				// 演出の後にリプレイに入る見込みか(リプレイが有効で、ゴールの記録がある)。真のときだけ演出の最後に黒へ落とす
	int replayScorerKind = 0;				// 得点者の札: 0=なし(ゴールの記録が無い)、1=選手(replayScorerSlot)、2=チーム(オウンゴール・得点者なし。replayScoringTeam)
	int replayScoringTeam = -1;				// 得点したチーム(0=青、1=オレンジ)
	int replayScorerSlot = -1;				// 得点者のスロット(1=選手のときだけ。チームは m_slots の team。名前の規則は hud/HudNames)
	int replayScorerTeam = -1;				// 得点者のチーム(1=選手のとき。札の色)
	float replayBallSpeed = 0.0f;			// ゴールのときのボールの速さ[m/s](GoalRecord::ballSpeed)

	// 車の上の名札(⑦の B。2026-11-24。hud/elements/NameTagHud)。ボット戦(観戦を含む)だけ。トレーニングは既定値のまま(何も出ない)。
	static constexpr int kMaxNameTagCars = 6;
	int nameTagCarCount = 0;				// cars に入っている台数
	HudNameTagCar nameTagCars[kMaxNameTagCars];
	int replayFocusSlot = -1;				// リプレイで仮のカメラが追っている車(リプレイ中だけ。名札を出さない)
	// ボール(名札がボールの奥にあるとき、名札を薄くする。2026-11-24)。ボット戦だけ。
	bool nameTagBallVisible = false;		// ボールが描かれているか(ゴール演出中は物理の世界から外れて描かない。リプレイ中は記録の値)
	Vector3 nameTagBallPosition = Vector3::Zero;	// ボールの中心(世界座標)。リプレイ中は記録から補間した値
	float nameTagBallRadius = 0.0f;			// ボールの半径[m](描く大きさと同じ)
	// ボールの輪郭(2026-12-02。hud/elements/BallOutlineHud)。モードに関係なく入れる(トレーニング・プレイ・観戦・リプレイ)。上の nameTag* とは別(名札はボット戦だけ)。
	bool outlineBallVisible = false;		// ボールが描かれているか(ゴール演出中は偽。リプレイ中は記録の値)
	Vector3 outlineBallPosition = Vector3::Zero;	// ボールの中心(世界座標。リプレイ中は記録から補間した値)
	float outlineBallRadius = 0.0f;			// ボールの半径[m]
	bool outlineOcclusionValid = false;		// 中心が隠れているかの結果がある(system/BallOcclusion。ヘッドレス・使えない・古いときは偽)
	float outlineVisibleFraction = 1.0f;	// 判定の円盤のうち、手前の物に隠れていない割合(0〜1)
	bool cameraValid = false;				// 下のカメラの値が描画で作られたものか(ヘッドレスは描画しないので偽=画面の位置は求めない)
	Matrix4x4 cameraViewProj;				// ビュー×射影の行列(左手系。行ベクトル×行列。camera の GetViewMatrix × GetProjMatrix)
	Vector3 cameraPosition = Vector3::Zero;	// カメラの位置(名札の大きさ・濃さの距離)
};

class IHudElement {
public:
	virtual ~IHudElement() = default;

	virtual const char* Name() const = 0;

	// 描画側の実時間dt(HudSystemが0〜0.1秒に丸めて渡す)。物理の固定ステップの中では呼ばれない。
	virtual void Update(float deltaSeconds, const HudSnapshot& snapshot) = 0;

	// 描画。ImGuiのフレームの中(DebugUI::RedistHUDFunction)から呼ばれる。Hud2Dの窓口だけで描く。
	virtual void Draw() = 0;

	// 調整項目(Tune::の部品だけを使う。ImGuiを直接呼ばない)。保存先はsettings/Hud.ini。
	virtual void DrawTuningUI() {}

	// シーン(アリーナ)に入るときに、前回の見た目の状態(表示値・光・流線など)を捨てて、新規起動と同じ状態に戻す。調整値(設定)は変えない。
	virtual void Reset() {}
};
