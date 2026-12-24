#pragma once
//==============================================================================
// SettingsStore.h
//
//   設定画面(menu/SettingsPages)の行が読み書きする値の窓口(段階5a)。メニューの行は、ここの Get / Set だけを使う。
//   カメラの6項目は CameraSettings(静的な値。ArenaScene が毎フレーム変更を見て自分のカメラへ反映)、
//   サウンドの4項目は SoundSettings(静的な値。SoundSystem が毎フレーム読むのですぐ効く)を、それぞれ直接変える。
//   グラフィックの1項目(影)は RenderSettings の ShadowQuality(静的な値。ShadowMap が毎フレーム読むのですぐ効く)を変える(2026-12-01)。
//   アシストの行(アシストごとのオン・オフ)は AssistSettings 経由で AssistSystem の Enabled を変える(毎フレーム読まれるのですぐ効く)。
//   保存は Assist.ini の「<アシスト名>/Enabled」の行だけ(2026-12-05)。
//
//   保存(遅延): Set すると「変更あり」の印を付け、最後の変更から0.5秒たったら(Poll)、または設定のページを閉じたとき(Flush)に、
//   変更のあったグループ(Camera / Sound / KeyBindings)だけを settings/<グループ>.ini へ書く。影は Render.ini の ShadowQuality の1行だけを書く(Tune::WriteValue)。1回の保存で書く内容は、ImGuiの「保存」ボタンと同じ
//   (Camera は6項目だけ更新し、ほかの項目は今のファイルの値のまま)。
//
//   値の範囲・刻み・既定値もここで決める(メニューの行と、RPC GET_SETTINGS / SET_SETTING が同じ表を使う)。
//==============================================================================

namespace Menu {
namespace SettingsStore {

	enum class Row {
		CamFov, CamDistance, CamHeight, CamAngle, CamStiffness, CamSwivel,
		SndMaster, SndBgm, SndSfx, SndUi,
		GfxShadow,		// グラフィックのタブ(2026-12-01): 影の品質 0=オフ、1=低、2=中、3=高(RenderSettings の ShadowQuality)
		// アシストのタブ(2026-12-05): アシストごとのオン・オフ 0=オフ、1=オン(AssistSystem の Enabled。assist/AssistSettings)。
		// アシストを足すときは、ここに1つ、SettingsStore.cpp の kInfo と kAssistNames に1つずつ、SettingsPages.cpp の表に1行足す。
		AstSteerSlow,	// ハンドル操作のスローダウン(SteerSlow)
		Count
	};

	struct RowInfo {
		const char* id;			// RPC の名前(cam_fov など)
		float minValue;
		float maxValue;
		float step;
	};

	constexpr int kRowCount = static_cast<int>(Row::Count);
	constexpr int kTabCount = 5;	// 0=カメラ、1=操作、2=サウンド、3=グラフィック、4=アシスト
	constexpr int kAssistTab = 4;

	const RowInfo& Info(Row row);
	bool FromId(const char* id, Row& out);

	// アシストの行なら、そのアシストの名前(AssistSystem に登録した名前)。アシストの行でなければ nullptr。
	const char* AssistNameOf(Row row);

	// タブごとの行(0=カメラ、1=操作、2=サウンド、3=グラフィック、4=アシスト)。操作のタブはキーの割り当て(Binding の行)で、この行の一覧には入らない(段階5b。GET_BINDINGS で見る)。
	int TabRowCount(int tab);
	Row TabRow(int tab, int index);

	// 今の値(保存の単位。距離・高さはメートル、FOV・角度は度、音量は0〜1)。
	float Get(Row row);
	float Default(Row row);
	// 範囲に丸め、刻みに合わせて、反映する。値が変わったら true(変更ありの印も付く)。
	bool Set(Row row, float value);
	// 操作タブ(キーの割り当て)を変えた印を付ける(遅延保存の対象になる)。割り当てを書き換えた側(メニューの行)が呼ぶ。
	void MarkControlsChanged();
	// そのタブの行を、すべて既定値に戻す。
	void ResetTab(int tab);

	// 遅延保存。Poll は毎フレーム(メニューを開いている間)呼ぶ。Flush は設定のページを閉じたときなどに呼ぶ(変更が無ければ何もしない)。
	void Poll();
	void Flush();
	bool Dirty();
	int SaveCount();			// これまでに実際に書いた回数(検証用)
	int RevisionCount();		// Set で値が変わった回数(検証用)

} // namespace SettingsStore
} // namespace Menu
