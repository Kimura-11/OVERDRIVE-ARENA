#pragma once
//==============================================================================
// DebugCommandDispatcher.h
//
//   DebugRpcServer(system/DebugRpcServer.h)が受け取った1行のテキストコマンドを
//   解釈し、ゲーム側(SceneManager/ArenaScene/GameModeState/MatchState)を実際に
//   操作・参照して応答文字列を組み立てます。DebugRpcServer自体はトランスポート層
//   (TCPソケット・行の読み書き)しか知らないため、コマンドの意味づけはこちらに
//   分離しています——game.cpp(Shift-JIS、Perlでの編集が必要なファイル)への
//   変更を最小限にするため、新規コードはこちらのUTF-8ファイル側にまとめている。
//
//   対応コマンド一覧はDebugCommandDispatcher.cppの実装コメントを参照。
//==============================================================================
#include <string>
#include <cstdint>

// lineは改行を含まない1コマンド分の文字列。fixedDeltaMicrosecondsはSTEPコマンドが
// gameupdate()を呼ぶ際に使う固定deltaです(ヘッドレスループはFPSクラスを使わず
// 固定deltaで進めるため——理由はgame.cppのgameheadlessloop()コメント参照)。
// 戻り値は改行を含まない1行のレスポンス文字列(DebugRpcServer側で改行が付与される)。
//
// modeはコマンドを受け付ける起動モード。Headless(既定)は従来どおり全コマンドが使える。
// Rpc(--rpc、通常起動 + RPC)では、STEPなど許可されないコマンドは
// "ERR not_allowed_in_rpc_mode cmd=<名前>" を返す(許可表はDebugCommandDispatcher.cppの
// kCommandPolicies)。
//
// lineに';'が含まれる場合は、';'で区切った複数コマンドを1回の呼び出しの中で順に実行する
// (バッチ)。各コマンドの間でゲームの更新(物理)は進まないため、RESET_MATCH ; SET_TRANSFORM ;
// SET_VELOCITY のような状態の組み立てが原子的になる。応答は各コマンドの応答を" | "で連結し、
// ERRを返したコマンドがあればそこで打ち切る(それ以降は実行しない)。';'を含まない行は従来どおり。
enum class DebugCommandMode {
	Headless,
	Rpc,
};
std::string DispatchDebugCommand(const std::string& line, uint64_t fixedDeltaMicroseconds,
	DebugCommandMode mode = DebugCommandMode::Headless);

// --rpcモードで、通常のgameloop()から毎フレーム(gameupdate()の直前に)1回呼ぶ。
//   1) クライアントが切断していたら、注入中の入力(SET_CAR_INPUT)を自動解除する。
//   2) 保留中のRPCコマンドが1行あれば処理する(Rpcモードの許可表を適用)。
// 受信スレッドはブロックしないので、フレームを止めることはない。
void RpcServiceFrame();
