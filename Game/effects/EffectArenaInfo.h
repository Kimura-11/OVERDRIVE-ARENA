#pragma once
//==============================================================================
// EffectArenaInfo.h
//
//   演出が読むアリーナの寸法(読み取り専用の値。2026-11-25、ゴール爆発のために足した)。
//   ArenaScene::draw が毎フレーム、EffectSystem::Update の前に Set する(ブーストへ車の状態を渡す EffectFrameState と同じ考え方)。
//   毎フレーム渡し直すので、ImGui でゴールの寸法を変えてアリーナを作り直しても追従し、シーンをまたいで古い値は残らない。
//   演出は Arena のクラスを知らない(この値だけを見る)。既定値は Arena の既定の寸法(検証用コマンドはこの既定値で動く)。
//==============================================================================

struct EffectArenaInfo {
	float goalHalfWidth = 8.93f;		// ゴールの開口部の半幅[m](Arena::GoalHalfWidth)
	float goalHeight = 6.4275f;			// ゴールの開口部の高さ[m](判定と同じ実効の高さ。Arena::GetEffectiveGoalHeight)
	float goalDepth = 8.8f;				// ゴールの奥行き[m](Arena::GoalDepth)
	float goalLineZ = 51.0f;			// ゴールラインの z(±。Arena::FieldDepth の半分)
	float fieldHalfWidth = 41.0f;		// 横の壁の x(±。Arena::FieldWidth の半分)
	float ceilingY = 20.0f;				// 天井の高さ(Arena::FieldHeight)
	float goalCornerRadius = 2.1f;		// ゴールの開口部の上の角の丸み[m](ゴールポストと同じ式)
	float goalPostTubeRadius = 0.18f;	// ゴールポストの管の半径[m]
	float goalPostForwardOffset = -0.18f;	// ゴールポストの中心の、壁面からフィールド側へのずれ[m](負=フィールド側)

	static EffectArenaInfo& Current()
	{
		static EffectArenaInfo info;
		return info;
	}
	static void Set(const EffectArenaInfo& info) { Current() = info; }
};
