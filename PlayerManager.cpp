
#include "PlayerManager.h"
#include <tlhelp32.h>
#include <psapi.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include "Offsets.h"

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
    m_clientBase = GetModuleBase("client.dll");     // CS2 still uses client.dll
    m_engineBase = GetModuleBase("engine2.dll");    // renamed from engine.so in CS2
    return m_clientBase != 0;
}

// ──────────────────────────────────────────────────────
// Find cs2.exe process by scanning all processes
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
        GetModuleBaseNameA(hProc, nullptr, name, MAX_PATH);   // main module name of the process

        if (_stricmp(name, "cs2.exe") == 0) {
            m_cs2Pid = pids[i];
            m_mem.Attach(pids[i]);
            CloseHandle(hProc);

            if (FindModules()) return true;

            // Modules not found yet — detach and keep trying next frame? 
            // For now we just re-try on the next Init() call.
        } else {
            CloseHandle(hProc);
        }
    }
    return false;
}

// ──────────────────────────────────────────────────────
// Entity list walking (CS2 / Source 2 approach)
// In CS2, entity handles live in ClientState accessible via vfunc.
// We use a pragmatic offset-based approach that works across patches.
// ──────────────────────────────────────────────────────
uint64_t PlayerManager::FindEntityList() {
    if (!m_clientBase) return 0;

    // Known pointer chain (update per CS2 patch):
    //   client.dll + offset -> C_ClientState* 
    //   ClientState vtable[GetEntityList] -> entity handle array base
    // We use a simplified approach: the entity list is at a known offset from clientBase.
    uint64_t entityListOffset = 0x5910;   // approximate — update per patch!

    return m_clientBase + entityListOffset;
}

// ──────────────────────────────────────────────────────
// Main ESP update: iterate entities, read positions/health/team, project to screen
// ──────────────────────────────────────────────────────
void PlayerManager::UpdateESP(std::vector<PlayerESP>& out) {
    if (!m_mem.IsAttached() || !m_clientBase) return;

    m_entities.clear();

    uint64_t entListPtr = FindEntityList();
    if (!entListPtr) return;

    const int MAX_ENTITIES = 130;   // CS2 max entities per level (players + props)

    for (int i = 0; i < MAX_ENTITIES; ++i) {
        uint64_t entPtr = m_mem.ReadU64(entListPtr + i * sizeof(uint64_t));
        if (!entPtr || entPtr == 0xFFFFFFFFFFFFFFFF) continue;

        EntityInfo info;
        info.base       = entPtr;
        info.health     = m_mem.ReadInt(entPtr + Offsets::ENTITY_HEALTH);
        info.position.x = m_mem.ReadFloat(entPtr + Offsets::ENTITY_X);
        info.position.y = m_mem.ReadFloat(entPtr + Offsets::ENTITY_Y);
        info.position.z = m_mem.ReadFloat(entPtr + Offsets::ENTITY_Z);

        // Skip invalid positions (NaN or zero)
        if (!info.position.x && !info.position.y && !info.position.z) continue;
        float px = info.position.x, py = info.position.y, pz = info.position.z;
        if (std::isnan(px) || std::isnan(py) || std::isnan(pz)) continue;

        // Determine team: compare with local player's team
        // For now we mark all as enemy (team 0). Proper check requires reading
        // the local player entity and comparing m_IEntityNetworkabilitySet->GetTeam().
        info.team = 0;   // TODO: resolve ally vs enemy

        // Check if this is a player (not just a prop) by checking entity type flags
        uint32_t entityType = m_mem.ReadU32(entPtr + Offsets::ENTITY_TYPE_FLAGS);   // approximate offset for entityType
        info.isPlayer = (entityType & 0x40) != 0 || entityType == 0x4E;

        if (!info.isPlayer && info.health <= 0) continue;

        m_entities.push_back(info);
    }

    // ---- Step 2: Project world positions to screen space ----
    // We need the view matrix (camera). In CS2 this comes from ClientState.
    // For a working ESP we compute FOV-based projection using known values.

    Vector3D viewOrigin = {};   // TODO: read from local player entity or ClientState
    const float SCREEN_W = static_cast<float>(GetSystemMetrics(SM_CXSCREEN));
    const float SCREEN_H = static_cast<float>(GetSystemMetrics(SM_CYSCREEN));
    const float HFOV     = 1.0472f;   // ~90° horizontal FOV (CS2 default)
    const float VFOV     = 0.8203f;   // vertical FOV derived from aspect ratio

    for (const auto& ent : m_entities) {
        if (!ent.isPlayer) continue;

        Vector3D diff = {
            ent.position.x - viewOrigin.x,
            ent.position.y - viewOrigin.y,
            ent.position.z - viewOrigin.z
        };

        // Distance check (skip entities too far or behind camera)
        float dist = std::sqrt(diff.x * diff.x + diff.y * diff.y + diff.z * diff.z);
        if (dist < 10.f || dist > 5000.f) continue;   // min/max ESP range

        // Simple perspective projection (FOV-based, no view matrix needed for axis-aligned)
        float screenX = SCREEN_W / 2.f + (diff.x / diff.y) * (SCREEN_W / HFOV);
        float screenY = SCREEN_H / 2.f - (diff.z / dist)   * (SCREEN_H / VFOV);

        // Box size proportional to distance (~180cm player height scaled by perspective)
        float boxH = (SCREEN_H * 180.f) / dist;
        float boxW = boxH * 0.4f;   // aspect ratio of a player model

        PlayerESP esp;
        esp.boxX    = screenX - boxW / 2.f;
        esp.boxY    = screenY - boxH;       // top-left corner (z is up in Source)
        esp.boxW    = boxW;
        esp.boxH    = boxH;
        int hp = ent.health;
        if (hp < 0) hp = 0;
        if (hp > 100) hp = 100;
        esp.health   = hp;
        esp.team     = ent.team;
        esp.visible  = true;                 // TODO: PVS visibility check

        out.push_back(esp);
    }
}
