#pragma once
//==============================================================================
// BallOutlineText.h  -- ボールの輪郭の表示(2026-12-02)を決める純粋関数と調整値
//
//   ボールの中心が手前の物(車・ゴールの枠の帯・床など、奥行きを書く物)に隠れているとき、ボールの位置に白い円の輪郭を出す(太さは一定。中心の模様は無い)。
//   隠れているかは GPU のオクルージョンクエリ(system/BallOcclusion)の結果=HudSnapshot の outlineOcclusion* で決める。
//   ここは GPU・ゲームの状態に依存しない(HUD の要素・RPC・自己検査が同じ関数を使う)。描くのは hud/elements/BallOutlineHud。
//   文字列リテラルは英数字だけ(保存キーも ASCII)なので、vcxproj の文字コードの個別設定は要らない。
//==============================================================================
#include "IHudElement.h"
#include <string>

namespace BallOutlineText {

	// 保存する調整値(Hud グループのツリー BallOutline。キーは「BallOutline/ラベル」。ラベルは変えないこと)。
	struct Params {
		bool enabled = true;
		float color[3] = { 1.0f, 1.0f, 1.0f };	// 輪郭と模様の色
		float opacity = 0.9f;					// 濃さ(フェードの値に掛ける)
		float thickness = 3.0f;					// 線の太さ[仮想px]
		float minRadius = 14.0f;				// 円の半径の下限[仮想px](遠いボールでも見える大きさ)
		float fadeIn = 0.08f;					// 出るまでの時間[秒]
		float fadeOut = 0.12f;					// 消えるまでの時間[秒]
		float hiddenRatio = 0.5f;				// 判定の円盤のサンプルのうち、隠れている割合がこれ以上なら出す
	};
	Params& GetParams();
	void DrawTuningUI();	// Tune:: の部品だけ(Hud グループの保存・読み込みと、ウインドウ「ボールの輪郭」の両方から呼ぶ)

	// 判定の円盤の半径(ボールの半径に対する割合。保存しない定数。2026-12-02 に実機で確かめて 0.35 に決めた)。
	// 小さいほど細い物(ゴールの枠の帯など)の陰でも出やすく、大きいほど中心のまわりが広く隠れたときだけ出る。
	constexpr float kOcclusionRangeRatio = 0.35f;

	// テスト用の一時の上書き(保存しない。RPC SET_BALL_OUTLINE)。
	struct DebugOverrides {
		bool colorOverride = false;
		float color[3] = { 1.0f, 0.0f, 1.0f };
		bool noDraw = false;	// 出したことにして描かない(撮影のテストが FAIL を出せることの確認用)
	};
	DebugOverrides& Debug();

	enum class Reason { Disabled, NoCamera, NoBall, Behind, OffScreen, Unknown, Visible, Hidden };
	const char* ReasonName(Reason r);

	struct Layout {
		Vector2 (*ndcToVirtual)(const Vector2& ndc) = nullptr;	// 正規化した画面の座標 → 仮想座標
	};

	struct Content {
		Reason reason = Reason::Disabled;
		bool onScreen = false;			// ボールの中心がカメラの前で画面の中(位置と大きさが求まった)
		bool wantShow = false;			// 出す(隠れている)
		float hiddenFraction = 0.0f;	// 隠れている割合(結果がある時だけ意味がある)
		Vector2 center = Vector2::Zero;	// 円の中心[仮想px]
		float projectedRadius = 0.0f;	// 画面に写したボールの半径[仮想px]
		float radius = 0.0f;			// 描く半径[仮想px](下限つき)
	};

	Content Build(const HudSnapshot& s, const Layout& layout, const Params& p);
	// フェードの1歩(出す=fadeIn 秒で0→1、出さない=fadeOut 秒で1→0。時間が0以下なら即座に。dt=0(ポーズ中)は変えない)。
	float StepFade(float alpha, bool want, float dt, float fadeIn, float fadeOut);

	// 自己検査(RPC BALL_OUTLINE_SELFTEST)。"ok=N fail=M ..." と失敗した項目の名前を返す。
	std::string SelfTest();

} // namespace BallOutlineText
