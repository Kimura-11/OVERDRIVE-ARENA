#include "DebugCommandDispatcher.h"
#include "game.h"
#include "system/scenemanager.h"
#include "scene/ArenaScene.h"
#include "gameplay/GameMode.h"
#include "gameplay/MatchState.h"
#include "gameplay/KickoffLayout.h"
#include "gameplay/Arena.h"
#include "gameplay/GameEvents.h"
#include "system/InputDevice.h"
#include "gameplay/BoostPads.h"
#include "gameplay/BallMarker.h"
#include "gameplay/BallGoalLine.h"
#include "gameplay/Ball.h"
#include "effects/EffectSystem.h"
#include "effects/BoostFxSim.h"
#include "effects/GoalExplosionSim.h"
#include "effects/WindFxSim.h"
#include "effects/defs/SupersonicWindEffect.h"
#include "effects/defs/SupersonicWindParams.h"
#include "effects/defs/goalexplosion/GoalExplosionEffect.h"
#include "effects/defs/GoalTextEffect.h"
#include "gameplay/GoalExplosionStyle.h"
#include "hud/elements/BoostMeterHud.h"
#include "hud/ScoreboardText.h"
#include "hud/SpectateHudText.h"
#include "hud/KickoffCountdownText.h"
#include "hud/OvertimeBannerText.h"
#include "hud/ReplayHudText.h"
#include "hud/HudVisibility.h"
#include "hud/NameTagText.h"
#include "hud/BallOutlineText.h"
#include "hud/elements/BallOutlineHud.h"
#include "system/BallOcclusion.h"
#include "hud/HudNames.h"
#include "ui/UiTheme.h"
#include "system/renderer.h"
#include "Application.h"
#include "AppConfig.h"
#include <dxgi1_4.h>
#include "system/DebugRpcServer.h"
#include "system/Hud2D.h"
#include "system/SceneTarget.h"
#include "system/RenderSettings.h"
#include "sound/SoundSystem.h"
#include "sound/SoundSettings.h"
#include "scene/MenuBgmDirector.h"
#include "assist/AssistSystem.h"
#include "physics/BulletPhysicsWorld.h"
#include "hud/HudSystem.h"
#include "scene/TitleScene.h"
#include "gameplay/TitleBackdropMatch.h"
#include "scene/TitleIntro.h"
#include "ui/UiParts.h"
#include "scene/VsBotSetupScene.h"
#include "scene/GoalExplosionSelectScene.h"
#include "gameplay/GoalExplosionPreview.h"
#include "gameplay/GoalExplosionPrefs.h"
#include "gameplay/MenuStage.h"
#include "gameplay/ArenaDeco.h"
#include "gameplay/ArenaDecoParams.h"
#include "gameplay/Crowd.h"
#include "gameplay/CrowdParams.h"
#include "gameplay/CrowdMood.h"
#include "gameplay/ArenaBackdrop.h"
#include "scene/SelectScene.h"
#include "scene/ResultScene.h"
#include "scene/LoadingScene.h"
#include "scene/LoadingScreen.h"
#include "menu/IMenuScene.h"
#include "menu/MenuSelfTest.h"
#include "menu/MenuInput.h"
#include "menu/MenuInputFilter.h"
#include "menu/MenuSystem.h"
#include "menu/SettingsStore.h"
#include "system/InputBindingStore.h"
#include "post/PostProcess.h"
#include "post/BloomPass.h"
#include "system/GlowTarget.h"
#include "system/GpuProfiler.h"
#include "system/ShaderCache.h"
#include "system/ShadowMap.h"
#include "system/TuningStore.h"
#include <map>
#include "system/Logger.h"
#include <sstream>
#include <vector>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {
	// NOTE(追加): ヘッドレスは描画(Present)を一度も呼ばないため、D3D11が解放済みのGPUバッファの破棄を
	// 溜め込み続け、シーン再読み込みやアリーナ再生成のたびにプロセスのメモリが増えて見えた(実測: 1回あたり
	// 約2.8MB。通常の描画ありの実行ではPresentが毎フレームFlushするため増えない)。STEP/シーン読み込み
	// の後に明示的にFlushして、描画ありの実行と同じ破棄タイミングにする。
	void FlushHeadlessGpu()
	{
		if (Renderer::GetDeviceContext()) {
			Renderer::GetDeviceContext()->Flush();
		}
	}

	// コマンド行を空白区切りのトークンへ分割する(例: "SET_CAR_INPUT throttle=1.0 boost=1"
	// -> ["SET_CAR_INPUT", "throttle=1.0", "boost=1"])。
	std::vector<std::string> SplitTokens(const std::string& line)
	{
		std::vector<std::string> tokens;
		std::istringstream iss(line);
		std::string token;
		while (iss >> token) {
			tokens.push_back(token);
		}
		return tokens;
	}

	// アリーナに入る前のロード画面の段階(scene/LoadingScreen): 今のシーンが LoadingScene なら scene、ArenaScene なら入場直後の待ちの段階、ほかは none。
	LoadingScreen::Phase CurrentLoadPhase()
	{
		IScene* cur = SceneManager::GetCurrentScene();
		if (dynamic_cast<LoadingScene*>(cur)) return LoadingScreen::Phase::Scene;
		if (ArenaScene* arena = dynamic_cast<ArenaScene*>(cur)) return arena->GetLoadPhase();
		return LoadingScreen::Phase::None;
	}

	// tokens[1]以降から"key=value"形式のトークンを探し、見つかればvalueを返す
	// (見つからなければdefaultValue)。
	std::string FindKV(const std::vector<std::string>& tokens, const std::string& key, const std::string& defaultValue)
	{
		const std::string prefix = key + "=";
		for (size_t i = 1; i < tokens.size(); ++i) {
			if (tokens[i].rfind(prefix, 0) == 0) {
				return tokens[i].substr(prefix.size());
			}
		}
		return defaultValue;
	}

	float FindKVFloat(const std::vector<std::string>& tokens, const std::string& key, float defaultValue = 0.0f)
	{
		const std::string v = FindKV(tokens, key, "");
		return v.empty() ? defaultValue : std::strtof(v.c_str(), nullptr);
	}

	bool FindKVBool(const std::vector<std::string>& tokens, const std::string& key, bool defaultValue = false)
	{
		const std::string v = FindKV(tokens, key, "");
		if (v.empty()) return defaultValue;
		return v == "1" || v == "true";
	}

	// 床の目印(gameplay/BallMarker)の設定と描画の統計(SET_BALL_MARKER / BALL_MARKER_CALC / GET_BALL_MARKER 共通)。
	std::string BallMarkerParamsText()
	{
		const BallMarkerParams& p = BallMarkerParams::Get();
		const BallMarker::DebugOverrides& d = BallMarker::Debug();
		const BallMarker::Stats s = BallMarker::GetStats();
		char buf[640];
		std::snprintf(buf, sizeof(buf),
			"style=%d outer_scale=%.4f outer_width=%.4f inner_width=%.4f inner_start=%.4f inner_min=%.4f range=%.4f power=%.4f "
			"disk_ratio=%.4f disk_opacity=%.4f glow_width=%.4f glow_opacity=%.4f min_px=%.3f dashed=%d dash_count=%d "
			"color_override=%d only=%d fault=%s gpu_created=%d released=%d shader_failed=%d draws=%d lift=%.3f",
			p.style, p.outerRadiusScale, p.outerWidth, p.innerWidth, p.innerStartRatio, p.innerMinRadius, p.heightRange, p.curvePower,
			p.diskRadiusRatio, p.diskOpacity, p.glowWidth, p.glowOpacity, p.minPixelWidth, p.dashed ? 1 : 0, p.dashCount,
			d.colorOverride ? 1 : 0, d.only, BallMarker::FaultName(d.fault), s.gpuCreated, s.released, s.shaderFailed ? 1 : 0, s.draws, BallMarker::kLift);
		return buf;
	}

	// ボールのゴールラインの面で切った灰色の表示(gameplay/BallGoalLine。2026-12-07)の設定・統計・面・判定の結果(GET/SET_BALL_GOALLINE・BALL_GOALLINE_CALC 共通)。
	std::string BallGoalLineText(const BallGoalLine::Plane& plane, const BallGoalLine::Gate& g)
	{
		const BallGoalLineParams& p = BallGoalLineParams::Get();
		const BallGoalLine::DebugOverrides& d = BallGoalLine::Debug();
		const BallGoalLine::Stats& s = BallGoalLine::MutableStats();
		char buf[768];
		std::snprintf(buf, sizeof(buf),
			"enabled=%d grey_amount=%.4f grey_level=%.4f grey_contrast=%.4f line_width=%.4f line_opacity=%.4f line_min_px=%.3f "
			"line_color=%.3f,%.3f,%.3f grey_color_override=%d line_color_override=%d fault=%s "
			"plane_valid=%d line_z=%.4f half_width=%.4f top_y=%.4f "
			"active=%d side=%+.0f plane_z=%.4f fraction=%.5f line_half=%.4f "
			"evaluations=%d active_frames=%d split_draws=%d fallback_draws=%d gpu_created=%d shader_failed=%d last_active=%d last_fraction=%.5f last_side=%+.0f last_plane_z=%.4f",
			p.enabled ? 1 : 0, p.greyAmount, p.greyLevel, p.greyContrast, p.lineWidth, p.lineOpacity, p.lineMinPixels,
			p.lineColor[0], p.lineColor[1], p.lineColor[2], d.greyColorOverride ? 1 : 0, d.lineColorOverride ? 1 : 0, BallGoalLine::FaultName(d.fault),
			plane.valid ? 1 : 0, plane.lineZ, plane.halfWidth, plane.topY,
			g.active ? 1 : 0, g.side, g.planeZ, g.fraction, g.lineHalfWidth,
			s.evaluations, s.activeFrames, s.splitDraws, s.fallbackDraws, s.gpuCreated, s.shaderFailed ? 1 : 0, s.lastActive ? 1 : 0, s.lastFraction, s.lastSide, s.lastPlaneZ);
		return buf;
	}

	std::string BallMarkerShapeText(const BallMarkerShape& s)
	{
		char buf[192];
		std::snprintf(buf, sizeof(buf), "height=%.5f t=%.5f outer_r=%.5f inner_r=%.5f disk_r=%.5f",
			s.height, s.t, s.outerRadius, s.innerRadius, s.diskRadius);
		return buf;
	}

	// SET_MENU / SET_PAUSE 共通(2026-12-16): stick=x,y [stick_dt=<秒>] で本物の左スティックの代わりの値を入れる(off で外す。外すまで毎フレーム保つ)。
	// 戻り値: 1=stick= があった、0=無い、-1=値が読めない(err)。stick= だけのときは MenuInput を注入しない(そのフレームも本物の入力の集め方を通る)。
	int ParseMenuStickToken(const std::vector<std::string>& tokens, std::string& err)
	{
		const std::string text = FindKV(tokens, "stick", "");
		if (text.empty()) {
			return 0;
		}
		if (text == "off") {
			Menu::SetInjectedStick(false, 0.0f, 0.0f, 0.0f);
			return 1;
		}
		float x = 0.0f, y = 0.0f;
		char* end = nullptr;
		x = std::strtof(text.c_str(), &end);
		const bool okX = (end != text.c_str() && *end == ',');
		const char* rest = okX ? end + 1 : end;
		y = std::strtof(rest, &end);
		if (!okX || end == rest || *end != '\0') {
			err = "ERR bad_stick stick=" + text;
			return -1;
		}
		Menu::SetInjectedStick(true, x, y, FindKVFloat(tokens, "stick_dt", 0.0f));
		return 1;
	}
	// SET_MENU / SET_PAUSE 共通: メニューの入力の指定(tokens)を MenuInput へ直す。
	//   menu=up|down|left|right|confirm|cancel|close|any|tab_prev|tab_next|reset(reset=XキーのこのタブをResetする操作)
	//   hover=N [choice=K] [click=1] [bar=F] [arrow=-1|1] : マウスが項目Nの上に動いた/クリックした。bar=F はバーの帯の上(左端0〜右端1)、arrow は ‹ ›
	//   drag=F : カーソルの行のバーの上(の x が F)にポインターがある。mousedown=1 : 左ボタンを押している
	//   hold=left|right|up|down dt=<秒> : ←→↑↓を押し続けている(リピート用。押した瞬間は menu=left|right|up|down も付ける)
	//   click_guide=A|B|X|LB|RB / rclick=1 / xbutton=1
	// 戻り値: 1=入力の指定あり、0=指定なし、-1=menu= の名前が不正(err に入れる)。
	// rstick=x,y|off : the right stick for the Select camera orbit (stage 3 = D; kept every frame until off). Returns 1 when given, 0 when absent, -1 on error.
	int ParseMenuRightStickToken(const std::vector<std::string>& tokens, std::string& err)
	{
		const std::string text = FindKV(tokens, "rstick", "");
		if (text.empty()) {
			return 0;
		}
		if (text == "off") {
			Menu::SetInjectedRightStick(false, 0.0f, 0.0f);
			return 1;
		}
		float x = 0.0f, y = 0.0f;
		if (sscanf_s(text.c_str(), "%f,%f", &x, &y) != 2) {
			err = "ERR bad_rstick rstick=" + text;
			return -1;
		}
		Menu::SetInjectedRightStick(true, x, y);
		return 1;
	}
	int ParseMenuInputTokens(const std::vector<std::string>& tokens, Menu::MenuInput& in, std::string& err)
	{
		int any = 0;
		// key=<DIKの数値(10進か0x16進)> pad=<LT|RT|LB|RB|A|B|X|Y|UP|DOWN|LEFT|RIGHT|BACK|START|L3|R3 か数値> esc=1 : 割り当て待ちの候補・取り消し(段階5b)
		{
			const std::string keyText = FindKV(tokens, "key", "");
			if (!keyText.empty()) { in.bindKey = static_cast<int>(std::strtol(keyText.c_str(), nullptr, 0)); any = 1; }
			const std::string padText = FindKV(tokens, "pad", "");
			if (!padText.empty()) {
				struct PadName { const char* name; int code; };
				static const PadName kPads[] = {
					{ "LT", kXboxBindLeftTrigger }, { "RT", kXboxBindRightTrigger }, { "LB", XINPUT_GAMEPAD_LEFT_SHOULDER }, { "RB", XINPUT_GAMEPAD_RIGHT_SHOULDER },
					{ "A", XINPUT_GAMEPAD_A }, { "B", XINPUT_GAMEPAD_B }, { "X", XINPUT_GAMEPAD_X }, { "Y", XINPUT_GAMEPAD_Y },
					{ "UP", XINPUT_GAMEPAD_DPAD_UP }, { "DOWN", XINPUT_GAMEPAD_DPAD_DOWN }, { "LEFT", XINPUT_GAMEPAD_DPAD_LEFT }, { "RIGHT", XINPUT_GAMEPAD_DPAD_RIGHT },
					{ "BACK", XINPUT_GAMEPAD_BACK }, { "START", XINPUT_GAMEPAD_START }, { "L3", XINPUT_GAMEPAD_LEFT_THUMB }, { "R3", XINPUT_GAMEPAD_RIGHT_THUMB },
				};
				int code = 0;
				for (const PadName& p : kPads) { if (padText == p.name) { code = p.code; break; } }
				if (code == 0) code = static_cast<int>(std::strtol(padText.c_str(), nullptr, 0));
				in.bindPad = code;
				any = 1;
			}
			if (FindKVFloat(tokens, "esc", 0.0f) != 0.0f) { in.bindEscape = true; any = 1; }
			// click_tab=N : 設定の枠のタブ N をクリックした。hover_tab=N : タブ N にマウスが乗っている(表示だけ。撮影用)
			const std::string clickTabText = FindKV(tokens, "click_tab", "");
			if (!clickTabText.empty()) { in.clickTab = static_cast<int>(std::strtol(clickTabText.c_str(), nullptr, 10)); any = 1; }
			const std::string hoverTabText = FindKV(tokens, "hover_tab", "");
			if (!hoverTabText.empty()) { in.hoverTab = static_cast<int>(std::strtol(hoverTabText.c_str(), nullptr, 10)); any = 1; }
		}
		// pointer=x,y [click=1] [mousedown=1] [moved=0] : the mouse at virtual (x, y), hit-tested like the real mouse (stage 3 = D; the empty-area drag)
		{
			const std::string ptText = FindKV(tokens, "pointer", "");
			if (!ptText.empty()) {
				float px = -1.0f, py = -1.0f;
				if (sscanf_s(ptText.c_str(), "%f,%f", &px, &py) != 2) { err = "ERR bad_pointer pointer=" + ptText; return -1; }
				in.pointer = Vector2(px, py);
				in.pointerMoved = FindKVFloat(tokens, "moved", 1.0f) != 0.0f;	// moved=0: the mouse did not move this frame (a real release usually does not move it)
				in.pointerHitTest = true;
				in.click = FindKVFloat(tokens, "click", 0.0f) != 0.0f;
				any = 1;
			}
		}
		const int hover = static_cast<int>(FindKVFloat(tokens, "hover", -1.0f));
		if (hover >= 0) {
			in.hoverIndex = hover;
			in.pointerMoved = true;
			in.hoverChoice = static_cast<int>(FindKVFloat(tokens, "choice", -1.0f));	// choice=K: 項目 hover の Choice の選択肢 K の上にある
			in.click = FindKVFloat(tokens, "click", 0.0f) != 0.0f;
			in.hoverBarFrac = FindKVFloat(tokens, "bar", -1.0f);
			in.hoverArrow = static_cast<int>(FindKVFloat(tokens, "arrow", 0.0f));
			any = 1;
		}
		const std::string dragText = FindKV(tokens, "drag", "");
		if (!dragText.empty()) {
			in.cursorBarFrac = std::strtof(dragText.c_str(), nullptr);
			any = 1;
		}
		if (FindKVFloat(tokens, "mousedown", 0.0f) != 0.0f) {
			in.mouseDown = true;
			any = 1;
		}
		const std::string holdText = FindKV(tokens, "hold", "");
		if (holdText == "left") { in.leftHeld = true; any = 1; }
		else if (holdText == "right") { in.rightHeld = true; any = 1; }
		else if (holdText == "up") { in.upHeld = true; any = 1; }		// 上下の押し続けの繰り返し(2026-12-16。矢印キー・十字キーの代わり)
		else if (holdText == "down") { in.downHeld = true; any = 1; }
		in.dt = std::min(FindKVFloat(tokens, "dt", 0.0f), 0.1f * 1000.0f);	// テストが決めた秒数をそのまま使う(実機の収集のような0.1秒の上限は掛けない)
		const std::string guideKey = FindKV(tokens, "click_guide", "");
		if (!guideKey.empty()) { in.guideClickKey = guideKey; any = 1; }
		if (FindKVFloat(tokens, "rclick", 0.0f) != 0.0f) { in.rightClick = true; any = 1; }
		if (FindKVFloat(tokens, "xbutton", 0.0f) != 0.0f) { in.sideClick = true; any = 1; }
		const std::string menuText = FindKV(tokens, "menu", "");
		if (!menuText.empty()) {
			any = 1;
			if (menuText == "up") in.up = true;
			else if (menuText == "down") in.down = true;
			else if (menuText == "left") in.left = true;
			else if (menuText == "right") in.right = true;
			else if (menuText == "confirm") in.confirm = true;
			else if (menuText == "cancel") in.cancel = true;
			else if (menuText == "close") in.close = true;
			else if (menuText == "any") in.any = true;
			else if (menuText == "tab_prev") in.tabPrev = true;
			else if (menuText == "tab_next") in.tabNext = true;
			else if (menuText == "reset") in.reset = true;
			else {
				err = "ERR bad_menu_command menu=" + menuText;
				return -1;
			}
		}
		return any;
	}

	// 全コマンドの一覧と、--rpcモード(通常起動 + RPC)で許可するかどうか。
	// headlessは全コマンド許可。--rpcでは、状態取得・入力注入・状態の設定(テレポート等)だけを許可する。
	// 許可しないコマンドの理由:
	//   STEP                 通常ループがすでにgameupdate()を毎フレーム呼んでおり、二重に物理が進むため。
	//   SET_*_PARAMS         人がImGuiで調整中の値と競合するため(保存もされない一時的な上書きになる)。
	//   SAVE/LOAD_SETTINGS   設定ファイルの上書き・人がImGuiで調整中の値の上書きになるため。
	//   LOAD_ARENA_SCENE     シーンの作り直し(ヒッチ・注入入力の消失)になるため。入口は--arena=で足りる。
	// 新しいコマンドを足すときは、ここに必ず登録する(未登録だとunknown_commandになる)。
	struct CommandPolicy {
		const char* name;
		bool rpcAllowed;
	};
	constexpr CommandPolicy kCommandPolicies[] = {
		{ "PING", true },
		{ "GET_STATE", true },
		{ "GET_ARENA_PARAMS", true },
		{ "GET_GOAL_FRAME", true },
		{ "SET_GOAL_FRAME", true },
		{ "GET_GOAL_POST", true },
		{ "SET_GOAL_POST", true },
		{ "GOAL_POST_SELFTEST", true },
		{ "SET_CAR_INPUT", true },
		{ "CLEAR_CAR_INPUT", true },
		{ "RESET_MATCH", true },
		{ "SET_TRANSFORM", true },
		{ "SET_VELOCITY", true },
		{ "SET_BALL_VELOCITY", true },
		{ "SET_CAMERA_MODE", true },
		{ "GET_CAMERA_SWITCH", true },
		{ "SET_CAMERA_LOOK", true },
		{ "GET_CAMERA_LOOK", true },
		{ "FX_EMIT", true },
		{ "EVT_READER", true },
		{ "FX_SIM", true },
		{ "GOALEXP_SIM", true },
		{ "GOAL_TEXT_CALC", true },
		{ "WIND_SIM", true },
		{ "GET_WIND", true },
		{ "SET_WIND", true },
		{ "GET_EFFECT_FOCUS", true },
		{ "SET_GOAL_EXPLOSION", true },
		{ "GET_GOAL_EXPLOSION", true },
		{ "HUD_TEST", true },
		{ "SET_BOOST", true },
		{ "SET_PAUSE", true },
		{ "GET_SETTINGS", true },
		{ "SET_SETTING", true },
	{ "GET_BINDINGS", true },
		{ "RESET_TRAINING", true },
		{ "GET_MATCH", true },
		{ "SET_MATCH_CLOCK", true },
		{ "GET_SPECTATE_CAM", true },
		{ "SET_SPECTATE_CAM", true },
		{ "SET_INPUT_DEVICE", true },
		{ "GET_INPUT_DEVICE", true },
		{ "GET_GOALS", true },
		{ "GET_GOAL_BLAST", true },
		{ "GET_REPLAY", true },
		{ "SET_REPLAY", true },
		{ "GET_BOT_RECOVERY", true },
		{ "SET_KICKOFF", true },
		{ "SET_MATCH_SETUP", false },
		{ "SET_BOTS_FROZEN", false },
		{ "SET_TRAINING_BOT", false },
		{ "SET_RENDER", true },
		{ "GET_RENDER", true },
		{ "GPU_PROFILE", true },
		{ "GET_GPU_PROFILE", true },
		{ "SET_WINDOW", true },
		{ "GET_WINDOW", true },
		{ "GET_SCENE", true },
		{ "GET_LOADING", true },
		{ "GET_TITLE_INTRO", true },
		{ "GET_TITLE_BG", true },
		{ "SET_TITLE_BG", true },
		{ "TITLE_CAM_SELFTEST", true },
		{ "AUTOCAM_SELFTEST", true },
		{ "GET_SIM_STATE", true },
		{ "SET_TITLE_INTRO", true },
		{ "TITLE_INTRO_CALC", true },
		{ "SET_LOADING", true },
		{ "GET_SHADER_CACHE", true },
		{ "SHADER_CACHE_SELFTEST", true },
		{ "GET_MENU", true },
		{ "GET_MENU_STAGE", true },
		{ "MENU_RETURN_CALC", true },
		{ "MENU_RETURN_SELFTEST", true },
		{ "MENU_FADE_CALC", true },
		{ "MENU_FADE_SELFTEST", true },
		{ "SET_MENU_FADE", true },
		{ "GET_SELECT_ORBIT", true },
		{ "MENU_ORBIT_CALC", true },
		{ "MENU_ORBIT_SELFTEST", true },
		{ "SELECT_FRAMING", true },
		{ "MENU_FRAMING_SELFTEST", true },
		{ "SET_MENU_STAGE", true },
		{ "GET_ARENA_DECO", true },
		{ "SET_ARENA_DECO", true },
		{ "GET_CROWD", true },
		{ "SET_CROWD", true },
		{ "CROWD_SIM", true },
		{ "CROWD_LAYOUT", true },
		{ "GET_SHADOW", true },
		{ "SET_SHADOW", true },
		{ "SHADOW_SELFTEST", true },
		{ "GET_BOOST_PADS", true },
		{ "SET_BOOST_PADS", true },
		{ "GET_BALL_MARKER", true },
		{ "SET_BALL_MARKER", true },
		{ "BALL_MARKER_CALC", true },
		{ "SET_BOT_BRAIN", true },
		{ "SET_BOT_TEST", true },
		{ "GET_BOT_DRIVE", true },
		{ "BOT_ETA_CALC", true },
		{ "GET_BOT_STATE", true },
		{ "GET_BOT_STATS", true },
		{ "GET_BOT_MAP", true },
		{ "BOT_MAP_CALC", true },
		{ "SET_BOT_OVERLAY", true },
		{ "BALL_PREDICT_CALC", true },
		{ "GET_BALL_GOALLINE", true },
		{ "SET_BALL_GOALLINE", true },
		{ "BALL_GOALLINE_CALC", true },
		{ "GET_BALL_OUTLINE", true },
		{ "SET_BALL_OUTLINE", true },
		{ "BALL_OUTLINE_SELFTEST", true },
		{ "SET_MENU", true },
		{ "GET_MENU_STICK", true },
		{ "GET_MENU_REPEAT", true },
		{ "MENU_SELFTEST", true },
		{ "TOUCH_SELFTEST", true },
		{ "NAMETAG_SELFTEST", true },
		{ "GOTO_SCENE", true },
		{ "GET_RESULT", true },
		{ "GET_SCOREBOARD", true },
		{ "GET_HUD_OVERLAY", true },
		{ "GET_SOUND", true },
		{ "SOUND_PLAY", true },
		{ "SET_SOUND", true },
		{ "GET_BGM", true },
		{ "SET_BGM", true },
		{ "GET_GOALEXP_PREVIEW", true },
		{ "SET_GOALEXP_PREVIEW", true },
		{ "GET_ASSIST", true },
		{ "SET_ASSIST", true },
		{ "STEP", false },
		{ "LOAD_ARENA_SCENE", false },
		{ "SET_HIT_PARAMS", false },
		{ "SET_FLIP_PARAMS", false },
		{ "SET_AUTOROLL", false },
		{ "SET_POWERSLIDE_PARAMS", false },
		{ "SET_CAMERA_DRIFT", false },
		{ "SET_BALLCAM_PARAMS", false },
		{ "SET_WALL_PROTO", false },
		{ "SET_STEER_FF", false },
		{ "SAVE_SETTINGS", false },
		{ "LOAD_SETTINGS", false },
	};

	const CommandPolicy* FindPolicy(const std::string& cmd)
	{
		for (const CommandPolicy& p : kCommandPolicies) {
			if (cmd == p.name) {
				return &p;
			}
		}
		return nullptr;
	}

	std::string Trim(const std::string& s)
	{
		const char* ws = " \t\r\n";
		const size_t b = s.find_first_not_of(ws);
		if (b == std::string::npos) {
			return std::string();
		}
		const size_t e = s.find_last_not_of(ws);
		return s.substr(b, e - b + 1);
	}

	constexpr size_t kMaxBatchCommands = 64;
}

// NOTE: 対応コマンド一覧(すべて改行区切りの単純テキスト、JSONではない——
// 設計の理由はDebugRpcServer.hのコメント参照)。
//   PING                                                -> "PONG"
//   LOAD_ARENA_SCENE mode=Training|VsBot                -> "OK"
//   GET_STATE                                           -> "OK key=value ..."
//   STEP n                                              -> "OK steps=n"
//   SET_CAR_INPUT throttle= steering= boost=0/1 jump=0/1
//                 powerslide=0/1 airroll=0/1 dar_left=0/1 dar_right=0/1 -> "OK"
//   CLEAR_CAR_INPUT                                     -> "OK"
//   RESET_MATCH                                         -> "OK"
//   SET_TRANSFORM target=car|ball x= y= z= yaw= [pitch= roll=]  -> "OK"  (pitch/roll[rad]はcarのみ。pitchは機首上げが正)
//   GET_ARENA_PARAMS                                    -> "OK key=value ..."
//   (SET_HIT_PARAMS / SET_FLIP_PARAMS / SET_AUTOROLL / SET_CAMERA_MODE / SET_VELOCITY / SET_BALL_VELOCITY /
//    SAVE_SETTINGS / LOAD_SETTINGS / GET_ARENA_PARAMS は下の実装コメント参照。全コマンドと--rpcでの許可は
//    kCommandPoliciesの表が正)
// 未知のコマンド/対象シーンがArenaSceneでない場合はいずれも"ERR <理由>"を返す。
// --rpcモードで許可されないコマンドは"ERR not_allowed_in_rpc_mode cmd=<名前>"を返す。
// ';'区切りで複数コマンドを1行に書くとバッチ実行する(DispatchDebugCommand参照)。
static std::string DispatchOne(const std::string& line, uint64_t fixedDeltaMicroseconds, DebugCommandMode mode)
{
	const std::vector<std::string> tokens = SplitTokens(line);
	if (tokens.empty()) {
		return "ERR empty_command";
	}
	const std::string& cmd = tokens[0];

	const CommandPolicy* policy = FindPolicy(cmd);
	if (mode == DebugCommandMode::Rpc && policy && !policy->rpcAllowed) {
		return "ERR not_allowed_in_rpc_mode cmd=" + cmd;
	}

	if (cmd == "PING") {
		return "PONG";
	}

	// SET_RENDER [msaa=1|2|4|8] [offscreen=0|1] / GET_RENDER -- シーンの描画先(system/SceneTarget.h)の要求と状態(検証用。シーンに依存しない)。
	// 省略した項目は現在の要求のまま。実際の切り替えは次の描画フレームで行う(ヘッドレスは描画しないので、要求だけが残り、描画先は作られない)。
	// msaa=1・offscreen=0 が「オフ」(従来と同じ直描き)。msaa>1は常にオフスクリーン。保存はしない(起動時の値はsettings/Render.ini)。
	if (cmd == "SET_RENDER") {
		const SceneTarget::Info before = SceneTarget::Get().GetInfo();
		const int msaa = static_cast<int>(FindKVFloat(tokens, "msaa", static_cast<float>(before.requestedSamples)));
		const bool offscreen = FindKVBool(tokens, "offscreen", before.requestedOffscreen);
		SceneTarget::Get().Request(msaa, offscreen);
		// cap=1|2|4|8: 「デバイスが使えるサンプル数の上限」を人工的に下げ、使えない値の自動降格(ログ付き)を再現する(検証用)。
		const std::string capText = FindKV(tokens, "cap", "");
		if (!capText.empty()) {
			SceneTarget::Get().SetSampleCap(std::atoi(capText.c_str()));
		}
		// fxaa=0|1: FXAA(後処理。post/FxaaPass)のオン/オフ(検証用。保存はしない)。有効なら、msaa=1・offscreen=0でもオフスクリーンに描く。
		const std::string fxaaText = FindKV(tokens, "fxaa", "");
		if (!fxaaText.empty()) {
			RenderSettings::SetFxaaEnabled(std::atoi(fxaaText.c_str()) != 0);
		}
		// bloom=0|1: ブルーム(post/BloomPass)のオン/オフ(検証用。保存はしない)。MSAA か FXAA でオフスクリーンのときだけ働く(2026-11-25)。
		const std::string bloomText = FindKV(tokens, "bloom", "");
		if (!bloomText.empty()) {
			RenderSettings::SetBloomEnabled(std::atoi(bloomText.c_str()) != 0);
		}
		// bloom_view=0|1: 発光のバッファだけを画面に出す(Debug の道具。保存しない。Render のウインドウの ShowGlowBuffer と同じ)。
		const std::string viewText = FindKV(tokens, "bloom_view", "");
		if (!viewText.empty()) {
			RenderSettings::SetGlowBufferView(std::atoi(viewText.c_str()) != 0);
		}
	}
	if (cmd == "SET_RENDER" || cmd == "GET_RENDER") {
		const SceneTarget::Info r = SceneTarget::Get().GetInfo();
		// render_fxaa=設定のオン/オフ、render_post_passes=今フレーム通した後処理のパス数、render_fxaa_state=0登録なし/1無効/2有効/3読み込み失敗
		// render_bloom=設定のオン/オフ、render_bloom_state=0登録なし/1無効/2有効/3読み込み失敗、render_bloom_runs=ブルームのパスを通した回数(累計)、
		// render_glow_published=発光のバッファを公開しているか、render_glow_used=直前のフレームに発光を描いたか、render_glow_format=作ってある形式、
		// render_glow_support=サンプル数ごとの判定(r11=R11G11B10_FLOAT、rgba8=R8G8B8A8_UNORMへ切り替え、none=どちらも不可、unk=未判定)。
		static const char* const kGlowFormatName[] = { "none", "r11g11b10", "rgba8" };
		static const char* const kGlowSupportName[] = { "unk", "r11", "rgba8", "none" };
		char buf[1024];
		std::snprintf(buf, sizeof(buf),
			"OK render_fullscreen_setting=%d render_req_msaa=%d render_req_offscreen=%d render_active_msaa=%d render_offscreen=%d render_failed=%d render_frames=%u render_size=%ux%u render_cap=%d render_created=%d render_fxaa=%d render_post_passes=%d render_fxaa_state=%d render_fxaa_subpixel=%.3f render_fxaa_edge=%.3f render_bloom=%d render_bloom_state=%d render_bloom_runs=%u render_glow_published=%d render_glow_used=%d render_glow_format=%s render_glow_support=1:%s,2:%s,4:%s,8:%s render_bloom_intensity=%.3f render_bloom_radius=%.3f render_bloom_view=%d",
			RenderSettings::GetFullscreenSetting() ? 1 : 0, r.requestedSamples, r.requestedOffscreen ? 1 : 0, r.activeSamples, r.offscreen ? 1 : 0, r.failed ? 1 : 0,
			static_cast<unsigned>(r.frames), static_cast<unsigned>(r.width), static_cast<unsigned>(r.height), r.sampleCap, r.createdSamples,
			RenderSettings::IsFxaaEnabled() ? 1 : 0, r.postPasses, PostProcess::Get().PassState("fxaa"),
			RenderSettings::GetFxaaSubpixel(), RenderSettings::GetFxaaEdgeThreshold(),
			RenderSettings::IsBloomEnabled() ? 1 : 0, PostProcess::Get().PassState("bloom"), static_cast<unsigned>(BloomPassRunCount()),
			r.glowPublished ? 1 : 0, Fx::GlowUsedThisFrame() ? 1 : 0, kGlowFormatName[r.glowFormat < 0 || r.glowFormat > 2 ? 0 : r.glowFormat],
			kGlowSupportName[r.glowSupport[0] & 3], kGlowSupportName[r.glowSupport[1] & 3], kGlowSupportName[r.glowSupport[2] & 3], kGlowSupportName[r.glowSupport[3] & 3],
			RenderSettings::GetBloomIntensity(), RenderSettings::GetBloomRadius(), RenderSettings::IsGlowBufferView() ? 1 : 0);
		return buf;
	}

	// GPU_PROFILE [on=0|1] [reset=1] / GET_GPU_PROFILE -- GPU の計測(system/GpuProfiler。Debug の道具。既定はオフ)。区間は scene・glow・bloom の3つ。
	if (cmd == "GPU_PROFILE") {
		const std::string onText = FindKV(tokens, "on", "");
		if (!onText.empty()) GpuProfiler::SetEnabled(std::atoi(onText.c_str()) != 0);
		if (FindKVBool(tokens, "reset", false)) GpuProfiler::Reset();
		return std::string("OK gpu_profile_on=") + (GpuProfiler::IsEnabled() ? "1" : "0");
	}
	if (cmd == "GET_GPU_PROFILE") {
		return std::string("OK gpu_profile_on=") + (GpuProfiler::IsEnabled() ? "1 " : "0 ") + GpuProfiler::Report();
	}
	// GET_SOUND -- サウンドシステムの状態(sound_*。バックエンド・フォールバック・声の数・鳴らした数・奪った数など。検証用。シーンに依存しない)。
	// ヘッドレスはサウンドを作らないので、OK sound_initialized=0 sound_headless=1 を返す。
	if (cmd == "GET_SOUND") {
		return Sound::DescribeStateForRpc();
	}
	// SET_SOUND [event_sounds=0|1] [pad_bot_volume=<0〜1>|auto] -- 出来事の音・車ごとのループ・画面操作の音のオン/オフ(Sound.iniのVolume/EventSoundsEnabledと同じ値。検証用。保存はしない)。
	// 応答はGET_SOUNDと同じ。ヘッドレスはERR headless_has_no_sound(pad_bot_volume= だけのときは受け付ける)。
	if (cmd == "SET_SOUND") {
		// pad_bot_volume= だけは設定の値なので、ヘッドレスでも受け付ける(保存されないことの確認用。2026-11-28)。ほかの項目はヘッドレスでは ERR のまま。
		if (GetAppConfig().headless && !FindKV(tokens, "event_sounds", "").empty()) {
			return "ERR headless_has_no_sound";
		}
		if (GetAppConfig().headless && FindKV(tokens, "pad_bot_volume", "").empty()) {
			return "ERR headless_has_no_sound";
		}
		const std::string ev = FindKV(tokens, "event_sounds", "");
		if (!ev.empty()) {
			SoundSettings::SetEventSoundsEnabled(std::atoi(ev.c_str()) != 0);
		}
		// pad_bot_volume=<0〜1>|auto (2026-11-28): ブーストパッドを取った音の、自分の車以外の倍率の一時の値(保存しない。Sound.ini には書かない。
		// auto で一時の値をやめて保存値(Mapping/BoostPickupBotVolume)へ戻す)。検証用。
		const std::string pbv = FindKV(tokens, "pad_bot_volume", "");
		if (pbv == "auto") {
			SoundSettings::SetBoostPickupBotVolumeOverride(-1.0f);
		} else if (!pbv.empty()) {
			SoundSettings::SetBoostPickupBotVolumeOverride(std::clamp(std::strtof(pbv.c_str(), nullptr), 0.0f, 1.0f));
		}
		return Sound::DescribeStateForRpc();
	}
	// GET_BGM -- メニューの BGM(2026-12-08、段階②)の状態。bgm_*(サウンドの窓口)と dir_*(MenuBgmDirector)。--rpc でも許可。シーンに依存しない。
	// bgm_state=playing|fading|stopped、bgm_source=song|sync_test|none、bgm_playing_sound=曲のファイル名|bgm_sync_test|none、bgm_position=再生位置[秒](曲の長さで割った余り。鳴っていなければ-1)。
	// ヘッドレスはサウンドを作らないので bgm_initialized=0。
	if (cmd == "GET_BGM") {
		return Sound::DescribeBgmForRpc() + MenuBgmDirector::DescribeForRpc();
	}
	// SET_BGM [enabled=0|1] [sync_test=0|1] -- BGM を鳴らすか・確認用の仮の音 bgm_sync_test を曲の代わりに鳴らすか(どちらも保存しない。起動のたびに enabled=1・sync_test=0)。
	// 応答は GET_BGM と同じ(切り替えは次のフレームの Sound::Update で反映される)。--rpc でも許可。
	if (cmd == "SET_BGM") {
		const std::string en = FindKV(tokens, "enabled", "");
		if (!en.empty()) Sound::SetMenuBgmEnabled(std::atoi(en.c_str()) != 0);
		const std::string st = FindKV(tokens, "sync_test", "");
		if (!st.empty()) Sound::SetBgmSyncTestEnabled(std::atoi(st.c_str()) != 0);
		return Sound::DescribeBgmForRpc() + MenuBgmDirector::DescribeForRpc();
	}
	// SOUND_PLAY name=<音の名前> [px= py= pz=] [volume=1] [pitch=1] [strength=<0以上>] [stop=1] -- カタログの音を鳴らす(検証用。--rpcでも許可)。
	// px py pz を1つでも書くと3Dの位置(ワールド座標)で鳴らす。ループの音は鳴らし始め、stop=1で同じ名前のループを止める。
	// strengthは音量への仮の変換(0.25+0.75*min(strength/20,1))。ヘッドレスはERR headless_has_no_sound。
	if (cmd == "SOUND_PLAY") {
		if (GetAppConfig().headless) {
			return "ERR headless_has_no_sound";
		}
		const std::string name = FindKV(tokens, "name", "");
		if (name.empty()) {
			return "ERR missing_name";
		}
		const bool hasPos = !FindKV(tokens, "px", "").empty() || !FindKV(tokens, "py", "").empty() || !FindKV(tokens, "pz", "").empty();
		return Sound::RpcPlay(name, hasPos, FindKVFloat(tokens, "px", 0.0f), FindKVFloat(tokens, "py", 0.0f), FindKVFloat(tokens, "pz", 0.0f),
			FindKVFloat(tokens, "volume", 1.0f), FindKVFloat(tokens, "pitch", 1.0f), FindKVFloat(tokens, "strength", -1.0f), FindKVBool(tokens, "stop", false));
	}

	// SET_WINDOW [mode=fullscreen|windowed|toggle] [size=WxH] / GET_WINDOW -- 表示モード(枠なし全画面 <-> ウィンドウ)の切り替えと状態(検証用。シーンに依存しない)。
	// mode=で切り替える(F11 / Alt+Enterと同じ処理)。size=WxHはウィンドウ表示のときだけ、クライアント領域をその大きさにする(全画面中はERR)。
	// 切り替えのあと、新しい大きさでのスワップチェーンの作り直しまで、このコマンドの中で済ませる。ヘッドレスは窓が見えないのでERR。--rpcでも許可。
	// 応答: win_fullscreen / win_minimized / win_foreground / win_dpi / win_client(GetClientRect) / win_app_size(Application::GetWidth x GetHeight) /
	//       win_swapchain(スワップチェーンの面) / win_scene_target(SceneTargetの大きさ) / win_rect(外枠) / win_monitor(今のモニター) / win_gpu_local_mb / win_gpu_nonlocal_mb(DXGIの使用量)
	if (cmd == "SET_WINDOW" || cmd == "GET_WINDOW") {
		if (GetAppConfig().headless) {
			return "ERR headless_has_no_window";
		}
		if (cmd == "SET_WINDOW") {
			const std::string modeText = FindKV(tokens, "mode", "");
			if (modeText == "fullscreen") {
				Application::SetFullscreen(true);
			} else if (modeText == "windowed") {
				Application::SetFullscreen(false);
			} else if (modeText == "toggle") {
				Application::ToggleFullscreen();
			} else if (!modeText.empty()) {
				return "ERR bad_mode (fullscreen|windowed|toggle)";
			}
			const std::string sizeText = FindKV(tokens, "size", "");
			if (!sizeText.empty()) {
				unsigned w = 0, h = 0;
				if (sscanf_s(sizeText.c_str(), "%ux%u", &w, &h) != 2 || w == 0 || h == 0) {
					return "ERR bad_size (WxH)";
				}
				if (!Application::SetWindowedClientSize(w, h)) {
					return "ERR size_needs_windowed_mode";
				}
			}
		}

		const HWND hwnd = Application::GetWindow();
		RECT client = {};
		RECT outer = {};
		GetClientRect(hwnd, &client);
		GetWindowRect(hwnd, &outer);
		MONITORINFO mi = {};
		mi.cbSize = sizeof(mi);
		GetMonitorInfo(MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST), &mi);
		DXGI_SWAP_CHAIN_DESC scd = {};
		if (Renderer::GetSwapChain()) {
			Renderer::GetSwapChain()->GetDesc(&scd);
		}
		const SceneTarget::Info st = SceneTarget::Get().GetInfo();

		// GPUメモリの使用量(資源の漏れの確認用)。取れなければ-1。
		double localMb = -1.0, nonLocalMb = -1.0;
		{
			Microsoft::WRL::ComPtr<IDXGIDevice> dxgiDevice;
			Microsoft::WRL::ComPtr<IDXGIAdapter> adapter;
			Microsoft::WRL::ComPtr<IDXGIAdapter3> adapter3;
			if (Renderer::GetDevice() && SUCCEEDED(Renderer::GetDevice()->QueryInterface(IID_PPV_ARGS(dxgiDevice.GetAddressOf())))
				&& SUCCEEDED(dxgiDevice->GetAdapter(adapter.GetAddressOf())) && SUCCEEDED(adapter.As(&adapter3))) {
				DXGI_QUERY_VIDEO_MEMORY_INFO info = {};
				if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &info))) {
					localMb = static_cast<double>(info.CurrentUsage) / (1024.0 * 1024.0);
				}
				if (SUCCEEDED(adapter3->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &info))) {
					nonLocalMb = static_cast<double>(info.CurrentUsage) / (1024.0 * 1024.0);
				}
			}
		}

		char buf[768];
		std::snprintf(buf, sizeof(buf),
			"OK win_fullscreen=%d win_minimized=%d win_foreground=%d win_dpi=%u win_client=%ldx%ld win_app_size=%ux%u win_swapchain=%ux%u win_scene_target=%ux%u "
			"win_rect=%ld,%ld,%ld,%ld win_monitor=%ldx%ld win_gpu_local_mb=%.1f win_gpu_nonlocal_mb=%.1f",
			Application::IsFullscreen() ? 1 : 0, Application::IsMinimized() ? 1 : 0, GetForegroundWindow() == hwnd ? 1 : 0, static_cast<unsigned>(Application::GetDpi()),
			client.right - client.left, client.bottom - client.top,
			static_cast<unsigned>(Application::GetWidth()), static_cast<unsigned>(Application::GetHeight()),
			static_cast<unsigned>(scd.BufferDesc.Width), static_cast<unsigned>(scd.BufferDesc.Height),
			static_cast<unsigned>(st.width), static_cast<unsigned>(st.height),
			outer.left, outer.top, outer.right, outer.bottom,
			mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top, localMb, nonLocalMb);
		return buf;
	}

	// FX_SIM scenario=<名前|list> [frames=N] -- ブーストのエフェクトを決まった車の動きで固定dtだけ進め、全粒子と描画用インスタンス列のビット単位のハッシュを返す(検証用。effects/BoostFxSim.h)。
	// シーンに依存しない。ゲームの粒子・乱数は退避して元に戻すので、ゲームの経路には影響しない。--rpcでも許可。
	if (cmd == "FX_SIM") {
		return BoostFxSim::Run(FindKV(tokens, "scenario", "list"), static_cast<int>(FindKVFloat(tokens, "frames", 0.0f)));
	}

	// GOALEXP_SIM kind=<fire|...|0-9|all> [seed=N] [frames=N] [speed=20] [camx= camy= camz=] -- ゴール爆発を GPU なしで固定 dt で動かし、ハッシュ・最大の数・上限超え・NaN・3.4秒で見えている数を返す
	// (検証用。effects/GoalExplosionSim.h)。シーンに依存しない。動いている演出・ほかの乱数には触れない。--rpcでも許可。
	// [spring_k= spring_c= spring_start= dot_size=] (2026-12-07): GOAL文字のばねと点の大きさをこの実行の間だけ差し替える(調整項目は元に戻し、保存しない)。
	if (cmd == "GOALEXP_SIM") {
		GoalExplosionSim::LetterArgs spring;
		spring.k = FindKVFloat(tokens, "spring_k", -1.0f);
		spring.c = FindKVFloat(tokens, "spring_c", -1.0f);
		spring.start = FindKVFloat(tokens, "spring_start", -1.0f);
		spring.dotSize = FindKVFloat(tokens, "dot_size", -1.0f);
		return GoalExplosionSim::Run(FindKV(tokens, "kind", "all"), static_cast<uint32_t>(FindKVFloat(tokens, "seed", 12345.0f)),
			static_cast<int>(FindKVFloat(tokens, "frames", 0.0f)), FindKVFloat(tokens, "speed", 20.0f),
			FindKVFloat(tokens, "camx", 0.0f), FindKVFloat(tokens, "camy", 5.0f), FindKVFloat(tokens, "camz", 25.0f), spring);
	}

	// GOAL_TEXT_CALC variant=<fire|...|0-9> t=<秒> -- GOAL! の文字の時間割(GoalTextAt。描画と同じ純粋な関数)の値を返す(検証用。2026-12-07)。
	// GOAL文字(letters)だけ0.9秒で消え終わり、ほかの種類はいつもの1.45秒。シーンに依存しない。--rpcでも許可。
	if (cmd == "GOAL_TEXT_CALC") {
		int variant = GoalExplosionStyle::FromId(FindKV(tokens, "variant", "fire").c_str());
		if (variant < 0 || variant >= GoalExplosionStyle::Count) return "ERR unknown_variant";
		const float t = FindKVFloat(tokens, "t", 0.0f);
		const GoalTextFrame f = GoalTextAt(variant, t);
		char buf[256];
		std::snprintf(buf, sizeof(buf), "OK variant=%s t=%.4f alpha=%.6f scale=%.6f rise=%.4f finished=%d duration=%.3f fade_start=%.3f",
			GoalExplosionStyle::Id(variant), t, f.alpha, f.scale, f.rise, f.finished ? 1 : 0, f.duration, f.fadeStart);
		return buf;
	}

	// WIND_SIM scenario=<名前|list> [frames=N] [widthpx=X] [fault=...] -- 超音速の風の線を GPU なしで固定 dt で動かし、
	// ハッシュ・判定の切り替わり・本数・範囲・太さの誤差・BoostEffect の判定との食い違いを返す(検証用。effects/WindFxSim.h。2026-11-26)。
	// シーンに依存しない。動いている演出・ブーストの共有の乱数には触れない(作業用のインスタンス。BoostEffect は FX_SIM と同じく退避して戻す)。--rpcでも許可。
	if (cmd == "WIND_SIM") {
		WindFxSim::Options opt;
		opt.widthPx = FindKVFloat(tokens, "widthpx", -1.0f);
		opt.fault = FindKV(tokens, "fault", "none");
		return WindFxSim::Run(FindKV(tokens, "scenario", "list"), static_cast<int>(FindKVFloat(tokens, "frames", 0.0f)), opt);
	}

	// GET_WIND -- 動いている超音速の風の線の状態(検証用。読み取りだけ。シーンに依存しない。--rpcでも許可。ヘッドレスは演出が作られないので exists=0)。
	//   drawn / on_screen / outside_box は直前のフレームで描画に渡した数・画面の中の線の数・そのうち画面の中央の箱の外に出ている線の数(診断)。
	// SET_WIND [enabled=0|1] [rate=<本/秒>] [max_lines=N] [color=r,g,b] [width_px=] [opacity=] [fault=nodraw|none]
	//   -- 超音速の風の線の調整値をその場で変える(計測・撮影の検査用。ファイルには保存しない。ImGui の「保存」を押すと
	// その値が Effect.ini に書かれる点は ImGui で変えたときと同じ)。応答は GET_WIND と同じ。--rpcでも許可。
	if (cmd == "SET_WIND") {
		SupersonicWindParams& wp = SupersonicWindParams::Get();
		const std::string en = FindKV(tokens, "enabled", "");
		if (en == "0") wp.enabled = false;
		else if (en == "1") wp.enabled = true;
		else if (!en.empty()) return "ERR bad_enabled";
		const std::string rate = FindKV(tokens, "rate", "");
		if (!rate.empty()) wp.linesPerSecond = std::clamp(std::strtof(rate.c_str(), nullptr), 0.0f, 80.0f);
		const std::string ml = FindKV(tokens, "max_lines", "");
		if (!ml.empty()) wp.maxLines = std::clamp(std::atoi(ml.c_str()), 1, SupersonicWindEffect::kLineCap);
		// color=r,g,b(0〜1)、width_px=、opacity= は撮影の検査で線を目立たせるため(2026-11-26)。fault=nodraw|none は描画だけを飛ばす検証用の壊し方。
		const std::string col = FindKV(tokens, "color", "");
		if (!col.empty()) {
			float c[3] = { 0.0f, 0.0f, 0.0f };
			if (sscanf_s(col.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3) return "ERR bad_color";
			for (int i = 0; i < 3; ++i) wp.color[i] = std::clamp(c[i], 0.0f, 1.0f);
		}
		const std::string wpx = FindKV(tokens, "width_px", "");
		if (!wpx.empty()) wp.widthPx = std::clamp(std::strtof(wpx.c_str(), nullptr), 0.5f, 6.0f);
		const std::string op = FindKV(tokens, "opacity", "");
		if (!op.empty()) wp.opacity = std::clamp(std::strtof(op.c_str(), nullptr), 0.0f, 1.0f);
		const std::string fl = FindKV(tokens, "fault", "");
		if (fl == "nodraw") SupersonicWindEffect::Fault() = SupersonicWindEffect::TestFault::NoDraw;
		else if (fl == "none") SupersonicWindEffect::Fault() = SupersonicWindEffect::TestFault::None;
		else if (!fl.empty()) return "ERR bad_fault";
	}
	if (cmd == "GET_WIND" || cmd == "SET_WIND") {
		const SupersonicWindEffect::Stats st = SupersonicWindEffect::PeekStats();
		std::string gates;
		for (int i = 0; i < SupersonicWindEffect::kMaxCars; ++i) {
			gates += st.gate[i] ? '1' : '0';
		}
		const SupersonicWindParams& wpr = SupersonicWindParams::Get();
		char buf[640];
		std::snprintf(buf, sizeof(buf),
			"OK exists=%d ready=%d enabled=%d lines=%d focus=%d focus_gate=%d focus_env=%.3f spawned=%u gates=%s width_px=%.2f rate=%.2f max_lines=%d "
			"drawn=%d on_screen=%d outside_box=%d color=%.2f,%.2f,%.2f opacity=%.2f fault=%s",
			st.exists ? 1 : 0, st.ready ? 1 : 0, wpr.enabled ? 1 : 0, st.lines, st.focusSlot, st.focusGate ? 1 : 0, st.focusEnv,
			st.spawned, gates.c_str(), wpr.widthPx,
			wpr.linesPerSecond, wpr.maxLines, st.drawn, st.onScreen, st.outsideBox, wpr.color[0], wpr.color[1], wpr.color[2], wpr.opacity,
			SupersonicWindEffect::Fault() == SupersonicWindEffect::TestFault::NoDraw ? "nodraw" : (SupersonicWindEffect::Fault() == SupersonicWindEffect::TestFault::None ? "none" : "other"));
		return buf;
	}

	// SET_GOAL_EXPLOSION [type=<fire|...|random|0-10>] [seed=N] -- ゴール爆発の種類の設定(保存はしない)と、ランダムの乱数の種(テスト用)。応答は GET_GOAL_EXPLOSION と同じ。
	// GET_GOAL_EXPLOSION -- 設定・直前に選んだ種類・強さの式と、演出側の統計(描画側で演出が作られたときだけ増える。ヘッドレスは0)。どちらもシーンに依存しない。--rpcでも許可。
	if (cmd == "SET_GOAL_EXPLOSION" || cmd == "GET_GOAL_EXPLOSION") {
		if (cmd == "SET_GOAL_EXPLOSION") {
			const std::string typeText = FindKV(tokens, "type", "");
			if (!typeText.empty()) {
				const int t = GoalExplosionStyle::FromId(typeText.c_str());
				if (t < 0) return "ERR unknown_type";
				GoalExplosionStyle::SetSetting(t);
			}
			const std::string seedText = FindKV(tokens, "seed", "");
			if (!seedText.empty()) GoalExplosionStyle::SetRandomSeed(static_cast<uint32_t>(std::strtoul(seedText.c_str(), nullptr, 10)));
		}
		const GoalExplosionStats gs = PeekGoalExplosionStats();
		const int setting = GoalExplosionStyle::Setting();
		char buf[512];
		std::snprintf(buf, sizeof(buf),
			"OK setting=%s setting_index=%d last_picked=%d speed_low=%.2f speed_high=%.2f fx_spawned=%u fx_spawned_replay=%u fx_alive=%d fx_last_variant=%d fx_last_team=%d fx_last_intensity=%.3f fx_last_seed=%u fx_age=%.5f fx_flash_age=%.5f fx_flash=%.4f fx_updates=%u fx_chunked=%u fx_near_drawn=%u fx_near_culled=%u",
			setting == GoalExplosionStyle::kRandomSetting ? "random" : GoalExplosionStyle::Id(setting), setting, GoalExplosionStyle::LastPicked(),
			GoalExplosionStyle::IntensitySpeedLow(), GoalExplosionStyle::IntensitySpeedHigh(),
			gs.spawned, gs.spawnedReplay, gs.alive, gs.lastVariant, gs.lastTeam, gs.lastIntensity, gs.lastSeed, gs.lastAge, gs.lastFlashAge, gs.lastFlash, gs.updates, gs.chunkedDraws, gs.nearDrawn, gs.nearCulled);
		return buf;
	}

	// GET_GOALEXP_PREVIEW -- ゴール爆発の種類を選ぶ画面のプレビューの状態(2026-11-26。検証用。読み取りだけ。--rpcでも許可)。その画面にいるときだけ(それ以外は ERR not_goalexp_select)。
	//   phase=idle|waiting|playing、cursor=カーソルの種類(fire…aurora / random)、target=プレビューの対象、playing=再生中(最後に再生した)種類、
	//   loops=今のカーソルで始めた回数、starts=全部で始めた回数、age=再生の経過[秒]、seed=演出の形の種、sound=鳴らした音の行の名前、
	//   sound_played=鳴ったか(ヘッドレスは音が無いので0)、sound_stopped=3.4秒の止める処理を済ませたか、effect_alive=演出を持っているか、
	//   setting=保存する設定(GoalExplosionStyle)、saves=A で書いた回数、fx_last_variant/fx_last_seed=ゴール爆発の統計の直近の種類と種(演出が作られた値)、
	//   first_draw_ms/second_draw_ms=最初と2回目のプレビューの描画の CPU 時間(未測定は-1。ヘッドレスは描かない)。
	// SET_GOALEXP_PREVIEW seed=N -- プレビューのランダムの乱数を固定する(テスト用。試合の乱数とは別)。応答は GET と同じ。
	if (cmd == "GET_GOALEXP_PREVIEW" || cmd == "SET_GOALEXP_PREVIEW") {
		GoalExplosionSelectScene* scene = dynamic_cast<GoalExplosionSelectScene*>(SceneManager::GetCurrentScene());
		if (!scene) {
			return "ERR not_goalexp_select";
		}
		GoalExplosionPreview& pv = scene->Preview();
		if (cmd == "SET_GOALEXP_PREVIEW") {
			const std::string seedText = FindKV(tokens, "seed", "");
			if (!seedText.empty()) pv.SetRandomSeed(static_cast<uint32_t>(std::strtoul(seedText.c_str(), nullptr, 10)));
		}
		const auto idOf = [](int setting) -> const char* {
			if (setting < 0) return "-";
			return setting == GoalExplosionStyle::kRandomSetting ? "random" : GoalExplosionStyle::Id(setting);
		};
		const GoalExplosionPreview::Phase ph = pv.GetPhase();
		const GoalExplosionStats gs = PeekGoalExplosionStats();
		const int setting = GoalExplosionStyle::Setting();
		char buf[640];
		std::snprintf(buf, sizeof(buf),
			"OK phase=%s cursor=%s target=%s playing=%s loops=%d starts=%d age=%.4f seed=%u sound=%s sound_played=%d sound_stopped=%d effect_alive=%d setting=%s setting_index=%d saves=%d fx_last_variant=%d fx_last_seed=%u fx_alive=%d first_draw_ms=%.2f second_draw_ms=%.3f",
			ph == GoalExplosionPreview::Phase::Playing ? "playing" : (ph == GoalExplosionPreview::Phase::Waiting ? "waiting" : "idle"),
			idOf(scene->CursorSetting()), idOf(pv.Target()), pv.PlayingKind() >= 0 ? GoalExplosionStyle::Id(pv.PlayingKind()) : "-",
			pv.Loops(), pv.TotalStarts(), pv.Age(), pv.Seed(), (pv.LastSound() && *pv.LastSound()) ? pv.LastSound() : "-",
			pv.LastSoundPlayed() ? 1 : 0, pv.SoundStopped() ? 1 : 0, pv.EffectAlive() ? 1 : 0,
			idOf(setting), setting, GoalExplosionPrefs::SaveCount(), gs.lastVariant, gs.lastSeed, gs.alive,
			GoalExplosionPreview::FirstDrawMs(), GoalExplosionPreview::SecondDrawMs());
		return buf;
	}

	// GET_RESULT -- リザルト画面の内容(検証用。読み取りだけ。--rpcでも許可)。ResultSceneにいるときだけ(それ以外は ERR not_result_scene)。
	// home_score/away_score=得点、winner=blue/orange/draw、team_size、play_style=play/spectate、rows=行数、
	// row<N>=チーム,名前,GOALS(例 blue,you,3 / orange,bot1,2。名前はASCIIの識別名で、表示名ではない。goalsが-1=表で「-」)。
	if (cmd == "GET_RESULT") {
		ResultScene* result = dynamic_cast<ResultScene*>(SceneManager::GetCurrentScene());
		if (!result) {
			return "ERR not_result_scene";
		}
		const ResultData& d = result->GetResultData();
		std::string out = "OK home_score=" + std::to_string(d.homeScore) + " away_score=" + std::to_string(d.awayScore)
			+ " winner=" + d.WinnerName() + " team_size=" + std::to_string(d.teamSize)
			+ " play_style=" + (d.spectate ? "spectate" : "play") + " rows=" + std::to_string(d.rows.size());
		for (size_t i = 0; i < d.rows.size(); ++i) {
			out += " row" + std::to_string(i) + "=" + (d.rows[i].orange ? "orange" : "blue") + "," + d.rows[i].rpcName + "," + std::to_string(d.rows[i].goals);
		}
		// オーバータイムで決着したか(2026-12-06。既存のキーの後ろに足した)。
		char ot[64];
		std::snprintf(ot, sizeof(ot), " overtime=%d ot_seconds=%.2f", d.overtime ? 1 : 0, d.overtimeSeconds);
		out += ot;
		// ot_label=最終スコアの下の表示(ResultScene::OvertimeLabel。描画と同じ関数。空白は _、表示が無ければ -)。2026-12-06、⑦。
		std::string otLabel = ResultScene::OvertimeLabel(d);
		std::replace(otLabel.begin(), otLabel.end(), ' ', '_');
		out += " ot_label=" + (otLabel.empty() ? std::string("-") : otLabel);
		return out;
	}

	// GET_SCOREBOARD [fmt=<秒>] -- スコアボード(hud/ScoreboardText)の表示文字(検証用。読み取りだけ。--rpcでも許可)。
	// fmt=<秒>を付けると、時間の書式関数(FormatClock)の結果だけを返す(シーンに依存しない。"OK fmt=<秒> clock=M:SS")。
	// 付けないときはArenaSceneにいる必要がある(それ以外は ERR not_arena_scene)。clock/score_blue/score_orange/mode/legend=0|1/legend_blue/legend_orange(凡例が無いときは-)、
	// digit_w=Russo Oneの数字0〜9の幅(得点の大きさ。固定の枠を使う理由の確認用)、colon_w=コロンの幅(時間の大きさ)。
	if (cmd == "GET_SCOREBOARD") {
		const std::string fmt = FindKV(tokens, "fmt", "");
		if (!fmt.empty()) {
			// ot=1 を付けると、オーバータイムの経過時間の書式(FormatOvertimeClock。"+M:SS")の結果を返す(2026-12-06、⑦)。
			if (FindKV(tokens, "ot", "") == "1") {
				return "OK fmt=" + fmt + " ot=1 clock=" + Scoreboard::FormatOvertimeClock(static_cast<float>(std::atof(fmt.c_str())));
			}
			return "OK fmt=" + fmt + " clock=" + Scoreboard::FormatClock(static_cast<float>(std::atof(fmt.c_str())));
		}
		ArenaScene* sbScene = dynamic_cast<ArenaScene*>(SceneManager::GetCurrentScene());
		if (!sbScene) {
			return "ERR not_arena_scene";
		}
		const HudSnapshot sbSnapshot = sbScene->MakeHudSnapshot();
		const Scoreboard::Text t = Scoreboard::Build(sbSnapshot);
		const SpectateHudText::Content sp = SpectateHudText::Build(sbSnapshot);
		std::string digits;
		for (char c = '0'; c <= '9'; ++c) {
			const char s[2] = { c, '\0' };
			char w[24];
			std::snprintf(w, sizeof(w), "%s%.2f", c == '0' ? "" : ",", Hud2D::MeasureString(s, Ui::Theme::kScoreboardScoreSize).x);
			digits += w;
		}
		char colon[24];
		std::snprintf(colon, sizeof(colon), "%.2f", Hud2D::MeasureString(":", Ui::Theme::kScoreboardClockSize).x);
		char plusW[24];
		std::snprintf(plusW, sizeof(plusW), "%.2f", Hud2D::MeasureString("+", Ui::Theme::kScoreboardClockSize).x);
		return "OK clock=" + t.clock + " score_blue=" + t.blueScore + " score_orange=" + t.orangeScore + " mode=" + t.modeLabel
			+ " legend=" + (t.legendVisible ? "1" : "0") + " legend_blue=" + (t.legendVisible ? t.legendBlue : "-")
			+ " legend_orange=" + (t.legendVisible ? t.legendOrange : "-") + " reset_hint=" + (t.resetHintVisible ? "1" : "0") + " digit_w=" + digits + " colon_w=" + colon
				// 観戦中のHUD(hud/SpectateHudText)。観戦でなければ plate=none・boost_visible=1。名前は ASCII の識別名(bot5 など)。
				// 2026-12-15(段階3): 下の中央の札は横一列の帯に置き換えた。spectate_plate は帯があれば band(以前の follow / ball は無い)、
				// spectate_team / spectate_bot は映している車(真上の絵・置き場所では -)、spectate_arrows / spectate_guide は常に 0 / none(もう出さない)。
				// 帯: spectate_band=並び(bot1:b,bot2:o,director,autocam。選んでいる札に *)、spectate_selected=選んでいる札の識別名、
				// spectate_device=keyboard|pad(キーの表記)、spectate_digits=札の下の数字キーを出すか、spectate_lbrb=両端の LB・RB を出すか。
				+ " spectate_banner=" + (sp.bannerVisible ? "1" : "0") + " spectate_plate=" + (sp.bandVisible ? "band" : "none")
				+ " spectate_team=" + (sp.shownTeam == 0 ? "blue" : (sp.shownTeam == 1 ? "orange" : "-"))
				+ " spectate_bot=" + (sp.shownBotNumber > 0 ? "bot" + std::to_string(sp.shownBotNumber) : std::string("-"))
				+ " spectate_arrows=0 spectate_guide=none"
				+ " boost_visible=" + (sbSnapshot.boostVisible ? "1" : "0")
				// 時計の種類(2026-12-06、⑦。training/regulation/zero_wait/overtime)と、オーバータイムの時計の「+」の幅(時間の大きさ)。clock と mode は上のとおり(オーバータイムは "+0:12"・"OVERTIME")。
				+ " clock_kind=" + Scoreboard::ClockKindName(t.clockKind) + " plus_w=" + plusW
				+ " spectate_band=" + SpectateHudText::BandText(sp) + " spectate_selected=" + SpectateHudText::SelectedId(sp)
				+ " spectate_device=" + (sp.bannerVisible ? (sp.keyboard ? "keyboard" : "pad") : "-") + " spectate_digits=" + (sp.showDigits ? "1" : "0") + " spectate_lbrb=" + (sp.showLbRb ? "1" : "0")
				// トレーニングのリセットのキーアイコン(2026-12-15、段階4。キーボードの表記は R、コントローラーは BACK。出していなければ -)。
				+ " reset_keys=" + (t.resetHintVisible ? std::string(t.resetKey) : std::string("-")) + " input_device=" + (sbSnapshot.inputDevice == 1 ? "pad" : "keyboard");
	}

	// GET_HUD_OVERLAY -- ⑦の「画面に重ねて出す表示」の内容(検証用。読み取りだけ。--rpcでも許可)。ArenaScene の中だけ(それ以外は ERR not_arena_scene)。
	// HUD の要素と同じ純粋関数(hud/KickoffCountdownText など)を、ArenaScene::MakeHudSnapshot の値で呼ぶ(ヘッドレスは描画しないので、出している内容はこの結果で確かめる)。
	// 今はキックオフのカウントダウンだけ: kickoff_text=3|2|1|GO|none、kickoff_scale(大きさの倍率)、kickoff_alpha(不透明度)、kickoff_phase(その文字が出てからの秒)、
	// 元の値の kickoff_active=0|1・kickoff_remaining(残り秒)・kickoff_go_age(GO からの秒。-1=なし)。リプレイの表示(A)・名札(B)の値はこの後ろへ足していく。
	if (cmd == "GET_HUD_OVERLAY") {
		ArenaScene* ovScene = dynamic_cast<ArenaScene*>(SceneManager::GetCurrentScene());
		if (!ovScene) {
			return "ERR not_arena_scene";
		}
		const HudSnapshot ov = ovScene->MakeHudSnapshot();
		const KickoffCountdownText::Content kc = KickoffCountdownText::Build(ov);
		char kickText[8];
		KickoffCountdownText::RpcText(kc, kickText, static_cast<int>(sizeof(kickText)));
		char buf[256];
		std::snprintf(buf, sizeof(buf), "OK kickoff_text=%s kickoff_scale=%.4f kickoff_alpha=%.4f kickoff_phase=%.4f kickoff_active=%d kickoff_remaining=%.4f kickoff_go_age=%.4f",
			kickText, kc.scale, kc.alpha, kc.phase, ov.kickoffActive ? 1 : 0, ov.kickoffRemaining, ov.kickoffGoAge);
		std::string out(buf);
		// リプレイ中の画面(⑦の A。hud/ReplayHudText・hud/HudVisibility)。replay_hud=0|1(リプレイの表示を出しているか)、replay_plate=none|player|team、
		// replay_team=blue|orange|-(札の色)、replay_name=you|bot1…|team_blue|team_orange|-(ASCII の識別名)、replay_clock=M:SS(リプレイ中でなければ -)、replay_kmh、
		// replay_fade=画面全体の黒の不透明度(リプレイの前後の暗転。リプレイ中でなくても値が出る)、hidden=隠している HUD の要素(scoreboard,boost,spectate / none)、
		// 元の値の celebration_active・celebration_remaining・replay_pending・kickoff_after_replay・kickoff_elapsed・replay_elapsed・replay_length。
		const ReplayHudText::Content rc = ReplayHudText::Build(ov);
		char rb[512];
		std::snprintf(rb, sizeof(rb), " replay_hud=%d replay_plate=%s replay_team=%s replay_name=%s replay_clock=%s replay_kmh=%d replay_fade=%.4f hidden=%s"
			" celebration_active=%d celebration_remaining=%.4f replay_pending=%d kickoff_after_replay=%d kickoff_elapsed=%.4f replay_elapsed=%.4f replay_length=%.4f",
			rc.visible ? 1 : 0, ReplayHudText::PlateName(rc.plate), ReplayHudText::TeamId(rc.team), ReplayHudText::NameId(rc).c_str(),
			rc.visible ? rc.clock.c_str() : "-", rc.visible ? rc.kmh : 0, rc.fade, HudVisibility::HiddenList(ov).c_str(),
			ov.goalCelebrationActive ? 1 : 0, ov.goalCelebrationRemaining, ov.replayPending ? 1 : 0, ov.kickoffAfterReplay ? 1 : 0, ov.kickoffElapsed,
			ov.replayElapsed, ov.replayLength);
		out += rb;
		// 車の上の名札(⑦の B。hud/NameTagText)。tag_camera=0|1(カメラの行列があるか。ヘッドレスは0=画面の位置は求めない)、tag_count、tag_drawn(描く数)、
		// 車ごとに tag<スロット>=team:blue|orange,name:you|bot1…,eligible:0|1(出す規則),screen:0|1(カメラの前で画面の中),drawn:0|1,
		// ndc:<x>/<y>(正規化した画面の座標)・virt:<x>/<y>(仮想座標)・dist・scale・alpha(カメラの行列があるときだけ。無ければ -)。
		// 2026-11-24: 全体に tag_occlusion=depth|none(名札を奥行きで欠けさせているか。シーンの奥行きを読む口が無い設定・ヘッドレスは none)・tag_depth_bias(カメラ側へ寄せる量[m])・
		// tag_ball=0|1(ボールの画面上の円を求めたか。撮影の検査のための値で、名札の描き方には使わない)・tag_ball_virt=<x>/<y>・tag_ball_r(仮想px)・tag_ball_dist[m]、
		// 車ごとに dalpha(距離だけの濃さ。alpha と同じ)・zdepth(名札の奥行き=カメラ側へ寄せた点のハードウェアの深度)・plate:<左>/<上>/<右>/<下>。
		// (ボールに重なったら濃さを下げる規則の bover・bnear・bhide は、奥行きで欠けさせる見え方に置き換えたのでやめた。)
		// HUD と同じく、カメラの行列があるとき(描画している --rpc)だけ、Hud2D の画面の座標の変換と名前の幅を渡す。
		NameTagText::Layout ntLayout;
		const bool ntUseLayout = ov.cameraValid;
		if (ntUseLayout) {
			ntLayout.ndcToVirtual = &Hud2D::NdcToVirtual;
			const int n = std::min(ov.nameTagCarCount, static_cast<int>(HudSnapshot::kMaxNameTagCars));
			for (int i = 0; i < n; ++i) {
				const std::string name = HudNames::SlotName(ov.nameTagCars[i].slot, ov.spectate);
				ntLayout.textWidth[i] = name.empty() ? 0.0f : Hud2D::MeasureString(name.c_str(), Ui::Theme::kNameTagTextSize, true).x;
			}
		}
		const NameTagText::Content nt = NameTagText::Build(ov, ntUseLayout ? &ntLayout : nullptr);
		char tb[200];
		std::snprintf(tb, sizeof(tb), " tag_camera=%d tag_count=%d tag_drawn=%d tag_occlusion=%s tag_depth_bias=%.3f tag_ball=%d", nt.cameraValid ? 1 : 0, nt.count, nt.drawCount,
			Hud2D::IsDepthOcclusionAvailable() ? "depth" : "none", NameTagText::DepthBias(), nt.ballOnScreen ? 1 : 0);
		out += tb;
		if (nt.ballOnScreen) {
			std::snprintf(tb, sizeof(tb), " tag_ball_virt=%.1f/%.1f tag_ball_r=%.2f tag_ball_dist=%.3f", nt.ballCenter.x, nt.ballCenter.y, nt.ballRadius, nt.ballDistance);
		} else {
			std::snprintf(tb, sizeof(tb), " tag_ball_virt=- tag_ball_r=- tag_ball_dist=-");
		}
		out += tb;
		for (int i = 0; i < nt.count; ++i) {
			const NameTagText::Tag& t = nt.tags[i];
			std::snprintf(tb, sizeof(tb), " tag%d=team:%s,name:%s,eligible:%d,screen:%d,drawn:%d", t.slot, ReplayHudText::TeamId(t.team),
				HudNames::SlotRpcName(t.slot, nt.spectate).c_str(), t.eligible ? 1 : 0, t.onScreen ? 1 : 0, t.drawn ? 1 : 0);
			out += tb;
			if (nt.cameraValid) {
				const Vector2 v = Hud2D::NdcToVirtual(t.ndc);
				std::snprintf(tb, sizeof(tb), ",ndc:%.4f/%.4f,virt:%.1f/%.1f,dist:%.3f,scale:%.4f,alpha:%.4f", t.ndc.x, t.ndc.y, v.x, v.y, t.distance, t.scale, t.alpha);
				out += tb;
				std::snprintf(tb, sizeof(tb), ",dalpha:%.4f,zdepth:%.6f", t.distanceAlpha, t.depthNdc);
				out += tb;
				if (t.hasPlate) {
					std::snprintf(tb, sizeof(tb), ",plate:%.1f/%.1f/%.1f/%.1f", t.plateMin.x, t.plateMin.y, t.plateMax.x, t.plateMax.y);
				} else {
					std::snprintf(tb, sizeof(tb), ",plate:-");
				}
			} else {
				std::snprintf(tb, sizeof(tb), ",ndc:-,virt:-,dist:-,scale:-,alpha:-,dalpha:-,zdepth:-,plate:-");
			}
			out += tb;
		}
		// オーバータイムの告知(⑦。2026-12-06。hud/OvertimeBannerText。HUD と同じ関数)。ot_banner=0|1、ot_banner_scale・ot_banner_alpha・ot_banner_phase
		// (カウントダウン中は出てからの秒、GO の後は GO からの秒)・ot_banner_fade=0|1(GO の後の消えている途中)、元の値の match_overtime・match_ot_seconds・match_zero_wait。
		const OvertimeBannerText::Content ob = OvertimeBannerText::Build(ov);
		std::snprintf(tb, sizeof(tb), " ot_banner=%d ot_banner_scale=%.4f ot_banner_alpha=%.4f ot_banner_phase=%.4f ot_banner_fade=%d match_overtime=%d match_ot_seconds=%.4f match_zero_wait=%d",
			ob.visible ? 1 : 0, ob.scale, ob.alpha, ob.phase, ob.fadingOut ? 1 : 0, ov.matchOvertime ? 1 : 0, ov.matchOvertimeSeconds, ov.matchZeroWait ? 1 : 0);
		out += tb;
		// リプレイを飛ばすキーアイコンの名前(2026-12-15、段階4。今のジャンプの割り当て。キーボードの表記はジャンプのキー、コントローラーは Xbox のジャンプのボタン)。リプレイ中でなくても今の値を返す(リプレイ中の表示は同じ値)。
		out += std::string(" replay_skip_key=") + ov.replaySkipKey + " input_device=" + (ov.inputDevice == 1 ? "pad" : "keyboard");
		return out;
	}

	// GET_MENU_STAGE -- メニューの背景(gameplay/MenuStage)の状態(検証用。読み取りだけ。--rpcでも許可)。
	// exists=資源が作られているか、created/released=作った・解放した回数(出入りで増えないこと)、draws、settings_reloads、screen(0=title 1=select 2=vsbot_setup 3=result)、
	// (段階③) brightness=直近の Draw で掛けた明るさの倍率(1=掛けていない。タイトルの起動演出の暗いアリーナだけ)、title_intro=タイトルの起動演出の上書きがあるか。
	// screen_switches、create_ms=最初の作成のCPU時間、switch_draw_ms=画面が替わった最初のDrawのCPU時間、draw_ms/max_draw_ms=描画命令の発行のCPU時間(GPU時間ではない)。ヘッドレスはdrawを呼ばないので0。
	// SET_MENU_STAGE [screen=0..4] [cam=x,y,z] [look=x,y,z] [fov=] [car=x,y,z] [yaw=] [show_car=0|1] [reset=1]
	//   -- メニューの背景の画面のプリセット(MenuStageParams。Debug の調整パネル「Menu Stage」と同じ値)を、その場で変える(構図の計測・テスト用。
	//   保存しない。reset=1 で定数へ戻す。screen を省くと 1=select)。応答は今の値。--rpcでも許可。
	if (cmd == "SET_MENU_STAGE") {
		const int si = std::atoi(FindKV(tokens, "screen", "1").c_str());
		if (si < 0 || si >= MenuStage::kScreenCount) return "ERR bad_screen";
		const MenuStage::Screen scr = static_cast<MenuStage::Screen>(si);
		if (FindKV(tokens, "reset", "") == "1") MenuStage::Get().ResetLivePreset(scr);
		MenuStageParams::Preset pr = MenuStage::Get().GetLivePreset(scr);
		const auto read3 = [&](const char* key, float* out) {
			const std::string v = FindKV(tokens, key, "");
			if (v.empty()) return true;
			float a = 0, b = 0, c = 0;
			if (sscanf_s(v.c_str(), "%f,%f,%f", &a, &b, &c) != 3) return false;
			out[0] = a; out[1] = b; out[2] = c;
			return true;
		};
		if (!read3("cam", pr.camPos)) return "ERR bad_cam";
		if (!read3("look", pr.camLookAt)) return "ERR bad_look";
		if (!read3("car", pr.carPos)) return "ERR bad_car";
		const std::string fov = FindKV(tokens, "fov", "");
		if (!fov.empty()) pr.fovHorizontal = static_cast<float>(std::atof(fov.c_str()));
		const std::string yaw = FindKV(tokens, "yaw", "");
		if (!yaw.empty()) pr.carYaw = static_cast<float>(std::atof(yaw.c_str()));
		const std::string sc = FindKV(tokens, "show_car", "");
		if (sc == "0") pr.showCar = false; else if (sc == "1") pr.showCar = true; else if (!sc.empty()) return "ERR bad_show_car";
		MenuStage::Get().SetLivePreset(scr, pr);
		char buf[512];
		std::snprintf(buf, sizeof(buf), "OK screen=%d cam=%.4f,%.4f,%.4f look=%.4f,%.4f,%.4f fov=%.3f show_car=%d car=%.4f,%.4f,%.4f yaw=%.4f",
			si, pr.camPos[0], pr.camPos[1], pr.camPos[2], pr.camLookAt[0], pr.camLookAt[1], pr.camLookAt[2], pr.fovHorizontal, pr.showCar ? 1 : 0,
			pr.carPos[0], pr.carPos[1], pr.carPos[2], pr.carYaw);
		return buf;
	}

	// (段階⑤、2026-12-08) 末尾に、タイトル → セレクトの切り替わりの動き: transition=none|ui|glide、trans_t=押してから(最初のセレクトの描画から)の経過[s]、
	// trans_remaining=終わるまでの残り[s]、trans_ui_alpha=セレクトの UI の不透明度、trans_glide_u=寄りの進み具合(0=カット直後 1=セレクトの位置)、
	// trans_brightness=暗さの倍率、trans_starts/finished/cancelled=始めた・最後まで流れた・途中で終えた回数。
	// cam_pos/cam_look/cam_fov=直近の Draw のカメラ(切り替わりの検査用)。
	// (2026-12-14、タイトルの背景のボット戦の段階③) trans_frozen_draws=UI が先に出る間に背景の試合の止めた絵を描いた回数、bg_releases=切り替わりの
	// 後で背景を片付けた回数、bg_release_ms=片付けそのものの時間、bg_release_frame_ms=片付けたフレームの長さ(次の Draw の始まりまで)、
	// flow_max_frame_ms=切り替わりの間の Draw の間隔の最大。
	if (cmd == "GET_MENU_STAGE") {
		const MenuStage::Stats s = MenuStage::GetStats();
		const MenuStage::FlowStats f = MenuStage::Get().GetFlowStats();
		const Vector3 cp = MenuStage::Get().CameraPosition();
		const Vector3 cl = MenuStage::Get().LastCameraLook();
		const MenuStage::FadeStats fs = MenuStage::Get().GetFadeStats();
		const MenuFlow::FadeParams& fpar = MenuFlow::GetFade();
		std::string nm = (s.screen >= 0) ? std::string(MenuStage::ScreenName(static_cast<MenuStage::Screen>(s.screen)) ? MenuStage::ScreenName(static_cast<MenuStage::Screen>(s.screen)) : "-") : std::string("-");
		for (char& ch : nm) { if (ch == ' ') ch = '_'; }
		char buf[2000];
		std::snprintf(buf, sizeof(buf),
			"OK exists=%d created=%d released=%d draws=%d settings_reloads=%d screen=%d screen_switches=%d create_ms=%.2f switch_draw_ms=%.3f draw_ms=%.3f max_draw_ms=%.3f brightness=%.4f title_intro=%d"
			" transition=%s trans_t=%.4f trans_remaining=%.4f trans_ui_alpha=%.4f trans_glide_u=%.4f trans_brightness=%.4f trans_starts=%d trans_finished=%d trans_cancelled=%d"
			" cam_pos=%.4f,%.4f,%.4f cam_look=%.4f,%.4f,%.4f cam_fov=%.3f"
			" trans_frozen_draws=%d bg_releases=%d bg_release_ms=%.3f bg_release_frame_ms=%.3f flow_max_frame_ms=%.3f"
			" trans_kind=%s ret_starts=%d ret_finished=%d ret_cancelled=%d ret_enabled=%d"
			" fade=%s fade_screen=%d fade_t=%.4f fade_ui=%.4f fade_bg=%.4f fade_starts=%d fade_finished=%d fade_cancelled=%d fade_enabled=%d"
			" name_enabled=%d name_size=%.2f name_alpha=%.3f name_draws=%d name_drawn_size=%.2f name_box=%.1f,%.1f,%.1f,%.1f name=%s cam_up=%.5f,%.5f,%.5f",
			s.exists ? 1 : 0, s.created, s.released, s.draws, s.settingsReloads, s.screen, s.screenSwitches, s.createMs, s.lastSwitchDrawMs, s.lastDrawMs, s.maxDrawMs,
			MenuStage::Get().LastBrightness(), MenuStage::Get().TitleIntroActive() ? 1 : 0,
			MenuFlow::PhaseName(static_cast<MenuFlow::Phase>(f.phase)), f.time, f.remaining, f.uiAlpha, f.glideU, f.brightness, f.starts, f.finished, f.cancelled,
			cp.x, cp.y, cp.z, cl.x, cl.y, cl.z, MenuStage::Get().LastCameraFov(),
			f.frozenDraws, f.bgReleases, f.bgReleaseMs, f.bgReleaseFrameMs, f.flowMaxFrameMs,
			(f.active && f.kind == 1) ? "return" : (f.active ? "title" : "none"), f.retStarts, f.retFinished, f.retCancelled, MenuFlow::GetReturn().enabled ? 1 : 0,
			fs.active ? "active" : "none", fs.screen, fs.time, fs.uiAlpha, fs.backdropAlpha, fs.starts, fs.finished, fs.cancelled, fpar.enabled ? 1 : 0,
			fpar.nameEnabled ? 1 : 0, fpar.nameSize, fpar.nameAlpha, fs.nameDraws, fs.nameSize, fs.nameX0, fs.nameY0, fs.nameX1, fs.nameY1, nm.c_str(),
			MenuStage::Get().LastCameraUp().x, MenuStage::Get().LastCameraUp().y, MenuStage::Get().LastCameraUp().z);
		return buf;
	}
	// GET_SELECT_ORBIT -- the Select camera orbit (2026-12-16, stage 3 = D; read only, allowed in --rpc, any scene): live, identity, yaw / pitch / base_pitch [deg],
	//   idle [s], needs_release (the right stick is ignored until released), auto (rotated by itself last update), blocked (last update), updates / resets / orbit_draws,
	//   rstick_injected, drag / drag_starts (the empty-area drag of the current menu screen), enabled and the 8 SelectOrbit values.
	// MENU_ORBIT_CALC [yaw=] [pitch=] -- the camera for that orbit with the live Select preset (pos, look, car_dist, elev [deg], up, roll [deg],
	//   car_ndc = the car's centre on the screen at 16:9 (2026-12-16: the same as untouched at every pitch / yaw), look_dist).
	// MENU_ORBIT_SELFTEST -- self test of the orbit (default values; MenuFlow::OrbitSelfTest).
	if (cmd == "GET_SELECT_ORBIT" || cmd == "MENU_ORBIT_CALC" || cmd == "MENU_ORBIT_SELFTEST") {
		const MenuStageParams::Preset sel = MenuStage::Get().SelectFramed();	// (2026-12-16) the Select preset as drawn (SelectFraming applied)
		if (cmd == "MENU_ORBIT_SELFTEST") {
			return MenuFlow::OrbitSelfTest(sel);
		}
		if (cmd == "MENU_ORBIT_CALC") {
			const float base = MenuFlow::OrbitBasePitchDeg(sel);
			const float yaw = FindKVFloat(tokens, "yaw", 0.0f);
			const float pitch = FindKV(tokens, "pitch", "").empty() ? base : FindKVFloat(tokens, "pitch", base);
			Vector3 pos, look, up;
			MenuFlow::OrbitPose(sel, yaw, pitch, pos, look, up);
			const Vector3 car(sel.carPos[0], sel.carPos[1], sel.carPos[2]);
			const Vector3 o = pos - car;
			// car_ndc: the car's centre on the screen (16:9, the preset's horizontal FOV); roll: the camera's tilt [deg] (0 = the right axis is level).
			float nx = 0.0f, ny = 0.0f;
			MenuFlow::OrbitProjectNdc(pos, look, up, sel.fovHorizontal, 16.0f / 9.0f, car, nx, ny);
			Vector3 fw = look - pos;
			fw.Normalize();
			Vector3 rt = up.Cross(fw);
			rt.Normalize();
			char b4[560];
			std::snprintf(b4, sizeof(b4), "OK yaw=%.3f pitch=%.3f base_pitch=%.4f pos=%.4f,%.4f,%.4f look=%.4f,%.4f,%.4f car_dist=%.4f elev=%.3f up=%.5f,%.5f,%.5f roll=%.3f car_ndc=%.5f,%.5f look_dist=%.4f",
				yaw, pitch, base, pos.x, pos.y, pos.z, look.x, look.y, look.z, o.Length(), std::atan2(o.y, std::sqrt(o.x * o.x + o.z * o.z)) * 57.29578f,
				up.x, up.y, up.z, std::asin(std::clamp(rt.y, -1.0f, 1.0f)) * 57.29578f, nx, ny, (look - pos).Length());
			return b4;
		}
		const MenuStage::OrbitStats os = MenuStage::Get().GetOrbitStats();
		const MenuFlow::OrbitParams& op = MenuFlow::GetOrbit();
		int dragging = 0, dragStarts = 0;
		if (Menu::IMenuScene* ms = dynamic_cast<Menu::IMenuScene*>(SceneManager::GetCurrentScene())) {
			dragging = ms->GetScreenMenu().Dragging() ? 1 : 0;
			dragStarts = ms->GetScreenMenu().DragStarts();
		}
		char b5[700];
		std::snprintf(b5, sizeof(b5), "OK live=%d identity=%d yaw=%.4f pitch=%.4f base_pitch=%.4f idle=%.4f needs_release=%d auto=%d blocked=%d updates=%d resets=%d orbit_draws=%d rstick_injected=%d drag=%d drag_starts=%d"
			" enabled=%d stick_speed=%.2f mouse_speed=%.3f pitch_min=%.2f pitch_max=%.2f auto_rotate=%d auto_delay=%.2f auto_speed=%.2f",
			os.live ? 1 : 0, os.identity ? 1 : 0, os.yawDeg, os.pitchDeg, os.basePitchDeg, os.idle, os.stickNeedsRelease ? 1 : 0, os.autoRotating ? 1 : 0, os.lastBlocked ? 1 : 0,
			os.updates, os.resets, os.orbitDraws, Menu::RightStickInjected() ? 1 : 0, dragging, dragStarts,
			op.enabled ? 1 : 0, op.stickSpeed, op.mouseSpeed, op.pitchMin, op.pitchMax, op.autoRotate ? 1 : 0, op.autoDelay, op.autoSpeed);
		return b5;
	}
	// MENU_FADE_CALC [t=<seconds>] -- screen-enter fade (2026-12-16, stage 2 = E) values at t with the current MenuScreenFade values (any scene, allowed in --rpc, no GPU):
	//   ui=UI alpha, bg=dark navy alpha over the 3D, done, total, enabled.
	// MENU_FADE_SELFTEST -- self test of the fade (default values; MenuFlow::FadeSelfTest).
	// SET_MENU_FADE [name_color=r,g,b|off] [name_alpha=<0-1>|auto] -- test only, not saved: the big faint screen name's colour / alpha (to find it in captures).
	if (cmd == "MENU_FADE_CALC" || cmd == "MENU_FADE_SELFTEST" || cmd == "SET_MENU_FADE") {
		if (cmd == "MENU_FADE_SELFTEST") {
			return MenuFlow::FadeSelfTest();
		}
		if (cmd == "SET_MENU_FADE") {
			static bool colOn = false; static float cr = 1.0f, cg = 1.0f, cb = 1.0f, na = -1.0f;
			const std::string col = FindKV(tokens, "name_color", "");
			if (col == "off") { colOn = false; }
			else if (!col.empty()) {
				float c[3] = { 0.0f, 0.0f, 0.0f };
				if (sscanf_s(col.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3) return "ERR bad_color";
				colOn = true; cr = std::clamp(c[0], 0.0f, 1.0f); cg = std::clamp(c[1], 0.0f, 1.0f); cb = std::clamp(c[2], 0.0f, 1.0f);
			}
			const std::string al = FindKV(tokens, "name_alpha", "");
			if (al == "auto") { na = -1.0f; }
			else if (!al.empty()) { na = std::clamp(std::strtof(al.c_str(), nullptr), 0.0f, 1.0f); }
			MenuStage::Get().SetNameTestOverride(colOn, cr, cg, cb, na);
			char b2[160];
			std::snprintf(b2, sizeof(b2), "OK name_color=%s name_alpha=%.3f", colOn ? "on" : "off", na);
			return b2;
		}
		const MenuFlow::FadeParams& fp = MenuFlow::GetFade();
		const double t = FindKVFloat(tokens, "t", 0.0f);
		const MenuFlow::FadeState st = MenuFlow::FadeAt(fp, t);
		char b3[200];
		std::snprintf(b3, sizeof(b3), "OK t=%.4f ui=%.4f bg=%.4f done=%d total=%.4f enabled=%d", t, st.uiAlpha, st.backdropAlpha, st.done ? 1 : 0, MenuFlow::FadeTotalSeconds(fp), fp.enabled ? 1 : 0);
		return b3;
	}
	// MENU_RETURN_CALC [t=<秒>] -- セレクトへ戻るときの寄り(2026-12-16、⑥の段階1)の計算だけ(どのシーンでも。--rpc でも許可。GPU なし)。
	//   今の MenuReturn の値と今のセレクトのプリセットで、t 秒の絵を返す: phase(glide|none)・u・remaining・pos・look・fov、
	//   start_pos / start_look(t=0 の絵)、preset_pos / preset_look、car_dist(水平の距離)、cam_h、orbit_deg(セレクトの位置からの方位の差)、glide・enabled。
	// MENU_RETURN_SELFTEST -- 寄りの計算の自己検査(既定値の組で。MenuFlow::ReturnSelfTest)。
	// SELECT_FRAMING [scale=<1..2.5>] [shift=<-0.2..0.05>] -- the Select framing (shift = SelectFraming/CarShiftX, the car moved sideways on the screen) (2026-12-16; any scene, allowed in --rpc). scale= sets SelectFraming/DistanceScale now (clamped
	//   to 1..2.5; not saved: SAVE_SETTINGS group=Menu or the ImGui "save" writes it). Returns scale, the live preset (preset_pos / preset_look), the framed one
	//   (pos / look), car_dist (from the car to the camera, 3D) for both, car_ndc (the car's centre at 16:9 with world up), car_elev (the camera seen from the car
	//   [deg]), view_elev (the look direction [deg]) and fov.
	// MENU_FRAMING_SELFTEST -- self test of the framing (MenuFlow::FramingSelfTest with the live Select preset).
	if (cmd == "SELECT_FRAMING" || cmd == "MENU_FRAMING_SELFTEST") {
		const MenuStageParams::Preset live = MenuStage::Get().GetLivePreset(MenuStage::Screen::Select);
		if (cmd == "MENU_FRAMING_SELFTEST") {
			return MenuFlow::FramingSelfTest(live);
		}
		const std::string sv = FindKV(tokens, "scale", "");
		if (!sv.empty()) {
			const float k = static_cast<float>(std::atof(sv.c_str()));
			if (!(k >= 1.0f && k <= 2.5f)) return "ERR scale_out_of_range_1_2.5";
			MenuFlow::GetFraming().distanceScale = k;
		}
		const std::string shv = FindKV(tokens, "shift", "");
		if (!shv.empty()) {
			const float sx = static_cast<float>(std::atof(shv.c_str()));
			if (!(sx >= -0.2f && sx <= 0.05f)) return "ERR shift_out_of_range_-0.2_0.05";
			MenuFlow::GetFraming().carShiftX = sx;
		}
		const float k = MenuFlow::GetFraming().distanceScale;
		const MenuStageParams::Preset fr = MenuStage::Get().SelectFramed();
		const Vector3 car(fr.carPos[0], fr.carPos[1], fr.carPos[2]);
		const Vector3 c(fr.camPos[0], fr.camPos[1], fr.camPos[2]), l(fr.camLookAt[0], fr.camLookAt[1], fr.camLookAt[2]);
		const Vector3 c0(live.camPos[0], live.camPos[1], live.camPos[2]);
		float nx = 0.0f, ny = 0.0f;
		MenuFlow::OrbitProjectNdc(c, l, Vector3(0.0f, 1.0f, 0.0f), fr.fovHorizontal, 16.0f / 9.0f, car, nx, ny);
		const Vector3 o = c - car, v = l - c;
		char bf[700];
		std::snprintf(bf, sizeof(bf), "OK scale=%.4f shift=%.4f pos=%.4f,%.4f,%.4f look=%.4f,%.4f,%.4f preset_pos=%.4f,%.4f,%.4f preset_look=%.4f,%.4f,%.4f car_dist=%.4f preset_car_dist=%.4f"
			" car_ndc=%.5f,%.5f car_elev=%.4f view_elev=%.4f fov=%.3f",
			k, MenuFlow::GetFraming().carShiftX, c.x, c.y, c.z, l.x, l.y, l.z, live.camPos[0], live.camPos[1], live.camPos[2], live.camLookAt[0], live.camLookAt[1], live.camLookAt[2],
			o.Length(), (c0 - car).Length(), nx, ny, std::atan2(o.y, std::sqrt(o.x * o.x + o.z * o.z)) * 57.29578f,
			std::atan2(v.y, std::sqrt(v.x * v.x + v.z * v.z)) * 57.29578f, fr.fovHorizontal);
		return bf;
	}	if (cmd == "MENU_RETURN_CALC" || cmd == "MENU_RETURN_SELFTEST") {
		const MenuStageParams::Preset sel = MenuStage::Get().GetLivePreset(MenuStage::Screen::Select);
		if (cmd == "MENU_RETURN_SELFTEST") {
			return MenuFlow::ReturnSelfTest(sel);
		}
		const MenuFlow::ReturnParams& rp = MenuFlow::GetReturn();
		const double t = FindKVFloat(tokens, "t", 0.0f);
		const MenuStageParams::Preset fr = MenuStage::Get().SelectFramed();	// (2026-12-16) where the glide ends (SelectFraming applied; the start stays from sel)
		const MenuFlow::Pose q = MenuFlow::ComputeReturn(rp, t, sel, fr);
		Vector3 sp, sl;
		MenuFlow::ReturnStartPose(rp, sel, sp, sl);
		const float cx = sel.carPos[0], cz = sel.carPos[2];
		const float dx = q.pos.x - cx, dz = q.pos.z - cz;
		const float az = std::atan2(dx, dz), az0 = std::atan2(sel.camPos[0] - cx, sel.camPos[2] - cz);
		float dAz = (az - az0) * 180.0f / 3.14159265f;
		while (dAz > 180.0f) dAz -= 360.0f;
		while (dAz < -180.0f) dAz += 360.0f;
		char buf[900];
		std::snprintf(buf, sizeof(buf),
			"OK t=%.4f phase=%s u=%.5f remaining=%.4f pos=%.4f,%.4f,%.4f look=%.4f,%.4f,%.4f fov=%.3f start_pos=%.4f,%.4f,%.4f start_look=%.4f,%.4f,%.4f"
			" preset_pos=%.4f,%.4f,%.4f preset_look=%.4f,%.4f,%.4f car_dist=%.4f cam_h=%.4f orbit_deg=%.3f glide=%.3f enabled=%d",
			t, MenuFlow::PhaseName(q.phase), q.glideU, q.remaining, q.pos.x, q.pos.y, q.pos.z, q.look.x, q.look.y, q.look.z, q.fov,
			sp.x, sp.y, sp.z, sl.x, sl.y, sl.z, fr.camPos[0], fr.camPos[1], fr.camPos[2], fr.camLookAt[0], fr.camLookAt[1], fr.camLookAt[2],
			std::sqrt(dx * dx + dz * dz), q.pos.y, dAz, rp.glide, rp.enabled ? 1 : 0);
		return buf;
	}

	// SET_ARENA_DECO [enabled=0|1] [pattern=0|1|2] [band=0|1] [band_lights=0|1] [rim=0|1] [beams=0|1]
	//   -- 壁・天井の装飾(gameplay/ArenaDecoParams)をその場で切り替える(計測・撮影用。ファイルには保存しない。ImGui の「保存」を押すと
	//   その値が ArenaDeco.ini に書かれる点は ImGui で変えたときと同じ)。応答は GET_ARENA_DECO と同じ。--rpcでも許可。
	// GET_ARENA_DECO -- 装飾の設定と描画の統計(検証用。読み取りだけ。シーンに依存しない。--rpcでも許可)。
	//   gpu_created=GPU 資源を作った回数(ヘッドレスは draw を呼ばないので0のまま)、opaque_draws/light_draws=柱・梁/線・光を実際に描いた回数、
	//   rim/band_lights/beams=作った形の数(柱は 2026-11-27 に削除)、instances=直前のフレームに描いた板の数。
	if (cmd == "SET_ARENA_DECO") {
		ArenaDecoParams& dp = ArenaDecoParams::Get();
		const auto readFlag = [&](const char* key, bool& out) {
			const std::string v = FindKV(tokens, key, "");
			if (v == "0") { out = false; return true; }
			if (v == "1") { out = true; return true; }
			return v.empty();
		};
		if (!readFlag("enabled", dp.enabled)) return "ERR bad_enabled";
		if (!readFlag("band", dp.bandEnabled)) return "ERR bad_band";
		if (!readFlag("band_lights", dp.bandLightsEnabled)) return "ERR bad_band_lights";
		if (!readFlag("rim", dp.rimEnabled)) return "ERR bad_rim";
		if (!readFlag("beams", dp.beamsEnabled)) return "ERR bad_beams";
		const std::string pat = FindKV(tokens, "pattern", "");
		if (pat == "0" || pat == "1" || pat == "2") dp.glassPattern = std::atoi(pat.c_str());
		else if (!pat.empty()) return "ERR bad_pattern";
	}
	if (cmd == "GET_ARENA_DECO" || cmd == "SET_ARENA_DECO") {
		const ArenaDecoParams& dp = ArenaDecoParams::Get();
		const ArenaDeco::Stats s = ArenaDeco::GetStats();
		char buf[512];
		std::snprintf(buf, sizeof(buf),
			"OK enabled=%d pattern=%d band=%d band_lights=%d rim=%d beams=%d gpu_created=%d released=%d failed=%d "
			"opaque_draws=%d light_draws=%d rebuilds=%d rim_segments=%d band_light_count=%d beam_count=%d instances=%d",
			dp.enabled ? 1 : 0, dp.glassPattern, dp.bandEnabled ? 1 : 0, dp.bandLightsEnabled ? 1 : 0, dp.rimEnabled ? 1 : 0,
			dp.beamsEnabled ? 1 : 0, s.gpuCreated, s.released, s.failed ? 1 : 0,
			s.opaqueDraws, s.lightDraws, s.rebuilds, s.rimSegments, s.bandLights, s.beams, s.lastInstances);
		return buf;
	}

	// ---- 客席の観客(gameplay/Crowd。2026-11-30。どれもシーンに依存しない。--rpcでも許可) ----
	// SET_CROWD [enabled=0|1] [color=r,g,b|off] [fault=none|nodraw|swap|nodecay|nogoal|noreset|pause|nocheer] [reset=1]
	//   -- その場で変える(計測・撮影・テスト用。ファイルには保存しない。ImGui の「保存」を押すと enabled は Crowd.ini に書かれる点は ImGui と同じ)。
	//   color は全員をその色(光なし)で描く一時の上書き(撮影のテストで画素を数える)。fault=nodraw は描いたことにして描かない、
	//   swap など(CrowdMood::Fault)は盛り上がり度の計算をわざと間違える(テストが FAIL を出せることの確認用)。reset=1 は盛り上がり度を平常に戻す。
	//   応答は GET_CROWD と同じ。
	// GET_CROWD -- 設定・描画の統計・今の盛り上がり度(読み取りだけ)。ヘッドレスは draw を呼ばないので gpu_created=0・reader=-1 のまま。
	if (cmd == "SET_CROWD") {
		CrowdParams& cp = CrowdParams::Get();
		Crowd& crowd = Crowd::Get();
		const std::string en = FindKV(tokens, "enabled", "");
		if (en == "0" || en == "1") cp.enabled = (en == "1");
		else if (!en.empty()) return "ERR bad_enabled";
		const std::string col = FindKV(tokens, "color", "");
		if (col == "off") {
			crowd.Debug().colorOverride = false;
		} else if (!col.empty()) {
			float r = 0, g = 0, b = 0;
			if (sscanf_s(col.c_str(), "%f,%f,%f", &r, &g, &b) != 3) return "ERR bad_color";
			crowd.Debug().colorOverride = true;
			crowd.Debug().color[0] = r; crowd.Debug().color[1] = g; crowd.Debug().color[2] = b;
		}
		const std::string fault = FindKV(tokens, "fault", "");
		if (fault == "nodraw") {
			crowd.Debug().noDraw = true;
		} else if (!fault.empty()) {
			CrowdMood::Fault f;
			if (!CrowdMood::ParseFault(fault.c_str(), f)) return "ERR bad_fault";
			crowd.Mood().SetFault(f);
			if (f == CrowdMood::Fault::None) crowd.Debug().noDraw = false;
		}
		if (FindKV(tokens, "reset", "") == "1") crowd.Mood().Reset();
	}
	if (cmd == "GET_CROWD" || cmd == "SET_CROWD") {
		const CrowdParams& cp = CrowdParams::Get();
		const Crowd& crowd = Crowd::Get();
		const Crowd::Stats s = crowd.GetStats();
		const CrowdMood& m = crowd.Mood();
		const CrowdMood::Stats& ms = m.GetStats();
		char buf[1024];
		std::snprintf(buf, sizeof(buf),
			"OK enabled=%d people=%d gpu_created=%d released=%d failed=%d draws=%d draw_calls=%d idle_draws=%d rebuilds=%d a2c=%d "
			"reader=%d popped=%u clock=%.3f level=%.4f/%.4f/%.4f energy=%.4f/%.4f/%.4f drawn_level=%.4f/%.4f/%.4f "
			"goals=%u replay_goals=%u big_hits=%u kickoff_gos=%u resets=%u last_goal_team=%d fault=%s nodraw=%d color_override=%d cheer_serial=%u cheer_volume=%.3f loudest=%.4f",
			cp.enabled ? 1 : 0, s.people, s.gpuCreated, s.released, s.failed ? 1 : 0, s.draws, s.drawCalls, s.idleDraws, s.rebuilds, s.a2c ? 1 : 0,
			s.reader, s.eventsPopped, s.clock, m.Level(0), m.Level(1), m.Level(2), m.Energy(0), m.Energy(1), m.Energy(2),
			s.drawnLevel[0], s.drawnLevel[1], s.drawnLevel[2],
			ms.goals, ms.replayGoals, ms.bigHits, ms.kickoffGos, ms.resets, ms.lastGoalTeam, CrowdMood::FaultName(m.GetFault()),
			crowd.Debug().noDraw ? 1 : 0, crowd.Debug().colorOverride ? 1 : 0, m.CheerSerial(), m.CheerVolume(), crowd.LoudestLevel());
		return buf;
	}

	// ---- 落ち影(system/ShadowMap。2026-12-01。どれもシーンに依存しない。--rpcでも許可) ----
	// SET_SHADOW [quality=0|1|2|3] [pcf=0|1] [bias=<整数>|auto] [color=r,g,b|off] [fault=none|nodraw|nobind] [casters=default]
	//   -- その場で変える(計測・撮影・テスト用。ファイルには保存しない)。quality は設定画面のグラフィックのタブ「影」と同じ値(RenderSettings::SetShadowQuality。保存しない。
	//   保存まで確かめるときは SET_SETTING id=gfx_shadow value=N を使う)。
	//   pcf=0 は授業の方式(point の比較1回・PCF なし)。Debug ビルドだけ(Release は ERR debug_build_only。pcf=1 は既定なので Release でも受ける)。
	//   color は影の部分をその色で塗る(撮影のテストで画素を数える)。fault=nodraw は影を落とすものを描かない、nobind は床がシャドウマップを結ばない
	//   (テストが FAIL を出せることの確認用)。casters は default(車とボール)だけ。応答は GET_SHADOW と同じ。
	// GET_SHADOW -- 設定・統計・光源の範囲(読み取りだけ)。ヘッドレスは draw を呼ばないので gpu_created=0・passes=0 のまま。
	//   末尾の shadow_quality は今の設定の値(quality と同じ)、saved_quality は settings/Render.ini の ShadowQuality の行の値(行が無ければ -1)。
	if (cmd == "SET_SHADOW") {
		ShadowMap::EnsureSettingsLoaded();
		ShadowMap& sm = ShadowMap::Get();
		const std::string q = FindKV(tokens, "quality", "");
		if (q == "0" || q == "1" || q == "2" || q == "3") RenderSettings::SetShadowQuality(std::atoi(q.c_str()));
		else if (!q.empty()) return "ERR bad_quality";
		const std::string pcf = FindKV(tokens, "pcf", "");
		if (pcf == "0" || pcf == "1") {
#ifdef _DEBUG
			ShadowMap::Tools().pcfOff = (pcf == "0");
#else
			if (pcf == "0") return "ERR debug_build_only";
#endif
		} else if (!pcf.empty()) {
			return "ERR bad_pcf";
		}
		const std::string bias = FindKV(tokens, "bias", "");
		if (bias == "auto") sm.Debug().biasOverride = -1;
		else if (!bias.empty()) {
			const int b = std::atoi(bias.c_str());
			if (b < 0 || b > 100000) return "ERR bad_bias";
			sm.Debug().biasOverride = b;
		}
		const std::string col = FindKV(tokens, "color", "");
		if (col == "off") {
			sm.Debug().colorOn = false;
		} else if (!col.empty()) {
			float r = 0, g = 0, b = 0;
			if (sscanf_s(col.c_str(), "%f,%f,%f", &r, &g, &b) != 3) return "ERR bad_color";
			sm.Debug().colorOn = true;
			sm.Debug().color[0] = r; sm.Debug().color[1] = g; sm.Debug().color[2] = b;
		}
		const std::string fault = FindKV(tokens, "fault", "");
		if (fault == "none") { sm.Debug().noDraw = false; sm.Debug().noBind = false; }
		else if (fault == "nodraw") sm.Debug().noDraw = true;
		else if (fault == "nobind") sm.Debug().noBind = true;
		else if (!fault.empty()) return "ERR bad_fault";
		const std::string casters = FindKV(tokens, "casters", "");
		if (!casters.empty() && casters != "default") return "ERR bad_casters";
	}
	if (cmd == "GET_SHADOW" || cmd == "SET_SHADOW") {
		ShadowMap::EnsureSettingsLoaded();
		const ShadowMap& sm = ShadowMap::Get();
		const ShadowMap::Stats& s = sm.GetStats();
		const ShadowMap::Params& p = ShadowMap::Settings();
#ifdef _DEBUG
		const bool pcfOff = ShadowMap::Tools().pcfOff;
#else
		const bool pcfOff = false;
#endif
		const float spanX = s.lightValid ? s.light.maxX - s.light.minX : 0.0f;
		const float spanY = s.lightValid ? s.light.maxY - s.light.minY : 0.0f;
		const int quality = RenderSettings::GetShadowQuality();
		const int size = ShadowMap::SizeForQuality(quality);
		int savedQuality = -1;
		{
			std::map<std::string, std::string> saved;
			if (Tune::ReadValues("Render", saved)) {
				const auto it = saved.find("ShadowQuality");
				if (it != saved.end()) savedQuality = std::atoi(it->second.c_str());
			}
		}
		char buf[1024];
		std::snprintf(buf, sizeof(buf),
			"OK enabled=%d quality=%d size=%d pcf=%d taps=%d gpu_created=%d released=%d failed=%d passes=%d casters=%d caster_calls=%d receiver_binds=%d "
			"span=%.2fx%.2f depth_range=%.2f texel=%.4fx%.4f light_dir=%.4f,%.4f,%.4f "
			"margin=%.2f bias=%d slope=%.2f normal_offset=%.3f strength=%.2f "
			"color=%d nodraw=%d nobind=%d shadow_quality=%d saved_quality=%d",
			sm.Enabled() ? 1 : 0, quality, size, pcfOff ? 0 : 1, (!pcfOff && quality >= 2) ? 9 : 1,
			s.gpuCreated, s.released, s.failed ? 1 : 0, s.passes, s.lastCasters, s.lastCasterCalls, s.receiverBinds,
			spanX, spanY, s.lightValid ? s.light.farZ - s.light.nearZ : 0.0f, size > 0 ? spanX / size : 0.0f, size > 0 ? spanY / size : 0.0f,
			s.light.dir.x, s.light.dir.y, s.light.dir.z,
			p.rangeMargin, (sm.Debug().biasOverride >= 0) ? sm.Debug().biasOverride : p.depthBias, p.slopeBias, p.normalOffset, p.strength,
			sm.Debug().colorOn ? 1 : 0, sm.Debug().noDraw ? 1 : 0, sm.Debug().noBind ? 1 : 0, quality, savedQuality);
		return buf;
	}
	// SHADOW_SELFTEST -- 光源の行列の CPU だけの自己検査(ボールの位置から影の中心を求め、同じ UV・ボールより奥・水平のずれ=高さ/tan(仰角) などを比べる)。
	if (cmd == "SHADOW_SELFTEST") {
		return ShadowMap::SelfTest();
	}

	// CROWD_SIM script=<出来事@秒,...> [seconds=10] [dt=0.0153846] [sample=0.5] [pause=<開始>-<終わり>] [fault=<CrowdMood の fault>]
	//   -- 盛り上がり度(CrowdMood)だけを、新しい実体で固定 dt で動かして、sample 秒ごとの値を返す(GPU・シーン・出来事の読み手を使わない純粋な計算)。
	//   値は今の CrowdParams を使う。出来事: goal0 / goal1(GoalScored team=0/1)、goalx(team=-1)、replay0 / replay1(ReplayGoalBurst)、
	//   hit<速さ>(BallHit strength)、go(KickoffGo)、reset(MatchReset)、start(MatchStart)、kickoff(KickoffStart。反応しない)。
	//   pause の間は dt=0 で進める(ポーズ中と同じ。時刻だけ進む)。応答: samples=時刻:青/オレンジ/どちらでもない;... と最後の統計。
	if (cmd == "CROWD_SIM") {
		const std::string script = FindKV(tokens, "script", "");
		const double seconds = std::atof(FindKV(tokens, "seconds", "10").c_str());
		const double dt = std::atof(FindKV(tokens, "dt", "0.0153846").c_str());
		const double sample = std::atof(FindKV(tokens, "sample", "0.5").c_str());
		double pauseA = -1.0, pauseB = -1.0;
		const std::string pause = FindKV(tokens, "pause", "");
		if (!pause.empty() && sscanf_s(pause.c_str(), "%lf-%lf", &pauseA, &pauseB) != 2) return "ERR bad_pause";
		if (!(seconds > 0.0 && seconds <= 120.0) || !(dt > 0.0 && dt <= 0.1) || !(sample > 0.0)) return "ERR bad_range";
		CrowdMood::Fault fault = CrowdMood::Fault::None;
		const std::string faultText = FindKV(tokens, "fault", "none");
		if (!CrowdMood::ParseFault(faultText.c_str(), fault)) return "ERR bad_fault";

		struct SimEvent { double t; GameEvents::Event e; };
		std::vector<SimEvent> events;
		size_t pos = 0;
		while (pos < script.size()) {
			size_t comma = script.find(',', pos);
			if (comma == std::string::npos) comma = script.size();
			const std::string item = script.substr(pos, comma - pos);
			pos = comma + 1;
			if (item.empty()) continue;
			const size_t at = item.find('@');
			if (at == std::string::npos) return "ERR bad_script_item";
			const std::string name = item.substr(0, at);
			SimEvent se;
			se.t = std::atof(item.substr(at + 1).c_str());
			using T = GameEvents::Type;
			if (name == "goal0" || name == "goal1" || name == "goalx") { se.e.type = T::GoalScored; se.e.team = name == "goal0" ? 0 : (name == "goal1" ? 1 : -1); se.e.value = 1; }
			else if (name == "replay0" || name == "replay1") { se.e.type = T::ReplayGoalBurst; se.e.team = name == "replay0" ? 0 : 1; }
			else if (name.rfind("hit", 0) == 0) { se.e.type = T::BallHit; se.e.strength = static_cast<float>(std::atof(name.substr(3).c_str())); }
			else if (name == "go") se.e.type = T::KickoffGo;
			else if (name == "reset") se.e.type = T::MatchReset;
			else if (name == "start") se.e.type = T::MatchStart;
			else if (name == "kickoff") se.e.type = T::KickoffStart;
			else if (name == "post") { se.e.type = T::GoalPostHit; se.e.slot = -1; se.e.strength = 10.0f; }	// ball hit the goal frame (2026-12-01)
			else if (name == "carpost") { se.e.type = T::GoalPostHit; se.e.slot = 0; se.e.strength = 10.0f; }	// a car hit the goal frame (no crowd reaction)
			else return "ERR bad_event_name";
			events.push_back(se);
		}
		std::sort(events.begin(), events.end(), [](const SimEvent& a, const SimEvent& b) { return a.t < b.t; });

		CrowdMood mood;
		mood.SetFault(fault);
		CrowdMood::Settings settings = CrowdMood::Settings::FromParams(CrowdParams::Get());
		// post_hit=<0-1>: override PostHitExcitement for this simulation only (not saved; 2026-12-01).
		const std::string postHitText = FindKV(tokens, "post_hit", "");
		if (!postHitText.empty()) settings.postHit = std::clamp(static_cast<float>(std::atof(postHitText.c_str())), 0.0f, 1.0f);
		std::string out = "OK samples=";
		char item[200];
		size_t next = 0;
		double nextSample = 0.0;
		const int frames = static_cast<int>(seconds / dt + 0.5);
		for (int f = 0; f <= frames; ++f) {
			const double t = f * dt;
			while (next < events.size() && events[next].t <= t + 1e-9) {
				mood.OnEvent(events[next].e, settings);
				++next;
			}
			if (t + 1e-9 >= nextSample) {
				// 時刻は sample の刻み(その刻み以上の最初のフレームの値)。テストが刻みの時刻で引けるように。
				std::snprintf(item, sizeof(item), "%.2f:%.4f/%.4f/%.4f;", nextSample, mood.Level(0), mood.Level(1), mood.Level(2));
				out += item;
				nextSample += sample;
			}
			const bool paused = (pauseA >= 0.0 && t >= pauseA && t < pauseB);
			mood.Advance(paused ? 0.0f : static_cast<float>(dt), settings);
		}
		const CrowdMood::Stats& ms = mood.GetStats();
		std::snprintf(item, sizeof(item), " goals=%u replay_goals=%u big_hits=%u kickoff_gos=%u resets=%u fault=%s cheers=%u cheer_volume=%.3f post_hits=%u post_hit=%.3f",
			ms.goals, ms.replayGoals, ms.bigHits, ms.kickoffGos, ms.resets, CrowdMood::FaultName(fault), mood.CheerSerial(), mood.CheerVolume(), ms.postHits, settings.postHit);
		out += item;
		return out;
	}

	// CROWD_LAYOUT [spacing=] [rows=] [empty=] [tiers=] [goal_depth=8.8] -- 人の並び(Crowd::BuildLayout)を、背景の既定の寸法と今の CrowdParams で作って
	//   数と範囲を返す(GPU を使わない純粋な計算。指定した値はこの計算だけの一時の値で、設定は変えない)。
	//   off_tier=段の上面に立っていない人の数、inside=最初の段より内側にいる人の数(どちらも0のはず)、team=青/オレンジ/どちらでもないの人数。
	if (cmd == "CROWD_LAYOUT") {
		ArenaBackdrop backdrop;	// 既定の寸法(GPU 資源は Draw まで作られない)
		CrowdParams p = CrowdParams::Get();
		const std::string sp = FindKV(tokens, "spacing", "");
		if (!sp.empty()) p.spacing = static_cast<float>(std::atof(sp.c_str()));
		const std::string rows = FindKV(tokens, "rows", "");
		if (!rows.empty()) p.rowsPerTier = std::atoi(rows.c_str());
		const std::string empty = FindKV(tokens, "empty", "");
		if (!empty.empty()) p.emptySeatRatio = static_cast<float>(std::atof(empty.c_str()));
		const std::string tiers = FindKV(tokens, "tiers", "");
		if (!tiers.empty()) backdrop.StadiumTiers = std::atoi(tiers.c_str());
		const float goalDepth = static_cast<float>(std::atof(FindKV(tokens, "goal_depth", "8.8").c_str()));
		std::vector<Crowd::Person> people;
		const Crowd::LayoutStats st = Crowd::BuildLayout(Crowd::LayoutFromBackdrop(backdrop, goalDepth), p, people);
		char buf[512];
		std::snprintf(buf, sizeof(buf),
			"OK count=%d team=%d/%d/%d off_tier=%d inside=%d abs_x=%.3f-%.3f abs_z=%.3f-%.3f y=%.3f-%.3f tiers=%d rise=%.3f run=%.3f gap=%.3f",
			st.count, st.teamCount[0], st.teamCount[1], st.teamCount[2], st.offTier, st.insideStands,
			st.minAbsX, st.maxAbsX, st.minAbsZ, st.maxAbsZ, st.minY, st.maxY,
			backdrop.StadiumTiers, backdrop.StadiumTierRise, backdrop.StadiumTierRun, backdrop.StadiumGap);
		return buf;
	}

	// SET_BALL_MARKER [style=0|1] [range=<m>] [power=<p>] [dashed=0|1] [color=r,g,b|off] [only=all|outer|inner|disk] [fault=none|curve|height|disk|nodraw]
	//   (only=: 1つの要素だけを濃さ1で描く。fault=nodraw: 描いたことにして実際には描かない。どちらも撮影のテスト用で保存しない)
	//   -- ボールの高さが分かる床の目印(gameplay/BallMarker。2026-11-29)をその場で変える(計測・撮影・テスト用。ファイルには保存しない。
	//   ImGui の「保存」を押すと style/range/power/dashed は Ball.ini に書かれる点は ImGui で変えたときと同じ。color と fault は保存されない一時の上書き)。
	//   fault は大きさの計算をわざと間違える(テストが FAIL を出せることの確認用)。応答は BALL_MARKER_CALC の params 部分と同じ。--rpcでも許可。
	// BALL_MARKER_CALC h=<ボールの中心の高さ> [r=<ボールの半径。既定0.9175>] [ground=<床のY。既定0>]
	//   -- 今の設定で目印の大きさを計算して返す(GPU もシーンも使わない純粋な計算。読み取りだけ)。
	if (cmd == "SET_BALL_MARKER") {
		BallMarkerParams& mp = BallMarkerParams::Get();
		BallMarker::DebugOverrides& dbg = BallMarker::Debug();
		const std::string st = FindKV(tokens, "style", "");
		if (st == "0" || st == "1") mp.style = std::atoi(st.c_str());
		else if (!st.empty()) return "ERR bad_style";
		if (!FindKV(tokens, "range", "").empty()) mp.heightRange = FindKVFloat(tokens, "range", mp.heightRange);
		if (!FindKV(tokens, "power", "").empty()) mp.curvePower = FindKVFloat(tokens, "power", mp.curvePower);
		const std::string da = FindKV(tokens, "dashed", "");
		if (da == "0") mp.dashed = false;
		else if (da == "1") mp.dashed = true;
		else if (!da.empty()) return "ERR bad_dashed";
		const std::string col = FindKV(tokens, "color", "");
		if (col == "off") {
			dbg.colorOverride = false;
		} else if (!col.empty()) {
			float c[3] = {};
			if (sscanf_s(col.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3) return "ERR bad_color";
			dbg.colorOverride = true;
			dbg.color[0] = c[0]; dbg.color[1] = c[1]; dbg.color[2] = c[2];
		}
		const std::string ft = FindKV(tokens, "fault", "");
		if (ft == "none") dbg.fault = 0;
		else if (ft == "curve") dbg.fault = 1;
		else if (ft == "height") dbg.fault = 2;
		else if (ft == "disk") dbg.fault = 3;
		else if (ft == "nodraw") dbg.fault = 4;
		else if (!ft.empty()) return "ERR unknown_fault";
		const std::string on = FindKV(tokens, "only", "");
		if (on == "all") dbg.only = 0;
		else if (on == "outer") dbg.only = 1;
		else if (on == "inner") dbg.only = 2;
		else if (on == "disk") dbg.only = 3;
		else if (!on.empty()) return "ERR bad_only";
	}
	if (cmd == "SET_BALL_MARKER" || cmd == "BALL_MARKER_CALC") {
		std::string out = "OK " + BallMarkerParamsText();
		if (cmd == "BALL_MARKER_CALC") {
			if (FindKV(tokens, "h", "").empty()) return "ERR need_h";
			const BallMarkerShape s = BallMarker::ComputeShape(FindKVFloat(tokens, "h", 0.0f), FindKVFloat(tokens, "r", 0.9175f),
				FindKVFloat(tokens, "ground", 0.0f), BallMarkerParams::Get(), BallMarker::Debug().fault);
			out += " " + BallMarkerShapeText(s);
		}
		return out;
	}

	// ボールの輪郭(2026-12-02。hud/BallOutlineText・hud/elements/BallOutlineHud・system/BallOcclusion)。どれも --rpc でも許可。
	// GET_BALL_OUTLINE -- 読み取りだけ。判定のクエリの統計(gpu_created・failed・issued・resolved・dropped・skipped_busy・skipped_noball・pending・disc_px)、
	//   最新の結果(occ_valid・occ_visible=見えている割合・occ_passed・occ_total・occ_age)、HUD の最後の更新(hud_reason・hud_on_screen・hud_want・hud_hidden・
	//   hud_alpha・hud_center=x/y・hud_radius・hud_proj_radius[仮想px]・hud_updates・hud_draws・hud_show_starts・hud_hide_starts)、調整値・一時の値。
	//   ArenaScene の中なら、MakeHudSnapshot で純粋関数を呼んだ calc_reason(ヘッドレスは no_camera)も続ける。
	// SET_BALL_OUTLINE [color=r,g,b|off] [fault=none|noquery|nodraw] [reset=1] -- テスト用の一時の上書き(保存しない)。
	//   fault=noquery: クエリが使えないものとして扱う(結果は分からない=輪郭は出ない)。fault=nodraw: 出したことにして描かない。reset=1: 数を0に戻す。
	// BALL_OUTLINE_SELFTEST -- 純粋関数の自己検査(画面の大きさ・下限・判定・画面の外・カメラの後ろ・ゴール演出中・フェード)。
	if (cmd == "SET_BALL_OUTLINE") {
		BallOutlineText::DebugOverrides& dbg = BallOutlineText::Debug();
		const std::string col = FindKV(tokens, "color", "");
		if (col == "off") {
			dbg.colorOverride = false;
		} else if (!col.empty()) {
			float c[3] = {};
			if (sscanf_s(col.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3) return "ERR bad_color";
			dbg.colorOverride = true;
			dbg.color[0] = c[0]; dbg.color[1] = c[1]; dbg.color[2] = c[2];
		}
		const std::string ft = FindKV(tokens, "fault", "");
		if (ft == "none") { dbg.noDraw = false; BallOcclusion::SetFaultUnavailable(false); }
		else if (ft == "noquery") { dbg.noDraw = false; BallOcclusion::SetFaultUnavailable(true); }
		else if (ft == "nodraw") { dbg.noDraw = true; BallOcclusion::SetFaultUnavailable(false); }
		else if (!ft.empty()) return "ERR unknown_fault";
		if (FindKV(tokens, "reset", "") == "1") BallOutlineHud::ResetCounters();
		return "OK";
	}
	if (cmd == "BALL_OUTLINE_SELFTEST") {
		return "OK " + BallOutlineText::SelfTest();
	}
	if (cmd == "GET_BALL_OUTLINE") {
		const BallOcclusion::Stats& os = BallOcclusion::GetStats();
		const BallOcclusion::Result occ = BallOcclusion::Latest();
		const BallOutlineHud::Runtime& rt = BallOutlineHud::GetRuntime();
		const BallOutlineText::Params& p = BallOutlineText::GetParams();
		const BallOutlineText::DebugOverrides& dbg = BallOutlineText::Debug();
		char ob[1400];
		std::snprintf(ob, sizeof(ob),
			"OK gpu_created=%d failed=%d fault_noquery=%d issued=%lld resolved=%lld dropped=%lld skipped_busy=%lld skipped_noball=%lld pending=%d disc_px=%.2f"
			" occ_valid=%d occ_visible=%.4f occ_passed=%llu occ_total=%llu occ_age=%.4f"
			" hud_exists=%d hud_reason=%s hud_on_screen=%d hud_want=%d hud_hidden=%.4f hud_alpha=%.4f hud_center=%.2f/%.2f hud_radius=%.2f hud_proj_radius=%.2f"
			" hud_updates=%lld hud_draws=%lld hud_show_starts=%lld hud_hide_starts=%lld"
			" enabled=%d thickness=%.2f min_radius=%.2f fade_in=%.3f fade_out=%.3f hidden_ratio=%.3f opacity=%.3f color=%.3f,%.3f,%.3f"
			" range=%.3f color_override=%d nodraw=%d",
			os.created ? 1 : 0, os.failed ? 1 : 0, BallOcclusion::FaultUnavailable() ? 1 : 0, os.issued, os.resolved, os.dropped, os.skippedBusy, os.skippedNoBall, os.pending, os.lastDiscPixels,
			occ.valid ? 1 : 0, occ.visibleFraction, static_cast<unsigned long long>(occ.passed), static_cast<unsigned long long>(occ.total), occ.ageSeconds,
			rt.exists ? 1 : 0, BallOutlineText::ReasonName(rt.content.reason), rt.content.onScreen ? 1 : 0, rt.content.wantShow ? 1 : 0, rt.content.hiddenFraction, rt.alpha,
			rt.content.center.x, rt.content.center.y, rt.content.radius, rt.content.projectedRadius,
			rt.updates, rt.draws, rt.showStarts, rt.hideStarts,
			p.enabled ? 1 : 0, p.thickness, p.minRadius, p.fadeIn, p.fadeOut, p.hiddenRatio, p.opacity, p.color[0], p.color[1], p.color[2],
			BallOutlineText::kOcclusionRangeRatio, dbg.colorOverride ? 1 : 0, dbg.noDraw ? 1 : 0);
		std::string out(ob);
		if (ArenaScene* olScene = dynamic_cast<ArenaScene*>(SceneManager::GetCurrentScene())) {
			const HudSnapshot ols = olScene->MakeHudSnapshot();
			BallOutlineText::Layout layout;
			layout.ndcToVirtual = &Hud2D::NdcToVirtual;
			const BallOutlineText::Content cc = BallOutlineText::Build(ols, layout, p);
			char cb[160];
			std::snprintf(cb, sizeof(cb), " calc_reason=%s calc_ball_visible=%d snap_occ_valid=%d", BallOutlineText::ReasonName(cc.reason), ols.outlineBallVisible ? 1 : 0, ols.outlineOcclusionValid ? 1 : 0);
			out += cb;
		} else {
			out += " calc_reason=not_arena";
		}
		return out;
	}

	// GET_SCENE -- シーンの寿命の確認(検証用。読み取りだけ。シーンに依存しない)。
	// scene=今のシーン(title/select/arena/result/none)、arena_alive/arena_alive_peak=生きているArenaSceneの数と最大値、world_alive/world_alive_peak=生きている物理ワールドの数と最大値
	// (SceneManagerは同名シーンを新しいinit()の後に壊すので、再入場の瞬間は2になる)、bodies=今のアリーナの剛体の数(アリーナでなければ-1)、
	// fxsys_created/hud_exists/assist_exists=使い回される単一インスタンスが作られているか。
	if (cmd == "GET_SCENE") {
		IScene* cur = SceneManager::GetCurrentScene();
		const char* name = "none";
		int bodies = -1;
		if (dynamic_cast<ArenaScene*>(cur)) { name = "arena"; bodies = static_cast<ArenaScene*>(cur)->PhysicsBodyCount(); }
		else if (dynamic_cast<TitleScene*>(cur)) { name = "title"; }
		else if (dynamic_cast<SelectScene*>(cur)) { name = "select"; }
		else if (dynamic_cast<VsBotSetupScene*>(cur)) { name = "vsbot_setup"; }
		else if (dynamic_cast<GoalExplosionSelectScene*>(cur)) { name = "goalexp_select"; }
		else if (dynamic_cast<ResultScene*>(cur)) { name = "result"; }
		else if (dynamic_cast<LoadingScene*>(cur)) { name = "loading"; }
		char buf[640];
		std::snprintf(buf, sizeof(buf),
			"OK scene=%s arena_alive=%d arena_alive_peak=%d world_alive=%d world_alive_peak=%d bodies=%d fxsys_created=%d hud_exists=%d assist_exists=%d sound_paused=%d",
			name, ArenaScene::AliveCount(), ArenaScene::AlivePeak(), BulletPhysicsWorld::AliveCount(), BulletPhysicsWorld::AlivePeak(), bodies,
			EffectSystem::PeekStats().created ? 1 : 0, HudSystem::Exists() ? 1 : 0, AssistSystem::Exists() ? 1 : 0, Sound::IsPaused() ? 1 : 0);
		// 画面のメニュー(menu/ScreenMenu)がある画面(title/select/result)では、ページ・カーソルも続ける(詳細はGET_MENU)。quit_requested=ゲーム終了の要求の回数。
		{
			const size_t used = std::strlen(buf);
			Menu::IMenuScene* menuScene = dynamic_cast<Menu::IMenuScene*>(cur);
			std::snprintf(buf + used, sizeof(buf) - used, " menu_page=%s menu_cursor=%d menu_depth=%d quit_requested=%d team_size=%d play_style=%s",
				menuScene ? menuScene->GetScreenMenu().PageId() : "none",
				menuScene ? menuScene->GetScreenMenu().Cursor() : -1,
				menuScene ? menuScene->GetScreenMenu().Depth() : 0,
				Application::QuitRequestCount(),
				GameModeState::GetInstance().GetTeamSize(),
				GameModeState::GetInstance().GetPlayStyle() == VsBotPlayStyle::Spectate ? "spectate" : "play");
		}
		// 文字のアトラスの大きさ(2026-11-26。漢字を足したときの確認用。ヘッドレスでも焼くので読める)。
		{
			int aw = 0, ah = 0;
			Hud2D::GetFontAtlasSize(aw, ah);
			const size_t used = std::strlen(buf);
			std::snprintf(buf + used, sizeof(buf) - used, " hud_atlas=%dx%d", aw, ah);
		}
		// アリーナに入る前のロード画面(2026-11-28。scene/LoadingScreen)の段階: none / scene(LoadingScene) / hold・fadeout・fadein(ArenaScene の入場直後の待ち)。
		{
			const size_t used = std::strlen(buf);
			std::snprintf(buf + used, sizeof(buf) - used, " load_phase=%s", LoadingScreen::PhaseName(CurrentLoadPhase()));
		}
		return buf;
	}

	// GET_LOADING -- アリーナに入る前のロード画面の状態(検証用。読み取りだけ。--rpc でも許可)。forced=ヘッドレスでも出す強制、show=今メニューから入ると出るか、
	// phase=none/scene/hold/fadeout/fadein、elapsed=決定からの経過[秒]、heading=見出し(空白は_)、members=メンバー表の人数、hint=今のヒントの id、hint_index=1〜9、
	// history=出したヒントの履歴(古い順)、hold_draws=待ちの間にアリーナを描いた回数、first_hold_draw_ms / first_live_draw_ms=待ちの最初の1回・待ちの後の最初の1回の draw の CPU 時間。
	// GET_TITLE_BG -- タイトルの背景のボット戦(2026-12-13、段階④の①。gameplay/TitleBackdropMatch)の状態(読み取りだけ。--rpc でも許可。どのシーンでも答える)。
	//   alive・mode・作った/片付けた回数と時間・更新の時間(平均と最大[マイクロ秒])、共有の MatchState(match_*)・GameModeState(gm_*)・出来事の数の合計(evt_total)、
	//   持っていれば goals・kickoffs・celebration・kickoff_active・cars・bodies・ball・ball_vel と、車ごとの c<スロット>=チーム,x,y,z,向き,スロットル,ハンドル,ジャンプ,ブースト,パワースライド,eta:到達時間。
	// SET_TITLE_BG [mode=on|off|default] [seed=N|auto] [team=1|2|3|auto] [goal=1] -- mode と seed・team は保存しない上書き(プロセスの間)。mode を送ると、今タイトルなら作り直す
	//   (作る条件を満たさなければ片付ける)。goal=1 は検証用: 背景のボールをオレンジのゴールの中へ置く(次の更新でゴールになる。カウントダウン中・演出中は ERR)。
	// GET_SIM_STATE [target=arena|title_bg] (2026-12-14、タイトルの背景のボット戦の段階②。検証用・読み取りだけ):
	//   ArenaScene::DescribeSimState の1行(全車とボールの状態と車へ渡した入力をビット列で)。target=arena は今のシーンの ArenaScene、
	//   title_bg はタイトルの背景の ArenaScene(持っていなければ ERR)。
	if (cmd == "GET_SIM_STATE") {
		const std::string target = FindKV(tokens, "target", "arena");
		const ArenaScene* scene = nullptr;
		if (target == "arena") {
			scene = dynamic_cast<const ArenaScene*>(SceneManager::GetCurrentScene());
			if (!scene) return "ERR not_arena_scene";
		} else if (target == "title_bg") {
			scene = TitleBackdropMatch::Get().Scene();
			if (!scene) return "ERR no_title_backdrop";
		} else {
			return "ERR bad_target target=" + target;
		}
		return "OK target=" + target + " " + scene->DescribeSimState();
	}

	// TITLE_CAM_SELFTEST [fault=none|min_hold|max_hold|no_margin|shot_repeat|overview_late] (2026-12-14、段階④の④。検証用・GPU なし・どのシーンでも):
	//   ディレクターのカメラ(gameplay/DirectorCamera)に作った値を渡して規則を確かめる(寄りの絵の間隔・同じ車が続かない・GO のフレームに高い絵・
	//   OverviewSeconds・位置の式・アリーナの内側・最低/最長の表示時間・触った後・ドリブルで替えない・演出中に替えない・次のキックオフ)。
	//   fault= はわざと規則を壊して、検査が落ちることを確かめる。応答は OK fails=N のあとに1項目ずつ ## で区切る。
	if (cmd == "TITLE_CAM_SELFTEST") {
		const std::string ft = FindKV(tokens, "fault", "none");
		DirectorCamera::Fault fault = DirectorCamera::Fault::None;
		if (ft == "min_hold") fault = DirectorCamera::Fault::MinHold;
		else if (ft == "max_hold") fault = DirectorCamera::Fault::MaxHold;
		else if (ft == "no_margin") fault = DirectorCamera::Fault::NoMargin;
		else if (ft == "shot_repeat") fault = DirectorCamera::Fault::ShotRepeat;
		else if (ft == "overview_late") fault = DirectorCamera::Fault::OverviewLate;
		else if (ft != "none") return "ERR unknown_fault fault=" + ft;
		std::string report;
		const int fails = DirectorCamera::SelfTest(report, fault);
		for (char& ch : report) {
			if (ch == '\n') ch = '#';
		}
		char head[64];
		std::snprintf(head, sizeof(head), "OK fails=%d fault=%s ", fails, ft.c_str());
		return std::string(head) + report;
	}
	// AUTOCAM_SELFTEST [fault=none|min_hold|occlusion|no_limits|no_angle|pan|rail|goal_shot|fov] (2026-12-15、観戦カメラの段階2。検証用・GPU なし・どのシーンでも):
	//   オートカム(gameplay/AutoCamera)に作った値を渡して規則を確かめる(置き場所の式・キックオフはディレクターの部品・最初の置き場所・パンが行き過ぎない・
	//   見通し・距離の範囲・最長の表示時間と向きの差・視野角・レール・ゴールの寄りの絵・次のキックオフ)。fault= はわざと規則を壊して、検査が落ちることを確かめる。
	//   応答は OK fails=N のあとに1項目ずつ # で区切る。
	if (cmd == "AUTOCAM_SELFTEST") {
		const std::string ft = FindKV(tokens, "fault", "none");
		AutoCamera::Fault fault = AutoCamera::Fault::None;
		if (ft == "min_hold") fault = AutoCamera::Fault::MinHold;
		else if (ft == "occlusion") fault = AutoCamera::Fault::Occlusion;
		else if (ft == "no_limits") fault = AutoCamera::Fault::NoLimits;
		else if (ft == "no_angle") fault = AutoCamera::Fault::NoAngle;
		else if (ft == "pan") fault = AutoCamera::Fault::Pan;
		else if (ft == "rail") fault = AutoCamera::Fault::Rail;
		else if (ft == "goal_shot") fault = AutoCamera::Fault::GoalShot;
		else if (ft == "fov") fault = AutoCamera::Fault::Fov;
		else if (ft != "none") return "ERR unknown_fault fault=" + ft;
		std::string report;
		const int fails = AutoCamera::SelfTest(report, fault);
		for (char& ch : report) {
			if (ch == '\n') ch = '#';
		}
		char head[64];
		std::snprintf(head, sizeof(head), "OK fails=%d fault=%s ", fails, ft.c_str());
		return std::string(head) + report;
	}
	if (cmd == "GET_TITLE_BG" || cmd == "SET_TITLE_BG") {
		TitleScene* title = dynamic_cast<TitleScene*>(SceneManager::GetCurrentScene());
		TitleBackdropMatch& bg = TitleBackdropMatch::Get();
		if (cmd == "SET_TITLE_BG") {
			const std::string mode = FindKV(tokens, "mode", "");
			const std::string seed = FindKV(tokens, "seed", "");
			const std::string team = FindKV(tokens, "team", "");
			const std::string goal = FindKV(tokens, "goal", "");
			if (!mode.empty() && mode != "on" && mode != "off" && mode != "default") {
				return "ERR bad_mode mode=" + mode;
			}
			if (!team.empty() && team != "auto" && team != "1" && team != "2" && team != "3") {
				return "ERR bad_team team=" + team;
			}
			if (!seed.empty()) {
				if (seed == "auto") TitleBackdropMatch::SetSeedOverride(false, 0);
				else TitleBackdropMatch::SetSeedOverride(true, static_cast<uint32_t>(std::strtoul(seed.c_str(), nullptr, 10)));
			}
			if (!team.empty()) {
				TitleBackdropMatch::SetTeamSizeOverride(team == "auto" ? -1 : std::atoi(team.c_str()));
			}
			if (!mode.empty()) {
				TitleBackdropMatch::SetMode(mode == "on" ? TitleBackdropMatch::Mode::On : (mode == "off" ? TitleBackdropMatch::Mode::Off : TitleBackdropMatch::Mode::Default));
				if (title) {
					title->RestartBackdrop("rpc");
				} else {
					TitleBackdropMatch::ReleaseIfAlive("rpc");
				}
			}
			if (goal == "1") {
				ArenaScene* s = bg.Scene();
				if (!s || !bg.Started()) return "ERR no_title_backdrop";
				if (s->IsKickoffActive() || s->IsGoalCelebrationActive()) return "ERR backdrop_busy";
				s->DebugTeleport(false, Vector3(0.0f, 1.5f, 52.5f), 0.0f, 0.0f, 0.0f, 0);
				s->DebugSetBallVelocity(Vector3(0.0f, 0.0f, 8.0f));
			}
		}
		return bg.DescribeForRpc();
	}

	// GET_TITLE_INTRO -- タイトルの起動演出(scene/TitleIntro。2026-12-07)の状態(検証用。読み取りだけ。--rpc でも許可。どのシーンでも答える)。
	//   on_title=今タイトルか、mode=default/off/play(SET_TITLE_INTRO の上書き)、played_once=このプロセスで演出を始めたか、would_play=今タイトルに入ると演出を流すか、
	//   icon_tried/icon_loaded=アイコン画像を読もうとしたか・読めたか(仮の表示は 1/0)。タイトルでは続けて段階(phase=boot/preload/pre_black/icon_in/icon_hold/icon_out/
	//   post_black/arena/final)・時計(clock=wall/frame、time)・skipped・wait_release・lock_remaining・accepts_any・ignored・時間割の値など。
	// SET_TITLE_INTRO [mode=play|off|skip|default] [held=0|1|auto] -- mode=play: 上書きを Play にし、タイトルなら演出を最初から流し直す。mode=off: 上書きを Off にし、
	//   タイトルなら受け付けない時間なしの最後の状態にする。mode=skip: 「何かボタン」と同じく最後の状態へ飛ばす(タイトルだけ。上書きは変えない)。mode=default: 上書きをやめる。
	//   held=: 「何かボタン」を押し続けている状態の注入(ヘッドレスは実デバイスを読まないので。auto=注入をやめる)。どちらも保存しない。応答は GET_TITLE_INTRO と同じ。
	//   (段階③) stall_ms=N: 次の update で1回だけ N ミリ秒止める(フレームが止まった後、絵が音へ追いつくかの確認。タイトルだけ)。
	//   exp_seed=N: 起動演出の爆発の種類がランダムのときのタイトル専用の乱数の種(次に流す演出から。mode=play と一緒に送れば、その演出に効く)。
	//   GET の応答(段階③): clock_src=bgm/wall/frame・clock_reason・drop・song_start・icon_hold_used・arena_seconds・brightness・exp_minus_drop_ms(爆発を始めたフレームの時刻−サビの時刻)・
	//   exp_bgm_err_ms(そのフレームの BGM の再生位置−サビの位置)・exp_kind/exp_seed・stage_brightness(MenuStage が直近に掛けた倍率)・ball_*・cam_*。
	if (cmd == "GET_TITLE_INTRO" || cmd == "SET_TITLE_INTRO") {
		TitleScene* title = dynamic_cast<TitleScene*>(SceneManager::GetCurrentScene());
		if (cmd == "SET_TITLE_INTRO") {
			const std::string mode = FindKV(tokens, "mode", "");
			const std::string held = FindKV(tokens, "held", "");
			const std::string stall = FindKV(tokens, "stall_ms", "");
			const std::string expSeed = FindKV(tokens, "exp_seed", "");
			if (!mode.empty() && mode != "play" && mode != "off" && mode != "skip" && mode != "default") {
				return "ERR bad_mode mode=" + mode;
			}
			if (!held.empty() && held != "0" && held != "1" && held != "auto") {
				return "ERR bad_held held=" + held;
			}
			if ((mode == "skip" || !held.empty() || !stall.empty()) && !title) {
				return "ERR not_title_scene";
			}
			if (!expSeed.empty()) {
				TitleScene::SetExplosionSeed(static_cast<uint32_t>(std::strtoul(expSeed.c_str(), nullptr, 10)));
			}
			if (!stall.empty()) {
				title->Intro().RequestStall(std::clamp(std::atoi(stall.c_str()), 0, 2000));
			}
			if (mode == "play") {
				TitleIntro::SetMode(TitleIntro::Mode::Play);
				if (title) title->RestartIntro();
			} else if (mode == "off") {
				TitleIntro::SetMode(TitleIntro::Mode::Off);
				if (title) title->Intro().StopToStatic();
			} else if (mode == "default") {
				TitleIntro::SetMode(TitleIntro::Mode::Default);
			} else if (mode == "skip") {
				title->Intro().Skip();
			}
			if (!held.empty()) {
				title->Intro().SetInjectedHeld(held == "auto" ? -1 : (held == "1" ? 1 : 0));
			}
		}
		std::string out = std::string("OK on_title=") + (title ? "1" : "0") + " mode=" + TitleIntro::ModeName(TitleIntro::GetMode())
			+ " played_once=" + (TitleIntro::PlayedOnce() ? "1" : "0") + " would_play=" + (TitleIntro::ShouldPlayOnEnter() ? "1" : "0")
			+ " icon_tried=" + (Ui::IconTried() ? "1" : "0") + " icon_loaded=" + (Ui::IsIconLoaded() ? "1" : "0");
		if (title) {
			out += " " + title->Intro().DescribeForRpc();
			const TitleIntro::BallPose& b = title->LastBall();
			const TitleIntro::CameraPose& c = title->LastCamera();
			char extra[640];
			std::snprintf(extra, sizeof(extra), " exp_alive=%d planned_kind=%d warm_ms=%.1f seeks_issued=%d stage_intro=%d stage_brightness=%.4f ball_visible=%d ball_pos=%.3f,%.3f,%.3f ball_vel=%.3f,%.3f,%.3f cam_active=%d cam_blend=%.4f cam_pos=%.3f,%.3f,%.3f cam_look=%.3f,%.3f,%.3f cam_fov=%.2f",
				title->ExplosionAlive() ? 1 : 0, title->PlannedKind(), title->WarmMs(), title->SeeksIssued(), MenuStage::Get().TitleIntroActive() ? 1 : 0, MenuStage::Get().LastBrightness(),
				b.visible ? 1 : 0, b.position.x, b.position.y, b.position.z, b.velocity.x, b.velocity.y, b.velocity.z, c.active ? 1 : 0, c.blend, c.position.x, c.position.y, c.position.z,
				c.lookAt.x, c.lookAt.y, c.lookAt.z, c.fovHorizontal);
			out += extra;
		}
		// 点滅する文言(段階4。直前に入力した機械で替わる。key=PRESS ANY KEY、button=PRESS ANY BUTTON)。既存のキーの後ろに足した。
		out += std::string(" prompt=") + (std::string(TitleScene::PromptText()) == "PRESS ANY KEY" ? "key" : "button");
		return out;
	}

	// TITLE_INTRO_CALC drop=<秒> -- 起動演出の時間割(段階③)を、今の調整値(Menu.ini)と指定したサビの位置で計算するだけ(状態は変えない。--rpc でも許可。どのシーンでも)。
	//   応答: drop・icon_hold・arena_seconds・song_start・arena_start・logo_time・hold_shortened・song_delayed。
	if (cmd == "TITLE_INTRO_CALC") {
		const std::string drop = FindKV(tokens, "drop", "");
		if (drop.empty()) {
			return "ERR need_drop";
		}
		const TitleIntro::Schedule s = TitleIntro::ComputeSchedule(TitleIntro::GetParams(), std::atof(drop.c_str()));
		char buf[320];
		std::snprintf(buf, sizeof(buf), "OK drop=%.4f icon_hold=%.4f arena_seconds=%.4f song_start=%.4f arena_start=%.4f logo_time=%.4f hold_shortened=%d song_delayed=%d",
			s.drop, s.iconHold, s.arenaSeconds, s.songStart, s.arenaStart, s.logoTime, s.holdShortened ? 1 : 0, s.songDelayed ? 1 : 0);
		return buf;
	}

	if (cmd == "GET_LOADING") {
		return LoadingScreen::StatusText(CurrentLoadPhase());
	}

	// SET_LOADING [force=0|1] [seed=N] -- 検証用(--rpc でも許可。保存しない)。force=1: ヘッドレスでも、メニューの決定から入るときにロード画面を出す
	// (既定のヘッドレスは今までどおり直接 ArenaScene へ入る)。seed=: ヒントを選ぶ乱数の種。
	if (cmd == "SET_LOADING") {
		const std::string f = FindKV(tokens, "force", "");
		if (!f.empty()) {
			LoadingScreen::SetForced(f == "1");
		}
		const std::string seed = FindKV(tokens, "seed", "");
		if (!seed.empty()) {
			LoadingScreen::SetSeed(static_cast<uint32_t>(std::strtoul(seed.c_str(), nullptr, 10)));
		}
		return std::string("OK forced=") + (LoadingScreen::IsForced() ? "1" : "0") + " show=" + (LoadingScreen::ShouldShow() ? "1" : "0");
	}

	// GET_SHADER_CACHE -- シェーダーのコンパイル結果の使い回し(system/ShaderCache。2026-11-28)の状態(検証用。読み取りだけ。--rpc でも許可)。
	// entries=覚えている結果の数、lookups=探した回数、hits=覚えていた結果を返した回数、compiles=コンパイルして覚えた回数、failures=失敗(覚えない)、
	// invalidations=shader フォルダの更新日時・大きさが変わって全部捨てた回数、compile_ms / stamp_ms=コンパイル・フォルダの確かめの合計時間、
	// bytes=覚えているバイトコードの合計、flags_helper=CShader / dx11helper の経路のフラグ。e<N>=パス:プロファイル:フラグ:大きさ:SHA-256の先頭16文字:ヒット数:経路(helper/direct)。
	if (cmd == "GET_SHADER_CACHE") {
		return ShaderCache::StatusText();
	}

	// SHADER_CACHE_SELFTEST -- 覚えている結果を、置き換える前の経路でコンパイルし直した結果と比べる(--rpc でも許可)。
	// helper の結果は dx11helper の CompileShaderFromFile、direct の結果は同じ引数の D3DCompileFromFile と比べる。D3DCOMPILE_DEBUG を含むフラグは
	// 先頭の検査用のハッシュとデバッグ情報(SPDB)を除いて比べ、それ以外は全バイト。応答: checked=比べた数 same=一致 diff=不一致 fail=作り直せなかった bad=一覧。
	if (cmd == "SHADER_CACHE_SELFTEST") {
		return ShaderCache::SelfTestText();
	}

	// GET_MENU -- 画面のメニュー(タイトル・セレクト・リザルト)の状態(検証用。読み取りだけ。アリーナのポーズは GET_STATE の pause_* を使う)。
	// scene=title/select/result(メニューの無い画面はnone)、menu_page=今のページのid、menu_cursor=選択中の項目、menu_depth=ページの階層、
	// menu_items=項目数、menu_enabled=項目ごとの有効(1)/無効(0)を並べた文字列(例 1101)、menu_cursor_enabled=選択中の項目が有効か、
	// quit_requested=ゲーム終了の要求の回数。
	if (cmd == "GET_MENU") {
		Menu::IMenuScene* menuScene = dynamic_cast<Menu::IMenuScene*>(SceneManager::GetCurrentScene());
		if (!menuScene) {
			return "OK scene=none menu_page=none menu_cursor=-1 menu_depth=0 menu_items=0 menu_enabled=- menu_cursor_enabled=0 quit_requested=" + std::to_string(Application::QuitRequestCount());
		}
		Menu::ScreenMenu& screen = menuScene->GetScreenMenu();
		const Menu::MenuPage* page = screen.System().CurrentPage();
		std::string enabled;
		int items = 0;
		int cursorEnabled = 0;
		std::string values;		// 項目ごとの Choice の今の選択肢の番号(Choice でない項目は-1)。例 0,0,-1
		std::string choiceEnabled;	// 項目ごとの選択肢の有効(1)/無効(0)。項目は/で区切る(Choice でない項目は-)。例 100/10/-
		std::string chosen;		// 項目ごとの「選ばれている」(isChosen を持つ Button だけ 1/0。ほかは-)。VS ボット設定のモード用。例 -,1,0,-
		if (page) {
			items = static_cast<int>(page->items.size());
			for (const Menu::MenuItem& item : page->items) {
				enabled += item.IsEnabled() ? '1' : '0';
				if (!values.empty()) { values += ','; choiceEnabled += '/'; chosen += ','; }
				chosen += item.isChosen ? (item.IsChosen() ? "1" : "0") : "-";
				if (item.kind == Menu::ItemKind::Choice && item.getIndex) {
					values += std::to_string(item.getIndex());
					for (size_t k = 0; k < item.choices.size(); ++k) {
						choiceEnabled += item.IsChoiceEnabled(static_cast<int>(k)) ? '1' : '0';
					}
				} else {
					values += "-1";
					choiceEnabled += '-';
				}
			}
			if (screen.Cursor() >= 0 && screen.Cursor() < items) {
				cursorEnabled = page->items[screen.Cursor()].IsEnabled() ? 1 : 0;
			}
		}
		if (enabled.empty()) {
			enabled = "-";
		}
		if (chosen.empty()) {
			chosen = "-";
		}
		if (values.empty()) {
			values = "-";
			choiceEnabled = "-";
		}
		// menu_settings=settings page open, menu_tab=selected tab, menu_origin=page under it (the opener; none if no parent)
		const Menu::MenuPage* origin = screen.System().ParentPage();
		const bool settingsOpen = page && !page->tabs.empty();
		char buf[896];
		std::snprintf(buf, sizeof(buf), "OK scene=%s menu_page=%s menu_cursor=%d menu_depth=%d menu_items=%d menu_enabled=%s menu_cursor_enabled=%d quit_requested=%d menu_values=%s menu_choice_enabled=%s menu_chosen=%s menu_settings=%d menu_tab=%d menu_origin=%s menu_cell=%d menu_capture=%d menu_scroll=%d menu_hover_tab=%d",
			menuScene->GetScreenName(), screen.PageId(), screen.Cursor(), screen.Depth(), items, enabled.c_str(), cursorEnabled, Application::QuitRequestCount(), values.c_str(), choiceEnabled.c_str(), chosen.c_str(),
			settingsOpen ? 1 : 0, screen.System().Tab(), origin ? origin->id.c_str() : "none",
			screen.System().Cell(), screen.System().Capturing() ? screen.System().CaptureCell() : -1, screen.System().Scroll(), screen.HoverTab());
		return buf;
	}

	// GET_MENU_STICK -- メニューの左スティックの状態(2026-12-16。読み取りだけ。--rpc でも許可。どのシーンでも)。injected=RPC の値か、x / y=直近に読んだ値、
	// dir=今倒している向き・triggered=直近の更新で倒した向き(none|up|down|left|right)、press / release / margin=しきい値(定数)。
	if (cmd == "GET_MENU_STICK") {
		static const char* const kDirs[] = { "none", "up", "down", "left", "right" };
		const Menu::MenuStickInfo s = Menu::GetMenuStickInfo();
		char buf[256];
		std::snprintf(buf, sizeof(buf), "OK injected=%d x=%.3f y=%.3f dir=%s triggered=%s press=%.2f release=%.2f margin=%.2f",
			s.injected ? 1 : 0, s.x, s.y, kDirs[(s.dir >= 0 && s.dir <= 4) ? s.dir : 0], kDirs[(s.triggered >= 0 && s.triggered <= 4) ? s.triggered : 0],
			Menu::MenuStick::kPress, Menu::MenuStick::kRelease, Menu::MenuStick::kSwitchMargin);
		return buf;
	}
	// GET_MENU_REPEAT -- メニューの押し続けの繰り返しの数(2026-12-16。読み取りだけ。--rpc でも許可。どのシーンでも。数はプロセス全体の合計):
	// v_steps=上下の繰り返しで動いた回数、v_blocked=上下の繰り返しの時刻が来たが端で動かなかった回数、h_steps=設定のバーの左右の繰り返しで値が変わった回数、
	// hold_dir=直近に更新したメニューの上下の押し続けの向き(-1=上・+1=下・0=なし)、hold_time=その秒数、ui_select/ui_confirm/ui_back=画面操作の音を鳴らそうとした回数、
	// start / period=上下の繰り返しの定数[秒]。
	if (cmd == "GET_MENU_REPEAT") {
		const Menu::MenuSystem::RepeatStats& r = Menu::MenuSystem::GetRepeatStats();
		char buf[320];
		std::snprintf(buf, sizeof(buf), "OK v_steps=%d v_blocked=%d h_steps=%d hold_dir=%d hold_time=%.4f ui_select=%d ui_confirm=%d ui_back=%d start=%.3f period=%.3f",
			r.verticalSteps, r.verticalBlocked, r.horizontalSteps, r.lastHoldDir, r.lastHoldTime,
			Sound::UiRequestCount(Sound::UiSound::Select), Sound::UiRequestCount(Sound::UiSound::Confirm), Sound::UiRequestCount(Sound::UiSound::Back),
			Menu::MenuSystem::kVerticalRepeatStart, Menu::MenuSystem::kVerticalRepeatPeriod);
		return buf;
	}
	// SET_MENU menu=up|down|left|right|confirm|cancel|close|any [hover=N [choice=K] [click=1]] [click_guide=A|B|LB|RB] [rclick=1] [xbutton=1] -- 画面のメニューへ入力を1回だけ注入する(検証用。--rpcでも許可)。
	// click_guide=: ボタンガイドのそのボタンをクリックした(そのページのガイドに出ているボタンだけが効く)。rclick=1: 右クリック。xbutton=1: サイドボタン(どちらも B と同じ)。menu= を省いて、これらだけでも送れる。
	// 次の更新(ヘッドレスなら STEP 1)で、デバイスの代わりに使われる。メニューの無い画面は ERR not_a_menu_scene。
	if (cmd == "SET_MENU") {
		Menu::IMenuScene* menuScene = dynamic_cast<Menu::IMenuScene*>(SceneManager::GetCurrentScene());
		if (!menuScene) {
			return "ERR not_a_menu_scene";
		}
		Menu::MenuInput in;
		std::string err;
		const int stickParsed = ParseMenuStickToken(tokens, err);
		if (stickParsed < 0) {
			return err;
		}
		const int rstickParsed = ParseMenuRightStickToken(tokens, err);
		if (rstickParsed < 0) {
			return err;
		}
		const int parsed = ParseMenuInputTokens(tokens, in, err);
		if (parsed < 0) {
			return err;
		}
		if (parsed == 0) {
			if (stickParsed > 0) {
				return "OK stick=1";	// stick= だけ: 入力は注入しない(本物の集め方がスティックの値を読む)
			}
			if (rstickParsed > 0) {
				return "OK rstick=1";	// rstick= only: the right stick is read by SelectScene::update, no menu input injected
			}
			return "ERR bad_menu_command menu=";
		}
		menuScene->GetScreenMenu().InjectInput(in);
		return "OK";
	}

	// GET_SETTINGS [tab=N] -- 設定画面の行の値(段階5a。検証用。読み取りだけ。--rpcでも許可)。tab=0 カメラ・1 操作(キーの割り当ては GET_BINDINGS で見るので、ここは常に空)・2 サウンド・3 グラフィック(影。2026-12-01)・4 アシスト(ast_steerslow。2026-12-05)。省略は全部。
	// 行ごとに "id:今の値:既定値:最小:最大:刻み" を空白でなく ; で区切って rows= に並べる。dirty=未保存の変更があるか、save_count=実際に書いた回数、
	// revision_count=値が変わった回数、cam_rev=CameraSettings の番号。
	if (cmd == "GET_SETTINGS") {
		const int tabArg = static_cast<int>(FindKVFloat(tokens, "tab", -1.0f));
		std::string rows;
		for (int tab = 0; tab < Menu::SettingsStore::kTabCount; ++tab) {
			if (tabArg >= 0 && tab != tabArg) continue;
			const int n = Menu::SettingsStore::TabRowCount(tab);
			for (int i = 0; i < n; ++i) {
				const Menu::SettingsStore::Row row = Menu::SettingsStore::TabRow(tab, i);
				const Menu::SettingsStore::RowInfo& info = Menu::SettingsStore::Info(row);
				char b[160];
				std::snprintf(b, sizeof(b), "%s:%.4f:%.4f:%.4f:%.4f:%.4f", info.id, Menu::SettingsStore::Get(row), Menu::SettingsStore::Default(row), info.minValue, info.maxValue, info.step);
				if (!rows.empty()) rows += ';';
				rows += b;
			}
		}
		if (rows.empty()) rows = "-";
		char buf[1536];
		std::snprintf(buf, sizeof(buf), "OK tab=%d dirty=%d save_count=%d revision_count=%d cam_rev=%u rows=%s", tabArg, Menu::SettingsStore::Dirty() ? 1 : 0,
			Menu::SettingsStore::SaveCount(), Menu::SettingsStore::RevisionCount(), CameraSettings::Revision(), rows.c_str());
		return buf;
	}

	// SET_SETTING id=<cam_fov|cam_distance|cam_height|cam_angle|cam_stiffness|cam_swivel|snd_master|snd_bgm|snd_sfx|snd_ui|gfx_shadow|ast_steerslow> value=<値> -- 設定の行と同じ処理(範囲・刻みに丸めて反映し、変更ありの印を付ける)。
	// 検証用(--rpcでも許可)。応答は丸めた後の値と、値が変わったか。
	if (cmd == "SET_SETTING") {
		Menu::SettingsStore::Row row = Menu::SettingsStore::Row::CamFov;
		const std::string id = FindKV(tokens, "id", "");
		if (!Menu::SettingsStore::FromId(id.c_str(), row)) {
			return "ERR bad_setting_id id=" + id;
		}
		if (FindKV(tokens, "value", "").empty()) {
			return "ERR missing_value";
		}
		const bool changed = Menu::SettingsStore::Set(row, FindKVFloat(tokens, "value", 0.0f));
		char buf[160];
		std::snprintf(buf, sizeof(buf), "OK id=%s value=%.4f changed=%d", id.c_str(), Menu::SettingsStore::Get(row), changed ? 1 : 0);
		return buf;
	}

	// GET_BINDINGS -- キーの割り当て(設定の「操作」タブの行。段階5b。読み取りだけ。--rpcでも許可)。
	// rows= は "id:キーボードのDIK:Xboxのボタン(セルなしは-):重複のキーボード0/1:重複のXbox0/1" を ; で並べる。dirty=未保存、save_count=実際に書いた回数。
	if (cmd == "GET_BINDINGS") {
		std::string rows;
		for (int r = 0; r < InputBindingStore::kRowCount; ++r) {
			char b[128];
			const bool hasX = InputBindingStore::HasXboxCell(r);
			char xs[16];
			if (hasX) std::snprintf(xs, sizeof(xs), "%d", InputBindingStore::GetXbox(r)); else std::snprintf(xs, sizeof(xs), "-");
			std::snprintf(b, sizeof(b), "%s:%d:%s:%d:%d", InputBindingStore::Info(r).id, InputBindingStore::GetKey(r), xs,
				InputBindingStore::IsDuplicate(r, InputBindingStore::kCellKeyboard) ? 1 : 0,
				hasX && InputBindingStore::IsDuplicate(r, InputBindingStore::kCellXbox) ? 1 : 0);
			if (!rows.empty()) rows += ';';
			rows += b;
		}
		char buf[1536];
		std::snprintf(buf, sizeof(buf), "OK dirty=%d save_count=%d rows=%s", Menu::SettingsStore::Dirty() ? 1 : 0, Menu::SettingsStore::SaveCount(), rows.c_str());
		return buf;
	}

	// MENU_SELFTEST -- MenuSystem の拡張(Choice・選択肢ごとの無効・persistentRoot)の自己診断。シーンに依存しない。"OK pass=N fail=M ..."(--rpcでも許可)。
	// TOUCH_SELFTEST -- ボールの接触履歴の自己診断(まとめ方・別の件になる条件・リングバッファ・得点者の規則)。シーンに依存しない。"OK pass=N fail=M ..."(--rpcでも許可)。
	if (cmd == "TOUCH_SELFTEST") {
		std::string report;
		BallTouchHistory::SelfTest(report);
		return report;
	}

	if (cmd == "MENU_SELFTEST") {
		return Menu::RunSelfTest();
	}

	// NAMETAG_SELFTEST -- 車の上の名札の純粋関数(hud/NameTagText)の自己診断(名札の奥行き: 0〜1で距離の順に並ぶ、カメラ側へ寄せる量、カメラのすぐ近くでは距離の半分まで、
	// カメラの後ろ、自分の車に出さない、ボールが手前でも濃さは距離だけ、ボールの画面上の円は求める、寄せる量の範囲)。シーンに依存しない。"OK pass=N fail=M ..."(--rpcでも許可)。
	// 画素ごとの隠れ方(shader/nameTagPS.hlsl)は描画が要るので、実窓の撮影で確かめる。
	if (cmd == "NAMETAG_SELFTEST") {
		std::string report;
		NameTagText::SelfTest(report);
		return report;
	}

	// GOTO_SCENE scene=TitleScene|SelectScene|VsBotSetupScene|GoalExplosionSelectScene|ArenaScene|ResultScene [mode=Training|VsBot] [home=N away=N(ResultSceneだけ。得点を指定してから切り替える)] [ot=<秒>(ResultSceneだけ。オーバータイムで決着したことにする)] -- シーンを切り替える(検証用。--rpcと--headlessだけ。通常の起動ではRPCサーバーが無い)。
	// 本物の出口(アリーナのEscと試合終了)と同じ手順: アリーナにいるときは先にSound::ResetScene()、その後にSceneManager::SetCurrentScene()。「戻る」の音は鳴らさない。
	// mode=は、ArenaSceneへ入るときのモード(省略すると今のモードのまま。SelectSceneの決定と同じくGameModeStateへ書く)。
	if (cmd == "GOTO_SCENE") {
		const std::string to = FindKV(tokens, "scene", "");
		if (to != "TitleScene" && to != "SelectScene" && to != "ArenaScene" && to != "ResultScene" && to != "VsBotSetupScene" && to != "GoalExplosionSelectScene") {
			return "ERR bad_scene scene=" + to;
		}
		const std::string mode = FindKV(tokens, "mode", "");
		// home= / away= : リザルトの検証用に、得点を指定してから切り替える(ResultScene以外では ERR)。既存の StartNewMatch / AddHomeScore / AddAwayScore を呼ぶだけ。
		const std::string homeArg = FindKV(tokens, "home", "");
		const std::string awayArg = FindKV(tokens, "away", "");
		// ot=<秒>: オーバータイムで決着したことにする(⑦のリザルトの表示の検証用。2026-12-06。ResultScene だけ。home=/away= と同じく作った値。
		// MatchState::BeginOvertime の後に SetOvertimeSecondsForTest。試合の進行からは呼ばない)。
		const std::string otArg = FindKV(tokens, "ot", "");
		if (!homeArg.empty() || !awayArg.empty() || !otArg.empty()) {
			if (to != "ResultScene") {
				return "ERR score_args_need_ResultScene";
			}
			const int home = std::clamp(std::atoi(homeArg.c_str()), 0, 99);
			const int away = std::clamp(std::atoi(awayArg.c_str()), 0, 99);
			MatchState& match = MatchState::GetInstance();
			match.StartNewMatch();
			// 検証用の作られた値: 実際の試合の得点者の記録ではなく、そのチームの先頭スロット(青=0、オレンジ=チーム人数)が決めたことにして
			// 個人のGOALSにも足す(リザルトのGOALSがチームの得点と同じになる。screen_flowの期待値を保つため。docs/handoff/08)。
			const int orangeFirstSlot = std::clamp(GameModeState::GetInstance().GetTeamSize(), 1, 3);
			for (int i = 0; i < home; ++i) { match.AddHomeScore(); match.AddPlayerGoal(0); }
			for (int i = 0; i < away; ++i) { match.AddAwayScore(); match.AddPlayerGoal(orangeFirstSlot); }
			if (!otArg.empty()) {
				match.BeginOvertime();
				match.SetOvertimeSecondsForTest(static_cast<float>(std::atof(otArg.c_str())));
			}
		}
		if (!mode.empty()) {
			GameModeState::GetInstance().SetMode(mode == "Training" ? GameMode::Training : GameMode::VsBot);
		}
		if (dynamic_cast<ArenaScene*>(SceneManager::GetCurrentScene())) {
			Sound::ResetScene();
		}
		// ゴール爆発の種類を選ぶ画面から出るときは、本物の出口(B)と同じくプレビューを止める(爆発と音を残さない)。
		if (GoalExplosionSelectScene* gx = dynamic_cast<GoalExplosionSelectScene*>(SceneManager::GetCurrentScene())) {
			gx->StopPreview();
		}
		TitleBackdropMatch::ReleaseIfAlive("goto_scene");	// タイトルの背景のボット戦(2026-12-13): 本物の出口と同じく、次のシーンを作る前に片付ける(タイトルへ戻るなら新しいタイトルが作り直す)
		SceneManager::SetCurrentScene(to);
		FlushHeadlessGpu();
		return "OK goto=" + to;
	}

	// SET_KICKOFF mode=default|legacy|random [seed=N] -- VS ボットのキックオフ配置方式(検証用。--rpcでも許可)。
	//   legacy は 1v1 のプレイ専用のテスト配置。今の設定(GameModeState)が 1v1・プレイでなければ ERR(黙ってランダムにはしない)。
	//   seed= はランダムの乱数を固定する(再現用)。次のキックオフから効く。応答は今の方式と、設定。
	if (cmd == "SET_KICKOFF") {
		const std::string m = FindKV(tokens, "mode", "");
		const GameModeState& gm = GameModeState::GetInstance();
		if (!m.empty()) {
			if (m == "legacy") {
				if (!Kickoff::LegacyAllowed(gm.GetTeamSize(), gm.GetPlayStyle() == VsBotPlayStyle::Spectate)) {
					return "ERR legacy_only_for_1v1_play";
				}
				Kickoff::SetMode(Kickoff::Mode::Legacy);
			} else if (m == "random") {
				Kickoff::SetMode(Kickoff::Mode::Random);
			} else if (m == "default") {
				Kickoff::SetMode(Kickoff::Mode::Default);
			} else {
				return "ERR bad_kickoff_mode mode=" + m;
			}
		}
		const std::string seedArg = FindKV(tokens, "seed", "");
		if (!seedArg.empty()) {
			Kickoff::SetSeed(static_cast<uint32_t>(std::strtoul(seedArg.c_str(), nullptr, 10)));
		}
		const Kickoff::Mode cur = Kickoff::GetMode();
		return std::string("OK kickoff_mode=") + (cur == Kickoff::Mode::Legacy ? "legacy" : (cur == Kickoff::Mode::Random ? "random" : "default"));
	}

	// SET_MATCH_SETUP team_size=1|2|3 play_style=play|spectate -- VS ボット設定の画面で選ぶ値を直接書く(ヘッドレスだけ。このあと LOAD_ARENA_SCENE mode=VsBot)。
	//   明示的に legacy を選んでいるのに 1v1・プレイでない設定にしようとすると ERR。
	if (cmd == "SET_MATCH_SETUP") {
		GameModeState& gm = GameModeState::GetInstance();
		int ts = gm.GetTeamSize();
		VsBotPlayStyle ps = gm.GetPlayStyle();
		const std::string tsArg = FindKV(tokens, "team_size", "");
		if (!tsArg.empty()) {
			ts = std::atoi(tsArg.c_str());
			if (ts < 1 || ts > 3) {
				return "ERR bad_team_size";
			}
		}
		const std::string psArg = FindKV(tokens, "play_style", "");
		if (!psArg.empty()) {
			if (psArg == "play") ps = VsBotPlayStyle::Play;
			else if (psArg == "spectate") ps = VsBotPlayStyle::Spectate;
			else return "ERR bad_play_style";
		}
		if (Kickoff::GetMode() == Kickoff::Mode::Legacy && !Kickoff::LegacyAllowed(ts, ps == VsBotPlayStyle::Spectate)) {
			return "ERR legacy_only_for_1v1_play";
		}
		gm.SetTeamSize(ts);
		gm.SetPlayStyle(ps);
		return "OK team_size=" + std::to_string(gm.GetTeamSize()) + " play_style=" + (ps == VsBotPlayStyle::Spectate ? "spectate" : "play");
	}

	if (cmd == "LOAD_ARENA_SCENE") {
		const std::string mode = FindKV(tokens, "mode", "VsBot");
		if (mode != "Training" && Kickoff::GetMode() == Kickoff::Mode::Legacy) {
			const GameModeState& gm = GameModeState::GetInstance();
			if (!Kickoff::LegacyAllowed(gm.GetTeamSize(), gm.GetPlayStyle() == VsBotPlayStyle::Spectate)) {
				return "ERR legacy_only_for_1v1_play";
			}
		}
		GameModeState::GetInstance().SetMode(mode == "Training" ? GameMode::Training : GameMode::VsBot);
		SceneManager::SetCurrentScene("ArenaScene");
		FlushHeadlessGpu();
		return "OK";
	}

	if (cmd == "STEP") {
		int n = tokens.size() > 1 ? std::atoi(tokens[1].c_str()) : 1;
		n = std::max(0, n);
		for (int i = 0; i < n; ++i) {
			gameupdate(fixedDeltaMicroseconds);
		}
		FlushHeadlessGpu();
		return "OK steps=" + std::to_string(n);
	}

	// 以降のコマンドはすべてArenaScene限定(タイトル/セレクト/リザルト画面では無効)。
	ArenaScene* arenaScene = dynamic_cast<ArenaScene*>(SceneManager::GetCurrentScene());
	// 例外: SET_REPLAY の enabled= だけは、アリーナの外でも受ける(プロセス全体の一時の上書きなので。テストが接続直後に1回送れるように)。
	// skip= / held= はアリーナの中だけ(下の SET_REPLAY)。
	if (!arenaScene && cmd == "SET_REPLAY") {
		const std::string e = FindKV(tokens, "enabled", "");
		if (e == "auto") GoalReplay::EnabledOverride() = -1;
		else if (e == "0") GoalReplay::EnabledOverride() = 0;
		else if (e == "1") GoalReplay::EnabledOverride() = 1;
		else if (!e.empty()) return "ERR bad_enabled";
		if (!FindKV(tokens, "skip", "").empty() || !FindKV(tokens, "held", "").empty()) {
			return "ERR not_in_arena_scene";
		}
		return "OK enabled=" + std::to_string(GoalReplay::IsEnabled() ? 1 : 0) + " override=" + std::to_string(GoalReplay::EnabledOverride());
	}
	// 例外: GET_ASSIST は、アリーナの外(セレクト画面の設定のアシストのタブ)でも読めるようにする(2026-12-05)。AssistSystem はシーンに属さない
	// シングルトンで、設定画面がアリーナに入る前に作って Assist.ini を読むため。SET_ASSIST はアリーナの中だけ(下)。
	// 例外: SAVE_SETTINGS / LOAD_SETTINGS の group=Menu(タイトルの起動演出の調整値。settings/Menu.ini。2026-12-07)は、どのシーンでも受ける
	// (値は scene/TitleIntro の静的な値で、ArenaScene に属さないため)。ImGui のウインドウ「Title Intro」の「保存」「保存値を読み込む」と同じ処理。
	if ((cmd == "SAVE_SETTINGS" || cmd == "LOAD_SETTINGS") && FindKV(tokens, "group", "") == "Menu") {
		if (cmd == "SAVE_SETTINGS") {
			return TitleIntro::SaveSettings() ? "OK" : "ERR menu_settings_save_failed";
		}
		TitleIntro::LoadSettings();	// ファイルが無ければ何もしない(ほかのグループの LOAD_SETTINGS と同じく OK を返す)
		return "OK";
	}
	if (!arenaScene && cmd == "GET_ASSIST") {
		return AssistSystem::Get().RpcGet();
	}
	// SET_BOT_BRAIN brain=old|new|auto -- ボットの頭脳(新しいボット/今のボット。2026-12)。プロセス全体で1つ・保存しない。auto=上書きをやめて起動時の値
	//   (--bot= か BotAI::kDefaultBrain)へ戻す。どのシーンでも受ける(シーンに属さない値)。Debug の Bot AI のウインドウの切り替えと同じ値。
	if (cmd == "SET_BOT_BRAIN") {
		const std::string b = FindKV(tokens, "brain", "");
		if (b == "old") BotAI::SetBrainOverride(0);
		else if (b == "new") BotAI::SetBrainOverride(1);
		else if (b == "auto") BotAI::SetBrainOverride(-1);
		else if (!b.empty()) return "ERR bad_brain";
		return std::string("OK brain=") + (BotAI::ActiveBrain() == BotAI::Brain::Classic ? "old" : "new")
			+ " override=" + std::to_string(BotAI::GetBrainOverride())
			+ " startup=" + (BotAI::StartupBrain() == BotAI::Brain::Classic ? "old" : "new");
	}
	// SET_BOT_TEST mode=ball|point [x= z=] [speed=] -- 新しいボットの段階Aの仮の動き(保存しない。全ボット共通)。point は指定した位置へ向かい、
	//   speed(到着したい速さ。既定0)が0なら着いたら止まって待つ。どのシーンでも受ける。
	if (cmd == "SET_BOT_TEST") {
		const std::string m = FindKV(tokens, "mode", "sm");
		BotAI::TestMode mode = BotAI::TestMode::StateMachine;
		if (m == "point") mode = BotAI::TestMode::Point;
		else if (m == "ball") mode = BotAI::TestMode::Ball;
		else if (m != "sm") return "ERR bad_mode";
		const Vector3 p(FindKVFloat(tokens, "x", 0.0f), FindKVFloat(tokens, "y", 0.0f), FindKVFloat(tokens, "z", 0.0f));	// y= (2026-12-11, stage wall): a point on a wall
		BotAI::SetTestMode(mode, p, FindKVFloat(tokens, "speed", 0.0f));
		BotAI::SetTestPowerslide(FindKVBool(tokens, "ps", false));	// E3 (2026-12-11): ps=1 lets the point test mode use the power slide
		// stage F (2026-12-11, measurement only): kickoff=ini|contact|straight|mid (ini = the tuning KickoffFlipSpeed; contact = the E2 flip at contact;
		//   straight = no flip; mid = a mid-way flip at kspeed=), kspeed= overrides KickoffFlipSpeed (absent = -1 = the tuning)
		const std::string km = FindKV(tokens, "kickoff", "ini");
		const int kmode = (km == "ini") ? 0 : (km == "contact") ? 1 : (km == "straight") ? 2 : (km == "mid") ? 3 : -1;
		if (kmode < 0) return "ERR bad_kickoff";
		BotAI::SetTestKickoff(kmode, FindKVFloat(tokens, "kspeed", -1.0f));
		return "OK";
	}
	// SET_BOT_OVERLAY [on=0|1] [fg=0|1] [lines=0|1] [numbers=0|1] [prediction=0|1] -- 新しいボットの Debug の表示(保存しない。Debug ビルドだけ描く)。どのシーンでも受ける。
	if (cmd == "SET_BOT_OVERLAY") {
		BotAI::OverlayOptions& o = BotAI::Overlay();
		if (FindKV(tokens, "on", "") != "") o.enabled = FindKVBool(tokens, "on", o.enabled);
		if (FindKV(tokens, "fg", "") != "") o.foreground = FindKVBool(tokens, "fg", o.foreground);
		if (FindKV(tokens, "lines", "") != "") o.lines = FindKVBool(tokens, "lines", o.lines);
		if (FindKV(tokens, "numbers", "") != "") o.numbers = FindKVBool(tokens, "numbers", o.numbers);
		if (FindKV(tokens, "prediction", "") != "") o.prediction = FindKVBool(tokens, "prediction", o.prediction);
		if (FindKV(tokens, "map", "") != "") o.map = FindKVBool(tokens, "map", o.map);	// stage G
		if (FindKV(tokens, "mapteam", "") != "") o.mapTeam = std::clamp(static_cast<int>(FindKVFloat(tokens, "mapteam", 0.0f)), 0, 1);
		return std::string("OK on=") + (o.enabled ? "1" : "0") + " fg=" + (o.foreground ? "1" : "0") + " lines=" + (o.lines ? "1" : "0")
			+ " numbers=" + (o.numbers ? "1" : "0") + " prediction=" + (o.prediction ? "1" : "0") + " map=" + (o.map ? "1" : "0") + " mapteam=" + std::to_string(o.mapTeam);
	}
	// BALL_PREDICT_CALC x= y= z= vx= vy= vz= [seconds=] [step=] [mode=walls|floor] [e=] [mu=] [fmin=] [clear=0|1]
	//   -- ボールの予測(BotDrive::PredictBall)を計算するだけ。どのシーンでも受ける。アリーナの形は既定値(BotDrive::DefaultArenaShape)。
	//   段階D(2026-12-10): mode=walls(既定。壁・カーブ・天井・ゴールの口の縁)/floor(段階B の放物線+床だけ。比較用)。
	//   e= mu= fmin= は跳ね返りの係数(既定は床で測った値。計測用・保存しない)。clear=1 で点ごとの壁までの距離も返す。
	//   points の後ろに bounces=時刻/x/y/z/nx/ny/nz/面(0床 1壁 2天井 3床→壁のカーブ 4壁→天井のカーブ 5ゴールの口の縁)/向かう速さ と goal=側/時刻 を足した。
	if (cmd == "BALL_PREDICT_CALC") {
		BotDrive::BallPrediction pr;
		BotDrive::PredictOptions opt;
		opt.floorOnly = (FindKV(tokens, "mode", "walls") == "floor");
		opt.restitution = FindKVFloat(tokens, "e", opt.restitution);
		opt.friction = FindKVFloat(tokens, "mu", opt.friction);
		opt.frictionMinApproach = FindKVFloat(tokens, "fmin", opt.frictionMinApproach);
		opt.tangentialCapRatio = FindKVFloat(tokens, "cap", opt.tangentialCapRatio);
		static const BotDrive::ArenaShape kArena = BotDrive::DefaultArenaShape();
		BotDrive::PredictBall(Vector3(FindKVFloat(tokens, "x"), FindKVFloat(tokens, "y", 0.93f), FindKVFloat(tokens, "z")),
			Vector3(FindKVFloat(tokens, "vx"), FindKVFloat(tokens, "vy"), FindKVFloat(tokens, "vz")), 0.9175f,
			FindKVFloat(tokens, "seconds", 4.0f), FindKVFloat(tokens, "step", 0.1f), kArena, pr, opt);
		std::string out = "OK count=" + std::to_string(pr.count) + " points=";
		char b[128];
		for (int i = 0; i < pr.count; ++i) { std::snprintf(b, sizeof(b), "%s%.3f/%.3f/%.3f", i ? ";" : "", pr.pos[i].x, pr.pos[i].y, pr.pos[i].z); out += b; }
		out += " bounces=";
		for (int i = 0; i < pr.bounceCount; ++i) {
			const BotDrive::PredictBounce& pb = pr.bounces[i];
			std::snprintf(b, sizeof(b), "%s%.3f/%.3f/%.3f/%.3f/%.3f/%.3f/%.3f/%d/%.2f", i ? ";" : "", pb.time, pb.pos.x, pb.pos.y, pb.pos.z, pb.normal.x, pb.normal.y, pb.normal.z, static_cast<int>(pb.surface), pb.approach);
			out += b;
		}
		if (pr.bounceCount == 0) out += "-";
		std::snprintf(b, sizeof(b), " goal=%d/%.3f", pr.goalSide, pr.goalTime);
		out += b;
		if (FindKVFloat(tokens, "clear", 0.0f) != 0.0f) {
			out += " clearance=";
			for (int i = 0; i < pr.count; ++i) { std::snprintf(b, sizeof(b), "%s%.2f", i ? ";" : "", pr.clearance[i]); out += b; }
		}
		return out;
	}
	// BOT_ETA_CALC x= z= fx= fz= vx= vz= [yawrate=] boost= [unlimited=0|1] tx= tz= -- 到達時間の関数(BotDrive::EstimateArrival)を計算するだけ。
	//   どのシーンでも受ける。turn_table=速さ:ヨー角速度 の並びも返す。
	if (cmd == "BOT_ETA_CALC") {
		BotDrive::ArrivalQuery q;
		q.position = Vector3(FindKVFloat(tokens, "x"), 0.0f, FindKVFloat(tokens, "z"));
		q.forward = Vector3(FindKVFloat(tokens, "fx", 0.0f), 0.0f, FindKVFloat(tokens, "fz", 1.0f));
		q.velocity = Vector3(FindKVFloat(tokens, "vx"), 0.0f, FindKVFloat(tokens, "vz"));
		q.yawRate = FindKVFloat(tokens, "yawrate", 0.0f);
		q.boostAmount = FindKVFloat(tokens, "boost", 0.0f);
		q.unlimitedBoost = FindKVFloat(tokens, "unlimited", 0.0f) != 0.0f;
		q.allowReverse = FindKVFloat(tokens, "reverse", 1.0f) != 0.0f;
		q.target = Vector3(FindKVFloat(tokens, "tx"), 0.0f, FindKVFloat(tokens, "tz"));
		const BotDrive::ArrivalEstimate c = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::TowardTarget);
		const BotDrive::ArrivalEstimate g = BotDrive::EstimateArrival(q, BotDrive::SpeedModel::Magnitude);
		// stage wall (2026-12-11): wall=1 ty= = the arrival-time estimate to the point (tx, ty, tz) on a wall (contact distance cd=, default 2)
		std::string wallText;
		if (FindKVFloat(tokens, "wall", 0.0f) != 0.0f) {
			BotDrive::ArenaShape shape; shape.Prepare();
			BotDrive::WallSpot ws;
			const Vector3 wp(FindKVFloat(tokens, "tx"), FindKVFloat(tokens, "ty", 0.0f), FindKVFloat(tokens, "tz"));
			const float ew = BotDrive::EstimateWallArrival(q, shape, wp, FindKVFloat(tokens, "cd", 2.0f), &ws);
			char wb[200];
			std::snprintf(wb, sizeof(wb), " eta_wall=%.4f wall_edge=%d wall_perp=%.3f wall_surface=%.3f wall_unfold=%.3f", ew, ws.edge, ws.perp, ws.surfaceDist, ws.unfold);
			wallText = wb;
		}
		char b[512];
		std::snprintf(b, sizeof(b), "OK eta_comp=%.4f comp_turn=%.4f comp_straight=%.4f comp_v0=%.3f eta_mag=%.4f mag_turn=%.4f mag_straight=%.4f mag_v0=%.3f angle=%.4f dist=%.3f reverse=%d turn_table=",
			c.total, c.turn, c.straight, c.startSpeed, g.total, g.turn, g.straight, g.startSpeed, c.angle, c.distance, c.reverse ? 1 : 0);
		std::string out = b;
		for (int i = 0; i < BotDrive::TurnTableSize(); ++i) {
			const BotDrive::TurnSample s = BotDrive::TurnTableAt(i);
			std::snprintf(b, sizeof(b), "%s%.1f:%.3f", i ? "," : "", s.speed, s.yawRate);
			out += b;
		}
		out += wallText;	// stage wall: appended after the existing keys
		return out;
	}
	// SET_SPECTATE_CAM seed=<N>|auto と forget=1 は、アリーナの外でも受け付ける(次に入る観戦の試合のディレクターの乱数の種。プロセスの間だけ覚える。
	// forget=1 は試合をまたいで覚えている観戦のカメラを忘れる=次の試合はディレクター。2026-12-15、段階3)。
	if (cmd == "SET_SPECTATE_CAM" && !arenaScene) {
		const std::string seedText = FindKV(tokens, "seed", "");
		const bool forget = FindKV(tokens, "forget", "") == "1";
		if ((!seedText.empty() || forget) && FindKV(tokens, "mode", "").empty() && FindKV(tokens, "follow", "").empty() && FindKV(tokens, "press", "").empty() && FindKV(tokens, "key", "").empty() && FindKV(tokens, "dik", "").empty()) {
			if (forget) ArenaScene::ForgetSpectateMemory();
			if (!seedText.empty()) ArenaScene::SetSpectateDirectorSeedOverride(seedText == "auto" ? -1 : static_cast<int64_t>(std::strtoll(seedText.c_str(), nullptr, 10)));
			return "OK seed=" + std::to_string(ArenaScene::SpectateDirectorSeedOverride()) + (forget ? " forgot=1" : "");
		}
	}
	// SET_INPUT_DEVICE [override=keyboard|pad|auto] [use=keyboard|pad] [restart=connected|disconnected] / GET_INPUT_DEVICE
	//   (2026-12-15、段階3。検証用・保存しない・どのシーンでも。--rpcでも許可): 直前に入力した機械(system/InputDevice)。ヘッドレスは本物の入力を読まないので、
	//   use= で「その機械の入力があった」ことにし(Update と同じ道)、restart= で最初の決まりをやり直し、override= で上書きする。
	if (cmd == "SET_INPUT_DEVICE" || cmd == "GET_INPUT_DEVICE") {
		if (cmd == "SET_INPUT_DEVICE") {
			const std::string ov = FindKV(tokens, "override", "");
			const std::string use = FindKV(tokens, "use", "");
			const std::string rs = FindKV(tokens, "restart", "");
			if (!rs.empty()) {
				if (rs != "connected" && rs != "disconnected") return "ERR bad_restart";
				InputDevice::Restart(rs == "connected");
			}
			if (!use.empty()) {
				if (use != "keyboard" && use != "pad") return "ERR bad_use";
				InputDevice::NoteUse(use == "pad" ? InputDevice::Kind::Pad : InputDevice::Kind::Keyboard, use == "pad" ? "rpc_pad" : "rpc_keyboard");
			}
			if (!ov.empty()) {
				if (ov == "keyboard") InputDevice::SetOverride(0); else if (ov == "pad") InputDevice::SetOverride(1); else if (ov == "auto") InputDevice::SetOverride(-1);
				else return "ERR bad_override";
			}
		}
		const int ovr = InputDevice::Override();
		return std::string("OK device=") + InputDevice::Name(InputDevice::Current()) + " override=" + (ovr < 0 ? "auto" : (ovr == 1 ? "pad" : "keyboard"))
			+ " switches=" + std::to_string(InputDevice::Switches()) + " reason=" + InputDevice::LastReason() + " initialized=" + (InputDevice::Initialized() ? "1" : "0");
	}
	if (!arenaScene) {
		// 登録済みのコマンドで、PING/LOAD_ARENA_SCENE/STEP(上で処理済み)以外はすべてArenaScene限定。
		if (policy) {
			return "ERR not_in_arena_scene";
		}
		return "ERR unknown_command";
	}

	// GET_MATCH -- 試合に出ている全ての車(スロット順=青全員→オレンジ全員)のチーム・操作の主・位置・向き・直近の入力・アシストの区分(検証用。読み取りだけ)。
	// GET_BOT_RECOVERY: ボットAIの詰まりの回復を始めた回数と位置(検証用。読み取りだけ)。car<N>=count:<回数>,pos:x/z;x/z;...(最大256件)
	// GET_BOT_STATE slot=N -- 新しいボットの状態・理由・追う役・到達時間・迎撃点・戻る位置・パッド(検証用。読み取りだけ。2026-12 段階B)。
	if (cmd == "GET_BOT_STATE") {
		const std::string t = arenaScene->BotStateRpcText(static_cast<int>(FindKVFloat(tokens, "slot", 1.0f)));
		if (t.rfind("ERR", 0) == 0) return t;
		return "OK " + t;
	}
	// GET_BOT_MAP [x= z=] [cells=1] -- stage G (2026-12-11): the influence map (read only). The grid, how many layers were built and the build time;
	//   with x= z=: the cell there, every car's arrival time to it and each team's margin; cells=1: per valid cell idx:blue_margin (blue view).
	if (cmd == "GET_BOT_MAP") {
		const BotTeamCoordinator& t = arenaScene->GetBotTeam();
		char b[512];
		int valid = 0;
		for (int i = 0; i < t.MapCols() * t.MapRows(); ++i) if (t.MapCellValid(i)) ++valid;
		std::snprintf(b, sizeof(b), "OK cell=%.2f cols=%d rows=%d valid=%d ready=%d builds=%d map_us=%.1f map_avg_us=%.1f map_max_us=%.1f",
			t.MapCellSize(), t.MapCols(), t.MapRows(), valid, t.MapReady() ? 1 : 0, t.MapBuilds(), t.MapLastMicroseconds(), t.MapAverageMicroseconds(), t.MapMaxMicroseconds());
		std::string out = b;
		if (FindKV(tokens, "x", "") != "") {
			const int idx = t.MapCellAt(FindKVFloat(tokens, "x", 0.0f), FindKVFloat(tokens, "z", 0.0f));
			const Vector3 c = t.MapCellCenter(idx);
			std::snprintf(b, sizeof(b), " idx=%d center=%.2f,%.2f team0=%.4f team1=%.4f margin0=%.4f margin1=%.4f etas=", idx, c.x, c.z,
				t.MapTeamEta(0, idx), t.MapTeamEta(1, idx), t.MapMargin(0, idx), t.MapMargin(1, idx));
			out += b;
			for (int s = 0; s < BotWorldView::kMaxCars; ++s) { std::snprintf(b, sizeof(b), "%s%.4f", s ? "," : "", t.MapCarEta(s, idx)); out += b; }
		}
		if (FindKVBool(tokens, "cells", false)) {
			out += " cells=";
			bool first = true;
			for (int i = 0; i < t.MapCols() * t.MapRows(); ++i) {
				if (!t.MapCellValid(i)) continue;
				std::snprintf(b, sizeof(b), "%s%d:%.2f", first ? "" : ",", i, t.MapMargin(0, i)); out += b; first = false;
			}
		}
		return out;
	}
	// BOT_MAP_CALC slot= idx= -- stage G: recompute one cell of a car's layer from the query the layer was built with: stored (the map),
	//   quick (BotDrive::QuickArrival, the same function) and full (BotDrive::EstimateArrival, Magnitude). For the accuracy test.
	if (cmd == "BOT_MAP_CALC") {
		const BotTeamCoordinator& t = arenaScene->GetBotTeam();
		const int slot = static_cast<int>(FindKVFloat(tokens, "slot", 0.0f));
		const int idx = static_cast<int>(FindKVFloat(tokens, "idx", -1.0f));
		float quick = 0.0f, full = 0.0f;
		if (!t.MapRecompute(slot, idx, quick, full)) return "ERR no_layer_or_cell";
		char b[200];
		std::snprintf(b, sizeof(b), "OK stored=%.5f quick=%.5f full=%.5f", t.MapCarEta(slot, idx), quick, full);
		return b;
	}
	// GET_BOT_STATS -- 計測用の数(状態ごとの時間・切り替えの回数・同じチームで同時に追った時間・詰まりなど)。読み取りだけ。
	if (cmd == "GET_BOT_STATS") {
		return "OK " + arenaScene->BotStatsRpcText();
	}
	// GET_BOT_DRIVE slot=N -- そのスロットの車の頭脳・操作の段の値・今の目標への到達時間の見積もり(2通り)(検証用。読み取りだけ。2026-12)。
	if (cmd == "GET_BOT_DRIVE") {
		const std::string t = arenaScene->BotDriveRpcText(static_cast<int>(FindKVFloat(tokens, "slot", 1.0f)));
		if (t.rfind("ERR", 0) == 0) return t;
		return "OK " + t;
	}
	if (cmd == "GET_BOT_RECOVERY") {
		const ArenaMatchSnapshot m = arenaScene->GetMatchSnapshot();
		std::string out = "OK";
		for (const ArenaMatchCarSnapshot& c : m.cars) {
			out += " car" + std::to_string(c.slot) + "=count:" + std::to_string(c.recoveryCount) + ",pos:";
			char b[64];
			for (size_t i = 0; i < c.recoveryPositions.size(); ++i) {
				std::snprintf(b, sizeof(b), "%s%.1f/%.1f", i ? ";" : "", c.recoveryPositions[i].x, c.recoveryPositions[i].z);
				out += b;
			}
			if (c.recoveryPositions.empty()) out += "-";
		}
		return out;
	}

	// GET_GOALS -- ボールの接触履歴・直近のゴールの記録(得点者・オウンゴール)・個人のGOALS(検証用。読み取りだけ。--rpcでも許可)。
	// touch<i>=slot,team,tick(最初/最後),ticks(まとめた接触のtick数),pos,dv(ボールの速度変化の合計),str(強さ)。新しい順。
	// last_goal=index,team(得点したチーム),scorer(スロット。-1=なし),own(オウンゴール),notouch,last_slot(最後に触れた車),last_team,training,touches。
	// player_goals=スロット順の個人のGOALS(ボット戦だけ。トレーニングは-)。goal_records=この試合の全ゴールの記録数(ボット戦だけ)。
	// GET_GOAL_BLAST -- ゴール演出中のボール(物理ワールドに入っているか・衝突のグループ/マスク/フラグ/印/休止)と、ゴールの爆風(回数・中心・車ごとの
	// 加えた速度の変化dvと今の位置p・速度v・角速度w)、ゴール演出・キックオフの状態(検証用。読み取りだけ。--rpcでも許可)。
	if (cmd == "GET_GOAL_BLAST") {
		return "OK " + arenaScene->GoalBlastRpcText();
	}

	// SET_BOOST_PADS [enabled=0|1] [regen=0|1] [reset=1] [slot=N amount=X] -- boost pads (gameplay/BoostPads). Not saved to Match.ini (pressing Save in ImGui writes it,
	//   same as when changed in ImGui). regen = RegenInMatch. reset=1 makes all pads active. slot=+amount= sets that car's boost
	//   (test helper: SET_TRANSFORM refills the boost through Car::ResetTo, and SET_BOOST only reaches slot 0). The reply is the same as GET_BOOST_PADS. Allowed in --rpc.
	// GET_BOOST_PADS -- pad settings, state and counters (read only). pad<i>=big,active,cooldown,x,y,z,pickups (0-5 big, 6-33 small).
	if (cmd == "SET_BOOST_PADS") {
		BoostPadParams& bp = BoostPadParams::Get();
		const std::string en = FindKV(tokens, "enabled", "");
		if (en == "0") bp.enabled = false;
		else if (en == "1") bp.enabled = true;
		else if (!en.empty()) return "ERR bad_enabled";
		const std::string rg = FindKV(tokens, "regen", "");
		if (rg == "0") bp.regenInMatch = false;
		else if (rg == "1") bp.regenInMatch = true;
		else if (!rg.empty()) return "ERR bad_regen";
		if (FindKVBool(tokens, "reset", false)) {
			arenaScene->DebugResetBoostPads();
		}
		if (!FindKV(tokens, "amount", "").empty()) {
			if (!arenaScene->DebugSetCarBoost(static_cast<int>(FindKVFloat(tokens, "slot", 0.0f)), FindKVFloat(tokens, "amount", 0.0f))) return "ERR bad_slot";
		}
	}
	if (cmd == "GET_BOOST_PADS" || cmd == "SET_BOOST_PADS") {
		return "OK " + arenaScene->BoostPadsRpcText();
	}

	// GET_BALL_MARKER -- 床の目印(gameplay/BallMarker。2026-11-29)の設定・描画の統計と、今のボールの位置から求めた大きさ(検証用。読み取りだけ。--rpcでも許可)。
	//   描画と同じ関数(BallMarker::ComputeShape)で、ボールの描画の位置ではなく物理の位置から求める。shadow_enabled=「影」ツリーの ShadowEnabled。
	if (cmd == "GET_BALL_MARKER") {
		const Ball& ball = arenaScene->GetBall();
		const Vector3 bp = ball.GetPosition();
		const BallMarkerShape s = BallMarker::ComputeShape(bp.y, ball.GetRadius(), ball.GetShadowGroundY(), BallMarkerParams::Get(), BallMarker::Debug().fault);
		char buf[160];
		std::snprintf(buf, sizeof(buf), " shadow_enabled=%d ball_y=%.5f ball_r=%.5f ground=%.4f ",
			ball.IsShadowEnabled() ? 1 : 0, bp.y, ball.GetRadius(), ball.GetShadowGroundY());
		return "OK " + BallMarkerParamsText() + buf + BallMarkerShapeText(s);
	}

	// ボールのゴールラインの面で切った灰色の表示(gameplay/BallGoalLine。2026-12-07)。どれも --rpc でも許可。
	// GET_BALL_GOALLINE -- 読み取りだけ。設定・統計と、今のボールの物理の位置で描画と同じ関数(BallGoalLine::Evaluate)を呼んだ結果。
	//   面(line_z・half_width・top_y)は ArenaScene::MakeBallGoalPlane(判定と同じ Arena::FieldDepth * 0.5f)。描画は同じ関数の値を毎フレーム使う。
	// SET_BALL_GOALLINE [enabled=0|1] [grey_color=r,g,b|off] [line_color=r,g,b|off] [line_opacity=<0〜1>] [fault=none|plane|side|nodraw]
	//   -- その場で変える(計測・撮影・テスト用)。enabled と line_opacity は ImGui の「保存」を押すと Ball.ini に書かれる(ImGui で変えたときと同じ)。
	//   grey_color(灰色の部分を1色で塗る)・line_color・fault は保存しない一時の上書き。fault はテストが FAIL を出せることの確認用。
	// BALL_GOALLINE_CALC x= y= z= [r=<ボールの半径。既定は今のボール>] -- 今の面と設定で Evaluate を呼んだ結果だけを返す(読み取りだけ)。
	if (cmd == "SET_BALL_GOALLINE") {
		BallGoalLineParams& gp = BallGoalLineParams::Get();
		BallGoalLine::DebugOverrides& dbg = BallGoalLine::Debug();
		const std::string en = FindKV(tokens, "enabled", "");
		if (en == "0") gp.enabled = false;
		else if (en == "1") gp.enabled = true;
		else if (!en.empty()) return "ERR bad_enabled";
		if (!FindKV(tokens, "line_opacity", "").empty()) gp.lineOpacity = FindKVFloat(tokens, "line_opacity", gp.lineOpacity);
		auto parseColor = [&](const char* key, bool& on, float* out) -> bool {
			const std::string col = FindKV(tokens, key, "");
			if (col == "off") { on = false; return true; }
			if (col.empty()) return true;
			float c[3] = {};
			if (sscanf_s(col.c_str(), "%f,%f,%f", &c[0], &c[1], &c[2]) != 3) return false;
			on = true;
			out[0] = c[0]; out[1] = c[1]; out[2] = c[2];
			return true;
		};
		if (!parseColor("grey_color", dbg.greyColorOverride, dbg.greyColor)) return "ERR bad_grey_color";
		if (!parseColor("line_color", dbg.lineColorOverride, dbg.lineColor)) return "ERR bad_line_color";
		const std::string ft = FindKV(tokens, "fault", "");
		if (ft == "none") dbg.fault = 0;
		else if (ft == "plane") dbg.fault = 1;
		else if (ft == "side") dbg.fault = 2;
		else if (ft == "nodraw") dbg.fault = 3;
		else if (!ft.empty()) return "ERR unknown_fault";
	}
	if (cmd == "GET_BALL_GOALLINE" || cmd == "SET_BALL_GOALLINE" || cmd == "BALL_GOALLINE_CALC") {
		const Ball& ball = arenaScene->GetBall();
		const BallGoalLine::Plane plane = arenaScene->MakeBallGoalPlane();
		Vector3 pos = ball.GetPosition();
		float radius = ball.GetRadius();
		if (cmd == "BALL_GOALLINE_CALC") {
			if (FindKV(tokens, "x", "").empty() || FindKV(tokens, "y", "").empty() || FindKV(tokens, "z", "").empty()) return "ERR need_xyz";
			pos = Vector3(FindKVFloat(tokens, "x", 0.0f), FindKVFloat(tokens, "y", 0.0f), FindKVFloat(tokens, "z", 0.0f));
			radius = FindKVFloat(tokens, "r", radius);
		}
		const BallGoalLine::Gate g = BallGoalLine::Evaluate(pos, radius, plane, BallGoalLineParams::Get(), BallGoalLine::Debug().fault);
		char buf[128];
		std::snprintf(buf, sizeof(buf), " ball=%.4f,%.4f,%.4f ball_r=%.4f", pos.x, pos.y, pos.z, radius);
		return "OK " + BallGoalLineText(plane, g) + buf;
	}

	// GET_REPLAY -- ゴール後のリプレイ(⑧。2026-11-23)の状態(検証用。読み取りだけ。--rpcでも許可)。replay_active・enabled・override・pre/post・
	// 記録のフレーム数と時刻・ゴールの時刻・再生の始まり/終わり/今の時刻・追う車・爆発をもう一度出したか・回数・飛ばしたあとの入力の止め(latch)・
	// 記録にかかった時間、newest=(記録の一番新しいフレーム)・drawn=(リプレイ中に今描いている値)・overrides=(描画の上書きが付いている車|ボール)。
	if (cmd == "GET_REPLAY") {
		return "OK " + arenaScene->ReplayRpcText();
	}

	// GET_EFFECT_FOCUS [fault=none|replay|ballonly] -- 演出へ渡す「カメラが見ている車」(EffectFrameState::focusSlot)と、その元の状態(検証用。読み取りだけ。--rpcでも許可)。
	// ヘッドレスは描画しないので演出には渡らないが、描画が使うのと同じ関数(ArenaScene::EffectFocusSlot)の値を返す。fault はその呼び出しだけ、わざと分岐を外す(テストが FAIL を出せることの確認用)。
	if (cmd == "GET_EFFECT_FOCUS") {
		const std::string f = FindKV(tokens, "fault", "none");
		int fault = 0;
		if (f == "replay") fault = 1;
		else if (f == "ballonly") fault = 2;
		else if (f != "none") return "ERR unknown_fault";
		return "OK " + arenaScene->EffectFocusRpcText(fault);
	}

	// SET_REPLAY [enabled=0|1|auto] [skip=1] [held=0|1] -- 検証用(--rpcでも許可)。enabled は保存しない一時の上書き(プロセスが終わるまで残る。auto=保存値に従う)。
	// skip=1 は飛ばすボタンを押したのと同じ(次の update で1回)。held は「飛ばすボタン(ジャンプ)を押し続けている」状態の注入(押した瞬間だけ飛ばす判定になり、
	// リプレイが終わった後は離すまで車の入力を空にする)。ヘッドレスは実デバイスを読まないので、押しっぱなしのテストはこれで行う。
	if (cmd == "SET_REPLAY") {
		int enabled = -2;
		const std::string e = FindKV(tokens, "enabled", "");
		if (e == "auto") enabled = -1;
		else if (e == "0") enabled = 0;
		else if (e == "1") enabled = 1;
		else if (!e.empty()) return "ERR bad_enabled";
		const std::string h = FindKV(tokens, "held", "");
		const int held = h.empty() ? -1 : (h == "1" ? 1 : 0);
		arenaScene->DebugSetReplay(enabled, FindKVBool(tokens, "skip", false), held);
		return "OK enabled=" + std::to_string(GoalReplay::IsEnabled() ? 1 : 0) + " override=" + std::to_string(GoalReplay::EnabledOverride());
	}

	if (cmd == "GET_GOALS") {
		const BallTouchHistory& h = arenaScene->GetTouchHistory();
		const MatchState& match = MatchState::GetInstance();
		const ArenaMatchSnapshot m = arenaScene->GetMatchSnapshot();
		std::string out = "OK goal_count=" + std::to_string(arenaScene->GetGoalCount())
			+ " hist_count=" + std::to_string(h.Count()) + " hist_enabled=" + (h.IsEnabled() ? "1" : "0")
			+ " touches_total=" + std::to_string(h.TotalTouches()) + " player_goals=";
		if (m.training) {
			out += "-";
		} else {
			for (int s = 0; s < m.carCount; ++s) {
				out += (s ? "," : "") + std::to_string(match.GetPlayerGoals(s));
			}
		}
		out += " goal_records=" + std::to_string(m.training ? 0 : static_cast<int>(match.GetGoalRecords().size()));
		char b[400];
		auto touchText = [&](const BallTouch& t) {
			std::snprintf(b, sizeof(b), "slot:%d,team:%d,tick:%llu/%llu,ticks:%d,pos:%.2f/%.2f/%.2f,dv:%.3f/%.3f/%.3f,str:%.3f",
				t.slot, t.team, static_cast<unsigned long long>(t.firstTick), static_cast<unsigned long long>(t.lastTick), t.contactTicks,
				t.position.x, t.position.y, t.position.z, t.ballDeltaV.x, t.ballDeltaV.y, t.ballDeltaV.z, t.strength);
			return std::string(b);
		};
		for (int i = 0; i < h.Count(); ++i) {
			out += " touch" + std::to_string(i) + "=" + touchText(*h.Recent(i));
		}
		if (const GoalRecord* g = arenaScene->GetLastGoalRecord()) {
			std::snprintf(b, sizeof(b), " last_goal=index:%d,team:%d,scorer:%d,own:%d,notouch:%d,last_slot:%d,last_team:%d,training:%d,touches:%d,remaining:%.2f",
				g->index, g->scoringTeam, g->scorerSlot, g->ownGoal ? 1 : 0, g->noTouch ? 1 : 0, g->lastToucherSlot, g->lastToucherTeam,
				g->training ? 1 : 0, g->touchCount, g->matchRemainingSeconds);
			out += b;
			for (int i = 0; i < g->touchCount; ++i) {
				out += " goal_touch" + std::to_string(i) + "=" + touchText(g->touches[i]);
			}
		} else {
			out += " last_goal=none";
		}
		// ⑦のリプレイの表示用に足した値(2026-11-24)。既存のキーの後ろに足す: 最後のゴールのボールの速さ[m/s](GoalRecord::ballSpeed。ゴールが無ければ -)。
		if (const GoalRecord* g = arenaScene->GetLastGoalRecord()) {
			std::snprintf(b, sizeof(b), " ball_speed=%.4f", g->ballSpeed);
			out += b;
		} else {
			out += " ball_speed=-";
		}
		return out;
	}

	// GET_SPECTATE_CAM -- 観戦カメラの状態(検証用。読み取りだけ。--rpcでも許可。2026-12-15 に作り直した)。観戦でなければ spectate=0 だけ。
	//   mode=director|autocam|bot(種類)、selected=一列の並びで選んでいる番号・entries=並びの数・mem_mode/mem_slot/mem_team=試合をまたいで覚えている値(段階3)、view=follow|shot|free(映しているもの: 追う車のボールカメラ・寄りの絵・真上の絵)、
	//   cam_state(HUD へ渡す値: 1=車を映している、2=真上の絵)、follow_slot/follow_team/follow_number(映している車。真上の絵では-1/-1/0)、
	//   chase_slot(CameraChase が追っている車)、serial(HUD の番号)、rig_serial、camera_mode(0=CarCam 1=BallCam)、arrow_eligible、
	//   boost/boost_cap/boost_visible(HUD へ渡す値)、listener_car_pos、local_slot、pose(自由な位置のカメラを使っているか)、cuts(カットの回数)、
	//   blend(従来の直線補間の進み具合。1=補間していない)、cam_pos/cam_look/cam_fov/ball_pos、ディレクターの dir_*(phase・follow・shot_car・shots・
	//   overviews・switches・hold・ov_time・reason・best・clock・seed)。
	if (cmd == "GET_SPECTATE_CAM") {
		const ArenaSpectateCamSnapshot c = arenaScene->GetSpectateCameraSnapshot();
		if (!c.spectate) {
			return "OK spectate=0";
		}
		auto modeName = [](int m) { return m == 1 ? "director" : (m == 2 ? "autocam" : (m == 3 ? "bot" : "none")); };
		auto viewName = [](int v) { return v == 1 ? "follow" : (v == 2 ? "shot" : (v == 3 ? "free" : "none")); };
		char b[2400];
		std::snprintf(b, sizeof(b),
			"OK spectate=1 mode=%s selected=%d entries=%d mem_mode=%s mem_slot=%d mem_team=%d view=%s cam_state=%d follow_slot=%d follow_team=%d follow_number=%d chase_slot=%d serial=%u rig_serial=%u camera_mode=%d arrow_eligible=%d "
				"boost=%.2f boost_cap=%.0f boost_visible=%d listener_car_pos=%.3f,%.3f,%.3f local_slot=%d pose=%d cuts=%d blend=%.4f "
				"cam_pos=%.5f,%.5f,%.5f cam_look=%.5f,%.5f,%.5f cam_fov=%.3f ball_pos=%.3f,%.3f,%.3f "
				"dir_phase=%s dir_follow=%d dir_shot_car=%d dir_shots=%d dir_overviews=%d dir_switches=%d dir_hold=%.4f dir_ov_time=%.4f dir_reason=%s dir_best=%d dir_clock=%.4f dir_seed=%u",
			modeName(c.mode), c.selected, c.entryCount, modeName(c.memoryMode), c.memorySlot, c.memoryTeam, viewName(c.view), c.state, c.followSlot, c.followTeam, c.followNumber, c.chaseSlot, c.serial, c.rigSerial, c.cameraMode,
			c.arrowEligible ? 1 : 0, c.boostAmount, c.boostCapacity, c.boostVisible ? 1 : 0,
			c.listenerOverrideCarPos.x, c.listenerOverrideCarPos.y, c.listenerOverrideCarPos.z, c.localSlot, c.poseOverride ? 1 : 0, c.cutCount, c.modeBlend,
			c.cameraPos.x, c.cameraPos.y, c.cameraPos.z, c.cameraLook.x, c.cameraLook.y, c.cameraLook.z, c.cameraFov, c.ballPos.x, c.ballPos.y, c.ballPos.z,
			c.dirPhase, c.dirFollow, c.dirShotCar, c.dirShots, c.dirOverviews, c.dirSwitches, c.dirHold, c.dirOverviewTime, c.dirReason, c.dirBest, c.dirClock, c.dirSeed);
		std::string out = b;
		char tail[160];
		std::snprintf(tail, sizeof(tail), " kickoff=%d celebration=%d replay=%d paused=%d",
			arenaScene->IsKickoffActive() ? 1 : 0, arenaScene->IsGoalCelebrationActive() ? 1 : 0, arenaScene->IsReplayActive() ? 1 : 0,
			arenaScene->GetStateSnapshot().pauseOpen ? 1 : 0);
		out += tail;
		// オートカム(2026-12-15、段階2。選んでいないあいだも下で動いている値): ac_phase=none|kickoff|station|goal_shot、ac_station(0〜9)、
		// ac_station_pos(置き場所の位置。レールを含む)、ac_rail、ac_hold、ac_occluded(見通しが続けてない秒)、ac_dist/ac_lookdown/ac_in_range/ac_visible、
		// ac_fov、ac_look(注視点)、ac_cuts(カットの数。キックオフの寄りの絵を含む)、ac_station_cuts(置き場所を替えた数)、ac_goal_shots、ac_goal_slot、
		// ac_shown(寄りの絵で映している車)、ac_evals、ac_reason、ac_pose/ac_out_pos/ac_out_look/ac_out_fov(オートカムの出力)。
		char ac[900];
		std::snprintf(ac, sizeof(ac),
			" ac_phase=%s ac_station=%d ac_station_pos=%.4f,%.4f,%.4f ac_rail=%.4f ac_hold=%.4f ac_occluded=%.4f ac_dist=%.3f ac_lookdown=%.3f ac_in_range=%d ac_visible=%d "
				"ac_fov=%.3f ac_look=%.4f,%.4f,%.4f ac_cuts=%d ac_station_cuts=%d ac_goal_shots=%d ac_goal_slot=%d ac_shown=%d ac_evals=%d ac_reason=%s "
				"ac_pose=%d ac_out_pos=%.4f,%.4f,%.4f ac_out_look=%.4f,%.4f,%.4f ac_out_fov=%.3f",
			c.acPhase, c.acStation, c.acStationPos.x, c.acStationPos.y, c.acStationPos.z, c.acRail, c.acHold, c.acOccluded, c.acDistance, c.acLookDown,
			c.acInRange ? 1 : 0, c.acVisible ? 1 : 0, c.acFov, c.acLook.x, c.acLook.y, c.acLook.z, c.acCuts, c.acStationCuts, c.acGoalShots, c.acGoalSlot,
			c.acShown, c.acEvaluations, c.acReason, c.acPoseActive ? 1 : 0, c.acOutPos.x, c.acOutPos.y, c.acOutPos.z, c.acOutLook.x, c.acOutLook.y, c.acOutLook.z, c.acOutFov);
		out += ac;
		return out;
	}

	// SET_SPECTATE_CAM [mode=director|autocam|bot] [follow=<slot>] [press=lb|rb] [key=1〜9] [dik=<キーコード>] [forget=1] [seed=<N>|auto]
	//   -- 観戦カメラの切り替えの注入(検証用。--rpcでも許可。2026-12-15 に作り直した。段階3で一列の並びの形にした)。
	//   press=lb|rb と key=<1〜9>(数字キー)は実際の操作と同じ処理を通り、選んだものを試合をまたいで覚える(本物の入力と同じ)。
	//   以前の press=toggle|left|right|y は 2026-12-15 の段階3でやめた(ERR bad_press)。
	//   mode=director|autocam|bot と follow=<slot>(特定のボットを追うカメラ)はテストの道具で、覚えない。forget=1 で覚えている値を忘れる。
	//   切り替えは次のupdateでカメラへ反映される(STEP 1を挟む)。
	//   seed= は観戦のディレクターの乱数の種(プロセスの間だけ。次の試合の init でも使う。auto で起動ごとの乱数へ戻す)。観戦の試合の中なら、その種でディレクターを始め直す。
	//   アリーナの外では seed= と forget= だけを受け付ける。観戦でなければ ERR not_spectate。
	if (cmd == "SET_SPECTATE_CAM") {
		const std::string pressText = FindKV(tokens, "press", "");
		int press = 0;
		if (pressText == "lb") press = 1; else if (pressText == "rb") press = 2;
		else if (!pressText.empty()) return "ERR bad_press";
		const std::string keyText = FindKV(tokens, "key", "");
		if (!keyText.empty()) {
			const int k = std::atoi(keyText.c_str());
			if (k < 1 || k > 9) return "ERR bad_key";
			press = 100 + k;
		}
		// dik=<DirectInput のキーコード(10進か0x16進)>: 本物のキーボードと同じ表(ArenaScene::SpectateDigitOfKey。文字の段とテンキーの 1〜9)で
		// 並びの番号に直す(2026-12-15)。表に無いキーは何もしない(応答 OK digit=0)。
		const std::string dikText = FindKV(tokens, "dik", "");
		int dikDigit = -1;
		if (!dikText.empty()) {
			if (!keyText.empty()) return "ERR key_and_dik";
			dikDigit = ArenaScene::SpectateDigitOfKey(static_cast<int>(std::strtol(dikText.c_str(), nullptr, 0)));
			if (dikDigit > 0) press = 100 + dikDigit;
		}
		const std::string modeText = FindKV(tokens, "mode", "");
		int mode = -1;
		if (modeText == "director") mode = 1; else if (modeText == "autocam") mode = 2; else if (modeText == "bot") mode = 3;
		else if (!modeText.empty()) return "ERR bad_mode";
		if (FindKV(tokens, "forget", "") == "1") {
			ArenaScene::ForgetSpectateMemory();
		}
		const std::string seedText = FindKV(tokens, "seed", "");
		if (!seedText.empty()) {
			ArenaScene::SetSpectateDirectorSeedOverride(seedText == "auto" ? -1 : static_cast<int64_t>(std::strtoll(seedText.c_str(), nullptr, 10)));
		}
		if (!arenaScene->DebugSpectateCamera(mode, static_cast<int>(FindKVFloat(tokens, "follow", -1.0f)), press, press != 0)) {
			return seedText.empty() ? "ERR not_spectate" : ("OK seed=" + std::to_string(ArenaScene::SpectateDirectorSeedOverride()));
		}
		if (!seedText.empty()) {
			arenaScene->RestartSpectateDirector();
		}
		return dikDigit >= 0 ? ("OK digit=" + std::to_string(dikDigit)) : std::string("OK");
	}

	// SET_MATCH_CLOCK [remaining=<秒>] [home=N] [away=N] -- 試合時間と得点を決める(検証用。--rpcでも許可。2026-12-06)。ボット戦だけ(それ以外は ERR not_vsbot)。
	//   remaining= は残り時間(0にすると次の試合中のフレームで0秒の待ちに入る。オーバータイム中は ERR overtime_has_no_clock)。
	//   home=/away= は「その得点まで増やす」(今より小さい値は ERR score_can_only_increase)。足した得点は、そのチームの先頭のスロットの
	//   個人のGOALSにも足す(GOTO_SCENE home= と同じく作った値。ゴールの記録・出来事は作らない)。
	//   ot_seconds= はオーバータイムの経過時間を決める(⑦の表示の検証用。2026-12-06。オーバータイム中だけ。それ以外は ERR not_overtime。
	//   MatchState::SetOvertimeSecondsForTest。試合の進行からは呼ばない)。
	if (cmd == "SET_MATCH_CLOCK") {
		const std::string otsArg = FindKV(tokens, "ot_seconds", "");
		if (!otsArg.empty()) {
			std::string otErr;
			if (!arenaScene->DebugSetMatchClock(-1.0f, -1, -1, &otErr)) {	// 値を変えずにボット戦かだけ確かめる
				return "ERR " + otErr;
			}
			if (!MatchState::GetInstance().IsOvertime()) {
				return "ERR not_overtime";
			}
		}
		const std::string rs = FindKV(tokens, "remaining", "");
		const std::string hs = FindKV(tokens, "home", "");
		const std::string as = FindKV(tokens, "away", "");
		const float remaining = rs.empty() ? -1.0f : std::max(0.0f, static_cast<float>(std::atof(rs.c_str())));
		const int home = hs.empty() ? -1 : std::clamp(std::atoi(hs.c_str()), 0, 99);
		const int away = as.empty() ? -1 : std::clamp(std::atoi(as.c_str()), 0, 99);
		std::string err;
		if (!arenaScene->DebugSetMatchClock(remaining, home, away, &err)) {
			return "ERR " + err;
		}
		if (!otsArg.empty()) {
			MatchState::GetInstance().SetOvertimeSecondsForTest(static_cast<float>(std::atof(otsArg.c_str())));
		}
		const MatchState& ms = MatchState::GetInstance();
		char b[200];
		std::snprintf(b, sizeof(b), "OK remaining=%.3f score=%d-%d zero_wait=%d overtime=%d ot_seconds=%.3f", ms.GetRemainingSeconds(), ms.GetHomeScore(), ms.GetAwayScore(),
			ms.IsZeroWait() ? 1 : 0, ms.IsOvertime() ? 1 : 0, ms.GetOvertimeSeconds());
		return b;
	}

	if (cmd == "GET_MATCH") {
		const ArenaMatchSnapshot m = arenaScene->GetMatchSnapshot();
		std::string out = "OK match_cars=" + std::to_string(m.carCount) + " match_team_size=" + std::to_string(m.teamSize)
			+ " match_spectate=" + (m.spectate ? "1" : "0") + " match_training=" + (m.training ? "1" : "0")
			+ " match_kickoff=" + std::to_string(m.kickoffEffective);
		{
			// 試合時間0秒の扱いとオーバータイム(2026-12-06)。トレーニングは MatchState を触らない(前の試合の値が残っている)ので、
			// HudSnapshot と同じく match_remaining=-1・待ち・オーバータイムは0を返す(床の接触の値はトレーニングでも返す)。
			const MatchState& msReal = MatchState::GetInstance();
			struct MsView {
				bool training; const MatchState& m;
				float GetRemainingSeconds() const { return training ? -1.0f : m.GetRemainingSeconds(); }
				bool IsZeroWait() const { return !training && m.IsZeroWait(); }
				bool IsOvertime() const { return !training && m.IsOvertime(); }
				float GetOvertimeSeconds() const { return training ? 0.0f : m.GetOvertimeSeconds(); }
				int GetHomeScore() const { return training ? 0 : m.GetHomeScore(); }
				int GetAwayScore() const { return training ? 0 : m.GetAwayScore(); }
			} ms{ m.training, msReal };
			const Vector3& fp = arenaScene->GetLastBallFloorTouchPoint();
			const BallFloorTouch& raw = arenaScene->GetFloorRawLast();
			char f[512];
			std::snprintf(f, sizeof(f), " match_remaining=%.3f match_zero_wait=%d match_overtime=%d match_ot_seconds=%.3f match_ot_starts=%d"
				" match_score=%d-%d match_floor_now=%d match_floor_steps=%d match_floor_last=%.3f/%.3f/%.3f"
				" match_floor_raw=%d/%.4f/%.3f/%.3f/%.3f/%.3f match_floor_by=%d/%d",
				ms.GetRemainingSeconds(), ms.IsZeroWait() ? 1 : 0, ms.IsOvertime() ? 1 : 0, ms.GetOvertimeSeconds(), arenaScene->GetOvertimeStartCount(),
				ms.GetHomeScore(), ms.GetAwayScore(), arenaScene->BallTouchedFloorLastStep() ? 1 : 0, arenaScene->GetBallFloorTouchSteps(), fp.x, fp.y, fp.z,
				arenaScene->GetFloorRawCount(), raw.distance, raw.point.x, raw.point.y, raw.point.z, raw.normal.y,
				arenaScene->GetFloorTouchByContact(), arenaScene->GetFloorTouchByRay());
			out += f;
		}
		for (const ArenaMatchCarSnapshot& c : m.cars) {
			char b[512];
			std::snprintf(b, sizeof(b),
				" car%d=team:%d,human:%d,pos:%.3f/%.3f/%.3f,yaw:%.4f,fwd:%.3f/%.3f/%.3f,spot:%d,in:%.2f/%.2f/%.2f/%d/%d/%d/%d,assist:%d,ai:%d/%.3f/%.3f,bucket:%d",
				c.slot, c.team, c.human ? 1 : 0, c.position.x, c.position.y, c.position.z, c.yaw,
				c.forward.x, c.forward.y, c.forward.z, c.spot,
				c.input.throttle, c.input.steering, c.input.aerialPitch,
				c.input.jump ? 1 : 0, c.input.boost ? 1 : 0, c.input.powerslide ? 1 : 0, (c.input.airRoll || c.input.directionalAirRollLeft || c.input.directionalAirRollRight) ? 1 : 0,
				c.assistRan ? 1 : 0, c.aiDifficulty, c.aiReactionDelay, c.aiAimError, c.assistBucket);
			out += b;
		}
		return out;
	}

	if (cmd == "GET_STATE") {
		const ArenaStateSnapshot s = arenaScene->GetStateSnapshot();
		char buf[8192];
		std::snprintf(buf, sizeof(buf),
			"OK car_pos=%.4f,%.4f,%.4f car_vel=%.4f,%.4f,%.4f car_yaw=%.4f "
			"car_speed=%.4f car_grounded=%d car_boost=%.2f car_penetration=%.5f "
			"car_wheels=%d car_up=%.4f,%.4f,%.4f car_selfright=%d car_pen_n=%.3f,%.3f,%.3f car_candrive=%d car_angspeed=%.3f "
			"car_surf=%.3f,%.3f,%.3f car_angvel=%.3f,%.3f,%.3f "
			"ball_pos=%.4f,%.4f,%.4f ball_vel=%.4f,%.4f,%.4f "
			"home_score=%d away_score=%d remaining_seconds=%.2f "
			"kickoff_active=%d goal_celebration_active=%d bot_enabled=%d "
			"bot_car_pos=%.4f,%.4f,%.4f camera_pos=%.4f,%.4f,%.4f camera_lookat=%.4f,%.4f,%.4f camera_up=%.4f,%.4f,%.4f "
			"car_touching_post=%d ball_touching_post=%d "
			"hit_applied=%d hit_count=%d hit_relspeed=%.4f hit_speedfactor=%.4f hit_impulse_mag=%.4f "
			"hit_impulse_dir=%.4f,%.4f,%.4f "
			"hit_bullet_dv=%.4f,%.4f,%.4f hit_additional_dv=%.4f,%.4f,%.4f "
			"hit_ball_vel_before=%.4f,%.4f,%.4f hit_ball_vel_bullet_only=%.4f,%.4f,%.4f hit_ball_vel_after=%.4f,%.4f,%.4f "
			"dodge_count=%d dodge_vel_before=%.4f,%.4f,%.4f dodge_delta=%.4f,%.4f,%.4f dodge_vel_after=%.4f,%.4f,%.4f dodge_forward_y=%.4f car_wheel_steer=%.4f car_wheel_spin=%.4f "
			"car_ff_reason=%d car_ff_rate=%.4f car_ff_angle=%.3f car_ff_dist=%.3f car_ff_counts=%d,%d,%d,%d,%d,%d camera_swing=%.4f car_steer_scale=%.4f car_grip=%.4f car_powerslide=%.4f camera_ball_hold=%.4f "
			"ball_rot=%.5f,%.5f,%.5f,%.5f ball_angvel=%.4f,%.4f,%.4f "
			"fx_ready=%d fx_particles=%d fx_cpu_ms=%.3f fx_gpu_ms=%.3f "
			"fx_ss_gate=%d fx_ss_env=%.4f fx_ss_gate1=%d fx_ss_env1=%.4f "
			"arrow_visible=%d arrow_pos=%.4f,%.4f,%.4f arrow_dir=%.4f,%.4f,%.4f arrow_center=%.4f,%.4f,%.4f arrow_len=%.4f "
			"arrow_root_local=%.4f,%.4f,%.4f arrow_tip_local=%.4f,%.4f,%.4f arrow_root_pen=%.4f arrow_tip_pen=%.4f",
			s.carPosition.x, s.carPosition.y, s.carPosition.z,
			s.carVelocity.x, s.carVelocity.y, s.carVelocity.z, s.carYaw,
			s.carDebugInfo.speed, s.carDebugInfo.grounded ? 1 : 0, s.carDebugInfo.boostAmount,
			s.carDebugInfo.penetrationDepth,
			s.carDebugInfo.wheelsTouchingCount,
			s.carDebugInfo.up.x, s.carDebugInfo.up.y, s.carDebugInfo.up.z,
			s.carDebugInfo.selfRighting ? 1 : 0,
			s.carDebugInfo.penetrationNormal.x, s.carDebugInfo.penetrationNormal.y, s.carDebugInfo.penetrationNormal.z,
			s.carDebugInfo.canDrive ? 1 : 0, s.carDebugInfo.angularSpeed,
			s.carDebugInfo.surfaceNormal.x, s.carDebugInfo.surfaceNormal.y, s.carDebugInfo.surfaceNormal.z,
			s.carDebugInfo.angularVelocity.x, s.carDebugInfo.angularVelocity.y, s.carDebugInfo.angularVelocity.z,
			s.ballPosition.x, s.ballPosition.y, s.ballPosition.z,
			s.ballVelocity.x, s.ballVelocity.y, s.ballVelocity.z,
			s.homeScore, s.awayScore, s.remainingSeconds,
			s.kickoffActive ? 1 : 0, s.goalCelebrationActive ? 1 : 0, s.botEnabled ? 1 : 0,
			s.botCarPosition.x, s.botCarPosition.y, s.botCarPosition.z,
			s.cameraPosition.x, s.cameraPosition.y, s.cameraPosition.z,
			s.cameraLookat.x, s.cameraLookat.y, s.cameraLookat.z,
			s.cameraUp.x, s.cameraUp.y, s.cameraUp.z,
			s.carTouchingGoalPost ? 1 : 0, s.ballTouchingGoalPost ? 1 : 0,
			s.carHitDebugInfo.impulseApplied ? 1 : 0, s.carHitDebugInfo.hitCount, s.carHitDebugInfo.relSpeed, s.carHitDebugInfo.speedFactor, s.carHitDebugInfo.impulseMagnitude,
			s.carHitDebugInfo.impulseDir.x, s.carHitDebugInfo.impulseDir.y, s.carHitDebugInfo.impulseDir.z,
			s.carHitDebugInfo.bulletDeltaV.x, s.carHitDebugInfo.bulletDeltaV.y, s.carHitDebugInfo.bulletDeltaV.z,
			s.carHitDebugInfo.additionalDeltaV.x, s.carHitDebugInfo.additionalDeltaV.y, s.carHitDebugInfo.additionalDeltaV.z,
			s.carHitDebugInfo.ballVelocityBefore.x, s.carHitDebugInfo.ballVelocityBefore.y, s.carHitDebugInfo.ballVelocityBefore.z,
			s.carHitDebugInfo.ballVelocity.x, s.carHitDebugInfo.ballVelocity.y, s.carHitDebugInfo.ballVelocity.z,
			s.carHitDebugInfo.ballVelocityAfter.x, s.carHitDebugInfo.ballVelocityAfter.y, s.carHitDebugInfo.ballVelocityAfter.z,
			s.carDebugInfo.dodgeCount,
			s.carDebugInfo.dodgeVelocityBefore.x, s.carDebugInfo.dodgeVelocityBefore.y, s.carDebugInfo.dodgeVelocityBefore.z,
			s.carDebugInfo.dodgeDelta.x, s.carDebugInfo.dodgeDelta.y, s.carDebugInfo.dodgeDelta.z,
			s.carDebugInfo.dodgeVelocityAfter.x, s.carDebugInfo.dodgeVelocityAfter.y, s.carDebugInfo.dodgeVelocityAfter.z,
			s.carDebugInfo.dodgeForwardY, s.carDebugInfo.wheelSteerAngle, s.carDebugInfo.wheelSpinAngle,
			s.carDebugInfo.steerFFReason, s.carDebugInfo.steerFFRate, s.carDebugInfo.steerFFAngleDeg, s.carDebugInfo.steerFFDistance,
			s.carDebugInfo.steerFFCounts[0], s.carDebugInfo.steerFFCounts[1], s.carDebugInfo.steerFFCounts[2],
			s.carDebugInfo.steerFFCounts[3], s.carDebugInfo.steerFFCounts[4], s.carDebugInfo.steerFFCounts[5],
			s.cameraInsideSwing, s.carDebugInfo.steeringScaleUsed, s.carDebugInfo.lateralGripUsed, s.carDebugInfo.powerslideAmount, s.cameraBallHold,
			s.ballRotation.x, s.ballRotation.y, s.ballRotation.z, s.ballRotation.w,
			s.ballAngularVelocity.x, s.ballAngularVelocity.y, s.ballAngularVelocity.z,
			s.fxReady ? 1 : 0, s.fxParticles, s.fxCpuMs, s.fxGpuMs,
			s.fxSsGate ? 1 : 0, s.fxSsEnv, s.fxSsGate1 ? 1 : 0, s.fxSsEnv1,
			s.arrowVisible ? 1 : 0, s.arrowPos.x, s.arrowPos.y, s.arrowPos.z, s.arrowDir.x, s.arrowDir.y, s.arrowDir.z,
			s.arrowCenter.x, s.arrowCenter.y, s.arrowCenter.z, s.arrowLength,
			s.arrowRootLocal.x, s.arrowRootLocal.y, s.arrowRootLocal.z, s.arrowTipLocal.x, s.arrowTipLocal.y, s.arrowTipLocal.z,
			s.arrowRootPen, s.arrowTipPen);

		// ポーズ画面(menu/PauseMenu)。pause_open=開いているか、pause_page=root/confirm/none、pause_cursor=選択中の項目、pause_depth=階層の深さ、pause_latch=再開後の入力の止め中。
		{
			const size_t used = std::strlen(buf);
			std::snprintf(buf + used, sizeof(buf) - used, " pause_open=%d pause_page=%s pause_cursor=%d pause_depth=%d pause_latch=%d sound_paused=%d pause_tab=%d pause_cell=%d pause_capture=%d pause_scroll=%d pause_hover_tab=%d training_reset_count=%d camera_cfg=%.4f,%.4f,%.4f,%.4f,%.4f,%.4f",
				s.pauseOpen ? 1 : 0, s.pausePage.c_str(), s.pauseCursor, s.pauseDepth, s.pauseInputLatch ? 1 : 0, Sound::IsPaused() ? 1 : 0, s.pauseTab, s.pauseCell, s.pauseCapture, s.pauseScroll, s.pauseHoverTab, s.trainingResetCount,
				s.camCfg[0], s.camCfg[1], s.camCfg[2], s.camCfg[3], s.camCfg[4], s.camCfg[5]);
		}

		// 演出システム(gameplay/GameEvents、effects/EffectSystem)の検証用カウンタ。末尾にevt_*(種類別の発行数など)とfxsys_*を足す。
		// evt_*はヘッドレスでも数える(積まずにカウンタだけ)。fxsys_*は描画側でシステムが作られた後だけ値が入る(ヘッドレスは常に0)。
		{
			const GameEvents::Stats es = GameEvents::GetStats();
			const EffectSystem::Stats fs = EffectSystem::PeekStats();
			const BoostMeterHud::State hs = BoostMeterHud::PeekState();	// ブーストメーター(hud/)。描画側で更新された値(ヘッドレスはvalid=0)
			size_t used = std::strlen(buf);
			for (int i = 0; i < static_cast<int>(GameEvents::Type::Count) && used < sizeof(buf) - 1; ++i) {
				const int written = std::snprintf(buf + used, sizeof(buf) - used, " evt_%s=%u",
					GameEvents::TypeName(static_cast<GameEvents::Type>(i)), es.published[i]);
				used = std::min(used + static_cast<size_t>(std::max(written, 0)), sizeof(buf) - 1);
			}
			if (used < sizeof(buf) - 1) std::snprintf(buf + used, sizeof(buf) - used,
				" evt_impact_floor=%u evt_impact_wall=%u evt_impact_ceiling=%u evt_impact_car=%u evt_last_other_slot=%d "
				" evt_bounce_floor=%u evt_bounce_wall=%u evt_bounce_ceiling=%u "
				" evt_collecting=%d evt_dropped=%u evt_popped=%u evt_pending=%u "
				"evt_last=%s evt_last_slot=%d evt_last_team=%d evt_last_value=%d evt_last_strength=%.4f evt_last_pos=%.4f,%.4f,%.4f evt_last_normal=%.4f,%.4f,%.4f "
				"fxsys_created=%d fxsys_events=%u fxsys_spawned=%u fxsys_finished=%u fxsys_cancelled=%u fxsys_rejected=%u fxsys_active=%d fxsys_peak=%d hud_font=%d hud_test=%d car_boost_unlimited=%d "
				"hud_boost_valid=%d hud_boost_target=%.3f hud_boost_shown=%.3f hud_boost_glow=%.4f hud_boost_flash=%.4f hud_boost_low=%.4f hud_boost_lines=%d "
				"car_boost_force_finite=%d car_boost_override=%d bot_boost=%.3f bot_boost_unlimited=%d "
					"car_boost_thrust=%d car_boost_hold=%d car_boost_btn=%d car_boost_time=%.4f bot_boost_thrust=%d bot_boost_btn=%d "
					"car_steer_dir=%.4f car_fwd_speed=%.4f bot_car_fwd_speed=%.4f bot_steer_dir=%.4f "
					"car_steer_ins_count=%d car_steer_ins_fwd=%.4f car_steer_cmd=%.4f car_steer_target=%.4f",
				es.impactByKind[0], es.impactByKind[1], es.impactByKind[2], es.impactByKind[3], es.last.otherSlot,
				es.bounceByKind[0], es.bounceByKind[1], es.bounceByKind[2],
				GameEvents::IsCollecting() ? 1 : 0, es.dropped, es.popped, es.pending,
				GameEvents::TypeName(es.last.type), es.last.slot, es.last.team, es.last.value, es.last.strength,
				es.last.position.x, es.last.position.y, es.last.position.z, es.last.normal.x, es.last.normal.y, es.last.normal.z,
				fs.created ? 1 : 0, fs.eventsHandled, fs.spawned, fs.finished, fs.cancelled, fs.rejected, fs.active, fs.peakActive,
				Hud2D::IsFontReady() ? 1 : 0, Hud2D::IsTestSheetVisible() ? 1 : 0, s.carBoostUnlimited ? 1 : 0,
					hs.valid ? 1 : 0, hs.target, hs.shown, hs.glow, hs.flash, hs.lowMix, hs.lines,
					s.carBoostForceFinite ? 1 : 0, s.carBoostOverride, s.botBoostAmount, s.botBoostUnlimited ? 1 : 0,
						s.carBoostThrust ? 1 : 0, s.carBoostHold ? 1 : 0, s.carBoostButton ? 1 : 0, s.carBoostingTime, s.botBoostThrust ? 1 : 0, s.botBoostButton ? 1 : 0,
						s.carDebugInfo.steerDirectionUsed, s.carDebugInfo.forwardSpeedForSteering, s.botCarForwardSpeed, s.botSteerDirection,

						s.carDebugInfo.steerInsuranceCount, s.carDebugInfo.steerInsuranceLastFwd,
							s.carDebugInfo.steerCmd, s.carDebugInfo.steerCmdTarget);
				// 車の衝突(car_impact)の直近の値。evt_last_*は同じフレームの後から積まれた別の種類に上書きされるので、種類ごとの値を別に出す。
				{
					const size_t used2 = std::strlen(buf);
					const GameEvents::Event& ci = es.lastByType[static_cast<int>(GameEvents::Type::CarImpact)];
					if (used2 < sizeof(buf) - 1) std::snprintf(buf + used2, sizeof(buf) - used2, " evt_ci_slot=%d evt_ci_other=%d evt_ci_value=%d evt_ci_strength=%.4f",
						ci.slot, ci.otherSlot, ci.value, ci.strength);
				}
				// ゴール爆発(2026-11-25): 直近の GoalScored・ReplayGoalBurst の種類・種・チーム・強さと、演出側の統計(ヘッドレスは fx_goalexp_* が0のまま)。
				{
					const size_t used3 = std::strlen(buf);
					const GameEvents::Event& gsEvt = es.lastByType[static_cast<int>(GameEvents::Type::GoalScored)];
					const GameEvents::Event& rbEvt = es.lastByType[static_cast<int>(GameEvents::Type::ReplayGoalBurst)];
					const GoalExplosionStats gx = PeekGoalExplosionStats();
					if (used3 < sizeof(buf) - 1) std::snprintf(buf + used3, sizeof(buf) - used3,
						" evt_goal_variant=%d evt_goal_seed=%u evt_goal_team=%d evt_goal_strength=%.4f evt_rgb_variant=%d evt_rgb_seed=%u evt_rgb_team=%d evt_rgb_strength=%.4f"
						" fx_goalexp_spawned=%u fx_goalexp_replay=%u fx_goalexp_alive=%d fx_goalexp_variant=%d",
						gsEvt.variant, gsEvt.seed, gsEvt.team, gsEvt.strength, rbEvt.variant, rbEvt.seed, rbEvt.team, rbEvt.strength,
						gx.spawned, gx.spawnedReplay, gx.alive, gx.lastVariant);
				}
		}
		return std::string(buf);
	}

	// FX_EMIT type=<イベント名> [n=1] [slot=] [other_slot=] [team=] [value=] [strength=] [px= py= pz=](接触点) [nx= ny= nz=](法線)
	// 演出システムの検証用: 指定した種類の出来事をn件、受け渡し口(GameEvents)へ積む。ゲームの状態は変えない
	// (見た目の出来事を人工的に作るだけ。ヘッドレスではカウンタだけが増え、--rpcでは描画側が取り出して演出を始める)。
	if (cmd == "FX_EMIT") {
		const std::string typeName = FindKV(tokens, "type", "");
		int typeIndex = -1;
		for (int i = 0; i < static_cast<int>(GameEvents::Type::Count); ++i) {
			if (typeName == GameEvents::TypeName(static_cast<GameEvents::Type>(i))) {
				typeIndex = i;
				break;
			}
		}
		if (typeIndex < 0) {
			return "ERR unknown_event_type";
		}
		const int n = std::clamp(static_cast<int>(FindKVFloat(tokens, "n", 1.0f)), 0, 1000);
		for (int i = 0; i < n; ++i) {
			GameEvents::Event e;
			e.type = static_cast<GameEvents::Type>(typeIndex);
			e.slot = static_cast<int>(FindKVFloat(tokens, "slot", -1.0f));
			e.otherSlot = static_cast<int>(FindKVFloat(tokens, "other_slot", -1.0f));
			e.team = static_cast<int>(FindKVFloat(tokens, "team", -1.0f));
			e.value = static_cast<int>(FindKVFloat(tokens, "value", 0.0f));
			e.strength = FindKVFloat(tokens, "strength", 0.0f);
			e.position = Vector3(FindKVFloat(tokens, "px", 0.0f), FindKVFloat(tokens, "py", 0.0f), FindKVFloat(tokens, "pz", 0.0f));
			e.normal = Vector3(FindKVFloat(tokens, "nx", 0.0f), FindKVFloat(tokens, "ny", 0.0f), FindKVFloat(tokens, "nz", 0.0f));
			e.variant = static_cast<int>(FindKVFloat(tokens, "variant", -1.0f));	// ゴール爆発の種類(-1=指定なし=炎)
			e.seed = static_cast<uint32_t>(FindKVFloat(tokens, "seed", 0.0f));
			GameEvents::Publish(e);
		}
		return "OK emitted=" + std::to_string(n);
	}

	// EVT_READER op=add|drain|stats
	// GameEventsの「読み手」(読み位置方式)の検証用。op=add: 検証用の読み手を1つ登録する(2回目以降は何もしない。登録後に積まれた出来事から読む)。
	// op=drain: その読み手で溜まった出来事を全部取り出し、種類別の件数・取り出した数・遅れて飛ばした数を返す。
	// op=stats: 取り出さずに、読み手の統計(取り出した数・未読の数・飛ばした数)だけ返す。ゲームの状態は変えない。
	// 演出(読み手0番)の取り出しには影響しない(別の読み位置)。ヘッドレスは何も積まれないので常に0。
	if (cmd == "EVT_READER") {
		static GameEvents::ReaderId probeReader = -1;
		const std::string op = FindKV(tokens, "op", "stats");
		if (op == "add") {
			if (probeReader < 0) {
				probeReader = GameEvents::AddReader();
			}
			return "OK reader=" + std::to_string(probeReader);
		}
		if (probeReader < 0) {
			return "ERR no_probe_reader";
		}
		if (op == "drain") {
			uint32_t counts[static_cast<int>(GameEvents::Type::Count)] = {};
			uint32_t drained = 0;
			GameEvents::Event e;
			while (GameEvents::Pop(probeReader, e)) {
				++counts[static_cast<int>(e.type)];
				++drained;
			}
			const GameEvents::ReaderStats rs = GameEvents::GetReaderStats(probeReader);
			std::string out = "OK drained=" + std::to_string(drained) + " popped=" + std::to_string(rs.popped) + " dropped=" + std::to_string(rs.dropped);
			for (int i = 0; i < static_cast<int>(GameEvents::Type::Count); ++i) {
				out += std::string(" ") + GameEvents::TypeName(static_cast<GameEvents::Type>(i)) + "=" + std::to_string(counts[i]);
			}
			return out;
		}
		if (op == "stats") {
			const GameEvents::ReaderStats rs = GameEvents::GetReaderStats(probeReader);
			return "OK popped=" + std::to_string(rs.popped) + " pending=" + std::to_string(rs.pending) + " dropped=" + std::to_string(rs.dropped);
		}
		return "ERR unknown_op";
	}

	// HUD_TEST on=0|1
	// Hud2D(system/Hud2D.h)の確認用テスト表示(文字の見本と輪)を前面に出す/消す。Debugビルドだけ(Releaseは拒否)。
	// 見た目だけで、ゲームの状態は変えない。ヘッドレスは描画しないので、フラグが立つだけ。
	if (cmd == "HUD_TEST") {
#ifdef _DEBUG
		const bool on = FindKVBool(tokens, "on", true);
		Hud2D::SetTestSheetVisible(on);
		return std::string("OK hud_test=") + (on ? "1" : "0");
#else
		return "ERR debug_build_only";
#endif
	}

	// SET_BOOST amount= unlimited=0|1|auto -- プレイヤー車のブースト残量(0〜容量にクランプ)と、無限ブーストのデバッグ上書きを設定する(検証用。ブーストメーターの撮影・確認に使う)。
	// unlimited: 1=無限、0=有限(どちらもボット戦の「有限に強制」より優先)、auto=上書きをやめてモードとCar.iniの設定に従う。
	// 省略した項目は現在の値のまま。Car.iniのUnlimitedBoost(m_unlimitedBoost)は書き換えない。
	// 設定直後は残量の回復の待ちを戻すので、約5秒は残量が保たれる。このコマンドを送らない限りゲームの挙動は変わらない。
	if (cmd == "SET_BOOST") {
		const ArenaStateSnapshot s = arenaScene->GetStateSnapshot();
		const float amount = FindKVFloat(tokens, "amount", s.carDebugInfo.boostAmount);
		const std::string unlimitedText = FindKV(tokens, "unlimited", "");
		if (unlimitedText.empty()) {
			arenaScene->DebugSetBoostAmount(amount);
		} else {
			const bool isAuto = (unlimitedText == "auto" || unlimitedText == "default");
			arenaScene->DebugSetBoost(amount, isAuto ? -1 : (FindKVBool(tokens, "unlimited", false) ? 1 : 0));
		}
		return "OK";
	}

	// SET_PAUSE [on=0|1] [menu=up|down|left|right|confirm|cancel|close|tab_prev|tab_next] [click_guide=A|B|LB|RB] [rclick=1] [xbutton=1] -- ポーズ画面(menu/PauseMenu)の操作(検証用。--rpcでも許可)。
	// on=1: 開く(Esc/Startと同じ)。on=0: 音なしで閉じる(再開後の入力の止めは掛けない)。menu=: 次のフレームのメニュー操作として1回だけ使う
	// (ヘッドレスは実デバイスを読まないので、ヘッドレスではこれでメニューを操作する)。省略した項目は変えない。応答は変更後の状態(GET_STATEのpause_*と同じ)。
	if (cmd == "SET_PAUSE") {
		const std::string onText = FindKV(tokens, "on", "");
		// 入力の指定(menu=・hover=・click_guide=・rclick=・xbutton=・設定の行の hold=・drag= など)は ScreenMenu の SET_MENU と共通の読み取り(ParseMenuInputTokens)。
		Menu::MenuInput pauseIn;
		std::string pauseErr;
		if (ParseMenuStickToken(tokens, pauseErr) < 0) {
			return pauseErr;	// stick=x,y(2026-12-16。SET_MENU と同じ)
		}
		const int parsedPause = ParseMenuInputTokens(tokens, pauseIn, pauseErr);
		if (parsedPause < 0) {
			return pauseErr;
		}
		const int on = onText.empty() ? -1 : (FindKVBool(tokens, "on", false) ? 1 : 0);
		if (!arenaScene->DebugPause(on, std::string())) {
			return "ERR bad_menu_command";
		}
		if (parsedPause > 0 && on != 0) {
			arenaScene->DebugSetPauseInput(pauseIn);	// on=0(閉じる)のときは入力を渡さない(次に開いたときに使われないように)
		}
		const ArenaStateSnapshot s = arenaScene->GetStateSnapshot();
		char buf[160];
		std::snprintf(buf, sizeof(buf), "OK pause_open=%d pause_page=%s pause_cursor=%d", s.pauseOpen ? 1 : 0, s.pausePage.c_str(), s.pauseCursor);
		return buf;
	}

	// RESET_TRAINING -- トレーニングのリセット(キーボードのR・XboxのBackと同じ内部処理を、次の update で1回行う。検証用。--rpcでも許可)。
	// 今リセットできるなら "OK reset=1"。できないとき(VS ボット・ポーズ中・キックオフ中・ゴール演出中・割り当て待ち中)は何も起きず "OK reset=0 reason=<vsbot|paused|kickoff|goal|rebind>"。
	// 実際にリセットされたかは、STEPの後のGET_STATEの training_reset_count(累計)で見る。
	if (cmd == "RESET_TRAINING") {
		std::string reason;
		if (arenaScene->DebugRequestTrainingReset(reason)) {
			return "OK reset=1";
		}
		return "OK reset=0 reason=" + reason;
	}

	// GET_ASSIST -- アシスト基盤(assist/)の状態: 全体の有効・上書き、アシストごとの設定、車ごと・アシストごとの書き換え前後の入力と足した速度(検証用)。
	// SET_ASSIST [master=0|1|auto] [name=<アシスト名> [enabled=0|1] [strength=0..1] [target=player|bot|both] [アシスト固有のキー=値 ...]]
	//   -- 一時の上書き・設定(保存しない)。master= は保存しない一時の上書き(auto=保存した設定に従う)。ArenaSceneを読み込み直すと元に戻る。--rpcでも許可。
	if (cmd == "GET_ASSIST") {
		return AssistSystem::Get().RpcGet();
	}
	if (cmd == "SET_ASSIST") {
		std::vector<std::pair<std::string, std::string>> kv;
		for (size_t i = 1; i < tokens.size(); ++i) {
			const size_t eq = tokens[i].find('=');
			if (eq == std::string::npos || eq == 0) {
				return "ERR bad_argument " + tokens[i];
			}
			kv.emplace_back(tokens[i].substr(0, eq), tokens[i].substr(eq + 1));
		}
		return AssistSystem::Get().RpcSet(kv);
	}

	if (cmd == "SET_CAR_INPUT") {
		CarInput input{};
		input.throttle = FindKVFloat(tokens, "throttle", 0.0f);
		input.steering = FindKVFloat(tokens, "steering", 0.0f);
		input.aerialPitch = FindKVFloat(tokens, "aerial_pitch", input.throttle);
		input.powerslide = FindKVBool(tokens, "powerslide", false);
		input.jump = FindKVBool(tokens, "jump", false);
		input.airRoll = FindKVBool(tokens, "airroll", false);
		input.directionalAirRollLeft = FindKVBool(tokens, "dar_left", false);
		input.directionalAirRollRight = FindKVBool(tokens, "dar_right", false);
		input.boost = FindKVBool(tokens, "boost", false);
		arenaScene->SetExternalCarInput(input);
		return "OK";
	}

	if (cmd == "CLEAR_CAR_INPUT") {
		arenaScene->ClearExternalCarInput();
		return "OK";
	}

	if (cmd == "RESET_MATCH") {
		arenaScene->DebugResetMatch();
		return "OK";
	}

	if (cmd == "SET_TRANSFORM") {
		const std::string target = FindKV(tokens, "target", "car");
		const Vector3 pos(FindKVFloat(tokens, "x"), FindKVFloat(tokens, "y"), FindKVFloat(tokens, "z"));
		const float yaw = FindKVFloat(tokens, "yaw", 0.0f);
			arenaScene->DebugTeleport(target == "car", pos, yaw, FindKVFloat(tokens, "pitch", 0.0f), FindKVFloat(tokens, "roll", 0.0f), static_cast<int>(FindKVFloat(tokens, "slot", 0.0f)));	// slot=: 2台目以降の車(検証用。省略は0=従来どおり)
		return "OK";
	}

	// SET_BOTS_FROZEN on=0|1 -- 人が操作しない車(ボット)へ入力を与えない(AIを動かさない)。得点者のテスト用(headlessだけ)。シーンに入るたびに0に戻る。
	if (cmd == "SET_BOTS_FROZEN") {
		arenaScene->DebugSetBotsFrozen(FindKVBool(tokens, "on", true));
		return "OK";
	}

	// SET_TRAINING_BOT on=0|1 -- トレーニングのデバッグ用ボット(スロット1)を出す/消す(ImGuiのBotEnabledと同じ。headlessだけ。ボット戦では何もしない)。
	if (cmd == "SET_TRAINING_BOT") {
		arenaScene->DebugSetTrainingBot(FindKVBool(tokens, "on", true));
		return "OK";
	}

	// SET_VELOCITY vx= vy= vz= [wx= wy= wz=] -- 車の初速/初角速度(検証用。SET_TRANSFORMの直後に使う)
	if (cmd == "SET_VELOCITY") {
		arenaScene->DebugSetCarVelocity(
			Vector3(FindKVFloat(tokens, "vx"), FindKVFloat(tokens, "vy"), FindKVFloat(tokens, "vz")),
			Vector3(FindKVFloat(tokens, "wx"), FindKVFloat(tokens, "wy"), FindKVFloat(tokens, "wz")),
			static_cast<int>(FindKVFloat(tokens, "slot", 0.0f)));	// slot=: 2台目以降の車(検証用。省略は0=従来どおり)
		return "OK";
	}

	// SET_BALL_VELOCITY vx= vy= vz= -- ボールの初速(検証用。SET_TRANSFORM target=ballの直後に使う)
	if (cmd == "SET_BALL_VELOCITY") {
		arenaScene->DebugSetBallVelocity(
			Vector3(FindKVFloat(tokens, "vx"), FindKVFloat(tokens, "vy"), FindKVFloat(tokens, "vz")));
		return "OK";
	}

	// SET_HIT_PARAMS multiplier= -- 追加インパルスの倍率を実行時に切り替える(検証用、省略時は変更しない)。
	// delay=は接触イベント駆動化(Bullet実接触で発動)により廃止されたため、指定されても無視する。
	if (cmd == "SET_HIT_PARAMS") {
		arenaScene->DebugSetHitParams(FindKVFloat(tokens, "multiplier", -1.0f));
		return "OK";
	}

	// SET_CAMERA_MODE mode=ball|car
	// SET_FLIP_PARAMS duration= max_ang_speed= pitch_lock= -- フリップの回転時間/フリップ専用最大角速度/終了後ピッチロックを実行時に切り替える(検証用、負の値は変更しない)
	if (cmd == "SET_FLIP_PARAMS") {
		arenaScene->DebugSetFlipParams(FindKVFloat(tokens, "duration", -1.0f), FindKVFloat(tokens, "max_ang_speed", -1.0f), FindKVFloat(tokens, "pitch_lock", -1.0f));
		return "OK";
	}

	// SET_POWERSLIDE_PARAMS rise= fall= lat_drag= hb_lat= -- パワースライドの上昇/下降の速さ[1/s]、速さを削る横摩擦の率K[1/s]、
	// ハンドブレーキ全開の横摩擦の係数を実行時に切り替える(検証用、省略した項目は変更しない。lat_drag=0で従来どおり速さを保つ)
	if (cmd == "SET_POWERSLIDE_PARAMS") {
		arenaScene->DebugSetPowerslideParams(FindKVFloat(tokens, "rise", -1.0f), FindKVFloat(tokens, "fall", -1.0f), FindKVFloat(tokens, "lat_drag", -1.0f), FindKVFloat(tokens, "hb_lat", -1.0f));
		return "OK";
	}

	// SET_CAMERA_DRIFT view_rate= basis_rate= turn_rate= -- ドリフト中・急旋回中のCarCamの調整値(1/s。CameraChase::SetDriftViewRateBoost/SetDriftBasisRateBoost/SetTurnRateBoost)を
	// 実行時に切り替える(検証用。ImGuiのCamera「ドリフト中のカメラ」のViewRateBoost/BasisRateBoost/TurnRateBoostと同じ値。0で従来どおり。省略した項目は変更しない)
	if (cmd == "SET_CAMERA_DRIFT") {
		arenaScene->DebugSetDriftCamera(FindKVFloat(tokens, "view_rate", -1.0f), FindKVFloat(tokens, "basis_rate", -1.0f), FindKVFloat(tokens, "turn_rate", -1.0f));
		return "OK";
	}

	// SET_BALLCAM_PARAMS hold_min= deadzone= gain= lag= cap= vmax= amax= (lag=ViewLag 0〜1、cap=視線の角速度・角加速度の上限 0/1、vmax=その角速度の上限[rad/s]、amax=角加速度の上限[rad/s^2]) -- ボールカム型6の調整値(CameraChase::DebugSetBallCam。ImGuiの「ボールカム(型6)」のHoldMinHeight[m]・HeadingDeadZone[度]・
	// HeadingGain[1/s]と同じ値)を実行時に切り替える(検証用、省略した項目は変更しない。hold_min=0で従来の保持)
	if (cmd == "SET_BALLCAM_PARAMS") {
		arenaScene->DebugSetBallCam(FindKVFloat(tokens, "hold_min", -1.0f), FindKVFloat(tokens, "deadzone", -1.0f), FindKVFloat(tokens, "gain", -1.0f), FindKVFloat(tokens, "lag", -1.0f), FindKVFloat(tokens, "cap", -1.0f), FindKVFloat(tokens, "vmax", -1.0f), FindKVFloat(tokens, "amax", -1.0f));
		return "OK";
	}

	// SET_WALL_PROTO outside= glass= flip= -- 壁の調整値(OutsideMargin[m]・OneSided・OneSidedFlip。ImGuiの同名の項目と同じ)を実行時に切り替える(検証用、-1の項目は変更しない。--rpcでは不許可)
	if (cmd == "SET_WALL_PROTO") {
		arenaScene->DebugSetWallProto(FindKVFloat(tokens, "outside", -1.0f), static_cast<int>(FindKVFloat(tokens, "glass", -1.0f)), static_cast<int>(FindKVFloat(tokens, "flip", -1.0f)));
		return "OK";
	}

	// SET_AUTOROLL enabled= require_throttle= damping= torque= -- 着地補助(オートロール)を実行時に切り替える(検証用、省略した項目は変更しない)
	if (cmd == "SET_AUTOROLL") {
		arenaScene->DebugSetAutoRoll(static_cast<int>(FindKVFloat(tokens, "enabled", -1.0f)), static_cast<int>(FindKVFloat(tokens, "require_throttle", -1.0f)), FindKVFloat(tokens, "damping", -1.0f), FindKVFloat(tokens, "torque", -1.0f));
		return "OK";
	}

	// SET_STEER_FF enabled=0/1 time= gain= max_dist= body_weight= -- カーブ先読みFF(Car::ComputeSteerFeedforward)の有効/無効・
	// 先読み時間[秒]・倍率・先読み距離の上限[m]と、既存の先読みの「車体の向きの目標へ混ぜる法線の重み」を実行時に
	// 切り替える(検証用、省略した項目は変更しない)。
	if (cmd == "SET_STEER_FF") {
		arenaScene->DebugSetSteerFF(static_cast<int>(FindKVFloat(tokens, "enabled", -1.0f)), FindKVFloat(tokens, "time", -1.0f), FindKVFloat(tokens, "gain", -1.0f), FindKVFloat(tokens, "max_dist", -1.0f), FindKVFloat(tokens, "body_weight", -1.0f));
		return "OK";
	}

	// SET_CAMERA_MODE mode=ball|car [via=toggle] -- 既定は従来の切り替え(SetMode。0.4秒の直線補間)。via=toggle はプレイヤーのキー・ボタンと同じ ToggleMode を通す。
	// via=toggle is a permanent test hook, not a temporary switch: it lets tests/headless/camera_switch.ps1 drive the player's
	// CarCam/BallCam switch (rotate around the car, 0.29 s ease-out). Without via=, the old 0.4 s straight blend is used (same as spectate / replay).
	if (cmd == "SET_CAMERA_MODE") {
		arenaScene->DebugSetCameraMode(FindKV(tokens, "mode", "car") == "ball", FindKV(tokens, "via", "") == "toggle");
		return "OK";
	}

	// GET_CAMERA_SWITCH -- read-only state of the CarCam/BallCam switch (for tests; changes nothing).
	//   seconds / power = the switch length and ease-out power (constants), active = the player's rotate switch is running,
	//   u = its time progress 0..1 (before easing), arc / view_arc = the two factors of the horizontal-rotation weight,
	//   blend_t = the old 0.4 s straight blend progress (1 = not blending; spectate / replay / plain SET_CAMERA_MODE), mode = ball|car.
	if (cmd == "GET_CAMERA_SWITCH") {
		const CameraChase& cam = arenaScene->DebugGetCamera();
		char buf[256];
		std::snprintf(buf, sizeof(buf), "OK seconds=%.3f power=%.2f active=%d u=%.4f arc=%.4f view_arc=%.4f blend_t=%.4f mode=%s",
			CameraChase::GetSwitchSeconds(), CameraChase::GetSwitchEasePower(), cam.IsSwitchBlendActive() ? 1 : 0, cam.GetSwitchBlendU(),
			cam.GetSwitchArcWeight(), cam.GetSwitchViewArcWeight(), cam.GetModeBlendT(), cam.GetMode() == CameraChase::Mode::BallCam ? "ball" : "car");
		return buf;
	}

	// SET_CAMERA_LOOK [stick_x=] [stick_y=] [mouse_x=] [mouse_y=] -- permanent test hook (2026-12-02, tests/headless/camera_look_axis.ps1).
	//   Injects the camera look (swivel) into the normal look path (spectate does not read the camera look since 2026-12-15):
	//   stick_x/stick_y = raw right stick -1..1 (up is positive), kept until 0 is sent, passed through the same Xbox dead zone and speed
	//   (2.5 rad/s x Swivel/4 at full tilt) as the real stick; mouse_x/mouse_y = mouse movement in pixels, used once on the next update
	//   with the real mouse sensitivity (0.003 rad/pixel x Swivel/4). The look still recenters every frame as usual.
	if (cmd == "SET_CAMERA_LOOK") {
		arenaScene->DebugCameraLook(FindKVFloat(tokens, "stick_x", -1000.0f), FindKVFloat(tokens, "stick_y", -1000.0f),
			FindKVFloat(tokens, "mouse_x", -1000.0f), FindKVFloat(tokens, "mouse_y", -1000.0f));
		return "OK";
	}

	// GET_CAMERA_LOOK -- read-only look state (for tests; changes nothing). yaw_deg / pitch_deg = the manual look offsets,
	//   axis_weight = 0 world-up axis .. 1 screen-up axis (last CarCam frame with a look), extra_push = metres the arena clamp pushed
	//   the looked camera beyond the push it had without the look, reaim_deg = how far the view was turned back toward the car for it,
	//   stick = the injected stick (SET_CAMERA_LOOK), mode = ball|car.
	if (cmd == "GET_CAMERA_LOOK") {
		const CameraChase& cam = arenaScene->DebugGetCamera();
		char buf[384];
		std::snprintf(buf, sizeof(buf), "OK yaw_deg=%.4f pitch_deg=%.4f axis_weight=%.4f extra_push=%.4f reaim_deg=%.4f stick=%.3f,%.3f mode=%s",
			DirectX::XMConvertToDegrees(cam.GetManualYawOffset()), cam.GetManualPitchOffsetDegrees(),
			cam.GetLookAxisWeight(), cam.GetLookExtraPush(), cam.GetLookReaimDegrees(),
			arenaScene->DebugInjectedCameraLookStickX(), arenaScene->DebugInjectedCameraLookStickY(),
			cam.GetMode() == CameraChase::Mode::BallCam ? "ball" : "car");
		return buf;
	}

	// SAVE_SETTINGS group= / LOAD_SETTINGS group= -- ImGuiの「保存」「保存値を読み込む」と同じ処理(検証用)。
	// group: Camera / Car / Ball / Arena / Bot / Physics / Match / Effect / Hud / Render / Sound / KeyBindings。
	if (cmd == "SAVE_SETTINGS" || cmd == "LOAD_SETTINGS") {
		const std::string group = FindKV(tokens, "group", "");
		if (group.empty()) {
			return "ERR missing_group";
		}
		if (cmd == "SAVE_SETTINGS") {
			arenaScene->DebugSaveSettings(group.c_str());
		} else {
			arenaScene->DebugLoadSettings(group.c_str());
		}
		return "OK";
	}

	// SET_GOAL_FRAME [style=0|1|auto] [width=<m>] [lift=<m>] [color=r,g,b|off] [floor_line=0|1] [floor_lift=<m>] [floor_color=r,g,b|off]
	//   [fault=none|width|inside|lift|nodraw|floorgap|floorlift|floornodraw]
	//   (floor_*: ゴールの前の床の線。2026-12-07。floorgap=床の線をすき間を空けて置きつなぎを作らない、floorlift=浮かせすぎ、floornodraw=床の線だけ描いたことにして描かない)
	//   -- ゴールの開口部の色の帯(gameplay/GoalFrameBand。2026-12-01)をその場で変える(計測・撮影・テスト用。style・color・fault は保存しない一時の値。
	//   width・lift は ImGui と同じ変数を変えるので、ImGui の「保存」を押すと Arena.ini に書かれる)。帯の値・色・fault は帯のメッシュだけを作り直す(物理・管には触れない)。
	//   fault=width/inside/lift は帯の形をわざと間違える、nodraw は描いたことにして描かない(テストが FAIL を出せることの確認用)。応答は GET_GOAL_FRAME と同じ。
	// GET_GOAL_FRAME -- 帯と管の状態(読み取りだけ)。ArenaScene の中だけ。帯の検査値(内側の辺・幅・壁の面からのずれ・開口部の内側の点)、
	//   物理と管の頂点のハッシュ、作り直しの回数、描いた回数。どちらも --rpc でも許可。
	// Goal frame hits (2026-12-01, gameplay/GoalPostHit). ArenaScene only. All allowed in --rpc.
	// GET_GOAL_POST -- detector stats (read only) and the current settings (Sound.ini Detection) / judging range.
	// SET_GOAL_POST fault=none|range|floor|nocooldown -- breaks the detector on purpose (tests must then FAIL). Not saved; kept until changed.
	// GOAL_POST_SELFTEST -- pure checks of the rim distance / part / range / floor / speed / cooldown (fails while a fault is set).
	if (cmd == "GET_GOAL_POST" || cmd == "SET_GOAL_POST") {
		if (cmd == "SET_GOAL_POST") {
			const std::string f = FindKV(tokens, "fault", "");
			if (!f.empty()) {
				GoalPostHit::Fault fault = GoalPostHit::Fault::None;
				if (!GoalPostHit::ParseFault(f, fault)) return "ERR bad_fault";
				GoalPostHit::SetFault(fault);
			}
		}
		const GoalPostHit::Stats& st = arenaScene->GetGoalPostDetector().GetStats();
		const GoalFrameBandParams band = arenaScene->GetArena().GetGoalFrameBandParams();
		char buf[600];
		std::snprintf(buf, sizeof(buf),
			"OK evaluated=%u hits=%u suppressed=%u far=%u floor=%u slow=%u nearest=%.4f last_goal=%d last_part=%d last_distance=%.4f last_reason=%s "
			"min_approach=%.3f cooldown=%.3f margin=%.3f band_width=%.3f range=%.3f replaces_bounce=%d car_volume=%.3f fault=%s",
			st.evaluated, st.hits, st.suppressed, st.rejectedFar, st.rejectedFloor, st.rejectedSlow, st.nearestDistance,
			st.last.goal, st.last.part, st.last.distance, st.last.reason,
			SoundSettings::GoalPostMinApproach(), SoundSettings::GoalPostCooldown(), SoundSettings::GoalPostMargin(), band.width,
			band.width + SoundSettings::GoalPostMargin(), SoundSettings::GoalPostReplacesBounce() ? 1 : 0, SoundSettings::GoalPostCarVolume(),
			GoalPostHit::FaultName(GoalPostHit::GetFault()));
		return buf;
	}
	if (cmd == "GOAL_POST_SELFTEST") {
		std::string report;
		int checks = 0;
		GoalPostHit::SelfTest(report, checks);
		return "OK " + report;
	}
	if (cmd == "SET_GOAL_FRAME" || cmd == "GET_GOAL_FRAME") {
		// Arena は ArenaScene が書き換え可能な形で持っている。ArenaScene を変えないため、検証用のこの RPC の中だけ const を外す。
		// NOTE: this const_cast is for this debug/verification RPC only (SET_GOAL_FRAME / GET_GOAL_FRAME). The Arena object itself is not const
		// (ArenaScene owns it as a plain member), so writing through it is safe here. Game code must NOT do this: gameplay and drawing code
		// should only use ArenaScene::GetArena() as a read-only reference.
		Arena& arena = const_cast<Arena&>(arenaScene->GetArena());
		Arena::GoalFrameDebug& dbg = arena.GoalFrameDebugRef();
		if (cmd == "SET_GOAL_FRAME") {
			bool rebuild = false;
			const std::string st = FindKV(tokens, "style", "");
			if (st == "0" || st == "1") dbg.styleOverride = std::atoi(st.c_str());
			else if (st == "auto") dbg.styleOverride = -1;
			else if (!st.empty()) return "ERR bad_style";
			const std::string w = FindKV(tokens, "width", "");
			if (!w.empty()) {
				const float v = static_cast<float>(std::atof(w.c_str()));
				if (!(v >= 0.05f && v <= 1.5f)) return "ERR bad_width";
				arena.GoalFrameBandWidth = v; rebuild = true;
			}
			const std::string l = FindKV(tokens, "lift", "");
			if (!l.empty()) {
				const float v = static_cast<float>(std::atof(l.c_str()));
				if (!(v >= 0.0f && v <= 0.3f)) return "ERR bad_lift";
				arena.GoalFrameBandLift = v; rebuild = true;
			}
			const std::string col = FindKV(tokens, "color", "");
			if (col == "off") { dbg.colorOverride = false; rebuild = true; }
			else if (!col.empty()) {
				float r = 0, g = 0, b = 0;
				if (sscanf_s(col.c_str(), "%f,%f,%f", &r, &g, &b) != 3) return "ERR bad_color";
				dbg.colorOverride = true; dbg.color[0] = r; dbg.color[1] = g; dbg.color[2] = b; rebuild = true;
			}
			// Floor line in front of the goal (2026-12-07): floor_line=0|1 and floor_lift= change the same variables as ImGui (saved by the ImGui save button);
			// floor_color= is a test-only colour for the floor line alone (not saved).
			const std::string fl = FindKV(tokens, "floor_line", "");
			if (fl == "0" || fl == "1") { arena.GoalFloorLineEnabled = (fl == "1"); rebuild = true; }
			else if (!fl.empty()) return "ERR bad_floor_line";
			const std::string flf = FindKV(tokens, "floor_lift", "");
			if (!flf.empty()) {
				const float v = static_cast<float>(std::atof(flf.c_str()));
				if (!(v >= 0.0f && v <= 0.1f)) return "ERR bad_floor_lift";
				arena.GoalFloorLineLift = v; rebuild = true;
			}
			const std::string fcol = FindKV(tokens, "floor_color", "");
			if (fcol == "off") { dbg.floorColorOverride = false; rebuild = true; }
			else if (!fcol.empty()) {
				float r = 0, g = 0, b = 0;
				if (sscanf_s(fcol.c_str(), "%f,%f,%f", &r, &g, &b) != 3) return "ERR bad_floor_color";
				dbg.floorColorOverride = true; dbg.floorColor[0] = r; dbg.floorColor[1] = g; dbg.floorColor[2] = b; rebuild = true;
			}
			const std::string f = FindKV(tokens, "fault", "");
			if (f == "none") { dbg.fault = 0; dbg.noDraw = false; dbg.floorFault = 0; dbg.floorNoDraw = false; rebuild = true; }
			else if (f == "width") { dbg.fault = 1; rebuild = true; }
			else if (f == "inside") { dbg.fault = 2; rebuild = true; }
			else if (f == "lift") { dbg.fault = 3; rebuild = true; }
			else if (f == "nodraw") { dbg.noDraw = true; }
			else if (f == "floorgap") { dbg.floorFault = 1; rebuild = true; }
			else if (f == "floorlift") { dbg.floorFault = 2; rebuild = true; }
			else if (f == "floornodraw") { dbg.floorNoDraw = true; }
			else if (!f.empty()) return "ERR bad_fault";
			if (rebuild) arena.RebuildGoalFrameBand();
		}
		const Arena::GoalFrameInfo& gi = arena.GetGoalFrameInfo();
		char buf[1500];
		std::snprintf(buf, sizeof(buf),
			"OK style_setting=%d style=%d style_override=%d width=%.3f lift=%.3f band_vertices=%d band_triangles=%d path_points=%d corner_radius=%.4f "
			"inner_edge_error=%.6f outer_width_error=%.6f surface_error=%.6f inside_opening=%d band_rebuilds=%d regenerates=%d "
			"tube_draws=%d band_draws=%d skipped_draws=%d physics_hash=%016llx tube_hash=%016llx tube_vertices=%d fault=%d nodraw=%d color_override=%d "
			"goal_half_width=%.3f goal_top=%.4f tube_radius=%.3f forward_offset=%.3f band_hash=%016llx "
			"floor_line=%d floor_lift=%.3f floor_vertices=%d floor_triangles=%d floor_foot_match=%d/%d floor_joint_match=%d/%d "
			"floor_lift_error=%.6f floor_width_error=%.6f floor_extent_error=%.6f floor_into_opening=%d floor_joint_clearance=%.4f "
			"floor_draws=%d floor_skipped_draws=%d floor_fault=%d floor_nodraw=%d floor_color_override=%d floor_hash=%016llx",
			arena.GoalPostStyle, arena.EffectiveGoalPostStyle(), dbg.styleOverride, arena.GoalFrameBandWidth, arena.GoalFrameBandLift,
			gi.bandVertices, gi.bandTriangles, gi.bandPathPoints, gi.bandCornerRadius,
			gi.innerEdgeError, gi.outerWidthError, gi.surfaceError, gi.insideOpening, gi.bandRebuilds, gi.regenerates,
			gi.tubeDraws, gi.bandDraws, gi.skippedDraws, static_cast<unsigned long long>(gi.physicsHash), static_cast<unsigned long long>(gi.tubeHash), gi.tubeVertices,
			dbg.fault, dbg.noDraw ? 1 : 0, dbg.colorOverride ? 1 : 0,
			arena.GoalHalfWidth, arena.GetEffectiveGoalHeight(), arena.GoalPostTubeRadius, arena.GoalPostForwardOffset,
			static_cast<unsigned long long>(gi.bandHash),
			arena.GoalFloorLineEnabled ? 1 : 0, arena.GoalFloorLineLift, gi.floorVertices, gi.floorTriangles,
			gi.floorFootMatches, gi.floorFootTotal, gi.floorJointMatches, gi.floorJointTotal,
			gi.floorLiftError, gi.floorWidthError, gi.floorExtentError, gi.floorIntoOpening, gi.floorJointClearance,
			gi.floorDraws, gi.floorSkippedDraws, dbg.floorFault, dbg.floorNoDraw ? 1 : 0, dbg.floorColorOverride ? 1 : 0,
			static_cast<unsigned long long>(gi.floorHash));
		return buf;
	}

	if (cmd == "GET_ARENA_PARAMS") {
		const Arena& arena = arenaScene->GetArena();
		char buf[512];
		std::snprintf(buf, sizeof(buf),
			"OK field_width=%.2f field_height=%.2f field_depth=%.2f corner_bevel=%.2f "
			"floor_ramp_radius=%.2f ceiling_ramp_radius=%.2f goal_half_width=%.2f "
			"goal_height=%.4f goal_depth=%.2f goal_tunnel_radius=%.2f effective_goal_height=%.4f",
			Arena::FieldWidth, Arena::FieldHeight, Arena::FieldDepth, arena.CornerBevel,
			arena.FloorRampRadius, arena.CeilingRampRadius, arena.GoalHalfWidth,
			arena.GoalHeight, arena.GoalDepth, arena.GoalTunnelRadius, arena.GetEffectiveGoalHeight());
		return std::string(buf);
	}

	return "ERR unknown_command";
}

std::string DispatchDebugCommand(const std::string& line, uint64_t fixedDeltaMicroseconds, DebugCommandMode mode)
{
	// ';'を含まない行は従来どおり1コマンドとして処理する(既存のheadless/テストの挙動を変えない)。
	// コマンド引数・応答のどちらにも';'や'|'を含むものは無い(GET_STATE等は数値とキーだけ)ので、
	// 区切り文字の衝突は起きない。
	if (line.find(';') == std::string::npos) {
		return DispatchOne(line, fixedDeltaMicroseconds, mode);
	}

	// バッチ: 1回の呼び出しの中で全コマンドを順に実行する。ゲームの更新(gameupdate)は呼び出しの外
	// (メインループ)でしか進まないため、コマンドの間で物理は1ティックも進まない(=原子的)。
	std::vector<std::string> commands;
	size_t start = 0;
	while (start <= line.size()) {
		const size_t semi = line.find(';', start);
		const size_t end = (semi == std::string::npos) ? line.size() : semi;
		const std::string one = Trim(line.substr(start, end - start));
		if (!one.empty()) {
			commands.push_back(one);
		}
		if (semi == std::string::npos) {
			break;
		}
		start = semi + 1;
	}
	if (commands.empty()) {
		return "ERR empty_command";
	}
	if (commands.size() > kMaxBatchCommands) {
		return "ERR batch_too_long max=" + std::to_string(kMaxBatchCommands);
	}

	std::string response;
	for (size_t i = 0; i < commands.size(); ++i) {
		const std::string r = DispatchOne(commands[i], fixedDeltaMicroseconds, mode);
		if (i > 0) {
			response += " | ";
		}
		response += r;
		if (r.rfind("ERR", 0) == 0) {
			break;	// 以降は実行しない(最後の応答がERRなら、そこで止まったことが分かる)
		}
	}
	return response;
}

void RpcServiceFrame()
{
	// 1) 切断されたら、注入中の入力を解除して人が操作を取り戻せるようにする。
	//    先に確認するのは、新しいクライアントのコマンドが来る前に古い注入入力を片付けるため。
	if (DebugRpcServer::ConsumeClientDisconnected()) {
		ArenaScene* arenaScene = dynamic_cast<ArenaScene*>(SceneManager::GetCurrentScene());
		if (arenaScene && arenaScene->IsExternalCarInputActive()) {
			arenaScene->ClearExternalCarInput();
			LOG_INFO("Rpc", "client disconnected: injected car input released");
		}
	}

	// 2) 保留中のコマンドを1行処理する(STEPは許可表で拒否されるので、fixedDeltaは使われない)。
	DebugRpcServer::DrainAndDispatch([](const std::string& line) {
		return DispatchDebugCommand(line, 0, DebugCommandMode::Rpc);
	});
}
