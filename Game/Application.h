#pragma once

#pragma comment(lib, "winmm.lib")

#include <Windows.h>
#include <cstdint>

/**
 * @brief アプリケーションクラスです.
 * @details このクラスはアプリケーションの初期化、終了処理、メインループを担当します。
 * 非コピーアブルなクラスとして設計 ウィンドウハンドルやインスタンスハンドルを管理します。
 */
class Application
{
public:
    /**
     * @brief デフォルトコンストラクタ。
     */
    Application() = default;

    /**
     * @brief コピーコンストラクタを削除。
     * @details このクラスのオブジェクトのコピーは許可されていないため、コピーコンストラクタは削除されています。
     */
    Application(const Application&) = delete;

    /**
     * @brief コピー代入演算子を削除。
     * @details このクラスのオブジェクトの代入は許可されていないため、コピー代入演算子は削除されています。
     */
    Application& operator=(const Application&) = delete;
    /**
     * @brief コンストラクタです.
     * @param width ウィンドウの横幅です.
     * @param height ウィンドウの縦幅です.
     * @details ウィンドウのサイズを設定し、アプリケーションを初期化します。
     */
    Application(uint32_t width, uint32_t height);

    /**
     * @brief デストラクタです.
     * @details アプリケーションの終了処理を行います。
     */
    ~Application();

    /**
     * @brief アプリケーションを実行します.
     * @details メインループを開始し、アプリケーションのメイン処理を実行します。
     */
    void Run();

    /**
     * @brief ウィンドウの横幅を取得します.
     * @return ウィンドウの横幅を返します.
     */
    static uint32_t GetWidth() {
        return m_Width;
    }
    
    /**
     * @brief ウィンドウの縦幅を取得します.
     * @return ウィンドウの縦幅を返します.
     */
    static uint32_t GetHeight() {
        return m_Height;
    }

    /**
     * @brief ウィンドウハンドルを取得します.
     * @return ウィンドウハンドルを返します.
     */
    static HWND GetWindow() {
        return m_hWnd;
    }

    /**
     * @brief インスタンスハンドルを取得します.
     * @return インスタンスハンドルを返します.
     */
    static HINSTANCE GetHInstance() {
        return m_hInst;
    }

    // ---- 表示モード(枠なし全画面 <-> ウィンドウ)。全画面対応で追加 ----
    // 全画面は「ウィンドウのあるモニター全体を覆う枠なしウィンドウ」(排他的全画面ではない)。F11 / Alt+Enterで切り替える(WndProc)。
    // GetWidth/GetHeightは常に「今のクライアント領域の大きさ」(ウィンドウ1280x720、全画面ならモニターの実解像度)。
    static void SetFullscreen(bool on);       // 切り替える。保存対象の設定(Render.iniのFullscreen)にも今の状態を反映する。ヘッドレスでは何もしない
    static void ToggleFullscreen();
    static bool IsFullscreen();
    static bool IsMinimized();
    static uint32_t GetDpi();                 // ウィンドウのDPI(96=100%、120=125%)
    // ウィンドウ表示のときだけ、クライアント領域の大きさを変える(検証用。--rpcのSET_WINDOW size=)。全画面からウィンドウに戻すときの大きさにもなる。
    static bool SetWindowedClientSize(uint32_t width, uint32_t height);
    // WM_SIZEで届いたクライアント領域の大きさを、GetWidth/GetHeightとスワップチェーン(Renderer::Resize)へ反映する。描画の途中では呼ばないこと。
    static void ApplyPendingResize();

    // Ends the application: posts WM_CLOSE to the window (the normal close path, WM_DESTROY -> PostQuitMessage). Used by the "quit game" menu item.
    // QuitRequestCount() counts the calls (for tests: GET_MENU quit_requested). Without a window it posts WM_QUIT directly.
    static void RequestQuit();
    static int QuitRequestCount();

private:
    static void ApplyFullscreen(bool on);     // 保存する設定は書き換えない(起動時の切り替えにも使う)
    static HINSTANCE   m_hInst;    ///< インスタンスハンドルです.
    static HWND        m_hWnd;     ///< ウィンドウハンドルです.
    static uint32_t    m_Width;    ///< ウィンドウの横幅です.
    static uint32_t    m_Height;   ///< ウィンドウの縦幅です.

    static bool InitApp();
    static void TermApp();
    static bool InitWnd();
    static void TermWnd();
    static void MainLoop();

    /**
     * @brief ウィンドウプロシージャ関数です.
     * @param hWnd ウィンドウハンドルです.
     * @param msg メッセージです.
     * @param wp WPARAM パラメータです.
     * @param lp LPARAM パラメータです.
     * @return 処理結果を返します.
     * @details ウィンドウに送られたメッセージを処理します。
     */
    static LRESULT CALLBACK WndProc(HWND hWnd, UINT msg, WPARAM wp, LPARAM lp);
};
