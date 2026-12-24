#pragma once
//==============================================================================
// Ball.h
//
//   ロケットリーグ風のボールです。Bullet Physics側の動的剛体(球)として登録し、
//   重力・バウンド・車との当たり判定はすべてBullet自身の通常の剛体シミュレーション
//   任せです(BulletPhysicsWorld::CreateRigidBody()がSphere形状に対して
//   反発係数0.6・摩擦係数0.35を設定済み。実際のロケットリーグのボール対ワールドの
//   物理定数としてよく引用される値)。
//==============================================================================
#include <unordered_map>
#include "../system/commontypes.h"
#include "../physics/IPhysicsWorld.h"
#include "GoalReplay.h"

class BallTouchHistory;

// NOTE(追加・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応、デバッグ
// 可視化用): Ball::OnCarBallContact()が直近に計算した値をまとめて保持する。ユーザー要望の
// 「画面上にCar Velocity/Ball Velocity/Car Angular Velocity/Contact Point/Contact Normal/
// Contact Point Velocity/Relative Velocityを表示できるようにする」に対応したもの。
// contactPointVelocityはこの追加インパルス自体の計算には使っていない(VERIFIED:
// 実際のRLの追加インパルスはボール中心へ直接適用され、接触点オフセットに依存しない
// ——Ball.cppのApplyCarHit実装コメント参照)が、「本来の剛体衝突(Bullet側)がどれだけの
// 接触点速度を見ているはずか」を見比べるための参考値として計算・表示する。
struct CarHitDebugInfo {
	bool hasContact = false;			// 直近でBulletの実接触(contact-addedコールバック)を検出したか
	Vector3 contactPoint{};			// 接触点(ワールド座標)
	Vector3 contactNormal{};			// 接触法線(車→ボール向き)
	Vector3 carPosition{};
	Vector3 carVelocity{};
	Vector3 carAngularVelocity{};
	Vector3 ballVelocity{};
	Vector3 relativeVelocity{};		// ballVelocity - carVelocity
	Vector3 contactPointVelocity{};	// carVelocity + carAngularVelocity × (contactPoint - carPosition)(参考値)
	bool impulseApplied = false;		// このフレーム、実際に追加インパルスを加えたか
	// NOTE(追加・実機調査「12ケーステストマトリクス」用): impulseAppliedは「直近のヒット」の
	// 値を保持し続ける(ApplyCarHit参照)ため、一度trueになった後は、次のヒットが起きても
	// "このフレームで新たに発生したか"をこのフラグだけでは判定できない(前回のヒットの
	// 値が使い回される)。そのため、実際に追加インパルスを適用するたびに+1する単調増加の
	// カウンタを用意し、外部(ヘッドレスRPC等)からは「前回確認した値から増えたか」で
	// 新規ヒットを検出できるようにする。
	int hitCount = 0;
	Vector3 impulseDir{};				// 加えた(または計算上の)インパルスの向き
	float impulseMagnitude = 0.0f;		// 加えた(または計算上の)インパルスの大きさ
	float relSpeed = 0.0f;				// relativeVelocity.Length()(J=m*relSpeed*speedFactor*nの|Δv|)
	float speedFactor = 0.0f;			// s(|Δv|)(区間線形補間の結果、ApplyCarHit参照)

	// NOTE(追加・実機確認「上方向が弱い問題を、Bullet由来と追加インパルス由来に分けて
	// 診断できるように」対応): ballVelocityBefore/Afterはこのヒット(接触開始直前〜
	// 追加インパルス適用後)の前後のボール速度そのもの。bulletDeltaVは接触が始まる
	// 直前(非接触時の最後の値)から、追加インパルスを適用する直前(=Bullet自身の
	// 標準衝突が解決した後)までの速度変化——つまりBullet自身の衝突だけが生んだ変化分。
	// additionalDeltaVはこの関数が加えた追加インパルスによる速度変化分(impulse/mass、
	// 他の計算とは無関係に厳密に一致する)。bulletDeltaV+additionalDeltaV=
	// ballVelocityAfter-ballVelocityBeforeになるはず(数値誤差を除く)。
	Vector3 ballVelocityBefore{};
	Vector3 ballVelocityAfter{};
	Vector3 bulletDeltaV{};
	Vector3 additionalDeltaV{};
};

class Ball {
public:
	void Init(IPhysicsWorld* physicsWorld, const Vector3& spawnPos);
	void Dispose();

	// NOTE(追加): ゴール後のリスポーン/キックオフ用——ボールを速度ゼロの状態で
	// `position`へテレポートさせる(位置・速度どちらもIPhysicsWorld::SetTransformが処理する)。
	void ResetTo(const Vector3& position);

	// ゴール演出中にボールを物理ワールドから外す/戻す。外している間は車・床・壁と当たらず(BallHit・接触履歴・2点目は起きない)、
	// 位置はゴールの中のまま(GetPositionは外した時点の値を返し続ける)、描画はしない。外すときは速度と角速度を0にする。
	// 戻すときは外す前の衝突のグループ・マスクで入れ直す(物理側が保存している)。戻した後は呼び出し側がResetToで位置を決める。
	// 状態が変わったときだけtrueを返す。
	bool SetInWorld(bool inWorld);
	bool IsInWorld() const { return m_inWorld; }
	// リプレイ(⑧ gameplay/GoalReplay)用の描画の上書き。設定されている間だけ Draw() が渡された値(位置・向き・見えるか)で描く(影も)。
	// 見た目だけで、物理の剛体・GetPosition()などの値には一切影響しない。ArenaScene がリプレイの間だけ設定する。
	void SetDrawOverride(const GoalReplay::BallPose& pose) { m_drawOverridePose = pose; m_hasDrawOverride = true; }
	void ClearDrawOverride() { m_hasDrawOverride = false; }
	bool HasDrawOverride() const { return m_hasDrawOverride; }
	// リプレイの記録用: 今の描画に使う値の写し(読むだけ)。
	GoalReplay::BallPose MakeReplayPose() const {
		GoalReplay::BallPose p;
		p.position = m_position;
		p.rotation = m_rotation;
		p.visible = m_inWorld;
		return p;
	}
	// 検証用: ボールの剛体の衝突のグループ・マスク・フラグ・印・休止の状態(外している間のグループ・マスクは保存値)。
	bool GetCollisionInfo(IPhysicsWorld::BodyCollisionInfo* out) const;

	// ヘッドレスRPCの`SET_BALL_VELOCITY`(検証用)。「停止中の車へボールが転がり込む」など、
	// ボール側に初速を与えたいテストケースで使う。
	void DebugSetVelocity(const Vector3& linearVelocity) {
		if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
			m_physicsWorld->SetLinearVelocity(m_body, linearVelocity);
		}
	}

	// ヘッドレスRPCの`SET_HIT_PARAMS`(検証用)。再ビルドなしで追加インパルスの倍率と遅延
	// フレーム数を切り替えて比較するためのフック(負の値を渡した項目は変更しない)。
	// 既定値(m_hitImpulseMultiplier/m_hitImpulseDelayFramesのメンバ初期値)自体は変えない。
	void DebugSetHitParams(float multiplier) {
		if (multiplier >= 0.0f) m_hitImpulseMultiplier = multiplier;
	}

	void Update(float deltaSeconds);
	void Draw();
	// 影のパス(system/ShadowMap)から: 深度だけを描く。描く条件(ゴール演出中は描かない・リプレイの上書き)は Draw と同じ。モデルが無いときの予備の球は影を落とさない。
	void DrawShadowCaster() const;

	Vector3 GetPosition() const { return m_position; }
	// 見た目(BallModel)に渡す物理の回転。Update()が物理ワールドから読むだけで、物理の値は書き換えない。
	Quaternion GetRotation() const { return m_rotation; }
	float GetRadius() const { return m_radius; }
	// 床の目印・丸影(Draw)の検証用(RPC GET_BALL_MARKER。2026-11-29)。読み取りだけ。
	bool IsShadowEnabled() const { return m_shadowEnabled; }
	float GetShadowGroundY() const { return m_shadowGroundY; }

	// NOTE(追加): デバッグ/自動テスト用。Car::GetVelocity()と同じパターンで、物理ワールドから
	// 直接取得した現在の線形速度を返す(ヘッドレスRPC経由の状態取得(GetStateSnapshot)向け)。
	// 見た目の回転の検証用(GET_STATEのball_angvel)。物理ワールドから直接取得した現在の角速度。
	Vector3 GetAngularVelocity() const {
		return (m_physicsWorld && m_body != INVALID_RIGID_BODY)
			? m_physicsWorld->GetAngularVelocity(m_body)
			: Vector3::Zero;
	}

	Vector3 GetVelocity() const {
		return (m_physicsWorld && m_body != INVALID_RIGID_BODY)
			? m_physicsWorld->GetLinearVelocity(m_body)
			: Vector3::Zero;
	}

	// NOTE(更新・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応):
	// 実際のRocket Leagueの車→ボール衝突は、(1)通常の剛体衝突(接触点・法線・質量・
	// 慣性による本来の物理解決——このプロジェクトではBulletPhysicsWorld自身が
	// 面取りした凸ハル(車)とbtSphereShape(ボール)の間で自動的に行っている)に加えて、
	// (2)Psyonix独自の追加インパルス(ボール中心に直接加える、車側には反作用を与えない
	// ——ニュートン第三法則を意図的に破る仕様であることが技術解析で確認されている)の
	// 2系統が合成されている。この関数は(2)側の再現であり、(1)のBullet自身の衝突解決には
	// 一切手を加えず、それに上乗せする形で専用の力積を加える。詳細な力積の組み立て方は
	// Ball.cppの実装コメント(VERIFIED/APPROXIMATIONの出典つき)を参照。
	// BulletPhysicsWorldが実接触を検出した物理サブステップの終了時に、Init()で登録した
	// ハンドラ経由で呼ばれる。carPre/ballPreはそのtick開始時点の状態、contactは
	// Bulletが報告した最も深い接触点(デバッグ表示用で、追加インパルスの計算には使わない)。
	void OnCarBallContact(RigidBodyHandle carBody, RigidBodyHandle ballBody, uint64_t tick,
		const BodyStateSnapshot& carPre, const BodyStateSnapshot& ballPre, const CarBallContactPoint& contact);

	// 接触の履歴の記録先(ArenaSceneが持つ。nullptrなら記録しない)。OnCarBallContactが接触のたびに記録を足すだけで、物理の計算は変えない。
	void SetTouchHistory(BallTouchHistory* history) { m_touchHistory = history; }

	// NOTE(追加・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応): 直近の
	// ApplyCarHit()が計算した値一式(CarHitDebugInfo参照)。ArenaSceneのデバッグパネルが
	// 画面表示に使う。
	const CarHitDebugInfo& GetLastHitDebugInfo() const { return m_lastHitDebugInfo; }

	// NOTE(追加): 接触点・接触法線・相対速度ベクトルを3Dシーン上にも描画する(トグルは
	// ImGuiのDrawTuningUI()から)。GetLastHitDebugInfo().hasContactがfalseの間は何も描画
	// しない。Draw()とは別出しにしている理由は、呼び出し側がボール本体の描画とは独立に
	// オン/オフを切り替えられるようにするため(現状はDraw()末尾から常に呼んでいるので、
	// 実質的な制御はm_showHitDebug自身のトグルで行う)。
	void DrawHitDebug() const;

	// NOTE(追加): 半径・質量をImGuiのスライダーとしてまとめて描画する(Car::DrawTuningUIと
	// 同じ考え方)。どちらも書き換えた際はIPhysicsWorld::SetSphereRadius/SetMassも呼び、
	// Bullet側の実際の形状・質量・慣性テンソルまで連動して更新する(呼ばないと、見た目上の
	// 半径だけが変わって実際の当たり判定はズレたままになる)。
	void DrawTuningUI();

private:
	IPhysicsWorld* m_physicsWorld = nullptr;
	RigidBodyHandle m_body = INVALID_RIGID_BODY;
	bool m_inWorld = true;	// 物理ワールドに入っているか(SetInWorld。ゴール演出中だけ偽)
	GoalReplay::BallPose m_drawOverridePose{};	// リプレイの描画の上書き(SetDrawOverride)。見た目だけ
	bool m_hasDrawOverride = false;
	BallTouchHistory* m_touchHistory = nullptr;

	Vector3 m_position{};
	Quaternion m_rotation = Quaternion::Identity;
	// サッカーボールのモデル(BallModel)で描くか。OFF、またはモデルが読めないときは従来の手続き生成の球(単色)。見た目だけで物理には関係しない。
	bool m_useModel = true;

	// NOTE(修正): 以前は0.5f(仮の適当な値)だった。現在は0.9175。本家の参照値は91.25uu
	// (このプロジェクトの1/100スケールで0.9125)。0.9175に変えた理由の記録なし
	// (2026-10-22のコミット427f2cdで0.9275から変更。以前のコメントの0.9275は古い値)。
	float m_radius = 0.9175f;
	Color m_color = Color(1.0f, 1.0f, 1.0f, 1.0f);

	// NOTE(追加): 以前はInit()内の直値(30.0f)としてのみ存在したが、DrawTuningUI()から
	// IPhysicsWorld::SetMassを呼んでリアルタイムに調整できるようにするため、メンバーとして
	// 持たせることにした(Car::m_massを追加した時と同じ理由)。値の30は、本家の質量の比
	// (車180 : ボール30)に合わせたもの(Car.hのm_massが180)。
	float m_mass = 30.0f;

	// --- ヒット専用チューニング(ApplyCarHit()参照) -----------------------------

	// NOTE(更新・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応): 実際の
	// RLのPsyonix追加インパルスは、速度依存の係数テーブル(APPROXIMATION、出典は
	// Ball.cppのApplyCarHit実装コメント参照)で強さが変わる。この固定倍率はテーブルの
	// 基準値を全体にスケールする係数(RocketSim公開ドキュメントのball_hit_extra_force_scale
	// に相当。1.0がRLの標準挙動とされる基準)。
	// NOTE(更新履歴・実機確認を踏まえた調整の経緯):
	// 1.0(テーブルの近似値そのまま)では無ブースト正面ヒットが弱く感じられ2.0→4.0と
	// 引き上げたが、その後「前に飛ぶ力が強すぎる」という報告を受けて方向計算自体を
	// 見直した結果(m_impulseForwardWeightのNOTE参照)、以前の独自ブレンド式(常に
	// ボールを車の前進方向へ65%寄せる誤った近似)が主因だったと判明。Rocket League
	// 公開解析式(Smish氏)に基づく方向計算へ置き換えたところ、今度は1.0(公開式の
	// 基準値)では無ブースト正面ヒットが11.31と「全体的に飛ばない」という実機報告を
	// 受けたため、2.0へ引き上げる。方向計算自体は既に公開式準拠になっているため、
	// 今回はこの倍率だけを調整し、方向のブレンド比率(m_impulseForwardWeight)には
	// 手を加えない(ユーザー要望14番の「実測→差分→パラメータ調整→再検証」
	// サイクルに対応)。
	float m_hitImpulseMultiplier = 1.0f;

	// NOTE(更新・実機確認「前に飛ぶ力が強すぎる」対応): 以前はhitDirの垂直成分を抑制した
	// 上で、水平成分を車の前進方向へ独自の比率でブレンドしていた(常にボールを車の
	// 前進方向へ寄せてしまう誤った近似)。Rocket League公開解析式(Smish氏、
	// https://www.smish.dev/rocket_league/ball_simulation_3/ )の疑似コードに合わせて
	// 置き換えた:
	//   n = hitDir; n.y *= m_impulseVerticalScale;
	//   n -= carForward * (m_impulseForwardWeight * dot(n, carForward));
	// つまりm_impulseForwardWeightは「ブレンド比率」ではなく「車の前進方向に沿っている
	// 成分をどれだけ除去するか」の係数(0=除去しない、1=前進成分を完全に除去)。
	// 正面から当てた場合(n・f≈1)は除去後もほぼforwardのままなので、正面ヒットの
	// 感触はこの変更で大きくは変わらない——斜め/横から当てた場合に、以前のように
	// 強制的に前進方向へ寄らなくなる。係数0.35はVERIFIED(出典の疑似コードそのまま)。
	float m_impulseVerticalScale = 0.35f;
	float m_impulseForwardWeight = 0.35f;

	// Per-car tick of the last extra impulse (RocketSim ballHitInfo.tickCountWhenExtraImpulseApplied).
	// A new impulse from the same car is allowed only when tick > last + 1 (i.e. 2+ ticks of 1/120 s later).
	std::unordered_map<RigidBodyHandle, uint64_t> m_lastExtraImpulseTick;

	// RocketSim BALL_CAR_EXTRA_IMPULSE_MAXDELTAVEL_UU (4600 uu/s) / 100.
	static constexpr float kExtraImpulseMaxRelSpeed = 46.0f;


	// NOTE(追加・実機調査「Rocket Leagueの車・ボール物理を可能な限り再現」対応、デバッグ
	// 可視化用): 直近のApplyCarHit()が計算した値一式(GetLastHitDebugInfo()参照)。
	// 新しい接触が取れた時だけ更新し、接触が途切れた瞬間にクリアはしない(「直近のヒット」
	// の値をHUD上に残しておくため)。
	CarHitDebugInfo m_lastHitDebugInfo{};
	// DrawHitDebug()で3D可視化を描くかどうか(DrawTuningUI()のチェックボックスで切り替え)。
	bool m_showHitDebug = false;

	// スピン(角速度)の暴走を防ぐ上限[rad/s]。ApplyCarHit()で力積を加えた直後、および
	// Update()での減衰処理の際にこれを超えないようクランプする。
	float m_maxSpinSpeed = 6.0f;

	// NOTE(追加): 実際のロケットリーグのボール最高速度 ~6000uu/s -> このプロジェクトの
	// スケールで60.0f。m_maxSpinSpeedと同じ考え方でUpdate()内で毎フレームクランプする。
	float m_maxSpeed = 60.0f;

	// スピンの時間経過での減衰速度(1秒あたりに残る割合の目安。Update()参照)。0にすると
	// 摩擦(Bullet自身の接触)以外では一切減衰しなくなる。
	float m_angularDamping = 0.3f;

	// --- 影(高さの目安。Draw()参照) ---------------------------------------
	// NOTE(追加): 実際のロケットリーグと同じ「地面へ落ちる、高さに関わらず一定サイズの
	// 丸い影」を表示する(SphereDrawer.hの既存のSphereDrawerDrawShadow()を利用)。
	// リアルなレンダリング済みシャドウ(高さが上がるほど小さく/薄くなる、あるいは
	// ライティングの影響で真っ黒になる)ではなく、常に同じ大きさ・同じ色の単純な丸を
	// ボールの真下(床面Y=0)に置くだけなので、高さの情報自体は伝えない——あくまで
	// 「今どのXZ位置の真上にいるか(=着地点の目安)」を示すためのもの。
	// NOTE(追加): 丸影(外側+内側の二重丸)を描くかどうか。既定はtrue(従来どおり描く)。ImGuiの「影」→
	// ShadowEnabledで消せる(保存対象)。ボール自体の陰影(m_shadingStrength)とは別物。
	bool m_shadowEnabled = true;

	// NOTE(追加・「ボールの影(陰影)をなくしたい」対応): ボール自体の陰影の強さ。0=陰影なし(どの向きから見ても
	// 一様な色)、1=従来のライティング(光に面した側が明るく、背を向けた側が暗い)。既定は0.5(サッカーボールのモデルの陰影を出す値)。
	// SphereDrawerDrawShaded()参照。ImGuiのShadingStrengthで調整できる(保存対象)。
	float m_shadingStrength = 0.5f;
	float m_shadowRadiusScale = 1.0f;
	Color m_shadowColor = Color(1.0f, 1.0f, 1.0f, 1.0f);

	// 床面のY座標。Arena::Init()のコメントの通り、床の上面は常にワールドY=0にある
	// 前提を踏襲している(Arenaへの参照を持たせるほどの理由が無いため、値として
	// 直接持たせている)。
	float m_shadowGroundY = 0.0f;

	// NOTE(追加・実機確認「影を二重丸にして高さを判断できるように」対応): 外側の丸(上記
	// m_shadowColorの、今まで通りの一定サイズの影)に加えて、内側にもう一つ小さい丸を
	// 重ねて描く。内側の丸の半径を「ボールが地面からどれだけ離れているか」に応じて
	// 0(地面に接地=中心の点に潰れる)〜外側と同じ半径(m_shadowHeightReference以上の
	// 高さ=外側いっぱいに広がる)へ連続的に変化させることで、内側の丸が中心に近いほど
	// 地面に近い・外側に広がるほど高い、という高さの目安になる(Draw()参照)。
	Color m_shadowInnerColor = Color(0.35f, 0.35f, 0.35f, 1.0f);
	// 内側の丸が外側いっぱい(=影と同じ半径)まで広がる高さ(床からの高さ、m)。
	// これ以上高いところでは内側の丸は外側と同じ大きさで頭打ちになる。
	float m_shadowHeightReference = 8.0f;
};
