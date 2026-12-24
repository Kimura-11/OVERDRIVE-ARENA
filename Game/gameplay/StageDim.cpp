#include "StageDim.h"
#include <algorithm>
#include "Arena.h"
#include "ArenaBackdrop.h"
#include "CrowdParams.h"

// 中身は MenuStage::Draw にあった処理そのもの(同じ順番・同じ式。取り出す前と画素単位で同じになるように)。

bool StageDim::Apply(float brightness, Arena& arena, ArenaBackdrop& backdrop)
{
	Restore();
	const float bright = std::clamp(brightness, 0.0f, 1.0f);
	if (!(bright < 0.9999f)) {
		return false;
	}
	m_arena = &arena;
	m_backdrop = &backdrop;
	m_savedLight = Renderer::GetLight();
	LIGHT l = m_savedLight;
	l.Diffuse = Color(l.Diffuse.x * bright, l.Diffuse.y * bright, l.Diffuse.z * bright, l.Diffuse.w);
	l.Ambient = Color(l.Ambient.x * bright, l.Ambient.y * bright, l.Ambient.z * bright, l.Ambient.w);
	Renderer::SetLight(l);	// 平行光(床・壁の平行光の項、スタジアム・梁・車・ボールの陰影)
	Arena& a = arena;
	for (int i = 0; i < 3; ++i) {
		m_savedArena[i] = a.LightSkyColor[i];
		m_savedArena[3 + i] = a.LightGroundColor[i];
		a.LightSkyColor[i] *= bright;
		a.LightGroundColor[i] *= bright;
	}
	m_savedArena[6] = a.LightPointIntensity;
	a.LightPointIntensity *= bright;	// 天井の投光器の光(床・壁を照らす分。投光器の見た目の光は別)
	ArenaBackdrop& b = backdrop;
	for (int i = 0; i < 3; ++i) {
		m_savedSky[i] = b.SkyZenithColor[i];
		m_savedSky[3 + i] = b.SkyHorizonColor[i];
		m_savedSky[6 + i] = b.SkyGroundColor[i];
		b.SkyZenithColor[i] *= bright;
		b.SkyHorizonColor[i] *= bright;
		b.SkyGroundColor[i] *= bright;
	}
	m_savedSky[9] = b.SunIntensity;
	m_savedSky[10] = b.SunGlowIntensity;
	b.SunIntensity *= bright;
	b.SunGlowIntensity *= bright;
	m_savedCrowd = CrowdParams::Get().brightness;
	CrowdParams::Get().brightness *= bright;
	m_active = true;
	return true;
}

void StageDim::Restore()
{
	if (!m_active) {
		return;
	}
	m_active = false;
	Renderer::SetLight(m_savedLight);
	Arena& a = *m_arena;
	for (int i = 0; i < 3; ++i) {
		a.LightSkyColor[i] = m_savedArena[i];
		a.LightGroundColor[i] = m_savedArena[3 + i];
	}
	a.LightPointIntensity = m_savedArena[6];
	ArenaBackdrop& b = *m_backdrop;
	for (int i = 0; i < 3; ++i) {
		b.SkyZenithColor[i] = m_savedSky[i];
		b.SkyHorizonColor[i] = m_savedSky[3 + i];
		b.SkyGroundColor[i] = m_savedSky[6 + i];
	}
	b.SunIntensity = m_savedSky[9];
	b.SunGlowIntensity = m_savedSky[10];
	CrowdParams::Get().brightness = m_savedCrowd;
	m_arena = nullptr;
	m_backdrop = nullptr;
}
