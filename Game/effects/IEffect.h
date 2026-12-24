#pragma once
//==============================================================================
// IEffect.h
//
//   演出(エフェクト)1つ分のインターフェース。EffectSystem が実行中の演出を並べて持ち、毎フレーム
//   Update(実時間のdt)と描画を呼ぶ。物理の固定ステップの中では一切呼ばれない。
//
//   このインターフェースは「一度だけ出て終わる型」(時間に沿った手順)用。
//   「条件が続く間ずっと出る型」(BoostEffectなど。毎フレーム状態を受け取る)は別のインターフェース ISustainedEffect で扱う。
//
//   演出は見た目だけ。ゲームの状態(Car・Ball・MatchState)は読み書きしない。
//==============================================================================
#include "../system/CommonTypes.h"

class IEffect {
public:
	virtual ~IEffect() = default;

	// 描画側の実時間dt(EffectSystemが0〜0.1秒に丸めて渡す)。終わったらCancel()か自分で m_finished を立てる。
	virtual void Update(float deltaSeconds) = 0;

	// 3Dの描画(ガラスの後で呼ぶ)と、2Dの描画(HUDと同じImGuiのフレーム内で呼ぶ)。見た目の無い演出は何もしなくてよい。
	virtual void Draw3D(const Vector3& cameraPosition) { (void)cameraPosition; }
	virtual void Draw2D() {}

	// 途中で止める(リセット・キックオフ・シーン終了)。既定は即座に終わる。フェードアウトしたい演出は上書きしてよい。
	virtual void Cancel() { m_finished = true; }

	bool IsFinished() const { return m_finished; }
	// キックオフの開始で止めるか。MatchStart / MatchReset では、この値に関係なく必ず止まる。
	bool CancelsOnKickoff() const { return m_cancelOnKickoff; }
	// 上限に達したとき、優先度の低いものから置き換える。
	int Priority() const { return m_priority; }
	const char* Name() const { return m_name; }

protected:
	const char* m_name = "effect";
	int m_priority = 0;
	bool m_cancelOnKickoff = false;
	bool m_finished = false;
};
