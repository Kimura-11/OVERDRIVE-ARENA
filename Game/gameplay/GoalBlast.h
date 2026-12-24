#pragma once
//==============================================================================
// GoalBlast.h
//
//   ゴールが決まった瞬間の「爆風」: 爆発の中心のまわりの球の範囲にいる車を、中心から車への水平の向き(放射状)+上向きに吹き飛ばす。
//   見た目(effects/defs/GoalBurstEffect)とは別物で、こちらは車の速度を実際に変える(ゲーム側の動き)。
//   本家ロケットリーグの半径・強さ・減り方の数値は確認できていない(未確認)ので、既定値は実機で調整するための仮の値で、
//   すべて調整項目(保存グループ Match。ImGui のウインドウ「ゴールの爆風」)で変えられる。
//   ラベル(=保存キー)は変えないこと。ASCII だけなので文字コードの個別設定は不要。
//   壊れる(デモリッション)処理は無い。
//
//   2026-11-22の見直し(docs/handoff/08 の14.4節。それまでの「入ったゴールと反対の1つの向き」はやめた):
//   ・中心はボールの中心がゴールラインの面(z=±フィールドの奥行きの半分)を通った点(GoalLineCenter。ArenaScene が渡す)。
//     爆発の見た目の位置(ゴールが決まった瞬間のボールの位置)は変えていない。
//   ・範囲は中心からの3Dの距離の球(radius)。重み = 1 -((距離-内側の半径)/(半径-内側の半径))^指数(中心ほど平らに強い)。
//   ・向きは、中心から車への水平の向きに、仰角 upAngleDeg を付けた向き(中心より高い位置の車も同じ仰角)。中心から水平に
//     kRadialBlendDistance 以内の車は、入ったゴールと反対の向きへなめらかに混ぜる(真上の車の向きが決まらないため)。
//     ゴールの中(ゴールラインの奥)の車は、そのまま放射状(奥の壁の向き)に押される。
//   ・地上の車は、速度を足しても Car の地上の扱い(面から離れる速度の除去=1フレームで約46%など)で上向きの速度がすぐ消えて
//     ほとんど浮かない。liftOff が真なら、上向きの速度が十分ある車に Car::NotifyLaunched を呼び、ジャンプ直後と同じ窓(約0.3秒)
//     だけ地上の扱いを止める(呼ぶのは ArenaScene)。
//   ・cancelInward: 足す前に、中心へ向かう水平の速度と下向きの速度を、重み×cancelInward の割合で消す
//     (中心近くの車は元の速度によらず爆風の向きに飛び、範囲の端では足し算と同じになる)。
//==============================================================================
#include "../physics/IPhysicsWorld.h"

namespace GoalBlast {

struct Params {
	bool enabled = true;
	float radius = 30.0f;			// 爆風の球の半径[m](中心からの3Dの距離)。これより遠い車には効かない(2026-11-22: 本家より広い。docs/handoff/08 の14.4節)
	float innerRadius = 0.0f;		// 内側の半径[m]。この中は距離で弱めず最大の強さ(重み1)。既定0(中心から弱め始める。弱め方の形で中心近くは平らになる)
	float centerSpeed = 21.7f;		// 最大の強さで加える速度の大きさ[m/s](2026-11-22: ゴール前の車(中心から約5m)で約21m/sになる値。23m/sの上限より小さい)
	float upAngleDeg = 43.0f;		// 吹き飛ばす向きの仰角[度](水平=0)(本家の録画からの見積もり)
	float falloffPower = 2.0f;		// 弱め方の指数。重み = 1 - x^指数(x =(距離-内側の半径)/(半径-内側の半径))。1=直線、大きいほど中心近くが平らに強い
	bool liftOff = true;			// 地上の扱いを止めて地面から離す(Car::NotifyLaunched)。偽なら速度を足すだけ(比較用)
	float cancelInward = 1.0f;		// 足す前に、中心へ向かう水平の速度と下向きの速度を消す割合(距離の重みを掛ける。0=消さない)
	float pitchUpDeg = 15.0f;		// 最大の強さで車体が傾く角度[度]。爆発に近い側(中心の側)が持ち上がる向き。打ち上げた車だけ
	float maxApexHeight = 18.0f;	// 頂点の高さの上限[m](車の中心の高さ)。h + vy²/(2×重力) が超えるなら vy だけを小さくする。0=上限なし。
									// 天井(約20m)に当たらないため(クロスバーの高さの車が天井に当たっていた。本家の録画では当たる様子は見えなかった)
};

// 頂点の高さの計算に使う重力[m/s²]。物理の世界の重力(BulletPhysicsWorld の m_gravity、既定 -6.5)と同じ値を定数で持つ
// (物理の世界から重力を読む関数が無いため)。Physics の調整項目 Gravity を変えると、頂点の上限の計算はずれる。
constexpr float kApexGravity = 6.5f;

// liftOff のとき、足した後の上向きの速度がこれ以上の車だけ地上の扱いを止める[m/s]。これ未満の車は浮かないので止めない
// (止めると、浮かずに窓の約0.3秒が過ぎた瞬間に「着地」と判定され、着地の出来事・効果音が誤って出る)。
// 1.5m/sなら、窓が終わる時点で車輪のレイが届かない高さまで上がっている(推測を含む見積もり。保存しない定数)。
constexpr float kLiftOffMinUpSpeed = 1.5f;

// 中心から水平にこの距離[m]以内の車は、放射状の向きと「入ったゴールと反対の向き」をなめらかに混ぜる(0m=反対の向きそのもの、
// この距離で放射状そのもの。混ぜ方は水平の角度の smoothstep)。真上・真下の車の水平の向きが決まらないため。保存しない定数。
constexpr float kRadialBlendDistance = 1.0f;

// ゴールの中心を、ボールの中心がゴールラインの面を通った点にするとき、さかのぼる時間の上限[秒](遅いボールで外挿が遠くへ行きすぎないため)。
constexpr float kGoalLineMaxBacktrack = 0.5f;

Params& GetParams();				// 静的に1つだけ(ヘッドレスでも保存・読み込みが動くように、シーンの外に持つ)

// ゴール演出の長さ[秒](ゴールが決まってから、ボット戦はキックオフの配置へ、トレーニングは初期位置へ移るまで)。⑧の試合の進行の値。
// 以前は⑤の GoalEffect::m_minDurationSeconds(1.5秒)で決まっていたが、2026-11-20に切り離した(ArenaScene がこの値を読む。
// GoalEffect に演出関数が差し込まれているときだけ、従来どおりその関数の終了条件を使う)。爆発の見た目・GOAL! の表示の長さとは別。
// 初期値3.4秒(2026-11-22。3.0秒から変更): 本家の録画5本で、ゴールからリプレイの暗転が始まるまでが約3.4〜3.5秒だったことからの目安。
// 公式の値ではない。調整項目(ImGui のウインドウ「ゴールの爆風」、保存グループ Match)。下限1.5秒は爆発の見た目(約1.45秒)より短くしないため。
float& GoalCelebrationSeconds();

// ImGui(Tune::)の調整項目。メニューバーの Tuning →「ゴールの爆風」と、保存グループ Match が使う。
void DrawTuningUI();

// 爆風の中心: ゴールが決まったと判定したフレームのボールの位置・速度から、ボールの中心がゴールラインの面(z=planeZ)を通った点へ
// 速度でさかのぼる(最大 kGoalLineMaxBacktrack 秒。z は必ず planeZ、y は0以上)。判定はボールの面が線を越えた時点なので、
// 判定のフレームのボールの中心は線から約0.74〜1.08m奥にある(2026-11-22の計測)。
Vector3 GoalLineCenter(const Vector3& ballPos, const Vector3& ballVel, float planeZ);

// 入ったゴールと反対の水平の向き(単位ベクトル)。scoredInPositiveZGoal=真なら +Z のゴールに入った(向きは -Z)。
Vector3 AwayFromGoal(bool scoredInPositiveZGoal);

// 中心から車への水平の向き(単位ベクトル。中心から水平に kRadialBlendDistance 以内は反対の向きと混ぜる)。
Vector3 HorizontalDirection(const Vector3& center, const Vector3& carPos, bool scoredInPositiveZGoal);

// 吹き飛ばす向き(単位ベクトル): 水平の向き horizontal に仰角 upAngleDeg を付けた向き。
Vector3 Direction(const Params& params, const Vector3& horizontal);

// 中心からの3Dの距離による重み(0〜1)。内側の半径の中は1、半径の外・無効・半径0以下なら 0。
float Weight(const Params& params, const Vector3& center, const Vector3& carPos);

// 車体を傾ける回転の軸(ワールド、単位ベクトル): 爆発に近い側(車から中心への水平の向き t)が持ち上がる向き = cross(t, 上)。
// 中心の方を向いた車なら機首上げ、背を向けた車なら後ろが持ち上がり、横向きの車は横に傾く(中心の方を向いた車以外は推測)。
Vector3 TiltAxis(const Vector3& towardCenterHorizontal);

// 傾きのために足す回転の速度[rad/s](ワールド)。目標の傾き(軸 × pitchUpDeg × 重み)を車の軸(右・上・前)に分け、各軸を
// その軸の空中の減衰の割合[1/秒](Car::GetAirControlDamping: ピッチ・ヨー・ロール)倍する。入力が無ければ減衰で止まり、
// 指数的に減るので、最後にほぼ目標の角度だけ傾いて回り続けない(2026-11-22の計測: 0.75rad/sで15度、1秒で95%)。
Vector3 TiltAngularVelocity(const Params& params, const Vector3& towardCenterHorizontal, float weight,
	const Vector3& carRight, const Vector3& carUp, const Vector3& carForward, const Vector3& dampingPitchYawRoll);

struct Result {
	Vector3 velocity{};				// 新しい速度(打ち消し+足し算の後。速度の上限23m/sは Car が次の Update で掛ける)
	Vector3 deltaV{};				// 足した速度(向き × centerSpeed × 重み)。半径の外は 0
	Vector3 direction{};			// 吹き飛ばす向き(単位ベクトル。半径の外も計算する)
	Vector3 horizontal{};			// 中心から車への水平の向き(単位ベクトル。混ぜた後)
	float weight = 0.0f;
	bool launch = false;			// 地上の扱いを止めるか(liftOff かつ 新しい上向きの速度(頂点の上限で抑えた後) >= kLiftOffMinUpSpeed)
	bool apexCapped = false;		// 頂点の高さの上限で上向きの速度を小さくしたか(水平の速度はそのまま)
	float upSpeedBeforeCap = 0.0f;	// 抑える前の上向きの速度[m/s](検証用)
};

// 位置 carPos・速度 carVel の車に対する爆風の結果。半径の外なら velocity=carVel・deltaV=0・launch=偽。
Result Compute(const Params& params, const Vector3& center, bool scoredInPositiveZGoal, const Vector3& carPos, const Vector3& carVel);

}
