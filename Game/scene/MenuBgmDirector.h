#pragma once
//==============================================================================
// MenuBgmDirector.h
//
//   メニューの BGM をいつ流し・いつ止めるかを決める小さな部品(2026-12-08、段階②)。
//   gameloop() が Sound::Update の直前に毎フレーム Update を呼ぶ(game.cpp の1行。宣言は sound/SoundSystem.h にもある)。
//   今のシーンが Menu::IMenuScene(タイトル・セレクト・VS ボット設定・ゴール爆発の種類を選ぶ画面・リザルト)ならメニュー、
//   それ以外(ロード画面・アリーナ)はメニューでない、と判定する。鳴らすのはサウンドの窓口(Sound::StartMenuBgm など)。
//
//   [決まり]
//     メニューでなくなった(決定してロード画面に入った・GOTO_SCENE でアリーナへ)    → MatchFadeOutSeconds(0.6)で止める
//     メニューでないシーンからメニューへ(リザルト・ポーズの「試合をやめる」・トレーニングからセレクト) → 曲の頭から ReturnFadeInSeconds(1.0)で
//     起動してすぐのメニュー(--rpc・--arena でない最初のタイトル)                   → 曲の頭から(フェードなし)
//     シーンが BgmReady() を false で返す間(タイトルの起動演出の時計が始まる前)      → 始めない(鳴っていれば0.3秒で止める)。true になった瞬間に頭から
//     メニューの画面どうしの行き来                                                  → 止めずに流し続ける
//     RestartsBgmOnEnter() が true のシーン(タイトル)へ別のシーンから入った          → 曲の頭から流し直す
//   ヘッドレスはサウンドを作らないので何もしない(gameheadlessloop からは呼ばれない)。
//==============================================================================
#include <string>

namespace MenuBgmDirector {

	void Update(float deltaSeconds);

	// GET_BGM の応答の後ろに足す値(「 dir_menu_scene=1 ...」。先頭に空白)。
	std::string DescribeForRpc();

} // namespace MenuBgmDirector
