#pragma once
//==============================================================================
// GoalExplosionPrefs.h
//
//   プレイヤーが選んだゴール爆発の種類(GoalExplosionStyle::Setting。10種類+ランダム)を、ファイルへ読み書きする小さな部品(2026-11-26)。
//   ゴール爆発の種類を選ぶ画面(scene/GoalExplosionSelectScene)が使う。
//
//   保存先は今までと同じ settings/Effect.ini のキー「GoalExplosion/GoalExplosionType」(Debug の調整画面の GoalExplosionType と同じ変数・同じキー)。
//   ・読む: そのキーの値だけを読んで GoalExplosionStyle::SetSetting へ入れる(ほかの Effect の値には触れない。状態表示も変えない)。
//   ・書く: そのキーの1行だけを差し替える(Tune::WriteValue。ほかの行・並び順はそのまま)。A を押した瞬間に書く。
//   アリーナに入ると ArenaScene::init が同じファイルを読むので、選んだ種類が試合のゴールで使われる。
//==============================================================================

namespace GoalExplosionPrefs {

	// Effect.ini の保存キー(Tune の TreeNode「GoalExplosion」+ラベル「GoalExplosionType」で作られるキーと同じ文字列)。
	constexpr const char* kKey = "GoalExplosion/GoalExplosionType";

	// 保存値を読み、GoalExplosionStyle::SetSetting へ入れる。ファイルかキーが無い・値が範囲外なら何もしないで false。
	bool LoadSetting();

	// setting(0〜9 か kRandomSetting)を GoalExplosionStyle::SetSetting へ入れ、Effect.ini のその1行だけを書く。書けたら true。
	bool SaveSetting(int setting);

	// 検証用(RPC GET_GOALEXP_PREVIEW): これまでに書いた回数。
	int SaveCount();

} // namespace GoalExplosionPrefs
