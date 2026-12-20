# Generates winget-pkgs manifest YAML for a published release into dist\winget\.
#   .\packaging\winget\make_winget.ps1                 # uses dist\TrayNetworkMeter-Setup-<ver>.exe
# The three files (version / installer / defaultLocale) are ready to drop into a
# microsoft/winget-pkgs pull request under manifests\s\Sid\TrayNetworkMeter\<ver>\.
param(
    [string]$Version = "1.3.1",
    [string]$Setup = "",
    [string]$OutDir = "",
    [string]$Repo = "Sid954/tray-network-meter"
)
$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $Setup) { $Setup = Join-Path $root "dist\TrayNetworkMeter-Setup-$Version.exe" }
if (-not (Test-Path -LiteralPath $Setup)) { throw "Setup exe not found: $Setup" }
if (-not $OutDir) { $OutDir = Join-Path $root "dist\winget" }
if (!(Test-Path -LiteralPath $OutDir)) { New-Item -ItemType Directory -Path $OutDir -Force | Out-Null }
$sha = (Get-FileHash -Algorithm SHA256 -LiteralPath $Setup).Hash.ToLower()
$url = "https://github.com/$Repo/releases/download/v$Version/TrayNetworkMeter-Setup-$Version.exe"
$utf8 = New-Object System.Text.UTF8Encoding($false)

$versionYml = @"
# yaml-language-server: `$schema=https://aka.ms/winget-manifest.version.1.6.0.schema.json
PackageIdentifier: Sid.TrayNetworkMeter
PackageVersion: $Version
DefaultLocale: en-US
ManifestType: version
ManifestVersion: 1.6.0
"@
$installerYml = @"
# yaml-language-server: `$schema=https://aka.ms/winget-manifest.installer.1.6.0.schema.json
PackageIdentifier: Sid.TrayNetworkMeter
PackageVersion: $Version
InstallerType: inno
Scope: user
InstallModes:
  - interactive
  - silent
  - silentWithProgress
InstallerSwitches:
  Silent: /VERYSILENT /NORESTART
  SilentWithProgress: /SILENT /NORESTART
UpgradeBehavior: install
ReleaseDate: $(Get-Date -Format 'yyyy-MM-dd')
Installers:
  - Architecture: x64
    InstallerUrl: $url
    InstallerSha256: $sha
ManifestType: installer
ManifestVersion: 1.6.0
"@
$localeYml = @"
# yaml-language-server: `$schema=https://aka.ms/winget-manifest.defaultLocale.1.6.0.schema.json
PackageIdentifier: Sid.TrayNetworkMeter
PackageVersion: $Version
PackageLocale: en-US
Publisher: Sid
PublisherUrl: https://github.com/$Repo
PublisherSupportUrl: https://github.com/$Repo/issues
PackageName: Tray Network Meter
PackageUrl: https://github.com/$Repo
License: MIT
LicenseUrl: https://github.com/$Repo/blob/main/LICENSE
ShortDescription: Live download and upload speed beside the Windows system tray, with per-app usage, history, data caps and a speed test.
Tags:
  - network
  - speedtest
  - bandwidth
  - tray
  - system-tray
ManifestType: defaultLocale
ManifestVersion: 1.6.0
"@
[System.IO.File]::WriteAllText((Join-Path $OutDir "Sid.TrayNetworkMeter.version.yaml"), $versionYml, $utf8)
[System.IO.File]::WriteAllText((Join-Path $OutDir "Sid.TrayNetworkMeter.installer.yaml"), $installerYml, $utf8)
[System.IO.File]::WriteAllText((Join-Path $OutDir "Sid.TrayNetworkMeter.defaultLocale.yaml"), $localeYml, $utf8)
Write-Host "winget manifests -> $OutDir (sha256 $sha)"
