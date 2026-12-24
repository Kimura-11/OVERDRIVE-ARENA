#pragma once
//==============================================================================
// GameEvents.h
//
//   「出来事が起きた」ことを、ゲーム側(Car・Ball・ArenaScene)から演出側(effects/EffectSystem)へ
//   知らせるための、小さな受け渡し口。ゲーム側が include するのはこのヘッダーだけで、演出のクラスは知らない
//   (ブーストのエフェクトで Car が BoostEffect を知らない形にしたのと同じ考え方)。
//
//   [流れ]
//     ゲーム側: GameEvents::Publish(...)  ... 出来事を「データ」にして積むだけ(物理の固定ステップの中から呼んでよい)
//     演出側  : GameEvents::Drain(...)    ... 描画側の1フレームに1回、まとめて取り出す(EffectSystem::Update)
//   演出のコードは物理のステップの中では一切動かない。見た目だけで、ゲームの状態は読み書きしない。
//
//   [ヘッドレス]
//     取り出す側(描画)が無いので、積まずに種類別のカウンタだけを増やす(SetCollecting(false))。
//     カウンタは GET_STATE(evt_*)から読める。バッファは溢れたら古い方を捨てる(メモリは増え続けない)。
//
//   [スレッド]
//     メインスレッド専用(物理の Step も同じスレッドで同期的に動くので、ロックは要らない)。
//==============================================================================
#include <cstdint>
#include "../system/CommonTypes.h"

namespace GameEvents {

	enum class Type : uint8_t {
		GoalScored = 0,		// ゴールが決まった。team=得点した側(0=ホーム/青, 1=アウェイ/オレンジ)、position=ボールの位置、value=モード(0=トレーニング, 1=ボット戦)
		MatchStart,			// アリーナのシーンが始まった(新しい試合/トレーニングの開始)
		MatchReset,			// 試合のリセット(デバッグRPCのRESET_MATCHなど)。演出を止める合図
		MatchEnd,			// 試合時間が終わった(直後に結果画面へ切り替わる)。value=ホームの得点, team=勝った側(-1=引き分け)
		KickoffStart,		// キックオフ(カウントダウン)が始まった。ゴール後の再開・試合開始・リセットのどれでも出る
		KickoffCount,		// カウントダウンの数字が変わった。value=その数字(3,2,1)
		KickoffGo,			// カウントダウンが終わって操作できるようになった
		BallHit,			// 車がボールに触れ始めた(接触の立ち上がり)。slot=車, position=接触点, normal=法線(車→ボール), strength=相対速度[m/s]
		CarJump,			// 地上ジャンプ(slot=車, position=車の位置, normal=車の上方向)
		CarDoubleJump,		// 方向入力なしの空中ジャンプ
		CarFlip,			// 方向入力ありの空中ジャンプ(フリップ)。normal=ドッジ方向(水平。x=右, z=前)
		CarLand,			// 空中から着地した(猶予時間を超えて空中にいた後の最初の接地)。strength=その時点の速さ(着地直前の速度ではない近似)
		CarImpact,			// 車が壁・床・天井・他の車にぶつかった(車↔ボールは含まない。BallHitを使う)。slot=車, otherSlot=相手の車(アリーナは-1),
							// value=面の種類(0=床,1=壁,2=天井,3=車), position=接触点, normal=相手→車の向き, strength=接近の速さ[m/s]
		BallBounce,			// ボールが床・壁・天井に跳ね返った(サウンド専用。演出は使わない)。slot=-1, value=面の種類(0=床,1=壁,2=天井。ゴールネットは壁),
							// position=接触点, normal=アリーナ→ボールの向き, strength=接近の速さ[m/s]。
							// team=ポストの印(2026-12-01): ゴールの枠に当たった接触なら、そのゴール(0=自陣 -Z, 1=敵陣 +Z)。それ以外は-1(今までと同じ)
		ReplayGoalBurst,	// リプレイ(⑧)の再生時刻が元のゴールの時刻に達した(ゴール爆発の見た目と音をもう一度出す合図。2026-11-25)。
							// team・position・strength・variant・seed は元の GoalScored と同じ値。GoalScored とは別の種類なので、GOAL! の文字・得点の処理は動かない
		ReplayStart,		// ゴール後のリプレイが始まった(サウンドがゴールの音を止める合図。2026-11-25)
		BoostPickup,		// 車がブーストパッドを取った(2026-11-28。gameplay/BoostPads)。slot=車, value=パッドの大きさ(0=小,1=大), team=パッドの番号,
							// position=パッドの位置(床), strength=実際に増えた残量。今は音・演出は読まない(数とテストのため)
		GoalPostHit,		// ボールか車がゴールの枠(ポスト・上の角・クロスバー。開口部のふち)に当たった(2026-12-01。gameplay/GoalPostHit)。
							// slot=車(ボールは-1), team=どちらのゴールか(0=自陣 -Z, 1=敵陣 +Z), value=部位(0=縦の辺, 1=上の角, 2=クロスバー),
							// position=接触点, normal=アリーナ→ボール(車)の向き, strength=接近の速さ[m/s]。BallBounce / CarImpact の通知から ArenaScene が判定して積む
							// (物理は変えない)。ボールのときは、同じ接触の BallBounce の team にゴールの側を入れる(ポストの印。サウンドが跳ね返りの音を鳴らさない)
		OvertimeStart,		// 同点のまま試合時間が終わり、オーバータイムに入った(2026-12-06。直後に KickoffStart が続く)。value=ホームの得点(同点の値)。⑥の告知の音・⑦の告知の表示用(今は誰も読まない)
		Count
	};

	struct Event {
		Type type = Type::Count;
		int slot = -1;			// 車のスロット(0=プレイヤー, 1=ボット)。車に関係しない出来事は-1
		uint32_t bodyId = 0;	// 発行側が渡す物理ボディの番号(BindCarSlotで登録されていればslotに変換される)
		uint32_t otherBodyId = 0;	// 相手の物理ボディの番号(CarImpactで相手が車のとき。otherSlotに変換される)
		int otherSlot = -1;		// 相手の車のスロット(CarImpactで相手が車のとき。アリーナ・登録なしは-1)
		int team = -1;
		int value = 0;
		Vector3 position;
		Vector3 normal;
		Vector3 velocity;		// CarImpactでは、面に沿った相対速度[m/s](火花の向き用)。それ以外は0
		float strength = 0.0f;
		// 演出の種類(2026-11-25)。GoalScored / ReplayGoalBurst では、ゴール爆発の種類(gameplay/GoalExplosionStyle の 0〜9)。-1=指定なし(読む側は炎として扱う)。
		// ゲーム側が1回だけ決めて入れ、演出とサウンドが同じ値を読む(別々の読み手でも食い違わない)。
		int variant = -1;
		uint32_t seed = 0;		// 演出の形を決める乱数の種(0=sequence を使う)。リプレイの爆発は元のゴールと同じ種で、同じ形になる
		uint64_t sequence = 0;	// 発行順の通し番号(Publishが付ける)
	};

	// --- ゲーム側が使う ---------------------------------------------------------

	// 出来事を積む(収集が無効ならカウンタだけ増やす)。bodyIdがBindCarSlotで登録済みなら、slotを補う。
	void Publish(Event e);

	// 「接触の立ち上がり」だけを積む(接触が続いている間は積まない)。keyごとに「最後に呼ばれた時刻」を覚え、
	// quietSeconds以上呼ばれていなかったときだけ積む。接触が続く間は毎回(止められたtickも)呼ぶこと。
	// 戻り値: 積んだ(立ち上がりだった)か。時刻はAdvanceClockで進む。
	bool PublishOnset(const Event& e, uint32_t key, float quietSeconds);

	// 発行側の時計を進める(ArenaScene::updateが毎フレーム、物理のStepの前に呼ぶ)。PublishOnsetの「静かな時間」の判定にだけ使う。
	void AdvanceClock(float deltaSeconds);

	// 車の物理ボディ番号 → スロットの対応(ArenaSceneが車を作った後に登録する)。
	void BindCarSlot(uint32_t bodyId, int slot);
	void ClearCarSlots();
	// 物理ボディ番号 → スロット(読み取り専用。未登録は-1)。接触履歴(BallTouchHistory)が車のスロットを知るために使う。出来事の積み方・読み手は変えない。
	int SlotOfBody(uint32_t bodyId);

	// 「自分」の車のスロット(この画面で操作し、カメラが見ている車)。ArenaScene::initが、自分の車をBindCarSlotするのと同じ場所で決める(既定は0)。
	// 出来事は全ての車の分を積み、「自分が関わる出来事だけ見せるか」は演出の側が InvolvesLocalSlot で決める(衝突の火花など)。
	// マルチプレイでは、各画面が自分のスロットをここに設定する(それ以外は変えなくてよい)。
	void SetLocalSlot(int slot);
	int LocalSlot();
	// 出来事に「自分の車」が関わるか: slot か otherSlot が自分のスロットと同じ(車と壁・床・天井、車とボール、車と他の車のどれも含む)。
	bool InvolvesLocalSlot(const Event& e);

	// --- 読む側が使う(演出・サウンド) -----------------------------------------------------------
	//
	// 読み手ごとに「次に読む位置」を持つ。出来事は256件のリングバッファに1回だけ積まれ、各読み手が自分のペースで読む
	// (取り出しても他の読み手からは消えない)。読み手0番は演出(EffectSystem)で、最初から存在する。
	// 読み手が遅れてリングバッファが一周すると、その読み手は一番古い出来事まで読み位置を進め、飛ばした数を数える(今までの「溢れたら古い方を捨てる」と同じ)。
	using ReaderId = int;
	constexpr ReaderId kEffectReader = 0;
	constexpr int kMaxReaders = 4;

	// 読み手を追加する(今までに積まれた分は読まず、次に積まれる出来事から読む)。上限を超えたら-1。
	ReaderId AddReader();

	// 溜まった出来事を古い順に1件ずつ取り出す。取り出せたらtrue。
	bool Pop(ReaderId reader, Event& out);
	// 読み手0番(演出)の取り出し。今までと同じ呼び方。
	bool Pop(Event& out);

	struct ReaderStats {
		uint32_t popped = 0;	// Popで取り出した数
		uint32_t pending = 0;	// まだ読んでいない数(リングバッファに残っている分)
		uint32_t dropped = 0;	// 遅れて飛ばした数
	};
	ReaderStats GetReaderStats(ReaderId reader);

	// 収集の有効/無効。無効(ヘッドレス)ではバッファに積まず、カウンタだけ増やす。既定は無効。
	void SetCollecting(bool collecting);
	bool IsCollecting();

	// バッファを空にする(カウンタは変えない)。ArenaScene::initが呼ぶ。
	void ClearQueue();

	// 消音(2026-12-13、タイトルの背景のボット戦)。消音の間は Publish・PublishOnset・AdvanceClock が何もしない
	// (積まない・数えない・接触の立ち上がりの時刻も時計も進めない)。SetCollecting(false) と違い、種類ごとの数(evt_*)も増えない。
	// 車の物理ボディ番号とスロットの対応表(BindCarSlot・SlotOfBody)はそのまま使える(ボールの接触の記録=ボットの判断が使うため)。
	// 入れ子にできる(数で持つ)。タイトルの背景の試合(gameplay/TitleBackdropMatch)が、背景の更新・描画の間だけ ScopedMute で掛ける。
	void PushMute();
	void PopMute();
	bool IsMuted();
	struct ScopedMute {
		ScopedMute() { PushMute(); }
		~ScopedMute() { PopMute(); }
		ScopedMute(const ScopedMute&) = delete;
		ScopedMute& operator=(const ScopedMute&) = delete;
	};

	// --- 検証用(GET_STATE) -----------------------------------------------------

	struct Stats {
		uint32_t published[static_cast<int>(Type::Count)] = {};	// 種類別の発行数(収集の有無に関わらず数える)
		uint32_t dropped = 0;	// バッファが溢れて捨てた数(読み手0番=演出の分。他の読み手はGetReaderStats)
		uint32_t popped = 0;	// Popで取り出した数(読み手0番の分)
		uint32_t pending = 0;	// 今バッファに残っている数(読み手0番の分)
		uint32_t impactByKind[4] = {};	// CarImpactの面の種類別の発行数(0=床,1=壁,2=天井,3=車)
		uint32_t bounceByKind[3] = {};	// BallBounceの面の種類別の発行数(0=床,1=壁,2=天井)
		Event last;				// 直近に発行された出来事(収集の有無に関わらず記録する。slotはBindCarSlotで補った後の値)
		Event lastByType[static_cast<int>(Type::Count)];	// 種類ごとの直近の出来事(lastと同じ条件で記録。検証用: lastは別の種類が同じフレームに積まれると上書きされるため)
	};
	Stats GetStats();

	const char* TypeName(Type t);

} // namespace GameEvents
