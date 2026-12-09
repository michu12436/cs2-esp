
#pragma once
#include <windows.h>
#include <vector>
#include <cstdint>
#include <string>

class Memory {
public:
    bool Attach(DWORD pid);
    void Detach();

    uint64_t ReadU64(uint64_t addr);
    uint32_t ReadU32(uint64_t addr);
    float    ReadFloat(uint64_t addr);
    int32_t  ReadInt(uint64_t addr);
    std::vector<uint8_t> ReadBytes(uint64_t addr, size_t len);

    // Pointer chain: offsets[0] is base, rest are added sequentially
    uint64_t ResolveChain(uint64_t base, const std::vector<int32_t>& offsets);

    bool IsAttached() const { return m_handle != nullptr; }
    DWORD GetPID()     const { return m_pid; }
    HANDLE GetHandle() const { return m_handle; }

private:
    HANDLE  m_handle = nullptr;
    DWORD   m_pid    = 0;
};
