#pragma once
//==============================================================================
// RenderSettings.h
//
//   描画設定(アンチエイリアシング)の保存グループ「Render」(settings/Render.ini)。
//   値は SceneTarget(system/SceneTarget.h)への要求に変換する。見た目だけで、物理・入力・試合の進行には触れない。
//
//   [保存キー(最初に決めた名前。変えると保存済みの値が読まれなくなる)]
//     AntiAliasing : 方式。0=Off(従来と同じ直描き)、1=MSAA。(将来、FXAAなどを足すときは選択肢を末尾に足す。既存の値は変えない)
//     MsaaSamples  : MSAAのサンプル数。0=2x、1=4x、2=8x。(AntiAliasingが1のときだけ使う)
//     Fxaa         : FXAA(後処理。post/FxaaPass)のオン/オフ。AntiAliasing・MsaaSamplesとは独立で、MSAAなし+FXAA、MSAA+FXAAのどちらも動く。(段階2cで追加)
//     FxaaSubpixel      : FXAAの細い線・孤立した点のなじませ方。0〜1(既定0.75)。(段階2cで追加)
//     FxaaEdgeThreshold : FXAAが縁とみなす明るさの差の下限(周囲の最大の明るさに対する割合)。0.05〜0.4(既定0.125)。(段階2cで追加)
//     Fullscreen        : 起動時の表示モード。1=枠なし全画面、0=ウィンドウ(1280x720)。既定1。実行中のF11 / Alt+Enterで切り替えた状態が、保存ボタンで保存される。(全画面対応で追加)
//     Bloom             : ブルーム(後処理。post/BloomPass)のオン/オフ。既定オン。MSAA か FXAA でオフスクリーンのときだけ働く。(2026-11-25に追加)
//     BloomIntensity    : ぼかした発光をシーンへ足す倍率。0〜5(既定0.5。範囲は2026-11-25に0〜2から広げた)。(2026-11-25に追加)
//     BloomRadius       : 光彩の広がり。0〜1(既定0.6)。(2026-11-25に追加)
//     ShadowQuality     : 落ち影の品質。0=オフ(既定)、1=低、2=中、3=高。設定画面のグラフィックのタブ「影」が、この1行だけを書く。(2026-12-01に追加)
//   [既定値] MSAA 4x + FXAAオン(保存ファイルが無いとき。FXAAのオンは2cの実機確認で決定)。
//   [Releaseでの切り替え] settings/Render.ini を書き換える(キー割り当て等のUIは無い。Debugビルドの「Render」パネルからも変えられる)。
//   [実際に使われる値] デバイスが使えない値は、SceneTarget が自動で下げてログ([Render])に出す。パネルに「いま使っている値」を表示する。
//==============================================================================

namespace RenderSettings {

	// 起動時(gameinit)に呼ぶ。既定値の要求を出したあと、settings/Render.ini があれば読み込む。
	// ウィンドウ・描画先を作る前でも後でもよい(要求を出すだけで、描画先は最初の描画フレームで作る)。ヘッドレスでも呼ぶ(要求が残るだけ)。
	void LoadSaved();

	// ImGuiのチューニングUI(Tune::を使うので、保存・読み込み・描画の3通りに使い回せる)。
	// 呼ぶたびに、今の値をSceneTargetへ要求する(同じ値なら何も起きない)。
	void DrawTuningUI();

	// 起動時の表示モード(保存キーFullscreen。1=枠なし全画面、0=ウィンドウ。既定は1)。(全画面対応で追加)
	// PeekSavedFullscreen: ウィンドウを作る前に、settings/Render.iniのFullscreenの行だけを読む(無ければ既定値を返す)。Application::InitWndが呼ぶ。
	// SetFullscreenSetting: 実行中の切り替え(F11 / Alt+Enter)で、今の状態を保存対象の値へ反映する。
	bool PeekSavedFullscreen(bool defaultValue);
	bool GetFullscreenSetting();
	void SetFullscreenSetting(bool fullscreen);

	// FXAAのオン/オフ(post/FxaaPassが毎フレーム読む)。SetFxaaEnabledは検証用のRPC(SET_RENDER fxaa=)から。保存はしない(保存するのはDrawTuningUIの項目)。
	bool IsFxaaEnabled();
	void SetFxaaEnabled(bool enabled);
	// FXAAの強さ(保存項目FxaaSubpixel / FxaaEdgeThreshold。範囲内に丸めて返す)。post/FxaaPassが毎フレーム読む。
	float GetFxaaSubpixel();
	float GetFxaaEdgeThreshold();

	// ブルーム(post/BloomPass。2026-11-25)。保存キー Bloom / BloomIntensity(0〜5、既定0.5)/ BloomRadius(0〜1、既定0.6)。
	// MSAA か FXAA でオフスクリーンのときだけ働く(AAと後処理を全部切った直描きでは自動で無効)。SetBloomEnabled は検証用のRPC(SET_RENDER bloom=)から。保存はしない。
	bool IsBloomEnabled();
	void SetBloomEnabled(bool enabled);
	float GetBloomIntensity();
	float GetBloomRadius();
	// 発光のバッファだけを画面に出す表示(Debug の道具。保存しない。Render のウインドウの ShowGlowBuffer と RPC の SET_RENDER bloom_view=0|1)。
	// ブルームだけを切るときは Bloom の項目(SET_RENDER bloom=0)を使う(以前の一時スイッチ BloomCompareOff は2026-11-26に削除)。
	bool IsGlowBufferView();
	void SetGlowBufferView(bool show);

	// 落ち影の品質(system/ShadowMap。2026-12-01)。保存キー ShadowQuality。0=オフ(既定)、1=低(1024・比較1回)、2=中(2048・3×3)、3=高(4096・3×3)。
	// 設定画面(グラフィックのタブ「影」)と RPC(SET_SETTING id=gfx_shadow、SET_SHADOW quality=)が変える。毎フレーム ShadowMap が読むので、すぐ反映される。
	// SaveShadowQuality: Render.ini の ShadowQuality の1行だけを書く(Tune::WriteValue。ほかの行はそのまま)。SetShadowQuality は保存しない。
	int GetShadowQuality();
	void SetShadowQuality(int quality);
	bool SaveShadowQuality();

} // namespace RenderSettings
