#pragma once
//==============================================================================
// GoalReplay.h
//
//   ゴール後のリプレイ(⑧試合とボット。2026-11-23)。記録と再生の仕組みだけを持つ(試合の流れへの組み込みは ArenaScene)。
//
//   記録: ボット戦と観戦の試合中、ArenaScene::update が1フレームに1回(全車とボールの更新が終わった後、ゴールの判定の直前)、
//         全車とボールの「描画に必要な値」(位置・向き・速度・前輪の切れ角・車輪の回転角・ブーストの有無、ボールの位置・向き・見えているか)を
//         リングバッファへコピーする。値を読むだけで、物理・入力・ボット・出来事には触れない。
//         キックオフ(ArenaScene::StartKickoff)とシーンに入ったときに空にする(前のゴールの演出の場面が次のリプレイへ混ざらないように)。
//   再生: 物理を進めず、記録から補間した値を Car / Ball の「描画の上書き」へ渡すだけ(ArenaScene)。物理の剛体は動かさない。
//         位置・向き・速度は前後のフレームから補間し、車輪の角度・ブーストの有無・ボールが見えるかは直前のフレームの値を使う。
//
//   調整項目(保存グループ Match、ツリー Replay。ImGui のウインドウ「リプレイ」): ReplayEnabled・ReplayPreSeconds・ReplayPostSeconds。
//   ラベル(=保存キー)は変えないこと。ASCII だけなので文字コードの個別設定は不要。
//==============================================================================

#include "../physics/IPhysicsWorld.h"	// Vector3 / Quaternion(SimpleMath)

namespace GoalReplay {

constexpr int kMaxCars = 6;
// リングバッファのフレーム数。65FPSで約31秒(再生の前の時間の最大10秒+演出の長さの最大10秒に余裕を足した長さ)。
// 1フレーム約360バイト(車1台52バイト×6台+ボール+時刻)なので、約0.72MB。人数に関係なく1回だけ確保する。
constexpr int kCapacity = 2048;

struct CarPose {
	Vector3 position = Vector3::Zero;
	Quaternion rotation = Quaternion::Identity;
	Vector3 velocity = Vector3::Zero;	// ブーストの煙・超音速の筋の向きに使う(描画の見た目だけ)
	float wheelSteer = 0.0f;			// 前輪の切れ角[rad](Car::m_wheelSteerAngle)
	float wheelSpin = 0.0f;				// 車輪の回転角[rad](Car::m_wheelSpinAngle)
	bool boosting = false;				// 推力がかかっていたか(Car::IsBoosting。炎・煙)
	bool canDrive = false;				// 面を走れていたか(Car::CanDrive。リプレイの仮のカメラが、通常のカメラと同じく接地中だけ向きを追うために使う)
};

struct BallPose {
	Vector3 position = Vector3::Zero;
	Quaternion rotation = Quaternion::Identity;
	bool visible = true;				// 物理の世界に入っていたか(ゴールの後は外していて描かない)
};

struct Frame {
	double time = 0.0;					// 記録の時計[秒](記録した dt を足していった値)
	int carCount = 0;
	CarPose cars[kMaxCars];
	BallPose ball;
};

struct Params {
	bool enabled = true;				// リプレイを入れるか(偽なら今までどおり、演出の後すぐキックオフ)
	float preSeconds = 6.5f;			// ゴールの何秒前から再生するか(本家の録画で約6〜7秒。キックオフから短いゴールはキックオフの時点から)
	float postSeconds = 2.0f;			// ゴールの何秒後まで再生するか(本家の録画で約2秒。記録はゴール演出の長さまでしか無い)
};

Params& GetParams();					// 静的に1つだけ(ヘッドレスでも保存・読み込みが動くように、シーンの外に持つ)
// RPC SET_REPLAY enabled=0|1|auto の一時の上書き(保存しない。プロセスが終わるまで残る。-1=上書きなし)。
int& EnabledOverride();
bool IsEnabled();						// 上書きがあればその値、無ければ Params::enabled
// ImGui(Tune::)の調整項目。メニューバーの Tuning →「リプレイ」と、保存グループ Match が使う。
void DrawTuningUI();

// 記録と再生の窓口(ArenaScene が1つ持つ)。
class Recorder {
public:
	Recorder();

	// 記録を空にする(時計は戻さない)。再生中の状態も消す。
	void Clear();
	// dt だけ時計を進めて1フレーム記録する(frame.time は上書きする)。
	void Record(float deltaSeconds, const Frame& frame);

	int Count() const { return m_count; }
	double OldestTime() const;
	double NewestTime() const;
	// 古い順の i 番目(0 = 一番古い)。範囲外なら偽。
	bool FrameAt(int i, Frame& out) const;
	// 時刻 t の値(前後のフレームから補間)。記録が無ければ偽。t は記録の範囲に丸める。
	bool Sample(double t, Frame& out) const;

	// ゴールの時刻(ゴールの判定をしたフレーム=直前に記録したフレームの時刻)を覚える。
	void MarkGoal();
	bool HasGoal() const { return m_hasGoal; }
	double GoalTime() const { return m_goalTime; }

	// 再生を始める。ゴールの preSeconds 前(記録の一番古いフレームより前にはしない。記録したフレームの時刻に合わせる)から、
	// ゴールの postSeconds 後(記録の一番新しいフレームより後にはしない)まで。記録が無い・ゴールが無ければ偽(再生しない)。
	bool BeginPlayback(float preSeconds, float postSeconds);
	// 再生の時刻を dt だけ進める。終わりを過ぎたら偽を返す(再生は続けない)。
	bool AdvancePlayback(float deltaSeconds);
	void EndPlayback() { m_playing = false; }
	bool IsPlaying() const { return m_playing; }
	double PlaybackTime() const { return m_playStart + m_playElapsed; }	// 今の再生の時刻(記録の時計)
	double PlaybackStart() const { return m_playStart; }
	double PlaybackEnd() const { return m_playEnd; }
	double PlaybackElapsed() const { return m_playElapsed; }
	double PlaybackLength() const { return m_playEnd - m_playStart; }

	// 記録にかかった時間(検証用。QueryPerformanceCounter)。
	double RecordAverageMicroseconds() const { return m_recordCalls > 0 ? m_recordMicrosTotal / static_cast<double>(m_recordCalls) : 0.0; }
	double RecordMaxMicroseconds() const { return m_recordMicrosMax; }
	unsigned long long RecordCalls() const { return m_recordCalls; }

private:
	int IndexOf(int i) const { return (m_head - m_count + i + kCapacity * 2) % kCapacity; }

	Frame* m_frames = nullptr;			// kCapacity 個(コンストラクタで確保)
	int m_head = 0;						// 次に書く位置
	int m_count = 0;
	double m_clock = 0.0;

	bool m_hasGoal = false;
	double m_goalTime = 0.0;

	bool m_playing = false;
	double m_playStart = 0.0;
	double m_playEnd = 0.0;
	double m_playElapsed = 0.0;

	double m_recordMicrosTotal = 0.0;
	double m_recordMicrosMax = 0.0;
	unsigned long long m_recordCalls = 0;

public:
	~Recorder();
	Recorder(const Recorder&) = delete;
	Recorder& operator=(const Recorder&) = delete;
};

}	// namespace GoalReplay
