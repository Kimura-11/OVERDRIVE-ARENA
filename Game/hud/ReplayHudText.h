#pragma once
//==============================================================================
// ReplayHudText.h
//
//   リプレイ中の画面(⑦の A。hud/elements/ReplayHud)に出す内容と、前後の暗転の濃さを決める純粋関数。描画(Hud2D)にもゲームの状態にも依存しない。
//   HUD の要素と、検証用の RPC(GET_HUD_OVERLAY)が同じ関数を呼ぶ(ヘッドレスは描画しないので、出している内容はこの結果で確かめる)。
//   日本語の文字列は持たない(名前は hud/HudNames が、ここで決めた種類・スロット・チームから作る)。
//
//   [内容(リプレイ中だけ)] 左下の REPLAY の札、下の中央の SCORED BY と得点者の札(選手の名前、またはオウンゴール・得点者なしのときは得点したチームの名前)、
//     時計のアイコン+ゴールの時刻(リプレイ中は試合時計が止まっているので、今の残り時間=ゴールの瞬間の時計。Scoreboard::FormatClock)、
//     ボールのアイコン+ゴールのときのボールの速さ(km/h。m/s×3.6 を四捨五入)、右下の A スキップの案内。
//   [暗転(黒の不透明度)] すべて HudSnapshot の値から計算する(HUD は状態を持たない。ポーズ中は値が止まるので暗転も止まる):
//     ・リプレイの始まり: 演出の最後の kReplayStartFadeOutSeconds(0.25秒)で黒へ(リプレイに入る見込みのときだけ)→ リプレイの最初の kReplayStartFadeInSeconds(0.4秒)で黒から明ける。
//     ・リプレイの終わり: 最後の kReplayEndFadeOutSeconds(0.3秒)で黒へ → リプレイの後のキックオフの最初の kReplayEndFadeInSeconds(0.35秒)で明ける。
//       飛ばしたときは、リプレイの途中からそのままキックオフへ切り替わるので、キックオフの最初の0.35秒で黒から明けるだけ。
//   時間は ui/UiTheme.h の kReplay*。
//==============================================================================
#include <string>
#include "IHudElement.h"

namespace ReplayHudText {

	enum class Plate {
		None,		// 札なし(ゴールの記録が無い)
		Player,		// 得点者の名前(slot)
		Team,		// 得点したチームの名前(オウンゴール・得点者なし)
	};

	struct Content {
		bool visible = false;		// リプレイの表示を出すか(リプレイ中)
		Plate plate = Plate::None;
		int team = -1;				// 札の色のチーム(0=青、1=オレンジ)。Player は得点者のチーム、Team は得点したチーム
		int slot = -1;				// Player のときの得点者のスロット
		bool spectate = false;		// 名前の規則(観戦は全員ボットで「ボット <スロット+1>」)
		std::string clock;			// ゴールの時刻(M:SS)
		std::string skipKey = "A";	// 飛ばすキーアイコンの名前(段階4。HudSnapshot::replaySkipKey。キーボードは今のジャンプのキー、コントローラーは Xbox のジャンプのボタン)
		int kmh = 0;				// ゴールのときのボールの速さ[km/h]
		float fade = 0.0f;			// 画面全体の黒の不透明度(0〜1)。リプレイ中でなくても、演出の最後・リプレイの後のキックオフの最初に 0 より大きくなる
	};

	Content Build(const HudSnapshot& snapshot);

	// 暗転の濃さだけ(Build と同じ計算)。
	float Fade(const HudSnapshot& snapshot);

	// 検証用の識別名: 札の種類 "none"/"player"/"team"、名前 "you"・"bot1"・"team_blue" など(札なしは "-")、チーム "blue"/"orange"/"-"。
	const char* PlateName(Plate plate);
	std::string NameId(const Content& content);
	const char* TeamId(int team);

} // namespace ReplayHudText
