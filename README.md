# CS2 Wallhack ESP (External, C++)

Wallhack / ESP dla Counter-Strike 2 — odczyt pamięci procesu + nakładka GDI.

## Struktura projektu

```
cs2_esp/
├── main.cpp              # WinMain, overlay window, message loop
├── Memory.h/.cpp         # ReadProcessMemory wrapper (external reader)
├── PlayerManager.h/.cpp  # Process finding, entity list walking, ESP projection  
├── ESPRenderer.h/.cpp    # GDI rendering (boxes, health bars)
├── Offsets.h             # CS2 offset database + signature finder
├── resource.h            # Resource IDs
└── CMakeLists.txt        # Build system
```

## Kompilacja

### Opcja A: GitHub Actions (automatycznie)
Workflow `.github/workflows/build.yml` kompiluje przy każdym pushu.
Pobierasz .exe z **Actions → Artifacts**.

### Opcja B: Lokalnie (CMake + Visual Studio Build Tools)
```bash
cd cs2_esp
mkdir build && cd build
cmake .. -G "Visual Studio 17 2022" -A x64
cmake --build . --config Release
# Wynik: build/Release/cs2_esp.exe
```

### Opcja C: Lokalnie (MinGW / g++)
```bash
g++ -o esp.exe main.cpp Memory.cpp PlayerManager.cpp ESPRenderer.cpp ^
    -luser32 -lgdi32 -lpsapi -std=c++17 -mwindows -static
```

## Jak używać

1. Odpal CS2 (tryb windowed/borderless)
2. Uruchom `cs2_esp.exe` **jako administrator**
3. Boxy z health barami pojawią się nad graczami
4. Klawisz **INSERT** = toggle ESP on/off

## Offsety

Aktualne offsety w `Offsets.h`. Po każdym patchu CS2 trzeba je zaktualizować:
- Entity list base: `0x5910`
- Position X/Y/Z: `0x6CA0 / 0x6C9C / 0x6CA4`
- Health: `0xFAC`

## TODO / Ulepszenia
- [ ] Prawdziwa projekcja (view matrix z ClientState)
- [ ] Team detection (ally vs enemy kolory)
- [ ] Bone ESP (głów zamiast boxa)
- [ ] Per-pixel alpha overlay (UpdateLayeredWindow)
- [ ] Signature scanning (dynamiczne znajdowanie offsetów)

## Build na GitHub Actions
Workflow `.github/workflows/build.yml` — MSVC x64, artifact `cs2_esp.exe`.
