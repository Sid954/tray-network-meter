# Tray Network Meter v1.3.1 - fixes and a new welcome page

A patch release that fixes the v1.3.0 regressions and redesigns the first-run welcome card
and the F1 shortcut sheet.

## Welcome & shortcut overlays

- **Redesigned full-window pages**: the first-run welcome card and the F1 shortcut sheet now
  use the whole dashboard window instead of a small card in the middle. Dark and light themes
  both match the dashboard, and the text wraps cleanly at the minimum window size and at
  150% text scale.
- The welcome page presents six feature cards (Live pill, Today, Apps & history, Speed test,
  Move it, Shortcuts) with stroke icons; the shortcut sheet groups keyboard shortcuts and
  pill/mouse gestures side by side with keycap chips.

## Pill and tray icon

- **Drag the pill** and it now stays where you let go. Releasing the mouse used to reset the
  drag offset before it was saved, snapping the pill back to its old spot.
- **Double-click the pill** resets the pill offset, dashboard position and dashboard size in
  one go. The dashboard no longer closes; it stays open with a "Default layout restored"
  toast. A single click while the dashboard is open still closes it, without flickering shut
  when you double-click.
- **Tray icon while the pill is hidden**: a single click on the tray icon now reliably opens
  the dashboard, and double-clicking the tray icon restores the hidden pill to the taskbar
  and opens the dashboard.

## Dashboard

- **Drag the dashboard anywhere**: grab the header band (the area around the title and
  between the controls) and move the window to any position. The dragged position is saved
  and restored next time; double-clicking the pill (or Reset placement) docks it back near
  the pill.

## Download

| File | What it is |
| --- | --- |
| `TrayNetworkMeter-Setup-1.3.1.exe` | Windows installer (Inno Setup 6). Per-user, no administrator rights. |
| `TrayNetworkMeter-1.3.1-Portable.exe` | Portable self-extracting build. Data stays in `.\data` beside it. |
| `tray-network-meter.wh.cpp` | Windhawk mod source (same code, single file). |

## Upgrading from v1.3.0

Install `TrayNetworkMeter-Setup-1.3.1.exe` (or let the built-in updater do it) or run the new
portable exe. Settings, history and app usage are kept.

The builds are not code-signed (there is no free signing service available for this project),
so SmartScreen may still ask for *More info > Run anyway* the first time.
