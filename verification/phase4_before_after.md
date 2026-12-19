# Phase 4 — resource optimisation: BEFORE / AFTER and verification

No visual change, no sampling-accuracy loss, no number tweening. All measurements are from
this machine (Windows, PowerShell 5.1), standalone `TrayNetworkMeter.exe` v1.1.0 built from
the current tree, storage redirected with `TNM_STORAGE_PATH` to throwaway folders under
`%LOCALAPPDATA%\Temp\opencode\`. The live Windhawk storage was never touched; Explorer and
Windhawk were never restarted.

## Changes (all kept; no change was dropped as zero-savings)

1. **Per-source caches in `AppResolver::ResolveTick`** (`src\12_etw_consumer.inc`).
   The raw socket-owner tables, the service list and the full process snapshot are no longer
   queried every tick: sockets refresh at most every 2 s, services and processes every 5 s
   (`kSockCacheMs = 2000`, `kMetaCacheMs = 5000`). ETW byte deltas and the PIDs in
   `pidBytes` are still resolved every tick (via the cached `GetProcMeta` path). On a fresh
   process snapshot, a PID whose image name changed drops its cached path entry (PID reuse).
2. **Shared widget probe/fonts + paint-skip key** (`src\16_bundled_fonts.inc`,
   `src\18_taskbar_widget.inc`, `src\34_widget_wndproc.inc`).
   `BuildWidgetView` and `PaintWidget` share one probe `Bitmap(1,1)`/`Graphics`/three `Font`
   objects per (family, display, px) instead of creating fonts and a bitmap on every call
   (`WidgetDrawResources` + `MakeDesignFontPtr`). `PaintWidget` builds a `WidgetPaintKey`
   (size, view kind, paused/connected/combined/embedded, scale, speeds, hover/press anim,
   all settings, 21 palette colours, spark samples, family/display) and returns before any
   drawing or `UpdateLayeredWindow` when the key is unchanged and the widget is not
   animating. `TopApp` view and animated states always paint.
3. **Popup back buffer reuse, freed on hide** (`src\31_notifications.inc`,
   `src\33_app_context_menu.inc`). `PaintPopup` reuses one client-sized memory DC + bitmap
   (recreated only on size change) instead of creating one per paint. `HidePopupIfVisible`
   and popup `WM_DESTROY` call `FreePopupBackBuffer()` and `g_iconCache.Clear()`.

## Micro-benchmarks (`bench_phase4.exe`, same binary logic before/after)

| Operation | BEFORE | AFTER | Note |
|---|---|---|---|
| `AppResolver::ResolveTick` (median of 3 runs of 200+ ticks) | avg **7.86 ms** | avg **29–31 µs** (med ~28 µs, p95 ≤ 105 µs, first call cold) | raw costs unchanged: Toolhelp snapshot 5.9–6.5 ms, services enum 1.0–1.1 ms, 4 socket tables 0.77–0.95 ms |
| `BuildWidgetView` @1.0 | 16–26 µs | avg **7.5–8.2 µs** (med ~5.3 µs), first call ~900 µs cold | fonts/probe now cached |
| `BuildWidgetView` @1.25 | (same code path) | avg **5.0–5.6 µs** | |
| `PaintWidget` (changed inputs) | 515–549 µs | avg **376–389 µs** (med ~360 µs) | amount depends on live traffic: a real change animates graph every paint |
| `PaintWidget` idle, nothing changed | 515–549 µs | avg **9.4–9.7 µs** (skip path) | returns before `BuildWidgetView`/bitmap/`UpdateLayeredWindow` |
| Popup paint back buffer | create DC+bitmap + select: **129.7 µs** avg (med 114.8) | reuse + select: **5.0 µs** | per popup paint |

The BEFORE numbers were recorded before editing the tree; the bench loops measure real GDI+
calls on the same machine. `PaintWidget (unchanged)` in the synthetic loop still repays
because the loop alternates speeds each iteration (so the widget is in the traffic-animated
state); the idle-state loop (constant input) is the row that shows the skip path.

## Live process measurement (`measure_phase4_live.ps1`)

Same script, same warm-up (14 s), same 90 s window, fresh temp store, first-run dialog
pumped. Files: `verification\phase4_before_live.txt`, `verification\phase4_after_live.txt`.

| Metric (90 s idle run, no popup) | BEFORE | AFTER |
|---|---|---|
| Total process CPU | 1.4844 s = **1.645 %** of one core | 1.0312 s = **1.144 %** of one core |
| UI thread (worker tick / paint) | 0.831 % (tid 1244, 0.75 s) | 0.849 % (tid 16444, 0.7656 s) |
| Sampler / ETW worker thread | 0.779 % (tid 15352, 0.7031 s) | **0.277 %** (tid 22024, 0.25 s) |
| Third-busy thread | 0.035 % | 0.017 % |
| Working set / private | 28.3 MB / 9.2 MB | 28.3 MB / 9.6 MB |
| GDI / USER objects | 19 / 17 | 18 / 16 |
| Handles / threads | 288 / 11 | 276 / 12 |
| Exit | code 0 | code 0 |

The worker thread drop (~0.78 % → ~0.28 %) is Change 1 under live ETW. The UI thread stays
around 0.85 % in a live run because the pill is genuinely animating under measured traffic
(graph + speed every tick), so the skip path (Change 2) only engages during quiet periods —
the idle bench row above (≈9.5 µs vs ≈370–390 µs, ~40× per skipped paint) is the evidence
for the quiet-pill case; a quiet-period live run was not separately recorded because the
machine had ambient traffic throughout.

### Popup open/close live check (`measure_phase4_popup.ps1`, `verification\phase4_popup_live.txt`)

Fresh store, 12 s warm-up, dashboard opened with the single-instance show event, pinned by
clicking the Pin button, held open 30 s, closed with the Close button, then exit:

| State | GDI | USER | WS MB | Private MB | Handles |
|---|---|---|---|---|---|
| warm, popup hidden | 18 | 16 | 27.8 | 9.1 | 276 |
| popup shown | 19 | 28 | 29.9 | 9.5 | 301 |
| pinned (visible 30 s) | 20 | 28 | 29.9 | 9.5 | 301 |
| after Close (hide) | **17** | 27 | 30.1 | 9.5 | 301 |

CPU while pinned/visible: 1.6875 s / 30.22 s = 5.585 % of one core, essentially all on the
popup UI thread (1.5938 s = 5.275 %; worker 0.078 s = 0.259 %): the open dashboard runs its
60 fps animation loop. The popup back buffer and icon cache are released on hide (GDI
20 → 17, below the pre-open 18, since the lazily created GDI+ surfaces are gone). The 25
extra kernel handles that appear on first open (301) do not drop on close; they are not
GDI/USER objects and are not created per open (no growth across open/close in the cycle
check); they predate these changes and were left alone. A BEFORE popup live run was not
recorded; the per-paint saving for the popup is the 129.7 → 5.0 µs bench row.

## Definition-of-done checks

### 1. Tests (3× each, zero warnings to compile, 0 failed to run)

| Suite | Source | Runs | Result |
|---|---|---|---|
| Mod harness (`tnm_test.cpp`, includes source) | `C:\Users\Sid\AppData\Local\tnm_dev\test\tnm_test.cpp` | 3× | **2825 passed, 0 failed**, exit 0, stderr 0 B each |
| Standalone shim tests (`tnm_sa_test.cpp`, includes `standalone\tnm_shim.h`) | `C:\Users\Sid\AppData\Local\tnm_dev\test\tnm_sa_test.cpp` | 3× | **338 passed, 0 failed**, exit 0, stderr 0 B each |

Both compile with `build_harness.ps1` with **0 bytes** of diagnostics (`build.err`,
`sa_test_build.err`). `TestRound19` and `TestRound20` are called from `main` and ran (the
pass total includes them; 2825 = previous 2747 + 78 new checks in `TestRound22`).

New coverage:
- **`TestRound22` (mod harness)** — `MakeWidgetPaintKey` changes on window size, view kind,
  scale, paused, connected, combined, embedded, down/up speed, spark samples, hover/press
  animation, every paint-affecting setting (font size, show download/upload, speed unit,
  binary units, decimals, arrows, padding X/Y, corner radius, opacity, theme, text/download/
  upload colour + flags, font family), palette colour, resolved family/display; hash helpers
  deterministic and bit-exact; `WidgetResources` reuses the same probe/font objects for the
  same family+size and rebuilds on size change; `PaintWidget` keeps the same key on identical
  static state, changes it on different numbers/hover, never skips for `TopApp` or animated
  (>512 B/s) states; `FreePopupBackBuffer` idempotent, popup back buffer reused per size and
  recreated on resize; `AppIconCache` returns the cached pointer, case-insensitive key,
  `Clear` safe; `AppResolver` per-source cadence (socket refresh does not refresh services/
  processes), stale PID path dropped when the cached process snapshot shows another image
  name for that PID, a PID only in `pidBytes` still resolves, vanished PID does not crash.
- **`tnm_sa_test.cpp` (standalone shim)** — schema table in `tnm_shim.h` equals the
  `// ==WindhawkModSettings==` block parsed out of `tray-network-meter.wh.cpp` (30 keys:
  name, type, default; no duplicates; unknown/null lookups); `ParseSettingsBytes` on empty
  input, missing header, wrong version, header only (no trailing newline), CRLF, unknown and
  schema keys, lowercase hex, empty string, `INT_MIN`/`INT_MAX`, and 12 malformed mid-file
  cases (odd hex, non-hex, garbage, missing `=`, empty name, bad int, overflow, `INT_MAX+1`,
  bad tag, int-for-string key, string-for-int key, `=` inside value) that keep earlier valid
  records and set the corrupt flag; multi-line and 120 000-char values (incl. CJK/emoji)
  round-trip through `SerializeStoreLocked` → `ParseSettingsBytes`; deterministic sorted
  output with one line per record; `LoadSettingsFileInto` on missing file, empty file,
  corrupt file (`.bad` copy written byte-for-byte) and good file (no `.bad`); atomic write
  (replace, no `.tmp`, zero-length, missing directory fails); `ValueToHexBuf` bounds;
  global store `Wh_Get/Set*Value`, `Wh_Get*Setting` defaults and missing keys,
  wrong-type writes refused, `Wh_GetModStoragePath`, `FlushStoreIfDue` debounce no-op/due/
  clean, reload from file, multi-line value stays one record, "write during shutdown"
  (pending dirty values land in final `FlushStore`), concurrent writer + flush loop leaves a
  valid file, final flush captures last write, no `.tmp`; `ValidateHistoryBytes` /
  `ValidateAppHistoryBytes` on good bytes (versions, ring layouts v5 = 0/1/2) and
  short/truncated/extra-byte/bad-magic/bad-version/bad-ring-size/absurd-count/oversize-string
  /absurd-hour-count inputs; `ImportHistoryCore` with missing folder, empty folder, empty
  source path, same folder (incl. trailing slash / forward slash), both good (byte-identical
  copies, source read-only, no `.tmp`), history only, app history only, valid history +
  garbled app history, short history + truncated app history, garbled history + trailing-junk
  app history, 0-byte history, older layout, destination folder created; `SameFolder`,
  `TrimDir`, `DefaultWindhawkStorageDir`.

### 2. Builds

| Build | Command | Result |
|---|---|---|
| Mod amalgamation + official DLL | `.\build.ps1 -Dll` | amalgamated 38 sections → 1,735,322 B; `compile=0`; `mod dll: 2851840 bytes, err bytes=0` |
| Standalone exe | `.\build_standalone.ps1` | resource object 42,354 B; `compile=0 warnings=0 errors=0`; `TrayNetworkMeter.exe` 3,119,616 B |

### 3. Visual probes (pixel comparison)

`probe_tabs.exe` and `probe_standalone.exe` rebuilt from the current tree. Rendering under
`%LOCALAPPDATA%\Temp\opencode\p4_probe\` (`cur_tabs`, `cur_sa`, `cur_sa2` vs pre-Phase-4
`ref_tabs` — the pre-Phase-4 `probe_after.exe` build — and `before_sa`).

- Mod probe (`probe_tabs`, 11 tabs × dark/light = 22 PNGs) current vs pre-Phase-4: **all 22
  byte-for-byte identical (diffPx = 0)** — today, todayhour, apps, daily, dailyapps, monthly,
  monthlyapps, speed, speedping, speedhist, settings, both themes. (Taken back-to-back, so
  the clock-driven Today graph edge matches too.)
- Standalone probe (11 tabs × dark/light + 6 Settings scroll positions = 28 PNGs) rendered
  from the current tree. Against `before_sa` (rendered earlier in the day) only the data
  tabs differ, in the chart/date-anchored bboxes (`today`/`todayhour` excluded as
  clock-driven); two consecutive current-tree renders (`cur_sa` vs `cur_sa2`) are
  **diffPx = 0** on every tab, so the difference vs `before_sa` is the wall clock the seed
  uses, not the code. `apps` (icon/row layout) matches `before_sa` exactly.
- New Settings rows: `cur_sa\settings_0_*`, `settings_1300_*`, `settings_2600_*`,
  `settings_3900_*` (dark and light). The Settings page was not changed by Phase 4.

### 4. Files under `verification\`

- `phase4_before_live.txt`, `phase4_after_live.txt` — 90 s live runs BEFORE/AFTER.
- `phase4_popup_live.txt` — popup show/pin/30 s/close live run.
- `phase4_before_after.md` — this file.
- `sheet_before_*.png`, `sheet_after_*.png` — probe contact sheets from Phases 1–2 (pre-Phase 4).

## Manual checklist (real desktop, not automated — each with expected result)

Use a copy of `TrayNetworkMeter.exe` (or `install.ps1`); run with a temp store if you do not
want to touch the real data folder (`set TNM_STORAGE_PATH=%TEMP%\tnm_manual`).

| # | Action | Expected result |
|---|---|---|
| 1 | Launch `TrayNetworkMeter.exe` (no Windhawk mod pill visible) | Pill appears left of the tray within ~1–2 s; dashboard does not open; tooltip on hover shows speeds. |
| 2 | Launch a second instance while the first runs | No second pill/process left running; the running instance's dashboard opens (or comes to front) and the second process exits within ~1 s. |
| 3 | Launch with Windhawk mod active (two pills would show) | One-time coexistence warning dialog explains running both shows two pills and separate history; choosing OK continues, Cancel exits without changes. Warning is not shown again. |
| 4 | Change Position / Gap / offsets in Settings, Apply | Pill moves to the chosen side / offset immediately; persists across restart. |
| 5 | Right-click pill → Hide pill; then tray fallback icon → Show pill | Pill hides; tray icon remains as the way back; Show restores it. |
| 6 | Restart Explorer (Task Manager → Restart Windows Explorer) | Pill re-appears beside the tray after Explorer returns; tray fallback icon is re-added when it was showing; no crash, history continues. |
| 7 | Open a fullscreen app (game/video) with "Hide in fullscreen" on | Pill and popup hide while fullscreen is active; return afterwards. |
| 8 | Change display scaling (e.g. 100 % → 125 %) and/or theme (dark ↔ light) | Pill resizes crisply and repositions for the new DPI; colours switch; popup redraws at the new scale. |
| 9 | Settings → "Start with Windows" toggle on, sign out/in (or inspect `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`) | `TrayNetworkMeter` value = `"<full path to TrayNetworkMeter.exe>"` appears; app starts at logon. Toggle off removes it. No admin prompt. |
| 10 | Apps tab → "Grant Access" (when ETW is denied and the user is not yet in Performance Log Users) | UAC prompt for PowerShell; after approval the script adds the user to "Performance Log Users" and grants the ETW provider; banner changes to "sign out and back in" (or "ready/retry"); app retries without restart when possible. |
| 11 | Settings → Import from Windhawk (or `TrayNetworkMeter.exe --import "<folder>"`) | Valid `history.dat` / `app_history.dat` copied byte-for-byte into the app data folder; invalid/missing ones reported in the result text; source folder untouched; existing stand-alone data overwritten only by the import. |
| 12 | First run with no stand-alone history and Windhawk files present | Prompt asks whether to import; "No" leaves the app empty; "Yes" imports; prompt does not return once answered. |
| 13 | Right-click tray fallback icon → Exit after hiding the pill | Process exits within ~1 s (flush of settings/history happens; `settings.dat`, `history.dat`, `app_history.dat` present and valid on disk); no leftover process. |
| 14 | Close the dashboard with Close / Esc; reopen | First open after hide rebuilds the back buffer and icons (one ~130 µs allocation, not visible); GDI count returns to the hidden level after closing. |

## Not done / out of scope

- No new features, no visual redesign, no settings-schema change.
- Windhawk mod behaviour other than the shared code is unchanged; the user still pastes the
  regenerated `tray-network-meter.wh.cpp` into Windhawk and recompiles manually.
- Phase 4 did not add an idle-period live capture script beyond the bench loop.
- `tray-network-meter.wh.o` in the repo root is a stale pre-existing artifact and was not
  regenerated by `build.ps1 -Dll` (the DLL goes to `C:\Users\Sid\AppData\Local\tnm_dev\out`).

## Ambiguities / design choices made (least-change option)

1. `UI.PillHidden` is not a schema key (store-only value).
2. `startEnabled` from the schema means "show pill at launch"; there is no separate
   hidden-at-start setting.
3. Colour presets were not added — hex text fields only.
4. First-run import prompt only appears when stand-alone history is absent and Windhawk files
   exist.
5. Storage fallback when `%LOCALAPPDATA%` is unavailable is `%TEMP%\TrayNetworkMeter`.
6. `install.ps1` installs `TrayNetworkMeter.exe` inside the data folder
   (`%LOCALAPPDATA%\TrayNetworkMeter\`); `uninstall.ps1` keeps data unless `-RemoveData`.
7. Autostart is written only by `install.ps1 -Autostart` or the in-app toggle.
8. Exit hand-off waits up to 15 s for the running instance (a sampling tick can take ~1 s).
9. `TNM_PROBE_GRANT_STATE` (test hook in `src\24_popup_dashboard.inc`) is compiled only when
   the probe defines it; it is not in the shipping binary's active path.
10. Phase 4 cache cadences: socket owner tables 2 s, service list + process snapshot 5 s.
11. Widget paint-skip key hashes settings/palette/spark/speeds/flags/size/family but not
    `live.ipv4`/`alias`/`description` — verified those strings are only read by the tooltip
    and Wi-Fi details, not by `BuildWidgetView`/`PaintWidget`.
12. `TopApp` view always paints (its countdown text is time-dependent and not in the key).
13. Popup back buffer is released on hide, so the first paint after each open reallocates
    it (~130 µs, not user-visible).

## Unverified / limits

- Real UAC elevation and the grant script executed from the exe were not run here (machine
  state must not be altered; `Sid` is already in Performance Log Users and the ETW session is
  running). Covered by unit tests of `DecideEtwGrantState`, `BuildEtwGrantScript`,
  `EscapePwshSingleQuoted`, `Base64EncodeUtf16`, and the rendered banner states.
- A genuinely access-denied ETW start in the stand-alone process was not reproduced live.
- Manual checklist items 1–14 were not all executed on a real desktop in this session; items
  verified by automation are the hand-off/single-instance smoke test, install/uninstall in a
  throwaway profile, live runs and probes listed above.
- `today` / `todayhour` probe images are clock-dependent; parity was checked back-to-back
  (diffPx = 0) rather than against a stored sheet.
- Animations/hover visuals were not judged by eye (pixel probes are static renders); the
  hover/press animation inputs are covered by key tests.
- The kernel-handle rise of 25 on first popup open (not GDI/USER, not per-open) was observed
  and left unchanged as pre-existing.
