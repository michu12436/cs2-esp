
cmake_minimum_required(VERSION 3.20)
project(cs2_esp LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Source files
set(SOURCES
    main.cpp
    Memory.cpp
    PlayerManager.cpp
    ESPRenderer.cpp
)

set(HEADERS
    resource.h
    Offsets.h
    Memory.h
    PlayerManager.h
    ESPRenderer.h
)

# Win32 executable (no console — use subsystem WINDOWS)
add_executable(cs2_esp WIN32 ${SOURCES} ${HEADERS})

target_link_libraries(cs2_esp PRIVATE
    user32      # window creation, messages
    gdi32       # GDI drawing (FillRect, CreatePen, etc.)
    psapi       # EnumProcessModules
)

# Compile definitions for release builds
target_compile_definitions(cs2_esp PRIVATE
    $<$<CONFIG:RELEASE>:NDEBUG>
    UNICODE
    _UNICODE
)

# Multi-processor compilation boost (optional but nice)
if(MSVC)
    target_compile_options(cs2_esp PRIVATE /EHsc /O2 /W3)
endif()
