// GPU timer (Debug tool, off by default): see GpuProfiler.h.
#include "GpuProfiler.h"
#include <algorithm>
#include <cstdio>
#include <vector>
#include <wrl/client.h>

namespace GpuProfiler {

	namespace {
		constexpr int kSlots = 6;
		constexpr int kMaxPairs = 128;
		constexpr size_t kMaxSamples = 20000;
		const char* const kNames[Count] = { "scene", "glow", "bloom", "shadow", "ballocc" };

		struct Pair {
			int section = 0;
			Microsoft::WRL::ComPtr<ID3D11Query> begin;
			Microsoft::WRL::ComPtr<ID3D11Query> end;
		};
		struct Slot {
			Microsoft::WRL::ComPtr<ID3D11Query> disjoint;
			Pair pairs[kMaxPairs];
			int used = 0;
			int open[Count] = {};	// index+1 of the pair whose End is pending, per section
			bool pending = false;
		};

		bool g_enabled = false;
		bool g_inFrame = false;
		ID3D11DeviceContext* g_ctx = nullptr;
		ID3D11Device* g_device = nullptr;
		Slot g_slots[kSlots];
		int g_current = 0;
		std::vector<float> g_samples[Count];	// per frame totals [ms] (0 when a section did not run)
		size_t g_glowFrames = 0;

		bool EnsureQuery(ID3D11Device* device, Microsoft::WRL::ComPtr<ID3D11Query>& q, D3D11_QUERY type)
		{
			if (q) return true;
			D3D11_QUERY_DESC d{};
			d.Query = type;
			return SUCCEEDED(device->CreateQuery(&d, q.GetAddressOf()));
		}

		void Collect(Slot& s)
		{
			if (!s.pending || !g_ctx) return;
			D3D11_QUERY_DATA_TIMESTAMP_DISJOINT dj{};
			if (g_ctx->GetData(s.disjoint.Get(), &dj, sizeof(dj), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) return;
			double total[Count] = {};
			bool ok = !dj.Disjoint && dj.Frequency > 0;
			for (int i = 0; ok && i < s.used; ++i) {
				UINT64 t0 = 0, t1 = 0;
				if (g_ctx->GetData(s.pairs[i].begin.Get(), &t0, sizeof(t0), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK ||
					g_ctx->GetData(s.pairs[i].end.Get(), &t1, sizeof(t1), D3D11_ASYNC_GETDATA_DONOTFLUSH) != S_OK) {
					return;	// not ready yet; try again next frame
				}
				if (t1 >= t0) total[s.pairs[i].section] += static_cast<double>(t1 - t0) * 1000.0 / static_cast<double>(dj.Frequency);
			}
			s.pending = false;
			if (!ok) return;
			for (int k = 0; k < Count; ++k) {
				if (g_samples[k].size() < kMaxSamples) g_samples[k].push_back(static_cast<float>(total[k]));
			}
			if (total[Glow] > 0.0 || total[Bloom] > 0.0) ++g_glowFrames;
		}
	}

	void SetEnabled(bool enabled)
	{
		g_enabled = enabled;
		if (!enabled) g_inFrame = false;
	}

	bool IsEnabled()
	{
		return g_enabled;
	}

	void Reset()
	{
		for (auto& v : g_samples) v.clear();
		g_glowFrames = 0;
	}

	void FrameBegin(ID3D11Device* device, ID3D11DeviceContext* context)
	{
		g_inFrame = false;
		if (!g_enabled || !device || !context) return;
		g_device = device;
		g_ctx = context;
		for (Slot& s : g_slots) Collect(s);
		g_current = (g_current + 1) % kSlots;
		Slot& s = g_slots[g_current];
		s.pending = false;	// overwrite a slot that never became ready (dropped)
		s.used = 0;
		for (int& o : s.open) o = 0;
		if (!EnsureQuery(device, s.disjoint, D3D11_QUERY_TIMESTAMP_DISJOINT)) return;
		context->Begin(s.disjoint.Get());
		g_inFrame = true;
	}

	void FrameEnd()
	{
		if (!g_inFrame) return;
		Slot& s = g_slots[g_current];
		g_ctx->End(s.disjoint.Get());
		s.pending = true;
		g_inFrame = false;
	}

	void Begin(Section sec)
	{
		if (!g_inFrame) return;
		Slot& s = g_slots[g_current];
		if (s.used >= kMaxPairs || s.open[sec] != 0) return;
		Pair& p = s.pairs[s.used];
		if (!EnsureQuery(g_device, p.begin, D3D11_QUERY_TIMESTAMP) || !EnsureQuery(g_device, p.end, D3D11_QUERY_TIMESTAMP)) return;
		p.section = sec;
		g_ctx->End(p.begin.Get());
		s.open[sec] = s.used + 1;
		++s.used;
	}

	void End(Section sec)
	{
		if (!g_inFrame) return;
		Slot& s = g_slots[g_current];
		const int idx = s.open[sec] - 1;
		if (idx < 0) return;
		g_ctx->End(s.pairs[idx].end.Get());
		s.open[sec] = 0;
	}

	std::string Report()
	{
		std::string out;
		char buf[256];
		std::snprintf(buf, sizeof(buf), "frames=%zu glow_frames=%zu", g_samples[Scene].size(), g_glowFrames);
		out += buf;
		for (int k = 0; k < Count; ++k) {
			std::vector<float> v = g_samples[k];
			double avg = 0.0, p95 = 0.0, mx = 0.0, p50 = 0.0;
			if (!v.empty()) {
				for (float f : v) avg += f;
				avg /= static_cast<double>(v.size());
				std::sort(v.begin(), v.end());
				p95 = v[std::min(v.size() - 1, static_cast<size_t>(v.size() * 0.95))];
				p50 = v[std::min(v.size() - 1, static_cast<size_t>(v.size() * 0.50))];
				mx = v.back();
			}
			// p50 (2026-11-26) is appended after the older keys so readers of avg/p95/max are unchanged.
			std::snprintf(buf, sizeof(buf), " %s_avg=%.4f %s_p95=%.4f %s_max=%.4f %s_p50=%.4f", kNames[k], avg, kNames[k], p95, kNames[k], mx, kNames[k], p50);
			out += buf;
		}
		return out;
	}

} // namespace GpuProfiler
