#pragma once
#include <windows.h>
#include <vector>
#include <cstdint>

// Screen-space bone position (projected from world space)
struct BoneScreen {
    float x, y;
    bool  ok;
};

struct PlayerESP {
    uint64_t id;                  // pawn address — stable key
    BoneScreen bones[30];         // projected bones (CS2 bone indices 0..29)
    float boxX, boxY;             // bbox derived from bones — used by health bar
    float boxW, boxH;
    int   health;                 // 0–100
    uint8_t team;                 // 0 = enemy, 1 = ally
    bool  visible;                // our controller's bit in m_bSpottedByMask
    bool  hasBones;               // false → fallback to plain box
};

class ESPRenderer {
public:
    void Init(HWND hwnd);
    void Render(const std::vector<PlayerESP>& players);

private:
    HWND m_hwnd = nullptr;
    HDC  m_dc   = nullptr;

    // Cached GDI objects — created once instead of every frame (less jitter)
    HDC     m_memDC  = nullptr;
    HBITMAP m_bmp    = nullptr;
    int     m_bmpW   = 0, m_bmpH = 0;
    HFONT   m_hpFont = nullptr;

    void DrawSkeleton(HDC dc, const PlayerESP& p);   // thin glowing bones
    void DrawChams(HDC dc, const PlayerESP& p);      // filled body (thick capsules)
    void DrawHealthBar(HDC dc, const PlayerESP& p);
    void DrawBox(HDC dc, const PlayerESP& p);        // fallback (no bones)

public:
    // ── DEBUG: fixed test box to verify the render pipeline ──
    static constexpr bool DEBUG_TEST_BOX = false;
};