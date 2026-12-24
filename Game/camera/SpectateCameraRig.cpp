#include "SpectateCameraRig.h"
#include <algorithm>

void SpectateCameraRig::Reset(int carCount)
{
	m_carCount = std::max(1, carCount);
	m_mode = Mode::Director;
	m_followSlot = 0;
	m_serial = 0;
}

int SpectateCameraRig::SelectedIndex() const
{
	switch (m_mode) {
	case Mode::Bot: return m_followSlot;
	case Mode::AutoCam: return AutoCamIndex();
	default: return DirectorIndex();
	}
}

bool SpectateCameraRig::SelectIndex(int index)
{
	if (index < 0 || index >= EntryCount() || index == SelectedIndex()) {
		return false;
	}
	if (index < m_carCount) {
		m_mode = Mode::Bot;
		m_followSlot = index;
	} else if (index == DirectorIndex()) {
		m_mode = Mode::Director;	// 追う車はそのまま(ディレクターが次の判断で決める)
	} else {
		m_mode = Mode::AutoCam;
	}
	++m_serial;
	return true;
}

bool SpectateCameraRig::Step(int dir)
{
	const int n = EntryCount();
	const int step = (dir < 0) ? -1 : 1;
	const int next = ((SelectedIndex() + step) % n + n) % n;
	return SelectIndex(next);
}

bool SpectateCameraRig::SetMode(int mode)
{
	if (mode < 1 || mode > 3 || static_cast<int>(m_mode) == mode) {
		return false;
	}
	m_mode = static_cast<Mode>(mode);
	++m_serial;
	return true;
}

bool SpectateCameraRig::SetFollowSlot(int slot)
{
	if (slot < 0 || slot >= m_carCount || slot == m_followSlot) {
		return false;
	}
	m_followSlot = slot;
	++m_serial;
	return true;
}