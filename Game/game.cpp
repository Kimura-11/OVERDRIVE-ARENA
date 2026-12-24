#include	"system/renderer.h"
#include    "system/DebugUI.h"
#include    "system/CDirectInput.h"
#include    "system/InputManager.h"
#include    "system/CJoystickInput.h"
#include	"system/scenemanager.h"
#include	"system/BoxDrawer.h"
#include	"system/SphereDrawer.h"
#include	"system/CylinderDrawer.h"
#include	"system/ConeDrawer.h"
#include	"fpscontrol.h"
#include	"AppConfig.h"
#include	"system/DebugRpcServer.h"
#include	"DebugCommandDispatcher.h"
#include	<thread>
#include	<chrono>
#include	"system/Logger.h"
#include	"system/RenderSettings.h"
#include	"sound/SoundSystem.h"
#include	"system/InputDevice.h"

void gameinit() 
{
	// NOTE(added): structured debug logger (English comment: this file is
	// Shift-JIS, new comments must stay ASCII-only per project rule). Must be
	// initialized before anything else that might log during startup.
	Logger::Init();

	// レンダラの初期化    
	Renderer::Init();

	// DirectInputの初期化
	CDirectInput::GetInstance().Init(Application::GetHInstance(), 
		Application::GetWindow(),
		Application::GetWidth(),
		Application::GetHeight());

	// 汎用ジョイスティック(DualShock4/DualSense等、DirectInput経由)の初期化。
	// デバイスが見つからずに失敗しても、上のキーボード/マウスの初期化に影響しないよう
	// CDirectInputとは分離している。
	CJoystickInput::GetInstance().Init(Application::GetHInstance(), Application::GetWindow());

	// デバッグUIの初期化
	DebugUI::Init(Renderer::GetDevice(), Renderer::GetDeviceContext());

	// Car / Ball / Arenaの仮描画に使うプリミティブ描画(Box/Sphere)の初期化
	BoxDrawerInit();
	SphereDrawerInit();
	CylinderDrawerInit();
	ConeDrawerInit(true);

	// シーンマネージャの初期化
	SceneManager::Init();
	// Load the anti-aliasing settings (settings/Render.ini) and request the scene target.
	RenderSettings::LoadSaved();
	// Sound: load settings/Sound.ini, then create the audio backend (falls back to a silent null backend on failure; not created in headless).
	Sound::Init();

	//　シーン選択
	SceneManager::SetCurrentScene("TitleScene");


	// NOTE(added): headless mode debug RPC bridge (English comment: this file
	// is Shift-JIS, and per project rule, new comments added to Shift-JIS
	// files must be written in English to avoid encoding corruption).
	if (GetAppConfig().headless || GetAppConfig().rpc) {
		DebugRpcServer::Start(GetAppConfig().rpcPort);
		LOG_INFO("App", "%s RPC server started on port %u", GetAppConfig().headless ? "Headless" : "Windowed (--rpc)", static_cast<unsigned>(GetAppConfig().rpcPort));
	}
	if (GetAppConfig().rpcIgnored) {
		LOG_WARN("App", "--rpc was ignored because --headless was also specified");
	}
}

void gameupdate(uint64_t deltatime)
{
	// NOTE(added): headless mode must not read real devices (mouse/keyboard/gamepads): they leaked into the
	// camera and made headless runs non-deterministic. RPC-injected input does not go through CInputManager.
	if (!GetAppConfig().headless) CInputManager::GetInstance().Update();	// 入力状態(キーボード/マウス)を更新
	if (!GetAppConfig().headless) InputDevice::Update(CInputManager::GetInstance());	// last-used input device (keyboard or controller) for the key display; once per frame, right after the input update

	// シーンマネージャの更新
	SceneManager::Update(deltatime);

}

void gamedraw(uint64_t deltatime) 
{
	// レンダリング前処理
	Renderer::Begin();

	// シーンマネージャの描画
	SceneManager::Draw(deltatime);

	// Resolve the scene target (if any) into the back buffer before the HUD is drawn.
	Renderer::EndScene();

	// デバッグUIの描画
	DebugUI::Render();

	// レンダリング後処理
	Renderer::End();
}

void gamedispose() 
{
	// デバッグUIの終了処理
	DebugUI::DisposeUI();

	// シーンマネージャの終了処理
	SceneManager::Dispose();

	// Sound: shut down the audio backend before the renderer is disposed (no-op if never created).
	Sound::Shutdown();

	// レンダラの終了処理
	Renderer::Dispose();


	// NOTE(added): stop the headless debug RPC bridge if it was started.
	// Safe to call even when it was never started (no-op in that case).
	DebugRpcServer::Stop();

	// NOTE(added): flush and close the structured debug logger last, after
	// everything else has been disposed.
	Logger::Shutdown();
}

void gameloop()
{
	// NOTE(追加):
	// 旧来のCalcDelta()ベースの計測(ほとんどの場合、実際のフレームの長さではなく
	// Tick()が返ってからのわずかな隙間しか測れていなかった -- 詳しい説明はfpscontrol.hを参照)
	// の代わりに、前フレームの実際の経過時間(前回のgameloop()呼び出しの最後にTick()が
	// 計測した値)を使う。これにより、gameupdate/gamedraw(ひいてはBulletのStep()や
	// Car::ApplyThrottleの各インパルス)がほぼ毎フレーム、ほぼゼロのdeltaSecondsで
	// 実行されてしまっており、入力を押し続けていてもほとんど速度が上がらない/
	// カクつくという症状として現れていた。
	static FPS fpsrate(65);
	uint64_t delta_time = fpsrate.GetDeltaTime();

	// --rpc mode (windowed run + RPC): handle at most ONE pending RPC command per frame, right before
	// gameupdate(), so injected input / teleports apply in this frame's update and GET_STATE returns the
	// state that was drawn last frame. The socket I/O runs on its own thread; this call never blocks.
	// Use a ';'-separated batch line to apply several commands atomically in one frame.
	if (GetAppConfig().rpc) {
		RpcServiceFrame();
	}

	// 更新処理、描画処理を呼び出す
	gameupdate(delta_time);
	gamedraw(delta_time);

	// Sound: advance the sound system once per frame after drawing (real-time dt in seconds; no-op in headless).
	MenuBgmDirector::Update(static_cast<float>(delta_time) * 1.0e-6f);
	Sound::Update(static_cast<float>(delta_time) * 1.0e-6f);

	// 規定時間までWAIT
	fpsrate.Tick();

}

void gameheadlessloop()
{
	// NOTE(added): headless mode does not use FPS/fpscontrol.h (see game.h's
	// comment on gameheadlessloop). The simulation only advances when a STEP
	// command asks it to (DebugCommandDispatcher.cpp), keeping automated
	// tests fully deterministic and independent of wall-clock timing.
	constexpr uint64_t kFixedDeltaMicroseconds = 1000000 / 65;
	const bool didWork = DebugRpcServer::DrainAndDispatch([](const std::string& line) {
		return DispatchDebugCommand(line, kFixedDeltaMicroseconds);
	});
	if (!didWork) {
		std::this_thread::sleep_for(std::chrono::milliseconds(1));
	}
}