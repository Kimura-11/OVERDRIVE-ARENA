#pragma once
//==============================================================================
// DebugDraw3D.h
//
//   Debug-build-only drawing of 3D lines, floor shapes and text at world positions (for explaining how the assists decide).
//   Everything is drawn on ImGui's draw list in screen space: the world points are projected with the camera's own view / projection
//   matrices (Camera::GetViewMatrix / GetProjMatrix, set every frame by ArenaScene::draw through SetCamera).
//   There is NO depth test: lines and text are visible through the car, the ball and the walls (accepted for explanation use).
//   Segments are clipped against the camera's near plane, so shapes that reach behind the camera do not smear across the screen.
//
//   [Where it can be called]
//     Only between Begin() and End(), and only inside the ImGui frame (a function registered with DebugUI::RedistDebugFunction).
//     The F1 key hides everything registered there, so it hides these too.
//   [Debug only]
//     The implementation (DebugDraw3D.cpp) exists only in Debug builds (#ifdef _DEBUG). The callers (ArenaScene, AssistSystem and
//     the assists' DrawDebugOverlay) are also inside #ifdef _DEBUG, so a Release build contains none of it.
//   [Colors] SimpleMath Color (r, g, b, a). Thickness is in pixels.
//==============================================================================
#include "CommonTypes.h"

namespace DebugDraw3D {

	// ArenaScene::draw, every frame, after Camera::Draw(): the matrices of the camera that drew this frame.
	void SetCamera(const Matrix4x4& view, const Matrix4x4& proj);

	// Start / end the drawing for this frame. Begin returns false if no camera was set (nothing may be drawn then).
	// foreground: true = in front of every ImGui window, false = behind the windows (default; the panels stay readable).
	bool Begin(bool foreground = false);
	void End();

	// World point -> screen pixel (ImGui coordinates). false if the point is behind the near plane.
	bool WorldToScreen(const Vector3& p, Vector2& outScreen);

	void Line(const Vector3& a, const Vector3& b, const Color& color, float thickness = 1.5f);
	void Polyline(const Vector3* points, int count, const Color& color, float thickness = 1.5f, bool closed = false);
	// Filled convex polygon (clipped against the near plane). For a floor shape pass points on the floor.
	void FilledPolygon(const Vector3* points, int count, const Color& color);
	// A circle lying flat at height y (center.y is used). segments: number of straight pieces.
	void FloorCircle(const Vector3& center, float radius, const Color& color, float thickness = 1.5f, bool filled = false, int segments = 40);
	// An arc lying flat at center.y, from angle a0 to a1 [rad] measured around +y from the +z axis toward +x (so yaw 0 = +z).
	void FloorArc(const Vector3& center, float radius, float a0, float a1, const Color& color, float thickness = 1.5f, int segments = 32);
	// A filled dot of the given pixel radius.
	void Dot(const Vector3& p, float pixelRadius, const Color& color);
	// Text at a world position (ASCII). pixelOffset moves it on the screen. A dark translucent box is drawn behind it for readability.
	// '\n' starts a new line. Nothing is drawn if the position is behind the camera.
	void Text(const Vector3& p, const char* text, const Color& color, Vector2 pixelOffset = Vector2(0.0f, 0.0f));
	// printf-style helper for Text.
	void TextF(const Vector3& p, const Color& color, Vector2 pixelOffset, const char* format, ...);

} // namespace DebugDraw3D
