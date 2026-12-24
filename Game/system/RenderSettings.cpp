#include "RenderSettings.h"
#include "SceneTarget.h"
#include "TuningStore.h"
#include "../post/PostProcess.h"
#include <algorithm>
#include <fstream>
#include <string>

namespace {
	// 保存する値。既定はMSAA 4x。
	int s_antiAliasing = 1;		// 0=Off, 1=MSAA
	int s_msaaSampleIndex = 1;	// 0=2x, 1=4x, 2=8x
	bool s_fxaa = true;			// FXAA(後処理)。既定はオン(2cの実機確認で決定)
	bool s_fullscreen = true;			// 起動時の表示モード(保存キーFullscreen)。既定は枠なし全画面
	float s_fxaaSubpixel = 0.75f;		// 孤立した点・細い線をどれだけなじませるか(0=縁だけ、1=最大)
	float s_fxaaEdgeThreshold = 0.125f;	// 縁とみなす明るさの差の下限(周囲の最大の明るさに対する割合。上げると効く場所が減る)
	bool s_bloom = true;				// ブルーム(後処理。post/BloomPass)。MSAA か FXAA でオフスクリーンのときだけ働く(2026-11-25)
	float s_bloomIntensity = 0.5f;		// ぼかした発光をシーンへ足す倍率(控えめ。Release には設定画面が無いため)
	float s_bloomRadius = 0.6f;			// 光彩の広がり(0=小さく鋭い、1=いちばん広い段だけ)
	bool s_showGlowBuffer = false;	// 発光のバッファだけを画面に出す表示(Debug の道具。保存しない)
	int s_shadowQuality = 0;		// 落ち影の品質(system/ShadowMap。2026-12-01)。0=オフ、1=低、2=中、3=高。既定はオフ

	constexpr int kSampleTable[] = { 2, 4, 8 };

	void ApplyRequest()
	{
		s_antiAliasing = std::clamp(s_antiAliasing, 0, 1);
		s_msaaSampleIndex = std::clamp(s_msaaSampleIndex, 0, 2);
		const int samples = (s_antiAliasing == 1) ? kSampleTable[s_msaaSampleIndex] : 1;
		SceneTarget::Get().Request(samples, false);
	}
}

namespace RenderSettings {

	void DrawTuningUI()
	{
		// ラベル(=保存キー)は変えないこと。ASCIIだけなので、この.cppに文字コードのフラグは不要。
		static const char* const kMethodItems[] = { "Off", "MSAA" };
		static const char* const kSampleItems[] = { "2x", "4x", "8x" };
		Tune::Combo("AntiAliasing", &s_antiAliasing, kMethodItems, 2);
		Tune::Combo("MsaaSamples", &s_msaaSampleIndex, kSampleItems, 3);
		Tune::Checkbox("Fxaa", &s_fxaa);
		Tune::SliderFloat("FxaaSubpixel", &s_fxaaSubpixel, 0.0f, 1.0f);
		Tune::SliderFloat("FxaaEdgeThreshold", &s_fxaaEdgeThreshold, 0.05f, 0.4f);
		// 起動時の表示モード(1=枠なし全画面、0=ウィンドウ)。実行中のF11 / Alt+Enterの切り替えも、この値へ反映される(保存ボタンで今の状態が保存される)。
		// ここを直接変えても今のウィンドウは変わらない(次の起動から)。--windowed / --fullscreen / --rpc / --headless が指定されていれば、起動時はそちらが優先。
		Tune::Checkbox("Fullscreen", &s_fullscreen);
		Tune::TextDisabled("Fullscreen: startup mode (F11 / Alt+Enter switches now)");
		// ブルーム(2026-11-25)。各エフェクトの発光の強さは Effect の調整ウインドウのツリー Glow。
		Tune::Checkbox("Bloom", &s_bloom);
		Tune::SliderFloat("BloomIntensity", &s_bloomIntensity, 0.0f, 5.0f);
		Tune::SliderFloat("BloomRadius", &s_bloomRadius, 0.0f, 1.0f);
		// 落ち影の品質(2026-12-01)。設定画面のグラフィックのタブ「影」と同じ値。設定画面は SaveShadowQuality で、この1行だけを書く。
		static const char* const kShadowItems[] = { "Off", "Low", "Mid", "High" };
		Tune::Combo("ShadowQuality", &s_shadowQuality, kShadowItems, 4);
		ApplyRequest();

		// いま実際に使っている値(表示だけ。Draw時のみ)。使えない値を下げたときは、ここで分かる。
		const SceneTarget::Info info = SceneTarget::Get().GetInfo();
		if (info.failed) {
			Tune::TextDisabled("Active: Off (target creation failed, see log)");
		} else if (info.offscreen) {
			Tune::TextDisabled("Active: MSAA %dx (off-screen target)%s", info.activeSamples,
				info.createdSamples < info.requestedSamples ? "  [lowered: requested value unavailable]" : "");
		} else {
			Tune::TextDisabled("Active: Off (direct drawing)");
		}
		const PostProcess::Info post = PostProcess::Get().GetInfo();
		const int fxaaState = PostProcess::Get().PassState("fxaa");
		Tune::TextDisabled("FXAA: %s", fxaaState == 3 ? "unavailable (shader load failed, see log)"
			: (post.commonFailed && s_fxaa) ? "unavailable (see log)" : (s_fxaa ? "on" : "off"));
		const int bloomState = PostProcess::Get().PassState("bloom");
		static const char* const kGlowFormat[] = { "none", "R11G11B10_FLOAT", "R8G8B8A8_UNORM" };
		Tune::TextDisabled("Bloom: %s  (glow buffer: %s)", bloomState == 3 ? "unavailable (shader load failed, see log)"
			: !s_bloom ? "off" : info.glowPublished ? "active" : "inactive (needs MSAA or FXAA)",
			kGlowFormat[std::clamp(info.glowFormat, 0, 2)]);
		// 発光のバッファだけを画面に出す表示(Debug の道具。保存しない。Drawのときだけ表示し、保存・読み込みのときは触らない)。
		if (Tune::GetMode() == Tune::Mode::Draw) {
			ImGui::Checkbox("ShowGlowBuffer (not saved)", &s_showGlowBuffer);
		}
	}

	bool IsBloomEnabled()
	{
		return s_bloom;
	}

	void SetBloomEnabled(bool enabled)
	{
		s_bloom = enabled;
	}

	float GetBloomIntensity()
	{
		return std::clamp(s_bloomIntensity, 0.0f, 5.0f);
	}

	float GetBloomRadius()
	{
		return std::clamp(s_bloomRadius, 0.0f, 1.0f);
	}

	int GetShadowQuality()
	{
		return std::clamp(s_shadowQuality, 0, 3);
	}

	void SetShadowQuality(int quality)
	{
		s_shadowQuality = std::clamp(quality, 0, 3);
	}

	bool SaveShadowQuality()
	{
		// Render グループを丸ごと書かない(全画面の状態など、ほかの項目の保存のしかたを変えないため)。この1行だけを差し替える(無ければ最後に足す)。
		return Tune::WriteValue("Render", "ShadowQuality", std::to_string(GetShadowQuality()));
	}

	bool IsGlowBufferView()
	{
		return s_showGlowBuffer;
	}

	void SetGlowBufferView(bool show)
	{
		s_showGlowBuffer = show;
	}

	bool IsFxaaEnabled()
	{
		return s_fxaa;
	}

	void SetFxaaEnabled(bool enabled)
	{
		s_fxaa = enabled;
	}

	float GetFxaaSubpixel()
	{
		return std::clamp(s_fxaaSubpixel, 0.0f, 1.0f);
	}

	float GetFxaaEdgeThreshold()
	{
		return std::clamp(s_fxaaEdgeThreshold, 0.05f, 0.4f);
	}

	bool GetFullscreenSetting()
	{
		return s_fullscreen;
	}

	void SetFullscreenSetting(bool fullscreen)
	{
		s_fullscreen = fullscreen;
	}

	bool PeekSavedFullscreen(bool defaultValue)
	{
		// ウィンドウを作る前(Tune::が使えるより前)に、settings/Render.ini(TuningStoreと同じ場所・形式)の「Fullscreen=0/1」の行だけを読む。
		std::ifstream ifs("settings/Render.ini", std::ios::binary);
		if (!ifs) {
			return defaultValue;
		}
		bool value = defaultValue;
		std::string line;
		while (std::getline(ifs, line)) {
			if (!line.empty() && line.back() == '\r') line.pop_back();
			if (line.empty() || line[0] == '#') continue;
			const size_t eq = line.rfind('=');
			if (eq == std::string::npos || eq == 0) continue;
			if (line.compare(0, eq, "Fullscreen") == 0) {
				const std::string v = line.substr(eq + 1);
				value = (v == "1" || v == "true");
			}
		}
		return value;
	}

	void LoadSaved()
	{
		ApplyRequest();
		Tune::LoadGroup("Render", []() { DrawTuningUI(); });
	}

} // namespace RenderSettings
