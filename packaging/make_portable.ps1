# Builds the portable self-extracting TrayNetworkMeter-<version>-Portable.exe.
#
#   .\packaging\make_portable.ps1                       uses dist\TrayNetworkMeter.exe
#   .\packaging\make_portable.ps1 -Exe <path> -Out <path>
#
# The launcher (portable_stub.cpp) carries TrayNetworkMeter.exe, LICENSE and README.txt as
# embedded resources plus the app icon/version info. Run, it extracts to
# "<own folder>\<own name>\" next to itself, writes the "portable" marker (data goes to
# .\data) and starts the app. Needs Windhawk's clang (same toolchain as the standalone build).
param(
    [string]$Exe = "",
    [string]$Version = "1.3.1",
    [string]$Out = "",
    [string]$Compiler = 'C:\Program Files\Windhawk\Compiler\bin\clang++.exe'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $root "dist\TrayNetworkMeter.exe" }
if (-not $Out) { $Out = Join-Path $root "dist\TrayNetworkMeter-$Version-Portable.exe" }
if (-not (Test-Path -LiteralPath $Exe)) { throw "Built exe not found: $Exe (run .\build_standalone.ps1 first)" }
$clang = $Compiler
$inc = Join-Path (Split-Path -Parent $Compiler) 'include'
if (!(Test-Path -LiteralPath $clang)) { throw "Compiler not found: $clang" }
$license = Join-Path $root 'LICENSE'
if (!(Test-Path -LiteralPath $license)) { throw "Missing: $license" }

$work = Join-Path $PSScriptRoot 'build'
if (-not (Test-Path -LiteralPath $work)) { New-Item -ItemType Directory -Path $work -Force | Out-Null }

$readme = Join-Path $work 'README.txt'
$text = @"
Tray Network Meter $Version (portable)
======================================

TrayNetworkMeter.exe is the app. This folder is self-contained: the empty "portable" marker
next to the exe makes the app keep settings.dat, history.dat and app_history.dat in .\data
instead of %LOCALAPPDATA%\TrayNetworkMeter. Move or copy the whole folder anywhere (a USB
drive included) and run TrayNetworkMeter.exe.

- Start with Windows: Settings > Startup & data inside the app (writes the HKCU Run entry
  pointing at this copy). Turn it off there before moving or deleting the folder.
- Import existing Windhawk history: Settings > Import, or
  TrayNetworkMeter.exe --import "<Windhawk mod storage folder>".
- Remove: close the app, turn off "Start with Windows" if you enabled it, delete the folder.

License: MIT (see LICENSE.txt).
Source, docs and the Windhawk mod: https://github.com/Sid954/tray-network-meter
"@
[System.IO.File]::WriteAllText($readme, ($text -replace "`r?`n", "`r`n"), (New-Object System.Text.UTF8Encoding($false)))

$resObj = Join-Path $work 'portable_res.obj'
& (Join-Path $root 'standalone\make_resource.ps1') -Out $resObj -Version $Version `
    -FileDescription 'Tray Network Meter Portable' -InternalName 'TrayNetworkMeterPortable' `
    -OriginalFilename ("TrayNetworkMeter-$Version-Portable.exe") `
    -Payload @("101=$Exe", "102=$license", "103=$readme") | Out-Null
if (!(Test-Path -LiteralPath $resObj)) { throw "Resource object missing: $resObj" }

$outDir = Split-Path -Parent $Out
if ($outDir -and !(Test-Path -LiteralPath $outDir)) { New-Item -ItemType Directory -Path $outDir -Force | Out-Null }
if (Test-Path -LiteralPath $Out) { Remove-Item -LiteralPath $Out -Force }

$errFile = Join-Path $work 'portable_build.err'
$argsList = @(
    '-std=c++17', '-O2', '-municode', '-mwindows', '-static', '-s',
    '-DUNICODE', '-D_UNICODE', '-DWINVER=0x0A00', '-D_WIN32_WINNT=0x0A00',
    '-Wall', '-Wextra', '-Wno-unused-parameter',
    '-target', 'x86_64-w64-mingw32',
    '-I', $inc,
    (Join-Path $PSScriptRoot 'portable_stub.cpp'), $resObj,
    '-o', $Out
)
$log = & $clang @argsList 2>&1
$code = $LASTEXITCODE
$text = ($log | Out-String)
if ($text.Trim().Length -gt 0) { [System.IO.File]::WriteAllText($errFile, $text, (New-Object System.Text.UTF8Encoding($false))) }
elseif (Test-Path -LiteralPath $errFile) { Remove-Item -LiteralPath $errFile -Force }
$warnMatches = [regex]::Matches($text, '(?m)^.*warning:.*$')
$errMatches = [regex]::Matches($text, '(?m)^.*error:.*$')
Write-Output ("portable compile={0} warnings={1} errors={2}" -f $code, $warnMatches.Count, $errMatches.Count)
if ($warnMatches.Count -gt 0) { $warnMatches | Select-Object -First 20 | ForEach-Object { Write-Output $_.Value } }
if ($errMatches.Count -gt 0) { $errMatches | Select-Object -First 20 | ForEach-Object { Write-Output $_.Value } }
if ($code -ne 0 -or $errMatches.Count -gt 0) { throw "portable launcher compile failed ($code)" }
if ($warnMatches.Count -gt 0) { throw "portable launcher compile has $($warnMatches.Count) warning(s) - must be zero" }
if (!(Test-Path -LiteralPath $Out)) { throw "portable exe not produced: $Out" }
$fi = Get-Item -LiteralPath $Out
Write-Output ("portable: {0} ({1} bytes, sha256 {2})" -f $fi.FullName, $fi.Length, (Get-FileHash -LiteralPath $Out -Algorithm SHA256).Hash.Substring(0, 12).ToLower())
