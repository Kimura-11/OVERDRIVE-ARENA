#pragma once
//==============================================================================
// OvertimeBannerText.h
//
//   オーバータイムの告知(画面の中央の上寄りの「OVERTIME」。2026-12-06、⑦)に出す内容を決める純粋関数。描画(Hud2D)にもゲームの状態にも依存しない。
//   HUDの要素(hud/elements/OvertimeBannerHud)と、検証用のRPC(GET_HUD_OVERLAY の ot_banner*)が同じ関数を呼ぶ
//   (ヘッドレスは描画しないので、「出している内容」はこの関数の結果で確かめる)。
//
//   [出す間] オーバータイムの最初の(ただ1回の)キックオフのカウントダウンの間(3・2・1 の数字の上)。GO から kOvertimeBannerFadeOutSeconds で消える。
//   [きっかけ] HudSnapshot の matchOvertime(出来事 OvertimeStart は使わない)。条件は
//     「matchOvertime で、カウントダウン中か GO の直後」かつ保険の「オーバータイムの経過時間が GO からの秒数以下」。
//     理由: HUD は HudSnapshot だけで動き状態を持たない(ポーズ中は値が止まるので動きも止まる。ヘッドレスでも GET_HUD_OVERLAY で確かめられる)。
//     出来事で始めると HUD が自分のタイマーを持つことになり、ポーズ・入場時のリセット・既知の問題 (H) の扱いと、GameEvents の読み手(4つ目は
//     tests の event_readers.ps1 が使う)が要る。ヘッドレスは出来事を集めないのでテストもできない。
//     オーバータイムのキックオフは1試合に1回だけ(得点するとリザルトへ進み、RESET_MATCH はオーバータイムを解く)。
//     同点ゴールのリプレイの間は matchOvertime が偽なので出ない。保険の条件は、将来オーバータイム中に2回目のキックオフが入っても
//     (そのときは経過時間が進んでいる)出さないため。経過時間と GO からの秒数は、どちらも試合中のフレームだけ同じ dt で進む(ArenaScene::update)。
//   [動き] 出方は数字と同じ(kOvertimeBannerPopScale から縮み、kKickoffFadeIn* で不透明になる。出てからの時間 = カウントダウンの経過 kickoffElapsed)。
//     GO から少し広がりながら消える。どれも HudSnapshot の値(ゲームの時間)だけで決まるので、ポーズ中は止まる。
//   [トレーニング] 値を作る側(ArenaScene)がボット戦以外では matchActive=偽にするので、何も出ない。
//   寸法・時間は ui/UiTheme.h の kOvertimeBanner*。日本語の文字列は持たない。
//==============================================================================
#include "IHudElement.h"

namespace OvertimeBannerText {

	struct Content {
		bool visible = false;
		float phase = 0.0f;		// 出てからの時間[秒](カウントダウン中)/ GO からの時間[秒](消えるとき)
		float scale = 1.0f;		// 大きさの倍率(1=kOvertimeBannerSize)
		float alpha = 0.0f;		// 不透明度(0〜1)
		bool fadingOut = false;	// GO の後の消えている途中
	};

	// 描く文字。
	constexpr const char* kText = "OVERTIME";

	Content Build(const HudSnapshot& snapshot);

} // namespace OvertimeBannerText
