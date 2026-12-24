#pragma once
//==============================================================================
// GoalExplosionCore.h
//
//   ゴール爆発(10種類。2026-11-25)の「動き」の部分。GPU を使わない(粒子の更新と、描画用のインスタンス列を作るところまで)。
//   演出(GoalExplosionEffect)はこれを持って GPU で描き、検証用のコマンド(GOALEXP_SIM、effects/GoalExplosionSim)は同じものを
//   固定の dt で動かしてハッシュを取る。動いている演出・ほかの乱数には触れない(乱数は Setup::seed で決まるこの爆発専用)。
//
//   構成(希望の3層):
//   ・共通の部品: 粒子(火花・光の玉・煙・残り火・光る破片)と、時間で描く層(閃光・空中のリング・床のリング2本・床の光・光の柱・
//     ゴール枠の発光)、画面フラッシュ(1秒に3回まで)。
//   ・種類ごとの設定データ: GoalExplosionRecipes.cpp の表(どの部品を何個、どの色・速さ・寿命・開始時刻で出すか)。
//   ・種類ごとの専用の層: 部品で表せないもの(氷の棘・稲妻など。段階4〜6で足す)。
//   見せ場は3.1秒までに終え、時間の層と粒子には「2.8〜3.3秒でなめらかに薄くする」窓を掛ける(リプレイありでは3.4秒で全演出が止まり、
//   ⑦の暗転が3.15秒から始まるため。仕様の「約3.6秒以内に消える」を「3.4秒で切られても不自然にならない」と読み替えた)。
//==============================================================================
#include <cstdint>
#include <vector>
#include "../../../system/CommonTypes.h"
#include "../../../system/ParticleRenderer.h"
#include "../../EffectArenaInfo.h"

namespace GoalExp {

	constexpr float kDuration = 3.6f;		// 演出の長さ(音の長さと同じ。実際はゴール演出の終わり=既定3.4秒で切られる)
	constexpr float kEndFadeStart = 2.8f;	// ここから薄くし始め
	constexpr float kEndFadeEnd = 3.3f;		// ここで0
	constexpr int kMaxInstances = 2048;		// 描画部品の上限(1回の DrawBatch の上限。超えた分は描かれない=検証用コマンドが over_cap で知らせる)

	// 描くまとまり(テクスチャ・ブレンド・発光・ソフトの幅が同じもの)。並びが描く順(床の層 → 煙(通常ブレンド) → 加算)。
	enum BatchId : int {
		kBatchFloorGlow = 0,	// 床の光(加算・発光なし)
		kBatchFloorRing,		// 床のリング(加算・リングの発光)
		kBatchSmoke,			// 煙(通常ブレンド・奥から手前へ並べる)
		kBatchSpark,			// 火花(加算の筋)
		kBatchOrb,				// 光の玉(加算)
		kBatchCore,				// 中心の閃光(加算)
		kBatchRing,				// 空中のリング(加算の筋の並び)
		kBatchPillar,			// 光の柱(加算)
		kBatchLine,				// 線(ゴール枠の発光など。加算の筋)
		kBatchEmber,			// 残り火・光る破片(加算の小さな四角)
		// 段階4で足した専用の層(末尾に足す=炎の描く順・ハッシュは変わらない)。
		kBatchSpike,			// 氷の棘(十字に交差させた2枚の板。加算の半透明の面と明るい縁。ソフトの幅0=床から生える根元を消さない)
		kBatchShard,			// 氷の破片(回転する三角形。加算)
		kBatchBolt,				// 稲妻・ゴール枠の放電(加算の筋。太い光と細い白い芯)
		// 段階5で足した専用の層(末尾に足す=炎・氷・雷・花火の描く順・ハッシュは変わらない)。
		kBatchDot,				// 小さな光の点(加算の円。ソフトなし。GOAL文字の粒。2026-12-07 に銀河の星の kBatchStar から改名。番号は同じ)
		kBatchMeteor,			// 隕石の光の筋(加算の太い筋)
		kBatchRock,				// 暗い岩のかけら(通常ブレンドの小さな四角。隕石・竜巻)
		// 段階6で足した専用の層(末尾に足す=既存の7種類の描く順・ハッシュは変わらない)。
		kBatchGrid,				// サイバーの床のグリッドと縁のリング(床に寝かせた加算の線。ソフトなし。発光は0.5倍)
		kBatchBar,				// 音波のイコライザーの棒(加算。ソフトなし。発光は Sheet)
		kBatchSheet,			// オーロラの幕(加算。縦の色のグラデーションの画像。面積が大きいので発光は0.4倍)
		kBatchCount
	};
	enum TextureId : int { kTexCircle = 0, kTexBand, kTexPillar, kTexSquare, kTexSmoke, kTexSpike, kTexTriangle, kTexAurora, kTexCount };
	enum GlowKind : int { kGlowNone = 0, kGlowSpark, kGlowOrb, kGlowCore, kGlowRing, kGlowPillar, kGlowLine, kGlowSheet };
	enum SoftKind : int { kSoftNone = 0, kSoftOrb, kSoftSmoke };

	struct BatchInfo {
		TextureId texture;
		bool additive;
		GlowKind glow;
		SoftKind soft;
		bool sortBackToFront;
		float glowMul = 1.0f;	// 発光の強さに掛ける倍率(段階6。面積の大きい層は弱める。既存のまとまりは1)
		// ニアフェード(段階7b): 「半径÷カメラからの距離」(画面を覆う割合)が NearFadeStart×nearStartMul を超えたら薄くし始め、
		// NearFadeEnd×nearEndMul で消える(0=掛けない)。光の玉・煙は1・1、閃光は2・1.8(0.5→0.9)、床の光は2.8・2.8(0.7→1.4)。
		float nearStartMul = 0.0f;
		float nearEndMul = 0.0f;
	};
	const BatchInfo& GetBatchInfo(int batch);

	struct Batches {
		std::vector<Fx::ParticleInstance> list[kBatchCount];
		// ニアフェードが掛かった(カメラの近くで大きく画面を覆う)粒。シーンへは薄くして描き、発光の2回目の描画からは外す(段階7bの案D)。
		// 遠いカメラでは空(list の中身・並びは今までと同じ)。
		std::vector<Fx::ParticleInstance> nearList[kBatchCount];
		int nearCulled = 0;		// このフレームにニアフェードで消えた(描くリストに入れなかった)粒の数
		int nearCulledBy[kBatchCount] = {};	// the same per batch (verification: GOALEXP_SIM near_* )
		void Clear();
		int Total() const;
		int MaxList() const;
		int NearTotal() const;
	};

	// 爆発1回ぶんの入力(出来事から作る)。
	struct Setup {
		int kind = 0;				// GoalExplosionStyle の種類(0〜9)
		int team = 0;				// 得点したチーム(0=青、1=オレンジ。それ以外は青)
		Vector3 origin;				// ボールがゴールに入った位置(出来事の position)
		float ballSpeed = 20.0f;	// 出来事の strength [m/s] → 強さ I
		uint32_t seed = 1;
		EffectArenaInfo arena;
	};

	// 画面フラッシュ: 0.12秒かけて2乗で減衰する加算の塗り。光過敏への配慮で、はっきり光らせるのは前の光から0.34秒以上空いたときだけ
	// (=1秒に3回まで)。間に合わない光は、0.1秒で立ち上がり0.2秒で消えるゆっくりした弱い持続(強さの0.3倍)にする(点滅にしない)。
	//   光り始めは「演出の時計(m_age)が光の時刻に達した最初のフレーム」に合わせる(Advance)。そのフレームで最大の明るさになるので、
	//   音の同じ時刻(氷の砕ける音・雷の落ちる音・花火の破裂音)の鳴り始めと同じフレームで光る(0秒の光は今までと同じ計算)。
	//   種類によっては、強い光にする時刻を自分で選べる(PulseMode。音波の「決め」の1.5秒を強く光らせるため。2026-11-26)。
	//   Auto=今までどおり(前の強い光から0.34秒以上空いていれば強い光、そうでなければ弱い持続)。Strong/Soft=その光を必ず強い光/弱い持続にする。
	//   Strong を使う種類は、強い光どうしを0.34秒以上離すこと(goal_explosion.ps1 が10種類とも確かめる)。
	enum class PulseMode { Auto, Strong, Soft };
	class ScreenFlash {
	public:
		void Schedule(float time, float strength, PulseMode mode = PulseMode::Auto);	// 時刻の早い順に呼ぶ
		void Advance(float age, float flashAge);	// 毎フレームの Update で呼ぶ(age が時刻に達した光の開始を、フラッシュの時計で記録する)
		float Level(float flashAge) const;			// 0〜1(全体の倍率 FlashScale は掛けない)
		int AcceptedCount() const;
		int SoftenedCount() const;
		// 検証用: 光の予定の時刻と、光り始めたフレームのフラッシュの時計の値(まだなら-1)。
		int PulseCount() const { return static_cast<int>(m_pulses.size()); }
		float PulseTime(int i) const { return m_pulses[static_cast<size_t>(i)].time; }
		float PulseStart(int i) const { return m_pulses[static_cast<size_t>(i)].start; }
		bool PulseStrong(int i) const { return !m_pulses[static_cast<size_t>(i)].soft; }
	private:
		struct Pulse { float time; float strength; bool soft; float start = -1.0f; };
		std::vector<Pulse> m_pulses;
		float m_lastAccepted = -1.0e9f;
	};

	// 粒子1つ。delay の間は出さない(時間差で層を重ねる)。
	struct Particle {
		Vector3 pos;
		Vector3 vel;
		float age = 0.0f;
		float delay = 0.0f;
		float life = 1.0f;
		uint8_t part = 0;			// PartKind
		bool bounce = false;		// 床で跳ねる(縦は反発係数、横は×0.7)
		float restitution = 0.35f;
		float size0 = 0.1f;			// 半幅[m](光の玉は出始めの半径、煙は出始めの半幅)
		float size1 = 0.1f;			// 光の玉の最大半径・煙の消える時の半幅
		float alpha = 1.0f;
		float drag = 1.0f;			// 速度に毎フレーム exp(-drag×dt) を掛ける
		float gravity = -9.8f;
		Vector3 c0, c1, c2;			// 白 → 種類の色 → 暗い色
		float mid = 0.35f;			// c1 になる経過率
		float rot = 0.0f;
		float spin = 0.0f;			// 回転の速さ[rad/s](破片)
		float flickerHz = 0.0f;		// 明滅の速さ(残り火。0.55〜1.0の間)
		float phase = 0.0f;
	};
	enum PartKind : uint8_t { kPartSpark = 0, kPartOrb, kPartSmoke, kPartEmber, kPartDebris, kPartShard, kPartRock };	// Shard = 回転する三角形(氷の破片)、Rock = 暗い岩のかけら(通常ブレンド)

	// GOAL文字の粒1つ(2026-12-07。銀河の星から置き換えた)。位置は時刻からの式で決まる(1フレームごとに足さないので、ずれがたまらない):
	//   0〜start秒(既定0.3): 抵抗1.5・重力−4(v' = −1.5v + g)。
	//   start〜2.2秒: 目標の位置への減衰つきのばね(a = (目標 − 位置)×k − 速度×c、重力なし。既定の k・c は少しだけ行き過ぎて止まる。LetterSpring)。
	//   2.2秒〜: ばねから外れ、重力−6の放物線(抵抗なし)。速度は「ばねの速度(ほぼ0)+弾ける速度 kick」。
	// start のつなぎ目は位置・速度とも連続(start の状態 pa・va を、ばねの区間の初期値にする)。2.2秒は位置が連続で、速度は弾ける分だけ跳ぶ(仕様)。
	struct LetterDot {
		Vector3 target;			// 目標の位置(升目の中心 ±0.125m。文字の向きを決めた後の値)
		Vector3 p0, v0;			// 0秒の位置・速度
		Vector3 pa, va;			// start(既定0.3秒)の位置・速度(作るときに式で求めておく。目標によらない)
		Vector3 kick;			// 2.2秒に足す速度
		Vector3 color;			// 白からチームカラーへ 0〜40% 寄せた色
		float size = 0.14f;		// 半幅[m]
	};
	// ばねの値(2026-12-07。調整項目 GoalExplosion/Letters/Spring*。GoalExplosionParams)。演出を作るときに1回だけ写し(SpecialData::letterSpring)、
	// 途中で項目を動かしても動いている演出の式は変わらない(0.3秒の位置・速度 pa・va も作るときに start で求めるため)。
	//   k: 強さ、c: 減衰(加速度 = (目標 − 位置)×k − 速度×c)、start: 引き寄せ始める時刻[秒]。
	//   既定 100・17・0.3(ζ = c/(2√k) = 0.85、行き過ぎ約0.6%、1.0秒のずれの最大 約0.06m の見積もり)。以前の値は 40・9(ζ≈0.71、行き過ぎ約4%)。
	struct LetterSpring {
		float k = 100.0f;
		float c = 17.0f;
		float start = 0.3f;
	};
	constexpr float kLetterLockTime = 1.0f;		// 文字ができる時刻(画面フラッシュ 0.25、音の「ジャーン」)
	constexpr float kLetterBurstTime = 2.2f;	// 文字が弾ける時刻(画面フラッシュ 0.4、音の爆発)
	// 各区間の式(GoalExplosionSpecial.cpp。検証用のコマンドもつなぎ目の確認に使う)。
	void LetterPhaseA(const LetterDot& d, float t, Vector3& pos, Vector3& vel);		// 0〜start秒
	void LetterPhaseB(const LetterSpring& s, const LetterDot& d, float t, Vector3& pos, Vector3& vel);		// start〜2.2秒(t は演出の時計)
	void LetterEvaluate(const LetterSpring& s, const LetterDot& d, float t, Vector3& pos, Vector3& vel);	// 時刻に合う区間を選ぶ

	// 隕石1個(段階5)。start から land へ fall 秒でまっすぐ落ち、t0 + fall に着弾する。
	struct Meteor {
		Vector3 start, land;
		float t0 = 0.0f;
		float fall = 0.35f;
	};

	// 竜巻に乗る粒(段階5)。極座標で動かす: 角度 θ0 + ω×経過、高さ h0 + vh×経過、半径 r0 + 高さ×0.45。
	struct TornadoMote {
		uint8_t kind = 0;		// 0=風の筋、1=岩のかけら、2=煙
		float theta0 = 0.0f, omega = 8.0f, h0 = 0.0f, vh = 5.0f, r0 = 1.0f;
		float delay = 0.0f, life = 1.0f, size = 0.05f, alpha = 1.0f, spin = 0.0f, phase = 0.0f;
		Vector3 c0, c1;			// 色(経過で c0 → c1)
	};

	// オーロラの幕1枚(段階6)。横1.5m刻みの縦長の板の並びで、下端の高さと奥行きを sin で揺らす。
	struct AuroraCurtain {
		float z = 60.0f;		// 奥行き(ゴールの向きの符号つきの z)
		float bottom = 5.0f;	// 下端の高さ[m]
		float height = 6.0f;	// 幕の高さ[m]
		float phase = 0.0f, phase2 = 0.0f;
		Vector3 tint;			// 画像の色に掛ける色(真ん中の幕はチームカラー寄り)
	};

	// 氷の棘1本(段階4)。床から生え、外向きに傾く。十字に交差させた2枚の板(n1・n2 が板の法線)で描く。
	struct IceSpike {
		Vector3 root;			// 床の上の根元
		Vector3 axis;			// 根元 → 先端の向き(単位)
		Vector3 n1, n2;			// 2枚の板の法線(どちらも axis と直交し、互いに直交)
		float height = 3.0f;	// 伸び切った長さ[m]
		float halfWidth = 0.5f;	// 根元の半幅[m]
		float growStart = 0.0f;	// 伸び始める時刻[s](中心に近い順)
	};

	// 種類ごとの専用の層の設定(GoalExplosionRecipes.cpp が作り、GoalExplosionSpecial.cpp が描く)。炎は空のまま。
	struct SpecialData {
		// 氷
		std::vector<IceSpike> spikes;
		float spikeGrowSeconds = 0.15f;
		float shatterTime = -1.0f;		// 棘が砕ける時刻(負=砕けない)
		// 雷
		std::vector<Vector3> boltTops;	// 上空の落ちる点
		std::vector<float> strikeTimes;	// 落ちる時刻
		std::vector<float> strikeStart;	// 演出の時計がその時刻に達したフレームの時計の値(Update が記録する。-1=まだ)
		float boltReshapeSeconds = 0.035f;	// 形の作り直しの間隔(明るさは変えない)
		float dischargeUntil = 0.0f;		// ゴール枠の放電を出す時間[s](0=出さない)
		int dischargeCount = 0;
		Vector3 boltGlowColor;				// 太い光の色(チームカラー寄り)
		// GOAL文字: 粒と、文字の向き(0=まだ決めていない、+1=フィールド側から読める向き、−1=左右を反転した向き)。
		// 向きは作った後の最初の描画で、カメラがゴールの面(letterPlaneZ。符号つき)より奥にあるかで1回だけ決める(DecideLetterSide)。
		// 弾けるときの火花(普通の粒子。2.2秒から)は m_particles の [letterSparkBegin, letterSparkEnd) にあり、反転するときは一緒に x を反転する。
		std::vector<LetterDot> letters;
		int letterSide = 0;
		float letterPlaneZ = 0.0f;
		int letterSparkBegin = 0, letterSparkEnd = 0;
		LetterSpring letterSpring;			// 作るときに調整項目から写したばねの値(この演出の間は変えない)
		// 隕石: 落ちる隕石と、着弾(時刻・場所・演出の時計が着弾の時刻に達したフレームの値)
		std::vector<Meteor> meteors;
		std::vector<float> impactTimes;
		std::vector<float> impactStart;
		std::vector<Vector3> impactPos;
		// 竜巻: 渦の中心(床の上)と渦に乗る粒
		Vector3 tornadoBase;
		std::vector<TornadoMote> motes;
		// サイバー: 床のグリッド(光る範囲が gridGrow 秒で gridRadius まで広がり、gridFadeEnd 秒で消える)と回る立方体
		float gridRadius = 0.0f;		// 0=サイバーではない
		float gridGrow = 0.8f;			// 広がり終わる時刻(強さで変えない=音のスキャン音と同じ)
		float gridFadeEnd = 2.5f;
		float scanStart = -1.0f;		// 演出の時計が gridGrow に達したフレームの値(Update が記録する)
		Vector3 gridCenter;
		Vector3 gridColor, gridEdgeColor;
		float cubeSide = 0.0f;
		Vector3 cubeCenter;
		// 音波: 拍(時刻と、演出の時計が拍の時刻に達したフレームの値)とイコライザーの棒
		std::vector<float> beatTimes;
		std::vector<float> beatStart;
		int barCount = 0;
		float barRadius = 7.0f;
		float barHalfWidth = 0.35f;
		float barFadeStart = 2.4f;		// 棒が消え始める時刻(段階2で2.6→2.4秒に早めた)
		Vector3 barCenter;
		// オーロラ: 幕(0.6秒で伸び、2.3秒から0.9秒で消える=段階2で2.6→2.3秒に早めた)
		std::vector<AuroraCurtain> curtains;
		float auroraGrow = 0.6f;
		float auroraFadeStart = 2.3f;
		float auroraFadeSeconds = 0.9f;
		float auroraHalfX = 18.0f;
	};

	// 時間で描く層の設定(種類ごと。GoalExplosionRecipes.cpp が決める)。
	struct LayerSettings {
		bool flash = true;			// 中心の閃光
		bool airRing = true;		// 空中のリング
		bool floorRings = true;		// 床のリング2本(1本目はチームカラー、2本目は白)
		bool floorGlow = true;		// 床の光
		bool pillar = true;			// 光の柱
		bool frameGlow = true;		// ゴール枠の発光
		float floorGlowDecay = 1.8f;	// 床の光の不透明度 0.9×exp(-decay×t)
		float centerScale = 1.0f;		// 閃光・空中のリング・床の光の大きさの倍率(花火の「小さめの中心の爆発」。床のリングには掛けない)
		float frameFlickerUntil = 0.0f;	// ゴール枠の発光の明るさの揺れ(±20%・毎秒2.5回)を掛ける時間[s](0=揺らさない。雷)
		float frameGlowDecay = 2.2f;	// ゴール枠の発光の不透明度 exp(-decay×t)(2026-12-07に項目にした。既定2.2=今までと同じ。GOAL文字は1.0)
		Vector3 flashColor;			// 閃光・柱・枠・床の光の色(炎はチームカラー)
	};

	// 明るさの揺れ(光過敏への配慮: ±20%・毎秒2.5回のなめらかな sin。until の手前0.15秒で揺れを0へ戻す)。
	float SafeFlicker(float t, float until, float phase);

	class Core {
	public:
		explicit Core(const Setup& setup);

		void Update(float deltaSeconds);
		void Build(const Vector3& cameraPosition, Batches& out) const;
		// GOAL文字の向きを、そのときのカメラの位置から1回だけ決める(2回目からは何もしない。GOAL文字以外も何もしない)。
		// 描く側(GoalExplosionEffect::Draw3D)と検証用のコマンドが、Build の前に毎回呼ぶ。最初の呼び出しは作ったフレーム(約0.015秒)で、
		// 粒の位置は Build で時刻から求める(Update では求めない)ので、引き寄せ始める時刻(既定0.3秒。0 にしても)より前に向きが決まり、動きは途中で変わらない。
		void DecideLetterSide(const Vector3& cameraPosition);

		float Age() const { return m_age; }
		float FlashAge() const { return m_flashAge; }	// 画面フラッシュの時計(最初の Update では進めない。下の m_flashAge)
		bool Finished() const { return m_age >= kDuration; }
		int Kind() const { return m_setup.kind; }
		int Team() const { return m_setup.team; }
		float Intensity() const { return m_intensity; }
		float ScreenFlashLevel() const;				// FlashScale と終わりの窓を掛けた値(0〜1)
		Vector3 ScreenFlashColor() const { return m_screenFlashColor; }
		const ScreenFlash& Flash() const { return m_flash; }
		int ParticleCount() const { return static_cast<int>(m_particles.size()); }
		uint64_t StateHash() const;

		// 種類ごとの設定データ(GoalExplosionRecipes.cpp)が使う。
		struct Context {
			Vector3 origin;
			int goalSign = 1;			// ボールが入ったゴールの z の向き(+1/-1)
			float intensity = 1.0f;
			float speedScale = 1.0f;
			float countScale = 1.0f;
			float sizeScale = 1.0f;
			Vector3 white, hot, typeColor, teamColor, dark;
		};
		const Context& Ctx() const { return m_ctx; }
		Context& MutableCtx() { return m_ctx; }
		LayerSettings& Layers() { return m_layers; }
		SpecialData& Special() { return m_special; }
		const SpecialData& Special() const { return m_special; }
		const EffectArenaInfo& Arena() const { return m_setup.arena; }
		uint32_t Seed() const { return m_setup.seed; }
		bool InsideArenaFloor(float x, float z) const;
		ScreenFlash& FlashSchedule() { return m_flash; }
		void SetScreenFlashColor(const Vector3& c) { m_screenFlashColor = c; }
		void AddParticle(const Particle& p) { m_particles.push_back(p); }
		float Random01();
		float Range(float a, float b) { return a + (b - a) * Random01(); }
		Vector3 RandomDirection();

	private:
		void BuildParticles(const Vector3& cameraPosition, float endFade, Batches& out) const;
		void BuildLayers(const Vector3& cameraPosition, float endFade, Batches& out) const;
		void BuildSpecial(const Vector3& cameraPosition, float endFade, Batches& out) const;	// 専用の層(GoalExplosionSpecial.cpp)
		void BuildFramePath(std::vector<Vector3>& path) const;	// ボールが入ったゴールの枠(左のポスト → 丸い角 → クロスバー → 丸い角 → 右のポスト)
		void ApplyNearFade(const Vector3& cameraPosition, Batches& out) const;	// 段階7b(案A・案D)

		Setup m_setup;
		Context m_ctx;
		LayerSettings m_layers;
		SpecialData m_special;
		ScreenFlash m_flash;
		Vector3 m_screenFlashColor;
		float m_intensity = 1.0f;
		float m_age = 0.0f;
		// 画面フラッシュだけの時計(2026-11-25)。演出は出来事を取り出したフレームに作られ、同じフレームで1回 Update されてから描かれるので、
		// m_age は最初の描画ですでに1フレーム分進んでいる(0.12秒で2乗の減衰のフラッシュは最初のフレームが最大の約76%になっていた)。
		// フラッシュだけは最初の Update で時計を進めず、出来事のフレームに最大の明るさで出す。粒子・時間の層は m_age のまま(1フレーム進んだ状態)。
		float m_flashAge = 0.0f;
		bool m_updatedOnce = false;
		uint32_t m_rng = 1;
		std::vector<Particle> m_particles;
	};

	float EndFade(float t);	// 1(2.8秒まで)→0(3.3秒)

} // namespace GoalExp
