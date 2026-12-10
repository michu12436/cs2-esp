#include "ESPRenderer.h"
#include <cmath>
#include <cstdio>
#include <algorithm>

void ESPRenderer::Init(HWND hwnd) {
    m_hwnd = hwnd;
    m_dc   = GetDC(hwnd);
    m_hpFont = CreateFontA(12, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
        ANSI_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, DEFAULT_QUALITY,
        DEFAULT_PITCH | FF_SWISS, "Consolas");
}

// ── CS2 skeleton topology (bone index pairs) ──────────
// 0 pelvis · 2 spine_2 · 4 spine_1 · 5 neck · 6 head
// 8/9/10 arm L · 13/14/15 arm R · 22/23/24 leg L · 25/26/27 leg R
static const int kSkeletonPairs[][2] = {
    { 6,  5}, { 5,  4}, { 4,  2}, { 2,  0},   // head → neck → spine → pelvis
    { 5,  8}, { 8,  9}, { 9, 10},             // left arm
    { 5, 13}, {13, 14}, {14, 15},             // right arm
    { 0, 22}, {22, 23}, {23, 24},             // left leg
    { 0, 25}, {25, 26}, {26, 27},             // right leg
};

// ── Chams skeleton: 3 glow passes — wide dark halo → bright core ──
void ESPRenderer::DrawSkeleton(HDC dc, const PlayerESP& p) {
    static const int      kW[3]  = { 7, 4, 2 };
    static const COLORREF kVis[3]  = { RGB(15, 80, 35),  RGB(55, 205, 95),  RGB(175, 255, 195) };
    static const COLORREF kHid[3]  = { RGB(85, 15, 15),  RGB(210, 50, 50),  RGB(255, 150, 150) };
    static const COLORREF kAlly[3] = { RGB(15, 45, 90),  RGB(60, 140, 235), RGB(160, 215, 255) };

    const COLORREF* c = (p.team == 1) ? kAlly : (p.visible ? kVis : kHid);

    for (int pass = 0; pass < 3; ++pass) {
        // Geometric pen: round caps/joins, width in HIWORD of style
        int style = PS_GEOMETRIC | PS_ENDCAP_ROUND | PS_JOIN_ROUND | (kW[pass] << 16);
        HPEN pen = CreatePen(style, 0, c[pass]);
        HPEN oldPen = (HPEN)SelectObject(dc, pen);

        for (const auto& pr : kSkeletonPairs) {
            const BoneScreen& a = p.bones[pr[0]];
            const BoneScreen& b = p.bones[pr[1]];
            if (!a.ok || !b.ok) continue;
            MoveToEx(dc, (int)a.x, (int)a.y, nullptr);
            LineTo(dc, (int)b.x, (int)b.y);
        }

        SelectObject(dc, oldPen);
        DeleteObject(pen);
    }
}

// ── Chams: thick capsules along the bones → filled body silhouette ──
// Torso thick, limbs thinner, head a filled circle, plus a solid shoulder→
// hip quad so the body never reads as a spider. 3 passes: dark halo →
// body fill → bright core. Width scales with the player's on-screen height.
struct ChamsSeg { int a, b; };

static const ChamsSeg kTorsoSegs[] = {          // head → neck → spine → pelvis
    { 6,  5}, { 5,  4}, { 4,  2}, { 2,  0},
};
static const ChamsSeg kLimbSegs[] = {           // arms + legs
    { 5,  8}, { 8,  9}, { 9, 10},               // left arm
    { 5, 13}, {13, 14}, {14, 15},               // right arm
    { 0, 22}, {22, 23}, {23, 24},               // left leg
    { 0, 25}, {25, 26}, {26, 27},               // right leg
};

// ── Screen-locked projection ─────────────────────────────────────────

bool ESPRenderer::ProjectScreen(const ViewMatrix& vm, const Vector3D& world,
                                float& outX, float& outY) const {
    // view-space depth (w) — behind the camera when <= 0
    float view = vm.m[3][0] * world.x + vm.m[3][1] * world.y +
                 vm.m[3][2] * world.z + vm.m[3][3];
    if (view <= 0.01f) return false;

    const float SW = (float)GetSystemMetrics(SM_CXSCREEN);
    const float SH = (float)GetSystemMetrics(SM_CYSCREEN);

    outX = SW * 0.5f + (vm.m[0][0]*world.x + vm.m[0][1]*world.y + vm.m[0][2]*world.z + vm.m[0][3])
         / view * SW * 0.5f;
    outY = SH * 0.5f - (vm.m[1][0]*world.x + vm.m[1][1]*world.y + vm.m[1][2]*world.z + vm.m[1][3])
         / view * SH * 0.5f;
    return true;
}

void ESPRenderer::ProjectChams(PlayerESP& p, const ViewMatrix& vm) const {
    static const float SW = (float)GetSystemMetrics(SM_CXSCREEN);
    static const float SH = (float)GetSystemMetrics(SM_CYSCREEN);

    BoneScreen sb[30];
    float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
    int ok = 0;

    for (int b = 0; b < 30; ++b) {
        sb[b] = { 0, 0, false };
        if (!p.wbok[b]) continue;
        float x, y;
        if (!ProjectScreen(vm, p.wb[b], x, y)) continue;
        // blow-up guard: near-camera divide can explode coordinates
        if (x < -2*SW || x > 3*SW || y < -2*SH || y > 3*SH) continue;
        sb[b] = { x, y, true };
        if (x < minX) minX = x;
        if (x > maxX) maxX = x;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
        ok++;
    }
    if (ok < 2) return;   // keep pre-projected bones/box

    for (int b = 0; b < 30; ++b) p.bones[b] = sb[b];
    p.boxX = minX; p.boxY = minY;
    p.boxW = maxX - minX; p.boxH = maxY - minY;
}

void ESPRenderer::DrawChams(HDC dc, const PlayerESP& p) {
    static const COLORREF kVis[3]  = { RGB(20, 90, 40),   RGB(60, 210, 100),  RGB(195, 255, 215) };
    static const COLORREF kHid[3]  = { RGB(95, 20, 20),   RGB(215, 55, 55),   RGB(255, 165, 165) };
    static const COLORREF kAlly[3] = { RGB(20, 50, 100),  RGB(65, 145, 240),  RGB(175, 220, 255) };

    const COLORREF* c = (p.team == 1) ? kAlly : (p.visible ? kVis : kHid);

    // Body thickness ∝ on-screen height (clamped)
    float h = p.boxH;
    if (h < 8.f)    h = 8.f;
    if (h > 2000.f) h = 2000.f;
    float w = h * 0.16f;
    if (w < 2.f)  w = 2.f;
    if (w > 90.f) w = 90.f;

    const float passMul[3] = { 1.6f, 1.0f, 0.35f };   // halo / body / core

    // Filled capsule between two screen-space points: a quad stretched along
    // the segment, filled with a solid brush.  No pen semantics to fight.
    auto capsule = [&](float x1, float y1, float x2, float y2,
                       float width, COLORREF col) {
        float dx = x2 - x1, dy = y2 - y1;
        float len = sqrtf(dx * dx + dy * dy);
        if (len < 0.001f) return;
        float hw = width * 0.5f;
        float nx = -dy / len * hw, ny = dx / len * hw;
        POINT q[4] = {
            { (int)(x1 + nx), (int)(y1 + ny) },
            { (int)(x2 + nx), (int)(y2 + ny) },
            { (int)(x2 - nx), (int)(y2 - ny) },
            { (int)(x1 - nx), (int)(y1 - ny) },
        };
        HBRUSH br    = CreateSolidBrush(col);
        HGDIOBJ oldB = SelectObject(dc, br);
        HGDIOBJ oldP = SelectObject(dc, GetStockObject(NULL_PEN));
        Polygon(dc, q, 4);
        SelectObject(dc, oldP);
        SelectObject(dc, oldB);
        DeleteObject(br);
    };

    for (int pass = 0; pass < 3; ++pass) {
        // Solid torso: shoulder → hip quad (body pass only)
        if (pass == 1 && p.bones[8].ok && p.bones[13].ok &&
                             p.bones[25].ok && p.bones[22].ok) {
            POINT torso[4] = {
                { (int)p.bones[8].x,  (int)p.bones[8].y  },
                { (int)p.bones[13].x, (int)p.bones[13].y },
                { (int)p.bones[25].x, (int)p.bones[25].y },
                { (int)p.bones[22].x, (int)p.bones[22].y },
            };
            HBRUSH br    = CreateSolidBrush(c[1]);
            HBRUSH oldBr = (HBRUSH)SelectObject(dc, br);
            Polygon(dc, torso, 4);
            SelectObject(dc, oldBr);
            DeleteObject(br);
        }

        // Head: filled circle on the head bone. Plain Win32 GDI has NO
        // FillEllipse (that's GDI+/MFC) — Ellipse() fills with the selected
        // brush; PS_NULL pen → pure fill, no outline.
        if (p.bones[6].ok) {
            float r = w * 0.8f * passMul[pass];
            HPEN   pen    = CreatePen(PS_NULL, 0, 0);
            HBRUSH br     = CreateSolidBrush(c[pass]);
            HGDIOBJ oldP  = SelectObject(dc, pen);
            HGDIOBJ oldBr = SelectObject(dc, br);
            Ellipse(dc, (int)(p.bones[6].x - r), (int)(p.bones[6].y - r),
                       (int)(p.bones[6].x + r), (int)(p.bones[6].y + r));
            SelectObject(dc, oldBr);
            SelectObject(dc, oldP);
            DeleteObject(br);
            DeleteObject(pen);
        }

        // Filled capsules — torso segments thick, limbs thin.  Why not pens?
        // CreatePen's geometric width lives in the cWidth parameter (logical
        // units); the "OR fixed-point width into the style" hack yields a
        // garbage pen-type nibble, so capsules rendered as 1-px black lines —
        // invisible on the black clear (only the brush-filled head circle
        // showed).  Polygon + solid brush is deterministic.
        for (const auto& s : kTorsoSegs) {
            const BoneScreen& a = p.bones[s.a];
            const BoneScreen& b = p.bones[s.b];
            if (!a.ok || !b.ok) continue;
            capsule(a.x, a.y, b.x, b.y, w * 1.15f * passMul[pass], c[pass]);
        }
        for (const auto& s : kLimbSegs) {
            const BoneScreen& a = p.bones[s.a];
            const BoneScreen& b = p.bones[s.b];
            if (!a.ok || !b.ok) continue;
            capsule(a.x, a.y, b.x, b.y, w * 0.55f * passMul[pass], c[pass]);
        }
    }
}

// ── Health bar + HP text, left of the player ──────────
void ESPRenderer::DrawHealthBar(HDC dc, const PlayerESP& p) {
    int x = static_cast<int>(p.boxX) - 8;
    int y = static_cast<int>(p.boxY);
    int h = static_cast<int>(p.boxH);
    if (h < 4) return;

    const int barW = 4;
    int fillH = static_cast<int>((float)h * p.health / 100.f);

    RECT bg = { x, y, x + barW, y + h };
    HBRUSH bgBrush = CreateSolidBrush(RGB(20, 20, 26));
    FillRect(dc, &bg, bgBrush);
    DeleteObject(bgBrush);

    COLORREF hpColor = (p.health > 60) ? RGB(80, 230, 110)
                     : (p.health > 30) ? RGB(230, 200, 60)
                     :                   RGB(230, 70, 70);

    RECT fill = { x, y + h - fillH, x + barW, y + h };
    HBRUSH fillBrush = CreateSolidBrush(hpColor);
    FillRect(dc, &fill, fillBrush);
    DeleteObject(fillBrush);

    // HP number just left of the bar
    char hpStr[8];
    snprintf(hpStr, sizeof(hpStr), "%d", p.health);

    HFONT font = m_hpFont;
    HFONT oldFont = (HFONT)SelectObject(dc, font);
    SetBkMode(dc, TRANSPARENT);
    SetTextColor(dc, RGB(255, 255, 255));

    RECT textRc = { x - 28, y + h - 15, x - 3, y + h };
    DrawTextA(dc, hpStr, -1, &textRc, DT_RIGHT | DT_BOTTOM | DT_NOCLIP);

    SelectObject(dc, oldFont);
}

// ── Fallback: glowing box when bone read fails ────────
void ESPRenderer::DrawBox(HDC dc, const PlayerESP& p) {
    int x = static_cast<int>(p.boxX);
    int y = static_cast<int>(p.boxY);
    int w = static_cast<int>(p.boxW);
    int h = static_cast<int>(p.boxH);

    static const COLORREF kGlowVisible[5] = {
        RGB(120, 255, 150), RGB(80, 225, 115), RGB(50, 180, 80),
        RGB(32, 130, 55),   RGB(18, 80, 35),
    };
    static const COLORREF kGlowHidden[5] = {
        RGB(255, 110, 110), RGB(230, 70, 70),  RGB(190, 42, 42),
        RGB(130, 26, 26),   RGB(80, 15, 15),
    };
    const COLORREF* glow = p.visible ? kGlowVisible : kGlowHidden;

    for (int o = 0; o < 5; ++o) {
        RECT r = { x - o, y - o, x + w + o + 1, y + h + o + 1 };
        HBRUSH br = CreateSolidBrush(glow[o]);
        FrameRect(dc, &r, br);
        DeleteObject(br);
    }
}

// ── Main render function ────────────────────────────────
void ESPRenderer::Render(const std::vector<PlayerESP>& players, const ViewMatrix& vm) {
    RECT rc;
    GetClientRect(m_hwnd, &rc);
    int W = rc.right - rc.left;
    int H = rc.bottom - rc.top;

    if (W <= 0 || H <= 0) return;

    // Cached back-buffer — recreated only when the window size changes
    if (!m_memDC || m_bmpW != W || m_bmpH != H) {
        if (m_memDC) { DeleteDC(m_memDC);     m_memDC = nullptr; }
        if (m_bmp)   { DeleteObject(m_bmp);   m_bmp   = nullptr; }
        m_memDC = CreateCompatibleDC(m_dc);
        m_bmp   = CreateCompatibleBitmap(m_dc, W, H);
        m_bmpW  = W;
        m_bmpH  = H;
    }

    HDC     memDC  = m_memDC;
    HBITMAP oldBmp = (HBITMAP)SelectObject(memDC, m_bmp);

    RECT fullRect = { 0, 0, W, H };
    FillRect(memDC, &fullRect, (HBRUSH)GetStockObject(BLACK_BRUSH));

    // DEBUG: fixed test box — verifies overlay pipeline (layered window,
    // color key, WM_PAINT) independent of the data side.
    if (DEBUG_TEST_BOX) {
        PlayerESP test = {};
        test.id       = 0;
        test.boxX     = 200.f;
        test.boxY     = 150.f;
        test.boxW     = 120.f;
        test.boxH     = 260.f;
        test.health   = 77;
        test.team     = 0;
        test.visible  = true;
        test.hasBones = false;
        DrawBox(memDC, test);
        DrawHealthBar(memDC, test);
    }

    for (const auto& p : players) {
        if (p.hasBones) {
            // Screen-locked: re-project world bones with the freshest view
            // matrix right before painting → chams track the camera 1:1.
            PlayerESP q = p;
            ProjectChams(q, vm);
            DrawChams(memDC, q);
            DrawHealthBar(memDC, q);
        } else {
            DrawBox(memDC, p);           // fallback
            DrawHealthBar(memDC, p);
        }
    }

    BitBlt(m_dc, 0, 0, W, H, memDC, 0, 0, SRCCOPY);

    SelectObject(memDC, oldBmp);
}