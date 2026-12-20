# Tray Network Meter v1.2.0 — built-in updates

Tray Network Meter now keeps itself up to date: it checks GitHub for a new release about
once a day and installs it automatically — for the installed app, the portable build and
the Windhawk mod.

## Highlights

- **Built-in updater** — a background check against the latest GitHub release, with the
  asset that matches this edition:
  - **Installed app**: downloads `TrayNetworkMeter-Setup-<ver>.exe` and runs it silently in
    place (same per-user location, settings and history untouched), then restarts on the
    new version.
  - **Portable**: downloads `TrayNetworkMeter-<ver>-Portable.exe`, swaps the launcher when
    its path is writable, re-extracts the program files next to it and restarts, keeping
    `.\data`.
  - **Windhawk mod**: downloads the new `tray-network-meter.wh.cpp` into
    `%LOCALAPPDATA%\TrayNetworkMeter\update\` and shows a notification with the folder;
    Windhawk's installed mod source is never modified — paste the file into Windhawk and
    recompile.
- **Automatic updates switch** — new schema setting `Updates.AutoUpdate` (on by default).
  Turn it off to only check manually. In the standalone app: **Settings > App updates >
  Automatic updates**. In the Windhawk mod, change it in Windhawk's mod settings.
- **Check for updates** — **Settings > App updates** now shows the current version, one
  click runs a check immediately, live status while checking/downloading/installing, and
  the result (up to date, update ready, or the error). For the mod, a ready update offers
  *Show update file* to open the folder with the downloaded source.
- **Notifications** — update results for manual checks appear as in-app toasts; automatic
  results and errors use a desktop notification. The last check time and latest/ready
  version are remembered, so the daily check does not repeat after a restart.

## Download

| File | What it is |
| --- | --- |
| `TrayNetworkMeter-Setup-1.2.0.exe` | Windows installer (Inno Setup 6). Per-user, no administrator rights. |
| `TrayNetworkMeter-1.2.0-Portable.exe` | Portable self-extracting build. Data stays in `.\data` beside it. |
| `tray-network-meter.wh.cpp` | Windhawk mod source (same code, single file). |

The builds are not code-signed, so SmartScreen may ask for **More info > Run anyway** the
first time.

## Upgrading from v1.1.0

Install `TrayNetworkMeter-Setup-1.2.0.exe` (or run the new portable exe). Settings,
history and app usage are kept. From v1.2.0 on, the app updates itself.

## Notes

- **Updates** in Settings still controls the refresh interval; the new **App updates**
  section right below it holds the updater controls.
- Update checks and downloads contact `api.github.com` and GitHub release assets only; no
  account or telemetry. Turn *Automatic updates* off to stop background checks.
- If a silent update cannot be applied (for example a portable copy in a read-only
  folder), the app stays on its current version, says so, and leaves the downloaded file
  in the update folder.
