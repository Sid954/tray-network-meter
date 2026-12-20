# Tray Network Meter v1.3.0 — a bigger update

Everything from the community wish list that could be done cleanly: safer updates, a pill you
can drag, backups, quieter notifications and a more useful Speed tab.

## Updates

- **Update files are verified** before they are installed: the updater downloads
  `SHA256SUMS.txt` with the release, checks the SHA-256 of the download and deletes it if the
  hash does not match.
- **“Update ready — restart now or later”**: the update is downloaded and checked first, then
  you decide. Settings › App updates shows the release notes, the latest version and when the
  last check ran, with a **Restart now** button.
- **Notification switch**: automatic update notifications can be turned off; the in-app
  update page still works.

## Metered connections and battery

- Optional **pause on metered connections** and **pause on battery** (Settings › Metered &
  battery). The pill shows the paused state and nothing is recorded while either applies.

## Caps and billing cycles

- **Billing cycle start day** (1st, 5th, 10th or 15th). The Monthly tab's cap card then counts
  your cycle instead of the calendar month, and the pace forecast follows the cycle.
- The forecast text now says when the cap will be reached at your current pace and how much
  per day keeps you under it.

## History safety and migration

- **Automatic rolling backup** of `history.dat` and `app_history.dat`. If a file is missing or
  damaged on startup, it is restored from its `.bak` copy automatically.
- **Back up to Downloads** — one click saves a timestamped archive of your history and app
  usage.
- **Restore last backup** puts both files back from their automatic backups.
- **Windhawk ⇄ standalone migration**: the standalone app can *Send history to Windhawk mod*
  and the Windhawk mod can *Import from tray app*, in both directions, without copying files
  by hand.

## Pill and dashboard

- **Drag the pill** left/right (and slightly up/down) to place it where you like; the position
  is saved. Double-click still resets it.
- **Auto-dim**: the pill fades to 58% when the mouse has not been over it for 0 / 5 / 15 /
  30 / 60 seconds (Settings › Appearance).
- **First-run card** on first launch explains the basics, and a **“What's using bandwidth?”**
  shortcut jumps straight to the top apps for the last hour.
- **F1 or the tray menu** opens a keyboard and mouse shortcut cheat sheet.

## Speed tab

- **Loaded latency**: while the download test is running, small probes measure the round-trip
  time under load, shown next to your idle ping and jitter.
- **Copy result** copies a plain-text summary of the latest results (download, upload, ping,
  jitter, loaded ping, tester) to the clipboard.

## Diagnostics and alerts

- **Per-alert notification switches** and **quiet hours** (a start/end time where desktop
  toasts stay silent).
- **Diagnostics**: one click copies a text report (version, edition, connection state,
  storage paths, update status). An optional diagnostics log can be enabled for
  troubleshooting.
- **Restore internet connection** in the tray menu when the data cap has blocked adapters —
  one click re-enables them.

## Download

| File | What it is |
| --- | --- |
| `TrayNetworkMeter-Setup-1.3.0.exe` | Windows installer (Inno Setup 6). Per-user, no administrator rights. |
| `TrayNetworkMeter-1.3.0-Portable.exe` | Portable self-extracting build. Data stays in `.\data` beside it. |
| `tray-network-meter.wh.cpp` | Windhawk mod source (same code, single file). |

## Upgrading from v1.2.x

Install `TrayNetworkMeter-Setup-1.3.0.exe` (or let the built-in updater do it) or run the new
portable exe. Settings, history and app usage are kept. The update to v1.3.0 is the first one
that uses the new SHA-256 check; from here on every update is verified before it is applied.

The builds are not code-signed (there is no free signing service available for this project),
so SmartScreen may still ask for *More info > Run anyway* the first time.
