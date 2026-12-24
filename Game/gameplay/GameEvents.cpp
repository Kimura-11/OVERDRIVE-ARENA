#include "GameEvents.h"
#include <array>

namespace GameEvents {

	namespace {
		constexpr int kQueueCapacity = 256;		// 描画側が1フレームに取り出す量に対して十分大きい固定長(リングバッファ)
		constexpr int kMaxCarSlots = 6;
		constexpr int kOnsetSlots = 16;			// PublishOnsetが覚えるkeyの数

		struct OnsetEntry {
			uint32_t key = 0;
			bool used = false;
			double lastSeen = 0.0;
		};

		// 読み手ごとの状態。cursorは「次に読む出来事」が積まれた通し番号(writtenと同じ数え方)。
		struct Reader {
			uint64_t cursor = 0;
			uint32_t popped = 0;
			uint32_t dropped = 0;
		};

		struct State {
			std::array<Event, kQueueCapacity> queue{};	// 通し番号 % kQueueCapacity の位置に積む(リングバッファ)
			uint64_t written = 0;		// 今までにqueueへ積んだ総数(収集が有効なときだけ増える)
			Reader readers[kMaxReaders];
			int readerCount = 1;		// 読み手0番(演出)は最初から存在する
			bool collecting = false;
			uint64_t nextSequence = 1;
			double clock = 0.0;
			Stats stats{};
			uint32_t carBodyId[kMaxCarSlots] = {};
			int localSlot = 0;			// この画面で操作している(カメラが見ている)車のスロット
			std::array<OnsetEntry, kOnsetSlots> onsets{};
			int muteDepth = 0;			// 消音の入れ子の数(0=消音なし。PushMute / PopMute)
		};

		State& S()
		{
			static State s;
			return s;
		}

		// リングバッファが一周して、まだ読んでいない出来事が上書きされていたら、その分を飛ばして数える。
		// (積むときに数えず、読む側の位置で数える。合計は今までの「溢れた分をその場で数える」方式と同じになる。)
		void SkipOverwritten(State& s, Reader& r)
		{
			const uint64_t oldest = s.written > static_cast<uint64_t>(kQueueCapacity) ? s.written - static_cast<uint64_t>(kQueueCapacity) : 0;
			if (r.cursor < oldest) {
				r.dropped += static_cast<uint32_t>(oldest - r.cursor);
				r.cursor = oldest;
			}
		}
	}

	void Publish(Event e)
	{
		State& s = S();
		if (s.muteDepth > 0) {
			return;	// 消音の間は積まない・数えない
		}
		const int typeIndex = static_cast<int>(e.type);
		if (typeIndex < 0 || typeIndex >= static_cast<int>(Type::Count)) {
			return;
		}
		++s.stats.published[typeIndex];

		if (e.slot < 0 && e.bodyId != 0) {
			for (int i = 0; i < kMaxCarSlots; ++i) {
				if (s.carBodyId[i] == e.bodyId) {
					e.slot = i;
					break;
				}
			}
		}
		if (e.otherSlot < 0 && e.otherBodyId != 0) {
			for (int i = 0; i < kMaxCarSlots; ++i) {
				if (s.carBodyId[i] == e.otherBodyId) {
					e.otherSlot = i;
					break;
				}
			}
		}
		if (e.type == Type::CarImpact && e.value >= 0 && e.value < 4) {
			++s.stats.impactByKind[e.value];
		}
		if (e.type == Type::BallBounce && e.value >= 0 && e.value < 3) {
			++s.stats.bounceByKind[e.value];
		}
		e.sequence = s.nextSequence++;
		s.stats.last = e;
		s.stats.lastByType[typeIndex] = e;
		if (!s.collecting) {
			return;
		}

		// 積むだけ。一周して上書きされた分は、各読み手が読むときに飛ばして数える(SkipOverwritten)。
		s.queue[static_cast<size_t>(s.written % static_cast<uint64_t>(kQueueCapacity))] = e;
		++s.written;
	}

	bool PublishOnset(const Event& e, uint32_t key, float quietSeconds)
	{
		State& s = S();
		if (s.muteDepth > 0) {
			return false;	// 消音の間は、立ち上がりの時刻も覚えない(後の本物の試合の判定に混ざらないように)
		}
		OnsetEntry* entry = nullptr;
		OnsetEntry* freeEntry = nullptr;
		OnsetEntry* oldest = nullptr;
		for (OnsetEntry& o : s.onsets) {
			if (o.used && o.key == key) {
				entry = &o;
				break;
			}
			if (!o.used) {
				if (!freeEntry) freeEntry = &o;
			} else if (!oldest || o.lastSeen < oldest->lastSeen) {
				oldest = &o;
			}
		}
		bool onset = false;
		if (!entry) {
			entry = freeEntry ? freeEntry : oldest;
			entry->used = true;
			entry->key = key;
			onset = true;
		} else {
			onset = (s.clock - entry->lastSeen) >= static_cast<double>(quietSeconds);
		}
		entry->lastSeen = s.clock;	// 続いている間は毎回更新する(最後に見た時刻)
		if (onset) {
			Publish(e);
		}
		return onset;
	}

	void AdvanceClock(float deltaSeconds)
	{
		if (S().muteDepth > 0) {
			return;
		}
		S().clock += static_cast<double>(deltaSeconds);
	}

	void PushMute()
	{
		++S().muteDepth;
	}

	void PopMute()
	{
		State& s = S();
		if (s.muteDepth > 0) {
			--s.muteDepth;
		}
	}

	bool IsMuted()
	{
		return S().muteDepth > 0;
	}

	void BindCarSlot(uint32_t bodyId, int slot)
	{
		if (slot >= 0 && slot < kMaxCarSlots) {
			S().carBodyId[slot] = bodyId;
		}
	}

	int SlotOfBody(uint32_t bodyId)
	{
		if (bodyId == 0) {
			return -1;
		}
		for (int s = 0; s < kMaxCarSlots; ++s) {
			if (S().carBodyId[s] == bodyId) {
				return s;
			}
		}
		return -1;
	}

	void ClearCarSlots()
	{
		for (uint32_t& id : S().carBodyId) {
			id = 0;
		}
	}

	void SetLocalSlot(int slot)
	{
		S().localSlot = slot;
	}

	int LocalSlot()
	{
		return S().localSlot;
	}

	bool InvolvesLocalSlot(const Event& e)
	{
		const int local = S().localSlot;
		return local >= 0 && (e.slot == local || e.otherSlot == local);
	}

	ReaderId AddReader()
	{
		State& s = S();
		if (s.readerCount >= kMaxReaders) {
			return -1;
		}
		const ReaderId id = s.readerCount++;
		s.readers[id] = Reader{};
		s.readers[id].cursor = s.written;	// 今までに積まれた分は読まない
		return id;
	}

	bool Pop(ReaderId reader, Event& out)
	{
		State& s = S();
		if (reader < 0 || reader >= s.readerCount) {
			return false;
		}
		Reader& r = s.readers[reader];
		SkipOverwritten(s, r);
		if (r.cursor >= s.written) {
			return false;
		}
		out = s.queue[static_cast<size_t>(r.cursor % static_cast<uint64_t>(kQueueCapacity))];
		++r.cursor;
		++r.popped;
		return true;
	}

	bool Pop(Event& out)
	{
		return Pop(kEffectReader, out);
	}

	ReaderStats GetReaderStats(ReaderId reader)
	{
		State& s = S();
		ReaderStats out;
		if (reader < 0 || reader >= s.readerCount) {
			return out;
		}
		Reader& r = s.readers[reader];
		SkipOverwritten(s, r);
		out.popped = r.popped;
		out.dropped = r.dropped;
		out.pending = static_cast<uint32_t>(s.written - r.cursor);
		return out;
	}

	void SetCollecting(bool collecting)
	{
		S().collecting = collecting;
		if (!collecting) {
			ClearQueue();
		}
	}

	bool IsCollecting()
	{
		return S().collecting;
	}

	void ClearQueue()
	{
		// 全ての読み手の位置を末尾へ進める(読まずに捨てる。捨てた数には数えない)。ただし、その前に一周して飛ばしていた分は数えておく。
		State& s = S();
		for (int i = 0; i < s.readerCount; ++i) {
			SkipOverwritten(s, s.readers[i]);
			s.readers[i].cursor = s.written;
		}
	}

	Stats GetStats()
	{
		State& s = S();
		const ReaderStats effect = GetReaderStats(kEffectReader);
		Stats out = s.stats;
		out.dropped = effect.dropped;
		out.popped = effect.popped;
		out.pending = effect.pending;
		return out;
	}

	const char* TypeName(Type t)
	{
		switch (t) {
		case Type::GoalScored: return "goal_scored";
		case Type::MatchStart: return "match_start";
		case Type::MatchReset: return "match_reset";
		case Type::MatchEnd: return "match_end";
		case Type::KickoffStart: return "kickoff_start";
		case Type::KickoffCount: return "kickoff_count";
		case Type::KickoffGo: return "kickoff_go";
		case Type::BallHit: return "ball_hit";
		case Type::CarJump: return "car_jump";
		case Type::CarDoubleJump: return "car_double_jump";
		case Type::CarFlip: return "car_flip";
		case Type::CarLand: return "car_land";
		case Type::CarImpact: return "car_impact";
		case Type::BallBounce: return "ball_bounce";
		case Type::ReplayGoalBurst: return "replay_goal_burst";
		case Type::ReplayStart: return "replay_start";
		case Type::BoostPickup: return "boost_pickup";
		case Type::GoalPostHit: return "goal_post_hit";
		case Type::OvertimeStart: return "overtime_start";
		default: return "unknown";
		}
	}

} // namespace GameEvents
