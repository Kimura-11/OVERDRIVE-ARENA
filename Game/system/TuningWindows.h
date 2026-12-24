#pragma once
//==============================================================================
// TuningWindows.h
//
//   ImGuiのチューニング画面を「独立したウインドウ」として並べ、画面上端のメニューバーから
//   開閉する仕組みです(Debugビルドだけで描かれる。Releaseでは Draw が呼ばれない)。
//
//   [新しいチューニング項目を足すとき]
//   メインウインドウへ直接書かず、ArenaScene::init の「チューニング用ウインドウの一覧」へ
//   TuningWindows::Add(表示名, 固定ID, 中身を描く関数, ...) を1行足す。
//   メニュー項目・ウインドウ・開閉状態の保存(settings/Windows.ini)は自動で付く。
//
//   [ウインドウ名] "表示名###固定ID" の形でImGuiへ渡す。imgui.ini の位置・大きさは
//   固定IDで結びつくので、表示名を後から変えても保存が切れない。固定IDは変えないこと
//   (Windows.ini のキーも固定IDそのもの)。
//   [開閉状態] imgui.ini には入らないので、固定ID→1/0 を settings/Windows.ini へ保存する
//   (メニューまたは×で変わったフレームに自動保存。起動時に ArenaScene::init が読む)。
//==============================================================================
#include <functional>
#include <string>
#include "imgui/imgui.h"

namespace TuningWindows {

	// 一覧を空にする(ArenaScene::init の先頭。前のシーンの [this] を持ち越さない)。
	void Clear();

	// 一覧へ1つ足す。足した順がメニューの順。menu が同じ項目は同じメニューにまとまり、
	// メニューの並びは最初に現れた順。pos.x < 0 なら重ならないよう少しずつずらした既定位置にする
	// (どちらも imgui.ini に保存済みなら無視される)。
	void Add(const char* title, const char* id, std::function<void()> draw, bool defaultOpen = false,
	         const char* menu = "Tuning", ImVec2 pos = ImVec2(-1.0f, -1.0f), ImVec2 size = ImVec2(460.0f, 520.0f));

	// メニューバーと、開いているウインドウを描く。ImGuiのフレームの中で毎フレーム呼ぶ。
	// 開閉状態が前のフレームから変わっていたら Windows.ini へ保存する。
	void Draw();

	// settings/Windows.ini への保存・読み込み(SAVE_SETTINGS/LOAD_SETTINGS group=Windows もこれ)。
	bool Save();
	bool Load();

	// 検証用。
	int  Count();
	bool IsOpen(const char* id);
	void SetOpen(const char* id, bool open);

} // namespace TuningWindows
