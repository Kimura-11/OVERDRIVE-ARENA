#include "Arena.h"
#include "../system/imgui/imgui.h"
#include "../system/TuningStore.h"
#include <algorithm>	// IsTouchingGoalPost()のstd::clamp用
#include <cstring>		// std::memcmp(床の線と帯の頂点のビット単位の突き合わせ)
#include <d3dcompiler.h>	// LoadFloorShader()
#include "../system/Logger.h"
#include "ArenaDecoParams.h"
#include "GoalFrameBand.h"
#include "../system/ShadowMap.h"

// 床の芝のピクセルシェーダーを読む。失敗しても(ファイルが無い・HLSLのエラー)ダイアログは出さず、
// ログに残してfalseを返す(呼び出し側は今までの緑の床で描く)。CompileShaderFromFile(dx11helper)は
// HLSLのエラーでメッセージボックスを出すので、ここでは使わない。
// コンパイルは ShaderCache を通す(引数は D3DCompileFromFile を直接呼んでいたときと同じ。失敗は覚えず、入場のたびに試して警告を出す)。
bool Arena::LoadFloorShader()
{
	m_floorPS.Reset();
	Microsoft::WRL::ComPtr<ID3DBlob> code;
	Microsoft::WRL::ComPtr<ID3DBlob> errors;
	const bool compiled = ShaderCache::Compile(L"shader/floorGrassPS.hlsl", "main", "ps_5_0", D3DCOMPILE_ENABLE_STRICTNESS,
		code, &errors);
	HRESULT hr = compiled ? S_OK : E_FAIL;
	if (FAILED(hr)) {
		LOG_WARN("Arena", "floor shader load failed (shader/floorGrassPS.hlsl); using the plain green floor%s%s",
			errors ? ": " : "", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
		return false;
	}
	hr = Renderer::GetDevice()->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, m_floorPS.GetAddressOf());
	if (FAILED(hr)) {
		LOG_WARN("Arena", "floor shader create failed; using the plain green floor");
		m_floorPS.Reset();
		return false;
	}
	return true;
}

void Arena::Init(IPhysicsWorld* physicsWorld)
{
	m_physicsWorld = physicsWorld;

	// メッシュ生成・物理コライダー生成・描画メッシュアップロードはRegenerate()に
	// まとめてある(DrawTuningUI()から値変更のたびに呼ぶ再生成と処理を共有するため)。
	Regenerate();

	// NOTE(変更): 天井/壁-天井カーブが真っ暗になる問題への対応で、頂点ライティングの
	// vertexLighting系から、半球アンビエント+天井のポイントライトを画素ごとに計算する
	// arenaLighting系シェーダーへ切り替えた(詳細はshader/arenaLightingPS.hlsl冒頭参照)。
	m_shader.Create(
		"shader/arenaLightingVS.hlsl",
		"shader/arenaLightingPS.hlsl");

	D3D11_BUFFER_DESC lightBufferDesc{};
	lightBufferDesc.ByteWidth = sizeof(ArenaLightParams);
	lightBufferDesc.Usage = D3D11_USAGE_DEFAULT;
	lightBufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	Renderer::GetDevice()->CreateBuffer(&lightBufferDesc, nullptr, m_lightParamsBuffer.GetAddressOf());

	// 床の芝(shader/floorGrassPS.hlsl)。読めなければm_floorPSが空のままで、緑の床で描く。
	D3D11_BUFFER_DESC floorBufferDesc{};
	floorBufferDesc.ByteWidth = sizeof(FloorGrassParams);
	floorBufferDesc.Usage = D3D11_USAGE_DEFAULT;
	floorBufferDesc.BindFlags = D3D11_BIND_CONSTANT_BUFFER;
	if (SUCCEEDED(Renderer::GetDevice()->CreateBuffer(&floorBufferDesc, nullptr, m_floorParamsBuffer.GetAddressOf()))) {
		LoadFloorShader();
	}

	// ガラス(壁・天井)描画用: 深度テストはするが書き込まない(奥の物体を隠さない)/両面描画。
	D3D11_DEPTH_STENCIL_DESC glassDepthDesc{};
	glassDepthDesc.DepthEnable = TRUE;
	glassDepthDesc.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
	glassDepthDesc.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
	glassDepthDesc.StencilEnable = FALSE;
	Renderer::GetDevice()->CreateDepthStencilState(&glassDepthDesc, m_glassDepthState.GetAddressOf());

	D3D11_RASTERIZER_DESC glassRasterDesc{};
	glassRasterDesc.FillMode = D3D11_FILL_SOLID;
	glassRasterDesc.CullMode = D3D11_CULL_NONE;
	glassRasterDesc.DepthClipEnable = TRUE;
	Renderer::GetDevice()->CreateRasterizerState(&glassRasterDesc, m_glassRasterizerState.GetAddressOf());
	glassRasterDesc.CullMode = D3D11_CULL_BACK;
	Renderer::GetDevice()->CreateRasterizerState(&glassRasterDesc, m_glassRasterizerBack.GetAddressOf());
	glassRasterDesc.CullMode = D3D11_CULL_FRONT;
	Renderer::GetDevice()->CreateRasterizerState(&glassRasterDesc, m_glassRasterizerFront.GetAddressOf());

	MATERIAL mtrl{};
	// 色は頂点ごと(VERTEX_3D::Diffuse、ArenaGeometry生成時に面ごとへ焼き込み済み)で
	// 決まるため、マテリアル側のDiffuseは乗算の単位元となる白のままにしておく。
	mtrl.Ambient = Color(0.35f, 0.35f, 0.35f, 1.0f);
	mtrl.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Shiness = 0.0f;
	mtrl.TextureEnable = FALSE;
	m_material.Create(mtrl);

	// NOTE(追加): ゴールポスト(発光チューブ)用。unlitTextureVS/PSは法線・シーンの光源を
	// 一切参照せず`頂点色 * Material.Diffuse`をそのまま出力する(Arena.hのm_goalPostShader
	// コメント参照)。頂点色は自陣/敵陣で既に塗り分けてある(ArenaGeometry.cpp側)ため、
	// Material.Diffuseは「全体の明るさ」を掛けるGoalPostGlowIntensity用に使う(DrawGoalPosts参照)。
	m_goalPostShader.Create(
		"shader/unlitTextureVS.hlsl",
		"shader/unlitTexturePS.hlsl");
	MATERIAL postMtrl{};
	postMtrl.Ambient = Color(0.0f, 0.0f, 0.0f, 0.0f);
	postMtrl.Diffuse = Color(GoalPostGlowIntensity, GoalPostGlowIntensity, GoalPostGlowIntensity, 1.0f);
	postMtrl.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
	postMtrl.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
	postMtrl.Shiness = 0.0f;
	postMtrl.TextureEnable = FALSE;
	m_goalPostMaterial.Create(postMtrl);
}

void Arena::Dispose()
{
	if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
		m_physicsWorld->DestroyRigidBody(m_body);
		m_body = INVALID_RIGID_BODY;
	}
	m_physicsWorld = nullptr;
	m_lightParamsBuffer.Reset();
	m_floorPS.Reset();
	m_floorParamsBuffer.Reset();
	m_glassDepthState.Reset();
	m_glassRasterizerState.Reset();
	m_glassRasterizerBack.Reset();
	m_glassRasterizerFront.Reset();
	m_hasGoalPostMesh = false;
	m_hasGoalFrameMesh = false;
}

void Arena::UploadLightParams(int glassPass)
{
	// ライティング定数バッファ(b7)を最新のスライダー値で更新して結び付ける。
	if (m_lightParamsBuffer) {
		ArenaLightParams params{};
		for (int i = 0; i < 3; ++i) {
			params.skyColor[i] = LightSkyColor[i];
			params.groundColor[i] = LightGroundColor[i];
			params.pointColor[i] = LightPointColor[i];
		}
		params.pointColor[3] = LightPointIntensity;
		params.lightParams[0] = LightPointRadius;
		params.lightParams[1] = LightCeilingDrop;
		params.lightParams[2] = LightDirectionalScale;
		params.lightParams[3] = LightWrap;
		params.fieldSize[0] = FieldWidth;
		params.fieldSize[1] = FieldHeight;
		params.fieldSize[2] = FieldDepth;
		params.fieldSize[3] = FieldDepth * 0.5f + GoalDepth * 0.5f;	// ゴールネットの中ほど
		params.glassParams[0] = static_cast<float>(glassPass);
		params.glassParams[1] = GlassGridSpacing;
		params.glassParams[2] = GlassLineWidthPixels;
		params.glassParams[3] = GlassBaseAlpha;
		for (int i = 0; i < 3; ++i) {
			params.glassColor[i] = GlassColor[i];
		}
		params.glassColor[3] = GlassLineAlpha;
		params.glassParams2[0] = GlassFloorNormalY;

		// 壁・天井の装飾(①六角形の網目・③根元の帯)。装飾がオフ(decoMode.x=0)なら、シェーダーは今までのガラスの式をそのまま通る。
		const ArenaDecoParams& deco = ArenaDecoParams::Get();
		params.decoMode[0] = deco.enabled ? 1.0f : 0.0f;
		params.decoMode[1] = static_cast<float>(std::clamp(deco.glassPattern, 0, 2));
		params.decoMode[2] = deco.bandEnabled ? 1.0f : 0.0f;
		params.hexParams[0] = deco.hexSize;
		params.hexParams[1] = deco.hexLineWidthPx;
		params.hexParams[2] = deco.hexAlpha;
		for (int i = 0; i < 3; ++i) {
			params.hexColor[i] = deco.hexColor[i];
			params.bandColor[i] = deco.bandColor[i];
		}
		params.hexColor[3] = deco.hexFarAlpha;
		params.hexFade[0] = deco.hexFadeNear;
		params.hexFade[1] = deco.hexFadeFar;
		params.hexFade[2] = deco.hexFadeCellPxMin;
		params.hexFade[3] = deco.hexFadeCellPxFull;
		params.bandColor[3] = deco.bandAlpha;
		params.bandParams[0] = deco.bandTop;
		params.bandParams[1] = FloorRampRadius;
		params.bandParams[2] = CeilingRampRadius;
		params.bandParams[3] = GoalHalfWidth;
		ID3D11DeviceContext* context = Renderer::GetDeviceContext();
		context->UpdateSubresource(m_lightParamsBuffer.Get(), 0, nullptr, &params, 0, 0);
		context->PSSetConstantBuffers(7, 1, m_lightParamsBuffer.GetAddressOf());
	}
}

void Arena::Draw()
{
	Matrix4x4 identity = Matrix4x4::Identity;

	UploadLightParams(0);
	m_shader.SetGPU();

	// 影(system/ShadowMap。2026-12-01): 今フレームの影のパスが済んでいるときだけ、影ありの版のピクセルシェーダーで描く
	// (shader/floorGrassShadowPS.hlsl・arenaLightingShadowPS.hlsl)。影がオフのときはこの if に入らず、今までと同じ。
	ShadowMap& shadow = ShadowMap::Get();
	bool shadowReceive = shadow.ReceiveActive();
	if (shadowReceive && !(GrassEnabled && m_floorPS && m_floorParamsBuffer)) {
		ID3D11PixelShader* plainShadowPS = shadow.PlainFloorShadowPS();
		if (plainShadowPS) {
			Renderer::GetDeviceContext()->PSSetShader(plainShadowPS, nullptr, 0);
		} else {
			shadowReceive = false;
		}
	}

	// 床の芝: 頂点シェーダーはそのままで、ピクセルシェーダーだけ差し替える。読めなかったとき・
	// GrassEnabledがオフのときは差し替えず、今までの緑の床(m_shaderのPS)で描く。
	if (GrassEnabled && m_floorPS && m_floorParamsBuffer) {
		FloorGrassParams params{};
		for (int i = 0; i < 3; ++i) {
			params.colorLight[i] = GrassColorLight[i];
			params.colorDark[i] = GrassColorDark[i];
			params.lineColor[i] = LineColor[i];
		}
		params.colorLight[3] = LineThickness;
		params.colorDark[3] = CenterCircleRadius;
		params.lineColor[3] = LinesEnabled ? 1.0f : 0.0f;
		params.grassParams[0] = StripeWidth;
		params.grassParams[1] = NoiseStrength;
		params.grassParams[2] = 1.0f / std::max(NoiseScale, 0.01f);
		ID3D11DeviceContext* context = Renderer::GetDeviceContext();
		context->UpdateSubresource(m_floorParamsBuffer.Get(), 0, nullptr, &params, 0, 0);
		context->PSSetConstantBuffers(8, 1, m_floorParamsBuffer.GetAddressOf());
		context->PSSetShader(m_floorPS.Get(), nullptr, 0);
		if (shadowReceive) {
			ID3D11PixelShader* grassShadowPS = shadow.FloorGrassShadowPS();
			if (grassShadowPS) {
				context->PSSetShader(grassShadowPS, nullptr, 0);
			} else {
				shadowReceive = false;
			}
		}
	}
	if (shadowReceive) {
		shadowReceive = shadow.BindReceiver();
		if (!shadowReceive) {
			m_shader.SetGPU();	// fault=nobind など: 影なしの床で描く(芝のピクセルシェーダーを入れ直す)
			if (GrassEnabled && m_floorPS && m_floorParamsBuffer) {
				Renderer::GetDeviceContext()->PSSetShader(m_floorPS.Get(), nullptr, 0);
			}
		}
	}

	Renderer::SetWorldMatrix(&identity);
	m_material.SetGPU();

	m_meshRenderer.Draw();
	if (shadowReceive) {
		shadow.UnbindReceiver();
	}
}

namespace {
	// pointから線分[a,b]までの最短距離。
	float DistancePointToSegment(const Vector3& point, const Vector3& a, const Vector3& b)
	{
		const Vector3 ab = b - a;
		const float lenSq = ab.LengthSquared();
		float t = 0.0f;
		if (lenSq > 1e-8f) {
			t = std::clamp((point - a).Dot(ab) / lenSq, 0.0f, 1.0f);
		}
		const Vector3 closest = a + ab * t;
		return (point - closest).Length();
	}
}

// NOTE(追加・実機確認「車がポストに当たる」対応): Arena.hのIsTouchingGoalPost宣言コメント
// 参照。物理コライダーを一切経由しない、純粋な距離判定。左右のゴールポストを、実際の丸めた
// チューブ(左ポスト-クロスバー-右ポスト)ではなく、その中心線に相当する3本の直線区間
// (左ポスト・クロスバー・右ポスト)として簡略化している——判定用途なので、上部コーナーの
// 丸みや床-壁カーブへの追従までは再現していない(見た目のメッシュ生成、ArenaGeometry.cppの
// appendGoalPostとは別の、意図的に簡略化した近似)。
bool Arena::IsTouchingGoalPost(const Vector3& point, float probeRadius, bool* outIsHome) const
{
	if (GoalHalfWidth <= 0.0f || GoalPostTubeRadius <= 0.0f) {
		return false;
	}
	const float x1 = GoalHalfWidth;
	const float topY = m_effectiveGoalHeight;
	const float hd = FieldDepth * 0.5f;
	const float threshold = GoalPostTubeRadius + probeRadius;

	// wallZ=自陣(-hd)/敵陣(+hd)、extendSign=そこからネットが伸びる向き(ArenaGeometry.cppの
	// appendGoalBox/appendGoalPostと同じ規則)。postZは平らな壁面区間のZ(床-壁カーブへの
	// 追従は簡略化のため無視)。
	for (int side = 0; side < 2; ++side) {
		const float wallZ = (side == 0) ? -hd : hd;
		const float extendSign = (side == 0) ? -1.0f : 1.0f;
		const float postZ = wallZ - extendSign * GoalPostForwardOffset;

		const Vector3 leftBottom(-x1, 0.0f, postZ);
		const Vector3 leftTop(-x1, topY, postZ);
		const Vector3 rightTop(x1, topY, postZ);
		const Vector3 rightBottom(x1, 0.0f, postZ);

		const float dLeft = DistancePointToSegment(point, leftBottom, leftTop);
		const float dTop = DistancePointToSegment(point, leftTop, rightTop);
		const float dRight = DistancePointToSegment(point, rightTop, rightBottom);

		if (dLeft <= threshold || dTop <= threshold || dRight <= threshold) {
			if (outIsHome) {
				*outIsHome = (side == 0);
			}
			return true;
		}
	}
	return false;
}

void Arena::DrawGoalPosts()
{
	// 描き方(2026-12-01): 1=色の帯(GoalFrameBand)、0=今までの立体の管。どちらも同じシェーダー・マテリアル・順番で描く
	// (0 のときは今までとまったく同じ処理を通る)。帯のメッシュが無いとき(作れなかったとき)は管を描く。
	const bool band = EffectiveGoalPostStyle() == 1 && m_hasGoalFrameMesh;
	if (band ? false : !m_hasGoalPostMesh) {
		return;
	}
	if (band && m_goalFrameDebug.noDraw) {
		m_goalFrameInfo.skippedDraws++;	// 描いたことにして描かない(テストが FAIL を出せることの確認用)
		return;
	}
	// Material.Diffuseは「発光の明るさ」なのでスライダーの変更を毎フレーム反映する
	// (再生成不要——Regenerate()を経由せずGoalPostGlowIntensityだけ変えられるように)。
	MATERIAL mtrl{};
	mtrl.Ambient = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Diffuse = Color(GoalPostGlowIntensity, GoalPostGlowIntensity, GoalPostGlowIntensity, 1.0f);
	mtrl.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Shiness = 0.0f;
	mtrl.TextureEnable = FALSE;
	m_goalPostMaterial.SetMaterial(mtrl);

	Matrix4x4 identity = Matrix4x4::Identity;
	m_goalPostShader.SetGPU();
	Renderer::SetWorldMatrix(&identity);
	m_goalPostMaterial.SetGPU();
	if (band) {
		m_goalFrameMeshRenderer.Draw();
		m_goalFrameInfo.bandDraws++;
		// ゴールの前の床の線(2026-12-07): 帯のときだけ、帯と同じシェーダー・マテリアルで続けて描く。
		if (GoalFloorLineEnabled && m_hasGoalFloorLineMesh) {
			if (m_goalFrameDebug.floorNoDraw) {
				m_goalFrameInfo.floorSkippedDraws++;	// 描いたことにして描かない(テストが FAIL を出せることの確認用)
			} else {
				m_goalFloorLineMeshRenderer.Draw();
				m_goalFrameInfo.floorDraws++;
			}
		}
	} else {
		m_goalPostMeshRenderer.Draw();
		m_goalFrameInfo.tubeDraws++;
	}
	m_goalFrameInfo.style = band ? 1 : 0;
}

namespace {
	// 頂点・インデックスの FNV-1a ハッシュ(検証用。帯を足しても物理と管の頂点が変わらないことを確かめる)。
	uint64_t HashArenaVertices(const std::vector<ArenaVertex>& vertices, const std::vector<uint32_t>& indices, bool withColor)
	{
		uint64_t h = 1469598103934665603ull;
		auto mix = [&h](const void* data, size_t n) {
			const unsigned char* b = static_cast<const unsigned char*>(data);
			for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
		};
		for (const ArenaVertex& v : vertices) {
			mix(&v.position, sizeof(v.position));
			if (withColor) {
				mix(&v.normal, sizeof(v.normal));
				mix(&v.color, sizeof(v.color));
			}
		}
		if (!indices.empty()) mix(indices.data(), indices.size() * sizeof(uint32_t));
		return h;
	}
}

GoalFrameBandParams Arena::GetGoalFrameBandParams() const
{
	GoalFrameBandParams p;
	p.fieldHeight = FieldHeight;
	p.fieldDepth = FieldDepth;
	p.floorRampRadius = FloorRampRadius;
	p.ceilingRampRadius = CeilingRampRadius;
	p.goalHalfWidth = GoalHalfWidth;
	p.goalHeight = GoalHeight;
	p.goalTopY = m_effectiveGoalHeight;
	p.goalTunnelRadius = GoalTunnelRadius;
	p.goalTunnelSegments = GoalTunnelSegments;
	p.width = GoalFrameBandWidth;
	p.lift = GoalFrameBandLift;
	return p;
}

void Arena::RebuildGoalFrameBand()
{
	GoalFrameBandParams p;
	p.fieldHeight = FieldHeight;
	p.fieldDepth = FieldDepth;
	p.floorRampRadius = FloorRampRadius;
	p.ceilingRampRadius = CeilingRampRadius;
	p.goalHalfWidth = GoalHalfWidth;
	p.goalHeight = GoalHeight;
	p.goalTopY = m_effectiveGoalHeight;
	p.goalTunnelRadius = GoalTunnelRadius;
	p.goalTunnelSegments = GoalTunnelSegments;
	p.width = GoalFrameBandWidth;
	p.lift = GoalFrameBandLift;
	const float* home = m_goalFrameDebug.colorOverride ? m_goalFrameDebug.color : GoalPostColorHome;
	const float* away = m_goalFrameDebug.colorOverride ? m_goalFrameDebug.color : GoalPostColorAway;
	p.colorHome = Color(home[0], home[1], home[2], 1.0f);
	p.colorAway = Color(away[0], away[1], away[2], 1.0f);
	std::vector<ArenaVertex> vertices;
	std::vector<uint32_t> indices;
	GoalFrameBandStats st;
	BuildGoalFrameBand(p, vertices, indices, &st, static_cast<GoalFrameBandFault>(std::clamp(m_goalFrameDebug.fault, 0, 3)));
	m_hasGoalFrameMesh = !vertices.empty() && !indices.empty();
	if (m_hasGoalFrameMesh) {
		m_goalFrameMesh.InitFromVertices(vertices, indices);
		m_goalFrameMeshRenderer.Init(m_goalFrameMesh);
	}
	GoalFrameInfo& info = m_goalFrameInfo;
	info.bandVertices = st.vertices;
	info.bandTriangles = st.triangles;
	info.bandPathPoints = st.pathPoints;
	info.bandCornerRadius = st.cornerRadius;
	info.innerEdgeError = st.innerEdgeError;
	info.outerWidthError = st.outerWidthError;
	info.surfaceError = st.surfaceError;
	info.insideOpening = st.insideOpening;
	info.bandHash = HashArenaVertices(vertices, indices, true);
	info.bandRebuilds++;

	// --- ゴールの前の床の線(2026-12-07)。帯とは別のメッシュ。帯の頂点(vertices)は変えずに、突き合わせだけに使う ---
	m_hasGoalFloorLineMesh = false;
	info.floorVertices = info.floorTriangles = 0;
	info.floorFootMatches = info.floorFootTotal = info.floorJointMatches = info.floorJointTotal = 0;
	info.floorLiftError = info.floorWidthError = info.floorExtentError = info.floorJointClearance = 0.0f;
	info.floorIntoOpening = 0;
	info.floorHash = 0;
	if (GoalFloorLineEnabled && m_hasGoalFrameMesh) {
		GoalFrameBandParams lp = p;
		if (m_goalFrameDebug.floorColorOverride) {
			lp.colorHome = lp.colorAway = Color(m_goalFrameDebug.floorColor[0], m_goalFrameDebug.floorColor[1], m_goalFrameDebug.floorColor[2], 1.0f);
		}
		std::vector<ArenaVertex> lineVertices;
		std::vector<uint32_t> lineIndices;
		GoalFloorLineStats ls;
		BuildGoalFloorLine(lp, GoalFloorLineLift, lineVertices, lineIndices, &ls, static_cast<GoalFloorLineFault>(std::clamp(m_goalFrameDebug.floorFault, 0, 2)));
		m_hasGoalFloorLineMesh = !lineVertices.empty() && !lineIndices.empty();
		if (m_hasGoalFloorLineMesh) {
			m_goalFloorLineMesh.InitFromVertices(lineVertices, lineIndices);
			m_goalFloorLineMeshRenderer.Init(m_goalFloorLineMesh);
		}
		// 帯の頂点との突き合わせ(ビット単位)。足元の頂点 = 帯の頂点のうち床の下(y<0)にあるもの。
		auto sameBits = [](float a, float b) { return std::memcmp(&a, &b, sizeof(float)) == 0; };
		for (const Vector3& c : ls.footCorners) {
			bool hit = false;
			for (const ArenaVertex& v : vertices) {
				if (v.position.y < 0.0f && sameBits(v.position.x, c.x) && sameBits(v.position.z, c.z)) { hit = true; break; }
			}
			info.floorFootMatches += hit ? 1 : 0;
		}
		for (const Vector3& c : ls.jointTops) {
			bool hit = false;
			for (const ArenaVertex& v : vertices) {
				if (std::memcmp(&v.position, &c, sizeof(Vector3)) == 0) { hit = true; break; }
			}
			info.floorJointMatches += hit ? 1 : 0;
		}
		info.floorFootTotal = static_cast<int>(ls.footCorners.size());
		info.floorJointTotal = static_cast<int>(ls.jointTops.size());
		info.floorVertices = ls.vertices;
		info.floorTriangles = ls.triangles;
		info.floorLiftError = ls.liftError;
		info.floorWidthError = ls.widthError;
		info.floorExtentError = ls.extentError;
		info.floorIntoOpening = ls.intoOpening;
		info.floorJointClearance = ls.jointTops.empty() ? 0.0f : ls.jointClearance;
		info.floorHash = HashArenaVertices(lineVertices, lineIndices, true);
	}
}

void Arena::DrawTransparent()
{
	if (!m_glassDepthState || !m_glassRasterizerState) {
		return;
	}
	Matrix4x4 identity = Matrix4x4::Identity;
	ID3D11DeviceContext* context = Renderer::GetDeviceContext();

	// 他の描画が使っている状態を壊さないよう、今の状態を保存してから戻す。
	Microsoft::WRL::ComPtr<ID3D11BlendState> savedBlend;
	float savedBlendFactor[4] = {};
	UINT savedSampleMask = 0xffffffff;
	context->OMGetBlendState(savedBlend.GetAddressOf(), savedBlendFactor, &savedSampleMask);
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> savedDepth;
	UINT savedStencilRef = 0;
	context->OMGetDepthStencilState(savedDepth.GetAddressOf(), &savedStencilRef);
	Microsoft::WRL::ComPtr<ID3D11RasterizerState> savedRasterizer;
	context->RSGetState(savedRasterizer.GetAddressOf());

	Renderer::SetBlendState(BS_ALPHABLEND);
	context->OMSetDepthStencilState(m_glassDepthState.Get(), 0);
	context->RSSetState(!GlassOneSided ? m_glassRasterizerState.Get() : (GlassOneSidedFlip ? m_glassRasterizerFront.Get() : m_glassRasterizerBack.Get()));

	UploadLightParams(1);
	m_shader.SetGPU();
	Renderer::SetWorldMatrix(&identity);
	m_material.SetGPU();
	m_meshRenderer.Draw();

	context->OMSetBlendState(savedBlend.Get(), savedBlendFactor, savedSampleMask);
	context->OMSetDepthStencilState(savedDepth.Get(), savedStencilRef);
	context->RSSetState(savedRasterizer.Get());
}

void Arena::Regenerate()
{
	// NOTE(追加): DrawTuningUI()からの再生成では、既に物理コライダーが存在するので
	// 先に破棄する(Init()からの最初の呼び出し時はm_bodyがまだINVALID_RIGID_BODYなので
	// 何もしない)。
	if (m_physicsWorld && m_body != INVALID_RIGID_BODY) {
		m_physicsWorld->DestroyRigidBody(m_body);
		m_body = INVALID_RIGID_BODY;
	}

	// 床・壁・天井・面取りコーナー・ランプ(曲面)をすべて含む1枚のメッシュを生成する。
	// 物理コライダーと描画メッシュの両方が、このまったく同じ頂点データから作られるため、
	// 見た目と当たり判定が一致することが保証される。
	const ArenaGeometry geometry = GenerateArenaGeometry(
		FieldWidth, FieldHeight, FieldDepth,
		CornerBevel, FloorRampRadius, CeilingRampRadius,
		FloorRampSegments, CeilingRampSegments,
		GoalHalfWidth, GoalHeight, GoalDepth,
		GoalTunnelRadius, GoalTunnelSegments,
		GoalPostTubeRadius, GoalPostTubeSegments, GoalPostForwardOffset,
		Color(GoalPostColorHome[0], GoalPostColorHome[1], GoalPostColorHome[2], 1.0f),
		Color(GoalPostColorAway[0], GoalPostColorAway[1], GoalPostColorAway[2], 1.0f));
	m_effectiveGoalHeight = geometry.goalTopY;

	// --- 物理コライダー: 静的なbtBvhTriangleMeshShape ---
	std::vector<Vector3> positions;
	positions.reserve(geometry.vertices.size());
	for (const auto& v : geometry.vertices) {
		positions.push_back(v.position);
	}

	RigidBodyDesc desc{};
	desc.shape = RigidBodyShape::TriangleMesh;
	desc.isStatic = true;
	desc.mass = 0.0f;
	desc.meshVertices = positions.data();
	desc.meshVertexCount = static_cast<uint32_t>(positions.size());
	desc.meshIndices = geometry.indices.data();
	desc.meshIndexCount = static_cast<uint32_t>(geometry.indices.size());

	m_body = m_physicsWorld->CreateRigidBody(desc);

	// --- 描画メッシュ ---
	// NOTE: CMeshRenderer::Init()/CVertexBuffer::Create()はComPtr経由でGPUバッファを
	// 保持しており、再度Create()すると古いバッファは自動的に解放されてから新しいものに
	// 差し替わる(ComPtrの代入がReleaseを内包しているため)。したがってDrawTuningUI()から
	// 毎フレーム(スライダーをドラッグしている間)呼んでもGPUリソースがリークすることはない。
	m_mesh.Init(geometry);
	m_meshRenderer.Init(m_mesh);

	// --- ゴールポスト(発光チューブ)描画メッシュ ---
	m_hasGoalPostMesh = !geometry.goalPostVertices.empty() && !geometry.goalPostIndices.empty();
	if (m_hasGoalPostMesh) {
		m_goalPostMesh.InitFromGoalPost(geometry);
		m_goalPostMeshRenderer.Init(m_goalPostMesh);
	}

	// --- ゴールの開口部の色の帯(2026-12-01。見た目だけ。物理・管とは別のメッシュ) ---
	// 開口部の上端(m_effectiveGoalHeight)が決まった後に作る。検証用に、物理と管の頂点のハッシュも覚える。
	m_goalFrameInfo.regenerates++;
	m_goalFrameInfo.physicsHash = HashArenaVertices(geometry.vertices, geometry.indices, false);
	m_goalFrameInfo.tubeHash = HashArenaVertices(geometry.goalPostVertices, geometry.goalPostIndices, true);
	m_goalFrameInfo.tubeVertices = static_cast<int>(geometry.goalPostVertices.size());
	RebuildGoalFrameBand();
}

// NOTE(追加): コーナー/ランプ/ゴールの調整値をImGuiのスライダーとしてまとめて描画する
// (Arena.hのDrawTuningUI宣言のコメント参照)。上限・下限は現在のデフォルト値を基準にした
// 目安の範囲。いずれかが変化したらRegenerate()でメッシュ・物理コライダーを作り直す。
// NOTE(追加): ゴール周りの調整が主目的のため、「ゴール」のグループを先頭・常に開いた
// 状態(TreeNodeにImGuiTreeNodeFlags_DefaultOpen)で配置し、床-壁・壁-天井のカーブ関連は
// 折りたたんだ「曲面(床・壁・天井)」グループにまとめている。
void Arena::DrawTuningUI()
{
	bool changed = false;
	bool bandChanged = false;	// ゴールの色の帯だけ作り直せばよい変更(2026-12-01)

	if (Tune::TreeNodeEx("ゴール", ImGuiTreeNodeFlags_DefaultOpen)) {
		changed |= Tune::SliderFloat("GoalHalfWidth", &GoalHalfWidth, 1.0f, 20.0f);
		changed |= Tune::SliderFloat("GoalHeight", &GoalHeight, 1.0f, 15.0f);
		changed |= Tune::SliderFloat("GoalDepth", &GoalDepth, 1.0f, 15.0f);
		changed |= Tune::SliderFloat("GoalTunnelRadius", &GoalTunnelRadius, 0.0f, 6.0f);
		changed |= Tune::SliderInt("GoalTunnelSegments", &GoalTunnelSegments, 2, 16);
		Tune::TreePop();
	}

	if (Tune::TreeNodeEx("ゴールポスト(発光フレーム)", ImGuiTreeNodeFlags_DefaultOpen)) {
		changed |= Tune::SliderFloat("TubeRadius", &GoalPostTubeRadius, 0.0f, 0.6f);
		changed |= Tune::SliderInt("TubeSegments", &GoalPostTubeSegments, 3, 24);
		changed |= Tune::SliderFloat("ForwardOffset", &GoalPostForwardOffset, -0.5f, 1.0f);
		// 色は頂点色として焼き込む(ArenaGeometry.cpp側)ため、changedに含めて再生成対象にする。
		changed |= Tune::ColorEdit3("ColorHome(自陣/青)", GoalPostColorHome);
		changed |= Tune::ColorEdit3("ColorAway(敵陣/オレンジ)", GoalPostColorAway);
		// 発光の強さはDrawGoalPosts()が毎フレーム反映する(Material.Diffuse)ため、再生成は不要。
		Tune::SliderFloat("GlowIntensity", &GoalPostGlowIntensity, 0.5f, 3.0f);
		// 描き方(2026-12-01): 0=立体の管、1=開口部のふちの色の帯。切り替えは描くメッシュを選ぶだけで、作り直しは要らない。
		// 帯の幅・浮かせる量は帯のメッシュだけを作り直す(物理・管には触れない)。ラベル(=保存キー)は英語。後から変えないこと。
		Tune::SliderInt("Style (0=tube, 1=band)", &GoalPostStyle, 0, 1);
		bandChanged |= Tune::SliderFloat("BandWidth (m)", &GoalFrameBandWidth, 0.05f, 1.5f);
		bandChanged |= Tune::SliderFloat("BandLift (m)", &GoalFrameBandLift, 0.0f, 0.3f);
		// ゴールの前の床の線(2026-12-07): 左右の帯の足元を床の上の線でつなぐ。帯のとき(Style=1)だけ描く。太さ・色は帯と同じ。帯のメッシュと一緒に作り直す。
		bandChanged |= Tune::Checkbox("FloorLineEnabled", &GoalFloorLineEnabled);
		bandChanged |= Tune::SliderFloat("FloorLineLift (m)", &GoalFloorLineLift, 0.0f, 0.10f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("曲面(床・壁・天井)")) {
		changed |= Tune::SliderFloat("CornerBevel", &CornerBevel, 0.0f, 20.0f);
		changed |= Tune::SliderFloat("FloorRampRadius", &FloorRampRadius, 0.5f, 15.0f);
		changed |= Tune::SliderFloat("CeilingRampRadius", &CeilingRampRadius, 0.5f, 15.0f);
		changed |= Tune::SliderInt("FloorRampSegments", &FloorRampSegments, 1, 32);
		changed |= Tune::SliderInt("CeilingRampSegments", &CeilingRampSegments, 1, 32);
		Tune::TreePop();
	}

	// 床の芝も再生成不要(Draw()が毎フレーム定数バッファへ転送する)ので、changedには含めない。
	if (Tune::TreeNode("芝(床)")) {
		Tune::Checkbox("GrassEnabled(オフで今までの緑の床)", &GrassEnabled);
		Tune::ColorEdit3("GrassColorLight(明るい帯)", GrassColorLight);
		Tune::ColorEdit3("GrassColorDark(暗い帯)", GrassColorDark);
		Tune::SliderFloat("StripeWidth(m)", &StripeWidth, 2.0f, 20.0f);
		Tune::SliderFloat("NoiseStrength", &NoiseStrength, 0.0f, 0.5f);
		Tune::SliderFloat("NoiseScale(m)", &NoiseScale, 0.05f, 2.0f);
		Tune::Checkbox("LinesEnabled", &LinesEnabled);
		Tune::ColorEdit3("LineColor", LineColor);
		Tune::SliderFloat("LineThickness(m)", &LineThickness, 0.02f, 1.0f);
		Tune::SliderFloat("CenterCircleRadius(m)", &CenterCircleRadius, 1.0f, 30.0f);
		Tune::TreePop();
	}

	// ライティングは再生成不要(Draw()が毎フレーム定数バッファへ転送する)ので、changedには含めない。
	if (Tune::TreeNode("ガラス(壁・天井)")) {
		Tune::ColorEdit3("GlassColor", GlassColor);
		Tune::Checkbox("OneSided(ガラスを内側からだけ描く=外から見ると消える。オフ=両面)", &GlassOneSided);
		Tune::Checkbox("OneSidedFlip(メッシュの巻き方向が逆のとき。通常はオフ)", &GlassOneSidedFlip);
		Tune::SliderFloat("GlassBaseAlpha", &GlassBaseAlpha, 0.0f, 0.5f);
		Tune::SliderFloat("GlassLineAlpha", &GlassLineAlpha, 0.0f, 1.0f);
		Tune::SliderFloat("GridSpacing", &GlassGridSpacing, 1.0f, 20.0f);
		Tune::SliderFloat("LineWidth(px)", &GlassLineWidthPixels, 0.5f, 4.0f);
		Tune::SliderFloat("FloorNormalY", &GlassFloorNormalY, 0.5f, 0.999f);
		Tune::TreePop();
	}

	if (Tune::TreeNode("ライティング")) {
		Tune::ColorEdit3("SkyColor(上向きの面)", LightSkyColor);
		Tune::ColorEdit3("GroundColor(下向きの面)", LightGroundColor);
		Tune::ColorEdit3("PointColor", LightPointColor);
		Tune::SliderFloat("PointIntensity", &LightPointIntensity, 0.0f, 1.0f);
		Tune::SliderFloat("PointRadius", &LightPointRadius, 10.0f, 120.0f);
		Tune::SliderFloat("CeilingDrop", &LightCeilingDrop, 0.5f, 10.0f);
		Tune::SliderFloat("DirectionalScale", &LightDirectionalScale, 0.0f, 1.5f);
		Tune::SliderFloat("Wrap", &LightWrap, 0.0f, 1.0f);
		Tune::TreePop();
	}

	if (changed) {
		Regenerate();	// 帯も作り直される(Regenerate の最後)
	} else if (bandChanged) {
		RebuildGoalFrameBand();
	}
}
