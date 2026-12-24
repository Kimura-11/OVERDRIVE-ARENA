#include "LoadingScreen.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <random>
#include "../AppConfig.h"
#include "../gameplay/GameMode.h"
#include "../system/scenemanager.h"
#include "../system/Hud2D.h"
#include "../ui/UiParts.h"
#include "../ui/UiTheme.h"

// このファイルは日本語の文字列(ヒントの文とメンバー表の名前)を持つので、Game.vcxproj で /execution-charset:utf-8 と PCH なしの設定を付けている。
// ヒントの漢字は Hud2D.cpp の BuildJapaneseRanges にある字だけ使うこと(足すと 2048×2048 のフォントの画像に収まらなくなりうる。2026-11-28 に12字を足した)。

namespace LoadingScreen {
namespace {

	// ヒント(2026-11-28 にユーザーが決めた文。1・2・5・6 は段階1で直した文、3・4・7・8 は元の文)。
	// id は RPC の表示用の英字。onlyVsBotPlay=VS ボットのプレイのときだけ、onlyTraining=トレーニングのときだけ出す、notSpectate=観戦では出さない。
	struct Hint {
		const char* id;
		const char* text;
		bool onlyVsBotPlay;
		bool onlyTraining;
		bool notSpectate = false;	// 観戦では出さない(2026-12-05。アシストのヒント。観戦ではアシストがどの車にも効かないため)
	};
	const Hint kHints[] = {
		{ "double_jump", "ジャンプしたあと、空中でもう一度ジャンプすると、ダブルジャンプになります。", false, false },
		{ "flip", "ジャンプしたあと、空中で方向を入れながらもう一度ジャンプすると、その方向へフリップします。", false, false },
		{ "powerslide", "パワースライドを押しながら曲がると、小さく素早く向きを変えられます。", false, false },
		{ "ball_camera", "ボールカメラに切り替えると、ボールを画面に入れたまま走れます。", false, false },
		{ "wall", "床からそのまま壁へ乗り移って、壁を走れます。", false, false },
		{ "boost", "ブーストの量は右下のメーターで分かります。VS ボットでは使うと減り、ブーストパッドを取ると増えます。", true, false },
		{ "reset", "トレーニングでは、R キー(Xbox は Back)でボールと車の位置を戻せます。", false, true },
		{ "bindings", "設定の「操作」で、キーとボタンの割り当てを変えられます。", false, false },
		{ "assist", "ハンドル操作のスローダウンは、ボールに当てやすくするアシストです。設定の「アシスト」でオン・オフできます。", false, false, true },	// 9(2026-12-05。トレーニングと VS ボットのプレイだけ)
	};
	constexpr int kHintCount = static_cast<int>(sizeof(kHints) / sizeof(kHints[0]));
	constexpr int kHistorySize = 16;

	struct State {
		bool forced = false;
		bool handoff = false;
		float elapsed = 0.0f;
		bool vsBot = false;
		int teamSize = 1;
		bool spectate = false;
		int hint = -1;
		int lastHint = -1;			// 直前に出したヒント(次の画面で同じものを避ける。画面をまたいで残す)
		int screens = 0;			// ロード画面を始めた回数
		int history[kHistorySize] = {};
		int historyCount = 0;		// 出したヒントの履歴(新しいものが後ろ。最大 kHistorySize)
		bool seeded = false;
		std::mt19937 rng;
		// 計測(待ちの間にアリーナを描いた回数と CPU 時間)
		int holdDraws = 0;
		double firstHoldDrawMs = -1.0;
		double firstLiveDrawMs = -1.0;
	};
	State& S()
	{
		static State s;
		return s;
	}

	bool Eligible(const Hint& h, const State& s)
	{
		if (h.onlyTraining && s.vsBot) return false;
		if (h.onlyVsBotPlay && (!s.vsBot || s.spectate)) return false;
		if (h.notSpectate && s.vsBot && s.spectate) return false;
		return true;
	}

	void PickHint(State& s)
	{
		if (!s.seeded) {
			s.rng.seed(std::random_device{}());
			s.seeded = true;
		}
		int candidates[kHintCount];
		int count = 0;
		int eligibleCount = 0;
		for (int i = 0; i < kHintCount; ++i) {
			if (Eligible(kHints[i], s)) ++eligibleCount;
		}
		for (int i = 0; i < kHintCount; ++i) {
			if (!Eligible(kHints[i], s)) continue;
			if (eligibleCount > 1 && i == s.lastHint) continue;	// 同じヒントを続けて出さない
			candidates[count++] = i;
		}
		s.hint = (count > 0) ? candidates[std::uniform_int_distribution<int>(0, count - 1)(s.rng)] : -1;
		s.lastHint = s.hint;
		if (s.historyCount == kHistorySize) {
			for (int i = 1; i < kHistorySize; ++i) s.history[i - 1] = s.history[i];
			--s.historyCount;
		}
		s.history[s.historyCount++] = s.hint;
	}

	const char* Heading(const State& s, char* buf, size_t size)
	{
		if (!s.vsBot) return "TRAINING";
		if (s.spectate) return "SPECTATING";
		std::snprintf(buf, size, "VS BOT %dv%d", s.teamSize, s.teamSize);
		return buf;
	}

	Color Dark(float a) { return Hud2D::FromRgb(Ui::Theme::kDark, a); }
}

bool ShouldShow()
{
	return !GetAppConfig().headless || S().forced;
}

void EnterArena()
{
	SceneManager::SetCurrentScene(ShouldShow() ? "LoadingScene" : "ArenaScene");
}

void BeginScreen()
{
	State& s = S();
	const GameModeState& gm = GameModeState::GetInstance();
	s.vsBot = (gm.GetMode() == GameMode::VsBot);
	s.teamSize = s.vsBot ? std::clamp(gm.GetTeamSize(), 1, 3) : 1;
	s.spectate = s.vsBot && gm.GetPlayStyle() == VsBotPlayStyle::Spectate;
	s.elapsed = 0.0f;
	s.handoff = false;
	s.holdDraws = 0;
	s.firstHoldDrawMs = -1.0;
	s.firstLiveDrawMs = -1.0;
	++s.screens;
	PickHint(s);
}

void AddElapsed(uint64_t deltaMicroseconds)
{
	S().elapsed += std::min(static_cast<float>(deltaMicroseconds) * 1.0e-6f, 5.0f);
}

float Elapsed() { return S().elapsed; }

void MarkHandoff() { S().handoff = true; }

bool ConsumeHandoff()
{
	State& s = S();
	const bool h = s.handoff;
	s.handoff = false;
	return h;
}

const char* PhaseName(Phase phase)
{
	switch (phase) {
	case Phase::Scene: return "scene";
	case Phase::Hold: return "hold";
	case Phase::FadeOut: return "fadeout";
	case Phase::FadeIn: return "fadein";
	default: return "none";
	}
}

void Draw(float blackAlpha)
{
	namespace T = Ui::Theme;
	const State& s = S();
	Vector2 smin, smax;
	Hud2D::ScreenRectVirtual(smin, smax);

	// 背景(メニューの背景のアリーナ)を暗くする。下の帯(ヒントと回る印)はさらに暗く。
	Hud2D::FillScreen(Dark(T::kLoadingDimAlpha));
	Hud2D::FillBoxGradientV(Vector2(smin.x, T::kLoadingBottomBandTop), Vector2(smax.x, smax.y), Dark(0.0f), Dark(T::kLoadingBottomBandAlpha));

	// 見出し(モード名)と、その下の青→オレンジの細い線
	const float cx = Hud2D::kCanvasWidth * 0.5f;
	char headingBuf[32];
	Ui::DrawHeading(Heading(s, headingBuf, sizeof(headingBuf)), Vector2(cx, T::kLoadingHeadingY), T::kLoadingHeadingSize, Ui::HeadingKind::Metal,
		Hud2D::HAlign::Center, T::kLoadingHeadingSpacing);
	{
		const float half = T::kLoadingDecoWidth * 0.5f, hy = T::kLoadingDecoThickness * 0.5f, y = T::kLoadingDecoY;
		const Color blueOff = Hud2D::FromRgb(T::kBrightBlue, 0.0f), blueOn = Hud2D::FromRgb(T::kBlue, 0.9f);
		const Color orangeOn = Hud2D::FromRgb(T::kOrange, 0.9f), orangeOff = Hud2D::FromRgb(T::kOrange, 0.0f);
		Hud2D::FillQuad(Vector2(cx - half, y - hy), Vector2(cx, y - hy), Vector2(cx, y + hy), Vector2(cx - half, y + hy), blueOff, blueOn, blueOn, blueOff);
		Hud2D::FillQuad(Vector2(cx, y - hy), Vector2(cx + half, y - hy), Vector2(cx + half, y + hy), Vector2(cx, y + hy), orangeOn, orangeOff, orangeOff, orangeOn);
	}

	// VS ボット: メンバー表を小さく(VS ボット設定と同じ名前の規則。プレイなら青の先頭が「あなた」、ほかは「ボット N」。観戦は全員ボット)
	if (s.vsBot) {
		char names[6][32];
		int botNumber = 1;
		for (int i = 0; i < s.teamSize * 2; ++i) {
			if (!s.spectate && i == 0) {
				std::snprintf(names[i], sizeof(names[i]), "あなた");
			} else {
				std::snprintf(names[i], sizeof(names[i]), "ボット %d", botNumber++);
			}
		}
		char title[16];
		std::snprintf(title, sizeof(title), "%d ON %d", s.teamSize, s.teamSize);
		Ui::MemberTableDesc desc;
		desc.title = title;
		desc.blueCount = s.teamSize;
		desc.orangeCount = s.teamSize;
		for (int i = 0; i < s.teamSize; ++i) {
			desc.blueNames[i] = names[i];
			desc.orangeNames[i] = names[s.teamSize + i];
		}
		Ui::DrawMemberTable(desc, cx, T::kLoadingMemberTitleY, T::kLoadingMemberScale);
	}

	// 左下: 操作のヒント
	if (s.hint >= 0) {
		Ui::DrawHeading("TIP", Vector2(T::kLoadingHintX, T::kLoadingHintLabelY), T::kLoadingHintLabelSize, Ui::HeadingKind::BrightBlue,
			Hud2D::HAlign::Left, 6.0f);
		const char* text = kHints[s.hint].text;
		float size = T::kLoadingHintSize;
		const float width = Hud2D::MeasureString(text, size, true).x;
		if (width > T::kLoadingHintMaxWidth && width > 0.0f) {
			size *= T::kLoadingHintMaxWidth / width;
		}
		Hud2D::TextStyle ts;
		ts.japanese = true;
		Hud2D::DrawString(text, Vector2(T::kLoadingHintX, T::kLoadingHintY), size, ts, Hud2D::HAlign::Left, 0.5f);
	}

	// 右下: 回る印と「LOADING」(本当の進み具合は出せないので、偽のバーは使わない。アリーナの読み込みの間は止まる)
	{
		const float start = -90.0f + std::fmod(s.elapsed * T::kLoadingRingDegPerSecond, 360.0f);
		Hud2D::DrawRingSegmented(Vector2(T::kLoadingRingX, T::kLoadingRingY), T::kLoadingRingRadius, T::kLoadingRingThickness,
			T::kLoadingRingSegments, T::kLoadingRingGapDegrees, T::kLoadingRingLit,
			Hud2D::FromRgb(T::kBrightBlue), Hud2D::FromRgb(T::kNavy, 0.75f), start);
		Ui::DrawHeading("LOADING", Vector2(T::kLoadingTextRight, T::kLoadingRingY), T::kLoadingTextSize, Ui::HeadingKind::BrightBlue,
			Hud2D::HAlign::Right, T::kLoadingTextSpacing);
	}

	if (blackAlpha > 0.0f) {
		Hud2D::FillScreen(Color(0.0f, 0.0f, 0.0f, std::clamp(blackAlpha, 0.0f, 1.0f)));
	}
}

void DrawBlack(float alpha)
{
	if (alpha > 0.0f) {
		Hud2D::FillScreen(Color(0.0f, 0.0f, 0.0f, std::clamp(alpha, 0.0f, 1.0f)));
	}
}

void NoteArenaDraw(bool holding, double milliseconds)
{
	State& s = S();
	if (holding) {
		if (s.holdDraws == 0) s.firstHoldDrawMs = milliseconds;
		++s.holdDraws;
	} else if (s.firstLiveDrawMs < 0.0) {
		s.firstLiveDrawMs = milliseconds;
	}
}

void SetForced(bool on) { S().forced = on; }
bool IsForced() { return S().forced; }

void SetSeed(uint32_t seed)
{
	State& s = S();
	s.rng.seed(seed);
	s.seeded = true;
}

std::string StatusText(Phase currentPhase)
{
	const State& s = S();
	char headingBuf[32];
	std::string history;
	for (int i = 0; i < s.historyCount; ++i) {
		if (i) history += ",";
		history += (s.history[i] >= 0) ? kHints[s.history[i]].id : "-";
	}
	if (history.empty()) history = "-";
	char buf[640];
	std::snprintf(buf, sizeof(buf),
		"OK forced=%d show=%d phase=%s elapsed=%.6f min=%.2f fade_out=%.2f fade_in=%.2f screens=%d heading=%s members=%d hint=%s hint_index=%d history=%s "
		"hold_draws=%d first_hold_draw_ms=%.2f first_live_draw_ms=%.2f",
		s.forced ? 1 : 0, ShouldShow() ? 1 : 0, PhaseName(currentPhase), s.elapsed, kMinSeconds, kFadeOutSeconds, kFadeInSeconds, s.screens,
		s.screens > 0 ? Heading(s, headingBuf, sizeof(headingBuf)) : "-", s.vsBot ? s.teamSize * 2 : 0,
		s.hint >= 0 ? kHints[s.hint].id : "-", s.hint + 1, history.c_str(),
		s.holdDraws, s.firstHoldDrawMs, s.firstLiveDrawMs);
	std::string out = buf;
	// 見出しの文字の空白を "_" にする(RPC は空白区切りのため。例 VS_BOT_2v2)
	const size_t at = out.find("heading=");
	if (at != std::string::npos) {
		const size_t end = out.find(" members=", at);
		for (size_t i = at; i < end && i < out.size(); ++i) {
			if (out[i] == ' ') out[i] = '_';
		}
	}
	return out;
}

} // namespace LoadingScreen
