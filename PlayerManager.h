#pragma once
#include <windows.h>
#include <vector>
#include <unordered_map>
#include <cstdint>
#include <string>
#include "Memory.h"
#include "ESPRenderer.h"

struct Vector3D { float x, y, z; };

// 4x4 view matrix (row-major) read from client.dll + dwViewMatrix.
// Row 3 = depth (w), rows 0/1 = projected x/y. WorldToScreen in PlayerManager.
struct ViewMatrix {
    float m[4][4];

    // World → screen. Returns false if behind camera / off screen.
    bool WorldToScreen(const Vector3D& pos, float screenW, float screenH,
                       float& outX, float& outY, bool checkBounds = true) const;
};

class PlayerManager {
public:
    bool Init();                              // find cs2.exe, attach memory
    void UpdateESP(std::vector<PlayerESP>& out);

    Memory& GetMemory() { return m_mem; }

private:
    Memory      m_mem;
    uint64_t    m_clientBase   = 0;
    uint64_t    m_engineBase   = 0;
    DWORD       m_cs2Pid       = 0;

    // --- module helpers ---
    bool FindModules();
    uint64_t GetModuleBase(const char* name);

    // --- entity list (CGameEntitySystem) ---
    uint64_t GetEntityByIndex(int index);            // → CEntityInstance* (0 if empty)
    std::string GetEntityClassName(uint64_t identity); // e.g. "C_CSPlayerPawn"

    // --- per-entity reads ---
    struct EntityInfo {
        uint64_t  base       = 0;
        Vector3D  position   = {};
        uint64_t  boneArray  = 0;        // matrix3x4[30+] — sceneNode→modelState+0x80
        int       health     = 0;
        uint8_t   team       = 255;
        bool      isPlayer   = false;
        bool      isLocal    = false;
        bool      spotted    = false;    // spotted by ANYONE (log only)
        uint32_t  spotMask0  = 0;
        uint32_t  spotMask1  = 0;
    };

    bool ReadPlayerData(uint64_t entity, EntityInfo& info);

    std::vector<EntityInfo> m_entities;
};