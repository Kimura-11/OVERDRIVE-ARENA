#include "BoostPadView.h"
#include "BoostPads.h"
#include "../system/renderer.h"
#include "../system/Logger.h"
#include <cmath>
#include <vector>

namespace {
	constexpr float kPi = 3.14159265358979f;

	// 見た目の寸法[m](推測の値。判定の範囲(小は半径1.44m・大は2.08m)より小さい)。
	constexpr float kSmallBaseRadius = 0.55f;
	constexpr float kSmallBaseHeight = 0.03f;
	constexpr float kSmallTopRadius = 0.40f;
	constexpr float kBigBaseRadius = 1.00f;
	constexpr float kBigBaseHeight = 0.04f;
	constexpr float kBigTopRadius = 0.75f;
	constexpr float kTopThickness = 0.008f;		// 光る円盤の厚さ(台座の上に乗る)
	constexpr float kOrbRadius = 0.40f;
	constexpr float kOrbHeight = 0.90f;			// 球の中心の高さ

	// 色(推測)。光る部分は自己発光(Emission)。
	constexpr float kBaseColor[3] = { 0.20f, 0.20f, 0.23f };
	constexpr float kGlowColor[3] = { 1.00f, 0.72f, 0.25f };
	constexpr float kGlowIntensity = 1.2f;
	constexpr float kOffColor[3] = { 0.14f, 0.12f, 0.10f };	// 再出現待ちの円盤(光らない)
	constexpr float kAmbient = 1.6f;	// 台座の環境光の底上げ(スタジアム・梁と同じ考え方)

	struct MeshBuilder : CMesh {
		void Vertex(const Vector3& p, const Vector3& n)
		{
			VERTEX_3D v{};
			v.Position = p;
			v.Normal = n;
			v.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
			v.TexCoord = Vector2(0.0f, 0.0f);
			m_vertices.push_back(v);
		}
		// 三角形を足す。左手系・時計回りが表面: (b-a)x(c-a) が法線 n と同じ向きになるように並べる。
		void Tri(uint32_t a, uint32_t b, uint32_t c, const Vector3& n)
		{
			const Vector3 e = (m_vertices[b].Position - m_vertices[a].Position).Cross(m_vertices[c].Position - m_vertices[a].Position);
			if (e.Dot(n) >= 0.0f) {
				m_indices.insert(m_indices.end(), { a, b, c });
			} else {
				m_indices.insert(m_indices.end(), { a, c, b });
			}
		}
	};

	void BuildCylinder(MeshBuilder& m, int segs)
	{
		// 側面
		for (int i = 0; i < segs; ++i) {
			const float a0 = 2.0f * kPi * i / segs;
			const float a1 = 2.0f * kPi * (i + 1) / segs;
			const Vector3 n0(std::cos(a0), 0.0f, std::sin(a0));
			const Vector3 n1(std::cos(a1), 0.0f, std::sin(a1));
			const uint32_t base = static_cast<uint32_t>(m.GetVertices().size());
			m.Vertex(Vector3(n0.x, 0.0f, n0.z), n0);
			m.Vertex(Vector3(n1.x, 0.0f, n1.z), n1);
			m.Vertex(Vector3(n1.x, 1.0f, n1.z), n1);
			m.Vertex(Vector3(n0.x, 1.0f, n0.z), n0);
			const Vector3 nMid = n0 + n1;
			m.Tri(base, base + 1, base + 2, nMid);
			m.Tri(base, base + 2, base + 3, nMid);
		}
		// 上面・底面
		for (int face = 0; face < 2; ++face) {
			const float y = face == 0 ? 1.0f : 0.0f;
			const Vector3 n(0.0f, face == 0 ? 1.0f : -1.0f, 0.0f);
			const uint32_t centre = static_cast<uint32_t>(m.GetVertices().size());
			m.Vertex(Vector3(0.0f, y, 0.0f), n);
			for (int i = 0; i <= segs; ++i) {
				const float a = 2.0f * kPi * i / segs;
				m.Vertex(Vector3(std::cos(a), y, std::sin(a)), n);
			}
			for (int i = 0; i < segs; ++i) {
				m.Tri(centre, centre + 1 + i, centre + 2 + i, n);
			}
		}
	}

	void BuildSphere(MeshBuilder& m, int rings, int segs)
	{
		const uint32_t base = static_cast<uint32_t>(m.GetVertices().size());
		for (int r = 0; r <= rings; ++r) {
			const float phi = kPi * r / rings;
			for (int s = 0; s <= segs; ++s) {
				const float th = 2.0f * kPi * s / segs;
				const Vector3 n(std::sin(phi) * std::cos(th), std::cos(phi), std::sin(phi) * std::sin(th));
				m.Vertex(n, n);
			}
		}
		const uint32_t row = static_cast<uint32_t>(segs + 1);
		for (int r = 0; r < rings; ++r) {
			for (int s = 0; s < segs; ++s) {
				const uint32_t a = base + r * row + s;
				const uint32_t b = a + row;
				const Vector3 n = m.GetVertices()[a].Normal + m.GetVertices()[b + 1].Normal;
				m.Tri(a, b, b + 1, n);
				m.Tri(a, b + 1, a + 1, n);
			}
		}
	}

	struct Upload : CMesh {
		void Set(const std::vector<VERTEX_3D>& v, const std::vector<uint32_t>& i) { m_vertices = v; m_indices = i; }
	};
}

BoostPadView& BoostPadView::Get()
{
	static BoostPadView view;
	return view;
}

BoostPadView::Stats BoostPadView::GetStats()
{
	return Get().m_stats;
}

bool BoostPadView::EnsureGpu()
{
	if (m_gpuTried) {
		return m_gpuReady;
	}
	m_gpuTried = true;
	m_shader = std::make_unique<CachedShader>();
	m_shader->Create("shader/vertexLightingVS.hlsl", "shader/vertexLightingPS.hlsl");
	m_material = std::make_unique<CMaterial>();
	MATERIAL mtrl{};
	mtrl.Ambient = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.TextureEnable = FALSE;
	const bool ok = m_material->Create(mtrl);

	MeshBuilder cyl;
	BuildCylinder(cyl, 32);
	Upload cu;
	cu.Set(cyl.GetVertices(), cyl.GetIndices());
	m_cylinder = std::make_unique<CMeshRenderer>();
	m_cylinder->Init(cu);
	MeshBuilder sph;
	BuildSphere(sph, 12, 20);
	Upload su;
	su.Set(sph.GetVertices(), sph.GetIndices());
	m_sphere = std::make_unique<CMeshRenderer>();
	m_sphere->Init(su);

	if (!ok) {
		LOG_WARN("BoostPadView", "could not create the material; boost pads are not drawn");
		m_stats.failed = true;
		m_gpuReady = false;
		return false;
	}
	m_gpuReady = true;
	m_stats.gpuCreated++;
	LOG_INFO("BoostPadView", "created the boost pad meshes (#%d)", m_stats.gpuCreated);
	return true;
}

void BoostPadView::Release()
{
	const bool had = m_gpuReady || m_shader || m_cylinder;
	m_cylinder.reset();
	m_sphere.reset();
	m_material.reset();
	m_shader.reset();
	m_gpuTried = false;
	m_gpuReady = false;
	if (had) {
		m_stats.released++;
	}
}

void BoostPadView::Draw(const BoostPads::Field* field)
{
	if (!BoostPadParams::Get().enabled) {
		return;
	}
	if (!EnsureGpu()) {
		return;
	}
	static const BoostPads::Field s_allActive;	// メニューの背景用(全パッドが取れる状態)
	const BoostPads::Field& f = field ? *field : s_allActive;

	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	// 描画前の状態を保存し、描画後に戻す(アリーナの装飾・スタジアムと同じ考え方。マテリアルの定数バッファ b3 とワールド行列は呼ぶ側の次の描画が設定し直す)。
	D3D11_PRIMITIVE_TOPOLOGY savedTopology = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	ctx->IAGetPrimitiveTopology(&savedTopology);
	Microsoft::WRL::ComPtr<ID3D11InputLayout> savedLayout;
	ctx->IAGetInputLayout(savedLayout.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11VertexShader> savedVS;
	ctx->VSGetShader(savedVS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11PixelShader> savedPS;
	ctx->PSGetShader(savedPS.GetAddressOf(), nullptr, nullptr);
	Microsoft::WRL::ComPtr<ID3D11Buffer> savedVsMaterial;
	ctx->VSGetConstantBuffers(3, 1, savedVsMaterial.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11Buffer> savedPsMaterial;
	ctx->PSGetConstantBuffers(3, 1, savedPsMaterial.GetAddressOf());

	m_shader->SetGPU();
	const auto setMaterial = [&](const float color[3], bool emissive) {
		MATERIAL m{};
		if (emissive) {
			m.Ambient = Color(0.0f, 0.0f, 0.0f, 1.0f);
			m.Diffuse = Color(0.0f, 0.0f, 0.0f, 1.0f);
			m.Emission = Color(color[0] * kGlowIntensity, color[1] * kGlowIntensity, color[2] * kGlowIntensity, 0.0f);
		} else {
			m.Ambient = Color(color[0] * kAmbient, color[1] * kAmbient, color[2] * kAmbient, 1.0f);
			m.Diffuse = Color(color[0], color[1], color[2], 1.0f);
			m.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
		}
		m.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
		m.Shiness = 0.0f;
		m.TextureEnable = FALSE;
		m_material->SetMaterial(m);
		m_material->SetGPU();
	};
	const auto drawMesh = [&](CMeshRenderer& mesh, const Vector3& scale, const Vector3& pos) {
		Matrix4x4 world = Matrix4x4::CreateScale(scale) * Matrix4x4::CreateTranslation(pos);
		Renderer::SetWorldMatrix(&world);

		mesh.Draw();
	};

	int calls = 0;
	for (int i = 0; i < BoostPads::kPadCount; ++i) {
		const BoostPads::Pad& pad = f.GetPad(i);
		const Vector3 floorPos(pad.position.x, 0.0f, pad.position.z);
		const float baseR = pad.big ? kBigBaseRadius : kSmallBaseRadius;
		const float baseH = pad.big ? kBigBaseHeight : kSmallBaseHeight;
		const float topR = pad.big ? kBigTopRadius : kSmallTopRadius;
		// 台座(底面は床より1cm下から。床の面と同じ高さの面を作らない)
		setMaterial(kBaseColor, false);
		drawMesh(*m_cylinder, Vector3(baseR, baseH + 0.01f, baseR), floorPos + Vector3(0.0f, -0.01f, 0.0f));
		// 光る円盤(取れる間だけ光る)
		setMaterial(pad.active ? kGlowColor : kOffColor, pad.active);
		drawMesh(*m_cylinder, Vector3(topR, kTopThickness, topR), floorPos + Vector3(0.0f, baseH, 0.0f));
		calls += 2;
		// 大パッドの浮かぶ球(再出現待ちは描かない)
		if (pad.big && pad.active) {
			setMaterial(kGlowColor, true);
			drawMesh(*m_sphere, Vector3(kOrbRadius, kOrbRadius, kOrbRadius), floorPos + Vector3(0.0f, kOrbHeight, 0.0f));
			++calls;
		}
	}
	m_stats.draws++;
	m_stats.lastDrawCalls = calls;

	Matrix4x4 identity = Matrix4x4::Identity;
	Renderer::SetWorldMatrix(&identity);
	ctx->IASetPrimitiveTopology(savedTopology);
	ctx->IASetInputLayout(savedLayout.Get());
	ctx->VSSetShader(savedVS.Get(), nullptr, 0);
	ctx->PSSetShader(savedPS.Get(), nullptr, 0);
	ctx->VSSetConstantBuffers(3, 1, savedVsMaterial.GetAddressOf());
	ctx->PSSetConstantBuffers(3, 1, savedPsMaterial.GetAddressOf());
}
