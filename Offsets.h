
#pragma once
#include <cstdint>
#include <vector>
#include <cstring>
#include <cstdlib>

// ──────────────────────────────────────────────────────────────
// CS2 Offset Database  (update after every major game update!)
// Sources: https://www.cs2client.net, cheat engine tables, manual dump
// Last verified: patch ~June 2025 approximation
// ──────────────────────────────────────────────────────────────

namespace Offsets {

    // --- DLL module names ---
    constexpr const char* CLIENT_DLL_NAME = "client.dll";
    constexpr const char* ENGINE_DLL_NAME = "engine2.dll";   // CS2 renamed from engine.so

    // --- Player / Entity offsets (relative to entity base pointer) ---
    struct EntityOffsets {
        // Position — Source 2 uses Vector3D at this offset in CBaseEntity
        constexpr static int32_t X         = 0x6CA0;   // float  — world x
        constexpr static int32_t Y         = 0x6C9C;   // float  — world y  
        constexpr static int32_t Z         = 0x6CA4;   // float  — world z (up)

        // Health
        constexpr static int32_t HEALTH    = 0xFAC;     // float/int32

        // Entity type flags (for player vs prop detection)
        constexpr static int32_t TYPE_FLAGS = 0x1C;     // uint32 bitmask

        // Team number (relative to entity or networkability set)
        constexpr static int32_t TEAM       = 0xF44;    // uint8 (approximate — CS2 may differ)

        // Name index (for player names in the name reference table)
        constexpr static int32_t NAME_INDEX = 0x1D4C;   // int32 reference into CNameReferenceTable

        // Bone array position (Vector3D[71] — for head/bone ESP)
        constexpr static int32_t BONE_ARRAY = 0x286C;   // Vector3D* in world space (approximate)
    };

    // --- View / Camera offsets ---
    struct ViewOffsets {
        constexpr static int32_t VIEW_MATRIX = 0x4F8C;  // matrix from clientstate (approximate)
    };

    // --- Entity List pointer chain ---
    struct EntityListOffsets {
        constexpr static int32_t ENTITY_LIST_BASE = 0x5910;   // CEntityIdentity* array base
        constexpr static int32_t OWNER_ARRAY      = 0x58F8;   // CEntityHandle* owner array
    };

} // namespace Offsets

// ──────────────────────────────────────────────────────────────
// Bone count for CS2 (71 bones in the skeleton)
// ──────────────────────────────────────────────────────────────
constexpr int BONE_COUNT = 71;
constexpr int HEAD_BONE_INDEX = 0;   // index of head bone in the skeleton array

// ──────────────────────────────────────────────────────────────
// Signature-based offset finder (scan for patterns at runtime)
// More stable than hardcoded values across patches.
// ──────────────────────────────────────────────────────────────
namespace Signatures {
    // Pattern to find GetLocalPlayer() vfunc call in ClientState
    constexpr const char* LOCAL_PLAYER_SIG =
        "48 8B 01 48 8B 01 FF 90 ?? ?? ?? ?? 48 8B 03";

    // Pattern for view matrix setup (used to locate ViewSetup)
    constexpr const char* VIEW_MATRIX_SIG =
        "F3 0F 11 19 F3 0F 11 5E ?? F3 0F 10 ?? ?? ?? ?? ?? 4C 8D";

    // Pattern for entity list access in ClientState::GetEntityList() vfunc area
    constexpr const char* ENTITY_LIST_SIG =
        "48 8B 81 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B D8";

    // Helper: simple pattern match (mask '?' means wildcard byte)
    static bool PatternMatch(const uint8_t* data, const char* pattern, size_t dataLen) {
        size_t patLen = strlen(pattern);
        for (size_t i = 0; i + patLen <= dataLen; ++i) {
            bool found = true;
            for (size_t j = 0; j < patLen && found; ++j) {
                if (pattern[j] == '?' || pattern[j] == ' ') continue;   // wildcard
                uint8_t expected = static_cast<uint8_t>(strtol(pattern + j, nullptr, 16));
                if (data[i + j] != expected) found = false;
            }
            if (found) return true;
        }
        return false;
    }
}

// ──────────────────────────────────────────────────────────────
// Utility: read a C string from game memory (player names etc.)
// ──────────────────────────────────────────────────────────────
#include <string>
inline std::string ReadGameString(Memory& mem, uint64_t addr, int maxLen = 128) {
    auto bytes = mem.ReadBytes(addr, maxLen);
    return reinterpret_cast<const char*>(bytes.data());   // null-terminated C string
}
