#pragma once
//==============================================================================
// DebugRpcServer.h
//
//   ヘッドレスモード(--headless)と--rpcモード(通常起動 + RPC)で使う、自動テスト・
//   デバッグ支援用TCPブリッジです。
//   127.0.0.1のみにbindし(外部には一切公開しない)、改行区切りの単純なテキスト
//   コマンドを1接続ずつ受け付けます。JSON等の複雑な形式は使いません
//   (MCPのJSON-RPCを実際に喋るのは、Game.exeの外にいる別プログラムMcpBridge.exeの
//   役目です)。
//
//   受信スレッド(Start()が起動する)は1行読むごとにコマンドを1件だけ保持し、
//   メインスレッド側がヘッドレスループの中で毎tick DrainAndDispatch()を呼んで
//   処理します(ArenaScene/MatchState等のゲーム状態はメインスレッドからしか
//   触れないという前提を崩さないための構成)。DebugRpcServer自体はトランスポート層
//   のみを担当し、コマンド文字列の意味(GET_STATE等)は一切解釈しません
//   (game.cppのDispatchDebugCommand()が解釈します)。
//
//   NOTE: 同時に処理できるコマンドは常に1件のみ(受信スレッドは次の行を読む前に
//   必ずメインスレッドからの応答を待つ)。自動テスト用途では1接続・逐次実行で
//   十分なため、複数接続の同時受付やパイプライン化はスコープ外としている。
//==============================================================================
#include <cstdint>
#include <string>
#include <functional>

class DebugRpcServer {
public:
	// port番のTCPポートで127.0.0.1への待受を開始する(別スレッドで接続受理・
	// 行読み取りを行う)。ヘッドレスモード時、gameinit()から一度だけ呼ぶ想定。
	static void Start(uint16_t port);

	// 待受スレッドを停止する。gamedispose()から呼ぶ想定。
	static void Stop();

	// handlerは「受信した1行のコマンド文字列」を受け取り、「返す1行のレスポンス
	// 文字列」を返す関数。メインスレッドから見て安全なタイミング(ヘッドレスループの
	// 毎tick)でのみ呼ばれることを前提にしている。保留中のコマンドが無ければ何もせず
	// falseを返す(戻り値はgameheadlessloop()が「今tickは実際に処理したか」を見て、
	// アイドル時に短くスリープするかどうかを判断するために使う)。
	using CommandHandler = std::function<std::string(const std::string&)>;
	static bool DrainAndDispatch(const CommandHandler& handler);

	// 接続していたクライアントが切断してから、まだ誰もこの関数で確認していなければtrueを返し
	// (同時にフラグを下ろす)、そうでなければfalseを返す。--rpcモードで、Claudeが注入した入力を
	// 切断時に自動解除するために使う(人が操作を取り戻せなくなるのを防ぐ)。メインスレッド専用。
	static bool ConsumeClientDisconnected();
};
