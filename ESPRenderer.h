#pragma once
#include <windows.h>
#include <vector>
#include <cstdint>

// Screen-space bone position (projected from world space)
struct BoneScreen {
    float x, y;
    bool  ok;
};

struct Vector3D { float x, y, z; };

// 4x4 view matrix (row-major) read from client.dll + dwViewMatrix.
// Row 3 = depth (w), rows 0/1 = projected x/y. WorldToScreen in PlayerManager.
struct ViewMatrix {
    float m[4][4];

    // World → screen. Returns false if behind camera / off screen.
    bool WorldToScreen(const Vector3D& pos, float screenW, float screenH,
                       float& outX, float& outY, bool checkBounds = true) const;
};

struct PlayerESP {
    uint64_t id;                  // pawn address — stable key
    BoneScreen bones[30];         // projected bones (CS2 bone indices 0..29)
    Vector3D wb[30];              // WORLD-space bones (for screen-locked chams)
    bool     wbok[30];            // world bone sanity flags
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
    void Render(const std::vector<PlayerESP>& players, const ViewMatrix& vm);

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

    // Project a WORLD point through the view matrix (no screen bounds).
    // Returns false when behind the camera. Used for the screen-locked
    // chams: the game's view matrix is the CURRENT frame's matrix, so a
    // chams quad built from it tracks the camera 1:1 — no DWM lag smear.
    bool ProjectScreen(const ViewMatrix& vm, const Vector3D& world,
                       float& outX, float& outY) const;

    // Re-project world bones with the freshest view matrix right before
    // painting → chams + health bar lock to the camera. Falls back to the
    // pre-projected bones/box when < 2 bones survive.
    void ProjectChams(PlayerESP& p, const ViewMatrix& vm) const;

public:
    // ── DEBUG: fixed test box to verify the render pipeline ──
    static constexpr bool DEBUG_TEST_BOX = false;
};