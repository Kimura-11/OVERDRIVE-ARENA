#include "AppConfig.h"
#include <Windows.h>
#include <shellapi.h>
#include <string>

#pragma comment(lib, "shell32.lib")

namespace {
	AppConfig g_appConfig{};
}

AppConfig ParseAppConfig()
{
	AppConfig config{};

	int argc = 0;
	LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
	if (argv == nullptr) {
		return config;
	}

	// argv[0]は実行ファイル自身のパスなので1から見る。
	for (int i = 1; i < argc; ++i) {
		std::wstring arg = argv[i];
		if (arg == L"--headless") {
			config.headless = true;
		} else if (arg == L"--rpc") {
			config.rpc = true;
		} else if (arg == L"--arena" || arg.rfind(L"--arena=", 0) == 0) {
			config.startInArena = true;
			config.startArenaTraining = (arg == L"--arena=Training");
		} else if (arg == L"--windowed") {
			config.windowed = true;
		} else if (arg == L"--nosound") {
			config.noSound = true;
		} else if (arg == L"--sound-simulate-failure") {
			config.soundSimulateFailure = true;
		} else if (arg == L"--assist=on") {
			config.assist = 1;
		} else if (arg == L"--assist=off") {
			config.assist = 0;
		} else if (arg == L"--bot=old") {
			config.bot = 0;
		} else if (arg == L"--bot=new") {
			config.bot = 1;
		} else if (arg == L"--fullscreen") {
			config.fullscreen = true;
		} else if (arg.rfind(L"--port=", 0) == 0) {
			const std::wstring value = arg.substr(7);
			config.rpcPort = static_cast<uint16_t>(std::wcstoul(value.c_str(), nullptr, 10));
		}
	}

	LocalFree(argv);

	// --headlessと--rpcは両立しない(headlessはgameloop()を使わず、STEPで時間を進める別モードのため)。
	// 既存のheadlessの挙動を変えないよう、同時指定ならheadlessを優先して--rpcを無視する。
	if (config.headless && config.rpc) {
		config.rpc = false;
		config.rpcIgnored = true;
	}
	return config;
}

const AppConfig& GetAppConfig()
{
	return g_appConfig;
}

void SetAppConfig(const AppConfig& config)
{
	g_appConfig = config;
}
