#pragma once
//==============================================================================
// AssistSystem.h
//
//   アシスト(IAssist)を登録順に並べて持ち、ArenaScene から2か所で呼ばれる本体(HudSystem・EffectSystem と同じシングルトンの形)。
//     ApplyInput        : 入力を物理に渡す前に、登録順に書き換える(連鎖。前のアシストの結果が次のアシストの入力になる)
//     ApplyAcceleration : Car::Update の後に、各アシストの「加速度×dt」を集めて返す(適用は ArenaScene が行う)
//   全体のオン・オフ、アシストごとの Enabled / Strength(0〜1) / Target(Player・Bot・Both)を持つ。
//   既定は、全体 ON・強さ1・対象はプレイヤーだけ(ボットには効かせない)。個々のアシストの既定のオン・オフは Add の第2引数で決める
//   (省略するとOFF。RegisterAllAssists で、SteerSlow だけ ON にしている。2026-11-13)。
//
//   [全体のオン・オフ]
//     保存する値(Assist.ini の Master/Enabled、既定ON)と、保存しない一時の上書き(自動/オフ/オン)の2つ。上書きが優先される。
//     上書きは --assist=on|off(起動時)と RPC SET_ASSIST master=0|1|auto(検証用)で設定する。ArenaScene::init のたびに起動時の値へ戻る。
//   [全部オフのとき今と同じ]
//     全体オフ・無効・強さ0・対象外・操作ロック中のアシストは呼ばない。1つも動かないときは状況情報も作らず、入力も速度も触らない。
//   [記録]
//     車(スロット)ごと・アシストごとに、書き換え前後の入力と足した速度・角速度を残す(GetReport。デバッグ表示・RPC・将来の見える化が読む)。
//   [ライフサイクル]
//     ArenaScene::dispose で Release する(次の Get で作り直し、登録と既定値から始まる。保存値は init の LoadSettingGroup("Assist") で入る)。
//     ただし dispose が呼ばれるのは SceneManager の終了時だけで、シーンの切り替え(タイトル→アリーナ、LOAD_ARENA_SCENE の再読み込みなど)では呼ばれない
//     (HudSystem・EffectSystem も同じ)。そのため、切り替えをまたいで各アシストの設定と記録の累計は残る。戻るのは全体の一時の上書きだけ(init で戻す)。
//   ヘッドレスでも動く(update の中で呼ばれる。描画には依存しない)。
//==============================================================================
#include <memory>
#include <string>
#include <utility>
#include <vector>
#include "IAssist.h"

namespace Assist {

	// アシストごとの共通設定。
	struct Settings {
		bool enabled = false;		// 既定はOFF(AssistSystem::Add の defaultEnabled で変えられる)
		float strength = 1.0f;		// 0〜1
		int target = 0;				// Target(0=Player, 1=Bot, 2=Both)
	};

	// 1台・1アシスト分の、直近のフレームの記録。
	struct EntryReport {
		bool ran = false;			// このフレームに動いた(ModifyInput / AddAcceleration を呼んだ)
		bool changed = false;		// 入力が書き換わった
		CarInput before;			// このアシストに入る前の入力(連鎖の途中の値)
		CarInput after;				// このアシストが出た後の入力
		Vector3 deltaV = Vector3::Zero;	// このアシストが足した速度[m/s](加速度×dt)
		Vector3 deltaW = Vector3::Zero;	// このアシストが足した角速度[rad/s]
	};

	// 1台分の記録(スロットごと)。
	struct SlotReport {
		bool valid = false;			// このフレームにアシストの連鎖が動いた(1つも動かなかったフレームはfalse)
		unsigned frame = 0;			// 連鎖が動いた回数(累計)
		CarInput raw;				// 連鎖の前の元の入力
		CarInput final;				// 連鎖の後(Car::Update に渡した)入力
		Vector3 deltaV = Vector3::Zero;	// 全アシストが足した速度の合計
		Vector3 deltaW = Vector3::Zero;
		EntryReport entries[kMaxAssists];	// 登録順(AssistSystem::Count 個まで)
	};

} // namespace Assist

class AssistSystem {
public:
	// 初回呼び出しで作る(アシストの登録もここ)。GPUリソースなどは持たないので、ヘッドレスでも作ってよい。
	static AssistSystem& Get();
	static bool Exists();
	static void Release();

	// 全体の一時の上書き。-1=自動(保存した設定に従う)、0=オフ、1=オン。保存しない。
	static void SetMasterOverride(int value);
	static int GetMasterOverride();
	// ArenaScene::init から。上書きを起動時の値(--assist=)へ戻す。
	static void ResetOverrideFromCommandLine();

	// アシストを足す(RegisterAllAssists から呼ぶ)。順番が連鎖の順番になる。
	// defaultEnabled: そのアシストの既定のオン・オフ(保存値があればそちらが優先)。既定はOFF。
	void Add(std::unique_ptr<Assist::IAssist> assist, bool defaultEnabled = false);

	// 全体が有効か(上書き > 保存した設定)。
	bool IsMasterEnabled() const;
	bool GetMasterSetting() const { return m_masterEnabled; }

	// このスロットの車に効くアシストが1つでもあるか(全体ON・有効・強さ>0・対象)。偽なら、状況情報を作らずにスキップしてよい。
	bool AnyActiveFor(int slot) const;
	// 動かさなかったフレームの記録を空にする(valid=false)。
	void ClearReport(int slot);
	// シーン(アリーナ)に入るときに、前回の状態を捨てる(ArenaScene::ResetPersistentState から呼ぶ)。全スロットの記録(valid・書き換え前後の入力・足した速度)を空にし、
	// 各アシストの ResetState を呼ぶ。有効・強さ・対象・全体の設定と上書き(--assist= と SET_ASSIST の一時の値)は変えない。無ければ何もしない。
	static void ResetState();

	// 入力の連鎖。ctx.slot の車に効くアシストを登録順に呼び、input を書き換える。呼ぶ前に AnyActiveFor で確かめること。
	void ApplyInput(const Assist::Context& ctx, CarInput& input);
	// 速度の加算。ctx.slot の車に効くアシストの加速度×dtを集めて outDeltaV / outDeltaW に返す(適用は呼び出し側。ゼロなら何も触らなくてよい)。
	void ApplyAcceleration(const Assist::Context& ctx, const CarInput& finalInput, Vector3& outDeltaV, Vector3& outDeltaW);

	// 調整項目(Tune::の部品。Assistグループの保存・読み込みもこれを使う)。ツリー Master と、アシスト名ごとのツリー。
	void DrawTuningUI();
	// デバッグ表示(ImGuiを直接使う。Debugビルドのパネルの中だけで呼ぶ。保存しない)。全体の上書きの操作と、アシストごと・車ごとの前後の値。
	void DrawDebugUI();

	// --- Debugビルドの3D表示(判定の中身。docs/handoff/09_アシスト.md 10章) ---
	// 全体のオン・オフ(線・数字・手前に描く・ボットも)。保存しない。ImGuiの Assist ウインドウと RPC SET_ASSIST overlay= で切り替える。
	Assist::DebugOverlayOptions& OverlayOptions() { return m_overlay; }
	const Assist::DebugOverlayOptions& OverlayOptions() const { return m_overlay; }
#ifdef _DEBUG
	// ImGuiのフレームの中(ArenaScene が DebugUI::RedistDebugFunction に登録した関数)から呼ぶ。有効で、この車に対して直近のフレームで動いたアシストの
	// DrawDebugOverlay を呼ぶ。読み取りだけ。DebugDraw3D::SetCamera が済んでいなければ何もしない。F1で消える。
	void DrawDebugOverlay();
#endif

	// 検査用。
	int Count() const { return static_cast<int>(m_entries.size()); }
	const char* NameAt(int index) const;
	const Assist::Settings& SettingsAt(int index) const { return m_entries[static_cast<size_t>(index)].settings; }
	const Assist::SlotReport& GetReport(int slot) const;

	// --- 設定画面(assist/AssistSettings)が使う。名前は Name() と同じ(大文字小文字は区別しない)。見つからなければ -1 ---
	int IndexOf(const char* name) const;
	// 登録時の既定のオン・オフ(Add の第2引数)。設定画面の「初期値に戻す」と、初期値かどうかの表示に使う。
	bool DefaultEnabledAt(int index) const;
	// アシストごとのオン・オフを変える(Debug の ImGui の Enabled と同じ変数)。保存はしない。
	void SetEnabledAt(int index, bool enabled);
	// Assist.ini をこのインスタンスへ読み込み済みか(AssistSettings::EnsureLoaded と ArenaScene::init が立てる。作り直すと偽に戻る)。
	bool IsSavedFileLoaded() const { return m_savedFileLoaded; }
	void MarkSavedFileLoaded() { m_savedFileLoaded = true; }

	// RPC SET_ASSIST の本体。キーは master / name / enabled / strength / target と、name で選んだアシスト固有のキー。
	// 成功なら "OK"、失敗なら "ERR <理由>"。保存はしない。
	std::string RpcSet(const std::vector<std::pair<std::string, std::string>>& keyValues);
	// RPC GET_ASSIST の応答("OK key=value ...")。
	std::string RpcGet() const;

private:
	AssistSystem();
	AssistSystem(const AssistSystem&) = delete;
	AssistSystem& operator=(const AssistSystem&) = delete;

	struct Entry {
		std::unique_ptr<Assist::IAssist> assist;
		Assist::Settings settings;
		bool defaultEnabled = false;	// 登録時の既定のオン・オフ(Add の第2引数)
	};
	bool Runs(const Entry& entry, int slot) const;
	Entry* Find(const std::string& name);

	std::vector<Entry> m_entries;
	Assist::SlotReport m_reports[Assist::kSlotCount];
	Assist::DebugOverlayOptions m_overlay;	// Debugの3D表示のオン・オフ(保存しない)
	bool m_masterEnabled = true;	// 保存する(Master/Enabled)。既定ON
	bool m_savedFileLoaded = false;	// Assist.ini を読み込み済みか(設定画面がアリーナに入る前に読むため)
};

// ここにアシストを1行ずつ並べる(assist/AssistRegistry.cpp)。
void RegisterAllAssists(AssistSystem& system);
