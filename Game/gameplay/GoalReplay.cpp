#include "GoalReplay.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include "../system/TuningStore.h"

namespace GoalReplay {

Params& GetParams()
{
	static Params instance;
	return instance;
}

int& EnabledOverride()
{
	static int value = -1;
	return value;
}

bool IsEnabled()
{
	const int o = EnabledOverride();
	return o >= 0 ? (o != 0) : GetParams().enabled;
}

void DrawTuningUI()
{
	Params& p = GetParams();
	if (Tune::TreeNode("Replay")) {
		Tune::Checkbox("ReplayEnabled", &p.enabled);
		Tune::SliderFloat("ReplayPreSeconds", &p.preSeconds, 1.0f, 10.0f);
		Tune::SliderFloat("ReplayPostSeconds", &p.postSeconds, 0.0f, 5.0f);
		Tune::TreePop();
	}
}

Recorder::Recorder()
{
	m_frames = new Frame[kCapacity];
}

Recorder::~Recorder()
{
	delete[] m_frames;
	m_frames = nullptr;
}

void Recorder::Clear()
{
	m_head = 0;
	m_count = 0;
	m_hasGoal = false;
	m_goalTime = 0.0;
	m_playing = false;
	m_playStart = m_playEnd = m_playElapsed = 0.0;
}

void Recorder::Record(float deltaSeconds, const Frame& frame)
{
	const auto t0 = std::chrono::steady_clock::now();
	m_clock += static_cast<double>(deltaSeconds);
	Frame& dst = m_frames[m_head];
	dst = frame;
	dst.time = m_clock;
	m_head = (m_head + 1) % kCapacity;
	if (m_count < kCapacity) {
		++m_count;
	}
	const double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - t0).count();
	m_recordMicrosTotal += us;
	m_recordMicrosMax = std::max(m_recordMicrosMax, us);
	++m_recordCalls;
}

double Recorder::OldestTime() const
{
	return m_count > 0 ? m_frames[IndexOf(0)].time : 0.0;
}

double Recorder::NewestTime() const
{
	return m_count > 0 ? m_frames[IndexOf(m_count - 1)].time : 0.0;
}

bool Recorder::FrameAt(int i, Frame& out) const
{
	if (i < 0 || i >= m_count) {
		return false;
	}
	out = m_frames[IndexOf(i)];
	return true;
}

bool Recorder::Sample(double t, Frame& out) const
{
	if (m_count <= 0) {
		return false;
	}
	const Frame& first = m_frames[IndexOf(0)];
	const Frame& last = m_frames[IndexOf(m_count - 1)];
	if (t <= first.time) {
		out = first;
		return true;
	}
	// 記録したフレームの時刻との差がこれ以下なら、そのフレームそのものとみなす(再生の時刻は dt を足していくので、丸めの誤差がある)。
	constexpr double kSnap = 1.0e-6;
	if (t >= last.time - kSnap) {
		out = last;
		return true;
	}
	// t を挟む2つのフレーム(a.time <= t < b.time)を二分探索で探す。
	int lo = 0;
	int hi = m_count - 1;
	while (hi - lo > 1) {
		const int mid = (lo + hi) / 2;
		if (m_frames[IndexOf(mid)].time <= t + kSnap) {
			lo = mid;
		} else {
			hi = mid;
		}
	}
	const Frame& a = m_frames[IndexOf(lo)];
	const Frame& b = m_frames[IndexOf(hi)];
	const double span = b.time - a.time;
	const float f = span > 1.0e-9 ? std::clamp(static_cast<float>((t - a.time) / span), 0.0f, 1.0f) : 0.0f;
	if (f <= 1.0e-5f) {
		out = a;	// 記録したフレームちょうど(補間しない。ヘッドレスの dt が一定のときは常にここ)
		out.time = t;
		return true;
	}
	// 車輪の角度・ブーストの有無・ボールが見えるかは直前のフレーム a の値(補間しない)。位置・向き・速度だけ補間する。
	out = a;
	out.time = t;
	const int n = std::min(a.carCount, b.carCount);
	for (int s = 0; s < n; ++s) {
		out.cars[s].position = Vector3::Lerp(a.cars[s].position, b.cars[s].position, f);
		out.cars[s].rotation = Quaternion::Slerp(a.cars[s].rotation, b.cars[s].rotation, f);
		out.cars[s].velocity = Vector3::Lerp(a.cars[s].velocity, b.cars[s].velocity, f);
	}
	out.ball.position = Vector3::Lerp(a.ball.position, b.ball.position, f);
	out.ball.rotation = Quaternion::Slerp(a.ball.rotation, b.ball.rotation, f);
	return true;
}

void Recorder::MarkGoal()
{
	if (m_count <= 0) {
		m_hasGoal = false;
		return;
	}
	m_hasGoal = true;
	m_goalTime = NewestTime();
	// ゴールのフレームは、描画される時点ではボールが物理の世界から外れていて描かれない(ゴールの判定の後で外すため、記録の時点では見えている)。
	// 元の画面と同じにするため、記録したそのフレームのボールを「見えない」にする。
	m_frames[IndexOf(m_count - 1)].ball.visible = false;
}

bool Recorder::BeginPlayback(float preSeconds, float postSeconds)
{
	m_playing = false;
	if (m_count <= 0 || !m_hasGoal) {
		return false;
	}
	// 始まり: ゴールの preSeconds 前以降で最初に記録したフレームの時刻(記録の一番古いフレームより前にはしない)。
	// フレームの時刻に合わせるので、dt が一定(ヘッドレス)なら再生の各フレームは記録したフレームそのものになる。
	const double want = m_goalTime - static_cast<double>(std::max(0.0f, preSeconds));
	double start = OldestTime();
	for (int i = 0; i < m_count; ++i) {
		const double ti = m_frames[IndexOf(i)].time;
		if (ti >= want - 1.0e-6) {
			start = ti;
			break;
		}
	}
	const double end = std::min(NewestTime(), m_goalTime + static_cast<double>(std::max(0.0f, postSeconds)));
	if (end < start) {
		return false;
	}
	m_playStart = start;
	m_playEnd = end;
	m_playElapsed = 0.0;
	m_playing = true;
	return true;
}

bool Recorder::AdvancePlayback(float deltaSeconds)
{
	if (!m_playing) {
		return false;
	}
	m_playElapsed += static_cast<double>(deltaSeconds);
	// 終わりの時刻を(丸めの誤差を除いて)過ぎたら終わり。終わりの時刻ちょうどのフレームは再生する。
	return PlaybackTime() <= m_playEnd + 1.0e-6;
}

}	// namespace GoalReplay
