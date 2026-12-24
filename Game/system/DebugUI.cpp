#include "DebugUI.h"
#include "InputManager.h"
#include "Hud2D.h"

std::vector<std::function<void(void)>> DebugUI::m_debugfunction;
std::vector<std::function<void(void)>> DebugUI::m_hudfunction;

void DebugUI::Init(ID3D11Device* device, ID3D11DeviceContext* context) 
{

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImGuiIO& io = ImGui::GetIO();
    io = ImGui::GetIO();
    io.ConfigFlags |= ImGuiConfigFlags_NavEnableKeyboard;     // キーボード操作を有効化
    // NOTE(修正): 以前はDear ImGuiのWin32バックエンドに、XInputコントローラー0を
    // 直接読み取らせて、ImGui自身のゲームパッドナビゲーション(ウィジェット間の
    // フォーカス移動、フォーカス中のウィジェットの「押下」、スライダーのドラッグ操作)
    // に使わせていた。これはこのプロジェクト独自のCXInputポーリングとは完全に別物であるため、
    // コントローラーで車を操作すると、デバッグUIパネルも同時に反応してしまっていた。
    // 現在は無効化している。上記のキーボードナビゲーションには影響しない。
    // io.ConfigFlags |= ImGuiConfigFlags_NavEnableGamepad;      // ゲームパッド操作を有効化

    // Dear ImGuiのスタイルを設定
    ImGui::StyleColorsDark();
    //ImGui::StyleColorsLight();

    io.Fonts->Clear();

    ImFontConfig cfg;
    cfg.OversampleH = 2;
    cfg.OversampleV = 1;
    cfg.MergeMode = false;

    // メイリオ or Yu Gothic を推奨（Windows 11 標準搭載）
    io.Fonts->AddFontFromFileTTF(
        "C:\\Windows\\Fonts\\meiryo.ttc",
        18.0f,
        &cfg,
        io.Fonts->GetGlyphRangesJapanese()   // ← ここが重要
    );
    // Russo One for the Hud2D facade. Added AFTER the default font so the existing HUD keeps using it.
    Hud2D::LoadFonts();

    io.Fonts->Build();

    // プラットフォーム/レンダラーバックエンドをセットアップ
    ImGui_ImplWin32_Init(Application::GetWindow());
    ImGui_ImplDX11_Init(device, context);
}

void DebugUI::DisposeUI() {
    // 後片付け
    ImGui_ImplDX11_Shutdown();
    ImGui_ImplWin32_Shutdown();
    ImGui::DestroyContext();
}

// デバッグ表示関数の登録
void DebugUI::RedistDebugFunction(std::function<void(void)> f) {
    m_debugfunction.push_back(std::move(f));
}

// 常に描画するHUD/画面UI関数の登録(F1トグルの影響を受けない)
void DebugUI::RedistHUDFunction(std::function<void(void)> f) {
    m_hudfunction.push_back(std::move(f));
}

void DebugUI::ClearDebugFunctions() {
    m_debugfunction.clear();
    m_hudfunction.clear();
}

void DebugUI::Render() {
    // ImGuiの新しいフレームを開始
    ImGui_ImplDX11_NewFrame();
    ImGui_ImplWin32_NewFrame();
    ImGui::NewFrame();

#ifdef _DEBUG
    // NOTE(追加): F1キーでデバッグ用ImGui(このFPSパネルおよびRedistDebugFunctionで登録
    // された各種デバッグパネル)の表示/非表示を切り替える。ブーストメーターHUDやタイトル/
    // リザルト画面の案内文言はRedistHUDFunction経由で登録されており、実際のゲームUIで
    // あるため、このトグルの影響を受けず常に描画される(下記参照)。
    static bool debugVisible = true;
    if (CInputManager::GetInstance().IsKeyTriggered(DIK_F1)) {
        debugVisible = !debugVisible;
    }

    if (debugVisible) {
        // ウィンドウとデバッグ情報の描画
        ImGui::SetNextWindowPos(ImVec2(20.0f, 40.0f), ImGuiCond_FirstUseEver); // y=40: stay below the main menu bar
        ImGui::Begin("Debug Information");
        ImGuiIO& io = ImGui::GetIO();
        ImGui::Text("Application average %.3f ms/frame (%.1f FPS)", 1000.0f / io.Framerate, io.Framerate);
        ImGui::TextDisabled("F1: デバッグUIの表示/非表示切替");
        ImGui::End();

        // デバッグ関数の実行
        for (auto& f : m_debugfunction)
        {
            f();
        }
    }
#endif

    // 常に描画するHUD関数の実行(ブーストメーターHUD、タイトル/リザルト画面の案内文言など)
    for (auto& f : m_hudfunction)
    {
        f();
    }

    // フレームのレンダリングを完了
    // Hud2D debug test sheet (Debug builds only; does nothing in Release or while hidden)
    Hud2D::DrawTestSheet();

    ImGui::Render();
    ImGui_ImplDX11_RenderDrawData(ImGui::GetDrawData());
}
