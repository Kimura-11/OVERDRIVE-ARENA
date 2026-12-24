#pragma once
//==============================================================================
// GoalEffect.h
//
//   ゴール演出の「差し込み口」だけを提供するシステムです。実際の演出内容
//   (スローモーション、カメラカット、パーティクル、リプレイ映像など)はまだ
//   何も実装されていませんが、ArenaSceneはゴール成立からキックオフ開始までの間、
//   毎フレームここに登録された演出関数を呼び出す枠組みだけを既に持っています。
//
//   使い方(将来、実際の演出を実装する側):
//     GoalEffect::GetInstance().SetEffect([](float elapsedSeconds) {
//         // ここで実際の演出(カメラ操作・パーティクル再生・UI表示など)を行う。
//         // まだ演出を続けたいならtrue、終わったらfalseを返す。
//         return elapsedSeconds < 3.0f;
//     });
//   これを(例えばArenaScene::init()やゲーム起動時の初期化処理から)一度呼ぶだけで、
//   ArenaScene側のコードは一切変更せずに実際の演出が組み込まれる。
//
//   未設定(デフォルト)の間は、m_minDurationSeconds秒だけ何も起きずに待つだけの
//   「無演出」として振る舞う——つまりゴール後に一瞬の間を置いてからキックオフに
//   進む、演出があることを前提にした試合ループのタイミングだけが先に成立している状態。
//==============================================================================
#include <functional>
#include <utility>

class GoalEffect {
public:
	// 演出の呼び出しシグネチャ: ゴール成立からの経過秒数を渡す。
	// まだ演出を継続したい場合はtrue、終了した場合はfalseを返す。
	using EffectFunction = std::function<bool(float elapsedSeconds)>;

	static GoalEffect& GetInstance() {
		static GoalEffect instance;
		return instance;
	}

	GoalEffect(const GoalEffect&) = delete;
	GoalEffect& operator=(const GoalEffect&) = delete;

	// 実際の演出処理を差し込む。nullptrを渡すと「無演出」(m_minDurationSecondsだけ
	// 待つだけ)の状態に戻る。
	void SetEffect(EffectFunction fn) { m_effect = std::move(fn); }

	bool HasEffect() const { return static_cast<bool>(m_effect); }

	// ArenaScene::update()から、ゴール成立後は毎フレーム呼ばれる。戻り値がtrueの間は
	// 演出継続中(=キックオフを開始しない)、falseになった時点で演出終了とみなす。
	bool Update(float elapsedSeconds) const {
		if (m_effect) {
			return m_effect(elapsedSeconds);
		}
		return elapsedSeconds < m_minDurationSeconds;
	}

	// 演出が未設定の間、ゴール後にキックオフへ進むまでの待機時間(秒)。実際の演出が
	// 組み込まれた後は使われなくなる(演出関数自身の終了条件が優先される)。
	float m_minDurationSeconds = 1.5f;

private:
	GoalEffect() = default;

	EffectFunction m_effect;
};
