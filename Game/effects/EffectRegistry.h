#pragma once
//==============================================================================
// EffectRegistry.h
//
//   「どの出来事が来たら、どの演出を始めるか」の対応表。
//   演出の定義(EffectDef)は、出来事の種類(trigger)と、演出を作る関数(create)を持つだけの小さな構造体。
//
//   [新しい演出を足すとき]
//     1. effects/defs/ に、演出のクラスと EffectDef を返す関数を書く(新しいファイル)。
//     2. effects/EffectRegistry.cpp の RegisterAllEffects() に、その定義のヘッダーを include し、
//        registry.Add(...) を1行足す。
//     「条件が続く間ずっと出る型」(ISustainedEffect。ブーストの煙・火花など)は、registry.AddSustained(...) で同じように1行足す。
//     システム本体(EffectSystem)は変えない。登録の順番はそのファイルの上から下の並び順そのもの
//     (静的初期化による自動登録は使わない。順番が実行環境で変わらず、一覧がそのファイルだけで追える)。
//==============================================================================
#include <memory>
#include <vector>
#include "IEffect.h"
#include "ISustainedEffect.h"
#include "../gameplay/GameEvents.h"

struct EffectDef {
	const char* name = "";
	GameEvents::Type trigger = GameEvents::Type::Count;
	// 出来事から演出を1つ作る。作らない(条件に合わない)ときは nullptr を返してよい。
	std::unique_ptr<IEffect>(*create)(const GameEvents::Event& e) = nullptr;
	// 演出どうしで共有するGPUリソース(テクスチャ・描画部品など)を持つ演出が、それを解放する関数(任意)。
	// EffectSystem::Release()(シーン終了。デバイスが生きている間)が呼ぶ。共有リソースは各演出が最初の描画で
	// 作り直すので、何度呼ばれてもよい作りにすること。同じ解放関数を持つ定義が複数あっても、呼ぶのは定義ごと。
	void (*release)() = nullptr;
};

// 「条件が続く間ずっと出る型」(ISustainedEffect)の定義。出来事では始まらず、EffectSystem が作ったときに1つ作られ、シーン終了まで持たれる。
struct SustainedEffectDef {
	const char* name = "";
	std::unique_ptr<ISustainedEffect>(*create)() = nullptr;
};

class EffectRegistry {
public:
	void Add(const EffectDef& def) { m_defs.push_back(def); }
	const std::vector<EffectDef>& Defs() const { return m_defs; }
	void AddSustained(const SustainedEffectDef& def) { m_sustainedDefs.push_back(def); }
	const std::vector<SustainedEffectDef>& SustainedDefs() const { return m_sustainedDefs; }

private:
	std::vector<EffectDef> m_defs;
	std::vector<SustainedEffectDef> m_sustainedDefs;
};

// 全ての演出定義を登録する(effects/EffectRegistry.cpp。演出を足すときに編集するファイル)。
void RegisterAllEffects(EffectRegistry& registry);
