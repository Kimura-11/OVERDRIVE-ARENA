#pragma once
//==============================================================================
// Logger.h
//
//   デバッグ支援用の構造化ロガーです(ClaudeCode等がビルド後にログファイルを
//   読んで挙動を確認できるようにするための新規モジュール)。既存のゲーム
//   ロジック・物理・描画コードとは完全に分離したファイルとして実装しており、
//   組み込み側はInit()/Shutdown()と各LOG_*マクロの呼び出しを追加するだけで済む。
//
//   出力形式(1行1エントリ、タイムスタンプ・レベル・カテゴリ付き):
//     [2026-09-17 15:32:10.123] [INFO ] [Physics] car grounded at y=0.32
//
//   スレッド安全性: DebugRpcServer(system/DebugRpcServer.h)の受信スレッドと
//   メインスレッドの両方から呼ばれる可能性があるため、内部でmutexにより
//   直列化している。
//
//   フラッシュ: 呼び出しごとに即座にファイルへflushする(ClaudeCodeがプロセス
//   実行中でもログファイルを読めるようにするため)。デバッグ専用機能で呼び出し
//   頻度も低い想定のため、パフォーマンスへの影響は問題にならない——毎フレームの
//   ホットパス(gameupdate/gamedraw内の毎フレーム実行部分など)から呼ばないこと。
//==============================================================================
#include <cstdint>

enum class LogLevel {
	Debug,
	Info,
	Warn,
	Error,
};

class Logger {
public:
	// ログファイルを開く(既存ファイルがあれば切り詰めて上書きする——実行ごとに
	// 前回のログが混ざらないようにするため)。親ディレクトリが無ければ作成する。
	// gameinit()の先頭付近で一度だけ呼ぶ想定。
	static void Init(const char* filePath = "logs/game.log");

	// ログファイルを閉じる。gamedispose()の末尾付近で一度だけ呼ぶ想定
	// (Init()が呼ばれていない場合でも安全に呼べる)。
	static void Shutdown();

	// 1行分のログを出力する(printf互換の書式指定)。LOG_DEBUG/INFO/WARN/ERROR
	// マクロ経由で呼ぶのが基本(直接呼んでも問題ない)。Init()より前に呼ばれた
	// 場合は何もしない(ログファイルが無いため)。
	static void Log(LogLevel level, const char* category, const char* fmt, ...);
};

#define LOG_DEBUG(category, ...) Logger::Log(LogLevel::Debug, category, __VA_ARGS__)
#define LOG_INFO(category, ...)  Logger::Log(LogLevel::Info,  category, __VA_ARGS__)
#define LOG_WARN(category, ...)  Logger::Log(LogLevel::Warn,  category, __VA_ARGS__)
#define LOG_ERROR(category, ...) Logger::Log(LogLevel::Error, category, __VA_ARGS__)
