#include "DebugRpcServer.h"
#include "Logger.h"
#include <Windows.h>
#include <mutex>
#include <condition_variable>
#include <thread>
#include <atomic>

// NOTE: pch.h(force-include)がWIN32_LEAN_AND_MEANを定義せずに<Windows.h>を
// 取り込んでいるため、この翻訳単位に入った時点で既にWinsock 1.1(winsock.h)が
// 読み込まれている。ここで<winsock2.h>を追加で取り込むと、winsock.h/winsock2.hの
// 二重定義で必ずコンパイルエラーになる(pch.hを書き換えて回避する方法もあるが、
// 全.cppに影響する変更になるため避けた)。このRPCサーバーは単純なブロッキングTCP
// ソケット1本で十分なので、既に読み込まれているWinsock 1.1の範囲(socket/bind/
// listen/accept/send/recv/closesocket等)だけで実装している。
#pragma comment(lib, "wsock32.lib")

namespace {
	std::mutex g_mutex;
	std::condition_variable g_cv;
	bool g_hasPendingCommand = false;
	std::string g_pendingLine;
	bool g_hasResponse = false;
	std::string g_responseLine;

	std::atomic<bool> g_running{ false };
	std::atomic<bool> g_clientDisconnected{ false };	// 受信スレッドが立て、ConsumeClientDisconnected()が下ろす
	std::thread g_thread;
	SOCKET g_listenSocket = INVALID_SOCKET;

	void ServerThreadFunc(uint16_t port)
	{
		WSADATA wsaData{};
		if (WSAStartup(MAKEWORD(1, 1), &wsaData) != 0) {
			LOG_ERROR("Rpc", "WSAStartup failed; RPC server is not running");
			return;
		}

		SOCKET listenSocket = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
		if (listenSocket == INVALID_SOCKET) {
			LOG_ERROR("Rpc", "socket() failed; RPC server is not running");
			WSACleanup();
			return;
		}

		sockaddr_in addr{};
		addr.sin_family = AF_INET;
		addr.sin_addr.s_addr = inet_addr("127.0.0.1"); // 外部には公開しない(ループバック限定)
		addr.sin_port = htons(port);

		if (bind(listenSocket, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == SOCKET_ERROR ||
			listen(listenSocket, 1) == SOCKET_ERROR) {
			// 例: 別のGame.exe(--headless等)が同じポートを使用中。以前は無言で失敗していた。
			LOG_ERROR("Rpc", "bind/listen failed on 127.0.0.1:%u (port in use?); RPC server is not running",
				static_cast<unsigned>(port));
			closesocket(listenSocket);
			WSACleanup();
			return;
		}

		g_listenSocket = listenSocket;

		while (g_running) {
			SOCKET client = accept(listenSocket, nullptr, nullptr);
			if (client == INVALID_SOCKET) {
				break; // Stop()がg_listenSocketをcloseした場合もここに来る
			}

			std::string recvBuffer;
			char buf[512];
			bool connectionAlive = true;
			while (g_running && connectionAlive) {
				int n = recv(client, buf, sizeof(buf), 0);
				if (n <= 0) {
					connectionAlive = false;
					break;
				}
				recvBuffer.append(buf, static_cast<size_t>(n));

				size_t newlinePos;
				while ((newlinePos = recvBuffer.find('\n')) != std::string::npos) {
					std::string line = recvBuffer.substr(0, newlinePos);
					recvBuffer.erase(0, newlinePos + 1);
					if (!line.empty() && line.back() == '\r') {
						line.pop_back();
					}
					if (line.empty()) {
						continue;
					}

					std::string response;
					{
						std::unique_lock<std::mutex> lock(g_mutex);
						g_pendingLine = line;
						g_hasPendingCommand = true;
						g_cv.notify_all();
						g_cv.wait(lock, [] { return g_hasResponse || !g_running; });
						if (!g_running) {
							break;
						}
						response = g_responseLine;
						g_hasResponse = false;
					}
					response += "\n";
					send(client, response.c_str(), static_cast<int>(response.size()), 0);
				}
			}
			closesocket(client);
			g_clientDisconnected = true;
		}

		closesocket(listenSocket);
		WSACleanup();
	}
}

void DebugRpcServer::Start(uint16_t port)
{
	if (g_running) {
		return;
	}
	g_running = true;
	g_thread = std::thread(ServerThreadFunc, port);
}

void DebugRpcServer::Stop()
{
	if (!g_running) {
		return;
	}
	g_running = false;
	if (g_listenSocket != INVALID_SOCKET) {
		closesocket(g_listenSocket); // accept()/recv()をブロック解除させる
		g_listenSocket = INVALID_SOCKET;
	}
	g_cv.notify_all(); // 応答待ちで止まっている受信スレッドがあれば起こす
	if (g_thread.joinable()) {
		g_thread.join();
	}
}

bool DebugRpcServer::ConsumeClientDisconnected()
{
	return g_clientDisconnected.exchange(false);
}

bool DebugRpcServer::DrainAndDispatch(const CommandHandler& handler)
{
	std::string line;
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		if (!g_hasPendingCommand) {
			return false;
		}
		line = g_pendingLine;
		g_hasPendingCommand = false;
	}

	std::string response = handler(line);

	{
		std::lock_guard<std::mutex> lock(g_mutex);
		g_responseLine = response;
		g_hasResponse = true;
	}
	g_cv.notify_all();
	return true;
}
