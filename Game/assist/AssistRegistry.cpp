#include "AssistSystem.h"
#include "defs/NoopAssist.h"
#include "defs/SteerSlowAssist.h"

// アシストを1行ずつ並べる(自動登録は使わない。順番が連鎖の順番になる)。
// 新しいアシストを足すときは、defs/ にクラスを作り、ここへ1行足す(IAssist.h の「アシストの追加手順」)。
void RegisterAllAssists(AssistSystem& system)
{
	system.Add(std::make_unique<NoopAssist>());
	system.Add(std::make_unique<SteerSlowAssist>(), true);	// ボールに当てやすくする: ステアのスローダウン(既定ON。2026-11-13)
}
