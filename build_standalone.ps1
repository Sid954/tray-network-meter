param(
    [string]$OutDir = "",
    [string]$Name = "TrayNetworkMeter.exe",
    [switch]$NoAmalgamate,
    [switch]$NoStrip,
    [switch]$KeepWarnings,
    [string]$Compiler = 'C:\Program Files\Windhawk\Compiler\bin\clang++.exe'
)
# ---------------------------------------------------------------------------
# Tray Network Meter - standalone build (Windhawk clang toolchain, no Windhawk)
# ---------------------------------------------------------------------------
# Steps:
#   1. build.ps1          amalgamates src\*.inc -> tray-network-meter.wh.cpp
#   2. make_resource.ps1  icon (from the brand-mark shapes), PerMonitorV2 manifest,
#                         VERSIONINFO 1.3.0 -> standalone\build\tnm.res.obj
#   3. clang++            compiles standalone\tnm_app.cpp (shim + mod source with
#                         TNM_STANDALONE + host) and links the resource object
# Output: <OutDir>\TrayNetworkMeter.exe (static CRT, system DLLs only); default is dist\.
# Compile must be warning-free; the script fails otherwise.
# ---------------------------------------------------------------------------
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $MyInvocation.MyCommand.Path
Set-Location $root
if (-not $OutDir) { $OutDir = Join-Path $root 'dist' }

$clang = $Compiler
$inc = Join-Path (Split-Path -Parent $clang) 'include'
if (!(Test-Path $clang)) { throw "compiler not found: $clang" }

if (!$NoAmalgamate) {
    & "$root\build.ps1" | Select-Object -Last 1
    if ($LASTEXITCODE -ne 0 -and $null -ne $LASTEXITCODE) { throw "amalgamation failed ($LASTEXITCODE)" }
}

$resObj = Join-Path $root 'standalone\build\tnm.res.obj'
& "$root\standalone\make_resource.ps1" -Out $resObj -Version '1.3.0'
if (!(Test-Path $resObj)) { throw "resource object missing: $resObj" }

if (!(Test-Path $OutDir)) { New-Item -ItemType Directory -Force $OutDir | Out-Null }
$exe = Join-Path $OutDir $Name
if (Test-Path $exe) { Remove-Item $exe -Force }

$src = Join-Path $root 'standalone\tnm_app.cpp'
$args = @(
    '-std=c++23', '-O2', '-municode', '-mwindows', '-static',
    '-DUNICODE', '-D_UNICODE', '-DWINVER=0x0A00', '-D_WIN32_WINNT=0x0A00', '-D_WIN32_IE=0x0A00', '-DNTDDI_VERSION=0x0A000008',
    '-DTNM_STANDALONE=1', '-DWH_MOD_ID=L\"local@tray-network-meter\"', '-DWH_MOD_VERSION=L\"1.3.0\"',
    '-ffp-exception-behavior=maytrap',
    '-Wno-unneeded-internal-declaration', '-Wno-deprecated-declarations',
    '-target', 'x86_64-w64-mingw32',
    '-I', $inc,
    $src, $resObj,
    '-o', $exe,
    '-lgdiplus', '-lgdi32', '-luser32', '-lole32', '-lshell32', '-lcomctl32', '-ldwmapi', '-liphlpapi',
    '-lws2_32', '-lshlwapi', '-luuid', '-ladvapi32', '-lnetapi32', '-lwinhttp', '-ldbghelp'
)
if (!$NoStrip) { $args += '-s' }
if ($KeepWarnings) { $args += @('-Wall', '-Wextra') }

$errFile = Join-Path $env:TEMP 'tnm_standalone_build.err'
$log = & $clang @args 2>&1
$code = $LASTEXITCODE
$text = ($log | Out-String)
if ($text.Trim().Length -gt 0) { $text | Set-Content -Path $errFile -Encoding UTF8 } else { '' | Set-Content -Path $errFile -Encoding ASCII }

$warnMatches = [regex]::Matches($text, '(?m)^.*warning:.*$')
$errMatches = [regex]::Matches($text, '(?m)^.*error:.*$')
Write-Output ("compile={0} warnings={1} errors={2}" -f $code, $warnMatches.Count, $errMatches.Count)
if ($warnMatches.Count -gt 0) { $warnMatches | Select-Object -First 20 | ForEach-Object { Write-Output $_.Value } }
if ($errMatches.Count -gt 0) { $errMatches | Select-Object -First 20 | ForEach-Object { Write-Output $_.Value } }

if ($code -ne 0 -or $errMatches.Count -gt 0) { throw "standalone compile failed ($code)" }
if ($warnMatches.Count -gt 0 -and !$KeepWarnings) { throw "standalone compile has $($warnMatches.Count) warning(s) - must be zero" }
if (!(Test-Path $exe)) { throw "exe not produced: $exe" }
$fi = Get-Item $exe
Write-Output ("exe: {0} ({1} bytes, sha256 {2})" -f $fi.FullName, $fi.Length, (Get-FileHash $exe -Algorithm SHA256).Hash.Substring(0, 12).ToLower())
