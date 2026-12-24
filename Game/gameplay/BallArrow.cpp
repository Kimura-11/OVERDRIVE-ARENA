#include "BallArrow.h"
#include <algorithm>
#include <cmath>
#include "../system/CMesh.h"
#include "../system/Logger.h"
#include "../system/MipTexture.h"
#include "../system/renderer.h"
#include "../system/TuningStore.h"

namespace {
	constexpr int kSegments = 16;			// 軸・円錐の周方向の分割数
	constexpr float kShaftRadius = 0.09f;	// 軸の半径(全長を1とした比)
	constexpr float kHeadRadius = 0.26f;	// 頭(円錐)の底の半径
	constexpr float kHeadStartZ = 0.10f;	// 頭の底の位置(根元=-0.5、先端=+0.5)
	constexpr float kHeadOnlyRadius = 0.30f;	// 「頭だけ」の底の半径
	constexpr float kShadeRoot = 1.00f;		// 頂点色の明るさ: 根元
	constexpr float kShadeTip = 0.72f;		// 頂点色の明るさ: 先端
	// circle_05の画像のアルファは最大でも1に届かないので、PS定数b7のalphaScaleで補う(実機の見た目で決めた値ではない。要調整)。
	constexpr float kGlowAlphaScale = 1.0f;

	class ArrowMesh : public CMesh {
	public:
		void AddTriangle(Vector3 a, Vector3 b, Vector3 c, const Vector3& outward)
		{
			// 表(時計回り)は、cross(b-a, c-a)の向き(左手系・FrontCounterClockwise=FALSE)。外向きに揃える。
			if ((b - a).Cross(c - a).Dot(outward) < 0.0f) {
				std::swap(b, c);
			}
			Vector3 n = outward;
			n.Normalize();
			const Vector3 pts[3] = { a, b, c };
			for (const Vector3& p : pts) {
				VERTEX_3D v{};
				v.Position = p;
				v.Normal = n;
				const float t = std::clamp(p.z + 0.5f, 0.0f, 1.0f);
				const float s = kShadeRoot + (kShadeTip - kShadeRoot) * t;
				v.Diffuse = Color(s, s, s, 1.0f);
				v.TexCoord = Vector2(0.0f, 0.0f);
				m_indices.push_back(static_cast<uint32_t>(m_vertices.size()));
				m_vertices.push_back(v);
			}
		}

		// 軸(円柱)。z0〜z1、半径r。
		void AddShaft(float z0, float z1, float r)
		{
			for (int i = 0; i < kSegments; ++i) {
				const float a0 = 2.0f * PI * static_cast<float>(i) / kSegments;
				const float a1 = 2.0f * PI * static_cast<float>(i + 1) / kSegments;
				const Vector3 d0(std::cos(a0), std::sin(a0), 0.0f);
				const Vector3 d1(std::cos(a1), std::sin(a1), 0.0f);
				const Vector3 p00(d0.x * r, d0.y * r, z0), p01(d0.x * r, d0.y * r, z1);
				const Vector3 p10(d1.x * r, d1.y * r, z0), p11(d1.x * r, d1.y * r, z1);
				const Vector3 out = d0 + d1;
				AddTriangle(p00, p01, p11, out);
				AddTriangle(p00, p11, p10, out);
			}
		}

		// 円盤(中心から全周)。後ろ向き(-Z)。
		void AddBackDisc(float z, float r)
		{
			for (int i = 0; i < kSegments; ++i) {
				const float a0 = 2.0f * PI * static_cast<float>(i) / kSegments;
				const float a1 = 2.0f * PI * static_cast<float>(i + 1) / kSegments;
				AddTriangle(Vector3(0.0f, 0.0f, z), Vector3(std::cos(a0) * r, std::sin(a0) * r, z),
					Vector3(std::cos(a1) * r, std::sin(a1) * r, z), Vector3(0.0f, 0.0f, -1.0f));
			}
		}

		// 輪(内半径r0〜外半径r1)。後ろ向き(-Z)。
		void AddBackRing(float z, float r0, float r1)
		{
			for (int i = 0; i < kSegments; ++i) {
				const float a0 = 2.0f * PI * static_cast<float>(i) / kSegments;
				const float a1 = 2.0f * PI * static_cast<float>(i + 1) / kSegments;
				const Vector3 i0(std::cos(a0) * r0, std::sin(a0) * r0, z), i1(std::cos(a1) * r0, std::sin(a1) * r0, z);
				const Vector3 o0(std::cos(a0) * r1, std::sin(a0) * r1, z), o1(std::cos(a1) * r1, std::sin(a1) * r1, z);
				const Vector3 back(0.0f, 0.0f, -1.0f);
				AddTriangle(i0, o0, o1, back);
				AddTriangle(i0, o1, i1, back);
			}
		}

		// 円錐。底(z0、半径r)から先端(z1)。
		void AddCone(float z0, float z1, float r)
		{
			const Vector3 tip(0.0f, 0.0f, z1);
			for (int i = 0; i < kSegments; ++i) {
				const float a0 = 2.0f * PI * static_cast<float>(i) / kSegments;
				const float a1 = 2.0f * PI * static_cast<float>(i + 1) / kSegments;
				const Vector3 d0(std::cos(a0), std::sin(a0), 0.0f);
				const Vector3 d1(std::cos(a1), std::sin(a1), 0.0f);
				AddTriangle(Vector3(d0.x * r, d0.y * r, z0), tip, Vector3(d1.x * r, d1.y * r, z0), d0 + d1);
			}
		}
	};

	// 球面上の向きの平滑化: prevからtargetへ、角度の割合aだけ回す(prev・targetは単位ベクトル)。
	Vector3 RotateToward(const Vector3& prev, const Vector3& target, float a, const Vector3& fallbackAxis)
	{
		const float dot = std::clamp(prev.Dot(target), -1.0f, 1.0f);
		Vector3 axis = prev.Cross(target);
		if (axis.LengthSquared() < 1e-8f) {
			if (dot > 0.0f) {
				return target;
			}
			// 真逆: 回す軸が決まらないので、prevに垂直な基準軸で回す
			axis = fallbackAxis - prev * fallbackAxis.Dot(prev);
			if (axis.LengthSquared() < 1e-8f) {
				axis = Vector3(1.0f, 0.0f, 0.0f) - prev * prev.x;
			}
		}
		axis.Normalize();
		const float angle = std::acos(dot) * a;
		// ロドリゲスの回転
		Vector3 r = prev * std::cos(angle) + axis.Cross(prev) * std::sin(angle) + axis * (axis.Dot(prev) * (1.0f - std::cos(angle)));
		r.Normalize();
		return r;
	}
}

BallArrow& BallArrow::Get()
{
	static BallArrow instance;
	return instance;
}

void BallArrow::BuildMeshes()
{
	ArrowMesh full;
	full.AddBackDisc(-0.5f, kShaftRadius);
	full.AddShaft(-0.5f, kHeadStartZ, kShaftRadius);
	full.AddBackRing(kHeadStartZ, kShaftRadius, kHeadRadius);
	full.AddCone(kHeadStartZ, 0.5f, kHeadRadius);
	m_rendererFull.Init(full);

	ArrowMesh head;
	head.AddBackDisc(-0.5f, kHeadOnlyRadius);
	head.AddCone(-0.5f, 0.5f, kHeadOnlyRadius);
	m_rendererHead.Init(head);
}

bool BallArrow::EnsureLoaded()
{
	if (m_loaded) {
		return true;
	}
	if (m_failed) {
		return false;
	}
	bool ok = true;
	ok = LoadTextureWithMips("assets/effect/circle_05.png", m_texGlow) && ok;
	ok = m_glow.Create(1) && ok;
	if (!ok) {
		LOG_WARN("BallArrow", "load failed (assets/effect/circle_05.png or shader/particle*.hlsl missing); arrow disabled");
		m_glow.Release();
		m_texGlow.Reset();
		m_failed = true;
		return false;
	}
	BuildMeshes();

	// 頂点色 * Material.Diffuse をそのまま出すシェーダー(Arenaのゴールポストと同じ。法線・光源は使わない)。
	m_shader.Create("shader/unlitTextureVS.hlsl", "shader/unlitTexturePS.hlsl");
	MATERIAL mtrl{};
	mtrl.Ambient = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Diffuse = Color(1.0f, 1.0f, 1.0f, 1.0f);
	mtrl.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Shiness = 0.0f;
	mtrl.TextureEnable = FALSE;
	m_material.Create(mtrl);

	m_loaded = true;
	LOG_INFO("BallArrow", "loaded");
	return true;
}

void BallArrow::Release()
{
	m_glow.Release();
	m_texGlow.Reset();
	m_loaded = false;
	m_failed = false;
	m_hasDirPrev = false;
	m_state = State{};
}

void BallArrow::ResetState()
{
	m_hasDirPrev = false;
	m_state = State{};
}

void BallArrow::Update(float deltaSeconds, const Input& in)
{
	Vector3 up = m_p.centerUpBasis == 0 ? in.carUp : Vector3(0.0f, 1.0f, 0.0f);
	if (!(up.LengthSquared() > 1e-6f)) {
		up = Vector3(0.0f, 1.0f, 0.0f);
	}
	const Vector3 center = in.carPos + up * m_p.centerHeight;
	const Vector3 d = in.ballPos - center;

	// ボールが球の中心にほぼ重なる(向きが定まらない)間は、直前の向きを保つ(NaNも避ける)。
	Vector3 target;
	if (d.LengthSquared() > 0.05f * 0.05f) {
		target = d;
		target.Normalize();
	}
	else if (m_hasDirPrev) {
		target = m_dirPrev;
	}
	else {
		target = in.carForward;
	}

	Vector3 dir = target;
	if (m_p.dirSmoothing > 1e-4f && m_hasDirPrev) {
		const float a = 1.0f - std::exp(-std::max(deltaSeconds, 0.0f) / m_p.dirSmoothing);
		dir = RotateToward(m_dirPrev, target, a, in.carUp);
	}
	m_dirPrev = dir;
	m_hasDirPrev = true;

	const float length = m_p.sizeRatio * in.carWidth;
	const Vector3 pos = center + dir * m_p.radius;

	m_upHint = up;
	m_rightHint = in.carRight;

	m_state.visible = m_p.enabled && (m_p.showCondition == 1 || in.carCam);
	m_state.pos = pos;
	m_state.dir = dir;
	m_state.center = center;
	m_state.length = length;
	auto toLocal = [&](const Vector3& p) {
		const Vector3 r = p - in.carPos;
		return Vector3(r.Dot(in.carRight), r.Dot(in.carUp), r.Dot(in.carForward));
	};
	m_state.rootLocal = toLocal(pos - dir * (length * 0.5f));
	m_state.tipLocal = toLocal(pos + dir * (length * 0.5f));
}

void BallArrow::Draw()
{
	if (!m_state.visible || !EnsureLoaded()) {
		return;
	}
	const Vector3 f = m_state.dir;
	const float len = m_state.length;

	// 矢印の「右」と「上」(丸い矢印なので見た目にはほぼ影響しないが、メッシュの向きを安定させる)
	Vector3 r = m_upHint.Cross(f);
	if (r.LengthSquared() < 1e-4f) {
		r = m_rightHint - f * m_rightHint.Dot(f);
		if (r.LengthSquared() < 1e-4f) {
			r = Vector3(1.0f, 0.0f, 0.0f) - f * f.x;
		}
	}
	r.Normalize();
	Vector3 u = f.Cross(r);
	u.Normalize();

	Matrix4x4 mtx = Matrix4x4::Identity;
	mtx._11 = r.x * len; mtx._12 = r.y * len; mtx._13 = r.z * len;
	mtx._21 = u.x * len; mtx._22 = u.y * len; mtx._23 = u.z * len;
	mtx._31 = f.x * len; mtx._32 = f.y * len; mtx._33 = f.z * len;
	mtx._41 = m_state.pos.x; mtx._42 = m_state.pos.y; mtx._43 = m_state.pos.z;

	MATERIAL mtrl{};
	mtrl.Ambient = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Diffuse = Color(m_p.color[0], m_p.color[1], m_p.color[2], m_p.alpha);
	mtrl.Emission = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Specular = Color(0.0f, 0.0f, 0.0f, 0.0f);
	mtrl.Shiness = 0.0f;
	mtrl.TextureEnable = FALSE;
	m_material.SetMaterial(mtrl);

	ID3D11DeviceContext* context = Renderer::GetDeviceContext();
	Microsoft::WRL::ComPtr<ID3D11DepthStencilState> savedDepth;
	UINT savedStencilRef = 0;
	if (m_p.alwaysOnTop) {
		context->OMGetDepthStencilState(savedDepth.GetAddressOf(), &savedStencilRef);
		Renderer::SetDepthEnable(false);
	}
	// 半透明(alpha<1)のときだけ通常のアルファブレンドで描き、描画後に元のブレンド状態へ戻す。
	const bool blended = m_p.alpha < 0.999f;
	Microsoft::WRL::ComPtr<ID3D11BlendState> savedBlend;
	float savedBlendFactor[4] = {};
	UINT savedSampleMask = 0xffffffff;
	if (blended) {
		context->OMGetBlendState(savedBlend.GetAddressOf(), savedBlendFactor, &savedSampleMask);
		Renderer::SetBlendState(BS_ALPHABLEND);
	}

	m_shader.SetGPU();
	Renderer::SetWorldMatrix(&mtx);
	m_material.SetGPU();
	(m_p.shape == 1 ? m_rendererHead : m_rendererFull).Draw();

	if (blended) {
		context->OMSetBlendState(savedBlend.Get(), savedBlendFactor, savedSampleMask);
	}
	if (m_p.alwaysOnTop) {
		context->OMSetDepthStencilState(savedDepth.Get(), savedStencilRef);
	}

	// 根元の発光(加算の柔らかい円。深度テストあり・書き込みなし)
	if (m_p.glowStrength > 0.0f && m_p.alpha > 0.0f && m_glow.IsReady() && m_texGlow) {
		Fx::ParticleInstance inst{};
		const Vector3 root = m_state.pos - f * (len * 0.5f);
		inst.center[0] = root.x; inst.center[1] = root.y; inst.center[2] = root.z;
		inst.halfWidth = m_p.glowSize * len * 0.5f;
		inst.axis[0] = 0.0f; inst.axis[1] = 0.0f; inst.axis[2] = 1.0f;
		inst.halfLength = 0.0f;		// ビルボード
		inst.color[0] = m_p.color[0]; inst.color[1] = m_p.color[1]; inst.color[2] = m_p.color[2]; inst.color[3] = 1.0f;
		inst.rotation = 0.0f;
		Fx::BatchParams bp;
		bp.rgbMix = 0.0f;
		bp.alphaScale = m_p.glowStrength * kGlowAlphaScale * m_p.alpha;
		m_glow.Begin();
		m_glow.DrawBatch(&inst, 1, m_texGlow.Get(), true, bp);
		m_glow.End();
	}
}

void BallArrow::DrawTuningUI()
{
	if (Tune::TreeNode("ボール方向の矢印")) {
		static const char* const kShowItems[] = { "カーカムのみ", "常に" };
		static const char* const kUpItems[] = { "車の上", "ワールドの上" };
		static const char* const kShapeItems[] = { "軸+頭", "頭だけ" };
		Tune::Checkbox("Enabled", &m_p.enabled);
		Tune::Combo("ShowCondition(表示するカメラ)", &m_p.showCondition, kShowItems, 2);
		Tune::SliderFloat("CenterHeight(球の中心の高さ[m])", &m_p.centerHeight, 0.0f, 1.0f);
		Tune::Combo("CenterUpBasis(中心の上の基準)", &m_p.centerUpBasis, kUpItems, 2);
		Tune::SliderFloat("Radius(球の半径[m])", &m_p.radius, 0.5f, 2.5f);
		Tune::SliderFloat("SizeRatio(矢印の全長/車の幅)", &m_p.sizeRatio, 0.03f, 0.30f);
		Tune::Combo("Shape(形)", &m_p.shape, kShapeItems, 2);
		Tune::ColorEdit3("Color", m_p.color);
		Tune::SliderFloat("GlowStrength(根元の発光。0でなし)", &m_p.glowStrength, 0.0f, 4.0f);
		Tune::SliderFloat("GlowSize(発光の直径/矢印の全長)", &m_p.glowSize, 0.5f, 6.0f);
		Tune::SliderFloat("DirSmoothing(向きの時定数[秒]。0で即時)", &m_p.dirSmoothing, 0.0f, 0.3f);
		Tune::Checkbox("AlwaysOnTop(常に手前。発光は除く)", &m_p.alwaysOnTop);
		Tune::SliderFloat("Alpha(矢印全体の不透明度)", &m_p.alpha, 0.0f, 1.0f);
		Tune::TreePop();
	}
}
