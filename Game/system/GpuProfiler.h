#pragma once
//==============================================================================
// GpuProfiler.h  -- GPU の計測(Debug の道具。2026-11-25 にブルームの実測用に作り、2026-11-26 に正式な道具として残した)
//
//   D3D11 のタイムスタンプで、1フレームの区間ごとの GPU 時間を測る。結果は6フレーム分の輪で後から読む(処理を止めない)。
//   既定はオフ(RPC GPU_PROFILE on=1 でオン。RPC サーバーのある --rpc / --headless の起動で、Debug・Release とも使える)。オフの間は何もしない。オフスクリーンで描いているときだけ測れる(直描きは区間の入口が無い)。
//   区間: scene=シーンの描画(BeginFrame のクリアから EndScene の前まで。3Dの全部と発光の2回目の描画を含む)、glow=発光の2回目の描画の合計、
//         bloom=ブルームのパス。HUD と Present は含まない。
//   (以前の post=後処理の合計・fxaa=FXAAのパスは、バックバッファの待ち(垂直同期)を含んで誤解を招くので、2026-11-26 に外した。)
//==============================================================================
#include <d3d11.h>
#include <string>

namespace GpuProfiler {

	// Shadow(2026-12-01): 影のパス(system/ShadowMap::RenderPass。Scene の区間の内側)。報告では bloom の後ろに shadow_* が並ぶ。
	// BallOcclusion(2026-12-02): ボールの輪郭の判定の円盤(system/BallOcclusion::Issue。Scene の区間の内側)。報告では shadow の後ろに ballocc_* が並ぶ。
	enum Section { Scene = 0, Glow, Bloom, Shadow, BallOcclusion, Count };

	void SetEnabled(bool enabled);
	bool IsEnabled();
	void Reset();

	// SceneTarget::BeginFrame(オフスクリーンのとき)と EndScene の終わり。
	void FrameBegin(ID3D11Device* device, ID3D11DeviceContext* context);
	void FrameEnd();
	// 区間の始めと終わり(同じ区間が1フレームに何回あってもよい。合計する)。FrameBegin〜FrameEnd の間だけ記録する。
	void Begin(Section s);
	void End(Section s);

	// "frames=N glow_frames=M scene_avg=.. scene_p95=.. scene_max=.. ..."(ms)。
	std::string Report();

} // namespace GpuProfiler
