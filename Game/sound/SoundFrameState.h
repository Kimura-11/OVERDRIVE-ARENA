#pragma once
//==============================================================================
// SoundFrameState.h
//
//   車の状態を、サウンド(ループの音)へ渡すための読み取り専用の写し。ArenaScene::draw が毎フレーム作って
//   Sound::SetFrameState で渡す(演出の EffectFrameState と同じ形)。車(Car)はサウンドを知らない。
//   ヘッドレスでは draw が呼ばれず、サウンド自体も作られない。
//==============================================================================
#include "../system/CommonTypes.h"
#include <cstdint>

namespace Sound {

	struct SoundCarState {
		bool valid = false;						// この車がいるか(ボットが無いときはfalse)
		Vector3 position;						// 車の位置(当たり判定の中心)
		Vector3 velocity;						// 車の速度[m/s](3D)
		bool canDrive = false;					// 走行可能(接地)
		bool boosting = false;					// ブーストの推力がかかっている
		float powerslideAmount = 0.0f;			// パワースライドの量(0〜1)
		float supersonicThreshold = 22.0f;		// 超音速の開始速度[m/s](Car::GetSupersonicThreshold())
	};

	struct SoundFrameState {
		static constexpr int kMaxCars = 6;		// 車1台につきループ4種。ループの上限12(Voices/MaxLoopVoices)で足りるのは3台まで(6台のときは優先度・距離で選ばれる)
		bool active = false;					// アリーナのシーンが動いているか
		SoundCarState cars[kMaxCars];			// スロット番号(0=プレイヤー, 1=ボット)で並ぶ
		// 観客のざわめきのループ(2026-12-01。sound/CrowdSoundController)。active とは別に持つ(リプレイ中は車のループを止めるが、ざわめきは鳴らし続ける)。
		bool crowdActive = false;				// ざわめきを鳴らすか(試合のアリーナで、ロード画面の待ちでないとき)
		float crowdExcitement = 0.0f;			// 観客の盛り上がり度(0〜1。gameplay/CrowdMood のいちばん盛り上がっている組の値)
		// 観客の歓声(単発)のきっかけ: 観客が数えた「歓声を上げた回数」(ゴールとリプレイの中のゴール)。増えたら CrowdSoundController が歓声を鳴らす。
		uint32_t crowdCheerSerial = 0;
		float crowdCheerVolume = 1.0f;			// そのときの歓声の音量(ゴール1.0、リプレイの中のゴール0.7=見た目の盛り上がりと同じ倍率)
	};

} // namespace Sound
