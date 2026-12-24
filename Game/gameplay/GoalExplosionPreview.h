#pragma once
//==============================================================================
// GoalExplosionPreview.h
//
//   ゴール爆発の種類を選ぶ画面(scene/GoalExplosionSelectScene)の、プレビューの再生(2026-11-26)。
//   カーソルの種類(10種類かランダム)の爆発を、見た目と音を同じ種類・同じ seed で始め、繰り返す。見た目だけで、試合には触れない。
//
//   [始め方: 専用の入口]
//     GameEvents には積まない(試合の出来事の数・読み手・GOAL! の文字に影響しない)。演出は公開されている
//     GoalExplosionDef().create(出来事の値) で1つ作って自分で持ち、Update / Draw3D / Draw2D を直接呼ぶ(EffectSystem も使わない)。
//     音は Sound::PlayOneShot(GoalExplosionStyle::SoundName(種類)) で、試合と同じ音量の式(強さ1.0の0.9倍、Sfx バス)。
//     種類と seed はここで1回だけ決めて両方に渡すので、見た目と音は食い違わない。ランダムはこの部品専用の乱数で選ぶ
//     (試合の GoalExplosionStyle::Pick / NextSeed の乱数・直前の種類には触れない)。
//     ゴール爆発の統計(GoalExplosionStats。GET_STATE の fx_goalexp_*)は、演出を作るので増える(許容。docs/handoff/05)。
//   [時間の流れ(ユーザー決定・サウンドのチャットで承認済み)]
//     カーソルが替わったら: 見た目はすぐ消し、音は組 goal_variant を0.15秒のフェードで止める。
//     カーソルが0.25秒止まったら始める。同じ種類を前に始めてから0.55秒たつまでは始めない(sounds.csv の最小間隔0.5秒で音が欠けないため)。
//     3.4秒で音を0.3秒のフェードで止め(試合のゴール演出の終わりと同じ)、そこから1.0秒あけて次を始める(ランダムは毎回選び直す)。
//   [時間] Update に渡す dt はシーンの update の値(ヘッドレスでも動く=RPC で確かめられる)。描画は Draw3D / Draw2D(ヘッドレスは呼ばない)。
//==============================================================================
#include <cstdint>
#include <memory>
#include <random>
#include "../system/CommonTypes.h"

class IEffect;

class GoalExplosionPreview {
public:
	enum class Phase { Idle = 0, Waiting = 1, Playing = 2 };

	static constexpr float kRestSeconds = 0.25f;		// カーソルが止まってから始めるまで
	static constexpr float kSameKindGuard = 0.55f;		// 同じ種類を前に始めてから、次に始められるまで
	static constexpr float kSoundStopAt = 3.4f;			// この時刻に音を止める(試合のゴール演出の長さの既定値と同じ)
	static constexpr float kSoundStopFade = 0.3f;		// そのときのフェード(試合の止める規則と同じ)
	static constexpr float kGapSeconds = 1.0f;			// 音を止めてから次を始めるまで
	static constexpr float kSwitchFade = 0.15f;			// カーソルを動かしたときの音のフェード

	GoalExplosionPreview();
	~GoalExplosionPreview();
	GoalExplosionPreview(const GoalExplosionPreview&) = delete;
	GoalExplosionPreview& operator=(const GoalExplosionPreview&) = delete;

	// カーソルの種類(0〜9 か GoalExplosionStyle::kRandomSetting)。今と違えば、今の再生を止めて待ちに入る。
	void SetTarget(int setting);
	// 止める(画面を出るとき)。見た目を消し、組 goal_variant の音を0.15秒のフェードで止める。
	void Stop();

	void Update(float deltaSeconds);
	void Draw3D(const Vector3& cameraPosition);	// MenuStage の描画(ガラス)の後に呼ぶ
	void Draw2D();								// 画面フラッシュ(Hud2D の前面の層)。メニューの文字より先に呼ぶ

	// ランダムの乱数を固定する(テスト用。RPC SET_GOALEXP_PREVIEW seed=)。直前の種類も忘れる。
	void SetRandomSeed(uint32_t seed);

	// 共有の GPU 資源(ゴール爆発の描画部品・テクスチャ)を解放する(終了時に、画面の dispose から)。何度呼んでもよい。
	static void ReleaseSharedGpu();

	// --- 検証用(RPC GET_GOALEXP_PREVIEW) ---
	Phase GetPhase() const { return m_phase; }
	int Target() const { return m_target; }
	int PlayingKind() const { return m_kind; }			// 今(または最後に)再生している種類(-1=まだ無い)
	int Loops() const { return m_loops; }				// 今のカーソルで始めた回数
	int TotalStarts() const { return m_totalStarts; }
	float Age() const { return m_age; }
	uint32_t Seed() const { return m_seed; }
	const char* LastSound() const { return m_lastSound; }
	bool LastSoundPlayed() const { return m_lastSoundPlayed; }
	bool SoundStopped() const { return m_soundStopped; }
	bool EffectAlive() const { return m_effect != nullptr; }
	static double FirstDrawMs();						// 最初の Draw3D(シェーダーと画像の読み込みを含む)にかかった CPU 時間[ms](未測定は-1)
	static double SecondDrawMs();						// 2回目の Draw3D の CPU 時間[ms](比べる用)

private:
	int ChooseKind();
	void Start(int kind);

	std::unique_ptr<IEffect> m_effect;
	Phase m_phase = Phase::Idle;
	int m_target = -1;
	int m_pendingKind = -1;
	int m_kind = -1;
	int m_lastRandomKind = -1;
	int m_loops = 0;
	int m_totalStarts = 0;
	float m_rest = 0.0f;
	float m_age = 0.0f;
	double m_clock = 0.0;
	double m_lastStart[16];
	bool m_soundStopped = true;
	uint32_t m_seed = 0;
	const char* m_lastSound = "";
	bool m_lastSoundPlayed = false;
	std::mt19937 m_rng;
};
