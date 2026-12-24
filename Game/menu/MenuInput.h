#pragma once
//==============================================================================
// MenuInput.h
//
//   メニュー操作の入力を、キーボード・Xbox・マウスから1か所で集めて MenuInput 1つにまとめる。
//   メニューが使うキー・ボタンは、この .cpp にしか書かない(MenuSystem / MenuView / ArenaScene は知らない)。
//
//   キーボード: ↑↓←→、Enter(テンキーのEnterも)=決定、Esc=1つ戻る/閉じる(開くのも Esc)
//   Xbox      : 十字キー、A=決定、B=1つ戻る/閉じる、Start=閉じる(開くのも Start)
//   マウス    : 位置(ホバーで選ぶ)と左クリック(決定)
//   Alt が押されている間は決定を無視する(Alt+Enter は全画面の切り替えで、決定と同時に起きるのを防ぐ)。
//   左スティック(Xbox): 十字キーと同じ(2026-12-16。しきい値・向きの決め方は MenuInputFilter.h の MenuStick)。右スティック・PS系のスティックは使わない。
//==============================================================================
#include "MenuTypes.h"

class CInputManager;

namespace Menu {

	// ポーズを開く操作(Esc または Xbox の Start を押した瞬間)。
	bool IsOpenTriggered(const CInputManager& input);

	// メニューが開いている間、毎フレーム呼ぶ。hoverIndex は含めない(配置を知っている側が pointer から求める)。
	MenuInput CollectMenuInput(const CInputManager& input, bool screen = false);
	// screen=true は、タイトル・セレクト・リザルトの画面用: 汎用ジョイスティックのボタン1(PS系のCross相当の推測)も決定にし、「何かボタン」(any)を集める。
	// ポーズ(アリーナ)は false のまま(ジョイスティックのボタン1は車のジャンプの割り当てと重なるため)。

	// メニューを開いたとき、マウスの今の位置を「前の位置」にする(開いた直後にホバーで項目が動かないように)。
	void ResetPointerBaseline(const CInputManager& input);

	// メニューの操作に使うボタン(Enter・Esc・A・B・Start・LB・RB・Q・E・マウス左)のどれかが押されているか。
	// ポーズから戻った直後、押していたボタンが離されるまで車の入力を止めるのに使う(Aはジャンプと重なるため)。
	bool IsMenuButtonHeld(const CInputManager& input);

	// 「何かボタン」に数えるボタン(キーボード・Xbox のボタンとトリガー・汎用ジョイスティック・マウスの左右とサイドボタン。Esc・Alt・F1・F9・F11・Win は除く)の
	// どれかが今押されているか(2026-12-07。タイトルの起動演出を飛ばした後、全部離されるまで次の「何かボタン」を受け付けないため)。
	bool AnyButtonHeld(const CInputManager& input);

	// 検証用(RPC の SET_MENU / SET_PAUSE の stick=x,y): 本物の左スティックの代わりに使う値(off にするまで毎フレーム保つ)。
	// dt が 0 より大きければ、メニューの入力の時間(押し続けのリピートに使う)をその秒数にする(ヘッドレスの STEP は実時間で進まないため)。
	void SetInjectedStick(bool active, float x, float y, float dt);
	struct MenuStickInfo { bool injected; float x, y; int dir; int triggered; };	// dir / triggered は MenuStick::Dir(0 なし、1 上、2 下、3 左、4 右)
	MenuStickInfo GetMenuStickInfo();

	// 右スティック(Xbox。2026-12-16、⑥の段階3=D: セレクトでカメラを車の周りに回す)。デッドゾーンを除いて0〜1にした値(ゲームのカメラと同じ。上が正)。
	// 検証用(RPC SET_MENU の rstick=x,y): 本物の右スティックの代わりに使う値(off にするまで毎フレーム保つ)。PS 系は対象外。
	void SetInjectedRightStick(bool active, float x, float y);
	void ReadRightStick(const CInputManager& input, float& x, float& y);
	bool RightStickInjected();
} // namespace Menu
