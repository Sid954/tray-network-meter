<h1 align="center">
  <img src="docs/images/logo.png" width="96" alt="Tray Network Meter logo"><br>
  Tray Network Meter
</h1>

<p align="center">
  Live download and upload speed beside the Windows system tray, with a modern dashboard for
  today's graph, per-app usage, daily history, monthly totals, data caps and speed tests.
</p>

<p align="center">
  <a href="../../releases/latest"><img src="https://img.shields.io/github/v/release/Sid954/tray-network-meter?style=flat-square&color=E5A84B" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/platform-Windows%2010%20%7C%2011%20(x64)-161A1D?style=flat-square" alt="Windows 10/11 x64">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-161A1D?style=flat-square" alt="MIT License"></a>
</p>

<p align="center">
  <img src="docs/images/widget.png" width="305" alt="Taskbar pill showing download and upload speed with a live 30-second graph">
</p>

---

## Features

- **Taskbar pill** — live download and upload speed next to the system tray, in six views
  (values + graph, values only, two lines + graph, two lines, graph only, top app), with a
  real-time 30-second graph and a hover tooltip that includes your Wi-Fi details.
- **Dashboard** — five tabs:

  | Tab | What it shows |
  | --- | --- |
  | **Today** | Live speeds, today's total, throughput graph (60 s / 60 min / 24 h) and top apps today. |
  | **Apps** | Which apps and Windows services are using your connection, with icons and Live / 1H / Today / 30D timeframes. |
  | **Daily** | Day-by-day history (7D / 30D / 90D / All) with a 24-hour graph for each day. |
  | **Monthly** | Monthly totals, daily average, 12-month chart and optional data cap bar. |
  | **Speed** | Built-in download / upload / ping test, regional ping sweep and test history. |

- **Per-app controls** — right-click any app to inspect it, end the task or block it with a Windows Firewall rule.
- **Data caps** — monthly limits (or a billing cycle starting on the 1st, 5th, 10th or 15th) with warning toasts, a pace forecast and an optional "cut internet" action; **Restore internet connection** in the tray menu re-enables blocked adapters in one click.
- **Pill placement** — drag the pill to move it, or let it auto-dim when idle; F1 shows all shortcuts.
- **Metered & battery** — optionally pause tracking on metered connections or on battery.
- **History backups** — rolling automatic backups with restore-on-corrupt, one-click backup to Downloads, and two-way history migration between the standalone app and the Windhawk mod.
- **Themes** — Pitch Black (dark) and Coffee White (light), per-monitor DPI aware, crisp on any display.
- **CSV export** of your history.
- **Built-in updates** — checks GitHub for a new release, verifies the download's SHA-256 and updates the app automatically (can be turned off); release notes and a restart prompt in Settings.
- **Diagnostics & quiet hours** — copy a diagnostics report, optional diagnostics log, per-alert notification switches and quiet hours.

---

## Screenshots

**Today** (Pitch Black):

![Today tab, dark theme](docs/images/tab-today.png)

**Today** (Coffee White):

![Today tab, light theme](docs/images/tab-today-light.png)

| Apps | Daily |
| --- | --- |
| ![Apps tab](docs/images/tab-apps.png) | ![Daily tab](docs/images/tab-daily.png) |
| **Monthly** | **Settings** |
| ![Monthly tab](docs/images/tab-monthly.png) | ![Settings page](docs/images/tab-settings.png) |

*Screenshots are rendered by the test probes with sample data.*

---

## Standalone app or Windhawk mod?

Both use the same pill, dashboard and settings. Pick one:

| | Standalone app | Windhawk mod |
| --- | --- | --- |
| **Needs** | Nothing else | [Windhawk](https://windhawk.net/) installed |
| **Runs as** | Its own tray app | Inside the Windows taskbar via Windhawk |
| **Install** | Run the Setup exe (or the portable exe) | Paste `tray-network-meter.wh.cpp` into Windhawk and compile |

Each keeps its own history. You can move history between them: **Settings > History & backup** has *Send history to Windhawk mod* in the standalone app and *Import from tray app* in the Windhawk mod.

---

## Install

Download from the [Releases](../../releases/latest) page. The builds are not code-signed, so SmartScreen may ask for **More info > Run anyway** the first time.

### Installer (recommended)

1. Download **`TrayNetworkMeter-Setup-1.3.2.exe`** and run it.
2. Choose *Start with Windows* and *Desktop shortcut* if you want them (both on by default) and click **Install**.

No administrator rights needed. Uninstall from **Settings > Apps**.

### Portable

Download **`TrayNetworkMeter-1.3.2-Portable.exe`**, put it in any folder you can write to (or a USB drive) and run it. It extracts next to itself and keeps your settings and history in `.\data` beside the exe, so you can move the folder anywhere.

### Windhawk mod

1. Install [Windhawk](https://windhawk.net/).
2. Open **Create new mod**, replace the **Source** with **`tray-network-meter.wh.cpp`** and click **Compile mod**.

---

## Using the app

| Pill action | Result |
| --- | --- |
| Left-click | Open or close the dashboard |
| Right-click | Views, Pause / Resume, Reset dashboard position, Hide, Exit |
| Mouse wheel / middle-click | Switch pill view |
| Long press (~0.6 s) | Pause / resume tracking |
| Hover | Speeds, adapter, Wi-Fi details, today's total, top app |

- Drag the pill to move it, and drag the dashboard to move it; double-click the pill to reset its position and size.
- Press **F1** (or right-click the pill) for the keyboard and mouse shortcut sheet.
- The Speed tab shows **loaded latency** (ping measured while the download test saturates the link) and has a **Copy result** button.
- The **Apps** tab uses Windows' network ETW provider. If your account doesn't have access, the tab offers a one-click **Grant Access** button (asks for administrator approval once, then sign out and back in).
- Data cap alerts appear as Windows toast notifications.

### Updates

The app checks GitHub for a new release about once a day, verifies the download against the release's `SHA256SUMS.txt` and updates itself:

- **Installer / portable** — downloads and verifies the new build, then offers **Restart now** or **Later**; your data is kept.
- **Windhawk mod** — downloads the new `tray-network-meter.wh.cpp` and shows a notification with where it was saved; paste it into Windhawk and recompile.

**Settings > App updates** has **Check for updates**, an **Automatic updates** switch, the release notes and when the last check ran. For the Windhawk mod, change *Automatic updates* in Windhawk's mod settings.

---

## Data & privacy

- No telemetry, no accounts, no cloud. Nothing leaves your PC except the speed-test traffic to the public test servers listed in the Speed tab and update checks/downloads from GitHub (automatic updates can be turned off).
- Settings and history live in `%LOCALAPPDATA%\TrayNetworkMeter\` (or `.\data` for the portable build).
- Uninstalling keeps your data. Delete that folder yourself to remove it.
- The Windhawk mod stores its files in Windhawk's own mod storage.

---

## Build from source

Requires Windows 10/11 x64, PowerShell 5.1+, [Windhawk](https://windhawk.net/) (its bundled clang is the compiler) and [Inno Setup 6](https://jrsoftware.org/isdl.php) for the installer. Output goes to `dist\`.

```powershell
.\build.ps1                    # src\*.inc -> tray-network-meter.wh.cpp (Windhawk mod source)
.\build_standalone.ps1         # -> dist\TrayNetworkMeter.exe
.\packaging\make_portable.ps1  # -> dist\TrayNetworkMeter-1.3.2-Portable.exe
.\installer\make_installer.ps1 # -> dist\TrayNetworkMeter-Setup-1.3.2.exe
.\release.ps1 -Publish         # build all three and publish a GitHub release (needs gh auth login)
```

Never edit `tray-network-meter.wh.cpp` by hand; edit `src\*.inc` and rebuild. Tests live in `tests\` (`.\tests\build_tests.ps1 -Name tnm_test -Run`, `-Name tnm_sa_test -Run`).

---

## License

[MIT](LICENSE) © 2026 Sid. Bundled fonts: Instrument Sans and JetBrains Mono (SIL Open Font License 1.1).
