# CS2 ESP — podsumowanie techniczne (handoff)

Zewnętrzny wallhack ESP w C++: `ReadProcessMemory` + overlay GDI. Build przez GitHub Actions.

## 1. Ścieżki i role plików

- Kopia robocza (tu edycja + push): `C:\Users\michal\Desktop\cs2-esp` (ma `.git`)
- Repo zdalne: `github.com/michu12436/cs2-esp`, branch `main`
- Build: GitHub Actions → artifact `cs2-esp-windows-x64` → `build/cs2_esp.exe`
- Log: `cs2_esp_debug.log` obok exe (`.gitignore`)
- git: `C:\Program Files\Git\cmd\git.exe` (świeży shell nie ma go w PATH — dodawać ręcznie)

| Plik | Rola |
|------|------|
| `main.cpp` | WinMain, okno overlay (layered+colorkey+topmost), WM_HOTKEY INSERT, ESPThread, timeBeginPeriod(1) |
| `PlayerManager.h/.cpp` | Attach, skan encji, ReadPlayerData, UpdateESP (projekcja + visibility), ViewMatrix::WorldToScreen |
| `ESPRenderer.h/.cpp` | PlayerESP/BoneScreen, Render, DrawChams (grube rurki), DrawSkeleton (cienkie, martwy), DrawHealthBar, DrawBox (fallback) |
| `Offsets.h` | wszystkie offsety |
| `Memory.h/.cpp` | OpenProcess(VM_READ\|QUERY_INFORMATION) + Read* |
| `DebugLog.h` | DebugLog() → log |
| `CMakeLists.txt` | C++20, WIN32 exe, user32/gdi32/psapi (+winmm przez pragma) |
| `.github/workflows/build.yml` | główny: windows-latest + ilammy/msvc-dev-cmd@v1 + Ninja |

(build_simple.yml — redundantny duplikat — usunięty 2026-12-09)

## 2. Stan kodu (co działa)

- Attach do `cs2.exe`, pointer chain z `client.dll`
- Skan: lista trzyma CONTROLLERY, pawn z `m_hPawn` (handle & 0x7FFF), klasa po nazwie
- Cache skanu: pełny co 300 ms, w środku tylko odświeżka zapamiętanych pawnów → cykl ~2,5 ms
- Skeleton/chams: 30 kości, projekcja world→screen
- Visibility: bit naszego controllera w `m_bSpottedByMask`, bit = `localCtrlIdx - 1`
- Render: DrawChams (3 pass: halo → tors+głowa → core; polygon ramiona→biodra), DrawHealthBar, fallback DrawBox; backbuffer + font HP cache'owane (nie per frame)
- Overlay: colorkey czarni, INSERT toggle, swap pod CRITICAL_SECTION
- Paint prosto z ESPThread (GetDC/BitBlt pod lockiem) — bez skoku `InvalidateRect`→`WM_PAINT`; WM_PAINT został tylko na repaint po toggle
- Perf: Sleep(1) + timeBeginPeriod(1), view matrix 2× (przed/po kościach) + lerp per gracz, batchowane odczyty: health+team jednym `ReadBytes(0xA0)`, origin+boneArray ptr jednym `ReadBytes(0x110)` → ~6 RPM/pion/cykl

## 3. Do rozwiązania

1. Zweryfikować build z commita `chams+perf` (nowy tors/głowa chamsów, render z wątku ESP, batchowane reads) — w grze
2. Lekki delay kamery — częściowo fizyczny (~1 klatka kompozytora DWM, każdy GDI overlay); lerp usuwa "rozmykanie", reszty bez DX overlay nie wyciśniesz (opcjonalnie: extrapolacja yaw/pitch o ~1 klatkę)
3. Chamsy do oceny — grubość w = `boxH*0.16` (clamp 2..90); tors ×1.15, kończyny ×0.55, głowa r = w×0.8; kolory kVis/kHid/kAlly do strojenia
4. VAC — read-only + GDI = bardzo bezpieczny na VAC-secure; realne ryzyko tylko Faceit AC
5. ~~build_simple.yml~~ usunięty · DrawSkeleton zostaje (martwy, ale przydatny jako styl "cienkie kości" do ewentualnego przełączenia)

## 4. Kluczowe ustalenia (NIE pomijać)

### Offsety (build 14197, dump 2026-12-08 — zmieniają się przy każdym patchu!)

```
DW_ENTITY_LIST        0x27145B0
DW_LOCAL_PLAYER_PAWN  0x255EAB8
DW_VIEW_MATRIX        0x25643D0
DW_VIEW_ANGLES        0x2574BE8
ENT_SCENENODE         0x330
SCN_ABS_ORIGIN        0xC8
ENT_HEALTH            0x34C
ENT_TEAMNUM           0x3E7
CTRLR_HPAWN           0x6BC
PAWN_SPOTTED_STATE    0x1EB8
SPOTTED_BY_MASK       0x0C
```

### Lista encji

```
chunk   = *(entitySys + 0x10 + 8*(i>>9))
identity = chunk + 0x70*(i & 0x1FF)
entity  = *(identity+0)
```

### NAJWAŻNIEJSZE — ścieżka do boneArray

```
boneArray = *(sceneNode + 0x140 + 0x80)   // JEDEN odczyt!
```

`CModelState` jest osadzony inline w scene node (dump: `m_modelState = 0x140 // CModelState` bez gwiazdki). Dwa odczyty dają śmieci (wszystkie kości w jeden punkt) — bug z logów 2026-12-09.

### Skeleton

- Stride `0x20`, pozycja = pierwsze 3 floaty (world space), interpolowane per render frame
- Topologia: 0 miednica · 2/4 kręgosłup · 5 kark · 6 głowa · 8-10 ramię L · 13-15 R · 22-24 noga L · 25-27 R
- Filtr śmieciowych kości (inaczej linia na całą mapę + skaczący HP): odrzuć kość dalej niż 120u od stóp + ochrona blowup projekcji (sx/sy poza `[-2W,3W]×[-2H,3H]`)

### Visibility

- Maska = 0-based sloty, index controllera od 1 → bit = `localCtrlIdx - 1`
- `m_bSpotted` = "widziany przez KAŻDEGO" (log only)

### Log

- `doLog` (3 s) = skan + per-player (bones=, scr=, mask0=, ctrl=, vis=)
- `doLogFast` (500 ms) = matrix + kąty
- `scr=` identyczne u wszystkich = śmieciowe kości

### Commity (najnowsze)

| Hash | Opis |
|------|------|
| `9bda218` | Chams: tors/kończyny/głowa + polygon; perf: render z ESPThread, batchowane RPM; fix: fallback box (niezainicjalizowane fx); cleanup: build_simple.yml |
| `2cd7273` | Chams: filled body + view matrix double-read + per-player lerp |
| `f14488d` | Perf: cache scan 300ms + Sleep(1) + timeBeginPeriod (15ms→2.5ms) |
| `fdcf0ec` | Bones: reject garbage (distance + projection blowup guard) |
| `702de24` | Bones: single deref boneArray (CModelState inline) |
| `b8d93cf` | Chams: skeleton ESP + visibility mask fix |

---

**Uwaga:** kod jest na `C:\Users\michal\Desktop\cs2-esp`.