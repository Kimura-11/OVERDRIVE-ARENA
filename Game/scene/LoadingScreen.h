#pragma once
//==============================================================================
// LoadingScreen.h
//
//   アリーナに入る前のロード画面(2026-11-28)。状態・ヒント・見た目をここ1か所に持ち、2つの場所が同じ画面を描く:
//     1. LoadingScene(新しいシーン): メニューで決定した直後に1フレーム描き、次の update で SceneManager::SetCurrentScene("ArenaScene")
//        を呼ぶ(アリーナの読み込みは今までどおり一気に行う=その間は画面が止まる。案1)。
//     2. ArenaScene の入場直後の待ち: 決定から MinSeconds に達するまで同じ画面を出し続け、FadeOutSeconds で黒へ、
//        そのあと FadeInSeconds で黒からアリーナへ(案B)。待ちの間 ArenaScene の update は先頭で戻る(物理・キックオフ・試合時間は進まない)。
//        draw はポーズと同じく演出の時間を0にしてアリーナを1回描き(最初の描画で作る資源をこの間に作る)、その上に背景とこの画面を重ねる。
//
//   出る条件: 窓のある起動(--rpc を含む)で、メニューの2つの決定(セレクトの「トレーニング」、VS ボット設定の「試合開始」)から入るときだけ。
//   ヘッドレス・--arena・GOTO_SCENE・LOAD_ARENA_SCENE は今までどおり直接 ArenaScene へ入る(EnterArena を通らない or ヘッドレスで飛ばす)。
//   検証用に、ヘッドレスでも出す強制のスイッチ(RPC SET_LOADING force=1)がある。
//
//   時間の数え方: 各シーンの update に渡される deltaMicroseconds(前のフレームの実測)を足す。アリーナの読み込みで止まったフレームの長さも
//   次の update の dt に入るので、決定からの実時間になる。ヘッドレス(STEP)は 1/65 秒ずつで決定的。
//
//   単一の状態(静的): 「次の ArenaScene が待ちをする」という受け渡しは、LoadingScene が SetCurrentScene の直前に立て、ArenaScene::init が
//   読んで消す(ConsumeHandoff)。ほかの入口(GOTO_SCENE など)から入った ArenaScene は待たない。直前のヒントは、続けて同じものを出さないために残す。
//==============================================================================
#include <cstdint>
#include <string>

namespace LoadingScreen {

	// 時間(秒)。保存しない定数。
	constexpr float kMinSeconds = 0.8f;		// 決定から、この時間に達するまでロード画面を出す(読み込みが速くても)
	constexpr float kFadeOutSeconds = 0.15f;	// その後、黒へ消える時間(この間もアリーナは止まっている)
	constexpr float kFadeInSeconds = 0.2f;	// 黒からアリーナへ現れる時間(キックオフの3秒はこの始まりから数える)

	// メニューの決定から呼ぶ(セレクトの「トレーニング」、VS ボット設定の「試合開始」)。GameModeState を書いた後に呼ぶこと。
	// ロード画面を出す条件なら LoadingScene へ、そうでなければ(ヘッドレスで強制していない)今までどおり ArenaScene へ切り替える。
	void EnterArena();
	bool ShouldShow();						// 窓のある起動、またはヘッドレスで強制中

	// LoadingScene から。
	void BeginScreen();						// 状態を始める(GameModeState からモード・人数・観戦を写し、ヒントを選ぶ。経過時間0)
	void AddElapsed(uint64_t deltaMicroseconds);	// 経過時間を足す(1回の上限5秒)
	float Elapsed();						// 決定からの経過[秒]
	void MarkHandoff();						// 次に作られる ArenaScene が待ちをする(SetCurrentScene("ArenaScene") の直前に呼ぶ)

	// ArenaScene から。
	bool ConsumeHandoff();					// 受け渡しが立っていれば消して true(init で1回だけ呼ぶ)

	// 待ちの段階(ArenaScene が持つ。RPC の表示と、この画面の描き方に使う)。
	enum class Phase { None = 0, Scene = 1, Hold = 2, FadeOut = 3, FadeIn = 4 };
	const char* PhaseName(Phase phase);

	// 画面を描く(Hud2D。ImGui のフレームの中=RedistHUDFunction から)。背景の3D(メニューの背景)は呼び出し側が先に描く。
	// blackAlpha = 最後に画面全体へ重ねる黒の濃さ(黒へ消えるとき)。
	void Draw(float blackAlpha);
	// 黒だけを描く(フェードインの間。アリーナの上に重ねる)。
	void DrawBlack(float alpha);

	// 計測(RPC GET_LOADING)。ArenaScene の draw が、待ちの間に描いた回数と、最初の1回・待ちの後の最初の1回の CPU 時間を知らせる。
	void NoteArenaDraw(bool holding, double milliseconds);

	// 検証用(RPC)。
	void SetForced(bool on);				// ヘッドレスでもロード画面を出す(既定は偽)
	bool IsForced();
	void SetSeed(uint32_t seed);			// ヒントを選ぶ乱数の種
	std::string StatusText(Phase currentPhase);	// "forced=0 phase=... elapsed=... hint=... ..."
}
