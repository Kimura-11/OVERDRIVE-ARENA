#include "ProbeEffect.h"

namespace {
	class ProbeEffect : public IEffect {
	public:
		ProbeEffect(const char* name, float lifetime, bool cancelOnKickoff, int priority = 0)
			: m_lifetime(lifetime)
		{
			m_name = name;
			m_cancelOnKickoff = cancelOnKickoff;
			m_priority = priority;
		}

		void Update(float deltaSeconds) override
		{
			m_age += deltaSeconds;
			if (m_age >= m_lifetime) {
				m_finished = true;
			}
		}

	private:
		float m_lifetime;
		float m_age = 0.0f;
	};

	std::unique_ptr<IEffect> MakeGoal(const GameEvents::Event&) { return std::make_unique<ProbeEffect>("probe_goal", 3.0f, true, 10); }
	std::unique_ptr<IEffect> MakeHit(const GameEvents::Event&) { return std::make_unique<ProbeEffect>("probe_hit", 0.5f, false); }
	std::unique_ptr<IEffect> MakeLong(const GameEvents::Event&) { return std::make_unique<ProbeEffect>("probe_long", 10.0f, false); }
}

const EffectDef& ProbeGoalDef()
{
	static const EffectDef def{ "probe_goal", GameEvents::Type::GoalScored, &MakeGoal };
	return def;
}

const EffectDef& ProbeHitDef()
{
	static const EffectDef def{ "probe_hit", GameEvents::Type::BallHit, &MakeHit };
	return def;
}

const EffectDef& ProbeLongDef()
{
	// MatchEnd: no real effect reacts to it. (Until stage 2b-3 this was CarJump, but the real jump effects now start on CarJump too and
	// would mix into the 40-effect cap test.)
	static const EffectDef def{ "probe_long", GameEvents::Type::MatchEnd, &MakeLong };
	return def;
}
