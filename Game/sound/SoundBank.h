#pragma once
//==============================================================================
// SoundBank.h
//
//   音のカタログ(Game/assets/sound/sounds.csv)を読み、全ての音を起動時にバックエンドへ渡しておく入れ物。
//   [カタログの形] UTF-8、1行目が見出し行、「#」で始まる行はコメント、カンマ区切り(引用符なし)。列の順は見出しで決まり、
//     name        音の名前(英数字と_)。コードからはこの名前で呼ぶ
//     file        assets/sound/ からの相対パス(WAV)。空・読めない・対応外の形式なら、仮の音を作って警告ログを出す
//     bus         sfx / ui / bgm
//     volume      この音の基準の音量(既定1.0)
//     loop        0/1
//     spatial     0/1(1は3D。ステレオのファイルはモノにして鳴らす。警告ログを出す)
//     priority    声が足りないとき、小さい方から奪う(既定5)
//     max_voices  この音の同時数(既定4)。超えたら一番古い同じ音を奪う
//     min_interval  同じ音を鳴らす最小の間隔[秒](既定0)
//     min_distance / max_distance  3Dの減衰[m](既定3 / 60)
//     ph_shape / ph_freq / ph_seconds  仮の音の作り方(sine/square/noise/click/engine/chord、周波数[Hz]、長さ[秒])
//     group       変化版の組の名前(省略可。3-4)。同じ名前の音が1つの組になり、組の名前で鳴らすと毎回1つをランダムに選ぶ(直前と同じ音は避ける)
//     pitch_jitter / volume_jitter  単発を鳴らすたびの揺れの幅(省略可。0.04=±4%)。ループには掛けない
//   (見出しに無い列は省略として扱う。古いカタログもそのまま読める)
//   音ごとの中身の値はこのCSVに置き、全体・ミックスの値(バス音量・声の数など)は Tune:: の「Sound」グループに置く。
//==============================================================================
#include "SoundTypes.h"
#include "IAudioBackend.h"
#include "WavDecoder.h"
#include <map>

namespace Sound {

	class SoundBank {
	public:
		struct LoadReport {
			int total = 0;			// カタログの音の数
			int fromFile = 0;		// ファイルから読めた数
			int placeholders = 0;	// 仮の音にした数(ファイル無し・失敗を含む)
			int failed = 0;			// バックエンドに波形を渡せなかった数(鳴らせない)
			bool catalogMissing = false;
		};

		// カタログと音声ファイルを読み、波形をバックエンドへ渡す(全て起動時に済ませる)。
		LoadReport Load(const std::string& catalogPath, const std::string& soundDirectory, const IAudioDecoder& decoder, IAudioBackend& backend);

		SoundId Find(const std::string& name) const;
		const SoundDef* Get(SoundId id) const;
		int Count() const { return static_cast<int>(m_sounds.size()); }
		const LoadReport& GetReport() const { return m_report; }

		// 変化版の組(カタログの group 列が同じ音の集まり)。無ければnullptr。
		const std::vector<SoundId>* FindGroup(const std::string& name) const;
		int GroupCount() const { return static_cast<int>(m_groups.size()); }
		// 確認用(Test の音量の補正)。この音の基準の音量だけを実行中に変える(CSVへは書かない)。
		void SetVolume(SoundId id, float volume);
		// コードで作った音を足す(2026-12-08。BGM の確認用の仮の音 bgm_sync_test)。カタログの行ではないので LoadReport の数には入れない。
		// 足したら VoicePool::SyncBankSize() を呼ぶこと。失敗したら kInvalidSound。
		SoundId AddGenerated(const SoundDef& def, const PcmData& pcm, IAudioBackend& backend);
		// 音の波形を作り直す(新しいバッファを作って差し替える。古いバッファは終了まで残る=鳴っている声はそのまま)。
		bool ReplaceWaveform(SoundId id, const PcmData& pcm, IAudioBackend& backend);

	private:
		std::vector<SoundDef> m_sounds;
		std::map<std::string, std::vector<SoundId>> m_groups;
		LoadReport m_report;
	};

} // namespace Sound
