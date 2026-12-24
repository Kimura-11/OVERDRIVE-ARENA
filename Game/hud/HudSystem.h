#pragma once
//==============================================================================
// HudSystem.h
//
//   HUDの本体。登録された要素(IHudElement)を並べて持ち、毎フレーム更新・描画する。
//   見た目だけで、ゲームの状態は読み書きしない(必要な値は HudSnapshot で受け取る)。
//   更新は描画側の実時間dt(ArenaScene::draw)で行い、物理の固定ステップの中では動かない。
//   ヘッドレスでは draw が呼ばれないので更新も描画もされない(要素は作られるので、調整項目の保存・読み込みは動く)。
//
//   要素の登録は hud/HudRegistry.cpp の RegisterAllHudElements に1行ずつ並べる(EffectRegistryと同じ方針)。
//==============================================================================
#include <functional>
#include <memory>
#include <vector>
#include "IHudElement.h"

class HudSystem {
public:
	// 初回呼び出しで作る(要素の登録もここで行う)。GPUリソースは持たないので、ヘッドレスでも作ってよい。
	static HudSystem& Get();
	static bool Exists();
	// 破棄する(次の Get() で作り直す)。シーン終了時に呼ぶ。
	static void Release();
	// シーン(アリーナ)に入るときに、全要素の前回の見た目の状態を捨てる(ArenaScene::ResetPersistentState から呼ぶ)。調整値は変えない。無ければ何もしない。
	static void ResetForNewScene();

	// 要素ごとの登録時の指定(省略すると、常に表示・対象の変更でもリセットしない=従来どおり)。
	struct Options {
		// 偽を返すフレームは Draw しない(Update は毎フレーム呼ぶので、表示値は隠している間も追従する)。空=常に表示。
		std::function<bool(const HudSnapshot&)> visible;
		// 真なら、HudSnapshot::spectateTargetSerial が変わったフレームに、その要素の Update の前に Reset() を呼ぶ
		// (観戦で追う対象・状態が変わったとき、前の対象の表示値からなめらかに動かず、新しい値から始める)。観戦でないときは serial が変わらないので何も起きない。
		bool resetOnTargetChange = false;
	};

	// 要素を足す(RegisterAllHudElementsから呼ぶ)。描画は足した順(奥から手前)。
	void Add(std::unique_ptr<IHudElement> element, Options options = Options());

	// 全要素を更新する(dtは0〜0.1秒に丸める)。毎フレーム1回、描画側から呼ぶ。
	void Update(float deltaSeconds, const HudSnapshot& snapshot);
	// 全要素を描く。ImGuiのフレームの中(DebugUI::RedistHUDFunction)から呼ぶ。
	void Draw();
	// 全要素の調整項目(Tune::の部品。Hudグループの保存・読み込みもこれを使う)。
	void DrawTuningUI();

private:
	HudSystem();
	HudSystem(const HudSystem&) = delete;
	HudSystem& operator=(const HudSystem&) = delete;

	struct Entry {
		std::unique_ptr<IHudElement> element;
		Options options;
		bool visible = true;	// 直近の Update で決めた表示可否
	};
	std::vector<Entry> m_elements;
	bool m_haveSerial = false;
	unsigned m_lastSerial = 0;
};

// ここに要素を1行ずつ並べる(hud/HudRegistry.cpp)。
void RegisterAllHudElements(HudSystem& system);
