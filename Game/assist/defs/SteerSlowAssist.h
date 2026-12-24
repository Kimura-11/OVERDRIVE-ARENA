#pragma once
//==============================================================================
// SteerSlowAssist.h
//
//   「ボールに当てやすくする」アシストの1つ目: ステアのスローダウン(エイムアシストのスローダウンに近い考え方)。
//   車がボールに当たれる向きを向いているとき、ステア入力の効きを弱めて、向きがボールから外れにくくする。
//   入力の書き換え口(ModifyInput)だけを使う。Car・Ball・物理には触れない(アシストがオフなら元の車と完全に同じ)。
//
//   [仕組み]
//     1. 状況の判定: 地上の走行中(床・走行可能・パワースライドなし・前進中・一定の速さ以上)のときだけ働く。
//     2. 「当たれる向き」の判定: 基準の向き u(車の向き、または速度の向き)と、ボールの位置 P(現在、または予測)から、
//        水平の角度のずれ e(+が右)と、当たれる許容角 θ_hit(d) = asin((ボール半径 + 車の半幅 + HitMargin) / d) を求める。
//        |e| ≦ θ_hit で重み1、θ_hit × FadeOutRatio で重み0(その間は smoothstep)。
//        さらに、距離の窓(遠い側・近い側)、ボールの高さ(地上の車が届く高さか)、近づく速さ、最大角度の重みを掛ける。
//     3. 弱め方: 入力×k。曲がり方は入力に比例する(ヨー角速度 = 入力 × 4.3 × スケール)ので、kがそのまま旋回の鈍さになる。
//        ボールから「外れる向き」のステアをMinScaleまで強く弱め、「向かう向き」は弱めない(S3では許容角の内側だけ少し弱める)。
//        外れる/向かうの境目は連続的に混ぜる(e=0付近でkが跳ばない)。
//     4. 抜け出し: 外れる向きを押し続けて EscapeHoldStart 秒を超えると効きが抜け始め、EscapeHoldEnd 秒でゼロになる
//        キーボードもスティックも同じ(スティックの倒し量では抜けない。
//        「押している」= 外れる向きの入力の大きさが0.3より大きい間。離しても RearmTime の間は時間を保つ)。
//     5. フレームレート: 重みは位置・角度の連続関数でdtに依存しない。なまらせ(AttackTau/ReleaseTau)と押し続けた時間は
//        dt(秒)で計算する(指数追従 1-exp(-dt/τ))。
//
//   [比較用の一時スイッチ(保存しない。RPC SET_ASSIST name=steerslow probe_judge= probe_mode=)]
//     probe_judge: 1=ボールの現在位置+車の向き / 2=予測位置+車の向き(既定) / 3=予測位置+速度の向き(3〜7m/sで車の向きから切り替え)
//     probe_mode : 1=S1 左右一律に弱める / 2=S2 外れる向きだけ弱める / 3=S3 S2+許容角の内側で向かう向きも少し弱める(既定)
//
//   これは推測と仮定を多く含む(ボールに当たれる許容角の幾何、判定案の優劣、重みの形、抜け出し時間の手触り)。
//   既定の判定案と値は、パイロットのテストと実機の手触りで決める(docs/handoff/09_アシスト.md)。
//==============================================================================
#include "../IAssist.h"

class SteerSlowAssist : public Assist::IAssist {
public:
	const char* Name() const override { return "SteerSlow"; }
	void ModifyInput(const Assist::Context& ctx, float strength, CarInput& input) override;
	void DrawTuningUI() override;
	bool SetParam(const char* key, float value) override;
	void DrawDebugUI() override;
#ifdef _DEBUG
	// Debugビルドの3D表示(判定の中身): 車の向き・速度の向き・予測したボール位置への線、当たれる許容角の帯(重み1)と外側の曲線(重み0)、
	// 距離の窓(25/15/3/1.5m)、最大角、ボール距離での許容角の弧、数値(e・hit・距離・各重み・k・ステアの前後)、効かない理由。読み取りだけ。
	void DrawDebugOverlay(int slot, const Assist::DebugOverlayOptions& opt) override;
#endif
	void AppendRpcState(std::string& out) const override;
	void ResetState() override;	// なまらせた重み・押し続けた時間・直近のフレームの記録を捨てる(設定は変えない)

	// 止める理由(デバッグ表示・RPCの reason)。
	enum Reason : int {
		kOk = 0,
		kNotFloor = 1,		// 床の上でない(空中・壁・天井)、または車輪が3本未満
		kCannotDrive = 2,	// 走行不可
		kFlipping = 3,
		kPowerslide = 4,	// パワースライドのボタンを押している、または量が残っている
		kReverse = 5,		// 後退中(ステアの向きが反転している、または前進していない)
		kNoBall = 6,
		kTooClose = 7,		// ボールの真上・真下に近すぎて向きが決まらない
		kReasonCount
	};

private:
	// 調整項目(保存するもの)。ツリー SteerSlow の直下に上の4つ+抜け出し・距離の窓、折りたたみ「Advanced」にそれ以外。
	// ラベル(=保存キー)は変えないこと。
	float m_minScale = 0.35f;			// 外れる向きの最小スケール(0.1〜1.0)
	float m_fadeOutRatio = 2.0f;		// 重みが0になる角度の、許容角に対する倍率(1.2〜4.0)
	float m_farStart = 25.0f;			// 距離の窓(遠い側): この距離で重み0
	float m_farFull = 15.0f;			// 同: この距離以内で重み1
	float m_nearStart = 3.0f;			// 距離の窓(近い側): この距離以上で重み1
	float m_nearEnd = 1.5f;				// 同: この距離以下で重み0(接触直前。接触後のボールの動きに干渉しない)
	float m_escapeHoldStart = 0.45f;	// 外れる向きを押し続けて効きが抜け始める時間[s]
	float m_escapeHoldEnd = 0.9f;		// 効きが0になる時間[s]
	// Advanced
	float m_innerTowardScale = 0.7f;	// S3: 許容角の内側(0.4〜0.6倍で消える)で向かう向きに掛けるスケール(0.5〜1.0)
	float m_hitMargin = 0.0f;			// 当たり許容への加算[m](-0.5〜1.0)
	float m_maxAngleDeg = 60.0f;		// これより外れたボールは対象外(20〜90。15°かけて消える)
	float m_minSpeed = 3.0f;			// 前進速度がこれ未満は対象外(1〜8。1m/sかけて消える)
	float m_maxReachHeight = 2.0f;		// 予測到達時のボール中心の高さがこれ以上は対象外(1.2〜3。0.5mかけて消える)
	float m_leadTimeMax = 0.8f;			// ボールの予測の上限時間[s](0〜1.5。0で現在位置)
	float m_rearmTime = 0.25f;			// 外れる向きを離してから、押し続けた時間を0に戻すまで[s]
	float m_attackTau = 0.06f;			// 重みが上がるときのなまらせの時定数[s]
	float m_releaseTau = 0.20f;			// 重みが下がるときのなまらせの時定数[s]
	float m_blendStart = 3.0f;			// 判定案3: 基準を車の向きから速度の向きへ切り替える速さ[m/s]の始まり
	float m_blendEnd = 7.0f;			// 同・終わり

	// 比較用の一時スイッチ(保存しない)。
	float m_probeJudge = 2.0f;			// 1/2/3
	float m_probeMode = 3.0f;			// 1/2/3

	// 車(スロット)ごとの内部状態(アシストが呼ばれなかったフレームをまたぐと捨てる)。
	struct State {
		bool valid = false;
		unsigned long long lastFrame = 0;
		float gain = 0.0f;				// なまらせた重み
		float awayHold = 0.0f;			// 外れる向きを押し続けた時間[s]
		float releaseTimer = 0.0f;		// 外れる向きを離している時間[s]
	};
	// 直近のフレームの判定の途中の値(デバッグ表示・RPC用)。
	struct Debug {
		bool ran = false;
		int reason = kOk;
		float eDeg = 0.0f, thetaDeg = 0.0f, dist = 0.0f, predY = 0.0f, lead = 0.0f;
		float wAngle = 0.0f, wMax = 0.0f, wFar = 0.0f, wNear = 0.0f, wClose = 0.0f, wSpeed = 0.0f, wHeight = 0.0f;
		float wBase = 0.0f, wEscape = 0.0f, wInner = 0.0f, target = 0.0f, gain = 0.0f;
		float away = 0.0f, kAway = 1.0f, kToward = 1.0f, k = 1.0f;
		float awayHold = 0.0f;
		float steerIn = 0.0f, steerOut = 0.0f;
		// 3D表示(DrawDebugOverlay)用の記録。入力された値を書き写すだけで、判定には使わない。
		bool ballValid = false;				// このフレームのボールの位置が有効か
		Vector3 ballPos = Vector3::Zero;	// ボールの現在位置
		Vector3 carPos = Vector3::Zero;		// 車の位置(当たり判定の中心)
		Vector3 carVel = Vector3::Zero;		// 車の速度
		float ballRadius = 0.0f;
		bool geomValid = false;				// 下の3つ(基準の向き・予測位置・reach)が今のフレームで求まった
		Vector3 refDir = Vector3::Zero;		// 判定に使った基準の向き(水平。正規化)
		Vector3 predPos = Vector3::Zero;	// 判定に使ったボールの位置(予測または現在)
		float reach = 0.0f;					// 当たれる横方向の距離 = ボール半径 + 車の半幅 + HitMargin[m]
	};
#ifdef _DEBUG
	// 3D表示の要素ごとのオン・オフ(保存しない。ImGuiの Assist ウインドウの SteerSlow の details に出る)。
	bool m_ovDirs = true;		// 車の向き・速度の向き・ボールへの線
	bool m_ovPred = true;		// 予測したボール位置(円・高さの線)
	bool m_ovStrip = true;		// 当たれる許容角の帯(重み1)
	bool m_ovOuter = true;		// 重みが0になる外側の曲線
	bool m_ovArcs = true;		// 距離の窓(25/15/3/1.5m)
	bool m_ovRays = true;		// 最大角の線
	bool m_ovHitArc = true;		// ボールの距離での許容角の弧(hit と weight 0)
#endif
	State m_state[Assist::kSlotCount];
	Debug m_debug[Assist::kSlotCount];
};
