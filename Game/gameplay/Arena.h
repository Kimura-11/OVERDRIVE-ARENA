#pragma once
//==============================================================================
// Arena.h
//
//   ロケットリーグ風の「競技場(フィールド)」クラスです。
//   床・壁・天井を単純な直方体6枚ではなく、四隅を面取りしたコーナーと、
//   床-壁・壁-天井の継ぎ目を滑らかな曲面(円弧)でつないだ1枚の静的メッシュ
//   として生成します(ArenaGeometry.h参照)。物理コライダー(BulletPhysicsWorld側の
//   btBvhTriangleMeshShape)と描画メッシュは、まったく同じ頂点データから作るため、
//   見た目と当たり判定が常に一致します。
//
//   この曲面のおかげで、車が減速せずに壁や天井へスムーズに登れる(壁走り・
//   天井走行への移行)、ボールが自然にコーナーを転がる、といった挙動が
//   実現できます。
//==============================================================================
#include <vector>
#include <d3d11.h>
#include <wrl/client.h>
#include "../system/commontypes.h"
#include "../system/CMaterial.h"
#include "../system/ShaderCache.h"	// CachedShader(CShader と同じ使い方。コンパイル結果をプロセスの中で使い回す)
#include "../physics/IPhysicsWorld.h"
#include "ArenaGeometry.h"
#include "GoalFrameBand.h"	// GoalFrameBandParams (GetGoalFrameBandParams)
#include "ArenaMesh.h"
#include "../system/CMeshRenderer.h"

class Arena {
public:
	// フィールドの内寸(幅=X, 高さ=Y, 奥行き=Z)
	// 実際のロケットリーグのフィールド寸法(奥行き約10240uu, 横幅約8192uu, 天井高さ約2044uu)を
	// このプロジェクトのスケール(RLの単位を1cmとみなし、÷100でこのゲームの1mに変換)で反映。
	static constexpr float FieldWidth = 82.0f;
	static constexpr float FieldHeight = 20.0f;
	static constexpr float FieldDepth = 102.0f;

	// NOTE(追加):
	// コーナー・ランプ関連の調整値。CornerBevelは4つの垂直コーナーに入れる平らな斜め面取り
	// (実際のロケットリーグのコーナー構造と一致させている——丸みではなく、平らにマイター
	// カットされたコーナー壁)。FloorRampRadius/CeilingRampRadiusは、床→壁、壁→天井の
	// 曲面遷移(この機能が本来目指している「滑らかなカーブ」そのもの)の半径で、8角形の
	// 全周(直線の壁4面+コーナー面取り4面)に沿ってスイープされる。*RampSegmentsは、各四分円
	// カーブを何枚の平らな面で近似するかを制御する(1以上である必要がある)。CornerBevelと
	// 2つのランプ半径は、FieldWidth/FieldHeight/FieldDepthの半径(half-extent)より
	// 十分小さく保つこと——コーナーのインセット計算(ArenaGeometry.cppのInsetOctagon参照)は、
	// オフセットによって8角形が退化・自己交差しないことを前提にしている。
	//
	// NOTE(追加): 以前はすべてstatic constexpr(コンパイル時定数)だったが、ImGuiの
	// チューニングUI(DrawTuningUI参照)から実行時に調整できるようにするため、通常の
	// メンバー変数へ変更した。値を変えただけでは既に生成済みのメッシュ・剛体には反映
	// されないため、DrawTuningUI()は変更を検知するとRegenerate()を呼び、メッシュと
	// 物理コライダーを丸ごと作り直す(FieldWidth/Height/Depthはフィールド全体の寸法という
	// より根本的な値のため、対象外としてstatic constexprのまま残している)。
	float CornerBevel = 8.0f;
	// NOTE(修正): 以前は5.0/4.0だった(さらにその前は3.0/2.5)。実際のロケットリーグの
	// ゲーム内定数では、床→壁の遷移半径は約256uu(フィールド半幅4096uuに対して約6.25%)
	// というごく小さい値で、面の大部分は平坦——5.0/4.0はフィールド半幅(41.0)に対して
	// 12%前後もあり、アリーナ全体が丸まりすぎて見える指摘があった。実測比率を
	// このプロジェクトのスケール(半幅41.0)に当てはめた2.5/2.0へ縮小した。
	// NOTE(修正): 過去に「半径が小さいとCar::ApplySteeringの自動水平補正がカーブの
	// 法線変化に追従しきれず、カーブ途中で接地(wheels down)を失う」という不具合が
	// あり、それを受けて半径を3.0/2.5→5.0/4.0へ広げた経緯がある(Car.hの
	// m_autoLevelGainコメント参照)。今回さらに半径を縮めた(しかも当時の3.0/2.5より
	// even小さい2.5/2.0)ため、同じ不具合の再発を避けるべくCar::m_autoLevelGain/
	// m_autoLevelMaxSpeedも合わせて引き上げている——ただしこれはコード上の類推による
	// 見積もりで実走行では未検証のため、壁・天井のカーブ走行中に接地を失わないか
	// 実機での確認をお願いしたい。
	// NOTE(修正・取り消し): car-soccer.com(参考ゲーム)のアリーナ衝突メッシュを頂点レベルで
	// 解析した結果に基づき、一時的に2.5/2.0→3.9/6.5へ拡大(かつ大小関係を逆転)したが、
	// ユーザーが実際のロケットリーグ本編で撮影したスクリーンショットと比較したところ、
	// 実機のカーブは本作より明らかに小さく鋭い区間に収まっており、car-soccer.com由来の
	// 比率(床9.4%・天井15.75%)は実物RLの実際の見た目とは合っていなかったと判断された。
	// 上のNOTEの通り、この2.5/2.0という値自体が既に実物RLの公開されているゲーム内定数
	// (床→壁の遷移半径 約256uu ÷ フィールド半幅4096uu ≈ 6.25%)に基づいており、
	// スクリーンショット比較の結論とも整合するため、この値へ戻す。
	// NOTE(修正): 床→壁の半径を256uuの丸めなし換算値(256/100=2.56)へ微調整。
	float FloorRampRadius = 2.56f;
	float CeilingRampRadius = 2.0f;
	// NOTE(修正): 以前は6/6だった。各セグメントは平らな面なので、コリジョンメッシュの実際の
	// 表面法線は滑らかに変化するのではなく、面の継ぎ目ごとに段階的にジャンプする——これは
	// 低ポリゴンのコリジョンメッシュ全般でよく知られる問題で(どの物理エンジンの接触ソルバーも、
	// 滑らかに補間された法線ではなく、三角形ごとの「平らな」法線に対して解決を行う)、
	// Carのsurface Normal駆動の自動水平補正(Car::m_autoLevelGain参照)は、その小さな
	// 不連続のひとつひとつに反応し、増幅してしまう——ランプを走行中、車がガタガタ/
	// カクカクした挙動になる、という不具合として報告された。セグメント数を増やすほど
	// 1面あたりの角度変化が小さくなり、そのぶんスナップの大きさも直接小さくなる。
	// 純粋なジオメトリデータの変更であり(他箇所のロジック変更は不要)、コストは
	// Arena::Init()時の一度きりなので、この値を上げるのは低リスク。数百個の静的三角形が
	// 追加される程度は、現代のGPUにとって無視できる負荷。
	//
	// NOTE(修正・カーブ区間「停止しては動く」不具合対応): 14(上記のオートレベルのガタつき
	// 対応で6から引き上げた値)のままでも、別の症状が残っていた——ヘッドレスRPC+実測ログで
	// 診断したところ、サスペンションの無い箱型剛体がこの14分割(1枚あたり約6.4°)の
	// パネルの継ぎ目を横切るたびに、Bulletの接触ソルバーがその角度差を一度に解決しようと
	// して、前進運動量の大部分を法線方向へ逃がしてしまう(実測: 1フレームで前進速度の
	// 96%が消失)ことが原因と判明した。BulletPhysicsWorld.cpp側で接触ごとの摩擦・ERPを
	// 弱める対策(gContactAddedCallback)を先に試したが、1枚あたりの角度差そのものは
	// 変わらないため改善は部分的だった。ユーザーの承認を得て、今回の不具合対応に限り
	// この値を32へ引き上げる(1枚あたり約2.8°、以前のガタつき対応時の半分未満)。
	// 実機での走行確認が必要(未検証)。
	int FloorRampSegments = 32;
	int CeilingRampSegments = 32;

	// NOTE(修正): 実際に物理的・見た目上の開口部として存在するゴール(ArenaGeometry.h/.cppの
	// goalHalfWidth/goalHeight/goalDepthパラメータを参照)。実際のロケットリーグのフィールド定数
	// (ポスト間隔の半分=892.755uu、ゴール高さ=642.775uu、ゴール奥行き=880uu)を1/100スケールに
	// 変換した値。以前はGoalDepthの確度の高い実測値が見つからず独自の推定値(5.0)にしていたが、
	// 実測値(880uu)が判明したため、幅:高さ:奥行き ≈ 2.78:1:1.37という実際の比率に合わせて
	// 8.8へ修正した。
	float GoalHalfWidth = 8.93f;
	float GoalHeight = 6.4275f;
	float GoalDepth = 8.8f;

	// NOTE(修正): 以前はゴールネット空洞の奥の角に小さな面取り(GoalCornerBevel)+
	// 床・天井付近だけの軽いフィレット(GoalInteriorBevelRadius)を足しただけだったが、
	// それでも継ぎ目の曲率が小さく、車が床→側面→天井とループ走行できないという指摘が
	// あった。「角を削る」のではなく、ネット空洞そのものを断面が角丸長方形(半径が
	// 高さの半分に達するとカプセル状)のトンネルとして生成する方式に置き換えた
	// (ArenaGeometry.cppのappendGoalBox参照)。GoalTunnelRadiusがその半径、
	// GoalTunnelSegmentsが円弧1/4周あたりの分割数(滑らかさ)。手前側(ポスト/
	// クロスバー側)の断面は半径0の矩形から始まり、アリーナ本体の壁面スイープの
	// 穴の縁と厳密に一致させたまま、奥へ進むにつれてこの半径まで滑らかに広がる。
	// 0にすると角ばった箱に戻る。
	// NOTE(修正): 以前は3.0(高さの半分=約3.2に近く、事実上カプセルに近い丸み)だったが、
	// 本家ロケットリーグのゴール開口部は「側壁はほぼ垂直で、上部の角だけがフィレットで
	// 丸まっている」角丸長方形に近い形状で、カプセル(側面全体が丸い)ではない。側壁の
	// 直立区間を十分残しつつ上部だけはっきり丸めるため、半径を2.1へ下げた。
	float GoalTunnelRadius = 2.1f;
	int GoalTunnelSegments = 8;

	// NOTE(追加): ゴールポスト(参考画像の発光するネオン管状フレーム)。開口部の上部2角を
	// 丸めた「コ」の字型(左ポスト-クロスバー-右ポスト、床側は開いたまま)の円形断面チューブを、
	// 壁の開口部の縁のすぐ手前(フィールド側)に生成する(ArenaGeometry.cppのappendGoalPost
	// 参照)。見た目専用の別メッシュ・発光マテリアルで、常に不透明・シーンの明るさに左右
	// されない色で描画する(m_goalPostShader/m_goalPostMaterial、DrawGoalPosts()参照)。
	// 色は本家ロケットリーグの既定チームカラー(青/オレンジ)に合わせている。
	// NOTE(修正・実機確認): 一度、見た目のメッシュをそのままTriangleMeshの物理コライダーにし、
	// 車だけ衝突グループで除外する実装を試したが、実機で車がまだ引っかかったとの報告を受けた。
	// 物理的な衝突応答(押し返し)は一切行わず、「触れているかどうか」の判定だけを提供する
	// 方針に変更した——コライダー自体はポスト実装前の状態(存在しない)に戻し、代わりに
	// IsTouchingGoalPost()という純粋な幾何学的な距離判定(Bulletの剛体・衝突応答を一切
	// 経由しない)を用意する。呼び出し側(ArenaScene)が毎フレーム車・ボールの位置で問い合わせ、
	// 結果を診断用に保持するだけで、位置や速度には一切影響しない。
	float GoalPostTubeRadius = 0.18f;
	int GoalPostTubeSegments = 10;
	// NOTE(修正・実機確認「壁から出っ張る」対応): 以前は+0.15(中心線を壁の開口部の縁から
	// フィールド側へ0.15m出す)にしていた——半径(0.18)を足すと、チューブの手前側の面が
	// 壁面から最大0.33mも飛び出して見えていた。中心線ではなく「チューブの手前側の面」が
	// ちょうど壁面と同じ位置になるよう、-GoalPostTubeRadius(既定値どうしが一致する値)を
	// 既定にした——これで(壁の開口部の縁の形状に沿う前提の範囲では)フィールド側へ一切
	// 飛び出さない。負の値は中心線を壁の内側(奥)へ埋め込む向き。ImGuiでTubeRadiusを
	// 変えた場合、この値も合わせて-TubeRadiusへ調整するときれいに壁面と面一になる。
	float GoalPostForwardOffset = -0.18f;
	// NOTE(修正): 自陣(-Z)=青、敵陣(+Z)=オレンジ。以前(2026-10-22)は実機確認で自陣=オレンジ・敵陣=青に
	// 入れ替えたが、ImGuiのラベル(ColorHome(自陣/青)・ColorAway(敵陣/オレンジ))と保存キーに合わせて戻した。
	// 壁・ゴールネットの頂点色(ArenaGeometry.cpp)も同じ向き(自陣=青・敵陣=オレンジ)にそろえてある。
	float GoalPostColorHome[3] = { 0.15f, 0.55f, 1.00f };	// 自陣(-Z): 青
	float GoalPostColorAway[3] = { 1.00f, 0.45f, 0.05f };	// 敵陣(+Z): オレンジ
	float GoalPostGlowIntensity = 1.4f;	// 発光の強さ(色に掛ける倍率。1超で白飽和気味の輝き)

	// ゴールの枠の描き方(2026-12-01)。0=今までの立体の管(appendGoalPost のメッシュ)、1=開口部のふちに沿った色の帯(既定。gameplay/GoalFrameBand)。
	// どちらも見た目だけ(当たり判定は無い)。切り替えても作り直し(Regenerate=物理の剛体の作り直し)は走らず、DrawGoalPosts が描くメッシュを選ぶだけ。
	// 管の形の値(TubeRadius・ForwardOffset)は、帯のときも IsTouchingGoalPost とゴール爆発の枠の光(EffectArenaInfo)がそのまま使う。
	// 色(ColorHome/ColorAway)と明るさ(GlowIntensity)は管と帯で共通。
	int GoalPostStyle = 1;
	float GoalFrameBandWidth = 0.35f;	// 帯の幅[m](開口部のふちから外側へ。推測の値)
	float GoalFrameBandLift = 0.03f;	// 帯を壁の面からフィールド側へ浮かせる量[m](床のカーブとの継ぎ目のちらつき対策)
	// ゴールの前の床の線(2026-12-07。gameplay/GoalFrameBand の BuildGoalFloorLine)。左右の帯の足元を平らな床の上の線でつなぎ、開口部を囲む閉じた枠にする。
	// 太さ = GoalFrameBandWidth、色 = ColorHome/ColorAway(帯と共通)。帯のとき(Style=1)だけ描く。ゴールの判定の線(z=±51.0)ではない(約2.6m 手前の平らな床の終わり)。
	bool GoalFloorLineEnabled = true;
	float GoalFloorLineLift = 0.02f;	// 床から浮かせる量[m](ボールの床の目印 0.06・今までの丸影 0.03 より低く。床とちらつかない量)

	// 色の帯の検証用(RPC GET_GOAL_FRAME / SET_GOAL_FRAME。保存しない)。
	struct GoalFrameDebug {
		bool colorOverride = false;		// 帯をこの色で作る(撮影のテストで画素を数える)
		float color[3] = { 1.0f, 0.0f, 1.0f };
		bool noDraw = false;			// 描いたことにして描かない(テストが FAIL を出せることの確認用)
		int fault = 0;					// GoalFrameBandFault(0=なし、1=幅、2=内側へずらす、3=浮かせすぎ)
		int styleOverride = -1;			// 0/1=GoalPostStyle の代わりに使う(保存しない一時の値)、-1=使わない
		// 床の線(2026-12-07)
		bool floorColorOverride = false;	// 床の線だけをこの色で作る(撮影のテストで帯と分けて画素を数える)
		float floorColor[3] = { 0.0f, 1.0f, 1.0f };
		bool floorNoDraw = false;		// 床の線を描いたことにして描かない
		int floorFault = 0;				// GoalFloorLineFault(0=なし、1=すき間、2=浮かせすぎ)
	};
	GoalFrameDebug& GoalFrameDebugRef() { return m_goalFrameDebug; }
	struct GoalFrameInfo {
		int style = 1;					// 今使っている描き方
		int bandVertices = 0, bandTriangles = 0, bandPathPoints = 0;
		float bandCornerRadius = 0.0f, innerEdgeError = 0.0f, outerWidthError = 0.0f, surfaceError = 0.0f;
		int insideOpening = 0;
		int bandRebuilds = 0;			// 帯のメッシュを作った回数
		int regenerates = 0;			// Regenerate(物理の剛体を含む作り直し)の回数
		int tubeDraws = 0, bandDraws = 0, skippedDraws = 0;
		uint64_t physicsHash = 0;		// 物理の頂点・インデックスのハッシュ(帯で変わらないことの確認用)
		uint64_t tubeHash = 0;			// 管の頂点・インデックスのハッシュ
		uint64_t bandHash = 0;			// 帯の頂点(位置・法線・色)・インデックスのハッシュ(2026-12-01。ふちの線の作り方を変えても帯が変わらないことの確認用)
		int tubeVertices = 0;
		// 床の線(2026-12-07)。検査値は帯の頂点と突き合わせて Arena::RebuildGoalFrameBand が求める。
		int floorVertices = 0, floorTriangles = 0;
		int floorFootMatches = 0, floorFootTotal = 0;	// 床の線の奥側の角のうち、x・z が帯の足元の頂点とビット単位で同じもの / 角の数
		int floorJointMatches = 0, floorJointTotal = 0;	// つなぎの上の端のうち、帯の頂点とビット単位で同じ位置のもの / 上の端の数
		float floorLiftError = 0.0f, floorWidthError = 0.0f, floorExtentError = 0.0f, floorJointClearance = 0.0f;
		int floorIntoOpening = 0;
		int floorDraws = 0, floorSkippedDraws = 0;
		uint64_t floorHash = 0;
	};
	const GoalFrameInfo& GetGoalFrameInfo() const { return m_goalFrameInfo; }
	int EffectiveGoalPostStyle() const { return m_goalFrameDebug.styleOverride >= 0 ? m_goalFrameDebug.styleOverride : GoalPostStyle; }
	// 色の帯のメッシュだけを作り直す(物理・管には触れない)。帯の値・色・検証用の値を変えたときに呼ぶ。
	void RebuildGoalFrameBand();
	// 帯の形の値(色は入れない)。ポストに当たったかの判定(gameplay/GoalPostHit)が、帯と同じふちの線を使うために読む。
	GoalFrameBandParams GetGoalFrameBandParams() const;

	// NOTE(追加): ゴール開口部の実際の上端の高さ(GoalHeightそのものではなく、階層境界
	// スナップ後の実際の値。ArenaGeometry::goalTopYのコメント参照)。ゲームプレイ側の
	// ゴール判定(ArenaScene::CheckGoalAndRespawn())は、GoalHeightではなく必ずこちらを
	// 使うこと——さもないと、要求値より実際の開口部が高くなる組み合わせ(FloorRampRadius/
	// CeilingRampRadiusを大きく調整した場合など)で、ボールが見た目上・物理的には正当に
	// 開口部を通過しているのに判定だけが古い高さを基準にしていて、ネットの中に閉じ込め
	// られたままゴール扱いされない、という不整合が起こる。
	float GetEffectiveGoalHeight() const { return m_effectiveGoalHeight; }

	// NOTE(追加): 上のNOTE参照。物理コライダーを経由しない、純粋な幾何学的判定。pointから
	// 見て、左右どちらかのゴールポスト(3本の線分: 左ポスト・クロスバー・右ポスト。実際の
	// チューブの丸めた上部コーナーや床-壁カーブへの追従は簡略化して無視している——判定専用
	// なのでそこまでの精度は不要)までの最短距離が、GoalPostTubeRadius+probeRadius以下なら
	// trueを返す。outIsHomeが非nullなら、trueの場合に自陣(-Z)側かどうかを書き込む。
	bool IsTouchingGoalPost(const Vector3& point, float probeRadius, bool* outIsHome = nullptr) const;

	void Init(IPhysicsWorld* physicsWorld);
	void Dispose();

	// 不透明パス: 床(上向きの面)だけを描く。車・ボールより先に呼ぶ。
	void Draw();

	// NOTE(追加・壁と天井を半透明のガラス+薄いグリッド線にする): 壁・天井・曲面(床以外)を、
	// 深度バッファに書き込まずアルファブレンドで両面描画する。車・ボールを描いた*後*に呼ぶこと
	// (先に描くと、壁の外側から見たとき壁の向こうの車・ボールが深度テストで消えてしまう)。
	void DrawTransparent();

	// NOTE(追加): ゴールポスト(上記GoalPostTubeRadius等参照)。常に不透明・発光色なので、
	// Draw()/DrawTransparent()どちらの床/ガラス分岐にも属さない独立した3回目の描画呼び出し。
	// 呼び出し順は問わない(深度テストは通常通り行う不透明メッシュのため)。
	void DrawGoalPosts();

	// ガラス(壁・天井)の見た目の調整値。DrawTuningUI()のスライダーで調整可能。
	float GlassColor[3] = { 0.55f, 0.75f, 1.00f };	// ガラスの色(線の色も同じ)
	// Draw the glass from the inside only (back-face culling), so the walls disappear when the camera is outside (the ball cam goes outside the walls, as in the original game).
	// Flip = the mesh winding is the other way round (not needed: CULL_BACK is right). OneSided off = double sided as before.
	bool GlassOneSided = true;
	bool GlassOneSidedFlip = false;
	float GlassBaseAlpha = 0.06f;					// 面自体の濃さ(0で完全に透明、線だけが見える)
	float GlassLineAlpha = 0.55f;					// グリッド線の濃さ
	float GlassGridSpacing = 6.0f;					// グリッドの間隔(m)
	float GlassLineWidthPixels = 1.3f;				// 線の太さ(画面上のピクセル)
	float GlassFloorNormalY = 0.9f;					// 法線Yがこれを超える面を「床」(不透明)とみなす

	// 床の芝(shader/floorGrassPS.hlsl。見た目専用で、床の形・当たり判定とは無関係)。DrawTuningUI()の
	// 「芝(床)」で調整でき、Arenaグループに保存される。色は「素の色」で、今までの床の色と同じく
	// ライティングの項(床で約1.75倍)が掛かる。縞はゴールからゴールの向き(Z)に垂直な帯で、中央の帯が
	// ハーフラインをまたぐ(13本×7.85m=壁から壁の102m)。ハーフラインはz=0、センターサークルの中心は(0,0)。
	// シェーダーを読めなかったとき、またはGrassEnabledがオフのときは、今までの緑の床で描く。
	bool GrassEnabled = true;
	float GrassColorLight[3] = { 0.166f, 0.358f, 0.134f };	// 明るい帯(中央の帯と、1つおきの帯)
	float GrassColorDark[3] = { 0.139f, 0.314f, 0.112f };	// 暗い帯
	float StripeWidth = 7.85f;			// 縞の幅(m)
	float NoiseStrength = 0.06f;		// 細かいノイズの強さ(色の±割合)
	float NoiseScale = 0.12f;			// ノイズの粒の大きさ(m)
	bool LinesEnabled = true;
	float LineColor[3] = { 0.55f, 0.55f, 0.55f };	// ライン(素の色。ライティングの項で白に近くなる)
	float LineThickness = 0.25f;		// ラインの太さ(m)
	float CenterCircleRadius = 10.0f;	// センターサークルの半径(m)

	// NOTE(追加): アリーナのライティング調整値(shader/arenaLightingPS.hlslの定数バッファb7へ
	// Draw()のたびに転送される)。従来は「真上からの平行光源1つ+ごく弱い環境光」だったため、
	// 天井や壁-天井のカーブ(下向きの面)にほとんど光が当たらず真っ暗だった。
	// 空色/地面色は半球アンビエント(上向きの面は空色、下向きの面は地面色)、ポイントライトは
	// 天井付近に3x4個並べた投光器+各ゴールネット前に1個。DrawTuningUI()のスライダーで調整可能。
	float LightSkyColor[3] = { 0.60f, 0.62f, 0.70f };
	float LightGroundColor[3] = { 0.42f, 0.44f, 0.52f };
	float LightPointColor[3] = { 1.00f, 0.96f, 0.88f };
	float LightPointIntensity = 0.16f;	// 1個あたりの強さ
	float LightPointRadius = 55.0f;		// 光が届く距離(m)
	float LightCeilingDrop = 2.5f;		// 天井から投光器までの距離(m)
	float LightDirectionalScale = 0.6f;	// 既存の平行光源(Renderer::GetLight)の寄与の倍率
	float LightWrap = 0.5f;				// 0=通常の拡散、大きいほど光に背を向けた面にも回り込む

	// NOTE(追加): 上記のコーナー/ランプ/ゴール関連の調整値をImGuiのスライダーとして
	// まとめて描画する(Car::DrawTuningUIと同じ考え方)。いずれかの値が変化した場合は
	// Regenerate()を呼び、メッシュ・物理コライダーを新しい値で作り直す——スライダーを
	// ドラッグしている間は毎フレーム再生成が走ることになるが、このアリーナ程度の
	// ポリゴン数であれば十分軽量。
	void DrawTuningUI();

private:
	// NOTE(追加): Init()が最初の生成、DrawTuningUI()が値変更のたびに呼ぶ再生成を、
	// どちらもこの1つの関数にまとめている(ArenaGeometry生成→物理コライダー再作成→
	// 描画メッシュ再アップロード、という同じ手順を2箇所に重複させないため)。
	// 既存の剛体があれば先に破棄してから作り直す。
	void Regenerate();
	IPhysicsWorld* m_physicsWorld = nullptr;

	// GetEffectiveGoalHeight()参照。Regenerate()のたびにGenerateArenaGeometry()の結果
	// (ArenaGeometry::goalTopY)からキャッシュし直す。
	float m_effectiveGoalHeight = 0.0f;

	// 床・壁・天井・コーナーすべてを1つの静的メッシュにまとめた剛体(btBvhTriangleMeshShape)
	RigidBodyHandle m_body = INVALID_RIGID_BODY;

	// GenerateArenaGeometry()の結果を、CreateRigidBody()呼び出しが終わるまで保持しておく
	// 必要はない(Bullet側は内部にコピーする)が、Draw()用の頂点データ生成にも
	// 同じ結果を使うため、Init()内でローカルに1回だけ生成して両方に渡す。
	ArenaMesh m_mesh;
	CMeshRenderer m_meshRenderer;
	CMaterial m_material;
	CachedShader m_shader;

	// ゴールポスト(発光チューブ)専用のメッシュ・マテリアル・シェーダー。本体とは別の
	// 頂点/インデックスバッファ(ArenaGeometry::goalPostVertices/Indices)から作る
	// (DrawGoalPosts()参照)。シェーダーはunlitTextureVS/PS(TextureEnable=FALSE)を使う——
	// これは`Out.Diffuse = 頂点色 * Material.Diffuse`をそのまま出力するだけで、法線・
	// シーンの光源(Renderer::GetLight)を一切参照しない。これにより、頂点色で既に
	// 塗り分けてある自陣(青)/敵陣(オレンジ)の色を、周囲の明るさに関係なく一定の
	// 明るさ(Material.Diffuse=GoalPostGlowIntensity)で光らせる、参考画像のネオン管
	// のような見た目になる。
	ArenaMesh m_goalPostMesh;
	CMeshRenderer m_goalPostMeshRenderer;
	CMaterial m_goalPostMaterial;
	CachedShader m_goalPostShader;
	bool m_hasGoalPostMesh = false;
	// 色の帯(GoalPostStyle=1)のメッシュ。シェーダー・マテリアルは管と共用(m_goalPostShader / m_goalPostMaterial)。
	ArenaMesh m_goalFrameMesh;
	CMeshRenderer m_goalFrameMeshRenderer;
	bool m_hasGoalFrameMesh = false;
	// ゴールの前の床の線(2026-12-07)。帯とは別のメッシュ(帯の頂点のハッシュを変えないため)。シェーダー・マテリアルは帯と共用。
	ArenaMesh m_goalFloorLineMesh;
	CMeshRenderer m_goalFloorLineMeshRenderer;
	bool m_hasGoalFloorLineMesh = false;
	GoalFrameDebug m_goalFrameDebug;
	GoalFrameInfo m_goalFrameInfo;

	// shader/arenaLightingPS.hlslのcbuffer ArenaLightBuffer(register b7)と同じ並びにすること
	// (float4 x 5、16バイト境界)。
	struct ArenaLightParams {
		float skyColor[4];
		float groundColor[4];
		float pointColor[4];		// rgb + w=強さ
		float lightParams[4];		// x=半径, y=天井からの距離, z=平行光源の倍率, w=回り込み
		float fieldSize[4];			// x=幅, y=高さ, z=奥行き, w=ゴール前ライトのZ位置(絶対値)
		float glassParams[4];		// x=パス(0=床, 1=ガラス), y=グリッド間隔, z=線の太さ(px), w=面の濃さ
		float glassColor[4];		// rgb=色, a=線の濃さ
		float glassParams2[4];		// x=床とみなす法線Y
		// 壁・天井の装飾(gameplay/ArenaDecoParams。2026-11-26)。ガラスのパスだけが読む。
		float decoMode[4];			// x=装飾の有無(0=今までのガラスそのまま), y=模様(0=格子,1=六角形,2=両方), z=根元の帯の有無
		float hexParams[4];			// x=六角形の大きさ[m], y=線の太さ[px], z=線の濃さ
		float hexColor[4];			// rgb=線の色, w=遠くでの濃さの倍率
		float hexFade[4];			// x=近い距離[m], y=遠い距離[m], z=線が消えるセルの大きさ[px], w=濃さそのままのセルの大きさ[px]
		float bandColor[4];			// rgb=帯の色, a=帯の濃さ
		float bandParams[4];		// x=帯の上端[m], y=床→壁のカーブの半径, z=壁→天井のカーブの半径, w=ゴールの半幅
	};
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_lightParamsBuffer;
	// 定数バッファb7を最新の値で更新して結び付ける。glassPass=0で床、1でガラス。
	void UploadLightParams(int glassPass);

	// 床の芝のピクセルシェーダー(shader/floorGrassPS.hlsl)と、その定数バッファb8
	// (float4 x 4。shaderのcbuffer FloorGrassBufferと同じ並びにすること)。
	// 頂点シェーダーとレイアウトはm_shader(arenaLightingVS)のまま、不透明パスのPSだけを差し替える。
	// 読めなかったときはm_floorPSが空のままで、Draw()はm_shaderだけで描く(緑の床)。
	struct FloorGrassParams {
		float colorLight[4];		// rgb=明るい帯, w=ラインの太さ
		float colorDark[4];			// rgb=暗い帯, w=センターサークルの半径
		float lineColor[4];			// rgb=ライン, w=ラインの有無(0/1)
		float grassParams[4];		// x=縞の幅, y=ノイズの強さ, z=ノイズの周波数(1/粒の大きさ)
	};
	bool LoadFloorShader();
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_floorPS;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_floorParamsBuffer;
	// ガラス描画用のパイプラインステート(深度テストは行うが書き込まない/両面描画)。
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> m_glassDepthState;
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_glassRasterizerState;
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_glassRasterizerBack;
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> m_glassRasterizerFront;
};
