#include "CrowdMood.h"
#include "CrowdParams.h"
#include <algorithm>
#include <cmath>
#include <cstring>

CrowdMood::Settings CrowdMood::Settings::FromParams(const CrowdParams& p)
{
	Settings s;
	s.holdSeconds = std::max(p.excitedHoldSeconds, 0.0f);
	s.decaySeconds = std::max(p.decaySeconds, 0.05f);
	s.opponent = std::clamp(p.opponentExcitement, 0.0f, 1.0f);
	s.neutral = std::clamp(p.neutralExcitement, 0.0f, 1.0f);
	s.replayFactor = std::clamp(p.replayGoalExcitement, 0.0f, 1.0f);
	s.bigHitSpeed = std::max(p.bigHitSpeed, 0.0f);
	s.bigHit = std::clamp(p.bigHitExcitement, 0.0f, 1.0f);
	s.kickoffGo = std::clamp(p.kickoffGoExcitement, 0.0f, 1.0f);
	s.postHit = std::clamp(p.postHitExcitement, 0.0f, 1.0f);
	return s;
}

void CrowdMood::Reset()
{
	for (int g = 0; g < kGroupCount; ++g) {
		m_energy[g] = 0.0f;
		m_hold[g] = 0.0f;
		m_level[g] = 0.0f;
	}
}

void CrowdMood::Impulse(int group, float amount, float holdSeconds)
{
	if (amount >= m_energy[group]) {
		m_energy[group] = amount;
		m_hold[group] = std::max(m_hold[group], holdSeconds);
	}
}

void CrowdMood::Goal(int team, float scale, const Settings& s)
{
	if (m_fault == Fault::SwapTeams && (team == 0 || team == 1)) {
		team = 1 - team;
	}
	if (team == 0 || team == 1) {
		Impulse(team, 1.0f * scale, s.holdSeconds);
		Impulse(1 - team, s.opponent * scale, s.holdSeconds);
	} else {
		// どちらが決めたか分からない出来事(合成の出来事など)は、両チームのファンをどちらでもない人と同じだけ上げる。
		Impulse(kBlueFans, s.neutral * scale, s.holdSeconds);
		Impulse(kOrangeFans, s.neutral * scale, s.holdSeconds);
	}
	Impulse(kNeutralFans, s.neutral * scale, s.holdSeconds);
}

void CrowdMood::OnEvent(const GameEvents::Event& e, const Settings& s)
{
	m_stats.handled++;
	using T = GameEvents::Type;
	switch (e.type) {
	case T::GoalScored:
		if (m_fault == Fault::IgnoreGoal) {
			break;
		}
		m_stats.goals++;
		m_stats.lastGoalTeam = e.team;
		Goal(e.team, 1.0f, s);
		if (m_fault != Fault::NoCheer) {
			++m_cheerSerial;
			m_cheerVolume = 1.0f;
		}
		break;
	case T::ReplayGoalBurst:
		m_stats.replayGoals++;
		Goal(e.team, s.replayFactor, s);
		if (m_fault != Fault::NoCheer) {
			++m_cheerSerial;
			m_cheerVolume = s.replayFactor;
		}
		break;
	case T::BallHit:
		if (e.strength >= s.bigHitSpeed) {
			m_stats.bigHits++;
			for (int g = 0; g < kGroupCount; ++g) {
				Impulse(g, s.bigHit, 0.5f);
			}
		}
		break;
	case T::GoalPostHit:
		// The ball hit the goal frame ("ooh"). Cars hitting the frame do not count. All groups, short hold. Off when postHit is 0.
		if (e.slot < 0 && s.postHit > 0.0f) {
			m_stats.postHits++;
			for (int g = 0; g < kGroupCount; ++g) {
				Impulse(g, s.postHit, 0.6f);
			}
		}
		break;
	case T::KickoffGo:
		m_stats.kickoffGos++;
		for (int g = 0; g < kGroupCount; ++g) {
			Impulse(g, s.kickoffGo, 0.3f);
		}
		break;
	case T::MatchStart:
	case T::MatchReset:
		if (m_fault == Fault::IgnoreReset) {
			break;
		}
		m_stats.resets++;
		Reset();
		break;
	default:
		break;
	}
}

void CrowdMood::Advance(float deltaSeconds, const Settings& s)
{
	float dt = std::clamp(deltaSeconds, 0.0f, 0.1f);
	if (dt <= 0.0f) {
		if (m_fault != Fault::AdvanceWhilePaused) {
			return;		// ポーズ中は何も変わらない
		}
		dt = 1.0f / 65.0f;
	}
	for (int g = 0; g < kGroupCount; ++g) {
		float decayDt = dt;
		if (m_hold[g] > 0.0f) {
			m_hold[g] -= dt;
			decayDt = m_hold[g] < 0.0f ? -m_hold[g] : 0.0f;
			m_hold[g] = std::max(m_hold[g], 0.0f);
		}
		if (decayDt > 0.0f && m_fault != Fault::NoDecay) {
			m_energy[g] *= std::exp(-decayDt / s.decaySeconds);
			if (m_energy[g] < 1e-4f) {
				m_energy[g] = 0.0f;
			}
		}
		if (m_energy[g] > m_level[g]) {
			m_level[g] += (m_energy[g] - m_level[g]) * (1.0f - std::exp(-dt / kAttackSeconds));
		} else {
			m_level[g] = m_energy[g];
		}
	}
}

const char* CrowdMood::FaultName(Fault f)
{
	switch (f) {
	case Fault::SwapTeams: return "swap";
	case Fault::NoDecay: return "nodecay";
	case Fault::IgnoreGoal: return "nogoal";
	case Fault::IgnoreReset: return "noreset";
	case Fault::AdvanceWhilePaused: return "pause";
	case Fault::NoCheer: return "nocheer";
	default: return "none";
	}
}

bool CrowdMood::ParseFault(const char* text, Fault& out)
{
	static const Fault all[] = { Fault::None, Fault::SwapTeams, Fault::NoDecay, Fault::IgnoreGoal, Fault::IgnoreReset, Fault::AdvanceWhilePaused, Fault::NoCheer };
	for (Fault f : all) {
		if (std::strcmp(text, FaultName(f)) == 0) {
			out = f;
			return true;
		}
	}
	return false;
}
