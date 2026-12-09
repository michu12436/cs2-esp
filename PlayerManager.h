
#pragma once
#include <windows.h>
#include <vector>
#include <cstdint>
#include <string>
#include "Memory.h"
#include "ESPRenderer.h"

// ──────────────────────────────────────────────────────
// CS2 Source 2 bone / position structs
// ──────────────────────────────────────────────────────
struct Vector3D { float x, y, z; };
struct Matrix3x4 { float m[12]; };   // row-major 3x4 (for view/projection)

class PlayerManager {
public:
    bool Init();                              // find cs2.exe, attach memory
    void UpdateESP(std::vector<PlayerESP>& out);

    Memory& GetMemory() { return m_mem; }

private:
    Memory      m_mem;
    uint64_t    m_clientBase   = 0;          // client.dll base address
    uint64_t    m_engineBase   = 0;          // engine2.dll base address
    DWORD       m_cs2Pid       = 0;

    // --- module helpers ---
    bool FindModules();                       // EnumProcess modules -> client.dll, engine2.dll
    uint64_t GetModuleBase(const char* name);

    // --- entity list ---
    struct EntityInfo {
        uint64_t  base       = 0;             // entity address (C_BaseModelEntity*)
        Vector3D  position   = {};
        int       health     = 100;
        bool      isPlayer   = false;
        bool      isAlive    = true;
        uint8_t   team       = 255;           // 0=enemy, 1=ally, 255=unknown
        Vector3D  headPos    = {};            // bone[0] position for head ESP
        bool      hasHeadBone= false;
    };

    std::vector<EntityInfo> m_entities;       // cached entity list
    uint64_t FindEntityList();                // walk C_EntityList from clientstate / client.dll
};
