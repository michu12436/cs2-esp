#include "PlayerManager.h"
#include <tlhelp32.h>
#include <psapi.h>
#include <cmath>
#include <cstring>
#include <cctype>
#include <algorithm>
#include "Offsets.h"
#include "DebugLog.h"

// Read a NUL-terminated string from game memory
static std::string ReadGameString(Memory& mem, uint64_t addr, int maxLen) {
    auto bytes = mem.ReadBytes(addr, maxLen);
    return std::string(reinterpret_cast<const char*>(bytes.data()));
}

// ──────────────────────────────────────────────────────
// WorldToScreen — view matrix, row-major 4x4 (botikes/IMXNOOBX layout)
// Row 3 holds depth (w); rows 0/1 hold projected x/y.
// ──────────────────────────────────────────────────────
bool ViewMatrix::WorldToScreen(const Vector3D& pos, float screenW, float screenH,
                               float& outX, float& outY, bool checkBounds) const {
    float sightX = screenW * 0.5f;
    float sightY = screenH * 0.5f;

    // Depth from row 3
    float view = m[3][0] * pos.x + m[3][1] * pos.y + m[3][2] * pos.z + m[3][3];
    if (view <= 0.01f) return false;   // behind camera

    outX = sightX + (m[0][0] * pos.x + m[0][1] * pos.y + m[0][2] * pos.z + m[0][3]) / view * sightX;
    outY = sightY - (m[1][0] * pos.x + m[1][1] * pos.y + m[1][2] * pos.z + m[1][3]) / view * sightY;

    if (checkBounds) {
        if (outX < 0 || outX > screenW || outY < 0 || outY > screenH)
            return false;
    }
    return true;
}

// ──────────────────────────────────────────────────────
// Module helpers
// ──────────────────────────────────────────────────────
uint64_t PlayerManager::GetModuleBase(const char* name) {
    HMODULE hMods[1024];
    DWORD cbNeeded;
    if (EnumProcessModules(m_mem.GetHandle(), hMods, sizeof(hMods), &cbNeeded)) {
        for (unsigned i = 0; i < cbNeeded / sizeof(HMODULE); ++i) {
            char modName[MAX_PATH];
            GetModuleBaseNameA(m_mem.GetHandle(), hMods[i], modName, MAX_PATH);
            if (_stricmp(modName, name) == 0) {
                return reinterpret_cast<uint64_t>(hMods[i]);
            }
        }
    }
    return 0;
}

bool PlayerManager::FindModules() {
    m_clientBase = GetModuleBase("client.dll");
    m_engineBase = GetModuleBase("engine2.dll");
    return m_clientBase != 0;
}

// ──────────────────────────────────────────────────────
// Find cs2.exe process
// ──────────────────────────────────────────────────────
bool PlayerManager::Init() {
    DWORD pids[1024];
    DWORD cbNeeded;
    if (!EnumProcesses(pids, sizeof(pids), &cbNeeded)) return false;

    int count = cbNeeded / sizeof(DWORD);
    for (int i = 0; i < count; ++i) {
        HANDLE hProc = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pids[i]);
        if (!hProc) continue;

        char name[MAX_PATH];
        GetModuleBaseNameA(hProc, nullptr, name, MAX_PATH);

        if (_stricmp(name, "cs2.exe") == 0) {
            m_cs2Pid = pids[i];
            m_mem.Attach(pids[i]);
            CloseHandle(hProc);

            if (FindModules()) return true;
        } else {
            CloseHandle(hProc);
        }
    }
    return false;
}

// ──────────────────────────────────────────────────────
// Entity list — CGameEntitySystem (verified vs build 14197)
//
//   entitySys = *(clientBase + dwEntityList)
//   chunk     = *(entitySys + 0x10 + 8 * (index >> 9))
//   identity  = chunk + 0x70 * (index & 0x1FF)
//   entity    = *(identity + 0x00)
// ──────────────────────────────────────────────────────
uint64_t PlayerManager::GetEntityByIndex(int index) {
    uint64_t entitySys = m_mem.ReadU64(m_clientBase + Offsets::DW_ENTITY_LIST);
    if (!entitySys) return 0;

    uint64_t chunk = m_mem.ReadU64(entitySys + Offsets::ENT_CHUNK_TABLE +
                                   Offsets::ENT_CHUNK_STRIDE * (uint64_t)(index >> Offsets::ENT_CHUNK_SHIFT));
    if (!chunk) return 0;

    uint64_t identity = chunk + Offsets::ENT_ENTRY_STRIDE * (uint64_t)(index & Offsets::ENT_INDEX_MASK);

    return m_mem.ReadU64(identity + Offsets::IDT_ENTITY);
}

std::string PlayerManager::GetEntityClassName(uint64_t identity) {
    if (!identity) return "";
    uint64_t klass = m_mem.ReadU64(identity + Offsets::IDT_CLASS);
    if (!klass) return "";
    uint64_t info = m_mem.ReadU64(klass + Offsets::CLASS_SCHEMA_INFO);
    if (!info) return "";
    uint64_t namePtr = m_mem.ReadU64(info + Offsets::SCHEMA_INFO_NAME);
    if (!namePtr) return "";
    return ReadGameString(m_mem, namePtr, 64);
}

// ──────────────────────────────────────────────────────
// Read player data from a CEntityInstance (must be a pawn)
// ──────────────────────────────────────────────────────
bool PlayerManager::ReadPlayerData(uint64_t entity, EntityInfo& info) {
    info.base   = entity;
    info.health = m_mem.ReadInt(entity + Offsets::ENT_HEALTH);
    info.team   = (uint8_t)m_mem.ReadU32(entity + Offsets::ENT_TEAMNUM) & 0xFF;

    // Origin: scene node absolute origin (feet), fallback to m_vOldOrigin
    uint64_t sceneNode = m_mem.ReadU64(entity + Offsets::ENT_SCENENODE);
    if (sceneNode) {
        info.position.x = m_mem.ReadFloat(sceneNode + Offsets::SCN_ABS_ORIGIN);
        info.position.y = m_mem.ReadFloat(sceneNode + Offsets::SCN_ABS_ORIGIN + 4);
        info.position.z = m_mem.ReadFloat(sceneNode + Offsets::SCN_ABS_ORIGIN + 8);
    }
    if ((!info.position.x && !info.position.y && !info.position.z) ||
        std::isnan(info.position.x) || std::isnan(info.position.y) || std::isnan(info.position.z)) {
        info.position.x = m_mem.ReadFloat(entity + Offsets::PAWN_OLD_ORIGIN);
        info.position.y = m_mem.ReadFloat(entity + Offsets::PAWN_OLD_ORIGIN + 4);
        info.position.z = m_mem.ReadFloat(entity + Offsets::PAWN_OLD_ORIGIN + 8);
    }
    if (std::isnan(info.position.x) || std::isnan(info.position.y) || std::isnan(info.position.z))
        return false;

    // Visibility — spotted state (set by the game when line-of-sight exists)
    uint64_t spotState = entity + Offsets::PAWN_SPOTTED_STATE;
    info.spotted   = (m_mem.ReadU32(spotState + Offsets::SPOTTED_FLAGS) & 0xFF) != 0;
    info.spotMask0 = m_mem.ReadU32(spotState + Offsets::SPOTTED_BY_MASK);
    info.spotMask1 = m_mem.ReadU32(spotState + Offsets::SPOTTED_BY_MASK + 4);

    return true;
}

// ──────────────────────────────────────────────────────
// Main ESP update
// ──────────────────────────────────────────────────────
void PlayerManager::UpdateESP(std::vector<PlayerESP>& out) {
    out.clear();
    if (!m_mem.IsAttached() || !m_clientBase) return;

    m_entities.clear();

    // Throttled debug log — at most one report every 3 s
    static ULONGLONG s_lastLog = 0;
    bool doLog = (GetTickCount64() - s_lastLog) > 3000;
    if (doLog) s_lastLog = GetTickCount64();

    // Fast throttle (500 ms) — view matrix / projection diagnostics
    static ULONGLONG s_lastLogFast = 0;
    bool doLogFast = (GetTickCount64() - s_lastLogFast) > 500;
    if (doLogFast) s_lastLogFast = GetTickCount64();

    // ── Local player pawn (for team comparison + self-skip) ──
    uint64_t localPawn = m_mem.ReadU64(m_clientBase + Offsets::DW_LOCAL_PLAYER_PAWN);
    uint8_t  localTeam = 255;
    if (localPawn) {
        EntityInfo li;
        if (ReadPlayerData(localPawn, li)) localTeam = li.team;
    }

    // ── Walk entity list ──
    const int MAX_INDEX = 64;   // CS2 max entities ~64 (players + props)
    int found = 0, players = 0;

    uint64_t entitySys = m_mem.ReadU64(m_clientBase + Offsets::DW_ENTITY_LIST);
    int localCtrlIdx = -1;   // entity index of the local player's controller

    for (int i = 0; i < MAX_INDEX && entitySys; ++i) {

        uint64_t chunk = m_mem.ReadU64(entitySys + Offsets::ENT_CHUNK_TABLE +
                                       Offsets::ENT_CHUNK_STRIDE * (uint64_t)(i >> Offsets::ENT_CHUNK_SHIFT));
        if (!chunk) continue;

        uint64_t identity = chunk + Offsets::ENT_ENTRY_STRIDE * (uint64_t)(i & Offsets::ENT_INDEX_MASK);
        uint64_t entity = m_mem.ReadU64(identity + Offsets::IDT_ENTITY);
        if (!entity) continue;

        found++;

        // Class check: the list holds CONTROLLERS (CCSPlayerController),
        // pawns are resolved via the controller's m_hPawn handle.
        std::string cls = GetEntityClassName(identity);
        if (cls.find("PlayerController") == std::string::npos) continue;

        // Resolve pawn: handle & 0x7FFF = entity index (15 bits)
        uint32_t pawnHandle = m_mem.ReadU32(entity + Offsets::CTRLR_HPAWN);
        if (!pawnHandle) continue;
        uint64_t pawn = GetEntityByIndex(pawnHandle & 0x7FFF);
        if (!pawn) continue;

        EntityInfo info;
        if (!ReadPlayerData(pawn, info)) continue;

        info.isPlayer = true;
        info.isLocal  = (pawn == localPawn);
        if (pawn == localPawn) localCtrlIdx = i;
        players++;
        m_entities.push_back(info);

        if (doLog) {
            DebugLog("  idx %d: ctrl=0x%llX handle=0x%X pawn=0x%llX team=%d hp=%d",
                     i, entity, pawnHandle, pawn, info.team, info.health);
        }
    }

    if (doLog) {
        DebugLog("Scan: client=0x%llX localPawn=0x%llX localTeam=%d found=%d pawns=%d",
                 m_clientBase, localPawn, localTeam, found, players);
    }

    // ── View matrix — read LAST, right before projection. The entity walk
    //    above costs a few ms of RPM calls; reading the matrix up front left
    //    it stale while the camera rotated (boxes lagged behind the view). ──
    ViewMatrix vm = {};
    {
        auto bytes = m_mem.ReadBytes(m_clientBase + Offsets::DW_VIEW_MATRIX, 64);
        memcpy(vm.m, bytes.data(), 64);
    }

    if (doLogFast) {
        auto va = m_mem.ReadBytes(m_clientBase + Offsets::DW_VIEW_ANGLES, 12);
        float pitch = 0, yaw = 0, roll = 0;
        if (va.size() >= 12) {
            memcpy(&pitch, va.data(), 4);
            memcpy(&yaw, va.data() + 4, 4);
            memcpy(&roll, va.data() + 8, 4);
        }
        DebugLog("View p=%.1f y=%.1f r=%.1f | VM[0][0]=%.3f VM[3][3]=%.3f",
                 pitch, yaw, roll, vm.m[0][0], vm.m[3][3]);
    }

    // ── Project to screen ──
    const float SCREEN_W = (float)GetSystemMetrics(SM_CXSCREEN);
    const float SCREEN_H = (float)GetSystemMetrics(SM_CYSCREEN);

    for (const auto& ent : m_entities) {
        if (!ent.isPlayer) continue;
        if (ent.isLocal) continue;                       // skip own pawn
        if (ent.health <= 0 || ent.health > 100) continue;  // dead / invalid

        // Feet + head (player ~72 units tall; head a bit lower for box fit)
        Vector3D feet = ent.position;
        Vector3D head = { feet.x, feet.y, feet.z + 72.f };

        float fx, fy, hx, hy;
        bool okFeet = vm.WorldToScreen(feet, SCREEN_W, SCREEN_H, fx, fy, false);
        bool okHead = vm.WorldToScreen(head, SCREEN_W, SCREEN_H, hx, hy, false);
        if (!okFeet && !okHead) continue;

        float boxTop    = okHead ? hy : fy - 200.f;
        float boxBottom = okFeet ? fy : boxTop + 200.f;
        float boxH      = boxBottom - boxTop;
        if (boxH < 10.f) continue;

        float boxW = boxH / 2.4f;   // player aspect ratio

        // Visibility: spotted by anyone, or our controller's bit in the mask
        bool vis = ent.spotted;
        if (!vis && localCtrlIdx >= 0) {
            vis = (localCtrlIdx < 32)
                ? ((ent.spotMask0 >> localCtrlIdx) & 1) != 0
                : ((ent.spotMask1 >> (localCtrlIdx - 32)) & 1) != 0;
        }

        PlayerESP esp;
        esp.id      = ent.base;
        esp.boxX    = fx - boxW / 2.f;   // center on feet x
        esp.boxY    = boxTop;
        esp.boxW    = boxW;
        esp.boxH    = boxH;
        esp.health  = ent.health;
        esp.team    = (ent.team == localTeam) ? 1 : 0;   // 1 = ally, 0 = enemy
        esp.visible = vis;

        if (doLogFast) {
            DebugLog("  plr id=0x%llX scr=(%.0f,%.0f) hp=%d spotted=%d mask0=0x%X ctrl=%d vis=%d",
                     ent.base, esp.boxX, esp.boxY, ent.health,
                     ent.spotted ? 1 : 0, ent.spotMask0, localCtrlIdx, vis ? 1 : 0);
        }

        // Temporal smoothing — kills the jitter when rotating the camera.
        // 0.7 @ ~120 Hz ≈ 8 ms time constant: smooths tick snapping while
        // staying tight to the view (0.5 lagged noticeably during rotation).
        auto it = m_smooth.find(esp.id);
        if (it != m_smooth.end()) {
            constexpr float A = 0.7f;
            esp.boxX = it->second.boxX + (esp.boxX - it->second.boxX) * A;
            esp.boxY = it->second.boxY + (esp.boxY - it->second.boxY) * A;
            esp.boxW = it->second.boxW + (esp.boxW - it->second.boxW) * A;
            esp.boxH = it->second.boxH + (esp.boxH - it->second.boxH) * A;
        }

        m_smoothNext[esp.id] = esp;
        out.push_back(esp);
    }

    m_smooth.swap(m_smoothNext);
    m_smoothNext.clear();

    if (doLog) {
        DebugLog("Projection: out=%zu", out.size());
    }
}