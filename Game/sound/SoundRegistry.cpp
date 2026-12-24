#include "SoundRegistry.h"
#include "SoundSystem.h"
#include "SoundSettings.h"
#include "../gameplay/GoalExplosionStyle.h"
#include <algorithm>

namespace Sound {

	namespace {
		const char* s_lastRuleSound = "";
		float s_lastRuleVolume = -1.0f;
	}

	const char* SoundRegistry::LastRuleSound() { return s_lastRuleSound; }
	float SoundRegistry::LastRuleVolume() { return s_lastRuleVolume; }

	float SoundRegistry::VolumeFor(const SoundRule& rule, float strength)
	{
		if (rule.strengthHigh <= rule.strengthLow) return rule.volumeHigh;
		const float t = std::clamp((strength - rule.strengthLow) / (rule.strengthHigh - rule.strengthLow), 0.0f, 1.0f);
		return rule.volumeLow + (rule.volumeHigh - rule.volumeLow) * t;
	}

	int SoundRegistry::Handle(const GameEvents::Event& e) const
	{
		int played = 0;
		for (const SoundRule& r : m_rules) {
			if (r.type != e.type) continue;
			if (r.valueEquals >= 0 && e.value != r.valueEquals) continue;	// 値の条件(ブーストパッドの小・大。既定 -1 は条件なし)
			if (r.skipIf && r.skipIf(e)) continue;							// 鳴らさない条件(ゴールの枠のカーン。既定 nullptr は条件なし)
			if (r.stopFadeSeconds > 0.0f) {
				// 止める規則: 鳴っている声を止めるだけ(鳴らさない)。止めた声があっても、鳴らした数には入れない。名前は音の名前か組の名前。
				StopSoundsByName(r.sound, r.stopFadeSeconds);
				continue;
			}
			if (r.goalVariant) {
				// ゴール爆発: 出来事の種類の行の名前で鳴らす(演出も同じ variant を読むので食い違わない)。
				PlayParams gp;
				gp.hasPosition = false;
				gp.position = e.position;
				gp.volume = GoalExplosionStyle::VolumeScale(GoalExplosionStyle::Intensity(e.strength));
				gp.pitch = 1.0f;
				if (PlayOneShot(GoalExplosionStyle::SoundName(e.variant), gp)) ++played;
				continue;
			}
			PlayParams p;
			p.hasPosition = r.spatial;
			p.position = e.position;
			p.volume = VolumeFor(r, e.strength);
			if (r.otherSlotVolume && e.slot != GameEvents::LocalSlot()) {
				// 自分の車以外(ブーストパッド): 倍率を掛ける。0以下なら声を取らずに鳴らさない。
				const float scale = r.otherSlotVolume();
				if (!(scale > 0.0f)) continue;
				p.volume *= scale;
			}
			if (r.volumeScale) {
				const float scale = r.volumeScale(e);
				if (!(scale > 0.0f)) continue;
				p.volume *= scale;
			}
			p.pitch = r.pitch;
			const char* name = r.sound;
			if (r.twoWayBand && r.soundLow && r.soundHigh) {
				name = (e.strength >= SoundSettings::CarHitHardMin()) ? r.soundHigh : r.soundLow;
			} else if (r.soundLow && r.soundHigh) {
				if (e.strength < SoundSettings::HitSoftMax()) name = r.soundLow;
				else if (e.strength >= SoundSettings::HitHardMin()) name = r.soundHigh;
			}
			if (PlayOneShot(name, p)) {
				++played;
				s_lastRuleSound = name;
				s_lastRuleVolume = p.volume;
			}
		}
		return played;
	}

	void RegisterAllSoundRules(SoundRegistry& registry)
	{
		using T = GameEvents::Type;
		// 型: { 出来事, 音の名前(または組の名前), 3Dか, 強さの下限, 強さの上限, 下限のときの音量, 上限のときの音量, ピッチ [, 弱の音, 強の音] }
		// 強さの単位は出来事ごとに違う(BallHit=相対速度、BallBounce/CarImpact=接近の速さ、CarLand=着地時の速さ。いずれも[m/s])。
		// 3-4: ボールに触れた音・跳ね返り・ジャンプ・ダブルジャンプ・フリップ・着地は本番のWAV(sounds.csvの組)。
		//      ピッチは1.0固定(ファイルの高さをそのまま使う。ボールに触れた音は弱=1.25倍・強=0.80倍がファイルに入っている。揺れはcsvの列)。
		// 4回目: 車の衝突(弱・強の2段。分け目は CarHitHardMin)・ゴール・カウントダウンも本番のWAV。仮の音は確認用のTestの3つだけ。
		registry.Add({ T::BallHit,        "ball_hit_medium", true,  2.0f, 20.0f, 0.45f, 1.0f, 1.0f, "ball_hit_soft", "ball_hit_hard" });
		// 跳ね返り: ゴールの枠に当たった接触(team にゴールの側=ポストの印)は、GoalPostReplacesBounce がオン(既定)なら鳴らさない(カーンだけにする)。
		// 印の無い跳ね返り(team=-1)は今までどおり。
		{
			SoundRule r{ T::BallBounce, "ball_bounce", true, 1.5f, 20.0f, 0.3f, 1.0f, 1.0f };
			r.skipIf = [](const GameEvents::Event& e) { return e.team >= 0 && SoundSettings::GoalPostReplacesBounce(); };
			registry.Add(r);
		}
		registry.Add({ T::CarImpact,      "car_hit_soft",    true,  2.5f, 20.0f, 0.4f,  1.0f, 1.0f, "car_hit_soft", "car_hit_hard", true });
		registry.Add({ T::CarJump,        "jump",            true,  0.0f,  0.0f, 1.0f,  1.0f, 1.0f });
		registry.Add({ T::CarDoubleJump,  "jump_double",     true,  0.0f,  0.0f, 1.0f,  1.0f, 1.0f });
		registry.Add({ T::CarFlip,        "flip",            true,  0.0f,  0.0f, 1.0f,  1.0f, 1.0f });
		registry.Add({ T::CarLand,        "land",            true,  2.0f, 20.0f, 0.3f,  1.0f, 1.0f });
		// ゴール爆発(2026-11-25): GoalScored とリプレイの ReplayGoalBurst は、出来事の種類の行(goal_fire_01 など)で鳴らす(goalVariant)。
		// 今までのゴールの音 sfx_goal(goal_explosion_01.wav)はカタログに残すが、出来事には割り当てない。
		{
			SoundRule r;
			r.type = T::GoalScored;
			r.sound = kGoalVariantGroup;	// 表示・説明用(鳴らすのは種類の行の名前)
			r.spatial = false;
			r.goalVariant = true;
			registry.Add(r);
			r.type = T::ReplayGoalBurst;
			registry.Add(r);
		}
		// キックオフのカウントダウン(ボット戦だけ)。3・2・1は同じ音(高さは変えない)、GOは別の音。どちらもステレオ・位置なし。
		registry.Add({ T::KickoffCount,   "countdown_tick",  false, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f });
		registry.Add({ T::KickoffGo,      "countdown_go",    false, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f });
		// ゴールの音を止める規則(2026-11-25から組 goal_variant の名前で、10行のどれが鳴っていても止める)。どちらも0.30秒のフェード。
		//  ・KickoffStart: リプレイなし・トレーニングで、ゴール演出の終わり(既定3.4秒)に止まる。リプレイの後のキックオフでは、リプレイの爆発の音を止める。
		//  ・ReplayStart: リプレイありで、リプレイの始まり(=ゴール演出の終わり)に止まる。この後に積まれる ReplayGoalBurst の音は止めない(止める規則はそのとき鳴っている声だけ)。
		registry.Add({ T::KickoffStart,   kGoalVariantGroup, false, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f, nullptr, nullptr, false, 0.30f });
		registry.Add({ T::ReplayStart,    kGoalVariantGroup, false, 0.0f,  0.0f, 1.0f,  1.0f, 1.0f, nullptr, nullptr, false, 0.30f });
		// ブーストパッドを取った(2026-11-28)。value=0 は小(組 boost_pickup_small、2行を交互)、1 は大(組 boost_pickup_big)。3D・パッドの位置。
		// 自分の車(GameEvents::LocalSlot。観戦中は追っているボット)は1.0倍、それ以外は Sound.ini の Mapping/BoostPickupBotVolume 倍(0なら鳴らさない)。
		// 強さ(増えた量)は音量に使わない。最小間隔は sounds.csv で0(行ごとに数えるため。自分とボットが同じフレームで取っても両方鳴る)。
		{
			SoundRule r;
			r.type = T::BoostPickup;
			r.spatial = true;
			r.otherSlotVolume = &SoundSettings::BoostPickupBotVolume;
			r.sound = "boost_pickup_small";
			r.valueEquals = 0;
			registry.Add(r);
			r.sound = "boost_pickup_big";
			r.valueEquals = 1;
			registry.Add(r);
		}
		// ゴールの枠のカーン(2026-12-01)。組 ball_post(3つの変化版)、3D・接触点。強さ(接近の速さ)3〜25m/s で音量0.35〜1.0倍。
		// ボール(slot=-1)はそのまま、車(slot>=0)は Sound.ini の Mapping/GoalPostCarVolume 倍(既定0=鳴らさない)。
		{
			SoundRule r{ T::GoalPostHit, "ball_post", true, 3.0f, 25.0f, 0.35f, 1.0f, 1.0f };
			r.volumeScale = [](const GameEvents::Event& e) { return (e.slot < 0) ? 1.0f : SoundSettings::GoalPostCarVolume(); };
			registry.Add(r);
		}
		// 観客の歓声(2026-12-01)は、ここの規則ではなく sound/CrowdSoundController が鳴らす(観客が自分の読み手で数えたゴールの回数を
		// SoundFrameState で受け取り、増えたら組 crowd_cheer を鳴らす。見た目の盛り上がりと同じ出来事の解釈から鳴らすため)。
	}

} // namespace Sound
