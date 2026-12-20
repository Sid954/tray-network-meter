# Builds the Windows installer TrayNetworkMeter-Setup-<version>.exe with Inno Setup 6.
#
#   .\installer\make_installer.ps1                      uses dist\TrayNetworkMeter.exe
#   .\installer\make_installer.ps1 -Exe <path> -Out <dir>
#
# Inno Setup 6 is located automatically (ISCC on PATH, then the usual install folders,
# or pass -Iscc). Download: https://jrsoftware.org/isdl.php
param(
    [string]$Version = "1.2.0",
    [string]$Exe = "",
    [string]$Out = "",
    [string]$Iscc = ""
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
if (-not $Exe) { $Exe = Join-Path $root "dist\TrayNetworkMeter.exe" }
if (-not $Out) { $Out = Join-Path $root "dist" }
if (-not (Test-Path -LiteralPath $Exe)) { throw "Built exe not found: $Exe (run .\build_standalone.ps1 first)" }

if (-not $Iscc) {
    $candidates = @(
        (Join-Path $env:LOCALAPPDATA 'Programs\Inno Setup 6\ISCC.exe'),
        'C:\Program Files (x86)\Inno Setup 6\ISCC.exe',
        'C:\Program Files\Inno Setup 6\ISCC.exe'
    )
    $cmd = Get-Command ISCC.exe -ErrorAction SilentlyContinue
    if ($cmd) { $candidates = @($cmd.Source) + $candidates }
    $Iscc = $candidates | Where-Object { $_ -and (Test-Path -LiteralPath $_) } | Select-Object -First 1
}
if (-not $Iscc -or !(Test-Path -LiteralPath $Iscc)) {
    throw "Inno Setup 6 compiler (ISCC.exe) not found. Install it from https://jrsoftware.org/isdl.php or pass -Iscc <path>."
}

$iss = Join-Path $PSScriptRoot 'TrayNetworkMeter.iss'
$outBase = "TrayNetworkMeter-Setup-$Version.exe"
if (!(Test-Path -LiteralPath $Out)) { New-Item -ItemType Directory -Path $Out -Force | Out-Null }
$outFile = Join-Path $Out $outBase
if (Test-Path -LiteralPath $outFile) { Remove-Item -LiteralPath $outFile -Force }

$log = & $Iscc "/DMyVersion=$Version" "/DMyExe=$Exe" "/O$Out" $iss 2>&1
$code = $LASTEXITCODE
$text = ($log | Out-String)
$errors = [regex]::Matches($text, '(?m)^.*(Error|error):.*$')
Write-Output ("installer compile={0} errors={1}" -f $code, $errors.Count)
if ($code -ne 0 -or $errors.Count -gt 0) {
    Write-Output $text
    throw "Inno Setup compile failed ($code)"
}
if (!(Test-Path -LiteralPath $outFile)) { throw "installer not produced: $outFile" }
$fi = Get-Item -LiteralPath $outFile
Write-Output ("installer: {0} ({1} bytes, sha256 {2})" -f $fi.FullName, $fi.Length, (Get-FileHash -LiteralPath $outFile -Algorithm SHA256).Hash.Substring(0, 12).ToLower())
