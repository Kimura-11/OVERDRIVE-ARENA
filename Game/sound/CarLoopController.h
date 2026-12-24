#pragma once
//==============================================================================
// CarLoopController.h
//
//   車ごとのループの音(エンジン・ブースト・超音速・パワースライド)を、毎フレームの車の状態(SoundFrameState)で
//   鳴らし始め・止め・音量とピッチを動かす部品。声の数・奪い合い・フェードは VoicePool が受け持つ(ここは札を持つだけ)。
//   ループの音は、カタログの loop_engine / loop_boost / loop_supersonic / loop_powerslide(sounds.csv)。
//   エンジンの音量・ピッチは速さ(EngineSpeedMax で0〜1)に比例して動かし、EngineSmoothing で追従させる(Sound.ini の Engine)。
//   超音速の判定は、ブーストのエフェクトと同じ式(gameplay/SupersonicGate.h)を使う。
//   3-4: ブーストは、推力が始まった瞬間(前のフレームは無し→今は有り)に、出だしの単発 boost_start(組)と boost_loop(ループ)を同時に
//   鳴らし始める。止めるときはループだけを0.15秒のフェードで止める(立ち上がりは0.10秒)。全体の LoopFadeSeconds は変えず、ブーストだけに掛ける。
//   4回目: 超音速も同じ形。入った瞬間に出だしの単発 supersonic_start(組)を鳴らし、ループは0.15秒で立ち上がり、止めるときは0.40秒のフェード
//   (超音速のループだけ)。
//   5回目: パワースライドのループは、止めるときのフェードだけ0.15秒(立ち上がりと、エンジンの止め方は全体の LoopFadeSeconds のまま)。
//   出だしの単発(boost_start・supersonic_start)は車ごとに間引く(ブースト0.15秒・超音速1.0秒。鳴ったときから数える。sounds.csv の min_interval は0)。
//   自分の車(GameEvents::LocalSlot)のループは優先度に+2(ボットの音に奪われないように。声の上限12を超えたときだけ効く)。
//==============================================================================
#include "SoundTypes.h"
#include "SoundFrameState.h"

namespace Sound {

	class CarLoopController {
	public:
		enum Kind { Engine = 0, Boost, Supersonic, Powerslide, KindCount };

		void Init();	// カタログの音の名前から番号を引く(SoundBankを読んだ後)
		// enabled=falseのときは、鳴っているループを全て止める。
		void Update(float deltaSeconds, const SoundFrameState& frame, bool enabled);
		void StopAll();

		// 検証用(GET_SOUND): 今鳴っているループの数、超音速の判定が立っている車の数
		int ActiveLoops() const;
		bool SupersonicGate(int slot) const { return slot >= 0 && slot < SoundFrameState::kMaxCars && m_cars[slot].supersonicGate; }
		bool LoopActive(int slot, Kind kind) const;
		uint32_t BoostStarts() const { return m_boostStarts; }			// ブーストの出だしの音(boost_start)を鳴らした回数
		int LastBoostStartSlot() const { return m_lastBoostStartSlot; }	// 最後に出だしの音を鳴らした車のスロット(無ければ-1)
		uint32_t SupersonicStarts() const { return m_supersonicStarts; }	// 超音速の出だしの音(supersonic_start)を鳴らした回数(4回目)
		int LastSupersonicStartSlot() const { return m_lastSupersonicStartSlot; }

	private:
		struct CarLoops {
			LoopHandle handle[KindCount];
			float retry[KindCount] = {};		// 鳴らせなかったとき、次に試すまでの時間
			bool boostPrev = false;				// 前のフレームでブーストの推力がかかっていたか(押した瞬間の検出)
			bool supersonicGate = false;
			bool powerslideOn = false;
			bool engineSmoothInit = false;
			float engineVolume = 0.0f;
			float enginePitch = 1.0f;
			float boostStartCooldown = 0.0f;		// 出だしの単発を、この秒数が0になるまで鳴らさない(5回目。車ごとの間引き)
			float supersonicStartCooldown = 0.0f;
		};
		void Ensure(CarLoops& car, Kind kind, bool want, const PlayParams& params, float dt);
		void StopCar(CarLoops& car);

		SoundId m_ids[KindCount] = { kInvalidSound, kInvalidSound, kInvalidSound, kInvalidSound };
		CarLoops m_cars[SoundFrameState::kMaxCars];
		uint32_t m_boostStarts = 0;
		int m_lastBoostStartSlot = -1;
		uint32_t m_supersonicStarts = 0;
		int m_lastSupersonicStartSlot = -1;
	};

} // namespace Sound
