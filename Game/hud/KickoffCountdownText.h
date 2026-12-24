#pragma once
//==============================================================================
// KickoffCountdownText.h
//
//   キックオフのカウントダウン(画面の中央の「3・2・1」と「GO!」)に出す内容を決める純粋関数。描画(Hud2D)にもゲームの状態にも依存しない。
//   HUDの要素(hud/elements/KickoffCountdownHud)と、検証用のRPC(GET_HUD_OVERLAY)が同じ関数を呼ぶ
//   (ヘッドレスは描画しないので、「出している内容」はこの関数の結果で確かめる)。
//
//   [数字] ceil(残り秒)。ArenaScene が KickoffCount の出来事(3・2・1。音も鳴る)を積むのと同じ式なので、同じフレームに替わる。
//   [GO!] カウントダウンが終わり車が動けるようになったフレーム(HudSnapshot::kickoffGoAge が 0)から kKickoffGoSeconds の間。
//   [動き] 数字が変わるたびに少し大きく出て縮む(出てからの時間 = 数字 - 残り秒)。GO! は大きく出て縮み、最後に薄くなりながら少し広がって消える。
//     どれも HudSnapshot の値(ゲームの時間)だけから決めるので、ポーズ中(タイマーが止まる)は動きも止まる。HUD 側は状態を持たない。
//   [トレーニング] 値を作る側(ArenaScene)がボット戦以外では kickoffActive=偽・kickoffGoAge=-1 にするので、何も出ない。
//   寸法・時間は ui/UiTheme.h の kKickoff*。日本語の文字列は持たない。
//==============================================================================
#include "IHudElement.h"

namespace KickoffCountdownText {

	enum class Kind {
		None,	// 何も出さない
		Digit,	// 3・2・1
		Go,		// GO!
	};

	struct Content {
		Kind kind = Kind::None;
		int digit = 0;			// Digit のときの数字(1〜3)。それ以外は 0
		float phase = 0.0f;		// その数字(GO!)が出てからの時間[秒]
		float scale = 1.0f;		// 大きさの倍率(1=kKickoffSize)
		float alpha = 0.0f;		// 不透明度(0〜1)
	};

	Content Build(const HudSnapshot& snapshot);

	// 描く文字("3"・"GO!"。None は "")。
	const char* DisplayText(const Content& content, char* buffer, int bufferSize);
	// 検証用の識別名("3"・"GO"・"none")。
	const char* RpcText(const Content& content, char* buffer, int bufferSize);

} // namespace KickoffCountdownText
