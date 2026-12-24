#pragma once
//==============================================================================
// IPhysicsWorld.h
//
//   物理エンジンを差し替え可能にするための抽象インターフェースです。
//   現時点では NullPhysicsWorld (何もシミュレーションしないダミー実装) と
//   BulletPhysicsWorld (実際にBullet Physicsで動かす実装) の2つを用意しています。
//
//   将来 Bullet Physics を導入するときは、
//     1) このインターフェースを実装した BulletPhysicsWorld クラスを追加する
//     2) ArenaScene::Init() 内で生成している
//        `std::make_unique<NullPhysicsWorld>()` を
//        `std::make_unique<BulletPhysicsWorld>()` に差し替える
//   の2点だけで、Car / Ball / Arena 側のコードは一切変更せずに
//   実際の物理シミュレーションへ移行できるように設計されています。
//==============================================================================
#include <cstdint>
#include <functional>
#include "../system/commontypes.h"

// 剛体を識別するためのハンドル型(実体は各PhysicsWorld実装内部で管理する)
using RigidBodyHandle = uint32_t;
constexpr RigidBodyHandle INVALID_RIGID_BODY = 0;

// 剛体の形状の種類
enum class RigidBodyShape {
	Box,		// 直方体(Carなどに使用)
	Sphere,		// 球(Ballに使用)
	TriangleMesh,	// 静的三角形メッシュ(btBvhTriangleMeshShape。Arenaの床/壁・天井・コーナーに使用)
};

// 剛体を生成する際に渡すパラメータ一式
struct RigidBodyDesc {
	RigidBodyShape shape = RigidBodyShape::Box;
	Vector3 position = Vector3(0.0f, 0.0f, 0.0f);
	Vector3 halfExtents = Vector3(0.5f, 0.5f, 0.5f);	// Box用の半径(幅・高さ・奥行きの半分)
	// NOTE(追加): Box用。底面の前後(Z方向)の下端を面取りする大きさ(bevelDepth=Z方向の長さ、
	// bevelHeight=Y方向の高さ)。0なら通常の直方体。箱の前面がカーブ入口のメッシュの縁に
	// 水平法線で当たって急停止するのを防ぎ、鼻先が上向きの法線で乗り上げるようにする。
	float bevelDepth = 0.0f;
	float bevelHeight = 0.0f;
	float radius = 0.5f;								// Sphere用の半径
	float mass = 1.0f;									// 0を指定すると静的(動かない)オブジェクトになる想定
	bool isStatic = false;								// true: Arenaの床・壁など固定オブジェクト

	// 各軸まわりの回転をどれだけ物理演算に反映するか(1.0=そのまま反映、0.0=その軸の回転を拘束)。
	// 既定値は「制限なし」。例えばCarはY軸(旋回)以外をロックしたいので、生成時に(0,1,0)を指定する。
	// (Bulletのbody->setAngularFactor()に相当するもので、「どの軸をロックするか」はゲームプレイ側の
	//  都合であって物理エンジン固有の話ではないため、汎用的な設定値としてここに置いてある)
	Vector3 angularFactor = Vector3(1.0f, 1.0f, 1.0f);

	// NOTE(追加): TriangleMesh専用。静的(mass=0)な三角形の集合——Arenaは、手続き生成した
	// 面取り・曲面付きの床/壁/天井(ArenaGeometry.h参照)にこれを使用する。ポインタが指す
	// 配列は、CreateRigidBody()の呼び出しそのものの間だけ生存していればよく
	// (BulletPhysicsWorldが三角形データを自身のbtTriangleMeshへコピーするため)、それ以降は
	// 不要。meshIndexCountは3の倍数でなければならない(連続する3個のインデックスで1三角形、
	// D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELISTのインデックスバッファと同じ形式)。
	const Vector3* meshVertices = nullptr;
	uint32_t meshVertexCount = 0;
	const uint32_t* meshIndices = nullptr;
	uint32_t meshIndexCount = 0;
};

// NOTE(追加・診断「近接球+固定遅延では実接触とずれる」対応): 物理ステップ(1tick)の開始時点の
// 剛体の状態。RocketSimの_OnHitが使う「前tick終了時点の状態(ball/car GetState())」に相当し、
// 車→ボールの追加インパルス(Ball::OnCarBallContact)がΔvや方向の計算に使う。
struct BodyStateSnapshot {
	Vector3 position{};
	Quaternion rotation = Quaternion::Identity;
	Vector3 linearVelocity{};
};

// Bulletが報告した、そのtickで最も深い車-ボール接触点。normalは車からボールへ向かう向き。
struct CarBallContactPoint {
	Vector3 point{};
	Vector3 normal{};
};

// Bulletが車(箱/ハル)とボール(球)の「実際の接触」を検出したtickの終了時に呼ばれるハンドラ。
// tickは物理サブステップ(1/120秒)ごとに1増える通し番号。carPre/ballPreはそのtick開始時点の状態。
using CarBallContactHandler = std::function<void(RigidBodyHandle car, RigidBodyHandle ball, uint64_t tick,
	const BodyStateSnapshot& carPre, const BodyStateSnapshot& ballPre, const CarBallContactPoint& contact)>;

// 車の「衝突」(車↔アリーナ、車↔車)の通知。演出(火花など)のための読み取り専用の情報で、物理の計算・衝突の応答には一切関与しない。
// 車↔ボールはここに含めない(既存のCarBallContactHandlerとBallHitの出来事を使う)。
enum class CarImpactSurface { Floor = 0, Wall = 1, Ceiling = 2, Car = 3 };

struct CarImpactInfo {
	RigidBodyHandle car = INVALID_RIGID_BODY;
	RigidBodyHandle other = INVALID_RIGID_BODY;	// 相手が車のときだけ(アリーナはINVALID_RIGID_BODY)。車同士ではcarの方が番号が小さい
	CarImpactSurface surface = CarImpactSurface::Wall;
	Vector3 point{};		// 接触点(ワールド)
	Vector3 normal{};		// 相手(アリーナ/他の車)からcarへ向かう向き
	float approach = 0.0f;	// 接近の速さ[m/s]: tick開始時点の相対速度を、接触法線へ投影した値
	Vector3 slideVelocity{};	// 面に沿った相対速度[m/s](相対速度から法線成分を除いたもの。見た目の演出が火花の向きに使う)
	uint64_t tick = 0;		// 物理サブステップの通し番号
};

// 衝突の通知の出し方(出発値。調整項目はeffects/defs/ImpactSparkParams)。
struct CarImpactSettings {
	float surfaceMinApproach = 2.5f;	// 床・壁・天井で通知する最小の接近速さ[m/s]
	float carMinApproach = 3.0f;		// 車同士で通知する最小の接近速さ[m/s]
	float cooldownSeconds = 0.25f;		// 同じ組(車と相手と面の種類)の再通知までの間隔[s]。物理のtickで数える
	float undersideDot = 0.7f;			// 車の上方向と法線の内積がこれ以上なら「車体の下側の接触(着地・車輪側)」として通知しない
	float roofMinApproach = 4.0f;		// 屋根側の接触(車の上方向と法線の内積が-undersideDot以下。法線は相手→車)で床・壁・天井へ当たったとき、surfaceMinApproachの代わりに使う最小の接近速さ[m/s]
};

using CarImpactHandler = std::function<void(const CarImpactInfo&)>;

// ボールの「跳ね返り」(ボール↔アリーナ)の通知。サウンドのための読み取り専用の情報で、物理の計算・衝突の応答には一切関与しない。
// 面の種類は法線のyで決める(0.7より大きい=床、-0.7より小さい=天井、それ以外=壁。ゴールネットも同じメッシュなので壁になる)。
enum class BallBounceSurface { Floor = 0, Wall = 1, Ceiling = 2 };

struct BallBounceInfo {
	RigidBodyHandle ball = INVALID_RIGID_BODY;
	BallBounceSurface surface = BallBounceSurface::Floor;
	Vector3 point{};		// 接触点(ワールド)
	Vector3 normal{};		// アリーナからボールへ向かう向き
	float approach = 0.0f;	// 接近の速さ[m/s]: tick開始時点のボール速度を、接触法線へ投影した値(アリーナは動かない)
	uint64_t tick = 0;		// 物理サブステップの通し番号
};

// 跳ね返りの通知の出し方(出発値。調整項目はSoundグループ)。
struct BallBounceSettings {
	float minApproach = 1.5f;		// 通知する最小の接近速さ[m/s]。転がり・継ぎ目の誤接触(0.7m/s以下)を除く
	float cooldownSeconds = 0.10f;	// 同じ組(ボールと面の種類)の再通知までの間隔[s]。物理のtickで数える
};

using BallBounceHandler = std::function<void(const BallBounceInfo&)>;

// ボールが床らしい面(法線のy>0.7)に触れた記録(1 tick に1つ。IPhysicsWorld::GetBallFloorTouchesSince)。試合の進行(0秒の終わり)のための読み取り専用の値。
struct BallFloorTouch {
	RigidBodyHandle ball = INVALID_RIGID_BODY;
	uint64_t tick = 0;		// 物理サブステップの通し番号
	Vector3 point{};		// 接触点(ワールド)。その tick の床らしい接触のうち一番低い点
	Vector3 normal{};		// アリーナからボールへ向かう向き
	float distance = 0.0f;	// Bullet の接触の距離[m](負=めり込み)
};

/**
 * @class IPhysicsWorld
 * @brief 物理シミュレーション全体を表す抽象インターフェース
 *
 * @details
 *  Car / Ball / Arena は、このインターフェース越しにだけ物理エンジンへ
 *  アクセスします。具体的な物理エンジン(Bullet等)の型を直接参照しないことで、
 *  実装の差し替えを容易にしています。
 */
class IPhysicsWorld {
public:
	virtual ~IPhysicsWorld() = default;

	virtual void Init() = 0;
	virtual void Dispose() = 0;

	// deltaSeconds 秒分シミュレーションを進める
	// (NullPhysicsWorld では何もしません。BulletPhysicsWorldでは btDiscreteDynamicsWorld::stepSimulation を呼びます)
	virtual void Step(float deltaSeconds) = 0;

	// 剛体を生成・破棄する
	virtual RigidBodyHandle CreateRigidBody(const RigidBodyDesc& desc) = 0;
	virtual void DestroyRigidBody(RigidBodyHandle handle) = 0;

	// 剛体の現在位置・回転を取得する
	// (NullPhysicsWorld では生成時の位置を返すだけで、シミュレーションはされません)
	virtual Vector3 GetPosition(RigidBodyHandle handle) const = 0;
	virtual Quaternion GetRotation(RigidBodyHandle handle) const = 0;

	// NOTE(追加): 通常の物理的な動きを完全に経由せず、剛体を新しい位置/回転へ即座に
	// 移動させる(押し出しではなく、いわゆるテレポート)——ゴール後のリスポーンや
	// キックオフ用。速度には一切触れないため、動きも止めたい呼び出し側は、別途
	// SetLinearVelocity/SetAngularVelocity(Zero)を呼ぶこと。
	virtual void SetTransform(RigidBodyHandle handle, const Vector3& position, const Quaternion& rotation) = 0;

	// NOTE(追加・カーブ区間カクカク不具合対応): SetTransformと異なり、位置と速度(線形・角)は
	// 一切変更せず、回転のみを直接書き換える。カーブ区間の継ぎ目でBullet自身の接触応答が
	// 車を異常な角速度で一瞬スピンさせ、その回転がその1ステップ内で姿勢へ焼き込まれてしまう
	// 問題(詳細はCar.cppのm_lastCommandedAngularVelocity/回転棄却ロジック参照)に対し、
	// 検知した異常な回転だけをその場で打ち消すために追加した。速度をゼロ化してしまう
	// SetTransformではこの用途に使えない(車の前進速度まで消えてしまうため)。
	virtual void SetRotation(RigidBodyHandle handle, const Quaternion& rotation) = 0;

	// 剛体に速度・力積を与える(Bulletが実際に本体を発動する部分)
	virtual void SetLinearVelocity(RigidBodyHandle handle, const Vector3& velocity) = 0;
	virtual Vector3 GetLinearVelocity(RigidBodyHandle handle) const = 0;
	virtual void ApplyImpulse(RigidBodyHandle handle, const Vector3& impulse) = 0;

	// 角速度を設定する(車の旋回操作用。Y軸まわりに回すことを想定)
	virtual void SetAngularVelocity(RigidBodyHandle handle, const Vector3& angularVelocity) = 0;

	// NOTE(追加): ボールのスピン管理用。現在の角速度を読み取り、時間経過での減衰(角度
	// ダンピング)や最大スピン速度のクランプをゲームプレイ側(Ball::Update())で行えるように
	// する。SetAngularVelocityは既に存在するため、書き戻しは既存のそちらを使う。
	virtual Vector3 GetAngularVelocity(RigidBodyHandle handle) const = 0;

	// NOTE(追加): 中心以外の指定したワールド座標の点に力積を加える(ApplyImpulseは常に
	// 重心に加えるため、これでは回転=トルクが一切発生しない)。中心からのオフセットに
	// 応じて自然にトルクが生まれるため、車とボールのヒット処理でのスピン生成に使う
	// (詳細はBall::ApplyCarHit()参照)。centerと同じ点を渡せばApplyImpulseと等価になる。
	virtual void ApplyImpulseAtPoint(RigidBodyHandle handle, const Vector3& impulse, const Vector3& worldPoint) = 0;

	// NOTE(追加): 剛体の質量を実行時に変更する(慣性テンソルも質量に合わせて再計算される)。
	// ImGuiのチューニングUIから車の質量(Car::m_mass)をリアルタイムに調整できるようにする
	// ために追加した。生成時のRigidBodyDesc::massは初期値を一度だけ設定するのみで、以後は
	// これを使わない限り物理エンジン側の実際の質量は変わらない点に注意(呼び出し元が
	// 保持している「質量のつもりの値」を変えただけでは、力の計算に使う分子は変わっても、
	// 実際の加速度を決める分母(物理エンジン側の質量)は古いままになってしまう)。
	virtual void SetMass(RigidBodyHandle handle, float mass) = 0;

	// NOTE(追加): Sphere形状の剛体(Ball)の半径を実行時に変更する。SetMassと同様、慣性
	// テンソルも新しい半径に合わせて再計算される(質量は変えない)。Sphere以外の形状の
	// 剛体に対して呼んだ場合は何もしない(実装側で形状の種類を確認して無視する)。
	virtual void SetSphereRadius(RigidBodyHandle handle, float radius) = 0;

	// 剛体を物理ワールドから一時的に外す/戻す(ゴール演出中にボールを外す用)。外れている間は衝突も接触の検出も起きず、
	// 位置・回転は外した時点のまま読める。戻すときは、外す前の衝突のグループとマスクを保存した値で入れ直す(既定値には戻さない)。
	// 状態が変わったときだけtrueを返す(すでにその状態なら何もせずfalse)。既定の実装は何もしない(NullPhysicsWorld)。
	virtual bool SetBodyInWorld(RigidBodyHandle handle, bool inWorld) { (void)handle; (void)inWorld; return false; }
	virtual bool IsBodyInWorld(RigidBodyHandle handle) const { (void)handle; return true; }

	// 検証用(読み取りだけ): 剛体の衝突のグループ・マスク・フラグ・印(userIndex)・休止の状態。
	// 外れている間のグループ・マスクは、戻すときに使う保存値。
	struct BodyCollisionInfo {
		bool inWorld = true;
		int filterGroup = 0;
		int filterMask = 0;
		int collisionFlags = 0;
		int userIndex = 0;
		int activationState = 0;
	};
	virtual bool GetBodyCollisionInfo(RigidBodyHandle handle, BodyCollisionInfo* out) const { (void)handle; (void)out; return false; }

	// NOTE(追加):
	// Phase 6 エアロール用。生成後に、剛体がどの軸まわりの回転を許可されるかを
	// ゲームプレイ側のコードから変更できるようにする(上のRigidBodyDesc::angularFactorは
	// 初期値を一度だけ設定するのみ)。Carにはこれが必要——接地して起立している間は
	// angularFactorをY軸のみにロックしておく(走行中に接触や衝突で回転させられないように
	// するため)が、空中にいる間や、姿勢が崩れて着地した(接地していない)場合は
	// (1,1,1)にロックを解除する必要がある。そうすることで、実際の衝突・重力によるトルクが、
	// バランスを崩して着地した車を自然に転倒させられるようにし、傾いた姿勢のまま
	// 永久に固まってしまうことを防いでいる。
	virtual void SetAngularFactor(RigidBodyHandle handle, const Vector3& factor) = 0;

	// NOTE(修正):
	// originからdirection方向(正規化済み想定)へ、maxDistanceまでレイを飛ばす。その距離内で
	// 何かに当たれば(excludeHandleが指定されていればそれを除く)trueを返す。
	// Car::IsGrounded()(Phase 3のジャンプ機能)向けに追加。最初のバージョンには、問い合わせ元の
	// 剛体自身を除外する方法がなく、代わりにコリジョンボックスのすぐ外側からレイを開始する
	// 方式に頼っていた——これは、車が床にぴったり接している(隙間ゼロ、通常のソルバーの
	// めり込みによりわずかに負の値になることもある)瞬間に破綻していた。レイの始点が
	// すでに床自身のボックスの内側になってしまい、それはヒットとして検出されないため。
	// excludeHandleを使うことで、Car::IsGrounded()は自分自身の中心から直接レイを飛ばし、
	// 自分自身を無視できるようになり、この脆いイプシロン処理を完全に回避できる。
	// (NullPhysicsWorldには当たるものが何もないため、常にfalseを返す)
	//
	// NOTE(追加): outNormalは、指定されていて何かに当たった場合、ヒット地点の表面法線を
	// 受け取る。Carのホイールのレイキャストが、接触した面がどちらを向いているかを判定
	// できるようにするために追加(「接地(wheels down)」の判定と走行を、床限定から
	// 壁・天井へ一般化するために必要——Car::CountWheelsGrounded()参照)。当たったかどうか
	// だけを気にする呼び出し側では、nullのままにしてよい。
	// NOTE(追加・コードレビュー対応): レイが当たるのは静的な剛体(アリーナのメッシュ)だけ。
	// ボール・ボット車などの動的剛体は「路面」ではないため、ホイール/吸着/トンネル救済の
	// 判定がそれらを地面と誤認しないよう、実装側でヒット対象から除外する。
	virtual bool Raycast(const Vector3& origin, const Vector3& direction, float maxDistance, RigidBodyHandle excludeHandle = INVALID_RIGID_BODY, Vector3* outNormal = nullptr, float* outDistance = nullptr) const = 0;

	// 実際に物理シミュレーションを行っているかどうか
	// (NullPhysicsWorld では false、BulletPhysicsWorld では true を返す想定)
	virtual bool IsUsingRealPhysics() const = 0;

	// NOTE(追加・診断用): カーブ区間走行中の「カクカクした動き」調査のために追加した、
	// 読み取り専用の診断API。指定した剛体が現在関わっている接触点のうち、最も深い
	// (負に大きい)貫通量と、その接触の法線(Bulletの流儀で、相手オブジェクトから
	// この剛体へ向かう向き)を返す。接触が無ければ0.0fを返す(outNormalも変更しない)。
	// シミュレーション自体には一切影響しない(既存の接触解決・速度・位置を変更しない)。
	// NullPhysicsWorldは常に0.0fを返すだけのno-op。
	virtual float GetMaxPenetrationDepth(RigidBodyHandle handle, Vector3* outNormal = nullptr) const = 0;

	// NOTE(追加・コードレビュー対応): 車がここ数tick以内にボールと(Bulletの実接触で)接触していたか。
	// 打球の反動で生じた車の回転を、継ぎ目の異常スピンと誤判定して巻き戻さないために使う
	// (Car::Update参照)。NullPhysicsWorldは接触を検出しないため常にfalse。
	virtual bool HasRecentCarBallContact(RigidBodyHandle car, float withinSeconds) const { return false; }

	// NOTE(追加・着地補助): 車の本体(ハル)がアリーナ(静的メッシュ)に最近接触していたか。接触していれば、世界から車へ向かう
	// 接触法線をoutNormalTowardCarへ返す(RocketSimのworldContact相当)。Car::ApplyAutoRollが、車輪が接地していない
	// 横倒し・逆さの着地でも起き上がらせるために使う。NullPhysicsWorldは常にfalse。
	virtual bool GetRecentCarWorldContact(RigidBodyHandle car, float withinSeconds, Vector3* outNormalTowardCar) const { return false; }

	// NOTE(追加): 車とボールの実接触イベントのハンドラ登録。BulletPhysicsWorldのみが呼ぶ
	// (Bulletのcontact-addedコールバックで検出→各サブステップ終了時に通知)。
	// NullPhysicsWorldは接触を検出しないため既定では何もしない。
	virtual void SetCarBallContactHandler(CarBallContactHandler handler) {}

	// NOTE(追加・演出用): 車の衝突(車↔アリーナ、車↔車)の通知。BulletPhysicsWorldのみが呼ぶ(tickの終了時)。
	// 記録は接触点の値を読むだけで、物理には影響しない。NullPhysicsWorldは何もしない。
	virtual void SetCarImpactHandler(CarImpactHandler handler) {}
	virtual void SetCarImpactSettings(const CarImpactSettings& settings) {}

	// NOTE(追加・サウンド用): ボールの跳ね返り(ボール↔アリーナ)の通知。BulletPhysicsWorldのみが呼ぶ(tickの終了時)。
	// 記録は接触点の値を読むだけで、物理には影響しない。NullPhysicsWorldは何もしない。
	virtual void SetBallBounceHandler(BallBounceHandler handler) {}
	virtual void SetBallBounceSettings(const BallBounceSettings& settings) {}

	// NOTE(追加・試合の進行用。2026-12-06): ボールが床らしい面(法線のy>0.7)に触れた記録。物理のtickごとに、その tick の床らしい接触のうち
	// 接触点が一番低いものを1つ残す(直近 kBallFloorTouchHistory 個)。0秒でボールが床に触れたら試合を終える判定(ArenaScene)が読む。
	// 接触点の値を写すだけで、物理の計算・衝突の応答・出来事(BallBounce など)には一切関与しない。NullPhysicsWorld は何も記録しない。
	// GetPhysicsTick は今までに進んだ tick の数(ステップの前に読んでおき、sinceTick に渡すと「このステップの中の接触」だけを取れる)。
	static constexpr int kBallFloorTouchHistory = 16;
	virtual uint64_t GetPhysicsTick() const { return 0; }
	virtual int GetBallFloorTouchesSince(uint64_t sinceTick, BallFloorTouch* out, int maxCount) const { (void)sinceTick; (void)out; (void)maxCount; return 0; }
};
