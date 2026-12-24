#pragma once
//==============================================================================
// SpectateHudText.h
//
//   観戦中のHUD(hud/elements/SpectateHud)に出す内容を決める純粋関数。描画(Hud2D)にもゲームの状態にも依存しない。
//   HUDの要素と、検証用のRPC(GET_SCOREBOARD の末尾)が同じ関数を呼ぶ(ヘッドレスは描画しないので、「出している内容」はこの結果で確かめる)。
//   日本語の文字列は持たない(ボットの名前・「ディレクター」「オートカム」は SpectateHud.cpp が、ここで決めた種類・番号から作る)。識別名は ASCII。
//
//   2026-12-15(観戦カメラの作り直しの段階3): 下の中央の札(FOLLOWING ボット N / BALL CAM)と ← →・LB / RB の案内をやめ、
//   本家の観戦の帯の形にした: 下の中央に横一列の札(並び=青のボット(番号順)→ オレンジのボット → ディレクター → オートカム)、
//   帯の上にカメラの印と選んでいるものの名前。キーの表記は直前に入力した機械に合わせる(キーボード=札の下に数字キー、
//   コントローラー=帯の左の端に LB・右の端に RB)。左上の SPECTATING の札はそのまま。
//==============================================================================
#include <string>
#include "../hud/IHudElement.h"

namespace SpectateHudText {

	enum class EntryKind { Bot = 0, Director = 1, AutoCam = 2 };

	struct Entry {
		EntryKind kind = EntryKind::Bot;
		int team = -1;			// ボットのとき 0=青、1=オレンジ(それ以外は -1)
		int botNumber = 0;		// ボットのとき「ボット N」の N(1始まり=スロット+1。名札・メンバー表と同じ)
		int key = 0;			// キーボードの数字キー(1始まり=並びの番号+1)
		bool selected = false;	// 選んでいる札(白い地に暗い文字)
	};

	struct Content {
		bool bannerVisible = false;		// 左上の SPECTATING の札
		bool bandVisible = false;		// 下の中央の帯
		int count = 0;
		Entry entries[HudSnapshot::kSpectateMaxEntries];
		int selected = -1;				// 選んでいる札の番号(-1=なし)
		bool keyboard = true;			// キーの表記: 真=キーボード(札の下に数字キー)、偽=コントローラー(両端に LB・RB)
		bool showDigits = false;		// 札の下に数字キーを出すか
		bool showLbRb = false;			// 帯の両端に LB・RB を出すか
		// 映している車(名札・ブーストの値と同じ考え方。RPC の spectate_team / spectate_bot 用。帯の札とは別)
		int shownTeam = -1;
		int shownBotNumber = 0;
	};

	Content Build(const HudSnapshot& snapshot);

	// 検証用の識別名: 札 "bot3" / "director" / "autocam"、選んでいるもの(なければ "-")。
	std::string EntryId(const Entry& entry);
	std::string SelectedId(const Content& content);
	std::string BandText(const Content& content);	// "bot1:b,bot2:o,director,autocam"(選んでいる札に * を付ける)

} // namespace SpectateHudText