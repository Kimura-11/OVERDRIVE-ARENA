#pragma once
//==============================================================================
// MenuFlow.h
//
//   メニューの画面どうしの切り替わりの動き(2026-12-08、段階⑤=C)。今はタイトル → セレクトだけ。
//   本家の動画を1コマずつ見た動き(ボタンを押してからの時間): 0.05秒でメニューの UI が暗いタイトルの絵の上に先に出る(最初の1〜3コマは薄い)、
//   約0.1秒はカメラがタイトルの位置のまま、0.15秒に1コマでカメラが床に近い低い位置へ切り替わり(ここだけカット)、そこから止まらずに
//   車の方へ回り込みながら寄って、約0.75秒でゆっくり止まる(車は画面の右の端から入って中央に収まる)。照明はカットから約0.15秒で明るくなる。
//
//   ここは時間割とカメラの補間を決める純粋な関数だけ(GPU・シーンを知らない)。状態(時刻・始まりのカメラ・暗さの倍率)は常駐の MenuStage が持つ
//   (シーンの dispose() が呼ばれない既知の問題(H)の影響を受けないため。のちに F「セレクトへ戻るときのカメラの寄り」でも同じ仕組みを使う予定)。
//   調整値は保存グループ Menu(settings/Menu.ini)のツリー MenuFlow(ラベルは英語。保存キーなので変えないこと)。
//==============================================================================
#include <string>
#include "../system/CommonTypes.h"
#include "MenuStageParams.h"

namespace MenuFlow {

	struct Params {
		bool enabled = true;			// 切り替わりの動きを使う(オフ=今までのカット)
		float uiLead = 0.10f;			// UI を先に出す時間[s](この間カメラはタイトルの位置のまま)
		float uiFade = 0.05f;			// UI のフェードイン[s]
		float glide = 0.60f;			// カット後、カメラがセレクトの位置へ寄る時間[s]
		float lightsUp = 0.15f;			// カットから暗さの倍率を1へ上げる時間[s]
		float startSpeed = 1.5f;		// 寄りの補間の始めの速さ(0=止まった状態から、1=一定の速さで動き出す。終わりは必ず速さ0)
		float cutHeight = 0.35f;		// カット直後のカメラの高さ[m](床からの高さ)
		float cutSideShift = -18.0f;		// カット直後の注視点の横のずれ[m](セレクトの注視点からの差。−=左。車を画面の右の外へ出す)
		float cutDistance = 5.0f;		// カット直後のカメラから車までの水平の距離[m](セレクトは約1.85m)
		float cutOrbitDeg = 25.0f;		// カット直後のカメラの向き: 車のまわりの角度[度](セレクトの位置からの差)
		float cutBrightness = -1.0f;	// カット直後の暗さの倍率(−1=タイトルの値を引き継ぐ)
	};
	Params& Get();
	void DrawTuningUI();				// Tune:: の部品だけ(Collect / Apply にも使う。ImGui を直接呼ばない)

	enum class Phase { None = 0, UiFirst = 1, Glide = 2 };
	const char* PhaseName(Phase p);

	// 切り替わりが始まった瞬間の絵(タイトルの最後のカメラと暗さの倍率)。
	struct StartPose {
		Vector3 pos = Vector3::Zero;
		Vector3 look = Vector3::Zero;
		float fov = 90.0f;
		float brightness = 1.0f;
	};
	struct Pose {
		Phase phase = Phase::None;		// None=動きは終わった(カメラはプリセットそのまま)
		Vector3 pos = Vector3::Zero;
		Vector3 look = Vector3::Zero;
		float fov = 90.0f;
		float brightness = 1.0f;
		float uiAlpha = 1.0f;
		double remaining = 0.0;			// 動きが終わるまでの残り[s]
		float glideU = 0.0f;			// 寄りの進み具合(0=カット直後、1=セレクトの位置)
	};

	double TotalSeconds(const Params& p);					// 押してから動きが終わるまで
	float GlideCurve(float x, float startSpeed);			// 寄りの補間(0→1。始めの傾き=startSpeed、終わりの傾き=0のエルミート曲線)
	float UiAlpha(const Params& p, double t);
	// t=押してからの経過[s](最初のセレクトの描画が0)。select はセレクトのプリセット(車の位置・カメラ)。
	Pose Compute(const Params& p, double t, const StartPose& start, const MenuStageParams::Preset& select);
	// (2026-12-16)カット直後のカメラは reference(今のセレクトのプリセット)から、止まる先は target(SelectFraming で引いたプリセット)にする版。
	// 引いても、カットの位置・寄りの形は変わらず、止まる先だけが新しい構図になる。reference と target が同じなら上の版と同じ。
	Pose Compute(const Params& p, double t, const StartPose& start, const MenuStageParams::Preset& reference, const MenuStageParams::Preset& target);
	// カット直後のカメラ(テスト・RPC 用。Compute の x=0 と同じ)。
	void CutPose(const Params& p, const MenuStageParams::Preset& select, Vector3& outPos, Vector3& outLook);

	// ---------------------------------------------------------------------------------------------
	// セレクトへ戻るときの寄り(2026-12-16、⑥の段階1=F)。ほかの画面(VS ボット設定・ゴール爆発の種類を選ぶ画面・リザルト・試合)から
	// セレクトへ戻る最初の描画で、どこから戻っても同じ「車から見た決まった広い位置」へ1コマでカットし、そこから Glide 秒で今のセレクトの構図へ寄る
	// (補間はタイトル → セレクトと同じ: 車のまわりの円筒の座標と注視点の組を、始めの速さ StartSpeed・終わりの速さ0のエルミート曲線で)。
	// UI を先に出す時間は無く(最初の描画から寄り始める)、暗さの倍率は1のまま。タイトル → セレクトの値の組(Params)とは別の組で、そちらは変えない。
	// 調整値は保存グループ Menu のツリー MenuReturn(ラベルは英語。保存キーなので変えないこと)。値はすべて推測(実機で決める)。
	struct ReturnParams {
		bool enabled = true;			// 戻るときの寄りを使う(オフ=今までのカット)
		float glide = 1.0f;				// 寄る時間[s](本家の録画で約1秒)
		float startSpeed = 1.5f;		// 寄りの補間の始めの速さ(タイトル → セレクトと同じ意味)
		float startDistance = 7.0f;		// 始まりのカメラから車までの水平の距離[m](セレクトは約1.85m)
		float startHeight = 2.2f;		// 始まりのカメラの高さ[m](床からの高さ。セレクトは0.64m)
		float startOrbitDeg = 35.0f;	// 始まりのカメラの向き: 車のまわりの角度[度](セレクトの位置からの差)
	};
	ReturnParams& GetReturn();
	double ReturnTotalSeconds(const ReturnParams& p);
	// t=戻ってから最初のセレクトの描画からの経過[s]。phase は Glide(寄っている)か None(終わった=プリセットそのまま)。uiAlpha・brightness は1。
	Pose ComputeReturn(const ReturnParams& p, double t, const MenuStageParams::Preset& select);
	// (2026-12-16)始まりの位置は reference(今のセレクトのプリセット)から、止まる先は target(SelectFraming で引いたプリセット)にする版。
	Pose ComputeReturn(const ReturnParams& p, double t, const MenuStageParams::Preset& reference, const MenuStageParams::Preset& target);
	// 始まりのカメラ(テスト・RPC 用。ComputeReturn の t=0 と同じ)。
	void ReturnStartPose(const ReturnParams& p, const MenuStageParams::Preset& select, Vector3& outPos, Vector3& outLook);
	// 寄りの計算の自己検査(RPC MENU_RETURN_SELFTEST。既定値の組と、渡したセレクトのプリセットで確かめる)。"OK pass=N fail=M ..."。
	std::string ReturnSelfTest(const MenuStageParams::Preset& select);

	// ---------------------------------------------------------------------------------------------
	// 画面に入るときのフェード(2026-12-16、⑥の段階2=E)。VS ボット設定・ゴール爆発の種類を選ぶ画面・リザルト(試合から入るときも)・戻ったときのセレクトに
	// 入った最初の描画を t=0 として、UI(項目・暗い帯・ガイド・画面名)の不透明度を0から UiFade 秒で1へ、3D の背景に重ねる暗い紺の不透明度を1から
	// BackdropFade 秒で0へ(どちらも直線)。出ていくときのフェードアウトは無い。タイトル → セレクト・ロード画面・設定の枠には入れない。
	// 画面名(VS BOT・GOAL EXPLOSION・RESULTS)は、その画面にいる間ずっと UI の一番下に薄く出す(入るときは UI と同じフェード)。
	// 調整値は保存グループ Menu のツリー MenuScreenFade(ラベルは英語。保存キーなので変えないこと)。Enabled がオフなら、フェードも画面名も出さない(今までの絵)。
	struct FadeParams {
		bool enabled = true;			// フェードと画面名を使う(オフ=今までの絵)
		float uiFade = 0.12f;			// UI のフェードインの長さ[s](不透明度0から)
		float backdropFade = 0.10f;		// 3D の背景のフェードインの長さ[s](暗い紺から)
		bool nameEnabled = true;		// 大きな薄い画面名を出す
		float nameSize = 200.0f;		// 画面名の文字の大きさ[仮想px、1920x1080]
		float nameAlpha = 0.08f;		// 画面名の不透明度(白)
	};
	FadeParams& GetFade();
	double FadeTotalSeconds(const FadeParams& p);	// 両方のフェードが終わるまで[s]
	struct FadeState {
		float uiAlpha = 1.0f;			// UI に掛ける不透明度(0〜1)
		float backdropAlpha = 0.0f;		// 3D の背景に重ねる暗い紺の不透明度(0〜1)
		bool done = true;				// 両方のフェードが終わった
	};
	// t=入った最初の描画からの経過[s]。オフなら UI 1・暗い紺0・done。
	FadeState FadeAt(const FadeParams& p, double t);
	// フェードの自己検査(RPC MENU_FADE_SELFTEST。既定値の組で確かめる)。"OK pass=N fail=M ..."。
	std::string FadeSelfTest();

	// ---------------------------------------------------------------------------------------------
	// セレクトでカメラを車の周りに回す(2026-12-16、⑥の段階3=D)。車の位置(プリセットの carPos)を中心に、カメラの位置と注視点をまとめて回す
	// (車は画面のほぼ同じ所に残り、背景が回る)。左右(方位)は制限なし、上下は「車から見たカメラの仰角」を PitchMin〜PitchMax に収める。
	// 操作: 右スティック(Xbox。デッドゾーンはゲームのカメラと同じ)満倒しで毎秒 StickSpeed 度、マウスのドラッグ1仮想ピクセル(1920x1080)で MouseSpeed 度。
	// 向き(私の判断。実機で決める): 右スティックの右・ドラッグの右で方位がプラス(上から見て時計回りにカメラが回る)、右スティックの上・ドラッグの下でカメラが上がる。
	// 自動で回る(既定オフ): AutoRotate がオンなら、AutoDelay 秒触らなければ毎秒 AutoSpeed 度で方位を回す。
	// 調整値は保存グループ Menu のツリー SelectOrbit(ラベルは英語。保存キーなので変えないこと)。Enabled がオフなら回さない(今までの絵)。
	struct OrbitParams {
		bool enabled = true;
		float stickSpeed = 120.0f;		// 右スティック満倒しの回る速さ[度/秒]
		float mouseSpeed = 0.25f;		// ドラッグ1仮想ピクセルあたり[度]
		float pitchMin = 0.0f;			// 仰角の下限[度](車から見たカメラ)
		float pitchMax = 86.0f;			// 仰角の上限[度]
		bool autoRotate = false;		// 触らなければ自動で回る
		float autoDelay = 10.0f;		// 自動で回り始めるまでの触らない時間[秒]
		float autoSpeed = 4.0f;			// 自動で回る速さ[度/秒]
		// (2026-12-16)見る向きの傾きの寄せ方[度](仰角)。TiltBlendStart までは傾かない(画面の横線が水平)、TiltBlendEnd からはカメラごと回す(傾く)。
		// 間は smoothstep。約69度より上では傾かない解が無いので、End は66度以下にする(スライダーも66まで)。
		float tiltBlendStart = 30.0f;
		float tiltBlendEnd = 60.0f;
	};
	OrbitParams& GetOrbit();
	// 回していないときのカメラの仰角[度](セレクトのプリセットのカメラを、車の位置から見た角度)。
	float OrbitBasePitchDeg(const MenuStageParams::Preset& select);
	struct OrbitState {
		float yawDeg = 0.0f;			// 回した方位[度](-180〜180 に折り返す)
		float pitchDeg = 0.0f;			// 今の仰角[度](pitchSet のときだけ意味がある)
		bool pitchSet = false;			// 上下を一度でも動かした(動かすまでは回していないときの仰角のまま)
		float idle = 0.0f;				// 触っていない時間[秒](自動で回る時機)
		bool stickNeedsRelease = true;	// 右スティックを一度離すまで読まない(読まない間に倒していた分・入ってきたときに倒していた分を数えない)
		bool autoRotating = false;		// 直近の更新で自動で回した
	};
	struct OrbitInput {
		float stickX = 0.0f, stickY = 0.0f;	// 右スティック(-1〜1、デッドゾーンを除いた値。上が正)
		float dragDx = 0.0f, dragDy = 0.0f;	// このフレームのドラッグの量[仮想ピクセル](右・下が正)
		bool blocked = false;				// 読まないとき(設定の枠・終了の確認・画面の切り替わりの途中)
		bool otherInput = false;			// ほかのメニューの操作があった(自動で回るまでの時間を数え直す)
	};
	void OrbitStep(const OrbitParams& p, OrbitState& s, const OrbitInput& in, float dt, float basePitchDeg);
	bool OrbitIsIdentity(const OrbitState& s, float basePitchDeg);	// 回していない(方位0、仰角は回していないときのまま)
	// 方位 yawDeg・仰角 pitchDeg のカメラの位置・注視点・上方向(カメラの Up)。回していない値ならプリセットそのまま(上方向は世界の上)。
	// カメラの位置は車の位置を中心に回す(距離は同じ)。見る向きは、車が画面の上で回していないときと同じ所に映る向きにする(2026-12-16。
	// 上へ回したときに車が下のボタンガイドと左のボタンの下に隠れたため)。左右だけ回したとき(仰角が回していないときのまま)は、今までどおり注視点も一緒に回す
	// (これも車は画面の同じ所に残る)。仰角が TiltBlendStart(30度)までは傾かず、TiltBlendEnd(60度)からはカメラごと回して傾く(86度で約20度)。間はなめらかに寄せる。
	void OrbitPose(const MenuStageParams::Preset& select, float yawDeg, float pitchDeg, Vector3& outPos, Vector3& outLook, Vector3& outUp);
	void OrbitPose(const MenuStageParams::Preset& select, float yawDeg, float pitchDeg, Vector3& outPos, Vector3& outLook, Vector3& outUp, const OrbitParams& p);	// 値の組を渡す版(自己検査)
	// カメラ(位置・注視点・上方向、水平の視野角[度]・縦横比)から見た、点 point の正規化した画面の座標(x 右が正、y 上が正)。点がカメラの後ろなら false。
	bool OrbitProjectNdc(const Vector3& pos, const Vector3& look, const Vector3& up, float hfovDeg, float aspect, const Vector3& point, float& outX, float& outY);
	// 回す計算の自己検査(RPC MENU_ORBIT_SELFTEST。既定値の組と、渡したセレクトのプリセットで確かめる)。"OK pass=N fail=M ..."。
	std::string OrbitSelfTest(const MenuStageParams::Preset& select);

	// ---------------------------------------------------------------------------------------------
	// セレクトの構図を引く量(2026-12-16、⑥の段階3=D の後)。D で回すと車の端が画面の外や UI の下に出たので、構図そのものを少し引けるようにする。
	// 引き方: 車の位置(carPos)からカメラまでの向きを保ったまま、距離だけを DistanceScale 倍にする。注視点はカメラと同じだけ平行に動かす(見る向きも保つ)。
	// 車は画面の上の同じ所に、見下ろす角度も同じまま、小さく映る。視野角・車の位置と向きは変えない。1.0 ならプリセットそのまま(ビット単位で同じ)。
	// セレクトのプリセットを使うすべての所(静止したセレクト・タイトル → セレクトの止まる先・F の寄りの止まる先・D の回す距離・設定の枠と終了の確認の後ろ)に効く。
	// 調整値は保存グループ Menu のツリー SelectFraming(ラベルは英語。保存キーなので変えないこと)。値は実機で決める。
	struct FramingParams {
		float distanceScale = 1.7f;		// 引く量(1.0〜2.5)。既定1.7はユーザーが実機で見て決めた(2026-12-16)
		// (2026-12-16)車を画面の上で横へ寄せる量(画面の幅に対する割合。マイナスで左、−0.20〜+0.05)。カメラの位置・視野角・車は変えず、見る向きだけを回す:
		// 車の中心の縦の位置(カメラから見た縦の向き)は保ち、横だけが CarShiftX × 画面の幅だけ動く向き(画面の横線は水平のまま)。見下ろす角度はわずかに変わる。
		float carShiftX = -0.04f;	// 既定 −0.04 はユーザーが実機で見て決めた(2026-12-16)
	};
	FramingParams& GetFraming();
	// select を DistanceScale 倍に引き、車を CarShiftX だけ横へ寄せたプリセット(scale が1で shiftX が0なら select をそのまま返す)。
	MenuStageParams::Preset FramedSelect(const MenuStageParams::Preset& select, float scale, float shiftX = 0.0f);
	// 引く計算の自己検査(RPC MENU_FRAMING_SELFTEST)。"OK pass=N fail=M ..."。
	std::string FramingSelfTest(const MenuStageParams::Preset& select);
} // namespace MenuFlow
