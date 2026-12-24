#pragma once
//==============================================================================
// DirectorCamera: ボット戦のディレクターのカメラ(2026-12-14 にタイトルの背景のために作り、2026-12-15 に観戦モードでも使うようにした)。
//   2026-12-15 に TitleBackdropCamera から改名した(動き・調整項目の保存キー(Menu.ini の TitleBackdrop/Director)は変えていない)。
//   タイトルの背景(TitleBackdropMatch)と VS ボットの観戦(ArenaScene の観戦カメラの「ディレクター」)が、同じクラス・同じ調整値を使う
//   (判断を1か所にして、両方の絵が必ず同じ感じになるように。インスタンスはそれぞれが持つ)。
//   場面の値(全車・ボール・カウントダウン中か・演出中か・最新の接触・各ボットの到達時間)を毎フレーム受け取り、どのカメラを使うかを返すだけ。
//   ArenaScene にも TitleBackdropMatch にも依存しない。時刻は渡された dt だけで進む。
//   3種類の使い分け(本家の観戦の「ディレクター」の形):
//     Shots    = キックオフのカウントダウンの間。並んだ車を1台ずつ、斜め後ろから寄りの絵で映し、ShotSeconds(±ShotJitter)ごとにカット。
//     Overview = GO の瞬間に真上の高い絵へカットし、OverviewSeconds かけて斜めの高い位置へなめらかに下りながら、ボールとボールに近い2台を追う広い絵。
//     Follow   = 試合中。いつも誰か1台のボットのボールカメラ(観戦の状態1)。最低 MinHoldSeconds は映し、触った TouchSwitchDelay 秒後・
//                ボールから離れたとき(到達時間が最短より LeaveMargin 以上長い状態が kLeaveHoldSeconds 続いた)・MaxHoldSeconds で、
//                到達時間が最も短いボットへカットで替える。カウントダウン中とゴールの後の演出中は替えない。
//   文字列は英数字だけ(調整項目のラベルと RPC)なので、文字コードの個別設定は付けていない。
//==============================================================================
#include <cstdint>
#include <random>
#include <string>
#include "Car.h"

class DirectorCamera {
public:
	static constexpr int kMaxCars = 6;
	static constexpr float kSwitchMargin = 0.3f;		// 替える相手は今のボットよりこれだけ到達時間が短いこと[秒](行ったり来たりを防ぐ)
	static constexpr float kLeaveHoldSeconds = 0.5f;	// 「ボールから離れた」が続く時間[秒]
	static constexpr float kOverviewEndFov = 80.0f;		// 高い絵の終わりの水平の視野角[度]
	static constexpr float kFocusFollowRate = 2.0f;		// 高い絵の中心の点を追う速さ[1/秒]
	static constexpr float kShotLookAhead = 2.0f;		// 寄りの絵の注視点: 車の前[m]
	static constexpr float kShotLookUp = 0.5f;			// 寄りの絵の注視点: 車の上[m]
	static constexpr float kInsideMargin = 0.5f;		// アリーナの壁・天井の内側に収める余白[m]

	// 調整項目(保存グループ Menu のツリー TitleBackdrop/Director。ラベル=保存キーは英語で、変えないこと)。
	struct Params {
		float shotSeconds = 1.5f;
		float shotJitter = 0.3f;
		float shotDistance = 3.2f;
		float shotSide = 1.6f;
		float shotHeight = 1.1f;
		float shotFov = 70.0f;
		float overviewSeconds = 6.0f;
		float overviewStartElevation = 88.0f;	// [度]
		float overviewEndElevation = 35.0f;		// [度]
		float overviewStartDistance = 17.0f;	// [m]
		float overviewEndDistance = 24.0f;		// [m]
		float overviewFov = 95.0f;				// 始まりの水平の視野角[度](終わりは kOverviewEndFov)
		float minHoldSeconds = 5.0f;
		float maxHoldSeconds = 21.0f;
		float touchSwitchDelay = 1.0f;
		float leaveMargin = 1.0f;
	};
	static Params& GetParams();
	static void DrawTuningUI();	// Tune:: の部品だけ(TitleBackdropMatch::DrawTuningUI の TreeNode の中から呼ぶ)

	struct CarIn {
		bool valid = false;
		Vector3 position{};
		Vector3 forward{ 0.0f, 0.0f, 1.0f };
		float eta = -1.0f;			// ボールへの到達時間[秒](負=無し)
	};
	struct Input {
		float dt = 0.0f;
		int carCount = 0;
		CarIn cars[kMaxCars];
		Vector3 ballPosition{};
		bool kickoff = false;		// キックオフのカウントダウン中
		bool celebration = false;	// ゴールの後の演出中
		int lastTouchSlot = -1;		// 最新の接触の車(-1=無し)
		uint64_t lastTouchTick = 0;	// その接触の最後の物理 tick(変わったら新しい接触)
		float arenaHalfWidth = 41.0f, arenaCeiling = 20.0f, arenaHalfDepth = 51.0f;
	};
	enum class Phase { None = 0, Shots = 1, Overview = 2, Follow = 3 };
	static const char* PhaseName(Phase phase);
	struct Output {
		int followSlot = -1;		// 追うボット(-1=変えない)
		bool cut = false;			// このフレームに追うボットを替えた(カット)
		bool poseActive = false;	// 自由な位置のカメラを使う
		Vector3 position{};
		Vector3 lookAt{};
		Vector3 up{ 0.0f, 1.0f, 0.0f };
		float fovHorizontal = 90.0f;
	};
	// 検査用の失敗の注入(RPC TITLE_CAM_SELFTEST fault=。保存しない。自己検査の中だけで使う)。
	enum class Fault { None = 0, MinHold = 1, MaxHold = 2, NoMargin = 3, ShotRepeat = 4, OverviewLate = 5 };

	void Reset(uint32_t seed);
	Output Update(const Input& in);
	void SetFault(Fault f) { m_fault = f; }

	// 読み取り(RPC GET_TITLE_BG・テスト)
	Phase GetPhase() const { return m_phase; }
	int FollowSlot() const { return m_follow; }
	int ShotIndex() const { return m_shotIndex; }
	int ShotCar() const { return m_shotCar; }
	float ShotTime() const { return m_shotTime; }
	float OverviewTime() const { return m_overviewTime; }
	float HoldTime() const { return m_holdTime; }
	int Switches() const { return m_switches; }
	int Shots() const { return m_shotsStarted; }
	int Overviews() const { return m_overviews; }
	const char* LastReason() const { return m_lastReason; }
	int BestSlot() const { return m_best; }
	float BestEta() const { return m_bestEta; }
	const Output& LastOutput() const { return m_last; }
	double Clock() const { return m_clock; }

	// 自己検査(作った値を渡して規則を確かめる。GPU なし)。report に1行ずつ、戻り値は失敗の数。
	static int SelfTest(std::string& report, Fault fault);

	// 式(テストと共用): 高い絵の進み具合 u(0〜1)と中心の点からの位置・上方向。
	static void OverviewPose(const Params& p, const Input& in, const Vector3& focus, float u, Output& out);
	// 寄りの絵の位置(車の前方向と横の符号から)。
	static void ShotPose(const Params& p, const Input& in, const CarIn& car, float side, Output& out);

private:
	void BeginShots(const Input& in);
	void NextShot(const Input& in);
	void BeginOverview(const Input& in);
	void BeginFollow(const Input& in, const char* reason);
	int BestCar(const Input& in, int exclude, float& eta) const;
	Vector3 FocusTarget(const Input& in) const;
	static void ClampInside(const Input& in, Vector3& p);

	std::mt19937 m_rng;
	Fault m_fault = Fault::None;
	Phase m_phase = Phase::None;
	bool m_prevKickoff = false;
	double m_clock = 0.0;
	// Shots
	int m_order[kMaxCars] = {};
	int m_orderCount = 0;
	int m_shotIndex = -1;
	int m_shotCar = -1;
	float m_shotSide = 1.0f;
	float m_shotTime = 0.0f;
	float m_shotLength = 1.5f;
	int m_shotsStarted = 0;
	// Overview
	float m_overviewTime = 0.0f;
	bool m_overviewFresh = false;
	bool m_overviewDelayed = false;	// (検査用) fault=overview_late
	Vector3 m_focus{};
	int m_overviews = 0;
	// Follow
	int m_follow = -1;
	float m_holdTime = 0.0f;
	float m_touchTimer = -1.0f;		// 追っているボットが最後に触ってからの秒(-1=触っていない)
	float m_leaveTimer = 0.0f;
	int m_lastTouchSlot = -1;
	uint64_t m_lastTouchTick = 0;
	int m_switches = 0;
	bool m_forceCut = false;
	const char* m_lastReason = "none";
	int m_best = -1;
	float m_bestEta = -1.0f;
	Output m_last;
};
