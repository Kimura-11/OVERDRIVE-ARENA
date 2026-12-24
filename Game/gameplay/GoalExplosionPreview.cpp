#include "GoalExplosionPreview.h"
#include <chrono>
#include "GoalExplosionStyle.h"
#include "GameEvents.h"
#include "../effects/IEffect.h"
#include "../effects/EffectArenaInfo.h"
#include "../effects/defs/goalexplosion/GoalExplosionEffect.h"
#include "../sound/SoundSystem.h"
#include "../sound/SoundSettings.h"
#include "../sound/SoundRegistry.h"
#include "../system/Logger.h"

// このファイルの文字列は英数字だけなので、文字コードの個別設定は要らない。

namespace {
	double g_firstDrawMs = -1.0;
	double g_secondDrawMs = -1.0;
	int g_drawsMeasured = 0;
}

GoalExplosionPreview::GoalExplosionPreview()
	: m_rng(std::random_device{}())
{
	for (double& t : m_lastStart) {
		t = -100.0;
	}
}

GoalExplosionPreview::~GoalExplosionPreview() = default;

void GoalExplosionPreview::SetTarget(int setting)
{
	if (setting == m_target && m_phase != Phase::Idle) {
		return;
	}
	m_effect.reset();	// 見た目はすぐ消す
	Sound::StopSoundsByName(Sound::kGoalVariantGroup, kSwitchFade);
	m_target = setting;
	m_phase = Phase::Waiting;
	m_rest = 0.0f;
	m_pendingKind = -1;
	m_loops = 0;
	m_soundStopped = true;
	m_age = 0.0f;
}

void GoalExplosionPreview::Stop()
{
	m_effect.reset();
	Sound::StopSoundsByName(Sound::kGoalVariantGroup, kSwitchFade);
	m_phase = Phase::Idle;
	m_target = -1;
	m_pendingKind = -1;
	m_soundStopped = true;
}

void GoalExplosionPreview::SetRandomSeed(uint32_t seed)
{
	m_rng.seed(seed);
	m_lastRandomKind = -1;
}

int GoalExplosionPreview::ChooseKind()
{
	if (m_target >= 0 && m_target < GoalExplosionStyle::Count) {
		return m_target;
	}
	// ランダム: この部品専用の乱数で、直前に再生した種類を避けて選ぶ(試合の Pick とは別)。
	const int n = (m_lastRandomKind >= 0) ? GoalExplosionStyle::Count - 1 : GoalExplosionStyle::Count;
	int kind = static_cast<int>(std::uniform_int_distribution<int>(0, n - 1)(m_rng));
	if (m_lastRandomKind >= 0 && kind >= m_lastRandomKind) {
		++kind;
	}
	return kind;
}

void GoalExplosionPreview::Start(int kind)
{
	// 強さは I=1.0 で固定: 強さの式(IntensitySpeedLow/High)の真ん中の速さを渡す(既定では20m/s)。
	const float low = GoalExplosionStyle::IntensitySpeedLow();
	const float high = GoalExplosionStyle::IntensitySpeedHigh();
	const float speed = low + 0.5f * (high - low);

	uint32_t seed = static_cast<uint32_t>(m_rng());
	if (seed == 0) seed = 0x9E3779B9u;

	// 演出の値: 青が得点した形(オレンジのゴール=+Z の、ゴールラインの0.9m奥・高さ1.2m。Debug の「ゴール爆発を再生」と同じ位置)。
	// 出来事の型を値の入れ物として使うだけで、GameEvents には積まない。
	GameEvents::Event e;
	e.type = GameEvents::Type::GoalScored;
	e.team = 0;
	e.value = 0;
	e.position = Vector3(0.0f, 1.2f, EffectArenaInfo::Current().goalLineZ + 0.9f);
	e.strength = speed;
	e.variant = kind;
	e.seed = seed;
	const EffectDef& def = GoalExplosionDef();
	m_effect = def.create ? def.create(e) : nullptr;

	// 音: 種類の行の名前で鳴らす(組 goal_variant の名前では鳴らさない)。音量は試合と同じ式。画面操作の音と同じく EventSoundsEnabled がオフなら鳴らさない。
	m_lastSound = GoalExplosionStyle::SoundName(kind);
	m_lastSoundPlayed = false;
	if (SoundSettings::EventSoundsEnabled()) {
		Sound::PlayParams gp;
		gp.hasPosition = false;
		gp.volume = GoalExplosionStyle::VolumeScale(GoalExplosionStyle::Intensity(speed));
		gp.pitch = 1.0f;
		m_lastSoundPlayed = Sound::PlayOneShot(m_lastSound, gp);
	}

	m_kind = kind;
	m_seed = seed;
	m_lastStart[kind] = m_clock;
	m_age = 0.0f;
	m_soundStopped = false;
	m_phase = Phase::Playing;
	m_pendingKind = -1;
	++m_loops;
	++m_totalStarts;
	if (m_target == GoalExplosionStyle::kRandomSetting) {
		m_lastRandomKind = kind;
	}
}

void GoalExplosionPreview::Update(float deltaSeconds)
{
	const float dt = (deltaSeconds > 0.1f) ? 0.1f : ((deltaSeconds < 0.0f) ? 0.0f : deltaSeconds);
	m_clock += dt;

	bool started = false;
	if (m_phase == Phase::Playing) {
		m_age += dt;
		if (!m_soundStopped && m_age >= kSoundStopAt) {
			Sound::StopSoundsByName(Sound::kGoalVariantGroup, kSoundStopFade);
			m_soundStopped = true;
		}
		if (m_age >= kSoundStopAt + kGapSeconds) {
			// 次の回: 待ちの時間は済んだ扱いで、すぐ選んで始める。
			m_effect.reset();
			m_phase = Phase::Waiting;
			m_rest = kRestSeconds;
			m_pendingKind = -1;
		}
	} else if (m_phase == Phase::Waiting) {
		m_rest += dt;
	}

	if (m_phase == Phase::Waiting && m_rest >= kRestSeconds) {
		if (m_pendingKind < 0) {
			m_pendingKind = ChooseKind();
		}
		if (m_clock - m_lastStart[m_pendingKind] >= kSameKindGuard) {
			Start(m_pendingKind);
			started = true;
		}
	}

	// 演出を進める(始めたフレームも、試合と同じく同じフレームで1回進める)。
	if (m_effect) {
		m_effect->Update(dt);
		if (m_effect->IsFinished()) {
			m_effect.reset();
		}
	}
	if (started) {
		m_age = dt;	// 演出の時計と同じ(始めたフレームに dt だけ進む)
	}
}

void GoalExplosionPreview::Draw3D(const Vector3& cameraPosition)
{
	if (!m_effect) {
		return;
	}
	if (g_drawsMeasured < 2) {
		const auto t0 = std::chrono::steady_clock::now();
		m_effect->Draw3D(cameraPosition);
		const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
		if (g_drawsMeasured == 0) {
			g_firstDrawMs = ms;
			LOG_INFO("GoalExplosionPreview", "first preview draw: %.1f ms (includes loading the goal explosion shader and textures)", ms);
		} else {
			g_secondDrawMs = ms;
			LOG_INFO("GoalExplosionPreview", "second preview draw: %.2f ms", ms);
		}
		++g_drawsMeasured;
		return;
	}
	m_effect->Draw3D(cameraPosition);
}

void GoalExplosionPreview::Draw2D()
{
	if (m_effect) {
		m_effect->Draw2D();
	}
}

void GoalExplosionPreview::ReleaseSharedGpu()
{
	const EffectDef& def = GoalExplosionDef();
	if (def.release) {
		def.release();
	}
}

double GoalExplosionPreview::FirstDrawMs() { return g_firstDrawMs; }
double GoalExplosionPreview::SecondDrawMs() { return g_secondDrawMs; }
