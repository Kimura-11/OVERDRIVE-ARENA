#pragma once
//==============================================================================
// CameraSettings.h
//
//   設定画面(menu/SettingsStore)が読み書きする、カメラの6つの設定値の置き場(段階5a)。
//   セレクト画面にはカメラ(CameraChase)が無い(ArenaSceneが持つ)ので、設定画面は CameraChase ではなく、ここの静的な値を変える。
//   ArenaScene は毎フレーム Revision() を見て、変わっていたら ApplyTo(m_camera) で自分のカメラへ反映する(コールバックは使わない。
//   SceneManager が前のシーンの dispose() を呼ばない(既知の問題(H))ため、登録した関数が残って危ないので)。
//
//   値の持ち主は settings/Camera.ini(キーは「RL設定/Distance」など。CameraChase::DrawTuningUI の項目と同じ)。
//   - 最初に使うとき、使い捨ての CameraChase に Camera.ini を読み込ませて6つの値を取る(既定値は CameraChase 自身のもの=ここに二重に持たない)。
//     使い捨ての CameraChase は GPU資源を作らない(Camera の既定の生成と SetFovDegrees だけ)ので、セレクト画面でも安全。
//   - 保存は、使い捨ての CameraChase に Camera.ini を読み込み直し(ほかの項目は今のファイルの値のまま)、6つだけ上書きして SaveGroup する。
//   - DebugビルドのImGui(CameraChase::DrawTuningUI の「RL設定」)で値を動かしたときは NoteChanged で、ここの値も合わせる(ずれないように)。
//==============================================================================

class CameraChase;

namespace CameraSettings {

	enum class Field { Distance, Height, Fov, Angle, Stiffness, Swivel };

	struct Values {
		float distance = 3.0f;		// [m]
		float height = 0.9f;		// [m]
		float fov = 110.0f;			// 水平FOV [度]
		float angle = -5.0f;		// [度]
		float stiffness = 0.40f;
		float swivel = 4.0f;
	};

	// 今の値(最初の呼び出しで Camera.ini から読む)。
	const Values& Get();
	// 既定値(CameraChase の既定値)。
	Values Defaults();
	// 値を置き換える。変わっていれば Revision() が増える。保存はしない(Save を呼ぶ)。
	void Set(const Values& values);
	// 値が変わるたびに増える番号。
	unsigned Revision();
	// 6つの値を CameraChase へ書き込む。
	void ApplyTo(CameraChase& camera);
	// Camera.ini へ保存する(6項目だけ更新し、ほかの項目は今のファイルの値のまま)。
	bool Save();
	// DebugビルドのImGui(CameraChase::DrawTuningUI)から1項目の変更を知らせる。読み込み中・保存中の呼び出しは無視する。
	void NoteChanged(Field field, float value);

} // namespace CameraSettings
