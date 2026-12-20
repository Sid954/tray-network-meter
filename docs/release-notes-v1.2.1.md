# Tray Network Meter v1.2.1 — update check fix

Fixes **"Could not check for updates · update server returned 403"** on v1.2.0.

## What was wrong

The updater asked the GitHub REST API for the latest release. GitHub limits anonymous API
requests to 60 per hour per IP address; on shared or busy networks that quota is easily
used up, and GitHub replies `403 Forbidden` until the hour resets.

## Fix

- The update check now reads the normal release page redirect
  (`github.com/Sid954/tray-network-meter/releases/latest` → `/releases/tag/<version>`), which
  is not subject to the API rate limit, and downloads the release file from its direct
  `releases/download/<tag>/<file>` address.
- The GitHub API is only a fallback when the redirect cannot be read, and its error message
  now says when GitHub is rate-limiting the network instead of a bare "403".

## Download

| File | What it is |
| --- | --- |
| `TrayNetworkMeter-Setup-1.2.1.exe` | Windows installer (Inno Setup 6). Per-user, no administrator rights. |
| `TrayNetworkMeter-1.2.1-Portable.exe` | Portable self-extracting build. Data stays in `.\data` beside it. |
| `tray-network-meter.wh.cpp` | Windhawk mod source (same code, single file). |

## Upgrading from v1.2.0

The v1.2.0 updater is affected by this bug, so install `TrayNetworkMeter-Setup-1.2.1.exe`
(or run the new portable exe) once by hand. Settings, history and app usage are kept. From
v1.2.1 on, *Check for updates* and automatic updates work as intended.
