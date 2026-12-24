#include "HudSystem.h"
#include <algorithm>

namespace {
	HudSystem* g_instance = nullptr;
}

HudSystem::HudSystem()
{
	RegisterAllHudElements(*this);
}

HudSystem& HudSystem::Get()
{
	if (!g_instance) {
		g_instance = new HudSystem();
	}
	return *g_instance;
}

bool HudSystem::Exists()
{
	return g_instance != nullptr;
}

void HudSystem::Release()
{
	delete g_instance;
	g_instance = nullptr;
}

void HudSystem::ResetForNewScene()
{
	if (!g_instance) {
		return;
	}
	for (Entry& entry : g_instance->m_elements) {
		entry.element->Reset();
		entry.visible = true;
	}
	g_instance->m_haveSerial = false;	// 次の Update の serial は基準にするだけ(入場直後にリセットを重ねない)
}

void HudSystem::Add(std::unique_ptr<IHudElement> element, Options options)
{
	if (element) {
		Entry entry;
		entry.element = std::move(element);
		entry.options = std::move(options);
		m_elements.push_back(std::move(entry));
	}
}

void HudSystem::Update(float deltaSeconds, const HudSnapshot& snapshot)
{
	const float dt = std::clamp(deltaSeconds, 0.0f, 0.1f);
	const bool targetChanged = m_haveSerial && snapshot.spectateTargetSerial != m_lastSerial;
	m_haveSerial = true;
	m_lastSerial = snapshot.spectateTargetSerial;
	for (Entry& entry : m_elements) {
		if (targetChanged && entry.options.resetOnTargetChange) {
			entry.element->Reset();
		}
		entry.element->Update(dt, snapshot);
		entry.visible = !entry.options.visible || entry.options.visible(snapshot);
	}
}

void HudSystem::Draw()
{
	for (Entry& entry : m_elements) {
		if (entry.visible) {
			entry.element->Draw();
		}
	}
}

void HudSystem::DrawTuningUI()
{
	for (Entry& entry : m_elements) {
		entry.element->DrawTuningUI();
	}
}
