#pragma once
//==============================================================================
// SpectateCameraRig.h
//
//   観戦(ボットだけの試合)のカメラの「選んでいるもの」と「追う車」を持つ部品(2026-12-15 に作り直した。段階3で一列の並びの形にした)。
//   カメラ本体は書かない: 追う車は ArenaScene が CameraChase へ渡し、ディレクターの絵(寄りの絵・真上の絵)は gameplay/DirectorCamera、
//   オートカムの絵は gameplay/AutoCamera が決めて、ArenaScene が CameraChase::SetPoseOverride へ渡す。
//
//   一列の並び(本家の観戦の帯の形。ユーザー決定): 青のチームのボット(番号の小さい順)→ オレンジのチームのボット(番号の小さい順)→
//     ディレクター → オートカム。スロットは青→オレンジの順に並んでいるので、並びの番号 i は
//       i < 台数       : そのスロットのボットを追うカメラ(Bot。そのボットのボールカメラ)
//       i == 台数      : ディレクター(Director。自動で追う車・絵を替える)
//       i == 台数 + 1  : オートカム(AutoCam。壁の外の決まった置き場所から追う)
//   操作(ArenaScene::ReadSpectateCameraInput): コントローラーの LB=前・RB=次(端まで行ったら反対の端へ)、キーボードは文字の段の
//     数字キー 1〜9 で並びの番号を直接選ぶ(並びに無い数字は何もしない)。切り替えはどれも1コマのカット。
//   以前の操作(LB / RB・Q / E でディレクター ⇔ オートカム、← → で特定のボット、「直前の種類へ戻る」)は 2026-12-15 の段階3でやめた。
//
//   このクラスは GPU・入力・ゲームの状態を読み書きしない(値を受け取って値を返すだけ)。
//==============================================================================

class SpectateCameraRig {
public:
	enum class Mode : int { Director = 1, AutoCam = 2, Bot = 3 };

	void Reset(int carCount);

	int CarCount() const { return m_carCount; }
	Mode GetMode() const { return m_mode; }
	// CameraChase が追う車(ディレクターなら DirectorCamera が選んだボット、特定のボットを追うカメラならそのボット)。
	int FollowSlot() const { return m_followSlot; }
	// 選んでいるものか追う車が変わるたびに増える番号。
	unsigned Serial() const { return m_serial; }

	// 一列の並び
	int EntryCount() const { return m_carCount + 2; }
	int DirectorIndex() const { return m_carCount; }
	int AutoCamIndex() const { return m_carCount + 1; }
	int SelectedIndex() const;
	// 並びの番号 index を選ぶ(範囲外は false。同じものなら変わらず false)。
	bool SelectIndex(int index);
	// LB(dir<0)/ RB(dir>0)。端まで行ったら反対の端へ。変わったら true(並びが1つ以上あれば必ず変わる)。
	bool Step(int dir);

	// RPC・テスト・試合をまたいで覚えた値の戻し用: 種類の直接指定(1〜3)。変わったら true。
	bool SetMode(int mode);
	// ディレクターが選んだ車・RPC の指定。範囲外・同じ番号は false。
	bool SetFollowSlot(int slot);

private:
	int m_carCount = 1;
	Mode m_mode = Mode::Director;
	int m_followSlot = 0;
	unsigned m_serial = 0;
};