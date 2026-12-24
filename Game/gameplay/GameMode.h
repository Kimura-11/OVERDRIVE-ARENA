#pragma once
//==============================================================================
// GameMode.h
//
//   SelectScene(モード選択画面)で選んだモードを、後で生成されるArenaScene::init()
//   へ伝えるためのシングルトンです。SceneManager::SetCurrentScene()は文字列名から
//   新しいシーンインスタンスを作るだけで、生成時に引数を渡す仕組みが無いため、
//   MatchStateなどと同じ考え方で、シーンをまたいで参照できる場所に持たせている。
//==============================================================================

enum class GameMode {
	// ボット無し・試合(得点/試合時間/キックオフ)無しの自由練習モード。
	Training,

	// ボットAIとの試合(得点・試合時間・キックオフを含む、通常のロケットリーグ
	// ライクな試合ループ)。
	VsBot,
};

// VS ボットの遊び方。Play=青チームで参加、Spectate=ボットだけの試合を見る(観戦。未実装で、設定の画面では選べない)。
enum class VsBotPlayStyle {
	Play,
	Spectate,
};

class GameModeState {
public:
	static GameModeState& GetInstance() {
		static GameModeState instance;
		return instance;
	}

	GameModeState(const GameModeState&) = delete;
	GameModeState& operator=(const GameModeState&) = delete;

	void SetMode(GameMode mode) { m_mode = mode; }
	GameMode GetMode() const { return m_mode; }

	// VS ボット設定の画面(VsBotSetupScene)で選んだ試合の設定。今は 1v1・プレイ以外には選べない(画面側で無効にしている)。
	void SetTeamSize(int teamSize) { m_teamSize = (teamSize < 1) ? 1 : (teamSize > 3 ? 3 : teamSize); }
	int GetTeamSize() const { return m_teamSize; }	// 1=1v1、2=2v2、3=3v3
	void SetPlayStyle(VsBotPlayStyle style) { m_playStyle = style; }
	VsBotPlayStyle GetPlayStyle() const { return m_playStyle; }

private:
	GameModeState() = default;

	// NOTE: SelectSceneを経由せずに直接ArenaSceneが生成されるケースは現状無いはずだが、
	// 万一そうなった場合にも安全側(通常の試合)にフォールバックしておく。
	GameMode m_mode = GameMode::VsBot;
	int m_teamSize = 1;
	VsBotPlayStyle m_playStyle = VsBotPlayStyle::Play;
};
