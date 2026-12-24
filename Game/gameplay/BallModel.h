#pragma once
//==============================================================================
// BallModel.h
//
//   ボールの見た目用3Dモデル(tools/export_ball_model.pyがsource_assets/soccer_ball/soccer_ball.objから
//   変換した assets/model/ball.obj)と、アルベドテクスチャ(assets/texture/ball_albedo.png。
//   tools/make_ball_texture.ps1で4096x4096から1024x1024へ縮小したもの)の読み込みと描画。
//   物理(Ball::Initの球形状)には一切関与しない、見た目だけの機能。
//
//   モデルは「中心が原点・外側の頂点までの距離が1.0」に正規化してあるので、描画時の拡大率は
//   そのまま物理の半径(Ball::m_radius)になる(縫い目のへこみがあるため、モデルは物理の球の内側に
//   収まり、外へはみ出さない)。向きは物理の回転(IPhysicsWorld::GetRotation)をそのまま渡す。
//
//   メッシュ/テクスチャ/シェーダーは1つだけ生成して共有する(Get()の関数内static)。初回のEnsureLoaded()で
//   ロードし、失敗した場合(ファイルが無い等)はfalseを返し続けるので、呼び出し側(Ball::Draw)は従来の
//   手続き生成の球の描画へフォールバックできる(CarModelと同じ作り)。
//
//   ミップマップ: 共通のCTexture(MipLevels=1固定)は触らず、system/MipTexture.hのLoadTextureWithMips()で
//   全ミップ列つきのテクスチャを作る(画面上のボールは小さく、縮小表示でチラつくため)。
//==============================================================================
#include <string>
#include <d3d11.h>
#include <wrl/client.h>
#include "../system/CMesh.h"
#include "../system/CMeshRenderer.h"
#include "../system/CMaterial.h"
#include "../system/ShaderCache.h"	// CachedShader(CShader と同じ使い方。コンパイル結果をプロセスの中で使い回す)
#include "BallGoalLine.h"			// BallGoalLine::Gate(ゴールラインの面で切った灰色の表示。2026-12-07)

class BallModel {
public:
	static BallModel& Get();

	// 初回呼び出しでOBJ/テクスチャ/シェーダーをロードする。ロードできていればtrue。
	bool EnsureLoaded();

	// radius: 見た目の外半径[m](モデルは外半径1に正規化済みなので、そのままスケールになる)。
	// position/rotation: 物理の中心の位置と回転。ワールド行列は Scale * Rotate * Translate。
	// tint: 全体にかける色(白で素のテクスチャ色)。shadingStrength: 0=陰影なし(テクスチャ色そのまま)、
	// 1=平行光による陰影つき(SphereDrawerDrawShadedと同じ意味・同じ式)。
	// split(2026-12-07): ボールの表面がゴールラインの面に触れているときだけ Ball::Draw が渡す(BallGoalLine::Evaluate の結果)。
	//   nullptr(既定)なら今の vertexLighting で描く(今の見た目と画素単位で同じ)。渡されたときは、ボール専用のシェーダー
	//   (shader/ballGoalLineVS/PS.hlsl)で、面を越えた部分を灰色に、境目に線を描く。シェーダーが読めなければログに警告を出して今の描き方で描く。
	void Draw(float radius, const Vector3& position, const Quaternion& rotation, Color tint, float shadingStrength,
		const BallGoalLine::Gate* split = nullptr);
	// 影のパス(system/ShadowMap::RenderPass の中)から: 深度だけを描く(行列は Draw と同じ式。シェーダー・テクスチャ・マテリアルは結ばない)。
	void DrawDepth(float radius, const Vector3& position, const Quaternion& rotation);

	// ロード結果の情報(ログ・検証用)。ロードできていなければ0。
	int GetTextureWidth() const { return m_texWidth; }
	int GetTextureHeight() const { return m_texHeight; }
	int GetMipLevels() const { return m_mipLevels; }
	unsigned int GetVertexCount() const { return m_vertexCount; }

private:
	BallModel() = default;
	BallModel(const BallModel&) = delete;
	BallModel& operator=(const BallModel&) = delete;

	class ModelMesh : public CMesh {
	public:
		// OBJ(v/vt/vn/f)を読み込む。多角形は扇状に三角形化し、面の角ごとに頂点を展開する(UVが島ごとに違うため)。
		bool LoadObj(const std::string& path);
	};

	// ゴールラインの面で切った灰色の表示のシェーダー(最初に必要になったときに作る。失敗したら覚えて、今の描き方のまま)。
	bool EnsureSplitGpu();
	bool m_splitTried = false;
	bool m_splitReady = false;
	Microsoft::WRL::ComPtr<ID3D11VertexShader> m_splitVS;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_splitPS;
	Microsoft::WRL::ComPtr<ID3D11Buffer> m_splitCB;

	bool m_attempted = false;
	bool m_ready = false;
	int m_texWidth = 0;
	int m_texHeight = 0;
	int m_mipLevels = 0;
	unsigned int m_vertexCount = 0;

	ModelMesh m_mesh;
	CMeshRenderer m_renderer;
	CachedShader m_shader;
	CMaterial m_material;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_srv;
};
