#pragma once
//==============================================================================
// BoostMeterHud.h
//
//   ブーストメーター(画面右下)。円形の刻みの輪が残量に合わせて縮み、中央に0〜100の数字を出す。
//   見た目だけ(ブーストの量・消費・回復・入力・物理には触れない)。値は HudSnapshot で受け取り、Hud2D で描く。
//
//   [見た目]  タイトルロゴ(OVERDRIVE ARENA)に合わせた青(#0B8CEB)→オレンジ(#FF7A1A)。
//     輪   : 時計回りに青→白→オレンジの色。残量が減ると、輪の終わり側から縮む。刻みの途中も割合どおりに縮む(滑らか)。
//     数字 : Russo One、斜体、白→薄い青の上下グラデーション、青の縁取り。
//     台座 : 輪の下の、下向きの山形(暗い色+青→白→オレンジの細い線)。
//     ブースト中 : 輪が光り(重ね描きの疑似グロウ)、輪の外へ放射状に流線が流れる。
//     満タンになった瞬間 : 輪が一瞬白く光り、少し膨らむ(残量が減った状態から満タンに戻った立ち上がりだけ)。
//     残量が少ない時 : 輪と数字がオレンジ寄りになり、さらに少ないと脈打つ。0は暗く落とす。
//     無限ブースト時 : 数字は100のまま、台座の下に小さく「INF」(ShowInfTag)。
//   [動き]  表示する値は、実際の残量へ指数的に追従する(輪と数字は同じ値から作るので、跳ばない)。
//==============================================================================
#include <cstdint>
#include <vector>
#include "../../system/CommonTypes.h"
#include "../IHudElement.h"

class BoostMeterHud : public IHudElement {
public:
	BoostMeterHud();

	const char* Name() const override { return "boost_meter"; }
	void Update(float deltaSeconds, const HudSnapshot& snapshot) override;
	void Draw() override;
	void DrawTuningUI() override;
	// 入場時のリセット: 表示値・光・満タンの閃光・流線を捨てる。次の Update で、表示値は実際の残量から始まる(新規起動と同じ)。調整値(m_p)は変えない。
	void Reset() override;

	// 検証用(GET_STATEのhud_*)。直近のUpdateの結果。HudSystemが作られていなければvalid=false。
	struct State {
		bool valid = false;
		float target = 0.0f;	// 実際の残量[%](無限ブーストは100)
		float shown = 0.0f;		// 表示している値[%]
		float glow = 0.0f;		// ブースト中の光の強さ(0〜1)
		float flash = 0.0f;		// 満タンの瞬間の光(1→0。出ていなければ0)
		float lowMix = 0.0f;	// オレンジ寄りの度合い(0〜1)
		int lines = 0;			// 飛んでいる流線の数
		bool unlimited = false;
	};
	static State PeekState();

private:
	struct Params {
		bool enabled = true;
		bool showInfTag = true;		// 無限ブースト時に「INF」を出す
		float centerX = 1740.0f;	// 輪の中心[仮想px]
		float centerY = 880.0f;
		float scale = 1.0f;			// 全体の大きさの倍率
		int segments = 30;			// 刻みの数
		float gapDegrees = 3.0f;	// 刻みの間の隙間[度]
		float thickness = 20.0f;	// 輪の太さ[仮想px]
		float smoothRate = 12.0f;	// 表示値が追従する速さ[1/s](時定数=1/この値)
		float lowStart = 40.0f;		// オレンジ寄りになり始める残量[%](その半分で完全にオレンジ)
		float numberSize = 76.0f;	// 数字の大きさ[仮想px]
		float backdropAlpha = 0.60f;	// 中央の暗い円の濃さ
		float glowStrength = 1.0f;	// ブースト中の光の強さ(0で光なし)
		bool speedLines = true;		// 流線を出す
		float speedLineRate = 60.0f;	// 流線の発生量[本/秒](ブースト中)
		float speedLineLength = 80.0f;	// 流線の長さ[仮想px]
		bool fullFlash = true;		// 満タンになった瞬間の光
		bool pedestal = true;		// 台座(下向きの山形)
	};

	struct Line {
		float angleDeg = 0.0f;	// 輪の中心から見た向き(真上=-90、時計回り)
		float dist = 0.0f;		// 先端(外側)の中心からの距離[仮想px]
		float speed = 0.0f;		// 外向きの速さ[仮想px/s]
		float length = 0.0f;
		float width = 0.0f;
		float age = 0.0f;
		float life = 0.0f;
	};

	// 輪の位置(0〜1。時計回り)の色。青→白→オレンジ。
	static Color RingColor(float t);

	Params m_p;
	bool m_initialized = false;
	float m_time = 0.0f;
	float m_target = 0.0f;
	float m_prevTarget = 0.0f;
	float m_shown = 0.0f;
	float m_glow = 0.0f;
	float m_flashAge = -1.0f;	// 満タンの瞬間からの経過[秒]。負なら出ていない
	float m_lowMix = 0.0f;
	float m_warn = 0.0f;		// 脈打つ度合い(残量がごく少ない時に0〜1)
	bool m_unlimited = false;
	float m_spawnAcc = 0.0f;
	uint32_t m_rng = 0x2F6B1D3Au;
	std::vector<Line> m_lines;

	float Rand01();
	float RandRange(float a, float b) { return a + (b - a) * Rand01(); }
};
