#pragma once

#include <d3d11.h>
#include <vector>
#include <functional>
#include "../Application.h"

#include "imGui/imgui.h"
#include "imgui/imgui_impl_dx11.h"
#include "imgui/imgui_impl_win32.h"

class DebugUI {
    static std::vector<std::function<void(void)>> m_debugfunction;
    // NOTE(追加): 常に描画されるHUD/画面UI(ブーストメーターHUD、タイトル/リザルト画面の
    // 案内文言など)。RedistDebugFunction経由の一覧とは別枠にしており、F1トグルの影響を
    // 受けず常に描画される(詳細はDebugUI.cppのRender()参照)。
    static std::vector<std::function<void(void)>> m_hudfunction;
public:

    static void Init(ID3D11Device* device, ID3D11DeviceContext* context);

    // デバッグ表示関数の登録
    static void RedistDebugFunction(std::function<void(void)> f);

    // NOTE(追加): 常に描画すべきHUD/画面UI用。F1キーによる表示/非表示トグルの影響を
    // 受けない(ブーストメーターHUD、タイトル/リザルト画面の案内文言などに使う)。
    static void RedistHUDFunction(std::function<void(void)> f);

    // Clear all registered debug callbacks (call when switching scenes so a
    // scene that has already been left cannot keep drawing into later frames).
    static void ClearDebugFunctions();

    static void Render();

    static void DisposeUI();
};
