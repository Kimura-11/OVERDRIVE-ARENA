#pragma once
//==============================================================================
// AppConfig.h
//
//   ヘッドレスモード(自動テスト・デバッグ支援用のMCP連携、計画書参照)のための
//   コマンドライン設定です。main()がGetCommandLineW()を1回だけ解析してここへ
//   格納し、以降Application::Run()/game.cppがこれを参照して、ウィンドウを
//   非表示にする・描画をスキップする・DebugRpcServerを起動する、といった分岐を
//   行います。
//
//   対応するコマンドライン引数:
//     --headless      ヘッドレスモードを有効にする(ウィンドウは生成するが
//                      非表示のまま、gamedraw()を呼ばず、DebugRpcServerを起動する)
//     --rpc           通常起動(ウィンドウ表示・描画・65FPS制御はそのまま)のまま、DebugRpcServerも
//                      起動する。人が画面を見ながら、Claude側がRPCで入力注入・状態取得を行うためのモード。
//                      STEP等は拒否される(許可コマンドはDebugCommandDispatcher.cppの表を参照)。
//                      --headlessと同時に指定された場合は--rpcを無視する(rpcIgnoredをtrueにする)。
//     --port=NNNN     DebugRpcServerが待ち受けるTCPポート(省略時7777。--headless/--rpc共通)
//     --arena[=Training|VsBot]  タイトル/モード選択を飛ばして、起動直後にArenaSceneを開く(目視確認・スクリーンショット用。
//                      省略時の値はVsBot。通常のウィンドウ表示で使う)
//     --windowed      枠つきの1280x720のウィンドウで起動する(全画面にしない)。
//     --fullscreen    枠なし全画面ウィンドウで起動する(--rpcでも全画面にしたいとき)。--windowedと同時なら--windowedが優先。
//                      起動時の表示モードの決まり方(上から優先): --windowed > --headless(常にウィンドウ) > --fullscreen >
//                      --rpc(ウィンドウ) > settings/Render.iniのFullscreen > 既定(全画面)。実行中はF11 / Alt+Enterで切り替える。
//     --nosound       サウンドをNullBackend(音を出さない)で動かす。声の数・最小間隔・奪い合いの規則は動くので、音声デバイスの無いPCでも
//                      検証できる。--headlessのときはサウンドそのものを作らないので無関係。
//     --sound-simulate-failure  音声の初期化が失敗したことにして、警告ログを出してNullBackendへ落ちる道筋を試す(検証用)。
//     --assist=on|off  アシスト全体のオン・オフをこの起動だけ上書きする(settings/Assist.ini の Master/Enabled より優先。保存しない)。
//                      指定しなければ Assist.ini の値(既定ON。個々のアシストは既定OFF)に従う。Releaseにはアシストの設定UIが無いので、切り替えはこの引数かAssist.iniの手編集。
//     --bot=old|new   ボットの頭脳をこの起動だけ決める(old=今のボット、new=新しいボット。保存しない)。指定しなければ BotAI::kDefaultBrain。
//                      実行中は Debug の Bot AI のウインドウと RPC SET_BOT_BRAIN で上書きできる(Release にはウインドウが無いので、この引数が保険)。
//==============================================================================
#include <cstdint>

// ゲームのバージョン表記(タイトル画面の右下に "VER " + この値 で出す)。変えるときはここだけ。
constexpr const char* kGameVersion = "0.1";

struct AppConfig {
	bool headless = false;
	bool rpc = false;			// --rpc: 通常起動 + RPC(headlessと排他。両方指定ならheadlessが優先)
	bool rpcIgnored = false;	// --headless --rpc が同時に指定され、--rpcを無視したときtrue(起動時に警告ログを出す)
	uint16_t rpcPort = 7777;
	bool startInArena = false;
	bool startArenaTraining = false;
	bool windowed = false;		// --windowed: 枠つきのウィンドウで起動する
	bool fullscreen = false;	// --fullscreen: 枠なし全画面で起動する(--windowedが優先)
	bool noSound = false;		// --nosound: サウンドを NullBackend(音は出さず、声の数・間隔の規則だけ動く)で動かす(ヘッドレスとは別)
	bool soundSimulateFailure = false;	// --sound-simulate-failure: 音声の初期化失敗を模擬し、NullBackendへ落ちる道筋を試す
	int assist = -1;			// --assist=on|off: アシスト全体の一時の上書き(-1=指定なし、0=オフ、1=オン)。保存しない
	int bot = -1;				// --bot=old|new: ボットの頭脳(-1=指定なし=BotAI::kDefaultBrain、0=今のボット、1=新しいボット)。保存しない。Release の保険
};

// GetCommandLineW()を解析してAppConfigを構築する。main()の先頭で1回だけ呼ぶ想定。
AppConfig ParseAppConfig();

// NOTE: プロセス全体を通して起動時に一度だけ決まり、以後変更されない値のため、
// クラス化されたシングルトンではなく単純なグローバルアクセサとしている。
const AppConfig& GetAppConfig();
void SetAppConfig(const AppConfig& config);
