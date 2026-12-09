
#include "Memory.h"
#include <cstring>
#include <algorithm>

bool Memory::Attach(DWORD pid) {
    Detach();
    m_pid = pid;
    m_handle = OpenProcess(PROCESS_VM_READ | PROCESS_QUERY_INFORMATION, FALSE, pid);
    return m_handle != nullptr;
}

void Memory::Detach() {
    if (m_handle) { CloseHandle(m_handle); m_handle = nullptr; }
    m_pid = 0;
}

uint64_t Memory::ReadU64(uint64_t addr) {
    uint64_t val = 0;
    ReadProcessMemory(m_handle, reinterpret_cast<LPCVOID>(addr), &val, sizeof(val), nullptr);
    return val;
}

uint32_t Memory::ReadU32(uint64_t addr) {
    uint32_t val = 0;
    ReadProcessMemory(m_handle, reinterpret_cast<LPCVOID>(addr), &val, sizeof(val), nullptr);
    return val;
}

float Memory::ReadFloat(uint64_t addr) {
    float val = 0.f;
    ReadProcessMemory(m_handle, reinterpret_cast<LPCVOID>(addr), &val, sizeof(val), nullptr);
    return val;
}

int32_t Memory::ReadInt(uint64_t addr) {
    int32_t val = 0;
    ReadProcessMemory(m_handle, reinterpret_cast<LPCVOID>(addr), &val, sizeof(val), nullptr);
    return val;
}

std::vector<uint8_t> Memory::ReadBytes(uint64_t addr, size_t len) {
    std::vector<uint8_t> buf(len, 0);
    ReadProcessMemory(m_handle, reinterpret_cast<LPCVOID>(addr), buf.data(), len, nullptr);
    return buf;
}

uint64_t Memory::ResolveChain(uint64_t base, const std::vector<int32_t>& offsets) {
    uint64_t addr = base;
    for (int off : offsets) {
        if (!addr) return 0;
        addr = ReadU64(addr + off);   // each step reads a pointer-sized value
    }
    return addr;
}
