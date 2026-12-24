#include "VoicePool.h"
#include "SoundSettings.h"
#include <algorithm>

namespace Sound {

	void VoicePool::Init(IAudioBackend* backend, const SoundBank* bank)
	{
		m_backend = backend;
		m_bank = bank;
		m_slots = {};
		m_lastStartTime.assign(bank ? static_cast<size_t>(bank->Count()) : 0u, -1.0e9);
		m_pausable.assign(bank ? static_cast<size_t>(bank->Count()) : 0u, 0);
		m_startPausableStopped = false;
		m_time = 0.0;
		m_stats = Stats{};
	}

	int VoicePool::FindFreeSlot() const
	{
		for (int i = 0; i < kSlotCount; ++i) {
			if (!m_slots[i].used) return i;
		}
		return -1;
	}

	int VoicePool::CountActive(bool loop, SoundId sameSound) const
	{
		int n = 0;
		for (const Slot& s : m_slots) {
			if (!s.used || s.fadingOut) continue;
			if (sameSound != kInvalidSound) {
				if (s.sound == sameSound) ++n;
			} else if (s.loop == loop) {
				++n;
			}
		}
		return n;
	}

	int VoicePool::PickVictim(bool loop, SoundId id, int priority, bool sameSoundOnly) const
	{
		int best = -1;
		for (int i = 0; i < kSlotCount; ++i) {
			const Slot& s = m_slots[i];
			if (!s.used || s.fadingOut) continue;
			if (sameSoundOnly ? (s.sound != id) : (s.loop != loop)) continue;
			if (s.priority > priority) continue;	// 鳴らしたい音より大事な声は奪わない
			if (best < 0 || s.priority < m_slots[best].priority || (s.priority == m_slots[best].priority && s.startTime < m_slots[best].startTime)) {
				best = i;
			}
		}
		return best;
	}

	void VoicePool::Release(int slotIndex)
	{
		Slot& s = m_slots[slotIndex];
		if (s.voice != kInvalidHandle) {
			m_backend->DestroyVoice(s.voice);
		}
		s = Slot{};
	}

	void VoicePool::BeginFadeOut(int slotIndex, float fadeSeconds)
	{
		Slot& s = m_slots[slotIndex];
		if (!s.used || s.fadingOut) return;
		// 空きが無くなっても困らないよう、フェードの長さが0ならすぐ止める。
		if (fadeSeconds <= 1.0e-4f) {
			Release(slotIndex);
			return;
		}
		s.fadingOut = true;
		s.fadeSeconds = fadeSeconds;
	}

	void VoicePool::ApplyToBackend(Slot& s, const SoundDef& def)
	{
		const float volume = def.volume * s.userVolume * s.gain;
		m_backend->SetVoiceVolume(s.voice, volume);
		m_backend->SetVoicePitch(s.voice, std::clamp(s.pitch, 0.5f, 2.0f));
		if (s.spatialVoice) {
			m_backend->SetVoiceEmitter(s.voice, s.hasPos, s.pos, def.minDistance, def.maxDistance, SoundSettings::DistanceScale());
		}
	}

	int VoicePool::StartVoice(SoundId id, const PlayParams& params, bool loop)
	{
		const SoundDef* def = m_bank ? m_bank->Get(id) : nullptr;
		if (!def || def->loadFailed || def->buffer == kInvalidHandle || !m_backend) {
			++m_stats.rejectedNoSound;
			return -1;
		}
		// 最小間隔(同じ音を短い間に何度も鳴らさない)。
		if (def->minIntervalSeconds > 0.0f && (m_time - m_lastStartTime[id]) < static_cast<double>(def->minIntervalSeconds)) {
			++m_stats.rejectedInterval;
			return -1;
		}

		// 優先度 = 音の優先度 + 鳴らす側の加算(自分の車のループは+2。ボットの音に奪われにくくする)。
		const int priority = def->priority + params.priorityBonus;

		// 音ごとの同時数。
		if (CountActive(loop, id) >= def->maxVoices) {
			const int victim = PickVictim(loop, id, priority, true);
			if (victim < 0) {
				++m_stats.rejectedPriority;
				return -1;
			}
			BeginFadeOut(victim, SoundSettings::LoopFadeSeconds());
			++m_stats.stolen;
		}
		// 全体の上限(単発とループは別々)。
		const int cap = loop ? SoundSettings::MaxLoopVoices() : SoundSettings::MaxOneShotVoices();
		while (CountActive(loop, kInvalidSound) >= cap) {
			const int victim = PickVictim(loop, id, priority, false);
			if (victim < 0) {
				++m_stats.rejectedPriority;
				return -1;
			}
			BeginFadeOut(victim, SoundSettings::LoopFadeSeconds());
			++m_stats.stolen;
		}

		int slot = FindFreeSlot();
		if (slot < 0) {
			// 配列が一杯(フェードアウト中が多い)。奪える相手をフェードなしですぐ止める。
			const int victim = PickVictim(loop, id, priority, false);
			if (victim < 0) {
				++m_stats.rejectedPriority;
				return -1;
			}
			Release(victim);
			++m_stats.stolen;
			slot = victim;
		}

		const VoiceHandle voice = m_backend->CreateVoice(def->buffer, def->bus, loop, params.startSeconds);
		if (voice == kInvalidHandle) {
			++m_stats.rejectedNoSound;
			return -1;
		}

		Slot& s = m_slots[slot];
		s = Slot{};
		s.used = true;
		s.loop = loop;
		s.sound = id;
		s.voice = voice;
		s.priority = priority;
		s.generation = m_nextGeneration++;
		s.startTime = m_time;
		s.fadeSeconds = params.fadeSeconds >= 0.0f ? params.fadeSeconds : SoundSettings::LoopFadeSeconds();
		s.userVolume = std::max(0.0f, params.volume);
		s.pitch = params.pitch;
		s.hasPos = params.hasPosition;
		s.pos = params.position;
		s.spatialVoice = def->spatial && def->channels == 1;
		s.noDuck = params.noDuck;
		s.gain = (loop && s.fadeSeconds > 1.0e-4f) ? 0.0f : 1.0f;	// ループは0から立ち上げる(音の出だしのブチッを避ける)
		ApplyToBackend(s, *def);		// 鳴らし始める前に、音量・ピッチ・位置を入れておく
		const bool pausable = id >= 0 && id < static_cast<SoundId>(m_pausable.size()) && m_pausable[id];
		if (pausable && m_startPausableStopped) {
			s.paused = true;	// ポーズ中に始まったゴールの音は止めた状態で作る(再開で鳴らし始める)
		} else {
			m_backend->StartVoice(voice);
		}

		m_lastStartTime[id] = m_time;
		++m_stats.played;
		m_stats.lastSound = id;
		m_stats.lastPitch = params.pitch;			// 検証用(GET_SOUND): 直近に鳴らした声のピッチ・音量(音ごとの基準の音量は含まない)
		m_stats.lastVolume = s.userVolume;
		m_stats.lastPriority = priority;
		return slot;
	}

	bool VoicePool::PlayOneShot(SoundId id, const PlayParams& params)
	{
		return StartVoice(id, params, false) >= 0;
	}

	LoopHandle VoicePool::StartLoop(SoundId id, const PlayParams& params)
	{
		LoopHandle h;
		const int slot = StartVoice(id, params, true);
		if (slot >= 0) {
			h.index = slot;
			h.generation = m_slots[slot].generation;
		}
		return h;
	}

	bool VoicePool::IsLoopActive(LoopHandle handle) const
	{
		if (handle.index < 0 || handle.index >= kSlotCount) return false;
		const Slot& s = m_slots[handle.index];
		return s.used && s.loop && !s.fadingOut && s.generation == handle.generation;
	}

	bool VoicePool::UpdateLoop(LoopHandle handle, const PlayParams& params)
	{
		if (!IsLoopActive(handle)) return false;
		Slot& s = m_slots[handle.index];
		s.userVolume = std::max(0.0f, params.volume);
		s.pitch = params.pitch;
		s.hasPos = params.hasPosition;
		s.pos = params.position;
		return true;
	}

	void VoicePool::StopLoop(LoopHandle handle, float fadeSeconds)
	{
		if (!IsLoopActive(handle)) return;
		BeginFadeOut(handle.index, fadeSeconds >= 0.0f ? fadeSeconds : SoundSettings::LoopFadeSeconds());
	}

	void VoicePool::StopAll(bool immediate)
	{
		for (int i = 0; i < kSlotCount; ++i) {
			if (!m_slots[i].used) continue;
			if (immediate) Release(i);
			else BeginFadeOut(i, SoundSettings::LoopFadeSeconds());
		}
	}

	void VoicePool::StopAllExceptBus(Bus keep, float fadeSeconds)
	{
		for (int i = 0; i < kSlotCount; ++i) {
			const Slot& s = m_slots[i];
			if (!s.used || s.fadingOut) continue;
			const SoundDef* def = m_bank ? m_bank->Get(s.sound) : nullptr;
			if (def && def->bus == keep) continue;
			BeginFadeOut(i, fadeSeconds);
		}
	}

	int VoicePool::StopByName(SoundId id, float fadeSeconds)
	{
		int n = 0;
		for (int i = 0; i < kSlotCount; ++i) {
			const Slot& s = m_slots[i];
			if (!s.used || s.fadingOut || s.sound != id) continue;
			BeginFadeOut(i, fadeSeconds);
			++n;
		}
		return n;
	}

	void VoicePool::SetPausableSounds(const std::vector<SoundId>& ids)
	{
		std::fill(m_pausable.begin(), m_pausable.end(), 0);
		for (SoundId id : ids) {
			if (id >= 0 && id < static_cast<SoundId>(m_pausable.size())) m_pausable[id] = 1;
		}
	}

	int VoicePool::SetPausablePaused(bool paused)
	{
		int n = 0;
		for (Slot& s : m_slots) {
			if (!s.used || s.paused == paused) continue;
			if (s.sound < 0 || s.sound >= static_cast<SoundId>(m_pausable.size()) || !m_pausable[s.sound]) continue;
			m_backend->SetVoicePaused(s.voice, paused);
			s.paused = paused;
			++n;
		}
		return n;
	}

	bool VoicePool::PeekPausableVoice(std::string& name, double& position, bool& paused) const
	{
		for (const Slot& s : m_slots) {
			if (!s.used || s.sound < 0 || s.sound >= static_cast<SoundId>(m_pausable.size()) || !m_pausable[s.sound]) continue;
			const SoundDef* def = m_bank ? m_bank->Get(s.sound) : nullptr;
			name = def ? def->name : "?";
			position = m_backend->VoicePositionSeconds(s.voice);
			paused = s.paused;
			return true;
		}
		return false;
	}

	void VoicePool::SyncBankSize()
	{
		const size_t n = m_bank ? static_cast<size_t>(m_bank->Count()) : 0u;
		if (m_lastStartTime.size() < n) m_lastStartTime.resize(n, -1.0e9);
		if (m_pausable.size() < n) m_pausable.resize(n, 0);
	}

	bool VoicePool::PeekLoop(LoopHandle handle, double& positionSeconds, float& gain) const
	{
		if (!IsLoopActive(handle)) return false;
		const Slot& s = m_slots[handle.index];
		positionSeconds = m_backend->VoicePositionSeconds(s.voice);
		gain = s.gain;
		return true;
	}

	int VoicePool::CountVoicesOf(SoundId id, int* fadingOut, float* maxGain) const
	{
		int active = 0, fading = 0;
		float best = 0.0f;
		for (const Slot& s : m_slots) {
			if (!s.used || s.sound != id) continue;
			if (s.fadingOut) ++fading;
			else ++active;
			best = std::max(best, s.gain);
		}
		if (fadingOut) *fadingOut = fading;
		if (maxGain) *maxGain = best;
		return active;
	}

	bool VoicePool::AnyVoiceOf(const std::vector<SoundId>& ids) const
	{
		for (const Slot& s : m_slots) {
			if (!s.used || s.noDuck) continue;	// ダッキングに数えない声(タイトルの起動演出の爆発の音。段階③)
			for (SoundId id : ids) {
				if (s.sound == id) return true;
			}
		}
		return false;
	}

	std::string VoicePool::DescribeVoices() const
	{
		std::string text;
		for (const Slot& s : m_slots) {
			if (!s.used) continue;
			const SoundDef* def = m_bank ? m_bank->Get(s.sound) : nullptr;
			if (!text.empty()) text += ",";
			text += def ? def->name : "?";
			text += ":";
			text += def ? BusName(def->bus) : "?";
			text += s.loop ? ":L" : ":S";
			text += (def && def->spatial) ? ":3D" : ":2D";
			if (s.fadingOut) text += ":F";
			if (s.paused) text += ":P";
			if (s.noDuck) text += ":N";	// ダッキングに数えない声(段階③)
		}
		return text.empty() ? "none" : text;
	}

	void VoicePool::Update(float deltaSeconds)
	{
		if (!m_backend || !m_bank) return;
		m_time += static_cast<double>(deltaSeconds);

		int oneShot = 0, loops = 0, fading = 0;
		for (int i = 0; i < kSlotCount; ++i) {
			Slot& s = m_slots[i];
			if (!s.used) continue;
			const SoundDef* def = m_bank->Get(s.sound);

			// 鳴り終わった単発の片付け(ループは止めるまで終わらない)。
			if (!def || m_backend->IsVoiceFinished(s.voice)) {
				Release(i);
				continue;
			}

			const float step = s.fadeSeconds > 1.0e-4f ? deltaSeconds / s.fadeSeconds : 1.0f;
			if (s.fadingOut) {
				s.gain -= step;
				if (s.gain <= 0.0f) {
					Release(i);
					continue;
				}
			} else if (s.gain < 1.0f) {
				s.gain = std::min(1.0f, s.gain + step);
			}
			ApplyToBackend(s, *def);

			if (s.fadingOut) ++fading;
			else if (s.loop) ++loops;
			else ++oneShot;
		}
		m_stats.activeOneShot = oneShot;
		m_stats.activeLoop = loops;
		m_stats.fading = fading;
	}

} // namespace Sound
