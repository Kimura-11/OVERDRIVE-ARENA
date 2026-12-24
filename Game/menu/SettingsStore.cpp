#include "SettingsStore.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include "../assist/AssistSettings.h"
#include "../camera/CameraSettings.h"
#include "../sound/SoundSettings.h"
#include "../system/InputBindingStore.h"
#include "../system/RenderSettings.h"

namespace Menu {
namespace SettingsStore {

	namespace {
		// 範囲・刻みは「ユーザーに見せる単位」の目盛り(距離はuuで10刻み・高さは5刻み。保存の単位はメートルなので 0.1・0.05)。
		const RowInfo kInfo[kRowCount] = {
			{ "cam_fov",       60.0f, 140.0f, 1.0f },
			{ "cam_distance",  0.5f,  6.0f,   0.1f },
			{ "cam_height",    0.0f,  3.0f,   0.05f },
			{ "cam_angle",     -30.0f, 30.0f, 1.0f },
			{ "cam_stiffness", 0.0f,  1.0f,   0.05f },
			{ "cam_swivel",    0.5f,  10.0f,  0.5f },
			{ "snd_master",    0.0f,  1.0f,   0.05f },
			{ "snd_bgm",       0.0f,  1.0f,   0.05f },
			{ "snd_sfx",       0.0f,  1.0f,   0.05f },
			{ "snd_ui",        0.0f,  1.0f,   0.05f },
			{ "gfx_shadow",    0.0f,  3.0f,   1.0f },	// 影: 0=オフ、1=低、2=中、3=高(グラフィックのタブ。2026-12-01)
			{ "ast_steerslow", 0.0f,  1.0f,   1.0f },	// ハンドル操作のスローダウン: 0=オフ、1=オン(アシストのタブ。2026-12-05)
		};

		// アシストの行と、AssistSystem に登録した名前の対応(Row::AstSteerSlow から順に)。
		constexpr int kFirstAssistRow = static_cast<int>(Row::AstSteerSlow);
		const char* const kAssistNames[] = {
			"SteerSlow",
		};
		constexpr int kAssistRowCount = static_cast<int>(sizeof(kAssistNames) / sizeof(kAssistNames[0]));
		static_assert(kFirstAssistRow + kAssistRowCount == kRowCount, "assist rows must be the last rows and match kAssistNames");

		bool s_dirtyCamera = false;
		bool s_dirtySound = false;
		bool s_dirtyControls = false;	// キーの割り当て(KeyBindings.ini)
		bool s_dirtyGraphics = false;	// グラフィックのタブ(Render.ini の ShadowQuality の1行だけ)
		bool s_dirtyAssist = false;		// アシストのタブ(Assist.ini の「<アシスト名>/Enabled」の行だけ)
		std::chrono::steady_clock::time_point s_lastChange;
		int s_saveCount = 0;
		int s_revisionCount = 0;

		bool IsCamera(Row row) { return static_cast<int>(row) <= static_cast<int>(Row::CamSwivel); }
		bool IsGraphics(Row row) { return row == Row::GfxShadow; }
		bool IsAssist(Row row) { return static_cast<int>(row) >= kFirstAssistRow && static_cast<int>(row) < kRowCount; }

		SoundSettings::Volume VolumeOf(Row row)
		{
			switch (row) {
			case Row::SndMaster: return SoundSettings::Volume::Master;
			case Row::SndBgm: return SoundSettings::Volume::Bgm;
			case Row::SndSfx: return SoundSettings::Volume::Sfx;
			default: return SoundSettings::Volume::Ui;
			}
		}

		float Snap(Row row, float value)
		{
			const RowInfo& info = Info(row);
			const float clamped = std::clamp(value, info.minValue, info.maxValue);
			const float idx = std::floor((clamped - info.minValue) / info.step + 0.5f);
			return std::clamp(info.minValue + idx * info.step, info.minValue, info.maxValue);
		}

		void MarkDirty(Row row)
		{
			(IsCamera(row) ? s_dirtyCamera : IsGraphics(row) ? s_dirtyGraphics : IsAssist(row) ? s_dirtyAssist : s_dirtySound) = true;
			s_lastChange = std::chrono::steady_clock::now();
		}

		void SaveNow()
		{
			if (s_dirtyCamera) {
				CameraSettings::Save();
				s_dirtyCamera = false;
				++s_saveCount;
			}
			if (s_dirtySound) {
				SoundSettings::Save();
				s_dirtySound = false;
				++s_saveCount;
			}
			if (s_dirtyControls) {
				InputBindingStore::Save();
				s_dirtyControls = false;
				++s_saveCount;
			}
			if (s_dirtyGraphics) {
				RenderSettings::SaveShadowQuality();	// Render.ini の ShadowQuality の1行だけ(ほかの行はそのまま)
				s_dirtyGraphics = false;
				++s_saveCount;
			}
			if (s_dirtyAssist) {
				AssistSettings::SaveEnabled(kAssistNames, kAssistRowCount);	// Assist.ini の「<アシスト名>/Enabled」の行だけ(ほかの行はそのまま)
				s_dirtyAssist = false;
				++s_saveCount;
			}
		}
	}

	const RowInfo& Info(Row row)
	{
		return kInfo[static_cast<int>(row)];
	}

	bool FromId(const char* id, Row& out)
	{
		if (!id) return false;
		for (int i = 0; i < kRowCount; ++i) {
			if (std::strcmp(kInfo[i].id, id) == 0) {
				out = static_cast<Row>(i);
				return true;
			}
		}
		return false;
	}

	const char* AssistNameOf(Row row)
	{
		return IsAssist(row) ? kAssistNames[static_cast<int>(row) - kFirstAssistRow] : nullptr;
	}

	int TabRowCount(int tab)
	{
		if (tab == 0) return 6;
		if (tab == 2) return 4;
		if (tab == 3) return 1;
		if (tab == kAssistTab) return kAssistRowCount;
		return 0;
	}

	Row TabRow(int tab, int index)
	{
		if (tab == kAssistTab) return static_cast<Row>(kFirstAssistRow + index);
		if (tab == 3) return static_cast<Row>(static_cast<int>(Row::GfxShadow) + index);
		return static_cast<Row>((tab == 2 ? static_cast<int>(Row::SndMaster) : static_cast<int>(Row::CamFov)) + index);
	}

	float Get(Row row)
	{
		if (IsCamera(row)) {
			const CameraSettings::Values& v = CameraSettings::Get();
			switch (row) {
			case Row::CamFov: return v.fov;
			case Row::CamDistance: return v.distance;
			case Row::CamHeight: return v.height;
			case Row::CamAngle: return v.angle;
			case Row::CamStiffness: return v.stiffness;
			default: return v.swivel;
			}
		}
		if (IsGraphics(row)) {
			return static_cast<float>(RenderSettings::GetShadowQuality());
		}
		if (IsAssist(row)) {
			return AssistSettings::IsEnabled(AssistNameOf(row)) ? 1.0f : 0.0f;
		}
		SoundSettings::EnsureLoaded();
		return SoundSettings::GetVolume(VolumeOf(row));
	}

	float Default(Row row)
	{
		if (IsCamera(row)) {
			const CameraSettings::Values v = CameraSettings::Defaults();
			switch (row) {
			case Row::CamFov: return v.fov;
			case Row::CamDistance: return v.distance;
			case Row::CamHeight: return v.height;
			case Row::CamAngle: return v.angle;
			case Row::CamStiffness: return v.stiffness;
			default: return v.swivel;
			}
		}
		if (IsGraphics(row)) {
			return 0.0f;	// 影の既定はオフ
		}
		if (IsAssist(row)) {
			return AssistSettings::DefaultEnabled(AssistNameOf(row)) ? 1.0f : 0.0f;	// 登録時の既定(SteerSlow はオン)
		}
		return SoundSettings::DefaultVolume(VolumeOf(row));
	}

	bool Set(Row row, float value)
	{
		const float snapped = Snap(row, value);
		if (std::fabs(snapped - Get(row)) < 1.0e-6f) {
			return false;
		}
		if (IsCamera(row)) {
			CameraSettings::Values v = CameraSettings::Get();
			switch (row) {
			case Row::CamFov: v.fov = snapped; break;
			case Row::CamDistance: v.distance = snapped; break;
			case Row::CamHeight: v.height = snapped; break;
			case Row::CamAngle: v.angle = snapped; break;
			case Row::CamStiffness: v.stiffness = snapped; break;
			default: v.swivel = snapped; break;
			}
			CameraSettings::Set(v);
		} else if (IsGraphics(row)) {
			RenderSettings::SetShadowQuality(static_cast<int>(std::lround(snapped)));
		} else if (IsAssist(row)) {
			AssistSettings::SetEnabled(AssistNameOf(row), snapped > 0.5f);
		} else {
			SoundSettings::SetVolume(VolumeOf(row), snapped);
		}
		MarkDirty(row);
		++s_revisionCount;
		return true;
	}

	void MarkControlsChanged()
	{
		s_dirtyControls = true;
		s_lastChange = std::chrono::steady_clock::now();
		++s_revisionCount;
	}

	void ResetTab(int tab)
	{
		if (tab == 1) {
			// 操作タブ: キーボードと Xbox の割り当てを既定値へ(ジョイスティックの割り当ては触らない)。
			InputBindingStore::ResetKeyboardAndXbox();
			MarkControlsChanged();
			return;
		}
		const int n = TabRowCount(tab);
		for (int i = 0; i < n; ++i) {
			const Row row = TabRow(tab, i);
			// 既定値は目盛りに乗っていないことがある(例: 角度-5・追従0.40は乗る。距離300uu=3.0mは乗る)。乗らなければ、そのまま入れる。
			const float def = Default(row);
			const float current = Get(row);
			if (std::fabs(def - current) < 1.0e-6f) {
				continue;
			}
			if (IsCamera(row)) {
				CameraSettings::Values v = CameraSettings::Get();
				switch (row) {
				case Row::CamFov: v.fov = def; break;
				case Row::CamDistance: v.distance = def; break;
				case Row::CamHeight: v.height = def; break;
				case Row::CamAngle: v.angle = def; break;
				case Row::CamStiffness: v.stiffness = def; break;
				default: v.swivel = def; break;
				}
				CameraSettings::Set(v);
			} else if (IsGraphics(row)) {
				RenderSettings::SetShadowQuality(static_cast<int>(std::lround(def)));
			} else if (IsAssist(row)) {
				AssistSettings::SetEnabled(AssistNameOf(row), def > 0.5f);
			} else {
				SoundSettings::SetVolume(VolumeOf(row), def);
			}
			MarkDirty(row);
			++s_revisionCount;
		}
	}

	void Poll()
	{
		if (!s_dirtyCamera && !s_dirtySound && !s_dirtyControls && !s_dirtyGraphics && !s_dirtyAssist) {
			return;
		}
		const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - s_lastChange).count();
		if (seconds >= 0.5) {
			SaveNow();
		}
	}

	void Flush()
	{
		SaveNow();
	}

	bool Dirty()
	{
		return s_dirtyCamera || s_dirtySound || s_dirtyControls || s_dirtyGraphics || s_dirtyAssist;
	}

	int SaveCount()
	{
		return s_saveCount;
	}

	int RevisionCount()
	{
		return s_revisionCount;
	}

} // namespace SettingsStore
} // namespace Menu
