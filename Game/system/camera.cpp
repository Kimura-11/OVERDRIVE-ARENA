#include "commonTypes.h"
#include "renderer.h"
#include "camera.h"
#include "../application.h"
#include <cmath>

void Camera::Init()
{
}

void Camera::Dispose()
{

}


void Camera::Update()
{

}

void Camera::Draw()
{
	// ビュー変換後列作成
	m_viewmtx = 
		DirectX::XMMatrixLookAtLH(
			m_position, 
			m_lookat, 
			m_up);				// 左手系にした　20230511 by suzuki.tomoki

	// DIRECTXTKのメソッドは右手系　20230511 by suzuki.tomoki
	// 右手系にすると３角形頂点が反時計回りになるので描画されなくなるので注意
	// このコードは確認テストのために残す
	//	m_ViewMatrix = m_ViewMatrix.CreateLookAt(m_Position, m_Target, up);					

	Renderer::SetViewMatrix(&m_viewmtx);

	//プロジェクション行列の生成
	const float fieldOfView = DirectX::XMConvertToRadians(m_fov);    // カメラ自身のFOV設定を使用(SetFov参照)
	
	float aspectRatio = static_cast<float>(Application::GetWidth()) / static_cast<float>(Application::GetHeight());	// アスペクト比	

	// NOTE(修正):
	// XMMatrixPerspectiveFovLHの第1引数は垂直FOVだが、m_fov(SetFov参照)は
	// 水平FOVとして扱う想定になっている。これは実際のロケットリーグ本体のFOVスライダーが
	// 採用している規則であり、CameraChaseがロケットリーグ由来のデフォルト値110度を
	// 前提にしているのもこのためである。110をそのまま垂直FOVとして渡すと、視錐台の
	// 垂直方向の広がりが異常に大きくなり(魚眼レンズのように)、画面下部が急角度で
	// 下を向いてしまい、床の手前の縁を越えてその奥/周囲の何もない空間まで映り込んでいた。
	// アスペクト比を用いて変換することで、要求された値を*水平*FOVとして維持しつつ、
	// 正しい垂直FOVを導出している。
	const float verticalFov = 2.0f * std::atan(std::tan(fieldOfView * 0.5f) / aspectRatio);
	// near clip 0.1m (was 1.0m): RL (UE3) default is 10uu; D32_FLOAT depth, far 10000 -> ~6mm resolution at 100m
	float nearPlane = 0.1f;       // ニアクリップ
	float farPlane = 10000.0f;      // ファークリップ

	//プロジェクション行列の生成
	m_projmtx =
		DirectX::XMMatrixPerspectiveFovLH(
			verticalFov, 
			aspectRatio, 
			nearPlane, 
			farPlane);	// 左手系にした　20230511 by suzuki.tomoki

	// DIRECTXTKのメソッドは右手系　20230511 by suzuki.tomoki
	// 右手系にすると３角形頂点が反時計回りになるので描画されなくなるので注意
	// このコードは確認テストのために残す
//	projectionMatrix = DirectX::SimpleMath::Matrix::CreatePerspectiveFieldOfView(fieldOfView, aspectRatio, nearPlane, farPlane);

	Renderer::SetProjectionMatrix(&m_projmtx);
}