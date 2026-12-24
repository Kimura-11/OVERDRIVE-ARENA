#include "MipTexture.h"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <vector>
#include "renderer.h"
#include "stb_image.h"

namespace {
	// アルファ0の画素のRGBを、近い不透明側の色で埋める。左右に走査して(各行で、左側と右側の最寄りの有効画素のうち近い方)、
	// 行に有効な画素が無かった画素は、上下に走査して埋める。見た目の画素(アルファ>0)と、アルファの値は変えない。
	void BleedTransparentColors(unsigned char* px, int w, int h)
	{
		std::vector<unsigned char> filled(static_cast<size_t>(w) * h, 0);	// 1=色が確定している
		for (size_t i = 0; i < filled.size(); ++i) {
			filled[i] = (px[i * 4 + 3] > 0) ? 1 : 0;
		}
		// 横: 各行で、最寄りの有効画素の色(左右の近い方)
		std::vector<int> nearestL(w), nearestR(w);
		for (int y = 0; y < h; ++y) {
			int last = -1;
			for (int x = 0; x < w; ++x) {
				if (filled[static_cast<size_t>(y) * w + x]) last = x;
				nearestL[x] = last;
			}
			last = -1;
			for (int x = w - 1; x >= 0; --x) {
				if (filled[static_cast<size_t>(y) * w + x]) last = x;
				nearestR[x] = last;
			}
			for (int x = 0; x < w; ++x) {
				const size_t idx = static_cast<size_t>(y) * w + x;
				if (filled[idx]) continue;
				int src = -1;
				if (nearestL[x] >= 0 && nearestR[x] >= 0) src = (x - nearestL[x] <= nearestR[x] - x) ? nearestL[x] : nearestR[x];
				else if (nearestL[x] >= 0) src = nearestL[x];
				else if (nearestR[x] >= 0) src = nearestR[x];
				if (src >= 0) {
					const size_t s = static_cast<size_t>(y) * w + src;
					px[idx * 4 + 0] = px[s * 4 + 0];
					px[idx * 4 + 1] = px[s * 4 + 1];
					px[idx * 4 + 2] = px[s * 4 + 2];
				}
			}
		}
		// 縦: 横の走査で色が付かなかった行(有効な画素が1つも無い行)を、最寄りの色が付いた行から埋める
		std::vector<unsigned char> rowHas(h, 0);	// その行に、アルファ>0の画素が1つでもあったか
		for (int y = 0; y < h; ++y) {
			for (int x = 0; x < w; ++x) {
				if (px[(static_cast<size_t>(y) * w + x) * 4 + 3] > 0) { rowHas[y] = 1; break; }
			}
		}
		int up = -1;
		std::vector<int> nearestU(h), nearestD(h);
		for (int y = 0; y < h; ++y) { if (rowHas[y]) up = y; nearestU[y] = up; }
		up = -1;
		for (int y = h - 1; y >= 0; --y) { if (rowHas[y]) up = y; nearestD[y] = up; }
		for (int y = 0; y < h; ++y) {
			if (rowHas[y]) continue;
			int src = -1;
			if (nearestU[y] >= 0 && nearestD[y] >= 0) src = (y - nearestU[y] <= nearestD[y] - y) ? nearestU[y] : nearestD[y];
			else if (nearestU[y] >= 0) src = nearestU[y];
			else if (nearestD[y] >= 0) src = nearestD[y];
			if (src < 0) continue;
			std::copy(px + static_cast<size_t>(src) * w * 4, px + static_cast<size_t>(src + 1) * w * 4, px + static_cast<size_t>(y) * w * 4);
			for (int x = 0; x < w; ++x) {	// コピーしたアルファは0に戻す(色だけ借りる)
				px[(static_cast<size_t>(y) * w + x) * 4 + 3] = 0;
			}
		}
	}
}

bool CreateMipLevelViews(ID3D11ShaderResourceView* full,
	std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>& levels,
	std::vector<int>& widths, std::vector<int>& heights)
{
	levels.clear();
	widths.clear();
	heights.clear();
	if (!full) {
		return false;
	}
	Microsoft::WRL::ComPtr<ID3D11Resource> res;
	full->GetResource(res.GetAddressOf());
	Microsoft::WRL::ComPtr<ID3D11Texture2D> tex;
	if (!res || FAILED(res.As(&tex))) {
		return false;
	}
	D3D11_TEXTURE2D_DESC td{};
	tex->GetDesc(&td);
	ID3D11Device* device = Renderer::GetDevice();
	for (UINT k = 0; k < td.MipLevels; ++k) {
		D3D11_SHADER_RESOURCE_VIEW_DESC sd{};
		sd.Format = td.Format;
		sd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D;
		sd.Texture2D.MostDetailedMip = k;
		sd.Texture2D.MipLevels = 1;
		Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> v;
		if (FAILED(device->CreateShaderResourceView(tex.Get(), &sd, v.GetAddressOf()))) {
			levels.clear();
			widths.clear();
			heights.clear();
			return false;
		}
		levels.push_back(v);
		widths.push_back(static_cast<int>(std::max<UINT>(1, td.Width >> k)));
		heights.push_back(static_cast<int>(std::max<UINT>(1, td.Height >> k)));
	}
	return !levels.empty();
}

bool LoadTextureWithMips(const std::string& path,
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& srv,
	MipTextureInfo* info,
	bool bleedTransparent)
{
	std::ifstream ifs(path, std::ios::binary | std::ios::ate);
	if (!ifs) {
		std::cerr << "MipTexture: failed to open " << path << std::endl;
		return false;
	}
	const std::streamsize size = ifs.tellg();
	ifs.seekg(0, std::ios::beg);
	std::vector<unsigned char> buffer(static_cast<size_t>(size));
	if (!ifs.read(reinterpret_cast<char*>(buffer.data()), size)) {
		std::cerr << "MipTexture: failed to read " << path << std::endl;
		return false;
	}

	int w = 0, h = 0, bpp = 0;
	unsigned char* pixels = stbi_load_from_memory(buffer.data(), static_cast<int>(buffer.size()), &w, &h, &bpp, STBI_rgb_alpha);
	if (!pixels) {
		std::cerr << "MipTexture: failed to decode " << path << std::endl;
		return false;
	}

	if (bleedTransparent) {
		BleedTransparentColors(pixels, w, h);
	}

	ID3D11Device* device = Renderer::GetDevice();
	ID3D11DeviceContext* context = Renderer::GetDeviceContext();

	// MipLevels=0: 1x1までの全ミップ列を確保する。GenerateMipsを使うにはRENDER_TARGET束縛とMISC_GENERATE_MIPSが要る。
	// 形式はCTextureと同じR8G8B8A8_UNORM(このプロジェクトはガンマ補正をしていないので揃える)。
	D3D11_TEXTURE2D_DESC desc{};
	desc.Width = static_cast<UINT>(w);
	desc.Height = static_cast<UINT>(h);
	desc.MipLevels = 0;
	desc.ArraySize = 1;
	desc.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
	desc.SampleDesc.Count = 1;
	desc.Usage = D3D11_USAGE_DEFAULT;
	desc.BindFlags = D3D11_BIND_SHADER_RESOURCE | D3D11_BIND_RENDER_TARGET;
	desc.MiscFlags = D3D11_RESOURCE_MISC_GENERATE_MIPS;

	Microsoft::WRL::ComPtr<ID3D11Texture2D> texture;
	HRESULT hr = device->CreateTexture2D(&desc, nullptr, texture.GetAddressOf());
	if (FAILED(hr)) {
		stbi_image_free(pixels);
		std::cerr << "MipTexture: CreateTexture2D failed for " << path << std::endl;
		return false;
	}
	context->UpdateSubresource(texture.Get(), 0, nullptr, pixels, static_cast<UINT>(w) * 4, 0);
	stbi_image_free(pixels);

	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> view;
	hr = device->CreateShaderResourceView(texture.Get(), nullptr, view.GetAddressOf());
	if (FAILED(hr)) {
		std::cerr << "MipTexture: CreateShaderResourceView failed for " << path << std::endl;
		return false;
	}
	context->GenerateMips(view.Get());

	D3D11_TEXTURE2D_DESC made{};
	texture->GetDesc(&made);
	srv = view;
	if (info) {
		info->width = w;
		info->height = h;
		info->mipLevels = static_cast<int>(made.MipLevels);
	}
	return true;
}
