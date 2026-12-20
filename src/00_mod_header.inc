// ==WindhawkMod==
// @id              tray-network-meter
// @name            Tray Network Meter
// @description     Live download/upload speed beside the system tray, with a modern dashboard for today's graph, per-app & service usage, daily history, monthly breakdown, data cap and CSV export.
// @version         1.2.0
// @author          Sid
// @include         explorer.exe
// @architecture    x86-64
// @compilerOptions -lgdiplus -lgdi32 -luser32 -lole32 -lshell32 -lcomctl32 -ldwmapi -liphlpapi -lws2_32 -lshlwapi -luuid -ladvapi32 -lnetapi32 -lwinhttp
// @license         MIT
// ==/WindhawkMod==

// ==WindhawkModReadme==
/*
# Tray Network Meter

A live network meter beside the Windows 11 system tray with a Pitch Black and
Coffee White dashboard, real-time sparklines, and Task Manager-style per-app &
Windows service network monitoring.

## Widget

- Redesigned obsidian / coffee-cream capsule pill with balanced tabular spacing,
  subtle dot separator, micro live-activity bar, and smooth hover/press states.
- Six views, picked by you: **Values + graph** (default: download and upload with
  the last 30 seconds drawn as a quiet graph behind them), **Values only**, **Two
  lines + graph**, **Two lines**, **Graph only** and **Top app** (the busiest app
  right now with its live rate). Middle-click or the mouse wheel cycles the views;
  the right-click menu and Settings > Widget list them all. The pill never changes
  its view on its own.
- Embedded as a real child of the taskbar (`Shell_TrayWnd`) instead of a floating
  topmost overlay, so it no longer slips behind the taskbar, disappears when the
  tray flyout opens, or lags at startup. It re-attaches automatically if Explorer
  restarts, and falls back to the overlay if the taskbar is unavailable.
- Fixed-width speed fields: changing speeds or units never resize the pill, so it
  stays perfectly still instead of drifting left and right.
- Only these states take over the pill while they apply:
  - **No internet:** when no adapter is up the pill turns to a red-tinted
    "No internet" status with a crossed-out ring.
  - **Speed test running:** while a speed test runs the pill shows a spinner,
    a status label and a progress bar along the bottom. *Test all* shows
    `Testing 3/10` while the testers run and `Pinging 4/26` for the region sweep
    (count only, never a live Mbps figure). A single test shows the phase name
    (Ping / Warm-up / Download / Upload) with the live rate in Mbps.
  - **Test-finished flash:** after *Test all* finishes the pill briefly shows the
    result (`↓ 120 Mbps  ↑ 12 Mbps`) and then returns to your chosen view. Clicking
    the pill during that flash opens the dashboard on the Speed tab.
  - **Paused:** a pause glyph in front of the numbers.
- **Active traffic:** the direction arrow that is flowing pulses gently and the
  activity bar brightens and resizes with throughput. The graph views draw the
  last 30 seconds of throughput from real samples (a flat line when nothing moved).
- **Gestures:** wheel over the pill cycles the view, middle-click cycles it too,
  a long press (about 0.6 s) toggles pause tracking, left-click opens the dashboard,
  right-click opens the menu (with all six views listed).
- Double-click the pill to reset the dashboard position and size to the default
  docked spot. The dashboard also remembers where you dragged it and opens there
  again next time (as long as that spot is still on a monitor).
- Custom themed layered hover tooltip with live speeds, adapter, Wi-Fi details
  (SSID, band, link speed, signal quality, tinted amber/red when the signal is
  weak, from the Windows WLAN API; can be switched off in Settings > Widget),
  today total, the top bandwidth-using app right now, and a tiny resource readout
  (`Mod: X MB · Y% CPU`).

## Dashboard (left-click)

- **Flat header and footer:** a 56px header holds the "Network Meter" wordmark,
  underline tabs (Today / Apps / Daily / Monthly / Speed) and two icon buttons:
  Pause and Settings. The window's own title bar closes the dashboard. A 56px
  footer holds the adapter selector on the left and "Reset today" (red text) and
  "Export CSV" on the right.
- **Pin on top and Theme** live in Settings > Dashboard. Pinning keeps the
  dashboard open on top so it no longer auto-closes when you click another
  window; unpin it, press Esc, close it, or click the tray widget. The pinned
  state and the last open tab are remembered across restarts. Theme cycles
  Pitch Black, Coffee White and Follow Windows.
- **Data cap alert:** when the monthly cap reaches the warning threshold or is
  exceeded, a toast notification appears (and waits for you if the dashboard is
  closed). Alerts fire once per threshold per month.
- **Today (redesigned home screen):** a flat dark layout on the design tokens —
  no filled cards, just 1px hairlines and monospaced numbers. A three-column hero
  shows live download, live upload and "Used today" with one 4px download/upload
  split bar. Below it is a flat throughput graph (196px, three gridlines, solid
  lines, 10% receive fill, 60 s / 60 min / 24 h text tabs). The "Top apps today"
  table has 48px rows, no icons, right-aligned numbers and a 4px share bar, with
  a "By app" / "By hour" switch. Instrument Sans (UI) and JetBrains Mono (numbers)
  are used when installed; otherwise the default UI font and Cascadia Mono.
- **Apps:** Task Manager-style combined list of active apps and Windows services
  (`svchost` services resolved by service name) with real app icons, filter pills
  (`All` / `Apps` / `Services`), timeframe pills (`Live` / `This Hour` / `Today` / `30 Days`),
  and an inline App Hourly Inspector graph when clicking any app.
- **App right-click menu:** right-click any app row in Today > Top Apps, Apps, Daily > Apps
  or Monthly > Top Apps for: Inspect details, Copy name, Copy file path, Open file
  location, End task (Stop service for a Windows service), and Block connection /
  Unblock connection (an outbound Windows Firewall rule for the app's executable,
  added or removed with one elevation prompt; blocked rows show a "Blocked" tag).
- **Daily:** 7D / 30D / 90D / All ranges, 24-hour graph, and toggleable Daily
  History / Top Apps on Selected Day view.
- **Monthly:** monthly summary, projection, optional cap bar, interactive
  12-month stacked chart, and toggleable Monthly History / Top Apps. Top Apps has
  a month navigator (`<` Month Year `>`) to browse per-app usage for any month
  back to the earliest recorded one. Per-app rows exist only for days the mod
  recorded live (app history is kept for 400 days); days imported from Windows
  count toward the monthly totals and chart but not the per-app list.
- **Speed tests:** *Test all* keeps the stored tester results and only measures the
  testers that need it: a tester whose saved result is newer than 20 minutes is
  skipped, as is one that is still in a rate-limit cooldown, so a sweep no longer
  re-hits every server (fewer HTTP 429s) and no row goes blank when one is limited.
  A completed run replaces that tester's result; failed or limited runs leave the
  earlier result in place. Ctrl+click *Test all* forces a full retest and drops the
  old results first. Single-tester runs and *Ping all* keep the other saved results.
- **Hide widget:** the right-click menu's *Hide widget* only hides the pill until
  the widget restarts or settings are applied: applying any settings in Windhawk
  with *Start widget* on (or restarting Explorer) brings it back. A rebuilt mod
  also hands over from the old pill process automatically, so a new build shows
  up without restarting Explorer.
- **Dashboard placement:** drag the dashboard by its title bar or edges and it
  reopens where you left it; resize it and that size is remembered too.
  Double-click the tray pill (or use *Reset dashboard position & size* in the
  right-click menu) to go back to the default docked size and position.

## Settings page

The in-dashboard Settings tab (gear icon) has Display, Animation, Widget,
Dashboard, Updates, Speed test, Data limits, Network and Windhawk sections. The
Widget section holds the widget view choice and the Wi-Fi tooltip switch;
"Reset look & animation" also restores those widget defaults (view = Values + graph).

## Notes and limits

- The widget does not run background reachability probes; "No internet" is shown
  only when Windows reports no adapter is up.
- Wi-Fi details come from the Windows WLAN API; on some systems Windows requires
  location access for Wi-Fi details to be readable, otherwise the line is omitted.
- Per-app history is recorded live only; per-app rows for past months exist only
  for days the mod actually ran (Windows history import fills totals, not apps).
- The speed test uses real transfers to public test servers; a server rate-limit
  (HTTP 429) is shown as a cooldown note instead of a result.

## Per-App Data & Permissions

- Real-time per-app & per-service TCP/UDP byte tracking uses Windows Kernel
  Network ETW (`Microsoft-Windows-Kernel-Network`). Enabling that provider
  requires permission Windows grants only to Administrators / services by
  default, so the app also needs membership in the `Performance Log Users`
  group.
- If your account does not yet have ETW access, the Apps tab still lists all
  live networked apps, Windows services, and active TCP/UDP connections, and
  offers a one-click **Grant Access** button. It asks for administrator
  approval once, adds your user to `Performance Log Users`, and grants that
  group permission to enable the provider. If the group membership is new, the
  banner asks you to sign out and back in; after that per-app byte tracking
  starts automatically without any further prompts.
*/
// ==/WindhawkModReadme==

// ==WindhawkModSettings==
/*
- Placement:
  - Position: beforeTray
    $name: Position
    $options:
    - beforeTray: Left of the tray icons
    - afterTray: Right of the tray (when there is room)
  - Gap: 10
    $name: Gap from tray (px)
  - OffsetX: 0
    $name: Horizontal nudge (px)
  - OffsetY: 0
    $name: Vertical nudge (px)
  $name: Placement
- Widget:
  - Layout: oneLine
    $name: Layout
    $options:
    - oneLine: One line
    - stacked: Two lines
  - ShowDownload: 1
    $name: Show download speed
  - ShowUpload: 1
    $name: Show upload speed
  - SpeedUnit: bytes
    $name: Speed unit
    $options:
    - bytes: Bytes per second (KB/s, MB/s)
    - bits: Bits per second (Kbps, Mbps)
  - BinaryUnits: 1
    $name: Use 1024-based byte units
  - Decimals: -1
    $name: Decimal places (-1 = automatic)
  - ShowArrows: 1
    $name: Show download/upload arrows
  - UpdateInterval: 1000
    $name: Update interval (ms)
  - FontSize: 12
    $name: Font size (px)
  - PaddingX: 10
    $name: Horizontal padding (px)
  - PaddingY: 4
    $name: Vertical padding (px)
  - CornerRadius: 9
    $name: Corner radius (px)
  - BackgroundOpacity: 78
    $name: Pill background opacity (0-100)
    $description: 0 draws no background pill at rest (reveals softly on hover).
  $name: Widget
- Appearance:
  - Theme: auto
    $name: Theme
    $options:
    - auto: Follow Windows taskbar theme
    - dark: Pitch Black
    - light: Coffee White
  - FontFamily: ""
    $name: Font family
  - TextColor: ""
    $name: Text colour (RRGGBB, empty = theme)
  - DownloadColor: ""
    $name: Download colour (RRGGBB, empty = theme)
  - UploadColor: ""
    $name: Upload colour (RRGGBB, empty = theme)
  $name: Appearance
- Network:
  - AdapterMode: auto
    $name: Adapter selection
    $options:
    - auto: Automatic (internet adapter)
    - specific: Specific adapter (name contains)
    - all: All connected physical adapters combined (a VPN/virtual adapter is only
           counted when no physical adapter is connected, so VPN traffic is not
           counted twice)
  - AdapterName: ""
    $name: Adapter name contains
  - ExcludeVirtual: 1
    $name: Prefer physical adapters
  $name: Network
- History:
  - MonthlyCapGB: 0
    $name: Monthly data cap (GB, 0 = off)
  - CapWarnPercent: 80
    $name: Cap warning threshold (%)
  $name: History
- Behavior:
  - HideFullscreen: 1
    $name: Hide in fullscreen apps
  - ShowTooltip: 1
    $name: Show tooltip on hover
  - StartEnabled: 1
    $name: Start enabled
  $name: Behavior
- Updates:
  - AutoUpdate: 1
    $name: Automatic updates
    $description: Check GitHub for a new release about once a day and install it automatically (the Windhawk mod saves the new source and shows where it is).
  $name: Updates
*/
// ==/WindhawkModSettings==

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-W#warnings"
#include <winsock2.h>
#pragma clang diagnostic pop
#include <ws2ipdef.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <evntrace.h>
#include <evntcons.h>
#include <iphlpapi.h>
#include <netioapi.h>
#include <tlhelp32.h>
#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shlobj.h>
#include <lm.h>
#include <psapi.h>
#include <windowsx.h>
#include <winhttp.h>
#include <wlanapi.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <vector>

using namespace Gdiplus;

