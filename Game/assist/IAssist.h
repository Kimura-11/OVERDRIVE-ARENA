#pragma once
//==============================================================================
// IAssist.h
//
//   アシスト1つ分のインターフェース。AssistSystem が登録順に呼ぶ。
//   共通の設定(Enabled・Strength・Target)は AssistSystem が持つので、アシストは自分固有の値だけ持てばよい。
//
//   [差し込み口は2つ]
//     ModifyInput    : 入力を物理に渡す前に書き換える(Car::Update の前)。主な口。
//     AddAcceleration: 車の速度に「加速度×dt」を足す(Car::Update の後)。入力の書き換えでは作れないアシスト用
//                      (例: 天井に張り付きやすくする)。Actuator に加速度を渡すだけで、速度は直接書き換えない。
//   どちらも、無効(Enabled=OFF)・強さ0・全体オフ・対象外の車・操作ロック中は呼ばれない
//   (呼ばれないので、全部オフのときは今までと完全に同じになる)。
//   strength は 0〜1(0は呼ばれない)。1が最大で、中間は各アシストが決める(入力の混ぜ具合、力の倍率など)。
//
//   [アシストの追加手順]
//     1. defs/ に IAssist を継ぐクラスを作る(.h/.cpp。ラベルはASCIIで、保存キーになる=後から変えない)。
//     2. AssistRegistry.cpp の RegisterAllAssists に1行足す(自動登録は使わない)。
//     3. Game.vcxproj と Game.vcxproj.filters の両方に登録する。
//     4. 調整値は DrawTuningUI で Tune:: を使えば Assist.ini に保存される(保存したくない値は Tune::SliderFloatTransient)。
//==============================================================================
#include "AssistTypes.h"
#include <string>

namespace Assist {

	class IAssist {
	public:
		virtual ~IAssist() = default;

		// 名前(ASCII)。保存キーの階層名とRPCの name= になる。後から変えない。
		virtual const char* Name() const = 0;

		// 入力を書き換える(Car::Update の前)。input は連鎖の途中の値(前のアシストの結果)。ctx.input は連鎖の前の元の入力。
		virtual void ModifyInput(const Context& ctx, float strength, CarInput& input) { (void)ctx; (void)strength; (void)input; }

		// 速度に足す加速度を Actuator へ渡す(Car::Update の後)。finalInput は Car::Update に渡した最終の入力。
		virtual void AddAcceleration(const Context& ctx, float strength, const CarInput& finalInput, Actuator& actuator) {
			(void)ctx; (void)strength; (void)finalInput; (void)actuator;
		}

		// このアシスト固有の調整項目(Tune:: の部品。AssistSystem の「アシスト名」のツリーの中に並ぶ)。
		virtual void DrawTuningUI() {}

		// RPC(SET_ASSIST)から固有の値を設定する。知らないキーは false を返す。検証用で、保存はしない。
		virtual bool SetParam(const char* key, float value) { (void)key; (void)value; return false; }

		// 任意。デバッグ表示(ImGuiを直接使う。Debugビルドの Assist パネルの中だけで呼ばれる。保存しない)。
		// 判定の途中の値(重みの各成分など)を出す用。既定は何も出さない。
		virtual void DrawDebugUI() {}

		// 任意。Debugビルドだけの「判定の中身」の3D表示(線・床の図形・世界座標の文字。system/DebugDraw3D)。AssistSystem::DrawDebugOverlay が、
		// ImGuiのフレームの中(DebugUI::RedistDebugFunction。F1で消える)から、有効で、この車(slot)に対して直近のフレームで動いたアシストだけに呼ぶ。
		// アシストは自分の記録(直近のフレームの判定の途中の値)から描くだけで、ゲームの状態は変えない。opt は全体のオン・オフ(線・数字)。
		// 既定は何も描かない。呼び出しも実装も #ifdef _DEBUG の中だけ(Releaseには何も入らない)。ASCIIの短い表記で出すこと。
		virtual void DrawDebugOverlay(int slot, const Assist::DebugOverlayOptions& opt) { (void)slot; (void)opt; }

		// 任意。RPC GET_ASSIST の応答の末尾へ、このアシスト固有の " key=value" を足す(先頭に空白を付けて足すこと)。
		// キーは assist_<名前を小文字にしたもの>_ で始めること。既定は何も足さない。検証用。
		virtual void AppendRpcState(std::string& out) const { (void)out; }

		// 任意。シーン(アリーナ)に入るときに、内部の状態(なまらせた重み・時間の積算・直近のフレームの記録など)を捨てる(AssistSystem::ResetState から呼ぶ)。
		// 有効・強さ・対象などの設定と、調整値は変えない。状態を持つアシストは必ず実装すること。既定は何もしない。
		virtual void ResetState() {}
	};

} // namespace Assist
