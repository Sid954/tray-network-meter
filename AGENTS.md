# Tray Network Meter — project guide

## What this is
A Windhawk tray mod (and, from the same source, a standalone `TrayNetworkMeter.exe` v1.3.2)
that shows live network speed in the taskbar (pill widget) plus a GDI+ dashboard popup with
five tabs: **Today | Apps | Daily | Monthly | Speed**, a Settings page, and a tray tooltip.

Multi-file project: the shared source lives in `src/` as 41 numbered section files
(`src\00_mod_header.inc` … `src\38_updater.inc`, plus `src\09b_data_backup.inc` and
`src\13b_diagnostics.inc`; UTF-8 **without BOM**, mixed line endings), one file per section
in load order (PowerShell sorts `09b` before `09_`, `13b` after `10`). Edit `src\*.inc`, then run `.\build.ps1` to
amalgamate them byte-for-byte into the single Windhawk source `tray-network-meter.wh.cpp`
(Windhawk only accepts one file; that output is what the harness, probe and Windhawk use —
never edit it by hand).

Fonts: `16_bundled_fonts.inc` + `37_embedded_fonts.inc` carry the base64 Instrument Sans
(labels) and JetBrains Mono (numbers) faces (SIL OFL 1.1), registered at runtime with
`AddFontMemResourceEx` by `EnsureEmbeddedFonts()` and resolved through `EffectiveFontFamily`
/ `EffectiveDisplayFamily`. When registration fails the code falls back to installed system
faces — Segoe UI Variable Text / Segoe UI (`ResolveFontFamily`) and Cascadia Mono then
Consolas (`DesignMonoFamily`). Keep section 37 in sync with section 16's
`EmbeddedFontBase64` declaration.

Standalone host lives in `standalone\`: `tnm_shim.h` (Windhawk API emulation, settings store
`settings.dat`, history import/validation, `ExeDir` / `PortableMode` / `StorageDir`),
`tnm_app.cpp` (window, single-instance hand-off, tray fallback icon, autostart, import UI,
`Local\TrayNetworkMeter-exit` / `-show` events), `make_resource.ps1` (icon, PerMonitorV2
manifest, `VS_VERSIONINFO`, real `.ico` / `.png` output, optional `-Payload "id=path"`
`RT_RCDATA` leaves). Root `build_standalone.ps1` compiles with `-DTNM_STANDALONE` and links
the resource object to `dist\TrayNetworkMeter.exe` (must be warning-free; `-Compiler`
overrides the default Windhawk clang path).

Packaging replaces the old script installer (`install.ps1` / `uninstall.ps1`, removed):
- `installer\TrayNetworkMeter.iss` + `installer\make_installer.ps1` build the per-user Inno
  Setup 6 installer `dist\TrayNetworkMeter-Setup-1.3.2.exe`. AppId
  `{{8E5B6C1D-2F4A-4C7B-9D3E-5A6F7B8C9D01}`, `PrivilegesRequired=lowest`, installs to
  `%LOCALAPPDATA%\Programs\TrayNetworkMeter\`, tasks `autostart` (HKCU `Run`, delete on
  uninstall) + `desktopicon`, Start Menu icon always, `LICENSE` next to the exe. Setup asks a
  running app to exit via `OpenEventW/SetEvent` on `Local\TrayNetworkMeter-exit` and waits on
  the `Local\TrayNetworkMeter-single` mutex (up to 10 s) before install/uninstall. User data
  in `%LOCALAPPDATA%\TrayNetworkMeter\` is never touched.
- `packaging\portable_stub.cpp` + `packaging\make_portable.ps1` build the self-extracting
  portable `dist\TrayNetworkMeter-1.3.2-Portable.exe`. It embeds `TrayNetworkMeter.exe`,
  `LICENSE` and a short `README.txt` as `RT_RCDATA` 101/102/103 and the app icon/version
  info; on launch it extracts to `<own folder>\<own stem>\`, writes the `portable` marker and
  starts the exe. A `portable` file next to the exe makes `StorageDir()` return `.\data`
  (order: `TNM_STORAGE_PATH` → `.\data` in portable mode → `%LOCALAPPDATA%\TrayNetworkMeter`
  → `%TEMP%\TrayNetworkMeter`). Re-running updates files in place and keeps `.\data`.
- `release.ps1` builds the standalone exe (unless `-SkipBuild`), portable exe and installer,
  stages `dist\TrayNetworkMeter-Setup-<ver>.exe`, `dist\TrayNetworkMeter-<ver>-Portable.exe`
  and `dist\tray-network-meter.wh.cpp`, and publishes them with `gh` (`-Publish`; needs
  `gh auth login` or `GH_TOKEN`).

Data folder: `%LOCALAPPDATA%\TrayNetworkMeter\` (override with `TNM_STORAGE_PATH`), never
the Windhawk live storage. README screenshots in `docs\images\` are rendered by
`tests\probe_standalone.cpp` / `tests\probe_widget.cpp`; `docs\images\app.ico` and
`logo*.png` come from `standalone\make_resource.ps1 -IcoOut / -PngOut`. Public repo tests
live in `tests\` (`build_tests.ps1 -Name <suite> -Run`; `tnm_sa_test` reads
`TNM_SOURCE_FILE` or `tray-network-meter.wh.cpp` from the repo root).

Sections in order: mod header/metadata/settings schema/includes, constants & types, helpers,
time utilities, speed/byte formatting, settings, in-app preferences (+ widget result + data
limit rules), system history store (`history.dat`), Windows usage import (WinRT COM), per-app
store (`app_history.dat`), network worker/ETW, tunnel fallback, ETW consumer, per-adapter
tracker, theme, DPI/GDI+ primitives, design-font helpers + icons/export, taskbar geometry,
taskbar widget, Wi-Fi details, tooltip, placement, menus, built-in speed test (WinHTTP),
popup dashboard (layout, charts, motion), apps inspector graph, Today tab, settings page,
settings keyboard nav, settings actions, settings text editing, desktop notifications,
popup interaction/60 fps loop, app context menu, widget WndProc, UI thread, Windhawk
callbacks, embedded font data (`37_embedded_fonts.inc`), in-app updater (`38_updater.inc`:
daily GitHub latest-release check when `Updates.AutoUpdate` is on, edition asset download,
host apply hooks `TNM_UpdateApply` / `TNM_LauncherArg`, settings UI + notifications).

## Non-negotiable rules
- Preserve the `// ==WindhawkModSettings==` schema and the single-file mod shape.
- Real measured bytes/time only. **No number tweening / count-up** anywhere (user rejected it).
- Never write test or probe data into the live storage dir
  `C:\ProgramData\Windhawk\Engine\ModsWritable\mod-storage\local@tray-network-meter\`
  (`history.dat`, `app_history.dat`); `history.dat` format must stay compatible.
- Do not restart Explorer or the Windhawk service, and do not modify the user's installed
  source `C:\ProgramData\Windhawk\ModsSource\local@tray-network-meter.wh.cpp` — the user
  pastes the updated file into Windhawk and recompiles.
- Mod compile must be warning-free (`err bytes=0`); the test harness must compile with no
  warnings and end `0 failed` (run it 3×).

## Design language (current)
Flat, GDI+ drawn, dark "Pitch Black" palette with a light "Coffee White" branch; colours and
`g_textScalePct` scaling come from `MakePalette` / `PopupFonts`. Key flat vocabulary:
- `DrawTextTabs` — underline tab controls (no boxed segmented switches on data tabs).
- `DrawBentoCard` — card container; flat table headers in `F.label`/`pal.muted`, strong
  hairline below.
- `DrawListRowHover` / `DrawRowSelected` — square hover band bleeding 8 px into card padding,
  selection band `surface2` + 2.5 px `accent` tick on the left.
- Row rhythms: `AppRowH(s)=44s` ("by app" lists), `PeriodRowH(s)=36s` (Daily days / Monthly
  months), `PingRowH(s)=32s` (speed ping rows), `TodayAppRowH(s)=48s`, `TodayHourRowH(s)=32s`.
- Figures right-aligned in mono (`F.mono`, `F.monoBold`); 1 px hairline row separators;
  no rounded pills, gradients or glow on data rows; Lucide-style stroke icons.
- Today graph: single "THROUGHPUT" section label (hero above already names download/upload),
  5 numbered horizontal gridlines (0/25/50/75/100 %), faint vertical section lines and
  7 time ticks (see `TodayGraphTicks`).

## Build & test (offline toolchain lives outside the workspace)
Workspace build (amalgamates `src\*.inc` → `tray-network-meter.wh.cpp`; `-Dll` also runs the
official Windhawk-flag build, `-Test` also compiles + runs the harness once, both are checked
for zero warnings):
```powershell
cd 'D:\sid\STUDY\Coding\Network Updates'
.\build.ps1 -Dll -Test
```
Compiler: `C:\Program Files\Windhawk\Compiler\bin\clang++.exe` (Windhawk's clang, mingw target).

Harness (test suite, GDI+ paint probes included) — source `C:\Users\Sid\AppData\Local\tnm_dev\test\tnm_test.cpp`
(UTF-8 **with BOM**), accepts `-Src / -Out / -ErrFile`:
```powershell
& 'C:\Users\Sid\AppData\Local\tnm_dev\build\build_harness.ps1'
$t='C:\Users\Sid\AppData\Local\tnm_dev\test'
$env:TNM_STORAGE_PATH='C:\Users\Sid\AppData\Local\Temp\opencode\tnm_test_store'
$p=Start-Process "$t\tnm_test.exe" -WorkingDirectory $t -RedirectStandardOutput "$t\run.out" -RedirectStandardError "$t\run.err" -NoNewWindow -PassThru -Wait
Get-Content "$t\run.out" -Tail 1   # expect "NNNN passed, 0 failed"
```
Official mod build (writes a DLL + error log; check err bytes = 0):
```powershell
& 'C:\Users\Sid\AppData\Local\tnm_dev\build\build_mod.ps1' -Src 'D:\sid\STUDY\Coding\Network Updates\tray-network-meter.wh.cpp' -Out 'C:\Users\Sid\AppData\Local\tnm_dev\out\official_new.dll' -ErrFile 'C:\Users\Sid\AppData\Local\tnm_dev\out\mod_build.err'
```

Standalone shim tests (settings store, schema table, history import, `Wh_*` API) — source
`C:\Users\Sid\AppData\Local\tnm_dev\test\tnm_sa_test.cpp`:
```powershell
& 'C:\Users\Sid\AppData\Local\tnm_dev\build\build_harness.ps1' -Src 'C:\Users\Sid\AppData\Local\tnm_dev\test\tnm_sa_test.cpp' -Out 'C:\Users\Sid\AppData\Local\tnm_dev\test\tnm_sa_test.exe' -ErrFile 'C:\Users\Sid\AppData\Local\tnm_dev\test\sa_test_build.err'
& 'C:\Users\Sid\AppData\Local\tnm_dev\test\tnm_sa_test.exe'   # expect "NNN passed, 0 failed", exit 0
```
Standalone exe build (amalgamates, builds the resource object, compiles with
`-DTNM_STANDALONE`, must print `compile=0 warnings=0 errors=0`):
```powershell
.\build_standalone.ps1
```

Visual probe (renders any popup tab to PNG; `#include`s the mod source, so no BOM):
```powershell
& 'C:\Users\Sid\AppData\Local\tnm_dev\build\build_harness.ps1' -Src 'C:\Users\Sid\AppData\Local\tnm_dev\test\probe_tabs.cpp' -Out 'C:\Users\Sid\AppData\Local\tnm_dev\test\probe_tabs.exe' -ErrFile 'C:\Users\Sid\AppData\Local\tnm_dev\test\probe_build.err'
$env:TNM_STORAGE_PATH='C:\Users\Sid\AppData\Local\Temp\opencode\probe_store'
$env:PROBE_TAB='today|todayhour|daily|dailyapps|monthly|monthlyapps|speed|speedping|speedhist|settings'
$env:PROBE_OUT='C:\Users\Sid\AppData\Local\Temp\opencode\tab.png'
# optional: PROBE_W, PROBE_H, PROBE_S100, PROBE_LIGHT=1, PROBE_HOVER=<row>, PROBE_TXT=<pct>, PROBE_RANGE=0|1|2
& 'C:\Users\Sid\AppData\Local\tnm_dev\test\probe_tabs.exe'
```

## Editing pitfalls
- Mod source: write with `UTF8Encoding($false)`; harness: `UTF8Encoding($true)`. In MSVC/MinGW
  `near` is a macro; unused static functions/locals are warnings (and must stay at zero).
- Layout is computed in `BuildPopupLayoutFor` and must stay in sync with `Draw*Tab`,
  `PopupHitTest`, click handling and wheel scrolling (row heights come from the `*RowH`
  helpers / `ListRowHeight`). `TestRound19` / `TestRound20` in the harness assert these.
- Harness draws with real GDI+ onto a `Bitmap`; colour probes compare ±2 per channel.
