#pragma once
//==============================================================================
// MipTexture.h
//
//   画像ファイル(PNG等、stb_imageが読める形式)を、全ミップ列つきのテクスチャとして読み込む共通の関数。
//   共通のCTexture(MipLevels=1固定)は触らず、ミップマップが欲しい見た目専用のクラス
//   (BallModel / BoostEffectなど)がこの関数を使う。ロード時にGPUのGenerateMipsでミップ列を作る
//   (縮小表示でのチラつきを抑えるため。実行時に作る理由: PNGにはミップ列を保存できず、専用形式や
//   外部ライブラリを増やさずに済むため。1024x1024でも数ミリ秒)。
//   形式はCTextureと同じR8G8B8A8_UNORM(このプロジェクトはガンマ補正をしていない)。
//==============================================================================
#include <string>
#include <vector>
#include <d3d11.h>
#include <wrl/client.h>

struct MipTextureInfo {
	int width = 0;
	int height = 0;
	int mipLevels = 0;
};

// pathのPNG等をRGBAで読み、全ミップ列つきのテクスチャを作ってsrvへ入れる。成功でtrue。
// 失敗(ファイルが無い・読めない・作れない)ではfalseを返し、理由をstd::cerrへ出す(srvは変更しない)。
// infoがnullでなければ、成功時に大きさとミップ段数を入れる。
// bleedTransparent=true のとき、アルファが0の画素のRGBを、いちばん近い(左右→上下の順に探した)不透明側の画素の色で埋めてからミップ列を作る
// (透明部のRGBが黒のPNGで、縮小したときに縁が暗くなるのを防ぐ。見た目に出るのは縮小・拡大の補間の縁だけ。既定のfalseは今までどおり)。
bool LoadTextureWithMips(const std::string& path,
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>& srv,
	MipTextureInfo* info = nullptr,
	bool bleedTransparent = false);

// ミップ列の各段に、その段だけを見る(MostDetailedMip=k、MipLevels=1)ビューを作る。levels[k]が段kで、widths/heightsは各段の大きさ。
// ImGuiのDX11のサンプラーはMaxLOD=0でミップが効かないので、描く大きさに合う段のビューをImGuiへ渡すために使う。
// 失敗ではfalse(levelsは空)。
bool CreateMipLevelViews(ID3D11ShaderResourceView* full,
	std::vector<Microsoft::WRL::ComPtr<ID3D11ShaderResourceView>>& levels,
	std::vector<int>& widths, std::vector<int>& heights);
