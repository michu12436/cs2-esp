
#include "ESPRenderer.h"
#include <cmath>
#include <cstdio>
#include <algorithm>

void ESPRenderer::Init(HWND hwnd) {
    m_hwnd = hwnd;
    m_dc   = GetDC(hwnd);
}

// ── Draw a single player box with health bar ───────────
void ESPRenderer::DrawBox(HDC dc, const PlayerESP& p) {
    int x  = static_cast<int>(p.boxX);
    int y  = static_cast<int>(p.boxY);
    int w  = static_cast<int>(p.boxW);
    int h  = static_cast<int>(p.boxH);

    COLORREF boxColor   = (p.team == 0) ? RGB(255, 50, 50) : RGB(50, 180, 255);
    COLORREF healthFill = (p.team == 0) ? RGB(220, 40, 40) : RGB(40, 160, 220);

    // --- Box background (dark fill) ---
    HBRUSH bgBrush = CreateSolidBrush(RGB(8, 10, 16));
    RECT bgRect = { x, y, x + w, y + h };
    FillRect(dc, &bgRect, bgBrush);
    DeleteObject(bgBrush);

    // --- Box border (colored outline) ---
    HPEN pen = CreatePen(PS_SOLID, 2, boxColor);
    HPEN oldPen   = (HPEN)SelectObject(dc, pen);
    HBRUSH noBrush = (HBRUSH)GetStockObject(NULL_BRUSH);
    HBRUSH oldBr  = (HBRUSH)SelectObject(dc, noBrush);

    Rectangle(dc, x, y, x + w, y + h);

    SelectObject(dc, oldPen);
    SelectObject(dc, oldBr);
    DeleteObject(pen);

    // --- Health bar on the left side of the box ---
    float barW = 4.f;
    int hpX = x - static_cast<int>(barW) - 2;
    int fillH = static_cast<int>((float)h * p.health / 100.f);

    RECT hpBg = { hpX, y, hpX + static_cast<int>(barW), y + h };
    HBRUSH hpBgBrush = CreateSolidBrush(RGB(35, 35, 40));
    FillRect(dc, &hpBg, hpBgBrush);
    DeleteObject(hpBgBrush);

    RECT hpFill = { hpX, y + h - fillH, hpX + static_cast<int>(barW), y + h };
    HBRUSH hpFillBrush = CreateSolidBrush(healthFill);
    FillRect(dc, &hpFill, hpFillBrush);
    DeleteObject(hpFillBrush);

    // --- Health text inside the box ---
    char healthStr[8];
    snprintf(healthStr, sizeof(healthStr), "%d", p.health);
    
    RECT textRc = { x + 4, y + h - 16, x + w - 4, y + h };

    HFONT font = CreateFontA(12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
        DEFAULT_PITCH | FF_SWISS, "Consolas");
    HFONT oldFont = (HFONT)SelectObject(dc, font);

    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));
    DrawTextA(dc, healthStr, -1, &textRc, DT_LEFT | DT_BOTTOM | DT_NOCLIP);

    SelectObject(dc, oldFont);
    DeleteObject(font);
}

// ── Main render function ────────────────────────────────
void ESPRenderer::Render(const std::vector<PlayerESP>& players) {
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int W = rc.right - rc.left;
    int H = rc.bottom - rc.top;

    HDC  memDC   = CreateCompatibleDC(m_dc);
    HBITMAP bmp  = CreateCompatibleBitmap(m_dc, W, H);
    HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, bmp);

    RECT fullRect = { 0, 0, W, H };
    FillRect(memDC, &fullRect, (HBRUSH)GetStockObject(BLACK_BRUSH));

    // DEBUG: fixed test box — if you can see THIS box over CS2,
    // the overlay pipeline (layered window, color key, WM_PAINT) works
    // and the problem is purely in the data (entity list / projection).
    if (DEBUG_TEST_BOX) {
        PlayerESP test;
        test.boxX   = 200.f;
        test.boxY   = 150.f;
        test.boxW   = 120.f;
        test.boxH   = 260.f;
        test.health = 77;
        test.team   = 0;
        test.visible = true;
        DrawBox(memDC, test);
    }

    for (const auto& p : players) {
        if (!p.visible) continue;
        DrawBox(memDC, p);
    }

    BitBlt(m_dc, 0, 0, W, H, memDC, 0, 0, SRCCOPY);

    SelectObject(memDC, oldBmp);
    DeleteDC(memDC);
    DeleteObject(bmp);
}
