#include	<algorithm>
#include	<iostream>
#include   "CommonTypes.h"

#include	"CMeshRenderer.h"
#include	"CMaterial.h"
#include	"CSphereMesh.h"
#include    "CShader.h"
#include	"transform.h"


static CSphereMesh g_mesh;
static CMeshRenderer g_renderer;
static CMaterial g_material;
static CShader g_shader;

// NOTE(追加・ボールが黒くなる不具合対応): 以前はこのマテリアルのAmbientが0だったため、頂点シェーダーの
// 平行光源(真上寄りの1灯)に背を向けた面は、環境光の項も0で完全に真っ黒になっていた(白いボールでも、
// 見る向きによっては画面に映る半球が丸ごと黒く見えた)。vertexLightingVSの環境光は
// Material.Ambient * Light.Ambient(0.2)なので、Material.Ambientを大きめに取って底上げする
// (CarModelも同じ理由でAmbient 1.6を使っている)。丸影(SphereDrawerDrawShadow)は今まで通りの
// 見た目を保つため、Ambientを0にして描く。
static constexpr float kSphereAmbient = 2.5f;

void SphereDrawerInit() 
{
	g_mesh.Init(1, Color(1, 1, 1, 1), 50, 50);
	g_renderer.Init(g_mesh);

	MATERIAL mtrl;
	// マテリアル生成
	mtrl.Ambient = Color(0, 0, 0, 0);
	mtrl.Diffuse = Color(1, 1, 0, 1);
	mtrl.Emission = Color(0, 0, 0, 0);
	mtrl.Specular = Color(0, 0, 0, 0);
	mtrl.Shiness = 0;
	mtrl.TextureEnable = FALSE;

	g_material.Create(mtrl);

	// シェーダーの初期化
//	g_shader.Create(
//		"shader/unlitTextureVS.hlsl",			// 頂点シェーダー
//		"shader/unlitTexturePS.hlsl");			// ピクセルシェーダー

	g_shader.Create(
		"shader/vertexLightingVS.hlsl",			// 頂点シェーダー
		"shader/vertexLightingPS.hlsl");			// ピクセルシェーダー
	
}

void SphereDrawerDraw(float radius,Color col,float ex, float ey, float ez)
{
	Matrix4x4 mtx = Matrix4x4::CreateScale(radius);

	mtx._41 = ex;
	mtx._42 = ey;
	mtx._43 = ez;

	Renderer::SetWorldMatrix(&mtx);
	g_material.SetDiffuse(col);
	g_material.SetAmbient(Color(kSphereAmbient, kSphereAmbient, kSphereAmbient, 1.0f));
	g_material.Update();

	g_shader.SetGPU();

	g_material.SetGPU();
	g_renderer.Draw();
}

// NOTE(追加・ボールの陰影をなくす): 陰影(平行光による明暗)の強さを指定して描く。vertexLightingVSの色は
//   col*Material.Diffuse*(平行光の当たり具合*Light.Diffuse) + col*Material.Ambient*Light.Ambient
// なので、平行光の項をs倍し、環境光の項で「(1-s)の一様な色」を補えば、s=0で全面が同じ色(陰影なし)、
// s=1で従来と同じ見た目になる。色の見た目の明るさは(陰影なしのとき)colそのもの。
void SphereDrawerDrawShaded(float radius, Color col, float ex, float ey, float ez, float shadingStrength)
{
	const float s = std::clamp(shadingStrength, 0.0f, 1.0f);
	// Light.Ambientは1成分でよい(白色の環境光)。0除算を避けるため下限を設ける。
	const float lightAmbient = std::max(Renderer::GetLight().Ambient.x, 0.01f);
	const float flat = (1.0f - s) / lightAmbient;

	Matrix4x4 mtx = Matrix4x4::CreateScale(radius);
	mtx._41 = ex;
	mtx._42 = ey;
	mtx._43 = ez;

	Renderer::SetWorldMatrix(&mtx);
	g_material.SetDiffuse(Color(col.x * s, col.y * s, col.z * s, col.w));
	g_material.SetAmbient(Color(col.x * flat + s * kSphereAmbient, col.y * flat + s * kSphereAmbient, col.z * flat + s * kSphereAmbient, 1.0f));
	g_material.Update();

	g_shader.SetGPU();
	g_material.SetGPU();
	g_renderer.Draw();
}

void SphereDrawerDraw(SRT srt ,Color col)
{
	Matrix4x4 mtx = srt.GetMatrix();

	Renderer::SetWorldMatrix(&mtx);
	g_material.SetDiffuse(col);
	g_material.SetAmbient(Color(kSphereAmbient, kSphereAmbient, kSphereAmbient, 1.0f));
	g_material.Update();

	g_shader.SetGPU();

	g_material.SetGPU();
	g_renderer.Draw();
}

void SphereDrawerDraw(Matrix4x4 mtx, Color col)
{
	Renderer::SetWorldMatrix(&mtx);
	g_material.SetDiffuse(col);
	g_material.SetAmbient(Color(kSphereAmbient, kSphereAmbient, kSphereAmbient, 1.0f));
	g_material.Update();

	g_shader.SetGPU();

	g_material.SetGPU();
	g_renderer.Draw();
}

// -------------------------------------
// 丸影（ブロブシャドウ）を描画する処理
//   - 減算ブレンドを使用
//   - Y 方向をつぶした球を地面に置く
// -------------------------------------
void SphereDrawerDrawShadow(
	float radius,       // 球の半径に合わせた影サイズ
	float groundY,      // 地面の Y 高さ
	float ex, float ez, // 影の XZ 位置（球の位置に合わせる）
	Color shadowColor   // 減算する影色（例: Color(0.3f,0.3f,0.3f,1)）
)
{
	// 影用に「つぶした球」を作る
	// XZ は球の半径、Y は極薄にスケールして地面上に「丸」に見えるようにする
	Matrix4x4 mtx = Matrix4x4::CreateScale(radius, 0.01f, radius);

	// 地面の少し上に置いて Z ファイティングを避ける
	mtx._41 = ex;
	mtx._42 = groundY + 0.01f;
	mtx._43 = ez;

	Renderer::SetWorldMatrix(&mtx);

	// 影は黒〜グレー系の色を使う
	g_material.SetDiffuse(shadowColor);
	g_material.SetAmbient(Color(0.0f, 0.0f, 0.0f, 0.0f));
	g_material.Update();

	g_shader.SetGPU();
	g_material.SetGPU();
	g_renderer.Draw();
}
