#pragma once
//==============================================================================
// GoalExplosionStyle.h
//
//   ゴール爆発(10種類。2026-11-25)の「種類」と「強さ」を決める小さな部品。ゲーム側(ArenaScene のゴール判定)・演出・サウンドの3つが使う。
//   ・ゲーム側は、ゴール1回につき1度だけ Pick() で種類を決め、GameEvents の出来事(variant・seed)に入れて積む。種類ごとの分岐は書かない。
//   ・演出(effects/defs/goalexplosion)とサウンド(sound/SoundRegistry)は、同じ出来事の variant を読むので、ランダムでも食い違わない。
//   ・強さ I(0.5〜1.5)は、出来事の strength(ボールの速さ[m/s])から Intensity() で求める(演出とサウンドが同じ式を使う)。
//   ・ランダムの乱数は、この部品専用(物理・ボット・キックオフ・ブースト・演出の形の乱数とは別)。テストでは SetRandomSeed で固定する。
//   設定(種類・強さの式)は Effect グループ(settings/Effect.ini)のツリー GoalExplosion に保存する(DrawSettingItems)。
//==============================================================================
#include <cstdint>

namespace GoalExplosionStyle {

	// 種類の番号(保存値・出来事の variant・RPC の番号。並びは変えない)。
	// 4番は 2026-12-07 に銀河(Galaxy)から GOAL文字(Letters)へ置き換えた。末尾に足さず番号を引き継いだのは、ランダムの番号
	// (kRandomSetting = Count)が種類の数そのものなので、種類を末尾に足すとランダムの保存値(10)が新しい種類にずれるため。
	// 銀河を保存していた Effect.ini(GoalExplosionType=4)は、そのまま GOAL文字として読まれる。
	enum Kind : int {
		Fire = 0, Ice, Lightning, Fireworks, Letters, Meteor, Tornado, Cyber, Beat, Aurora,
		Count
	};
	constexpr int kRandomSetting = Count;	// 設定「ゴール爆発の種類」の最後の選択肢 = ランダム

	// 出来事の variant を有効な種類へ(範囲外・-1 は炎)。
	inline int Normalize(int variant) { return (variant >= 0 && variant < Count) ? variant : Fire; }

	const char* Id(int kind);			// 英数字の識別名(fire, ice, ... RPC・ログ用)
	const char* SoundName(int kind);	// sounds.csv の行の名前(goal_fire_01 ...)。ゴールの音は必ずこの行の名前で鳴らす(組 goal_variant では鳴らさない)
	const char* DisplayName(int kind);	// 日本語の表示名(ImGui 用。kRandomSetting は「ランダム」)
	int FromId(const char* id);			// 識別名 → 番号(random=kRandomSetting、不明は-1)

	// GOAL! の文字(effects/defs/GoalTextEffect)を消し終える時刻[s](出来事の variant から求めた種類で決める)。負=いつもの時間割。
	// GOAL文字は、3Dの文字が1.0秒に形になる前に GOAL! を消して引き継ぐ(0.9秒。2026-12-07)。GOAL! の側はこの表だけを見て、
	// ゴール爆発の中身には依存しない。
	float GoalTextEndSeconds(int kind);

	// 設定(保存する値)。
	int Setting();						// 0〜9 か kRandomSetting
	void SetSetting(int setting);		// RPC・テスト用(保存はしない。ImGui の保存ボタンで保存される)

	// ゴール1回ぶんの種類を決める(ランダムなら専用の乱数で、直前と同じ種類を避ける)。ゲーム側がゴールのフレームに1回だけ呼ぶ。
	int Pick();
	uint32_t NextSeed();				// 演出の形の乱数の種(0 にはならない)
	void SetRandomSeed(uint32_t seed);	// ランダムの乱数を固定する(テスト用)
	int LastPicked();					// 直前に Pick した種類(-1=まだ無い)

	// 強さ I = 0.5 + clamp((速さ - 低) / (高 - 低), 0, 1)。既定は 5m/s 以下で0.5、20m/s で1.0、35m/s 以上で1.5。
	float Intensity(float ballSpeed);
	inline float SpeedScale(float intensity) { return 0.7f + 0.3f * intensity; }			// 粒子の速さに掛ける倍率(0.85〜1.15)
	inline float VolumeScale(float intensity) { return 0.8f + 0.2f * (intensity - 0.5f); }	// 音量に掛ける倍率(0.8〜1.0)
	float IntensitySpeedLow();
	float IntensitySpeedHigh();

	// Tune:: の項目(呼ぶ側が開いたツリーの中で使う)。種類のコンボと強さの式の2つ。
	void DrawSettingItems();

} // namespace GoalExplosionStyle
