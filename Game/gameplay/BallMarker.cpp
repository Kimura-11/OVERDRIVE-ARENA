#include "BallMarker.h"
#include "../system/renderer.h"
#include "../system/Logger.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <cmath>

// ボールの高さが分かる床の目印(見た目だけ)。説明は BallMarker.h の先頭。
namespace {
	Vector3 s_cameraPos(0.0f, 10.0f, -30.0f);
	bool s_hasCamera = false;

	// shader/ballMarkerPS.hlsl の BallMarkerBuffer(b10)と同じ並び。
	struct alignas(16) MarkerCB {
		float radii[4];		// x: 外の輪の半径, y: 内側の輪の半径, z: 円盤の半径, w: 四角形の半分の大きさ[m]
		float widths[4];	// x: 外の輪の太さの半分, y: 内側の輪の太さの半分, z: 柔らかい縁の幅, w: 最小の太さ[px]
		float opacity[4];	// x: 外の輪, y: 内側の輪, z: 円盤, w: 柔らかい縁
		float color[4];		// rgb: 色, w: 全体の濃さ
		float dash[4];		// x: 点線(0/1), y: 1周の数, zw: ボールからカメラへの水平の向き(正規化。x, z)
	};
	constexpr UINT kCbSlot = 10;

	struct QuadMesh : CMesh {
		void Build()
		{
			const float xs[4] = { -1.0f, 1.0f, 1.0f, -1.0f };
			const float zs[4] = { -1.0f, -1.0f, 1.0f, 1.0f };
			for (int i = 0; i < 4; ++i) {
				VERTEX_3D v{};
				v.Position = Vector3(xs[i], 0.0f, zs[i]);
				v.Normal = Vector3(0.0f, 1.0f, 0.0f);
				v.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
				v.TexCoord = Vector2(xs[i], zs[i]);
				m_vertices.push_back(v);
			}
			// 両面で描く(ラスタライザーのカリングなし)ので、並びの向きは問わない
			const uint32_t idx[6] = { 0, 2, 1, 0, 3, 2 };
			m_indices.assign(idx, idx + 6);
		}
	};
}

BallMarkerParams& BallMarkerParams::Get()
{
	static BallMarkerParams params;
	return params;
}

BallMarker& BallMarker::Get()
{
	static BallMarker marker;
	return marker;
}

BallMarker::DebugOverrides& BallMarker::Debug()
{
	static DebugOverrides d;
	return d;
}

BallMarker::Stats BallMarker::GetStats()
{
	return Get().m_stats;
}

const char* BallMarker::FaultName(int fault)
{
	switch (fault) {
	case 1: return "curve";
	case 2: return "height";
	case 3: return "disk";
	case 4: return "nodraw";
	default: return "none";
	}
}

void BallMarker::SetCameraPosition(const Vector3& pos)
{
	s_cameraPos = pos;
	s_hasCamera = true;
}

BallMarkerShape BallMarker::ComputeShape(float ballCenterY, float ballRadius, float groundY, const BallMarkerParams& p, int fault)
{
	BallMarkerShape s;
	const float base = (fault == 2) ? ballCenterY : (ballCenterY - ballRadius);
	s.height = std::max(0.0f, base - groundY);
	s.outerRadius = ballRadius * std::max(0.01f, p.outerRadiusScale);
	const float start = s.outerRadius * std::clamp(p.innerStartRatio, 0.0f, 2.0f);
	const float minR = std::clamp(p.innerMinRadius, 0.0f, start);
	if (p.heightRange > 1e-4f) {
		s.t = std::clamp(s.height / p.heightRange, 0.0f, 1.0f);
	} else {
		s.t = s.height > 0.0f ? 1.0f : 0.0f;
	}
	const float power = (fault == 1) ? 1.0f : std::max(0.1f, p.curvePower);
	s.innerRadius = minR + (start - minR) * std::pow(1.0f - s.t, power);
	const float diskRatio = std::max(0.0f, p.diskRadiusRatio);
	s.diskRadius = (fault == 3) ? s.innerRadius * diskRatio : s.outerRadius * diskRatio;
	return s;
}

bool BallMarker::EnsureGpu()
{
	if (m_gpuTried) {
		return m_gpuReady;
	}
	m_gpuTried = true;
	ID3D11Device* device = Renderer::GetDevice();

	Microsoft::WRL::ComPtr<ID3DBlob> code;
	Microsoft::WRL::ComPtr<ID3DBlob> errors;
	// 床の芝と同じく、ダイアログを出さない経路で読む(ShaderCache。失敗は覚えず、次に作り直すときにもう一度試す)。
	const bool compiled = ShaderCache::Compile(L"shader/ballMarkerPS.hlsl", "main", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS, code, &errors);
	if (!compiled || FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, m_ps.GetAddressOf()))) {
		LOG_WARN("BallMarker", "ball marker shader load failed (shader/ballMarkerPS.hlsl); using the old round shadow%s%s",
			errors ? ": " : "", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
		m_ps.Reset();
		m_stats.shaderFailed = true;
		m_gpuReady = false;
		return false;
	}

	// 頂点シェーダーと入力レイアウトは、ゴールポストと同じ unlitTexture(テクスチャ座標をそのまま渡す)
	m_shader = std::make_unique<CachedShader>();
	m_shader->Create("shader/unlitTextureVS.hlsl", "shader/unlitTexturePS.hlsl");

	D3D11_BUFFER_DESC cbDesc{};
	cbDesc.ByteWidth = sizeof(MarkerCB);
	cbDesc.Usage = D3D11_USAGE_DEFAULT;
	cbDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	bool ok = SUCCEEDED(device->CreateBuffer(&cbDesc, nullptr, m_cb.GetAddressOf()));

	D3D11_BLEND_DESC blendDesc{};
	blendDesc.RenderTarget[0].BlendEnable = TRUE;
	blendDesc.RenderTarget[0].SrcBlend = D3D11_BLEND_SRC_ALPHA;
	blendDesc.RenderTarget[0].DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
	blendDesc.RenderTarget[0].BlendOp = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
	blendDesc.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
	blendDesc.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_ADD;
	blendDesc.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
	ok = ok && SUCCEEDED(device->CreateBlendState(&blendDesc, m_blend.GetAddressOf()));

	// 深度テストはするが書かない(ガラスと同じ)
	D3D11_DEPTH_STENCIL_DESC depthDesc{};
	depthDesc.DepthEnable = TRUE;
	depthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	depthDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
	depthDesc.StencilEnable = FALSE;
	ok = ok && SUCCEEDED(device->CreateDepthStencilState(&depthDesc, m_depth.GetAddressOf()));

	D3D11_RASTERIZER_DESC rasterDesc{};
	rasterDesc.FillMode = D3D11_FILL_SOLID;
	rasterDesc.CullMode = D3D11_CULL_NONE;
	rasterDesc.DepthClipEnable = TRUE;
	rasterDesc.MultisampleEnable = TRUE;
	ok = ok && SUCCEEDED(device->CreateRasterizerState(&rasterDesc, m_raster.GetAddressOf()));

	QuadMesh quad;
	quad.Build();
	m_quad = std::make_unique<CMeshRenderer>();
	m_quad->Init(quad);

	if (!ok) {
		LOG_WARN("BallMarker", "could not create the ball marker GPU states; using the old round shadow");
		m_gpuReady = false;
		return false;
	}
	m_gpuReady = true;
	m_stats.gpuCreated++;
	LOG_INFO("BallMarker", "created the ball marker resources (#%d)", m_stats.gpuCreated);
	return true;
}

void BallMarker::Release()
{
	const bool had = m_gpuReady || m_shader || m_ps;
	m_quad.reset();
	m_shader.reset();
	m_ps.Reset();
	m_cb.Reset();
	m_blend.Reset();
	m_depth.Reset();
	m_raster.Reset();
	m_gpuTried = false;
	m_gpuReady = false;
	if (had) {
		m_stats.released++;
	}
}

bool BallMarker::Draw(const Vector3& ballPos, float ballRadius, float groundY)
{
	if (!EnsureGpu()) {
		return false;
	}
	const BallMarkerParams& p = BallMarkerParams::Get();
	const DebugOverrides& dbg = Debug();
	const BallMarkerShape s = ComputeShape(ballPos.y, ballRadius, groundY, p, dbg.fault);

	const float outerHalf = std::max(0.0f, p.outerWidth) * 0.5f;
	const float innerHalf = std::max(0.0f, p.innerWidth) * 0.5f;
	const float glow = std::max(0.0f, p.glowWidth);
	const float extent = std::max({ s.outerRadius + outerHalf, s.innerRadius + innerHalf, s.diskRadius }) + glow * 3.0f + 0.05f;

	MarkerCB cb{};
	cb.radii[0] = s.outerRadius;
	cb.radii[1] = s.innerRadius;
	cb.radii[2] = s.diskRadius;
	cb.radii[3] = extent;
	cb.widths[0] = outerHalf;
	cb.widths[1] = innerHalf;
	cb.widths[2] = glow;
	cb.widths[3] = std::max(0.0f, p.minPixelWidth);
	cb.opacity[0] = std::clamp(p.outerOpacity, 0.0f, 1.0f);
	cb.opacity[1] = std::clamp(p.innerOpacity, 0.0f, 1.0f);
	cb.opacity[2] = std::clamp(p.diskOpacity, 0.0f, 1.0f);
	cb.opacity[3] = std::clamp(p.glowOpacity, 0.0f, 1.0f);
	if (dbg.only >= 1 && dbg.only <= 3) {
		for (int i = 0; i < 4; ++i) {
			cb.opacity[i] = (i == dbg.only - 1) ? 1.0f : 0.0f;
		}
	}
	const float* col = dbg.colorOverride ? dbg.color : p.color;
	cb.color[0] = col[0];
	cb.color[1] = col[1];
	cb.color[2] = col[2];
	cb.color[3] = 1.0f;
	float toCamX = 0.0f;
	float toCamZ = -1.0f;
	if (s_hasCamera) {
		const float dx = s_cameraPos.x - ballPos.x;
		const float dz = s_cameraPos.z - ballPos.z;
		const float len = std::sqrt(dx * dx + dz * dz);
		if (len > 1e-4f) {
			toCamX = dx / len;
			toCamZ = dz / len;
		}
	}
	cb.dash[0] = p.dashed ? 1.0f : 0.0f;
	cb.dash[1] = static_cast<float>(std::max(2, p.dashCount));
	cb.dash[2] = toCamX;
	cb.dash[3] = toCamZ;

	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	// 描く前の状態を保存する(BoostPadView と同じ考え方。ワールド行列は呼ぶ側の次の描画が設定し直す)。
	D3D11_PRIMITIVE_TOPOLOGY savedTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	ctx->IAGetPrimitiveTopology(&savedTopology);
	Microsoft::WRL::ComPtr<ID3D11InputLayout> savedLayout;
	ctx->IAGetInputLayout(savedLayout.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11VertexShader> savedVS;
	ctx->VSGetShader(savedVS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11PixelShader> savedPS;
	ctx->PSGetShader(savedPS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11Buffer> savedCb;
	ctx->PSGetConstantBuffers(kCbSlot, 1, savedCb.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11BlendState> savedBlend;
	float savedFactor[4] = {};
	UINT savedMask = 0xffffffff;
	ctx->OMGetBlendState(savedBlend.GetAddressOf(), savedFactor, &savedMask);
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> savedDepth;
	UINT savedRef = 0;
	ctx->OMGetDepthStencilState(savedDepth.GetAddressOf(), &savedRef);
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> savedRaster;
	ctx->RSGetState(savedRaster.GetAddressOf());

	m_shader->SetGPU();
	ctx->PSSetShader(m_ps.Get(), nullptr, 0);
	ctx->UpdateSubresource(m_cb.Get(), 0, nullptr, &cb, 0, 0);
	ctx->PSSetConstantBuffers(kCbSlot, 1, m_cb.GetAddressOf());
	const float factor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
	ctx->OMSetBlendState(m_blend.Get(), factor, 0xffffffff);
	ctx->OMSetDepthStencilState(m_depth.Get(), 0);
	ctx->RSSetState(m_raster.Get());

	Matrix4x4 world = Matrix4x4::CreateScale(extent, 1.0f, extent) * Matrix4x4::CreateTranslation(ballPos.x, groundY + kLift, ballPos.z);
	Renderer::SetWorldMatrix(&world);
	if (dbg.fault != 4) {
		m_quad->Draw();
	}
	m_stats.draws++;

	Matrix4x4 identity = Matrix4x4::Identity;
	Renderer::SetWorldMatrix(&identity);
	ctx->IASetPrimitiveTopology(savedTopology);
	ctx->IASetInputLayout(savedLayout.Get());
	ctx->VSSetShader(savedVS.Get(), nullptr, 0);
	ctx->PSSetShader(savedPS.Get(), nullptr, 0);
	ctx->PSSetConstantBuffers(kCbSlot, 1, savedCb.GetAddressOf());
	ctx->OMSetBlendState(savedBlend.Get(), savedFactor, savedMask);
	ctx->OMSetDepthStencilState(savedDepth.Get(), savedRef);
	ctx->RSSetState(savedRaster.Get());
	return true;
}
