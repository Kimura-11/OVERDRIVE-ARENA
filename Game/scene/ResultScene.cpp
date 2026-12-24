#include "ResultScene.h"
#include "../system/SceneClassFactory.h"
#include "../system/DebugUI.h"
#include "../system/Hud2D.h"
#include "../system/scenemanager.h"
#include "../gameplay/MatchState.h"
#include "../gameplay/GameMode.h"
#include "../gameplay/MenuStage.h"
#include "SelectScene.h"
#include "TitleScene.h"
#include "../ui/UiParts.h"
#include "../hud/ScoreboardText.h"
#include <algorithm>
#include <cstdio>

// このファイルは日本語の文字列(画面に出すラベル)を持つので、Game.vcxproj で /execution-charset:utf-8 と PCH なしの設定を付けている。

// "ResultScene" という文字列で SceneManager::SetCurrentScene() から生成できるように登録する
REGISTER_CLASS(ResultScene)

ResultData ResultScene::BuildResultData(int homeScore, int awayScore, int teamSize, bool spectate, const int* playerGoals)
{
	ResultData d;
	d.homeScore = homeScore;
	d.awayScore = awayScore;
	d.winner = (homeScore > awayScore) ? ResultData::Winner::Blue : (awayScore > homeScore ? ResultData::Winner::Orange : ResultData::Winner::Draw);
	d.teamSize = std::clamp(teamSize, 1, 3);
	d.spectate = spectate;

	// 名前: プレイなら青の先頭が「あなた」、ほかは「ボット N」(青、オレンジの順に番号)。観戦なら全員ボット(VS ボット設定のメンバー表と同じ規則)。
	int botNumber = 1;
	for (int i = 0; i < d.teamSize * 2; ++i) {
		ResultData::Row row;
		row.orange = (i >= d.teamSize);
		if (!spectate && i == 0) {
			row.name = "あなた";
			row.rpcName = "you";
		} else {
			char buf[32];
			std::snprintf(buf, sizeof(buf), "ボット %d", botNumber);
			row.name = buf;
			std::snprintf(buf, sizeof(buf), "bot%d", botNumber);
			row.rpcName = buf;
			++botNumber;
		}
		// 個人のGOALS(MatchState。得点者の記録から。オウンゴールは数えない)。渡されなければ「-」(-1)。
		row.goals = playerGoals ? playerGoals[i] : -1;
		d.rows.push_back(row);
	}
	return d;
}

std::string ResultScene::OvertimeLabel(const ResultData& data)
{
	if (!data.overtime) {
		return std::string();
	}
	return "OVERTIME " + Scoreboard::FormatOvertimeClock(data.overtimeSeconds);	// スコアボードと同じ書式(+M:SS。切り捨て、上限 +99:59)
}

void ResultScene::init()
{
	// 試合の結果を1回だけコピーする(以後の描画・RPCはこのコピーを使う)。
	const MatchState& match = MatchState::GetInstance();
	const GameModeState& mode = GameModeState::GetInstance();
	int playerGoals[MatchState::kMaxPlayerSlots];
	for (int s = 0; s < MatchState::kMaxPlayerSlots; ++s) {
		playerGoals[s] = match.GetPlayerGoals(s);
	}
	m_data = BuildResultData(match.GetHomeScore(), match.GetAwayScore(), mode.GetTeamSize(), mode.GetPlayStyle() == VsBotPlayStyle::Spectate, playerGoals);
	m_data.overtime = match.IsOvertime();	// オーバータイムで決着した(⑦: 最終スコアの下の「OVERTIME +M:SS」。OvertimeLabel)
	m_data.overtimeSeconds = match.GetOvertimeSeconds();

	Menu::MenuPage page;
	page.id = "result";
	page.persistentRoot = true;	// B・Esc・右クリック・サイドボタンでは何も起きない(キャンセルは cancelledAtRoot で来るが、update で無視する)
	{
		Menu::MenuItem back;
		back.label = "セレクトに戻る";
		back.keyIcon = "A";		// ボタンの中のAの丸(ガイドはこれだけ。Bは出さない)
		back.onConfirm = []() { SelectScene::ReturnToSelect(); };	// 戻るときの寄り(2026-12-16)を始めてからセレクトへ
		page.items.push_back(back);
	}
	m_menu.AddPage(page);
	m_menu.SetStyle(Menu::Style::CenterList);	// ボタンだけを共通の斜めのボタンで描く(見出し・スコア・表は背景の関数で描く)
	m_menu.SetBackground([this]() { DrawBackground(); });
	m_menu.Open("result");

	// 背景(アリーナ。常駐のMenuStageを使い回す)。保存値(Arena.ini / Backdrop.ini)を次のDrawで読み直す。
	MenuStage::Get().MarkSettingsStale();
#ifdef _DEBUG
	MenuStage::RegisterDebugPanel();
	TitleScene::RegisterMenuTuningWindows();	// メニューバーの Tuning → ウインドウ「Menu Flow」(2026-12-16)
#endif

	// NOTE: TitleScene::init()と同じ理由で、DebugUI::RedistHUDFunction経由で描画している。
	// 入るときのフェードと大きな薄い画面名(2026-12-16、⑥の段階2=E。MenuStage::DrawScreenHud)。
	DebugUI::RedistHUDFunction([this]() { MenuStage::Get().DrawScreenHud(MenuStage::Screen::Result, [this]() { m_menu.Draw(); }); });
}

void ResultScene::DrawBackground() const
{
	namespace T = Ui::Theme;
	const float cx = Hud2D::kCanvasWidth * 0.5f;
	const float H = Hud2D::kCanvasHeight;

	// 中央の縦長の帯を暗くする(濃さが一定の中央部と、左右へ薄くなる縁)。画面全体は暗くしない。
	{
		const Color dark(0.0f, 0.055f, 0.133f, T::kResultBandAlpha);	// kDark(0x000E22)
		const Color none(0.0f, 0.055f, 0.133f, 0.0f);
		const float a = cx - T::kResultBandHalfFlat;
		const float b = cx + T::kResultBandHalfFlat;
		Hud2D::FillBoxGradientH(Vector2(a - T::kResultBandFade, 0.0f), Vector2(a, H), none, dark);
		Hud2D::FillBox(Vector2(a, 0.0f), Vector2(b, H), dark);
		Hud2D::FillBoxGradientH(Vector2(b, 0.0f), Vector2(b + T::kResultBandFade, H), dark, none);
	}

	// 見出し: 勝ったチームの色の縁取りと光彩。引き分けは、縁取りが暗い紺、光彩が白っぽく控えめ。
	const char* headingText = "DRAW";
	uint32_t leftLine = T::kBlue, rightLine = T::kOrange;	// 横線の色(引き分けは左が青、右がオレンジ)
	Ui::HeadingColors hc;
	hc.customOutline = true;
	hc.customGlow = true;
	switch (m_data.winner) {
	case ResultData::Winner::Blue:
		headingText = "BLUE WINS";
		leftLine = rightLine = T::kBlue;
		hc.outline = T::kBlue;
		hc.outlineAlpha = 0.95f;
		hc.glow = T::kBlue;
		hc.glowAlpha = 0.11f;
		break;
	case ResultData::Winner::Orange:
		headingText = "ORANGE WINS";
		leftLine = rightLine = T::kOrange;
		hc.outline = T::kOrange;
		hc.outlineAlpha = 0.95f;
		hc.glow = T::kOrange;
		hc.glowAlpha = 0.11f;
		break;
	default:
		hc.outline = T::kDark;
		hc.outlineAlpha = 0.95f;
		hc.glow = T::kWhite;
		hc.glowAlpha = T::kResultDrawGlowAlpha;
		break;
	}
	Ui::DrawHeading(headingText, Vector2(cx, T::kResultHeadingY), T::kResultHeadingSize, Ui::HeadingKind::Metal, Hud2D::HAlign::Center, 0.0f, 1.0f, &hc);

	// 見出しの左右の細い横線(見出しから離れるほど薄くなる)。
	{
		const float halfW = Hud2D::MeasureString(headingText, T::kResultHeadingSize).x * 0.5f;
		const float y0 = T::kResultHeadingY - T::kResultLineThickness * 0.5f;
		const float y1 = T::kResultHeadingY + T::kResultLineThickness * 0.5f;
		const Color l = Hud2D::FromRgb(leftLine, T::kResultLineAlpha), lEnd = Hud2D::FromRgb(leftLine, 0.0f);
		const Color r = Hud2D::FromRgb(rightLine, T::kResultLineAlpha), rEnd = Hud2D::FromRgb(rightLine, 0.0f);
		const float lx1 = cx - halfW - T::kResultLineGap;
		const float rx0 = cx + halfW + T::kResultLineGap;
		Hud2D::FillBoxGradientH(Vector2(lx1 - T::kResultLineLength, y0), Vector2(lx1, y1), lEnd, l);
		Hud2D::FillBoxGradientH(Vector2(rx0, y0), Vector2(rx0 + T::kResultLineLength, y1), r, rEnd);
	}

	// 最終スコア: BLUE(青の小さな斜体)、大きな数字「3 - 2」、ORANGE(オレンジの小さな斜体)。
	{
		Ui::DrawHeading("BLUE", Vector2(cx - T::kResultScoreLabelOffset, T::kResultScoreY), T::kResultScoreLabelSize,
			Ui::HeadingKind::BrightBlue, Hud2D::HAlign::Center, 8.0f);
		Ui::HeadingColors oc;
		oc.customFill = true;
		oc.fillTop = T::kOrangeBright;
		oc.fillBottom = T::kOrange;
		oc.customGlow = true;
		oc.glow = T::kOrange;
		Ui::DrawHeading("ORANGE", Vector2(cx + T::kResultScoreLabelOffset, T::kResultScoreY), T::kResultScoreLabelSize,
			Ui::HeadingKind::BrightBlue, Hud2D::HAlign::Center, 8.0f, 1.0f, &oc);

		char scoreText[32];
		std::snprintf(scoreText, sizeof(scoreText), "%d - %d", m_data.homeScore, m_data.awayScore);
		Ui::HeadingColors nc;
		nc.customOutline = true;
		nc.outline = T::kDark;
		nc.customGlow = true;
		nc.glow = T::kWhite;
		nc.glowAlpha = T::kResultDrawGlowAlpha;
		Ui::DrawHeading(scoreText, Vector2(cx, T::kResultScoreY), T::kResultScoreSize, Ui::HeadingKind::Metal, Hud2D::HAlign::Center, 0.0f, 1.0f, &nc);
	}

	// オーバータイムで決着したときだけ、最終スコアの下に小さく「OVERTIME +1:23」(2026-12-06、⑦)。見出し・スコア・表の位置は変えない。
	const std::string overtimeText = OvertimeLabel(m_data);
	if (!overtimeText.empty()) {
		Ui::HeadingColors oc;
		oc.customOutline = true;
		oc.outline = T::kDark;
		oc.customGlow = true;
		oc.glow = T::kOrange;
		Ui::DrawHeading(overtimeText.c_str(), Vector2(cx, T::kResultOvertimeY), T::kResultOvertimeSize, Ui::HeadingKind::Metal,
			Hud2D::HAlign::Center, T::kResultOvertimeSpacing, 1.0f, &oc);
	}

	// 表: 列は PLAYER と GOALS だけ(SHOTS・SAVES は集計ができたら列を足す)。行は1人1行。
	{
		Ui::ResultTableDesc desc;
		desc.columnCount = 2;
		desc.columns[0].header = "PLAYER";
		desc.columns[1].header = "GOALS";
		desc.columns[1].width = 220.0f;
		desc.rowCount = static_cast<int>(std::min<size_t>(m_data.rows.size(), Ui::kResultMaxRows));
		char goals[Ui::kResultMaxRows][16];
		for (int i = 0; i < desc.rowCount; ++i) {
			const ResultData::Row& row = m_data.rows[i];
			if (row.goals >= 0) {
				std::snprintf(goals[i], sizeof(goals[i]), "%d", row.goals);
			} else {
				std::snprintf(goals[i], sizeof(goals[i]), "-");
			}
			desc.rows[i].orange = row.orange;
			desc.rows[i].cells[0] = row.name.c_str();
			desc.rows[i].cells[1] = goals[i];
		}
		Ui::DrawResultTable(desc);
	}
}

void ResultScene::update(uint64_t deltaMicroseconds)
{
	MenuStage::Get().AdvanceScreenFade(static_cast<float>(deltaMicroseconds * 1e-6));	// 入るときのフェードの時刻(段階2=E)
	// キャンセル(B / Esc / 右クリック / サイドボタン)は cancelledAtRoot で来るが、何もしない(ユーザー決定)。
	m_menu.Update();
#ifdef _DEBUG
	MenuStage::ApplyDebugRequest();	// 調整パネルの「リザルトを開く」ボタン(Debugだけ)
#endif
}

void ResultScene::draw(uint64_t /*deltaMicroseconds*/)
{
	// 背景の3Dアリーナ(Hud2Dの表示はこの後、ImGuiのフレームで重なる)。
	MenuStage::Get().Draw(MenuStage::Screen::Result);
}

void ResultScene::dispose()
{
	MenuStage::Get().Release();	// 2回呼んでも安全。終了時に全シーンのdispose()から呼ばれ、Renderer::Disposeより先にGPU資源を解放する
}
