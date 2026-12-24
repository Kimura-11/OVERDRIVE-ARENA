#pragma once
//==============================================================================
// AssistSettings.h
//
//   設定画面(menu/SettingsStore)が、アシストごとのオン・オフを読み書きする窓口(2026-12-05。設定の枠の「アシスト」のタブ)。
//   値の持ち主は AssistSystem のまま(カメラの CameraSettings のような別の置き場は作らない)。AssistSystem は GPU を使わないシングルトンで、
//   どの画面からでも Get() で作れ、アリーナを出ても残る。Debug の ImGui の「Assist」ウインドウの Enabled と同じ変数なので、食い違わない。
//
//   - 読み込み: Assist.ini を読むのは、これまで ArenaScene::init だけだった。セレクト画面(アリーナに入る前)で設定を開いたときに
//     既定値ではなく保存値を出すため、最初に使うときに1回だけ読む(EnsureLoaded)。ArenaScene::init も読み込み済みの印を立てるので、
//     アリーナの中(ポーズ)で開いたときは読み直さない(Debug の ImGui で動かして保存していない値を消さないため)。
//   - 保存: Assist.ini の「<アシスト名>/Enabled」の行だけを差し替える(Tune::WriteValue を1行ずつ)。グループを丸ごと書かない理由:
//     強さ・調整値まで書くと、後で既定値を変えても、そのPCでは古い保存値が優先されて効かなくなるため。キーは ImGui の保存と同じ。
//   - 全体のオン・オフ(Master)と、--assist=off の一時の上書きは扱わない(画面にも出さない。ユーザー決定)。
//
//   このファイルの文字列は英数字だけ(画面の日本語は menu/SettingsPages.cpp の表にある)。
//==============================================================================

namespace AssistSettings {

	// Assist.ini をまだ読んでいなければ読む(AssistSystem が無ければ作る)。
	void EnsureLoaded();
	// アシストのオン・オフ(name は AssistSystem に登録した名前。見つからなければ false)。
	bool IsEnabled(const char* name);
	// 登録時の既定のオン・オフ。
	bool DefaultEnabled(const char* name);
	// オン・オフを変える。値が変わったら true(保存はしない)。
	bool SetEnabled(const char* name, bool enabled);
	// names の各アシストの「<名前>/Enabled」の行だけを Assist.ini へ書く(ほかの行はそのまま。無ければ足す)。
	bool SaveEnabled(const char* const* names, int count);

} // namespace AssistSettings
