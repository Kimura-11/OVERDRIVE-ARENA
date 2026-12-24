#pragma once
//==============================================================================
// ArenaDeco.h(2026-11-26)
//
//   アリーナの壁・天井を見やすくする装飾のうち、ガラスのシェーダー以外の部分(見た目だけ)。
//     ② 縁の線(壁の上端・天井の縁・四隅の面取りの稜線・床→壁のカーブの終わり)
//     ③ 壁の根元の小さな光
//     ⑤ 天井の梁(天井の外側を横切る箱。下に光の棒)
//   ①六角形の網目と③根元の暗い帯は、Arena のガラスのシェーダー(shader/arenaLightingPS.hlsl)が描く。
//   調整値は ArenaDecoParams(保存グループ「ArenaDeco」)。物理・当たり判定・カメラには一切触れない
//   (Bullet のワールドへ剛体を足さない)。④ 柱と柱の上の照明は 2026-11-27 に削除した(ユーザー決定)。
//
//   [描き方]
//     ②③と光の棒のにじみ: 既存の Fx::ParticleRenderer の板(線は「筋の板」、光は「カメラを向く板」)。
//       BatchParams::glow を使うので、ブルームが有効ならそのまま光る。線は遠くでも細くなりすぎないよう、
//       超音速の風の線と同じく、カメラからの奥行きで太さを毎フレーム CPU で決める(最小の画面のpx)。
//     ⑤: 箱を組み合わせた不透明メッシュ(スタジアムと同じ vertexLighting シェーダーと自前のマテリアル)。
//       光の棒は自己発光(Emission)。
//   [置く場所] 梁は、カメラが動ける範囲(天井の上へ最大 2.2m。CameraChase の OutsideMargin 2.5 − 余裕 0.3。カメラの y は最大 22.2m)
//     より必ず上に置く(梁の下面 23.5m、光の棒のにじみの下端 約22.9m)。そのため、カメラと車・ボールの間に入ることも、
//     カメラが梁にめり込むことも、形の上で起きない(OutsideMargin を約 3.2 以上に上げたときは、この前提が崩れる)。
//   [描く順(ArenaScene::draw と MenuStage::Draw)]
//     ボール → DrawOpaque(梁) → ArenaBackdrop::Draw → … → Arena::DrawTransparent(ガラス) → DrawLights(線・光) → …
//   GPU 資源は最初の Draw で作る(ヘッドレスは draw を呼ばないので何も作られない)。試合とメニューの背景で共有する1つの実体。
//==============================================================================
#include <d3d11.h>
#include <wrl/client.h>
#include <vector>
#include <memory>
#include "../system/commontypes.h"
#include "../system/CMaterial.h"
#include "../system/ShaderCache.h"	// CachedShader(CShader と同じ使い方。コンパイル結果をプロセスの中で使い回す)
#include "../system/CMeshRenderer.h"
#include "../system/ParticleRenderer.h"

class Arena;

class ArenaDeco {
public:
	static ArenaDeco& Get();

	// 梁と光の棒(不透明)。ボールの後・ArenaBackdrop::Draw の前に呼ぶ(後ろの空の画素が省かれる)。
	void DrawOpaque(const Arena& arena);
	// 縁の線・根元の光・光の棒のにじみ。Arena::DrawTransparent の直後に呼ぶ。view/proj は今フレームのカメラの行列。
	void DrawLights(const Arena& arena, const Matrix4x4& view, const Matrix4x4& proj, float viewportHeight);
	// GPU 資源を解放する(何度呼んでも安全。次の Draw で作り直す)。ArenaScene::dispose と MenuStage::Release から呼ぶ。
	void Release();

	// 検証用(RPC GET_ARENA_DECO)。
	struct Stats {
		int gpuCreated = 0;			// GPU 資源を作った回数(ヘッドレスは0のまま)
		int released = 0;
		bool failed = false;		// 作れなかった(シェーダーが無い等)。描かない
		int opaqueDraws = 0;		// DrawOpaque で実際に描いた回数
		int lightDraws = 0;			// DrawLights で実際に描いた回数
		int rebuilds = 0;			// 形を作り直した回数
		int rimSegments = 0;		// 縁の線の板の数(形)
		int bandLights = 0;			// 根元の光の数(形)
		int beams = 0;
		int lastInstances = 0;		// 直前の DrawLights で描いた板の数
	};
	static Stats GetStats();

private:
	ArenaDeco() = default;

	enum Group { kBeam, kBar, kGroupCount };

	struct LineItem {			// 筋の板1枚(世界に固定)
		Vector3 center;
		Vector3 axis;
		float halfLength = 0.0f;
	};

	bool EnsureGpu();
	void RebuildIfNeeded(const Arena& arena);
	void Rebuild(const Arena& arena);

	bool m_gpuTried = false;
	bool m_gpuReady = false;

	Fx::ParticleRenderer m_renderer;
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_texLine;		// 線(横はほぼ一様、縁だけなめらか。縦は一様)
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_texSoftLine;	// 光の棒のにじみ(横はガウス。縦は一様)
	Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> m_texDot;		// 小さな光(縁のなめらかな円)

	// 梁のメッシュ。Release で GPU のバッファまで捨てるため、作り直せるように unique_ptr で持つ。
	std::unique_ptr<CachedShader> m_shader;
	std::unique_ptr<CMaterial> m_material;
	std::unique_ptr<CMeshRenderer> m_mesh;
	unsigned int m_groupStart[kGroupCount] = {};
	unsigned int m_groupCount[kGroupCount] = {};
	bool m_hasMesh = false;

	std::vector<float> m_builtKey;					// これが変わったら形を作り直す
	std::vector<LineItem> m_rim;					// ② 縁の線
	std::vector<Vector3> m_bandLights;				// ③ 根元の光
	std::vector<LineItem> m_barGlows;				// ⑤ 光の棒のにじみ
	std::vector<Fx::ParticleInstance> m_scratch;	// 毎フレームの板

	Stats m_stats;
};
