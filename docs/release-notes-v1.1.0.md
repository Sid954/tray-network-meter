# Tray Network Meter v1.1.0 — first standalone build

Live network speed beside the Windows 11 system tray, with a GDI+ dashboard — now as a
standalone app (`TrayNetworkMeter.exe`) that shares its source with the Windhawk mod.

## Highlights

- **Taskbar pill**: real-time download/upload speed in six views (values + 30 s graph,
  values only, two lines ± graph, graph only, top app), hover/press feedback, click to open
  the dashboard, right-click menu, wheel/middle-click to switch views.
- **Dashboard** (five tabs): **Today** (throughput graph, ranges, hourly breakdown, per-app
  hover), **Apps** (live per-app and Windows service usage with an inspector graph),
  **Daily**, **Monthly** (data-cap budget and alerts), **Speed** (built-in speed test,
  ping testers, history) plus CSV export and a full **Settings** page.
- **Themes**: Pitch Black and Coffee White, per-monitor DPI aware, configurable fonts,
  colours, size, placement and refresh interval.
- **Standalone host**: single instance (a second launch opens the dashboard), coexistence
  warning when the Windhawk pill is active, tray fallback icon as the way in/out, run at
  Windows sign-in, a real Windows installer (per-user, no admin), a portable self-extracting
  exe that keeps its data in `.\data`, desktop and Start Menu shortcuts, an entry in
  Settings > Apps, and explicit import of Windhawk history (`history.dat` /
  `app_history.dat` keep their formats).
- **ETW access**: when Windows denies the ETW session, the Apps tab offers a one-click
  helper that adds the user to *Performance Log Users* and grants the provider.
- **Resources**: per-source caches for socket owners, services and processes; shared
  widget fonts/probe surface with a paint-skip key for unchanged frames; reused popup back
  buffer released on hide. Measured: 1.65 % → 1.14 % of one core over 90 s idle; sampler
  thread 0.78 % → 0.28 %; idle pill paint ~380 µs → ~10 µs.

## Download

| File | What it is |
| --- | --- |
| `TrayNetworkMeter-Setup-1.1.0.exe` | Windows installer (Inno Setup 6). Per-user, no administrator rights. |
| `TrayNetworkMeter-1.1.0-Portable.exe` | Portable self-extracting build. Data stays in `.\data` beside it. |
| `tray-network-meter.wh.cpp` | Windhawk mod source (same code, single file). |

The builds are not code-signed, so SmartScreen may ask for **More info > Run anyway** the
first time.

## Install (standalone)

Run **`TrayNetworkMeter-Setup-1.1.0.exe`** and click Install. Setup offers two options, both
on by default: *Start Tray Network Meter when I sign in to Windows* and *Create a desktop
shortcut*. A Start Menu shortcut is always created.

- Installs `TrayNetworkMeter.exe` and `LICENSE` to
  `%LOCALAPPDATA%\Programs\TrayNetworkMeter\`.
- Writes the `TrayNetworkMeter` value in `HKCU\Software\Microsoft\Windows\CurrentVersion\Run`
  when *Start with Windows* is selected.
- Registers **Tray Network Meter** under Settings > Apps with its icon, version and
  uninstaller.
- If an older copy is running, Setup asks it to exit cleanly first. Upgrades keep your data.
- Data lives in `%LOCALAPPDATA%\TrayNetworkMeter\` (override with `TNM_STORAGE_PATH`) and is
  never touched by Setup, upgrades or uninstall.

Uninstall from **Settings > Apps** (or run `unins000.exe` in the install folder). The
uninstaller removes the program files, shortcuts, the `Run` value and the Settings > Apps
entry; delete `%LOCALAPPDATA%\TrayNetworkMeter\` yourself to also remove history and
settings.

Portable: run **`TrayNetworkMeter-1.1.0-Portable.exe`** in any writable folder. It extracts
`TrayNetworkMeter.exe`, `LICENSE.txt`, `README.txt` and a `portable` marker into a folder
named after the exe next to itself and launches the app; settings and history are stored in
`.\data` beside the exe, so the folder can be moved anywhere. Running it again asks a
running copy from that folder to exit, updates the program files in place, leaves `.\data`
alone and starts the app again.

To import existing Windhawk history: Settings > Startup & data > *Import history from
Windhawk*, or
`TrayNetworkMeter.exe --import "C:\ProgramData\Windhawk\Engine\ModsWritable\mod-storage\local@tray-network-meter"`.

## Windhawk mod

The same source still builds the Windhawk mod: paste `tray-network-meter.wh.cpp` (attached)
into Windhawk > Tray Network Meter > source and recompile. The `// ==WindhawkModSettings==`
schema is unchanged, so existing settings carry over.

## Verified for this build

- Mod harness: 2825 checks, 0 failed (3 runs); standalone shim suite: 353 checks, 0 failed
  (3 runs); both compile with zero warnings.
- Mod DLL build: `err bytes=0`. Standalone build: `warnings=0 errors=0`.
- Probe renders of every tab, dark and light: pixel-identical to the pre-optimisation build.
- Setup tested end-to-end: default install (Run value, both shortcuts, Settings > Apps entry,
  launch), opt-out tasks, reinstall over a running copy (exits cleanly first), silent
  uninstall (removes program files, shortcuts, Run value and entry; keeps data).
- Portable exe tested: extracts beside itself, writes the marker, app stores data in
  `.\data`, real `%LOCALAPPDATA%\TrayNetworkMeter` untouched; re-run keeps data.

## Known limits

- Windows only (x64). The built-in speed test needs outbound HTTP.
- Per-app live rates need the ETW session; without it the Apps tab shows the grant banner.
- The Windhawk mod and the standalone app each keep their own history; importing copies the
  files at that moment.
