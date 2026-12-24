#include "Logger.h"
#include <cstdio>
#include <cstdarg>
#include <mutex>
#include <chrono>
#include <ctime>
#include <string>
#include <share.h>
#include <Windows.h>

namespace {
	FILE* g_logFile = nullptr;
	std::mutex g_logMutex;

	const char* LevelToString(LogLevel level)
	{
		switch (level) {
		case LogLevel::Debug: return "DEBUG";
		case LogLevel::Info:  return "INFO ";
		case LogLevel::Warn:  return "WARN ";
		case LogLevel::Error: return "ERROR";
		}
		return "?????";
	}

	// filePathの親ディレクトリ("logs/game.log" -> "logs")を、無ければ作成する。
	// このプロジェクトでの用途上、1階層分のディレクトリだけを想定している
	// (それ以上のネストが必要になった場合はCreateDirectoryAを複数回呼ぶよう
	// 拡張すること)。
	void EnsureParentDirectoryExists(const char* filePath)
	{
		const std::string path(filePath);
		const size_t slash = path.find_last_of("/\\");
		if (slash == std::string::npos) {
			return;
		}
		const std::string dir = path.substr(0, slash);
		CreateDirectoryA(dir.c_str(), nullptr);
	}
}

void Logger::Init(const char* filePath)
{
	std::lock_guard<std::mutex> lock(g_logMutex);
	if (g_logFile) {
		std::fclose(g_logFile);
		g_logFile = nullptr;
	}
	EnsureParentDirectoryExists(filePath);
	// NOTE(修正): plain fopen_s()/fopen()はWindows上ではデフォルトで排他的な
	// 共有モードで開くため、プロセスが実行中の間は他プロセス(ClaudeCode含む)から
	// このファイルを読めなかった(実際に検証して確認済み)。_fsopen()に
	// _SH_DENYWR(自分以外の書き込みだけ拒否し、読み込みは許可する)を明示的に
	// 指定することで、Game.exe実行中でもログファイルをtail的に読めるようにする。
	g_logFile = _fsopen(filePath, "w", _SH_DENYWR);
}

void Logger::Shutdown()
{
	std::lock_guard<std::mutex> lock(g_logMutex);
	if (g_logFile) {
		std::fclose(g_logFile);
		g_logFile = nullptr;
	}
}

void Logger::Log(LogLevel level, const char* category, const char* fmt, ...)
{
	std::lock_guard<std::mutex> lock(g_logMutex);
	if (!g_logFile) {
		return;
	}

	const auto now = std::chrono::system_clock::now();
	const auto nowMs = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;
	const std::time_t nowSec = std::chrono::system_clock::to_time_t(now);
	std::tm tmBuf{};
	localtime_s(&tmBuf, &nowSec);

	char timeBuf[32];
	std::snprintf(timeBuf, sizeof(timeBuf), "%04d-%02d-%02d %02d:%02d:%02d.%03d",
		tmBuf.tm_year + 1900, tmBuf.tm_mon + 1, tmBuf.tm_mday,
		tmBuf.tm_hour, tmBuf.tm_min, tmBuf.tm_sec, static_cast<int>(nowMs.count()));

	std::fprintf(g_logFile, "[%s] [%s] [%s] ", timeBuf, LevelToString(level), category);

	va_list args;
	va_start(args, fmt);
	std::vfprintf(g_logFile, fmt, args);
	va_end(args);

	std::fprintf(g_logFile, "\n");
	std::fflush(g_logFile);
}
