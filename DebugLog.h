#pragma once
// ──────────────────────────────────────────────────────
// Minimal file logger — writes cs2_esp_debug.log next to the exe.
// Used to verify: attach, module bases, entity scan results.
// ──────────────────────────────────────────────────────
#include <windows.h>
#include <cstdio>
#include <cstdarg>
#include <cstring>

inline void DebugLog(const char* fmt, ...) {
    char path[MAX_PATH];
    DWORD n = GetModuleFileNameA(nullptr, path, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return;

    char* slash = strrchr(path, '\\');
    if (slash) *slash = '\0';
    strncat_s(path, MAX_PATH, "\\cs2_esp_debug.log");

    FILE* f = fopen(path, "a");
    if (!f) return;

    SYSTEMTIME st;
    GetLocalTime(&st);
    fprintf(f, "[%02d:%02d:%02d.%03d] ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);

    va_list args;
    va_start(args, fmt);
    vfprintf(f, fmt, args);
    va_end(args);

    fputc('\n', f);
    fclose(f);
}