//-----------------------------------------------------------------------------
// Includes
//-----------------------------------------------------------------------------
#include <Windows.h>
#include <cstdint>
#include "Application.h"
#include "resource.h"
#include "game.h"
#include "AppConfig.h"
#include "system/imgui/imgui.h"
#include "system/renderer.h"
#include "system/RenderSettings.h"
#include "system/Logger.h"
#include <ShellScalingApi.h>
#pragma comment(lib, "shcore.lib")

//-----------------------------------------------------------------------------
// Display mode state (borderless fullscreen / windowed).
//-----------------------------------------------------------------------------
namespace
{
    // The windowed style (same as before the fullscreen support: a caption, no resizing).
    constexpr DWORD kWindowedStyle = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU;

    bool     s_fullscreen = false;          // true while the window is the borderless fullscreen window
    RECT     s_windowedRect = {};           // outer rectangle of the window while it was windowed (screen coordinates)
    uint32_t s_windowedClientW = 1280;      // client size the windowed window must have (the constructor arguments)
    uint32_t s_windowedClientH = 720;
    bool     s_sizeDirty = false;           // WM_SIZE reported a client size that has not been applied to the renderer yet
    uint32_t s_pendingW = 0;
    uint32_t s_pendingH = 0;
    bool     s_minimized = false;
    bool     s_rendererReady = false;       // Renderer::Init has run (gameinit); before that only m_Width/m_Height are updated

    DWORD    s_dpiErrorCode = 0;            // SetProcessDpiAwarenessContext failure (0 = succeeded), reported to the log after Logger::Init
    int      s_dpiAwarenessNow = -1;        // awareness actually in effect when it failed

    // Outer window size for a client size at a DPI.
    RECT OuterRectForClient(uint32_t clientW, uint32_t clientH, UINT dpi)
    {
        RECT rc = {};
        rc.right = static_cast<LONG>(clientW);
        rc.bottom = static_cast<LONG>(clientH);
        AdjustWindowRectExForDpi(&rc, kWindowedStyle, FALSE, 0, dpi);
        return rc;
    }

    UINT DpiForMonitor(HMONITOR monitor)
    {
        UINT dpiX = 96, dpiY = 96;
        if (monitor != nullptr && SUCCEEDED(GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpiX, &dpiY)) && dpiX != 0) {
            return dpiX;
        }
        return GetDpiForSystem();
    }
}

//-----------------------------------------------------------------------------
// Constant Values.
//-----------------------------------------------------------------------------
constexpr auto ClassName = TEXT("2026 GM31 ひな形");        //!< ウィンドウクラス名.
constexpr auto WindowName = TEXT("OVERDRIVE ARENA");        //!< ウィンドウ名(タイトルバー・タスクバーに出る文字).

//-----------------------------------------------------------------------------
// Class Static
//-----------------------------------------------------------------------------
HINSTANCE  Application::m_hInst;        //!< インスタンスハンドルです.
HWND       Application::m_hWnd;         //!< ウィンドウハンドルです.
uint32_t   Application::m_Width;        //!< ウィンドウの横幅です.
uint32_t   Application::m_Height;       //!< ウィンドウの縦幅です.

// ImGuiのWin32プロシージャハンドラ(マウス対応)
extern IMGUI_IMPL_API LRESULT ImGui_ImplWin32_WndProcHandler(HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam);

///////////////////////////////////////////////////////////////////////////////
// Application class
///////////////////////////////////////////////////////////////////////////////

/**
 * @brief コンストラクタです.
 * @param width ウィンドウの横幅です.
 * @param height ウィンドウの縦幅です.
 * @details ウィンドウのサイズを初期化し、タイマー精度を設定します。
 */
Application::Application(uint32_t width, uint32_t height)
{
    m_Height = height;
    m_Width = width;
    s_windowedClientW = width;
    s_windowedClientH = height;

    // DPI awareness (Per-Monitor V2): must be set before the first window is created. With it the client area is always in real
    // pixels (the window is not bitmap-scaled by Windows at 125% / 150%), so fullscreen renders at the monitor's native resolution.
    // If it cannot be set (already set by a manifest / compatibility setting, ...), keep going and report it in the log once Logger is up.
    if (!SetProcessDpiAwarenessContext(reinterpret_cast<DPI_AWARENESS_CONTEXT>(-4)))   // DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2
    {
        s_dpiErrorCode = GetLastError();
        s_dpiAwarenessNow = static_cast<int>(GetAwarenessFromDpiAwarenessContext(GetThreadDpiAwarenessContext()));
    }

    timeBeginPeriod(1);
}

/**
 * @brief デストラクタです.
 * @details タイマー精度を元に戻します。
 */
Application::~Application()
{
    timeEndPeriod(1);
}

/**
 * @brief アプリケーションを実行します.
 * @details 初期化に成功した場合、メインループを開始します。
 */
void Application::Run()
{
    // NOTE(追加): ヘッドレスモード(--headless、AppConfig.h参照)のコマンドライン解析を
    // ここで一度だけ行う。以前のセッションでAppConfig/DebugRpcServer/DebugCommandDispatcher
    // 自体は実装済みだったが、この呼び出しが無かったためGetAppConfig().headlessが常にfalseの
    // ままで、--headlessを付けて起動しても通常モードと同じ挙動になっていた(配線漏れ)。
    SetAppConfig(ParseAppConfig());

    if (InitApp())
    {
        MainLoop();
    }

    TermApp();
}

/**
 * @brief アプリケーションの初期化を行います.
 * @return 初期化が成功した場合にtrueを返します。
 * @details ウィンドウの初期化が含まれます。
 */
bool Application::InitApp()
{
    // ウィンドウの初期化.
    if (!InitWnd())
    {
        return false;
    }

    // 正常終了.
    return true;
}

/**
 * @brief アプリケーションの終了処理を行います.
 * @details ウィンドウの終了処理が含まれます。
 */
void Application::TermApp()
{
    // ウィンドウの終了処理.
    TermWnd();
}

/**
 * @brief ウィンドウを初期化します.
 * @return 初期化に成功した場合にtrueを返します。
 * @details ウィンドウクラスの登録とウィンドウの生成を行います。
 */
bool Application::InitWnd()
{
    // インスタンスハンドルを取得.
    auto hInst = GetModuleHandle(nullptr);
    if (hInst == nullptr)
    {
        return false;
    }

    // ウィンドウの設定.
    WNDCLASSEX wc = {};
    wc.cbSize = sizeof(WNDCLASSEX);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    // ウィンドウのアイコン(タイトルバーの左上・タスクバー・Alt+Tab)は、exe に入れたアイコン(Game.rc の IDI_APP_ICON)。
    // 大きいアイコンと小さいアイコンを、システムの大きさで別々に読む(.ico の中から近い大きさの絵が選ばれる)。
    // 読めないときは今までの既定のアイコン。
    HICON iconBig = static_cast<HICON>(LoadImage(hInst, MAKEINTRESOURCE(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR | LR_SHARED));
    HICON iconSmall = static_cast<HICON>(LoadImage(hInst, MAKEINTRESOURCE(IDI_APP_ICON), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR | LR_SHARED));
    wc.hIcon = (iconBig != nullptr) ? iconBig : LoadIcon(hInst, IDI_APPLICATION);
    wc.hCursor = LoadCursor(hInst, IDC_ARROW);
    wc.hbrBackground = GetSysColorBrush(COLOR_BACKGROUND);
    wc.lpszMenuName = nullptr;
    wc.lpszClassName = ClassName;
    wc.hIconSm = (iconSmall != nullptr) ? iconSmall : LoadIcon(hInst, IDI_APPLICATION);

    // ウィンドウの登録.
    if (!RegisterClassEx(&wc))
    {
        return false;
    }

    // インスタンスハンドル設定.
    m_hInst = hInst;

    // ウィンドウのサイズを設定(クライアント領域がm_Width x m_Heightになる外枠の大きさを、システムのDPIで求める).
    // 全画面で起動する場合も、まず今までと同じウィンドウを作り(ウィンドウに戻すときの位置になる)、表示する前に全画面へ切り替える.
    const DWORD style = kWindowedStyle;
    const RECT rc = OuterRectForClient(m_Width, m_Height, GetDpiForSystem());

    // ウィンドウを生成.
    m_hWnd = CreateWindowEx(
        0,
        ClassName,
        WindowName,
        style,
        CW_USEDEFAULT,
        CW_USEDEFAULT,
        rc.right - rc.left,
        rc.bottom - rc.top,
        nullptr,
        nullptr,
        m_hInst,
        nullptr);

    if (m_hWnd == nullptr)
    {
        return false;
    }

    // 起動時の表示モード(優先順位は上から。AppConfig.h参照): --windowed > --headless(常にウィンドウ) > --fullscreen > --rpc(ウィンドウ) > 保存した設定 > 既定(全画面).
    // 表示する前に切り替えるので、ウィンドウが一瞬だけ見えることはない。ここでは保存する設定(Fullscreen)は書き換えない.
    {
        const AppConfig& cfg = GetAppConfig();
        bool startFullscreen;
        if (cfg.windowed || cfg.headless)   startFullscreen = false;
        else if (cfg.fullscreen)            startFullscreen = true;
        else if (cfg.rpc)                   startFullscreen = false;
        else                                startFullscreen = RenderSettings::PeekSavedFullscreen(true);

        if (startFullscreen)
        {
            ApplyFullscreen(true);
        }
    }

    // ウィンドウを表示.
    // NOTE(修正): ヘッドレスモードでは非表示のままにする(AppConfig.hのコメント通り、
    // ウィンドウ自体はD3Dのスワップチェイン作成に必要なため生成は行うが、画面には出さない)。
    ShowWindow(m_hWnd, GetAppConfig().headless ? SW_HIDE : SW_SHOWNORMAL);

    // ウィンドウを更新.
    UpdateWindow(m_hWnd);

    // ウィンドウにフォーカスを設定.
    // NOTE(修正 2026-11-24): ヘッドレスでは呼ばない。SetFocus は窓をアクティブにもするので、非表示の窓が前面(フォアグラウンド)になり、
    // テストを流している間、人が使っている別のアプリからキーボードの入力先を奪っていた(記録: 起動から約0.3秒で前面が非表示の Game の窓に替わった)。
    // --rpc と通常の起動は今までどおり呼ぶ。
    if (!GetAppConfig().headless)
    {
        SetFocus(m_hWnd);
    }

    // 正常終了.
    return true;
}

/**
 * @brief ウィンドウの終了処理を行います.
 * @details ウィンドウクラスの登録解除を行います。
 */
void Application::TermWnd()
{
    // ウィンドウの登録を解除.
    if (m_hInst != nullptr)
    {
        UnregisterClass(ClassName, m_hInst);
    }

    m_hInst = nullptr;
    m_hWnd = nullptr;
}

/**
 * @brief メインループを実行します.
 * @details メッセージを処理します。WM_QUITメッセージを受け取るまで続きます。
 */
void Application::MainLoop()
{
    MSG msg = {};

    gameinit();
    s_rendererReady = true;     // from here on a client size change also resizes the swap chain (Renderer::Resize)

    // Logger is available only after gameinit(), so the DPI awareness failure from the constructor is reported here (the game keeps running).
    if (s_dpiErrorCode != 0)
    {
        LOG_WARN("App", "SetProcessDpiAwarenessContext(PerMonitorV2) failed (error %lu); the DPI awareness already in effect is %d (0=unaware, 1=system, 2=per-monitor). Continuing.",
            static_cast<unsigned long>(s_dpiErrorCode), s_dpiAwarenessNow);
    }
    LOG_INFO("App", "display mode: %s, client %ux%u, dpi %u", s_fullscreen ? "borderless fullscreen" : "windowed",
        static_cast<unsigned>(m_Width), static_cast<unsigned>(m_Height), static_cast<unsigned>(GetDpiForWindow(m_hWnd)));

    // 2026-12-14: while the game runs with a window, ask Windows not to turn the display off (the title screen is left unattended
    // at the contest). This is a request held by this thread only: the user's power / display settings are not changed, and the
    // request ends when it is cleared below or when the process exits. Not in headless mode (no window).
    const bool keepDisplayOn = !GetAppConfig().headless;
    if (keepDisplayOn)
    {
        const EXECUTION_STATE previous = SetThreadExecutionState(ES_CONTINUOUS | ES_DISPLAY_REQUIRED);
        LOG_INFO("App", "keep the display on while running: %s", previous != 0 ? "requested" : "request failed");
    }

    while (WM_QUIT != msg.message)
    {
        // たまっているウィンドウメッセージを先に全部処理してから、gameloop()を1回だけ呼ぶ。
        // (以前は「メッセージが無いときだけgameloop()を呼ぶ」構造だったため、マウス移動などで
        //  メッセージが連続して届いている間はgameloop()の呼び出し間隔がまだらになり、
        //  物理シミュレーションのdeltaSecondsが不安定になっていた。
        //  メッセージ処理自体は今まで通り行いつつ、gameloop()の呼び出し頻度を安定させるための変更)
        while (PeekMessage(&msg, nullptr, 0, 0, PM_REMOVE) == TRUE)
        {
            if (msg.message == WM_QUIT)
            {
                break;
            }

            TranslateMessage(&msg);
            DispatchMessage(&msg);
        }

        if (msg.message != WM_QUIT)
        {
            // The client size may have changed while the messages were processed (fullscreen toggle, DPI change):
            // resize the swap chain etc. now, before anything is drawn.
            ApplyPendingResize();

            // NOTE(修正): ヘッドレスモード(--headless)ではgameloop()(FPS制御・gamedraw()を
            // 含む通常の描画ループ)の代わりにgameheadlessloop()を呼ぶ(game.hのコメント
            // 「Application::MainLoop()からgameloop()の代わりに呼ばれる想定」で以前から
            // 予告されていたが、この分岐自体が無く未配線だった)。
            if (GetAppConfig().headless)
            {
                gameheadlessloop();
            }
            else
            {
                // ゲームループ
                gameloop();
            }
        }
    }

    if (keepDisplayOn)
    {
        SetThreadExecutionState(ES_CONTINUOUS);     // end the request (back to the user's normal display timeout)
        LOG_INFO("App", "keep the display on: request cleared");
    }

    gamedispose();

}

/**
 * @brief ウィンドウプロシージャです.
 * @param hWnd ウィンドウハンドルです.
 * @param msg メッセージです.
 * @param wp WPARAM パラメータです.
 * @param lp LPARAM パラメータです.
 * @return 処理結果を返します.
 * @details ウィンドウのメッセージを処理します。
 */
LRESULT CALLBACK Application::WndProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (ImGui_ImplWin32_WndProcHandler(hWnd, msg, wp, lp))
        return true;

    switch (msg)
    {
    case WM_DESTROY:
    {
        PostQuitMessage(0);
    }
    break;

    case WM_SIZE:
    {
        // Only remember the new client size here; the swap chain etc. are resized at the top of the next frame (ApplyPendingResize).
        if (wp == SIZE_MINIMIZED)
        {
            s_minimized = true;
        }
        else
        {
            s_minimized = false;
            s_pendingW = static_cast<uint32_t>(LOWORD(lp));
            s_pendingH = static_cast<uint32_t>(HIWORD(lp));
            s_sizeDirty = true;
        }
    }
    break;

    case WM_KEYDOWN:
    {
        // F11 toggles borderless fullscreen (bit 30 of lp = key was already down: ignore auto-repeat).
        if (wp == VK_F11 && (lp & (1 << 30)) == 0 && !GetAppConfig().headless)
        {
            ToggleFullscreen();
            return 0;
        }
    }
    break;

    case WM_SYSKEYDOWN:
    {
        // Alt+Enter toggles borderless fullscreen (the DXGI default handling is disabled in Renderer::Init).
        if (wp == VK_RETURN && (lp & (1 << 30)) == 0 && !GetAppConfig().headless)
        {
            ToggleFullscreen();
            return 0;
        }
    }
    break;

    case WM_SYSCHAR:
    {
        // Swallow the character message of Alt+Enter (otherwise Windows beeps).
        if (wp == VK_RETURN)
        {
            return 0;
        }
    }
    break;

    case WM_SYSCOMMAND:
    {
        // A bare Alt (or F10) press-and-release opens the window's system menu in a modal loop that blocks this thread, so the whole game
        // (physics, drawing, RPC) froze until the next key press. Ignore that keyboard menu activation (lp == 0: no mnemonic character).
        // Alt+Space (the system menu with a mnemonic), Alt+F4 and mouse commands (minimize / maximize / close) are not affected.
        if ((wp & 0xFFF0) == SC_KEYMENU && lp == 0)
        {
            return 0;
        }
    }
    break;

    case WM_DPICHANGED:
    {
        // The window moved to a monitor with another DPI. Keep the client area at the same number of real pixels
        // (the picture and the HUD stay identical) and only recompute the outer frame for the new DPI. Ignored while fullscreen.
        if (!s_fullscreen)
        {
            const RECT* suggested = reinterpret_cast<const RECT*>(lp);
            const RECT outer = OuterRectForClient(s_windowedClientW, s_windowedClientH, static_cast<UINT>(LOWORD(wp)));
            SetWindowPos(hWnd, nullptr, suggested->left, suggested->top, outer.right - outer.left, outer.bottom - outer.top,
                SWP_NOZORDER | SWP_NOACTIVATE);
        }
        return 0;
    }

    default:
    { /* DO_NOTHING */ }
    break;
    }

    return DefWindowProc(hWnd, msg, wp, lp);
}

//-----------------------------------------------------------------------------
// Display mode (borderless fullscreen <-> windowed)
//-----------------------------------------------------------------------------

/**
 * @brief 枠なし全画面とウィンドウを切り替えます(保存する設定は書き換えません).
 * @details 全画面: 今のウィンドウの外枠を覚え、WS_POPUPにして、ウィンドウのあるモニター全体に重ねる(排他的全画面は使わない。
 *          WS_EX_TOPMOSTも付けないので、Alt+Tabや他のウィンドウは普通に使える)。
 *          ウィンドウ: 覚えた位置に、クライアント領域がs_windowedClientW x s_windowedClientH(既定1280x720)になる枠つきのウィンドウとして戻す。
 *          大きさの変化はWM_SIZEで届く(スワップチェーンの作り直しはApplyPendingResize)。
 */
void Application::ApplyFullscreen(bool on)
{
    if (m_hWnd == nullptr || on == s_fullscreen)
    {
        return;
    }

    if (on)
    {
        if (IsIconic(m_hWnd))
        {
            ShowWindow(m_hWnd, SW_RESTORE);
        }
        GetWindowRect(m_hWnd, &s_windowedRect);

        const HMONITOR monitor = MonitorFromWindow(m_hWnd, MONITOR_DEFAULTTONEAREST);
        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (!GetMonitorInfo(monitor, &mi))
        {
            return;
        }

        // Clear WS_VISIBLE-independent style bits only: keep the visibility bit as it is (the window may not be shown yet at startup).
        const LONG_PTR visible = GetWindowLongPtr(m_hWnd, GWL_STYLE) & WS_VISIBLE;
        SetWindowLongPtr(m_hWnd, GWL_STYLE, visible | WS_POPUP);
        SetWindowPos(m_hWnd, HWND_TOP,
            mi.rcMonitor.left, mi.rcMonitor.top,
            mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
            SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    }
    else
    {
        // Put the window back where it was; size it so that the client area has exactly the windowed client size at the DPI of that monitor.
        RECT r = s_windowedRect;
        const HMONITOR monitor = MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
        const RECT outer = OuterRectForClient(s_windowedClientW, s_windowedClientH, DpiForMonitor(monitor));
        const LONG w = outer.right - outer.left;
        const LONG h = outer.bottom - outer.top;
        LONG x = r.left;
        LONG y = r.top;

        MONITORINFO mi = {};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfo(monitor, &mi))
        {
            // Keep the whole window (and its title bar) inside the work area of that monitor.
            if (x + w > mi.rcWork.right)  x = mi.rcWork.right - w;
            if (y + h > mi.rcWork.bottom) y = mi.rcWork.bottom - h;
            if (x < mi.rcWork.left)       x = mi.rcWork.left;
            if (y < mi.rcWork.top)        y = mi.rcWork.top;
        }

        const LONG_PTR visible = GetWindowLongPtr(m_hWnd, GWL_STYLE) & WS_VISIBLE;
        SetWindowLongPtr(m_hWnd, GWL_STYLE, visible | kWindowedStyle);
        SetWindowPos(m_hWnd, HWND_NOTOPMOST, x, y, w, h, SWP_FRAMECHANGED | SWP_NOOWNERZORDER);
    }

    s_fullscreen = on;

    // The new client size normally already arrived as WM_SIZE (SetWindowPos sends it synchronously); make sure m_Width/m_Height follow.
    RECT client = {};
    GetClientRect(m_hWnd, &client);
    s_pendingW = static_cast<uint32_t>(client.right - client.left);
    s_pendingH = static_cast<uint32_t>(client.bottom - client.top);
    s_sizeDirty = true;
    ApplyPendingResize();
}

void Application::SetFullscreen(bool on)
{
    if (GetAppConfig().headless)
    {
        return;     // the window is hidden in headless mode: nothing to switch
    }
    ApplyFullscreen(on);
    // Reflect the current state into the saved startup mode (the Render group "Fullscreen"; written only when the Save button is pressed).
    RenderSettings::SetFullscreenSetting(s_fullscreen);
}

void Application::ToggleFullscreen()
{
    SetFullscreen(!s_fullscreen);
}

bool Application::IsFullscreen()
{
    return s_fullscreen;
}

namespace
{
    int s_quitRequestCount = 0;
}

void Application::RequestQuit()
{
    ++s_quitRequestCount;
    if (m_hWnd != nullptr)
    {
        PostMessage(m_hWnd, WM_CLOSE, 0, 0);
    }
    else
    {
        PostQuitMessage(0);
    }
}

int Application::QuitRequestCount()
{
    return s_quitRequestCount;
}

bool Application::IsMinimized()
{
    return m_hWnd != nullptr && IsIconic(m_hWnd) != FALSE;
}

uint32_t Application::GetDpi()
{
    return m_hWnd != nullptr ? GetDpiForWindow(m_hWnd) : 96u;
}

/**
 * @brief ウィンドウ表示のとき、クライアント領域の大きさを変えます(検証用。--rpcのSET_WINDOW size=から).
 * @details 全画面中は何もしない。以後、全画面からウィンドウに戻すときの大きさもこの値になる。
 */
bool Application::SetWindowedClientSize(uint32_t width, uint32_t height)
{
    if (m_hWnd == nullptr || s_fullscreen || width == 0 || height == 0)
    {
        return false;
    }
    s_windowedClientW = width;
    s_windowedClientH = height;

    const RECT outer = OuterRectForClient(width, height, GetDpiForWindow(m_hWnd));
    SetWindowPos(m_hWnd, nullptr, 0, 0, outer.right - outer.left, outer.bottom - outer.top, SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);

    RECT client = {};
    GetClientRect(m_hWnd, &client);
    s_pendingW = static_cast<uint32_t>(client.right - client.left);
    s_pendingH = static_cast<uint32_t>(client.bottom - client.top);
    s_sizeDirty = true;
    ApplyPendingResize();
    return true;
}

/**
 * @brief WM_SIZEで届いたクライアント領域の大きさを、m_Width/m_Heightとスワップチェーン(Renderer::Resize)へ反映します.
 * @details 最小化中(大きさ0)は何もしない。描画の途中(Renderer::Begin〜End)では呼ばないこと(メインループの先頭か、メッセージ処理の中から呼ぶ)。
 *          SceneTarget・後処理・ImGui・Hud2Dは、m_Width/m_Heightと毎フレームのGetClientRectに従って自動で追従する。
 */
void Application::ApplyPendingResize()
{
    if (!s_sizeDirty || s_minimized)
    {
        return;
    }
    s_sizeDirty = false;

    if (s_pendingW == 0 || s_pendingH == 0 || (s_pendingW == m_Width && s_pendingH == m_Height))
    {
        return;
    }

    m_Width = s_pendingW;
    m_Height = s_pendingH;
    if (s_rendererReady)
    {
        Renderer::Resize(m_Width, m_Height);
    }
}
