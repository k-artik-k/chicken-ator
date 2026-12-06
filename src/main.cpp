#include <windows.h>
#include <gdiplus.h>
#include <mmsystem.h>
#include <algorithm>
#include "assets.h"
#include "audio.h"
#include "game.h"

using namespace Gdiplus;

struct AppState {
    AssetPack pack;
    AudioMixer audio;
    ChickenAtorGame game;
    bool fullscreen = false;
    WINDOWPLACEMENT prevPlacement = { sizeof(prevPlacement) };
    HBITMAP backBmp = nullptr;
    HDC backDC = nullptr;
    int backW = 0, backH = 0;
};

static AppState* g_app = nullptr;

static void clientToStage(HWND hwnd, int mx, int my, float& sx, float& sy) {
    RECT rc;
    GetClientRect(hwnd, &rc);
    int w = std::max(1, (int)(rc.right - rc.left));
    int h = std::max(1, (int)(rc.bottom - rc.top));
    float sc = std::min((float)w / 550.0f, (float)h / 400.0f);
    float ox = (w - 550.0f * sc) * 0.5f;
    float oy = (h - 400.0f * sc) * 0.5f;
    sx = (mx - ox) / sc;
    sy = (my - oy) / sc;
}

static void toggleFullscreen(HWND hwnd) {
    DWORD style = GetWindowLongW(hwnd, GWL_STYLE);
    if (!g_app->fullscreen) {
        MONITORINFO mi = { sizeof(mi) };
        if (GetWindowPlacement(hwnd, &g_app->prevPlacement) &&
            GetMonitorInfoW(MonitorFromWindow(hwnd, MONITOR_DEFAULTTOPRIMARY), &mi)) {
            SetWindowLongW(hwnd, GWL_STYLE, style & ~WS_OVERLAPPEDWINDOW);
            SetWindowPos(hwnd, HWND_TOP,
                mi.rcMonitor.left, mi.rcMonitor.top,
                mi.rcMonitor.right - mi.rcMonitor.left,
                mi.rcMonitor.bottom - mi.rcMonitor.top,
                SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
            g_app->fullscreen = true;
        }
    } else {
        SetWindowLongW(hwnd, GWL_STYLE, style | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hwnd, &g_app->prevPlacement);
        SetWindowPos(hwnd, NULL, 0, 0, 0, 0,
            SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        g_app->fullscreen = false;
    }
}

static void ensureBackbuffer(HDC refDC, int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (g_app->backBmp && g_app->backW == w && g_app->backH == h) return;
    if (g_app->backDC) { DeleteDC(g_app->backDC); g_app->backDC = nullptr; }
    if (g_app->backBmp) { DeleteObject(g_app->backBmp); g_app->backBmp = nullptr; }

    BITMAPINFO bmi = {};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = w;
    bmi.bmiHeader.biHeight = -h;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;
    void* bits = nullptr;
    g_app->backDC = CreateCompatibleDC(refDC);
    g_app->backBmp = CreateDIBSection(refDC, &bmi, DIB_RGB_COLORS, &bits, NULL, 0);
    SelectObject(g_app->backDC, g_app->backBmp);
    g_app->backW = w;
    g_app->backH = h;
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT && g_app && g_app->game.IsGameplayCursorHidden()) {
            SetCursor(NULL);
            return TRUE;
        }
        break;
    case WM_MOUSEMOVE:
        if (g_app) {
            float sx, sy;
            clientToStage(hwnd, (short)LOWORD(lParam), (short)HIWORD(lParam), sx, sy);
            g_app->game.OnMouseMove(sx, sy);
        }
        return 0;
    case WM_LBUTTONDOWN:
        if (g_app) {
            SetCapture(hwnd);
            float sx, sy;
            clientToStage(hwnd, (short)LOWORD(lParam), (short)HIWORD(lParam), sx, sy);
            g_app->game.OnMouseDown(sx, sy);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_app) {
            ReleaseCapture();
            float sx, sy;
            clientToStage(hwnd, (short)LOWORD(lParam), (short)HIWORD(lParam), sx, sy);
            g_app->game.OnMouseUp(sx, sy);
        }
        return 0;
    case WM_MOUSEWHEEL:
        if (g_app) g_app->game.OnMouseWheel(GET_WHEEL_DELTA_WPARAM(wParam));
        return 0;
    case WM_KEYDOWN:
        if (g_app) {
            if (wParam == VK_F11 || (wParam == VK_RETURN && (GetKeyState(VK_MENU) & 0x8000))) {
                toggleFullscreen(hwnd);
                return 0;
            }
            if (!(lParam & (1 << 30))) {
                g_app->game.OnKeyDown((UINT)wParam);
            }
        }
        return 0;
    case WM_SYSKEYDOWN:
        if (wParam == VK_RETURN && (lParam & (1 << 29))) {
            toggleFullscreen(hwnd);
            return 0;
        }
        break;
    case WM_KEYUP:
        if (g_app) g_app->game.OnKeyUp((UINT)wParam);
        return 0;
    case WM_CHAR:
        if (g_app) g_app->game.OnChar((wchar_t)wParam);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc; GetClientRect(hwnd, &rc);
        int w = rc.right - rc.left, h = rc.bottom - rc.top;
        if (g_app && w > 0 && h > 0) {
            ensureBackbuffer(hdc, w, h);
            Graphics g(g_app->backDC);
            g_app->game.Render(g, w, h);
            BitBlt(hdc, 0, 0, w, h, g_app->backDC, 0, 0, SRCCOPY);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}

int WINAPI WinMain(HINSTANCE hInst, HINSTANCE, LPSTR, int nCmdShow) {
    HMODULE hUser32 = GetModuleHandleW(L"user32.dll");
    if (hUser32) {
        typedef BOOL(WINAPI* SetDpiFn)();
        SetDpiFn fn = (SetDpiFn)GetProcAddress(hUser32, "SetProcessDPIAware");
        if (fn) fn();
    }
    timeBeginPeriod(1);

    GdiplusStartupInput gdiplusStartupInput;
    ULONG_PTR gdiplusToken = 0;
    GdiplusStartup(&gdiplusToken, &gdiplusStartupInput, NULL);

    g_app = new AppState();
    if (!LoadAssetsFromResource(g_app->pack)) {
        MessageBoxW(NULL, L"Failed to load embedded game assets.", L"The Chicken-ator", MB_ICONERROR);
        return 1;
    }
    g_app->audio.Init(&g_app->pack);
    g_app->game.Init(&g_app->pack, &g_app->audio);

    WNDCLASSEXW wc = {};
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInst;
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(1));
    wc.hIconSm = wc.hIcon;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.lpszClassName = L"ChickenAtorWindowClass";
    RegisterClassExW(&wc);

    DWORD style = WS_OVERLAPPEDWINDOW;
    RECT wr = {0, 0, 825, 600}; // Crisp 1.5x of 550x400
    AdjustWindowRect(&wr, style, FALSE);
    int winW = wr.right - wr.left, winH = wr.bottom - wr.top;
    int scrW = GetSystemMetrics(SM_CXSCREEN), scrH = GetSystemMetrics(SM_CYSCREEN);
    int posX = std::max(0, (scrW - winW) / 2);
    int posY = std::max(0, (scrH - winH) / 2);

    HWND hwnd = CreateWindowExW(
        0, wc.lpszClassName,
        L"The Chicken-ator",
        style, posX, posY, winW, winH,
        NULL, NULL, hInst, NULL);

    ShowWindow(hwnd, nCmdShow);
    UpdateWindow(hwnd);

    LARGE_INTEGER freq, prev, now;
    QueryPerformanceFrequency(&freq);
    QueryPerformanceCounter(&prev);
    const double tickInterval = 1.0 / 12.0;
    const double renderInterval = 1.0 / 60.0;
    double logicAcc = 0.0, renderAcc = 0.0;

    MSG msg;
    bool running = true;
    while (running) {
        while (PeekMessageW(&msg, NULL, 0, 0, PM_REMOVE)) {
            if (msg.message == WM_QUIT) { running = false; break; }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (!running) break;

        QueryPerformanceCounter(&now);
        double dt = (double)(now.QuadPart - prev.QuadPart) / (double)freq.QuadPart;
        prev = now;
        if (dt > 0.25) dt = 0.25;

        logicAcc += dt;
        renderAcc += dt;
        bool needDraw = false;
        while (logicAcc >= tickInterval) {
            g_app->game.Tick12Fps();
            logicAcc -= tickInterval;
            needDraw = true;
        }
        if (needDraw || renderAcc >= renderInterval) {
            renderAcc = 0.0;
            InvalidateRect(hwnd, NULL, FALSE);
        }
        Sleep(2);
    }

    if (g_app->backDC) DeleteDC(g_app->backDC);
    if (g_app->backBmp) DeleteObject(g_app->backBmp);
    g_app->audio.Shutdown();
    delete g_app;
    GdiplusShutdown(gdiplusToken);
    timeEndPeriod(1);
    return 0;
}
