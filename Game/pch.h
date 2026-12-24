#pragma once
//==============================================================================
// pch.h  -  Precompiled header for the Game project.
//
//   This header is force-included (/FI) into every .cpp file in the project
//   (see Game.vcxproj -> ForcedIncludeFiles). It exists purely to make builds
//   fast: Windows.h, D3D11, and the STL containers below are large and almost
//   never change, so the compiler only has to parse them once per build
//   instead of once per .cpp file.
//
//   Do NOT add project headers here that change frequently during normal
//   development (scenes, gameplay classes, physics, etc.) - that would
//   defeat the purpose of the PCH by forcing a full rebuild every time you
//   touch one of them. commontypes.h is the one exception: it is used by
//   nearly every file and changes extremely rarely.
//
//   imgui.h is deliberately NOT included here, even though it is also used
//   by many files. Dear ImGui's own backend source files (imgui.cpp,
//   imgui_widgets.cpp, imgui_draw.cpp, imgui_tables.cpp) rely on including
//   imgui.h themselves for the first time, with IMGUI_DEFINE_MATH_OPERATORS
//   defined right before that include. If this PCH forced imgui.h into
//   every .cpp (including imgui's own), imgui.h's header guard would
//   already be "closed" by the time those files run their own include,
//   and IMGUI_DEFINE_MATH_OPERATORS would never take effect - producing
//   the "#define IMGUI_DEFINE_MATH_OPERATORS _BEFORE_ including imgui.h"
//   #error. Every file that actually uses ImGui (DebugUI.h, ArenaScene.cpp,
//   Application.cpp) already includes imgui.h itself, so nothing is lost
//   by leaving it out of the PCH - this just avoids a whole class of
//   "PCH silently pre-empts a third-party header's expected include order"
//   bugs, not only this one instance of it.
//==============================================================================

// --- Windows / Direct3D 11 ---------------------------------------------------
#include <Windows.h>
#include <wrl/client.h>
#include <d3d11.h>
#include <d3dcompiler.h>

// --- C++ standard library (heavy, stable, used almost everywhere) -----------
#include <string>
#include <vector>
#include <unordered_map>
#include <map>
#include <memory>
#include <functional>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cassert>

// --- Math (DirectXTK SimpleMath, header-only - see ThirdParty/SimpleMath.h) -
#include <DirectXMath.h>

// --- Project-wide math aliases (Vector3 / Matrix4x4 / Color / Quaternion) ---
#include "system/commontypes.h"

// NOTE: imgui.h is intentionally NOT forced-included here - see comment block
// above. Files that use ImGui include "system/imgui/imgui.h" themselves.
