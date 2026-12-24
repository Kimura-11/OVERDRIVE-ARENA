#pragma once
// MenuSelfTest.h -- MenuSystem の拡張部分(Choice・選択肢ごとの無効・persistentRoot)を、画面に依存せずに確かめる自己診断(RPC MENU_SELFTEST)。
#include <string>

namespace Menu {
	// 戻り値: "OK pass=N fail=M" のあとに、失敗した項目名が続く。
	std::string RunSelfTest();
}
