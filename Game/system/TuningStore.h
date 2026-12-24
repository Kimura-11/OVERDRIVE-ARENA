#pragma once
//==============================================================================
// TuningStore.h
//
//   ImGuiのチューニングUIで変更した設定を、グループごとにファイルへ保存・読み込みする
//   仕組みです。保存先は実行ファイルのあるフォルダの settings/<グループ名>.ini です
//   (1行1項目の「キー=値」形式。UTF-8)。
//
//   [仕組み]
//   既存の各 DrawTuningUI() は、ImGui::SliderFloat(...) 等でスライダーを並べています。
//   その呼び出しを Tune::SliderFloat(...) 等へ置き換えるだけで、同じ関数を次の3通りに
//   使い回せます(スライダーの一覧を別に持たないので、項目の追加漏れが起きません)。
//     Draw    : 通常のImGui描画(ImGuiへそのまま転送する)。
//     Collect : 描画せず、各項目の「現在の値」を集める(保存ボタン)。
//     Apply   : 描画せず、保存済みの値を変数へ書き込む(起動時・読み込みボタン)。
//               値が変わった項目は戻り値がtrueになるので、UIコード内にある
//               「変更時の処理(SetMass()やRegenerate()など)」もそのまま実行される。
//
//   キーは「TreeNodeの階層 + ラベル」から作る(例: 移動/MaxForwardSpeed)。
//   同じキーが重なる場合は後ろに #2, #3 を付ける。
//==============================================================================
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>
#include "imgui/imgui.h"

namespace Tune {

	enum class Mode { Draw, Collect, Apply };
	Mode GetMode();

	// --- ImGuiと同じ形のウィジェット(Draw時はImGuiへ転送、Collect/Apply時は描画しない) ---
	bool TreeNode(const char* label);
	bool TreeNodeEx(const char* label, ImGuiTreeNodeFlags flags = 0);
	void TreePop();
	bool CollapsingHeader(const char* label, ImGuiTreeNodeFlags flags = 0);

	bool SliderFloat(const char* label, float* v, float vMin, float vMax, const char* format = "%.3f", ImGuiSliderFlags flags = 0);
	bool SliderInt(const char* label, int* v, int vMin, int vMax, const char* format = "%d", ImGuiSliderFlags flags = 0);
	bool Checkbox(const char* label, bool* v);
	bool ColorEdit3(const char* label, float col[3], ImGuiColorEditFlags flags = 0);
	bool Combo(const char* label, int* current, const char* const items[], int itemCount);

	// 保存しない項目(現在のブースト残量のような「設定でなく状態」)。Draw時のみImGuiへ転送する。
	bool SliderFloatTransient(const char* label, float* v, float vMin, float vMax, const char* format = "%.3f", ImGuiSliderFlags flags = 0);

	// 表示だけの部品(Draw時のみ描画)。
	void Text(const char* fmt, ...);
	void TextDisabled(const char* fmt, ...);
	void Separator();
	void SameLine(float offsetFromStartX = 0.0f, float spacing = -1.0f);
	bool Button(const char* label, const ImVec2& size = ImVec2(0.0f, 0.0f));

	// --- グループ単位の保存・読み込み ---
	// ui は DrawTuningUI を呼ぶ関数(例: [&]{ m_car.DrawTuningUI(); })。
	// 保存: uiをCollectモードで実行して値を集め、settings/<group>.ini へ書く。
	bool SaveGroup(const char* group, const std::function<void()>& ui);
	// 読み込み: settings/<group>.ini を読み、uiをApplyモードで実行して値を反映する。
	// ファイルが無ければ何もせずfalse。
	bool LoadGroup(const char* group, const std::function<void()>& ui);

	// ArenaSceneのキー割り当てのように、スライダーでない値を保存するための低レベルAPI。
	bool WriteValues(const char* group, const std::vector<std::pair<std::string, std::string>>& values);
	bool ReadValues(const char* group, std::map<std::string, std::string>& values);
	// 1つのキーだけを書く(2026-11-26。ゴール爆発の種類を選ぶ画面が、Effect.ini の GoalExplosion/GoalExplosionType だけを書き換えるのに使う)。
	// 同じキーの行があればその行の値だけを差し替え、ほかの行(コメント・並び順・改行)はそのまま残す。無ければ最後に1行足す。
	// ファイルが無ければ、見出しのコメントとその1行だけのファイルを作る。状態表示(StatusText)は変えない。
	bool WriteValue(const char* group, const std::string& key, const std::string& value);

	bool HasSavedFile(const char* group);
	// 直近の保存/読み込みの結果メッセージ(UIに表示する用)。
	const std::string& StatusText(const char* group);
	void SetStatusText(const char* group, const std::string& text);

} // namespace Tune
