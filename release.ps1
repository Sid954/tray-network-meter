# Packages the release assets in dist\ and (optionally) publishes a GitHub release.
#
#   .\release.ps1              build standalone exe + portable exe + installer, stage dist\
#   .\release.ps1 -Publish     also create/update the GitHub release (needs `gh auth login`)
#   .\release.ps1 -SkipBuild   reuse dist\TrayNetworkMeter.exe (still builds installer/portable)
#
# Outputs (dist\):
#   TrayNetworkMeter-Setup-<ver>.exe      Windows installer (Inno Setup 6, per-user)
#   TrayNetworkMeter-<ver>-Portable.exe   portable self-extracting exe (data stays beside it)
#   tray-network-meter.wh.cpp             Windhawk mod source
#   TrayNetworkMeter.exe                  raw standalone exe (not published, used as input)
param(
    [string]$Version = "1.3.0",
    [switch]$Publish,
    [switch]$SkipBuild
)

$ErrorActionPreference = "Stop"
$root = $PSScriptRoot
$dist = Join-Path $root "dist"
$exe = Join-Path $dist "TrayNetworkMeter.exe"
$setup = Join-Path $dist "TrayNetworkMeter-Setup-$Version.exe"
$portable = Join-Path $dist "TrayNetworkMeter-$Version-Portable.exe"
$mod = Join-Path $root "tray-network-meter.wh.cpp"
$modOut = Join-Path $dist "tray-network-meter.wh.cpp"
$notes = Join-Path $root "docs\release-notes-v$Version.md"

if (-not (Test-Path -LiteralPath $notes)) { throw "Release notes not found: $notes" }
if (!(Test-Path -LiteralPath $dist)) { New-Item -ItemType Directory -Path $dist -Force | Out-Null }

if (-not $SkipBuild) {
    Push-Location $root
    try { & "$root\build_standalone.ps1" } finally { Pop-Location }
}
if (-not (Test-Path -LiteralPath $exe)) { throw "Built exe not found: $exe (run .\build_standalone.ps1 first or drop -SkipBuild)" }
if (-not (Test-Path -LiteralPath $mod)) { throw "Mod source not found: $mod (run .\build.ps1 first)" }

& "$root\packaging\make_portable.ps1" -Version $Version -Exe $exe -Out $portable
& "$root\installer\make_installer.ps1" -Version $Version -Exe $exe -Out $dist
Copy-Item -LiteralPath $mod -Destination $modOut -Force

$assets = @($setup, $portable, $modOut)
$sumsPath = Join-Path $dist "SHA256SUMS.txt"
$notesAsset = Join-Path $dist "RELEASE-NOTES.txt"
$sumLines = @()
foreach ($f in $assets) {
    $h = (Get-FileHash -Algorithm SHA256 -LiteralPath $f).Hash.ToLower()
    "{0}  {1} bytes  sha256 {2}" -f (Split-Path -Leaf $f), (Get-Item -LiteralPath $f).Length, $h
    $sumLines += ("{0}  {1}" -f $h, (Split-Path -Leaf $f))
}
# SHA256SUMS.txt is verified by the built-in updater before anything is installed;
# RELEASE-NOTES.txt is shown in Settings > App updates after an update check.
[System.IO.File]::WriteAllText($sumsPath, (($sumLines -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding($false)))
Copy-Item -LiteralPath $notes -Destination $notesAsset -Force
$assets += @($sumsPath, $notesAsset)
# winget manifest templates for this release (dist\winget\, optional: submit as a PR to winget-pkgs)
& "$root\packaging\winget\make_winget.ps1" -Version $Version -Setup $setup -OutDir (Join-Path $dist "winget")

if ($Publish) {
    # Windows PowerShell 5.1 turns native stderr into a terminating error while
    # $ErrorActionPreference is Stop; probe with that relaxed and check exit codes.
    $prevEap = $ErrorActionPreference
    $ErrorActionPreference = "Continue"
    $auth = & gh auth status 2>&1
    if ($LASTEXITCODE -ne 0) {
        $ErrorActionPreference = $prevEap
        throw "GitHub CLI is not signed in. Run 'gh auth login' first (or set GH_TOKEN). ($auth)"
    }
    Push-Location $root
    try {
        $tag = "v$Version"
        $exists = $false
        & gh release view $tag --json tagName 2>&1 | Out-Null
        if ($LASTEXITCODE -eq 0) { $exists = $true }
        $ErrorActionPreference = $prevEap
        if ($exists) {
            & gh release upload $tag @assets --clobber
            if ($LASTEXITCODE -ne 0) { throw "gh release upload failed" }
        } else {
            & gh release create $tag @assets --title "Tray Network Meter v$Version" --notes-file $notes
            if ($LASTEXITCODE -ne 0) { throw "gh release create failed" }
        }
        & gh release view $tag --json url --jq ".url"
    } finally { Pop-Location }
}
