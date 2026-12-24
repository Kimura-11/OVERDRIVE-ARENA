#include "CarLoopController.h"
#include "SoundSystem.h"
#include "SoundSettings.h"
#include "../gameplay/SupersonicGate.h"
#include "../gameplay/GameEvents.h"
#include <algorithm>
#include <cmath>

namespace Sound {

	namespace {
		constexpr float kRetrySeconds = 0.5f;			// 声が取れなかったとき、次に試すまでの時間(毎フレーム試して統計を汚さない)
		constexpr float kPowerslideOn = 0.30f;			// パワースライド量がこれ以上で鳴らし始め、(下の値)未満で止める
		constexpr float kPowerslideOff = 0.10f;
		constexpr float kPowerslideSpeedFull = 8.0f;	// この速さ[m/s]でパワースライドの音が最大
		constexpr float kBoostFadeIn = 0.10f;			// ブーストのループの立ち上がり[秒](出だしの音と重ねる。他のループは Fade/LoopFadeSeconds)
		constexpr float kBoostFadeOut = 0.15f;			// ブーストのループを止めるときのフェード[秒]
		constexpr float kSupersonicFadeIn = 0.15f;		// 超音速のループの立ち上がり[秒](4回目。超音速の筋の出始めの時間に合わせた。他のループは Fade/LoopFadeSeconds)
		constexpr float kSupersonicFadeOut = 0.40f;		// 超音速のループを止めるときのフェード[秒](筋の消え始めの時間に合わせた)
		constexpr float kPowerslideFadeOut = 0.15f;		// パワースライドのループを止めるときのフェード[秒](5回目。止まり際の余韻。パワースライドのループだけ。全体の LoopFadeSeconds は変えない)
		constexpr float kBoostStartCooldown = 0.15f;		// ブーストの出だしの音を、同じ車で続けて鳴らさない間隔[秒](5回目。車ごと。鳴らしたときから数える)
		constexpr float kSupersonicStartCooldown = 1.0f;	// 超音速の出だしの音を、同じ車で続けて鳴らさない間隔[秒](5回目。車ごと。鳴らしたときから数える)
		constexpr int kLocalPriorityBonus = 2;			// 自分の車のループの優先度に足す値
		const char* const kBoostStartGroup = "boost_start";	// 出だしの音の組(sounds.csv の group 列)
		const char* const kSupersonicStartGroup = "supersonic_start";	// 超音速に入った瞬間の単発の組(4回目)

		float Lerp(float a, float b, float t) { return a + (b - a) * t; }
	}

	void CarLoopController::Init()
	{
		m_ids[Engine] = FindSound("loop_engine");
		m_ids[Boost] = FindSound("loop_boost");
		m_ids[Supersonic] = FindSound("loop_supersonic");
		m_ids[Powerslide] = FindSound("loop_powerslide");
		for (CarLoops& c : m_cars) c = CarLoops{};
	}

	void CarLoopController::StopCar(CarLoops& car)
	{
		for (int k = 0; k < KindCount; ++k) {
			if (car.handle[k].IsValid()) StopLoop(car.handle[k]);
			car.handle[k] = LoopHandle{};
			car.retry[k] = 0.0f;
		}
		car.boostPrev = false;
		car.supersonicGate = false;
		car.powerslideOn = false;
		car.engineSmoothInit = false;
		car.boostStartCooldown = 0.0f;
		car.supersonicStartCooldown = 0.0f;
	}

	void CarLoopController::StopAll()
	{
		for (CarLoops& c : m_cars) StopCar(c);
	}

	int CarLoopController::ActiveLoops() const
	{
		int n = 0;
		for (const CarLoops& c : m_cars) {
			for (int k = 0; k < KindCount; ++k) {
				if (c.handle[k].IsValid() && IsLoopActive(c.handle[k])) ++n;
			}
		}
		return n;
	}

	bool CarLoopController::LoopActive(int slot, Kind kind) const
	{
		if (slot < 0 || slot >= SoundFrameState::kMaxCars) return false;
		const LoopHandle& h = m_cars[slot].handle[kind];
		return h.IsValid() && IsLoopActive(h);
	}

	void CarLoopController::Ensure(CarLoops& car, Kind kind, bool want, const PlayParams& params, float dt)
	{
		LoopHandle& h = car.handle[kind];
		const bool active = h.IsValid() && IsLoopActive(h);
		car.retry[kind] = std::max(0.0f, car.retry[kind] - dt);
		if (want) {
			if (active) {
				UpdateLoop(h, params);
			} else if (m_ids[kind] != kInvalidSound && car.retry[kind] <= 0.0f) {
				h = StartLoop(m_ids[kind], params);
				if (!h.IsValid()) car.retry[kind] = kRetrySeconds;
			}
		} else {
			// フェードアウトで止まる(奪われて無効になっていても安全)。ブースト・超音速だけ専用の時間、他は全体の LoopFadeSeconds。
			float fadeOut = -1.0f;	// 負なら全体の LoopFadeSeconds
			if (kind == Boost) fadeOut = kBoostFadeOut;
			else if (kind == Supersonic) fadeOut = kSupersonicFadeOut;
			else if (kind == Powerslide) fadeOut = kPowerslideFadeOut;
			if (h.IsValid()) StopLoop(h, fadeOut);
			h = LoopHandle{};
		}
	}

	void CarLoopController::Update(float dt, const SoundFrameState& frame, bool enabled)
	{
		for (int i = 0; i < SoundFrameState::kMaxCars; ++i) {
			CarLoops& car = m_cars[i];
			const SoundCarState& s = frame.cars[i];
			if (!enabled || !frame.active || !s.valid) {
				StopCar(car);
				continue;
			}

			const float speed = s.velocity.Length();
			const float ratio = std::clamp(speed / SoundSettings::EngineSpeedMax(), 0.0f, 1.0f);

			// エンジン: 速さに比例した音量とピッチ。追従(指数的な平滑化)で段差を作らない。最初のフレームは目標へそろえる。
			const float targetVolume = Lerp(SoundSettings::EngineVolumeIdle(), SoundSettings::EngineVolumeMax(), ratio);
			const float targetPitch = Lerp(SoundSettings::EnginePitchMin(), SoundSettings::EnginePitchMax(), ratio);
			if (!car.engineSmoothInit) {
				car.engineVolume = targetVolume;
				car.enginePitch = targetPitch;
				car.engineSmoothInit = true;
			} else {
				const float a = 1.0f - std::exp(-SoundSettings::EngineSmoothing() * dt);
				car.engineVolume += (targetVolume - car.engineVolume) * a;
				car.enginePitch += (targetPitch - car.enginePitch) * a;
			}
			car.boostStartCooldown = std::max(0.0f, car.boostStartCooldown - dt);
			car.supersonicStartCooldown = std::max(0.0f, car.supersonicStartCooldown - dt);
			PlayParams p;
			p.hasPosition = true;
			p.position = s.position;
			p.priorityBonus = (i == GameEvents::LocalSlot()) ? kLocalPriorityBonus : 0;

			PlayParams engine = p;
			engine.volume = car.engineVolume;
			engine.pitch = car.enginePitch;
			Ensure(car, Engine, true, engine, dt);

			// ブースト: 推力がかかっている間。始まった瞬間に出だしの単発を重ねる(ループは0.10秒で立ち上がり、止めるときは0.15秒のフェード)。
			PlayParams boost = p;
			boost.fadeSeconds = kBoostFadeIn;
			// 出だしの単発は車ごとに間引く(音の行の min_interval は0。ボットと自分が近い時間に始めても、片方が消されないように)。
			// 間隔は「実際に鳴ったとき」から数える(声が取れず鳴らなかったときは数えない)。
			if (s.boosting && !car.boostPrev && car.boostStartCooldown <= 0.0f) {
				if (PlayOneShot(kBoostStartGroup, p)) {
					car.boostStartCooldown = kBoostStartCooldown;
					++m_boostStarts;
					m_lastBoostStartSlot = i;
				}
			}
			car.boostPrev = s.boosting;
			Ensure(car, Boost, s.boosting, boost, dt);

			// 超音速: ブーストのエフェクトと同じ式(3Dの速さ、開始以上でON・開始-1m/s未満でOFF)。
			// 入った瞬間(前のフレームは無し→今は有り)に出だしの単発 supersonic_start を鳴らし、ループは0.15秒で立ち上がる(止めるときは0.40秒のフェード)。
			const bool supersonicPrev = car.supersonicGate;
			car.supersonicGate = SupersonicGate::Update(car.supersonicGate, speed, s.supersonicThreshold, SupersonicGate::kDefaultHysteresis);
			if (car.supersonicGate && !supersonicPrev && car.supersonicStartCooldown <= 0.0f) {
				if (PlayOneShot(kSupersonicStartGroup, p)) {
					car.supersonicStartCooldown = kSupersonicStartCooldown;
					++m_supersonicStarts;
					m_lastSupersonicStartSlot = i;
				}
			}
			PlayParams ss = p;
			ss.fadeSeconds = kSupersonicFadeIn;
			ss.pitch = Lerp(0.9f, 1.2f, ratio);
			Ensure(car, Supersonic, car.supersonicGate, ss, dt);

			// パワースライド: 接地中に量が立ち上がっている間(ヒステリシスつき)。量と速さが大きいほど大きく・高く。
			if (s.canDrive && s.powerslideAmount >= kPowerslideOn) car.powerslideOn = true;
			if (!s.canDrive || s.powerslideAmount < kPowerslideOff) car.powerslideOn = false;
			PlayParams slide = p;
			slide.volume = std::clamp(s.powerslideAmount, 0.0f, 1.0f) * std::clamp(speed / kPowerslideSpeedFull, 0.0f, 1.0f);
			slide.pitch = Lerp(0.8f, 1.2f, ratio);
			Ensure(car, Powerslide, car.powerslideOn, slide, dt);
		}
	}

} // namespace Sound
