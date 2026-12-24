#pragma once
//==============================================================================
// BoostEffect.h
//
//   ブースト中の車の排気口から出る煙・火花と、超音速の間だけ出る光の筋(航跡)の、見た目だけのエフェクト。
//   「条件が続く間ずっと出る型」(effects/ISustainedEffect)の演出で、EffectSystem が作って持つ。
//   物理・入力・ブースト量・カメラ・ボール・アリーナには一切触れない。Carはこのクラスを知らない
//   (ArenaScene::drawが、Carの状態(ブースト中か・位置・回転・速度)をEffectFrameStateにして渡す)。
//   (以前は gameplay/BoostEffect として単独のシングルトンだった。見た目・動き・調整値・乱数の並びは移す前と同じ。)
//
//   [使い方(ArenaScene::draw)]
//     EffectSystem::ActivateSustained("boost", ...) → UpdateSustained(dt, 車の状態) → 描画層に応じて DrawSustained(層, カメラ位置)。
//     生成・更新は描画側(実時間のdt)で行うので、ヘッドレス(描画しない)では何も作られない。
//
//   [構成]
//     粒子と発生器は車(スロット)ごとに持つ。想定は最大kMaxCars=4台(今はプレイヤー+ボットの2台)。
//     粒子は4種類のプール(煙A/煙B/火花/超音速の筋)で、描画は system/ParticleRenderer が1バッチずつ行う。
//     煙は通常ブレンド(奥から手前へ並べ替え)、火花と筋は加算ブレンド。
//     [超音速の筋] ブーストの有無に関係なく、車の3Dの速さだけで出す。判定は開始(Carの超音速のしきい値)とOFF(開始-ヒステリシス)の
//     2段(維持時間なし)で、判定へ向けて動く強さ(0〜1、滑らかなランプ)を発生量・濃さに掛けるので、入り切りで急に出たり消えたりしない。
//     筋は発生した世界座標に残り、速度の向きに沿った細長い板(ParticleRenderer の筋の板)で描く。素材は trace_01(形はアルファだけ使う)。
//     乱数はこのクラス専用(固定シードのmt19937。全インスタンスで共有し、シーンをまたいでもリセットしない)。ゲームの乱数(RandomEngine)は使わない。
//
//   調整値は BoostEffectParams(静的に1つ。保存グループ「Effect」=settings/Effect.ini)。
//==============================================================================
#include <array>
#include <random>
#include <vector>
#include <wrl/client.h>
#include <d3d11.h>
#include "../../system/CommonTypes.h"
#include "../../system/ParticleRenderer.h"
#include "../EffectRegistry.h"
#include "../ISustainedEffect.h"
#include "BoostEffectParams.h"

namespace FxSim { class Hash; }

class BoostEffect final : public ISustainedEffect {
public:
	static constexpr int kMaxCars = 6;
	static_assert(kMaxCars == EffectFrameState::kMaxCars, "EffectFrameState must hold the same number of cars");

	using CarState = EffectCarState;

	struct Stats {
		bool ready = false;
		int particles = 0;			// 生きている粒子の合計
		float cpuMs = 0.0f;			// Update+Drawの平滑化したCPU時間(計測ON時のみ。OFFなら0)
		float gpuMs = 0.0f;			// 粒子描画の平滑化したGPU時間(計測ON時のみ。OFFなら0)
		bool ssGate[kMaxCars] = {};		// 超音速の判定(ヒステリシスつき。検証用)。ヘッドレスでは常にfalse
		float ssEnv[kMaxCars] = {};		// 筋の強さ(0〜1。検証用)
	};

	BoostEffect();
	~BoostEffect() override;
	BoostEffect(const BoostEffect&) = delete;
	BoostEffect& operator=(const BoostEffect&) = delete;

	// ---- ISustainedEffect ----
	const char* Name() const override { return "boost"; }
	bool IsEnabled() const override { return m_p.enabled; }
	// 初回呼び出しでテクスチャ・シェーダー・バッファを作る。作れていればtrue(失敗したら以後falseを返し続ける)。
	bool EnsureReady() override;
	void Update(float deltaSeconds, const EffectFrameState& frame) override;
	EffectDrawLayer Layer() const override { return m_p.drawBeforeGlass ? EffectDrawLayer::BeforeGlass : EffectDrawLayer::AfterGlass; }
	void Draw3D(const Vector3& cameraPosition) override;
	// 粒子を全部消す(無効にした時など)。GPUリソースは残す。
	void Clear() override;
	// GPUリソースと粒子を解放する(シーン終了)。
	void Release() override;

	Stats GetStats() const;
	// 動いている(EffectSystemが持つ)インスタンスの状態。無ければ(ヘッドレス・システム未作成)全て0・false(GET_STATE、調整パネル用)。
	static Stats PeekStats();

private:
	struct Particle {
		Vector3 pos;
		Vector3 vel;
		float age = 0.0f;
		float life = 1.0f;
		float size0 = 0.1f;			// 生成時の直径[m]
		float size1 = 0.1f;			// 消える時の直径[m]
		float rot = 0.0f;
		float rotVel = 0.0f;
		float alpha = 1.0f;			// 最大の不透明度
		float fadeIn = 0.1f;		// 立ち上がり時間[s](出た瞬間の「ぽっ」を避ける)
		float drag = 0.0f;			// 速度の減衰[1/s]
		float gravity = 0.0f;		// 重力加速度(y方向。負で落ちる)
		float bounce = 0.0f;		// 床での跳ね返り率
		Vector3 c0;					// 生成時の色
		Vector3 c1;					// 消える時の色
		Vector3 axis;				// 筋(ストリーク)の長軸(単位ベクトル)。lengthが0なら使わない(=カメラを向く板)
		float length = 0.0f;		// 筋の全長[m]。0=ビルボード(煙・火花)
	};

	struct CarFx {
		bool hasPrev = false;
		Vector3 prevNozzle;
		float smokeAcc = 0.0f;
		float sparkAcc = 0.0f;
		int smokeToggle = 0;		// 煙A/煙Bを交互に出す
		std::vector<Particle> smoke[2];
		std::vector<Particle> spark;
		// 超音速の筋
		bool ssGate = false;			// 判定(開始以上でON、OFF未満でOFF)
		float ssX = 0.0f;				// 判定へ向けて線形に動く値(0〜1)
		float ssEnv = 0.0f;				// 強さ(ssXをsmoothstepにしたもの)
		bool ssHasPrev = false;
		Vector3 ssPrev[2];				// 前フレームの左右の発生位置
		float streakAcc[2] = {};
		std::vector<Particle> streak;
	};

	static constexpr int kSmokeCap = 32;		// 1台・1レイヤーあたりの煙の上限(2レイヤー)
	static constexpr int kSparkCap = 48;		// 1台あたりの火花の上限
	static constexpr int kStreakCap = 32;		// 1台あたりの超音速の筋の上限
	static constexpr int kMaxInstances = kMaxCars * (kSmokeCap * 2 + kSparkCap + kStreakCap);

	float Rand01();
	float RandRange(float a, float b) { return a + (b - a) * Rand01(); }
	void EmitSmoke(CarFx& fx, const Vector3& pos, const Vector3& back, const Vector3& carVel, float age0);
	void EmitSpark(CarFx& fx, const Vector3& pos, const Vector3& back, const Vector3& carVel, float age0);
	void UpdateStreaks(CarFx& fx, const CarState& s, float dt);	// 超音速の判定・強さの更新と、筋の発生
	void EmitStreak(CarFx& fx, const Vector3& pos, const Vector3& dir, float env, float age0);
	void Simulate(std::vector<Particle>& list, float dt);
	// Update本体(GPUリソースの有無に依存しない部分)。FX_SIMもこれを呼ぶ。
	void UpdateCore(float deltaSeconds, const CarState* states, int count);
	// Drawが描くインスタンス列を m_batchScratch に作る(FX_SIMも同じ関数でハッシュを取る)。煙は空ならfalse(Drawは描かずに次へ進む)。
	bool BuildSmokeBatch(int layer, const Vector3& cameraPosition);
	void BuildSparkBatch();
	void BuildStreakBatch();
	void BuildInstance(const Particle& p, float fadePower, Fx::ParticleInstance& out) const;
	int CountParticles() const;
	void PollGpuTimers();

	BoostEffectParams& m_p;
	bool m_loaded = false;
	bool m_failed = false;

	Fx::ParticleRenderer m_renderer;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_texSpark;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_texSmoke[2];
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_texStreak;
	std::array<CarFx, kMaxCars> m_cars;

	// 描画用の一時領域(毎フレーム使い回す)
	struct SortItem { float dist2; Fx::ParticleInstance inst; };
	std::vector<SortItem> m_sortScratch;
	std::vector<Fx::ParticleInstance> m_batchScratch;

	// 計測
	static constexpr int kGpuSlots = 4;
	struct GpuSlot {
		Microsoft::WRL::ComPtr<ID3D11Query> disjoint;
		Microsoft::WRL::ComPtr<ID3D11Query> begin;
		Microsoft::WRL::ComPtr<ID3D11Query> end;
		bool inFlight = false;
	};
	std::array<GpuSlot, kGpuSlots> m_gpuSlots;
	int m_gpuSlotIndex = 0;
	float m_cpuMs = 0.0f;
	float m_gpuMs = 0.0f;
	float m_updateMs = 0.0f;		// このフレームのUpdateの時間(Drawの時間と合算してm_cpuMsへ)
	int m_particleCount = 0;

public:
	// 検証用(FX_SIM。effects/BoostFxSim)。ゲームの経路では使わない。
	// 作った時に、生きている粒子・共有の乱数の状態を退避して、決まった状態(シード20261031・粒子なし)から始め、
	// 壊した時に元へ戻す。GPUのリソースは使わない(m_loadedに関係なく動く)。
	class SimSession {
	public:
		explicit SimSession(BoostEffect& owner);
		~SimSession();
		SimSession(const SimSession&) = delete;
		SimSession& operator=(const SimSession&) = delete;

		void Step(float deltaSeconds, const CarState* states, int count);
		void HashState(FxSim::Hash& h) const;
		void HashBatches(const Vector3& cameraPosition, FxSim::Hash& h);
		Stats GetStats() const;

	private:
		BoostEffect& m_owner;
		std::array<CarFx, kMaxCars> m_savedCars;
		std::mt19937 m_savedRng;
		std::uniform_real_distribution<float> m_savedUniform;
		int m_savedParticleCount = 0;
	};
};

// 登録用の定義(effects/EffectRegistry.cpp の RegisterAllEffects に1行足す)。
const SustainedEffectDef& BoostEffectDef();
