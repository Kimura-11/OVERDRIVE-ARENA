#include "BotTeam.h"
#include <algorithm>
#include <chrono>
#include <cmath>

namespace {
	constexpr float kContactDistance = 1.0f;	// 車の中心がボールの中心からこれだけ手前に来れば当たるとみなす(見積もり用)

	BotDrive::ArrivalQuery QueryOf(const BotCarView& c)
	{
		BotDrive::ArrivalQuery q;
		q.position = c.position;
		q.forward = c.forward;
		q.velocity = c.velocity;
		q.yawRate = c.yawRate;
		q.boostAmount = c.boost;
		q.unlimitedBoost = c.unlimitedBoost;
		return q;
	}

	// 段階D2: 予測が外れやすい跳ね返り(床→壁・壁→天井のカーブ、四隅の面取り、ゴールの口の縁。handoff 08 の22.5.2)。
	bool IsUncertainBounce(const BotDrive::PredictBounce& b)
	{
		using S = BotDrive::BounceSurface;
		if (b.surface == S::FloorCurve || b.surface == S::CeilingCurve || b.surface == S::GoalRim) return true;
		if (b.surface == S::Wall) return std::fabs(b.normal.x) > 0.2f && std::fabs(b.normal.z) > 0.2f;	// 面取りの壁(斜めの面)
		return false;
	}

	Vector3 FlatV(const Vector3& v) { return Vector3(v.x, 0.0f, v.z); }

	// 段階D2: 1台のセーブの計画。予測の点を時刻の早い順に見て、ボールより threat.time 以前で、届く高さ(地上・ジャンプ)で、
	// 車が「その点の時刻 − saveArriveMargin」までに目標へ着ける最初の点を止める点にする。
	//   前から(車がボールより自陣ゴール側): 目標=止める点の自陣ゴール側(地上)/止める点の真下(ジャンプ)。
	//   後ろ・横から: 目標=ボールの通り道から車の側へ saveSideOffset、自陣ゴール側へ1m ずらした点(追い越す)。ジャンプの点は使わない。
	// どこにも間に合わなければ最後の手段: ゴールラインの saveBlockDepth 手前の、ボールがラインに来る x(床がゴールの中まで平らな範囲の1m 内側に収める)。
	BotTeamCoordinator::CarPlan::Save ComputeSave(const BotCarView& car, const BotDrive::BallPrediction& pr, const BotTeamCoordinator::Threat& th,
		int ownSide, const BotDrive::ArenaShape& a, const BotSmParams& p, float contactDistance, bool wasValid)
	{
		BotTeamCoordinator::CarPlan::Save s;
		const float zs = (ownSide == 0) ? -1.0f : 1.0f;
		const Vector3 goal(0.0f, 0.0f, zs * a.halfDepth);
		const BotDrive::ArrivalQuery base = QueryOf(car);
		const Vector3 carFlat = FlatV(car.position);
		// 車が今のボールより自陣ゴール側へ1m 以上前に出ているか(追い越した後)。
		bool carAhead = false;
		if (pr.count > 0) {
			Vector3 u0 = FlatV(goal - pr.pos[0]);
			const float l0 = u0.Length();
			if (l0 > 1e-3f) { u0 /= l0; const Vector3 d0 = carFlat - FlatV(pr.pos[0]); carAhead = d0.x * u0.x + d0.z * u0.z > 1.0f; }
		}
		// b・t・clr = 調べる点(予測の点か、点のあいだを直線で補った点)。i = その点の次の予測の点の番号。relaxed = ヒステリシスの緩い条件で調べる。
		auto tryPoint = [&](const Vector3& b, float t, float clr, int i, bool relaxed, BotTeamCoordinator::CarPlan::Save& out) -> bool {
			if (t > th.time + 1e-3f) return false;
			if (b.y > BotDrive::kJumpReachHeight) return false;
			const bool jump = b.y > BotDrive::kGroundReachHeight;
			const float rise = jump ? BotDrive::JumpRiseSeconds(b.y) : 0.0f;
			if (jump && (rise < 0.0f || t < rise)) return false;
			// 壁からの距離: 自陣ゴールの口の正面(|x| < ゴールの半幅)では奥の壁からの距離を数えない(段階D の2.6m の扱いを見直した)。
			if (clr < BotDrive::kWallClearance) {
				const bool mouthFront = std::fabs(b.x) < a.goalHalfWidth && b.z * zs > 0.0f && (a.halfWidth - std::fabs(b.x)) >= BotDrive::kWallClearance;
				if (!mouthFront) return false;
			}
			const Vector3 bf = FlatV(b);
			Vector3 u = FlatV(goal - b);
			const float ul = u.Length();
			if (ul < 1e-3f) return false;
			u /= ul;
			const Vector3 d = carFlat - bf;
			const bool front = d.x * u.x + d.z * u.z > 0.0f;
			Vector3 etaTarget, drive;
			int mode;
			if (front) {
				mode = 1;
				const float cd = jump ? 0.3f : contactDistance;
				const float dist = d.Length();
				const float reach = std::max(0.0f, dist - cd);
				etaTarget = (dist > 1e-3f) ? carFlat - d * (reach / dist) : bf;
				drive = jump ? bf : bf + u * 0.5f;
				// 段階E1: 地上では当てる点を横へ saveDeflectOffset ずらし、ボールを近い側の横の壁の方へ弾く(自陣ゴールの口から外れる向き)。
				// 車の向き h ≒ 自陣ゴールから離れる向き(-u)。ボールが車の中心線の右にあれば右へ飛ぶ(bot_hit_table.ps1)ので、
				// 右へ弾きたいときは車の中心線をボールの左へずらす。
				if (!jump && p.saveDeflectOffset > 0.0f) {
					const Vector3 hd = -u;
					const Vector3 right(hd.z, 0.0f, -hd.x);
					const float sx = (bf.x >= 0.0f) ? 1.0f : -1.0f;
					const float side = (right.x * sx > 0.0f) ? 1.0f : -1.0f;	// +1: 車から見て右へ弾く
					drive -= right * (side * p.saveDeflectOffset);
				}
			} else if (carAhead && !jump) {
				// 追い越した後: 止める点(ボールの通り道の上、車より自陣ゴール側)へ行って止まり、ボールの方を向いて待つ。
				mode = 4;
				etaTarget = bf;
				drive = bf;
			} else {
				if (jump) return false;
				mode = 2;
				Vector3 n(u.z, 0.0f, -u.x);
				if (d.x * n.x + d.z * n.z < 0.0f) n = -n;
				etaTarget = bf + n * p.saveSideOffset + u * 1.0f;
				drive = etaTarget;
			}
			float arrive = 23.0f;
			if (mode == 2) {
				// 追い越し: 横の点にはボールと同じくらいの速さで着く(全速で抜くと止まれずにゴールの中まで行ってしまうため)。
				const int j = std::min(i, pr.count - 1);
				const int k = std::max(0, j - 1);
				const float span = static_cast<float>(j - k) * pr.step;
				arrive = (span > 1e-4f) ? std::max(2.0f, FlatV(pr.pos[j] - pr.pos[k]).Length() / span) : 2.0f;
			}
			// 車の目標は平らな床の内側へ寄せる(ゴールの口の正面ではゴールの中へも少し入れる)。
			const float zLimit = (std::fabs(drive.x) < a.goalHalfWidth - a.goalBottomRadius) ? a.halfDepth - 0.5f : a.halfDepth - a.floorRampRadius;
			drive.z = std::clamp(drive.z, -zLimit, zLimit);
			etaTarget.z = std::clamp(etaTarget.z, -zLimit, zLimit);
			// ヒステリシス: ふつうはボールより saveArriveMargin 早く着く点だけを選ぶ。前のフレームに止める点があって、早く着く点が1つも
			// 無いときだけ(2回目の調べ)、ボールより saveArriveMargin 遅れて着く点まで許す(間に合う・間に合わないが1フレームごとに
			// 入れ替わって、目標が止める点と最後の手段のあいだで行き来するのを防ぐ)。以前は前のフレームに点があると最初から緩い条件で
			// 調べていたので、ボールより遅れて着く手前の点を選び、いつも少し間に合わなかった。
			const float limit = relaxed ? t + p.saveArriveMargin : t - p.saveArriveMargin;
			if (limit <= 0.0f) return false;
			if ((etaTarget - carFlat).Length() / 23.0f > limit + 1e-3f) return false;
			BotDrive::ArrivalQuery q = base;
			q.target = etaTarget;
			const float eta = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::Magnitude).total;
			if (eta > limit) return false;
			out.mode = mode;
			out.driveTarget = drive;
			out.arriveSpeed = arrive;
			out.eta = eta;
			out.intercept.valid = true;
			out.intercept.index = i;
			out.intercept.ballTime = t;
			out.intercept.eta = eta;
			out.intercept.point = b;
			out.intercept.jump = jump;
			out.intercept.riseSeconds = rise;
			return true;
		};
		// 予測の点を1点ずつ調べる(FindIntercept の「4点おきに調べてから手前を詰める」は、間に合う区間が短いと見落とす。
		// セーブでは、ボールが車の前を通り過ぎるまでの短い区間だけ間に合うことが多いので、全部の点を調べる。危険のあるときだけ動く)。
		// さらに点のあいだも kSaveSubSteps に分けて直線で補って調べ、最後の点からゴールラインを越える点(goalPos)までも同じに調べる。
		// 予測の点は0.1秒(ボールが速いと1m 以上)おきなので、ボールが届く高さにいる短い区間(ゴールライン際で落ちてくるボールなど)が
		// 点のあいだに入ると、フレームごとに止める点が見つかったり見つからなかったりして、状態が行き来した。0.1秒のあいだの放物線と
		// 直線の差は重力6.5で約0.8cm。
		constexpr int kSaveSubSteps = 4;
		const bool hasGoalEnd = pr.goalTime > 0.0f && pr.count > 0 && pr.goalTime > static_cast<float>(pr.count - 1) * pr.step + 1e-4f;
		auto scan = [&](bool relaxed, BotTeamCoordinator::CarPlan::Save& out) -> bool {
			for (int i = 1; i < pr.count + (hasGoalEnd ? 1 : 0); ++i) {
				const bool goalEnd = (i == pr.count);
				const Vector3& a0 = pr.pos[i - 1];
				const Vector3& a1 = goalEnd ? pr.goalPos : pr.pos[i];
				const float t0 = static_cast<float>(i - 1) * pr.step;
				const float t1 = goalEnd ? pr.goalTime : static_cast<float>(i) * pr.step;
				const float c0 = pr.clearance[i - 1];
				const float c1 = goalEnd ? pr.clearance[i - 1] : pr.clearance[i];
				// ゴールラインの上の点そのものは選ばない(線を越える瞬間なので、止めても入る)。最後の区間は手前の 3/4 まで。
				const int subs = goalEnd ? kSaveSubSteps - 1 : kSaveSubSteps;
				for (int k = 1; k <= subs; ++k) {
					const float f = static_cast<float>(k) / static_cast<float>(kSaveSubSteps);
					const Vector3 b = a0 + (a1 - a0) * f;
					const float t = t0 + (t1 - t0) * f;
					const float clr = c0 + (c1 - c0) * f;
					if (tryPoint(b, t, clr, goalEnd ? pr.count - 1 : i, relaxed, out)) return true;
				}
			}
			return false;
		};
		{
			BotTeamCoordinator::CarPlan::Save c;
			if (scan(false, c)) return c;
			if (wasValid && scan(true, c)) return c;
		}
		// 最後の手段: ゴールラインの手前で塞ぐ。
		s.mode = 3;
		const float xLimit = std::max(0.0f, a.goalHalfWidth - a.goalBottomRadius - 1.0f);
		s.driveTarget = Vector3(std::clamp(th.pos.x, -xLimit, xLimit), 0.0f, zs * (a.halfDepth - p.saveBlockDepth));
		// 車が今のボールより相手ゴール側(後ろ)にいて、ボールの通り道の近くなら、塞ぐ位置へまっすぐ向かうとボールを押し込むので、
		// 先にボールの横(車の側へ saveSideOffset)を通る点へ向かう(前から・追い越しと同じ考え方)。
		if (pr.count > 0) {
			const Vector3 bn = FlatV(pr.pos[0]);
			Vector3 u = FlatV(goal - bn);
			const float ul = u.Length();
			if (ul > 1e-3f) {
				u /= ul;
				const Vector3 d = carFlat - bn;
				Vector3 n(u.z, 0.0f, -u.x);
				float side = d.x * n.x + d.z * n.z;
				if (side < 0.0f) { n = -n; side = -side; }
				if (d.x * u.x + d.z * u.z < 0.0f && side < p.saveSideOffset) { s.driveTarget = bn + n * p.saveSideOffset + u * 1.0f; s.detour = true; }
			}
		}
		BotDrive::ArrivalQuery q = base;
		q.target = s.driveTarget;
		s.eta = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::Magnitude).total;
		s.intercept.valid = false;
		// 塞ぐ位置に着いていて、ボールがジャンプで届く高さでラインの近くに来るなら、その点をジャンプの点にする(ジャンプで迎撃の状態に任せる)。
		if ((FlatV(car.position) - s.driveTarget).Length() < 2.5f) {
			for (int i = pr.count - 1; i >= 1; --i) {
				const Vector3& b = pr.pos[i];
				const float t = static_cast<float>(i) * pr.step;
				if (t > th.time + 1e-3f) continue;
				if (std::fabs(b.z) < a.halfDepth - p.saveBlockDepth - 3.0f) break;
				if (b.y <= BotDrive::kGroundReachHeight || b.y > BotDrive::kJumpReachHeight) continue;
				const float rise = BotDrive::JumpRiseSeconds(b.y);
				if (rise < 0.0f || t < rise) continue;
				s.intercept.valid = true;
				s.intercept.index = i;
				s.intercept.ballTime = t;
				s.intercept.eta = s.eta;
				s.intercept.point = b;
				s.intercept.jump = true;
				s.intercept.riseSeconds = rise;
				break;
			}
		}
		return s;
	}
}

void BotTeamCoordinator::Reset()
{
	ResetForKickoff();
	m_stats = Stats{};
}

void BotTeamCoordinator::ResetForKickoff()
{
	m_history.clear();
	m_time = 0.0;
	// 2026-12-11: m_frame chooses which cars recompute the intercept on this frame (every other frame). Not resetting it made the
	// results depend on how long the previous kickoff ran. The perceived ball, prediction and teams are rebuilt every frame (reset to be safe).
	m_frame = 0;
	m_aimTurn = 0;
	m_perceivedPos = Vector3{};
	m_perceivedVel = Vector3{};
	m_prediction = BotDrive::BallPrediction{};
	for (int& t : m_teamOf) t = -1;
	m_chaser[0] = m_chaser[1] = -1;
	m_chaserHeld[0] = m_chaserHeld[1] = 0.0f;
	m_inKickoff = false;
	m_kickoffTaker[0] = m_kickoffTaker[1] = -1;
	m_danger[0] = m_danger[1] = false;
	for (float& t : m_possessOn) t = 0.0f;
	m_possessOff = 0.0f;
	m_owner = -1;
	m_challengeTimer[0] = m_challengeTimer[1] = 0.0f;
	m_approach[0] = m_approach[1] = 0.0f;
	m_threat[0] = m_threat[1] = Threat{};
	m_threatOff[0] = m_threatOff[1] = 0.0f;
	m_saverHeld[0] = m_saverHeld[1] = 0.0f;
	for (bool& v : m_saveWasValid) v = false;
	for (BotDrive::AimedHit& a : m_aimMemory) a = BotDrive::AimedHit{};
	for (float& a : m_aimMemoryAge) a = 0.0f;
	for (CarPlan& p : m_plans) p = CarPlan{};
	for (bool& h : m_hasPlan) h = false;
	// stage G: the influence map layers (the grid itself is kept)
	for (bool& h : m_mapHas) h = false;
	for (int& t : m_mapTeam) t = -1;
	m_mapTurn = 0;
	m_mapChunk = 0;
	m_mapWorkSlot = -1;
	// stage G: rotation
	m_orderCount[0] = m_orderCount[1] = 0;
	for (int s = 0; s < BotWorldView::kMaxCars; ++s) { m_role[s] = -1; m_rotateTimer[s] = 0.0f; m_touchRotate[s] = 0.0f; m_spotTimer[s] = 0.0f; m_spotIdx[s] = -1; }
	m_lastTouchCount = -1;
	m_dangerLevel[0] = m_dangerLevel[1] = 0.0f;
}

void BotTeamCoordinator::Perceive(const BotWorldView& world, float reactionDelay)
{
	m_time += world.deltaSeconds;
	m_history.push_back({ m_time, world.ballPosition, world.ballVelocity });
	const double target = m_time - std::max(0.0f, reactionDelay);
	while (m_history.size() > 1 && m_history[1].time <= target) m_history.pop_front();
	if (m_history.size() < 2 || target <= m_history.front().time) {
		m_perceivedPos = m_history.front().pos;
		m_perceivedVel = m_history.front().vel;
		return;
	}
	const Sample& a = m_history[0];
	const Sample& b = m_history[1];
	const double span = b.time - a.time;
	const float t = (span > 1e-6) ? static_cast<float>(std::clamp((target - a.time) / span, 0.0, 1.0)) : 0.0f;
	m_perceivedPos = Vector3::Lerp(a.pos, b.pos, t);
	m_perceivedVel = Vector3::Lerp(a.vel, b.vel, t);
}

float BotTeamCoordinator::BestEtaOfTeam(int team, int excludeSlot) const
{
	float best = 1e9f;
	(void)team;
	for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
		if (s == excludeSlot) continue;
		if (m_teamOf[s] != team) continue;
		best = std::min(best, m_plans[s].chaseEta);
	}
	return best;
}

void BotTeamCoordinator::UpdateSave(const BotWorldView& world, const BotSmParams& params)
{
	const BotDrive::BallPrediction& pr = m_prediction;
	const BotDrive::ArenaShape& a = world.arena;
	const float dt = world.deltaSeconds;
	for (int team = 0; team < 2; ++team) {
		const int ownSide = (world.ownGoal[team].z < 0.0f) ? 0 : 1;
		const float zs = (ownSide == 0) ? -1.0f : 1.0f;
		// ---- 危険の判定 ----
		bool raw = false;
		int kind = 0;
		float time = 0.0f;
		Vector3 pos{};
		float uncertain = -1.0f;
		if (pr.goalSide == ownSide && pr.goalTime >= 0.0f && pr.goalTime <= params.saveHorizonSeconds) {
			for (int b = 0; b < pr.bounceCount; ++b) {
				if (pr.bounces[b].time < pr.goalTime && IsUncertainBounce(pr.bounces[b])) uncertain = pr.bounces[b].time;
			}
			if (uncertain < 0.0f || pr.goalTime - uncertain <= params.saveUncertainSeconds) {
				raw = true; kind = 1; time = pr.goalTime; pos = pr.goalPos;
			}
		}
		if (!raw) {
			// ポストに近い: 予測が自陣の奥の壁の近くで、ゴールの口の縁で跳ね返る、または口から savePostMargin 以内で跳ね返る(ポストは予測が外れやすいので守る側に倒す)。
			for (int b = 0; b < pr.bounceCount; ++b) {
				const BotDrive::PredictBounce& pb = pr.bounces[b];
				if (pb.time > params.saveHorizonSeconds) break;
				if (pb.pos.z * zs <= 0.0f || std::fabs(pb.pos.z) < a.halfDepth - a.floorRampRadius - 1.0f) continue;
				if (pb.surface == BotDrive::BounceSurface::Floor || pb.surface == BotDrive::BounceSurface::Ceiling) continue;
				const bool rim = pb.surface == BotDrive::BounceSurface::GoalRim;
				const bool closeToMouth = std::fabs(pb.pos.x) <= a.goalHalfWidth + params.savePostMargin && pb.pos.y <= a.goalHeight + params.savePostMargin;
				if (rim || closeToMouth) { raw = true; kind = 2; time = pb.time; pos = pb.pos; break; }
			}
		}
		Threat& th = m_threat[team];
		if (raw) {
			if (!th.active) { ++m_stats.threats[team]; th.saver = -1; }
			th.active = true; th.kind = kind; th.time = time; th.pos = pos; th.uncertainBounceTime = uncertain;
			m_threatOff[team] = 0.0f;
		} else if (th.active) {
			m_threatOff[team] += dt;
			th.time = std::max(0.0f, th.time - dt);
			if (m_threatOff[team] >= params.saveReleaseSeconds) { th = Threat{}; m_threatOff[team] = 0.0f; }
		}
		if (!th.active) {
			th.saver = -1;
			for (int s = 0; s < world.carCount; ++s) if (m_teamOf[s] == team) m_saveWasValid[s] = false;
			continue;
		}
		// ---- 各車のセーブの計画とセーブ役 ----
		int best = -1;
		bool bestValid = false;
		for (int s = 0; s < world.carCount; ++s) {
			if (m_teamOf[s] != team) continue;
			m_plans[s].save = ComputeSave(world.cars[s], pr, th, ownSide, a, params, kContactDistance, m_saveWasValid[s]);
			const bool v = m_plans[s].save.mode == 1 || m_plans[s].save.mode == 2 || m_plans[s].save.mode == 4;
			m_saveWasValid[s] = v;
			if (best < 0 || (v && !bestValid) || (v == bestValid && m_plans[s].save.eta < m_plans[best].save.eta)) { best = s; bestValid = v; }
		}
		m_saverHeld[team] += dt;
		int cur = th.saver;
		if (cur >= 0 && (cur >= world.carCount || m_teamOf[cur] != team)) cur = -1;
		if (best >= 0) {
			if (cur < 0) { cur = best; m_saverHeld[team] = 0.0f; ++m_stats.saverChanges[team]; }
			else if (best != cur) {
				const bool curValid = m_plans[cur].save.mode == 1 || m_plans[cur].save.mode == 2 || m_plans[cur].save.mode == 4;
				const bool better = (bestValid && !curValid)
					|| (bestValid == curValid && m_plans[best].save.eta < m_plans[cur].save.eta - params.chaseMarginSeconds && m_saverHeld[team] >= params.minStateSeconds);
				if (better) { cur = best; m_saverHeld[team] = 0.0f; ++m_stats.saverChanges[team]; }
			}
		}
		th.saver = cur;
		if (cur < 0) continue;
		// セーブ役はそのチームの追う役(ボールへ向かうのはチームで1台)。
		if (m_chaser[team] != cur) { m_chaser[team] = cur; m_chaserHeld[team] = 0.0f; ++m_stats.chaserChanges[team]; }
		for (int s = 0; s < world.carCount; ++s) {
			if (m_teamOf[s] != team) continue;
			m_plans[s].chaser = (s == cur);
			if (s != cur) { m_plans[s].danger = false; m_plans[s].challenge = false; }
		}
		m_plans[cur].saver = true;
	}
}

void BotTeamCoordinator::NoteChasers(int team, int count, float dt)
{
	if (team < 0 || team > 1) return;
	if (count >= 2) m_stats.chaseOverlapSeconds[team] += dt;
}

void BotTeamCoordinator::Update(const BotWorldView& world, const BotSmParams& params, float reactionDelay)
{
	const auto t0 = std::chrono::steady_clock::now();
	++m_frame;
	Perceive(world, reactionDelay);
	BotDrive::PredictBall(m_perceivedPos, m_perceivedVel, world.ballRadius, params.predictSeconds, params.predictStep, world.arena, m_prediction);
	{
		// 段階D: 予測だけの時間(計測用)
		const double pus = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
		m_stats.maxPredictMicroseconds = std::max(m_stats.maxPredictMicroseconds, pus);
		m_stats.totalPredictMicroseconds += pus;
	}
	// stage G: part timers (measurement only)
	double part[Stats::kParts] = {};
	int interceptsThisFrame = 0;
	auto since = [](std::chrono::steady_clock::time_point a) { return std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - a).count(); };
	part[0] = since(t0);

	// E1: the aim (FindAimedHit) is heavy, so it is recomputed for one bot car per frame, in turn (3v3: each car every 6 frames = about
	// 0.09 s). On the other frames the times of the last aim are moved forward by dt.
	int aimSlot = -1;
	for (int k = 0; k < BotWorldView::kMaxCars; ++k) {
		const int s = (m_aimTurn + k) % BotWorldView::kMaxCars;
		if (s < world.carCount && world.cars[s].valid && world.cars[s].bot) { aimSlot = s; break; }
	}
	if (aimSlot >= 0) m_aimTurn = (aimSlot + 1) % BotWorldView::kMaxCars;

	for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
		m_teamOf[s] = -1;
		m_plans[s].chaser = false;
		m_plans[s].kickoffTaker = false;
		m_plans[s].supportRank = 0;
		m_plans[s].danger = false;
		m_plans[s].challenge = false;
		m_plans[s].shadowRole = false;
		m_plans[s].saver = false;
		m_plans[s].save = CarPlan::Save{};
		if (s >= world.carCount || !world.cars[s].valid) continue;
		m_teamOf[s] = world.cars[s].team;
		// 計算を軽くするため、迎撃点は1台あたり2フレームに1回だけ計算し直す(車ごとに交互)。計算しないフレームは、前の結果の時刻を dt だけ進める。
		if (!m_hasPlan[s] || ((m_frame + s) & 1) == 0) {
			const auto ti = std::chrono::steady_clock::now();
			const BotDrive::ArrivalQuery q = QueryOf(world.cars[s]);
			if (world.cars[s].bot && params.wallMaxHeight > 0.0f && world.arena.prepared) {
				// 段階「壁」: ボットの車は壁の点も候補にする(自陣の奥の壁は除く)。人の車は今までどおり床だけ
				BotDrive::WallParams wp;
				wp.maxHeight = params.wallMaxHeight;
				wp.excludeGoalSide = (world.ownGoal[world.cars[s].team].z < 0.0f) ? 0 : 1;
				m_plans[s].intercept = BotDrive::FindIntercept(q, m_prediction, kContactDistance, world.arena, wp);
			} else {
				m_plans[s].intercept = BotDrive::FindIntercept(q, m_prediction, kContactDistance);
			}
			m_hasPlan[s] = true;
			part[1] += since(ti);
			++interceptsThisFrame;
		} else {
			BotDrive::Intercept& ic = m_plans[s].intercept;
			ic.eta = std::max(0.0f, ic.eta - world.deltaSeconds);
			ic.ballTime = std::max(0.0f, ic.ballTime - world.deltaSeconds);
		}
		// 段階E1: ボットの車は、回り込みなしの迎撃点から先を探して、狙い(シュート・クリア)つきで間に合う点を求める(1フレームに1台ずつ順番に)。
		// E1: the previous aim (the last valid one, kept for up to 1 s) keeps the goal point / clear direction stable while the car moves.
		if (s == aimSlot) {
			const auto ta = std::chrono::steady_clock::now();
			constexpr float kAimMemorySeconds = 1.0f;
			const BotDrive::AimedHit prevAim = (m_aimMemory[s].valid && m_aimMemoryAge[s] <= kAimMemorySeconds) ? m_aimMemory[s] : BotDrive::AimedHit{};
			const BotDrive::ArrivalQuery q = QueryOf(world.cars[s]);
			const int ownSide = (world.ownGoal[world.cars[s].team].z < 0.0f) ? 0 : 1;
			const BotDrive::Intercept& ic = m_plans[s].intercept;
			const int start = ic.valid ? static_cast<int>(std::lround(ic.ballTime / std::max(1e-3f, m_prediction.step))) : 0;
			m_plans[s].aim = BotDrive::FindAimedHit(q, m_prediction, start, ownSide, world.arena, params.AimParamsOf(), world.ballRadius, &prevAim);
			if (m_plans[s].aim.valid) { m_aimMemory[s] = m_plans[s].aim; m_aimMemoryAge[s] = 0.0f; }
			part[2] += since(ta);
		} else if (!world.cars[s].bot) {
			m_plans[s].aim = BotDrive::AimedHit{};
		} else {
			BotDrive::AimedHit& ah = m_plans[s].aim;
			if (ah.valid) {
				ah.eta = std::max(0.0f, ah.eta - world.deltaSeconds);
				ah.ballTime = std::max(0.0f, ah.ballTime - world.deltaSeconds);
				if (ah.ballTime <= 0.0f) ah = BotDrive::AimedHit{};	// the aimed moment has passed: use the plain intercept until the next turn
			}
		}
		m_aimMemoryAge[s] += world.deltaSeconds;
		m_plans[s].chaseEta = (m_plans[s].aim.valid && !m_plans[s].intercept.wall) ? m_plans[s].aim.eta : m_plans[s].intercept.eta;	// stage wall: a wall intercept uses its own estimate
	}

	// 段階C1: 「相手がボールを持っている」の判定。車とボールが近く(possessDistance)、ボールが浮いておらず(中心2.5m 以下)、
	// 速度の差が小さい(possessRelSpeed)状態が possessHoldSeconds 続いたら「持っている」。外れる状態が同じ秒数続いたら「離した」。
	// 1v1 で相手が離したら、守る側は kChallengeSeconds の間、到達時間に関係なく追う役に入れる(チャレンジ)。
	{
		constexpr float kChallengeSeconds = 1.0f;
		const float dt = world.deltaSeconds;
		int best = -1; float bestD = 1e9f;
		for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
			bool ok = false; float d = 1e9f;
			if (s < world.carCount && world.cars[s].valid) {
				d = (world.cars[s].position - m_perceivedPos).Length();
				const float rel = (world.cars[s].velocity - m_perceivedVel).Length();
				ok = d <= params.possessDistance && m_perceivedPos.y <= 2.5f && rel <= params.possessRelSpeed;
			}
			m_possessOn[s] = ok ? m_possessOn[s] + dt : 0.0f;
			if (s == m_owner) m_possessOff = ok ? 0.0f : m_possessOff + dt;
			if (ok && m_possessOn[s] >= params.possessHoldSeconds && d < bestD) { bestD = d; best = s; }
		}
		const int prev = m_owner;
		if (m_owner >= 0 && m_possessOff >= params.possessHoldSeconds) m_owner = -1;
		if (m_owner < 0 && best >= 0) { m_owner = best; m_possessOff = 0.0f; }
		for (int team = 0; team < 2; ++team) {
			m_challengeTimer[team] = std::max(0.0f, m_challengeTimer[team] - dt);
			const bool hadOpp = prev >= 0 && m_teamOf[prev] >= 0 && m_teamOf[prev] != team;
			if (hadOpp && !OpponentPossesses(team)) m_challengeTimer[team] = kChallengeSeconds;
			Vector3 toGoal(world.ownGoal[team].x - m_perceivedPos.x, 0.0f, world.ownGoal[team].z - m_perceivedPos.z);
			const float len = toGoal.Length();
			m_approach[team] = (len > 1e-3f) ? (m_perceivedVel.x * toGoal.x + m_perceivedVel.z * toGoal.z) / len : 0.0f;
		}
	}

	// キックオフ: 最初のフレームにチームで一番早い1台を決める(そのキックオフの間は変えない)。
	const bool kickoffNow = world.kickoffAge >= 0.0f && !world.ballTouchedSinceKickoff;
	if (kickoffNow && !m_inKickoff) {
		for (int team = 0; team < 2; ++team) {
			int best = -1;
			for (int s = 0; s < world.carCount; ++s) {
				if (m_teamOf[s] != team) continue;
				if (best < 0 || m_plans[s].intercept.eta < m_plans[best].intercept.eta) best = s;
			}
			m_kickoffTaker[team] = best;
		}
	}
	m_inKickoff = kickoffNow;
	if (!kickoffNow) { m_kickoffTaker[0] = m_kickoffTaker[1] = -1; }
	for (int team = 0; team < 2; ++team) {
		if (m_kickoffTaker[team] >= 0) m_plans[m_kickoffTaker[team]].kickoffTaker = true;
	}

	// 追う役
	const float margin = params.chaseMarginSeconds;
	for (int team = 0; team < 2; ++team) {
		m_chaserHeld[team] += world.deltaSeconds;
		int best = -1;
		for (int s = 0; s < world.carCount; ++s) {
			if (m_teamOf[s] != team) continue;
			if (best < 0 || m_plans[s].chaseEta + RotationBias(s, params) < m_plans[best].chaseEta + RotationBias(best, params)) best = s;	// stage G: + the rotation bias
		}
		int cur = m_chaser[team];
		if (cur >= 0 && (cur >= world.carCount || m_teamOf[cur] != team)) cur = -1;
		if (world.teamSize <= 1) continue;	// 1v1 は下で両チームを一緒に決める
		if (best < 0) { cur = -1; }
		else if (cur < 0) { cur = best; m_chaserHeld[team] = 0.0f; ++m_stats.chaserChanges[team]; }
		else if (best != cur && m_plans[best].chaseEta + RotationBias(best, params) < m_plans[cur].chaseEta + RotationBias(cur, params) - margin && m_chaserHeld[team] >= params.minStateSeconds) {
			cur = best; m_chaserHeld[team] = 0.0f; ++m_stats.chaserChanges[team];
		}
		m_chaser[team] = cur;
	}
	if (world.teamSize <= 1) {
		// 1v1: 自分が相手より margin 秒以上早ければ追う役に入り、margin 秒以上遅れたら外れる。両方が外れたままなら早いほうが追う。
		int car[2] = { -1, -1 };
		for (int s = 0; s < world.carCount; ++s) if (m_teamOf[s] == 0 || m_teamOf[s] == 1) car[m_teamOf[s]] = s;
		if (car[0] >= 0 && car[1] >= 0) {
			const float eta[2] = { m_plans[car[0]].chaseEta, m_plans[car[1]].chaseEta };
			bool chasing[2] = { m_chaser[0] >= 0, m_chaser[1] >= 0 };
			bool next[2];
			for (int team = 0; team < 2; ++team) {
				const float mine = eta[team];
				const float theirs = eta[1 - team];
				const bool canLeave = m_chaserHeld[team] >= params.minStateSeconds;
				if (!chasing[team]) next[team] = (mine < theirs - margin) && canLeave;
				else next[team] = !((mine > theirs + margin) && canLeave);
				// ゴールの危機: ボールが自陣ゴールから dangerDistance より近ければ、相手が先でも追う(5m のヒステリシス)。
				// (相手がボールを運び続けると、上の規則だけでは守る側が一度も追わない。2026-12 段階Bの計測で分かった)
				if (params.dangerDistance > 0.0f) {
					const Vector3 g = world.ownGoal[team];
					const float dx = m_perceivedPos.x - g.x, dz = m_perceivedPos.z - g.z;
					const float dgoal = std::sqrt(dx * dx + dz * dz);
					const float limit = params.dangerDistance + (m_danger[team] ? 5.0f : 0.0f);
					m_danger[team] = dgoal < limit;
					if (m_danger[team] && (chasing[team] || canLeave)) next[team] = true;
				}
				// チャレンジ: 相手がボールを離した直後(kChallengeSeconds の間)は、到達時間に関係なく追う。
				if (m_challengeTimer[team] > 0.0f) next[team] = true;
			}
			if (!next[0] && !next[1]) {
				const int early = (eta[0] <= eta[1]) ? 0 : 1;
				next[early] = true;
			}
			for (int team = 0; team < 2; ++team) {
				if (next[team] != chasing[team]) { m_chaserHeld[team] = 0.0f; ++m_stats.chaserChanges[team]; }
				m_chaser[team] = next[team] ? car[team] : -1;
				if (next[team] && m_danger[team]) m_plans[car[team]].danger = true;
				else if (next[team] && m_challengeTimer[team] > 0.0f) m_plans[car[team]].challenge = true;
			}
		} else {
			for (int team = 0; team < 2; ++team) m_chaser[team] = car[team];
		}
	}
	for (int team = 0; team < 2; ++team) {
		if (m_chaser[team] >= 0) m_plans[m_chaser[team]].chaser = true;
	}
	// 段階D2: セーブ(危険のあるチームでは、セーブ役がそのチームの追う役になる)。戻る位置の順番・構える・シャドーの役はその後で決める。
	if (!kickoffNow) { const auto tsv = std::chrono::steady_clock::now(); UpdateSave(world, params); part[3] = since(tsv); }
	else { m_threat[0] = m_threat[1] = Threat{}; m_threatOff[0] = m_threatOff[1] = 0.0f; }
	// 戻る位置の順番: 追う役でない味方をスロット順に 0, 1, ...(入れ替わりにくいよう、到達時間の順にはしない)。
	int rank[2] = { 0, 0 };
	for (int s = 0; s < world.carCount; ++s) {
		const int team = m_teamOf[s];
		if (team < 0 || team > 1 || m_plans[s].chaser || m_plans[s].kickoffTaker) continue;
		m_plans[s].supportRank = rank[team]++;
	}
	// 構える・シャドーをする1台: 追う役でない味方のうち順番が一番大きい(一番前の)1台。ゴールに一番近い順番0は、2台以上いればゴール前に残る。
	for (int s = 0; s < world.carCount; ++s) {
		const int team = m_teamOf[s];
		if (team < 0 || team > 1 || m_plans[s].chaser || m_plans[s].kickoffTaker) continue;
		if (m_plans[s].supportRank == rank[team] - 1) m_plans[s].shadowRole = true;
	}
	UpdateRotation(world, params, kickoffNow);	// stage G (2v2 / 3v3): roles, rotating back, support spots, danger

	{ const auto tm = std::chrono::steady_clock::now(); UpdateMap(world, params); part[4] = since(tm); }	// stage G

	if (world.kickoffAge >= 0.0f || world.ballTouchedSinceKickoff || !world.vsBot) m_stats.seconds += world.deltaSeconds;
	const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
	m_stats.updateMicroseconds = us;
	{
		constexpr double kSlowMicroseconds = 8000.0;
		part[5] = std::max(0.0, us - part[0] - part[1] - part[2] - part[3] - part[4]);
		int dom = 0;
		for (int i = 0; i < Stats::kParts; ++i) {
			m_stats.partTotal[i] += part[i];
			m_stats.partMax[i] = std::max(m_stats.partMax[i], part[i]);
			if (part[i] > part[dom]) dom = i;
		}
		if (us > m_stats.maxUpdateMicroseconds) {
			for (int i = 0; i < Stats::kParts; ++i) m_stats.partAtMax[i] = part[i];
			m_stats.interceptsAtMax = interceptsThisFrame;
		}
		if (us > kSlowMicroseconds) { ++m_stats.slowFrames; ++m_stats.slowDominant[dom]; }
	}
	m_stats.maxUpdateMicroseconds = std::max(m_stats.maxUpdateMicroseconds, us);
	m_stats.totalUpdateMicroseconds += us;
	++m_stats.updates;
}

//==============================================================================
// 段階G(2026-12-11): 影響マップ(到達時間の支配マップ)
//==============================================================================
void BotTeamCoordinator::SetupMapGrid(const BotWorldView& world, float cell)
{
	m_mapCell = cell;
	BotDrive::ArenaShape arena = world.arena;
	if (!arena.prepared) arena.Prepare();
	// The flat floor: |x| <= halfWidth - floorRampRadius, |z| <= halfDepth - floorRampRadius (and inside the corner chamfers).
	const float halfX = arena.halfWidth - arena.floorRampRadius;
	const float halfZ = arena.halfDepth - arena.floorRampRadius;
	m_mapCols = std::clamp(static_cast<int>(std::floor(2.0f * halfX / cell)), 1, 40);
	m_mapRows = std::clamp(static_cast<int>(std::floor(2.0f * halfZ / cell)), 1, 40);
	m_mapX0 = -0.5f * cell * static_cast<float>(m_mapCols);
	m_mapZ0 = -0.5f * cell * static_cast<float>(m_mapRows);
	for (int i = 0; i < kMapMaxCells; ++i) m_mapValid[i] = false;
	for (int r = 0; r < m_mapRows; ++r) {
		for (int c = 0; c < m_mapCols; ++c) {
			const int idx = r * m_mapCols + c;
			const Vector3 p = MapCellCenter(idx);
			{ const BotDrive::WallSpot ws = BotDrive::WallSpotOf(arena, Vector3(p.x, 0.0f, p.z)); m_mapValid[idx] = ws.valid && ws.perp >= arena.floorRampRadius; }
		}
	}
	for (bool& h : m_mapHas) h = false;
	m_mapTurn = 0;
	m_mapChunk = 0;
	m_mapWorkSlot = -1;
}

Vector3 BotTeamCoordinator::MapCellCenter(int idx) const
{
	if (m_mapCols <= 0) return Vector3{};
	const int c = idx % m_mapCols, r = idx / m_mapCols;
	return Vector3(m_mapX0 + (static_cast<float>(c) + 0.5f) * m_mapCell, 0.0f, m_mapZ0 + (static_cast<float>(r) + 0.5f) * m_mapCell);
}

int BotTeamCoordinator::MapCellAt(float x, float z) const
{
	if (m_mapCols <= 0 || m_mapCell <= 0.0f) return -1;
	const int c = static_cast<int>(std::floor((x - m_mapX0) / m_mapCell));
	const int r = static_cast<int>(std::floor((z - m_mapZ0) / m_mapCell));
	if (c < 0 || c >= m_mapCols || r < 0 || r >= m_mapRows) return -1;
	const int idx = r * m_mapCols + c;
	return m_mapValid[idx] ? idx : -1;
}

float BotTeamCoordinator::MapCarEta(int slot, int idx) const
{
	if (slot < 0 || slot >= BotWorldView::kMaxCars || !m_mapHas[slot] || !MapCellValid(idx)) return 1e9f;
	return m_mapEta[slot][idx];
}

float BotTeamCoordinator::MapTeamEta(int team, int idx) const
{
	float best = 1e9f;
	for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
		if (m_mapTeam[s] == team && m_mapHas[s]) best = std::min(best, MapCarEta(s, idx));
	}
	return best;
}

float BotTeamCoordinator::MapMargin(int team, int idx) const
{
	const float mine = MapTeamEta(team, idx);
	const float theirs = MapTeamEta(1 - team, idx);
	if (mine >= 1e8f && theirs >= 1e8f) return 0.0f;
	return std::clamp(theirs - mine, -9.0f, 9.0f);
}

bool BotTeamCoordinator::MapReady() const
{
	bool any = false;
	for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
		if (m_mapTeam[s] < 0) continue;
		any = true;
		if (!m_mapHas[s]) return false;
	}
	return any;
}

bool BotTeamCoordinator::MapRecompute(int slot, int idx, float& quick, float& full) const
{
	if (slot < 0 || slot >= BotWorldView::kMaxCars || !m_mapHas[slot] || !MapCellValid(idx)) return false;
	BotDrive::ArrivalQuery q = m_mapQuery[slot];
	q.target = MapCellCenter(idx);
	quick = BotDrive::QuickArrival(q);
	full = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::Magnitude).total;
	return true;
}

void BotTeamCoordinator::UpdateMap(const BotWorldView& world, const BotSmParams& params)
{
	const auto t0 = std::chrono::steady_clock::now();
	const float cell = std::clamp(params.mapCellSize, 3.0f, 8.0f);
	if (cell != m_mapCell || m_mapCols <= 0) SetupMapGrid(world, cell);
	for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
		const int team = (s < world.carCount && world.cars[s].valid) ? world.cars[s].team : -1;
		if (team != m_mapTeam[s]) { m_mapTeam[s] = team; m_mapHas[s] = false; }
	}
	// One car's layer is built over kMapChunks frames (a third of the cells per frame), cars in turn. The layer is built into a work buffer from the
	// car's state at the first chunk and copied in when complete (a layer always comes from one query). 3v3: the whole map every 18 frames (0.28 s).
	constexpr int kMapChunks = 3;
	if (m_mapWorkSlot >= 0 && m_mapTeam[m_mapWorkSlot] < 0) m_mapWorkSlot = -1;	// the car went away
	if (m_mapWorkSlot < 0) {
		int slot = -1;
		for (int k = 0; k < BotWorldView::kMaxCars; ++k) {
			const int s = (m_mapTurn + k) % BotWorldView::kMaxCars;
			if (m_mapTeam[s] >= 0) { slot = s; break; }
		}
		if (slot < 0) return;
		m_mapTurn = (slot + 1) % BotWorldView::kMaxCars;
		m_mapWorkSlot = slot;
		m_mapChunk = 0;
		m_mapWorkQuery = QueryOf(world.cars[slot]);
		m_mapWorkQuery.allowReverse = true;
	}
	const int n = m_mapCols * m_mapRows;
	const int begin = n * m_mapChunk / kMapChunks;
	const int end = n * (m_mapChunk + 1) / kMapChunks;
	BotDrive::ArrivalQuery q = m_mapWorkQuery;
	for (int idx = begin; idx < end; ++idx) {
		if (!m_mapValid[idx]) continue;
		q.target = MapCellCenter(idx);
		m_mapWork[idx] = BotDrive::QuickArrival(q);
	}
	if (++m_mapChunk >= kMapChunks) {
		const int slot = m_mapWorkSlot;
		for (int idx = 0; idx < n; ++idx) m_mapEta[slot][idx] = m_mapWork[idx];
		m_mapQuery[slot] = m_mapWorkQuery;
		m_mapHas[slot] = true;
		++m_mapBuilds;
		m_mapWorkSlot = -1;
	}
	const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
	m_mapLastUs = us;
	m_mapMaxUs = std::max(m_mapMaxUs, us);
	m_mapTotalUs += us;
	++m_mapBuildsTimed;
}

//==============================================================================
// 段階G(2026-12-11): ローテーション(2v2・3v3)
//==============================================================================
float BotTeamCoordinator::RotationBias(int slot, const BotSmParams& params) const
{
	if (slot < 0 || slot >= BotWorldView::kMaxCars) return 0.0f;
	float bias = 0.0f;
	if (m_role[slot] == 2) bias = std::max(bias, params.rotationThirdPenalty);
	if (m_role[slot] != 0 && m_rotateTimer[slot] > 0.0f) bias = std::max(bias, params.rotationBackPenalty);
	if (m_role[slot] == 0 && m_touchRotate[slot] > 0.0f) bias = std::max(bias, params.rotationBackPenalty);
	return bias;
}

float BotTeamCoordinator::SpotScore(const BotWorldView& world, const BotSmParams& params, int team, int role, int idx, int chaserSlot, const Vector3& avoid, bool hasAvoid) const
{
	const Vector3 c = MapCellCenter(idx);
	const Vector3 b(m_perceivedPos.x, 0.0f, m_perceivedPos.z);
	const Vector3 g(world.ownGoal[team].x, 0.0f, world.ownGoal[team].z);
	const Vector3 gb = b - g;
	const float gbLen2 = gb.LengthSquared();
	// distance from the cell to the segment own goal - ball
	float lane = (c - g).Length();
	if (gbLen2 > 1e-4f) {
		const float t = std::clamp((c - g).Dot(gb) / gbLen2, 0.0f, 1.0f);
		lane = (c - (g + gb * t)).Length();
	}
	const float toGoal = (c - g).Length();
	float score = 0.0f;
	if (role == 1) {
		score += std::max(0.0f, 1.0f - std::fabs((c - b).Length() - params.supportBallDistance) / 12.0f);
		score += params.supportLaneWeight * std::max(0.0f, 1.0f - lane / 15.0f);
		if (world.teamSize <= 2) score += 0.5f * std::max(0.0f, 1.0f - toGoal / 50.0f);	// 2v2: the 2nd is also the last line
	} else {
		score += std::max(0.0f, 1.0f - std::fabs(toGoal - params.thirdGoalDistance) / 10.0f);
		score += 1.5f * params.supportLaneWeight * std::max(0.0f, 1.0f - lane / 15.0f);
	}
	score += params.supportMarginWeight * std::clamp(MapMargin(team, idx), -1.0f, 1.0f);
	score += params.supportDangerWeight * m_dangerLevel[team] * std::max(0.0f, 1.0f - toGoal / 40.0f);
	if (chaserSlot >= 0 && chaserSlot < world.carCount) {
		const Vector3 cp(world.cars[chaserSlot].position.x, 0.0f, world.cars[chaserSlot].position.z);
		if ((c - cp).Length() < 8.0f) score -= 1.0f;
	}
	if (hasAvoid && (c - avoid).Length() < 8.0f) score -= 1.0f;
	return score;
}

void BotTeamCoordinator::UpdateRotation(const BotWorldView& world, const BotSmParams& params, bool kickoffNow)
{
	const float dt = world.deltaSeconds;
	// A touch by the 1st makes the next rotation easier for a while.
	if (m_lastTouchCount < 0) m_lastTouchCount = world.touchCount;
	if (world.touchCount != m_lastTouchCount) {
		m_lastTouchCount = world.touchCount;
		const int t = world.lastTouchSlot;
		if (t >= 0 && t < BotWorldView::kMaxCars && m_role[t] == 0) m_touchRotate[t] = params.rotationTouchSeconds;
	}
	for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
		m_rotateTimer[s] = std::max(0.0f, m_rotateTimer[s] - dt);
		m_touchRotate[s] = std::max(0.0f, m_touchRotate[s] - dt);
	}
	if (world.teamSize <= 1 || !params.rotationEnabled) {
		for (int s = 0; s < BotWorldView::kMaxCars; ++s) { m_role[s] = -1; m_plans[s].role = -1; m_plans[s].rotateBack = false; m_plans[s].supportValid = false; }
		m_orderCount[0] = m_orderCount[1] = 0;
		return;
	}
	const int prevRole[BotWorldView::kMaxCars] = { m_role[0], m_role[1], m_role[2], m_role[3], m_role[4], m_role[5] };
	for (int team = 0; team < 2; ++team) {
		int* order = m_order[team];
		int& count = m_orderCount[team];
		// keep the cars still in the team in their order, then add the missing ones by arrival time
		int kept = 0;
		for (int i = 0; i < count; ++i) {
			const int s = order[i];
			if (s >= 0 && s < world.carCount && m_teamOf[s] == team) order[kept++] = s;
		}
		count = kept;
		for (;;) {
			int add = -1;
			for (int s = 0; s < world.carCount; ++s) {
				if (m_teamOf[s] != team) continue;
				bool in = false;
				for (int i = 0; i < count; ++i) if (order[i] == s) in = true;
				if (in) continue;
				if (add < 0 || m_plans[s].chaseEta < m_plans[add].chaseEta) add = s;
			}
			if (add < 0) break;
			order[count++] = add;
		}
		// the 1st = the kickoff taker during the kickoff, otherwise the chaser (the saver is the chaser). When it changes, the new 1st comes to the
		// front and the old 1st goes to the back and rotates back.
		const int front = kickoffNow ? m_kickoffTaker[team] : m_chaser[team];
		if (front >= 0 && count > 0 && order[0] != front) {
			const int old = order[0];
			int pos = 0;
			for (int i = 0; i < count; ++i) if (order[i] == front) pos = i;
			for (int i = pos; i > 0; --i) order[i] = order[i - 1];
			order[0] = front;
			if (!kickoffNow && old != front) {
				int op = 0;
				for (int i = 0; i < count; ++i) if (order[i] == old) op = i;
				for (int i = op; i < count - 1; ++i) order[i] = order[i + 1];
				order[count - 1] = old;
				m_rotateTimer[old] = params.rotationBackSeconds;
				m_touchRotate[old] = 0.0f;
				++m_stats.rotations[team];
			}
		}
		for (int i = 0; i < count; ++i) m_role[order[i]] = i;
	}
	// danger (0..1) per team
	for (int team = 0; team < 2; ++team) {
		float d = 0.0f;
		if (OpponentPossesses(team)) d += 0.4f;
		const float og = world.ownGoal[team].z;
		if (m_perceivedPos.z * og > 0.0f && m_approach[team] > 3.0f) d += 0.3f;
		bool keeper = false, allAhead = true, any = false;
		for (int s = 0; s < world.carCount; ++s) {
			if (m_teamOf[s] != team) continue;
			any = true;
			const Vector3& p = world.cars[s].position;
			const float dx = p.x - world.ownGoal[team].x, dz = p.z - og;
			if (dx * dx + dz * dz < 100.0f) keeper = true;
			if ((p.z - m_perceivedPos.z) * (-og) <= 0.0f) allAhead = false;
		}
		if (any && !keeper) d += 0.2f;
		if (any && allAhead) d += 0.3f;
		m_dangerLevel[team] = std::min(1.0f, d);
	}
	// plans and support spots (the 2nd first, so the 3rd can keep away from it)
	for (int s = 0; s < BotWorldView::kMaxCars; ++s) {
		m_plans[s].role = m_role[s];
		m_plans[s].rotateBack = m_role[s] > 0 && m_rotateTimer[s] > 0.0f;
		if (m_role[s] != prevRole[s]) m_spotTimer[s] = 0.0f;
	}
	const int n = m_mapCols * m_mapRows;
	for (int team = 0; team < 2; ++team) {
		const int chaser = (m_orderCount[team] > 0) ? m_order[team][0] : -1;
		Vector3 secondSpot{};
		bool hasSecond = false;
		for (int i = 1; i < m_orderCount[team] && i <= 2; ++i) {
			const int s = m_order[team][i];
			const int role = i;
			CarPlan& plan = m_plans[s];
			m_spotTimer[s] -= dt;
			if (MapReady() && (m_spotTimer[s] <= 0.0f || !MapCellValid(m_spotIdx[s]))) {
				m_spotTimer[s] = 0.5f;
				const Vector3 b(m_perceivedPos.x, 0.0f, m_perceivedPos.z);
				const Vector3 g(world.ownGoal[team].x, 0.0f, world.ownGoal[team].z);
				const bool nearGoal = (b - g).Length() < 8.0f;
				int best = -1; float bestScore = -1e9f;
				for (int idx = 0; idx < n; ++idx) {
					if (!m_mapValid[idx]) continue;
					const Vector3 c = MapCellCenter(idx);
					if (!nearGoal && (c - b).Dot(g - b) <= 0.0f) continue;	// only the own-goal side of the ball
					const float sc = SpotScore(world, params, team, role, idx, chaser, secondSpot, hasSecond);
					if (sc > bestScore) { bestScore = sc; best = idx; }
				}
				const float cur = MapCellValid(m_spotIdx[s]) ? SpotScore(world, params, team, role, m_spotIdx[s], chaser, secondSpot, hasSecond) : -1e9f;
				if (best >= 0 && (bestScore > cur + 0.1f || !MapCellValid(m_spotIdx[s]))) m_spotIdx[s] = best;
				plan.supportScore = MapCellValid(m_spotIdx[s]) ? std::max(cur, bestScore) : 0.0f;
			}
			plan.supportValid = MapCellValid(m_spotIdx[s]);
			plan.supportSpot = plan.supportValid ? MapCellCenter(m_spotIdx[s]) : Vector3{};
			if (role == 1 && plan.supportValid) { secondSpot = plan.supportSpot; hasSecond = true; }
		}
	}
	// roles replace the slot-order ranks for 2v2 / 3v3: the 2nd (not rotating back) is the one that readies / shadows
	for (int s = 0; s < world.carCount; ++s) {
		if (m_role[s] < 0) continue;
		m_plans[s].supportRank = std::max(0, m_role[s] - 1);
		m_plans[s].shadowRole = (m_role[s] == 1) && !m_plans[s].rotateBack;
	}
}
