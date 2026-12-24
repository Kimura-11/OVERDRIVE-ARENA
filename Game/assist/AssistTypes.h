#pragma once
//==============================================================================
// AssistTypes.h
//
//   アシスト基盤の共通の型。アシスト(IAssist)が受け取る状況情報(Context)と、速度を足すときの窓口(Actuator)。
//   Car・Ball・BotAIはアシストを知らない(ArenaSceneが状況情報を作って渡す。effects/・sound/と同じ形)。
//==============================================================================
#include "../gameplay/Car.h"
#include <cmath>

namespace Assist {

	// 車がいる面の種類。接地している(車輪が1本でも触れている)ときだけ面の法線で決める。
	enum class SurfaceKind : int { Air = 0, Floor = 1, Wall = 2, Ceiling = 3 };
	const char* SurfaceName(SurfaceKind kind);

	// 効かせる車。既定は Player(ボットには効かせない)。
	enum class Target : int { Player = 0, Bot = 1, Both = 2 };
	constexpr int kSlotPlayer = 0;	// GameEventsのスロット番号と同じ(0=プレイヤー、1=ボット)
	constexpr int kSlotBot = 1;
	constexpr int kSlotCount = 2;
	constexpr int kMaxAssists = 16;
	bool TargetIncludes(int targetIndex, int slot);

	// 1フレームに1回だけ作り、全アシストで共有する読み取り専用の状況情報。
	// 車の接地まわり(surface/wheelsTouching/canDrive など)は前フレームの Car::Update が残した値で、位置・向き・速度は今の物理の値。
	struct Context {
		int slot = kSlotPlayer;
		float dt = 0.0f;					// このフレームの時間[s](物理のStepに使ったdtと同じ。0〜1/60にクランプ済み)
		// ArenaScene::update の呼び出しごとに1ずつ増える通し番号(アシストが呼ばれなかったフレームも数える)。
		// アシストが「前のフレームも呼ばれたか」を知り、呼ばれなかった間に古くなった内部の状態(なまらせ・押し続けた時間)を捨てるために使う。
		unsigned long long frameIndex = 0;

		// 車
		Vector3 carPos;						// 当たり判定の中心[m]
		Vector3 carVel;						// 速度[m/s](3D)
		Vector3 carAngVel;					// 角速度[rad/s]
		Vector3 carForward, carRight, carUp;	// 車体の軸(正規化)
		float speed = 0.0f;					// 速さ(3D)[m/s]
		float forwardSpeed = 0.0f;			// 車体の前方向への速度(符号付き。前進が正)[m/s]
		SurfaceKind surface = SurfaceKind::Air;
		Vector3 surfaceNormal = Vector3(0.0f, 1.0f, 0.0f);
		int wheelsTouching = 0;				// 路面に触れている車輪の数(0〜4)
		bool canDrive = false;				// 走行可能(Car::CanDrive)
		bool flipping = false;
		bool doubleJumpAvailable = false;
		float boostAmount = 0.0f;			// 0〜100
		float powerslideAmount = 0.0f;		// 0〜1
		bool powersliding = false;			// パワースライドのボタンを押している(Car::GetDebugInfo の powersliding)
		float steerDirection = 1.0f;		// 前フレームのステア指令に掛けた向き係数(前進+1、後退-1。パワースライド量で+1へ混ぜる。Car::GetSteerDirection)

		// ボール(ボールが無いときは ballValid=false)
		bool ballValid = false;
		float ballRadius = 0.9175f;			// ボールの半径[m](Ball::GetRadius)
		Vector3 ballPos, ballVel;
		Vector3 ballRelLocal;				// 車から見たボールの相対位置(x=右、y=上、z=前)[m]
		float ballDistance = 0.0f;			// 車の中心からボールの中心まで[m]
		float ballHorizontalDistance = 0.0f;	// 同・水平(xz)[m]
		float ballBearing = 0.0f;			// 車の前方向から見たボールの水平の向き[rad](+が右、-が左。真後ろは±π)
		float ballClosingSpeed = 0.0f;		// 車とボールが近づく速さ[m/s](+が近づく)

		// 入力
		bool controlsLocked = false;		// キックオフ・ゴール演出中(入力が車に反映されない)。このときアシストは呼ばれない
		CarInput input;						// アシストが動く前の入力(Update に渡す値)
	};

	// Debugビルドの3D表示(IAssist::DrawDebugOverlay)の全体のオン・オフ。AssistSystem が持ち、ImGuiの Assist ウインドウで切り替える。
	// 保存しない(Assist.ini には入らない)。起動のたびに既定=全体オフ(2026-11-13)。全体をオンにすると、線・数字・各要素はすぐに全部見える(それらの既定はオン)。Releaseでは使われない。
	struct DebugOverlayOptions {
		bool enabled = false;		// 3D表示の全体(既定オフ。ImGuiの Assist ウインドウか RPC SET_ASSIST overlay=1 でオンにする)
		bool lines = true;			// 線・床の図形
		bool numbers = true;		// 世界座標の文字(数値・理由)
		bool foreground = false;	// ImGuiの窓より手前に描く(既定は窓の後ろ)
		bool botToo = false;		// ボット車の分も描く(既定はプレイヤーだけ)
	};

	// 速度を足すときの窓口。アシストは車の速度を直接書き換えず、「加速度」を渡す。
	// 足される量は 加速度 × dt なので、フレームレートが変わっても同じ加速度なら効き方は変わらない。
	// 足した結果は ArenaScene が Car::Update の後に適用する(次のフレームの Car::Update 冒頭の ClampTotalSpeed で、23m/sを超えない)。
	class Actuator {
	public:
		explicit Actuator(float dt) : m_dt(dt) {}
		// 線形の加速度[m/s^2](ワールド座標)を足す。速度に 加速度×dt が加わる。
		void AddAcceleration(const Vector3& accel) { if (IsFinite(accel)) m_deltaV += accel * m_dt; }
		// 角加速度[rad/s^2](ワールド座標)を足す。角速度に 角加速度×dt が加わる。
		void AddAngularAcceleration(const Vector3& alpha) { if (IsFinite(alpha)) m_deltaW += alpha * m_dt; }
		float Dt() const { return m_dt; }
		const Vector3& DeltaV() const { return m_deltaV; }
		const Vector3& DeltaW() const { return m_deltaW; }
	private:
		static bool IsFinite(const Vector3& v) { return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z); }
		float m_dt = 0.0f;
		Vector3 m_deltaV = Vector3::Zero;
		Vector3 m_deltaW = Vector3::Zero;
	};

	// 入力が完全に同じか(全項目の厳密な比較)。
	bool InputsEqual(const CarInput& a, const CarInput& b);

} // namespace Assist
