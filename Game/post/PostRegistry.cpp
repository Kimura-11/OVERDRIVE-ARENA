#include "PostProcess.h"
#include "FxaaPass.h"
#include "BloomPass.h"

// ここに後処理のパスを1行ずつ並べる。上から下の順に通す(登録順=実行順。前のパスの出力が次のパスの入力)。
// 新しいパスを足すときは、IPostPassを実装したクラスを作り、ここに1行足す(システム本体は変えない)。
void RegisterAllPostPasses(PostProcess& chain)
{
	chain.Add(MakeBloomPass());	// ブルーム(発光のバッファをぼかしてシーンへ足す。MSAA か FXAA でオフスクリーンのときだけ。2026-11-25)
	chain.Add(MakeFxaaPass());	// FXAA(MSAAが効かないシェーダーの線のギザギザを減らす)
	// 超音速のポストエフェクトなどは、FXAAの前(シーンの色に効かせる)か後(仕上げ)かを決めて、ここに足す。
}
