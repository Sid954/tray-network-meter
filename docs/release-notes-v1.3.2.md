# Tray Network Meter v1.3.2 - settings cleanup and speed test fixes

A patch release that organizes the Settings page, adds author/GitHub links, fixes the
Speed tab controls while a test is running, and fixes update verification.

## Settings page

- **Reorganized into clear sections**, in a consistent order for both the standalone app and
  the Windhawk mod: Appearance, Animations, Dashboard, Taskbar pill, Pill placement, Tracking,
  Speed test, Data limits, Notifications, App updates, History & backup, Diagnostics,
  Startup / Windhawk, and About.
- Duplicate rows in the standalone app were merged (theme, font family and the monthly cap
  each appear once now). "Blocked adapters" moved under Data limits, and "Import Windows
  history" moved under History & backup.
- **New About section**: Author (opens the author's GitHub profile) and GitHub (opens the
  project page) at the bottom of Settings.

## Speed tab

- **Ping all no longer overlaps the Copy result button**: while a ping or test run is in
  progress, Cancel and Copy result sit side by side instead of on top of each other.
- **Finish notifications**: a short toast now appears when a speed test, Test all or Ping all
  finishes, including a distinct message when the run was canceled or some testers failed.

## Updater

- **Fixed "Could not verify the update · SHA-256 is unavailable"** on some Windows builds.
  SHA-256 verification now reads the digest length with the correct bcrypt property, so
  downloads can be verified and installed again.

## Download

| File | What it is |
| --- | --- |
| `TrayNetworkMeter-Setup-1.3.2.exe` | Windows installer (Inno Setup 6). Per-user, no administrator rights. |
| `TrayNetworkMeter-1.3.2-Portable.exe` | Portable self-extracting build. Data stays in `.\data` beside it. |
| `tray-network-meter.wh.cpp` | Windhawk mod source (same code, single file). |

## Upgrading from v1.3.1

Install `TrayNetworkMeter-Setup-1.3.2.exe` (or let the built-in updater do it) or run the new
portable exe. Settings, history and app usage are kept.

The builds are not code-signed (there is no free signing service available for this project),
so SmartScreen may still ask for *More info > Run anyway* the first time.
