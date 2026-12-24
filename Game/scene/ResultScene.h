#pragma once
//==============================================================================
// ResultScene.h
//
//   試合が終わったあとに表示されるリザルト画面です(2026-11-17に見た目を作り直した)。背景はメニュー共通のアリーナ(MenuStage、
//   Screen::Result。車なし)、中央を暗くして、見出し(BLUE WINS / ORANGE WINS / DRAW)・最終スコア・表(PLAYER と GOALS)・
//   ボタン「セレクトに戻る」(中に A の丸)を重ねる。ボタンを決定(Enter / A / マウス)するとSelectSceneへ遷移する。
//   B・Esc・右クリック・サイドボタンは何も起きない(ユーザー決定。誤って結果を飛ばさないため)。
//
//   結果の値は、init で MatchState(得点・勝敗)と GameModeState(チーム人数・プレイ/観戦)から1回だけコピーして使う
//   (描画・GET_RESULT はそのコピーを読む)。コピー元の値の意味は変えていない。
//
//   シーン遷移ループ: TitleScene → SelectScene → (VsBotSetupScene →) ArenaScene → ResultScene → SelectScene → ...
//==============================================================================
#include <string>
#include <vector>
#include "../system/IScene.h"
#include "../menu/IMenuScene.h"

// リザルトに表示する内容(init でコピーした値)。
struct ResultData {
	enum class Winner { Blue, Orange, Draw };

	struct Row {
		bool orange = false;		// false=青チーム、true=オレンジチーム
		std::string name;			// 表示名(UTF-8。「あなた」「ボット 1」)
		std::string rpcName;		// GET_RESULT 用のASCIIの名前(you / bot1 ...)
		int goals = -1;				// GOALS。-1=個人の集計が無い(1v1以外。表では「-」)
	};

	int homeScore = 0;				// 青(ホーム)の得点
	int awayScore = 0;				// オレンジ(アウェイ)の得点
	Winner winner = Winner::Draw;
	int teamSize = 1;				// 1=1v1、2=2v2、3=3v3
	bool spectate = false;			// 観戦(全員ボット)
	std::vector<Row> rows;			// 青チームの行→オレンジチームの行。行の数 = チーム人数 x 2
	// オーバータイムで決着したか(2026-12-06、⑧)と、その経過時間[秒]。表示は⑦(最終スコアの下の「OVERTIME +M:SS」。OvertimeLabel)。
	bool overtime = false;
	float overtimeSeconds = 0.0f;

	const char* WinnerName() const { return winner == Winner::Blue ? "blue" : (winner == Winner::Orange ? "orange" : "draw"); }
};

class ResultScene : public IScene, public Menu::IMenuScene {
public:
	// 値からリザルトの内容を作る(init と検証用)。個人のGOALSは playerGoals(スロット順=行の順。青全員→オレンジ全員)の値で、
	// MatchState の個人のGOALS(得点者の記録から。オウンゴールは数えない。2026-11-19)。nullptr なら -1(表では「-」)。
	static ResultData BuildResultData(int homeScore, int awayScore, int teamSize, bool spectate, const int* playerGoals);
	// オーバータイムで決着したときの表示「OVERTIME +1:23」(2026-12-06、⑦)。overtime が偽なら空。描画と GET_RESULT の ot_label が共用する(純粋関数)。
	static std::string OvertimeLabel(const ResultData& data);

	void init() override;
	void update(uint64_t deltaMicroseconds) override;
	void draw(uint64_t deltaMicroseconds) override;
	void dispose() override;

	Menu::ScreenMenu& GetScreenMenu() override { return m_menu; }
	const char* GetScreenName() const override { return "result"; }

	const ResultData& GetResultData() const { return m_data; }

private:
	void DrawBackground() const;

	Menu::ScreenMenu m_menu;
	ResultData m_data;
};
