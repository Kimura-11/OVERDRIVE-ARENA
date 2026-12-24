#include "BallOcclusion.h"
#include "renderer.h"
#include "ShaderCache.h"
#include "GpuProfiler.h"
#include "Logger.h"
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <chrono>
#include <cmath>

using Microsoft::WRL::ComPtr;

namespace BallOcclusion {
namespace {

	constexpr int kRing = 4;				// クエリの組の輪(GPU が遅れても、これ以上は積まない=待たない)
	constexpr int kDiscSegments = 16;		// 円盤の角の数(三角形の扇)
	constexpr int kVertexCount = kDiscSegments * 3;
	constexpr float kSurfaceGap = 0.03f;	// 円盤をボールの表面より手前に置く距離[m](ボール自身の奥行きに隠れないため)
	constexpr float kMinDiscPixels = 2.0f;	// 円盤の半径の下限(実際の画面の px。遠いボールでも数えられるサンプルを残す)
	constexpr double kMaxResultAge = 0.25;	// これより古い結果は「分からない」

	using Clock = std::chrono::steady_clock;

	struct Slot {
		ComPtr<ID3D11Query> passed;
		ComPtr<ID3D11Query> total;
		bool busy = false;
		unsigned generation = 0;
		Clock::time_point issuedAt;
	};

	struct State {
		bool fault = false;
		Stats stats;
		ComPtr<ID3D11VertexShader> vs;
		ComPtr<ID3D11InputLayout> layout;
		ComPtr<ID3D11Buffer> vb;
		ComPtr<ID3D11DepthStencilState> depthTest;		// LESS_EQUAL・書き込みなし
		ComPtr<ID3D11DepthStencilState> depthAlways;	// ALWAYS・書き込みなし
		ComPtr<ID3D11BlendState> noColor;				// 色を書かない
		ComPtr<ID3D11RasterizerState> raster;			// 裏も描く
		Slot slots[kRing];
		int nextSlot = 0;
		unsigned generation = 1;
		bool haveResult = false;
		Result last;
		Clock::time_point lastAt;
	};

	State g;

	bool Create()
	{
		if (g.stats.created || g.stats.failed) {
			return g.stats.created;
		}
		ID3D11Device* device = Renderer::GetDevice();
		if (!device) {
			return false;	// 窓が無い(ヘッドレス)。作らないし失敗にもしない
		}
		ComPtr<ID3DBlob> code;
		ComPtr<ID3DBlob> errors;
		const bool compiled = ShaderCache::Compile(L"shader/ballOcclusionVS.hlsl", "main", "vs_5_0", D3DCOMPILE_ENABLE_STRICTNESS, code, &errors);
		bool ok = compiled && SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, g.vs.GetAddressOf()));
		if (ok) {
			const D3D11_INPUT_ELEMENT_DESC desc[] = {
				{ "POSITION", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, 0, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			};
			ok = SUCCEEDED(device->CreateInputLayout(desc, 1, code->GetBufferPointer(), code->GetBufferSize(), g.layout.GetAddressOf()));
		}
		if (ok) {
			D3D11_BUFFER_DESC bd = {};
			bd.ByteWidth = sizeof(float) * 4 * kVertexCount;
			bd.Usage = D3D11_USAGE_DYNAMIC;
			bd.BindFlags = D3D11_BIND_VERTEX_BUFFER;
			bd.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
			ok = SUCCEEDED(device->CreateBuffer(&bd, nullptr, g.vb.GetAddressOf()));
		}
		if (ok) {
			D3D11_DEPTH_STENCIL_DESC dd = {};
			dd.DepthEnable = TRUE;
			dd.DepthWriteMask = D3D11_DEPTH_WRITE_MASK_ZERO;
			dd.DepthFunc = D3D11_COMPARISON_LESS_EQUAL;
			ok = SUCCEEDED(device->CreateDepthStencilState(&dd, g.depthTest.GetAddressOf()));
			dd.DepthFunc = D3D11_COMPARISON_ALWAYS;
			ok = ok && SUCCEEDED(device->CreateDepthStencilState(&dd, g.depthAlways.GetAddressOf()));
		}
		if (ok) {
			D3D11_BLEND_DESC bl = {};
			bl.RenderTarget[0].BlendEnable = FALSE;
			bl.RenderTarget[0].RenderTargetWriteMask = 0;
			ok = SUCCEEDED(device->CreateBlendState(&bl, g.noColor.GetAddressOf()));
		}
		if (ok) {
			D3D11_RASTERIZER_DESC rd = {};
			rd.FillMode = D3D11_FILL_SOLID;
			rd.CullMode = D3D11_CULL_NONE;
			rd.DepthClipEnable = TRUE;
			rd.MultisampleEnable = TRUE;
			ok = SUCCEEDED(device->CreateRasterizerState(&rd, g.raster.GetAddressOf()));
		}
		if (ok) {
			D3D11_QUERY_DESC qd = {};
			qd.Query = D3D11_QUERY_OCCLUSION;
			for (Slot& s : g.slots) {
				ok = ok && SUCCEEDED(device->CreateQuery(&qd, s.passed.GetAddressOf()));
				ok = ok && SUCCEEDED(device->CreateQuery(&qd, s.total.GetAddressOf()));
			}
		}
		if (!ok) {
			LOG_WARN("BallOcclusion", "could not create the ball occlusion test (shader/ballOcclusionVS.hlsl or the queries)%s%s; the ball outline stays off",
				errors ? ": " : "", errors ? static_cast<const char*>(errors->GetBufferPointer()) : "");
			Release();
			g.stats.failed = true;
			return false;
		}
		g.stats.created = true;
		return true;
	}

	bool ToClip(const Matrix4x4& m, const Vector3& p, float out[4])
	{
		out[0] = p.x * m._11 + p.y * m._21 + p.z * m._31 + m._41;
		out[1] = p.x * m._12 + p.y * m._22 + p.z * m._32 + m._42;
		out[2] = p.x * m._13 + p.y * m._23 + p.z * m._33 + m._43;
		out[3] = p.x * m._14 + p.y * m._24 + p.z * m._34 + m._44;
		return out[3] > 1.0e-4f;
	}

	void DropAll()
	{
		++g.generation;
		g.haveResult = false;
	}
}

void Poll()
{
	if (!g.stats.created) {
		return;
	}
	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	int pending = 0;
	for (Slot& s : g.slots) {
		if (!s.busy) {
			continue;
		}
		UINT64 passed = 0;
		UINT64 total = 0;
		const HRESULT hp = ctx->GetData(s.passed.Get(), &passed, sizeof(passed), D3D11_ASYNC_GETDATA_DONOTFLUSH);
		const HRESULT ht = ctx->GetData(s.total.Get(), &total, sizeof(total), D3D11_ASYNC_GETDATA_DONOTFLUSH);
		if (hp == S_OK && ht == S_OK) {
			s.busy = false;
			if (s.generation != g.generation || (g.haveResult && s.issuedAt < g.lastAt)) {
				++g.stats.dropped;
				continue;
			}
			Result r;
			r.passed = passed;
			r.total = total;
			r.valid = total > 0;
			r.visibleFraction = total > 0 ? std::clamp(static_cast<float>(static_cast<double>(passed) / static_cast<double>(total)), 0.0f, 1.0f) : 1.0f;
			g.last = r;
			g.lastAt = s.issuedAt;
			g.haveResult = true;
			++g.stats.resolved;
		} else if (FAILED(hp) || FAILED(ht)) {
			s.busy = false;	// 読めない(デバイスの異常など)。捨てて次へ
			++g.stats.dropped;
		} else {
			++pending;
		}
	}
	g.stats.pending = pending;
}

void Issue(bool ballVisible, const Matrix4x4& viewProj, const Vector3& cameraPos, float projScaleY, float viewportHeight,
	const Vector3& ballPos, float ballRadius, float rangeRatio)
{
	if (g.fault) {
		return;
	}
	const Vector3 toBall = ballPos - cameraPos;
	const float d = toBall.Length();
	if (!ballVisible || ballRadius <= 0.0f || d <= ballRadius + kSurfaceGap + 0.2f) {
		++g.stats.skippedNoBall;
		DropAll();
		return;
	}
	float centreClip[4];
	if (!ToClip(viewProj, ballPos, centreClip) || std::fabs(centreClip[0]) > centreClip[3] || std::fabs(centreClip[1]) > centreClip[3]) {
		++g.stats.skippedNoBall;	// カメラの後ろ・中心が画面の外(輪郭も出さない)
		DropAll();
		return;
	}
	if (!Create()) {
		return;
	}
	Slot* slot = nullptr;
	for (int i = 0; i < kRing; ++i) {
		Slot& s = g.slots[(g.nextSlot + i) % kRing];
		if (!s.busy) {
			slot = &s;
			g.nextSlot = (g.nextSlot + i + 1) % kRing;
			break;
		}
	}
	if (!slot) {
		++g.stats.skippedBusy;
		return;
	}

	// 円盤: ボールの表面より kSurfaceGap 手前、視線に垂直。半径はボールの半径×範囲の割合(画面で kMinDiscPixels px 以上)。
	const Vector3 dir = toBall / d;
	const Vector3 discCentre = ballPos - dir * (ballRadius + kSurfaceGap);
	const float discDist = std::max(d - ballRadius - kSurfaceGap, 0.05f);
	const float worldPerPixel = (viewportHeight > 1.0f && projScaleY > 1.0e-4f) ? 2.0f * discDist / (projScaleY * viewportHeight) : 0.0f;
	const float discRadius = std::max(ballRadius * std::clamp(rangeRatio, 0.02f, 1.0f), worldPerPixel * kMinDiscPixels);
	g.stats.lastDiscPixels = worldPerPixel > 0.0f ? discRadius / worldPerPixel : 0.0f;
	Vector3 u = Vector3::UnitY - dir * dir.Dot(Vector3::UnitY);
	if (u.LengthSquared() < 1.0e-6f) {
		u = Vector3::UnitX - dir * dir.Dot(Vector3::UnitX);
	}
	u.Normalize();
	Vector3 v = dir.Cross(u);
	v.Normalize();

	float verts[kVertexCount][4];
	float centre[4];
	ToClip(viewProj, discCentre, centre);
	float prev[4];
	{
		ToClip(viewProj, discCentre + u * discRadius, prev);
	}
	for (int i = 0; i < kDiscSegments; ++i) {
		const float a = 6.2831853f * static_cast<float>(i + 1) / static_cast<float>(kDiscSegments);
		float next[4];
		ToClip(viewProj, discCentre + (u * std::cos(a) + v * std::sin(a)) * discRadius, next);
		for (int k = 0; k < 4; ++k) {
			verts[i * 3 + 0][k] = centre[k];
			verts[i * 3 + 1][k] = prev[k];
			verts[i * 3 + 2][k] = next[k];
			prev[k] = next[k];
		}
	}

	ID3D11DeviceContext* ctx = Renderer::GetDeviceContext();
	D3D11_MAPPED_SUBRESOURCE mapped = {};
	if (FAILED(ctx->Map(g.vb.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped))) {
		return;
	}
	std::memcpy(mapped.pData, verts, sizeof(verts));
	ctx->Unmap(g.vb.Get(), 0);

	// 今の状態を覚える(終わったら全部戻す)。
	D3D11_PRIMITIVE_TOPOLOGY oldTopo = D3D11_PRIMITIVE_TOPOLOGY_UNDEFINED;
	ctx->IAGetPrimitiveTopology(&oldTopo);
	ComPtr<ID3D11InputLayout> oldLayout;
	ctx->IAGetInputLayout(oldLayout.GetAddressOf());
	ComPtr<ID3D11Buffer> oldVb;
	UINT oldStride = 0, oldOffset = 0;
	ctx->IAGetVertexBuffers(0, 1, oldVb.GetAddressOf(), &oldStride, &oldOffset);
	ComPtr<ID3D11VertexShader> oldVs;
	ctx->VSGetShader(oldVs.GetAddressOf(), nullptr, nullptr);
	ComPtr<ID3D11PixelShader> oldPs;
	ctx->PSGetShader(oldPs.GetAddressOf(), nullptr, nullptr);
	ComPtr<ID3D11GeometryShader> oldGs;
	ctx->GSGetShader(oldGs.GetAddressOf(), nullptr, nullptr);
	ComPtr<ID3D11BlendState> oldBlend;
	float oldFactor[4] = {};
	UINT oldMask = 0;
	ctx->OMGetBlendState(oldBlend.GetAddressOf(), oldFactor, &oldMask);
	ComPtr<ID3D11DepthStencilState> oldDepth;
	UINT oldRef = 0;
	ctx->OMGetDepthStencilState(oldDepth.GetAddressOf(), &oldRef);
	ComPtr<ID3D11RasterizerState> oldRaster;
	ctx->RSGetState(oldRaster.GetAddressOf());

	GpuProfiler::Begin(GpuProfiler::BallOcclusion);
	const UINT stride = sizeof(float) * 4;
	const UINT offset = 0;
	ID3D11Buffer* vb = g.vb.Get();
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	ctx->IASetInputLayout(g.layout.Get());
	ctx->IASetVertexBuffers(0, 1, &vb, &stride, &offset);
	ctx->VSSetShader(g.vs.Get(), nullptr, 0);
	ctx->PSSetShader(nullptr, nullptr, 0);
	ctx->GSSetShader(nullptr, nullptr, 0);
	const float zero[4] = {};
	ctx->OMSetBlendState(g.noColor.Get(), zero, 0xFFFFFFFF);
	ctx->RSSetState(g.raster.Get());

	ctx->OMSetDepthStencilState(g.depthTest.Get(), 0);
	ctx->Begin(slot->passed.Get());
	ctx->Draw(kVertexCount, 0);
	ctx->End(slot->passed.Get());
	ctx->OMSetDepthStencilState(g.depthAlways.Get(), 0);
	ctx->Begin(slot->total.Get());
	ctx->Draw(kVertexCount, 0);
	ctx->End(slot->total.Get());
	GpuProfiler::End(GpuProfiler::BallOcclusion);

	ctx->IASetPrimitiveTopology(oldTopo);
	ctx->IASetInputLayout(oldLayout.Get());
	ID3D11Buffer* ovb = oldVb.Get();
	ctx->IASetVertexBuffers(0, 1, &ovb, &oldStride, &oldOffset);
	ctx->VSSetShader(oldVs.Get(), nullptr, 0);
	ctx->PSSetShader(oldPs.Get(), nullptr, 0);
	ctx->GSSetShader(oldGs.Get(), nullptr, 0);
	ctx->OMSetBlendState(oldBlend.Get(), oldFactor, oldMask);
	ctx->OMSetDepthStencilState(oldDepth.Get(), oldRef);
	ctx->RSSetState(oldRaster.Get());

	slot->busy = true;
	slot->generation = g.generation;
	slot->issuedAt = Clock::now();
	++g.stats.issued;
}

Result Latest()
{
	if (g.fault || !g.stats.created || !g.haveResult) {
		return Result();
	}
	Result r = g.last;
	r.ageSeconds = std::chrono::duration<double>(Clock::now() - g.lastAt).count();
	if (r.ageSeconds > kMaxResultAge) {
		r.valid = false;
	}
	return r;
}

const Stats& GetStats()
{
	return g.stats;
}

void ResetResults()
{
	DropAll();
}

void Release()
{
	g.vs.Reset();
	g.layout.Reset();
	g.vb.Reset();
	g.depthTest.Reset();
	g.depthAlways.Reset();
	g.noColor.Reset();
	g.raster.Reset();
	for (Slot& s : g.slots) {
		s.passed.Reset();
		s.total.Reset();
		s.busy = false;
	}
	g.stats.created = false;
	g.stats.pending = 0;
	DropAll();
}

void SetFaultUnavailable(bool on)
{
	g.fault = on;
	if (on) {
		DropAll();
	}
}

bool FaultUnavailable()
{
	return g.fault;
}

} // namespace BallOcclusion
