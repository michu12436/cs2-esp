#pragma once
#include <cstdint>

// ──────────────────────────────────────────────────────────────────────
// CS2 Offset Database
//
// Module offsets : a2x/cs2-dumper (main branch, dumped 2026-12-08)
// Entity list    : cesiumoq/cs2-dumper chains.json — VERIFIED against
//                  build 14197 via GetEntityByIndex signature
// Schema fields  : a2x/cs2-dumper client_dll.cs (dumped 2026-12-08)
//
// ⚠ Module offsets change with EVERY CS2 patch.
//   Schema fields change only on major updates.
//   Re-dump both after a patch!
// ──────────────────────────────────────────────────────────────────────

namespace Offsets {

    // ── client.dll globals (pointer slots — read pointer at clientBase + rva) ──
    constexpr uint64_t DW_ENTITY_LIST         = 0x27145B0;  // → CGameEntitySystem*
    constexpr uint64_t DW_LOCAL_PLAYER_PAWN   = 0x255EAB8;  // → C_CSPlayerPawn*
    constexpr uint64_t DW_LOCAL_PLAYER_CTRLR  = 0x2536300;  // → CBasePlayerController*
    constexpr uint64_t DW_VIEW_MATRIX         = 0x25643D0;  // 4x4 float matrix (64 bytes)
    constexpr uint64_t DW_VIEW_ANGLES         = 0x2574BE8;  // Vector3 (pitch, yaw, roll)

    // ── CGameEntitySystem layout (verified, build 14197) ──
    constexpr uint64_t ENT_CHUNK_TABLE        = 0x10;       // → chunk table (8-byte ptrs)
    constexpr int      ENT_CHUNK_SHIFT        = 9;          // chunk = index >> 9  (512/chunk)
    constexpr uint64_t ENT_CHUNK_STRIDE       = 8;          // sizeof(chunk ptr)
    constexpr uint64_t ENT_ENTRY_STRIDE       = 0x70;       // sizeof(CEntityIdentity)
    constexpr uint64_t ENT_INDEX_MASK         = 0x1FF;      // index & 0x1FF within chunk

    // ── CEntityIdentity ──
    constexpr uint64_t IDT_ENTITY             = 0x00;       // CEntityInstance* (entity base)
    constexpr uint64_t IDT_CLASS              = 0x08;       // CEntityClass*
    constexpr uint64_t IDT_DESIGNER_NAME      = 0x20;       // char* designer name

    // ── CEntityClass → schema class name ──
    constexpr uint64_t CLASS_SCHEMA_INFO      = 0x58;       // CSchemaClassInfo*
    constexpr uint64_t SCHEMA_INFO_NAME       = 0x08;       // const char*

    // ── C_BaseEntity ──
    constexpr uint64_t ENT_SCENENODE          = 0x330;      // CGameSceneNode*
    constexpr uint64_t ENT_HEALTH             = 0x34C;      // int32
    constexpr uint64_t ENT_LIFESTATE          = 0x354;      // uint8 (0 = alive)
    constexpr uint64_t ENT_TEAMNUM            = 0x3E7;      // uint8 (2 = T, 3 = CT)

    // ── CGameSceneNode ──
    constexpr uint64_t SCN_ABS_ORIGIN         = 0xC8;       // VectorWS — feet position

    // ── C_BasePlayerPawn ──
    constexpr uint64_t PAWN_OLD_ORIGIN        = 0x14A4;     // Vector — fallback origin
    constexpr uint64_t PAWN_SPOTTED_STATE     = 0x1EB8;     // EntitySpottedState_t

    // ── EntitySpottedState_t ──
    constexpr uint64_t SPOTTED_FLAGS          = 0x08;       // m_bSpotted (bool)
    constexpr uint64_t SPOTTED_BY_MASK        = 0x0C;       // m_bSpottedByMask (uint32[2])

    // ── CBasePlayerController ──
    constexpr uint64_t CTRLR_HPAWN            = 0x6BC;      // CHandle<C_BasePlayerPawn> (u32)
    constexpr uint64_t CTRLR_IS_LOCAL         = 0x790;      // bool

} // namespace Offsets