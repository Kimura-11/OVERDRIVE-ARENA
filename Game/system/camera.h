#pragma once

#include	"commontypes.h"
#include	"renderer.h"
#include	"CPolar3D.h"
#include	"../application.h"

class Camera {
protected:
	Vector3	m_position = Vector3(0.0f, 0.0f, 0.0f);	// カメラ位置

	Vector3		m_lookat{};				// 注視点
	Vector3		m_up = { 0,1,0 };		// アップベクトル			
	Matrix4x4	m_viewmtx{};			// ビュー変換行列
	Matrix4x4   m_projmtx{};			// プロジェクション行列
	float m_fov = 45.0f;				// 視野角(度)

public:
	virtual ~Camera(){}
	Camera() = default;

	Camera(Vector3 pos, Vector3 lookat,Vector3 up)
		:m_position(pos),m_lookat(lookat),m_up(up) {}

	virtual void Init();
	virtual void Dispose();
	virtual void Update();
	virtual void Draw();
	void SetPosition(const Vector3& position) { m_position = position; }
	void SetLookat(const Vector3& position) { m_lookat = position; }
	void SetUP(const Vector3& up) { m_up = up; }
	// FOV(度)。既存のカメラに影響が出ないよう、デフォルト値は元のハードコード値である45のままにしている。
	// 以下のDraw()は固定の定数ではなく、この値を読み取るようになっている。
	void SetFov(float degrees) { m_fov = degrees; }
	float GetFov() const { return m_fov; }

	void Draw2D() {
		Renderer::SetWorldViewProjection2D();
	}


	Matrix4x4 GetViewMatrix() const { return m_viewmtx; }
	Matrix4x4 GetProjMatrix() const { return m_projmtx; }

	Vector3 GetPosition() const{
		return m_position;
	}
	Vector3 GetLookat() const{
		return m_lookat;
	}
	Vector3 GetUP() const {
		return m_up;
	}
};