#pragma once
//==============================================================================
// AutoCamera: VS ボットの観戦の「オートカム」(2026-12-15、観戦カメラの作り直しの段階2)。
//   本家の観戦の「オートカム」の形: アリーナの壁の外のすき間(客席より手前)に固定の置き場所を10か所持ち、
//   いちばん見やすい置き場所からボールと近くの車をパンで追う。置き場所は1コマのカットで替える。
//   キックオフ(カウントダウンの寄りの絵 → GO の真上の絵)は、ディレクター(DirectorCamera)の部品をそのまま使う(このクラスが1つ持つ)。
//   ゴールの後の演出の間は、得点した車(いなければ最後に触れた車)の寄りの絵。
//   場面の値(DirectorCamera::Input と、ボールの速度・得点者・ゴールの寸法)を毎フレーム受け取り、カメラの位置を返すだけ。
//   GPU にも ArenaScene にも依存しない。時刻は渡された dt だけで進む(ヘッドレスで決定的)。
//   見通しは幾何の計算だけで決める(ほかの車=球、ゴールの枠=ポストとクロスバーのカプセル)。GPU のオクルージョンは使わない。
//   文字列は英数字だけ(調整項目のラベルと RPC)なので、文字コードの個別設定は付けていない。
//
// 置き場所(既定値。壁は x=±41・z=±51・天井20m、客席は壁の外8mから):
//   0〜2 = 左の横の壁の外(x=-(41+SideOutside)=-45、z=-SideZ・0・+SideZ、高さ SideHeight=12)
//   3〜5 = 右の横の壁の外(x=+45、同じ z)
//   6〜9 = ゴールの後ろの角寄り(x=∓CornerX=∓30、z=∓(51+CornerOutside)=∓56、高さ CornerHeight=14)。6=(-,-) 7=(+,-) 8=(-,+) 9=(+,+)
//   横の壁の置き場所は、ボールの z の方へ最大 ±RailHalf だけ、RailTime の時定数でゆっくり滑る(レール)。
// 選び方(kEvalInterval ごとに全部を評価):
//   使える = ボールまでの水平の距離が MinDistance〜MaxDistance、見下ろしの角度が MaxLookDown 以下、見通しがある。
//   点 = |距離 − IdealDistance|(小さいほど良い)。今の置き場所からの向きの差が MinCutAngle 未満の置き場所は kSameAnglePenalty を足す(ほとんど同じ絵へのカットを避ける)。
// 切り替え:
//   今の置き場所が使えなくなった(距離・見下ろしが外れた、または見通しが OcclusionSeconds 以上続けてない)とき、MinHoldSeconds 映していれば、使える中で点の最も良い置き場所へカット。
//   MaxHoldSeconds 映したら、使える置き場所があれば替える。使える置き場所が無ければ今のまま。
// パン: 注視点 = ボール(重み kBallWeight)と、ボールから IncludeCarRadius 以内の車(重み 1−距離/半径)の重み付きの中心 + ボールの速度×LeadSeconds。
//   臨界減衰の2次の追従(行き過ぎない。PanTime)。視野角はボールと近い車が入る角度×FovMargin を FovMin〜FovMax に収め、FovTime の時定数で追う。
//==============================================================================
#include <cstdint>
#include <string>
#include "DirectorCamera.h"

class AutoCamera {
public:
	static constexpr int kMaxCars = DirectorCamera::kMaxCars;
	static constexpr int kStationCount = 10;
	static constexpr int kSideStationCount = 6;		// 0〜5 が横の壁の置き場所(レールあり)
	static constexpr float kEvalInterval = 0.25f;		// 置き場所を評価する間隔[秒]
	static constexpr float kSameAnglePenalty = 20.0f;	// 向きの差が MinCutAngle 未満の置き場所に足す点[m 相当]
	static constexpr float kCarOccluderRadius = 0.9f;	// 見通しの計算で車を表す球の半径[m](当たり判定の箱 0.83×0.33×1.34 を囲む程度)
	static constexpr float kFrameOccluderRadius = 0.35f;// ゴールの枠(帯の幅)を表すカプセルの半径[m]
	static constexpr float kBallWeight = 2.0f;			// 注視点のボールの重み(車は 1−距離/半径)
	static constexpr float kGoalShotLookUp = 0.5f;		// ゴールの寄りの絵の注視点: 車の上[m]
	static constexpr float kInsideMargin = 0.5f;		// ゴールの寄りの絵をアリーナの内側に収める余白[m]
	static constexpr float kMinViewDepth = 0.5f;		// 視野角の計算で、カメラの前これより近い点は数えない[m]

	// 調整項目(保存グループ Match のツリー SpectateAutoCam。ラベル=保存キーは英語で、変えないこと)。
	struct Params {
		float sideOutside = 4.0f;		// 横の壁の外への距離[m]
		float sideHeight = 12.0f;		// 横の壁の置き場所の高さ[m]
		float sideZ = 28.0f;			// 横の壁の置き場所の z(-SideZ・0・+SideZ)[m]
		float cornerX = 30.0f;			// 角寄りの置き場所の x[m]
		float cornerOutside = 5.0f;		// 角寄りの置き場所の奥の壁の外への距離[m]
		float cornerHeight = 14.0f;		// 角寄りの置き場所の高さ[m]
		float idealDistance = 28.0f;	// 理想のボールまでの水平の距離[m]
		float minDistance = 12.0f;		// 使える水平の距離の下限[m]
		float maxDistance = 50.0f;		// 使える水平の距離の上限[m]
		float maxLookDown = 55.0f;		// 見下ろしの角度の上限[度]
		float minHoldSeconds = 2.5f;	// 最低これだけ映してから替える[秒]
		float maxHoldSeconds = 12.0f;	// これだけ映したら替える[秒]
		float minCutAngle = 30.0f;		// これより向きの差が小さい置き場所は下げる[度]
		float occlusionSeconds = 0.4f;	// 見通しがこれだけ続けてないと使えないとみなす[秒]
		float panTime = 0.30f;			// 注視点の追従の時間[秒]
		float leadSeconds = 0.2f;		// ボールの速度の先読み[秒]
		float includeCarRadius = 25.0f;	// 注視点・視野角に入れる車のボールからの距離[m](2026-12-15 にユーザーが実機で 12→25 に決めた)
		float fovMin = 55.0f;			// 水平の視野角の下限[度](2026-12-15 にユーザーが実機で 35→55 に決めた)
		float fovMax = 70.0f;			// 水平の視野角の上限[度]
		float fovMargin = 1.6f;			// 必要な角度に掛ける余白(2026-12-15 にユーザーが実機で 1.3→1.6 に決めた)
		float fovTime = 0.8f;			// 視野角の追従の時定数[秒]
		float railHalf = 6.0f;			// 横の壁の置き場所が滑る幅(片側)[m]
		float railTime = 2.5f;			// 滑る時定数[秒]
		float goalShotDistance = 6.0f;	// ゴールの寄りの絵: 車から場の中央の側への距離[m]
		float goalShotHeight = 2.0f;	// ゴールの寄りの絵: 車の上[m]
		float goalShotFov = 60.0f;		// ゴールの寄りの絵の水平の視野角[度]
	};
	static Params& GetParams();
	static void DrawTuningUI();	// Tune:: の部品だけ(Match グループの TuningUI と、ウィンドウ「観戦カメラ」から呼ぶ)

	struct Input {
		DirectorCamera::Input base;		// ディレクターと同じ値(全車・ボール・カウントダウン・演出・最新の接触・アリーナの寸法)
		Vector3 ballVelocity{};
		float ballRadius = 0.93f;
		int goalScorerSlot = -1;		// 演出中の得点者(-1=なし。そのときは最新の接触の車)
		float goalHalfWidth = 8.93f;	// ゴールの開口部の半幅[m]
		float goalHeight = 6.4275f;		// ゴールの開口部の高さ[m]
		float aspect = 16.0f / 9.0f;	// 画面の横÷縦(視野角の計算だけに使う)
	};
	enum class Phase { None = 0, Kickoff = 1, Station = 2, GoalShot = 3 };
	static const char* PhaseName(Phase phase);
	struct Output {
		bool cut = false;			// このフレームに絵が不連続に替わった(1コマのカット)
		bool poseActive = false;
		Vector3 position{};
		Vector3 lookAt{};
		Vector3 up{ 0.0f, 1.0f, 0.0f };
		float fovHorizontal = 60.0f;
		int shownSlot = -1;			// 寄りの絵で映している車(-1=車を映していない)
	};
	// 1つの置き場所の評価(RPC・テストと共用)。
	struct Eval {
		Vector3 position{};
		float distance = 0.0f;		// ボールまでの水平の距離[m]
		float lookDown = 0.0f;		// 見下ろしの角度[度]
		bool inRange = false;		// 距離・見下ろしが範囲内
		bool visible = false;		// 見通しがある
		bool usable() const { return inRange && visible; }
		float score = 0.0f;			// |距離 − 理想|(罰は含まない)
	};
	// 検査用の失敗の注入(RPC AUTOCAM_SELFTEST fault=。保存しない。自己検査の中だけで使う)。
	enum class Fault { None = 0, MinHold = 1, Occlusion = 2, NoLimits = 3, NoAngle = 4, Pan = 5, Rail = 6, GoalShot = 7, Fov = 8 };

	void Reset(uint32_t seed);
	Output Update(const Input& in);
	void SetFault(Fault f) { m_fault = f; }

	// 読み取り(RPC GET_SPECTATE_CAM・テスト)
	Phase GetPhase() const { return m_phase; }
	int Station() const { return m_station; }
	float HoldTime() const { return m_holdTime; }
	float OccludedTime() const { return m_occludedTime; }
	int Cuts() const { return m_cuts; }
	int StationCuts() const { return m_stationCuts; }
	int GoalShots() const { return m_goalShots; }
	int GoalSlot() const { return m_goalSlot; }
	int Evaluations() const { return m_evaluations; }
	const char* LastReason() const { return m_lastReason; }
	const Eval& CurrentEval() const { return m_curEval; }
	float Fov() const { return m_fov; }
	float RailOffset(int station) const { return (station >= 0 && station < kSideStationCount) ? m_rail[station] : 0.0f; }
	const Vector3& LookAt() const { return m_look; }
	const Output& LastOutput() const { return m_last; }
	const DirectorCamera& Director() const { return m_director; }

	// 式(テストと共用)
	static Vector3 StationBase(const Params& p, const Input& in, int station);	// レールを足す前の位置
	static float RailTarget(const Params& p, const Input& in, int station);	// レールの目標(ボールの z へ ±RailHalf)
	static Eval Evaluate(const Params& p, const Input& in, const Vector3& position);
	static bool LineVisible(const Input& in, const Vector3& from, const Vector3& to);
	static float ViewAngleDegrees(const Vector3& fromA, const Vector3& fromB, const Vector3& target);	// 2つの位置からの水平の向きの差[度]
	static Vector3 LookTarget(const Params& p, const Input& in);
	static float RequiredFov(const Params& p, const Input& in, const Vector3& position, const Vector3& lookAt);
	static void GoalShotPose(const Params& p, const Input& in, int slot, Output& out);

	// 自己検査(作った値を渡して規則を確かめる。GPU なし)。report に1行ずつ、戻り値は失敗の数。
	static int SelfTest(std::string& report, Fault fault);

private:
	int PickStation(const Input& in, bool penalize, int exclude) const;
	void EnterStation(const Input& in, int station, const char* reason);
	void UpdateStation(const Input& in, float dt, Output& out);
	void UpdateLook(const Input& in, float dt, bool snap);
	Vector3 StationPosition(const Input& in, int station) const;
	float RailTargetFor(const Input& in, int station) const;	// 検査用の fault=rail だけ ±RailHalf で切らない
	void ForceStationForTest(const Input& in, int station);	// 自己検査だけが使う

	DirectorCamera m_director;
	Fault m_fault = Fault::None;
	Phase m_phase = Phase::None;
	bool m_prevCelebration = false;
	int m_prevDirectorShot = -1;
	DirectorCamera::Phase m_prevDirectorPhase = DirectorCamera::Phase::None;
	// Station
	int m_station = -1;
	float m_holdTime = 0.0f;
	float m_occludedTime = 0.0f;
	float m_evalTimer = 0.0f;
	float m_rail[kSideStationCount] = {};
	Eval m_curEval;
	Vector3 m_look{};
	Vector3 m_lookVel{};
	float m_fov = 60.0f;
	// GoalShot
	int m_goalSlot = -1;
	// 数
	int m_cuts = 0;
	int m_stationCuts = 0;
	int m_goalShots = 0;
	int m_evaluations = 0;
	const char* m_lastReason = "none";
	Output m_last;
};
