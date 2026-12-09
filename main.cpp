
// ──────────────────────────────────────────────────────
// CS2 Wallhack ESP — main entry point
// External cheat: reads game memory + draws overlay on top
// ──────────────────────────────────────────────────────
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include "Memory.h"
#include "PlayerManager.h"
#include "ESPRenderer.h"
#include <vector>

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")

// Globals
static PlayerManager  g_playerMgr;
static ESPRenderer    g_esp;
static std::vector<PlayerESP> g_players;
static bool           g_running = true;

// ── Window procedure (overlay) ────────────────────────
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            HDC hdc = BeginPaint(hwnd, &ps);
            g_esp.Render(g_players);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;   // prevent flicker — we paint in WM_PAINT

        case WM_KEYDOWN:
            if (wParam == VK_INSERT) {
                // Toggle ESP on/off
                static bool espEnabled = true;
                espEnabled = !espEnabled;
                if (!espEnabled) g_players.clear();
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            break;

        case WM_DESTROY:
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

// ── Create the overlay window (transparent, click-through, topmost) ──
bool CreateOverlay(HINSTANCE hInst) {
    WNDCLASS wc = {};
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = "CS2_ESP_Overlay";
    wc.hCursor       = LoadCursor(nullptr, IDC_ARROW);

    RegisterClass(&wc);

    RECT screenRect = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };

    HWND hwnd = CreateWindowEx(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST,   // layered + click-through + always on top
        "CS2_ESP_Overlay",
        "",
        WS_POPUP,
        0, 0, screenRect.right - screenRect.left, screenRect.bottom - screenRect.top,
        nullptr, nullptr, hInst, nullptr
    );

    if (!hwnd) return false;

    // Make the overlay window fully transparent using color key.
    // Black pixels become transparent -> game shows through.
    // Our ESP boxes are drawn with colored borders + dark fill on top of that black bg,
    // so only the box areas remain visible (the rest is see-through).
    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), LAYERED_COLORKEY, 1);

    ShowWindow(hwnd, SW_SHOW);
    return true;
}

// ── ESP update thread (runs at ~120 FPS) ──────────────
DWORD WINAPI ESPThread(LPVOID lpParam) {
    HWND hwnd = static_cast<HWND>(lpParam);

    while (g_running) {
        g_playerMgr.UpdateESP(g_players);
        InvalidateRect(hwnd, nullptr, FALSE);   // trigger WM_PAINT -> Render()
        Sleep(8);                                // ~120 FPS refresh rate
    }
    return 0;
}

// ── WinMain ───────────────────────────────────────────
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInst, LPSTR lpCmdLine, int nCmdShow) {
    // --- Init memory reader & player manager ---
    if (!g_playerMgr.Init()) {
        MessageBoxA(nullptr, "Could not find cs2.exe!\nMake sure CS2 is running.", "CS2 ESP", MB_ICONERROR);
        return 1;
    }

    // --- Register window class & create overlay ---
    CreateOverlay(hInstance);
    HWND hwnd = FindWindow("CS2_ESP_Overlay", nullptr);

    g_esp.Init(hwnd);

    // --- Spawn ESP update thread ---
    CreateThread(nullptr, 0, ESPThread, hwnd, 0, nullptr);

    // --- Message loop (for window events) ---
    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    g_running = false;
    return static_cast<int>(msg.wParam);
}
