#pragma once
//==============================================================================
// NameTagText.h
//
//   車の上の名札(⑦の B。hud/elements/NameTagHud)に、どの車に出すか、画面のどこに出すか、大きさと濃さを決める純粋関数。描画(Hud2D)にもゲームの状態にも依存しない。
//   HUD の要素と、検証用の RPC(GET_HUD_OVERLAY)が同じ関数を呼ぶ(ヘッドレスは描画しない=カメラの行列が無いので、「どの車に出すか」だけを確かめる)。
//   日本語の文字列は持たない(名前は hud/HudNames が、スロットと観戦かどうかから作る)。
//
//   [出す場面] ボット戦の試合中だけ(プレイ・観戦・リプレイ)。トレーニングは値を作る側(ArenaScene)が車を渡さないので出ない(デバッグ用のボットにも出ない)。
//   [出さない車] プレイの試合中は自分の車(スロット0)。観戦はカメラが追っているボット(ボールを追う状態では全員に出す)。リプレイ中は仮のカメラが追っている車
//     (自分の車も「あなた」として出す)。カメラの後ろ・画面の外(少し余白を見る)の車。画面の端に寄せる表示はしない。
//   [隠れ方(2026-11-24、案B)] 手前にあるほうを前に見せる(本家と同じ考え方)。名札は HUD(Hud2D)で描くが、描く直前にピクセルシェーダーを替え、画素ごとに
//     シーンの奥行きと比べて、手前の不透明なもの(ボール・車・ゴールの柱・床など)に重なる部分だけを欠けさせる(hud/elements/NameTagHud、Hud2D::BeginDepthOcclusion、
//     shader/nameTagPS.hlsl)。壁・天井のガラス・空・粒子は奥行きを書き込まないので、隠さない。名札の奥行きは、名札の点からカメラ側へ DepthBias()(既定
//     kNameTagDepthBias)寄せた点のハードウェアの深度(depthNdc。自分の車体で欠けないため)。アンチエイリアスと後処理を全部切った設定(シーンの奥行きを読む口が無い)
//     では、隠さず今までの 2D のまま出す。以前の「ボールに重なったら濃さを下げて丸ごと消す」規則は、この見え方に置き換えて撤去した。
//   [位置] 当たり判定の中心から世界の上方向へ kNameTagHeight(0.9m)の点を、ビュー×射影の行列で画面へ写す(DebugDraw3D と同じ式。あちらは Debug 専用なので書き直した)。
//   [大きさ・濃さ] 大きさ = kNameTagScaleRefDist(8m)÷距離 を 0.55〜1.0 に収める。濃さは15mまで1、60m以上で0.6(間は直線)。距離はカメラから名札の点まで。
//   [描く順] 遠い順(近い名札が上)。ずらして避ける処理は無い。寸法・距離は ui/UiTheme.h の kNameTag*。
//==============================================================================
#include <string>
#include "IHudElement.h"

namespace NameTagText {

	// 画面の座標の変換と、名前の幅(呼ぶ側が渡す。HUD は Hud2D の関数、自己検査は固定の画面の大きさの式)。無いときは札の矩形とボールの画面上の円を求めない。
	struct Layout {
		Vector2 (*ndcToVirtual)(const Vector2& ndc) = nullptr;	// 正規化した画面の座標 → 仮想座標(1920×1080 の仮想キャンバス。縦横同じ倍率)
		float textWidth[HudSnapshot::kMaxNameTagCars] = {};		// 車ごと(tags と同じ番号)の名前の幅[仮想px]。大きさ kNameTagTextSize で測った値
	};

	struct Tag {
		int slot = -1;
		int team = -1;
		bool eligible = false;	// 出す場面・出さない車の規則で、出す対象か(画面の位置とは無関係)
		bool onScreen = false;	// カメラの前で画面の中(余白込み)か。カメラの値が無ければ偽
		bool drawn = false;		// 実際に描くか(eligible かつ onScreen)。手前のものに隠れる部分は、描くときに画素ごとに欠ける(ここでは決めない)
		Vector2 ndc = Vector2::Zero;	// 名札の点の正規化した画面の座標(-1〜1、y は上が+1)。onScreen のときだけ意味がある
		float distance = 0.0f;	// カメラから名札の点まで[m](カメラの値が無ければ 0)
		float carDistance = 0.0f;	// カメラから車(当たり判定の中心)まで[m]
		float scale = 1.0f;		// 大きさの倍率
		float distanceAlpha = 1.0f;	// 距離だけで決まる濃さ(2026-11-24 からは alpha と同じ値)
		float alpha = 1.0f;		// 描く濃さ(距離だけで決まる)
		// 奥行き(onScreen のときだけ)。名札の点からカメラ側へ DepthBias() 寄せた点のハードウェアの深度(0=近い面、1=遠い面)。シーンの奥行きがこれより小さい
		// (手前)画素は描くときに欠ける。寄せる量がカメラまでの距離の半分を超えるときは半分にする(カメラの後ろへ回らないため)。
		float depthNdc = 1.0f;
		// 札の矩形(仮想座標)。Layout があって onScreen のときだけ。描画もこの矩形を使う。
		bool hasPlate = false;
		Vector2 plateMin = Vector2::Zero;
		Vector2 plateMax = Vector2::Zero;
	};

	struct Content {
		int count = 0;				// tags に入っている台数(スナップショットの車の数)
		Tag tags[HudSnapshot::kMaxNameTagCars];
		int drawCount = 0;			// 描く名札の数
		int drawOrder[HudSnapshot::kMaxNameTagCars] = {};	// 描く順(tags の番号。遠い順)
		bool spectate = false;		// 名前の規則(観戦は全員ボット)
		bool cameraValid = false;
		// ボールの画面上の円(仮想座標)。ボールが描かれていて、カメラの前にあり、Layout があるときだけ。名札の描き方には使わない(RPC と撮影の検査のための値)。
		bool ballOnScreen = false;
		Vector2 ballCenter = Vector2::Zero;
		float ballRadius = 0.0f;	// 仮想px
		float ballDistance = 0.0f;	// カメラからボールの中心まで[m]
	};

	// layout が無い(nullptr)ときは、札の矩形とボールの画面上の円を求めない。
	Content Build(const HudSnapshot& snapshot, const Layout* layout = nullptr);

	// 名札の点(世界座標)。当たり判定の中心 + 上へ kNameTagHeight。
	Vector3 AnchorOf(const Vector3& carCenter);

	// 名札の奥行きを比べる点を、名札の点からカメラ側へ寄せる量[m]。既定は kNameTagDepthBias(2026-11-25 に実機で0に決めた)。
	// SetDepthBias は自己検査(NAMETAG_SELFTEST)が寄せる仕組みを確かめるためだけに使う(調整の画面は無い。保存しない)。
	float DepthBias();
	void SetDepthBias(float meters);

	// 名札の奥行き(ハードウェアの深度)。名札の点 anchor から、カメラの位置へ向かって min(DepthBias(), 距離の半分) 寄せた点を写した z/w。
	// カメラの後ろ(近い面より手前)なら false。
	bool TagDepth(const Matrix4x4& viewProj, const Vector3& cameraPosition, const Vector3& anchor, float& outDepth);

	// 自己検査(純粋関数だけ。シーンに依存しない)。"OK pass=N fail=M [failed: …]" を report に入れ、失敗の数を返す。RPC の NAMETAG_SELFTEST。
	int SelfTest(std::string& report);

} // namespace NameTagText
