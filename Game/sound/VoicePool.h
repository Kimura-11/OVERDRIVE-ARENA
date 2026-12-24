#pragma once
//==============================================================================
// VoicePool.h
//
//   鳴らしている声(ボイス)の管理。単発(最大32)とループ(最大12)の数の上限、優先度での奪い合い、音ごとの同時数
//   (max_voices)と最小間隔(min_interval)、ループのフェードイン・アウト、3Dの位置の更新をここで行う。
//   バックエンドが声の終わりを知らせるコールバックは使わない(スレッドの競合を作らないため)。毎フレーム Update で
//   IAudioBackend::IsVoiceFinished を問い合わせる(ポーリング)。
//
//   [奪い合いの規則] 声が足りない(全体の上限・音ごとの上限)とき、鳴らしたい音の優先度が、鳴っている声のうち一番低い優先度
//   以上なら、その中で一番古い声を奪う(フェードアウトして止める)。それより低ければ鳴らさない(rejectedPriority)。
//   [フェード] ループは出入りで LoopFadeSeconds(音量の傾き)をかける。単発は出だしにフェードを掛けず(波形の側の包みで済ませる)、
//   奪われたときだけフェードアウトする。フェード中の声は上限の数に入れず、配列が一杯ならフェードなしですぐ止める。
//==============================================================================
#include "SoundTypes.h"
#include "IAudioBackend.h"
#include "SoundBank.h"
#include <array>

namespace Sound {

	class VoicePool {
	public:
		struct Stats {
			int activeOneShot = 0;			// 鳴っている単発(フェードアウト中を除く)
			int activeLoop = 0;				// 鳴っているループ(フェードアウト中を除く)
			int fading = 0;					// フェードアウト中
			uint32_t played = 0;			// 鳴らした総数
			uint32_t rejectedInterval = 0;	// 最小間隔のため鳴らさなかった数
			uint32_t rejectedPriority = 0;	// 優先度が足りず鳴らさなかった数
			uint32_t rejectedNoSound = 0;	// 鳴らせない音(不明・読み込み失敗・バックエンドが声を作れない)
			uint32_t stolen = 0;			// 奪って止めた数
			SoundId lastSound = kInvalidSound;
			float lastPitch = 1.0f;			// 直近に鳴らした声のピッチ(丸める前の値)
			float lastVolume = 1.0f;		// 直近に鳴らした声の「鳴らす側の音量」(音ごとの基準の音量は掛けない)
			int lastPriority = 0;			// 直近に鳴らした声の優先度(加算を含む)
		};

		void Init(IAudioBackend* backend, const SoundBank* bank);

		// 単発を鳴らす。鳴らしたらtrue。
		bool PlayOneShot(SoundId id, const PlayParams& params);

		// ループを鳴らし始める。失敗したら無効な札を返す。
		LoopHandle StartLoop(SoundId id, const PlayParams& params);
		// 鳴っているループの音量・ピッチ・位置を変える(毎フレーム呼んでよい)。札が古ければ何もせずfalse。
		bool UpdateLoop(LoopHandle handle, const PlayParams& params);
		// フェードアウトして止める(fadeSecondsが負ならFade/LoopFadeSeconds)。
		void StopLoop(LoopHandle handle, float fadeSeconds = -1.0f);
		bool IsLoopActive(LoopHandle handle) const;

		// 全ての声を止める(immediate=falseならフェードアウト)。
		void StopAll(bool immediate);

		// (5回目) バスが keep 以外の声(単発・ループとも)を、fadeSeconds のフェードアウトで止める。アリーナを出るとき、Ui バス(画面操作の音)だけ残すのに使う。
		void StopAllExceptBus(Bus keep, float fadeSeconds);
		// (5回目) 指定した音の声(鳴っているもの全部)を、fadeSeconds のフェードアウトで止める。止めた数を返す。KickoffStart でゴールの音を止めるのに使う。
		int StopByName(SoundId id, float fadeSeconds);

		// ポーズ中に一時停止する音(2026-11-25。組 goal_variant = ゴールの音だけ)。ほかの音はポーズで止めない(Sfx バスを無音にするだけ)。
		void SetPausableSounds(const std::vector<SoundId>& ids);
		// startNewPaused=true の間に鳴らし始める一時停止の対象の声は、止めた状態で作る(ポーズ中に始まったゴールの音)。
		void SetPausableStartPaused(bool startNewPaused) { m_startPausableStopped = startNewPaused; }
		// 一時停止の対象の声を、まとめて止める(true)・続きから鳴らす(false)。変えた声の数を返す。
		int SetPausablePaused(bool paused);
		// 検証用: 一時停止の対象の声のうち最初の1つ(名前・再生位置[秒]・止めているか)。無ければ false。
		bool PeekPausableVoice(std::string& name, double& position, bool& paused) const;

		// BGM(2026-12-08、段階②)。
		// カタログに後から音を足した(SoundBank::AddGenerated)ときに、音ごとの配列を伸ばす。
		void SyncBankSize();
		// ループの声の再生位置[秒](鳴らし始めてからの合計。ループをまたいでも増え続ける)と、フェードの係数。札が古ければ false。
		bool PeekLoop(LoopHandle handle, double& positionSeconds, float& gain) const;
		// 指定した音の声の数(フェードアウト中を除く)。fadingOut にフェードアウト中の数、maxGain に全部の声のフェードの係数の最大を入れる。
		int CountVoicesOf(SoundId id, int* fadingOut, float* maxGain) const;
		// ids のどれかの声が鳴っているか(フェードアウト中も含む)。BGM のダッキングが使う。
		bool AnyVoiceOf(const std::vector<SoundId>& ids) const;

		// 毎フレーム: 終わった声の片付け、フェード、ピッチ・音量・3Dの位置の反映。
		void Update(float deltaSeconds);

		const Stats& GetStats() const { return m_stats; }

		// 検証用(GET_SOUND の sound_voice_list): 今使っている声の一覧。1つは「音の名前:バス:L(ループ)かS(単発):3Dか2D:F(フェードアウト中)」で、
		// 声ごとに「,」でつなぐ(空なら "none")。読み取りだけで、声の状態は変えない。
		std::string DescribeVoices() const;
		static constexpr int kSlotCount = 64;	// 単発32 + ループ12 + フェードアウト中の余裕

	private:
		struct Slot {
			bool used = false;
			bool loop = false;
			bool fadingOut = false;
			SoundId sound = kInvalidSound;
			VoiceHandle voice = kInvalidHandle;
			int priority = 0;
			uint32_t generation = 0;
			double startTime = 0.0;
			float gain = 1.0f;			// フェードの係数(0〜1)
			float fadeSeconds = 0.04f;	// このスロットのフェードの長さ
			float userVolume = 1.0f;
			float pitch = 1.0f;
			bool hasPos = false;
			Vector3 pos = Vector3::Zero;
			bool spatialVoice = false;	// モノの3Dの声か
			bool paused = false;		// 一時停止中(ポーズ中のゴールの音)
			bool noDuck = false;		// メニューの BGM のダッキングに数えない(PlayParams::noDuck。段階③)
		};

		int FindFreeSlot() const;
		// 声が足りないときに奪う相手を選ぶ。鳴らしたい音の優先度以下の中で、優先度が最小・一番古いもの。
		int PickVictim(bool loop, SoundId id, int priority, bool sameSoundOnly) const;
		int CountActive(bool loop, SoundId sameSound) const;
		int StartVoice(SoundId id, const PlayParams& params, bool loop);	// スロット番号。失敗は-1
		void Release(int slotIndex);					// すぐ止めて破棄
		void BeginFadeOut(int slotIndex, float fadeSeconds);
		void ApplyToBackend(Slot& s, const SoundDef& def);

		IAudioBackend* m_backend = nullptr;
		const SoundBank* m_bank = nullptr;
		std::array<Slot, kSlotCount> m_slots;
		std::vector<double> m_lastStartTime;			// 音ごとの最後に鳴らした時刻
		std::vector<char> m_pausable;					// 音ごとの「ポーズ中に一時停止する」印
		bool m_startPausableStopped = false;
		double m_time = 0.0;
		uint32_t m_nextGeneration = 1;
		Stats m_stats;
	};

} // namespace Sound
