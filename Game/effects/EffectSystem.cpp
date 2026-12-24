#include "EffectSystem.h"
#include <algorithm>
#include <cstring>

namespace {
	// 統計を、システムを作らずに読めるように、実体とは別に静的に持つ。
	EffectSystem* g_instance = nullptr;
}

EffectSystem::EffectSystem()
{
	RegisterAllEffects(m_registry);
	for (const SustainedEffectDef& def : m_registry.SustainedDefs()) {
		if (def.create) {
			SustainedEntry entry;
			entry.effect = def.create();
			if (entry.effect) {
				m_sustained.push_back(std::move(entry));
			}
		}
	}
	m_stats.created = true;
}

EffectSystem& EffectSystem::Get()
{
	if (!g_instance) {
		g_instance = new EffectSystem();
	}
	return *g_instance;
}

EffectSystem::Stats EffectSystem::PeekStats()
{
	return g_instance ? g_instance->m_stats : Stats{};
}

void EffectSystem::Release()
{
	if (g_instance) {
		g_instance->CancelAll();
		// 演出が共有しているGPUリソースを解放する(演出ごとの解放関数。無い定義は飛ばす)。
		for (const EffectDef& def : g_instance->m_registry.Defs()) {
			if (def.release) {
				def.release();
			}
		}
		// 条件が続く型は、GPUのリソースと粒子を解放してから破棄する(次の Get() で作り直し、最初の ActivateSustained が素材を読み直す)。
		for (SustainedEntry& entry : g_instance->m_sustained) {
			entry.effect->Release();
		}
		delete g_instance;
		g_instance = nullptr;
	}
}

void EffectSystem::ResetForNewScene()
{
	if (!g_instance) {
		return;
	}
	g_instance->CancelAll();
	for (SustainedEntry& entry : g_instance->m_sustained) {
		entry.effect->Clear();
	}
}

void EffectSystem::Update(float deltaSeconds)
{
	const float dt = std::clamp(deltaSeconds, 0.0f, 0.1f);

	GameEvents::Event e;
	while (GameEvents::Pop(e)) {
		HandleEvent(e);
	}

	for (auto& effect : m_effects) {
		effect->Update(dt);
	}
	const size_t before = m_effects.size();
	m_effects.erase(std::remove_if(m_effects.begin(), m_effects.end(),
		[](const std::unique_ptr<IEffect>& p) { return p->IsFinished(); }), m_effects.end());
	m_stats.finished += static_cast<uint32_t>(before - m_effects.size());
	m_stats.active = static_cast<int>(m_effects.size());
}

void EffectSystem::Draw3D(const Vector3& cameraPosition)
{
	for (auto& effect : m_effects) {
		effect->Draw3D(cameraPosition);
	}
}

void EffectSystem::Draw2D()
{
	for (auto& effect : m_effects) {
		effect->Draw2D();
	}
}

ISustainedEffect* EffectSystem::FindSustained(const char* name)
{
	for (SustainedEntry& entry : m_sustained) {
		if (std::strcmp(entry.effect->Name(), name) == 0) {
			return entry.effect.get();
		}
	}
	return nullptr;
}

bool EffectSystem::ActivateSustained(const char* name, bool (*prerequisite)())
{
	for (SustainedEntry& entry : m_sustained) {
		if (std::strcmp(entry.effect->Name(), name) == 0) {
			entry.active = entry.effect->IsEnabled() && (!prerequisite || prerequisite()) && entry.effect->EnsureReady();
			return entry.active;
		}
	}
	return false;
}

void EffectSystem::UpdateSustained(float deltaSeconds, const EffectFrameState& frame)
{
	for (SustainedEntry& entry : m_sustained) {
		if (entry.active) {
			entry.effect->Update(deltaSeconds, frame);
		} else {
			entry.effect->Clear();
		}
	}
}

void EffectSystem::DrawSustained(EffectDrawLayer layer, const Vector3& cameraPosition)
{
	for (SustainedEntry& entry : m_sustained) {
		if (entry.active && entry.effect->Layer() == layer) {
			entry.effect->Draw3D(cameraPosition);
		}
	}
}

void EffectSystem::HandleEvent(const GameEvents::Event& e)
{
	++m_stats.eventsHandled;

	// 取り消しは、その出来事より後に始める演出より先に行う(同じフレームに MatchStart → KickoffStart が来ても順番どおり)。
	switch (e.type) {
	case GameEvents::Type::MatchStart:
	case GameEvents::Type::MatchReset:
		CancelAll();
		break;
	case GameEvents::Type::KickoffStart:
		CancelWhere(true);
		break;
	default:
		break;
	}

	for (const EffectDef& def : m_registry.Defs()) {
		if (def.trigger == e.type && def.create) {
			Spawn(def, e);
		}
	}
}

bool EffectSystem::SpawnByName(const char* defName, const GameEvents::Event& e)
{
	if (defName == nullptr) {
		return false;
	}
	for (const EffectDef& def : m_registry.Defs()) {
		if (def.create && std::strcmp(def.name, defName) == 0) {
			const uint32_t before = m_stats.spawned;
			Spawn(def, e);
			return m_stats.spawned != before;
		}
	}
	return false;
}

void EffectSystem::Spawn(const EffectDef& def, const GameEvents::Event& e)
{
	std::unique_ptr<IEffect> effect = def.create(e);
	if (!effect) {
		return;
	}

	if (static_cast<int>(m_effects.size()) >= kMaxEffects) {
		// 優先度が最も低く、同じなら一番古いものを探す(m_effectsは古い順)。
		auto victim = m_effects.begin();
		for (auto it = m_effects.begin(); it != m_effects.end(); ++it) {
			if ((*it)->Priority() < (*victim)->Priority()) {
				victim = it;
			}
		}
		if ((*victim)->Priority() < effect->Priority()) {
			(*victim)->Cancel();
			m_effects.erase(victim);
			++m_stats.cancelled;
		} else {
			++m_stats.rejected;
			return;
		}
	}

	m_effects.push_back(std::move(effect));
	++m_stats.spawned;
	m_stats.active = static_cast<int>(m_effects.size());
	m_stats.peakActive = std::max(m_stats.peakActive, m_stats.active);
}

void EffectSystem::CancelWhere(bool onlyKickoffCancellable)
{
	for (auto it = m_effects.begin(); it != m_effects.end();) {
		if (!onlyKickoffCancellable || (*it)->CancelsOnKickoff()) {
			(*it)->Cancel();
			it = m_effects.erase(it);
			++m_stats.cancelled;
		} else {
			++it;
		}
	}
	m_stats.active = static_cast<int>(m_effects.size());
}

void EffectSystem::CancelAll()
{
	CancelWhere(false);
}
