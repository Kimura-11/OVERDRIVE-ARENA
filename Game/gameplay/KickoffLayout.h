#pragma once
//==============================================================================
// KickoffLayout.h
//
//   VS ボットの試合のキックオフ配置(本家ロケットリーグの5か所)を決める部品です。
//   ゲームの状態は一切持たず、車の位置・向きを返すだけ(ArenaScene::StartKickoff が使う)。
//
//   出典: RLBot wiki v4 「Useful game values」(https://wiki.rlbot.org/v4/botmaking/useful-game-values/)。
//   本家の座標 [uu] を、1uu=1cm として÷100したもの。青チーム(自陣は-Z側)の5か所:
//     斜め(右)  (-2048, -2560) 向き0.25π  → (-20.48, -25.60)
//     斜め(左)  ( 2048, -2560) 向き0.75π  → ( 20.48, -25.60)
//     後方(右)  ( -256, -3840) 向き0.5π   → ( -2.56, -38.40)
//     後方(左)  (  256, -3840) 向き0.5π   → (  2.56, -38.40)
//     中央奥    (    0, -4608) 向き0.5π   → (  0.00, -46.08)
//   オレンジは青を原点まわりに180度回した配置(位置の符号反転・向き+π)。RocketSim も同じ規則。
//
//   【確認できていないこと】どの人数でどの場所を使うかは、wiki に書かれていない。ここでは
//   「青が5か所から人数ぶんをランダムに選び、オレンジは同じ番号をミラーする(両チーム対称)」と決めた。
//   RocketSim は車の通し番号に5か所をシャッフルして割り当てている(座標の表そのものは取得できていない)。
//
//   座標変換: 本家(Z-up、yawは+x軸から時計回り、x軸は左向き)→このゲーム(左手系 Y-up、
//   yaw=0が+Z、正の向きで+Xへ回る)。斜めの2か所は左右対称に置いてあるので、左右の取り違えは
//   配置の集合を変えない。向きは「中央のボールの方を向く」45度。符号は GET_STATE で確認する。
//
//   配置方式:
//     Default … ヘッドレスは 1v1 のプレイだけ Legacy(今までの (0,1,-34) と (0,1,34))、それ以外は Random。
//               通常起動・--rpc は Random。
//     Legacy  … 1v1 のプレイ専用のテスト用の固定配置。2v2・3v3・観戦では使えない(RPCがエラーを返す)。
//     Random  … 本家の5か所からランダム。
//   順番(スロット)は「青チーム全員 → オレンジチーム全員」。
//==============================================================================
#include <cstdint>
#include <random>

namespace Kickoff {

	enum class Mode { Default = 0, Legacy = 1, Random = 2 };

	constexpr int kSpotCount = 5;
	constexpr float kPi = 3.14159265358979f;
	constexpr float kSpawnHeight = 1.0f;	// 今までの車のスポーン高さと同じ

	struct Spot { float x; float z; float yaw; };

	// 青チームの5か所(インデックス0〜4)。yaw=0が+Z向き、正で+X側へ回る(要 GET_STATE での確認)。
	inline const Spot& BlueSpot(int i)
	{
		static constexpr Spot kSpots[kSpotCount] = {
			{ -20.48f, -25.60f,  kPi * 0.25f },	// 斜め(右)
			{  20.48f, -25.60f, -kPi * 0.25f },	// 斜め(左)
			{  -2.56f, -38.40f,  0.0f },		// 後方(右)
			{   2.56f, -38.40f,  0.0f },		// 後方(左)
			{   0.00f, -46.08f,  0.0f },		// 中央奥
		};
		return kSpots[i < 0 ? 0 : (i >= kSpotCount ? kSpotCount - 1 : i)];
	}

	struct Placement {
		float x = 0.0f, y = kSpawnHeight, z = 0.0f;
		float yaw = 0.0f;
		int spot = -1;		// 5か所の番号(Legacyは-1)
		int team = 0;		// 0=青、1=オレンジ
	};

	struct State {
		Mode mode = Mode::Default;
		bool seedFixed = false;
		std::mt19937 engine;
		bool engineReady = false;
	};
	inline State& S() { static State s; return s; }

	inline void SetMode(Mode m) { S().mode = m; }
	inline Mode GetMode() { return S().mode; }
	// 固定のシードで再現できるようにする(RPC SET_KICKOFF seed=)。
	inline void SetSeed(uint32_t seed) { S().engine.seed(seed); S().engineReady = true; S().seedFixed = true; }
	inline void ClearSeed() { S().seedFixed = false; S().engineReady = false; }

	// Legacy が使える条件(1v1 のプレイだけ)。
	inline bool LegacyAllowed(int teamSize, bool spectate) { return teamSize == 1 && !spectate; }

	// 実際に使う方式(Legacy か Random)。Default はここで決める。
	inline Mode Effective(int teamSize, bool spectate, bool headless)
	{
		const Mode m = S().mode;
		if (m == Mode::Legacy) return Mode::Legacy;	// 呼ぶ側(RPC)が LegacyAllowed を確認済みの前提
		if (m == Mode::Random) return Mode::Random;
		return (headless && LegacyAllowed(teamSize, spectate)) ? Mode::Legacy : Mode::Random;
	}

	inline Placement Mirror(const Placement& b)
	{
		Placement o = b;
		o.x = -b.x;
		o.z = -b.z;
		o.yaw = b.yaw + kPi;
		o.team = 1;
		return o;
	}

	// 青 teamSize 台 → オレンジ teamSize 台の順に、2*teamSize 個の配置を out へ書く。戻り値は台数。
	// out は要素6以上。effectiveOut に実際の方式を返す。
	// engine(2026-12-13、タイトルの背景のボット戦): nullptr 以外なら、方式は常に Random で、共有の乱数(S().engine)の代わりにこの乱数を使う
	// (背景の試合が、試合の乱数・RPC SET_KICKOFF の種と方式に触れないため)。既定の nullptr なら今までどおり。
	inline int Plan(int teamSize, bool spectate, bool headless, Placement* out, Mode* effectiveOut = nullptr, std::mt19937* engine = nullptr)
	{
		if (teamSize < 1) teamSize = 1;
		if (teamSize > 3) teamSize = 3;
		const Mode eff = engine ? Mode::Random : Effective(teamSize, spectate, headless);
		if (effectiveOut) *effectiveOut = eff;
		if (eff == Mode::Legacy && LegacyAllowed(teamSize, spectate)) {
			out[0] = Placement{}; out[0].x = 0.0f; out[0].z = -34.0f; out[0].yaw = 0.0f; out[0].team = 0;
			out[1] = Placement{}; out[1].x = 0.0f; out[1].z = 34.0f; out[1].yaw = kPi; out[1].team = 1;
			return 2;
		}
		State& st = S();
		if (!engine && !st.engineReady) {
			std::random_device rd;
			st.engine.seed(rd());
			st.engineReady = true;
		}
		std::mt19937& rng = engine ? *engine : st.engine;
		int idx[kSpotCount] = { 0, 1, 2, 3, 4 };
		for (int i = kSpotCount - 1; i > 0; --i) {	// Fisher-Yates(標準ライブラリの shuffle は実装ごとに結果が違うので使わない)
			const int j = static_cast<int>(rng() % static_cast<uint32_t>(i + 1));
			const int t = idx[i]; idx[i] = idx[j]; idx[j] = t;
		}
		for (int k = 0; k < teamSize; ++k) {
			const Spot& sp = BlueSpot(idx[k]);
			Placement b;
			b.x = sp.x; b.z = sp.z; b.yaw = sp.yaw; b.spot = idx[k]; b.team = 0;
			out[k] = b;
			out[teamSize + k] = Mirror(b);
		}
		return teamSize * 2;
	}

}	// namespace Kickoff
