// ──────────────────────────────────────────────────────
// CS2 Wallhack ESP — main entry point
// External cheat: reads game memory + draws overlay on top
// ──────────────────────────────────────────────────────
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <mmsystem.h>
#include <atomic>
#include <vector>
#include "Memory.h"
#include "PlayerManager.h"
#include "ESPRenderer.h"
#include "Chams.h"
#include "DebugLog.h"

#pragma comment(lib, "user32.lib")
#pragma comment(lib, "gdi32.lib")
#pragma comment(lib, "winmm.lib")

// Globals
static PlayerManager          g_playerMgr;
static ESPRenderer            g_esp;
static Chams                  g_chams;
static std::vector<PlayerESP> g_players;
static std::atomic<bool>      g_espEnabled{ true };
static CRITICAL_SECTION       g_espCS;
static bool                   g_running = true;

#define HOTKEY_TOGGLE_ID 1
#define HOTKEY_CHAMS_ID  2

// ── Window procedure (overlay) ────────────────────────
LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            EnterCriticalSection(&g_espCS);
            g_esp.Render(g_players, g_playerMgr.GetViewMatrix());
            LeaveCriticalSection(&g_espCS);
            EndPaint(hwnd, &ps);
            return 0;
        }

        case WM_ERASEBKGND:
            return 1;   // prevent flicker — we paint in WM_PAINT

        case WM_HOTKEY:
            // Global hotkey fires even while CS2 has focus
            if (wParam == HOTKEY_TOGGLE_ID) {
                bool nowEnabled = !g_espEnabled.load();
                g_espEnabled.store(nowEnabled);
                if (!nowEnabled) {
                    EnterCriticalSection(&g_espCS);
                    g_players.clear();
                    LeaveCriticalSection(&g_espCS);
                }
                DebugLog("Toggle ESP -> %s", nowEnabled ? "ON" : "OFF");
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            else if (wParam == HOTKEY_CHAMS_ID) {
                if (!g_chams.IsHooked()) {
                    DebugLog("Chams toggle: not hooked yet");
                } else {
                    bool on = !g_chams.IsEnabled();
                    g_chams.SetEnabled(on);
                    DebugLog("Toggle CHAMS -> %s", on ? "ON" : "OFF");
                }
            }
            break;

        case WM_DESTROY:
            g_chams.Uninstall();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProc(hwnd, msg, wParam, lParam);
}

// ── Create the overlay window (transparent, click-through, topmost) ──
HWND CreateOverlay(HINSTANCE hInst) {
    WNDCLASSW wc = {};
    wc.lpfnWndProc   = WndProc;
    wc.hInstance     = hInst;
    wc.lpszClassName = L"CS2_ESP_Overlay";
    wc.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassW(&wc);   // fails harmlessly on 2nd launch (already registered)

    RECT screenRect = { 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };

    HWND hwnd = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOPMOST,   // layered + click-through + always on top
        L"CS2_ESP_Overlay",
        L"CS2 ESP Overlay",
        WS_POPUP,
        0, 0, screenRect.right - screenRect.left, screenRect.bottom - screenRect.top,
        nullptr, nullptr, hInst, nullptr
    );

    if (!hwnd) {
        DebugLog("CreateWindowEx FAILED (err=%lu)", GetLastError());
        return nullptr;
    }

    // Color key: black pixels become transparent (game shows through)
    SetLayeredWindowAttributes(hwnd, RGB(0, 0, 0), 255, LWA_COLORKEY);

    // Global hotkey — WM_KEYDOWN would only arrive if THIS window had focus,
    // which never happens while CS2 is focused.
    if (!RegisterHotKey(hwnd, HOTKEY_TOGGLE_ID, 0, VK_INSERT)) {
        DebugLog("RegisterHotKey(INSERT) FAILED (err=%lu)", GetLastError());
    } else {
        DebugLog("RegisterHotKey(INSERT) OK");
    }
    if (!RegisterHotKey(hwnd, HOTKEY_CHAMS_ID, 0, VK_DELETE)) {
        DebugLog("RegisterHotKey(DELETE) FAILED (err=%lu)", GetLastError());
    } else {
        DebugLog("RegisterHotKey(DELETE) OK");
    }

    ShowWindow(hwnd, SW_SHOW);
    return hwnd;
}

// ── ESP update thread (fast path: ~1-2 ms per cycle) ──
// Paints directly from this thread (GetDC/BitBlt inside Render) instead of
// InvalidateRect → WM_PAINT — one less message-queue hop between the memory
// read and the pixels on screen. WM_PAINT stays only for the toggle repaint.
DWORD WINAPI ESPThread(LPVOID lpParam) {
    HWND hwnd = static_cast<HWND>(lpParam);

    while (g_running) {
        if (g_espEnabled.load()) {
            // Build a fresh list, then swap it in under the lock
            // (WM_PAINT must never read a half-written vector)
            std::vector<PlayerESP> fresh;
            g_playerMgr.UpdateESP(fresh);

            EnterCriticalSection(&g_espCS);
            g_players.swap(fresh);
            g_esp.Render(g_players, g_playerMgr.GetViewMatrix());   // immediate paint, same lock
            LeaveCriticalSection(&g_espCS);
        }
        Sleep(1);                                // fast path ~1-2 ms → data always fresh
    }
    return 0;
}

// ── Chams init thread (module mapping + material creation can take a second) ──
DWORD WINAPI ChamsInitThread(LPVOID) {
    DebugLog("Chams: initializing...");
    if (!g_chams.Init())    { DebugLog("Chams: Init FAILED");    return 0; }
    if (!g_chams.Install()) { DebugLog("Chams: Install FAILED"); return 0; }
    DebugLog("Chams: ready — DELETE toggles");
    return 0;
}

// ── WinMain ───────────────────────────────────────────
int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrevInst, LPSTR lpCmdLine, int nCmdShow) {
    timeBeginPeriod(1);   // 1 ms timer resolution so Sleep(1) is reliable
    InitializeCriticalSection(&g_espCS);
    DebugLog("=== CS2 ESP started ===");

    if (!g_playerMgr.Init()) {
        DebugLog("Init FAILED — cs2.exe not found / modules not resolved");
        MessageBoxW(nullptr, L"Could not find cs2.exe!\nMake sure CS2 is running.", L"CS2 ESP", MB_ICONERROR);
        return 1;
    }
    DebugLog("Attached to cs2.exe PID=%lu", g_playerMgr.GetMemory().GetPID());

    HWND hwnd = CreateOverlay(hInstance);
    if (!hwnd) {
        MessageBoxW(nullptr, L"Failed to create overlay window.", L"CS2 ESP", MB_ICONERROR);
        return 1;
    }
    DebugLog("Overlay HWND=%p", hwnd);

    g_esp.Init(hwnd);
    CreateThread(nullptr, 0, ESPThread, hwnd, 0, nullptr);

    // Chams init on a background thread (module mapping + material creation
    // can take a second; don't block the message loop / first paint)
    CreateThread(nullptr, 0, ChamsInitThread, nullptr, 0, nullptr);

    MSG msg;
    while (GetMessage(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessage(&msg);
    }

    g_running = false;
    DeleteCriticalSection(&g_espCS);
    return static_cast<int>(msg.wParam);
}