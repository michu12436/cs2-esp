
#pragma once
#include <cstdint>
#include <vector>

// ──────────────────────────────────────────────────────────────
// CS2 Offset Database  (update after every major game update!)
// ──────────────────────────────────────────────────────────────

namespace Offsets {

    // --- DLL module names ---
    constexpr const char* CLIENT_DLL_NAME = "client.dll";
    constexpr const char* ENGINE_DLL_NAME = "engine2.dll";

    // --- Entity offsets (relative to entity base pointer) ---
    struct EntityOffsets {
        inline static constexpr int32_t X            = 0x6CA0;   // float — world x
        inline static constexpr int32_t Y            = 0x6C9C;   // float — world y  
        inline static constexpr int32_t Z            = 0x6CA4;   // float — world z (up)
        inline static constexpr int32_t HEALTH       = 0xFAC;     // float/int32
        inline static constexpr int32_t TYPE_FLAGS   = 0x1C;      // uint32 bitmask
        inline static constexpr int32_t TEAM         = 0xF44;     // uint8 (approximate)
        inline static constexpr int32_t NAME_INDEX   = 0x1D4C;    // int32 reference into CNameReferenceTable
        inline static constexpr int32_t BONE_ARRAY   = 0x286C;    // Vector3D* in world space (approximate)
    };

    // --- View / Camera offsets ---
    struct ViewOffsets {
        inline static constexpr int32_t VIEW_MATRIX = 0x4F8C;
    };

    // --- Entity List pointer chain ---
    struct EntityListOffsets {
        inline static constexpr int32_t ENTITY_LIST_BASE = 0x5910;   // CEntityIdentity* array base
        inline static constexpr int32_t OWNER_ARRAY      = 0x58F8;   // CEntityHandle* owner array
    };

} // namespace Offsets

// ──────────────────────────────────────────────────────────────
// Bone count for CS2 (71 bones in the skeleton)
// ──────────────────────────────────────────────────────────────
inline constexpr int BONE_COUNT = 71;
inline constexpr int HEAD_BONE_INDEX = 0;

// ──────────────────────────────────────────────────────────────
// Signature-based offset finder
// ──────────────────────────────────────────────────────────────
namespace Signatures {
    inline constexpr const char* LOCAL_PLAYER_SIG =
        "48 8B 01 48 8B 01 FF 90 ?? ?? ?? ?? 48 8B 03";

    inline constexpr const char* VIEW_MATRIX_SIG =
        "F3 0F 11 19 F3 0F 11 5E ?? F3 0F 10 ?? ?? ?? ?? ?? 4C 8D";

    inline constexpr const char* ENTITY_LIST_SIG =
        "48 8B 81 ?? ?? ?? ?? 48 85 C0 74 ?? 48 8B D8";

    // Helper: simple pattern match (mask '?' means wildcard byte)
    static bool PatternMatch(const uint8_t* data, const char* pattern, size_t dataLen) {
        size_t patLen = strlen(pattern);
        for (size_t i = 0; i + patLen <= dataLen; ++i) {
            bool found = true;
            for (size_t j = 0; j < patLen && found; ++j) {
                if (pattern[j] == '?' || pattern[j] == ' ') continue;
                uint8_t expected = static_cast<uint8_t>(strtol(pattern + j, nullptr, 16));
                if (data[i + j] != expected) found = false;
            }
            if (found) return true;
        }
        return false;
    }
}

// ──────────────────────────────────────────────────────────────
// Utility: read a C string from game memory
// ──────────────────────────────────────────────────────────────
#include <string>
inline std::string ReadGameString(Memory& mem, uint64_t addr, int maxLen = 128) {
    auto bytes = mem.ReadBytes(addr, maxLen);
    return reinterpret_cast<const char*>(bytes.data());
}
