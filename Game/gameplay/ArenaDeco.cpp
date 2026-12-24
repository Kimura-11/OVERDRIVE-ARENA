#include "ArenaDeco.h"
#include "Arena.h"
#include "ArenaDecoParams.h"
#include "ArenaGeometry.h"
#include "../system/renderer.h"
#include "../system/Logger.h"
#include <algorithm>
#include <cmath>
#include <functional>

namespace {
	constexpr int kInstanceCap = 4096;			// 1フレームの板の上限(既定はおよそ800枚)
	constexpr float kSurfaceLift = 0.03f;		// 線を壁面から内側へ浮かせる距離[m]
	constexpr float kBandLightLift = 0.04f;		// 根元の光を壁面から浮かせる距離[m]
	constexpr float kRimPiece = 2.0f;			// 縁の線を分ける長さ[m](板ごとに太さを奥行きで決めるため)
	constexpr float kBarPiece = 4.0f;			// 光の棒のにじみを分ける長さ[m]
	constexpr float kBeamEndOutside = 4.9f;		// 梁の両端が壁の外へ出る長さ[m](柱を消す前の「柱の中心 4.5m+柱の半分の太さ 0.4m」と同じ)
	constexpr float kBarThickness = 0.18f;		// 光の棒の厚さ[m]

	// アルファだけが形の白い画像を作る(ミップは2x2の平均を重ねる。超音速の風の線と同じ作り方)。f(u, v) は 0..1。
	bool CreateAlphaTexture(int w, int h, const std::function<float(float, float)>& f, Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& out)
	{
		ID3D11Device* device = Renderer::GetDevice();
		if (!device) {
			return false;
		}
		std::vector<std::vector<float>> levels;
		std::vector<int> widths, heights;
		std::vector<float> base(static_cast<size_t>(w * h));
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(w);
				const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(h);
				base[static_cast<size_t>(y * w + x)] = std::clamp(f(u, v), 0.0f, 1.0f);
			}
		}
		levels.push_back(base);
		widths.push_back(w);
		heights.push_back(h);
		while (widths.back() > 1 || heights.back() > 1) {
			const int cw = widths.back();
			const int ch = heights.back();
			const int nw = std::max(1, cw / 2);
			const int nh = std::max(1, ch / 2);
			const std::vector<float>& src = levels.back();
			std::vector<float> dst(static_cast<size_t>(nw * nh));
			for (int y = 0; y < nh; ++y) {
				for (int x = 0; x < nw; ++x) {
					float sum = 0.0f;
					for (int dy = 0; dy < 2; ++dy) {
						for (int dx = 0; dx < 2; ++dx) {
							sum += src[static_cast<size_t>(std::min(ch - 1, y * 2 + dy) * cw + std::min(cw - 1, x * 2 + dx))];
						}
					}
					dst[static_cast<size_t>(y * nw + x)] = sum * 0.25f;
				}
			}
			levels.push_back(std::move(dst));
			widths.push_back(nw);
			heights.push_back(nh);
		}
		std::vector<std::vector<uint8_t>> bytes(levels.size());
		std::vector<D3D11_SUBRESOURCE_DATA> init(levels.size());
		for (size_t i = 0; i < levels.size(); ++i) {
			bytes[i].resize(levels[i].size() * 4);
			for (size_t k = 0; k < levels[i].size(); ++k) {
				bytes[i][k * 4 + 0] = 255;
				bytes[i][k * 4 + 1] = 255;
				bytes[i][k * 4 + 2] = 255;
				bytes[i][k * 4 + 3] = static_cast<uint8_t>(levels[i][k] * 255.0f + 0.5f);
			}
			init[i].pSysMem = bytes[i].data();
			init[i].SysMemPitch = static_cast<UINT>(widths[i] * 4);
		}
		D3D11_TEXTURE2D_DESC desc{};
		desc.Width = static_cast<UINT>(w);
		desc.Height = static_cast<UINT>(h);
		desc.MipLevels = static_cast<UINT>(levels.size());
		desc.ArraySize = 1;
		desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
		desc.SampleDesc.Count = 1;
		desc.Usage = D3D11_USAGE_IMMUTABLE;
		desc.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
		if (FAILED(device->CreateTexture2D(&desc, init.data(), tex.GetAddressOf()))) {
			return false;
		}
		return SUCCEEDED(device->CreateShaderResourceView(tex.Get(), nullptr, out.ReleaseAndGetAddressOf()));
	}

	float Smoothstep(float e0, float e1, float x)
	{
		const float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
		return t * t * (3.0f - 2.0f * t);
	}

	// 梁の箱を組み立てる(スタジアムと同じ形。法線は面ごとに一定、頂点色は白で色はマテリアルで掛ける)。
	struct BoxBuilder : CMesh {
		std::vector<uint32_t> groupIndices[2];	// ArenaDeco::Group の数(梁・光の棒)

		void Quad(int group, const Vector3& a, const Vector3& b, const Vector3& c, const Vector3& d, const Vector3& n)
		{
			const uint32_t base = static_cast<uint32_t>(m_vertices.size());
			for (const Vector3* p : { &a, &b, &c, &d }) {
				VERTEX_3D v{};
				v.Position = *p;
				v.Normal = n;
				v.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
				v.TexCoord = Vector2(0.0f, 0.0f);
				m_vertices.push_back(v);
			}
			// 左手系・時計回りが表面。(b-a)x(c-a) が n と逆なら巻き方向を逆にする。
			const bool flip = (b - a).Cross(c - a).Dot(n) < 0.0f;
			std::vector<uint32_t>& idx = groupIndices[group];
			if (!flip) {
				idx.insert(idx.end(), { base, base + 1, base + 2, base, base + 2, base + 3 });
			} else {
				idx.insert(idx.end(), { base, base + 2, base + 1, base, base + 3, base + 2 });
			}
		}

		// 6面の箱(梁は下から見えるので底面も描く)。
		void Box(int group, const Vector3& mn, const Vector3& mx)
		{
			if (mx.x <= mn.x || mx.y <= mn.y || mx.z <= mn.z) {
				return;
			}
			const float x0 = mn.x, y0 = mn.y, z0 = mn.z, x1 = mx.x, y1 = mx.y, z1 = mx.z;
			Quad(group, Vector3(x1, y0, z0), Vector3(x1, y1, z0), Vector3(x1, y1, z1), Vector3(x1, y0, z1), Vector3(1, 0, 0));
			Quad(group, Vector3(x0, y0, z0), Vector3(x0, y0, z1), Vector3(x0, y1, z1), Vector3(x0, y1, z0), Vector3(-1, 0, 0));
			Quad(group, Vector3(x0, y0, z1), Vector3(x1, y0, z1), Vector3(x1, y1, z1), Vector3(x0, y1, z1), Vector3(0, 0, 1));
			Quad(group, Vector3(x0, y0, z0), Vector3(x0, y1, z0), Vector3(x1, y1, z0), Vector3(x1, y0, z0), Vector3(0, 0, -1));
			Quad(group, Vector3(x0, y1, z0), Vector3(x0, y1, z1), Vector3(x1, y1, z1), Vector3(x1, y1, z0), Vector3(0, 1, 0));
			Quad(group, Vector3(x0, y0, z0), Vector3(x1, y0, z0), Vector3(x1, y0, z1), Vector3(x0, y0, z1), Vector3(0, -1, 0));
		}
	};
}

ArenaDeco& ArenaDeco::Get()
{
	static ArenaDeco deco;
	return deco;
}

ArenaDeco::Stats ArenaDeco::GetStats()
{
	return Get().m_stats;
}

bool ArenaDeco::EnsureGpu()
{
	if (m_gpuTried) {
		return m_gpuReady;
	}
	m_gpuTried = true;

	bool ok = true;
	// 線: 横(u)は中央が一様で、縁の1割だけなめらかに落ちる。縦(v)は一様(つないだ板の継ぎ目が見えない)。
	ok = CreateAlphaTexture(32, 4, [](float u, float) {
		const float d = std::fabs(u - 0.5f) * 2.0f;
		return 1.0f - Smoothstep(0.6f, 1.0f, d);
	}, m_texLine) && ok;
	// 光の棒のにじみ: 横はガウス、縦は一様。
	ok = CreateAlphaTexture(32, 4, [](float u, float) {
		const float d = (u - 0.5f) * 2.0f;
		return std::exp(-4.0f * d * d) - std::exp(-4.0f);
	}, m_texSoftLine) && ok;
	// 小さな光: 縁のなめらかな円。
	ok = CreateAlphaTexture(32, 32, [](float u, float v) {
		const float r = std::sqrt((u - 0.5f) * (u - 0.5f) + (v - 0.5f) * (v - 0.5f)) * 2.0f;
		return 1.0f - Smoothstep(0.55f, 1.0f, r);
	}, m_texDot) && ok;
	ok = m_renderer.Create(kInstanceCap) && ok;

	// 梁: スタジアム(ArenaBackdrop)と同じ vertexLighting シェーダー。
	m_shader = std::make_unique<CachedShader>();
	m_shader->Create("shader/vertexLightingVS.hlsl", "shader/vertexLightingPS.hlsl");
	m_material = std::make_unique<CMaterial>();
	MATERIAL mtrl{};
	mtrl.Ambient = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.TextureEnable = FALSE;
	ok = m_material->Create(mtrl) && ok;
	m_mesh = std::make_unique<CMeshRenderer>();

	if (!ok) {
		LOG_WARN("ArenaDeco", "could not create the textures, the particle renderer or the material (shader/particle*.hlsl missing?); arena decoration disabled");
		m_stats.failed = true;
		m_gpuReady = false;
		return false;
	}
	m_gpuReady = true;
	m_stats.gpuCreated++;
	LOG_INFO("ArenaDeco", "created the arena decoration resources (#%d)", m_stats.gpuCreated);
	return true;
}

void ArenaDeco::Release()
{
	const bool had = m_gpuReady || m_shader || m_mesh;
	m_renderer.Release();
	m_texLine.Reset();
	m_texSoftLine.Reset();
	m_texDot.Reset();
	m_mesh.reset();
	m_material.reset();
	m_shader.reset();
	m_hasMesh = false;
	m_builtKey.clear();
	m_gpuTried = false;
	m_gpuReady = false;
	if (had) {
		m_stats.released++;
	}
}

void ArenaDeco::RebuildIfNeeded(const Arena& arena)
{
	const ArenaDecoParams& p = ArenaDecoParams::Get();
	// 形に効く値だけ(色・明るさ・濃さ・太さは毎フレーム読むので含めない)。
	const std::vector<float> key = {
		arena.CornerBevel, arena.FloorRampRadius, arena.CeilingRampRadius, arena.GoalHalfWidth,
		p.rimEnabled ? 1.0f : 0.0f, p.rimWallTop ? 1.0f : 0.0f, p.rimCeilingEdge ? 1.0f : 0.0f, p.rimBevel ? 1.0f : 0.0f, p.rimFloorRampTop ? 1.0f : 0.0f,
		p.bandLightsEnabled ? 1.0f : 0.0f, p.bandLightSpacing, p.bandLightHeight,
		p.beamsEnabled ? 1.0f : 0.0f, p.beamSpacing, p.beamGap, p.beamHeight, p.beamWidth,
		p.beamLightsEnabled ? 1.0f : 0.0f, p.beamLightHalfLength,
	};
	if (key == m_builtKey) {
		return;
	}
	m_builtKey = key;
	Rebuild(arena);
}

void ArenaDeco::Rebuild(const Arena& arena)
{
	const ArenaDecoParams& p = ArenaDecoParams::Get();
	const float W = Arena::FieldWidth;
	const float D = Arena::FieldDepth;
	const float H = Arena::FieldHeight;
	const float hw = W * 0.5f;
	const float hd = D * 0.5f;
	const float bevel = arena.CornerBevel;
	const float Rf = arena.FloorRampRadius;
	const float Rc = arena.CeilingRampRadius;
	const float goalHalf = arena.GoalHalfWidth;

	m_rim.clear();
	m_bandLights.clear();
	m_barGlows.clear();

	// 線分を kRimPiece 以下の板に分けて足す。
	const auto addSegment = [](std::vector<LineItem>& out, const Vector3& a, const Vector3& b, float piece) {
		const Vector3 d = b - a;
		const float len = d.Length();
		if (len < 1e-3f) {
			return;
		}
		const Vector3 axis = d / len;
		const int n = std::max(1, static_cast<int>(std::ceil(len / piece)));
		const float pieceLen = len / static_cast<float>(n);
		for (int i = 0; i < n; ++i) {
			LineItem item;
			item.center = a + axis * (pieceLen * (static_cast<float>(i) + 0.5f));
			item.axis = axis;
			item.halfLength = pieceLen * 0.5f;
			out.push_back(item);
		}
	};
	// 壁面から inward だけ内側・高さ y の八角形を一周する。skipGoalHalf>0 なら辺2・6(ゴールの壁)の |x|<skipGoalHalf を除く。
	const auto addRing = [&](float inward, float y, float skipGoalHalf) {
		Vector3 c[8], n[8];
		ArenaOctagonAtOffset(W, D, bevel, inward, c, n);
		for (int i = 0; i < 8; ++i) {
			Vector3 a = c[i];
			Vector3 b = c[(i + 1) % 8];
			a.y = y;
			b.y = y;
			if (skipGoalHalf > 0.0f && (i == 2 || i == 6)) {
				// 辺2・6は z が一定で x だけが変わる。開口部の左右に分ける。
				const float sa = (a.x < b.x) ? 1.0f : -1.0f;
				const Vector3 holeA(-skipGoalHalf * sa, y, a.z);
				const Vector3 holeB(skipGoalHalf * sa, y, a.z);
				if (std::fabs(a.x) > skipGoalHalf) addSegment(m_rim, a, holeA, kRimPiece);
				if (std::fabs(b.x) > skipGoalHalf) addSegment(m_rim, holeB, b, kRimPiece);
			} else {
				addSegment(m_rim, a, b, kRimPiece);
			}
		}
	};

	// ② 縁の線
	if (p.rimEnabled) {
		if (p.rimWallTop) addRing(kSurfaceLift, H - Rc, 0.0f);
		if (p.rimCeilingEdge) addRing(Rc + kSurfaceLift, H - kSurfaceLift, 0.0f);
		if (p.rimFloorRampTop) addRing(kSurfaceLift, Rf, goalHalf + 0.25f);
		if (p.rimBevel) {
			Vector3 c[8], n[8];
			ArenaOctagonAtOffset(W, D, bevel, kSurfaceLift, c, n);
			for (int i = 0; i < 8; ++i) {
				addSegment(m_rim, Vector3(c[i].x, Rf, c[i].z), Vector3(c[i].x, H - Rc, c[i].z), kRimPiece);
			}
		}
	}

	// ③ 根元の小さな光(床→壁のカーブの上。高さに合わせて壁面からの距離を決める)。
	if (p.bandLightsEnabled) {
		const float h = std::max(p.bandLightHeight, 0.0f);
		const float inward = ArenaFloorRampOffsetAtHeight(std::min(h, Rf), Rf) + kBandLightLift;
		Vector3 c[8], n[8];
		ArenaOctagonAtOffset(W, D, bevel, inward, c, n);
		const float spacing = std::max(p.bandLightSpacing, 0.5f);
		for (int i = 0; i < 8; ++i) {
			const Vector3 a = c[i];
			const Vector3 b = c[(i + 1) % 8];
			const float len = (b - a).Length();
			const int count = std::max(1, static_cast<int>(std::lround(len / spacing)));
			for (int k = 0; k < count; ++k) {
				Vector3 q = a + (b - a) * ((static_cast<float>(k) + 0.5f) / static_cast<float>(count));
				if ((i == 2 || i == 6) && std::fabs(q.x) < goalHalf + 0.6f) {
					continue;	// ゴールの開口部
				}
				q.y = h;
				m_bandLights.push_back(q);
			}
		}
	}

	// ⑤ 梁(カメラが動ける範囲=天井の上 2.2m より上)。位置は柱を消す前(2026-11-26)と同じ: z = k*間隔(|z|<=壁-3m)、
	// 長さは x = ±(壁 + kBeamEndOutside)。
	BoxBuilder builder;
	int beamCount = 0;
	if (p.beamsEnabled) {
		const float spacing = std::max(p.beamSpacing, 1.0f);
		const int rows = static_cast<int>(std::floor((hd - 3.0f) / spacing));
		const float y0 = H + p.beamGap;
		const float y1 = y0 + std::max(p.beamHeight, 0.05f);
		const float bw = std::max(p.beamWidth, 0.05f) * 0.5f;
		const float xEnd = hw + kBeamEndOutside;
		for (int k = -rows; k <= rows; ++k) {
			const float z = static_cast<float>(k) * spacing;
			builder.Box(kBeam, Vector3(-xEnd, y0, z - bw), Vector3(xEnd, y1, z + bw));
			++beamCount;
			if (p.beamLightsEnabled) {
				const float L = std::clamp(p.beamLightHalfLength, 0.5f, xEnd);
				const float bz = std::min(0.2f, bw);
				builder.Box(kBar, Vector3(-L, y0 - kBarThickness, z - bz), Vector3(L, y0, z + bz));
				addSegment(m_barGlows, Vector3(-L, y0 - kBarThickness - 0.05f, z), Vector3(L, y0 - kBarThickness - 0.05f, z), kBarPiece);
			}
		}
	}

	// 全グループのインデックスを1本にまとめ、グループごとの範囲を覚える。
	std::vector<uint32_t> all;
	for (int g = 0; g < kGroupCount; ++g) {
		m_groupStart[g] = static_cast<unsigned int>(all.size());
		m_groupCount[g] = static_cast<unsigned int>(builder.groupIndices[g].size());
		all.insert(all.end(), builder.groupIndices[g].begin(), builder.groupIndices[g].end());
	}
	m_hasMesh = false;
	if (!all.empty() && m_mesh) {
		struct Upload : CMesh {
			void Set(const std::vector<VERTEX_3D>& v, const std::vector<uint32_t>& i) { m_vertices = v; m_indices = i; }
		} upload;
		upload.Set(builder.GetVertices(), all);
		m_mesh->Init(upload);
		m_hasMesh = true;
	}

	m_stats.rebuilds++;
	m_stats.rimSegments = static_cast<int>(m_rim.size());
	m_stats.bandLights = static_cast<int>(m_bandLights.size());
	m_stats.beams = beamCount;
}

void ArenaDeco::DrawOpaque(const Arena& arena)
{
	const ArenaDecoParams& p = ArenaDecoParams::Get();
	if (!p.enabled || !p.beamsEnabled) {
		return;
	}
	if (!EnsureGpu()) {
		return;
	}
	RebuildIfNeeded(arena);
	if (!m_hasMesh) {
		return;
	}

	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	// 描画前の状態を保存し、描画後に戻す(ArenaBackdrop と同じ考え方。マテリアルの定数バッファ b3 も戻す)。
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

	Matrix4x4 identity = Matrix4x4::Identity;
	Renderer::SetWorldMatrix(&identity);
	m_shader->SetGPU();
	m_mesh->BeforeDraw();

	const float ambient = std::max(p.ambient, 0.0f);
	const auto setMaterial = [&](const float color[3], bool emissive, float intensity) {
		MATERIAL m{};
		if (emissive) {
			m.Ambient = Color(0.0f, 0.0f, 0.0f, 1.0f);
			m.Diffuse = Color(0.0f, 0.0f, 0.0f, 1.0f);
			m.Emission = Color(color[0] * intensity, color[1] * intensity, color[2] * intensity, 0.0f);
		} else {
			m.Ambient = Color(color[0] * ambient, color[1] * ambient, color[2] * ambient, 1.0f);
			m.Diffuse = Color(color[0], color[1], color[2], 1.0f);
			m.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
		}
		m.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
		m.Shiness = 0.0f;
		m.TextureEnable = FALSE;
		m_material->SetMaterial(m);
	};
	for (int g = 0; g < kGroupCount; ++g) {
		if (m_groupCount[g] == 0) {
			continue;
		}
		switch (g) {
		case kBeam: setMaterial(p.beamColor, false, 1.0f); break;
		default: setMaterial(p.beamLightColor, true, p.beamLightIntensity); break;	// 光の棒
		}
		m_mesh->DrawSubset(m_groupCount[g], m_groupStart[g], 0);
	}
	m_stats.opaqueDraws++;

	ctx->IASetPrimitiveTopology(savedTopology);
	ctx->IASetInputLayout(savedLayout.Get());
	ctx->VSSetShader(savedVS.Get(), nullptr, 0);
	ctx->PSSetShader(savedPS.Get(), nullptr, 0);
	ctx->VSSetConstantBuffers(3, 1, savedVsMaterial.GetAddressOf());
	ctx->PSSetConstantBuffers(3, 1, savedPsMaterial.GetAddressOf());
}

void ArenaDeco::DrawLights(const Arena& arena, const Matrix4x4& view, const Matrix4x4& proj, float viewportHeight)
{
	const ArenaDecoParams& p = ArenaDecoParams::Get();
	const bool wantRim = p.rimEnabled;
	const bool wantBand = p.bandLightsEnabled;
	const bool wantBar = p.beamsEnabled && p.beamLightsEnabled && p.beamLightAlpha + p.beamLightGlow > 0.0f;
	if (!p.enabled || !(wantRim || wantBand || wantBar)) {
		return;
	}
	if (!EnsureGpu()) {
		return;
	}
	RebuildIfNeeded(arena);

	// カメラの位置・前の向き・1mが何pxか(奥行きで決める。超音速の風の線と同じ式)。
	const Matrix4x4 inv = view.Invert();
	const Vector3 camPos = inv.Translation();
	Vector3 forward(view._13, view._23, view._33);
	forward.Normalize();
	const float projScaleY = proj._22;
	const float vh = std::max(viewportHeight, 1.0f);
	// 奥行き depth の点で、1m が何pxか。カメラのすぐ近く・後ろでは近い値で頭打ちにする(板はカメラの後ろなら描かれないだけ)。
	const auto pxPerMeter = [&](const Vector3& c) {
		const float depth = std::max((c - camPos).Dot(forward), 0.3f);
		return projScaleY * vh * 0.5f / depth;
	};

	m_scratch.clear();
	const auto push = [&](const Vector3& center, float halfWidth, const Vector3& axis, float halfLength, const float rgb[3], float alpha) {
		Fx::ParticleInstance inst{};
		inst.center[0] = center.x;
		inst.center[1] = center.y;
		inst.center[2] = center.z;
		inst.halfWidth = halfWidth;
		inst.axis[0] = axis.x;
		inst.axis[1] = axis.y;
		inst.axis[2] = axis.z;
		inst.halfLength = halfLength;
		inst.color[0] = rgb[0];
		inst.color[1] = rgb[1];
		inst.color[2] = rgb[2];
		inst.color[3] = alpha;
		m_scratch.push_back(inst);
	};

	struct Range { size_t start = 0; size_t count = 0; };
	Range rimRange, bandRange, barRange;

	if (wantRim) {
		rimRange.start = m_scratch.size();
		for (const LineItem& l : m_rim) {
			const float half = std::max(p.rimWidth * 0.5f, 0.5f * p.rimMinPx / pxPerMeter(l.center));
			push(l.center, half, l.axis, l.halfLength, p.rimColor, p.rimAlpha);
		}
		rimRange.count = m_scratch.size() - rimRange.start;
	}
	if (wantBand) {
		bandRange.start = m_scratch.size();
		for (const Vector3& c : m_bandLights) {
			const float r = std::max(p.bandLightRadius, p.bandLightMinPx / pxPerMeter(c));
			push(c, r, Vector3::Zero, 0.0f, p.bandLightColor, p.bandLightAlpha);
		}
		bandRange.count = m_scratch.size() - bandRange.start;
	}
	if (wantBar) {
		barRange.start = m_scratch.size();
		for (const LineItem& l : m_barGlows) {
			const float half = std::max(0.35f, 1.5f / pxPerMeter(l.center));
			push(l.center, half, l.axis, l.halfLength, p.beamLightColor, p.beamLightAlpha);
		}
		barRange.count = m_scratch.size() - barRange.start;
	}
	if (m_scratch.empty()) {
		return;
	}

	m_renderer.Begin();
	const auto draw = [&](const Range& r, ID3D11ShaderResourceView* tex, bool additive, float glow) {
		if (r.count == 0) {
			return;
		}
		Fx::BatchParams bp;
		bp.rgbMix = 0.0f;		// 画像は形(アルファ)だけ。色は板の色
		bp.alphaScale = 1.0f;
		bp.glow = glow;
		m_renderer.DrawBatch(m_scratch.data() + r.start, static_cast<int>(r.count), tex, additive, bp);
	};
	draw(rimRange, m_texLine.Get(), false, p.rimGlow);			// 本家の画像の縁の線は半透明の白(加算ではない)
	draw(bandRange, m_texDot.Get(), true, p.bandLightGlow);
	draw(barRange, m_texSoftLine.Get(), true, p.beamLightGlow);
	m_renderer.End();

	m_stats.lightDraws++;
	m_stats.lastInstances = static_cast<int>(m_scratch.size());
}
