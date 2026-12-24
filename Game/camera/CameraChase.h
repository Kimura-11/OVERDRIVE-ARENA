#pragma once
//==============================================================================
// CameraChase.h
//
//   対象(現在は Car)を後方から追いかける、ロケットリーグ風のチェイスカメラです。
//   system/camera.h の Camera クラスを継承し、Update() をオーバーライドして
//   追従挙動だけを追加しています。
//
//   CarCam(車の背後から追従)と BallCam(車を中心に、ボールの反対側へ回り込む)の
//   2モードを持ち、ToggleMode()で切り替えられます。切り替え時は瞬間移動せず、
//   m_transitionSpeedの速さで前の位置/注視点から滑らかにブレンドします。
//
//   Stiffnessによる追従は、フレームレートに依存しない指数関数的な補間
//   (毎フレーム「現在位置から目標位置へStiffnessの割合だけ近づく」)で実装して
//   おり、これにより「急加速するとカメラが置いていかれて距離が伸び、減速すると
//   追いついて距離が縮む」という、本家ロケットリーグのカメラの体感に近い挙動を
//   バネの速度状態を持たずに簡潔に再現しています。
//
//   確定したカメラの設計(経緯と計測は docs/experiments/camera/ballcam_investigation.md):
//     - 設定値は本家の値(FOV110/距離300uu/高さ90uu/Angle-5/Stiffness0.40/Swivel4.00/Transition1.20)。
//     - 壁・天井でもカメラはロールしない(画面の上は常にワールドの上。ApplyNoRollView)。
//     - ボールカムは「型6」: 車を中心にボールの反対側へ回り込む。水平の向きと仰角は別々に、2次追従でなめらかに動かす。
//       屋根のボール(ドリブル域)では見上げず向きも保持し、壁・天井ではカメラをアリーナの内側に止める(回り込み止め)。
//==============================================================================
#include "../system/camera.h"

class CameraChase : public Camera {
public:
	enum class Mode {
		CarCam,
		BallCam,
	};

	// 視野角は本家の設定(水平FOV110度)。調整はDrawTuningUI()のFOV。
	CameraChase() { SetFovDegrees(110.0f); }

	// 追従対象(車)の位置を毎フレーム渡す(値渡し。ポインタを保持しないので寿命の心配がない)。
	// 本家RLのカメラの基準点に合わせて、当たり判定(剛体)の中心を渡すこと(Car::GetPosition())。
	void SetTargetPosition(const Vector3& targetPosition) { m_targetPosition = targetPosition; m_hasTarget = true; }

	// 追従対象のYaw(ラジアン)を毎フレーム渡す。BallCamの退化ケース(車がボールの真上にいる
	// 時のフォールバック方向)にのみ使う。CarCamの実際の向き計算は下のSetTargetOrientationBasis
	// を優先する(呼ばれていれば)。
	void SetTargetYaw(float yawRadians) { m_targetYaw = yawRadians; }

	// NOTE(追加):
	// CarCamの実際の姿勢基準(車自身の本当のForward/Right/Up)。これは以前の「常に
	// 車のYawだけを使ってワールドUp周りに公転する」方式を置き換えるもの。ComputeCarCamDesired()は、
	// ワールドY回転ではなく、この姿勢基準から直接、公転オフセット/注視点を組み立てる
	// (壁・天井でも車の実際の姿勢に合わせた位置になる。画面の上は常にワールドの上: ApplyNoRollView)。
	// 呼び出し側(ArenaScene)は、SetTargetYawと同じ条件でこれをゲートすべき: 車が実際に走行
	// 可能な間だけ呼ぶ(Car::CanDrive())こと。これにより、本当に空中/宙返り中の
	// 車のスピンにカメラが追従してしまうことを防ぐ-- 空中では単にこの
	// 関数を呼ばないだけで、カメラは最後に接地していた向きに固定されたままになる。
	// これはSetTargetYawが既に依存している「フリーズ」挙動と同じ。この関数が一度も
	// 呼ばれる前(例えば最初のフレーム)は、ComputeCarCamDesired()は元の
	// Yawのみ/ワールドUp基準の挙動にフォールバックする。
	void SetTargetOrientationBasis(const Vector3& forward, const Vector3& right, const Vector3& up) {
		m_rawTargetForward = forward;
		m_targetRight = right;
		m_rawTargetUp = up;
		if (!m_hasTargetOrientationBasis) {
			m_targetForward = forward;
			m_targetUp = up;
		}
		m_hasTargetOrientationBasis = true;
	}

	// 「空中(走行不可)か」を毎フレーム渡す。空中では、カメラの姿勢基準を「地上のカメラ角度」
	// (ヨーのみ・ワールドUp基準)へ、本家の速さで戻す(UpdateAirReturnBasis)。高さは変えない(本家どおり)。
	void SetTargetAirborne(bool airborne) { m_isAirborne = airborne; }

	// NOTE(追加・ドリフト中のCarCam。docs/experiments/drift/README.md 30章以降): パワースライドのアナログ量(0〜1。Car::GetPowerslideAmount)を毎フレーム渡す。
	// 量が0のとき、CarCamの動きは従来と完全に同じ(量に比例する分だけ変わる)。ドリフト中、カメラの向きは車体のヨーに約0.2秒(kBasisSmoothingRate 10/s と
	// kViewDirectionSmoothingRate 8/s の直列)遅れて付いていくので、ヨー角速度が大きいと(全開で246°/s)、車が横(約45°)から見える。
	// 視線の平滑化レート(kViewDirectionSmoothingRate)に、量に比例して m_driftViewRateBoost(1/s)を足す(README 31章。10で全開の車体とカメラ軸の角度が平均46°→32°、車の横位置が50〜64%→49〜53%)。
	// 姿勢基準のレート(kBasisSmoothingRate)にも、量に比例して m_driftBasisRateBoost を足す(README 34章)。実機で調整して、既定は ViewRateBoost 30・BasisRateBoost 6・TurnRateBoost 0 に決めた(README 37章)。
	// また、ドリフトしていない急旋回(ブーストしながら曲がるときなど)でも、床の上で車のヨー角速度(平滑化)が大きいときに、視線と姿勢基準の両方のレートへ m_turnRateBoost を足せる
	// (重み: ヨー角速度が kTurnYawRateStart から kTurnYawRateFull まで0〜1)。どれも0なら従来どおり(TurnRateBoostの既定は0)。空中・壁・天井・ボールカムには効かない。
	// yawRateは、車の上方向まわりのヨー角速度[rad/s]。
	void SetTargetDrift(float powerslideAmount, float yawRate) { m_driftAmount = powerslideAmount; m_driftYawRateRaw = yawRate; }
	// ImGui「ドリフト中のカメラ」で調整・保存できる(いずれも1/s)。
	void SetDriftViewRateBoost(float boost) { m_driftViewRateBoost = boost; }
	void SetDriftBasisRateBoost(float boost) { m_driftBasisRateBoost = boost; }
	void SetTurnRateBoost(float boost) { m_turnRateBoost = boost; }
	float GetDriftViewRateBoost() const { return m_driftViewRateBoost; }
	float GetDriftBasisRateBoost() const { return m_driftBasisRateBoost; }
	// ボールカム型6の調整項目(m_ballHoldMinHeightのコメント参照)。
	void SetBallHoldMinHeight(float meters) { m_ballHoldMinHeight = meters; }
	void SetBallHeadingDeadZoneDeg(float degrees) { m_ballHeadingDeadZoneDeg = degrees; }
	void SetBallHeadingGain(float gain) { m_ballHeadingGain = gain; }
	float GetBallHoldMinHeight() const { return m_ballHoldMinHeight; }
	float GetBallHeadingDeadZoneDeg() const { return m_ballHeadingDeadZoneDeg; }
	float GetBallHeadingGain() const { return m_ballHeadingGain; }
	void SetBallCamOutsideMargin(float meters) { m_ballCamOutsideMargin = meters; }
	// 検証用(ヘッドレスRPC SET_BALLCAM_PARAMS。負の値の項目は変更しない)。
	void SetBallViewLag(float lag) { m_ballViewLag = lag; }
	float GetBallViewLag() const { return m_ballViewLag; }
	void DebugSetBallCam(float holdMinHeight, float deadZoneDeg, float headingGain, float viewLag, float viewCap, float viewMaxRate, float viewMaxAccel) {
		if (viewMaxRate >= 0.0f) m_ballViewMaxRate = viewMaxRate;
		if (viewMaxAccel >= 0.0f) m_ballViewMaxAccel = viewMaxAccel;
		if (viewLag >= 0.0f) m_ballViewLag = viewLag;
		if (viewCap >= 0.0f) m_ballViewCap = (viewCap > 0.5f);
		if (holdMinHeight >= 0.0f) m_ballHoldMinHeight = holdMinHeight;
		if (deadZoneDeg >= 0.0f) m_ballHeadingDeadZoneDeg = deadZoneDeg;
		if (headingGain >= 0.0f) m_ballHeadingGain = headingGain;
	}
	// 検証用: ボールカムの向きの保持の重み(0〜1)を、車とボールの位置から求める(UpdateBallOrbitAnglesと同じ式)。
	float ComputeBallHoldWeight(const Vector3& carPos, const Vector3& ballPos) const;
	float GetTurnRateBoost() const { return m_turnRateBoost; }

	// BallCam用: ボールの位置を毎フレーム渡す
	void SetBallPosition(const Vector3& ballPosition) { m_ballPosition = ballPosition; m_hasBall = true; }

	// --- ロケットリーグ風パラメータ(本家の設定値。DrawTuningUIで調整・保存できる) -----------
	// 距離・高さは実際のロケットリーグの数値(Distance=300uu, Height=90uu)を
	// このプロジェクトの/100スケールに変換した値をデフォルトにしている。
	void SetDistance(float distance) { m_distance = distance; }
	void SetHeight(float height) { m_height = height; }
	// 見下ろしピッチ角度(度)。負の値で下を向く。
	void SetPitchAngleDegrees(float degrees) { m_pitchAngleDegrees = degrees; }
	// 追従の剛性(0〜1)。大きいほどキビキビ追従し、小さいほど遅れて伸び縮みする。
	void SetStiffness(float stiffness) { m_stiffness = stiffness; }
	// CarCam/BallCam切り替え時のブレンド速度(大きいほど速く切り替わる)
	void SetTransitionSpeed(float speed) { m_transitionSpeed = speed; }
	// 視野角(度)。基底Cameraへそのまま設定する(Camera::Draw()が参照する)。
	void SetFovDegrees(float degrees) { SetFov(degrees); }
	// 見回し(Swivel)の速さ。本家の設定値(既定4.0)。マウス/右スティックの見回し量はこの値/4.0倍になる。
	void SetSwivel(float swivel) { m_swivel = swivel; }
	// 切り替え時間 = TransitionSecondsAt1 / TransitionSpeed [秒](本家のTransition 1.20で0.4秒にする暫定値0.48)。
	void SetTransitionSecondsAt1(float seconds) { m_transitionSecondsAt1 = seconds; }

	float GetDistance() const { return m_distance; }
	float GetHeight() const { return m_height; }
	float GetPitchAngleDegrees() const { return m_pitchAngleDegrees; }
	float GetStiffness() const { return m_stiffness; }
	float GetTransitionSpeed() const { return m_transitionSpeed; }
	float GetSwivel() const { return m_swivel; }
	float GetTransitionSecondsAt1() const { return m_transitionSecondsAt1; }

	// ボールカムの回り込み止めで、車の周りに回した角(rad。符号つき)。検証用(ヘッドレスRPC GET_STATEのcamera_swing)。
	float GetInsideSwing() const { return m_insideSwing; }

	// NOTE(追加):
	// 計算されたカメラ位置を、アリーナの壁/床/天井の内側に収まるようクランプする
	// (壁メッシュ自体にめり込まないよう、少しマージンを取る)。これがないと、壁に
	// 近づいて走行する車は、追従するCarCamの位置をアリーナの外側へ完全に押し出して
	// しまう-- そこから車を振り返ると、壁を突き抜けてフィールド外の空間が見えて
	// しまう(「画面下端にアリーナの外側が見える」という報告のもの)。
	// halfWidth/halfDepth/ceilingHeightは、Arena::FieldWidth/FieldDepth/FieldHeight
	// と一致させること(width/depthは半分の値)。アリーナ生成後に一度だけ呼び出す。
	void SetArenaBounds(float halfWidth, float ceilingHeight, float halfDepth, float margin = 1.0f) {
		m_arenaHalfWidth = halfWidth;
		m_arenaCeilingHeight = ceilingHeight;
		m_arenaHalfDepth = halfDepth;
		m_arenaMargin = margin;
		m_hasArenaBounds = true;
	}

	// NOTE(追加): ゴール内部の走行にもカメラが追従できるようにするための、ゴール開口部の寸法
	// (Arena::GoalHalfWidth / GetEffectiveGoalHeight() / GoalDepth)。ゴールは両エンド(Z=±)
	// にX=0中心で開いている。SetArenaBounds()のクランプはゴールネットを含まない箱なので、
	// これを渡さないと、車がゴール内部へ入ったときカメラ位置が奥行き方向の壁位置でクランプされ、
	// 車とカメラの距離が開いて(最後は壁の外から)追従できなくなる。ゴールの寸法はImGuiで
	// 変更できるため、呼び出し側は毎フレーム渡すこと。
	void SetGoalBounds(float halfWidth, float height, float depth) {
		m_goalHalfWidth = halfWidth;
		m_goalHeight = height;
		m_goalDepth = depth;
		m_hasGoalBounds = true;
	}

	// NOTE(更新):
	// 手動カメラ操作。基準となるAngleに加えて、公転のYaw/Pitchを指定された差分
	// (ラジアン)だけ動かす-- プレイヤーがマウス/右スティックで見回せるようにする
	// もの。両モードで機能する: CarCamでは車の周りを公転する(車自身のYawに加算される)。
	// BallCamでは、ボールの反対側への向きに加算する(ComputeBallCamDesired参照)。
	// 次に動かされるまで値を保持し続けるのではなく、
	// 毎フレーム自動的に0へ減衰していく(Update()/m_manualLookRecenterRate参照)
	// ため、見回しをやめると、そのままの位置に留まらず既定の追従視点へ戻る。
	// pitchDeltaは内部でクランプされており、カメラが真上/真下、あるいはそれを
	// 超えて向いてしまうことはない。
	void ApplyManualLook(float yawDelta, float pitchDelta);

	float GetManualYawOffset() const { return m_manualYawOffset; }
	float GetManualPitchOffsetDegrees() const { return m_manualPitchOffsetDegrees; }
	void ResetManualLook() { m_manualYawOffset = 0.0f; m_manualPitchOffsetDegrees = 0.0f; }

	// 見回しの軸(2026-12-02、案D。実機で採用。docs/handoff/04_カメラ.md の9章)。カーカムの見回しを画面の右・上へ動かす:
	//   横: 視線が水平に近いときはワールドの上方向まわり、急なとき(視線の仰角 kLookAxisBlendStartDeg〜kLookAxisBlendEndDeg でなめらかに混ぜる)は
	//       ロールなしのカメラの画面の上方向まわりに、腕(カメラの位置)と視線を回す。縦: ワールドの仰角に足す(±kLookMaxElevationDeg で止める)。
	//   見回しで増えた押し戻し(ClampToArenaBounds)の分だけ、視線を車の側へ回す。見回しが正確に0のときは以前と同じ計算だけを通る。
	//   上下の向きは、どの面でも床と同じ(上入力=スティック上・マウス上で視線が下がる。符号は ArenaScene の入力の側のまま)。ボールカムの見回しは元からワールド基準で、変えていない。
	// 検証用(RPC GET_CAMERA_LOOK。読み取りだけ)。直近のカーカムの見回しで使った横の軸の重み(0=ワールドの上、1=画面の上)、
	// 見回しで増えた押し戻しの長さ[m]、そのために視線を回した角度[度]。見回しが0のフレームでは0に戻す。
	float GetLookAxisWeight() const { return m_lookDbgAxisWeight; }
	float GetLookExtraPush() const { return m_lookDbgExtraPush; }
	float GetLookReaimDegrees() const { return m_lookDbgReaimDeg; }

	// CarCam <-> BallCam をトグルする(プレイヤーのキー・ボタンの切り替え。2026-12-01から「車を中心に回す切り替え」)。
	//   呼び出した瞬間の実際のカメラを「車の中心から見た相対位置(水平の方位・水平の距離・高さ)」と視線の向きで覚え、
	//   kSwitchSeconds(0.29秒)のイーズアウト(1−(1−u)^kSwitchEasePower)で、毎フレーム今の車の位置から組み立てる(Update の m_swActive)。
	//   方位と視線の向きは近い側へ、距離と高さは直線で補間する。180度の切り替えでは方位と視線を必ず同じ向きに回す。
	//   壁・天井のカーカムのように縦に近いときは3次元で回す(ApplySwitchBlend)。長さとイーズは保存しない定数(実機で確認して決定)。
	//   車の位置がまだ渡されていない(SetTargetPosition 前)ときだけ、回す中心が無いので SetMode と同じ直線補間にする。
	void ToggleMode();
	// 従来の切り替え(観戦・リプレイ・SET_CAMERA_MODE の既定)。呼び出した瞬間の実際のカメラ位置/注視点をブレンド開始点として、
	// TransitionSecondsAt1/TransitionSpeed(0.4秒)の直線補間で新しいモードへつなぐ。車を中心に回す切り替えの途中なら、それを止める。
	void SetMode(Mode mode);
	Mode GetMode() const { return m_mode; }

	// 切り替えの状態(検証用。読み取りだけ。RPC GET_CAMERA_SWITCH の応答)。
	static constexpr float GetSwitchSeconds() { return kSwitchSeconds; }
	static constexpr float GetSwitchEasePower() { return kSwitchEasePower; }
	float GetModeBlendT() const { return m_modeBlendT; }			// 従来の直線補間の進み具合(1=補間していない)
	bool IsSwitchBlendActive() const { return m_swActive; }
	float GetSwitchBlendU() const { return m_swLastU; }			// 時間の進み具合 0〜1(イーズを掛ける前)
	// 水平に回す形の重みの2つの因子(積が実際の重み。1=水平に回す、0=3次元で回す。ApplySwitchBlend 参照)。
	float GetSwitchArcWeight() const { return m_swLastArcW; }		// 相対位置の水平の割合から決めた因子
	float GetSwitchViewArcWeight() const { return m_swLastViewArcW; }	// 視線の水平成分から決めた因子

	// (観戦の 0.4秒のブレンド BeginTransition は、2026-12-15 に観戦の作り直しで削除した。観戦の切り替えはすべて下の Cut)
	// --- ディレクター・観戦用(2026-12-14 にタイトルの背景のために作り、2026-12-15 から観戦でも使う。gameplay/DirectorCamera。
	//     通常のプレイでは呼ばれず、呼ばなければ何も変わらない) ---
	// カット: ボールカメラの向き・車の位置の遅れの記録を捨て、ブレンドを始めない(次の Update で新しい車の絵が1コマで決まる)。
	// 従来の直線補間(SetMode)の途中なら、それも止める。
	void Cut() {
		m_swActive = false;
		m_swSnapCarCam = false;
		m_ballOrbitValid = false;
		m_ballOrbitHeadingValid = false;
		m_ballOrbitCarValid = false;
		m_modeBlendT = 1.0f;
		++m_cuts;
	}
	// 位置の上書き: Update の最後に、ふだんどおり計算したカメラ(位置・注視点・上方向・視野角)を内側に保存してから、渡された値に差し替えて行列を作り直す。
	// 次の Update の最初に保存した値へ戻してから計算するので、上書きの間も下では追うカメラが動き続ける(外したときにすぐ今の絵が出る)。
	// 呼んだその場でも差し替える(すぐ描かれるように)。active=false で元の計算の値へ戻す。fovHorizontal は水平の視野角[度]。
	void SetPoseOverride(bool active, const Vector3& position, const Vector3& lookAt, const Vector3& up, float fovHorizontal);
	bool PoseOverrideActive() const { return m_poseOverride; }
	int CutCount() const { return m_cuts; }

	// (観戦のボール単独カメラの距離・高さ・角度の上書き SetViewOverride と公転 SetOrbitHold・ApplyOrbitLook は、2026-12-15 に削除した)

	// NOTE: 基底Camera::Update()はdelta timeを受け取らない設計だが、Stiffnessに
	// よるフレームレート非依存の補間にはdeltaSecondsが必須なため、こちらの
	// オーバーロードを新設した(基底の無引数Update()は名前隠蔽されるが、
	// このクラスの利用側は常にこちらを呼ぶ想定)。
	void Update(float deltaSeconds);

	// NOTE(追加・設定の保存): カメラの調整スライダー(Distance/Height/FOV/Angle/Stiffness/Swivel/
	// TransitionSpeed/TransitionSecondsAt1。本家の設定項目)をまとめた関数。Tune::(system/TuningStore.h)経由で
	// 「保存/読み込み」できる。ボールカム・空中・壁の挙動の値は確定済みなので、調整項目には出さない(下のkから始まる定数)。
	void DrawTuningUI();

private:
	// このフレームの「目標」カメラ位置・注視点を、現在のモードに応じて計算する
	// (Stiffness補間・モード遷移ブレンドを適用する前の、生の目標値)。
	// outUpは、その視線に対するカメラの上方向(ボールカムはワールドUp。カーカムは、実際の上方向をApplyNoRollView()が視線から決める)。
	void ComputeCarCamDesired(Vector3& outPosition, Vector3& outLookat, Vector3& outUp) const;
	// 新しい見回し(案D)。見回し0で組み立てたカーカムの、押し戻す前の位置 idealPosition・押し戻した位置 ioPosition・視線 ioView を受け取り、
	// 腕と視線を見回しの分だけ画面の右・上へ回す(上の「見回しの軸」参照)。見回しが0でないときだけ呼ぶ。
	void ApplyScreenLook(const Vector3& idealPosition, Vector3& ioPosition, Vector3& ioView) const;
	void ComputeBallCamDesired(Vector3& outPosition, Vector3& outLookat, Vector3& outUp);
	// 車を中心に回す切り替え(ToggleMode)の1フレーム分。ioPosition/ioLookat は新しいモードの結果を受け取り、補間した値を返す。
	// toUp は新しいモードの上方向(カーカムはロールなしの上方向、ボールカムはワールドの上)、outUp は補間した上方向。
	void ApplySwitchBlend(float deltaSeconds, Vector3& ioPosition, Vector3& ioLookat, const Vector3& toUp, Vector3& outUp);

	// ボールカムの水平の向き: 車→ボールの水平方向(ほぼ真上/真下のときは直前の向きを保つ)を更新する。
	// ボールカムの軌道(m_ballOrbitHeading)が定まる前のフォールバックと、車がボールの真上にいるときの向きに使う。
	void UpdateBallCamHeading();

	// SetArenaBounds()で設定した範囲内にpositionをクランプする(設定されていなければ何もしない)。
	// ボールカムもこのクランプで、壁・天井の外側へは出られない(壁・天井の上の車では、回り込み止めが
	// 腕を車の周りに回してから、ここで念のためクランプする)。
	// extraOutside: 壁・天井の外側へこのメートル数まで出てよい(試作。床より下へは広げない)。
	void ClampToArenaBounds(Vector3& position, float extraOutside = 0.0f) const;

	Vector3 m_targetPosition{};
	float m_targetYaw = 0.0f;
	bool m_hasTarget = false;

	// SetTargetOrientationBasis()参照。m_hasTargetOrientationBasis=falseの間(呼ばれる前)は
	// ComputeCarCamDesired()が元のヨーのみ/ワールドUp基準の計算にフォールバックする。
	Vector3 m_targetForward = Vector3(0.0f, 0.0f, 1.0f);
	Vector3 m_targetRight = Vector3(1.0f, 0.0f, 0.0f);
	Vector3 m_targetUp = Vector3(0.0f, 1.0f, 0.0f);
	bool m_hasTargetOrientationBasis = false;

	// NOTE(追加・壁走行中のカメラ揺れ対策): 車から毎フレーム渡される姿勢基準(生の値)。
	// 壁/カーブ走行中は接地判定やオートレベルの細かな揺らぎ、CanDrive()の一瞬の
	// ON/OFFによる基準の凍結・再開でこの値が細かく跳ね、そのままカメラの位置・注視点に
	// 反映されて画面が揺れていた。Update()でm_targetForward/m_targetUpへ時間平滑化して
	// (kBasisSmoothingRate、1/s)から使う。
	Vector3 m_rawTargetForward = Vector3(0.0f, 0.0f, 1.0f);
	Vector3 m_rawTargetUp = Vector3(0.0f, 1.0f, 0.0f);
	// 姿勢基準の指数平滑化の速さ(1/s)。
	static constexpr float kBasisSmoothingRate = 10.0f;

	// ドリフト中のCarCam(SetTargetDrift参照)。m_driftAmountは車のパワースライド量(0〜1)。
	float m_driftAmount = 0.0f;
	float m_driftViewRateBoost = 30.0f;	// 視線の平滑化レートに、量1で足す値(1/s)
	float m_driftBasisRateBoost = 6.0f;	// 姿勢基準の平滑化レートに、量1で足す値(1/s)。実機で調整して決めた値(ViewRateBoost 30と合わせて)
	float m_turnRateBoost = 0.0f;		// 床の上でヨー角速度が大きいとき(重み1)、視線と姿勢基準の両方のレートに足す値(1/s)
	// ヨー角速度は、ハンドルを戻すと1フレームで切り替わるので、kDriftYawRateFilterRate(1/s)で平滑化した絶対値を重みに使う。
	float m_driftYawRateRaw = 0.0f;
	float m_driftYawRateFiltered = 0.0f;
	static constexpr float kDriftYawRateFilterRate = 15.0f;
	static constexpr float kTurnYawRateStart = 1.0f;	// rad/s(約57°/s)。通常の旋回(13m/sで約2.0、ブースト中約1.7rad/s)が重みの途中になる範囲
	static constexpr float kTurnYawRateFull = 2.5f;		// rad/s(約143°/s)
	// NOTE(追加・実機確認「ゴールポストから離れるとき車がフレームアウトする」対応、続き):
	// 上のkBasisSmoothingRateによる指数平滑化は、生の目標(車の実際の姿勢)が滑らかに
	// 変化する通常の場面では十分穏やかだが、車が着地の瞬間に激しく自己修正で回転する場面
	// (例: ゴールネットの曲面区間から落下し、傾いた姿勢のまま着地して一瞬で秒速数ラジアンの
	// 角速度が生じる——Car側のセルフライト/接地補正のロジック自体は正常に機能している)では、
	// 平滑化の割合(1フレームあたり残り角度の約15%)を大きな絶対角度に対して適用しても、
	// まだ視覚的に酔うほど速いカメラの振り回しになってしまう。Update()の姿勢平滑化が、
	// この値(ラジアン/秒)を超える速さでは回転しないよう、1フレームあたりの回転角度に
	// 上限をかける(kBasisSmoothingRateによる「残りの何%を詰めるか」の計算はそのままに、
	// その結果を最後にこの上限でクランプするだけ——通常時の穏やかな動きには一切影響しない)。
	static constexpr float kMaxBasisRotationSpeed = 6.0f;	// ラジアン/秒(約344度/秒)

	// NOTE(追加・実機確認「着地/横フリップ着地でカメラの向きが一瞬で切り替わる」対応):
	// 最終的な視線の向き(smoothedLookat - smoothedPosition)を平滑化した状態。上の
	// m_targetForward/Upの平滑化はComputeCarCamDesiredへの「入力」を滑らかにするだけで、
	// ComputeCarCamDesired内部の仰角クランプ等の分岐切り替わりで生じる視線方向の飛びは
	// 抑えられない。そのため、Update()の最後でこの飛びを直接吸収する、もう一段の
	// 回転補間+最大回転速度クランプをここに用意する(CameraChase.cpp Update()参照)。
	Vector3 m_viewDirection = Vector3(0.0f, 0.0f, 1.0f);
	float m_viewDistance = 10.0f;
	static constexpr float kViewDirectionSmoothingRate = 8.0f;	// 1/秒
	// 着地・横フリップ着地での視線の飛びを抑えるために入れた上限を、壁→天井のカーブで視線が遅れて車が画面外へ出ないよう12まで上げたもの。
	static constexpr float kMaxViewRotationSpeed = 12.0f;		// ラジアン/秒

	// ボールカムの水平の向き: 車→ボールの水平方向(Update()が更新)。車がボールの真上/真下にいて
	// 水平の向きが定まらない間は直前の向きを保つ(UpdateBallCamHeading参照)。
	Vector3 m_ballCamHeading = Vector3(0.0f, 0.0f, 1.0f);
	// この水平距離(m)以下では向きの更新を止め、kBallCamHeadingFullDistanceまでは連続的に重みを増やす。
	static constexpr float kBallCamHeadingMinDistance = 0.3f;
	static constexpr float kBallCamHeadingFullDistance = 1.0f;
	// ボールカムの視線の仰角の上限(度)。真上を向いても向きが破綻しない範囲。
	static constexpr float kBallCamMaxPitchDegrees = 89.0f;

	// カーカムはロールしない(壁・天井でも画面の上はワールドの上)。視線を「水平方向の向き(heading)」と
	// 「仰角」に分けて持ち、up = -heading*sin(仰角) + Y*cos(仰角)とする(真上でも定義できる)。
	// 視線がほぼ真上のとき(壁→天井のカーブ)は水平方向が定まらないので、headingは直前の向きを保ち、
	// 視線の水平成分が増えたら目標へ最大回転速度kCarCamMaxHeadingRate(rad/s)で回る(真上をまたぐと向きが約180度変わる)。
	// Update()のApplyNoRollView()参照。
	static constexpr float kCarCamMaxHeadingRate = 12.0f;

	// --- ボールカム(確定した「型6」。値の決め方は docs/experiments/camera/ballcam_investigation.md) ---
	// カメラは車を中心に、ボールの反対側(水平の向きheadingの逆)へ水平にDistance、上へHeightの腕で置く。腕の水平の向きと仰角は、
	// ボールへの向きから別々に(2次追従で)なめらかに動かす(UpdateBallOrbitAngles)。
	// 向きがボールの真上を越えて反転するとき、仰角を変えずに水平の向きだけ回すので、カメラが地面へ潜ったり真上を向いたりしない。
	Vector3 m_ballOrbitDir = Vector3(0.0f, 0.0f, 1.0f);	// 平滑化した車→ボールの向き(単位ベクトル。水平の向きと仰角から作る)
	bool m_ballOrbitValid = false;
	Vector3 m_ballOrbitHeading = Vector3(0.0f, 0.0f, 1.0f);	// 平滑化した水平の向き
	bool m_ballOrbitHeadingValid = false;
	float m_ballOrbitElev = 0.0f;							// 平滑化した軌道の仰角(rad)
	float m_ballOrbitHeadingVel = 0.0f;						// 水平の向きの角速度(rad/s)
	float m_ballOrbitElevVel = 0.0f;						// 仰角の角速度(rad/s)
	// ボールカム型6の調整項目(ImGui「ボールカム(型6)」。保存する。docs/experiments/camera/ballcam_investigation.md 第5版)。
	//  m_ballHoldMinHeight: 水平の向きの保持(ドリブル域)を効かせる、車の中心からボールの中心までの相対高さ(m)。保持の重みに smoothstep(下限-0.2, 下限, 相対高さ) を掛けるので、下限-0.2m未満(地上のボール)では保持せずボールを追い、下限以上(屋根の上)で全開。
	//    屋根の上のボールは約1.1〜1.26m、地上のボール(中心0.93m、車の中心0.29m)は約0.64m。0なら従来(高さの下限なし)。
	//  m_ballHeadingDeadZoneDeg: 水平の向きの不感帯(度)。目標の向きとの差がこの角以内なら向きを動かさず、超えた分だけ追う。0=オフ(既定)。本家に不感帯があるかは未確認(第5版の計測)。
	//  m_ballHeadingGain: 水平の向きの追従の強さ(1/s。従来の定数kHeadingGain)。
	float m_ballHoldMinHeight = 0.9f;
	float m_ballHeadingDeadZoneDeg = 0.0f;
	float m_ballHeadingGain = 12.0f;
	// リアルタイム追従(第8版。ComputeBallCamDesiredの中。docs/experiments/camera/ballcam_investigation.md 8章)。
	//  m_ballViewLag: 視線(向き・仰角)の遅れの量。0=視線が毎フレームのボール(カメラ→ボール)に合う(リアルタイム)、1=従来(平滑化した軌道の向き。既定=実機で本家に近かったほう)。間は連続。位置はどちらもなめらかな軌道のまま。Tune::の保存項目。
	//  m_ballViewCap: 視線の角速度・角加速度の上限をかけるか(既定true。検証用に切れる=RPC SET_BALLCAM_PARAMS cap=0。保存しない)。
	float m_ballViewLag = 1.0f;
	bool m_ballViewCap = true;
	float m_ballViewMaxRate = 12.0f;						// 視線の角速度の上限(rad/s。capのとき。保存しない)
	float m_ballViewMaxAccel = 400.0f;					// 視線の角加速度の上限(rad/s^2。capのとき。保存しない)
	float m_ballFrameDelta = 1.0f / 60.0f;			// 今フレームのdeltaSeconds(Update()が設定。ComputeBallCamDesiredが使う)
	float m_ballOrbitElevInstant = 0.0f;			// 平滑化していない目標の仰角(UpdateBallOrbitAnglesが毎フレーム求める)
	bool m_ballViewValid = false;
	float m_ballViewAngle = 0.0f, m_ballViewAngleVel = 0.0f;	// 実際の視線の水平の向き(rad)と角速度(rad/s)
	float m_ballViewElev = 0.0f, m_ballViewElevVel = 0.0f;	// 実際の視線の基準の仰角(rad)と角速度(rad/s)
	// 壁・天井でカメラを壁面の外へ出してよい距離[m](Tune::の保存項目。0なら出さない=回り込み止め・縮めで内側に保つ。本家は壁の縁で壁の外へ出る。
	// 2.5は実機で選んだ値(2026-10-31)。0より大きいと回り込み止め・縮めは使わない。床より下へは出さない。外から見えるようにガラスは片面描画(Arena::GlassOneSided)にしてある)。
	float m_ballCamOutsideMargin = 2.5f;
	Vector3 m_ballOrbitCarPos{};							// Stiffnessで遅らせた車の位置(カメラの腕の起点)
	bool m_ballOrbitCarValid = false;
	// 回り込み止め: 壁・天井の上では、ボールの反対側へ腕を向けるとカメラがアリーナの外へ出る。そのとき、腕を車の周りに回して
	// 内側へ入れる(その角。符号つき、rad)。カメラの位置と視線が同じ角だけ回るので、車は画面の横中央に残る(ボールは画面の外になる)。
	float m_insideSwing = 0.0f;
	float m_insideSwingVel = 0.0f;
	// 下のボール・空中の腕(2026-12-02、実機で採用。docs/handoff/04_カメラ.md の10章)。
	// 下のボール: 車の中心からの相対高さが下の不感帯(CameraChase.cpp の kDownDeadband=0m)より下なら、仰角の目標を下向きにする(上の不感帯 kDropDeadband=1.8m と対称)。
	//   下向きの腕は球面(長さ sqrt(Distance²+Height²) で一定。仰角 -2〜-10 度でなめらかに切り替え)、視線の寄せ方は仰角の絶対値で上向きと対称にする。
	// 空中の腕: 車が走行不可(m_isAirborne)の間だけ、上向きの腕の水平の後ろの距離を Distance のまま保つのをやめて球面にする(長さ一定)。
	//   走行可・不可の切り替わりでは kAirArmBlendSeconds かけて直線に進め、smoothstep で混ぜる(m_ballAirArmLin)。
	float m_ballAirArmLin = 0.0f;	// 空中の腕の混ぜ具合(0〜1、smoothstep の前)
	static constexpr float kAirArmBlendSeconds = 0.3f;
	float BallAirArmBlend() const;	// 空中の腕の混ぜ具合(smoothstep の後、0〜1)
	void UpdateBallOrbit(float deltaSeconds);
	void UpdateBallOrbitAngles(float deltaSeconds, const Vector3& toBall);
	void UpdateInsideSwing(float deltaSeconds);
	// 水平の向きheadingと(頭打ちした)仰角から、車の位置に対するカメラの腕(カメラ-車)を求める(地面クランプ込み)。
	Vector3 BallOrbitArm(const Vector3& heading, float elevationClamped) const;
	// カメラ位置がアリーナの内側(ClampToArenaBoundsで動かない位置)か。
	bool IsCameraInsideArena(const Vector3& position) const;
	// 腕armの先が内側の範囲の外へ出ている距離に応じて、腕を車からの割合sへ連続的に縮め(kInsideRaiseで上げ)た位置を返す。
	Vector3 PullCameraInside(const Vector3& carPos, const Vector3& arm) const;

	// 空中の基準の戻し方: 離れた瞬間の面の基準を保ち、時定数kAirReturnTauで地上の基準へ戻す(本家の速さ。天井から離れて約0.37秒、
	// 壁からのジャンプで約0.43秒)。地上の基準へは、車の前方向の軸まわりに回る(フレーム全体の球面補間)ので、カメラは車の後ろに残る。
	static constexpr float kAirReturnTau = 0.06f;
	bool m_airReturnActive = false;
	bool m_airPrevAirborne = false;
	Quaternion m_airQs, m_airQw;	// 離れた時の面の基準と、そこから求めた地上の基準(フレーム全体)
	float m_airT = 0.0f;			// 戻し始めてからの時間
	// 空中の基準の戻し処理。戻し中ならtrueを返し、m_targetForward/Upをこのフレームの分だけ更新済みにする。
	bool UpdateAirReturnBasis(float deltaSeconds);
	Vector3 m_carCamHeading = Vector3(0.0f, 0.0f, 1.0f);
	bool m_carCamHeadingValid = false;
	// 視線の水平成分がこれ以下ならheadingを更新しない/これ以上なら重み1(間は連続的に増やす)。
	static constexpr float kNoRollHeadingMinHorizontal = 0.05f;
	static constexpr float kNoRollHeadingFullHorizontal = 0.17f;
	// 仰角の上限(度)。
	static constexpr float kNoRollMaxElevationDegrees = 89.0f;
	// 視線方向dirをロール0の向きへ直して(heading更新を含む)outDirとoutUpを返す。
	void ApplyNoRollView(const Vector3& dir, float deltaSeconds, Vector3& outDir, Vector3& outUp);

	float m_swivel = 4.0f;
	float m_transitionSecondsAt1 = 0.48f;

	// SetTargetAirborne()参照。
	bool m_isAirborne = false;
	// カメラの上方向(平滑化済み)。Camera::m_upへ毎フレーム反映する。
	Vector3 m_camUp = Vector3(0.0f, 1.0f, 0.0f);

	Vector3 m_ballPosition{};
	bool m_hasBall = false;

	Mode m_mode = Mode::CarCam;

	// 本家RLの設定値(distance=300uu, height=90uu, angle=-5, stiffness=0.40, transition=1.20)を
	// /100スケールへ変換。距離は当たり判定の中心から水平方向、高さはその点から上方向(ComputeCarCamDesired参照)。
	float m_distance = 3.0f;
	float m_height = 0.9f;
	float m_pitchAngleDegrees = -5.0f;
	float m_stiffness = 0.40f;
	float m_transitionSpeed = 1.20f;

	// モード切り替え時のブレンド状態。m_modeBlendT >= 1.0fでブレンド完了(通常状態)。
	float m_modeBlendT = 1.0f;
	Vector3 m_blendFromPosition{};
	Vector3 m_blendFromLookat{};

	// 車を中心に回す切り替え(ToggleMode 参照)。m_swActive の間は、上の直線補間(m_modeBlendT)は使わない。
	static constexpr float kSwitchSeconds = 0.29f;		// 長さ(秒)。保存しない定数。本家のフリープレイの録画のコマの計測(約0.27〜0.30秒)から決め、実機で確認(2026-12-01)
	static constexpr float kSwitchEasePower = 3.0f;		// イーズアウトの乗数(1−(1−u)^p)。最初のフレームが一番大きく回り、だんだん遅くなる
	// 水平に回す形(方位・水平の向き)と3次元で回す形(車の中心のまわりの最短の回転)の使い分け(ApplySwitchBlend)。始点・終点の小さい方で決め、間はなめらかに混ぜる。
	//   相対位置の水平の割合(水平の距離÷距離): 床のカメラは約0.96、壁を登る車のカーカム(カメラが車の真下)は約0.27〜0.5。
	static constexpr float kSwitchCylMinHorizFrac = 0.5f;	// これ以下は3次元で回すだけ
	static constexpr float kSwitchCylFullHorizFrac = 0.85f;	// これ以上は水平に回すだけ(視線の条件も満たすとき)
	//   視線の水平成分(cos(仰角)): 0.6は仰角約53度、0.3は約73度。ほぼ真上・真下を向くと水平の向きが定まらない。
	static constexpr float kSwitchCylMinViewHoriz = 0.3f;
	static constexpr float kSwitchCylFullViewHoriz = 0.6f;
	bool m_swActive = false;
	// ディレクター(タイトルの背景)の上書きとカット(Cut / SetPoseOverride)。ふだんは m_poseOverride も m_poseApplied も偽のまま。
	bool m_poseOverride = false;		// 上書きを使うか(Update の最後に掛ける)
	bool m_poseApplied = false;			// 今、基底の位置・注視点・上方向・視野角が上書きの値になっているか
	Vector3 m_poseOvPosition{}, m_poseOvLookAt{}, m_poseOvUp{ 0.0f, 1.0f, 0.0f };
	float m_poseOvFov = 90.0f;
	Vector3 m_chaseSavedPosition{}, m_chaseSavedLookAt{}, m_chaseSavedUp{ 0.0f, 1.0f, 0.0f };
	float m_chaseSavedFov = 90.0f;
	int m_cuts = 0;
	void ApplyPoseOverrideNow();		// 今の(追う)値を保存して、上書きの値にする
	void RestoreChasePose();			// 保存した追う値へ戻す
	bool m_swSnapCarCam = false;		// カーカムへ切り替えた直後: 最初の Update で平滑化の状態(位置・視線・カーカムの水平の向き)を目標にそろえる
	float m_swElapsed = 0.0f;
	Vector3 m_swFromOffset{};			// 切り替えた瞬間のカメラ位置 − 車の中心
	Vector3 m_swFromViewDir = Vector3(0.0f, 0.0f, 1.0f);
	float m_swFromViewDist = 10.0f;
	Vector3 m_swFromUp = Vector3(0.0f, 1.0f, 0.0f);	// 切り替えた瞬間のカメラの上方向
	float m_swExtraOutside = 0.0f;		// 壁・天井の外へ出てよい距離(どちらかがボールカムなら m_ballCamOutsideMargin。押し戻しは ClampToArenaBounds)
	Vector3 m_swSpringPosition{};		// 切り替えの間のカーカムの位置の平滑化(Stiffness)の状態。ブレンドした位置を平滑化へ戻さないため
	bool m_swHavePrev = false;			// 方位・視線の水平の向きの回る量を、前のフレームから連続に選ぶ(目標が ±180度をまたいでも跳ばない)
	float m_swPrevBearingDiff = 0.0f;
	float m_swPrevViewYawDiff = 0.0f;
	float m_swLastU = 0.0f;
	float m_swLastArcW = 1.0f;
	float m_swLastViewArcW = 1.0f;

	// SetArenaBounds()参照。未設定(m_hasArenaBounds=false)ならClampToArenaBounds()は何もしない。
	bool m_hasArenaBounds = false;
	float m_arenaHalfWidth = 0.0f;
	float m_arenaCeilingHeight = 0.0f;
	float m_arenaHalfDepth = 0.0f;
	float m_arenaMargin = 0.3f;

	// SetGoalBounds()参照。
	bool m_hasGoalBounds = false;
	float m_goalHalfWidth = 0.0f;
	float m_goalHeight = 0.0f;
	float m_goalDepth = 0.0f;

	// ApplyManualLook()参照。基準Angle/向きに加算される手動オフセット。
	float m_manualYawOffset = 0.0f;
	float m_manualPitchOffsetDegrees = 0.0f;
	// 見回しの軸(上の「見回しの軸」参照)。
	static constexpr float kLookAxisBlendStartDeg = 45.0f;	// 視線の仰角の絶対値がこれ以下なら、横の見回しはワールドの上方向まわり
	static constexpr float kLookAxisBlendEndDeg = 75.0f;	// これ以上なら、ロールなしのカメラの画面の上方向まわり(間は smoothstep)
	static constexpr float kLookMaxElevationDeg = 89.0f;	// 縦の見回しの後の視線の仰角の上限(真上・真下を越えて向きが反転しないように)
	mutable float m_lookDbgAxisWeight = 0.0f;
	mutable float m_lookDbgExtraPush = 0.0f;
	mutable float m_lookDbgReaimDeg = 0.0f;
	// 手動ピッチオフセットの可動範囲(度)。真上/真下を向いてLookAtが破綻しないよう制限する。
	float m_manualPitchLimitDegrees = 60.0f;

	// NOTE(追加):
	// 上記の手動見回しオフセットの自動再センタリング速度(Update()が毎フレーム
	// これを適用する。m_stiffnessと同じ、フレームレートに依存しない「60fps基準で
	// 残り差分のうちこの割合を毎フレーム詰める」というスタイル)。アイドル時間に
	// よるゲートはせず常時有効: マウス/スティックを操作し続けている間は、新しい
	// 入力がこの引き戻しを常に上回り続ける(毎フレーム*現在の*オフセットの一部
	// しか取り除かないため、継続的な新規入力を追い越すことはできない)。入力が
	// 止まると、数秒かけて滑らかに中央へ戻っていく。
	float m_manualLookRecenterRate = 0.05f;
};
