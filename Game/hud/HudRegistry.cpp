#include "HudSystem.h"
#include "HudVisibility.h"
#include "elements/BoostMeterHud.h"
#include "elements/ScoreboardHud.h"
#include "elements/SpectateHud.h"
#include "elements/ReplayHud.h"
#include "elements/KickoffCountdownHud.h"
#include "elements/OvertimeBannerHud.h"
#include "elements/NameTagHud.h"
#include "elements/BallOutlineHud.h"

// ここにHUDの要素を1行ずつ並べる。上から下の順に登録され、描画も同じ順(奥から手前)。
// 表示条件(リプレイ中に隠すなど)は hud/HudVisibility.h の関数にまとめ、検証用の RPC(GET_HUD_OVERLAY)も同じ関数を使う。
void RegisterAllHudElements(HudSystem& system)
{
	// ボールの輪郭(ボールの中心が手前の物に隠れているときだけ。モードに関係なく)。名札より下に描くので最初。
	system.Add(std::make_unique<BallOutlineHud>());
	// 車の上の名札(ボット戦の試合中だけ)。ほかの HUD より下に描くので最初(リプレイの暗転にも覆われる)。
	system.Add(std::make_unique<NameTagHud>());
	// 画面上部中央のスコアボード(得点・時間・モード札)と、左上の凡例(VS ボットだけ)・トレーニングのリセットの表示。リプレイ中は隠す。
	{
		HudSystem::Options scoreboardOptions;
		scoreboardOptions.visible = [](const HudSnapshot& s) { return HudVisibility::Scoreboard(s); };
		system.Add(std::make_unique<ScoreboardHud>(), std::move(scoreboardOptions));
	}
	// 画面右下のブーストメーター(円形の刻みの輪+数字)。観戦のボール単独とリプレイ中は隠す。観戦で追う対象・状態が変わったら表示値を即座に新しい値へ合わせる(Reset)。
	// どちらも HudSystem の指定で、BoostMeterHud 自身は観戦もリプレイも知らない(観戦でもリプレイでもないときは従来どおり)。
	{
		HudSystem::Options boostOptions;
		boostOptions.visible = [](const HudSnapshot& s) { return HudVisibility::Boost(s); };
		boostOptions.resetOnTargetChange = true;
		system.Add(std::make_unique<BoostMeterHud>(), std::move(boostOptions));
	}
	// 観戦だけ: 左上の SPECTATING の札、下の中央の追っている対象の札と操作の案内。リプレイ中は隠す。
	{
		HudSystem::Options spectateOptions;
		spectateOptions.visible = [](const HudSnapshot& s) { return HudVisibility::Spectate(s); };
		system.Add(std::make_unique<SpectateHud>(), std::move(spectateOptions));
	}
	system.Add(std::make_unique<ReplayHud>());	// リプレイ中の画面(REPLAY の札・得点者の札・時刻と速さ・A スキップ・下の暗さ)と、リプレイの前後の暗転
	system.Add(std::make_unique<OvertimeBannerHud>());		// オーバータイムの告知(最初のキックオフのカウントダウンの間、数字の上の「OVERTIME」。GO で消える)。暗転より上・数字より下
	system.Add(std::make_unique<KickoffCountdownHud>());	// キックオフのカウントダウン(画面の中央の 3・2・1 と GO!。ボット戦・観戦だけ)。暗転より上に描くので最後
}
