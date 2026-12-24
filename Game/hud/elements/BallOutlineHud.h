#pragma once
//==============================================================================
// BallOutlineHud.h  -- ボールの輪郭(2026-12-02)
//
//   ボールの中心が手前の物に隠れているとき、ボールの位置に白い円の輪郭を出す(太さは一定。中心の模様は無い。2026-12-02 に実機で「輪郭だけ」に決めた)。
//   どこに・どの大きさで・出すかは hud/BallOutlineText(純粋関数)が決め、ここはフェードの状態を持って描くだけ(Hud2D の窓口だけ)。
//   [描画先] Hud2D の背景レイヤー。HudRegistry で名札より前に登録するので、名札・スコアボード・リプレイの暗転などの下になる。
//   ポーズ中は dt=0 なのでフェードも止まる(止まった輪郭が暗転の下に透ける)。ヘッドレスは更新も描画もされない。
//==============================================================================
#include "../IHudElement.h"
#include "../BallOutlineText.h"

class BallOutlineHud : public IHudElement {
public:
	const char* Name() const override { return "ball_outline"; }
	void Update(float deltaSeconds, const HudSnapshot& snapshot) override;
	void Draw() override;
	void DrawTuningUI() override;
	void Reset() override;

	// 検証用(RPC GET_BALL_OUTLINE)。最後の Update の結果と数。
	struct Runtime {
		bool exists = false;
		BallOutlineText::Content content;
		float alpha = 0.0f;
		long long updates = 0;
		long long draws = 0;			// 実際に描いた回数(alpha>0 で Draw した)
		long long showStarts = 0;		// wantShow が偽→真に変わった回数
		long long hideStarts = 0;		// wantShow が真→偽に変わった回数
		bool lastWant = false;
	};
	static const Runtime& GetRuntime();
	static void ResetCounters();

private:
	float m_alpha = 0.0f;
	BallOutlineText::Content m_content;
};
