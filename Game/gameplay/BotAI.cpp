#include "BotAI.h"
#include "../system/imgui/imgui.h"
#include "../system/TuningStore.h"
#include "../AppConfig.h"
#include <algorithm>
#include <cmath>

// NOTE(追加): 反応遅延。m_ballHistoryに毎フレームの実際の位置を積んでおき、
// 「今」からm_reactionDelaySeconds秒だけ過去の位置を、直近2サンプル間の線形補間で
// 求める。十分な履歴がまだ無い(試合開始直後など)場合は、持っている中で最も
// 古いサンプルをそのまま返す。
Vector3 BotAI::GetDelayedBallPosition(const Vector3& trueBallPosition)
{
	m_ballHistory.push_back({ m_elapsedTime, trueBallPosition });

	const float targetTime = m_elapsedTime - m_reactionDelaySeconds;

	// targetTimeより十分古く、もう補間に使わないサンプルは間引く。
	while (m_ballHistory.size() > 1 && m_ballHistory[1].time <= targetTime) {
		m_ballHistory.pop_front();
	}

	if (m_ballHistory.size() < 2 || targetTime <= m_ballHistory.front().time) {
		return m_ballHistory.front().position;
	}

	const BallSample& a = m_ballHistory[0];
	const BallSample& b = m_ballHistory[1];
	const float span = b.time - a.time;
	const float t = (span > 0.0001f) ? std::clamp((targetTime - a.time) / span, 0.0f, 1.0f) : 0.0f;
	return Vector3::Lerp(a.position, b.position, t);
}

// NOTE(追加): 実際のロケットリーグの難易度プリセットに寄せた3段階(BotAI.hの
// クラスコメント参照)。数値そのものはRL公式資料に基づくものではなく、体感で
// 決めた目安値。Customは「現在の値を維持する」ため何もしない。
void BotAI::ApplyPreset(Difficulty difficulty)
{
	switch (difficulty) {
	case Difficulty::Rookie:
		m_reactionDelaySeconds = 0.5f;
		m_decisionIntervalSeconds = 0.4f;
		m_aimErrorRadius = 2.5f;
		m_executionNoise = 0.35f;
		break;
	case Difficulty::Pro:
		m_reactionDelaySeconds = 0.2f;
		m_decisionIntervalSeconds = 0.15f;
		m_aimErrorRadius = 1.0f;
		m_executionNoise = 0.1f;
		break;
	case Difficulty::AllStar:
		m_reactionDelaySeconds = 0.05f;
		m_decisionIntervalSeconds = 0.05f;
		m_aimErrorRadius = 0.2f;
		m_executionNoise = 0.02f;
		break;
	case Difficulty::Custom:
	default:
		break;
	}
	m_difficulty = difficulty;
}

// ---- 新しいボット/今のボットの切り替え(保存しない。プロセス全体で1つ) ----
namespace {
	int s_brainOverride = -1;	// -1=上書きなし、0=今のボット、1=新しいボット(RPC SET_BOT_BRAIN / Debug の Bot AI のウインドウ)
	BotAI::TestMode s_testMode = BotAI::TestMode::StateMachine;
	Vector3 s_testPoint{ 0.0f, 0.0f, 0.0f };
	float s_testArriveSpeed = 0.0f;
	bool s_testPowerslide = false;
}

BotAI::Brain BotAI::StartupBrain()
{
	const int b = GetAppConfig().bot;
	if (b == 0) return Brain::Classic;
	if (b == 1) return Brain::StateMachine;
	return kDefaultBrain;
}

BotAI::Brain BotAI::ActiveBrain()
{
	if (s_brainOverride == 0) return Brain::Classic;
	if (s_brainOverride == 1) return Brain::StateMachine;
	return StartupBrain();
}

void BotAI::SetBrainOverride(int brain) { s_brainOverride = (brain < 0) ? -1 : (brain == 0 ? 0 : 1); }
int BotAI::GetBrainOverride() { return s_brainOverride; }

void BotAI::SetTestMode(TestMode mode, const Vector3& point, float arriveSpeed)
{
	s_testMode = mode;
	s_testPoint = point;
	s_testArriveSpeed = std::max(0.0f, arriveSpeed);
}
BotAI::TestMode BotAI::GetTestMode() { return s_testMode; }
void BotAI::SetTestPowerslide(bool on) { s_testPowerslide = on; }
bool BotAI::GetTestPowerslide() { return s_testPowerslide; }
namespace { int s_testKickoffMode = 0; float s_testKickoffSpeed = -1.0f; }
void BotAI::SetTestKickoff(int mode, float flipSpeed) { s_testKickoffMode = mode; s_testKickoffSpeed = flipSpeed; }
int BotAI::GetTestKickoffMode() { return s_testKickoffMode; }
float BotAI::GetTestKickoffSpeed() { return s_testKickoffSpeed; }
Vector3 BotAI::GetTestPoint() { return s_testPoint; }
float BotAI::GetTestArriveSpeed() { return s_testArriveSpeed; }

CarInput BotAI::Update(const Car& botCar, const Vector3& trueBallPosition, const Vector3& ownGoalPosition, float deltaSeconds)
{
	const Brain brain = ActiveBrain();
	if (brain != m_lastBrain) {
		// 頭脳を切り替えた: 前の頭脳の途中の状態(下がっている途中・後退の判断)を持ち越さない。判断の地点は取り直す。
		m_lastBrain = brain;
		m_driveMemory.Reset();
		m_stallTimer = 0.0f;
		m_reverseRemaining = 0.0f;
		m_hasAimPoint = false;
		ResetStateMachineState();	// 2026-12-11: キックオフで戻すものと同じものを全部戻す(以前は一部だけ)
	}
	m_smStats.seconds += deltaSeconds;
	if (brain == Brain::StateMachine) {
		return UpdateStateMachine(botCar, trueBallPosition, ownGoalPosition, deltaSeconds);
	}
	CarInput in = UpdateClassic(botCar, trueBallPosition, ownGoalPosition, deltaSeconds);
	// 計測用(動きには影響しない): 今のボットがボールへ向かう判断をしていた時間
	if (m_classicAttack) m_smStats.classicAttackSeconds += deltaSeconds; else m_smStats.classicDefendSeconds += deltaSeconds;
	return in;
}

void BotAI::ResetStateMachineState()
{
	m_state = StateId::None;	// 前の状態の Exit は呼ばない(頭脳の切り替えと同じ。Exit が戻すものはここで全部戻す)
	m_stateSeconds = 0.0f;
	m_reason = Reason::None;
	m_reasonValue = 0.0f;
	m_reasonAge = 0.0f;
	m_notDrivingSeconds = 0.0f;
	m_defendPoint = Vector3{};
	m_defendSmoothValid = false;
	m_loiterCenter = Vector3{};
	m_loitering = false;
	m_loiterSide = 0;
	m_padTarget = -1;
	m_padBoostAtEnter = 0.0f;
	m_padCheckCooldown = 0.0f;
	m_jumpPressed = false;
	m_jumpFrames = 0;
	m_jumpSincePress = 0.0f;
	m_jumpCooldown = 0.0f;
	// 計測の途中の記録は、数えずに捨てる(セーブは「入った回数」にだけ残る。失点は ArenaScene がキックオフより前に NoteGoalAgainst で数える)
	m_inChallenge = false;
	m_challengeTouched = false;
	m_jumpTouchWindow = 0.0f;
	m_jumpTouched = false;
	m_saveOpen = false;
	m_saveWindow = 0.0f;
	m_driveDebug = BotDrive::DriveDebug{};
	m_aimView = AimView{};
	m_flipFrames = 0;
	m_flipSince = 0.0f;
	m_flipAimMode = 0;
	m_flipTouchWindow = 0.0f;
	m_flipTouched = false;
	m_hitSpeedPending = 0;
	m_wallView = WallView{};
	m_wallCooldown = 0.0f;
	m_wallRecent = 0.0f;
	m_kickoffFlipFrames = 0;
	m_kickoffFlipDone = false;
	m_rotateReached = false;
	m_rotateTarget = Vector3{};
	m_rotatePad = -1;
	m_lastDriveTarget = Vector3{};
}

void BotAI::ResetForKickoff()
{
	ResetStateMachineState();
	// 今のボットと共用の値は、新しいボットが動いているときだけ戻す(今のボットの動きは変えない)。
	// 頭脳が次の Update で切り替わる場合も、そこで同じものを戻す。乱数(m_rng)は種をまき直さない。
	if (ActiveBrain() == Brain::StateMachine) {
		m_driveMemory.Reset();
		m_hasAimPoint = false;
		m_decisionTimer = 0.0f;
		m_lastAimPoint = Vector3{};
	}
}

// 新しいボット(段階A): 操作の段(BotDrive::Drive)だけを使う仮の動き。段階Bでステートマシンに置き換える。
// 反応の遅れ・判断の間隔・予測誤差・実行精度・詰まりの回復は、今のボットと同じ仕組みを使う。
CarInput BotAI::UpdateStateMachine(const Car& botCar, const Vector3& trueBallPosition, const Vector3& ownGoalPosition, float deltaSeconds)
{
	if (s_testMode == TestMode::StateMachine && m_world && m_team) {
		m_elapsedTime += deltaSeconds;
		GetDelayedBallPosition(trueBallPosition);	// 記録だけ続ける(段階Aの仮の動きへ切り替えたときに使う)
		return UpdateBrainStateMachine(botCar, ownGoalPosition, deltaSeconds);
	}
	m_elapsedTime += deltaSeconds;
	const Vector3 perceivedBallPosition = GetDelayedBallPosition(trueBallPosition);

	BotDrive::DriveRequest req;
	if (s_testMode == TestMode::Point) {
		req.target = s_testPoint;
		if (s_testPoint.y > 1.0f) {	// stage wall: a point on a wall (SET_BOT_TEST y=): the same drive target as the wall state
			BotDrive::ArenaShape shape;
			if (m_world && m_world->arena.prepared) shape = m_world->arena; else shape.Prepare();
			req.target = BotDrive::WallDriveTarget(botCar, shape, s_testPoint);
		}
		req.arriveSpeed = s_testArriveSpeed;
		if (s_testPowerslide && m_sm.powerslideStartDeg < 180.0f) {	// E3: SET_BOT_TEST ps=1 (verification only)
			req.allowPowerslide = true;
			req.psStartAngle = m_sm.powerslideStartDeg * 0.0174532925f;
			req.psStopAngle = m_sm.powerslideStopDeg * 0.0174532925f;
			req.psMinSpeed = m_sm.powerslideMinSpeed;
			req.psMinHold = m_sm.powerslideHoldSeconds;
			req.dt = deltaSeconds;
		}
	} else {
		m_decisionTimer -= deltaSeconds;
		if (!m_hasAimPoint || m_decisionTimer <= 0.0f) {
			m_decisionTimer = std::max(0.0f, m_decisionIntervalSeconds);
			const Vector3 aimError(
				static_cast<float>(m_rng.uniformReal(-1.0, 1.0)) * m_aimErrorRadius,
				0.0f,
				static_cast<float>(m_rng.uniformReal(-1.0, 1.0)) * m_aimErrorRadius);
			m_lastAimPoint = perceivedBallPosition + aimError;
			m_hasAimPoint = true;
		}
		req.target = m_lastAimPoint;
		req.arriveSpeed = 23.0f;	// ボールへは速さを落とさずに向かう
	}
	req.allowBoost = true;
	req.boostReserve = 0.0f;	// 段階Aでは残量の下限なし(段階Bでブースト取りと一緒に決める)
	m_lastDriveTarget = req.target;

	const float steeringNoise = static_cast<float>(m_rng.uniformReal(-1.0, 1.0)) * m_executionNoise;
	CarInput input = BotDrive::Drive(botCar, req, m_driveMemory, steeringNoise, &m_driveDebug);
	ApplyStallRecovery(botCar, botCar.GetPosition(), deltaSeconds, input);
	return input;
}

CarInput BotAI::UpdateClassic(const Car& botCar, const Vector3& trueBallPosition, const Vector3& ownGoalPosition, float deltaSeconds)
{
	m_elapsedTime += deltaSeconds;

	const Vector3 perceivedBallPosition = GetDelayedBallPosition(trueBallPosition);

	// NOTE(追加): 判断間隔。毎フレーム完璧に照準し直すのではなく、この間隔でしか
	// 「狙う地点」を更新しない。次の判断タイミングまではm_lastAimPointをそのまま
	// 使い続けるため、更新の合間はブレずに直進し続ける(これ自体も「反応が粗い」
	// という体感を生む)。
	m_decisionTimer -= deltaSeconds;
	if (!m_hasAimPoint || m_decisionTimer <= 0.0f) {
		m_decisionTimer = std::max(0.0f, m_decisionIntervalSeconds);

		// NOTE(追加): 守備的判断。自陣ゴールを基準にした「ゴール軸」(ownGoalPosition.zの
		// 符号)に沿って、自分とボールのどちらがよりゴールに近いかを比較する。ボールの
		// 方が自分よりゴールに近い(=自分がボールより前に出過ぎていて、ゴール前が
		// 空いている)場合は、ボールへ直接向かうのではなく、ボールと自陣ゴールを結ぶ
		// 線上のゴール前の地点(いわゆる「ゴールサイド」の位置取り)を目標にする。
		const Vector3 carPos = botCar.GetPosition();
		const float goalSign = (ownGoalPosition.z >= 0.0f) ? 1.0f : -1.0f;
		const bool isGoalSideOfBall = (carPos.z * goalSign) >= (perceivedBallPosition.z * goalSign);

		const Vector3 aimError(
			static_cast<float>(m_rng.uniformReal(-1.0, 1.0)) * m_aimErrorRadius,
			0.0f,
			static_cast<float>(m_rng.uniformReal(-1.0, 1.0)) * m_aimErrorRadius);

		// 計測用(動きには影響しない): 攻撃と守備の判断と、入れ替わった回数。
		if (m_classicDecided && isGoalSideOfBall != m_classicAttack) ++m_smStats.classicSwitches;
		m_classicAttack = isGoalSideOfBall;
		m_classicDecided = true;

		if (isGoalSideOfBall) {
			// 攻撃: これまで通りボール(+予測誤差)へ直接向かう。
			m_lastAimPoint = perceivedBallPosition + aimError;
		} else {
			// 守備: 自陣ゴールからボール方向へm_defensivePositionDistanceだけ進んだ
			// 地点を目標にする(ボールが既にゴールへそれより近ければ、ボールの手前で
			// 止まらずボールそのものを目標にする)。
			Vector3 goalToBall = perceivedBallPosition - ownGoalPosition;
			goalToBall.y = 0.0f;
			if (goalToBall.LengthSquared() < 0.0001f) {
				m_lastAimPoint = ownGoalPosition + aimError * 0.5f;
			} else {
				const float ballDistanceFromGoal = goalToBall.Length();
				goalToBall.Normalize();
				const float standoff = std::min(m_defensivePositionDistance, ballDistanceFromGoal);
				m_lastAimPoint = ownGoalPosition + goalToBall * standoff + aimError * 0.5f;
			}
		}
		m_hasAimPoint = true;
	}

	CarInput input{};

	const Vector3 carPos = botCar.GetPosition();
	Vector3 toTarget = m_lastAimPoint - carPos;
	toTarget.y = 0.0f;
	if (toTarget.LengthSquared() < 0.0001f) {
		return input;
	}
	const float distance = toTarget.Length();
	toTarget.Normalize();

	Vector3 forward = botCar.GetTrueForward();
	forward.y = 0.0f;
	if (forward.LengthSquared() < 0.0001f) {
		return input;
	}
	forward.Normalize();

	Vector3 right = botCar.GetTrueRight();
	right.y = 0.0f;
	if (right.LengthSquared() > 0.0001f) {
		right.Normalize();
	}

	const float forwardDot = forward.Dot(toTarget);
	const float rightDot = right.Dot(toTarget);

	// NOTE(追加): 実行精度。最終的なステアリング出力へ毎フレームランダムなノイズを
	// 加えることで、機械的に完璧な操作ではなく人間らしい手ブレを再現する。
	const float steeringNoise = static_cast<float>(m_rng.uniformReal(-1.0, 1.0)) * m_executionNoise;

	input.throttle = 1.0f;
	// NOTE(追加・後退中のステアの向き): 車は後退中、ステア入力と逆に回る(Car::UpdateSteerDirection)。ここのステアは「前進中の車が目標の方へ回る」前提の式なので、
	// そのままだと後退中に目標から遠ざかる向きへ回り(負帰還が正帰還になる)、後退が長引く。車が今ステアに掛けている向き(前進+1、後退-1)を掛けて、車側の反転を打ち消す。
	input.steering = std::clamp(rightDot * m_steerGain + steeringNoise, -1.0f, 1.0f) * botCar.GetSteerDirection();
	// NOTE(修正): 以前は`input.aerialPitch = input.throttle;`としており、常にフルの
	// 空中ピッチ(1.0)を出し続けていた。ArenaScene.cppがキーボード入力でこれと同じ
	// ミラーリングをしているのは「W/Sが地上スロットルと空中ピッチの両方を駆動する」
	// というキーボード操作特有のUX上の理由であり(CarInput::aerialPitchのコメント参照)、
	// ボットにその理由はない。Car::ApplyAirControl()は、接地していて他の入力も
	// 全く無い場合に限り角速度指令を止めて車を自然に転倒させる特別扱いを持つが、それは
	// aerialPitch==0.0fが条件になっている——ボットが常に1.0を出し続けていたせいで
	// この早期リターンが一度も成立せず、空中にいる間・ホイールが下を向いていない間、
	// 常にフルピッチの角速度指令を出し続けて自然な着地復帰と戦い続けてしまっていた
	// (ボット車が着地時にスピンし続ける不具合として発見された)。v1のBotAIはまだ
	// 意図的な空中操作を持たないため、単に既定値の0のままにしておく。


	if (distance > m_boostDistanceThreshold && forwardDot > m_boostAlignmentThreshold) {
		input.boost = true;
	}

	// 詰まりの回復(2026-11-18)。BotAIは後退もブレーキもせずスロットル全開で進むので、ボットどうしが正面から噛み合う・壁に押し付けて止まると抜け出せない。
	// 速度の大きさ(3D)が kStallSpeed 未満のままの時間を、走行できる(CanDrive)ときだけ数え、ボットごとにばらつく時間を超えたら、ばらつく時間だけスロットル-1で下がる。
	// ステアは通常の式のまま(上で GetSteerDirection() を掛けてある=後退中は車側の反転を打ち消し、下がりながら鼻先を目標へ向ける)。
	ApplyStallRecovery(botCar, carPos, deltaSeconds, input);
	return input;
}

// 詰まりの回復の本体(2026-12に UpdateClassic の末尾から切り出した。中身と順番は切り出す前と同じ)。
void BotAI::ApplyStallRecovery(const Car& botCar, const Vector3& carPos, float deltaSeconds, CarInput& input)
{
	if (m_reverseRemaining > 0.0f) {
		m_reverseRemaining -= deltaSeconds;
		input.throttle = -1.0f;
		input.boost = false;
	} else {
		// 動こうとしている(スロットルの大きさが0.5超)ときだけ数える。新しいボットは目標で止まって待つので、止まっているのを詰まりと見なさない。
		// 今のボットはここへ来るときスロットルが常に+1なので、条件は常に真(切り出す前と同じ動き)。
		const bool wantsToMove = std::fabs(input.throttle) > 0.5f;
		if (wantsToMove && botCar.CanDrive() && botCar.GetVelocity().Length() < kStallSpeed) {
			m_stallTimer += deltaSeconds;
			m_smStats.stuckSeconds += deltaSeconds;	// 計測用(動きには影響しない)
		} else {
			m_stallTimer = 0.0f;
		}
		if (m_stallThreshold < 0.0f) {
			float reverse = 0.0f;
			DrawStallParams(m_stallThreshold, reverse);
			m_reverseDuration = reverse;
		}
		if (m_stallTimer >= m_stallThreshold) {
			m_reverseRemaining = m_reverseDuration;
			++m_recoveryCount;
			if (m_recoveryPositions.size() < 256) {
				m_recoveryPositions.push_back(carPos);
			}
			m_stallTimer = 0.0f;
			m_stallThreshold = -1.0f;	// 次の回の値は、次に使うときに決める
			input.throttle = -1.0f;
			input.boost = false;
		}
	}
}

void BotAI::DrawStallParams(float& detect, float& reverse)
{
	float u1 = 0.0f;
	float u2 = 0.0f;
	if (m_aimErrorRadius == 0.0f && m_executionNoise == 0.0f) {
		// ノイズを切っている(決定的な設定): スロット番号から決まる固定の値。黄金比の倍数の小数部で、スロットごとに値を散らす。
		const float s = static_cast<float>(m_slotIndex);
		u1 = std::fmod((s + 1.0f) * 0.6180339f, 1.0f);
		u2 = std::fmod((s + 1.0f) * 0.3819660f + 0.5f, 1.0f);
	} else {
		u1 = static_cast<float>(m_rng.uniformReal(0.0, 1.0));
		u2 = static_cast<float>(m_rng.uniformReal(0.0, 1.0));
	}
	detect = kStallDetectMin + (kStallDetectMax - kStallDetectMin) * u1;
	reverse = kReverseMin + (kReverseMax - kReverseMin) * u2;
}

void BotAI::DrawTuningUI()
{
	const char* difficultyNames[] = { "Rookie", "Pro", "All-Star", "Custom" };
	int difficultyIndex = static_cast<int>(m_difficulty);
	if (Tune::Combo("Difficulty", &difficultyIndex, difficultyNames, IM_ARRAYSIZE(difficultyNames))) {
		ApplyPreset(static_cast<Difficulty>(difficultyIndex));
	}

	// NOTE: いずれかのスライダーを手動で動かしたら、プリセット名は実態と合わなくなる
	// ため自動的にCustomへ切り替える。
	bool changed = false;
	changed |= Tune::SliderFloat("ReactionDelaySeconds", &m_reactionDelaySeconds, 0.0f, 1.0f);
	changed |= Tune::SliderFloat("DecisionIntervalSeconds", &m_decisionIntervalSeconds, 0.0f, 1.0f);
	changed |= Tune::SliderFloat("AimErrorRadius", &m_aimErrorRadius, 0.0f, 5.0f);
	changed |= Tune::SliderFloat("ExecutionNoise", &m_executionNoise, 0.0f, 1.0f);
	if (changed) {
		m_difficulty = Difficulty::Custom;
	}

	Tune::Separator();
	Tune::SliderFloat("SteerGain", &m_steerGain, 0.5f, 10.0f);
	Tune::SliderFloat("BoostDistanceThreshold", &m_boostDistanceThreshold, 0.0f, 30.0f);
	Tune::SliderFloat("BoostAlignmentThreshold", &m_boostAlignmentThreshold, 0.0f, 1.0f);
	Tune::SliderFloat("DefensivePositionDistance", &m_defensivePositionDistance, 0.0f, 20.0f);

	// 新しいボット(ステートマシン)の調整値。保存キーは「StateMachine/ラベル」(新しい項目。既存の項目のキーは変えない)。ラベルは変えないこと。
	if (Tune::TreeNode("StateMachine")) {
		Tune::SliderFloat("MinStateSeconds", &m_sm.minStateSeconds, 0.0f, 2.0f);
		Tune::SliderFloat("ChaseMarginSeconds", &m_sm.chaseMarginSeconds, 0.0f, 1.5f);
		Tune::SliderFloat("RetreatDistance", &m_sm.retreatDistance, 0.0f, 30.0f);
		Tune::SliderFloat("BoostPickupBelow", &m_sm.boostPickupBelow, 0.0f, 100.0f);
		Tune::SliderFloat("BoostDetourSeconds", &m_sm.boostDetourSeconds, 0.0f, 5.0f);
		Tune::SliderFloat("PredictSeconds", &m_sm.predictSeconds, 0.5f, 8.0f);
		Tune::SliderFloat("PredictStep", &m_sm.predictStep, 0.05f, 0.5f);
		Tune::SliderFloat("KickoffMaxSeconds", &m_sm.kickoffMaxSeconds, 0.5f, 6.0f);
		Tune::SliderFloat("DangerDistance", &m_sm.dangerDistance, 0.0f, 60.0f);
		Tune::SliderFloat("SupportDistance", &m_sm.supportDistance, 0.0f, 40.0f);
		Tune::SliderFloat("LoiterRadius", &m_sm.loiterRadius, 2.0f, 8.0f);
		Tune::SliderFloat("LoiterSpeed", &m_sm.loiterSpeed, 2.0f, 12.0f);
		Tune::SliderFloat("DefendFollowRate", &m_sm.defendFollowRate, 0.2f, 20.0f);
		Tune::SliderFloat("BigPadBonusSeconds", &m_sm.bigPadBonusSeconds, 0.0f, 3.0f);
		Tune::SliderFloat("PossessDistance", &m_sm.possessDistance, 1.0f, 10.0f);
		Tune::SliderFloat("PossessRelSpeed", &m_sm.possessRelSpeed, 0.5f, 15.0f);
		Tune::SliderFloat("PossessHoldSeconds", &m_sm.possessHoldSeconds, 0.0f, 2.0f);
		Tune::SliderFloat("ReadyDistance", &m_sm.readyDistance, 5.0f, 50.0f);
		Tune::SliderFloat("ShadowDistance", &m_sm.shadowDistance, 3.0f, 40.0f);
		Tune::SliderFloat("ShadowApproachSpeed", &m_sm.shadowApproachSpeed, 0.5f, 15.0f);
		Tune::SliderFloat("ReadyPadDetourSeconds", &m_sm.readyPadDetourSeconds, 0.0f, 3.0f);
		Tune::SliderFloat("JumpCooldownSeconds", &m_sm.jumpCooldownSeconds, 0.0f, 5.0f);
		// 段階D2: セーブ
		Tune::SliderFloat("SaveHorizonSeconds", &m_sm.saveHorizonSeconds, 0.5f, 4.0f);
		Tune::SliderFloat("SaveUncertainSeconds", &m_sm.saveUncertainSeconds, 0.0f, 4.0f);
		Tune::SliderFloat("SaveReleaseSeconds", &m_sm.saveReleaseSeconds, 0.0f, 2.0f);
		Tune::SliderFloat("SavePostMargin", &m_sm.savePostMargin, 0.0f, 5.0f);
		Tune::SliderFloat("SaveArriveMargin", &m_sm.saveArriveMargin, 0.0f, 1.0f);
		Tune::SliderFloat("SaveSideOffset", &m_sm.saveSideOffset, 0.5f, 6.0f);
		Tune::SliderFloat("SaveBlockDepth", &m_sm.saveBlockDepth, 0.0f, 3.0f);
		// E1 (2026-12-11): shot aim and clear
		Tune::SliderFloat("AimPostMargin", &m_sm.aimPostMargin, 0.0f, 4.0f);
		Tune::SliderFloat("AimClearDistance", &m_sm.aimClearDistance, 0.0f, 80.0f);
		Tune::SliderFloat("AimMinConeDeg", &m_sm.aimMinConeDeg, 0.0f, 30.0f);
		Tune::SliderFloat("AimLeadMax", &m_sm.aimLeadMax, 0.0f, 30.0f);
		Tune::SliderFloat("AimClearMinAway", &m_sm.aimClearMinAway, 0.0f, 0.9f);
		Tune::SliderFloat("AimSearchSeconds", &m_sm.aimSearchSeconds, 0.0f, 4.0f);
		Tune::SliderFloat("AimNearDistance", &m_sm.aimNearDistance, 0.0f, 15.0f);
		Tune::SliderFloat("AimShotPatience", &m_sm.aimShotPatience, 0.0f, 3.0f);
		Tune::SliderFloat("SaveDeflectOffset", &m_sm.saveDeflectOffset, 0.0f, 1.0f);
		// E2 (2026-12-11): flip shot
		Tune::SliderFloat("FlipMinSpeed", &m_sm.flipMinSpeed, 0.0f, 30.0f);
		Tune::SliderFloat("FlipMaxAngleDeg", &m_sm.flipMaxAngleDeg, 0.0f, 45.0f);
		Tune::SliderFloat("FlipOwnGoalDistance", &m_sm.flipOwnGoalDistance, 0.0f, 80.0f);
		Tune::SliderFloat("FlipOpponentMargin", &m_sm.flipOpponentMargin, 0.0f, 2.0f);
		Tune::SliderFloat("FlipMaxBallHeight", &m_sm.flipMaxBallHeight, 0.9f, 3.0f);
		// E3 (2026-12-11): power slide
		Tune::SliderFloat("PowerslideStartDeg", &m_sm.powerslideStartDeg, 30.0f, 180.0f);
		Tune::SliderFloat("PowerslideStopDeg", &m_sm.powerslideStopDeg, 0.0f, 90.0f);
		Tune::SliderFloat("PowerslideMinSpeed", &m_sm.powerslideMinSpeed, 0.0f, 23.0f);
		Tune::SliderFloat("PowerslideHoldSeconds", &m_sm.powerslideHoldSeconds, 0.0f, 1.0f);
		// stage wall (2026-12-11): hitting the ball on the wall
		Tune::SliderFloat("WallMaxHeight", &m_sm.wallMaxHeight, 0.0f, 16.0f);
		Tune::SliderFloat("WallMinSpeed", &m_sm.wallMinSpeed, 0.0f, 12.0f);
		Tune::SliderFloat("WallLeadMax", &m_sm.wallLeadMax, 0.0f, 15.0f);
		// stage F (2026-12-11): kickoff
		Tune::SliderFloat("KickoffFlipSpeed", &m_sm.kickoffFlipSpeed, 0.0f, 23.0f);
		Tune::SliderFloat("KickoffPadDetourSeconds", &m_sm.kickoffPadDetourSeconds, 0.0f, 3.0f);
		// stage G (2026-12-11): influence map
		Tune::SliderFloat("MapCellSize", &m_sm.mapCellSize, 3.0f, 8.0f);
		// stage G (2026-12-11): rotation (2v2 / 3v3)
		Tune::Checkbox("RotationEnabled", &m_sm.rotationEnabled);
		Tune::SliderFloat("RotationThirdPenalty", &m_sm.rotationThirdPenalty, 0.0f, 2.0f);
		Tune::SliderFloat("RotationBackPenalty", &m_sm.rotationBackPenalty, 0.0f, 3.0f);
		Tune::SliderFloat("RotationBackSeconds", &m_sm.rotationBackSeconds, 0.0f, 5.0f);
		Tune::SliderFloat("RotationTouchSeconds", &m_sm.rotationTouchSeconds, 0.0f, 5.0f);
		Tune::SliderFloat("SupportBallDistance", &m_sm.supportBallDistance, 5.0f, 40.0f);
		Tune::SliderFloat("ThirdGoalDistance", &m_sm.thirdGoalDistance, 2.0f, 30.0f);
		Tune::SliderFloat("SupportMarginWeight", &m_sm.supportMarginWeight, 0.0f, 3.0f);
		Tune::SliderFloat("SupportLaneWeight", &m_sm.supportLaneWeight, 0.0f, 3.0f);
		Tune::SliderFloat("SupportDangerWeight", &m_sm.supportDangerWeight, 0.0f, 5.0f);
		Tune::TreePop();
	}
}

void BotAI::CopyTuningFrom(const BotAI& other)
{
	m_difficulty = other.m_difficulty;
	m_reactionDelaySeconds = other.m_reactionDelaySeconds;
	m_decisionIntervalSeconds = other.m_decisionIntervalSeconds;
	m_aimErrorRadius = other.m_aimErrorRadius;
	m_executionNoise = other.m_executionNoise;
	m_steerGain = other.m_steerGain;
	m_boostDistanceThreshold = other.m_boostDistanceThreshold;
	m_boostAlignmentThreshold = other.m_boostAlignmentThreshold;
	m_defensivePositionDistance = other.m_defensivePositionDistance;
	m_sm = other.m_sm;
}

//==============================================================================
// 段階B: ステートマシン(新しいボットの判断の段)
//
//   構成は「知覚 → 予測 → 判断 → 操作」。知覚(反応の遅れ)と予測と「誰が追うか」はチームごとの係(BotTeamCoordinator)が
//   毎フレーム1回まとめて出し、各ボットはここで状態を決めて、操作の段(BotDrive::Drive)で入力にする。
//   切り替えは2段: ①ProposeState が次の状態の候補と理由を出す → ②最低継続時間を満たしたときだけ ChangeState する
//   (立て直しの出入り・キックオフの始まりと終わりは例外ですぐ切り替える)。追う役のヒステリシスは係が持つ。
//==============================================================================

// 状態が使う、そのフレームの情報(読むだけ)。
struct BotContext {
	const Car& car;
	const BotWorldView& world;
	const BotTeamCoordinator& team;
	const BotSmParams& p;
	int slot;
	int teamIndex;
	Vector3 ownGoal;
	Vector3 oppGoal;
	float dt;
	float steerNoise;
};

// 状態のクラスが BotAI の中身を読み書きするための窓口(状態のクラスは BotAI.cpp の中だけ)。
struct BotStateAccess {
	static CarInput Drive(BotAI& bot, const BotContext& ctx, BotDrive::DriveRequest req)
	{
		bot.m_lastDriveTarget = req.target;
		// 段階E3: パワースライドの値(使うかどうかは状態が allowPowerslide で決める)
		req.psStartAngle = ctx.p.powerslideStartDeg * 0.0174532925f;
		req.psStopAngle = ctx.p.powerslideStopDeg * 0.0174532925f;
		req.psMinSpeed = ctx.p.powerslideMinSpeed;
		req.psMinHold = ctx.p.powerslideHoldSeconds;
		req.dt = ctx.dt;
		if (ctx.p.powerslideStartDeg >= 180.0f) req.allowPowerslide = false;
		const CarInput in = BotDrive::Drive(ctx.car, req, bot.m_driveMemory, ctx.steerNoise, &bot.m_driveDebug);
		if (bot.m_driveDebug.psStarted) ++bot.m_smStats.powerslides;	// 計測用
		if (bot.m_driveDebug.powerslide) bot.m_smStats.powerslideSeconds += ctx.dt;
		return in;
	}
	static BotAI::StateId State(const BotAI& bot) { return bot.m_state; }
	static Vector3& DefendPoint(BotAI& bot) { return bot.m_defendPoint; }
	static bool& JumpPressed(BotAI& bot) { return bot.m_jumpPressed; }
	static int& JumpFrames(BotAI& bot) { return bot.m_jumpFrames; }
	static float& JumpSincePress(BotAI& bot) { return bot.m_jumpSincePress; }
	static float& JumpCooldown(BotAI& bot) { return bot.m_jumpCooldown; }
	static void NoteJumpPressed(BotAI& bot) { ++bot.m_smStats.jumps; bot.m_jumpTouchWindow = 1.5f; bot.m_jumpTouched = false; }
	static bool& DefendSmoothValid(BotAI& bot) { return bot.m_defendSmoothValid; }
	static Vector3& LoiterCenter(BotAI& bot) { return bot.m_loiterCenter; }
	static bool& Loitering(BotAI& bot) { return bot.m_loitering; }
	static int& LoiterSide(BotAI& bot) { return bot.m_loiterSide; }
	static int& PadTarget(BotAI& bot) { return bot.m_padTarget; }
	static float& PadBoostAtEnter(BotAI& bot) { return bot.m_padBoostAtEnter; }
	static BotDrive::DriveMemory& Memory(BotAI& bot) { return bot.m_driveMemory; }
	static Vector3& AimPoint(BotAI& bot) { return bot.m_lastAimPoint; }
	static float& DecisionTimer(BotAI& bot) { return bot.m_decisionTimer; }
	static bool& HasAim(BotAI& bot) { return bot.m_hasAimPoint; }
	static float DecisionInterval(const BotAI& bot) { return bot.m_decisionIntervalSeconds; }
	static float AimErrorRadius(const BotAI& bot) { return bot.m_aimErrorRadius; }
	static RandomEngine& Rng(BotAI& bot) { return bot.m_rng; }
	static BotAI::AimView& Aim(BotAI& bot) { return bot.m_aimView; }
	static int& FlipFrames(BotAI& bot) { return bot.m_flipFrames; }
	static float& FlipSince(BotAI& bot) { return bot.m_flipSince; }
	static BotAI::WallView& Wall(BotAI& bot) { return bot.m_wallView; }
	static float& WallCooldown(BotAI& bot) { return bot.m_wallCooldown; }
	static void NoteWallAbort(BotAI& bot) { ++bot.m_smStats.wallAborts; }
	static int& KickoffFlipFrames(BotAI& bot) { return bot.m_kickoffFlipFrames; }
	static bool& KickoffFlipDone(BotAI& bot) { return bot.m_kickoffFlipDone; }
	static void NoteKickoffFlip(BotAI& bot) { ++bot.m_smStats.kickoffFlips; }
	static bool& RotateReached(BotAI& bot) { return bot.m_rotateReached; }
	static Vector3& RotateTarget(BotAI& bot) { return bot.m_rotateTarget; }
	static int& RotatePad(BotAI& bot) { return bot.m_rotatePad; }
};

namespace {

	Vector3 Flat(const Vector3& v) { return Vector3(v.x, 0.0f, v.z); }

	// 戻る位置: 自陣ゴールの中央とボールを結ぶ線上で、ゴールから retreatDistance(ボールのほうが近ければボールの位置)。
	Vector3 ComputeDefendPoint(const BotContext& ctx)
	{
		// 段階G: 2v2・3v3 の3番手は、影響マップで選んだ立つ位置を守る位置にする
		{
			const BotTeamCoordinator::CarPlan& pl = ctx.team.Plan(ctx.slot);
			if (ctx.world.teamSize > 1 && pl.role == 2 && pl.supportValid) return pl.supportSpot;
		}
		Vector3 goalToBall = Flat(ctx.team.PerceivedBallPosition() - ctx.ownGoal);
		const float d = goalToBall.Length();
		if (d < 1e-3f) return ctx.ownGoal;
		goalToBall /= d;
		// 2台目以降(2v2・3v3)は supportDistance ずつ前へ置く(同じ位置に固まらないように。2026-12 段階Bの計測で追加)。
		const float want = ctx.p.retreatDistance + ctx.p.supportDistance * static_cast<float>(ctx.team.Plan(ctx.slot).supportRank);
		Vector3 p = ctx.ownGoal + goalToBall * std::min(want, d);
		// ゴールの奥の面より内側に置く(ゴールラインの1m手前)。
		const float lineZ = std::fabs(ctx.ownGoal.z) - 1.0f;
		p.z = std::clamp(p.z, -lineZ, lineZ);
		return p;
	}

	// ブースト取りの候補: 取れるパッドのうち、寄り道の損(パッド経由で戻る位置へ行く時間 − まっすぐ戻る時間)が一番小さいもの。
	// パッドから戻る位置までは、13m/s でまっすぐ走るとみなす(到達時間の関数は今の車の向き・速さから見積もるため、2つ目の区間には使えない)。
	int FindPad(const BotContext& ctx, const Vector3& defendPoint, float& outDetour)
	{
		outDetour = 1e9f;
		if (!ctx.world.pads || !ctx.world.vsBot) return -1;
		BotDrive::ArrivalQuery q = BotDrive::MakeQuery(ctx.car, defendPoint);
		const float direct = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::Magnitude).total;
		int best = -1;
		for (int i = 0; i < BoostPads::kPadCount; ++i) {
			const BoostPads::Pad& pad = ctx.world.pads->GetPad(i);
			if (!pad.active) continue;
			// 段階G: 2v2・3v3 では、相手が0.5秒以上先に着けるパッドは避ける(影響マップ)
			if (ctx.world.teamSize > 1 && ctx.p.rotationEnabled && ctx.team.MapReady()) {
				const int cell = ctx.team.MapCellAt(pad.position.x, pad.position.z);
				if (cell >= 0 && ctx.team.MapMargin(ctx.teamIndex, cell) < -0.5f) continue;
			}
			q.target = Vector3(pad.position.x, 0.0f, pad.position.z);
			const float toPad = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::Magnitude).total;
			const float back = Flat(defendPoint - pad.position).Length() / 13.0f;
			const float detour = toPad + back - direct - (pad.big ? ctx.p.bigPadBonusSeconds : 0.0f);
			if (detour < outDetour) { outDetour = detour; best = i; }
		}
		return best;
	}

	class BotState {
	public:
		virtual ~BotState() = default;
		virtual BotAI::StateId Id() const = 0;
		virtual void Enter(BotAI& bot, const BotContext& ctx) { (void)bot; (void)ctx; }
		virtual CarInput Execute(BotAI& bot, const BotContext& ctx) = 0;
		virtual void Exit(BotAI& bot, const BotContext& ctx) { (void)bot; (void)ctx; }
	};

	// キックオフ: ボールへまっすぐ、ブースト全開(ブーストは操作の段の決まり=正面を向いているときだけ)。
	class KickoffState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::Kickoff; }
		void Enter(BotAI& bot, const BotContext& ctx) override { (void)ctx; BotStateAccess::KickoffFlipFrames(bot) = 0; BotStateAccess::KickoffFlipDone(bot) = false; }
		void Exit(BotAI& bot, const BotContext& ctx) override { (void)ctx; BotStateAccess::KickoffFlipFrames(bot) = 0; }
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			// Stage F (2026-12-11): a front flip during the kickoff, boost held. The same press timing as the E2 flip shot
			// (first jump 2 frames, second jump with pitch +1 on frame 5). It ends when the car can drive again (or after 2 s).
			int& flipFrames = BotStateAccess::KickoffFlipFrames(bot);
			if (flipFrames > 0) {
				++flipFrames;
				const bool landed = flipFrames > BotDrive::kFlipPressFrame + 12 && ctx.car.CanDrive() && ctx.car.AreWheelsGrounded();
				if (!landed && flipFrames < 130) {
					CarInput in{};
					in.throttle = 1.0f;
					in.boost = true;
					in.jump = (flipFrames <= BotDrive::kFlipHoldFrames) || (flipFrames == BotDrive::kFlipPressFrame);
					in.aerialPitch = (flipFrames == BotDrive::kFlipPressFrame) ? 1.0f : 0.0f;
					return in;
				}
				flipFrames = 0;
				BotStateAccess::Memory(bot).Reset();
			}
			if (!BotStateAccess::KickoffFlipDone(bot) && ctx.car.CanDrive() && ctx.car.AreWheelsGrounded()) {
				Vector3 fwd = Flat(ctx.car.GetTrueForward());
				const float fl = fwd.Length();
				if (fl > 1e-3f) fwd /= fl;
				const float speed = fwd.Dot(Flat(ctx.car.GetVelocity()));
				const Vector3 toBall = Flat(ctx.world.ballPosition - ctx.car.GetPosition());
				const float dist = toBall.Length();
				const bool facing = dist > 1e-3f && fwd.Dot(toBall / dist) > 0.985f;
				// Which flip: KickoffFlipSpeed > 0 = a mid-way flip at that speed, 0 (the default) = the flip at contact (the E2 test "a flip pressed now
				// meets the ball"). tests/headless/bot_kickoff.ps1: the contact flip touched first from all three spots against a straight boost; the
				// mid-way flip changed between win and loss from the diagonal spot with 13 / 14 / 15 m/s. SET_BOT_TEST kickoff= overrides it (measurement).
				const int testMode = BotAI::GetTestKickoffMode();	// 0 = the tuning, 1 = contact, 2 = straight (no flip), 3 = mid-way flip
				const float flipSpeed = (BotAI::GetTestKickoffSpeed() >= 0.0f) ? BotAI::GetTestKickoffSpeed() : ctx.p.kickoffFlipSpeed;
				const bool mid = (testMode == 3) || (testMode == 0 && flipSpeed > 0.0f);
				const bool contact = (testMode == 1) || (testMode == 0 && flipSpeed <= 0.0f);
				bool start = false;
				if (mid) {
					// Mid-way flip: at the flip speed, facing the ball, and far enough that the flip lands before the ball (about 1 s in the air
					// at speed + 9.5 m/s).
					start = flipSpeed > 0.0f && facing && speed >= flipSpeed && dist - BotDrive::kHitContactDepth > (speed + 9.5f) * 1.0f;
				} else if (contact) {
					start = facing && speed >= 8.0f && BotDrive::FlipNowMeetsBall(ctx.team.Prediction(), ctx.car.GetPosition(), ctx.car.GetVelocity(), fwd, 1.8f, 0.6f, 0.8f, ctx.dt);
				}
				if (start) {
					BotStateAccess::KickoffFlipDone(bot) = true;
					BotStateAccess::NoteKickoffFlip(bot);
					flipFrames = 1;
					CarInput in{};
					in.throttle = 1.0f;
					in.boost = true;
					in.jump = true;
					return in;
				}
			}
			BotDrive::DriveRequest req;
			req.target = Flat(ctx.world.ballPosition);	// キックオフは本当のボールの位置(止まっているので遅れは関係ない)
			req.arriveSpeed = 23.0f;
			req.allowBoost = true;
			req.boostReserve = 0.0f;
			req.allowReverse = false;
			return BotStateAccess::Drive(bot, ctx, req);
		}
	};

	// 追う: 迎撃点へ向かう。判断の間隔ごとに目標を取り直し、予測誤差を足す(今のボットと同じ難易度の仕組み)。
	// 段階E1(2026-12-11): 係が狙いつきの迎撃点(シュート・クリア)を見つけていれば、その当て方で当てる:
	//   遠いうちは BotDrive::ApproachPoint(当てる点で押す向きに接する旋回の円の接点 → 円に沿う → 最後の直線。ボールの前にいれば横から回り込む)へ向かい、
	//   当てる点から AimNearDistance 以内で、車の向きと押す向きのずれが35度以内なら、当てる線の上の車の少し先を目標にして線に乗る。
	//   係が当てる点を1〜2フレーム見失っても、当てる点の近くでは0.5秒まで前の狙いを使い続ける(av.hold)。
	//   見つからなければ今の当て方(迎撃点から相手ゴールと反対側へ0.5m)。
	class ChaseState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::Chase; }
		void Enter(BotAI& bot, const BotContext& ctx) override { (void)ctx; BotStateAccess::HasAim(bot) = false; BotStateAccess::Aim(bot) = BotAI::AimView{}; }
		void Exit(BotAI& bot, const BotContext& ctx) override { (void)ctx; BotStateAccess::Aim(bot).mode = 0; }
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			float& timer = BotStateAccess::DecisionTimer(bot);
			BotAI::AimView& av = BotStateAccess::Aim(bot);
			timer -= ctx.dt;
			if (!BotStateAccess::HasAim(bot) || timer <= 0.0f) {
				timer = std::max(0.0f, BotStateAccess::DecisionInterval(bot));
				const float r = BotStateAccess::AimErrorRadius(bot);
				RandomEngine& rng = BotStateAccess::Rng(bot);
				const Vector3 aimError(static_cast<float>(rng.uniformReal(-1.0, 1.0)) * r, 0.0f, static_cast<float>(rng.uniformReal(-1.0, 1.0)) * r);
				const BotTeamCoordinator::CarPlan& plan = ctx.team.Plan(ctx.slot);
				if (plan.aim.valid) {
					av.mode = static_cast<int>(plan.aim.mode);
					av.contact = Flat(plan.aim.contact) + aimError;
					av.ballPoint = Flat(plan.aim.ballPoint) + aimError;
					av.push = plan.aim.pushDir;
					av.goalPoint = plan.aim.goalPoint;
					av.hold = 0.0f;
					BotStateAccess::AimPoint(bot) = av.contact;
				} else if (av.mode != 0 && av.hold < 0.5f && (av.contact - Flat(ctx.car.GetPosition())).Length() < ctx.p.aimNearDistance) {
					// E1: just before the hit the coordinator may lose the aimed point for a frame or two (its estimate is tight). Keep the last aim
					// for up to 0.5 s while the car is near the contact point, instead of switching to the plain hit in the middle of the approach.
					av.hold += std::max(ctx.dt, BotStateAccess::DecisionInterval(bot));
				} else {
					av = BotAI::AimView{};
					const BotDrive::Intercept& ic = plan.intercept;
					Vector3 point = Flat(ic.point);
					Vector3 toOpp = Flat(ctx.oppGoal - point);
					if (toOpp.LengthSquared() > 1e-4f) { toOpp.Normalize(); point -= toOpp * 0.5f; }
					BotStateAccess::AimPoint(bot) = point + aimError;
				}
				BotStateAccess::HasAim(bot) = true;
			}
			BotDrive::DriveRequest req;
			req.target = BotStateAccess::AimPoint(bot);
			if (av.mode != 0) {
				const Vector3 carPos = Flat(ctx.car.GetPosition());
				const Vector3 approach = BotDrive::ApproachPoint(carPos, Flat(ctx.car.GetVelocity()).Length(), av.contact, av.push, ctx.p.aimLeadMax, ctx.world.arena);
				av.approach = approach;
				av.nearPhase = false;
				av.sideOffset = 0.0f;
				req.target = approach;
				const float dist = (av.contact - carPos).Length();
				Vector3 h = Flat(ctx.car.GetTrueForward());
				const float hl = h.Length();
				if (hl > 1e-3f && ctx.p.aimNearDistance > 0.0f && dist < ctx.p.aimNearDistance) {
					h /= hl;
					const float cs = std::clamp(h.Dot(av.push), -1.0f, 1.0f);
					const float sn = h.z * av.push.x - h.x * av.push.z;	// 押す向きが車の向きの右なら正
					const float errDeg = std::atan2(sn, cs) * 57.2957795f;
					const float along = (carPos - av.ballPoint).Dot(av.push);	// 当たる瞬間は約 -1.59(車の中心がボールの中心の後ろ)
					if (std::fabs(errDeg) <= 35.0f && along < -1.0f) {
						// 当てる線(当てる点を押す向きに通る線)の上で、車の少し先(速さ×0.25秒、最低3m)を目標にして線に乗る。
						// (車の向きのずれをボールの横のずらしで直す補正も試したが、近づく間に向きが変わるたびに目標が横へ動き、車が線から外れて
						// ボールの端をかすめたので使わない。当て方の表 HitOffsetForDeflection は残してある)
						const float spd = Flat(ctx.car.GetVelocity()).Length();
						const Vector3 proj = av.contact + av.push * (carPos - av.contact).Dot(av.push);
						const Vector3 nearTarget = proj + av.push * std::max(3.0f, 0.25f * spd);
						const float w = std::clamp((ctx.p.aimNearDistance - dist) / std::max(0.1f, ctx.p.aimNearDistance * 0.5f), 0.0f, 1.0f);
						req.target = approach + (nearTarget - approach) * w;
						av.nearPhase = w > 0.0f;
						av.sideOffset = 0.0f;
					}
				}
			}
			req.arriveSpeed = 23.0f;
			req.allowBoost = true;
			req.boostReserve = 0.0f;
			req.allowPowerslide = true;	// E3
			return BotStateAccess::Drive(bot, ctx, req);
		}
	};

	CarInput LoiterAround(BotAI& bot, const BotContext& ctx, const Vector3& defend);

	// 戻る: 守る位置(なめらかに追う)へ行き、着いたら止まらずに、守る位置のまわりの小さな円を回り続ける(2026-12-09。止まって待つ時間を減らすため)。
	//   円の中心は守る位置からボール側へ半径の分だけ前(円のゴール側の端が守る位置=今までよりゴールへ近づかない)。
	//   回る向き: 円のフィールドの中央側を通るときにボールの方へ走り、壁側を通るときにゴールの方へ戻る向き(ゴール側の端では中央の方へ走る)。
	//   円の手前で、速さを周回の速さへ落としながら円に入る。遠いときは、ブースト取りの残量を残してブーストを使う。
	class RetreatState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::Retreat; }
		void Enter(BotAI& bot, const BotContext& ctx) override
		{
			(void)ctx;
			BotStateAccess::DefendSmoothValid(bot) = false;
			BotStateAccess::Loitering(bot) = false;
		}
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			const Vector3 raw = ComputeDefendPoint(ctx);
			Vector3& defend = BotStateAccess::DefendPoint(bot);
			bool& valid = BotStateAccess::DefendSmoothValid(bot);
			if (!valid) { defend = raw; valid = true; }
			else defend += (raw - defend) * (1.0f - std::exp(-std::max(0.0f, ctx.p.defendFollowRate) * ctx.dt));
			return LoiterAround(bot, ctx, defend);
		}
	};

	// 周回(戻る・構える・シャドーで共有): 点 anchor(円のゴール側の端)からボール側へ半径の分だけ前に中心を置いた円を回る。
	CarInput LoiterAround(BotAI& bot, const BotContext& ctx, const Vector3& defend)
	{
		{
			// 円の向きの基準: n = ゴール→守る位置(ボール側)、q = n に垂直でフィールドの中央(x=0)側。
			Vector3 n = Flat(defend - ctx.ownGoal);
			if (n.LengthSquared() < 1e-4f) n = Vector3(0.0f, 0.0f, ctx.ownGoal.z < 0.0f ? 1.0f : -1.0f);
			n.Normalize();
			const float R = std::max(0.5f, ctx.p.loiterRadius);
			const Vector3 center = defend + n * R;
			BotStateAccess::LoiterCenter(bot) = center;
			int& side = BotStateAccess::LoiterSide(bot);
			const Vector3 perp(n.z, 0.0f, -n.x);
			if (side == 0) side = (center.x * perp.x <= 0.0f) ? 1 : -1;
			else if (std::fabs(center.x) > 1.0f) side = (center.x * perp.x < 0.0f) ? 1 : -1;	// 中央付近では今の向きを保つ
			const Vector3 q = perp * static_cast<float>(side);

			const Vector3 pos = ctx.car.GetPosition();
			Vector3 rel = Flat(pos - center);
			const float dc = rel.Length();
			bool& loitering = BotStateAccess::Loitering(bot);
			if (!loitering && dc < R + 6.0f) loitering = true;
			else if (loitering && dc > R + 8.0f) loitering = false;

			BotDrive::DriveRequest req;
			req.arriveSpeed = std::max(0.5f, ctx.p.loiterSpeed);
			req.allowReverse = false;
			req.hasFacePoint = true;
			req.facePoint = ctx.team.PerceivedBallPosition();
			req.allowPowerslide = true;	// E3 (retreat / ready / shadow)
			if (loitering) {
				// 円の上で、今いる角度より少し先(約0.9rad)の点を目標にする(ニンジンを追う形)。
				const float theta = std::atan2(rel.Dot(n), rel.Dot(q));
				const float t = theta + 0.9f;
				req.target = center + (q * std::cos(t) + n * std::sin(t)) * R;
				req.maxSpeed = req.arriveSpeed;
				req.allowBoost = false;
			} else {
				// 円へ向かう: 円の上で今の位置に一番近い点(円の手前で周回の速さへ落とす)。
				req.target = (dc > 1e-3f) ? center + rel * (R / dc) : defend;
				req.allowBoost = dc > 20.0f;
				req.boostReserve = ctx.p.boostPickupBelow;
			}
			return BotStateAccess::Drive(bot, ctx, req);
		}
	}

	// 構える・シャドーの目標: ボールと自陣ゴールを結ぶ線上で、ボールからゴール側へ distance の点。
	// ゴールからは RetreatDistance より近くに置かない(ボールがそれより近ければ守る位置と同じ)。ゴールラインの1m 手前より奥へは置かない。
	Vector3 ComputeGuardPoint(const BotContext& ctx, float distance)
	{
		const Vector3 ball = ctx.team.PerceivedBallPosition();
		Vector3 goalToBall = Flat(ball - ctx.ownGoal);
		const float d = goalToBall.Length();
		if (d < 1e-3f) return ctx.ownGoal;
		goalToBall /= d;
		const float fromGoal = std::min(d, std::max(ctx.p.retreatDistance, d - distance));
		Vector3 p = ctx.ownGoal + goalToBall * fromGoal;
		const float lineZ = std::fabs(ctx.ownGoal.z) - 1.0f;
		p.z = std::clamp(p.z, -lineZ, lineZ);
		return p;
	}

	// 構える(Ready)・シャドー(Shadow): 相手がボールを持っている/ボールが自陣へ向かってくるとき、ボールとゴールの間で、ボールとの距離を保つ。
	//   目標(上の点)は守る位置と同じ速さ(DefendFollowRate)でなめらかに追う。
	//   ボールが動いている(周回の速さ+1m/s より速い)ときは、目標の少し先(ボールの速度の0.4秒分)へ、ボールの速さで付いていく
	//   (シャドーで目標が真後ろ寄りで近ければ、操作の段の決まりで後退になり、ボールの方を向いたまま下がる)。
	//   ボールが遅いときは、目標のまわりの円を回る(戻るの周回と同じ。円のゴール側の端が目標)。
	class GuardState final : public BotState {
	public:
		explicit GuardState(BotAI::StateId id) : m_id(id) {}
		BotAI::StateId Id() const override { return m_id; }
		void Enter(BotAI& bot, const BotContext& ctx) override
		{
			(void)ctx;
			BotStateAccess::DefendSmoothValid(bot) = false;
			BotStateAccess::Loitering(bot) = false;
		}
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			const float distance = (m_id == BotAI::StateId::Shadow) ? ctx.p.shadowDistance : ctx.p.readyDistance;
			const Vector3 raw = ComputeGuardPoint(ctx, distance);
			Vector3& target = BotStateAccess::DefendPoint(bot);
			bool& valid = BotStateAccess::DefendSmoothValid(bot);
			if (!valid) { target = raw; valid = true; }
			else target += (raw - target) * (1.0f - std::exp(-std::max(0.0f, ctx.p.defendFollowRate) * ctx.dt));
			const Vector3 ballVel = Flat(ctx.team.PerceivedBallVelocity());
			const float ballSpeed = ballVel.Length();
			if (ballSpeed > ctx.p.loiterSpeed + 1.0f) {
				BotStateAccess::Loitering(bot) = false;
				BotStateAccess::LoiterCenter(bot) = target;
				BotDrive::DriveRequest req;
				req.target = target + ballVel * 0.4f;
				req.arriveSpeed = ballSpeed;
				req.maxSpeed = ballSpeed + 4.0f;
				req.allowBoost = Flat(target - ctx.car.GetPosition()).Length() > 20.0f;
				req.boostReserve = ctx.p.boostPickupBelow;
				if (req.allowBoost) req.maxSpeed = 23.0f;
				req.allowPowerslide = true;	// E3
				return BotStateAccess::Drive(bot, ctx, req);
			}
			return LoiterAround(bot, ctx, target);
		}
	private:
		BotAI::StateId m_id;
	};

	// ジャンプで迎撃(段階C2): 迎撃点がジャンプで届く高さ(地上で届く1.40m を超え、3.45m 以下)のとき、ボールの真下の点へ、ボールがそこに来る時刻に
	//   着く速さで向かい、「ボールがそこに来るまでの時間 ≦ 上昇の時間(表)」になったフレームにジャンプを押す(13フレーム=0.2秒押して離す)。
	//   押すのは、走れる状態で車輪が着いているときだけ(空中で押し直さない=2段ジャンプ・フリップ・セルフライトにならない)。
	//   跳んだ後はハンドル0・スロットル0・ピッチ0(車体の向きを保つ。着地は車の着地補助とセルフライトに任せる)。
	class JumpInterceptState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::JumpIntercept; }
		void Enter(BotAI& bot, const BotContext& ctx) override
		{
			(void)ctx;
			BotStateAccess::JumpPressed(bot) = false;
			BotStateAccess::JumpFrames(bot) = 0;
			BotStateAccess::JumpSincePress(bot) = 0.0f;
		}
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			bool& pressed = BotStateAccess::JumpPressed(bot);
			int& frames = BotStateAccess::JumpFrames(bot);
			if (pressed) {
				BotStateAccess::JumpSincePress(bot) += ctx.dt;
				CarInput in{};
				in.jump = frames < BotDrive::kJumpHoldFrames;
				++frames;
				return in;
			}
			const BotDrive::Intercept& ic = BotTeamCoordinator::ActiveIntercept(ctx.team.Plan(ctx.slot));	// 段階D2: セーブ役ならセーブの止める点
			const Vector3 spot = Flat(ic.point);
			const float timeToBall = std::max(0.0f, ic.ballTime);
			const float dist = Flat(spot - ctx.car.GetPosition()).Length();
			BotDrive::DriveRequest req;
			req.target = spot;
			req.arriveSpeed = 23.0f;
			req.maxSpeed = std::clamp(dist / std::max(timeToBall, 0.05f) + 2.0f, 4.0f, 23.0f);	// ボールの時刻に着く速さ(少し速め)
			req.allowBoost = true;
			req.allowReverse = false;
			CarInput in = BotStateAccess::Drive(bot, ctx, req);
			// 押す時刻: 迎撃点の時刻は予測の0.1秒刻みで丸められるので、押すかどうかは毎フレーム「今押したら、届く高さと予測のボールの高さが
			// 車の真上(水平1.0m 以内)で交わるか」で決める(跳ぶ時刻=届く時刻−上昇の時間、を細かく計算したもの)。
			if (timeToBall <= ic.riseSeconds + 0.25f && ctx.car.CanDrive() && ctx.car.AreWheelsGrounded()
				&& BotDrive::JumpNowMeetsBall(ctx.team.Prediction(), ctx.car.GetPosition(), ctx.car.GetVelocity(), 1.0f)) {
				pressed = true;
				frames = 1;
				in.jump = true;
				BotStateAccess::NoteJumpPressed(bot);
			}
			return in;
		}
		void Exit(BotAI& bot, const BotContext& ctx) override
		{
			if (BotStateAccess::JumpPressed(bot)) BotStateAccess::JumpCooldown(bot) = ctx.p.jumpCooldownSeconds;
			BotStateAccess::JumpPressed(bot) = false;
		}
	};

	// 段階D2: セーブ。チームの係が決めた目標(前から=止める点の自陣ゴール側、追い越し=ボールの通り道の横、最後の手段=ゴールラインの手前)へ向かう。
	// ジャンプが要る止める点では、ジャンプで迎撃の状態に任せる(ProposeState がそちらを先に選ぶ)。
	class SaveState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::Save; }
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			const BotTeamCoordinator::CarPlan::Save& sv = ctx.team.Plan(ctx.slot).save;
			BotDrive::DriveRequest req;
			req.target = Flat(sv.driveTarget);
			req.allowBoost = true;
			req.boostReserve = 0.0f;
			if (sv.mode == 0) {
				// 危険が終わった後、最低継続時間のあいだ残るとき: 今の迎撃点へ(追うと同じ)。
				req.target = Flat(ctx.team.Plan(ctx.slot).intercept.point);
				req.arriveSpeed = 23.0f;
			} else if ((sv.mode == 3 && !sv.detour) || sv.mode == 4) {
				// 最後の手段・追い越した後: その位置で止まり、ボールの方を向く。
				req.arriveSpeed = 0.0f;
				req.stopRadius = 1.0f;
				req.hasFacePoint = true;
				req.facePoint = Flat(ctx.team.PerceivedBallPosition());
			} else {
				req.arriveSpeed = sv.arriveSpeed;
				if (sv.mode == 1) {
					// 前から: ボールがその点に来る時刻に着く速さ(少し速め)。早く着きすぎて止める点を横へ通り過ぎないように(ジャンプで迎撃と同じ考え方)。
					const float dist = Flat(sv.driveTarget - ctx.car.GetPosition()).Length();
					req.maxSpeed = std::clamp(dist / std::max(sv.intercept.ballTime, 0.05f) + 4.0f, 6.0f, 23.0f);
				}
			}
			return BotStateAccess::Drive(bot, ctx, req);
		}
	};

	// ブースト取り: 狙ったパッドへ寄る(速さを落とさずに通り抜ける)。
	class BoostPickupState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::BoostPickup; }
		void Enter(BotAI& bot, const BotContext& ctx) override
		{
			float detour = 0.0f;
			BotStateAccess::PadTarget(bot) = FindPad(ctx, ComputeDefendPoint(ctx), detour);
			BotStateAccess::PadBoostAtEnter(bot) = ctx.car.GetBoostAmount();
		}
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			const int pad = BotStateAccess::PadTarget(bot);
			BotDrive::DriveRequest req;
			req.target = (pad >= 0 && ctx.world.pads) ? Flat(ctx.world.pads->GetPad(pad).position) : ComputeDefendPoint(ctx);
			req.arriveSpeed = 23.0f;
			req.allowBoost = false;
			req.allowPowerslide = true;	// E3
			return BotStateAccess::Drive(bot, ctx, req);
		}
		void Exit(BotAI& bot, const BotContext& ctx) override { (void)ctx; BotStateAccess::PadTarget(bot) = -1; }
	};

	// 立て直し(グローバルステートの割り込み): 走れない(空中・横倒し・逆さ)とき。スロットル1・ハンドル0で、車に今ある着地補助
	// (Car::ApplyAutoRoll。スロットルで働き、車輪を面へ向ける)と自動のセルフライトに任せる。ジャンプ・空中の操作はしない。
	class RecoverState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::Recover; }
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			(void)ctx;
			BotStateAccess::Memory(bot).Reset();
			CarInput in{};
			in.throttle = 1.0f;
			return in;
		}
	};

	// フリップで打つ(段階E2): 追うで当てる線に乗り、FlipNowMeetsBall が真になったフレームに入る(入ったフレームが1回目を押すフレーム)。
	//   1〜kFlipHoldFrames フレーム目はジャンプを押し、kFlipPressFrame フレーム目に空中のピッチ+1で2回目を押す(前のフリップ)。ハンドル0、ブーストなし。
	//   スロットルは1のまま(着地の前の着地補助 Car::ApplyAutoRoll はスロットルで働く)。空中のピッチは2回目の1フレームだけ+1、ほかは0。
	//   着地(押して0.3秒より後に走れる状態に戻る)か2.0秒で出る(ProposeState)。跳んでいる間は立て直し・詰まりの回復に入らない。
	class FlipShotState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::FlipShot; }
		void Enter(BotAI& bot, const BotContext& ctx) override
		{
			(void)ctx;
			BotStateAccess::FlipFrames(bot) = 0;
			BotStateAccess::FlipSince(bot) = 0.0f;
			BotStateAccess::Memory(bot).Reset();
		}
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			int& frames = BotStateAccess::FlipFrames(bot);
			if (frames > 0) BotStateAccess::FlipSince(bot) += ctx.dt;
			++frames;
			CarInput in{};
			in.throttle = 1.0f;
			in.jump = (frames <= BotDrive::kFlipHoldFrames) || (frames == BotDrive::kFlipPressFrame);
			in.aerialPitch = (frames == BotDrive::kFlipPressFrame) ? 1.0f : 0.0f;
			return in;
		}
		void Exit(BotAI& bot, const BotContext& ctx) override
		{
			BotStateAccess::JumpCooldown(bot) = ctx.p.jumpCooldownSeconds;
			BotStateAccess::FlipFrames(bot) = 0;
		}
	};

	// 壁で打つ(段階「壁」): 追う役で迎撃点が壁の点のとき。押す向きは壁の面の中の向き(相手側は相手ゴールの中央へ向かう向きを壁の面へ写したもの、
	//   自陣側=自陣ゴールから離れる水平の向きを壁の面へ写したもの)。当てる点 = ボールを壁の面(車の中心の面)へ写した点から押す向きの反対へ 1.59m。
	//   遠いうちはさらに最大 WallLeadMax 手前の経由点。床の上では展開した点(BotDrive::WallDriveTarget)へ向かう。パワースライドは使わない。
	//   壁の上で WallMinSpeed より遅くなったら、1.5秒の待ちを入れて抜ける(床の目標へ向かうので壁を降りる)。
	class WallHitState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::WallHit; }
		void Exit(BotAI& bot, const BotContext& ctx) override { (void)ctx; BotStateAccess::Wall(bot).active = false; }
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			const BotDrive::Intercept& ic = ctx.team.Plan(ctx.slot).intercept;
			const BotDrive::ArenaShape& arena = ctx.world.arena;
			const Vector3 b = ic.point;
			const BotDrive::WallSpot ws = BotDrive::WallSpotOf(arena, b);
			BotAI::WallView& wv = BotStateAccess::Wall(bot);
			wv.active = true;
			wv.edge = ws.edge;
			// Work in the unfolded plane (the wall laid down on the floor about its base line): the car comes in a straight line there.
			const int edge = ws.edge;
			const Vector3 n = ws.normal;
			const Vector3 t(-n.z, 0.0f, n.x);
			const Vector3 carPos = ctx.car.GetPosition();
			const Vector3 ub = BotDrive::UnfoldOnWall(arena, edge, b);
			const Vector3 uc = BotDrive::UnfoldOnWall(arena, edge, carPos);
			const float clearD = ctx.p.aimClearDistance;
			wv.shot = Flat(b - ctx.ownGoal).Length() >= clearD && std::fabs(ctx.ownGoal.z - b.z) >= clearD;
			// The wanted direction: shot = towards the middle of the opponent goal, clear = away from the own goal. On the wall part it is put into the
			// wall plane (along the wall + up the wall); the up part is at least 0.3 so that the car comes from below.
			const Vector3 dir3 = wv.shot ? (Vector3(ctx.oppGoal.x, 1.0f, ctx.oppGoal.z) - b) : Flat(b - ctx.ownGoal);
			Vector3 want = (b.y >= arena.floorRampRadius) ? (t * dir3.Dot(t) + n * std::max(dir3.y, 0.0f)) : Flat(dir3);
			if (want.LengthSquared() < 1e-4f) want = t;
			want.Normalize();
			if (want.Dot(n) < 0.3f) { want = t * want.Dot(t) + n * 0.3f; want.Normalize(); }
			// The natural direction: from the car to the ball in the unfolded plane. Push = natural + half of the wanted direction (a short detour only).
			Vector3 nat = Flat(ub - uc);
			if (nat.LengthSquared() < 1e-4f) nat = want;
			nat.Normalize();
			Vector3 push2 = nat + want * 0.5f;
			if (push2.LengthSquared() < 1e-4f) push2 = nat;
			push2.Normalize();
			if (uc.Dot(n) < ub.Dot(n) && push2.Dot(n) < 0.2f) { push2 = t * push2.Dot(t) + n * 0.2f; push2.Normalize(); }
			const Vector3 cu = ub - push2 * BotDrive::kHitContactDepth;
			const float dist = Flat(cu - uc).Length();
			Vector3 au = cu;
			// The waypoint behind the contact point is used only when the straight line to the contact point is more than 25 degrees off the push direction and the car is more than 4 m away.
			if (dist > 4.0f) {
				const Vector3 line = Flat(cu - uc) / dist;
				if (line.Dot(push2) < 0.906f) au = cu - push2 * std::min(ctx.p.wallLeadMax, dist * 0.5f);
			}
			const Vector3 contact = BotDrive::FoldOnWall(arena, edge, cu);
			Vector3 push = BotDrive::FoldOnWall(arena, edge, cu + push2 * 0.5f) - contact;
			if (push.LengthSquared() > 1e-6f) push.Normalize();
			wv.push = push;
			wv.contact = contact;
			BotDrive::DriveRequest req;
			const bool onFloor = ctx.car.GetTrueUp().y > 0.9f && carPos.y < 0.8f;
			req.target = onFloor ? Vector3(au.x, 0.0f, au.z) : BotDrive::FoldOnWall(arena, edge, au);
			wv.target = req.target;
			req.arriveSpeed = 23.0f;
			req.allowBoost = true;
			req.boostReserve = 0.0f;
			req.allowReverse = false;
			// 壁の上で遅い(落ちそう)なら、待ちを入れて抜ける(ProposeState が待ちの間は壁で打つを選ばない)
			if (ctx.car.GetTrueUp().y < 0.7f && ctx.car.GetVelocity().Length() < ctx.p.wallMinSpeed && BotStateAccess::State(bot) == BotAI::StateId::WallHit) {
				if (BotStateAccess::WallCooldown(bot) <= 0.0f) BotStateAccess::NoteWallAbort(bot);
				BotStateAccess::WallCooldown(bot) = 1.5f;
			}
			return BotStateAccess::Drive(bot, ctx, req);
		}
	};

	// 下がる(段階G、2v2・3v3): 1番手を外れた直後。自陣側の、ボールと反対側のポストの手前(ゴールラインから6m、中央から4m)へ向かう(相手ゴールから遠い側を回る形)。
	//   残量が少なく、寄り道の小さいパッドがあれば先に拾う。着いたら(4m 以内)、係が下がるをやめるまで覚えておき、順番の役割に入る。
	class RotateState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::Rotate; }
		void Enter(BotAI& bot, const BotContext& ctx) override
		{
			const Vector3 ball = ctx.team.PerceivedBallPosition();
			const float side = (ball.x >= 0.0f) ? -1.0f : 1.0f;
			const float toField = (ctx.ownGoal.z < 0.0f) ? 1.0f : -1.0f;
			BotStateAccess::RotateTarget(bot) = Vector3(side * 4.0f, 0.0f, ctx.ownGoal.z + toField * 6.0f);	// about 7 m from the goal centre (inside the 10 m of the keeper count)
			BotStateAccess::RotatePad(bot) = -1;
			if (ctx.world.pads && ctx.world.vsBot && !ctx.car.IsUnlimitedBoost() && ctx.car.GetBoostAmount() < ctx.p.boostPickupBelow) {
				float detour = 0.0f;
				const int pad = FindPad(ctx, BotStateAccess::RotateTarget(bot), detour);
				if (pad >= 0 && detour <= 1.0f) BotStateAccess::RotatePad(bot) = pad;
			}
		}
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			int& pad = BotStateAccess::RotatePad(bot);
			if (pad >= 0 && (!ctx.world.pads || !ctx.world.pads->GetPad(pad).active)) pad = -1;	// taken (by us or someone else)
			const Vector3 target = (pad >= 0) ? Flat(ctx.world.pads->GetPad(pad).position) : BotStateAccess::RotateTarget(bot);
			if (pad < 0 && Flat(target - ctx.car.GetPosition()).Length() < 4.0f) BotStateAccess::RotateReached(bot) = true;
			BotDrive::DriveRequest req;
			req.target = target;
			req.arriveSpeed = (pad >= 0) ? 23.0f : 8.0f;
			req.allowBoost = Flat(target - ctx.car.GetPosition()).Length() > 25.0f;
			req.boostReserve = ctx.p.boostPickupBelow;
			req.allowReverse = false;
			req.allowPowerslide = true;
			return BotStateAccess::Drive(bot, ctx, req);
		}
	};

	// 備える(段階G、2v2・3v3 の2番手): 影響マップで選んだ立つ位置(味方が先に着ける・ゴールとボールの間・1番手と重ならない)を周回する。
	class SupportState final : public BotState {
	public:
		BotAI::StateId Id() const override { return BotAI::StateId::Support; }
		void Enter(BotAI& bot, const BotContext& ctx) override
		{
			(void)ctx;
			BotStateAccess::DefendSmoothValid(bot) = false;
			BotStateAccess::Loitering(bot) = false;
		}
		CarInput Execute(BotAI& bot, const BotContext& ctx) override
		{
			const BotTeamCoordinator::CarPlan& pl = ctx.team.Plan(ctx.slot);
			const Vector3 raw = pl.supportValid ? pl.supportSpot : ComputeDefendPoint(ctx);
			Vector3& spot = BotStateAccess::DefendPoint(bot);
			bool& valid = BotStateAccess::DefendSmoothValid(bot);
			if (!valid) { spot = raw; valid = true; }
			else spot += (raw - spot) * (1.0f - std::exp(-std::max(0.0f, ctx.p.defendFollowRate) * ctx.dt));
			return LoiterAround(bot, ctx, spot);
		}
	};

	KickoffState g_kickoff;
	ChaseState g_chase;
	RetreatState g_retreat;
	GuardState g_ready(BotAI::StateId::Ready);
	GuardState g_shadow(BotAI::StateId::Shadow);
	JumpInterceptState g_jump;
	FlipShotState g_flip;
	WallHitState g_wall;
	RotateState g_rotate;
	SupportState g_support;
	SaveState g_save;
	BoostPickupState g_boostPickup;
	RecoverState g_recover;

	BotState* StateObject(BotAI::StateId id)
	{
		switch (id) {
		case BotAI::StateId::Kickoff: return &g_kickoff;
		case BotAI::StateId::Chase: return &g_chase;
		case BotAI::StateId::Retreat: return &g_retreat;
		case BotAI::StateId::Ready: return &g_ready;
		case BotAI::StateId::Shadow: return &g_shadow;
		case BotAI::StateId::JumpIntercept: return &g_jump;
		case BotAI::StateId::FlipShot: return &g_flip;
		case BotAI::StateId::WallHit: return &g_wall;
		case BotAI::StateId::Rotate: return &g_rotate;
		case BotAI::StateId::Support: return &g_support;
		case BotAI::StateId::Save: return &g_save;
		case BotAI::StateId::BoostPickup: return &g_boostPickup;
		case BotAI::StateId::Recover: return &g_recover;
		default: return nullptr;
		}
	}
}

void BotAI::NoteBallTouch()
{
	++m_smStats.touches;
	if (m_jumpTouchWindow > 0.0f && !m_jumpTouched) { ++m_smStats.jumpTouches; m_jumpTouched = true; }
	if (m_inChallenge && !m_challengeTouched) { ++m_smStats.challengeTouches; m_challengeTouched = true; }
	m_hitSpeedPending = 0;
	if (m_flipTouchWindow > 0.0f && !m_flipTouched) {
		// 段階E2: フリップで触れた(当て方は入ったときのもので数える。追うの Exit で m_aimView.mode は0に戻るため)
		++m_smStats.flipTouches; m_flipTouched = true; m_hitSpeedPending = 1;
		if (m_flipAimMode == 1) ++m_smStats.shotTouches;
		else if (m_flipAimMode == 2) ++m_smStats.clearTouches;
	} else if (m_state == StateId::WallHit || m_wallRecent > 0.0f) {
		++m_smStats.wallTouches;	// 段階「壁」(ボールの速さは追うの計測に混ぜない)
	} else if (m_state == StateId::Chase) {
		if (m_aimView.mode == 1) ++m_smStats.shotTouches;
		else if (m_aimView.mode == 2) ++m_smStats.clearTouches;
		else ++m_smStats.plainTouches;
		m_hitSpeedPending = 2;
	}
}

void BotAI::NoteHitSpeed(float speed)
{
	if (speed < 0.0f) { m_hitSpeedPending = 0; return; }
	if (m_hitSpeedPending == 1) { m_smStats.flipSpeedSum += speed; ++m_smStats.flipSpeedCount; }
	else if (m_hitSpeedPending == 2) { m_smStats.hitSpeedSum += speed; ++m_smStats.hitSpeedCount; }
	m_hitSpeedPending = 0;
}

void BotAI::NoteGoalAgainst()
{
	if (m_saveOpen) { ++m_smStats.saveConceded; m_saveOpen = false; }
}

BotAI::OverlayOptions& BotAI::Overlay()
{
	static OverlayOptions s_options;
	return s_options;
}

BotAI::StateId BotAI::GetStateId() const
{
	if (m_lastBrain == Brain::StateMachine && m_reverseRemaining > 0.0f) return StateId::StallRecovery;
	return m_state;
}

bool BotAI::IsChasingForStats() const
{
	if (m_lastBrain == Brain::Classic) return m_classicAttack;
	return m_state == StateId::Chase || m_state == StateId::Kickoff;
}

BotAI::StateId BotAI::ProposeState(const BotContext& ctx, Reason& reason, float& value) const
{
	const BotTeamCoordinator::CarPlan& plan = ctx.team.Plan(ctx.slot);
	const float myEta = plan.intercept.eta;
	value = 0.0f;
	// キックオフの間: チームで一番早い1台だけがキックオフへ、ほかは戻る。
	const bool kickoffNow = ctx.world.kickoffAge >= 0.0f && !ctx.world.ballTouchedSinceKickoff && ctx.world.kickoffAge < ctx.p.kickoffMaxSeconds;
	if (kickoffNow) {
		if (plan.kickoffTaker) { reason = Reason::KickoffStart; return StateId::Kickoff; }
		// 段階F: キックオフに行かない車(2v2・3v3)は、寄り道が KickoffPadDetourSeconds 以下のパッドを取ってから戻る(取るかパッドが消えたら戻る)。
		if (m_state == StateId::BoostPickup && m_reason == Reason::KickoffPad) {
			const bool picked = ctx.car.GetBoostAmount() > m_padBoostAtEnter + 1.0f;
			const bool gone = m_padTarget < 0 || !ctx.world.pads || !ctx.world.pads->GetPad(m_padTarget).active;
			if (!picked && !gone) { reason = m_reason; value = m_reasonValue; return StateId::BoostPickup; }
			reason = picked ? Reason::BoostPicked : Reason::PadGone;
			return (ctx.world.teamSize > 1 && plan.role == 1) ? StateId::Support : StateId::Retreat;	// stage G: the 2nd goes to pick up the ball
		}
		if (m_state != StateId::BoostPickup && ctx.world.teamSize > 1 && ctx.p.kickoffPadDetourSeconds > 0.0f && m_padCheckCooldown <= 0.0f
			&& ctx.world.pads && ctx.world.vsBot && !ctx.car.IsUnlimitedBoost() && ctx.car.GetBoostAmount() < 99.0f) {
			m_padCheckCooldown = 0.25f;
			float detour = 0.0f;
			if (FindPad(ctx, ComputeDefendPoint(ctx), detour) >= 0 && detour <= ctx.p.kickoffPadDetourSeconds) { reason = Reason::KickoffPad; value = detour; return StateId::BoostPickup; }
		}
		reason = Reason::KickoffNotTaker;
		return (ctx.world.teamSize > 1 && plan.role == 1) ? StateId::Support : StateId::Retreat;	// stage G: the 2nd goes to pick up the ball
	}
	const float oppBest = ctx.team.BestEtaOfTeam(1 - ctx.teamIndex, -1);
	const float mateBest = ctx.team.BestEtaOfTeam(ctx.teamIndex, ctx.slot);
	// 段階C2: ジャンプで迎撃。跳んだ後は、着地する(押して0.3秒より後に走れる状態に戻る)か2.5秒たつまで出ない。
	// 跳ぶ前は、追う役で迎撃点がジャンプで届く点のあいだだけいる。入るのは、追う役で迎撃点がジャンプで届く点、跳ぶ時刻まで1.5秒以内、着地後の待ちが済み、走れるとき。
	// (段階D2: セーブ役は、迎撃点の代わりにセーブの止める点を読む=BotTeamCoordinator::ActiveIntercept)
	const BotDrive::Intercept& aic = BotTeamCoordinator::ActiveIntercept(plan);
	if (m_state == StateId::JumpIntercept) {
		if (m_jumpPressed) {
			if (!(m_jumpSincePress > 0.3f && ctx.car.CanDrive()) && m_jumpSincePress < 2.5f) { reason = m_reason; value = m_reasonValue; return StateId::JumpIntercept; }
		} else if (plan.chaser && aic.valid && aic.jump) {
			reason = m_reason; value = m_reasonValue; return StateId::JumpIntercept;
		}
	} else if (plan.chaser && aic.valid && aic.jump && m_jumpCooldown <= 0.0f && ctx.car.CanDrive()
		&& aic.ballTime - aic.riseSeconds <= 1.5f) {
		reason = plan.saver ? Reason::SaveJump : Reason::JumpChosen; value = aic.point.y; return StateId::JumpIntercept;
	}
	// 段階E2: フリップで打つ。押した後は、着地する(押して0.3秒より後に走れる状態に戻る)か2.0秒たつまで出ない。
	// 入るのは、追うでシュート・クリアの当て方のとき、今1回目を押せば表の時刻にボールに当たるフレームだけ(条件は FlipAllowed)。
	if (m_state == StateId::FlipShot) {
		if (!(m_flipSince > 0.3f && ctx.car.CanDrive()) && m_flipSince < 2.0f) { reason = m_reason; value = m_reasonValue; return StateId::FlipShot; }
	} else if (FlipAllowed(ctx, plan, oppBest)) {
		reason = Reason::FlipChosen; value = Flat(ctx.car.GetVelocity()).Length(); return StateId::FlipShot;
	}
	// 段階D2: セーブ(追う・構える・シャドー・戻る・ブースト取りより先。立て直し・詰まりの回復・キックオフよりは後)。
	if (plan.saver) {
		if (m_state == StateId::Save) { reason = m_reason; value = m_reasonValue; return StateId::Save; }
		const BotTeamCoordinator::Threat& th = ctx.team.ThreatOf(ctx.teamIndex);
		if (plan.save.mode == 3) { reason = Reason::SaveBlock; }
		else if (th.kind == 2) { reason = Reason::SaveNearPost; }
		else { reason = Reason::SaveThreat; }
		value = th.time;
		return StateId::Save;
	}
	// 段階「壁」: 追う役で迎撃点が壁の点なら壁で打つ(壁から降りた後の待ちの間は入らない。迎撃点が壁でなくなったらすぐ抜ける)。
	if (plan.chaser && !plan.saver && plan.intercept.valid && plan.intercept.wall && m_wallCooldown <= 0.0f && (ctx.car.CanDrive() || m_state == StateId::WallHit)) {
		if (m_state == StateId::WallHit) { reason = m_reason; value = m_reasonValue; }
		else { reason = Reason::WallChosen; value = plan.intercept.point.y; }
		return StateId::WallHit;
	}
	if (plan.chaser) {
		if (m_state == StateId::Save) { reason = Reason::SaveDone; return StateId::Chase; }
		if (m_state == StateId::WallHit) { reason = Reason::WallLeft; return StateId::Chase; }
		if (plan.challenge) { reason = Reason::PossessionLost; }
		else if (plan.danger) { reason = Reason::GoalDanger; value = (oppBest < 1e8f) ? oppBest - myEta : 0.0f; }
		else if (ctx.world.teamSize > 1) { reason = Reason::TeamFastest; value = (mateBest < 1e8f) ? mateBest - myEta : 0.0f; }
		else { reason = Reason::FasterThanOpponent; value = (oppBest < 1e8f) ? oppBest - myEta : 0.0f; }
		return StateId::Chase;
	}
	// 追う役ではない。まず、ブースト取りを除いた「いるべき状態」を決める(段階C1):
	//   構える・シャドーの役の1台: ボールが自陣へ ShadowApproachSpeed より速く向かってくる → シャドー、相手がボールを持っている → 構える。
	//   それ以外 → 戻る(周回)。
	const int team = ctx.teamIndex;
	StateId base = StateId::Retreat;
	Reason baseReason = Reason::None;
	float baseValue = 0.0f;
	if (plan.shadowRole) {
		const float approach = ctx.team.BallApproachSpeed(team);
		const float thr = (m_state == StateId::Shadow) ? ctx.p.shadowApproachSpeed - 1.0f : ctx.p.shadowApproachSpeed;
		if (approach > thr) { base = StateId::Shadow; baseReason = Reason::BallApproach; baseValue = approach; }
		else if (ctx.team.OpponentPossesses(team)) { base = StateId::Ready; baseReason = Reason::OpponentPossess; }
	}
	// 段階G(2v2・3v3): 1番手を外れた直後は下がる(着くか、係が下がるをやめるまで)。2番手は影響マップの立つ位置で備える。3番手は戻る(守る位置=立つ位置)。
	if (base == StateId::Retreat && ctx.world.teamSize > 1) {
		if (plan.rotateBack && !m_rotateReached) { base = StateId::Rotate; baseReason = Reason::RotateBack; }
		else if (plan.role == 1) { base = StateId::Support; baseReason = Reason::SupportRole; }
	}
	if (m_state == StateId::Rotate && base != StateId::Rotate && (m_rotateReached || !plan.rotateBack)) { baseReason = Reason::RotateDone; }
	if (base == StateId::Retreat) {
		if (ctx.world.teamSize > 1) { baseReason = Reason::TeammateFaster; baseValue = myEta - mateBest; }
		else { baseReason = Reason::OpponentFaster; baseValue = myEta - oppBest; }
	}
	if (m_state == base) { baseReason = m_reason; baseValue = m_reasonValue; }	// 同じ状態のまま: 入ったときの理由を残す
	if (m_state == StateId::Save) { baseReason = Reason::SaveDone; baseValue = 0.0f; }	// 段階D2: セーブから抜ける

	if (m_state == StateId::BoostPickup) {
		const bool picked = ctx.car.GetBoostAmount() > m_padBoostAtEnter + 1.0f;
		const bool gone = m_padTarget < 0 || !ctx.world.pads || !ctx.world.pads->GetPad(m_padTarget).active;
		if (picked) { reason = Reason::BoostPicked; value = ctx.car.GetBoostAmount(); return base; }
		if (gone) { reason = Reason::PadGone; return base; }
		reason = m_reason; value = m_reasonValue; return StateId::BoostPickup;
	}
	// ブースト取りに入る: 戻るでは残量 < BoostPickupBelow で寄り道 ≦ BoostDetourSeconds、構えるでは満タンでなければ寄り道 ≦ ReadyPadDetourSeconds。
	const bool padFromRetreat = (m_state == StateId::Retreat && base == StateId::Retreat && ctx.car.GetBoostAmount() < ctx.p.boostPickupBelow
		&& !(ctx.world.teamSize >= 3 && plan.role == 2));	// stage G: the 3rd of 3v3 stays back (the car rotating back picks pads on the way)
	const bool padFromReady = ((m_state == StateId::Ready && base == StateId::Ready) || (m_state == StateId::Support && base == StateId::Support)) && ctx.car.GetBoostAmount() < 99.0f;	// stage G: the 2nd too
	if ((padFromRetreat || padFromReady) && m_padCheckCooldown <= 0.0f && ctx.world.pads && ctx.world.vsBot && !ctx.car.IsUnlimitedBoost()) {
		m_padCheckCooldown = 0.25f;
		float detour = 0.0f;
		const Vector3 anchor = (m_state == StateId::Support && plan.supportValid) ? plan.supportSpot : padFromReady ? ComputeGuardPoint(ctx, ctx.p.readyDistance) : ComputeDefendPoint(ctx);
		const float allowed = padFromReady ? ctx.p.readyPadDetourSeconds : ctx.p.boostDetourSeconds;
		if (FindPad(ctx, anchor, detour) >= 0 && detour <= allowed) {
			reason = Reason::BoostLow; value = ctx.car.GetBoostAmount(); return StateId::BoostPickup;
		}
	}
	reason = baseReason; value = baseValue;
	return base;
}

// 段階E2: フリップで打つに入る条件(全部満たすとき)。
//   追う役で、セーブ役でなく、今「追う」で当て方がシュートかクリア(狙いつきの迎撃点)。着地後の待ちが済み、走れて車輪が着いている。
//   前進の速さ ≧ FlipMinSpeed、車の向きと押す向きの差 ≦ FlipMaxAngleDeg。
//   当てる点のボールが自陣ゴールの中央・自陣ゴールラインから FlipOwnGoalDistance より遠い(自陣の近くで空振りしてゴールを空けない)。
//   相手の到達時間が自分より FlipOpponentMargin 以上遅い(ほぼ同時に着く相手がいれば使わない)。
//   今1回目を押せば、表の時刻にボールが車の前の当たる位置に来る(BotDrive::FlipNowMeetsBall。横0.6m、行き過ぎ0.8m まで)。
bool BotAI::FlipAllowed(const BotContext& ctx, const BotTeamCoordinator::CarPlan& plan, float oppBest) const
{
	if (!plan.chaser || plan.saver || m_state != StateId::Chase || m_aimView.mode == 0) return false;
	if (m_jumpCooldown > 0.0f || !ctx.car.CanDrive() || !ctx.car.AreWheelsGrounded()) return false;
	Vector3 fwd = Flat(ctx.car.GetTrueForward());
	const float fl = fwd.Length();
	if (fl < 1e-3f) return false;
	fwd /= fl;
	const float speed = fwd.Dot(Flat(ctx.car.GetVelocity()));
	if (speed < ctx.p.flipMinSpeed || speed < 1.0f) return false;
	if (fwd.Dot(m_aimView.push) < std::cos(ctx.p.flipMaxAngleDeg * 0.0174532925f)) return false;
	const Vector3 b = m_aimView.ballPoint;
	if (Flat(b - ctx.ownGoal).Length() < ctx.p.flipOwnGoalDistance || std::fabs(ctx.ownGoal.z - b.z) < ctx.p.flipOwnGoalDistance) return false;
	if (oppBest < plan.chaseEta + ctx.p.flipOpponentMargin) return false;
	return BotDrive::FlipNowMeetsBall(ctx.team.Prediction(), ctx.car.GetPosition(), ctx.car.GetVelocity(), fwd, ctx.p.flipMaxBallHeight, 0.6f, 0.8f, ctx.dt);
}

void BotAI::ChangeState(StateId next, Reason reason, float value, const BotContext& ctx)
{
	if (next == m_state) return;
	if (BotState* cur = StateObject(m_state)) cur->Exit(*this, ctx);
	if (m_state != StateId::None) ++m_smStats.transitions;
	// 計測用(動きには影響しない): チャレンジ = 相手が離した・ゴールの危機で追うに入った、または構える・シャドーから追うに入った。
	if (next == StateId::Chase && m_state != StateId::JumpIntercept && m_state != StateId::FlipShot && (reason == Reason::PossessionLost || reason == Reason::GoalDanger || m_state == StateId::Ready || m_state == StateId::Shadow)) {
		++m_smStats.challenges; m_inChallenge = true; m_challengeTouched = false;
	} else if (next != StateId::Chase && next != StateId::JumpIntercept && next != StateId::FlipShot) {	// 追うの中のジャンプで迎撃も、チャレンジの続きとして数える
		m_inChallenge = false;
	}
	// 計測用(動きには影響しない): セーブに入った回数。セーブの中のジャンプで迎撃・ジャンプの後のセーブは同じ1回に数える。
	if ((next == StateId::Save || (next == StateId::JumpIntercept && ctx.team.Plan(ctx.slot).saver)) && !m_saveOpen) { ++m_smStats.saves; m_saveOpen = true; m_saveWindow = 0.0f; }
	// 計測用(段階E2): フリップで打つに入った(= 1回目を押す)回数
	if (next == StateId::BoostPickup && reason == Reason::KickoffPad) ++m_smStats.kickoffPads;	// 段階F
	if (next == StateId::WallHit) ++m_smStats.wallEntries;	// 段階「壁」
	if (next == StateId::FlipShot) { ++m_smStats.flips; m_flipTouchWindow = 1.0f; m_flipTouched = false; m_flipAimMode = m_aimView.mode; }
	m_state = next;
	m_stateSeconds = 0.0f;
	m_reason = reason;
	m_reasonValue = value;
	m_reasonAge = 0.0f;
	if (BotState* n = StateObject(next)) n->Enter(*this, ctx);
}

CarInput BotAI::UpdateBrainStateMachine(const Car& botCar, const Vector3& ownGoalPosition, float deltaSeconds)
{
	const float steeringNoise = static_cast<float>(m_rng.uniformReal(-1.0, 1.0)) * m_executionNoise;
	const BotContext ctx{ botCar, *m_world, *m_team, m_sm, m_mySlot, m_teamIndex, ownGoalPosition, Vector3(-ownGoalPosition.x, 0.0f, -ownGoalPosition.z), deltaSeconds, steeringNoise };
	m_stateSeconds += deltaSeconds;
	m_reasonAge += deltaSeconds;
	m_padCheckCooldown -= deltaSeconds;
	m_jumpCooldown = std::max(0.0f, m_jumpCooldown - deltaSeconds);
	m_jumpTouchWindow = std::max(0.0f, m_jumpTouchWindow - deltaSeconds);
	m_flipTouchWindow = std::max(0.0f, m_flipTouchWindow - deltaSeconds);
	m_wallCooldown = std::max(0.0f, m_wallCooldown - deltaSeconds);
	m_wallRecent = (m_state == StateId::WallHit) ? 0.5f : std::max(0.0f, m_wallRecent - deltaSeconds);
	if (!m_team->Plan(m_mySlot).rotateBack) m_rotateReached = false;	// stage G
	// 計測用(段階D2): セーブを続けている間は「予測のゴールの時刻+1秒」まで待ち、その間に失点しなければ止めたと数える。
	if (m_saveOpen) {
		const BotTeamCoordinator::Threat& th = m_team->ThreatOf(m_teamIndex);
		m_saveWindow -= deltaSeconds;
		const bool saving = (m_state == StateId::Save || m_state == StateId::JumpIntercept) && m_team->Plan(m_mySlot).saver;
		if (saving && th.active) m_saveWindow = std::max(m_saveWindow, th.time + 1.0f);
		if (m_saveWindow <= 0.0f && !saving) { ++m_smStats.saveStops; m_saveOpen = false; }
	}

	// 割り込み: 立て直し(走れない状態が0.15秒続いたら入り、走れるようになったらすぐ抜ける)。
	m_notDrivingSeconds = botCar.CanDrive() ? 0.0f : m_notDrivingSeconds + deltaSeconds;
	Reason reason = Reason::None;
	float value = 0.0f;
	const StateId candidate = ProposeState(ctx, reason, value);
	const bool jumping = (m_state == StateId::JumpIntercept && m_jumpPressed) || m_state == StateId::FlipShot || (m_state == StateId::Kickoff && m_kickoffFlipFrames > 0);	// stage F: the kickoff flip too	// 跳んでいる間は立て直しに入らない(段階E2: フリップで打つも)
	if (m_notDrivingSeconds > 0.15f && !jumping) {
		if (m_state != StateId::Recover) ChangeState(StateId::Recover, Reason::NotDriving, m_notDrivingSeconds, ctx);
	} else if (m_state == StateId::Recover || m_state == StateId::None) {
		ChangeState(candidate, m_state == StateId::Recover ? Reason::Landed : reason, value, ctx);
	} else if (candidate != m_state) {
		const bool kickoffEdge = (candidate == StateId::Kickoff) || (m_state == StateId::Kickoff)	// キックオフの始まりと終わりは例外
			|| (candidate == StateId::JumpIntercept) || (m_state == StateId::JumpIntercept)	// ジャンプで迎撃の出入りも例外(時刻が大事)
			|| (candidate == StateId::FlipShot) || (m_state == StateId::FlipShot)	// 段階E2: フリップで打つの出入りも例外
			|| (candidate == StateId::WallHit) || (m_state == StateId::WallHit)	// 段階「壁」: 壁で打つの出入りも例外
			|| (candidate == StateId::Save);	// 段階D2: セーブに入るのも例外(時刻が大事)
		if (kickoffEdge || m_stateSeconds >= m_sm.minStateSeconds) {
			if (m_state == StateId::JumpIntercept) { reason = m_jumpPressed ? Reason::JumpLanded : Reason::JumpAborted; }
			if (m_state == StateId::FlipShot) { reason = Reason::FlipLanded; value = 0.0f; }
			if (m_state == StateId::Kickoff && candidate != StateId::Kickoff) {
				reason = ctx.world.ballTouchedSinceKickoff ? Reason::BallTouched : Reason::KickoffTimeout;
			}
			ChangeState(candidate, reason, value, ctx);
		}
	}

	CarInput input{};
	if (BotState* s = StateObject(m_state)) input = s->Execute(*this, ctx);
	const bool wasStalling = m_reverseRemaining > 0.0f;
	if (!jumping) ApplyStallRecovery(botCar, botCar.GetPosition(), deltaSeconds, input);
	const bool stalling = m_reverseRemaining > 0.0f;
	if (stalling != wasStalling) { m_reason = stalling ? Reason::StallStart : Reason::StallEnd; m_reasonValue = 0.0f; m_reasonAge = 0.0f; }
	const StateId shown = GetStateId();
	if (shown != StateId::None) m_smStats.stateSeconds[static_cast<int>(shown)] += deltaSeconds;
	if (shown == StateId::Chase) {
		if (m_aimView.mode == 1) m_smStats.shotSeconds += deltaSeconds;
		else if (m_aimView.mode == 2) m_smStats.clearSeconds += deltaSeconds;
	}
	return input;
}
