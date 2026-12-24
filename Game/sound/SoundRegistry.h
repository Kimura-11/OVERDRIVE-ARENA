#pragma once
//==============================================================================
// SoundRegistry.h
//
//   「どの出来事(GameEvents)に、どの音を、どう鳴らすか」の規則の一覧と、それを実行する部品。
//   演出システム(effects/EffectRegistry.cpp)と同じ形で、規則は SoundRegistry.cpp の RegisterAllSoundRules に1行ずつ並べる
//   (自動登録は使わない。順番を明確にし、審査会で追いやすくするため)。新しい音を足すときは、sounds.csv に音を足し、
//   この関数に1行足すだけで、システム本体は変えない。
//
//   規則: 出来事の種類 → カタログの音の名前。強さ(strength)を音量に変換する(strengthLow以下で volumeLow、strengthHigh以上で volumeHigh、
//   間は直線。strengthHigh <= strengthLow なら強さは使わず volumeHigh)。spatial=trueなら出来事の位置(ワールド座標)で3Dに鳴らす。
//   ピッチは規則ごとの固定値。音の名前は、変化版の組の名前でもよい(組の中から鳴らすたびにランダムに選ぶ。揺れは sounds.csv の列)。
//   音を鳴らすかどうか(EventSoundsEnabled)の判断は呼ぶ側(SoundSystem)がする。ここは規則を実行するだけ。
//==============================================================================
#include "../gameplay/GameEvents.h"
#include <vector>

namespace Sound {

	struct SoundRule {
		GameEvents::Type type = GameEvents::Type::Count;
		const char* sound = "";			// カタログの音の名前
		bool spatial = true;
		float strengthLow = 0.0f;
		float strengthHigh = 0.0f;
		float volumeLow = 1.0f;
		float volumeHigh = 1.0f;
		float pitch = 1.0f;
		// 強さで音の組を選ぶ規則(3-4。ボールに触れた音だけが使う)。soundLow/soundHighが両方あるとき、強さがHitSoftMax未満なら soundLow、
		// HitHardMin以上なら soundHigh、間なら sound を鳴らす(分け目は SoundSettings の Mapping)。どれも音の名前か、変化版の組の名前。
		const char* soundLow = nullptr;
		const char* soundHigh = nullptr;
		// 4回目: true なら2段の選び方(車の衝突が使う)。強さが CarHitHardMin 以上なら soundHigh、未満なら soundLow(sound は使わない)。
		bool twoWayBand = false;
		// 5回目: 0より大きいなら「止める規則」。この出来事で、sound という名前の鳴っている声を stopFadeSeconds のフェードアウトで止める
		// (何も鳴らさない。KickoffStart でゴールの音を止めるのが使う)。
		float stopFadeSeconds = 0.0f;
		// ゴール爆発(2026-11-25): true なら、鳴らす音を出来事の variant から決める(GoalExplosionStyle::SoundName。種類の行の名前で鳴らす。
		// 組 goal_variant の名前では鳴らさない=ランダムに選ばれてエフェクトと食い違うため)。音量は強さで0.8〜1.0倍。
		bool goalVariant = false;
		// ブーストパッド(2026-11-28): 0以上なら、出来事の value がこの値と同じときだけ鳴らす(BoostPickup の小=0・大=1 の鳴らし分け)。既定 -1 は条件なし。
		int valueEquals = -1;
		// ブーストパッド(2026-11-28): あれば、出来事の slot が自分の車(GameEvents::LocalSlot)でないとき、この関数の値を音量に掛ける(0以下なら鳴らさない)。
		// 既定(nullptr)は倍率なし。どちらも既定のままなら、規則は今までと同じに動く(末尾に足したので、既存の { } の並びの初期化も変わらない)。
		float (*otherSlotVolume)() = nullptr;
		// ゴールの枠のカーン(2026-12-01): あれば、この関数が true を返す出来事では鳴らさない(BallBounce のポストの印)。
		bool (*skipIf)(const GameEvents::Event&) = nullptr;
		// ゴールの枠のカーン(2026-12-01): あれば、この関数の値を音量に掛ける(0以下なら声を取らずに鳴らさない。GoalPostHit の車の分=GoalPostCarVolume)。
		float (*volumeScale)(const GameEvents::Event&) = nullptr;
	};

	class SoundRegistry {
	public:
		void Add(const SoundRule& rule) { m_rules.push_back(rule); }
		int Count() const { return static_cast<int>(m_rules.size()); }
		const SoundRule& Get(int index) const { return m_rules[index]; }

		// 出来事に合う規則を全て実行する。鳴らした音の数を返す(間隔・優先度・声の数の規則で鳴らされなかった分は数えない)。
		int Handle(const GameEvents::Event& e) const;

		// 強さ → 音量(上の規則)。検証用に公開。
		static float VolumeFor(const SoundRule& rule, float strength);

		// 規則で最後に鳴らした音の名前と音量(揺れを掛ける前。検証用。GET_SOUND の sound_last_rule_*。2026-11-28)。
		static const char* LastRuleSound();
		static float LastRuleVolume();

	private:
		std::vector<SoundRule> m_rules;
	};

	void RegisterAllSoundRules(SoundRegistry& registry);

	// ゴール爆発の10行の組の名前(sounds.csv の group 列)。止める規則(KickoffStart・ReplayStart)とポーズの一時停止はこの組の名前で行う。
	constexpr const char* kGoalVariantGroup = "goal_variant";
	// 観客の歓声の組の名前(2026-12-01。sounds.csv の group 列。crowd_cheer_01 / _02)。sound/CrowdSoundController が鳴らす(この一覧の規則ではない)。
	constexpr const char* kCrowdCheerGroup = "crowd_cheer";

} // namespace Sound
