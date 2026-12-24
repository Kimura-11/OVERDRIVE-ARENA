#include "ShaderCache.h"
#include <windows.h>
#include <bcrypt.h>
#include <d3dcompiler.h>
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
#include "renderer.h"
#include "dx11helper.h"

#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "bcrypt.lib")

namespace ShaderCache {

	namespace {
		using Microsoft::WRL::ComPtr;
		using Clock = std::chrono::steady_clock;

		// Which compile path the entry replaces (used only by the self-test to pick the reference compile).
		enum class Origin { Direct, Helper };

		struct Key {
			std::wstring path;
			std::string entry;
			std::string target;
			UINT flags = 0;
			bool operator<(const Key& o) const
			{
				if (path != o.path) return path < o.path;
				if (entry != o.entry) return entry < o.entry;
				if (target != o.target) return target < o.target;
				return flags < o.flags;
			}
		};

		struct Entry {
			ComPtr<ID3DBlob> blob;
			Origin origin = Origin::Direct;
			std::string narrowPath;		// the path as the helper path received it (helper entries only)
			long long hits = 0;
		};

		struct FileStamp {
			std::wstring name;
			unsigned long long writeTime = 0;
			unsigned long long size = 0;
			bool operator==(const FileStamp& o) const { return name == o.name && writeTime == o.writeTime && size == o.size; }
		};

		std::map<Key, Entry> g_entries;
		std::map<std::wstring, std::vector<FileStamp>> g_dirStamps;	// folder -> files seen when the cache was last valid
		Stats g_stats;

		double MsSince(Clock::time_point t0)
		{
			return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
		}

		std::wstring DirectoryOf(const std::wstring& path)
		{
			const size_t p = path.find_last_of(L"/\\");
			return (p == std::wstring::npos) ? std::wstring(L".") : path.substr(0, p);
		}

		std::vector<FileStamp> ReadFolderStamp(const std::wstring& dir)
		{
			std::vector<FileStamp> files;
			WIN32_FIND_DATAW fd{};
			HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
			if (h == INVALID_HANDLE_VALUE) {
				return files;
			}
			do {
				if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
					continue;
				}
				FileStamp s;
				s.name = fd.cFileName;
				s.writeTime = (static_cast<unsigned long long>(fd.ftLastWriteTime.dwHighDateTime) << 32) | fd.ftLastWriteTime.dwLowDateTime;
				s.size = (static_cast<unsigned long long>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
				files.push_back(s);
			} while (FindNextFileW(h, &fd));
			FindClose(h);
			// FindFirstFile order is not guaranteed; sort so the comparison is order independent.
			std::sort(files.begin(), files.end(), [](const FileStamp& a, const FileStamp& b) { return a.name < b.name; });
			return files;
		}

		// Checks the folder of `path`; if any file in it changed since last time, drops every remembered result.
		void ValidateFolder(const std::wstring& path)
		{
			const Clock::time_point t0 = Clock::now();
			const std::wstring dir = DirectoryOf(path);
			std::vector<FileStamp> now = ReadFolderStamp(dir);
			auto it = g_dirStamps.find(dir);
			if (it == g_dirStamps.end()) {
				g_dirStamps[dir] = std::move(now);
			} else if (!(it->second == now)) {
				if (!g_entries.empty()) {
					g_entries.clear();
					++g_stats.invalidations;
				}
				// Other folders' stamps are re-read on their next lookup; keep them, they still describe the (now empty) cache.
				it->second = std::move(now);
			}
			g_stats.stampMs += MsSince(t0);
		}

		std::wstring Widen(const char* s)
		{
			// Same conversion result as dx11helper's mbstowcs_s for the ASCII paths used here.
			if (!s) return std::wstring();
			const int n = MultiByteToWideChar(CP_ACP, 0, s, -1, nullptr, 0);
			if (n <= 0) return std::wstring();
			std::wstring w(static_cast<size_t>(n - 1), L'\0');
			MultiByteToWideChar(CP_ACP, 0, s, -1, &w[0], n);
			return w;
		}

		bool CompileImpl(const std::wstring& path, const char* entry, const char* target, UINT flags, Origin origin,
			const char* narrowPath, ComPtr<ID3DBlob>& out, ComPtr<ID3DBlob>* errors)
		{
			out.Reset();
			if (errors) errors->Reset();
			++g_stats.lookups;
			ValidateFolder(path);

			Key key{ path, entry ? entry : "", target ? target : "", flags };
			auto it = g_entries.find(key);
			if (it != g_entries.end()) {
				++it->second.hits;
				++g_stats.hits;
				out = it->second.blob;
				return true;
			}

			const Clock::time_point t0 = Clock::now();
			ComPtr<ID3DBlob> code;
			ComPtr<ID3DBlob> err;
			const HRESULT hr = D3DCompileFromFile(path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, entry, target,
				flags, 0, code.GetAddressOf(), err.GetAddressOf());
			g_stats.compileMs += MsSince(t0);
			if (errors) *errors = err;
			if (FAILED(hr) || !code) {
				++g_stats.failures;
				return false;		// failures are not remembered
			}
			++g_stats.compiles;
			Entry e;
			e.blob = code;
			e.origin = origin;
			if (narrowPath) e.narrowPath = narrowPath;
			g_entries[key] = e;
			out = code;
			return true;
		}

		std::string Sha16(const void* data, size_t size)
		{
			BCRYPT_ALG_HANDLE alg = nullptr;
			unsigned char hash[32] = {};
			bool ok = BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, nullptr, 0));
			if (ok) {
				ok = BCRYPT_SUCCESS(BCryptHash(alg, nullptr, 0, static_cast<PUCHAR>(const_cast<void*>(data)), static_cast<ULONG>(size), hash, sizeof(hash)));
				BCryptCloseAlgorithmProvider(alg, 0);
			}
			if (!ok) return "----------------";
			char s[17];
			for (int i = 0; i < 8; ++i) std::snprintf(s + i * 2, 3, "%02X", hash[i]);
			return std::string(s, 16);
		}

		// DXBC container: "DXBC", 16-byte checksum, version, total size, chunk count, then chunk offsets.
		// Compares every chunk except SPDB (debug info), ignoring the checksum. Returns false if either blob is not a valid container.
		bool SameExceptDebugInfo(const unsigned char* a, size_t na, const unsigned char* b, size_t nb)
		{
			auto chunks = [](const unsigned char* p, size_t n, std::vector<std::pair<std::string, std::pair<const unsigned char*, size_t>>>& out) {
				if (n < 32 || std::memcmp(p, "DXBC", 4) != 0) return false;
				unsigned int count = 0;
				std::memcpy(&count, p + 28, 4);
				if (32 + static_cast<size_t>(count) * 4 > n) return false;
				for (unsigned int i = 0; i < count; ++i) {
					unsigned int off = 0, size = 0;
					std::memcpy(&off, p + 32 + i * 4, 4);
					if (static_cast<size_t>(off) + 8 > n) return false;
					std::memcpy(&size, p + off + 4, 4);
					if (static_cast<size_t>(off) + 8 + size > n) return false;
					std::string fourcc(reinterpret_cast<const char*>(p + off), 4);
					if (fourcc == "SPDB") continue;
					out.push_back({ fourcc, { p + off + 8, size } });
				}
				return true;
			};
			std::vector<std::pair<std::string, std::pair<const unsigned char*, size_t>>> ca, cb;
			if (!chunks(a, na, ca) || !chunks(b, nb, cb) || ca.size() != cb.size()) return false;
			for (size_t i = 0; i < ca.size(); ++i) {
				if (ca[i].first != cb[i].first || ca[i].second.second != cb[i].second.second) return false;
				if (std::memcmp(ca[i].second.first, cb[i].second.first, ca[i].second.second) != 0) return false;
			}
			return true;
		}

		std::string NarrowForReport(const std::wstring& w)
		{
			std::string s;
			for (wchar_t c : w) s += (c < 128) ? static_cast<char>(c) : '?';
			return s;
		}

		const D3D11_INPUT_ELEMENT_DESC kCShaderLayout[] = {
			// Same 6 elements as CShader::Create (system/CShader.cpp).
			{ "POSITION",   0, DXGI_FORMAT_R32G32B32_FLOAT,    0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "NORMAL",     0, DXGI_FORMAT_R32G32B32_FLOAT,    0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "COLOR",      0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "TEXCOORD",   0, DXGI_FORMAT_R32G32_FLOAT,       0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "BONEINDEX",  0, DXGI_FORMAT_R32G32B32A32_SINT,  0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
			{ "BONEWEIGHT", 0, DXGI_FORMAT_R32G32B32A32_FLOAT, 0, D3D11_APPEND_ALIGNED_ELEMENT, D3D11_INPUT_PER_VERTEX_DATA, 0 },
		};
	}

	UINT LegacyHelperFlags()
	{
		// Must match CompileShaderFromFile in system/dx11helper.cpp.
		UINT flags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined( DEBUG ) || defined( _DEBUG )
		flags |= D3DCOMPILE_DEBUG;
#endif
		return flags;
	}

	bool Compile(const wchar_t* path, const char* entry, const char* target, UINT flags,
		ComPtr<ID3DBlob>& out, ComPtr<ID3DBlob>* errors)
	{
		return CompileImpl(path ? std::wstring(path) : std::wstring(), entry, target, flags, Origin::Direct, nullptr, out, errors);
	}

	bool Compile(const char* path, const char* entry, const char* target, UINT flags,
		ComPtr<ID3DBlob>& out, ComPtr<ID3DBlob>* errors)
	{
		return CompileImpl(Widen(path), entry, target, flags, Origin::Direct, nullptr, out, errors);
	}

	namespace {
		bool CompileHelper(const char* path, const char* entry, const char* target, ComPtr<ID3DBlob>& out)
		{
			return CompileImpl(Widen(path), entry, target, LegacyHelperFlags(), Origin::Helper, path, out, nullptr);
		}
	}

	bool CreateVertexShader(ID3D11Device* device, const char* path, const char* entry, const char* target,
		const D3D11_INPUT_ELEMENT_DESC* layout, unsigned int numElements,
		ID3D11VertexShader** ppVertexShader, ID3D11InputLayout** ppLayout)
	{
		if (!device || !ppVertexShader || !ppLayout) return false;
		ComPtr<ID3DBlob> code;
		if (!CompileHelper(path, entry, target, code)) return false;
		ComPtr<ID3D11VertexShader> vs;
		ComPtr<ID3D11InputLayout> il;
		if (FAILED(device->CreateVertexShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, vs.GetAddressOf()))) return false;
		if (FAILED(device->CreateInputLayout(layout, numElements, code->GetBufferPointer(), code->GetBufferSize(), il.GetAddressOf()))) return false;
		*ppVertexShader = vs.Detach();
		*ppLayout = il.Detach();
		return true;
	}

	bool CreatePixelShader(ID3D11Device* device, const char* path, const char* entry, const char* target,
		ID3D11PixelShader** ppPixelShader)
	{
		if (!device || !ppPixelShader) return false;
		ComPtr<ID3DBlob> code;
		if (!CompileHelper(path, entry, target, code)) return false;
		ComPtr<ID3D11PixelShader> ps;
		if (FAILED(device->CreatePixelShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, ps.GetAddressOf()))) return false;
		*ppPixelShader = ps.Detach();
		return true;
	}

	bool CreateGeometryShader(ID3D11Device* device, const char* path, const char* entry, const char* target,
		ID3D11GeometryShader** ppGeometryShader)
	{
		if (!device || !ppGeometryShader) return false;
		ComPtr<ID3DBlob> code;
		if (!CompileHelper(path, entry, target, code)) return false;
		ComPtr<ID3D11GeometryShader> gs;
		if (FAILED(device->CreateGeometryShader(code->GetBufferPointer(), code->GetBufferSize(), nullptr, gs.GetAddressOf()))) return false;
		*ppGeometryShader = gs.Detach();
		return true;
	}

	Stats GetStats()
	{
		Stats s = g_stats;
		s.entries = static_cast<int>(g_entries.size());
		s.bytes = 0;
		for (const auto& kv : g_entries) s.bytes += kv.second.blob->GetBufferSize();
		return s;
	}

	std::string StatusText()
	{
		const Stats s = GetStats();
		char buf[512];
		std::snprintf(buf, sizeof(buf),
			"OK entries=%d lookups=%lld hits=%lld compiles=%lld failures=%lld invalidations=%lld compile_ms=%.2f stamp_ms=%.3f bytes=%zu flags_helper=0x%X",
			s.entries, s.lookups, s.hits, s.compiles, s.failures, s.invalidations, s.compileMs, s.stampMs, s.bytes, LegacyHelperFlags());
		std::string text = buf;
		int i = 0;
		for (const auto& kv : g_entries) {
			const ID3DBlob* b = kv.second.blob.Get();
			char e[512];
			std::snprintf(e, sizeof(e), " e%d=%s:%s:0x%X:%zu:%s:%lld:%s", i++,
				NarrowForReport(kv.first.path).c_str(), kv.first.target.c_str(), kv.first.flags,
				const_cast<ID3DBlob*>(b)->GetBufferSize(),
				Sha16(const_cast<ID3DBlob*>(b)->GetBufferPointer(), const_cast<ID3DBlob*>(b)->GetBufferSize()).c_str(),
				kv.second.hits, kv.second.origin == Origin::Helper ? "helper" : "direct");
			text += e;
		}
		return text;
	}

	std::string SelfTestText()
	{
		int checked = 0, same = 0, fail = 0;
		std::string bad;
		for (const auto& kv : g_entries) {
			const Key& k = kv.first;
			const Entry& e = kv.second;
			++checked;
			// First a dialog-free compile with the same arguments (if the file no longer compiles, do not call the helper path,
			// which would show a message box).
			ComPtr<ID3DBlob> fresh;
			ComPtr<ID3DBlob> err;
			HRESULT hr = D3DCompileFromFile(k.path.c_str(), nullptr, D3D_COMPILE_STANDARD_FILE_INCLUDE, k.entry.c_str(), k.target.c_str(),
				k.flags, 0, fresh.GetAddressOf(), err.GetAddressOf());
			if (FAILED(hr) || !fresh) {
				++fail;
				bad += " fail:" + NarrowForReport(k.path) + ":" + k.target;
				continue;
			}
			ComPtr<ID3DBlob> reference = fresh;
			if (e.origin == Origin::Helper) {
				// The reference is the original path itself (dx11helper's CompileShaderFromFile), so a flag mismatch would show up here.
				reference.Reset();
				hr = CompileShaderFromFile(e.narrowPath.c_str(), k.entry.c_str(), k.target.c_str(), reference.GetAddressOf());
				if (FAILED(hr) || !reference) {
					++fail;
					bad += " fail_helper:" + NarrowForReport(k.path) + ":" + k.target;
					continue;
				}
			}
			const unsigned char* a = static_cast<const unsigned char*>(e.blob->GetBufferPointer());
			const unsigned char* b = static_cast<const unsigned char*>(reference->GetBufferPointer());
			const size_t na = e.blob->GetBufferSize();
			const size_t nb = reference->GetBufferSize();
			bool ok;
			if (k.flags & D3DCOMPILE_DEBUG) {
				ok = SameExceptDebugInfo(a, na, b, nb);
			} else {
				ok = (na == nb) && std::memcmp(a, b, na) == 0;
			}
			if (ok) {
				++same;
			} else {
				bad += " diff:" + NarrowForReport(k.path) + ":" + k.target;
			}
		}
		char buf[160];
		std::snprintf(buf, sizeof(buf), "OK checked=%d same=%d diff=%d fail=%d", checked, same, checked - same - fail, fail);
		return std::string(buf) + (bad.empty() ? std::string(" bad=none") : (" bad=" + bad.substr(1)));
	}

	void Clear()
	{
		g_entries.clear();
		g_dirStamps.clear();
	}
}

void CachedShader::Create(std::string vs, std::string ps, std::string gs)
{
	m_vs.Reset();
	m_ps.Reset();
	m_layout.Reset();
	m_gs.Reset();
	m_useLegacy = false;

	ID3D11Device* device = Renderer::GetDevice();
	bool ok = ShaderCache::CreateVertexShader(device, vs.c_str(), "main", "vs_5_0",
		ShaderCache::kCShaderLayout, static_cast<unsigned int>(ARRAYSIZE(ShaderCache::kCShaderLayout)),
		m_vs.GetAddressOf(), m_layout.GetAddressOf());
	ok = ok && ShaderCache::CreatePixelShader(device, ps.c_str(), "main", "ps_5_0", m_ps.GetAddressOf());
	if (ok && gs != "") {
		ok = ShaderCache::CreateGeometryShader(device, gs.c_str(), "main", "gs_5_0", m_gs.GetAddressOf());
	}
	if (!ok) {
		// Fall back to the original path so its message boxes, their count and the resulting state are exactly as before.
		m_vs.Reset();
		m_ps.Reset();
		m_layout.Reset();
		m_gs.Reset();
		m_legacy.Create(vs, ps, gs);
		m_useLegacy = true;
	}
}

void CachedShader::SetGPU()
{
	if (m_useLegacy) {
		m_legacy.SetGPU();
		return;
	}
	ID3D11DeviceContext* devicecontext = Renderer::GetDeviceContext();
	devicecontext->VSSetShader(m_vs.Get(), nullptr, 0);
	devicecontext->PSSetShader(m_ps.Get(), nullptr, 0);
	devicecontext->GSSetShader(m_gs.Get(), nullptr, 0);
	devicecontext->IASetInputLayout(m_layout.Get());
}
