#pragma once
//==============================================================================
// ShaderCache.h
//
//   シェーダーのコンパイル結果(バイトコードの ID3DBlob)を、プロセスの中で使い回す仕組み(2026-11-28)。
//   アリーナに入るたびに同じ HLSL をコンパイルし直していた(Release で約0.38秒)のを、2回目からは表を引くだけにする。
//
//   ・持つのはバイトコード(CPU のメモリ)だけ。シェーダーのオブジェクト(ID3D11VertexShader など)と入力レイアウトは、
//     今までどおり使う所がそれぞれ作る。バイトコードはデバイスに依存しないので、解放の順番・デバイスの作り直しとは関係しない。
//   ・キー: ファイルのパス(呼び出し側が渡した文字列のまま)・エントリー名・プロファイル・フラグ(マクロは常に無し、
//     インクルードは常に D3D_COMPILE_STANDARD_FILE_INCLUDE)。Debug と Release でフラグが違うので、フラグは必ずキーに入る。
//   ・失敗は覚えない(次に呼ばれたらまたコンパイルを試す=今までと同じ)。
//   ・HLSL を書き換えたとき: 探すたびに、そのファイルのあるフォルダの全ファイル(インクルードの common.hlsl を含む)の
//     名前・更新日時・大きさを確かめ、前回と違えば覚えた結果を全部捨てる(入り直せば反映される今までの動きを保つ)。
//   ・メインスレッドからだけ使う(シェーダーを作るのはメインスレッドだけ)。
//
//   コンパイルの引数は、置き換える前の呼び出しと同じにする(D3DCompileFromFile、マクロ無し、標準のインクルード、Flags2=0)。
//   CShader / dx11helper の経路のフラグは LegacyHelperFlags()(D3DCOMPILE_ENABLE_STRICTNESS、Debug だけ D3DCOMPILE_DEBUG)。
//   D3DCompileFromFile を直接呼んでいた所(床の芝・空)のフラグは D3DCOMPILE_ENABLE_STRICTNESS だけ(Debug でも同じ)。
//
//   使っている所: Arena(arenaLighting・floorGrass・unlitTexture)、ArenaBackdrop(空・スタジアム)、ParticleRenderer、
//   ArenaDeco・BoostPadView・BallModel・CarModel・BallArrow。
//   使っていない所: 後処理(PostProcess・FXAA・ブルーム)、名札(Hud2D)、ImGui、起動時のプリミティブ描画4つ(Shift-JIS のファイル)。
//==============================================================================
#include <d3d11.h>
#include <wrl/client.h>
#include <string>
#include "CShader.h"
#include "noncopyable.h"

namespace ShaderCache {

	// CShader / dx11helper(CompileShaderFromFile)の経路と同じフラグ。
	UINT LegacyHelperFlags();

	// path のシェーダーを、覚えていればその結果を、無ければ D3DCompileFromFile でコンパイルして覚えた結果を out に返す。
	// 失敗したら false。errors には D3DCompileFromFile が返したエラーの Blob(無ければ空)を入れる(呼び出し側が今までと同じ文言でログに出すため)。
	bool Compile(const wchar_t* path, const char* entry, const char* target, UINT flags,
		Microsoft::WRL::ComPtr<ID3DBlob>& out, Microsoft::WRL::ComPtr<ID3DBlob>* errors = nullptr);
	bool Compile(const char* path, const char* entry, const char* target, UINT flags,
		Microsoft::WRL::ComPtr<ID3DBlob>& out, Microsoft::WRL::ComPtr<ID3DBlob>* errors = nullptr);

	// dx11helper の CreateVertexShader / CreatePixelShader と同じ引数・同じフラグ(LegacyHelperFlags)で、使い回しを通して作る。
	// 失敗してもダイアログは出さず、出力には何も書かずに false を返す(呼び出し側は今までの関数を呼び直す)。
	bool CreateVertexShader(ID3D11Device* device, const char* path, const char* entry, const char* target,
		const D3D11_INPUT_ELEMENT_DESC* layout, unsigned int numElements,
		ID3D11VertexShader** ppVertexShader, ID3D11InputLayout** ppLayout);
	bool CreatePixelShader(ID3D11Device* device, const char* path, const char* entry, const char* target,
		ID3D11PixelShader** ppPixelShader);
	bool CreateGeometryShader(ID3D11Device* device, const char* path, const char* entry, const char* target,
		ID3D11GeometryShader** ppGeometryShader);

	struct Stats {
		int entries = 0;			// 覚えている結果の数
		long long lookups = 0;		// Compile が呼ばれた回数
		long long hits = 0;			// 覚えていた結果を返した回数
		long long compiles = 0;		// コンパイルして覚えた回数(成功)
		long long failures = 0;		// コンパイルに失敗した回数(覚えない)
		long long invalidations = 0;	// フォルダの更新日時・大きさが変わって全部捨てた回数
		double compileMs = 0.0;		// コンパイル(成功・失敗とも)にかかった合計[ミリ秒]
		double stampMs = 0.0;		// フォルダの確かめにかかった合計[ミリ秒]
		size_t bytes = 0;			// 覚えているバイトコードの合計の大きさ
	};
	Stats GetStats();

	// GET_SHADER_CACHE の応答(統計と、覚えている結果ごとの path:target:flags:size:sha256の先頭16文字:hits)。
	std::string StatusText();

	// SHADER_CACHE_SELFTEST: 覚えている結果を、置き換える前の経路でコンパイルし直した結果と比べる。
	// CShader / dx11helper の経路で覚えた結果は dx11helper の CompileShaderFromFile、直接呼んでいた所は同じ引数の D3DCompileFromFile。
	// D3DCOMPILE_DEBUG を含むフラグは、先頭の検査用のハッシュ(16バイト)とデバッグ情報(SPDB)を除いて比べ、それ以外は全バイトを比べる。
	// 今までの経路のダイアログを出さないよう、先にダイアログの無い経路で試し、失敗したものは比べずに失敗として数える。
	std::string SelfTestText();

	// 覚えた結果を全部捨てる(統計は残す)。
	void Clear();
}

// CShader と同じ使い方(Create と SetGPU)のクラス。コンパイルは ShaderCache を通す。
// 設定は CShader::Create と同じ(main、vs_5_0 / ps_5_0 / gs_5_0、LegacyHelperFlags、6要素の入力レイアウト)。
// SetGPU も同じ4つの設定(頂点・ピクセル・ジオメトリシェーダー、入力レイアウト)。
// 使い回しの側で失敗したら、中に持つ CShader の Create をそのまま呼び直す(ダイアログの文言・回数・その後の状態を今と同じにする)。
class CachedShader : NonCopyable {
public:
	void Create(std::string vs, std::string ps, std::string gs = "");
	void SetGPU();
	bool UsesLegacy() const { return m_useLegacy; }
private:
	Microsoft::WRL::ComPtr<ID3D11VertexShader> m_vs;
	Microsoft::WRL::ComPtr<ID3D11PixelShader> m_ps;
	Microsoft::WRL::ComPtr<ID3D11InputLayout> m_layout;
	Microsoft::WRL::ComPtr<ID3D11GeometryShader> m_gs;
	CShader m_legacy;
	bool m_useLegacy = false;
};
