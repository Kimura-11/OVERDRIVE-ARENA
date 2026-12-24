#pragma once
// アリーナを暗く描くための部品(2026-12-14、タイトルの背景のボット戦の段階③で MenuStage::Draw から取り出した)。
//   試合と共有の照明の値(平行光・アリーナの半球光と投光器の強さ・空の色・太陽・観客の明るさ)に、Apply から Restore までの間だけ
//   倍率を掛ける。メニューの背景(MenuStage::Draw)と、タイトルの背景の試合(TitleBackdropMatch::Draw。ArenaScene::draw の前後)が使う。
//   倍率が1(0.9999 以上)なら何もしない(今までと画素単位で同じ)。必ず Restore で元へ戻す(デストラクターでも戻す)。
//   日本語の文字列リテラルは持たない(コメントだけ)。
#include "../system/renderer.h"

class Arena;
class ArenaBackdrop;

class StageDim {
public:
	StageDim() = default;
	~StageDim() { Restore(); }
	StageDim(const StageDim&) = delete;
	StageDim& operator=(const StageDim&) = delete;

	// 倍率を掛ける(0〜1に収める)。掛けたら true。
	bool Apply(float brightness, Arena& arena, ArenaBackdrop& backdrop);
	// 元の値へ戻す(掛けていなければ何もしない)。
	void Restore();
	bool Active() const { return m_active; }

private:
	bool m_active = false;
	Arena* m_arena = nullptr;
	ArenaBackdrop* m_backdrop = nullptr;
	LIGHT m_savedLight{};
	float m_savedArena[7] = {};
	float m_savedSky[11] = {};
	float m_savedCrowd = 1.0f;
};
