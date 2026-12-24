#pragma once
//==============================================================================
// NoopAssist.h
//
//   何もしないアシスト(基盤の動作確認用)。有効にしても入力も速度も変えない。
//   保存しないテスト用の値が3つ(Probe*。既定0=何もしない)あり、0以外にすると、書き換えの口と速度を足す口が
//   本当に車まで届いていることを確かめられる(tests/headless/assist_off_identical.ps1 の反証の確認)。
//     ProbeSteer   : ステア入力に足す値(-1〜1)×強さ
//     ProbeAccel   : 車の前方向へ足す加速度[m/s^2]×強さ(足される速度は ×dt)
//     ProbeYawAccel: 車の上方向まわりに足す角加速度[rad/s^2]×強さ(足される角速度は ×dt)
//   RPC: SET_ASSIST name=noop probe_steer= probe_accel= probe_yaw=
//==============================================================================
#include "../IAssist.h"

class NoopAssist : public Assist::IAssist {
public:
	// name は保存キーの階層名とRPCの name= になる(既定 "Noop")。同じクラスを別名で並べると、連鎖の確認ができる(通常は1つだけ登録する)。
	explicit NoopAssist(const char* name = "Noop") : m_name(name) {}
	const char* Name() const override { return m_name; }
	void ModifyInput(const Assist::Context& ctx, float strength, CarInput& input) override;
	void AddAcceleration(const Assist::Context& ctx, float strength, const CarInput& finalInput, Assist::Actuator& actuator) override;
	void DrawTuningUI() override;
	bool SetParam(const char* key, float value) override;

private:
	const char* m_name;	// 文字列リテラルを渡すこと(コピーしない)
	// 保存しないテスト用の値(既定0)。
	float m_probeSteer = 0.0f;
	float m_probeAccel = 0.0f;
	float m_probeYawAccel = 0.0f;
};
