#pragma once
//==============================================================================
// Car.h
//
//   プレイヤーが操作する「車」のクラスです。
//   Bullet Physics(IPhysicsWorld経由)にForce/Impulse/Torqueを与えることで、
//   ロケットリーグ風のアーケードな車両挙動を実現します(btRaycastVehicleは使わず、
//   直接Force/Impulse/Torqueを制御する方式をあえて採用しています)。
//
//   NOTE: このファイルはセッション中に一度Shift-JISのまま編集ツールで壊れてしまい、
//   無事だったCar.cppを正として再構築した経緯があります。以後の編集事故を避けるため、
//   このファイルはUTF-8(BOM付き)に変更しています(他のファイル、例えばArenaScene.cpp
//   などと同じ形式です)。挙動への影響はありません。
//
//   現在実装済み:
//     ・地上移動: 前進/後退(braking・coast含む)、速度に応じたグリップ低下付きステアリング、
//       パワースライド (Phase 5)
//     ・ジャンプ: 可変高さの地上ジャンプ、ダブルジャンプ、フリップ/ドッジ (Phase 3)
//     ・エアロール: 空中でのピッチ/ヨー/ロール操作、WheelsDownによる地上操作のゲーティング、
//       裏返って着地した時にジャンプで起き上がるSelf-right (Phase 6)
//
//   未実装: ブースト (Phase 4)、壁/天井走行 (Phase 7)、ボールとの物理相互作用、
//   カメラの手動操作 (Phase 2)。
//==============================================================================
#include <algorithm>
#include "../system/commontypes.h"
#include "../system/transform.h"
#include "../physics/IPhysicsWorld.h"
#include "CarType.h"
#include "GoalReplay.h"

// WASD(もしくはゲームパッド)の入力を毎フレーム、車1台分の操作量としてまとめた構造体。
// キー読み取り自体はCar内ではなく呼び出し側(ArenaSceneなど)で行い、結果構造体だけをここへ渡す。
struct CarInput {
	float throttle = 0.0f;	// 前後移動: Wで+1.0, Sで-1.0, どちらも押していなければ0
	float steering = 0.0f;	// 左右操作: Aで-1.0, Dで+1.0, どちらも押していなければ0

	// NOTE(追加): 空中ピッチ入力。throttleとは独立している。Car::ApplyAirControl()は空中での
	// ピッチ回転にこちら(throttleではなく)を読む。キーボードの場合、呼び出し側はthrottleの
	// 値をそのままこちらにもミラーする(W/Sが地上throttleと空中ピッチの両方を同じように
	// 動かす、というこのプロジェクトの元々の設計に合わせている)。コントローラーの場合、
	// 呼び出し側はスティックの縦軸「のみ」をここへ渡し、加速/後退トリガーはthrottleのみへ
	// 供給すること -- そうしないと、地上でトリガーを押して加速しているだけでも、空中に
	// 浮いた瞬間に車体の鼻先が回転してしまう。これは実際のロケットリーグのコントローラー
	// 操作方式には無い挙動(実機の空中ピッチはスティック専用で、トリガーは地上throttle専用)。
	float aerialPitch = 0.0f;

	// Phase 5 パワースライド。パワースライドキー(Left Shift)を押している間true。
	// Car::Update()/ApplyLateralGrip()で、これが立っている間だけグリップを一時的に緩めて
	// 大きく横滑りできるようにしている。
	bool powerslide = false;

	// Phase 3 ジャンプ。Spaceキーを押している間ずっとtrue(ArenaSceneはIsKeyTriggeredではなく
	// IsKeyPressedを使っている)。これによりCar::ApplyJump()側でどれだけ長押ししたかを追跡でき、
	// タップ/長押しでジャンプの高さを変える(m_jumpMaxHoldDurationまで)、実際のロケットリーグに
	// 近い挙動を実現している。ある1回のジャンプが「既に進行中かどうか」はm_jumpHoldTimerで
	// 管理しており、着地後も押しっぱなしのままだと新しいジャンプが連続で始まったりしないように
	// している。
	bool jump = false;

	// 通常エアロール(スティック型)。エアロールキー(Left Ctrl)を押している間true。空中に
	// いる時(または接地しているがWheelsDownがfalseの時)にのみ意味を持ち、ApplyAirControl()
	// 内でsteering入力の意味をヨーからロールへ切り替える(2軸: ピッチ+ヨー、または
	// ピッチ+ロール)。着地時の角度補正など、繊細な微調整向け。詳細はIsWheelsDown()/
	// ApplyAirControl()のコメントを参照。
	bool airRoll = false;

	// 方向付きエアロール(ボタン型 / DAR)。左右別のボタン(Q/E)を押している間、それぞれ
	// true。スティック(steering)とは完全に独立して、一定速度のロールをForward軸周りに
	// 常時加える。上のairRoll(スティック型)がsteeringの意味をヨーからロールへ「切替」
	// するのに対し、こちらはヨー(steering)・ピッチ(throttle)・ロール(このDAR)を同時に
	// 入力できる(3軸)。エアドリブルやトルネードスピンなど、より高度な空中操作向け。
	bool directionalAirRollLeft = false;
	bool directionalAirRollRight = false;

	// Phase 4 ブースト。ブーストキー(Right Shift)を押している間true。地上・空中どちらでも
	// 効く(実際のロケットリーグでもブーストはthrottle入力とは無関係に、車体が向いている
	// 方向へ常に推進力を与える。エアリアルでの移動はこれが前提になっている)。燃料が無い
	// (m_boostAmount<=0)場合は押しても何も起きない。詳細はApplyBoost()参照。
	bool boost = false;
};

// ImGuiデバッグ表示用に、Carの内部状態をまとめて返すための構造体。
// (別ゲッターを並べるのではなく1回にまとめて計算することで、Forward/Right/Upベクトルなどが
//  フレーム内で複数箇所・別々のタイミングで読んでしまい値がズレる、というバグを防ぐ)
struct CarDebugInfo {
	float throttle = 0.0f;			// このフレームの入力値(呼び出し元からそのまま渡してもらう)
	float steering = 0.0f;
	float speed = 0.0f;			// 水平速度の大きさ
	float forwardSpeed = 0.0f;		// Forward方向への速度(符号付き。前進が正)
	float maxForwardSpeed = 0.0f;
	float maxReverseSpeed = 0.0f;
	float accelPower = 0.0f;
	float turnSpeed = 0.0f;
	float brakePower = 0.0f;
	float lateralGrip = 0.0f;
	bool powersliding = false;
	bool grounded = false;
	bool supersonic = false;		// speedがm_supersonicThreshold以上かどうか
	float penetrationDepth = 0.0f;	// GetMaxPenetrationDepth()の生値(診断用)
	Vector3 penetrationNormal{};	// 同・最深接触の法線(診断用)
	bool canDrive = false;			// Update()で計算したcanDriveのキャッシュ(診断用)
	float angularSpeed = 0.0f;		// 角速度の大きさ[rad/s](診断用)
	Vector3 surfaceNormal{};		// 平滑化済みの走行面法線(診断用)
	Vector3 angularVelocity{};		// 角速度ベクトル(診断用)
	bool doubleJumpAvailable = false;
	float flipTimeoutTimer = -1.0f;
	bool flipping = false;
	bool flipCancelling = false;
	// 直近のドッジ(方向付きフリップ)の診断情報(ヘッドレスRPCのGET_STATE用)。dodgeDeltaは加えた速度(水平のみ)、
	// dodgeForwardYはその時点の車の3D前方向のY成分(ドッジ方向には使っていない=水平に潰した値との比較用)。
	int dodgeCount = 0;
	Vector3 dodgeVelocityBefore{};
	Vector3 dodgeDelta{};
	Vector3 dodgeVelocityAfter{};
	float dodgeForwardY = 0.0f;
	float wheelSteerAngle = 0.0f;		// タイヤの見た目: 前輪の切れ角[rad、+で右]
	float wheelSpinAngle = 0.0f;		// タイヤの見た目: 転がり角[rad]
	bool wheelsDown = false;
	bool wheelsGrounded = false;
	int wheelsTouchingCount = 0;
	bool selfRighting = false;
	float stuckTimer = -1.0f;
	float boostAmount = 0.0f;
	float boostCapacity = 0.0f;
	bool boosting = false;
	float boostRegenTimer = 0.0f;
	float effectiveLateralGrip = 0.0f;
	// ドリフト(パワースライド)の診断(ヘッドレスGET_STATEのcar_steer_scale/car_grip): 前フレームのUpdateで実際に使ったステアのスケールと横グリップ[1/s](走行可能でないフレームは0)。
	float steeringScaleUsed = 0.0f;
	float powerslideAmount = 0.0f;	// パワースライドのアナログ量(0〜1)
	float lateralGripUsed = 0.0f;
	// 後退中のステアの向きの診断(car_steer_dir / car_fwd_speed): 前フレームのUpdateでステア指令に掛けた向き係数(前進+1、後退-1、パワースライド量で+1へ混ぜる)と、その判定に使った前進速度[m/s]。走行可能でないフレームは1と0。
	float steerDirectionUsed = 1.0f;
	float forwardSpeedForSteering = 0.0f;
	// 保険(UpdateSteerDirection)とステア項の上限(ApplySteering)の診断(GET_STATEのcar_steer_ins_count / car_steer_ins_fwd / car_steer_cmd / car_steer_target)
	int steerInsuranceCount = 0;		// 保険が働いた累計回数
	float steerInsuranceLastFwd = 0.0f;	// 直近に保険が働いたときの前進成分[m/s]
	float steerCmd = 0.0f;			// 上限を掛けた後のステア項[rad/s](targetUp軸まわり)
	float steerCmdTarget = 0.0f;		// 上限を掛ける前の目標[rad/s]
	// カーブ先読みFFの診断(Car::ComputeSteerFeedforward参照)。reason: 0=適用 1=レイ外れ 2=法線差が大きすぎる
	// 3=低速 4=不感帯 5=評価していない。countsは理由ごとの累計フレーム数。
	int steerFFReason = 5;
	float steerFFRate = 0.0f;
	float steerFFAngleDeg = 0.0f;
	float steerFFDistance = 0.0f;
	int steerFFCounts[6] = {};
	Vector3 forward{};
	Vector3 right{};
	Vector3 up{};
};

class Car {
public:
	// @param physicsWorld 生成に使う物理ワールド(所有権は持たない)
	// @param spawnPos 初期位置
	void Init(IPhysicsWorld* physicsWorld, const Vector3& spawnPos);
	void Dispose();

	// NOTE(追加): `position`へ`yawRadians`の向きでテレポートさせ、速度/角速度をゼロにし、
	// このクラスが持つ内部状態(ブースト、ジャンプ/フリップ/Self-rightのタイマー、
	// 壁・天井の法線キャッシュなど)を全て初期スポーン時のデフォルトへリセットする
	// -- ゴール後のリスポーン/キックオフ用であり、徐々に動く物理的な移動ではない。
	void ResetTo(const Vector3& position, float yawRadians);

	// ヘッドレスRPCの`SET_VELOCITY`(検証用)。ResetTo直後に呼んで初速を与える。
	void DebugSetVelocity(const Vector3& linearVelocity, const Vector3& angularVelocity);

	// ヘッドレスRPCのSET_TRANSFORM pitch= roll=(検証用)。ResetTo直後に呼び、ヨーを保ったまま車体を傾ける。
	// pitchは機首上げが正[rad]、rollは右側が下がる向きが正[rad]。空中で傾きが保たれるようangularFactorも解除する。
	void DebugSetAttitude(float pitchNoseUpRadians, float rollRadians);

	// ヘッドレスRPCのSET_AUTOROLL(検証用)。オートロールの有効/スロットル必須/角速度減衰/最大角加速度を実行時に切り替える
	// (負の値を渡した項目は変更しない)。
	void DebugSetAutoRoll(int enabled, int requireThrottle, float damping, float torque) {
		if (enabled >= 0) m_autoRollEnabled = (enabled != 0);
		if (requireThrottle >= 0) m_autoRollRequiresThrottle = (requireThrottle != 0);
		if (damping >= 0.0f) m_autoRollDamping = damping;
		if (torque >= 0.0f) m_autoRollTorque = torque;
	}

	// ヘッドレスRPCのSET_FLIP_PARAMS(検証用)。フリップの回転時間[秒]・フリップ専用最大角速度[rad/s]・
	// 終了後のピッチロック時間[秒]を再ビルドなしで切り替える(負の値を渡した項目は変更しない)。
	// ヘッドレスRPCのSET_POWERSLIDE_PARAMS(検証用。負の値は変更しない)。パワースライドの上昇/下降の速さ[1/s]、
	// 速さを削る横摩擦の率K[1/s]とハンドブレーキ全開の横摩擦の係数。ImGuiの保存しない項目と同じ値を、実行時に切り替える。
	void DebugSetPowerslideParams(float riseRate, float fallRate, float latDragRate, float handbrakeLatFactor) {
		if (riseRate >= 0.0f) m_powerslideRiseRate = riseRate;
		if (fallRate >= 0.0f) m_powerslideFallRate = fallRate;
		if (latDragRate >= 0.0f) m_powerslideLatDragRate = latDragRate;
		if (handbrakeLatFactor >= 0.0f) m_powerslideHandbrakeLatFactor = handbrakeLatFactor;
	}
	void DebugSetFlipParams(float duration, float maxAngularSpeed, float pitchLockExtraTime) {
		if (duration >= 0.0f) m_flipDuration = duration;
		if (maxAngularSpeed >= 0.0f) m_flipMaxAngularSpeed = maxAngularSpeed;
		if (pitchLockExtraTime >= 0.0f) m_flipPitchLockExtraTime = pitchLockExtraTime;
	}

	// ヘッドレスRPCのSET_STEER_FF(検証用)。カーブ先読みFFの有効/無効・先読み時間・倍率・先読み距離の上限と、
	// 既存の先読みの「車体の向きの目標へ混ぜる法線の重み」(m_lookAheadBodyWeight)を再ビルドなしで切り替える
	// (負の値を渡した項目は変更しない)。
	void DebugSetSteerFF(int enabled, float lookAheadTime, float gain, float maxDistance, float lookAheadBodyWeight) {
		if (enabled >= 0) m_steerFFEnabled = (enabled != 0);
		if (lookAheadTime >= 0.0f) m_steerFFLookAheadTime = lookAheadTime;
		if (gain >= 0.0f) m_steerFFGain = gain;
		if (maxDistance >= 0.0f) m_steerFFMaxDistance = maxDistance;
		if (lookAheadBodyWeight >= 0.0f) m_lookAheadBodyWeight = lookAheadBodyWeight;
	}

	void Update(float deltaSeconds, const CarInput& input);
	void Draw();
	// 影のパス(system/ShadowMap)から: 深度だけを描く。描く姿勢(リプレイの上書きを含む)は Draw と同じ。モデルが無いときの予備の箱は影を落とさない。
	void DrawShadowCaster() const;

	Vector3 GetPosition() const { return m_transform.pos; }
	Vector3 GetSize() const { return m_size; }

	// 車体色テクスチャの選択(0=黄 1=青 2=赤 3=灰 4=紫。範囲外は丸める)。プレイヤーとボットの色分けに使う。
	void SetModelVariant(int variant) { m_modelVariant = variant < 0 ? 0 : (variant > 4 ? 4 : variant); }

	// 現在のYaw(ラジアン、ワールド空間)。追従カメラが車の回転に合わせてオフセットを
	// 回転させ、常に車の後ろに追従できるようにするために使う。
	float GetYaw() const { return m_transform.rot.y; }

	// NOTE(追加): 直近のUpdate()呼び出し時点で、車体が何らかの面(床/壁/天井)の上を
	// 走行中かどうか(空中/転倒中ではないか)。追従カメラのような呼び出し元が、「車の
	// 向きに追従する」(接地時)と「車の回転には反応しない」(空中、フリップ中など)を
	// 区別したい場合に使う想定 -- 実際のロケットリーグ自身のカメラも、エアリアル中は
	// 車体と一緒に回転せず安定した状態を保つ。
	bool CanDrive() const { return m_lastCanDrive; }
	// 外から打ち上げられた(ゴールの爆風)ことを伝える。次の Update から、地上ジャンプの直後と同じ長さ(約0.3秒)だけ地上の扱い
	// (面から離れる速度の除去・横方向のグリップ・惰行のブレーキ・前進/後退の速度の切り詰め・ばねと押し付け力)を止め、足した速度で
	// 地面から離れられるようにする。物理の式は変えない。ジャンプとしては扱わない(出来事・2段目のジャンプ・フリップの時間には触れない)。
	void NotifyLaunched() { m_launchTimer = 0.0f; }
	bool IsLaunchSuppressing() const { return m_launchTimer >= 0.0f; }	// 検証用(GET_GOAL_BLAST)
	int GetLastWheelsGroundedCount() const { return m_lastWheelsGroundedCount; }	// 直近の Update で接地していた車輪の本数(検証用。GET_GOAL_BLAST)
	// 空中の回転の減衰の割合[1/秒](x=ピッチ・y=ヨー・z=ロール。入力が無いときの値。ApplyAirControl と同じ値)。読み取りだけ(2026-11-22。
	// ゴールの爆風で車体を傾ける回転の速さを「傾けたい角度 × 減衰の割合」で求めるため。GoalBlast::TiltAngularVelocity)。
	Vector3 GetAirControlDamping() const { return Vector3(m_airPitchDamping, m_airYawDamping, m_airRollDamping); }

	// フリップ/ドッジ中かどうか(ApplyFlip/m_flipTimer参照)。デバッグ表示(CarDebugInfo::flipping)
	// から参照される。
	bool IsFlipping() const { return m_flipTimer >= 0.0f; }

	// NOTE(追加): 直近のUpdate()呼び出し時点での、車体の本当の(水平面に潰していない)
	// forward/right/up基底。追従カメラ向けに追加した: 実際のロケットリーグのカメラは、
	// 壁・天井を走行中は(床基準のYawだけでなく)車体の実際の向きに合わせてロールする
	// ため、呼び出し側はこれをCameraChase::SetTargetOrientationBasis()へ渡す想定
	// -- GetYaw()と同様CanDrive()でゲートしており、純粋に空中/転倒中はカメラが車体の
	// 回転に合わせてロールしないようにしている。
	Vector3 GetTrueForward() const { return m_lastTrueForward; }
	Vector3 GetTrueRight() const { return m_lastTrueRight; }
	Vector3 GetTrueUp() const { return m_lastTrueUp; }

	// 車体中心から「ワールド」下方向へ短いレイを飛ばし、m_groundCheckDistance以内で
	// 地面に当たればtrue。あくまで「車体がだいたい地面の近くにいるか」という大まかな
	// 判定であり、実際にタイヤが正しく接地しているかどうかまでは見ていない
	// (それが必要な場面ではAreWheelsGrounded()を使う。詳細は.cppのコメント参照)。
	// 裏返って着地した場合でもこちらはtrueになりうるので、Self-rightの発動条件
	// (ApplyJump参照)にはこちらを使っている。
	bool IsGrounded() const;

	// NOTE: 4輪独立レイキャストによる、より厳密な接地判定。実際のタイヤ位置(実車の
	// ホイールベースに近い、車体の四隅より内側の位置。GetWheelLocalOffsets()参照)
	// それぞれから「車体ローカル」の下方向へ短いレイを飛ばし、4輪すべてが地面に当たって
	// いればtrue。実際のロケットリーグでは4輪すべてが接地して初めて「グリップ走行」
	// 「ジャンプ・フリップ権の回復」が発生し、角(エッジ)や側面・屋根が触れているだけの
	// 状態、あるいは1〜2輪しか触れていない状態は「単に滑っている」扱いになる。以前は
	// 中心からの1本のレイだけで判定していたため、車体の角がわずかに地面へ触れただけでも
	// 走行可能な接地状態と誤判定してしまっていた。
	bool AreWheelsGrounded() const;

	// AreWheelsGrounded()が内部で使う、4輪のうち何輪が実際に地面へ当たっているか(0〜4)。
	// デバッグ表示でも使うため公開している。
	//
	// NOTE(追加): outSurfaceNormalが渡されており、かつ少なくとも1輪のレイが何かに
	// 当たった場合、そこには現在タイヤが触れている面の法線(正規化済み、当たった輪の数で
	// 平均)が書き込まれる。これにより、走行判定を「床」限定から「実際にタイヤが乗って
	// いるどんな面か」へ一般化できる -- Update()での使い方を参照(IsWheelsDown/
	// ApplySteeringの目標、forward/rightをどの平面へ潰すか)。何も当たらなかった場合は
	// 一切書き換えないため、呼び出し側は呼び出し前に妥当なデフォルト値(ワールドUp)を
	// あらかじめ設定しておくこと。
	int CountWheelsGrounded(Vector3* outSurfaceNormal = nullptr) const;

	// 速度ベクトルが現在「揃っている」面法線(吸着処理と先読み回頭の共通の基準)。
	// 計測した面法線へ毎フレーム更新される(吸着の回転は削除済み)。先読み回頭が速度を回した分だけこれも回し、
	// 同じ面の変化に対して二重に速度を回さないようにしている。
	Vector3 m_adhesionRefNormal = Vector3(0.0f, 1.0f, 0.0f);

	// デバッグ表示用: 物理ワールドから直接取得した現在の水平線形速度
	Vector3 GetVelocity() const {
		return (m_physicsWorld && m_body != INVALID_RIGID_BODY)
			? m_physicsWorld->GetLinearVelocity(m_body)
			: Vector3::Zero;
	}

	// NOTE(追加・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応): 車の
	// 角速度。デバッグ可視化(Contact Point Velocity = carVelocity + carAngularVelocity ×
	// (接触点 - 車の中心)の表示用)に使う。
	Vector3 GetAngularVelocity() const {
		return (m_physicsWorld && m_body != INVALID_RIGID_BODY)
			? m_physicsWorld->GetAngularVelocity(m_body)
			: Vector3::Zero;
	}

	// パワースライドのアナログ量(0〜1。m_powerslideAmountのコメント参照)。ドリフト中のCarCam(CameraChase::SetTargetDrift)へ渡す。
	float GetPowerslideAmount() const { return m_powerslideAmount; }

	// 地上のステア指令に掛けた向き(前進+1、後退-1。前フレームのUpdateで使った値。空中・走行不可は+1)。
	// 後退中は車がステア入力と逆に回るので、前進を前提にステアを出すBotAIは、これを掛けて打ち消す(BotAI::Update)。読み取り専用。
	float GetSteerDirection() const { return m_lastSteerDirection; }

	// ブーストエフェクト(effects/defs/BoostEffect)向けの読み取り専用の窓口。このクラスはエフェクトを知らない。
	// IsBoosting: 推力が実際にかかった(ブーストを押していて燃料がある、または最低持続時間の間。2026-11-10以降)。残量0で押しているだけならfalse。
	// GetRotation: 描画に使っているのと同じ車の姿勢(物理の回転)。
	bool IsBoosting() const { return m_boosting; }
	// 実際に効いている無限ブーストか。ApplyBoost()とブーストメーター(hud/BoostMeterHud)が読む。読み取り専用。
	// 優先順位: ①デバッグ上書き(RPC SET_BOOST。-1=なし/0=有限/1=無限) ②有限に強制(ボット戦。保存しない) ③m_unlimitedBoost(Car.iniの設定)。
	// m_unlimitedBoost自体は①②では書き換えない(Tune::で保存する値なので、モードやデバッグでCar.iniが変わらないように)。
	bool IsUnlimitedBoost() const {
		if (m_debugUnlimitedOverride >= 0) return m_debugUnlimitedOverride != 0;
		return m_unlimitedBoost && !m_forceFiniteBoost;
	}
	// ボット戦(VsBot)では無限ブーストを使わない(ArenaScene::init/SetBotEnabledがモードに合わせて指定する)。保存しない実行時の状態。
	void SetForceFiniteBoost(bool force) { m_forceFiniteBoost = force; }
	bool IsForceFiniteBoost() const { return m_forceFiniteBoost; }
	int GetDebugUnlimitedOverride() const { return m_debugUnlimitedOverride; }
	// ヘッドレス/--rpcのRPC SET_BOOST(検証用)。残量(0〜容量にクランプ)を設定する。
	// 残量の回復までの待ち(m_boostRegenTimer)と使い切りのラッチも戻すので、設定直後の約m_boostRegenDelay秒は残量が保たれる。
	// このコマンドを送らない限り呼ばれない(ゲームの挙動は変わらない)。
	void DebugSetBoost(float amount) {
		m_boostAmount = std::clamp(amount, 0.0f, m_boostCapacity);
		m_boostRegenTimer = 0.0f;
		m_boostExhausted = false;
	}
	// ブーストパッド(gameplay/BoostPads。2026-11-28)とキックオフの所持量のための窓口。物理には触れない。
	// GetBoostAmount/GetBoostCapacity: 今の残量と容量(読むだけ)。
	// AddBoost: 残量に足して容量で頭打ちにする(パッドを取ったとき。RocketSim の RS_MIN(boost + amount, BOOST_MAX) と同じ)。
	// SetBoostAmount: 残量を決める(ボット戦のキックオフの 100/3。回復の待ちと使い切りのラッチも戻す。DebugSetBoost と同じ扱い)。
	// SetBoostRegenEnabled: 自然回復(m_boostRegenDelay 秒後から m_boostRegenRate)を使うか。実行時だけの状態で、Car.ini は書き換えない。
	//   既定は真(今までと同じ)。ボット戦では ArenaScene が毎フレーム、ブーストパッドの設定(BoostPads の RegenInMatch。既定オフ)に合わせて指定する。
	float GetBoostAmount() const { return m_boostAmount; }
	float GetBoostCapacity() const { return m_boostCapacity; }
	void AddBoost(float amount) { m_boostAmount = std::min(m_boostCapacity, m_boostAmount + amount); }
	void SetBoostAmount(float amount) { DebugSetBoost(amount); }
	void SetBoostRegenEnabled(bool enabled) { m_boostRegenEnabled = enabled; }
	bool IsBoostRegenEnabled() const { return m_boostRegenEnabled; }
	// SET_BOOSTのunlimited=。-1=上書きなし(モードとCar.iniの設定に従う)/0=有限/1=無限。強制フラグより優先。
	void DebugSetUnlimitedOverride(int overrideValue) { m_debugUnlimitedOverride = overrideValue < 0 ? -1 : (overrideValue != 0 ? 1 : 0); }
	// 検証用の読み取り(GET_STATEのcar_boost_hold/_btn/_time)。HeldWithFuel=ボタンを押していて燃料がある(ブースト中のスロットル+1の条件)、
	// BoostButton=今フレームのブーストのボタン、BoostingTime=今回の連続したブーストの経過秒(最低持続時間の判定に使う。止まると0)。
	bool IsBoostHeldWithFuel() const { return m_boostHeldWithFuel; }
	bool GetBoostButton() const { return m_boostButtonLast; }
	float GetBoostingTime() const { return m_boostingTime; }
	Quaternion GetRotation() const { return m_rotation; }
	// 円錐の炎(Draw()の予備の見た目)を描くか。既定true=従来どおり。ArenaSceneが、別の炎(BoostEffectの炎の芯)を
	// 描ける間だけfalseにする。このクラスはBoostEffectを知らず、描く/描かないを外から指定されるだけ。
	void SetDrawConeFlame(bool draw) { m_drawConeFlame = draw; }
	// リプレイ(⑧ gameplay/GoalReplay)用の描画の上書き。設定されている間だけ Draw() が渡された値(位置・向き・車輪の角度・ブーストの有無)で描く。
	// 見た目だけで、物理の剛体・GetPosition()などの値・Update()には一切影響しない。ArenaScene がリプレイの間だけ設定する。
	void SetDrawOverride(const GoalReplay::CarPose& pose) { m_drawOverridePose = pose; m_hasDrawOverride = true; }
	void ClearDrawOverride() { m_hasDrawOverride = false; }
	bool HasDrawOverride() const { return m_hasDrawOverride; }
	// リプレイの記録用: 今の描画に使う値の写し(読むだけ。レイキャストなどの計算はしない)。
	GoalReplay::CarPose MakeReplayPose() const {
		GoalReplay::CarPose p;
		p.position = m_transform.pos;
		p.rotation = m_rotation;
		p.velocity = GetVelocity();
		p.wheelSteer = m_wheelSteerAngle;
		p.wheelSpin = m_wheelSpinAngle;
		p.boosting = m_boosting;
		p.canDrive = m_lastCanDrive;
		return p;
	}
	// 超音速の開始速度[m/s](m_supersonicThreshold)。読み取り専用。BoostEffectの超音速の筋が、Carと同じ値を使うために読む
	// (CarDebugInfo::supersonicは水平速度だけの判定で、BoostEffectは3Dの速さで自前に判定する)。
	float GetSupersonicThreshold() const { return m_supersonicThreshold; }

	// NOTE(追加): この車の剛体ハンドル(物理ワールドへの問い合わせ用)。
	RigidBodyHandle GetBodyHandle() const { return m_body; }

	// ImGuiデバッグ表示用。呼び出し側がUpdate()に渡したCarInputをそのまま渡してもらう想定。
	// (Car自身は「直前の入力値」を保持しない。保持用メンバを増やさないことで、
	//  「更新し忘れた古い入力値が残ったままになる」類のバグを避けている)
	CarDebugInfo GetDebugInfo(const CarInput& lastInput) const;

	// フリップ/ダブルジャンプの権利が空中で失効するまでの猶予時間(秒)。ImGui等からの
	// 実行時調整用に公開している(ApplyJump/Updateのタイマー処理参照)。
	float GetFlipTimeoutDuration() const { return m_flipTimeoutDuration; }
	void SetFlipTimeoutDuration(float seconds) { m_flipTimeoutDuration = seconds; }

	// NOTE(追加): Phase 6 エアロール、ボールカム基準の入力。デフォルトでは
	// ApplyAirControl()はthrottle/steering/airRollを車体自身の本当のforward/right/up
	// 基準で解釈するが、実際のロケットリーグはボールカム中、空中入力を「カメラ」基準に
	// 読み替える。これにより、車体が実際にどちらを向いていても、「上」を押せば画面上で
	// 常に鼻先が上を向くようにピッチする(フリースタイル/エアドリブルではボールカムが
	// 標準であり、これが重要になる)。呼び出し側(ArenaScene)はボールカム中、カメラ自身の
	// forward/right/upを計算してUpdate()の前に毎フレームこれを呼ぶ。
	// ClearAirControlReferenceFrame()(あるいは単にこれを呼ばないこと)により、
	// 例えばカーカム中は車体自身の軸へフォールバックする。
	void SetAirControlReferenceFrame(const Vector3& forward, const Vector3& right, const Vector3& up) {
		m_airControlReferenceForward = forward;
		m_airControlReferenceRight = right;
		m_airControlReferenceUp = up;
		m_hasAirControlReferenceFrame = true;
	}
	void ClearAirControlReferenceFrame() { m_hasAirControlReferenceFrame = false; }

	// NOTE(追加): 質量・ブースト加速度・ジャンプ速度など、このファイル下部にまとまっている
	// 「チューニング値」を、ImGuiのスライダーとして1画面にまとめて描画し、その場で
	// 直接書き換えられるようにする(デバッグ実行中に何度も再ビルドせず調整できるように、
	// という要望を受けて追加)。private:なメンバーへ直接アクセスする必要があるため、
	// 個々のgetter/setterを大量に公開するのではなく、Car自身のメンバー関数として実装している
	// (実装はCar.cpp、呼び出し側はArenaSceneのデバッグパネルからDebugビルド限定で呼ぶ想定)。
	// m_massだけは特別扱い: 値を書き換えた際にIPhysicsWorld::SetMass()も呼び、Bullet側の
	// 実際の質量・慣性テンソルまで連動して更新する(呼ばないと、Car側は新しい質量のつもりで
	// 力を計算するのに、Bullet側が古い質量のまま加速度を計算してしまい、挙動が食い違う)。
	void DrawTuningUI();

private:
	// サスペンションと接地判定のレイの出発点(車体中心からのローカル位置)。車種(CarType.h)の車輪接続点。
	// 並び順は 0=右前, 1=左前, 2=右後, 3=左後。高さは車体中心(レイは車体中心の高さから真下へ出る)。
	// フォールバックのタイヤ描画(モデルが読めないとき)もこの位置に描く。
	void GetSuspensionRayOffsets(Vector3 offsets[4]) const;

	// Forward軸(車体ローカルZ+)方向の速度成分(符号付き)を計算する。
	//
	// NOTE(修正): surfaceNormalを追加 -- 以前は「ワールドY成分をゼロにし、残りをforwardと
	// 内積する」という処理をハードコードしていたが、壁/天井走行への一般化(Update()参照)
	// によって水平ではない`forward`が渡されるようになった途端、これは気づかれないまま
	// 誤った結果を返すようになっていた。現在は常にワールドYではなく、surfaceNormalに
	// 沿った成分を除去するようにした(床の上ではワールドUpになり、それ以外の面へも
	// 一般化される)。これはUpdate()内でforward/right自体が現在どう潰されているかと
	// 整合している。床の上では挙動を変えない、完全なno-op変更。
	float ComputeForwardSpeed(const Vector3& velocity, const Vector3& forward, const Vector3& surfaceNormal) const;
	// 地上のステア指令に掛ける向き(前進+1、後退-1)を更新して返す。条件・理由はCar.cppのコメント参照。
	float UpdateSteerDirection(float forwardSpeed);
	// 向きを更新できる前進成分の窓[m/s](絶対値がこれ未満)と、窓内での符号判定の不感帯[m/s]。
	static constexpr float kSteerDirectionWindow = 0.4f;
	static constexpr float kSteerDirectionDeadband = 0.1f;
	bool m_steerReversed = false;	// 後退中のステアの向きの状態(UpdateSteerDirection)。ResetToでfalseに戻す
	float m_lastSteerFwdSign = 1.0f;	// UpdateSteerDirectionが受け取った、最後に0でなかった前進成分の符号(+1/-1。符号の通過の検出用)。初期値と、ResetToで戻す値は+1(向きの初期状態=前進と同じ)
	bool m_powerslideHeld = false;	// このフレームのパワースライドのボタン入力(Updateで設定。向きの凍結の判定用。量m_powerslideAmountは離した後0.5秒かけて下がる)
	// 保険: パワースライドのボタンを押していない間に、前進成分の符号が向き(m_steerReversed)と食い違い、絶対値がkSteerInsuranceMinSpeed以上の状態が
	// kSteerInsuranceFrames フレーム(評価したフレームで連続)続いたら、向きを前進成分の符号に合わせる(UpdateSteerDirection)。
	static constexpr int kSteerInsuranceFrames = 10;
	static constexpr float kSteerInsuranceMinSpeed = 0.4f;
	int m_steerMismatchFrames = 0;
	int m_steerInsuranceFireCount = 0;			// 診断: 保険が働いた累計回数(ResetToでは戻さない)
	float m_steerInsuranceLastFwd = 0.0f;		// 診断: 直近に保険が働いたときの前進成分
	// ステア項(入力×m_turnSpeed×スケール)の変化量の上限(ApplySteering。本家の旋回の慣性に合わせる。経緯はdocs/experiments/steering/README.md)。
	float m_steerYawAccel = 30.0f;				// 通常の上限[rad/s^2](0以下=上限なし)。ゲームのフレームごとに 上限*dt で掛ける(物理の1/120秒ステップごとではない)
	float m_steerPsYawAccel = 4.0f;				// パワースライド量1のときの上限[rad/s^2]。量(0〜1)で通常の上限との間を混ぜる(既定4=本家の動画のカメラの回る加速度の中央値)
	float m_steerCmd = 0.0f;					// 上限を掛けた後のステア項(targetUp軸まわりの角速度[rad/s])。地上のステア分岐を通るたびに更新する
	float m_steerCmdTarget = 0.0f;				// 診断: 直近の上限を掛ける前の目標[rad/s]
	bool m_steerCmdValid = false;			// 前フレームに地上のステア分岐で更新したか(偽なら次回は目標へ直接設定=着地の最初の1フレームは制限しない)。ResetToと、分岐を通らないフレームで偽にする

	// 前後移動の力積を加える(ブレーキ・coast drag・現在のForward速度からの算出は全てここ)。
	// throttleInputは「実効スロットル」: Update()が、このフレームApplyBoost()が実際に推力を加えたときは+1(RocketSimの
	// realThrottle=1。後退の入力より優先)、そうでなければ入力のスロットルをそのまま渡す。
	// NOTE(追加・RL型サスペンション): 4輪それぞれのレイ(GetWheelLocalOffsets参照)から、ばね・ダンパーの
	// 力(路面法線方向)と、路面へ押し付けるスティッキーフォースを剛体の重心へインパルスとして加える。
	// 詳細はCar.cppの実装とm_suspension*/m_sticky*のコメント参照。
	void ApplySuspension(float deltaSeconds);

	// カーブ(床-壁-天井のランプ)へ高速で進入/降下するとき、車体先端が面に衝突する前に、
	// 進行方向の先へ飛ばしたレイで当たる面を検出し、速度をその面に沿うよう(速さは変えずに)
	// 少しずつ回す。詳細はCar.cppのUpdate()内の吸着処理のNOTE参照。
	void ApplyLookAheadDeflection(float deltaSeconds);
	float m_lookAheadDistance = 1.2f;	// 先読みレイの出発点からこの距離(m)までを先読みする
	float m_lookAheadGain = 1.0f;		// 衝突までの時間に対する回頭の速さの倍率
	// 車体の向きの目標へ、先読みで見つけた面の法線を混ぜる重み(0で無効)。
	// 段階B(2026-10-24): 0.75 -> 1.0。Breakoutにしたあと、先読みレイの出発点を段階1の位置関係へ合わせた(下の2つ)うえで、
	// ライド(壁->天井、ヘッドレスの66走行)の車輪が浮くフレームが段階1並み(110->102)になり、車体の向きの目標の遅れが縮む。README「段階B」参照。
	float m_lookAheadBodyWeight = 1.0f;
	// 先読みレイの出発点(段階B、2026-10-24)。以前は「当たり判定の前端(半長さ)から、走行面側へ車高の1/4」だった。Breakoutは当たり判定が低く長いので、
	// 同じ式だと出発点が前へ0.08m・面に0.066m近づき、ランプの継ぎ目を見つけるのが遅れて車体が先に回りすぎる(車輪が浮く)。
	// 段階1(Octane相当)の位置関係を保つ: 前輪の位置からさらに前へ0.216m(旧: 当たり判定の前端0.590m - 前輪0.374m)、走行面からの高さ0.276m(旧: 静止高さ0.366m - 車高の1/4=0.090m)。
	// 本家の値(当たり判定・車輪位置)は変えず、このゲーム側の補正の位置だけを合わせている。
	float m_lookAheadOriginAheadOfFrontWheel = 0.216f;
	float m_lookAheadRayHeight = 0.276f;
	Vector3 m_lookAheadNormal = Vector3::Zero;	// 今フレーム先読みで見つけた面の法線(見つからなければゼロ)
	float m_lookAheadMinSpeed = 4.0f;	// これ未満の速度では先読みしない

	// カーブ先読みフィードフォワード(ComputeSteerFeedforwardのコメント参照)。Tune::で調整・保存できる。
	// ボット車は保存済みのCar設定を使わないので、ここのコード上の既定値がボットにも使われる。
	// 既定値の根拠(docs/experiments/curve_lag/README.md、ステップ1の掃引と案Aの速度計測): 14m/sでは倍率0.5なら
	// 先読み0.02〜0.08秒のどれでも事故(速度落ち1m/s超)が消える。0.015秒は短すぎて壁面1枚(約0.126m)に収まりばらつく。
	// 0.03秒は真の先行が最小(約-5度)。実測の進入速度13〜23m/sの10車線で、FFなしより平均で悪くなる速度は無く
	// (平均の速度落き 13.4m/s:3.32->0.88、17.4:5.47->0.85、18.9:7.15->1.73、21.1:6.68->5.13、23.0:7.83->3.89)、
	// 効果が最小なのは約21m/s。そのため有効を既定とする。
	bool m_steerFFEnabled = true;			// 比較実験用の有効/無効
	float m_steerFFLookAheadTime = 0.03f;		// 先読み時間[秒]
	float m_steerFFMaxDistance = 0.8f;		// 先読み距離の上限[m](凹んだカーブでは先の面が接線から d^2/(2R) 上にあるため)
	float m_steerFFGain = 0.5f;			// FFの倍率
	float m_steerFFMinSpeed = 3.0f;		// これ未満の接線速度ではFF=0[m/s]
	float m_steerFFMaxAngleDeg = 60.0f;		// 法線の差がこれを超えたらFF=0[deg]
	float m_steerFFDeadZoneDeg = 0.5f;		// 法線の差がこれ未満ならFF=0[deg]
	float m_steerFFRayLift = 0.6f;		// レイの始点を現在の面の法線方向へ持ち上げる量[m](車体中心の約0.19m上に加算)
	float m_steerFFRayLength = 1.5f;		// レイの長さ[m]
	// 診断(今フレームの結果と、理由ごとの累計フレーム数。GET_STATEのcar_ff_*)
	int m_steerFFReason = 5;
	float m_steerFFRate = 0.0f;			// 横軸まわりの角速度成分(符号付き、倍率込み)[rad/s]
	float m_steerFFAngleDeg = 0.0f;		// 現在の面と先の面の法線の角度差[deg]
	float m_steerFFDistance = 0.0f;		// 実際の先読み距離[m]
	int m_steerFFCounts[6] = {};

	// coastDragScaleは面の垂直抗力に相当する係数(0〜1、Update()で面法線のワールドUp成分から
	// 算出)。コーストドラッグは転がり抵抗であり垂直抗力に比例するべきなので、急斜面・壁では
	// ほぼ0にして、車がその場に「固定」されず重力で滑り降りられるようにする。
	// パワースライドのボタンを押している間(m_powerslideHeld)は、惰行の減速も逆入力のブレーキも掛けない(逆入力は逆向きの駆動として効く)。
	// 本家の駆動力の係数(縦摩擦の係数0.5〜0.9)は掛けない(2026-11-11に実機で比べて決定。docs/experiments/powerslide_drive/README.md 9章)。
	void ApplyThrottle(float deltaSeconds, float throttleInput, const Vector3& forward, float currentForwardSpeed, float coastDragScale, float coastAcrossScale = 0.0f);	// coastAcrossScale: m_downhillSlipWeightの上のコメント参照

	// Phase 4 ブースト。throttle入力とは無関係に、車体が向いている実際の方向(`forward`は
	// ここでは水平面に潰していない値を渡す想定)へ推進力を加える。推進自体は地上・空中
	// どちらでも動作する(canDriveのゲーティングを受けない。ApplyThrottle等とは別枠で
	// Update()から毎フレーム呼ばれる)。燃料(m_boostAmount)を消費し、m_boostMaxSpeedに
	// 達したらそれ以上は加速しない。戻り値は「このフレーム推力がかかったか」(燃料切れで何もしなかった場合はfalse。
	// ボタンを離した後の最低持続時間の間もtrue)。速度の修正(2026-10-24)以降、地上のクランプ上限はブーストの有無によらず
	// 常にm_boostMaxSpeedなので、戻り値はm_boosting(炎・コースト抜き)にだけ使う。
	// 最低持続時間(2026-11-10。RocketSimの`Car::_UpdateBoost`と同じ規則): 推力がかかったフレームの時間をm_boostingTimeに足し、ボタンを離しても
	// m_boostingTime < kBoostMinTimeの間は(残量が0より大きければ)推力・消費を続ける。押し直しは同じ持続の続き(m_boostingTimeはリセットしない)。
	// スロットル+1(Update()のeffectiveThrottle)の条件は戻り値ではなくm_boostHeldWithFuel(ボタンを押していて燃料がある。持続中のフレームは含まない)。
	// `canDrive`はブースト消費には無関係(空中でも使える)だが、未使用状態でのゲージ回復
	// (m_boostRegenDelay/m_boostRegenRate参照)には使う: 「地上にいる」条件として。
	bool ApplyBoost(float deltaSeconds, bool boostHeld, const Vector3& forward, bool canDrive);

	// Forward方向を軸に前進/後退それぞれの最高速度でクランプする(Right方向は変更しない)。
	// `maxForwardSpeed`は呼び出し側が渡す(速度の修正以降は常にm_boostMaxSpeed=車全体の最高速。
	// ブーストを離した瞬間に14.1m/sへ切り詰める挙動はやめた)。
	//
	// NOTE(修正): surfaceNormalを追加。理由・修正内容は上のComputeForwardSpeedと同じ
	// -- Forward/Rightへの分解、速度の再構成のどちらも、常にワールドXZ平面ではなく
	// surfaceNormalに接する平面上で行うようにした。
	void ClampForwardSpeed(const Vector3& forward, const Vector3& right, float maxForwardSpeed, const Vector3& surfaceNormal);

	// 車全体の速度の大きさ(3D)をm_boostMaxSpeedで頭打ちにする(地上・空中を問わず毎フレーム。RocketSimの`Car::_FinishPhysicsTick`、Car.cpp:195-196)。
	void ClampTotalSpeed();

	// 毎フレーム横方向(Right軸)の速度をゼロへ向けて減衰させることで、タイヤのグリップを
	// 再現する。これがないと、ステアリングは車体の向き(Yaw角速度)を回すだけで、実際の
	// 速度ベクトルには一切影響しない。ApplyThrottleの力積はその瞬間のForwardベクトルに
	// 沿って加えられるため、旋回中は以前の速度が古い向きのまま残り、車体が今向いている
	// 方向とは違う方向へ滑って見えてしまう。それを防ぐための処理。
	// Phase 5 パワースライド: `powersliding`がtrueの間は、m_lateralGripの代わりに
	// m_lateralGrip * m_powerslideGripMultiplierを使うことで、横方向の勢いを大きく残し、
	// 視覚的にドリフトしているように見せる。
	//
	// NOTE(修正): surfaceNormalを追加。理由・修正内容は上のComputeForwardSpeedと同じ
	// -- 速度・方向の計測、速度の再構成のどちらも、常にワールドXZ平面ではなく
	// surfaceNormalに接する平面上で行うようにした。
	// powerslideAmount(0〜1)は、パワースライドのアナログ量(m_powerslideAmount。0=通常のグリップ、1=m_powerslideGripMultiplierの割合だけ残す。間は線形)。
	void ApplyLateralGrip(float deltaSeconds, const Vector3& forward, const Vector3& right, float powerslideAmount, const Vector3& surfaceNormal);

	// Phase 3 可変高さジャンプ・ダブルジャンプ・フリップ/ドッジ、および Phase 6
	// 裏返って着地した際のSelf-rightをまとめて処理する。`up`は車体のローカルUp(水平面に
	// 潰していない、実際の向き)で、Self-rightの回転軸を計算するのに使う。詳細は.cpp参照。
	void ApplyJump(const CarInput& input, float deltaSeconds, const Vector3& forward, const Vector3& right, const Vector3& up);

	// フリップ/ドッジ。ApplyJump()内でダブルジャンプが発動する瞬間に方向入力(aerialPitch/steering)が
	// あると、単なるダブルジャンプの代わりに始まる。ダッシュ(水平速度の加算)はApplyJump内で一度だけ、
	// 回転(ピッチ/ロールの角加速度、m_flipDuration秒)とキャンセルはこの関数が毎フレーム担当する。
	// m_flipTimerが有効な間は毎フレーム呼ばれ、Update()側はApplySteering()/ApplyAirControl()をスキップ
	// する。input(aerialPitch)はフリップキャンセル判定(開始時の前後方向と逆向きか)に使う。
	void ApplyFlip(float deltaSeconds, const CarInput& input);

	// タイヤの見た目(切れ角と転がり)の更新。Update()の最後に毎フレーム呼ぶ。m_wheelSteerVisualEnabled等の説明参照。
	void UpdateWheelVisuals(float deltaSeconds, const CarInput& input, bool canDrive);

	// NOTE(追加・調査「フリップ後の着地が難しい」対応): RocketSimのCar::_UpdateAutoRoll相当。車輪が走行可能な状態で
	// 接地していない(空中/1輪だけ接地/横倒し・逆さで車体だけが接触)間、スロットル(またはブースト)を入れていると、
	// 車体のUpを接地面の法線へ揃える角加速度(最大m_autoRollTorque[rad/s^2]、傾きが大きいほど強い)と、面へ向かう
	// わずかな力を加える。RLで多少斜め/横向きで着地してもすぐ起き上がれる主な理由。接地面の法線は、車輪が接触していれば
	// 車輪の計測値、無ければ車体とアリーナの接触法線(IPhysicsWorld::GetRecentCarWorldContact)を使う。
	void ApplyAutoRoll(float deltaSeconds, const CarInput& input, int wheelsGroundedCount, const Vector3& wheelSurfaceNormal);

	// フリップが始まってからの短い期間、true(ApplyFlip/m_flipTimer参照)。Update()は
	// これを見て、フリップ自身の回転が終わるまで通常のステアリングをスキップする。
	// (公開版はpublicセクションのIsFlipping()。CanDrive()の隣を参照)

	// Phase 6 エアロール / WheelsDown判定。車体のローカルUp軸がreferenceUpにどれだけ
	// 近いか(m_wheelsDownThreshold参照)を見て、タイヤが機能する向きにあるかどうかを
	// 判定する。Update()はこれをIsGrounded()と組み合わせて地上操作の可否を決め、また
	// 回転制御をApplySteering()にするかApplyAirControl()にするかもこれで判断する。
	//
	// NOTE(追加): referenceUpは以前ワールドUpに固定でハードコードされており、そのせいで
	// 壁や天井を走行中は(その面の法線はワールドUpとは全く異なるため)これが常にfalseに
	// なってしまい、どうやっても壁走行を構造的にブロックしていた。現在は呼び出し側が
	// その時点で実際に関係する「up」を渡すようにしている: Update()のcanDriveゲートは
	// CountWheelsGrounded()から得た実測の面法線を渡す(どんな面へも一般化される)一方、
	// ApplyJumpのジャンプ起点のSelf-right判定は意図的にワールドUpを渡し続けている(その
	// 判定は「車がどの面に触れているか」ではなく「車が崩れた姿勢で着地したか」という、
	// ワールド基準の概念だから)。
	bool IsWheelsDown(const Vector3& referenceUp) const;

	// Phase 6 エアロール。地上で運転できない状態(空中にいる、または接地しているが
	// WheelsDownがfalse)かつフリップ/Self-right中でない時に有効になる、フル3軸の
	// 空中回転操作。実際のロケットリーグの空中操作方式に合わせている: 前後入力
	// (throttle)は常にピッチ(車体ローカルRight軸周りの回転)として働く。左右入力
	// (steering)は通常ヨー(ローカルUp軸周り)だが、input.airRoll(通常エアロール/
	// スティック型)を押している間はロール(ローカルForward軸周り)に「切り替わる」。
	// それとは別に、input.directionalAirRollLeft/Right(方向付きエアロール/ボタン型、
	// DAR)は、steeringとは完全に独立した一定速度のロールをForward軸周りに常時「加える」
	// (切り替えではなく加算)。これにより、DARを使えばピッチ・ヨー・ロールを完全に同時
	// 入力できる(3軸)。`grounded`は「接地して転倒からの自然な復帰を待っている状態
	// (入力が無ければ重力・接触による回転を邪魔しない)」と「純粋に空中にいる状態
	// (入力が無くても明示的に角速度0を指定し、離せば即座に回転が止まるようにする)」を
	// 区別するために使う。詳細は.cpp参照。
	void ApplyAirControl(const CarInput& input, const Vector3& forward, const Vector3& right, const Vector3& up, bool grounded, float deltaSeconds);

	// Self-right。(1)接地しているがWheelsDownがfalse(屋根や側面で止まっている)状態で
	// ジャンプが押された時にApplyJump()から、または(2)自動スタック検知(Update()内、
	// m_stuckTimer参照)から開始される。その瞬間の車体の傾きから計算した軸
	// (m_selfRightAxis)周りに回転させ、IsWheelsDown()がtrueに戻った瞬間に自動で停止する
	// (安全装置としてm_selfRightMaxDurationでも打ち切る)。常に固定時間回り切る
	// ApplyFlip()とは異なり、「起き上がった時点で止まる」という点が特徴。
	void ApplySelfRight(float deltaSeconds);

	// Self-right開始処理(軸の計算とm_selfRightAxis/m_selfRightTimerの設定、少し浮かせる
	// 縦方向の初速)をまとめたもの。ApplyJump()のジャンプ起動と、Update()の自動スタック
	// 検知の両方から呼ばれる共通処理。
	void StartSelfRight(const Vector3& forward, const Vector3& up);

	// Self-rightが進行中の間、true(ApplySelfRight/m_selfRightTimer参照)。Update()は
	// 通常のステアリングや空中操作より、これを優先して扱う。
	bool IsSelfRighting() const { return m_selfRightTimer >= 0.0f; }

	// Forward速度から、旋回入力にかけるスケール係数(0〜1)を求める。
	// 停止付近では少しずつ・高速域では1.0・高速域では再び小さくなることで、
	// 「停止したその場でも回転させたい」ことと「高速では曲がりにくくなる」を1つの曲線で表現する。
	float ComputeSteeringScale(float forwardSpeed) const;

	// 従来の速度スケール(体感で調整した曲線。ComputeSteeringScaleの高速側がそのまま使う)。
	float ComputeLegacySteeringScale(float forwardSpeed) const;
	// 前進速度の絶対値[m/s]から、RocketSimのステア角の表(STEER_ANGLE_FROM_SPEED_CURVE)を使って、
	// 自転車モデル(タイヤのすべりなし)の定常のヨー角速度[rad/s]=速度 x tan(ステア角) / 軸距 を返す。
	float ComputeRocketSimYawRate(float absForwardSpeed) const;

	// targetUp軸周りの角速度を設定する(地上のステアリング。フラットな床の上ではtargetUp=
	// ワールドUpなので実質Y軸周り)。あわせて、わずかに残った傾きをtargetUpへゆっくり
	// 戻す補正(オートレベル)も同じ角速度ベクトルに乗せて一緒に設定する。canDrive中は
	// angularFactorがロックされるため、一度ついた小さな傾きは(このオートレベルが無ければ)
	// 二度と自分で直らず固定化されてしまうことへの対策。`up`は現在の傾き量の計算に使う。
	//
	// NOTE(追加): targetUpは、以前ハードコードされていたワールドUpを一般化したもの
	// -- ステアリングは(常にワールドYではなく)targetUp周りに回転するようになり、
	// オートレベルは(常に水平へ戻すのではなく)`up`をtargetUpへ引き戻すようになった。
	// up.Cross(targetUp)は常にtargetUpと垂直なので、targetUpが何であっても以前と同様
	// きれいに合成される。床の上では(targetUp==ワールドUp)、これは元の式と完全に
	// 同じ結果になるno-op変更。壁・天井のランプを走行中は(targetUp==実測した面法線、
	// Update()参照)、これが実際にカーブを追従するよう車体を回転させる役割を持ち、
	// 床を離れた時点の傾きのまま固定されてしまうことを防ぐ。
	//
	// NOTE(追加): continuousDriveDuration(canDriveが直近trueになってからの経過秒数、
	// Update()参照)は、ステアリング自体ではなく「オートレベル項のみ」を
	// m_autoLevelRampUpDurationにわたって和らげる -- これが無いと、傾きが残った状態
	// (例えば着地直前まで空中回転していた場合)で着地するたびに、canDriveがtrueに
	// なった瞬間ほぼ即座に車体が水平へスナップしてしまっていた。オートレベルのゲインが
	// 今や壁・天井のランプカーブを追従できるほど強くなっているため(m_autoLevelGain参照)。
	// これはジャンプの終わりに車体が「ペタッ」と平らに落ちるように見えていた。連続して
	// 走行している間(接地を一度も切らずにランプへ移行する場合も含む)は、この経過秒数は
	// 問題になる頃には既に立ち上がり期間をとうに過ぎているため、壁・天井の追従には
	// 影響しない -- ソフトスタートが適用されるのは「今まさに着地した」瞬間だけ。
	// NOTE(追加): deltaSecondsを追加し、オートレベル項の「出力」をフレームレートに
	// 依存しない形で平滑化できるようにした(m_autoLevelOutputSmoothingRate参照)
	// -- 既に平滑化済みのsurfaceNormalの目標値(Update()のm_surfaceNormalSmoothingRate)
	// に加えて、実際に指令する角速度まで届いてしまう残りのフレーム単位のノイズを
	// 抑える。これには目標値自体とは無関係なノイズ(例えば、Bullet自身の接触ソルバーが
	// ランプメッシュとの接触を同時に解決している最中に、毎フレーム角速度を直接
	// 上書きしていることによるもの -- ハードな速度上書きが物理エンジン自身のソルバーと
	// 競合する時によく起きるジッター要因)も含む。以前のtargetの平滑化とメッシュ解決の
	// 修正後も、カーブしたランプの上で車/カメラがガタつくという報告を受けての対応。
	// NOTE(追加・カーブ先読みFF): feedforwardAngularVelocityは、ComputeSteerFeedforward()が求めた
	// 「前方の面の法線が回る速さ」。指令する角速度は オートレベル(比例制御) + ステアリング + これ。
	// 比例制御だけでは、回り続けるカーブ面に対して定常的な遅れが残るため(docs/experiments/curve_lag参照)。
	void ApplySteering(float steeringInput, float steeringScale, const Vector3& up, const Vector3& targetUp, const Vector3& feedforwardAngularVelocity, float continuousDriveDuration, float deltaSeconds);

	// NOTE(追加・カーブ先読みFF): 床→壁・壁→天井のカーブで、車体の傾きが面に遅れて鼻先が当たる問題への対策
	// (比例制御のオートレベルだけでは、回り続ける面に対して ω/ゲイン の遅れが残る)。
	//   1) 接地面の接線方向(速度の向き)へ d = min(接線速度 x 先読み時間, 先読み距離の上限) だけ先の点を求め、
	//      現在の面の法線方向へ持ち上げた点(m_steerFFRayLift)から、面の下向き(-法線)へレイを飛ばす。
	//   2) 今いる位置の面の法線(今フレームの車輪レイの平均)と、当たった面の法線の角度差を、
	//      実際の先読み距離 d / 接線速度 で割る => 面の法線が回る速さ[rad/s]。
	//   3) 回転軸のうち車体の横軸成分だけを、倍率を掛けて返す。
	// 次の場合は0を返す(診断用の理由コードをm_steerFFReasonに残す。GET_STATEのcar_ff_*):
	//   1=レイが当たらない / 2=法線の差が大きすぎる(正面の壁やゴール穴の縁など) / 3=低速 /
	//   4=法線の差が小さすぎる(不感帯) / 5=評価していない(無効、走行可能でない、フリップ中など)。
	// 「今いる位置の面の法線」には、ApplyLookAheadDeflection()が混ぜ込んだ後の目標の向きではなく、
	// 車輪の接地レイの生の平均(measuredSurfaceNormal。車輪が接地していなければ平滑化済みの前回値)を使う。
	Vector3 ComputeSteerFeedforward(const Vector3& currentNormal, const Vector3& lateralAxis);

	IPhysicsWorld* m_physicsWorld = nullptr;
	RigidBodyHandle m_body = INVALID_RIGID_BODY;

	SRT m_transform{};

	// Yawだけでなく、物理側の完全な回転を保持する。m_transform.rot(Yawしか持たない。
	// Update()/GetYaw()参照)とは別に持つことで、フリップ/ドッジやSelf-rightで実際に
	// Y軸以外へも回転するようになった車体の姿勢を、Draw()側でそのまま描画に反映できる。
	Quaternion m_rotation = Quaternion::Identity;

	// NOTE(追加): この値を下回ると、Update()はm_transform.rot.y(GetYaw()/CameraChaseが
	// 読むYaw)を再計算せずそのまま維持する、というしきい値(trueForward、単位ベクトル、
	// の水平方向長さの2乗)-- 該当する呼び出し箇所のNOTEも参照。0.05は、ほぼ真っ直ぐ
	// 垂直な状態から約13度以内でのみこの不感帯が働くことを意味する(sqrt(0.05) =~
	// 0.224 =~ sin(13度))。つまり通常の走行や空中姿勢では発生せず、フリップ中にごく
	// 短時間だけ車体の鼻先が真上/真下を向く瞬間にのみ働く。
	static constexpr float m_yawSingularityThresholdSq = 0.05f;

	// 当たり判定の寸法は車種(CarType.h。今はBreakout: 長さ133.992 x 幅83.021 x 高さ32.8 uu)の値。
	Vector3 m_size = Vector3(CarTypes::Current().width, CarTypes::Current().height, CarTypes::Current().length);	// 車体サイズ(横・高さ・奥行き)
	Color m_color = Color(0.2f, 0.6f, 1.0f, 1.0f);

	// 見た目用の3Dモデル(CarModel、assets/model/car.obj)。物理形状(m_size)はそのままで、モデルは縦横比を保った一様スケールで
	// 屋根=当たり判定の上端、タイヤの底=地面になるよう描く(CarModel::Draw参照)。モデルのロードに失敗した場合は従来のボックス+円柱で描画する。
	// m_modelVariantは車体色(0=黄 1=青 2=赤 3=灰 4=紫)。
	bool m_useModel = true;
	int m_modelVariant = 1;
	// 当たり判定の底から地面(静止時)までの距離[m]。車種の静止時の車体中心の高さ - 半高さ(Breakout: 0.293 - 0.164 = 0.129m)。
	// 見た目の合わせ方とカメラの注視点に使う(物理には影響しない)。保存しない。
	float m_visualDrop = CarTypes::Current().restCentre - CarTypes::Current().height * 0.5f;

	// タイヤの見た目(CarModelのモデルを使っている間だけ意味がある。物理・接地判定には一切影響しない):
	//  - 前輪は左右入力(スティック/キー)に合わせて切れる。切れ角は入力×m_wheelMaxSteerAngle[rad]で、速度が上がるほど
	//    小さくなり(最大速度で半分)、空中(走行可能でない間)は0へ戻る。m_wheelSteerSmoothingで滑らかに追従する。
	//  - 全輪が前進速度/半径に比例して転がる(後退で逆回転)。
	bool m_wheelSteerVisualEnabled = true;
	bool m_wheelSpinVisualEnabled = true;
	float m_wheelMaxSteerAngle = 0.5f;		// 約29度
	float m_wheelSteerSmoothing = 14.0f;		// [1/s]
	float m_wheelSteerAngle = 0.0f;			// 実行時の状態(+で右)
	// リプレイの描画の上書き(SetDrawOverride)。見た目だけ。
	GoalReplay::CarPose m_drawOverridePose{};
	bool m_hasDrawOverride = false;
	float m_wheelSpinAngle = 0.0f;			// 実行時の状態[rad]
	float m_wheelVisualRadius = 0.09f;		// 転がりの計算用のタイヤ半径。モデルのロード後はCar::Drawが実寸で更新する

	// 剛体の質量。以前はCar::Init()内の直値(300.0f)としてのみ存在したが、ApplyThrottle
	// のコーストドラッグでインパルス→速度変化量を正確に計算するために、メンバとして
	// 持たせることにした。
	// NOTE(修正): 実際のロケットリーグの車体・ボール質量比は180:30=6:1(任意単位)。
	// 以前の300.0fはボール質量30.0f(Ball.h)に対し10:1になっており比率が違っていたため、
	// 6:1になるよう180.0fへ修正。下のm_accelPower/m_boostAccelPower/m_brakePower/
	// m_jumpHoldForceは「force = acceleration * mass」で質量300を前提に逆算された値
	// だったため、この質量変更に合わせて同じ狙いの加速度を保つよう合わせて再計算している
	// (質量だけ変えて力を据え置くと、すべての加速度が300/180≒1.67倍に増えてしまい、
	// 既に確認済みの走行フィーリングが意図せず変わってしまうため)。
	float m_mass = 180.0f;

	// 以下、移動関連のチューニング値(このプロジェクトの決めたスケール: ロケットリーグの
	// 生の単位を1cmとみなし、このゲームの対応単位は1m。つまり実際のuu値をまず/100した値を
	// 出発点にしつつ、Bullet Physicsの安定性のために改めて個別に調整している。単純な
	// 「全部100倍」ではない)

	// NOTE(修正): 以前は23.0fだったが、これは実物ロケットリーグの資料上「ブースト込みの
	// 最高速度」(~2300uu -> 23.0)に相当する値で、無ブースト最高速度(~1410uu -> 14.1)
	// とは別物だと以前から分かっていた。カーブ区間で無ブースト最高速度からでも車が
	// 壁に激突して跳ねる不具合の調査中、この速度の取り違えが症状を実際以上に悪化させて
	// いたと判明したため、資料通りの14.1fへ修正する。
	// 段階(速度の修正、2026-10-24): アクセルだけで届く速度(RocketSimの`DRIVE_SPEED_TORQUE_FACTOR_CURVE`が0になる1410uu/s。RLConst.h:446-452)。
	// これ以上ではアクセルの力が0になるだけで、速度は切り詰めない(ブーストで超えた速度は保たれる)。車全体の最高速は下のm_boostMaxSpeed。
	float m_maxForwardSpeed = 14.1f;
	// 実際のロケットリーグの後退最高速度 ~1400uu -> 1400/100 = 14.0f。
	float m_maxReverseSpeed = 14.0f;

	// Phase 4 ブースト。0〜m_boostCapacityのゲージ(実際のロケットリーグと同じ0〜100
	// スケール)。ブーストパッド/拾い物はまだ未実装のため、m_boostAmountは今のところ
	// 減る一方(拾って回復する手段が無い)。テストしやすいよう満タンから開始する。
	float m_boostCapacity = 100.0f;
	float m_boostAmount = 100.0f;

	// NOTE(追加): デバッグ用の切り替え。trueの間はApplyBoost()がm_boostAmountを一切
	// 消費しない(ブースト残量を無制限として扱う)。テスト・検証のしやすさを優先し、
	// デフォルトを無制限にしている。falseにすると通常のロケットリーグ同様、使うたびに
	// 残量が減る挙動に戻る。
	bool m_unlimitedBoost = true;

	// 実行時だけの状態(Tune::に出さない=保存しない。Car.iniのUnlimitedBoostを書き換えないため、m_unlimitedBoostとは別に持つ)。
	// m_forceFiniteBoost: ボット戦では無限ブーストを使わない。m_debugUnlimitedOverride: RPC SET_BOOSTの上書き(-1=なし)。
	// 実際に効く値はIsUnlimitedBoost()。
	bool m_forceFiniteBoost = false;
	int m_debugUnlimitedOverride = -1;

	// 実際のロケットリーグはブーストゲージを満タンからちょうど3秒で使い切る
	// (100/3秒 =~ 33.33/秒)。高確度で引用される値。
	float m_boostDrainRate = 33.33f;

	// 実際のロケットリーグのブースト加速度はよく~991.7uu/s^2と言われる -> このプロジェクト
	// の/100スケールで9.917m/s^2。m_accelPowerと同じ考え方でforce = acceleration * mass。
	// NOTE(修正): 質量をm_mass=180.0fへ修正したことに合わせて再計算(9.917 * 180 =~ 1785)。
	float m_boostAccelPower = 1785.0f;

	// 車全体の最高速度(RocketSimの`CAR_MAX_SPEED`=2300uu/s。RLConst.h:53)。名前はブーストの最高速に由来するが、
	// 地上の前進成分(ClampForwardSpeed)にも、速度の大きさ(3D。ClampTotalSpeed)にも、ブーストの有無・地上/空中を問わず常に掛ける。
	// (以下は経緯のコメント)ブースト中に地上でクランプする上限速度。
	// NOTE(修正): 以前はm_maxForwardSpeedが実際は「ブースト込み最高速度」の値になって
	// いた誤りに合わせて37.5f(23.0 * 1.63の近似)にしていたが、m_maxForwardSpeedを
	// 資料通りの無ブースト最高速度(14.1)へ修正したのに合わせ、こちらも資料通りの
	// ブースト最高速度そのもの(~2300uu -> 23.0)へ修正する。
	// (旧: 空中にはこの上限を適用していなかった。速度の修正で、RocketSimと同じく空中も含めた3Dの速度に毎フレーム掛けるようにした。)
	float m_boostMaxSpeed = 23.0f;

	// NOTE(追加): 実際のロケットリーグの「スーパーソニック」判定速度 ~2200uu/s ->
	// このプロジェクトのスケールで22.0f。現状このプロジェクトには速度に応じたVFX/SE
	// (スーパーソニック時のブーストトレイル演出など)は無いため、まずは判定用の閾値
	// 定数とCarDebugInfo::supersonicフラグ(GetDebugInfo()参照)のみを用意しておく。
	float m_supersonicThreshold = 22.0f;

	// NOTE: ブーストパッド/拾い物がまだ未実装なので、時間経過で少しずつ回復する仕組みを
	// 代わりに用意した。実際のロケットリーグにはこの仕組みは無い(パッドでしか回復しない)
	// ため、値はRLの資料に基づくものではなく、このプロジェクト独自の調整値。
	// 最後にブーストを使用してから(=実際に燃料を消費してから)m_boostRegenDelay秒
	// 経過し、かつ地上(canDrive)にいる間、m_boostRegenRateの速さで回復する。
	float m_boostRegenDelay = 5.0f;
	float m_boostRegenRate = 10.0f;
	// 自然回復を使うか(実行時だけ。保存しない。SetBoostRegenEnabled 参照)。偽なら上の2つは使わない(待ちのタイマーは今までどおり進む)。
	bool m_boostRegenEnabled = true;

	// 実行時の状態(チューニング値ではない)。ApplyBoost()が管理する: 最後に実際に
	// ブーストを消費したフレームからの経過秒数。m_boostRegenDelay以上になった時だけ
	// 回復が始まる。
	float m_boostRegenTimer = 0.0f;

	// NOTE(修正): 残量0の状態でブーストボタンを押しっぱなしにしていると、パッシブ
	// リジェネがm_boostRegenDelayごとにごくわずかだけ残量を増やし、その次のフレームで
	// 「残量>0だからブースト再開」と判定されてすぐさま使い切る、という1フレームだけの
	// 「無料のブースト」が周期的に発生してしまっていた(ApplyThrottleのコーストドラッグ
	// スキップやClampForwardSpeedの上限速度切り替えが、その1フレームだけ本来より強く
	// 効いてしまう)。このフラグは、残量0で「使い切った」瞬間に立ち、ボタンを一度
	// 離すまでは(たとえ回復でわずかに残量が増えても)ブーストの再開を抑制する
	// ラッチとして働く——ボタンを離せば通常通りリセットされる。
	bool m_boostExhausted = false;

	// ブーストの最低持続時間(2026-11-10。RocketSimのBOOST_MIN_TIME=0.1秒を本家どおりに入れた。実機で0と0.1を比べて0.1に決定)。
	// kBoostMinTime: 定数(本家の値なので変えない。Tune::にも出さない=保存項目ではない)。全Car共通(ボットも同じ)。
	// 秒で数えるので、最後のフレームで0.1秒を1フレーム分まで超える(65FPSで7フレーム=0.108秒、60FPSで6フレーム=0.100秒)。
	// 以下は実行時の状態。
	// m_boostThrusting: 前フレームに推力がかかったか(RocketSimのisBoosting)。m_boostingTime: 推力がかかった連続時間[秒](止まると0。RocketSimのboostingTime)。
	// m_boostHeldWithFuel: 今フレームの「ボタンを押していて燃料がある」(スロットル+1の条件)。m_boostButtonLast: 今フレームのボタン(検証用)。
	static constexpr float kBoostMinTime = 0.1f;
	bool m_boostThrusting = false;
	float m_boostingTime = 0.0f;
	bool m_boostHeldWithFuel = false;
	bool m_boostButtonLast = false;

	// 駆動力の曲線(2026-11-10に確定。旧m_accelTaperStartRatioは削除)。
	// 本家(RocketSim `RLConst.h`の`DRIVE_SPEED_TORQUE_FACTOR_CURVE`、`Car.cpp`の`_UpdateWheels`): 駆動力 = 16m/s^2 x scale(|前進速度|)。
	// scaleは 0 -> 1.0、(最高速-0.1) -> 0.1、最高速 -> 0 の折れ線(本家は1400->0.1、1410->0。uuを/100)。最高速は前進がm_maxForwardSpeed、後退がm_maxReverseSpeed。
	// 本家の値なので曲線の形は変えない・保存項目にしない(最高速より下の幅0.1m/sも定数)。
	static constexpr float kDriveCurveEndWidth = 0.1f;		// 最高速の手前でscaleが0.1から0へ落ちる区間[m/s]
	static constexpr float kDriveCurveKneeScale = 0.1f;		// 最高速-0.1m/sでのscale
	// 実際のロケットリーグのフラット域でのスロットル加速度は ~1600uu/s^2 ->
	// このプロジェクトのスケールで16.0m/s^2。m_accelPowerはここでは「力」(impulse/dt)
	// として扱っているので、車体の質量(m_mass)も考慮する必要がある:
	// force = acceleration * mass = 16.0 * 180 = 2880。
	// NOTE(修正): 質量をm_mass=180.0fへ修正したことに合わせて再計算(以前は300前提で4800)。
	float m_accelPower = 2880.0f;		// 前後移動の力積の強さ

	// NOTE(修正): 以前は5.5(実際のロケットリーグにほぼ一致すると考えていた値)だったが、
	// 実際にプレイした際、速度域に関わらず常に(低速・中速・高速のすべてで)本家より
	// 曲がりすぎると報告された。ApplySteeringはSetAngularVelocityで毎フレーム角速度を
	// 即座にこの値へスナップする(意図的な設計 -- 自身のコメント参照)ため、実車/実際の
	// ロケットリーグにある「旋回が立ち上がるまでの間」が存在せず、同じ角速度の数値でも
	// より鋭く/曲がりすぎるように感じられやすい。この差を踏まえ、体感に合わせて下げた。
	float m_turnSpeed = 4.3f;			// 旋回角速度の最大値 [rad/s]

	// throttle入力が現在のForward速度の方向と逆(例: 前進中にSを押す)の時に使うブレーキの
	// 減速度。m_accelPowerより強くすることで、逆方向への切り替えが「ゆっくりコースト
	// ダウンしてから逆走」ではなく「キビキビとしたブレーキ」に感じられるようにしている。
	// 実際のロケットリーグのブレーキ減速度 ~3500uu/s^2 -> このスケールで35.0m/s^2。
	// m_accelPowerと同じ考え方: force = acceleration * mass = 35.0 * 180 = 6300。
	// NOTE(修正): 質量をm_mass=180.0fへ修正したことに合わせて再計算(以前は300前提で10500)。
	float m_brakePower = 6300.0f;

	// コースト(惰行): スロットルを離した状態の減速は、RocketSimの扱いに合わせる(速度の修正、2026-10-24)。
	// 旧: m_coastDragPower=1800(10m/s^2。体感で決めた値)。RocketSimの約2倍で、ブーストで高速になった車の惰行が本家より速く止まっていた。
	// RocketSim(Car.cpp:396-402): アクセル<0.001で、前進速度が25uu/s(0.25m/s)以上なら惰行ブレーキ`COASTING_BRAKE_FACTOR`=0.15(RLConst.h:88)、
	// 25uu/s未満なら全ブレーキ(1.0。RLConst.h:87)。全ブレーキは約3500uu/s^2(35m/s^2=m_brakePower/m_mass)なので、惰行は525uu/s^2=5.25m/s^2。
	// 値はm_brakePowerに掛ける係数で持つ(m_brakePowerが保存済みCar.iniの値でも、比は本家のまま)。ImGuiで動かせるが保存しない。
	float m_coastingBrakeFactor = 0.15f;
	float m_stoppingForwardSpeed = 0.25f;

	// 壁の上の惰行(2026-12-01。実機で比べて決定。経緯・計測は docs/experiments/wall_coast/README.md と docs/handoff/01_車の走行.md)。
	// 症状: 壁を横向きに走って手を離すと、惰行がほとんど効かず(急な面では惰行の倍率coastDragScaleが0。固着の修正 427f2cd)、
	// 横グリップ(ApplyLateralGrip)が重力でずり落ちる分を前向きの速さへ回すので、むしろ速くなり、コーナーを越えて奥の壁まで滑っていた。
	// スロットル0・パワースライドのボタンを押していないときだけ、次の2つを行う(アクセル・ブースト中と床(面の倍率1)は今までと同じ):
	// (1) 進む向きが、面の上で落ちる向きに対して横を向いている分(1-|前・落ちる向き|)だけ、惰行ブレーキ(0.25m/s以上)を弱めない(coastAcrossScale)。
	//     縦の上り・下り(落ちる向きと平行)は今までと同じ。止まる寸前の全ブレーキ(0.25m/s未満)は今の面の倍率のまま(上り切った車が壁で止まって張り付く固着を戻さない)。
	// (2) 惰行を弱めている面(面の倍率が1未満)で、横の速度のうち落ちる向きの成分を、速度の向きを回さずに減らす(前向きの速さへ回さない)。
	//     減らす率は m_lateralGrip × 本家の非スティッキー係数(面の法線yで{0:0.1, 0.7075:0.5, 1:1.0}。定数はCar.cppのkNonSticky*。出典もそこ)。
	//     このゲームの横グリップ8/sを本家の満額の横摩擦に見立てた値で、絶対値の根拠は弱い(実機で見て0.1のままに決めた)。
	// フレームごとの値(Update()が決めてApplyLateralGrip()が読む)。
	float m_downhillSlipWeight = 0.0f;
	Vector3 m_downhillSlipDir = Vector3::Zero;
	float m_downhillSlipRate = 0.0f;

	// 横方向(Right軸)速度の減衰率[1/s]。ApplyLateralGrip参照。大きいほど車体の向きに
	// 強く食いつく。0にすると横滑りし放題になる。
	float m_lateralGrip = 8.0f;

	// NOTE(追加・カーブ区間「停止しては動く」不具合対応): 面から離れる方向(surfaceNormal
	// 成分)の速度を1秒あたりどれだけ取り除くか[1/s]。Update()の「張り付き」補正
	// (壁/天井走行中に重力で面から浮き上がるのを防ぐ処理)参照。以前はこの成分を
	// 毎フレーム100%即座に取り除いていたが、床-壁ランプへ速度を持ったまま進入した瞬間、
	// 車の速度ベクトルがまだ新しい面の接線方向へ回頭しきっていないために生じる、正当な
	// (Bulletのめり込みとは無関係の)大きな速度成分までもが1フレームで失われ、カーブ
	// 進入直後に速度の大部分を失う主因になっていた。m_lateralGrip(8.0/s、速度の向きを
	// 徐々に回頭させる処理)と同程度の速さにすることで、その回頭が追いつくだけの時間を
	// 与えつつ、重力による本来の「壁からの剥がれ」(1フレームあたりの量は遥かに小さい)
	// は引き続き素早く抑える。
	float m_wallStickRemovalRate = 30.0f;

	// NOTE(変更・力ベースの面追従、段階1、2026-10-24): ここにあった「吸着」(面の法線が変わった分だけ速度ベクトルを回す処理。
	// 上限m_maxAdhesionAnglePerFrame=0.15rad/フレーム、強さm_adhesionStrengthMultiplier)を削除した。
	// 経緯: 最初は「面へ押し付けるインパルスをa=v*ω分追加する」力ベースの案だったが、実測で貫通が悪化して逆効果だったため、
	// 速度ベクトルを面法線の回転量だけ一緒に回す方式にしていた。力ベースの面追従(RocketSimのレイ形状・ばね/ダンパー・押し付け力)に
	// 置き換えて試作を計測したところ、吸着の回転を外しても衝突0(125車線)のまま、直接書き換える速度の回転量が約半分になった
	// (docs/experiments/curve_lag/README.md「『力で面に沿わせる方式』(B案)の試作と計測」)。
	// 速度を面に沿わせるのは、先読み回頭(ApplyLookAheadDeflection)とサスペンションが担う。

	// NOTE(追加・車輪が全部浮いたときの吸着の目標): 接地輪が0本のとき(猶予時間内でcanDriveが残っている間)、
	// 吸着の目標の法線は車輪の計測値が無いので、以前は最後に計測した古い法線(m_lastSurfaceNormal)のままだった。
	// ブースト(22m/s)の壁→天井では、車輪が面から0.30m以上離れてレイが届かなくなるとこれが古い面(壁)の
	// 法線のまま吸着が速度を戻し続け、天井ランプで10/10車線が衝突した(docs/experiments/curve_lag/README.md「段階3」)。
	// 接地輪0本の間だけ、車体中心から面(m_adhesionRefNormal)の向きへこの長さのレイを撃ち、当たった面の法線を
	// 目標にする。当たらなければ従来どおり古い法線。猶予時間そのものは変えない。
	float m_adhesionNoWheelRayDistance = 1.2f;

	// Phase 5 パワースライド。パワースライドキーを押している間、m_lateralGripのうち
	// どれだけの割合を残すか(0=完全にグリップなし、1=通常運転と変わらない)。低いが
	// ゼロではない値にすることで、離せばいずれ自然にグリップが戻ってくるようにしている。
	float m_powerslideGripMultiplier = 0.15f;

	// NOTE(追加・ドリフト解除の不連続の修正): パワースライドは、ボタンの入力(0/1)ではなくアナログ量m_powerslideAmount(0〜1)で扱う。
	// 以前は離した瞬間にグリップがm_lateralGrip*m_powerslideGripMultiplier(1.2/s)からm_lateralGrip(8/s)へ1フレームで戻り(6.7倍)、
	// ステアのスケールも1.0からComputeSteeringScale(高速では0.4)へ1フレームで切り替わっていたため、横滑りの速度が約0.15秒で消えて
	// 「止まる/戻される」感覚になり、ヨー角速度も1フレームで落ちた(計測: docs/experiments/drift/README.md)。
	// 本家(RocketSim)は、ハンドブレーキ量handbrakeValを毎tick、押している間は POWERSLIDE_RISE_RATE=5/s で増やし、離すと
	// POWERSLIDE_FALL_RATE=2/s で減らして0〜1にクランプし(Car::_UpdateWheels)、横摩擦・ステア角をそのhandbrakeValで連続的に切り替える
	// (出典: github.com/ZealanL/RocketSim の src/RLConst.h と src/Sim/Car/Car.cpp の _UpdateWheels。2026-10-27に確認)。同じ形にした。
	// 上昇5/s(0.2秒で最大)・下降2/s(0.5秒で戻る)。大きな値(例1000)にすると従来の即時切り替えになる。ImGuiで動かせるが保存しない
	// (本家の値は他のRocketSim由来の値と同じく、保存すると後で既定値を変えても古い保存値で動き続けるため)。
	float m_powerslideAmount = 0.0f;
	float m_powerslideRiseRate = 5.0f;
	float m_powerslideFallRate = 2.0f;

	// NOTE(追加・長いドリフトで慣性が残りすぎる件): 速度の向きを回す横グリップ(ApplyLateralGrip)は速さを保つので、ドリフト中は横滑りの運動量が
	// 前方へ転換されて速さが残り続ける。本家は、横滑りの速度を摩擦で削る(運動量が消える)ので、ドリフトで速さが落ちる。
	// ドリフト中(m_powerslideAmountに比例する分)だけ、本家の横摩擦から見積もった速さの減少を足す: 速さを 毎秒 量*K*0.1*L(slip)*sin^2(横滑り角) の割合で減らす。
	// 本家の見積もり(docs/experiments/drift/README.md): RocketSimは各輪の横速度を、Bulletの`resolveSingleBilateral`(contactDamping=0.2、有効質量=1/(1/m+角成分))で
	// 求めたインパルスに`latFriction`と`frictionScale*dt`(=質量/3 * 1/120=0.5)を掛けて消す(`btVehicleRL::calcFrictionImpulses`)ので、1tickに各輪が
	// 0.1*latFriction*(有効質量/質量)の割合ずつ消す。Breakoutの箱の慣性と車輪位置から4輪の有効質量比の合計は1.71なので、120Hzで K=120*0.1*1.71=約20.5/s(横摩擦=1のとき)。
	// ハンドブレーキ全開の横摩擦=`LAT_FRICTION_CURVE(slip)`(slip=横/(横+縦)、{0,1.0}{1,0.2})*`HANDBRAKE_LAT_FRICTION_FACTOR_CURVE`(全域0.1)。
	// 速さの減少率=横速度の減る率*sin^2(横滑り角)(縦成分は変えず、横成分だけ減るため)。ImGuiで動かせるが保存しない。0にすると従来(速さを保つ)。
	float m_powerslideLatDragRate = 20.5f;			// K(1/s): 横摩擦=1のときの横速度の減る率の見積もり(RocketSim)
	float m_powerslideHandbrakeLatFactor = 0.1f;		// ハンドブレーキ全開の横摩擦の係数(RocketSimの HANDBRAKE_LAT_FRICTION_FACTOR_CURVE)

	// Phase 3 ジャンプ。ジャンプ時に直接設定する垂直方向の速度(ApplyJump参照)。実際の
	// ロケットリーグのジャンプ初速はよく292uu/sと言われる -> このプロジェクトの/100
	// スケールで2.92だが、タップ時の最低ジャンプ(長押しなし)の体感が低すぎるという
	// フィードバックを受け、3.3へ引き上げ済み(この値は資料値からの意図的な逸脱、
	// 体感優先のチューニング値)。m_jumpHoldForce/m_jumpMaxHoldDurationによる長押し分は
	// この初速に対する相対値のままなので、長押し時の最大到達高さも比例して伸びている。
	// NOTE(更新): 3.3から本家値(RocketSimのJUMP_IMMEDIATE_FORCE=875/3 uu/s = 2.917m/s)へ戻した。
	// ダブルジャンプ(方向入力なし)の加算量にも同じ値を使う。長押しの追加分(m_jumpHoldForce)は
	// 元々この初速に対する相対値(約2.92m/s分)で、RocketSimのJUMP_ACCEL=4375/3 uu/s^2と一致する。
	float m_jumpSpeed = 2.917f;

	// Self-right(裏返り/横転からの復帰)で少し浮かせる際の垂直速度。通常のジャンプ
	// (m_jumpSpeed)より弱めにしてある。目的は「回転できるように地面から少し浮かせる」
	// ことだけであり、高く飛び上がる必要はないため。ロケットリーグの資料に基づく値では
	// なく、あくまで調整用の値。
	float m_selfRightJumpSpeed = 1.2f;

	// NOTE(追加): StartSelfRight()は通常、車体自身のForward軸周りに回転させることを
	// 優先する(回転半径が小さくて済む、コメント参照)-- ただしこれはForwardがだいたい
	// 水平な場合にのみ機能する。|forward.y|がこのしきい値を超える場合(車体が鼻先/
	// 尻尾で立っており、Forwardがほぼ真上/真下を向いている)、Forward軸周りの回転では
	// UpをワールドUpへ持ち上げることが全くできないため、StartSelfRight()は代わりに
	// 一般的な最短経路の軸へフォールバックする。0.6 =~ 真っ直ぐ垂直な状態から
	// 約53度以内。
	float m_selfRightForwardVerticalThreshold = 0.6f;

	// ジャンプ開始後、Spaceを押し続けている間さらに上向きの力を加え続ける猶予時間
	// (m_jumpHoldForce/ApplyJump参照)。実際のロケットリーグのジャンプ長押し猶予は
	// よく0.2秒程度と言われるが、m_jumpSpeedの根拠ほど確度は高くないため、あくまで
	// 目安の近似値として扱う。
	float m_jumpMaxHoldDuration = 0.2f;

	// m_jumpMaxHoldDuration以内でSpaceを押し続けている間、毎フレーム加える追加の上向き
	// の力。こちらも正確なロケットリーグの数値ではなく、長押しした場合にタップ時のおよそ
	// 2倍の高さになるよう選んだ値(猶予時間中に得られる追加速度 =~ 初速m_jumpSpeedと
	// 同程度): m_jumpSpeed / m_jumpMaxHoldDuration * mass =~ 2.92 / 0.2 * 180 =~ 2628。
	// NOTE(修正): 質量をm_mass=180.0fへ修正したことに合わせて再計算(以前は300前提で4400)。
	float m_jumpHoldForce = 2628.0f;

	// 実行時の状態(チューニング値ではない)。ApplyJump()が使う: -1は現在ジャンプ中で
	// ないことを意味し、0以上は現在のジャンプの長押し経過秒数を表す。
	float m_jumpHoldTimer = -1.0f;

	// ダブルジャンプの残り回数。ジャンプが押された時だけでなく、接地している間は毎フレーム
	// 補充される(ApplyJump内)。そのため、一度もジャンプせずに足場から歩いて落ちた場合でも
	// 空中で1回分のジャンプが残っている。空中で使われたジャンプで消費される。
	bool m_doubleJumpAvailable = true;

	// NOTE(追加): フリップタイムアウト。実際のロケットリーグのダブルジャンプ/フリップは
	// 空中にいる間ずっと無制限に使えるわけではない -- 発射元となった「地上」ジャンプが
	// 終了して(離した、または長押し上限に達した)からm_flipTimeoutDuration秒後には、
	// 一度も使わなくても権利が失効する。正確に文書化されたRLの定数が元になっている
	// わけではないが、この具体的な数値(1.25秒)はよく引用される値であり、「調整可能に
	// してほしい」という要望を受けたチューニング値。
	float m_flipTimeoutDuration = 1.25f;

	// 実行時の状態(チューニング値ではない)。-1はカウントダウンが動いていないことを
	// 意味する -- 接地中か、あるいは一度も地上ジャンプを押さずに空中にいる状態(足場から
	// 歩いて落ちた、衝突で空中に弾かれた等)のどちらかで、実際のロケットリーグではこの
	// 場合ダブルジャンプ/フリップの権利は着地するまで無制限に保持される。0以上は残り秒数の
	// カウントダウン(Update()内のカウントダウン処理、およびApplyJump内の各種開始/停止/
	// リセット箇所を参照)。
	float m_flipTimeoutTimer = -1.0f;

	// 実行時の状態(チューニング値ではない): 「地上」ジャンプの長押し猶予ウィンドウ
	// (m_jumpHoldTimer < m_jumpMaxHoldDuration)が進行中の間だけtrue。これが終わる
	// 具体的な瞬間(離した、または長押し上限到達)を、フリップタイムアウトのカウントダウンを
	// 開始すべきタイミングとして記録する。これにより「受動的に落下している間はタイムアウト
	// しない」という例外も自然に成立する -- これは実際に地上ジャンプが押された時にのみ
	// trueになり、単に空中にいるだけではtrueにならない。
	bool m_groundJumpHoldActive = false;

	// SetAirControlReferenceFrame()参照。ボールカム中、ArenaSceneがカメラ基準のforward/
	// right/upをここへ渡す。未設定(m_hasAirControlReferenceFrame=false)の間は
	// Update()が車体自身のtrueForward/trueRight/upを使う。
	Vector3 m_airControlReferenceForward{};
	Vector3 m_airControlReferenceRight{};
	Vector3 m_airControlReferenceUp{};
	bool m_hasAirControlReferenceFrame = false;

	// Phase 3 フリップ/ドッジ。フリップ開始の瞬間、その入力方向へ車体の水平速度を
	// 一気に変化させる目標速度。m_jumpSpeedと同様、力積ではなく「直接速度を設定する」
	// スタイルにすることで、ダッシュが即座に効いた感じにしている。正確なロケットリーグの
	// uu/s値は確認できていないため、m_maxForwardSpeed(23.0)に対して体感でわかりやすい
	// 割合になるよう選んだ、あくまで調整用の値。
	// NOTE(全面更新・調査「フリップで上方向に加速する」対応): 値の意味を「速度の置き換え先」から
	// 「水平面上へ加算する基準速度」へ変更した。RocketSim(RLの有志による逆解析)の
	// FLIP_INITIAL_VEL_SCALE=500uu/s を÷100した5.0m/s。実際の大きさは、前方は5.0のまま、
	// 横は車速比(|前方速度|/m_flipReferenceMaxSpeed)に応じて最大5.0*1.9、後方は
	// 最大5.0*2.5(さらに*16/15)になる(ApplyJump参照)。旧12.0は置き換えの値だった。
	float m_flipImpulseSpeed = 5.0f;
	float m_flipSideSpeedScale = 1.9f;		// FLIP_SIDE_IMPULSE_MAX_SPEED_SCALE
	float m_flipBackwardSpeedScale = 2.5f;	// FLIP_BACKWARD_IMPULSE_MAX_SPEED_SCALE
	float m_flipBackwardScaleX = 16.0f / 15.0f;	// FLIP_BACKWARD_IMPULSE_SCALE_X
	float m_flipReferenceMaxSpeed = 23.0f;	// CAR_MAX_SPEED(2300uu/s)÷100

	// NOTE(追加・同上): フリップ中の垂直速度の減衰(RocketSim: FLIP_Z_DAMP_*)。フリップ開始から
	// m_flipZDampStart〜m_flipZDampEnd秒は上昇・下降とも、それ以降m_flipDurationまでは下降中
	// のみ、物理tick(1/120秒)あたり(1 - m_flipZDamp)倍する。これでフリップ中は上へ伸びず、
	// その場に留まる/ゆっくり落ちる挙動になる。旧実装には無く、ジャンプの上昇速度が
	// フリップ中も残って余分に高く飛んでいた(実測: 最高到達点+約0.3m)。
	float m_flipZDamp = 0.35f;
	float m_flipZDampStart = 0.15f;
	float m_flipZDampEnd = 0.21f;

	// NOTE(更新・2026-12-04「着地までに回りきらない」対応。実機で確認して確定): フリップのトルク(回転の加速)がかかる時間。
	// RocketSimのFLIP_TORQUE_TIME=0.65秒(RLの有志による逆解析。公式値ではない)と同じ。以前は体感のキビキビ感のため
	// 0.4秒/9rad/sにしていたが、前フリップが約300度で着き(本家の録画は約1.0秒・330〜360度)、回りきらなかった。
	// 回転の速さはm_flipMaxAngularSpeed(下のNOTE)で決まる。フリップ中だけ効く落ちる速さの減衰(m_flipZDamp)も
	// この時間で切れるので、空中にいる時間も本家と同じになる。ダッシュ速度(m_flipImpulseSpeed等)は別物で変えていない。
	// この間ApplyFlipが角加速度を加え続け、終了後は角速度をゼロにせず通常の空中制御(上限5.5rad/s、減衰)に任せる。
	// 調査の記録: docs/experiments/flip_direction/README.md の8章・9章。
	float m_flipDuration = 0.65f;

	// Self-right(裏返りからの復帰)の回転に使う角速度(ApplySelfRight参照)。以前はフリップ自身の
	// 固定角速度としても使っていたが、フリップはRocketSim準拠の角加速度方式(m_flipPitchAccel/
	// m_flipRollAccel、ApplyFlip参照)へ変更したため、現在はSelf-right専用。
	float m_flipAngularSpeed = 10.47f;

	// 現在進行中のフリップの実行時状態(チューニング値ではない): -1は現在フリップ中で
	// ないことを意味し、0以上はフリップが開始してから経過した秒数(ApplyFlip内でm_flipDuration
	// に達するまでカウントアップされる)。
	float m_flipTimer = -1.0f;

	// NOTE(全面更新・STEP5/6): フリップの回転は角加速度の積算(ApplyFlip参照)。RocketSimの
	// FLIP_TORQUE_Y=224(前後)/FLIP_TORQUE_X=260(左右) [rad/s^2](RLの有志による逆解析)。
	// m_flipPitchWeight/m_flipRollWeightは開始時の入力方向(単位ベクトル。前後=ピッチ、左右=ロール)。
	// 軸は毎フレーム現在の車軸から作る。全体の角速度は空中制御と同じm_airMaxAngularSpeed(5.5)で頭打ち。
	// フリップ専用の最大角速度[rad/s]。ApplyFlipだけがこれで頭打ちにする(通常の空中制御はm_airMaxAngularSpeed=5.5のまま)。
	// NOTE(更新・2026-12-04。実機で確認して確定): 7.37 = 5.5 + 224/120。RocketSimはフリップのトルクを角速度に足し、その
	// 速さで姿勢を進めてから、tickの最後(Car::_FinishPhysicsTick)にCAR_MAX_ANG_SPEED=5.5へ切る。そのためフリップ中に
	// 姿勢が実際に回る速さは5.5ではなく7.37rad/s(前後のフリップ)になる。このゲームは上限で切った後の値を書き込み、
	// Bulletはその値で姿勢を進めるので、本家の実効の速さに合わせて上限を7.37にした。RocketSimのCar.cppとBullet 3.24の
	// 順番は確認したが、RocketSimのArena.cppの呼び出し順(姿勢を進めた後に上限を掛ける)は未確認(関数名からの推測。
	// 本家の動画との一致は確認)。左右のフリップは本家の実効(5.5 + 260/120 = 7.67)より約4%遅い(上限を共有するため)。
	// 以前は9rad/s(0.4秒)。ダッシュ速度とは独立。
	float m_flipMaxAngularSpeed = 7.37f;
	float m_flipPitchAccel = 224.0f;
	float m_flipRollAccel = 260.0f;
	float m_flipPitchWeight = 0.0f;
	float m_flipRollWeight = 0.0f;

	// フリップキャンセル(RocketSim準拠): m_flipInitialPitchは開始時の前後方向(単位ベクトルの前後成分)。
	// 現在のピッチ入力がこれと逆向きなら、ピッチの加速度だけが(1-|入力|)倍になり、空中制御の減衰が有効になる
	// (ロール成分は維持)。旧実装の閾値(0.5)・時間窓・独自の減衰係数(20/s)は廃止した。
	float m_flipInitialPitch = 0.0f;

	// 直近のドッジの記録(CarDebugInfo::dodge*、診断専用)。
	int m_dodgeCount = 0;
	Vector3 m_lastDodgeVelocityBefore{};
	Vector3 m_lastDodgeDelta{};
	float m_lastDodgeForwardY = 0.0f;

	// フリップ終了後のピッチロック(RocketSimのFLIP_PITCHLOCK_EXTRA_TIME=0.3秒)。残り秒数で、負なら無効。
	// 有効な間、空中制御はピッチ入力を受け付けない(減衰は効く)。接地3本以上でリセット。
	float m_flipPitchLockExtraTime = 0.3f;	// RocketSimのFLIP_PITCHLOCK_EXTRA_TIME=0.3秒と同じ(2026-12-04に確定。以前はフリップ0.4秒に合わせた0.2秒)
	float m_pitchLockTimer = -1.0f;

	// オートロール(ApplyAutoRoll参照)。RocketSimのCAR_AUTOROLL_TORQUE=80[rad/s^2]・CAR_AUTOROLL_FORCE=100uu/s^2(÷100で1m/s^2)。
	// RocketSimはスロットルが入っている時だけ働くので、既定でそれに合わせ(ブーストもスロットル扱い。RLではブーストが加速を伴うため)、
	// m_autoRollRequiresThrottle=falseでスロットル無しでも働かせられる。接触は直近m_autoRollContactWindow秒以内を有効とする。
	bool m_autoRollEnabled = true;
	bool m_autoRollRequiresThrottle = true;
	float m_autoRollTorque = 80.0f;
	float m_autoRollForce = 1.0f;
	// オートロール中の角速度減衰[1/s](ロール/ピッチ軸のみ)。RocketSimでは車輪の接触(サスペンション・摩擦)が減衰役を担うが、
	// このプロジェクトでは車輪が接地していない横倒し等でも働くため、揃った後に行き過ぎて跳ね返らないよう追加した。値は実測で決めた:
	// 0〜2では通常の着地(前/斜めフリップ)が補助なしと同じで、6以上は着地の落ち着きが遅くなる(速度14m/sの横フリップ着地で比較)。
	// (行き過ぎを抑えつつ、他の着地を邪魔しない2.0を採用)
	float m_autoRollDamping = 2.0f;
	float m_autoRollContactWindow = 0.05f;

	// 実行時の状態(チューニング値ではない): フリップキャンセルがピッチ成分を実際に
	// 減衰させているフレームの間だけtrue。デバッグ表示専用。
	bool m_flipCancelling = false;

	// IsGrounded()のレイキャストが車体の底面から地面を探す下方向の距離。
	// NOTE(変更・力ベースの面追従、段階1、2026-10-24): 0.15→0.30m。車体の静止時の高さが約0.19→約0.37m(RocketSimと同じ。
	// 車体の底面が地面から約0.19m浮き、車輪で支えられる)になったため、中心から出るレイが底面より下へ0.30m届く必要がある
	// (0.18 + 0.30 = 0.48m > 0.37m)。保存しない項目(ImGuiで動かせるが保存されない)。
	float m_groundCheckDistance = 0.30f;

	// CountWheelsGrounded()とApplySuspension()の車輪レイ(RocketSimのbtVehicleRL::rayCast、btVehicleRL.cpp:120-130)。
	// レイはGetSuspensionRayOffsets()の4点(車体中心の高さ)から、車体のローカル下方向へm_rsRayLength。
	// 長さ0.488m = 静止トレース0.393m + 可動域12uu(0.12m) - 余白0.025m(SUSPENSION_SUBTRACTION 0.05BT)。
	// 静止時の車体中心の高さは約0.37m(RocketSimのOctane 0.378m)。これらは保存しない項目(ImGuiで動かせるが保存されない)。
	// 本家の値から変える場合は、ここの既定値を変えて、理由をdocs/experiments/curve_lag/README.mdに記録する。
	// 値は車種(CarType.h)から決まる。Breakoutは前輪の静止トレース0.312m・レイ0.407m、後輪は0.327m・0.422m。
	// 後輪の分は m_rsRearDelta だけ前輪より長い。
	float m_rsRayLength = CarTypes::Current().frontRay;
	float m_rsRestTrace = CarTypes::Current().frontRestTrace;
	float m_rsRearDelta = CarTypes::Current().backRestTrace - CarTypes::Current().frontRestTrace;	// 後輪の静止トレース・レイ長が前輪より長い分[m]
	// 車輪番号wi(0=右前 1=左前 2=右後 3=左後)のレイ長・静止トレース。後輪は前輪よりm_rsRearDelta長い。
	float GetRsRayLength(int wi) const { return m_rsRayLength + ((wi >= 2) ? m_rsRearDelta : 0.0f); }
	float GetRsRestTrace(int wi) const { return m_rsRestTrace + ((wi >= 2) ? m_rsRearDelta : 0.0f); }

	// フォールバックのタイヤ(モデルが読めないとき)の描画。半径は車種の値(CarType.h)。物理形状には影響しない。
	float m_wheelWidth = 0.08f;
	Color m_wheelColor = Color(0.05f, 0.05f, 0.05f, 1.0f);

	// Phase 4 ブースト。ブースト中(m_boosting)だけ、車体後端に炎エフェクト(円錐)を
	// 描画する(Draw()参照)。Update()はApplyBoost()の戻り値をm_boostingへ保存しておく
	// (Draw()はUpdate()のローカル変数に触れられないため)。見た目専用で物理には影響しない。
	bool m_boosting = false;
	bool m_drawConeFlame = true;	// falseなら円錐の炎を描かない(SetDrawConeFlame)。見た目専用
	float m_boostFlameLength = 0.55f;
	float m_boostFlameRadius = 0.14f;

	// NOTE(追加): Update()内のローカル変数`canDrive`のキャッシュ。上のm_boostingと同じ
	// パターン -- 外部の呼び出し元(公開getterのCanDrive()参照)が、それを計算する
	// 内部状態を一切公開せずに、車が現在何かの面を走行中か空中/転倒中かを知れるように
	// している。
	bool m_lastCanDrive = false;
	float m_lastSteeringScaleUsed = 0.0f;	// 診断用(CarDebugInfo::steeringScaleUsed)
	float m_lastLateralGripUsed = 0.0f;		// 診断用(CarDebugInfo::lateralGripUsed)
	float m_lastSteerDirection = 1.0f;		// 診断用(CarDebugInfo::steerDirectionUsed)
	float m_lastForwardSpeedForSteering = 0.0f;	// 診断用(CarDebugInfo::forwardSpeedForSteering)

	// NOTE(追加): Update()内のローカル変数touchingGround/wheelsGroundedCountのキャッシュ。
	// 上のm_lastCanDriveと同じパターン -- ArenaSceneがCarDebugInfoをキャッシュするため、
	// デバッグ表示が実際に開いている時だけでなく無条件にGetDebugInfo()を呼ぶように
	// なったことで、GetDebugInfo()がIsGrounded()/CountWheelsGrounded()を自前で
	// 再実行せず(毎フレーム余分に5本のレイキャストが発生してしまう)、このフレームで
	// 既に計算済みのレイキャスト結果を再利用できるようにしている。
	bool m_lastTouchingGround = false;
	int m_lastWheelsGroundedCount = 0;
	Color m_boostFlameColor = Color(1.0f, 0.55f, 0.05f, 1.0f);

	// GetTrueForward/Right/Up()参照。Update()が毎フレーム(canDriveの状態に関わらず)保存する。
	// 空中で使うかどうか(=呼び出し側で凍結するかどうか)の判断はCar側では行わない。
	Vector3 m_lastTrueForward = Vector3(0.0f, 0.0f, 1.0f);
	Vector3 m_lastTrueRight = Vector3(1.0f, 0.0f, 0.0f);
	Vector3 m_lastTrueUp = Vector3(0.0f, 1.0f, 0.0f);

	// ApplyThrottleが入力を「通常の加速」ではなく「ブレーキ」とみなすために必要な、
	// 逆方向のForward速度の最小値(m/s)。ApplyLateralGripは旋回中、車体の向きと実際の
	// 速度方向のズレを毎フレーム部分的にしか補正しないため、Wを押し続けていても
	// currentForwardSpeedが一瞬だけわずかに負になることがある。ごく小さな閾値だと
	// このノイズを誤ってブレーキ要求とみなしてしまい、その1フレームだけ加速が止まって
	// しまう(「A/Dを離すと時々前進が止まる」ように感じる原因になっていた)。実際に
	// はっきりとした逆方向の速度が出ている時だけブレーキとみなすことで、この誤爆を防ぐ。
	float m_brakeEngageThreshold = 0.6f;

	// m_lowSpeedFullSteerThresholdとm_highSpeedSteerFalloffStartには、正確なロケット
	// リーグの数値資料はない(実際のロケットリーグの旋回モデルはホイール/サスペンションの
	// レイキャストによるもので、このような単純なスカラー曲線ではないため)。あくまで
	// 体感で調整したチューニング値。
	float m_lowSpeedFullSteerThreshold = 1.7f;		// この速度以下では、速度0への近さに応じて旋回を弱める
	// 速度0ではA/Dが一切回転を生まないようにしてある。旋回はある程度速度が出てから
	// 効き始め、m_lowSpeedFullSteerThresholdに近づくにつれ最大まで強まっていく。
	float m_minSteeringScaleAtRest = 0.0f;
	// NOTE(修正): car-soccer.com(参考ゲーム)と比較したユーザーからのフィードバックで
	// 「旋回が軽すぎる・曲がりすぎる・制御しづらい」との報告を受けての調整(以前は10.0f)。
	// m_lowSpeedFullSteerThreshold(1.7)からこの値までの区間は旋回性能が常に100%のまま
	// 落ちない――つまり10.0だと、最高速度23.0のうち約43%(1.7〜10.0)という通常の巡航速度
	// 帯のほとんどが、速度による減衰を一切受けないフルパワーの旋回(m_turnSpeed=4.3rad/s
	// そのまま)になっていた。減衰の開始をより低い速度から始めることで、低速での小回り
	// (m_lowSpeedFullSteerThresholdより下は変更していないため影響なし)は維持したまま、
	// 通常の巡航〜中速域での旋回を体感的に落ち着かせる。m_turnSpeed自体(空中操作
	// ApplyAirControlとも共用)は変更していないため、空中操作の挙動には影響しない。
	float m_highSpeedSteerFalloffStart = 6.0f;	// この速度を超えたあたりから旋回性能を落とし始める
	float m_minSteeringScaleAtMaxSpeed = 0.45f;		// 最高速度到達時点でも、この割合までは旋回できる(2026-12-03: 0.4→0.45。高速で曲がらなさすぎるため、実機で調整。14.1m/s以上で4.3×0.45≈1.94rad/s)

	// 低速の旋回(2026-11-04。docs/experiments/steering/README.md): 上の曲線は低速(1.7〜6m/s)でヨー角速度が4.3rad/sに張り付き、
	// 本家の目安(速度に比例して増え、7m/s前後で頭打ちの約2.2rad/s)の2〜4倍だった。前進速度がm_lowSpeedYawBlendStart以下では
	// 本家の表から求めたヨー角速度(m_lowSpeedYawGain倍)を使い、m_lowSpeedYawBlendEnd以上では従来の曲線そのまま、
	// 間はsmoothstepでつなぐ。m_turnSpeed(空中制御と共用)は変えない。
	float m_lowSpeedYawBlendStart = 12.0f;	// この前進速度[m/s]以下は本家の表(8〜14m/sの掃引で、10〜11だと12m/s付近に本家の表より約10%高いコブが出るため12に決めた)
	float m_lowSpeedYawBlendEnd = 13.5f;	// この前進速度[m/s]以上は従来の曲線(従来と完全に同じ値)。旋回中の14m/sの前進成分は約13.7なので、これを超えると14m/sが変わる
	float m_lowSpeedYawGain = 1.0f;			// 本家の表のヨー角速度に掛ける倍率

	// Phase 6 エアロール。車体のローカルUpとワールドUpの内積がどれだけあれば
	// IsWheelsDown()が「運転できる」とみなすかの閾値。これを下回るとthrottle/steering/
	// グリップは一切効かなくなる(Update()内のcanDriveゲーティング参照)。実際の
	// ロケットリーグでは、屋根や側面から着地するとタイヤが使い物にならない向きになり、
	// 空中で自分で起き上がるまで動けない、という挙動に合わせている。正確なロケット
	// リーグの数値資料はなく、あくまで妥当な近似値(だいたい垂直から60度以内)。
	float m_wheelsDownThreshold = 0.5f;

	// NOTE: AreWheelsGrounded()の判定を厳しくした(m_rsRayLength(旧m_wheelRayStartMargin/
	// m_wheelRayCheckDistance)参照)副作用として、サスペンションを持たないただの剛体の
	// 箱は、普通に走っているだけでもBulletの離散衝突判定やごくわずかなバウンドで
	// 1〜数フレーム瞬間的に4輪判定が外れることがある。それを即座に「走行不能」扱い
	// してしまうと、その一瞬だけangularFactorが全軸解放され、ApplyAirControl()が
	// (スロットル/ステアリング入力をピッチ/ヨー/ロールとして)実際に車体を回転させて
	// しまい、普通に走っているだけで急に転倒してエアロール状態になる、という不具合の
	// 原因になっていた。canDriveの判定にだけ、この猶予期間を設ける
	// (m_wheelsGroundedGraceTimer/m_wheelsGroundedGracePeriod、Update()参照)ことで、
	// 一瞬の接触ロスを無視しつつ、本当に転倒した場合はこれまで通り検知できるようにする。
	float m_wheelsGroundedGraceTimer = 0.0f;
	// NOTE(修正): 壁/カーブ走行中は接地輪数が0<->2で数フレームごとに揺れ、ヘッドレス実測で
	// 0輪の連続が0.15秒を超えるたびにcanDriveが一瞬OFFになり(=回転ロック解除・カメラ基準の
	// 凍結/再開・「空中状態」への移行)、壁から床へ戻る際の空中扱いやカメラ揺れの一因に
	// なっていたため、0.15->0.3へ延長。ジャンプ直後はm_recentJumpSuppressionDurationとの
	// max()で別途抑制されるため、ジャンプ挙動には影響しない。
	float m_wheelsGroundedGracePeriod = 0.3f;

	// NOTE(追加・カーブ接地判定の緩和): 実際のロケットリーグの車輪は1本ずつ独立した
	// バネ・ダンパー式サスペンションを持ち(可動域はよく12uu=このプロジェクトの
	// スケールで0.12mと言われ、m_rsRayLength(旧m_wheelRayCheckDistance)と奇しくも同じ値)、1輪だけ
	// 接地を失っても残り3輪はそのまま機能し続ける。対してこのプロジェクトは4輪の
	// レイキャストを合算するだけの簡易実装で、Update()のwheelsGroundedはこれまで
	// 「4輪すべて」を要求していた。この差が、床→壁のような急なカーブで車体の姿勢が
	// わずかに遅れて一部の車輪だけ浮いた瞬間、本来なら残りの車輪で駆動・グリップが
	// 効き続けてよいはずが、この判定のせいで駆動力・ラテラルグリップ・カーブ吸着力
	// (m_adhesionStrengthMultiplier)まですべて同時に無効になり、速度が崩壊する主因の
	// 一つになっていた。サスペンションそのものを実装する大改修は避け、代わりに
	// 「4輪すべて」から「この本数以上」へ判定を緩めることで、実際のロケットリーグの
	// 「車輪ごとに独立してグリップが働く」という結果に近づける。
	int m_minWheelsGroundedForDriving = 2;

	// NOTE(全面更新・力ベースの面追従、段階1、2026-10-24): RocketSimの式のサスペンションと押し付け力(ApplySuspension参照)。
	// RocketSim(RLの有志による逆解析。公式ではない)の値: btVehicleRL.cpp:270-303、RLConst.h:158-165、Car.cpp:485-496。
	// 旧実装(静止長0.015m・剛性800・ダンパー30・上限60m/s^2、押し付けは2輪以上でmin(1,輪数/3)倍)は削除した。
	// 以下は保存しない項目(ImGuiで動かせるが保存されない。保存すると、後でコードの既定値を変えても古い保存値で動き続けるため)。
	// 本家の値から変える場合は、ここの既定値を変えて、理由をdocs/experiments/curve_lag/README.mdに記録する。
	bool m_suspensionEnabled = true;
	float m_rsStiffness = 500.0f;				// 圧縮1あたりの配分前の加速度[1/s^2]。RocketSimのSUSPENSION_STIFFNESS
	float m_rsDampingCompression = 25.0f;		// 路面へ近づくとき[1/s]。WHEELS_DAMPING_COMPRESSION
	float m_rsDampingRelaxation = 40.0f;		// 路面から離れるとき[1/s]。WHEELS_DAMPING_RELAXATION
	// 車輪ごとの荷重配分。RocketSimのSUSPENSION_FORCE_SCALE_FRONT 35.75 / BACK 54.265 を質量180で割った厳密値(0.19861 / 0.30147)。
	// 段階1では試作(H4c)の計測値に合わせて4桁に丸めた値(0.1986 / 0.3015)にしていたが、本家の値を基準にする方針のため厳密値にした(2026-10-24)。
	// 値の小さな差で、斜め進入22m/s・30°の車線の速度落ちが大きく変わる(例: end12で0.31 → 3.67)。これは斜め進入の既知の問題の性質で、この値のせいではない(README参照)。
	static constexpr float kRsFrontShare = 35.75f / 180.0f;
	static constexpr float kRsRearShare = 54.265f / 180.0f;
	// 押し付け力で「スロットルなしでも前進中」とみなす前進速度[m/s]。RocketSimのSTOPPING_FORWARD_VEL 25uu/s。
	static constexpr float kRsStoppingForwardSpeed = 0.25f;
	// このフレームでスロットル(ブースト残量があればブーストも)を入れているか(Update()が設定。押し付け力の強さに使う)。
	bool m_stickyThrottleHeld = false;
	// NOTE(追加・RL型の空中回転): 実物のロケットリーグの角加速度[rad/s^2](ヨー9.11、ピッチ12.46、
	// ロール38.34)と最大角速度5.5[rad/s]。入力の無い軸はm_airAngularDamping[1/s]で減衰する。
	// (ApplyAirControl参照)
	float m_airYawAccel = 9.11f;
	float m_airPitchAccel = 12.46f;
	float m_airRollAccel = 38.34f;
	float m_airMaxAngularSpeed = 5.5f;
	// 軸ごとの減衰[1/s]。RocketSimのCAR_AIR_CONTROL_DAMPING=(30,20,50)にCAR_TORQUE_SCALE(2*pi/65536*1000=0.09587)を
	// 掛けた値(RLの有志による逆解析。公式値ではない)。旧実装は全軸3.0の共通値だった。ピッチ/ヨーは入力があるほど
	// 弱まり、ロールは入力に関わらず一定(ApplyAirControl/ApplyFlip参照)。
	float m_airPitchDamping = 30.0f * 0.0958738f;	// 約2.88
	float m_airYawDamping = 20.0f * 0.0958738f;	// 約1.92
	float m_airRollDamping = 50.0f * 0.0958738f;	// 約4.79

	// 接地中に路面へ押し付ける加速度の基準[m/s^2](重力と同じ大きさ)。実際の強さは 0.5 +(スロットルあり、または前進中なら 1-|法線y|)倍
	// (RocketSimと同じ。ApplySuspension参照)。保存しない項目。
	float m_stickyAccel = 6.5f;

	// NOTE(追加): 意図的な地上ジャンプの後、この秒数の間はホイールのレイキャストが何を
	// 示していようとcanDriveを抑制する(ApplyJump/Update()でのm_recentJumpTimerの使い方
	// 参照) -- ジャンプ直後の最初の数フレームは、車体がまだm_rsRayLength(旧m_wheelRayCheckDistance)を
	// 超える高さまで上昇していないため、通常はレイキャストがまだ「接地」を返してしまう。
	// -1は現在どのジャンプに対しても抑制していないことを意味する。ApplyJumpは地上
	// ジャンプの発生時にこれを0へ設定し、Update()がカウントアップして期限切れになったら
	// -1へ戻す。m_jumpSpeed=3.3のジャンプがm_rsRayLength(旧0.12)を超えるまでの
	// 約0.036秒を十分に超える値を選んでおり、これが期限切れになる頃には生のレイキャスト
	// 結果も既に一致しているはずで、唐突な切り替わりではなく滑らかな引き継ぎになる。
	//
	// NOTE(修正): Update()は実際の抑制ウィンドウとして、この値とm_wheelsGroundedGracePeriod
	// の長い方(std::max)を使う。これより短いままだと、抑制が終わった直後からグレー
	// タイマー自身がm_wheelsGroundedGracePeriodに達するまでの隙間が生じ、車が完全に空中に
	// あるにもかかわらずグレー猶予だけを根拠にcanDriveが一瞬trueへ戻ってしまうことがあった
	// (「ジャンプして即座に下を向くとカメラも下を向いてしまう」症状の原因。詳細はUpdate()の
	// 該当箇所のNOTE参照)。
	float m_recentJumpTimer = -1.0f;
	float m_recentJumpSuppressionDuration = 0.1f;

	// 外から打ち上げられた(ゴールの爆風。NotifyLaunched)後、地上の扱いを止める窓のタイマー[秒]。-1=止めていない。
	// ジャンプのタイマー(m_recentJumpTimer)とは別に持つ: 止めるのは地上の扱い(接地の判定・猶予タイマーの0戻し・ばねと押し付け力)だけで、
	// ジャンプのタイマーを読む別の処理(着地でフリップの時間切れを戻す処理。ApplyJump)には効かせない。窓の長さはジャンプと同じ
	// (m_recentJumpSuppressionDurationとm_wheelsGroundedGracePeriodの長い方)。ジャンプの出来事・効果音・演出は出さない。
	float m_launchTimer = -1.0f;

	// NOTE(追加): 壁/天井走行時の面法線(Update()参照)には、上の猶予タイマーがまさに
	// 解消しようとしている「4輪接地の瞬間的なロス」と全く同じ問題があったが、それ自身には
	// 猶予が無かった: CountWheelsGrounded()は少なくとも1輪のレイが当たった時だけ出力の
	// 法線を書き込むため、4輪すべてが一瞬だけ外れるフレーム(ちょうど猶予期間が想定して
	// いるようなバンプ)では、代わりに呼び出し側のフォールバックのデフォルト値が使われて
	// いた -- これは以前、毎フレーム新しいワールドUpのリテラル値だった。壁の上では
	// このフォールバックは本当の面法線とはかけ離れているため、IsWheelsDown()がfalseを
	// 返してしまい、壁/天井走行中に限って猶予期間が無効化されてしまっていた。代わりに
	// ここで直近の「実際に計測した」面法線を保持する(CountWheelsGrounded()が少なくとも
	// 1輪の接触を報告した時だけ更新し、それ以外はそのまま)ことで、瞬間的に全輪が
	// 外れたフレームでも、依然としてほぼ正しい直近の値を使い続けられる。これは猶予
	// タイマーがwheelsGroundedForDriving自体に対して既に行っていることと同じ考え方。
	Vector3 m_lastSurfaceNormal = Vector3(0.0f, 1.0f, 0.0f);

	// NOTE(追加): m_lastSurfaceNormalが生のフレーム単位の計測値をどれだけ速く追いかけるか
	// (0〜1、60fps基準で1フレームあたり残りの差をどれだけ縮めるか -- 他の箇所の
	// m_stiffness/m_autoLevelRampUpDurationと同じフレームレート非依存の形)。
	// ApplySteeringの高ゲインなオートレベルが反応する対象から、フレーム単位の高周波
	// ノイズを取り除くために存在する(Update()内、この値の使用箇所のNOTE参照)
	// -- メッシュの面数を増やしてもなお、カーブしたランプを走行中に車がガタつくという
	// 報告を受けての対応。0.3はおよそ0.1〜0.2秒で収束し、ランプ遷移全体(それより
	// 明らかに長い時間かけて通過する)には遅れずに追従できるだけの速さがある。
	float m_surfaceNormalSmoothingRate = 0.3f;

	// NOTE(追加・壁走り誤発動対策): ゴール柱の角のような、床-壁ランプよりもずっと急な
	// ジオメトリ変化(車体幅に対して数単位しかない狭い曲率半径)に高速で衝突すると、
	// 車が物理的に転倒し、その転倒した姿勢のままたまたま壁側を向いたホイールレイが
	// 「接地」と誤検出され、実際には転倒しているだけの状態を正規の壁走り面として
	// 採用してしまう不具合があった(ゴール柱付近で車が引っかかって動けなくなる、と
	// 実機テストで報告された不具合の根本原因——ArenaGeometry.cppではなくこちら側の
	// 物理・制御ロジックの問題と判明した)。Update()で、CountWheelsGrounded()が返す
	// 生の計測法線が直前フレームのm_lastSurfaceNormalからこの2つのしきい値を超えて
	// 急変した場合、その計測を疑わしいものとして棄却し、この面走行遷移(および
	// wheelsGroundedCount由来の各種判定)を1フレームだけ無効化する
	// (通常の床-壁ランプ遷移は*RampSegmentsによって細かく分割されているため、
	// 1フレームあたりの法線変化はごく小さく、この安全策が正当な壁走りを妨げることはない)。
	// m_wallRideRejectMaxNormalDotはcos(なす角)——値が小さいほど大きな角度変化まで
	// 許容する(0.7≈45.6°、0.5=60°、0.0=90°)。
	// NOTE(修正): m_wallRideRejectMinSpeedは当初8.0(高速衝突時のみを対象にする想定)
	// だったが、実際にヘッドレスRPCブリッジ+構造化ログで1フレームずつ実測したところ、
	// 危険な急変(1フレームでdot=0.15、なす角約82°)が起きたのは衝突直後の高速時ではなく、
	// その後の減速・落下を経た*低速時*(速度≈3.8)だった——衝突で失われた速度が回復する
	// 前に接地が誤検出されるため。高い下限速度のままではこの誤検出をすり抜けてしまい、
	// 実際に修正が効いていないことをこの実測で確認した。ほぼ静止している場合(縮退した
	// 法線計算のノイズ)だけを除外できればよいため、大きく引き下げた。
	float m_wallRideRejectMaxNormalDot = 0.7f;
	float m_wallRideRejectMinSpeed = 0.5f;

	// NOTE(削除・力ベースの面追従、段階1、2026-10-24): ここにあった回転スパイク棄却(m_rotationSpikeRejectMaxDeltaSpeed=3rad/s、
	// m_lastFrameRotation、m_hasLastFrameRotation。ランプのセグメント境界でBulletが注入する異常な角速度を、直前に指令した角速度との
	// 差で見つけて姿勢を前フレームへ戻す処理)を削除した。経緯はCar.cppのUpdate()冒頭のNOTEと
	// docs/experiments/curve_lag/README.md「『力で面に沿わせる方式』(B案)の試作と計測」を参照。
	// m_lastCommandedAngularVelocityは、ApplySteeringが最後に指令した角速度(デバッグ・診断用)として残している。
	Vector3 m_lastCommandedAngularVelocity = Vector3::Zero;

	// NOTE(追加): 「接地面が下向き」(壁->天井のカーブの上半分と天井)とみなす法線yの閾値(法線y < この値)。床・壁(法線y >= 0。
	// 壁は法線yが厳密に0)は含まない。接地輪0本の猶予中に「面から離れる速度を消す処理」を止める条件に使う(Car.cppのUpdate参照)。
	// 以前はここに、ブースト未使用時に天井に張り付かない処理(m_ceilingDetachNormalY=-0.9)があったが、本家どおり
	// ブーストなしでも天井まで回り込むよう削除した。
	static constexpr float kCeilingSideNormalY = -0.001f;

	// 平らな天井とみなす基準法線yの閾値(基準法線y < この値)。この面では、接地輪が残っていても「面から離れる速度の除去」を止める
	// (Car.cppのUpdate参照)。除去を続けると、車が天井へ押し付けられたまま本家より長く(約1.5秒)乗り続ける。
	// 壁・カーブ(法線y >= -0.7)では除去を続ける(止めるとカーブ途中で車輪が浮く)。保存しない項目。
	float m_flatCeilingAwayStopNormalY = -0.7f;

	// トンネリング防止ガード用(Car.cppのUpdate冒頭参照)。前フレームの車体中心位置と、
	// 「1フレームの移動がこれ未満なら通常走行、これ以上ならテレポート」とみなす上限。
	Vector3 m_lastFramePosition = Vector3::Zero;
	bool m_hasLastFramePosition = false;
	int m_tunnelRescueStreak = 0;			// 連続して救済したフレーム数
	int m_tunnelRescueMaxStreak = 30;		// これを超えたら有効側へ後退させて連続カウントをリセットする(永久固定の防止。1フレーム休ませると面を抜ける)
	float m_tunnelBackoffDistance = 0.25f;	// 上記の後退距離[m]
	float m_tunnelGuardMaxStep = 1.0f;

	// オートレベル(ApplySteering参照)。canDrive中、車体のローカルUpとtargetUp(通常は
	// ワールドUp。壁・天井のカーブを走行中は実測したその面の法線)とのズレ(=傾きの
	// 大きさにおおよそ比例する)にこの倍率をかけたものを、傾きを戻す方向の角速度として
	// 毎フレームステアリングと同時に加える。
	//
	// NOTE(修正): m_autoLevelGainは以前、意図的に小さな値(3.0)だった。これはあくまで
	// 床上でのわずかな残留ジッターを補正するだけで良かったため -- しかし、生の補正量は
	// gain*sin(angle)であり(up x targetUpの大きさは両者の間の角度のsin)、
	// m_autoLevelMaxSpeedによるクランプに関わらず、90度ずれた最悪のケースでも
	// 「gain自体が上限」になってしまう。そのため上記の壁/天井ランプへの一般化が、
	// m_autoLevelMaxSpeedをどれだけ引き上げても実質的に約3rad/sで頭打ちになってしまい、
	// 実際に走行しながら小半径のカーブを追従するには全く足りない速さだった(「カーブした
	// エッジの途中で接地判定を失う」という報告があった)。gainを10へ引き上げ
	// (90度で最大約10rad/s)、m_autoLevelMaxSpeedもそれより十分高い値へ引き上げることで、
	// 実際にはクランプではなくgainが補正速度を決めるようにした。あわせて
	// Arena::FloorRampRadius/CeilingRampRadiusも引き上げている。これはより緩やかな
	// カーブほど、同じ走行速度に対して比例的に遅い追従速度で済むようにするため。
	// 床の上の挙動は引き続き影響を受けない: そこでは元々upがtargetUpに近いため、
	// gainの値に関わらず生の補正量は小さいまま。
	// NOTE(修正): 10.0/12.0からやや控えめに7.0/9.0へ引き下げていた。gainを最初に引き上げて
	// 以降、ランプ半径は広げられており(Arena::FloorRampRadius/CeilingRampRadius、当時は
	// 5.0/4.0)、ホイールレイキャストの許容範囲/CCDも別の理由で緩められていたため、
	// カーブを追従するのにgain=10を選んだ当時ほど強い補正率はもう必要なくなっていた
	// -- そしてその強すぎる補正率こそが、報告されていたガタつきの一因である可能性が
	// 高い(大きなgainは入力側のわずかなフレーム単位のノイズを、指令する角速度側の
	// それに相応する大きなジャンプへ増幅してしまう)。同じ症状に別の角度から対処する
	// ため、すぐ下のm_autoLevelOutputSmoothingRateもあわせて追加した。
	// NOTE(修正): 本家ロケットリーグの実測値に合わせてArena::FloorRampRadius/
	// CeilingRampRadiusを5.0/4.0→2.5/2.0へ再び縮小した(当時「不足していた」3.0/2.5
	// よりもさらに小さい)。半径が小さいほど同じ走行速度に対して必要な追従速度が
	// 比例的に上がるため、この縮小に合わせてgainを7.0→12.0、m_autoLevelMaxSpeedを
	// 9.0→15.0へ引き上げた(上のNOTEの「gain=10で当時の3.0/2.5に足りていた」を基準に、
	// さらに半径が小さくなった分を上乗せした見積もり)。ガタつき対策として同時に
	// 導入したm_surfaceNormalSmoothingRate/m_autoLevelOutputSmoothingRateは変更して
	// いないため、gainを上げたことでジッターが再発する場合はこの2つを先に調整すること。
	// この値自体はコード上の類推による見積もりであり実走行では未検証——壁・天井の
	// カーブ走行中に接地(wheels down)を失わないか、実機での確認が必要。
	// NOTE(修正): 上のNOTE群の「未検証」が、今回ついに実機・ヘッドレスRPCの両方で
	// 「不足している」と確認された。診断用に追加したwheelsTouchingCount(GET_STATE
	// のcar_wheels)で計測したところ、無ブースト最高速14.1で床→壁カーブ(半径2.56)に
	// 進入すると、車体の傾き追従が追いつく前にx=38.8付近で4輪接地→2輪接地へ落ち、
	// その後さらに0輪接地(完全に浮く)まで進んで壁へ激突していた。
	// 必要な追従角速度はω=v/R=14.1/2.56=~5.51rad/s。gain*sin(error)=ωより、
	// 旧gain=12では定常誤差角がsin(error)=5.51/12=~0.459 -> 約27.3度に達してしまう
	// (車輪のレイ許容量m_rsRayLength(旧m_wheelRayCheckDistance)=0.12と車体半奥行き0.59から見積もると、
	// 車輪が外れ始めるのはおよそ12度前後の傾き誤差から)。27度は許容量の2倍以上であり、
	// 4輪接地を維持できないのも当然の結果だった。誤差角を数度程度まで抑えられるよう、
	// gainを12.0→20.0、m_autoLevelMaxSpeedをそれより十分高い25.0へ引き上げる。
	float m_autoLevelGain = 20.0f;
	float m_autoLevelMaxSpeed = 25.0f;

	// NOTE(追加): ApplySteeringの「出力」(最終的に指令されるオートレベルの角速度)を
	// 平滑化する。これはUpdate()のm_surfaceNormalSmoothingRate(オートレベルが反応する
	// 「目標値」のみを平滑化するもの)に加えての対応。車体がランプメッシュと実際に
	// 接触している最中に、毎フレーム角速度を直接上書きすることは -- しかもBullet自身の
	// 接触ソルバーが物理サブステップごとに独立して同じ接触を解決している中で行うことは
	// -- 目標値自体がどれだけクリーンであっても、ジッターの一般的な既知の原因になる
	// (外部からのハードな速度上書きが、フレームをまたいでソルバー自身の補正と競合して
	// しまうことがある)。出力そのものを平滑化することで、どこ由来であれ実際の指令値に
	// 届いてしまう残りのノイズを抑える。0.4はおよそ0.07〜0.15秒で収束し、ステアリングの
	// 反応が鈍く感じられるほど遅くはない。
	float m_autoLevelOutputSmoothingRate = 0.4f;
	Vector3 m_lastAutoLevelCommand = Vector3::Zero;

	// NOTE(追加): canDriveが直近trueになってから、オートレベル項が0から全開の強さまで
	// 立ち上がるのにかかる秒数(ApplySteeringのcontinuousDriveDuration引数、および
	// Update()のm_canDriveDuration参照)。そこで説明されている着地時のスナップを
	// 和らげるために存在する -- ステアリングの反応が鈍く感じられない程度に短く
	// (ステアリング自体は和らげておらず、傾き補正のみ和らげている)、かつ着地直後に
	// 即座に水平へスナップするのではなく落ち着いて見える程度には長くしてある。
	float m_autoLevelRampUpDuration = 0.25f;

	// Update()参照。canDriveが連続してtrueである秒数(false になった瞬間0にリセットされる)。
	// ApplySteering()のオートレベル立ち上がり(上のm_autoLevelRampUpDuration)にのみ使う。
	float m_canDriveDuration = 0.0f;

	// Self-right。悪い姿勢での着地から復帰する際にこの軸周りに回転させる(ワールド空間。
	// ApplyJumpの「接地しているがWheelsDownがfalse」の分岐参照)。-1は現在Self-right中で
	// ないことを意味し、0以上は開始からの経過秒数。
	Vector3 m_selfRightAxis = Vector3(1.0f, 0.0f, 0.0f);
	float m_selfRightTimer = -1.0f;

	// Self-rightの回転が(IsWheelsDown()がなかなかtrueにならないなど何らかの理由で)
	// 終わらない場合に備えた安全装置。これがないと理論上ずっと回り続けてしまう可能性がある。
	float m_selfRightMaxDuration = 1.5f;

	// Self-rightの回転を止める閾値(車体のローカルUpとワールドUpの内積)。m_wheelsDownThreshold
	// (0.5、垂直から60度以内で「走行を許可する」ための緩い閾値)をそのまま流用すると、
	// まだかなり傾いた状態(60度)で回転が止まってしまい、「起き上がりが足りない」ように
	// 見える原因になっていた。Self-rightは「ほぼ真っ直ぐ起き上がる」ことが目的なので、
	// より厳しい(ほぼ垂直に近い)専用の閾値を使う。
	float m_selfRightStopThreshold = 0.9f;

	// NOTE(追加): Self-rightの回転を、0から一気にm_flipAngularSpeedの全開速度へスナップし、
	// m_selfRightStopThresholdを超えた瞬間にピタッと止める代わりに、開始と終了それぞれで
	// 緩やかにする(「唐突に感じる」「もっと滑らかに収まってほしい」という報告を受けての
	// 対応)。m_selfRightRampDurationは開始時の立ち上がり(m_selfRightTimerからの秒数)に
	// かかる時間、m_selfRightEaseOutWindowはm_selfRightStopThresholdに達するどれだけ手前
	// (「up.yの距離」で)から減速を始めるか、m_selfRightMinSpeedFractionは強制停止に
	// 切り替わる前に減速していく下限(0まで落とし切らないことで、最後の最後で
	// ノロノロにならないようにしている)。詳細はApplySelfRight()参照。
	float m_selfRightRampDuration = 0.1f;
	float m_selfRightEaseOutWindow = 0.25f;
	float m_selfRightMinSpeedFraction = 0.2f;

	// NOTE: 自動スタック検知(Update()参照)。以前は、車体が前や横に「立った」状態
	// (WheelsTouching=0/4、しかも車体中心からの1本レイ(IsGrounded)すら地面に届かない
	// ほどの極端な傾き)になると、ジャンプ押下によるSelf-right発動条件
	// (touchingGround && !IsWheelsDown())の`touchingGround`自体が成立せず、プレイヤーが
	// 何をしても復帰できず詰んでしまうことがあった。4輪が接地しておらず、かつ
	// フリップ/Self-right中でもなく、かつ車体がほとんど動いていない(=何かにもたれて
	// 静止している)状態がm_stuckDuration秒続いたら、向き(touchingGroundの有無に関係
	// なく、車体の実際の傾きから計算)を問わず自動でSelf-rightを開始する。これにより、
	// 重心を下げる・複合形状にするといった大きな物理構造の変更なしに、詰み状態からの
	// 復帰を保証する。
	float m_stuckTimer = -1.0f;
	float m_stuckSpeedThreshold = 0.5f;
	float m_stuckDuration = 1.0f;
};
