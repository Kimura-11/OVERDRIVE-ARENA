#include "CrowdSoundController.h"
#include "SoundSystem.h"
#include "SoundSettings.h"
#include "SoundRegistry.h"
#include <algorithm>

namespace Sound {

	namespace {
		constexpr float kRetrySeconds = 0.5f;		// 声が取れなかったとき、次に試すまでの時間(毎フレーム試して統計を汚さない)
		constexpr float kPitchExcited = 1.04f;		// 盛り上がり度1のときの高さ(少しだけ上げて、熱気を出す)
	}

	void CrowdSoundController::Init()
	{
		m_id = FindSound("crowd_ambience_loop");
		m_handle = LoopHandle{};
		m_retry = 0.0f;
		m_gain = 0.0f;
	}

	void CrowdSoundController::StopAll()
	{
		if (m_handle.IsValid()) StopLoop(m_handle, kFadeOutSeconds);
		m_handle = LoopHandle{};
		m_retry = 0.0f;
		m_gain = 0.0f;
		m_serialValid = false;	// 次に鳴らせるようになった最初のフレームは、歓声の回数を覚えるだけ
	}

	bool CrowdSoundController::LoopActive() const
	{
		return m_handle.IsValid() && IsLoopActive(m_handle);
	}

	void CrowdSoundController::Update(float dt, const SoundFrameState& frame, bool enabled)
	{
		m_retry = std::max(0.0f, m_retry - dt);
		if (!enabled || !frame.crowdActive || m_id == kInvalidSound) {
			StopAll();
			return;
		}
		// 歓声: 観客が数えた回数が増えたら1回鳴らす(1フレームに2回以上増えても1回だけ)。
		if (m_serialValid && frame.crowdCheerSerial != m_lastSerial) {
			PlayParams c;
			c.hasPosition = false;
			c.volume = std::max(0.0f, frame.crowdCheerVolume);
			if (PlayOneShot(kCrowdCheerGroup, c)) {
				++m_cheers;
				m_lastCheerVolume = c.volume;
			} else {
				++m_cheerSkipped;
			}
		}
		m_lastSerial = frame.crowdCheerSerial;
		m_serialValid = true;

		const float e = std::clamp(frame.crowdExcitement, 0.0f, 1.0f);
		PlayParams p;
		p.hasPosition = false;	// 位置なし(ステレオのまま鳴らす。観客は全方向にいる)
		p.volume = SoundSettings::CrowdLoopIdle() + (SoundSettings::CrowdLoopExcited() - SoundSettings::CrowdLoopIdle()) * e;
		p.pitch = 1.0f + (kPitchExcited - 1.0f) * e;
		p.fadeSeconds = kFadeInSeconds;
		m_gain = p.volume;
		if (LoopActive()) {
			UpdateLoop(m_handle, p);
		} else if (m_retry <= 0.0f) {
			m_handle = StartLoop(m_id, p);
			if (m_handle.IsValid()) {
				++m_starts;
			} else {
				m_retry = kRetrySeconds;
			}
		}
	}

} // namespace Sound
