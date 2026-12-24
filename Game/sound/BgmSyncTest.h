#pragma once
//==============================================================================
// BgmSyncTest.h
//
//   BGM の確認用の仮の音 bgm_sync_test(2026-12-08、段階②)。コードで作る(乱数は使わない=毎回同じ波形)。
//   1秒ごとに短いクリック、4秒ごとに高いクリック、サビの始まり(DropSeconds)から曲の終わりまで別の高さの持続音。
//   曲が入る前に、メニューの BGM の流れ(ループ・フェード・ダッキング)と、段階③のサビと爆発の同期を耳で確かめるためのもの。
//   鳴るのは、Debug のウィンドウ「BGM」のチェックか RPC の SET_BGM sync_test=1 で明示的に有効にしたときだけ(保存しない)。
//==============================================================================
#include "SoundTypes.h"

namespace Sound {

	// 長さ[秒]: 4秒の倍数で、DropSeconds の後に少なくとも8秒の持続音が入り、16秒以上。
	float BgmSyncTestLengthSeconds(float dropSeconds);

	// 波形を作る(モノ・16ビット・22050Hz)。dropSeconds は 0〜120 に丸める。
	PcmData GenerateBgmSyncTest(float dropSeconds);

} // namespace Sound
