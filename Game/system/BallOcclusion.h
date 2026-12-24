#pragma once
//==============================================================================
// BallOcclusion.h  -- ボールの中心が手前の物に隠れているかを、GPU のオクルージョンクエリで調べる(2026-12-02。ボールの輪郭の表示の判定。見た目だけ)
//
//   3D を描き終えた所(ArenaScene::draw の最後。シーンの奥行きがまだ結ばれている)で Issue を呼ぶと、ボールの中心の手前に小さな円盤
//   (視線に垂直。半径=ボールの半径×範囲の割合。ボールの表面より少し手前)を、色を書かず奥行きも書かずに2回描く:
//     1回目=奥行きのテスト LESS_EQUAL(手前の物に隠れていないサンプルだけ数える)、2回目=ALWAYS(円盤が画面に覆うサンプルの全部)。
//   結果は待たずに(D3D11_ASYNC_GETDATA_DONOTFLUSH)次のフレームの Poll で読む。見えている割合=1回目÷2回目。
//   奥行きを書く物(車・ボール以外の不透明な物・床・ゴールの枠の帯など)だけが隠す。奥行きを書かない物(壁・天井のガラス・粒子・空)は隠さない。
//   MSAA ならサンプル単位、AA を切った直描きでも、そのとき結ばれている奥行きで同じように数える。
//
//   作れなかったとき(シェーダーが読めない・クエリが作れない)は「使えない」になり、結果はいつも「分からない」(=輪郭を出さない)。待たない・落ちない。
//   結果が古い(0.25秒より前)ときも「分からない」。描く命令は状態を全部覚えて元に戻す。ヘッドレスは draw を呼ばないので何も作らない。
//   メインスレッドだけで使う。renderer.cpp(Shift-JIS)は変えていない(Renderer のゲッターを読むだけ)。
//==============================================================================
#include "CommonTypes.h"
#include <cstdint>

namespace BallOcclusion {

	struct Result {
		bool valid = false;				// 新しい結果がある(使えない・古い・円盤が画面に1サンプルも無いときは偽)
		float visibleFraction = 1.0f;	// 円盤のサンプルのうち、手前の物に隠れていない割合(0〜1)
		uint64_t passed = 0;			// 1回目(LESS_EQUAL)のサンプル数
		uint64_t total = 0;				// 2回目(ALWAYS)のサンプル数
		double ageSeconds = 0.0;		// 結果の古さ[秒](描いた時刻から)
	};

	struct Stats {
		bool created = false;		// GPU 資源を作ったか
		bool failed = false;		// 作れなかった(以後は試さない)
		long long issued = 0;		// 円盤を描いた回数
		long long skippedBusy = 0;	// クエリの輪が埋まっていて描かなかった回数(待たない)
		long long skippedNoBall = 0;// ボールが描かれていない・画面の外・カメラの後ろ・近すぎで描かなかった回数
		long long resolved = 0;		// 結果を読めた回数
		long long dropped = 0;		// 古い・リセット前の結果を捨てた回数
		int pending = 0;			// まだ読めていないクエリの組の数
		float lastDiscPixels = 0.0f;// 最後に描いた円盤の半径(実際の画面の px)
	};

	// 次の Issue の前に(HUD の値を作る前に)呼ぶ。読める結果を待たずに読む。
	void Poll();
	// ボールの中心の手前に円盤を描いてクエリを出す。viewProj は行ベクトル×行列(GetViewMatrix×GetProjMatrix)。projScaleY は射影の _22、
	// viewportHeight は実際の画面の高さ[px]。rangeRatio は円盤の半径÷ボールの半径。ボールが描かれていないときは ballVisible=偽(結果を捨てる)。
	void Issue(bool ballVisible, const Matrix4x4& viewProj, const Vector3& cameraPos, float projScaleY, float viewportHeight,
		const Vector3& ballPos, float ballRadius, float rangeRatio);
	// 最新の結果(古ければ valid=偽)。
	Result Latest();
	const Stats& GetStats();
	// 結果と輪のクエリを捨てる(シーンに入ったとき。GPU 資源は残す)。
	void ResetResults();
	// GPU 資源を解放する(何度呼んでも安全)。
	void Release();

	// テスト用(保存しない): 真の間は「作れなかった」ものとして扱う(結果は分からない・何も描かない)。
	void SetFaultUnavailable(bool on);
	bool FaultUnavailable();

} // namespace BallOcclusion
