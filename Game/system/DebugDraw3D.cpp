#include "DebugDraw3D.h"

// Debug builds only (see DebugDraw3D.h). In Release this file is empty on purpose: nothing may reference these functions.
#ifdef _DEBUG

#include "imgui/imgui.h"
#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <vector>

namespace {
	Matrix4x4 g_viewProj = Matrix4x4::Identity;
	bool g_haveCamera = false;
	ImDrawList* g_list = nullptr;
	ImVec2 g_size(0.0f, 0.0f);

	ImU32 ToU32(const Color& c)
	{
		return ImGui::ColorConvertFloat4ToU32(ImVec4(c.x, c.y, c.z, c.w));
	}

	Vector4 ToClip(const Vector3& p)
	{
		return Vector4::Transform(Vector4(p.x, p.y, p.z, 1.0f), g_viewProj);
	}

	// Clip space -> screen pixels. Requires w > 0.
	ImVec2 ClipToScreen(const Vector4& c)
	{
		const float invW = 1.0f / c.w;
		const float nx = c.x * invW;
		const float ny = c.y * invW;
		return ImVec2((nx * 0.5f + 0.5f) * g_size.x, (1.0f - (ny * 0.5f + 0.5f)) * g_size.y);
	}

	// Direct3D clip space: the visible depth range starts at z = 0 (the near plane) and w > 0.
	bool InFront(const Vector4& c) { return c.w > 1.0e-5f && c.z >= 0.0f; }

	// Clip the segment A-B against the near plane. Returns false if nothing is left.
	bool ClipSegment(Vector4& a, Vector4& b)
	{
		const bool fa = InFront(a), fb = InFront(b);
		if (!fa && !fb) return false;
		if (fa && fb) return true;
		const float t = a.z / (a.z - b.z);	// where z crosses 0
		const Vector4 m(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t, a.z + (b.z - a.z) * t, a.w + (b.w - a.w) * t);
		if (!fa) a = m; else b = m;
		if (!(a.w > 1.0e-5f) || !(b.w > 1.0e-5f)) return false;
		return true;
	}
}

namespace DebugDraw3D {

	void SetCamera(const Matrix4x4& view, const Matrix4x4& proj)
	{
		g_viewProj = view * proj;
		g_haveCamera = true;
	}

	bool Begin(bool foreground)
	{
		if (!g_haveCamera) return false;
		g_list = foreground ? ImGui::GetForegroundDrawList() : ImGui::GetBackgroundDrawList();
		g_size = ImGui::GetIO().DisplaySize;
		return g_list != nullptr && g_size.x > 1.0f && g_size.y > 1.0f;
	}

	void End()
	{
		g_list = nullptr;
		g_haveCamera = false;	// ArenaScene::draw sets it again every frame; never draw with an old frame's matrices
	}

	bool WorldToScreen(const Vector3& p, Vector2& outScreen)
	{
		if (!g_list) return false;
		const Vector4 c = ToClip(p);
		if (!InFront(c)) return false;
		const ImVec2 s = ClipToScreen(c);
		outScreen = Vector2(s.x, s.y);
		return true;
	}

	void Line(const Vector3& a, const Vector3& b, const Color& color, float thickness)
	{
		if (!g_list) return;
		Vector4 ca = ToClip(a), cb = ToClip(b);
		if (!ClipSegment(ca, cb)) return;
		g_list->AddLine(ClipToScreen(ca), ClipToScreen(cb), ToU32(color), thickness);
	}

	void Polyline(const Vector3* points, int count, const Color& color, float thickness, bool closed)
	{
		if (!g_list || !points || count < 2) return;
		const int segs = closed ? count : count - 1;
		for (int i = 0; i < segs; ++i) {
			Line(points[i], points[(i + 1) % count], color, thickness);
		}
	}

	void FilledPolygon(const Vector3* points, int count, const Color& color)
	{
		if (!g_list || !points || count < 3) return;
		// Sutherland-Hodgman against the near plane (z >= 0) in clip space.
		std::vector<Vector4> in, out;
		in.reserve(static_cast<size_t>(count));
		for (int i = 0; i < count; ++i) in.push_back(ToClip(points[i]));
		for (size_t i = 0; i < in.size(); ++i) {
			const Vector4& cur = in[i];
			const Vector4& nxt = in[(i + 1) % in.size()];
			const bool fc = InFront(cur), fn = InFront(nxt);
			if (fc) out.push_back(cur);
			if (fc != fn) {
				const float t = cur.z / (cur.z - nxt.z);
				out.push_back(Vector4(cur.x + (nxt.x - cur.x) * t, cur.y + (nxt.y - cur.y) * t, 0.0f, cur.w + (nxt.w - cur.w) * t));
			}
		}
		if (out.size() < 3) return;
		std::vector<ImVec2> pts;
		pts.reserve(out.size());
		for (const Vector4& c : out) {
			if (!(c.w > 1.0e-5f)) return;
			pts.push_back(ClipToScreen(c));
		}
		// AddConvexPolyFilled expects one winding order; the screen-space area sign tells which one this is.
		float area = 0.0f;
		for (size_t i = 0; i < pts.size(); ++i) {
			const ImVec2& p = pts[i];
			const ImVec2& q = pts[(i + 1) % pts.size()];
			area += p.x * q.y - q.x * p.y;
		}
		if (area < 0.0f) { for (size_t i = 0; i < pts.size() / 2; ++i) std::swap(pts[i], pts[pts.size() - 1 - i]); }
		g_list->AddConvexPolyFilled(pts.data(), static_cast<int>(pts.size()), ToU32(color));
	}

	void FloorCircle(const Vector3& center, float radius, const Color& color, float thickness, bool filled, int segments)
	{
		if (!g_list || segments < 6 || radius <= 0.0f) return;
		std::vector<Vector3> pts(static_cast<size_t>(segments));
		for (int i = 0; i < segments; ++i) {
			const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(segments);
			pts[static_cast<size_t>(i)] = Vector3(center.x + std::sin(a) * radius, center.y, center.z + std::cos(a) * radius);
		}
		if (filled) FilledPolygon(pts.data(), segments, color);
		Polyline(pts.data(), segments, color, thickness, true);
	}

	void FloorArc(const Vector3& center, float radius, float a0, float a1, const Color& color, float thickness, int segments)
	{
		if (!g_list || segments < 1 || radius <= 0.0f) return;
		std::vector<Vector3> pts(static_cast<size_t>(segments) + 1);
		for (int i = 0; i <= segments; ++i) {
			const float a = a0 + (a1 - a0) * static_cast<float>(i) / static_cast<float>(segments);
			pts[static_cast<size_t>(i)] = Vector3(center.x + std::sin(a) * radius, center.y, center.z + std::cos(a) * radius);
		}
		Polyline(pts.data(), segments + 1, color, thickness, false);
	}

	void Dot(const Vector3& p, float pixelRadius, const Color& color)
	{
		if (!g_list) return;
		Vector2 s;
		if (!WorldToScreen(p, s)) return;
		g_list->AddCircleFilled(ImVec2(s.x, s.y), pixelRadius, ToU32(color), 12);
	}

	void Text(const Vector3& p, const char* text, const Color& color, Vector2 pixelOffset)
	{
		if (!g_list || !text || !text[0]) return;
		Vector2 s;
		if (!WorldToScreen(p, s)) return;
		const ImVec2 pos(s.x + pixelOffset.x, s.y + pixelOffset.y);
		const ImVec2 size = ImGui::CalcTextSize(text);
		const ImVec2 pad(4.0f, 2.0f);
		g_list->AddRectFilled(ImVec2(pos.x - pad.x, pos.y - pad.y), ImVec2(pos.x + size.x + pad.x, pos.y + size.y + pad.y), IM_COL32(0, 0, 0, 150), 3.0f);
		g_list->AddText(pos, ToU32(color), text);
	}

	void TextF(const Vector3& p, const Color& color, Vector2 pixelOffset, const char* format, ...)
	{
		char buf[512];
		va_list args;
		va_start(args, format);
		std::vsnprintf(buf, sizeof(buf), format, args);
		va_end(args);
		Text(p, buf, color, pixelOffset);
	}

} // namespace DebugDraw3D

#endif // _DEBUG
