#pragma once
//==============================================================================
// BallGoalLine.h(2026-12-07)
//
//   ボールが半分だけゴールに入っているとき、ゴールラインの面を越えてゴールの中に入った部分を灰色で描き、
//   境目(ゴールラインの面で切ったまっすぐな線)に細い白い線を描く(見た目だけ。ゴールの判定・物理・ボールの挙動には触れない)。
//   本家の録画(docs/reference/goal_line/。git 管理外)を参考にした。
//
//   仕組み:
//     - 面の位置は、ゴールの判定(ArenaScene::CheckGoalAndRespawn)と同じ式 Arena::FieldDepth * 0.5f を、
//       ArenaScene::draw がボールを描く前に毎フレーム SetPlane で渡す(開口部の半幅・実際の高さも同じ Arena の値)。
//     - Ball::Draw が Evaluate で「ボールの表面がゴールラインの面に触れているか」を CPU で調べる。触れていないときは、
//       BallModel は今の vertexLighting をそのまま使う(今の見た目と画素単位で同じ)。触れているときだけ、
//       ボール専用のシェーダー(shader/ballGoalLineVS.hlsl・ballGoalLinePS.hlsl)で描く。PS は画素のワールド座標の z と面を比べる。
//     - 触れているかの条件: 中心の |x| < 開口部の半幅 + 半径、中心の y < 開口部の高さ + 半径、
//       中心の |z| + 半径 > 面の z − 線の太さの半分(ボールが面を越えられるのは開口部の中だけなので、開口部の前後だけで働く)。
//     - ブルームは使わない。予備の球(SphereDrawer。UseBallModel オフ)は対象外。
//
//   調整値は静的な BallGoalLineParams(ヘッドレスでも保存・読み込みできるように描画と分けてある)。
//   保存は Ball グループ(settings/Ball.ini)のツリー「GoalLineSplit」(Ball::DrawTuningUI)。ラベル(=保存キー)は英語。後から変えないこと。
//==============================================================================
#include "../system/commontypes.h"

struct BallGoalLineParams {
	bool enabled = true;
	// 灰色: 色の明るさ(輝度)lum を、灰色 = GreyLevel + (lum − 0.5) × GreyContrast に置き換え、GreyAmount の割合で混ぜる。
	//   このゲームのボールはもともと白と黒なので、彩度を落とすだけでは変わらない。白を暗く・黒を明るくして中間の灰色へ寄せる
	//   (白 約0.85 → 約0.52、黒 約0.06 → 約0.20。模様の明暗は残る)。値は本家の録画からの推測+見分けやすさで決めた初期値。
	float greyAmount = 1.0f;
	float greyLevel = 0.38f;
	float greyContrast = 0.40f;
	// 境目の線: 面からの距離が太さの半分以内を LineColor で塗る。画面で LineMinPixels より細くなる距離では太さを保ち、そのぶん薄くする。
	float lineWidth = 0.012f;		// 線の太さ[m](全幅)
	float lineOpacity = 0.95f;
	float lineMinPixels = 1.5f;		// 線の画面での最小の太さ[px]
	float lineColor[3] = { 1.0f, 1.0f, 1.0f };

	static BallGoalLineParams& Get();
};

class BallGoalLine {
public:
	// ゴールラインの面と開口部(ArenaScene::MakeBallGoalPlane が Arena の値から作る)。
	struct Plane {
		bool valid = false;
		float lineZ = 51.0f;		// ゴールラインの面の z(±。Arena::FieldDepth * 0.5f。判定と同じ式)
		float halfWidth = 8.93f;	// 開口部の半幅(Arena::GoalHalfWidth)
		float topY = 6.4275f;		// 開口部の実際の高さ(Arena::GetEffectiveGoalHeight)
	};

	// 1回の描画で使う値(Evaluate の結果)。
	struct Gate {
		bool active = false;		// 新しいシェーダーで描くか(ボールの表面が面に触れている)
		float side = 1.0f;			// 灰色にする側: +1 = 面より z が大きい側(+Z のゴール)、-1 = z が小さい側(-Z のゴール)
		float planeZ = 51.0f;		// 面の z(符号つき。シェーダーへ渡す値)
		float fraction = 0.0f;		// ボールの直径のうち、面を越えた割合(0〜1。1 = 全部越えた = ゴールの判定が成り立つ位置)
		float lineHalfWidth = 0.006f;
	};

	// ArenaScene::draw がボールを描く前に毎フレーム渡す。
	static void SetPlane(const Plane& plane);
	static const Plane& CurrentPlane();

	// center・radius はボールの描画の位置と半径(リプレイ中は記録の値)。fault はテストが FAIL を出せることの確認用。
	//   1=plane(面の位置を半径ぶんゴールの奥へずらす) 2=side(灰色にする側を逆にする) 3=nodraw(Evaluate は変えない。Ball::Draw が新しいシェーダーを使わない)
	static Gate Evaluate(const Vector3& center, float radius, const Plane& plane, const BallGoalLineParams& p, int fault = 0);

	// 検証用の一時の上書き(保存しない)。灰色の部分を1色で塗る(撮影で画素を数える)、線の色、fault。
	struct DebugOverrides {
		bool greyColorOverride = false;
		float greyColor[3] = { 1.0f, 0.0f, 1.0f };
		bool lineColorOverride = false;
		float lineColor[3] = { 0.0f, 1.0f, 0.0f };
		int fault = 0;
	};
	static DebugOverrides& Debug();

	struct Stats {
		int evaluations = 0;		// Ball::Draw が Evaluate を呼んだ回数
		int activeFrames = 0;		// そのうち触れていた回数
		int splitDraws = 0;			// 新しいシェーダーで実際に描いた回数
		int fallbackDraws = 0;		// 触れていたが、シェーダーが無い(または nodraw)ので今の描き方で描いた回数
		int gpuCreated = 0;
		bool shaderFailed = false;
		bool lastActive = false;
		float lastFraction = 0.0f;
		float lastSide = 0.0f;
		float lastPlaneZ = 0.0f;
	};
	static Stats& MutableStats();

	static const char* FaultName(int fault);
};
