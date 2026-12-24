#pragma once
//==============================================================================
// SupersonicWindEffect.h
//
//   超音速の風の線(2026-11-26)。カメラが見ている車(EffectFrameState::focusSlot)が超音速の間だけ、その車の速度の向きにそろえた
//   白い細い線を3Dの空間に出す(本家の「超音速で画面に出る白い線」)。見た目だけで、ゲームの状態は読み書きしない。
//   「条件が続く間ずっと出る型」(effects/ISustainedEffect)で、EffectSystem が作って持つ。
//
//   [判定] 超音速かどうかは、ブーストのエフェクトの超音速の筋と同じ式(gameplay/SupersonicGate.h)・同じしきい値(EffectCarState)・
//          同じヒステリシス(BoostEffectParams::streakHysteresis を読むだけ)で、この演出が全車分を自分で持つ。BoostEffect には触れない。
//   [出す車] focusSlot の車だけ(-1 なら出さない)。ほかの車が超音速でも出さない。
//   [太さ] 線ごとに、カメラから線の中心までの奥行きで「画面で Width (px)」になる幅を CPU で決める(シェーダーは共有の particleVS のまま)。
//          1px 未満の指定は、幅を 1px に保って濃さを下げる。
//   [範囲と動き] 車の周り(車の前 Ahead Min〜Max、速度の向きの軸から Radius Min〜Max、走る面から 0.05〜Height Max)に出し、線は世界に止める
//          (車が横を通り過ぎる)。走る面の内側とアリーナの箱の中だけ。
//   [抜けるとき] 超音速の筋と同じ強さ(出始め・消え始めの時間は BoostEffectParams の値)を出す量に掛け、今ある線は寿命まで残す。
//   [画像] プログラムで作る細い線の画像(両端が細い)。
//   (範囲・動き・抜け方・画像は、2026-11-26に実機で見比べて決めた。採らなかった形のコードは消した。)
//   [乱数] この演出の各インスタンスが持つ固定シードの乱数(ブーストの共有の乱数は使わない)。
//   調整値は SupersonicWindParams(保存グループ Effect のツリー SupersonicWind)。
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

namespace FxSim { class Hash; }

class SupersonicWindEffect final : public ISustainedEffect {
public:
	static constexpr int kMaxCars = EffectFrameState::kMaxCars;
	static constexpr int kLineCap = 32;			// 同時に生きている本数の絶対の上限(Max Lines の範囲の上限)
	static constexpr float kQuadWidth = 2.2f;	// 板の幅 ÷ 見える線の幅(作った画像。芯の半値幅が板の約0.45)

	// 検証用(WIND_SIM の fault=)。わざと壊して、テストが FAIL を出せることを確かめる。ゲームの経路では常に None。
	// NoDraw は描画だけを飛ばす(線は作る)。実窓のテストが「描けていないと FAIL する」ことを確かめるために RPC SET_WIND fault=nodraw でも立てられる。
	enum class TestFault { None, Threshold, Hysteresis, Focus, NoClear, Width, Exit, Region, Pause, NoSpawn, NoDraw };
	static TestFault& Fault();

	struct Line {
		Vector3 pos;			// 中心(線は世界に止まる)
		Vector3 axis;			// 長い辺の向き(単位ベクトル。出たときの車の速度の向き)
		float length = 1.0f;
		float age = 0.0f;
		float life = 0.2f;
		int ownerSlot = -1;		// 出した車
	};

	struct CameraInfo {
		bool valid = false;
		Vector3 position;
		Vector3 forward;
		float projScaleY = 0.0f;	// 投影の縦の倍率(Projection._22 = 1/tan(縦FOV/2))
		float viewportHeight = 0.0f;
		Matrix4x4 viewProj;			// 画面の位置の診断用
	};
	// 画面の中央の箱(16:9 の画面での一時停止の箱にあたる範囲。画面の幅・高さに対する割合)。診断の「箱の外に出ている本数」に使う。
	static constexpr float kBoxLeft = 0.301f, kBoxRight = 0.699f, kBoxTop = 0.189f, kBoxBottom = 0.810f;

	struct Stats {
		bool exists = false;
		bool ready = false;
		int lines = 0;
		int focusSlot = -1;
		bool focusGate = false;
		float focusEnv = 0.0f;
		uint32_t spawned = 0;
		bool gate[kMaxCars] = {};
		// 診断(直前の Draw3D で数えた値): drawn=描画に渡したインスタンスの数、onScreen=画面の中に一部でも入っている線の数、
		// outsideBox=そのうち画面の中央の箱(kBox*)の外に一部でも出ている線の数。
		int drawn = 0;
		int onScreen = 0;
		int outsideBox = 0;
	};
	// 線の画面の中・中央の箱の外の本数を、カメラの viewProj で数える(Draw3D が呼ぶ。描画には使わない)。
	void CountScreenLines(int& onScreen, int& outsideBox) const;

	SupersonicWindEffect();
	~SupersonicWindEffect() override;
	SupersonicWindEffect(const SupersonicWindEffect&) = delete;
	SupersonicWindEffect& operator=(const SupersonicWindEffect&) = delete;

	// ---- ISustainedEffect ----
	const char* Name() const override { return "supersonic_wind"; }
	bool IsEnabled() const override;
	bool EnsureReady() override;
	void Update(float deltaSeconds, const EffectFrameState& frame) override;
	EffectDrawLayer Layer() const override { return EffectDrawLayer::AfterGlass; }
	void Draw3D(const Vector3& cameraPosition) override;
	void Clear() override;
	void Release() override;

	Stats GetStats() const;
	static Stats PeekStats();	// 動いている(EffectSystem が持つ)インスタンスの状態。無ければ exists=false

	// ---- 検証用(WIND_SIM。effects/WindFxSim)。GPU を使わない部分だけ。ゲームの経路でも Update/Draw3D がこれらを使う ----
	void UpdateCore(float deltaSeconds, const EffectFrameState& frame);
	// 描くインスタンス列を作る(Draw3D と同じ関数)。
	void BuildInstances(std::vector<Fx::ParticleInstance>& out) const;
	const std::vector<Line>& Lines() const { return m_lines; }
	bool Gate(int slot) const { return slot >= 0 && slot < kMaxCars && m_cars[slot].gate; }
	float Env(int slot) const { return (slot >= 0 && slot < kMaxCars) ? m_cars[slot].env : 0.0f; }
	const CameraInfo& Camera() const { return m_camera; }
	uint32_t SpawnedCount() const { return m_spawned; }
	void HashState(FxSim::Hash& h) const;
	// 範囲の点がアリーナの中か(箱で近似。四隅の面取り・カーブは無視)。
	static bool InsideArena(const Vector3& p);
	static constexpr float kRestHeight = 0.293f;	// 車の中心から走る面までの距離[m](静止時の車体中心の高さ)

private:
	struct CarWind {
		bool gate = false;		// 超音速の判定(SupersonicGate)
		float x = 0.0f;			// 判定へ向けて線形に動く値(0〜1)
		float env = 0.0f;		// 強さ(x を smoothstep)
		float acc = 0.0f;		// 出す本数の端数
	};

	float Rand01();
	float RandRange(float a, float b) { return a + (b - a) * Rand01(); }
	void SpawnLine(const EffectCarState& s, float speed);
	void Simulate(float dt);

	std::array<CarWind, kMaxCars> m_cars;
	std::vector<Line> m_lines;
	CameraInfo m_camera;
	int m_focusSlot = -1;
	int m_lastDrawn = 0;		// 診断(Stats::drawn など)
	int m_lastOnScreen = 0;
	int m_lastOutsideBox = 0;
	uint32_t m_spawned = 0;
	std::mt19937 m_rng{ 20261126u };
	std::uniform_real_distribution<float> m_uniform{ 0.0f, 1.0f };

	bool m_loaded = false;
	bool m_failed = false;
	Fx::ParticleRenderer m_renderer;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_texGenerated;
	std::vector<Fx::ParticleInstance> m_batchScratch;
};

// 登録用の定義(effects/EffectRegistry.cpp の RegisterAllEffects に1行足す)。
const SustainedEffectDef& SupersonicWindEffectDef();
