#pragma once
//==============================================================================
// BotDrive.h
//
//   新しいボット(ステートマシンのボット。2026-12 の段階A)の「操作の段」と「到達時間の関数」。
//   GPU・ImGui・シーンを知らない関数だけを置く(ArenaScene・RPC・テストから同じ関数を呼べるように)。
//
//   操作の段(Drive): 「目標の位置・到着したい速度・ブーストを許すか」を受け取り、CarInput を1つ返す。
//     ・スロットル: 目標までの距離と到着したい速度から「今出したい速さ」を決め、前進速度との差で強弱を付ける。
//       目標の近くで到着したい速度が0なら止まって待つ。曲がり切れない近い目標では、旋回の半径が収まる速さまで落とす。
//     ・後退: 目標が真後ろ寄りで近いときは、旋回せずに後退する(入る条件と抜ける条件に差を付ける)。
//     ・ステア: 目標との角度に比例させ、今のヨー角速度で弱める。最後に Car::GetSteerDirection() を掛けて、
//       後退中に車がステア入力と逆に回るのを打ち消す(今のボットの 0883032 と同じ補正)。
//     ・ブースト: ほぼ正面を向いていて、加速したいときだけ。旋回中・後退中は使わない。有限なら残量の下限を見る。
//     ・ジャンプ・フリップ・空中の操作・パワースライドは使わない(ジャンプは「ジャンプで迎撃」の状態が自分で押す)。
//   段階E1(2026-12-11)の当て方・狙い・回り込みは、このファイルの最後(HitDeflectionDeg 〜 FindAimedHit)。
//
//   到達時間(EstimateArrival): 旋回にかかる時間 + 直進にかかる時間。正確な秒数ではなく「どちらが先か」の比較に使う。
//     ・旋回: 正面と目標の方向の水平の角度を、旋回の速さの表(kTurnTable。ヘッドレスで計測した値)で回る時間。
//       回りながらスロットルで加速する分と、ヨー角加速度の上限で回り始める分を、小さな刻みで足し合わせる。
//     ・直進: 残りの距離を、ゲームの加速の式(駆動力の本家の曲線・ブースト・最高速)から作った表で引く。
//       ブースト残量が尽きる時刻で、ブーストありの表となしの表を切り替える。
//     ・直進の初速の取り方は2通り(SpeedModel): TowardTarget=今の速度の目標方向の成分、Magnitude=旋回の終わりの速さ
//       (旋回中も車は速さをほぼ保つので、こちらのほうが近い可能性がある。段階Aの検証で比べる)。
//==============================================================================
#include "Car.h"
#include <cstdint>

namespace BotDrive {

	// ---- 旋回の速さの表(ハンドル最大・パワースライドなし・床の上。tests/headless/bot_turn_rate.ps1 で計測) ----
	struct TurnSample { float speed; float yawRate; };	// 速さ[m/s] → ヨー角速度[rad/s]
	float YawRateAt(float speed);			// 表の折れ線(表の外は端の値。速さ0では0)
	float TurnRadiusAt(float speed);		// speed / YawRateAt(speed)[m]
	float SpeedForRadius(float radius);		// 旋回の半径が radius 以下になる最大の速さ[m/s](表の最小の速さでも収まらなければその速さ)
	int TurnTableSize();
	TurnSample TurnTableAt(int i);

	// ---- 操作の段 ----
	struct DriveRequest {
		Vector3 target{};				// 目標の位置(高さは見ない)
		float arriveSpeed = 23.0f;		// 目標に着いたときに出していたい速さ[m/s]。0 で止まって待つ
		bool allowBoost = true;
		float boostReserve = 0.0f;		// 有限ブーストのとき、残量がこれ以下ならブーストを使わない
		bool allowReverse = true;
		float maxSpeed = 23.0f;		// 出す速さの上限[m/s](戻るの周回で使う。既定は車の最高速=今までと同じ)
		float stopRadius = 1.0f;		// arriveSpeed が小さいとき、この距離以内なら「着いた」として止まる[m]
		bool hasFacePoint = false;		// 止まる直前(着いた後、まだ動いている間)に、この点の方へハンドルを切る(戻るでボールの方を向く。切り返しはしない)
		Vector3 facePoint{};
		// 段階E3(2026-12-11): power slide for sharp turns (see Drive). The values are filled from BotSmParams by the state machine.
		bool allowPowerslide = false;
		float psStartAngle = 1.745f;	// start when the target is at least this far from the nose [rad] ...
		float psStopAngle = 1.571f;	// ... and stop when it is within this [rad]
		float psMinSpeed = 6.0f;		// forward speed needed to start [m/s]
		float psMinHold = 0.15f;		// once started, hold at least this long [s]
		float dt = 1.0f / 65.0f;
	};
	struct DriveMemory {				// フレームをまたいで持つ状態(ボットごと)
		bool reversing = false;
		bool powersliding = false;	// E3: holding the power slide
		float psTime = 0.0f;
		bool arrived = false;		// 止まって待っている(stopRadius 以内で入り、stopRadius + 1.5m を超えたら抜ける)
		void Reset() { reversing = false; arrived = false; powersliding = false; psTime = 0.0f; }
	};
	struct DriveDebug {					// 検証・表示用(RPC GET_BOT_DRIVE)。操作には使わない
		float distance = 0.0f;
		float angle = 0.0f;				// 正面(後退中は真後ろ)から目標までの角度[rad]。右が正
		float desiredSpeed = 0.0f;		// 今出したい速さ(後退中は後退の速さ)[m/s]
		float forwardSpeed = 0.0f;		// 今の前進速度[m/s](後退は負)
		float radiusCap = 0.0f;			// 曲がり切るための速さの上限[m/s]
		bool reversing = false;
		bool arrived = false;
		bool boost = false;
		float throttle = 0.0f;
		float steer = 0.0f;
		bool powerslide = false;		// E3: the power slide is held this frame
		bool psStarted = false;			// E3: it started this frame
	};
	// steerNoise は「機首を右へ回す量」に足すノイズ(今のボットの実行精度と同じく ±ExecutionNoise)。
	CarInput Drive(const Car& car, const DriveRequest& request, DriveMemory& memory, float steerNoise, DriveDebug* debug);

	// ---- 到達時間 ----
	enum class SpeedModel { TowardTarget = 0, Magnitude = 1 };
	struct ArrivalQuery {
		Vector3 position{};
		Vector3 forward{ 0.0f, 0.0f, 1.0f };	// 車の前方向(水平にして使う)
		Vector3 velocity{};
		float yawRate = 0.0f;			// 今のヨー角速度[rad/s](右回りが正)。旋回の回り始めに使う
		float boostAmount = 0.0f;		// 0〜100
		bool unlimitedBoost = false;
		bool allowReverse = true;		// 操作の段と同じ条件で後退を選ぶか
		Vector3 target{};
	};
	struct ArrivalEstimate {
		float total = 0.0f;				// 旋回 + 直進[秒]
		float turn = 0.0f;
		float straight = 0.0f;
		float angle = 0.0f;				// 旋回する角度の大きさ[rad]
		float startSpeed = 0.0f;		// 直進の初速[m/s]
		float distance = 0.0f;			// 水平の距離[m]
		bool reverse = false;			// 後退で向かう見積もり(旋回なし)
	};
	ArrivalQuery MakeQuery(const Car& car, const Vector3& target);
	ArrivalEstimate EstimateArrival(const ArrivalQuery& query, SpeedModel model = SpeedModel::TowardTarget);
	// 段階G(2026-12-11): 影響マップ用の軽い到達時間[秒]。旋回を少しずつ進めず、「曲がり切れる速さまで落とす時間 + 角度÷旋回の速さ + 回り始めの
	// 角加速度の分 + 直進」で見積もる(旋回の終わりの速さの形。後退は EstimateArrival と同じ条件)。誤差は tests/headless/bot_rotation.ps1 の A。
	float QuickArrival(const ArrivalQuery& query);

	// 直進だけの時間(加速の表を引く)。テスト・RPC用にも公開する。boostSeconds<0 は無限。
	float StraightSeconds(float startSpeed, float distance, float boostSeconds);

	// ---- ボールの予測(段階B: 放物線+床。段階D(2026-12-10): 壁・カーブ・天井・ゴールの口の縁を足した。下の ArenaShape) ----
	// 床の値は tests/headless/bot_reach_bounce.ps1 で測った(handoff 08 の18章): 重力 -6.5、床の跳ね返りの係数 0.60、
	// 跳ね返りで横の速さが「縦の速度変化 × 0.21」だけ減る。地上の車が当たれるボールの中心の高さは 1.40m まで。
	constexpr float kBallGravity = -6.5f;
	constexpr float kBallRestitution = 0.60f;
	constexpr float kBallBounceFriction = 0.21f;
	constexpr float kGroundReachHeight = 1.40f;
	constexpr int kMaxPredictSamples = 81;
	// 段階C2(2026-12-09): ジャンプで届く高さ。1回のジャンプ(0.2秒押す=13フレーム)で届くボールの中心の最高は3.52m(tests/headless/bot_jump_reach.ps1)。
	// 頂点の近くは時間の読みがずれやすいので、迎撃に使うのは3.45m まで。2段ジャンプは使わない。
	constexpr float kJumpReachHeight = 3.45f;
	constexpr int kJumpHoldFrames = 13;
	// 押してから、届くボールの中心の高さが h に初めて届くまでの秒(13フレーム押す。速さによらない)。届かなければ -1。
	float JumpRiseSeconds(float ballCentreHeight);
	// ---- 段階D(2026-12-10): 壁・カーブ・天井・ゴールの口の縁での跳ね返り ----
	// アリーナは「平面で見た八角形の壁を、高さごとに床→壁・壁→天井の円弧のぶん内側へずらした形」(凸の形。ArenaGeometry と同じ式)。
	// ボールの中心が動ける範囲は、それを半径のぶん縮めた形で正確に書ける(床は y=半径、壁は半径のぶん内側、カーブの半径は R-半径)。
	// 1/120秒刻みで、中心がその範囲を出たら押し戻し、面の向きで跳ね返す(床と同じ係数。tests/headless/bot_ball_predict.ps1 で測る)。
	// ゴールの口(奥の壁の穴)の中では奥の壁を使わず、口の縁の線(ポスト・クロスバー)までの距離で当たりを見る。
	// ボールの中心が口の中から奥の壁の面(ゴールライン)を越えたら、そこで予測を止めて、どちらのゴールに入るかを残す。
	struct ArenaShape {
		float halfWidth = 41.0f;			// Arena::FieldWidth / 2
		float halfDepth = 51.0f;			// Arena::FieldDepth / 2(奥の壁の面 = ゴールライン)
		float height = 20.0f;				// Arena::FieldHeight
		float cornerBevel = 8.0f;
		float floorRampRadius = 2.56f;
		float ceilingRampRadius = 2.0f;
		float goalHalfWidth = 8.93f;
		float goalHeight = 6.4275f;
		float goalTunnelRadius = 2.1f;
		// Prepare() が求める値
		bool prepared = false;
		Vector3 edgeNormal[8];				// 各辺の外向きの法線(水平)
		float edgeOffset[8] = {};			// 各辺の壁の面: dot(edgeNormal, p) = edgeOffset
		int goalEdgeSide[8] = {};			// 奥の壁の辺なら 0(-Z のゴール)/1(+Z のゴール)、それ以外は -1
		float goalTopRadius = 0.0f;			// ゴールの口の上の角の丸め(ArenaGoalMouthCornerRadii)
		float goalBottomRadius = 0.0f;		// 下の角の丸め
		// ゴールの口の縁の線(右半分。x の絶対値・高さ・z の絶対値。床の高さの下の角から、横の辺・上の角を通って上の辺の中央まで)
		static constexpr int kMaxRimPoints = 40;
		Vector3 rim[kMaxRimPoints];
		int rimCount = 0;
		void Prepare();
	};
	ArenaShape DefaultArenaShape();			// Arena の既定値(Prepare 済み)
	// 予測の点のボールの中心が、壁からこの距離[m]より近ければ、地上・ジャンプとも届かない点とみなす(平らな床は壁から2.56m で始まる)。
	// ゴールの口の正面(床がゴールの中まで続く範囲)では、奥の壁からの距離は数えない。
	constexpr float kWallClearance = 2.6f;
	enum class BounceSurface : uint8_t { Floor = 0, Wall = 1, Ceiling = 2, FloorCurve = 3, CeilingCurve = 4, GoalRim = 5 };
	struct PredictBounce {
		float time = 0.0f;
		Vector3 pos{};
		Vector3 normal{};
		BounceSurface surface = BounceSurface::Floor;
		float approach = 0.0f;				// 面へ向かう速さ[m/s]
	};
	constexpr int kMaxPredictBounces = 24;
	// 跳ね返りの係数(計測と比べるため RPC から変えられる。ボットは既定値を使う)。
	struct PredictOptions {
		float restitution = kBallRestitution;	// 面に垂直な速さの反発
		float friction = kBallBounceFriction;	// 面に沿う速さが「垂直な速さの変化 × friction」だけ減る
		float frictionMinApproach = 0.0f;		// 面へ向かう速さがこれ未満の接触では摩擦を掛けない(0 = 床の今までの決まりと同じ: 毎回掛ける)
		float tangentialCapRatio = 2.0f / 7.0f;	// 摩擦で減る面に沿う速さを「沿う速さ × この割合」までに抑える(0 = 上限なし)。
												// 既定 2/7: 回転の無いボールは接触の後に沿う速さが前の 5/7 になる(滑りから転がりに変わる上限。2026-12-10 の係数の計測。
												// 2026-12-10 にユーザー決定でボットも使う。ボールの回転は持たない)
		bool floorOnly = false;					// 真: 段階B の予測(放物線+床だけ。壁の外へ出た点で打ち切る)。比較用
	};
	struct BallPrediction {
		int count = 0;
		float step = 0.1f;
		Vector3 pos[kMaxPredictSamples];	// 0番 = 今(予測の元の位置)、i番 = i*step 秒後
		float clearance[kMaxPredictSamples] = {};	// 段階D: その点のボールの中心から一番近い壁までの水平の距離[m](ゴールの口の正面は奥の壁を数えない)
		int bounceCount = 0;
		PredictBounce bounces[kMaxPredictBounces];	// 面へ向かう速さが1m/s 以上の接触(跳ね返り)。転がる・沿う接触は入れない
		int goalSide = -1;					// ゴールに入る予測なら 0(-Z のゴール=青の自陣)/1(+Z のゴール=オレンジの自陣)。入らなければ -1
		float goalTime = -1.0f;				// ボールの中心がゴールラインを越える時刻[秒]
		Vector3 goalPos{};
	};
	void PredictBall(const Vector3& position, const Vector3& velocity, float ballRadius, float horizonSeconds, float stepSeconds,
		const ArenaShape& arena, BallPrediction& out, const PredictOptions& options = PredictOptions{});
	// 今ジャンプを押したら当たるか: 押してからの時刻 τ(0〜頂点の0.877秒、1/120秒刻み)で、届く高さ(上の表の逆)が予測のボールの中心の高さに
	// 初めて追いついたとき、車の位置(今の位置+今の水平の速度×τ)とボールの水平の距離が maxHorizontal 以内なら真。予測の点のあいだは直線で補う。
	bool JumpNowMeetsBall(const BallPrediction& prediction, const Vector3& carPosition, const Vector3& carVelocity, float maxHorizontal, float* outTau = nullptr);
	struct Intercept {
		bool valid = false;				// 予測の範囲で、車がその時刻までに着ける点があった
		int index = -1;
		float ballTime = 0.0f;			// ボールがその点に来る時刻[秒]
		float eta = 0.0f;				// 車がその点に着く見積もり[秒](見つからなければ予測の最後の点までの見積もり+予測の長さ)
		Vector3 point{};				// ボールの中心
		bool jump = false;				// 段階C2: ジャンプで届く点(地上で届く高さを超える)
		float riseSeconds = 0.0f;		// ジャンプを押してからその高さに届くまでの秒(jump のときだけ)
		bool wall = false;				// 段階「壁」: 壁(カーブを含む)を走って届く点
		int wallEdge = -1;				// その壁(ArenaShape の辺の番号)
	};
	// ---- 段階「壁」(2026-12-11): 壁を走って打つ ----
	// 壁を走る車の中心は壁の面から約0.29m(床の0.293m と同じ。tests/headless/bot_wall_reach.ps1 の A)なので、届くボールの中心は
	// アリーナの面(床・床→壁のカーブ・壁)から kGroundReachHeight(1.40m)以内。
	constexpr float kCarHover = 0.29f;
	struct WallSpot {
		bool valid = false;
		int edge = -1;					// 一番近い壁の辺(ArenaShape の辺の番号。ゴールの口の正面の奥の壁は数えない)
		Vector3 normal{};				// その壁の外向きの法線(水平)
		float perp = 0.0f;				// ボールの中心から壁の面までの水平の距離[m]
		float surfaceDist = 0.0f;		// ボールの中心から、その断面のアリーナの面(床・カーブ・壁)までの距離[m]
		float unfold = 0.0f;			// 床の平らな所の端(カーブの始まり)から、車の中心の通り道に沿って測ったボールの位置[m](カーブ・壁の上なら正)
		Vector3 floorEdge{};			// ボールの真横の、床の平らな所の端の点(高さ0)
	};
	WallSpot WallSpotOf(const ArenaShape& arena, const Vector3& point);
	// 壁の上の点を、壁の根元の線を軸に床へ倒した位置(展開した点。高さ0)。contactDistance だけ手前(床側)にする。
	Vector3 UnfoldedTarget(const WallSpot& spot, float contactDistance);
	// 壁の上(カーブを含む)の点 point への到達時間の見積もり[秒]: 展開した点への到達時間(旋回の終わりの速さの形)に、登る高さの分の時間を足す。
	// 車がすでに同じ壁の上にいれば、車の位置・向き・速度も同じように展開する。
	float EstimateWallArrival(const ArrivalQuery& car, const ArenaShape& arena, const Vector3& point, float contactDistance, WallSpot* outSpot = nullptr);
	// 壁の上の点 wallPoint へ向かうときの操作の段の目標: 車が床の上にいる間は、展開した点(壁の外の床の点)を目標にして、展開した道のりの直線で
	// 壁へ向かう(壁の根元の真下へ向かってから上へ曲がるより早い。bot_wall_reach.ps1 の B)。カーブ・壁の上では wallPoint そのもの。
	Vector3 WallDriveTarget(const Car& car, const ArenaShape& arena, const Vector3& wallPoint);
	// 壁 edge の展開: 点 p(床・カーブ・壁の上。高さを使う)を、壁の根元の線を軸に床へ倒した点(高さ0)へ。FoldOnWall はその逆で、展開した平面の点 q を
	// 車の中心が通る面の上の点(床なら高さ kCarHover)へ戻す。
	Vector3 UnfoldOnWall(const ArenaShape& arena, int edge, const Vector3& p);
	Vector3 FoldOnWall(const ArenaShape& arena, int edge, const Vector3& q);
	struct WallParams {
		float maxHeight = 0.0f;			// 0 = 壁の点を使わない。ボールの中心の高さがこれ以下の壁の点だけ
		int excludeGoalSide = -1;		// この側(0=-Z, 1=+Z)の奥の壁(ゴールの上と両側)は使わない(自陣の奥の壁)
	};
	// 予測の各点について、高さが kGroundReachHeight 以下の点だけを見て、到達時間(旋回の終わりの速さの形)がその点の時刻以下になる最初の点。
	// (段階C2 からジャンプで届く点も見る。段階D から、壁から kWallClearance より近い点は飛ばす)
	// contactDistance: 車の中心がボールの中心からこれだけ手前まで来れば当たるとみなす[m]。
	Intercept FindIntercept(const ArrivalQuery& car, const BallPrediction& prediction, float contactDistance);
	// 段階「壁」: 壁の点(壁から kWallClearance より近く、壁で届く点)も候補にする版(wall.maxHeight > 0 のとき)。
	Intercept FindIntercept(const ArrivalQuery& car, const BallPrediction& prediction, float contactDistance, const ArenaShape& arena, const WallParams& wall);

	// ---- 段階E1(2026-12-11): シュートの狙いとクリア ----
	// 当て方の表(tests/headless/bot_hit_table.ps1 の A。止まったボールへ車がまっすぐ当たるとき、ボールの中心が車の中心線から横へ
	// offset[m] ずれていると、ボールは車の向きから deflection[度] だけその側へ飛ぶ。速さ 10〜23m/s の平均。速さにはほとんどよらない)。
	float HitDeflectionDeg(float offset);			// 符号つき(右が正)
	float HitOffsetForDeflection(float deg);		// 上の逆(符号つき。表の端=1.0m・約41度で切る)
	// 止まったボールへ相対速度 relSpeed で当たったときのボールの水平の速さ(同じ表。ボールが動いていれば、その速度にほぼ足される)。
	float HitOutSpeed(float relSpeed);
	constexpr float kHitContactDepth = 1.59f;		// 前から当たる瞬間の、車の中心とボールの中心の距離(車の半分の長さ0.67+ボールの半径)
	struct AimParams {
		float postMargin = 1.0f;			// シュート: ゴールの口のうち、ポストからボールの半径+この距離の内側を狙う[m]
		float clearDistance = 30.0f;		// 迎撃点が自陣ゴールの中央からこの距離以内ならシュートを狙わずクリア[m]
		float minConeDeg = 6.0f;			// シュート: 狙える範囲の扇形がこの角度より細ければクリア[度]
		float leadMax = 15.0f;				// 回り込み: 経由点を当てる点から最大この距離手前に置く[m](旋回の半径×残りの角度で決め、これで切る)
		float clearMinAway = 0.2f;			// クリア: 飛ばす向きの「自陣ゴールから離れる向き」の成分の下限(cos)
		float searchSeconds = 3.0f;			// 狙いつきの迎撃点を、回り込みなしの迎撃点からこの秒数先まで探す
		float maxPushTurnDeg = 75.0f;		// 押す向きと飛ばしたい向きの差がこれより大きい(ボールが横へ速い)点は狙わない[度]
		float shotPatience = 1.0f;			// クリアより、この秒数以内の遅れで打てるシュートがあればシュートにする
	};
	enum class AimMode : int { None = 0, Shot = 1, Clear = 2 };
	struct AimedHit {
		bool valid = false;
		AimMode mode = AimMode::None;
		int index = -1;
		float ballTime = 0.0f;
		float eta = 1e9f;					// 経由点を通って当てる点に着く見積もり[秒]
		Vector3 ballPoint{};				// 当たるときのボールの中心
		Vector3 shotDir{};					// ボールを飛ばしたい向き(水平の単位ベクトル)
		Vector3 pushDir{};					// 当たるときの車の向き(ボールの速度を引いて求める。水平の単位ベクトル)
		Vector3 contact{};					// 当たるときの車の中心(床の高さ)
		Vector3 goalPoint{};				// 狙う点(シュート=相手のゴールラインの上、クリア=ボールから飛ばす向きへ20m)
	};
	// Approach waypoint: from the contact point, back along -pushDir by L = min(leadMax, 0.6 x distance, turn radius at carSpeed x angle still to turn) (shrunk to stay on the flat floor).
	Vector3 ApproachPoint(const Vector3& carPosition, float carSpeed, const Vector3& contact, const Vector3& pushDir, float leadMax, const ArenaShape& arena);
	// 経由点を通って当てる点に着く見積もり[秒](経由点まで + 経由点から当てる点まで。旋回の終わりの速さの形)。
	float AimedArrival(const ArrivalQuery& car, const Vector3& contact, const Vector3& pushDir, float leadMax, const ArenaShape& arena);
	// 予測の点 index(ボールが地上で届く高さ)で、シュート(相手ゴールの口)かクリア(自陣ゴールから離れる向き)を狙う当て方を決める。
	// want=Shot はシュートだけ、want=Clear はクリアだけを試す。決まらなければ mode=None。時刻の判定はしない(FindAimedHit がする)。
	// prev(前のフレームの狙い)が同じ種類なら、狙う点(シュート)・飛ばす向き(クリア)をなるべく変えない(車が動くたびに狙いが替わって向きがそろわないのを防ぐ)。
	AimedHit PlanAimAt(const ArrivalQuery& car, const BallPrediction& prediction, int index, int ownSide, const ArenaShape& arena,
		const AimParams& params, float ballRadius, AimMode want, const AimedHit* prev = nullptr);
	// 回り込みなしの迎撃点(startIndex)から params.searchSeconds 先まで、狙いつきで間に合う最初の点を探す(同じ点ではシュートを先に試す)。
	AimedHit FindAimedHit(const ArrivalQuery& car, const BallPrediction& prediction, int startIndex, int ownSide, const ArenaShape& arena,
		const AimParams& params, float ballRadius, const AimedHit* prev = nullptr);

	// ---- 段階E2(2026-12-11): フリップで打つ ----
	// 押し方(tests/headless/bot_hit_table.ps1 の D で決めた): 1回目のジャンプを kFlipHoldFrames フレーム押して離し、1回目を押したフレームを1として
	// kFlipPressFrame フレーム目に、空中のピッチ+1で2回目を押す(前のフリップ)。1回目を押すのは、当たるまで(車の中心から当てる点まで)約0.45秒の所。
	// 止まった床のボールで、フリップなしより約9〜10m/s 速く飛ぶ(8〜16m/s。20m/s は約7、23m/s は車全体の最高速で頭打ちのため約3)。ボールの上向きの角度は約1〜3度。
	constexpr int kFlipHoldFrames = 2;
	constexpr int kFlipPressFrame = 5;
	// 前進の速さ speed で上の押し方をしたときの、1回目を押してから当たるまでの秒・その間に車が進む距離・当たる直前の車の中心とボールの中心の水平の距離(表を補間)。
	struct FlipTiming { float contactSeconds = 0.0f; float travel = 0.0f; float reach = 0.0f; };
	FlipTiming FlipTimingAt(float speed);
	// 今1回目を押したら、表の時刻に、予測のボールが車の前の当たる位置(前へ travel + reach、横 maxLateral 以内、中心の高さ maxHeight 以下)に来るか。
	// 前後は「当たる位置まで残り半フレーム分」以下になった最初のフレームで真(早く押しすぎない)。1フレーム遅れて見つけたときのため、行き過ぎは maxLate まで許す。
	bool FlipNowMeetsBall(const BallPrediction& prediction, const Vector3& carPosition, const Vector3& carVelocity, const Vector3& carForward,
		float maxHeight, float maxLateral, float maxLate, float dt);
}
