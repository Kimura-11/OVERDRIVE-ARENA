#pragma once
//==============================================================================
// ISustainedEffect.h
//
//   「条件が続く間ずっと出る型」の演出のインターフェース(ブーストの煙・火花・超音速の筋など)。
//   IEffect(出来事で始まり、時間で終わる型)とは別のインターフェースで、次の点が違う:
//     - 始まりも終わりも出来事ではなく、毎フレーム受け取る状態(EffectFrameState)で決まる。
//     - 自分で「終わった」ことにならない。ゲームのリセット・キックオフ(MatchStart / MatchReset / KickoffStart)でも止まらない
//       (条件が続けば出し続け、条件が切れれば粒子が自然に消えるだけ)。
//     - EffectSystem の同時数(kMaxEffects)・優先度の置き換え・統計(fxsys_*)には数えない。
//   EffectSystem が登録された分を1つずつ作って持ち、更新(UpdateSustained)と描画(DrawSustained)を呼ぶ。
//   ゲーム側(Car)はこの型を知らない。ArenaScene::draw が、車の状態を読み取り専用の EffectFrameState にして渡す。
//
//   演出は見た目だけ。ゲームの状態(Car・Ball・MatchState)は読み書きしない。
//==============================================================================
#include "../system/CommonTypes.h"

// 3Dの描画をどの層で行うか。ガラス(壁・天井。Arena::DrawTransparent)の前か後か。
enum class EffectDrawLayer {
	BeforeGlass,
	AfterGlass,
};

// 車1台分の状態(読むだけ)。slotは0〜EffectFrameState::kMaxCars-1(同じ車は毎フレーム同じslot)。
struct EffectCarState {
	int slot = 0;
	bool boosting = false;				// Car::IsBoosting()(押している && 残量あり)
	Vector3 position;					// 車の原点(当たり判定の中心)
	Quaternion rotation;				// 車の姿勢
	Vector3 velocity;					// 車の速度
	Vector3 nozzleLocal;				// 排気口(車のローカル座標)
	float supersonicThreshold = 22.0f;	// 超音速の開始速度[m/s](Car::GetSupersonicThreshold())
};

// 1フレーム分の状態。描画側(ArenaScene::draw)が作る。
struct EffectFrameState {
	static constexpr int kMaxCars = 6;
	int carCount = 0;
	EffectCarState cars[kMaxCars];

	// カメラが見ている車のスロット(2026-11-26、超音速の風の線のために足した。情報だけ)。試合中は自分の車(0)、観戦は追っているボット、
	// リプレイは追っている車。観戦でボールだけを追っているときは -1(見ている車は無い)。読まない演出には影響しない。
	int focusSlot = -1;
	// カメラの値(描画で今フレームの行列ができているときだけ cameraValid が真)。cameraForward は視線の向き(単位ベクトル)、
	// cameraProjScaleY は投影の縦の倍率(Projection._22 = 1/tan(縦FOV/2))、viewportHeight は画面の高さ[px]。
	bool cameraValid = false;
	Vector3 cameraPosition;
	Vector3 cameraForward;
	float cameraProjScaleY = 0.0f;
	float viewportHeight = 0.0f;
	// view × projection(行ベクトルの規約。画面の位置を求める診断に使う。cameraValid が偽なら単位行列のまま)。
	Matrix4x4 cameraViewProj;
};

class ISustainedEffect {
public:
	virtual ~ISustainedEffect() = default;

	// 登録名と、設定で有効か。有効でなければ EffectSystem は更新も描画もしない(粒子は Clear される)。
	virtual const char* Name() const = 0;
	virtual bool IsEnabled() const = 0;

	// 動かすのに必要な素材(テクスチャ・シェーダー・描画部品)を初回に読む。使えればtrue(失敗したら以後falseを返し続ける)。
	virtual bool EnsureReady() = 0;

	// 描画側の実時間dt(丸めない。必要な丸めは各演出が行う)と今フレームの状態で進める。使える間(ActivateSustainedがtrue)だけ毎フレーム呼ばれる。
	virtual void Update(float deltaSeconds, const EffectFrameState& frame) = 0;
	// 3Dの描画。Layer()が返す層の呼び出しでだけ描く。
	virtual EffectDrawLayer Layer() const = 0;
	virtual void Draw3D(const Vector3& cameraPosition) = 0;

	// 粒子を全部消す(使えない間は毎フレーム呼ばれる)。GPUのリソースは残す。
	virtual void Clear() = 0;
	// GPUのリソースと粒子を解放する(シーン終了。次に使うとき EnsureReady がまた作る)。
	virtual void Release() = 0;
};
