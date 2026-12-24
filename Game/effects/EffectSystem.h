#pragma once
//==============================================================================
// EffectSystem.h
//
//   演出システムの本体。ゲーム側が積んだ出来事(gameplay/GameEvents)を描画側で取り出し、
//   対応表(EffectRegistry)に従って演出(IEffect)を始め、更新し、終わったら捨てる。
//   見た目だけで、ゲームの状態は読み書きしない。更新は描画側の実時間dt(ArenaScene::draw)で行い、
//   物理の固定ステップの中では動かない。ヘッドレスでは draw が呼ばれないので、何も作られない。
//
//   [取り消し]
//     MatchStart / MatchReset : 実行中の演出を全て止める。
//     KickoffStart            : CancelsOnKickoff() が true の演出だけ止める。
//     Release()               : シーン終了(dispose)。全て止める。
//   [上限]
//     同時に kMaxEffects 個まで。超えるときは、優先度が新しいものより低い一番古いものを止めて置き換える。
//     置き換えられるものが無ければ、新しい方を始めない(rejected を数える)。
//
//   [条件が続く間ずっと出る型(ISustainedEffect。ブーストの煙・火花・超音速の筋)]
//     出来事では始まらず、システムを作ったときに登録された分を1つずつ作って持つ。上の取り消し・上限・統計(Stats)には含めない
//     (MatchStart / MatchReset / KickoffStart でも止まらない)。ArenaScene::draw が、毎フレーム次の順に呼ぶ:
//       ActivateSustained(名前, 前提条件) → 使えるかを決める(使えない間は粒子を消す)
//       UpdateSustained(dt, 車の状態)     → 使える演出だけ進める
//       DrawSustained(層, カメラ位置)     → ガラスの前・後の2回(その層の演出だけ描く)
//     Release() が、それらのGPUリソースも解放する。
//==============================================================================
#include <memory>
#include <vector>
#include "IEffect.h"
#include "EffectRegistry.h"
#include "ISustainedEffect.h"

class EffectSystem {
public:
	static constexpr int kMaxEffects = 32;

	// 初回呼び出しで作る(描画側からだけ呼ぶ。ヘッドレスでは作られない)。
	static EffectSystem& Get();

	struct Stats {
		bool created = false;
		uint32_t eventsHandled = 0;	// 取り出して処理した出来事の数
		uint32_t spawned = 0;		// 始めた演出の数
		uint32_t finished = 0;		// 自分で終わった数
		uint32_t cancelled = 0;		// 取り消し・置き換えで止めた数
		uint32_t rejected = 0;		// 上限で始められなかった数
		int active = 0;				// 今実行中の数
		int peakActive = 0;
	};
	// システムを作らずに統計だけ読む(GET_STATE用。作られていなければ created=false で全て0)。
	static Stats PeekStats();

	// 出来事を取り出して処理し、全演出をdtだけ進める(dtは0〜0.1秒に丸める)。毎フレーム1回、描画側から呼ぶ。
	void Update(float deltaSeconds);

	// 描画。Draw3DはArenaScene::drawの最後(ガラスの後)、Draw2DはHUDと同じImGuiのフレーム内(RedistHUDFunction)から呼ぶ。
	void Draw3D(const Vector3& cameraPosition);
	void Draw2D();

	// ---- 条件が続く間ずっと出る型 ----
	// 名前で探す(無ければnullptr)。
	ISustainedEffect* FindSustained(const char* name);
	// その演出を今フレーム使うかを決めて返す: 有効(IsEnabled)で、prerequisite()が真(nullptrなら常に真)で、素材が読める(EnsureReady)こと。
	// この順に短絡評価する(有効でなければ prerequisite も EnsureReady も呼ばない)。使えないと決めた演出の粒子は、次の UpdateSustained で消す。
	bool ActivateSustained(const char* name, bool (*prerequisite)());
	// 使えると決めた演出だけ Update する(dtは丸めずに渡す)。使えない演出は Clear する。
	void UpdateSustained(float deltaSeconds, const EffectFrameState& frame);
	// 使えると決めた演出のうち、Layer() が layer のものだけ 3D 描画する。
	void DrawSustained(EffectDrawLayer layer, const Vector3& cameraPosition);

	// 登録名(EffectDef::name。例 "goal_burst")の演出を1つ、渡した出来事の値で直接始める(2026-11-23、⑧のリプレイ用)。
	// GameEvents には積まないので、出来事のカウンター・読み手・ほかの演出・サウンドには何も起きない(取り消しの処理も走らない)。
	// 演出システム自身の統計(Stats::spawned など)は、出来事で始めたときと同じく数える。見つからない・作らなかったときは偽。
	bool SpawnByName(const char* defName, const GameEvents::Event& e);

	// 全て止める(シーン終了・リセット)。出来事で始まる型だけが対象で、条件が続く型は止めない。
	void CancelAll();
	// 全て止めて、登録も含めて破棄する(次の Get() で作り直す)。シーン終了時に呼ぶ。
	static void Release();
	// シーン(アリーナ)に入るときに、前回の状態を捨てる(ArenaScene::ResetPersistentState から呼ぶ)。出来事で始まる型を全て止め、条件が続く型の粒子と車ごとの状態を消す。
	// GPUリソースと共有の乱数(固定シード)は残す。システムが作られていなければ(ヘッドレス・最初の入場)何もしない。
	static void ResetForNewScene();

private:
	EffectSystem();
	EffectSystem(const EffectSystem&) = delete;
	EffectSystem& operator=(const EffectSystem&) = delete;

	void HandleEvent(const GameEvents::Event& e);
	void Spawn(const EffectDef& def, const GameEvents::Event& e);
	void CancelWhere(bool onlyKickoffCancellable);

	struct SustainedEntry {
		std::unique_ptr<ISustainedEffect> effect;
		bool active = false;	// 直近の ActivateSustained の結果
	};

	EffectRegistry m_registry;
	std::vector<std::unique_ptr<IEffect>> m_effects;	// 始めた順(古い順)
	std::vector<SustainedEntry> m_sustained;
	Stats m_stats;
};
