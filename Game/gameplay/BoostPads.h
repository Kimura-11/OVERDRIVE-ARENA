#pragma once
//==============================================================================
// BoostPads.h(2026-11-28)
//
//   ブーストパッド(大6個・小28個)の配置・状態・取る判定。描画はしない(gameplay/BoostPadView が描く)ので、ヘッドレスでも動き、決定的。
//   Bullet のワールドには何も足さない。判定は RocketSim(RLの有志による逆解析。公式ではない)と同じ式:
//     - 使う車の位置は剛体の原点(このゲームの車の位置=ヒットボックスの中心から、型の値 offsetForward/offsetUp だけ戻した点)
//     - 前の回にそのパッドに乗っていた車だけ「箱」(車の外接箱とパッドの箱の重なり)、それ以外は「円柱」
//       (水平の距離 < 半径、かつ |原点の高さ − パッドの高さ| < 円柱の高さ)
//     - 残量が満タン(容量以上)の車は判定しない(パッドは消えない)
//     - 取ったら残量に足して容量で頭打ち、パッドは再出現の時間だけ消える。時間は回ごとの dt で減らす
//   回の順番(RocketSim の Arena::Step の1tick と同じ巡り): 再出現の時間を減らす → 各車を判定 → 取る。
//   このゲームでは ArenaScene::update が、ゲームの1フレームに1回、物理のステップの直後・車の更新の前に呼ぶ
//   (1フレームに進む距離は最大でも約0.35mで、いちばん小さい半径1.44mに対して見逃しは無い)。
//   調整値は BoostPadParams(保存グループ「Match」のツリー「BoostPads」。ラベルは英語=保存キー。後から変えないこと)。
//==============================================================================
#include <vector>
#include "../system/commontypes.h"

struct BoostPadParams {
	bool enabled = true;				// パッド全体(オフ=パッドを置かない・描かない)
	float smallAmount = 12.0f;			// 小パッドで増える量(RocketSim: BOOST_AMOUNT_SMALL)
	float bigAmount = 100.0f;			// 大パッドで増える量(RocketSim: BOOST_AMOUNT_BIG)
	float smallCooldown = 4.0f;			// 小パッドの再出現までの秒(RocketSim: COOLDOWN_SMALL)
	float bigCooldown = 10.0f;			// 大パッドの再出現までの秒(RocketSim: COOLDOWN_BIG)
	float kickoffBoost = 100.0f / 3.0f;	// ボット戦のキックオフの所持量(RocketSim: BOOST_SPAWN_AMOUNT = BOOST_MAX / 3)
	bool regenInMatch = false;			// ボット戦でも自然回復(Car.ini の BoostRegenDelay/Rate)を使うか。既定オフ=本家と同じ

	static BoostPadParams& Get();
};

// ImGui(Tune::)の調整項目。Draw/Collect/Applyの3通りに使い回す。保存グループ「Match」。
void DrawBoostPadTuningUI();

namespace BoostPads {

	constexpr int kBigCount = 6;
	constexpr int kSmallCount = 28;
	constexpr int kPadCount = kBigCount + kSmallCount;	// 大パッドが先(0〜5)、小パッドが後(6〜33)

	struct Pad {
		Vector3 position;			// パッドの判定の中心(x, 高さ, z)。高さは床からのパッドの高さ(小0.70m・大0.73m)
		bool big = false;
		bool active = true;			// 取れる
		float cooldown = 0.0f;		// 再出現までの残り秒(0=取れる)
		int prevLockedSlot = -1;	// 前の回に乗っていた車のスロット(-1=なし)。この車だけ箱で判定する
		int pickups = 0;			// 取られた回数(検証用)
	};

	// 判定に使う車の値(呼ぶ側が物理の今の値から作る)。
	struct CarSample {
		int slot = -1;
		Vector3 origin;				// 剛体の原点
		Vector3 aabbMin, aabbMax;	// 車の当たり判定の箱の外接箱(箱の判定に使う)
		float boost = 0.0f;
		float capacity = 100.0f;
	};

	struct Pickup {
		int slot = -1;
		int pad = -1;
		float amount = 0.0f;		// 足す量(パッドの量。頭打ちは呼ぶ側の Car::AddBoost)
	};

	class Field {
	public:
		Field();
		// 全パッドを取れる状態に戻す(キックオフ・トレーニングの置き直し)。
		void Reset();
		// 1回分を進める。取ったものを out に足して返す(呼ぶ側が残量を足して出来事を積む)。params.enabled が偽なら何もしない。
		void Update(float dt, const CarSample* cars, int carCount, std::vector<Pickup>& out);

		const Pad& GetPad(int i) const { return m_pads[i]; }
		int TotalPickups() const { return m_totalPickups; }
		int LastPickupSlot() const { return m_lastSlot; }
		int LastPickupPad() const { return m_lastPad; }
		int ResetCount() const { return m_resets; }

	private:
		Pad m_pads[kPadCount];
		int m_totalPickups = 0;
		int m_lastSlot = -1;
		int m_lastPad = -1;
		int m_resets = 0;
	};

	// 判定の寸法(RocketSim の値。保存しない定数)。描画(BoostPadView)と検証用の RPC も読む。
	float CylinderRadius(bool big);
	float CylinderHeight();
	float BoxHalfWidth(bool big);
	float BoxHeight();

	// 車の値から CarSample を作る(原点=中心−前×offsetForward−上×offsetUp、外接箱=中心±|軸|×半寸法)。
	CarSample MakeSample(int slot, const Vector3& centre, const Vector3& right, const Vector3& up, const Vector3& forward,
		const Vector3& size, float boost, float capacity);

} // namespace BoostPads
