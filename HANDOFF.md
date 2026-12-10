# CS2 ESP — handoff (stan 2026-12-10)

Zewnętrzny CS2 wallhack ESP w C++: `ReadProcessMemory` + overlay GDI + **material chams przez hook VTable**. Build wyłącznie przez GitHub Actions (brak lokalnego kompilatora).

---

## 0. TL;DR — stan na teraz

- **CI: GREEN.** Najnowszy run `48552228865` (commit `14a3e18`), artefakt `cs2-esp-windows-x64` (27934 B) + `build-log` (285 B, czysto).
- **DWA osobne systemy "chams":**
  1. **GDI polygon chams** (`ESPRenderer`) — 2D wielokąty rysowane na overlayu, **zawsze** włączone z ESP (INSERT). Starszy system.
  2. **Material chams** (`Chams.cpp`/`Chams.h`, port `xsip/CS2-External-Chams` + wzorce z `PureLiquid`) — hook VTable + shellcode; **sama gra** renderuje płaskie sylwetki przez ściany. Toggle = **DELETE**.
- **Port zweryfikowany linia po linii** vs xsip + PureLiquid: wzorce, struktury, shellcode, RIP patching, `CreateMaterial` — **wszystko identyczne**. Jedna różnica: default kolor (mój `255/50/50/255` czerwon vs xsip `255/255/255/25` biały) — celowa.
- **OTWARTY PROBLEM:** user raportuje (a) GDI chamsy wyglądają źle, (b) **DELETE nic nie robi**. Rozstrzyga **`cs2_esp_debug.log`** obok exe → patrz sekcja 6 (plan diagnostyczny).
- **Pobranie exe:** Actions → run → Artifacts → `cs2-esp-windows-x64` (zip **wymaga logowania** na GitHub — patrz sekcja 8).

---

## 1. Ścieżki i role plików

- Kopia robocza (edycja + push): `C:\Users\michal\Desktop\cs2-esp` (ma `.git`)
- Repo zdalne: `github.com/michu12436/cs2-esp`, branch `main` (**publiczne**)
- Build: GitHub Actions → artefakt `cs2-esp-windows-x64` → `build/cs2_esp.exe`
- Log: `cs2_esp_debug.log` obok exe (`.gitignore`)
- git: `C:\Program Files\Git\cmd\git.exe` (świeży shell nie ma go w PATH)
- Referencje (podgląd portu): `C:/Users/michal/AppData/Local/Temp/xsip/` (xsip) + `.../xsip/pl/` (PureLiquid)

| Plik | Rola |
|------|------|
| `main.cpp` | WinMain, okno overlay (layered+colorkey+topmost), WM_HOTKEY INSERT=ESP / DELETE=chams, ESPThread, `ChamsInitThread`, `g_chams` |
| `PlayerManager.h/.cpp` | Attach, skan encji, ReadPlayerData, UpdateESP (projekcja + visibility), ViewMatrix::WorldToScreen |
| `ESPRenderer.h/.cpp` | PlayerESP/BoneScreen, Render, **DrawChams (GDI polygon)**, DrawSkeleton (martwy), DrawHealthBar, DrawBox, ProjectScreen/ProjectChams; `Vector3D`/`ViewMatrix` TU |
| `Chams.h` | **Material chams:** `KV3ID_t`, `CBaseSceneData`, `ChamsHookData`, klasa `Chams` (Init/Install/Uninstall/SetEnabled/SetColor) |
| `Chams.cpp` | **Material chams:** wzorce, shellcode (render hook + create material), KV3, remote RW/alloc/scan, mirror modułów, FindVTable, PatchRipLoads, CreateChamsMaterial |
| `Offsets.h` | wszystkie offsety |
| `Memory.h/.cpp` | OpenProcess(VM_READ\|QUERY) + Read* (read-only) |
| `DebugLog.h` | `inline void DebugLog(const char*, ...)` → log |
| `CMakeLists.txt` | C++20, WIN32 exe, user32/gdi32/psapi, UNICODE, `_CRT_SECURE_NO_WARNINGS` |
| `.github/workflows/build.yml` | windows-latest + ilammy/msvc-dev-cmd@v1 + Ninja |

---

## 2. DWA systemy chams (kluczowe rozróżnienie)

| | GDI polygon chams | Material chams |
|---|---|---|
| Gdzie | `ESPRenderer::DrawChams` | `Chams.cpp` (hook w silniku gry) |
| Jak działa | 2D wielokąty (brush `Polygon()`) na overlayu GDI | gra renderuje płaski kolor przez ściany (shader `csgo_character.vfx`, Z-buf off) |
| Toggle | **INSERT** (razem z ESP) | **DELETE** |
| Źródło | własny (psuedo-capsule z kości) | port `xsip/CS2-External-Chams` |
| Widoczne | "zjebane chamsy" usera = TO | docelowe flat sylwetki = TO |

User widzi GDI polygon chamsy i naciśnięcie DELETE (material chams) nic nie daje → need log.

---

## 3. Podsystem material chams (Chams.cpp/Chams.h)

### Przepływ Init → Install
```
ChamsInitThread (background)
  → Init():  find cs2.exe (Process32, _wcsicmp) → OpenProcess(ALL)
             MapModule: tier0.dll, materialsystem2.dll, scenesystem.dll (mirror @ same base)
  → Install():
      1. ScanModule(RENDER_FN_PATTERN)      → RenderObjects fn (scenesystem)
      2. FindVTable(fn)                     → slot w .rdata (back-scan)
      3. CreateChamsMaterial()              → hMaterialToUse (NON-FATAL jeśli padnie)
      4. AllocAndWriteShellcode(renderHook) → m_shellcodeRemote
      5. AllocR m_dataPtrStorage + m_origPtrStorage, write &hookData / &origFunc
      6. PatchRipLoads(shellcode)           → disp32 → storage slots
      7. write shellcode addr do vtable slot → m_hooked = true
DELETE → SetEnabled(bool) → WriteR(bChamsEnabled)
```

### Wzorce (ZWERYFIKOWANE identyczne z oryginałami)
- `RENDER_FN_PATTERN` = `48 8B C4 53 57 41 54 48 81 EC ?? ?? ?? ?? 49 63 F9 49` → scenesystem.dll, `CAnimatableSceneObjectDesc::RenderObjects`
- `CREATE_MAT_PATTERN` = `48 89 5C 24 08 48 89 6C 24 10 48 89 74 24 18 48 89 7C 24 20 41 56 48 81 EC 10 01 00 00 48 8B 05 ?? ?? ?? ?? 48` → materialsystem2.dll, `CreateMaterial`
- `LOAD_KV3_EXPORT` = `?LoadKV3@@YA_NPEAVKeyValues3@@PEAVCUtlString@@PEBDAEBUKV3ID_t@@2I@Z` → tier0.dll

### Struktury
```cpp
// CBaseSceneData — sizeof 0x68 (identyczny z PureLiquid)
0x18 sceneObject · 0x20 material · 0x28 material2 · 0x50 r,g,b,a

// ChamsHookData
0x00 originalFunc · 0x08 hMaterialToUse · 0x10 bChamsEnabled(bool)
0x11 r,g,b,a · 0x15 weaponStr[8] · 0x20 pStrstr (aligned)
```

### Shellcode (`.ChamsRenderHookSeg`, `.ChamsCreateMatSeg`)
- `#pragma code_seg` + `optimize("",off)` + `check_stack(off)` + `__declspec(safebuffers)` — **bez CRT**
- Render hook: model name chain `*( *( *(uintptr_t)a3 + 0x8 ) + 0x8 )` → `strstr(pModel, weaponStr)` (filtr broni) → stamp `r/g/b/a` + `material`/`material2` (`*(void**)hMaterialToUse`) na każdym scene object w batchu
- `pStrstr` = `GetProcAddress(GetModuleHandleA("ucrtbase.dll"), "strstr")`
- Default kolor `255/50/50/255`, `weaponStr="weapon"`, material `"LatexChamsMaterial"`

### CreateMaterial
- `CreateMaterial(nullptr, &mat, szMatName, kv, 0, 1)` → `CStrongHandle<CMaterial2>*`
- KV3ID_t: `unk0=0x469806E97412167C`, `unk1=0xE73790B53EE6F2AF`, kvId `"generic"`
- Remote KV3 buffer: `AllocR(0x100+0x118)`, kv = base+0x100
- KV3 text (837 znaków, `GetLatexChams()`): shader `csgo_character.vfx`, `F_DISABLE_Z_BUFFERING/PREPASS/WRITE=1`, `F_BLEND_MODE=1`, biały tint, default AO/normal/metal/color textures

### PatchRipLoads / FindVTable / MapModule
- `PatchRipLoads`: match `48/4C 8B` + `(modrm & 0xC5)==0x05` (RIP-rel), `ripTarget = localInstr+7+disp`, match `&g_pHookData` / `&g_pOriginalRenderObjects` → rewrite `disp32` @ `instr+3` na remote storage. Log: `"RIP-patched N load(s)"`
- `FindVTable`: skan `.rdata` za fn ptr, back-scan consecutive in-module ptrs → slot index; `m_vtableSlot = vtStart + index*8`
- `MapModule`: `K32EnumProcessModules`/`K32GetModuleFileNameExA`/`K32GetModuleInformation`, mirror całego modułu (SizeOfImage) **przy tym samym base** (`VirtualAlloc` @ remote base + memcpy) → lokalne scan/PE/VTable z addr valid w grze
- `ScanModule`: obsługuje `??` (fix: `while(*p=='?')++p; tokens.push_back(-1)`)

### main.cpp integracja
- `#include "Chams.h"`, `static Chams g_chams`
- `HOTKEY_TOGGLE_ID 1` (ESP, INSERT) · `HOTKEY_CHAMS_ID 2` (chams, DELETE)
- WM_HOTKEY DELETE: `!IsHooked()` → log `"Chams toggle: not hooked yet"`; else `SetEnabled(!enabled)` + log `"Toggle CHAMS -> ON/OFF"`
- WM_DESTROY → `g_chams.Uninstall()`
- `ChamsInitThread` na tle (nie blokuje message loop / first paint)

---

## 4. Kluczowe ustalenia ESP (NIE pomijać)

### Offsety (build 14197, dump 2026-12-08 — zmieniają się przy każdym patchu!)

```
DW_ENTITY_LIST         0x27145B0
DW_LOCAL_PLAYER_PAWN   0x255EAB8
DW_LOCAL_PLAYER_CTRLR  0x2536300
DW_VIEW_MATRIX         0x25643D0
DW_VIEW_ANGLES         0x2574BE8
ENT_SCENENODE          0x330
SCN_ABS_ORIGIN         0xC8
SCN_MODEL_STATE        0x140
MODEL_BONE_ARRAY       0x80
ENT_HEALTH             0x34C
ENT_TEAMNUM            0x3E7
CTRLR_HPAWN            0x6BC
PAWN_SPOTTED_STATE     0x1EB8
SPOTTED_BY_MASK        0x0C
```

### Lista encji
```
chunk    = *(entitySys + 0x10 + 8*(i>>9))
identity = chunk + 0x70*(i & 0x1FF)
entity   = *(identity+0)
```

### NAJWAŻNIEJSZE — ścieżka do boneArray
```
boneArray = *(sceneNode + 0x140 + 0x80)   // JEDEN odczyt!
```
`CModelState` jest inline w scene node. Dwa odczyty dają śmieci (bug z logów 2026-12-09).

### Skeleton
- Stride `0x20`, pozycja = pierwsze 3 floaty (world space), interp per render frame
- Topologia: 0 miednica · 2/4 kręgosłup · 5 kark · 6 głowa · 8-10 ramię L · 13-15 R · 22-24 noga L · 25-27 R
- Filtr śmieci: odrzuć kość >120u od stóp + blowup guard (sx/sy poza `[-2W,3W]×[-2H,3H]`)

### Visibility
- `visC` obsługuje `spotMask1` dla bitów ≥32; `esp.visible = visM1 || visC` (**OR obu konwencji** — `ctrl-1` i `ctrl`; log打印uje obie)
- `m_bSpotted` = "widziany przez KAŻDEGO" (log only)

### Log
- `doLog` (3 s) = skan + per-player (`bones=`, `scr=`, `mask0=`, `ctrl=`, `vis=`)
- `doLogFast` (500 ms) = matrix + kąty + per-player `bit[ctrl-1]`/`bit[ctrl]`
- `scr=` identyczne u wszystkich = śmieciowe kości

### Commits (najnowsze)

| Hash | Opis |
|------|------|
| `14a3e18` | CI: drop continue-on-error + success marker; keep failure diagnostics. CMake: `_CRT_SECURE_NO_WARNINGS` |
| `4056663` | Chams: `_wcsicmp` dla `PROCESSENTRY32W.szExeFile` (UNICODE) — fix C2664 |
| `22166a1` | CI: `set +e` (pipefail); chunk build log → annotations; fix `??` wildcard scan |
| `8e29ecd` | CI: per-line error annotations + `<string.h>` |
| `d5f1204` | **Chams: material-based chams via external VTable hook (port xsip)** |
| `fba1467` | Chams: polygon capsules + OR obu spotted-bit conventions |
| `d8d9b76` | Fix build: FillEllipse nie istnieje w Win32 GDI |
| `dbc6022` | Chams: screen-locked projection; Vector3D/ViewMatrix → ESPRenderer.h |
| `bf58eb6` | Chams: tors/kończyny/głowa + polygon; perf; fallback box fix; cleanup |
| `2cd7273` | Chams: filled body + view matrix double-read + per-player lerp |
| `f14488d` | Perf: cache scan 300ms + Sleep(1) + timeBeginPeriod |
| `fdcf0ec` | Bones: reject garbage |
| `702de24` | Bones: single deref boneArray |
| `b8d93cf` | Chams: skeleton ESP + visibility mask fix |

---

## 5. Stan CI + przepis na diagnostykę buildu

### Build step (`.github/workflows/build.yml`)
```yaml
- name: Build
  run: |
    set +e
    cmake --build build --config Release --parallel 2>&1 | tee build_log.txt
    RC=${PIPESTATUS[0]}
    if [ "$RC" != "0" ]; then
      grep -nE "error|fatal|FAILED|undefined|unresolved|LNK" build_log.txt | head -40 \
        | while IFS= read -r ln; do echo "::error title=err::$(printf '%s' "$ln" | tr -d '\r' | cut -c1-250)"; done
      total=$(wc -c < build_log.txt | tr -d ' ')
      off=0
      while [ "$off" -lt "$total" ]; do
        chunk=$(dd if=build_log.txt bs=1 skip="$off" count=280 2>/dev/null | tr '\n' '~' | tr '\r' ' ')
        echo "::error title=log@$off::${chunk}"
        off=$((off + 280))
      done
    fi
    exit $RC
```
Inne kroki: `checkout@v4`, `ilammy/msvc-dev-cmd@v1`, Configure (`-G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=cl`), Upload build log (`if: always()`), Upload artifact (`if: hashFiles('build/cs2_esp.exe') != ''`). Bez `continue-on-error`.

### CMakeLists compile definitions
```cmake
target_compile_definitions(cs2_esp PRIVATE
    $<$<CONFIG:RELEASE>:NDEBUG>
    UNICODE
    _UNICODE
    _CRT_SECURE_NO_WARNINGS
)
```
Link: `user32 gdi32 psapi`; `/EHsc /O2 /W3`; `add_executable(cs2_esp WIN32 ...)`.

### Historia runów (diagnostyka)
| Run | Commit | Wynik | Uwagi |
|-----|--------|-------|-------|
| `48552228865` | `14a3e18` | ✅ success | 1 annotation (Node 20 deprecation), exe 27934 B |
| `48453624553` | `4056663` | ✅ success | pierwszy green (`BUILD_OK`) |
| `48453098146` | `22166a1` | ✅ | 11 annotations → ujawniły C2664 |
| `8e29ecd` | `8e29ecd` | ✅ | 2 annotations (pipefail zjadł diag) |
| `d5f1204` | `d5f1204` | ✅* | `Process completed with exit code 2` |

### ROOT CAUSE ukrytego faila (NAUKA)
1. **`shell: bash` = `bash -e -o pipefail`** → fail w pipeline zabija step przed `echo`/`exit`. Fix: **`set +e`** jako pierwsza linia.
2. **`continue-on-error: true`** zjada exit code → job "success" mimo faila. Usunięte.
3. **Job logs 403 / artifact `/zip` 401** bez auth → diag dostarczane przez **`::error` annotations** (publiczne przez check-runs API).
4. **C2664:** `Chams.cpp(519)` `_stricmp(pe.szExeFile, "cs2.exe")` — `szExeFile` to `WCHAR[260]` (UNICODE). Fix: `_wcsicmp(pe.szExeFile, L"cs2.exe")`.

---

## 6. PLAN DIAGNOSTYCZNY — DELETE / chams (OTWARTY)

User: GDI chamsy złe + DELETE nic nie robi. Kod zweryfikowany (port wierny) → wina **runtime**. Trzy scenariusze:

- **(a)** stary build (bez chams) → w logu brak linii `Chams:`
- **(b)** `Install()` padł → `m_hooked=false` → `SetEnabled` zwraca w 1. linii
- **(c)** hook zainstalowany, ale nie renderuje (np. material padł → `hMaterialToUse=null`)

### Czego szukać w `cs2_esp_debug.log`
```
=== CS2 ESP started ===
Chams: initializing...
Chams: attached to cs2.exe pid=...
Chams: modules mapped OK
Chams: material created @ ...          ← albo "material creation failed"
Chams: RenderObjects @ ...
Chams: VTable slot @ ... (index=...)
Chams: RIP-patched 2 load(s)
Chams: HOOK INSTALLED (...)
Chams: ready — DELETE toggles
```
Po DELETE:
```
Toggle CHAMS -> ON             ← hooked, nie renderuje = scenariusz (c)
Chams toggle: not hooked yet   ← Install padł = scenariusz (b)
```
Brak jakichkolwiek `Chams:` → **(a)** stary build.

### Jeśli (c) — hook wchodzi ale brak renderu
1. `PatchRipLoads` phải zgłosić ≥1 patch (jeśli 0 → shellcode czyta `g_pHookData` z address space .exe → śmieci/fault)
2. `hMaterialToUse` deref: `*(void**)data->hMaterialToUse` poprawny dla `CStrongHandle<CMaterial2>`?
3. Visibility bit: `bit[ctrl-1]` vs `bit[ctrl]` — zostawić poprawny

### Tune GDI chams (jeśli kolor/kształt)
`w = boxH*0.16` (clamp 2..90), tors ×1.15, kończyny ×0.55, głowa r = w×0.8, `passMul = {1.6, 1.0, 0.35}`, kolory `kVis/kHid/kAlly`

---

## 7. Pułapki środowiska (NAUKA — nie powtarzać)

- **Brak lokalnego MSVC** (żadnego `cl`/`clang`/`gcc`) → build tylko GH Actions; składnia musi być careful
- **git nie w PATH** świeżego shella → `export PATH="/c/Program Files/Git/cmd:$PATH"`
- **Brak `python3`** (Store stub) → skryptować przez `node -e`
- **Brak `unzip`** w Git Bash; **brak `gh` CLI**
- **Bash `/tmp` ≠ read-tool `/tmp`** — bash `/tmp/xsip` = `C:/Users/michal/AppData/Local/Temp/xsip` dla node/read
- **GH Actions `shell: bash` = `bash -e -o pipefail`** → `set +e` na początku stepa
- **CMake `-DUNICODE -D_UNICODE`** → `PROCESSENTRY32` = W (`szExeFile` = `WCHAR[260]`) → `_wcsicmp` nie `_stricmp`
- **Session rollback** raz cofnął pliki + `.git/config` (utrata upstream `main` → silent push fail). Fix: `git push -u origin main`
- Git: `warning: LF will be replaced by CRLF` — harmless
- Shellcode bez CRT → `#pragma code_seg` + `optimize off` + `check_stack off` + `safebuffers` + ręczne zero-pętle

### API GitHub (bez auth)
- Runs: `curl https://api.github.com/repos/michu12436/cs2-esp/actions/runs?per_page=3`
- Check-runs: `.../commits/<full-sha>/check-runs` (pełny SHA!)
- **Annotations (publiczne):** `.../check-runs/<job-id>/annotations`
- Jobs: `.../actions/runs/<run-id>/jobs`
- Artefakty (lista): `.../actions/runs/<run-id>/artifacts`
- Job logs: **403** · Artefakt `/zip`: **401** — oba wymagają auth

---

## 8. Pobranie exe (zweryfikowane 2026-12-10)

- Run page + logi: widoczne **anonimowo** (HTTP 200)
- Artefakt zip: API `/zip` → **401**, UI `/suites/.../artifacts/...` → **404** bez logowania
- → **pobranie zipa wymaga logowania** na GitHub (darmowe konto `michu12436`)

**Kroki:**
1. `https://github.com/michu12436/cs2-esp/actions/runs/48552228865`
2. Dół strony → sekcja **Artifacts**
3. Klik **`cs2-esp-windows-x64`** → `.zip`
4. Rozpakuj → `cs2_esp.exe`

> Opcja bez logowania: dodać do CI krok tworzący **GitHub Release** z exe (release'y publicznego repo pobierają się bez auth). *Niezrobione —propozycja.*

---

## 9. Next steps

1. **User:** pobiera exe (artefakt), odpala obok CS2, wciska **DELETE**, wkleja `cs2_esp_debug.log`
2. **Diagnoza** z loga (sekcja 6): stary build / Install fail / hook bez renderu
3. Jeśli hook bez renderu → `PatchRipLoads` ≥1? · `hMaterialToUse` deref · visibility bit
4. Tune GDI chams (kolory/kształty)
5. Opcjonalnie: GitHub Release (download bez logowania)
6. Opcjonalnie cleanup: usunąć martwy `DrawSkeleton`
7. Opcjonalnie future: per-player chams visibility (PureLiquid `mVisiblePawnIndexes` + `CSceneObject::m_hOwner` @0xB8), rainbow, DX indexed overlay jeśli residual DWM lag

---

**Uwaga:** kod na `C:\Users\michal\Desktop\cs2-esp`. Referencje xsip/PureLiquid w `C:/Users/michal/AppData/Local/Temp/xsip/`.
---

## 10. FIX: RenderObjects pattern (2026-12-10, commit `5b321a0`)

**Objaw:** `Chams: RenderObjects pattern not found in scenesystem.dll` → `Install FAILED` → DELETE = "not hooked yet".

**Diagnoza (offline, PowerShell na DLL z dysku):**
- Stary wzorzec `48 8B C4 53 57 41 54 48 81 EC ?? ?? ?? ?? 49 63 F9 49` — prefiks `48 8B C4 53 57 41 54 48 81 EC` **nigdzie** w DLL (MSVC zmienił prolog). Skaner OK (`CREATE_MAT_PATTERN` zaskoczył).
- `.pdata` = DataDirectory[**3**] (nie [6]!) → 20232 wpisów, rozmiary funkcji.
- RTTI: string `.?AVCAnimatableSceneObjectDesc@@` @ rva `0x67C458`, TD @ rva `0x67C448`.
- **COL layout:** `+0x00` qword vftable, `+0x08` dword signature(RVA), **`+0x0C` dword TypeDescriptor(RVA)**, `+0x10` self. Name = TD+0x14. (Wcześniejsza próba COL+8→qword TD+16 = garbage.)
- 6 vftable w `.rdata`; RTTI resolve:
  - `0x5E5BA8/E0/0x5E5C18` → lambdy `DrawPrimitive`/`DrawPrimitiveMeshlets`/`GpuCullPrimitivesInView`
  - **`0x5E5C88` → COL `0x606DC0` → TD `0x67C448` → `CAnimatableSceneObjectDesc`** ✓
  - `0x5E5D68` → `CBaseSceneObjectDesc`, `0x5E5E48` → `CSceneAnimatableObject`
- **RenderObjects = slot 4** vftable `0x5E5C88` → **RVA `0x7D7C0`** (905 B, największa; ten sam slot 4 w bazie → dziedziczona).
- Nowy wzorzec (prefiks 32 B, unikalny w całym DLL — zweryfikowane skanem):
  `48 8B C4 48 89 58 20 4C 89 40 18 48 89 50 10 48 89 48 08 55 56 57 41 54 41 55 41 56 41 57`

**Build:** run `48583109321`, success, exe 62464 B → skopiowany do `cs2_esp.exe`.

**Do przetestowania:** DELETE → w logu oczekiwane `Chams: RenderObjects @ ...`, `VTable slot @ ... (index=4)`, `original RenderObjects @ ...`.
