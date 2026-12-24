#include "NameTagText.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include "../ui/UiTheme.h"

namespace NameTagText {

	namespace {
		namespace T = Ui::Theme;

		float g_depthBias = T::kNameTagDepthBias;	// 寄せる量(既定0。自己検査だけが一時的に変える。保存しない)

		// 出す場面・出さない車の規則(画面の位置とは無関係)。
		bool Eligible(const HudSnapshot& s, int slot)
		{
			if (!s.matchActive) {
				return false;	// トレーニング(値を作る側も車を渡さない)
			}
			if (s.replayActive) {
				return slot != s.replayFocusSlot;	// リプレイ: 仮のカメラが追う車以外(自分の車も出す)
			}
			if (s.spectate) {
				// 観戦: カメラが追っているボット以外。ボールを追う状態(spectateFollowNumber=0)では全員に出す。
				const int followSlot = (s.spectateCamState == 1 && s.spectateFollowNumber > 0) ? s.spectateFollowNumber - 1 : -1;
				return slot != followSlot;
			}
			return slot != 0;	// プレイの試合中: 自分の車(スロット0)には出さない
		}

		// 世界座標 → クリップ空間。カメラの後ろ(近い面より手前)なら偽。
		bool ProjectClip(const Matrix4x4& viewProj, const Vector3& p, Vector4& outClip)
		{
			// ビュー×射影(行ベクトル×行列)。Direct3D のクリップ空間: カメラの前は w > 0 かつ z >= 0(近い面より奥)。
			outClip = Vector4::Transform(Vector4(p.x, p.y, p.z, 1.0f), viewProj);
			return (outClip.w > 1.0e-5f) && outClip.z >= 0.0f;
		}

		// 世界座標 → 正規化した画面の座標。カメラの後ろ(近い面より手前)なら偽。
		bool Project(const Matrix4x4& viewProj, const Vector3& p, Vector2& outNdc)
		{
			Vector4 clip;
			if (!ProjectClip(viewProj, p, clip)) {
				return false;
			}
			outNdc = Vector2(clip.x / clip.w, clip.y / clip.w);
			return true;
		}

		// ボールの画面上の円(仮想座標。RPC と撮影の検査のための値で、名札の描き方には使わない)。
		// 中心を写し、視線に垂直な向きへ「見かけの半径」だけずらした点も写して、その距離を半径にする。
		void BuildBallCircle(const HudSnapshot& s, const Layout& layout, Content& c)
		{
			if (!s.nameTagBallVisible || s.nameTagBallRadius <= 0.0f) {
				return;
			}
			const Vector3 toBall = s.nameTagBallPosition - s.cameraPosition;
			const float d = toBall.Length();
			c.ballDistance = d;
			Vector2 centerNdc;
			if (d <= s.nameTagBallRadius || !Project(s.cameraViewProj, s.nameTagBallPosition, centerNdc)) {
				return;	// カメラがボールの中か、ボールがカメラの後ろ
			}
			// 視線に垂直な向き(世界の上から視線の成分を除く。真上・真下を見ているときは世界の X から)。
			const Vector3 dir = toBall / d;
			Vector3 perp = Vector3::UnitY - dir * dir.Dot(Vector3::UnitY);
			if (perp.LengthSquared() < 1.0e-6f) {
				perp = Vector3::UnitX - dir * dir.Dot(Vector3::UnitX);
			}
			perp.Normalize();
			// 球の輪郭は視線から asin(r/d) の角度。距離 d の面の上では r*d/sqrt(d²-r²) だけ中心から離れる。
			const float r = s.nameTagBallRadius;
			const float offset = r * d / std::sqrt(std::max(d * d - r * r, 1.0e-6f));
			Vector2 edgeNdc;
			if (!Project(s.cameraViewProj, s.nameTagBallPosition + perp * offset, edgeNdc)) {
				return;
			}
			c.ballCenter = layout.ndcToVirtual(centerNdc);
			c.ballRadius = (layout.ndcToVirtual(edgeNdc) - c.ballCenter).Length();
			c.ballOnScreen = c.ballRadius > 0.0f;
		}
	}

	Vector3 AnchorOf(const Vector3& carCenter)
	{
		return Vector3(carCenter.x, carCenter.y + T::kNameTagHeight, carCenter.z);
	}

	float DepthBias()
	{
		return g_depthBias;
	}

	void SetDepthBias(float meters)
	{
		g_depthBias = std::clamp(meters, 0.0f, 5.0f);
	}

	bool TagDepth(const Matrix4x4& viewProj, const Vector3& cameraPosition, const Vector3& anchor, float& outDepth)
	{
		const Vector3 toCamera = cameraPosition - anchor;
		const float dist = toCamera.Length();
		Vector3 p = anchor;
		if (dist > 1.0e-4f) {
			const float pull = std::min(g_depthBias, dist * 0.5f);	// カメラの後ろへ回らないよう、距離の半分まで
			p = anchor + toCamera * (pull / dist);
		}
		Vector4 clip;
		if (!ProjectClip(viewProj, p, clip)) {
			return false;
		}
		outDepth = std::clamp(clip.z / clip.w, 0.0f, 1.0f);
		return true;
	}

	Content Build(const HudSnapshot& s, const Layout* layout)
	{
		Content c;
		c.spectate = s.spectate;
		c.cameraValid = s.cameraValid;
		c.count = std::clamp(s.nameTagCarCount, 0, static_cast<int>(HudSnapshot::kMaxNameTagCars));
		const bool useLayout = s.cameraValid && layout != nullptr && layout->ndcToVirtual != nullptr;
		if (useLayout) {
			BuildBallCircle(s, *layout, c);
		}
		for (int i = 0; i < c.count; ++i) {
			const HudNameTagCar& car = s.nameTagCars[i];
			Tag& t = c.tags[i];
			t.slot = car.slot;
			t.team = car.team;
			t.eligible = car.valid && Eligible(s, car.slot);
			if (!s.cameraValid) {
				continue;	// ヘッドレス: 画面の位置・大きさ・奥行きは求めない
			}
			const Vector3 anchor = AnchorOf(car.position);
			t.distance = (anchor - s.cameraPosition).Length();
			t.carDistance = (car.position - s.cameraPosition).Length();
			const float dist = std::max(t.distance, 0.01f);
			t.scale = std::clamp(T::kNameTagScaleRefDist / dist, T::kNameTagScaleMin, T::kNameTagScaleMax);
			const float fade = std::clamp((t.distance - T::kNameTagAlphaNearDist) / std::max(T::kNameTagAlphaFarDist - T::kNameTagAlphaNearDist, 1.0e-3f), 0.0f, 1.0f);
			t.distanceAlpha = 1.0f + (T::kNameTagAlphaMin - 1.0f) * fade;
			t.alpha = t.distanceAlpha;
			if (!Project(s.cameraViewProj, anchor, t.ndc)) {
				continue;	// カメラの後ろ(近い面より手前)
			}
			const float lim = 1.0f + T::kNameTagScreenMargin;
			t.onScreen = std::fabs(t.ndc.x) <= lim && std::fabs(t.ndc.y) <= lim;
			if (!t.onScreen) {
				continue;
			}
			// 奥行き(名札の点からカメラ側へ寄せた点)。描くときに、シーンの奥行きがこれより手前の画素が欠ける。
			if (!TagDepth(s.cameraViewProj, s.cameraPosition, anchor, t.depthNdc)) {
				t.depthNdc = 1.0f;
			}
			if (!useLayout) {
				continue;
			}
			// 札の矩形(仮想座標)。名札の点を札の下端の中央にする。
			const float sc = t.scale;
			const float h = T::kNameTagPlateHeight * sc;
			const float slant = h * T::kSlantTan;
			const float w = layout->textWidth[i] * sc + (T::kNameTagPadX * sc + slant) * 2.0f;
			const Vector2 p = layout->ndcToVirtual(t.ndc);
			t.hasPlate = true;
			t.plateMin = Vector2(p.x - w * 0.5f, p.y - h);
			t.plateMax = Vector2(p.x + w * 0.5f, p.y);
		}
		for (int i = 0; i < c.count; ++i) {
			Tag& t = c.tags[i];
			t.drawn = t.eligible && t.onScreen;
			if (t.drawn) {
				c.drawOrder[c.drawCount++] = i;
			}
		}
		// 遠い順(近い名札を後に描いて上にする)。同じ距離ならスロット順。
		std::stable_sort(c.drawOrder, c.drawOrder + c.drawCount, [&c](int a, int b) { return c.tags[a].distance > c.tags[b].distance; });
		return c;
	}

	//--------------------------------------------------------------------------
	// 自己検査(RPC NAMETAG_SELFTEST)。カメラ・車・ボールを置いたスナップショットを作り、Build と TagDepth の結果を確かめる。画面は 1280×720 とする。
	// 画素ごとの隠れ方(シェーダー)は描画が要るので、ここでは確かめない(実窓の撮影で確かめる)。
	//--------------------------------------------------------------------------
	namespace {
		Vector2 SelfTestNdcToVirtual(const Vector2& ndc)
		{
			// 1280×720: 仮想キャンバス(1920×1080)の倍率は 2/3、余白なし。
			const float px = (ndc.x * 0.5f + 0.5f) * 1280.0f;
			const float py = (1.0f - (ndc.y * 0.5f + 0.5f)) * 720.0f;
			return Vector2(px * 1.5f, py * 1.5f);
		}

		const Vector3 kSelfTestEye(0.0f, 2.0f, -50.0f);

		Matrix4x4 SelfTestViewProj()
		{
			// カメラ: (0,2,-50) から +Z を見る。水平 FOV 110 度・16:9(camera.cpp と同じ式で垂直 FOV にする)。
			const float hfov = 110.0f * 3.14159265f / 180.0f;
			const float aspect = 1280.0f / 720.0f;
			const float vfov = 2.0f * std::atan(std::tan(hfov * 0.5f) / aspect);
			const Matrix4x4 view = DirectX::XMMatrixLookAtLH(DirectX::XMVectorSet(kSelfTestEye.x, kSelfTestEye.y, kSelfTestEye.z, 1.0f), DirectX::XMVectorSet(0.0f, 2.0f, 0.0f, 1.0f), DirectX::XMVectorSet(0.0f, 1.0f, 0.0f, 0.0f));
			const Matrix4x4 proj = DirectX::XMMatrixPerspectiveFovLH(vfov, aspect, 0.1f, 1000.0f);
			return view * proj;
		}

		HudSnapshot SelfTestSnapshot(int carCount, const Vector3* carPos, const Vector3& ballPos, bool ballVisible)
		{
			HudSnapshot s;
			s.matchActive = true;
			s.nameTagCarCount = carCount;
			for (int i = 0; i < carCount; ++i) {
				s.nameTagCars[i].valid = true;
				s.nameTagCars[i].slot = i + 1;		// 自分の車(スロット0)ではない
				s.nameTagCars[i].team = 1;
				s.nameTagCars[i].position = carPos[i];
			}
			s.nameTagBallVisible = ballVisible;
			s.nameTagBallPosition = ballPos;
			s.nameTagBallRadius = 0.9175f;
			s.cameraValid = true;
			s.cameraViewProj = SelfTestViewProj();
			s.cameraPosition = kSelfTestEye;
			return s;
		}

		float ProjectDepth(const Vector3& p)
		{
			const Vector4 clip = Vector4::Transform(Vector4(p.x, p.y, p.z, 1.0f), SelfTestViewProj());
			return clip.z / clip.w;
		}
	}

	int SelfTest(std::string& report)
	{
		int pass = 0, fail = 0;
		std::string failed;
		auto check = [&](const char* name, bool ok) {
			if (ok) { ++pass; } else { ++fail; failed += std::string(" ") + name; }
		};
		Layout layout;
		layout.ndcToVirtual = &SelfTestNdcToVirtual;
		layout.textWidth[0] = 120.0f;
		layout.textWidth[1] = 120.0f;
		const float savedBias = DepthBias();
		// 0. 既定の寄せる量は0(2026-11-25、実機でユーザーが決めた)。寄せる仕組みは残すので、2・3は試験用の量 kTestBias で確かめる。
		check("default_bias_is_zero", T::kNameTagDepthBias == 0.0f && savedBias == 0.0f);
		constexpr float kTestBias = 1.2f;
		SetDepthBias(kTestBias);

		// 1. 奥行きは 0〜1 で、距離の順に並ぶ(近い名札ほど小さい)。
		{
			const Vector3 cars[2] = { Vector3(-3.0f, 0.3f, 0.0f), Vector3(3.0f, 0.3f, 40.0f) };	// カメラから約50mと約90m
			const Content c = Build(SelfTestSnapshot(2, cars, Vector3(0.0f, 0.9175f, 20.0f), true), &layout);
			const Tag& n = c.tags[0];
			const Tag& f = c.tags[1];
			check("depth_drawn_both", n.drawn && f.drawn && c.drawCount == 2);
			check("depth_in_0_1", n.depthNdc > 0.0f && n.depthNdc < 1.0f && f.depthNdc > 0.0f && f.depthNdc < 1.0f);
			check("depth_order_near_smaller", n.depthNdc < f.depthNdc);
			check("draw_order_far_first", c.drawOrder[0] == 1 && c.drawOrder[1] == 0);
		}
		// 2. 寄せる量: 名札の奥行きは、名札の点からカメラ側へ寄せる量(ここでは kTestBias)だけ寄せた点の深度と同じ。寄せない点より小さい(手前)。
		{
			const Vector3 car(0.0f, 0.3f, 46.0f);
			const Content c = Build(SelfTestSnapshot(1, &car, Vector3(15.0f, 0.9175f, 0.0f), true), &layout);
			const Vector3 anchor = AnchorOf(car);
			const Vector3 toCam = kSelfTestEye - anchor;
			const float expected = ProjectDepth(anchor + toCam * (kTestBias / toCam.Length()));
			const float raw = ProjectDepth(anchor);
			check("bias_matches_pulled_point", std::fabs(c.tags[0].depthNdc - expected) < 1.0e-6f);
			check("bias_nearer_than_anchor", c.tags[0].depthNdc < raw);
			SetDepthBias(0.0f);
			const Content c0 = Build(SelfTestSnapshot(1, &car, Vector3(15.0f, 0.9175f, 0.0f), true), &layout);
			check("bias_zero_is_anchor_depth", std::fabs(c0.tags[0].depthNdc - raw) < 1.0e-6f);
			SetDepthBias(kTestBias);
		}
		// 3. カメラのすぐ近く: 寄せる量は距離の半分まで(カメラの後ろへ回らない)。
		{
			const Vector3 car(0.0f, 0.6f, -48.5f);		// 名札の点はカメラから約1.5m
			const Content c = Build(SelfTestSnapshot(1, &car, Vector3(15.0f, 0.9175f, 0.0f), true), &layout);
			const Tag& t = c.tags[0];
			const Vector3 anchor = AnchorOf(car);
			const Vector3 toCam = kSelfTestEye - anchor;
			const float expected = ProjectDepth(anchor + toCam * 0.5f);
			check("near_camera_half_distance", t.onScreen && std::fabs(t.depthNdc - expected) < 1.0e-6f);
		}
		// 4. カメラの後ろ: 画面に出さず、奥行きは既定値(1)のまま。TagDepth も偽。
		{
			const Vector3 car(0.0f, 0.3f, -60.0f);
			const Content c = Build(SelfTestSnapshot(1, &car, Vector3(15.0f, 0.9175f, 0.0f), true), &layout);
			check("behind_camera_not_drawn", !c.tags[0].onScreen && !c.tags[0].drawn && c.tags[0].depthNdc == 1.0f);
			float d = 0.0f;
			check("behind_camera_tagdepth_false", !TagDepth(SelfTestViewProj(), kSelfTestEye, AnchorOf(car), d));
		}
		// 5. 自分の車(プレイのスロット0)には出さない(出す車の規則は変えない)。
		{
			const Vector3 car(0.0f, 0.3f, 46.0f);
			HudSnapshot s = SelfTestSnapshot(1, &car, Vector3(0.0f, 0.9175f, 0.0f), true);
			s.nameTagCars[0].slot = 0;
			s.nameTagCars[0].team = 0;
			const Content c = Build(s, &layout);
			check("own_car_not_drawn", !c.tags[0].drawn && c.drawCount == 0);
		}
		// 6. ボールが手前で重なっても、濃さは距離だけで決まる(隠れ方は描くときに画素ごと。以前の「濃さを下げる」規則は撤去した)。
		//    ボールの画面上の円は RPC の値として求める。
		{
			const Vector3 car(0.0f, 0.3f, 46.0f);
			const Vector3 target = AnchorOf(car) + Vector3(0.0f, 1.2f, 0.0f);
			const Vector3 ball = kSelfTestEye + (target - kSelfTestEye) * (50.0f / (target.z - kSelfTestEye.z));	// 名札の札の中ほどを通る視線の上、z=0
			const Content c = Build(SelfTestSnapshot(1, &car, ball, true), &layout);
			const Tag& t = c.tags[0];
			check("ball_circle_still_computed", c.ballOnScreen && c.ballRadius > 1.0f);
			check("ball_in_front_alpha_is_distance_alpha", t.drawn && std::fabs(t.alpha - t.distanceAlpha) < 1.0e-6f);
		}
		// 7. Layout が無い(RPC のヘッドレスなど): 札とボールの円は求めないが、奥行きは求める。カメラの値が無ければ何も求めない。
		{
			const Vector3 car(0.0f, 0.3f, 46.0f);
			const Content c = Build(SelfTestSnapshot(1, &car, Vector3(0.0f, 0.9175f, 0.0f), true), nullptr);
			check("no_layout_no_plate_but_depth", !c.tags[0].hasPlate && !c.ballOnScreen && c.tags[0].drawn && c.tags[0].depthNdc < 1.0f);
			HudSnapshot s = SelfTestSnapshot(1, &car, Vector3(0.0f, 0.9175f, 0.0f), true);
			s.cameraValid = false;
			const Content c2 = Build(s, &layout);
			check("no_camera_nothing", !c2.tags[0].onScreen && c2.tags[0].depthNdc == 1.0f && c2.tags[0].eligible);
		}
		// 8. 寄せる量の範囲(一時スライダーの値は 0〜5m に収める)。
		{
			SetDepthBias(-1.0f);
			const bool lo = DepthBias() == 0.0f;
			SetDepthBias(9.0f);
			const bool hi = DepthBias() == 5.0f;
			check("bias_clamped_0_5", lo && hi);
		}

		SetDepthBias(savedBias);
		char buf[64];
		std::snprintf(buf, sizeof(buf), "OK pass=%d fail=%d", pass, fail);
		report = buf;
		if (fail > 0) {
			report += " failed:" + failed;
		}
		return fail;
	}

} // namespace NameTagText
