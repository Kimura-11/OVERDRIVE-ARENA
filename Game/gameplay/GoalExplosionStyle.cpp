#include "GoalExplosionStyle.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <random>
#include "../system/TuningStore.h"

// 日本語の表示名(ImGui のコンボ)を持つので、Game.vcxproj でこのファイルだけ /execution-charset:utf-8・PCH なし・ForcedInclude 空にしている。
// 保存キー(ラベル)は英数字だけなので、表示名を変えても Effect.ini の値は読める。

namespace GoalExplosionStyle {

	namespace {
		struct State {
			int setting = Fire;			// 既定は炎(Release には設定画面が無いので、保存ファイルが無ければ炎)
			float speedLow = 5.0f;		// これ以下の速さで I=0.5
			float speedHigh = 35.0f;	// これ以上の速さで I=1.5
			int lastPicked = -1;
			std::mt19937 rng{ std::random_device{}() };	// 専用の乱数(起動ごとに変わる。テストは SetRandomSeed)
		};
		State& S()
		{
			static State s;
			return s;
		}

		// 4番は GOAL文字(2026-12-07。以前は銀河)。
		const char* const kIds[Count] = { "fire", "ice", "lightning", "fireworks", "letters", "meteor", "tornado", "cyber", "beat", "aurora" };
		const char* const kSounds[Count] = { "goal_fire_01", "goal_ice_01", "goal_lightning_01", "goal_fireworks_01", "goal_letters_01",
			"goal_meteor_01", "goal_tornado_01", "goal_cyber_01", "goal_beat_01", "goal_aurora_01" };
		const char* const kDisplay[Count + 1] = { "炎", "氷", "雷", "花火", "GOAL文字", "隕石", "竜巻", "サイバー", "音波", "オーロラ", "ランダム" };
		// GOAL! の文字を消し終える時刻(負=いつもの時間割)。
		const float kGoalTextEnd[Count] = { -1.0f, -1.0f, -1.0f, -1.0f, 0.9f, -1.0f, -1.0f, -1.0f, -1.0f, -1.0f };
	}

	float GoalTextEndSeconds(int kind) { return kGoalTextEnd[Normalize(kind)]; }

	const char* Id(int kind) { return kIds[Normalize(kind)]; }
	const char* SoundName(int kind) { return kSounds[Normalize(kind)]; }
	const char* DisplayName(int kind)
	{
		if (kind == kRandomSetting) return kDisplay[Count];
		return kDisplay[Normalize(kind)];
	}

	int FromId(const char* id)
	{
		if (!id) return -1;
		if (std::strcmp(id, "random") == 0) return kRandomSetting;
		for (int i = 0; i < Count; ++i) {
			if (std::strcmp(id, kIds[i]) == 0) return i;
		}
		// 数字でも受ける(0〜10)。
		if (id[0] >= '0' && id[0] <= '9') {
			const int n = std::atoi(id);
			if (n >= 0 && n <= kRandomSetting) return n;
		}
		return -1;
	}

	int Setting() { return S().setting; }
	void SetSetting(int setting) { S().setting = std::clamp(setting, 0, static_cast<int>(kRandomSetting)); }

	int Pick()
	{
		State& s = S();
		int kind = s.setting;
		if (kind < 0 || kind >= Count) {
			// ランダム: 直前と同じ種類を避ける(残りの9種類から一様に)。
			const int n = (s.lastPicked >= 0) ? Count - 1 : Count;
			kind = static_cast<int>(std::uniform_int_distribution<int>(0, n - 1)(s.rng));
			if (s.lastPicked >= 0 && kind >= s.lastPicked) ++kind;
		}
		s.lastPicked = kind;
		return kind;
	}

	uint32_t NextSeed()
	{
		uint32_t v = static_cast<uint32_t>(S().rng());
		return v ? v : 0x9E3779B9u;
	}

	void SetRandomSeed(uint32_t seed)
	{
		S().rng.seed(seed);
		S().lastPicked = -1;
	}

	int LastPicked() { return S().lastPicked; }

	float Intensity(float ballSpeed)
	{
		const State& s = S();
		const float span = std::max(0.1f, s.speedHigh - s.speedLow);
		return 0.5f + std::clamp((ballSpeed - s.speedLow) / span, 0.0f, 1.0f);
	}
	float IntensitySpeedLow() { return S().speedLow; }
	float IntensitySpeedHigh() { return S().speedHigh; }

	void DrawSettingItems()
	{
		State& s = S();
		Tune::Combo("GoalExplosionType", &s.setting, kDisplay, Count + 1);
		Tune::SliderFloat("IntensitySpeedLow(m/s, I=0.5)", &s.speedLow, 0.0f, 30.0f, "%.1f");
		Tune::SliderFloat("IntensitySpeedHigh(m/s, I=1.5)", &s.speedHigh, 5.0f, 60.0f, "%.1f");
		if (s.speedHigh < s.speedLow + 0.1f) s.speedHigh = s.speedLow + 0.1f;
	}

} // namespace GoalExplosionStyle
