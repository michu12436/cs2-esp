#pragma once
#include <windows.h>
#include <cstdint>

// ──────────────────────────────────────────────────────
// CS2 material chams — external VTable hook + shellcode
//
// Port of xsip/CS2-External-Chams (+ PureLiquid patterns):
//   1. Map tier0 / materialsystem2 / scenesystem from the game
//      into OUR process at the SAME base (VirtualAlloc at the
//      remote base + copy) → local pattern scans + export parsing,
//      addresses valid in-game.
//   2. CreateMaterial: remote thread runs LoadKV3 (tier0 export)
//      + CreateMaterial (pattern-scanned) → "LatexChams" material
//      (csgo_character.vfx, Z-buffer off, flat tint).
//   3. Hook: pattern-scan scenesystem.dll for RenderObjects, find
//      the VTable slot, write shellcode address into it. The hook
//      (running IN-GAME) stamps every non-weapon animatable scene
//      object with the chams color + material.
// ──────────────────────────────────────────────────────

// ── Game-side structures ──────────────────────────────

struct KV3ID_t {
    const char* szName;
    uint64_t    unk0;
    uint64_t    unk1;
};

// CBaseSceneData — one animatable scene object (sizeof 0x68)
struct CBaseSceneData {
    char    pad0[0x18];
    void*   sceneObject;      // 0x18
    void*   material;         // 0x20
    void*   material2;        // 0x28
    char    pad1[0x20];       // 0x30
    uint8_t r, g, b, a;       // 0x50
    char    pad2[0x14];       // 0x54
};
static_assert(sizeof(CBaseSceneData) == 0x68);

// Remote hook data — written by us, read by the shellcode in-game
struct ChamsHookData {
    uint64_t  originalFunc;
    void*     hMaterialToUse;   // CStrongHandle<CMaterial2>* → first qword = material ptr
    bool      bChamsEnabled;
    uint8_t   r, g, b, a;
    char      weaponStr[8];
    uintptr_t pStrstr;
};

struct CreateMaterialCtx {
    void*       kv;                 // remote KV3 buffer
    void*       loadKv3;
    void*       createMaterial;
    void**      pCreatedMaterial;   // out: CStrongHandle<CMaterial2>*
    void*       pMaterialSystem;    // unused (layout compat)
    const char* szMat;              // remote: KV3 material text
    const char* szMatName;
    const char* szKvIdName;
    bool        bHadErrors;
    bool        bFinished;
};

class Chams {
public:
    bool Init();       // attach to cs2.exe + map the three modules
    bool Install();    // create material + install the VTable hook
    void Uninstall();  // restore the VTable slot
    void SetEnabled(bool on);
    void SetColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a);

    bool IsHooked()  const { return m_hooked; }
    bool IsEnabled() const { return m_enabled; }

private:
    struct Mod {
        uint64_t base = 0, size = 0;
        bool     mapped = false;
    };

    HANDLE m_proc = nullptr;
    DWORD  m_pid  = 0;

    Mod m_tier0, m_matsys, m_scenesys;

    // Hook state
    uint64_t m_hookDataRemote  = 0;   // ChamsHookData in game memory
    uint64_t m_shellcodeRemote = 0;   // hook shellcode in game memory
    uint64_t m_vtableSlot      = 0;   // scenesystem VTable entry we overwrite
    uint64_t m_origFunc        = 0;   // original RenderObjects
    uint64_t m_dataPtrStorage  = 0;   // remote 8-byte slot → &hookData (RIP target)
    uint64_t m_origPtrStorage  = 0;   // remote 8-byte slot → originalFunc (RIP target)
    void*    m_material        = nullptr;  // CStrongHandle<CMaterial2>*
    bool     m_hooked  = false;
    bool     m_enabled = false;

    // Remote memory
    bool  ReadR(uint64_t addr, void* buf, size_t n);
    bool  WriteR(uint64_t addr, const void* buf, size_t n);
    template <typename T>
    bool  WriteRAt(uint64_t addr, const T& v) { return WriteR(addr, &v, sizeof(T)); }
    void* AllocR(size_t n, DWORD prot = PAGE_EXECUTE_READWRITE);
    void* AllocAndWriteString(const char* s);

    // Module handling
    bool     MapModule(const char* name, Mod& m);
    uint64_t ScanModule(const Mod& m, const char* sig);
    uintptr_t ExportAddr(const Mod& m, const char* name);
    bool     FindVTable(const Mod& m, uint64_t fn, uint64_t& vtableStart, int& index);

    // Shellcode
    void* AllocAndWriteShellcode(void* start, void* end);
    bool  PatchRipLoads(uint64_t remoteCode, const uint8_t* localCode, size_t size);

    // Material
    void* CreateChamsMaterial();
};