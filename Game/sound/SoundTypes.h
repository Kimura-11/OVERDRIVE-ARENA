#pragma once
//==============================================================================
// SoundTypes.h
//
//   サウンドシステム(sound/)の共通の型。XAudio2などの外部APIの型はここには出さない
//   (バックエンドの差し替え・無音のバックエンド(NullBackend)を成り立たせるため)。
//==============================================================================
#include <cstdint>
#include <string>
#include <vector>
#include "../system/CommonTypes.h"

namespace Sound {

	// 音の系統(バス)。Master → Sfx / Ui / Bgm の3系統。音量はバスごとに掛かる。
	enum class Bus : int { Sfx = 0, Ui = 1, Bgm = 2, Count = 3 };
	const char* BusName(Bus bus);

	using SoundId = int;				// カタログ(SoundBank)の番号
	constexpr SoundId kInvalidSound = -1;
	using BufferHandle = int;			// バックエンドが持つ「鳴らす元の波形」の番号
	using VoiceHandle = int;			// バックエンドが持つ「今鳴っている1つの音」の番号
	constexpr int kInvalidHandle = -1;

	// デコード済みの波形(16ビット整数のPCM)。チャンネルは1(モノ)か2(ステレオ)。
	struct PcmData {
		uint32_t sampleRate = 0;
		uint16_t channels = 0;
		std::vector<int16_t> samples;	// フレーム×チャンネルの順に並ぶ
		uint32_t Frames() const { return channels ? static_cast<uint32_t>(samples.size() / channels) : 0u; }
	};

	// ファイルが無いときにコードで作る「仮の音」の種類(sounds.csv の ph_shape)。
	enum class PlaceholderShape { Sine, Square, Noise, Click, Engine, Chord };

	// カタログ(Game/assets/sound/sounds.csv)の1行。音ごとの中身の値はCSVに置く(全体・ミックスの値はTune::のSoundグループ)。
	struct SoundDef {
		std::string name;
		std::string file;				// assets/sound/ からの相対パス。空、または読めなければ仮の音を作る
		Bus bus = Bus::Sfx;
		float volume = 1.0f;			// この音の基準の音量(0〜)
		bool loop = false;
		bool spatial = false;			// 3D(位置で左右・距離が決まる)。trueの音はモノにして鳴らす
		int priority = 5;				// 大きいほど大事。声(ボイス)が足りないとき、低い方から奪う
		int maxVoices = 4;				// この音を同時に鳴らせる最大数(超えたら一番古い同じ音を奪う)
		float minIntervalSeconds = 0.0f;	// 同じ音をもう一度鳴らすまでの最小の間隔(これより短ければ鳴らさない)
		float minDistance = 3.0f;		// 3Dの音が減衰し始める距離[m](これ以内は一定)
		float maxDistance = 60.0f;		// 3Dの音が聞こえなくなる距離[m]
		std::string group;				// 変化版の組の名前(空=組に入らない)。同じ組の音から、鳴らすたびに1つをランダムに選ぶ(3-4)
		float pitchJitter = 0.0f;		// 単発を鳴らすたびに、ピッチへ掛ける揺れの幅(0.04=±4%)。ループには掛けない(3-4)
		float volumeJitter = 0.0f;		// 同じく音量の揺れの幅(0.08=±8%)(3-4)

		// 仮の音の作り方
		PlaceholderShape phShape = PlaceholderShape::Sine;
		float phFreq = 440.0f;
		float phSeconds = 0.2f;

		// 読み込み後に決まる値
		float csvVolume = 1.0f;			// カタログに書かれた音量(Test の音量の補正は volume だけを動かし、これは変えない)
		bool placeholder = false;		// 仮の音か
		bool loadFailed = false;		// バックエンドに波形を渡せなかった(鳴らせない)
		BufferHandle buffer = kInvalidHandle;
		uint16_t channels = 0;
		uint32_t sampleRate = 0;
		float durationSeconds = 0.0f;
	};

	// 鳴らすときの指定。
	struct PlayParams {
		bool hasPosition = false;		// falseなら位置なし(3Dの音は聞き手の位置=中央で鳴る)
		Vector3 position = Vector3::Zero;	// ワールド座標[m]
		float volume = 1.0f;			// 音ごとの基準の音量に掛ける
		float pitch = 1.0f;				// 再生速度の比。0.5〜2.0に丸める
		float fadeSeconds = -1.0f;		// ループの出入りのフェード。負なら Fade/LoopFadeSeconds を使う
		int priorityBonus = 0;			// 音の優先度に足す値(自分の車のループが、ボットの音に奪われないようにする。3-4)
		double startSeconds = 0.0;		// 鳴らし始める位置[秒](2026-12-08、段階③。0=頭から。ループは最後まで鳴ったら頭へ戻る)。今はメニューの BGM の「演出を飛ばしたらサビへ」だけが使う
		bool noDuck = false;			// true なら、この声はメニューの BGM のダッキングの判定に数えない(2026-12-08、段階③。タイトルの起動演出の爆発の音)
	};

	// 聞き手(リスナー)の姿勢。左手系(X3DAudioと同じ: xは左から右、yは下から上、zは手前から奥)。
	struct ListenerPose {
		Vector3 position = Vector3::Zero;
		Vector3 front = Vector3(0.0f, 0.0f, 1.0f);
		Vector3 up = Vector3(0.0f, 1.0f, 0.0f);
	};

	// ループの音を後から操作するための札。世代番号で、古い札が別の音を操作しないようにする。
	struct LoopHandle {
		int index = -1;
		uint32_t generation = 0;
		bool IsValid() const { return index >= 0; }
	};

} // namespace Sound
