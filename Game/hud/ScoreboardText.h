#pragma once
//==============================================================================
// ScoreboardText.h
//
//   スコアボード(試合中の画面の上の中央)に出す文字を作る純粋関数。描画(Hud2D)にも、ゲームの状態にも依存しない。
//   HUDの要素(hud/elements/ScoreboardHud)と、検証用のRPC(GET_SCOREBOARD)が同じ関数を呼ぶ
//   (ヘッドレスは描画しないので、「表示している文字」はこの関数の結果で確かめる)。
//
//   [トレーニング] 試合(得点・時間)が無いので、スコアは0-0、時計は「--:--」、モード札は TRAINING、凡例は出さない。
//     これは HudSnapshot の matchActive が偽のときの扱い(値を作る側=ArenaScene が、トレーニングでは得点0・matchActive=偽にして渡す)。
//   [VS ボット] 時計は残り時間の切り上げ(今までの表示と同じ (int)(秒 + 0.999))。0秒は 0:00。
//   [0秒の待ち] 時計は 0:00 のまま(何も足さない)。[オーバータイム] 時計は経過時間の「+M:SS」、モード札は OVERTIME(凡例は今のまま)。2026-12-06、⑦。
//==============================================================================
#include <string>
#include "IHudElement.h"

namespace Scoreboard {

	// 時計の種類(2026-12-06、⑦)。Regulation と ZeroWait は同じ書式(0秒の待ちは 0:00 のまま。何も足さない)。
	// Overtime は経過時間の「+M:SS」(ScoreboardHud はこの種類のときだけ別の置き方で描く)。
	enum class ClockKind { Training, Regulation, ZeroWait, Overtime };

	struct Text {
		std::string clock;			// "5:00"・"10:00"・"--:--"・オーバータイムは "+0:12"・"+10:05"
		ClockKind clockKind = ClockKind::Training;
		std::string blueScore;		// 青(ホーム)の得点
		std::string orangeScore;	// オレンジ(アウェイ)の得点
		std::string modeLabel;		// "VS BOT" / "TRAINING" / 観戦は "1 ON 1 / BOTS"・"2 ON 2 / BOTS"・"3 ON 3 / BOTS" / オーバータイム中は(プレイ・観戦とも) "OVERTIME"
		bool legendVisible = false;	// 左上の凡例(VS ボットのプレイだけ。観戦では出さない)
		std::string legendBlue;		// "YOU"
		std::string legendOrange;	// "BOT"
		bool resetHintVisible = false;
		const char* resetKey = "R";	// リセットのキーアイコン(段階4): キーボードの表記なら "R"、コントローラーなら "BACK"(InputBindings.h の kTrainingReset*)	// 左上のリセットのキー表示(トレーニングだけ。凡例と同じ場所。VS ボットでは出さない)
	};

	// 残り時間[秒]を「分:秒」にする。切り上げ((int)(秒 + 0.999f))。負は0:00。99:59を超えない。
	std::string FormatClock(float remainingSeconds);

	// オーバータイムの経過時間[秒]を「+分:秒」にする(2026-12-06、⑦)。数え上げなので切り捨て(+0:00 から始まる)。負・NaNは +0:00。+99:59 を超えない。
	// スコアボードとリザルト(ResultScene::OvertimeLabel)が共用する。
	std::string FormatOvertimeClock(float elapsedSeconds);

	// 検証用の識別名(training / regulation / zero_wait / overtime)。
	const char* ClockKindName(ClockKind kind);

	// スナップショットから、表示する文字を全部作る。
	Text Build(const HudSnapshot& snapshot);

} // namespace Scoreboard
