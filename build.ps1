<#
  Tray Network Meter - multi-file build.

  The mod lives in src\*.inc, one file per section, in load order (numbered prefixes).
  This script amalgamates them, byte for byte, into the single Windhawk source file
  tray-network-meter.wh.cpp (Windhawk only accepts one source file, so that file is
  this project's output - paste it into Windhawk and recompile there).

  Usage:
    .\build.ps1                 regenerate tray-network-meter.wh.cpp
    .\build.ps1 -Dll            also run the official Windhawk-flag DLL build
    .\build.ps1 -Test           also build + run the test harness once
    .\build.ps1 -Dll -Test      both

  Never writes into the live storage dir, never restarts Explorer or Windhawk.
#>
param(
    [string]$Out = '',
    [switch]$Dll,
    [string]$DllOut = 'C:\Users\Sid\AppData\Local\tnm_dev\out\official_new.dll',
    [string]$ErrFile = 'C:\Users\Sid\AppData\Local\tnm_dev\out\mod_build.err',
    [switch]$Test
)

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot
if (-not $Out) { $Out = Join-Path $root 'tray-network-meter.wh.cpp' }

# ---- 1. amalgamate src\*.inc in name order -----------------------------------------------
$srcDir = Join-Path $root 'src'
if (-not (Test-Path $srcDir)) { throw "missing section folder: $srcDir" }
$parts = @(Get-ChildItem $srcDir -Filter '*.inc' | Sort-Object Name)
if ($parts.Count -eq 0) { throw "no section files in $srcDir" }
if ([IO.Path]::GetFullPath($Out).StartsWith([IO.Path]::GetFullPath($srcDir) + [IO.Path]::DirectorySeparatorChar, [StringComparison]::OrdinalIgnoreCase)) {
    throw "refusing to write the amalgamated file inside src\"
}

$ms = New-Object IO.MemoryStream
foreach ($p in $parts) {
    $b = [IO.File]::ReadAllBytes($p.FullName)
    $ms.Write($b, 0, $b.Length)
}
$bytes = $ms.ToArray()
[IO.File]::WriteAllBytes($Out, $bytes)
$sha = [Security.Cryptography.SHA256]::Create()
$hash = ([BitConverter]::ToString($sha.ComputeHash($bytes)) -replace '-', '').ToLowerInvariant()
Write-Output ("amalgamated {0} sections -> {1} ({2} bytes, sha256 {3}...)" -f $parts.Count, $Out, $bytes.Length, $hash.Substring(0, 12))

# ---- 2. optional official mod DLL build (same flags as Windhawk's compiler) --------------
if ($Dll) {
    $modScript = 'C:\Users\Sid\AppData\Local\tnm_dev\build\build_mod.ps1'
    if (-not (Test-Path $modScript)) { throw "official build script not found: $modScript" }
    & $modScript -Src $Out -Out $DllOut -ErrFile $ErrFile
    $errBytes = if (Test-Path $ErrFile) { (Get-Item $ErrFile).Length } else { 0 }
    $dllBytes = if (Test-Path $DllOut) { (Get-Item $DllOut).Length } else { 0 }
    Write-Output ("mod dll: {0} bytes, err bytes={1}" -f $dllBytes, $errBytes)
    if ($errBytes -ne 0) {
        Get-Content $ErrFile | Select-Object -First 60
        throw "mod build was not warning-free"
    }
}

# ---- 3. optional harness build + single run ---------------------------------------------
if ($Test) {
    $harnessScript = 'C:\Users\Sid\AppData\Local\tnm_dev\build\build_harness.ps1'
    if (-not (Test-Path $harnessScript)) { throw "harness build script not found: $harnessScript" }
    $t = 'C:\Users\Sid\AppData\Local\tnm_dev\test'
    & $harnessScript -ModDir $root -ErrFile (Join-Path $t 'build.err')
    if ((Get-Item (Join-Path $t 'build.err')).Length -gt 0) {
        Get-Content (Join-Path $t 'build.err') | Select-Object -First 60
        throw "harness build emitted warnings"
    }
    $env:TNM_STORAGE_PATH = 'C:\Users\Sid\AppData\Local\Temp\opencode\tnm_test_store'
    $proc = Start-Process (Join-Path $t 'tnm_test.exe') -WorkingDirectory $t `
        -RedirectStandardOutput (Join-Path $t 'run.out') -RedirectStandardError (Join-Path $t 'run.err') `
        -NoNewWindow -PassThru -Wait
    $last = Get-Content (Join-Path $t 'run.out') -Tail 1
    Write-Output ("harness: exit={0} :: {1}" -f $proc.ExitCode, $last)
    if ($proc.ExitCode -ne 0 -or $last -notmatch '0 failed') { throw "harness failed" }
}
