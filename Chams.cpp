#include "Chams.h"
#include "DebugLog.h"
#include <cstring>
#include <string.h>
#include <cstdio>
#include <cstdlib>
#include <cstddef>
#include <vector>
#include <string>
#include <TlHelp32.h>
#include <psapi.h>

#pragma comment(lib, "psapi.lib")

// ──────────────────────────────────────────────────────
// Patterns (xsip/CS2-External-Chams + PureLiquid)
// ──────────────────────────────────────────────────────

// scenesystem.dll → CAnimatableSceneObjectDesc::RenderObjects
// 2026-06 rebuild: old pattern ("48 8B C4 53 57 41 54 48 81 EC ... 49 63 F9")
// no longer present — MSVC changed the prologue. New signature verified
// offline against scenesystem.dll via RTTI: vftable RVA 0x5E5C88
// (COL 0x606DC0 → TD 0x67C448 → ".?AVCAnimatableSceneObjectDesc@@"),
// slot 4 → RVA 0x7D7C0 (905 B, largest vfunc). The 16-byte prefix below
// is unique in the whole DLL.
#define RENDER_FN_PATTERN \
    "48 8B C4 48 89 58 20 4C 89 40 18 48 89 50 10 48 89 48 08 55 56 57 41 54 41 55 41 56 41 57"

// materialsystem2.dll → CreateMaterial
#define CREATE_MAT_PATTERN \
    "48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 81 EC 10 01 00 00 48 8B 05 ?? ?? ?? ?? 48"

// tier0.dll export
#define LOAD_KV3_EXPORT \
    "?LoadKV3@@YA_NPEAVKeyValues3@@PEAVCUtlString@@PEBDAEBUKV3ID_t@@2I@Z"

// ──────────────────────────────────────────────────────
// Shellcode globals — the hook loads these RIP-relative;
// PatchRipLoads() retargets them to remote storage slots.
// ──────────────────────────────────────────────────────
static void* g_pHookData = nullptr;
static void* g_pOriginalRenderObjects = nullptr;

// ──────────────────────────────────────────────────────
// Shellcode: RenderObjects hook (runs IN-GAME)
// ──────────────────────────────────────────────────────
#pragma code_seg(".ChamsRenderHookSeg")
#pragma optimize("", off)
#pragma check_stack(off)

__declspec(safebuffers)
uint64_t __fastcall ChamsRenderHook(
        uint64_t a1, uint64_t a2, CBaseSceneData* a3, int32_t a4,
        uint64_t a5, uint64_t a6, uint64_t a7)
{
    ChamsHookData* data = (ChamsHookData*)g_pHookData;

    typedef uint64_t (__fastcall* RenderFn)(uint64_t, uint64_t, CBaseSceneData*,
                                            int32_t, uint64_t, uint64_t, uint64_t);
    RenderFn original = (RenderFn)g_pOriginalRenderObjects;

    if (!data) {
        return original(a1, a2, a3, a4, a5, a6, a7);
    }

    // Model name chain: a3[0] → +0x8 → +0x8 → +0x8 (model impl → name)
    uintptr_t pModelImpl = *reinterpret_cast<uintptr_t*>(
        *reinterpret_cast<uintptr_t*>(
            *reinterpret_cast<uintptr_t*>(a3) + 0x8));
    const char* pModelStr = pModelImpl
        ? *reinterpret_cast<const char**>(pModelImpl + 0x8)
        : nullptr;

    typedef char* (__cdecl* StrstrFn)(const char*, const char*);
    StrstrFn strstr_fn = (StrstrFn)data->pStrstr;

    // Skip weapon models
    if (pModelStr && strstr_fn(pModelStr, data->weaponStr)) {
        return original(a1, a2, a3, a4, a5, a6, a7);
    }

    if (data->bChamsEnabled) {
        for (int i = 0; i < a4; ++i) {
            CBaseSceneData* scene = &a3[i];
            if (!scene) continue;
            scene->r = data->r;
            scene->g = data->g;
            scene->b = data->b;
            scene->a = data->a;
            if (data->hMaterialToUse) {
                scene->material  = *(void**)data->hMaterialToUse;
                scene->material2 = *(void**)data->hMaterialToUse;
            }
        }
    }

    return original(a1, a2, a3, a4, a5, a6, a7);
}

void ChamsRenderHookEnd() {}

#pragma check_stack()
#pragma optimize("", on)
#pragma code_seg()

// ──────────────────────────────────────────────────────
// Shellcode: CreateMaterial thread (runs IN-GAME)
// ──────────────────────────────────────────────────────
#pragma code_seg(".ChamsCreateMatSeg")
#pragma optimize("", off)
#pragma runtime_checks("", off)
#pragma check_stack(off)

__declspec(safebuffers)
DWORD WINAPI ChamsCreateMaterialThread(LPVOID lpParam)
{
    CreateMaterialCtx* ctx = (CreateMaterialCtx*)lpParam;

    // Zero the KV3 buffer (manual loop — no CRT inside shellcode)
    uint8_t* kv = (uint8_t*)ctx->kv;
    for (size_t i = 0; i < 0x118; ++i) kv[i] = 0;

    KV3ID_t kvId;
    kvId.szName = ctx->szKvIdName;
    kvId.unk0   = 0x469806E97412167CULL;
    kvId.unk1   = 0xE73790B53EE6F2AFULL;

    typedef bool (__fastcall* LoadKV3Fn)(void* kv, void* a2, const char* name,
                                         const KV3ID_t* id, void* a5);
    LoadKV3Fn LoadKV3 = (LoadKV3Fn)ctx->loadKv3;

    if (!LoadKV3(kv, nullptr, ctx->szMat, &kvId, nullptr)) {
        ctx->bHadErrors = true;
        ctx->bFinished  = true;
        return 0;
    }

    typedef void (*CreateMaterialFn)(void* sys, void** outMat, const char* name,
                                     void* kv, int a5, int a6);
    CreateMaterialFn CreateMaterial = (CreateMaterialFn)ctx->createMaterial;

    void* mat = nullptr;
    CreateMaterial(nullptr, &mat, ctx->szMatName, kv, 0, 1);

    if (mat) {
        ctx->pCreatedMaterial = (void**)mat;   // CStrongHandle<CMaterial2>*
        ctx->bHadErrors = false;
    } else {
        ctx->bHadErrors = true;
    }
    ctx->bFinished = true;
    return 1;
}

DWORD WINAPI ChamsCreateMaterialThreadEnd() { return 0; }

#pragma check_stack()
#pragma runtime_checks("", restore)
#pragma optimize("", on)
#pragma code_seg()

// ──────────────────────────────────────────────────────
// Chams material definition (KV3)
// ──────────────────────────────────────────────────────
static const char* GetLatexChams()
{
    return R"(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
			format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
			{
                shader = "csgo_character.vfx"
                F_DISABLE_Z_BUFFERING = 1
                F_DISABLE_Z_PREPASS = 1
                F_DISABLE_Z_WRITE = 1
                F_BLEND_MODE = 1
                g_vColorTint = [1.0, 1.0, 1.0, 1.0]
                g_bFogEnabled = 0
                g_flMetalness = 0.000
                g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
                g_tAmbientOcclusion = resource:"materials/default/default_ao_tga_79a2e0d0.vtex"
                g_tNormal = resource:"materials/default/default_normal_tga_1b833b2a.vtex"
                g_tMetalness = resource:"materials/default/default_metal_tga_8fbc2820.vtex"
			})";
}

// ──────────────────────────────────────────────────────
// Remote memory helpers
// ──────────────────────────────────────────────────────
bool Chams::ReadR(uint64_t addr, void* buf, size_t n)
{
    SIZE_T got = 0;
    return ReadProcessMemory(m_proc, (LPCVOID)addr, buf, n, &got) && got == n;
}

bool Chams::WriteR(uint64_t addr, const void* buf, size_t n)
{
    SIZE_T put = 0;
    return WriteProcessMemory(m_proc, (LPVOID)addr, buf, n, &put) && put == n;
}

void* Chams::AllocR(size_t n, DWORD prot)
{
    return VirtualAllocEx(m_proc, nullptr, n, MEM_RESERVE | MEM_COMMIT, prot);
}

void* Chams::AllocAndWriteString(const char* s)
{
    size_t len = strlen(s) + 1;
    void* p = AllocR(len, PAGE_READWRITE);
    if (p && !WriteR((uint64_t)p, s, len)) return nullptr;
    return p;
}

// ──────────────────────────────────────────────────────
// Module mapping
// ──────────────────────────────────────────────────────
bool Chams::MapModule(const char* name, Mod& m)
{
    HMODULE mods[4096];
    DWORD needed = 0;
    if (!K32EnumProcessModules(m_proc, mods, sizeof(mods), &needed)) {
        DebugLog("Chams: K32EnumProcessModules failed (%lu)", GetLastError());
        return false;
    }
    int count = (int)(needed / sizeof(HMODULE));

    for (int i = 0; i < count; ++i) {
        char path[MAX_PATH];
        if (!K32GetModuleFileNameExA(m_proc, mods[i], path, MAX_PATH)) continue;

        const char* fn = strrchr(path, '\\');
        fn = fn ? fn + 1 : path;
        if (_stricmp(fn, name) != 0) continue;

        MODULEINFO mi{};
        if (!K32GetModuleInformation(m_proc, mods[i], &mi, sizeof(mi))) {
            DebugLog("Chams: GetModuleInformation(%s) failed", name);
            return false;
        }

        m.base = (uint64_t)mi.lpBaseOfDll;
        m.size = mi.SizeOfImage;
        DebugLog("Chams: mapping %s base=%llX size=%llu MB",
                 name, (unsigned long long)m.base,
                 (unsigned long long)(m.size >> 20));

        // Read the whole module remotely
        std::vector<uint8_t> buf(m.size);
        if (!ReadR(m.base, buf.data(), m.size)) {
            DebugLog("Chams: read %s failed", name);
            return false;
        }

        // Mirror it into OUR process at the SAME base
        void* local = VirtualAlloc((LPVOID)m.base, m.size,
                                   MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (!local) {
            DebugLog("Chams: VirtualAlloc(%llX) failed (%lu) — address collision?",
                     (unsigned long long)m.base, GetLastError());
            return false;
        }
        memcpy(local, buf.data(), m.size);
        m.mapped = true;
        return true;
    }
    DebugLog("Chams: module %s not found in game", name);
    return false;
}

// ──────────────────────────────────────────────────────
// Pattern scan over a mapped module
// ──────────────────────────────────────────────────────
uint64_t Chams::ScanModule(const Mod& m, const char* sig)
{
    std::vector<int> tokens;
    const char* p = sig;
    while (*p) {
        while (*p == ' ') ++p;
        if (!*p) break;
        if (*p == '?') { while (*p == '?') ++p; tokens.push_back(-1); }
        else {
            int v = (int)strtol(p, (char**)&p, 16);
            tokens.push_back(v);
        }
    }
    if (tokens.empty()) return 0;

    const uint8_t* base = (const uint8_t*)m.base;
    size_t n = tokens.size();
    for (size_t i = 0; i + n <= m.size; ++i) {
        bool ok = true;
        for (size_t j = 0; j < n; ++j) {
            if (tokens[j] >= 0 && base[i + j] != (uint8_t)tokens[j]) { ok = false; break; }
        }
        if (ok) return m.base + i;
    }
    return 0;
}

// ──────────────────────────────────────────────────────
// Export address from a mapped module
// ──────────────────────────────────────────────────────
uintptr_t Chams::ExportAddr(const Mod& m, const char* name)
{
    auto dos = (PIMAGE_DOS_HEADER)m.base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return 0;
    auto nt = (PIMAGE_NT_HEADERS)(m.base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return 0;

    auto& dd = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXPORT];
    if (!dd.VirtualAddress || !dd.Size) return 0;

    auto exp = (PIMAGE_EXPORT_DIRECTORY)(m.base + dd.VirtualAddress);
    auto names = (DWORD*)(m.base + exp->AddressOfNames);
    auto ords  = (WORD*)(m.base + exp->AddressOfNameOrdinals);
    auto funcs = (DWORD*)(m.base + exp->AddressOfFunctions);

    for (DWORD i = 0; i < exp->NumberOfNames; ++i) {
        const char* n = (const char*)(m.base + names[i]);
        if (_stricmp(n, name) == 0)
            return m.base + funcs[ords[i]];
    }
    return 0;
}

// ──────────────────────────────────────────────────────
// VTable search: find the slot + vtable start for fn
// ──────────────────────────────────────────────────────
bool Chams::FindVTable(const Mod& m, uint64_t fn, uint64_t& vtableStart, int& index)
{
    auto dos = (PIMAGE_DOS_HEADER)m.base;
    auto nt = (PIMAGE_NT_HEADERS)(m.base + dos->e_lfanew);
    auto sec = IMAGE_FIRST_SECTION(nt);

    for (WORD s = 0; s < nt->FileHeader.NumberOfSections; ++s) {
        if (_stricmp((char*)sec[s].Name, ".rdata") != 0) continue;

        uint64_t addr = m.base + sec[s].VirtualAddress;
        size_t   size = sec[s].Misc.VirtualSize;

        for (size_t i = 0; i + 8 <= size; i += 8) {
            uint64_t* ptr = (uint64_t*)(addr + i);
            if (*ptr != fn) continue;

            // Back-scan: count consecutive in-module pointers before this slot
            size_t   backScan = i;
            int      functionIndex = 0;
            uint64_t vtStart = 0;
            while (backScan >= 8) {
                backScan -= 8;
                uint64_t cand = *(uint64_t*)(addr + backScan);
                if (cand > m.base && cand < m.base + m.size) {
                    ++functionIndex;
                } else {
                    vtStart = addr + backScan + 8;
                    break;
                }
            }
            if (vtStart == 0)
                vtStart = addr + (i - (size_t)(functionIndex * 8));

            if (vtStart && functionIndex >= 0) {
                vtableStart = vtStart;
                index = functionIndex;
                return true;
            }
        }
    }
    return false;
}

// ──────────────────────────────────────────────────────
// Shellcode: copy [start,end) into the game + patch RIP loads
// ──────────────────────────────────────────────────────
void* Chams::AllocAndWriteShellcode(void* start, void* end)
{
    size_t size = (uint8_t*)end - (uint8_t*)start;
    void* remote = AllocR(size);
    if (!remote) {
        DebugLog("Chams: AllocR(%zu) for shellcode failed", size);
        return nullptr;
    }
    if (!WriteR((uint64_t)remote, start, size)) {
        DebugLog("Chams: write shellcode failed");
        return nullptr;
    }
    DebugLog("Chams: shellcode @ %llX (%zu bytes)",
             (unsigned long long)remote, size);
    return remote;
}

// Retarget every `mov reg, [rip+disp]` that loads one of our two
// shellcode globals so it instead loads from remote storage slots.
bool Chams::PatchRipLoads(uint64_t remoteCode, const uint8_t* localCode, size_t size)
{
    int patched = 0;

    for (size_t i = 0; i + 7 <= size; ++i) {
        // REX.W (48) or REX.WR (4C) + 8B  →  mov r64, r/m64
        uint8_t rex = localCode[i];
        if (rex != 0x48 && rex != 0x4C) continue;
        if (localCode[i + 1] != 0x8B) continue;
        uint8_t modrm = localCode[i + 2];
        if ((modrm & 0xC5) != 0x05) continue;   // mod=00, rm=101 → [rip+disp32]

        int32_t disp = *(const int32_t*)(localCode + i + 3);
        uintptr_t localInstr = (uintptr_t)(localCode + i);
        uintptr_t ripTarget  = localInstr + 7 + disp;

        uint64_t remoteInstr = remoteCode + i;
        int64_t  newDisp = 0;
        bool     doPatch = false;

        if (ripTarget == (uintptr_t)&g_pHookData) {
            newDisp = (int64_t)m_dataPtrStorage - (int64_t)(remoteInstr + 7);
            doPatch = true;
        } else if (ripTarget == (uintptr_t)&g_pOriginalRenderObjects) {
            newDisp = (int64_t)m_origPtrStorage - (int64_t)(remoteInstr + 7);
            doPatch = true;
        }

        if (doPatch) {
            int32_t d32 = (int32_t)newDisp;
            WriteR(remoteInstr + 3, &d32, 4);
            ++patched;
        }
    }
    DebugLog("Chams: RIP-patched %d load(s)", patched);
    return patched > 0;
}

// ──────────────────────────────────────────────────────
// Material creation
// ──────────────────────────────────────────────────────
void* Chams::CreateChamsMaterial()
{
    uintptr_t loadKv3 = ExportAddr(m_tier0, LOAD_KV3_EXPORT);
    if (!loadKv3) {
        DebugLog("Chams: LoadKV3 export not found in tier0.dll");
        return nullptr;
    }

    uint64_t createMat = ScanModule(m_matsys, CREATE_MAT_PATTERN);
    if (!createMat) {
        DebugLog("Chams: CreateMaterial pattern not found in materialsystem2.dll");
        return nullptr;
    }
    DebugLog("Chams: LoadKV3=%llX CreateMaterial=%llX",
             (unsigned long long)loadKv3, (unsigned long long)createMat);

    // Remote strings
    void* szMat     = AllocAndWriteString(GetLatexChams());
    void* szMatName = AllocAndWriteString("LatexChamsMaterial");
    void* szKvId    = AllocAndWriteString("generic");
    if (!szMat || !szMatName || !szKvId) return nullptr;

    // Remote KV3 buffer (0x100 pad + 0x118 KV3)
    void* kvBuf = AllocR(0x100 + 0x118, PAGE_READWRITE);
    if (!kvBuf) return nullptr;
    void* kv = (uint8_t*)kvBuf + 0x100;

    // Remote ctx
    CreateMaterialCtx ctx{};
    ctx.kv             = kv;
    ctx.loadKv3        = (void*)loadKv3;
    ctx.createMaterial = (void*)createMat;
    ctx.pCreatedMaterial = nullptr;
    ctx.pMaterialSystem  = nullptr;
    ctx.szMat          = (const char*)szMat;
    ctx.szMatName      = (const char*)szMatName;
    ctx.szKvIdName     = (const char*)szKvId;
    ctx.bHadErrors     = false;
    ctx.bFinished      = false;

    void* remoteCtx = AllocR(sizeof(CreateMaterialCtx), PAGE_READWRITE);
    if (!remoteCtx) return nullptr;
    if (!WriteR((uint64_t)remoteCtx, &ctx, sizeof(ctx))) return nullptr;

    // Shellcode thread
    void* shellcode = AllocAndWriteShellcode(
        (void*)ChamsCreateMaterialThread, (void*)ChamsCreateMaterialThreadEnd);
    if (!shellcode) return nullptr;

    HANDLE hThread = CreateRemoteThread(m_proc, nullptr, 0,
        (LPTHREAD_START_ROUTINE)shellcode, remoteCtx, 0, nullptr);
    if (!hThread) {
        DebugLog("Chams: CreateRemoteThread(material) failed (%lu)", GetLastError());
        return nullptr;
    }
    WaitForSingleObject(hThread, 10000);
    CloseHandle(hThread);

    // Read result
    CreateMaterialCtx result{};
    if (!ReadR((uint64_t)remoteCtx, &result, sizeof(result))) {
        DebugLog("Chams: read material ctx failed");
        return nullptr;
    }
    if (!result.bFinished) {
        DebugLog("Chams: material thread timed out");
        return nullptr;
    }
    if (result.bHadErrors || !result.pCreatedMaterial) {
        DebugLog("Chams: CreateMaterial failed (hadErrors=%d)", result.bHadErrors ? 1 : 0);
        return nullptr;
    }

    DebugLog("Chams: material created @ %llX",
             (unsigned long long)(uintptr_t)result.pCreatedMaterial);
    return result.pCreatedMaterial;   // CStrongHandle<CMaterial2>*
}

// ──────────────────────────────────────────────────────
// Init / Install / Uninstall
// ──────────────────────────────────────────────────────
bool Chams::Init()
{
    // Find cs2.exe
    DWORD pid = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32 pe{};
        pe.dwSize = sizeof(pe);
        if (Process32First(snap, &pe)) {
            do {
                if (_wcsicmp(pe.szExeFile, L"cs2.exe") == 0) { pid = pe.th32ProcessID; break; }
            } while (Process32Next(snap, &pe));
        }
        CloseHandle(snap);
    }
    if (!pid) {
        DebugLog("Chams: cs2.exe not found");
        return false;
    }

    m_proc = OpenProcess(PROCESS_ALL_ACCESS, FALSE, pid);
    if (!m_proc) {
        DebugLog("Chams: OpenProcess(%lu) failed (%lu)", pid, GetLastError());
        return false;
    }
    m_pid = pid;
    DebugLog("Chams: attached to cs2.exe pid=%lu", pid);

    if (!MapModule("tier0.dll", m_tier0))          { DebugLog("Chams: map tier0 failed"); return false; }
    if (!MapModule("materialsystem2.dll", m_matsys)) { DebugLog("Chams: map materialsystem2 failed"); return false; }
    if (!MapModule("scenesystem.dll", m_scenesys))   { DebugLog("Chams: map scenesystem failed"); return false; }

    DebugLog("Chams: modules mapped OK");
    return true;
}

bool Chams::Install()
{
    // 1. Material
    m_material = CreateChamsMaterial();
    if (!m_material) {
        DebugLog("Chams: material creation failed — hook will use default materials");
        // Not fatal: the hook still stamps colors; material stays null.
    }

    // 2. RenderObjects pattern
    uint64_t fn = ScanModule(m_scenesys, RENDER_FN_PATTERN);
    if (!fn) {
        DebugLog("Chams: RenderObjects pattern not found in scenesystem.dll");
        return false;
    }
    DebugLog("Chams: RenderObjects @ %llX", (unsigned long long)fn);

    // 3. VTable slot
    uint64_t vtStart = 0;
    int index = 0;
    if (!FindVTable(m_scenesys, fn, vtStart, index)) {
        DebugLog("Chams: VTable for RenderObjects not found");
        return false;
    }
    m_vtableSlot = vtStart + (uint64_t)index * 8;
    DebugLog("Chams: VTable slot @ %llX (index=%d)",
             (unsigned long long)m_vtableSlot, index);

    // 4. Original function
    if (!ReadR(m_vtableSlot, &m_origFunc, 8) || !m_origFunc) {
        DebugLog("Chams: read original RenderObjects failed");
        return false;
    }
    DebugLog("Chams: original RenderObjects @ %llX", (unsigned long long)m_origFunc);

    // 5. Hook data
    m_hookDataRemote = (uint64_t)AllocR(sizeof(ChamsHookData), PAGE_READWRITE);
    if (!m_hookDataRemote) { DebugLog("Chams: alloc hook data failed"); return false; }

    ChamsHookData hd{};
    hd.originalFunc   = m_origFunc;
    hd.hMaterialToUse = m_material;
    hd.bChamsEnabled  = false;
    hd.r = 255; hd.g = 50; hd.b = 50; hd.a = 255;
    strcpy_s(hd.weaponStr, sizeof(hd.weaponStr), "weapon");
    hd.pStrstr = (uintptr_t)GetProcAddress(GetModuleHandleA("ucrtbase.dll"), "strstr");
    if (!hd.pStrstr) { DebugLog("Chams: strstr not found"); return false; }

    if (!WriteR(m_hookDataRemote, &hd, sizeof(hd))) {
        DebugLog("Chams: write hook data failed"); return false;
    }

    // 6. RIP-target storage slots (in the game)
    m_dataPtrStorage = (uint64_t)AllocR(8, PAGE_READWRITE);
    m_origPtrStorage = (uint64_t)AllocR(8, PAGE_READWRITE);
    if (!m_dataPtrStorage || !m_origPtrStorage) {
        DebugLog("Chams: alloc RIP storage failed"); return false;
    }
    WriteR(m_dataPtrStorage, &m_hookDataRemote, 8);
    WriteR(m_origPtrStorage, &m_origFunc, 8);

    // 7. Hook shellcode
    void* shellcode = AllocAndWriteShellcode(
        (void*)ChamsRenderHook, (void*)ChamsRenderHookEnd);
    if (!shellcode) { DebugLog("Chams: alloc hook shellcode failed"); return false; }
    m_shellcodeRemote = (uint64_t)shellcode;

    // Patch RIP loads in the remote copy
    size_t scSize = (uint8_t*)ChamsRenderHookEnd - (uint8_t*)ChamsRenderHook;
    PatchRipLoads(m_shellcodeRemote, (const uint8_t*)ChamsRenderHook, scSize);

    // 8. Write the hook address into the VTable slot
    DWORD oldProt = 0;
    VirtualProtectEx(m_proc, (LPVOID)m_vtableSlot, 8, PAGE_EXECUTE_READWRITE, &oldProt);
    if (!WriteR(m_vtableSlot, &m_shellcodeRemote, 8)) {
        DebugLog("Chams: write VTable slot failed");
        VirtualProtectEx(m_proc, (LPVOID)m_vtableSlot, 8, oldProt, &oldProt);
        return false;
    }
    VirtualProtectEx(m_proc, (LPVOID)m_vtableSlot, 8, oldProt, &oldProt);
    FlushInstructionCache(m_proc, (LPVOID)m_vtableSlot, 8);

    m_hooked = true;
    m_enabled = false;
    DebugLog("Chams: HOOK INSTALLED (slot=%llX sc=%llX data=%llX)",
             (unsigned long long)m_vtableSlot,
             (unsigned long long)m_shellcodeRemote,
             (unsigned long long)m_hookDataRemote);
    return true;
}

void Chams::Uninstall()
{
    if (!m_hooked || !m_vtableSlot || !m_origFunc) return;

    DWORD oldProt = 0;
    VirtualProtectEx(m_proc, (LPVOID)m_vtableSlot, 8, PAGE_EXECUTE_READWRITE, &oldProt);
    WriteR(m_vtableSlot, &m_origFunc, 8);
    VirtualProtectEx(m_proc, (LPVOID)m_vtableSlot, 8, oldProt, &oldProt);
    FlushInstructionCache(m_proc, (LPVOID)m_vtableSlot, 8);

    m_hooked = false;
    m_enabled = false;
    DebugLog("Chams: hook removed");
}

void Chams::SetEnabled(bool on)
{
    if (!m_hooked) return;
    WriteR(m_hookDataRemote + offsetof(ChamsHookData, bChamsEnabled), &on, sizeof(on));
    m_enabled = on;
}

void Chams::SetColor(uint8_t r, uint8_t g, uint8_t b, uint8_t a)
{
    if (!m_hooked) return;
    WriteR(m_hookDataRemote + offsetof(ChamsHookData, r), &r, 1);
    WriteR(m_hookDataRemote + offsetof(ChamsHookData, g), &g, 1);
    WriteR(m_hookDataRemote + offsetof(ChamsHookData, b), &b, 1);
    WriteR(m_hookDataRemote + offsetof(ChamsHookData, a), &a, 1);
}