
#pragma once
#include <windows.h>
#include <vector>
#include <cstdint>

struct PlayerESP {
    uint64_t id;              // pawn address — stable key for smoothing
    float boxX, boxY;     // screen-space top-left of bounding box
    float boxW, boxH;      // width / height in pixels
    int   health;           // 0–100
    uint8_t team;            // 0 = enemy (red), 1 = ally (blue)
    bool  visible;           // spotted / line-of-sight flag
};

class ESPRenderer {
public:
    void Init(HWND hwnd);
    void Render(const std::vector<PlayerESP>& players);

private:
    HWND m_hwnd = nullptr;
    HDC  m_dc   = nullptr;

    void DrawBox(HDC dc, const PlayerESP& p);

public:
    // ── DEBUG: fixed test box to verify the render pipeline ──
    // (overlay window + color key + GDI). Set to false once boxes work.
    static constexpr bool DEBUG_TEST_BOX = false;
};
