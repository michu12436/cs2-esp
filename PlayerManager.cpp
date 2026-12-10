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

    // Health (0x34C) + team (0x3E7) fit in ONE 0xA0-byte read (saves an RPM)
    auto ht = m_mem.ReadBytes(entity + Offsets::ENT_HEALTH, 0xA0);
    if (ht.size() >= 0xA0) {
        info.health = *reinterpret_cast<const int32_t*>(ht.data());
        info.team   = ht[Offsets::ENT_TEAMNUM - Offsets::ENT_HEALTH];
    }

    // Origin: scene node absolute origin (feet), fallback to m_vOldOrigin
    uint64_t sceneNode = m_mem.ReadU64(entity + Offsets::ENT_SCENENODE);
    if (sceneNode) {
        // ABS_ORIGIN (0xC8) and the bone-array pointer (0x140 + 0x80) fit in
        // ONE 0x110-byte read (saves an RPM).
        // CModelState jest OSADZONY inline w scene node (dump: "m_modelState = 0x140 // CModelState"
        // bez gwiazdki) — wiec pointer do boneArray leci wprost pod sceneNode + 0x1C0.
        // (Dwa odczyty daja smieci — potwierdzone logiem 2026-12-09: wszystkie kości
        // projection-owaly sie w jeden punkt u kazdego gracza.)
        // Bone positions are interpolated by the game every render frame,
        // so chams drawn from them are perfectly smooth (no tick snapping).
        auto sn = m_mem.ReadBytes(sceneNode + Offsets::SCN_ABS_ORIGIN, 0x110);
        if (sn.size() >= 0x110) {
            const float* f = reinterpret_cast<const float*>(sn.data());
            info.position.x = f[0];
            info.position.y = f[1];
            info.position.z = f[2];

            const uint64_t kBoneArrayOff =
                Offsets::SCN_MODEL_STATE + Offsets::MODEL_BONE_ARRAY - Offsets::SCN_ABS_ORIGIN;
            memcpy(&info.boneArray, sn.data() + kBoneArrayOff, sizeof(info.boneArray));
        }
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
    // Full walk (class-name resolution for all 64 slots) costs ~450 RPM calls.
    // Run it every 300 ms; in between, refresh only the cached pawns.
    const ULONGLONG nowMs = GetTickCount64();
    const bool fullScan = (nowMs - m_lastFullScan) >= 300;
    int localCtrlIdx = m_cachedLocalCtrlIdx;

    if (fullScan) {
        m_lastFullScan = nowMs;
        m_entities.clear();
        m_cachedPawns.clear();
        localCtrlIdx = -1;

        const int MAX_INDEX = 64;   // CS2 max entities ~64 (players + props)
        int found = 0, players = 0;

        uint64_t entitySys = m_mem.ReadU64(m_clientBase + Offsets::DW_ENTITY_LIST);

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
            m_cachedPawns.push_back(pawn);

            if (doLog) {
                DebugLog("  idx %d: ctrl=0x%llX handle=0x%X pawn=0x%llX team=%d hp=%d",
                         i, entity, pawnHandle, pawn, info.team, info.health);
            }
        }

        m_cachedLocalCtrlIdx = localCtrlIdx;

        if (doLog) {
            DebugLog("Scan: client=0x%llX localPawn=0x%llX localTeam=%d found=%d pawns=%d",
                     m_clientBase, localPawn, localTeam, found, players);
        }
    } else {
        // Fast refresh — cached pawns only (~11 reads each, no class names)
        m_entities.clear();
        for (uint64_t pawn : m_cachedPawns) {
            EntityInfo info;
            if (!ReadPlayerData(pawn, info)) continue;
            info.isPlayer = true;
            info.isLocal  = (pawn == localPawn);
            m_entities.push_back(info);
        }
    }

    // ── View matrix read helper ──
    auto readVM = [this]() {
        ViewMatrix v = {};
        auto bytes = m_mem.ReadBytes(m_clientBase + Offsets::DW_VIEW_MATRIX, 64);
        if (bytes.size() >= 64) memcpy(v.m, bytes.data(), 64);
        return v;
    };

    // ── 1. Collect targets + read skeletons (one batched read per player) ──
    struct ProjPlayer {
        EntityInfo info;
        Vector3D   wb[Offsets::BONE_READ_COUNT];   // world-space bone positions
        bool       bok[Offsets::BONE_READ_COUNT] = {};
    };
    std::vector<ProjPlayer> proj;

    const ViewMatrix vmA = readVM();   // matrix BEFORE the bone reads

    for (const auto& ent : m_entities) {
        if (!ent.isPlayer) continue;
        if (ent.isLocal) continue;                            // skip own pawn
        if (ent.health <= 0 || ent.health > 100) continue;    // dead / invalid

        ProjPlayer pp;
        pp.info = ent;

        if (ent.boneArray) {
            auto raw = m_mem.ReadBytes(ent.boneArray,
                        (size_t)Offsets::BONE_READ_COUNT * Offsets::BONE_STRIDE);
            if (raw.size() >= (size_t)Offsets::BONE_READ_COUNT * Offsets::BONE_STRIDE) {
                for (int b = 0; b < Offsets::BONE_READ_COUNT; ++b) {
                    const float* f = reinterpret_cast<const float*>(
                                         raw.data() + b * Offsets::BONE_STRIDE);
                    pp.wb[b]  = { f[0], f[1], f[2] };
                    pp.bok[b] = std::isfinite(f[0]) && std::isfinite(f[1]) && std::isfinite(f[2])
                             && std::fabs(f[0]) < 100000.f && std::fabs(f[1]) < 100000.f
                             && std::fabs(f[2]) < 100000.f;
                }
            }
        }
        proj.push_back(std::move(pp));
    }

    // ── 2. View matrix — second read AFTER the bone reads. Per player we lerp
    //    vmA→vmB so each skeleton is projected with a matrix from the same
    //    moment its bones were read → rigid skeleton, no tearing / camera lag. ──
    const ViewMatrix vmB = readVM();
    m_lastVM = vmB;   // freshest matrix for screen-locked chams

    if (doLogFast) {
        auto va = m_mem.ReadBytes(m_clientBase + Offsets::DW_VIEW_ANGLES, 12);
        float pitch = 0, yaw = 0, roll = 0;
        if (va.size() >= 12) {
            memcpy(&pitch, va.data(), 4);
            memcpy(&yaw, va.data() + 4, 4);
            memcpy(&roll, va.data() + 8, 4);
        }
        DebugLog("View p=%.1f y=%.1f r=%.1f | VM[0][0]=%.3f VM[3][3]=%.3f",
                 pitch, yaw, roll, vmB.m[0][0], vmB.m[3][3]);
    }

    // ── 3. Project bones → screen ──
    static const float SCREEN_W = (float)GetSystemMetrics(SM_CXSCREEN);
    static const float SCREEN_H = (float)GetSystemMetrics(SM_CYSCREEN);

    for (size_t pi = 0; pi < proj.size(); ++pi) {
        auto& pp = proj[pi];
        const auto& ent = pp.info;

        // Lerp matrix vmA→vmB by read order → bones + matrix from the same moment
        ViewMatrix vm = {};
        {
            float f = proj.size() > 1 ? (float)pi / (float)(proj.size() - 1) : 0.f;
            for (int r = 0; r < 4; ++r)
                for (int c = 0; c < 4; ++c)
                    vm.m[r][c] = vmA.m[r][c] + (vmB.m[r][c] - vmA.m[r][c]) * f;
        }

        PlayerESP esp = {};
        esp.id     = ent.base;
        esp.health = ent.health;
        esp.team   = (ent.team == localTeam) ? 1 : 0;   // 1 = ally, 0 = enemy

        // Visibility — OUR controller's bit in m_bSpottedByMask.
        // The mask is 0-based per player slot while controller entity indices
        // start at 1 → bit = localCtrlIdx - 1.  (m_bSpotted alone means
        // "spotted by ANYONE" — a bot seeing him across the map turned every
        // enemy green, so it is log-only now.)
        int bitM1 = localCtrlIdx - 1;
        int bitC  = localCtrlIdx;
        bool visM1 = (bitM1 >= 0) && (bitM1 < 32 ? ((ent.spotMask0 >> bitM1) & 1) != 0
                                                  : ((ent.spotMask1 >> (bitM1 - 32)) & 1) != 0);
        bool visC  = (bitC >= 0) && (bitC < 32 ? ((ent.spotMask0 >> bitC) & 1) != 0
                                                : ((ent.spotMask1 >> (bitC - 32)) & 1) != 0);
        // The two conventions (mask 0-based per player slot → bit = ctrl-1,
        // vs. plain controller entity index → bit = ctrl) disagree; OR them so
        // at least one is right.  The fast log prints both bits — if detection
        // still looks wrong, the log tells us which one to keep.
        esp.visible = visM1 || visC;

        // Project every bone; bbox = min/max of projected bones
        float minX = 1e9f, minY = 1e9f, maxX = -1e9f, maxY = -1e9f;
        int onScreen = 0;
        for (int b = 0; b < Offsets::BONE_READ_COUNT; ++b) {
            // Sanity 1 — world distance: real bones sit within ~75u of the feet.
            // Garbage entries (world origin, stale matrices) would otherwise
            // draw a line across the whole map AND inflate the bbox (wobbly
            // health bar) — both fixed by rejecting them here.
            if (pp.bok[b]) {
                float dx = pp.wb[b].x - ent.position.x;
                float dy = pp.wb[b].y - ent.position.y;
                float dz = pp.wb[b].z - ent.position.z;
                if (dx * dx + dy * dy + dz * dz > 120.f * 120.f)
                    pp.bok[b] = false;
            }
            float sx, sy;
            bool ok = pp.bok[b] &&
                vm.WorldToScreen(pp.wb[b], SCREEN_W, SCREEN_H, sx, sy, false);
            // Sanity 2 — projection blowup for bones near the camera plane
            // (view barely > 0.01 → coordinates fly to infinity).
            if (ok && (sx < -2.f * SCREEN_W || sx > 3.f * SCREEN_W ||
                       sy < -2.f * SCREEN_H || sy > 3.f * SCREEN_H))
                ok = false;
            esp.bones[b].ok = ok;
            if (ok) {
                esp.bones[b].x = sx;
                esp.bones[b].y = sy;
                if (sx < minX) minX = sx;
                if (sy < minY) minY = sy;
                if (sx > maxX) maxX = sx;
                if (sy > maxY) maxY = sy;
                onScreen++;
            }
        }

        // World bones for the screen-locked chams (copy AFTER the distance
        // filter so junk-flagged bones stay flagged).
        for (int b = 0; b < Offsets::BONE_READ_COUNT; ++b) {
            esp.wb[b]   = pp.wb[b];
            esp.wbok[b] = pp.bok[b];
        }

        if (onScreen >= 2) {
            esp.hasBones = true;
            esp.boxX = minX;  esp.boxY = minY;
            esp.boxW = maxX - minX;  esp.boxH = maxY - minY;
        } else {
            // Fallback: feet + head box (bones unreadable / off-screen)
            esp.hasBones = false;
            Vector3D feet = ent.position;
            Vector3D head = { feet.x, feet.y, feet.z + 72.f };
            float fx = 0.f, fy = 0.f, hx = 0.f, hy = 0.f;   // init: WorldToScreen
            bool okFeet = vm.WorldToScreen(feet, SCREEN_W, SCREEN_H, fx, fy, false);  // leaves outX/outY untouched on failure
            bool okHead = vm.WorldToScreen(head, SCREEN_W, SCREEN_H, hx, hy, false);
            if (!okFeet && !okHead) continue;

            float boxTop    = okHead ? hy : fy - 200.f;
            float boxBottom = okFeet ? fy : boxTop + 200.f;
            float boxH      = boxBottom - boxTop;
            if (boxH < 10.f) continue;
            float boxW = boxH / 2.4f;
            // Center x from whichever point is on screen (feet may be off-screen
            // while the head is visible — fx would be garbage then)
            float cx = okHead ? hx : fx;

            esp.boxX = cx - boxW / 2.f;
            esp.boxY = boxTop;
            esp.boxW = boxW;
            esp.boxH = boxH;
        }

        if (doLogFast) {
            DebugLog("  plr id=0x%llX bones=%d scr=(%.0f,%.0f) hp=%d mask0=0x%X ctrl=%d "
                     "bit[ctrl-1]=%d bit[ctrl]=%d vis=%d",
                     ent.base, esp.hasBones ? 1 : 0, esp.boxX, esp.boxY, ent.health,
                     ent.spotMask0, localCtrlIdx,
                     visM1 ? 1 : 0, visC ? 1 : 0, esp.visible ? 1 : 0);
        }

        out.push_back(esp);
    }

    if (doLog) {
        DebugLog("Projection: out=%zu", out.size());
    }
}