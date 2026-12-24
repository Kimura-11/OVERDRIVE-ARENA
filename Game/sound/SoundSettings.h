#pragma once
//==============================================================================
// SoundSettings.h
//
//   サウンドの保存グループ「Sound」(settings/Sound.ini)。全体・ミックスの値だけを置く
//   (音ごとの中身の値は Game/assets/sound/sounds.csv)。起動時(Sound::Init)に保存済みの値を読み込む(Renderグループと同じ形)。
//   ラベルとツリー名は全てASCII(保存キーが「Volume/MasterVolume」のような英数字になるので、文字コードのフラグは要らない)。
//
//   [保存キー(最初に決めた名前。変えると保存済みの値が読まれなくなる)と既定値]
//     Volume   : MasterVolume 0.8 / SfxVolume 1.0 / UiVolume 1.0 / BgmVolume 0.6 / EventSoundsEnabled ON (3-4で既定をONにした。以前はOFF)
//     Voices   : MaxOneShotVoices 32 / MaxLoopVoices 12
//     Fade     : LoopFadeSeconds 0.04 / FocusFadeSeconds 0.15
//     Focus    : UnfocusedVolume 0.0 (最小化・前面でないときの音量の倍率。0=無音)
//     Listener : ListenerAtCar ON (聞き手の位置を自分の車にする。OFFならカメラ) / DistanceScale 1.0 (3Dの聞こえる距離の倍率)
//     Engine   : EnginePitchMin 0.6 / EnginePitchMax 1.8 / EngineVolumeIdle 0.25 / EngineVolumeMax 0.8 / EngineSpeedMax 23 / EngineSmoothing 12
//                (エンジン音のループの鳴らし方。使うのは 3-3 の配線から)
//     Detection: BallBounceMinApproach 1.5 / BallBounceCooldown 0.10 (ボールの跳ね返りの出来事の検出。ArenaScene::update が物理側へ毎フレーム渡す)
//     Mapping  : HitSoftMax 6 / HitHardMin 16 (3-4。ボールに触れた音の弱・中・強の分け目。強さは車とボールの相対速度[m/s])
//                CarHitHardMin 8 (4回目。車の衝突の音の弱・強の分け目。強さは接近の速さ[m/s]。Sound.ini は22項目→23項目)
//                BoostPickupBotVolume 0.6 (2026-11-28。ブーストパッドを取った音の、自分の車以外の倍率。0=鳴らさない。Sound.ini は23項目→24項目)
//     Crowd    : CrowdLoopIdle 0.3 / CrowdLoopExcited 1.0 (2026-12-01. crowd murmur loop gain. Sound.ini 24 -> 26 items)
//     ゴールの枠のカーン(2026-12-01。Sound.ini は26項目→31項目):
//       Detection: GoalPostMinApproach 3.0 / GoalPostCooldown 0.25 / GoalPostMargin 0.15 (gameplay/GoalPostHit の判定)
//       Mapping  : GoalPostReplacesBounce ON (ポストの跳ね返りでは ball_bounce を鳴らさない) / GoalPostCarVolume 0.0 (車の分。0=鳴らさない)
//     Bgm      : DropSeconds 6.41 (2026-12-09。曲 gravity_drop_menu.wav のサビ。以前は仮の6.5) / AvOffsetMs 0 / MatchFadeOutSeconds 0.6 / ReturnFadeInSeconds 1.0 / DuckVolume 0.35 / DuckReleaseSeconds 0.5
//                (2026-12-08、段階②。メニューの BGM。Sound.ini は31項目→37項目。DropSeconds・AvOffsetMs は段階③で使う。BGM の音量は Volume/BgmVolume)
//==============================================================================

namespace SoundSettings {

	// 起動時に呼ぶ。settings/Sound.ini があれば読み込む。
	void LoadSaved();

	// ImGuiの調整UI(Tune::を使うので、保存・読み込み・描画の3通りに使い回せる)。
	void DrawTuningUI();
	// そのうちツリー Bgm だけ(DrawTuningUI の最後でも呼ぶ=保存グループ Sound に入る)。ウィンドウ「BGM」が描く。
	void DrawBgmTuningUI();

	// 設定画面(menu/SettingsStore。段階5a)が読み書きする4つの音量。値は0〜1(保存キーは Volume/MasterVolume など。変えない)。
	enum class Volume { Master, Bgm, Sfx, Ui };
	float GetVolume(Volume which);
	void SetVolume(Volume which, float value);	// 範囲(0〜1)に丸めて、すぐ効く(SoundSystem は毎フレーム読む)。保存はしない
	float DefaultVolume(Volume which);			// 既定値(Master 0.8 / Bgm 0.6 / Sfx 1.0 / Ui 1.0)
	// settings/Sound.ini を(まだ読んでいなければ)読む。ヘッドレスは Sound::Init を通らないので、設定画面が先にこれを呼ぶ。
	void EnsureLoaded();
	// Sound.ini へ全項目を保存する(ImGuiの保存と同じ内容)。
	bool Save();

	float MasterVolume();
	float SfxVolume();
	float UiVolume();
	float BgmVolume();
	bool EventSoundsEnabled();
	// 検証用(RPC SET_SOUND)。保存はしない(ImGuiの保存ボタンを押せば、そのときの値が保存される)。
	void SetEventSoundsEnabled(bool enabled);

	int MaxOneShotVoices();
	int MaxLoopVoices();

	float LoopFadeSeconds();
	float FocusFadeSeconds();
	float UnfocusedVolume();

	bool ListenerAtCar();
	float DistanceScale();

	float EnginePitchMin();
	float EnginePitchMax();
	float EngineVolumeIdle();
	float EngineVolumeMax();
	float EngineSpeedMax();
	float EngineSmoothing();

	float BallBounceMinApproach();
	float BallBounceCooldown();

	// ボールに触れた音の強さ(相対速度[m/s])の分け目。HitSoftMax未満=弱、HitHardMin以上=強、間=中。HitHardMinはHitSoftMax以上に丸める。
	float HitSoftMax();
	float HitHardMin();
	// 車の衝突の音の強さ(接近の速さ[m/s])の分け目(4回目)。CarHitHardMin未満=弱(car_hit_soft)、以上=強(car_hit_hard)。
	float CarHitHardMin();
	// ブーストパッドを取った音(2026-11-28)の、自分の車(GameEvents::LocalSlot。観戦中は追っているボット)以外の音量の倍率(Mapping/BoostPickupBotVolume、既定0.6、0=鳴らさない)。
	// RPC SET_SOUND pad_bot_volume= の一時の値があればそれを返す(一時の値は保存しない。ImGui の保存ボタンで書かれるのは保存値のほう)。
	float BoostPickupBotVolume();
	float BoostPickupBotVolumeSaved();
	void SetBoostPickupBotVolumeOverride(float value);	// 負=一時の値をやめる
	float BoostPickupBotVolumeOverride();				// 一時の値(負=無し)
	// crowd murmur loop (2026-12-01, Crowd tree): gain at excitement 0 and 1 (lerp). sound/CrowdSoundController.
	float CrowdLoopIdle();
	float CrowdLoopExcited();
	// ゴールの枠に当たった判定(2026-12-01。Detection。gameplay/GoalPostHit を ArenaScene が呼ぶときの値)。
	float GoalPostMinApproach();	// 接近の速さの下限[m/s](既定3.0)
	float GoalPostCooldown();		// 同じ相手・同じゴールで続けて出さない間隔[s](既定0.25)
	float GoalPostMargin();			// 判定の範囲 = 帯の幅 + この余裕[m](既定0.15)
	// 鳴らし方(Mapping)。
	bool GoalPostReplacesBounce();	// 既定オン: ポストの印の付いた BallBounce では ball_bounce を鳴らさない
	float GoalPostCarVolume();		// 車がポストに当たったときのカーンの倍率(既定0=鳴らさない)
	// メニューの BGM(2026-12-08、段階②。ツリー Bgm)。
	float BgmDropSeconds();			// 曲のサビの始まり[秒](既定6.41=曲 gravity_drop_menu.wav のサビ。2026-12-09。以前は仮の6.5)
	float BgmAvOffsetMs();			// 音と絵のずれ[ミリ秒](段階③で使う)
	float BgmMatchFadeOutSeconds();	// 試合へ入るときのフェードアウト(既定0.6)
	float BgmReturnFadeInSeconds();	// 試合から戻ったときの、曲の頭からのフェードイン(既定1.0)
	float BgmDuckVolume();			// ゴール爆発のプレビューの音が鳴っている間の倍率(既定0.35)
	float BgmDuckReleaseSeconds();	// ダッキングから戻る秒数(既定0.5)

	// 声の数の上限(VoicePoolの配列の大きさ)。MaxOneShotVoices / MaxLoopVoices のスライダーの最大もこの値。
	constexpr int kPoolOneShotCapacity = 32;
	constexpr int kPoolLoopCapacity = 12;

} // namespace SoundSettings
