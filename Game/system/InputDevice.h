#pragma once
//==============================================================================
// InputDevice: 直前に入力したのがキーボード(マウスを含む)かコントローラーかを覚える部品(2026-12-15、観戦カメラの作り直しの段階3)。
//   キーの表記(観戦の帯の札の下の数字キーか、LB / RB のキーアイコンか)を、直前に入力したほうに合わせるために使う。
//   段階4(ほかの画面のボタンガイド)でも同じ決まりを使う予定なので、観戦から独立した部品にした。
//
// 決まり(Update が1フレームに1回、その時の入力を見る):
//   キーボード側にする: キーボードのどれかのキーを押した瞬間、マウスのボタン(左・右・中・サイド)を押した瞬間、
//                     マウスを1フレームに kMouseMovePixels 以上動かしたとき。
//   コントローラー側にする: Xbox のどれかのボタンを押した瞬間、LT / RT が kAnalogThreshold を越えた瞬間、
//                     左右のスティックの傾きが kAnalogThreshold を越えた瞬間(倒し始め。倒したままでは数えない)、
//                     汎用ジョイスティック(PS 系)のボタンを押した瞬間・スティックが越えた瞬間。
//   同じフレームに両方あったら、コントローラー側(パッドの押下の方が意図がはっきりしているため)。
//   コントローラーの側のときに、コントローラーが1台もつながっていなくなったら、キーボード側へ。
//   最初(最初の Update): コントローラーがつながっていればコントローラー側、無ければキーボード側。
//   検証用の上書き(RPC SET_INPUT_DEVICE。保存しない)があれば、それを返す。
// GPU・ゲームの状態には触れない(入力を読むだけ)。文字列は英数字だけ。
//==============================================================================
class CInputManager;

namespace InputDevice {

	enum class Kind : int { Keyboard = 0, Pad = 1 };

	constexpr int kMouseMovePixels = 6;			// 1フレームのマウスの移動量(縦横の和)がこれ以上で「動かした」
	constexpr float kAnalogThreshold = 0.5f;	// スティックの傾き・トリガーの押し込み(0〜1)

	// 1フレームに1回(本物の入力を読んだ後)。ヘッドレスは本物の入力を読まないので、呼んでも何も起きない。
	void Update(CInputManager& input);
	// 今の表記に使う機械(上書きがあればそれ)。
	Kind Current();
	const char* Name(Kind kind);	// "keyboard" / "pad"

	// 検証用(RPC)。override: -1=上書きなし、0=キーボード、1=コントローラー。
	void SetOverride(int kind);
	int Override();
	// 実際の入力があったことにする(上書きとは別。Update と同じ道を通る)。
	void NoteUse(Kind kind, const char* reason);
	// 最初の決まりをやり直す(コントローラーがつながっているとみなすか)。
	void Restart(bool controllerConnected);

	int Switches();					// 切り替わった回数
	const char* LastReason();		// 最後に切り替えた(または最初に決めた)理由
	bool Initialized();

} // namespace InputDevice
