#pragma once
//==============================================================================
// LoadingScene.h
//
//   アリーナに入る前のロード画面のシーン(2026-11-28)。メニューの決定(LoadingScreen::EnterArena)から来て、1フレーム描いたら、
//   次の update で SceneManager::SetCurrentScene("ArenaScene") を呼ぶ(アリーナの読み込みは今までどおりそこで一気に行い、その間は
//   このシーンの最後の画面が出たままになる)。読み込みの後、最低表示時間までの続きと黒へのフェードは ArenaScene の待ちが同じ画面を描く。
//   状態・ヒント・見た目は scene/LoadingScreen。背景は常駐の MenuStage(タイトルのプリセット)。
//
//   既知の問題(H)との関係: SceneManager はこのシーンの dispose() を切り替えで呼ばないが、このシーンは GPU 資源・音・単一インスタンスを持たない
//   (背景は常駐の MenuStage を使うだけ)ので、何も残らない。dispose() は終了時に MenuStage::Release() を呼ぶ(2回呼んでも安全)。
//==============================================================================
#include "../system/IScene.h"

class LoadingScene : public IScene {
public:
	void init() override;
	void update(uint64_t deltaMicroseconds) override;
	void draw(uint64_t deltaMicroseconds) override;
	void dispose() override;

private:
	bool m_drawn = false;	// 1回描いたか(描いたフレームが出た後の update でアリーナへ切り替える)
};
