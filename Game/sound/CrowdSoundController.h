#pragma once
//==============================================================================
// CrowdSoundController.h(2026-12-01)
//
//   観客のざわめきのループ(カタログの crowd_ambience_loop。ステレオ・位置なし・Sfx バス)を、毎フレームの SoundFrameState の
//   crowdActive / crowdExcitement で鳴らし始め・止め・音量を動かす部品(CarLoopController と同じ形)。声の数・奪い合い・フェードは VoicePool。
//   音量 = CrowdLoopIdle 〜 CrowdLoopExcited(Sound.ini の Crowd)を盛り上がり度で直線に混ぜた値。高さは盛り上がるほど少し上げる(1.0〜1.04倍)。
//   盛り上がり度は ArenaScene が観客(gameplay/Crowd)から読んで渡すので、見た目と音の大きさの変化は同じ曲線になる。
//   ループの優先度は sounds.csv の 7(自分の車のループ 7〜9 以下、ボットの車のループ 5〜7 以上。3v3 の計算は docs/handoff/06 の15章)。
//   ゴールの歓声(単発。組 crowd_cheer)もここで鳴らす: 観客(gameplay/Crowd)が自分の読み手で数えた「歓声を上げた回数」(crowdCheerSerial)が
//   増えたフレームに、crowdCheerVolume の音量で1回鳴らす(SoundRegistry の規則にしない理由: 見た目の盛り上がりと同じ出来事の解釈から鳴らす。
//   既存の規則の数・出来事で鳴らした数は変わらない)。歓声はこの Update の最初(出来事の規則より前)に鳴らすので、同じフレームのゴールの音が後になる。
//   歓声は止めない(キックオフ・リプレイの始まりの頃には自然に小さくなっている。シーンを出るときは ResetScene が止める)。
//==============================================================================
#include "SoundTypes.h"
#include "SoundFrameState.h"

namespace Sound {

	class CrowdSoundController {
	public:
		void Init();	// カタログの音の名前から番号を引く(SoundBankを読んだ後)
		// enabled=false か frame.crowdActive=false のときは止める(フェードアウト)。
		void Update(float deltaSeconds, const SoundFrameState& frame, bool enabled);
		void StopAll();

		// 検証用(GET_SOUND)
		bool LoopActive() const;
		float Gain() const { return m_gain; }
		uint32_t Starts() const { return m_starts; }
		uint32_t Cheers() const { return m_cheers; }			// 歓声を鳴らした回数
		uint32_t CheerSkipped() const { return m_cheerSkipped; }	// きっかけはあったが鳴らせなかった回数(声の規則・オフ)
		float LastCheerVolume() const { return m_lastCheerVolume; }

		static constexpr float kFadeInSeconds = 1.0f;	// 鳴らし始め(アリーナに入ったとき・奪われた後の再開)の立ち上がり
		static constexpr float kFadeOutSeconds = 0.5f;	// 止めるとき(ロード画面の待ち・EventSoundsEnabled をオフ)のフェード

	private:
		SoundId m_id = kInvalidSound;
		LoopHandle m_handle;
		float m_retry = 0.0f;		// 声が取れなかったとき、次に試すまでの時間
		float m_gain = 0.0f;		// 直近に渡した音量(検証用)
		uint32_t m_starts = 0;		// 鳴らし始めた回数
		bool m_serialValid = false;	// 前のフレームの歓声の回数を覚えているか(アリーナに入った最初のフレームは鳴らさず覚えるだけ)
		uint32_t m_lastSerial = 0;
		uint32_t m_cheers = 0;
		uint32_t m_cheerSkipped = 0;
		float m_lastCheerVolume = 0.0f;
	};

} // namespace Sound
