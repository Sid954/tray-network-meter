# Builds (and optionally runs) the offline test / probe / benchmark programs.
#
#   .\tests\build_tests.ps1 -Name tnm_test -Run
#   .\tests\build_tests.ps1 -Name tnm_sa_test -Run
#   .\tests\build_tests.ps1 -Name probe_tabs
#   .\tests\build_tests.ps1 -Name probe_standalone
#   .\tests\build_tests.ps1 -Name probe_widget
#   .\tests\build_tests.ps1 -Name bench_phase4
#
# Needs Windhawk's bundled clang++ (override with -Compiler if yours lives elsewhere).
# Output goes to build\tests\ (ignored by git). The run uses a throwaway storage folder
# under %TEMP%\TrayNetworkMeter-tests, never the real data folder.
param(
    [Parameter(Mandatory = $true)]
    [ValidateSet('tnm_test', 'tnm_sa_test', 'probe_tabs', 'probe_standalone', 'probe_widget', 'bench_phase4')]
    [string]$Name,
    [switch]$Run,
    [string]$Compiler = 'C:\Program Files\Windhawk\Compiler\bin\clang++.exe'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$include = Join-Path (Split-Path -Parent $Compiler) 'include'
$outDir = Join-Path $root 'build\tests'
if (-not (Test-Path $outDir)) { New-Item -ItemType Directory -Path $outDir -Force | Out-Null }
$src = Join-Path $PSScriptRoot "$Name.cpp"
$exe = Join-Path $outDir "$Name.exe"
$err = Join-Path $outDir "$Name.err"
if (-not (Test-Path -LiteralPath $Compiler)) { throw "Compiler not found: $Compiler" }
if (-not (Test-Path -LiteralPath $src)) { throw "Source not found: $src" }

$argsList = @(
    '-x', 'c++', '-std=c++23', '-O1', '-target', 'x86_64-w64-mingw32',
    '-DUNICODE', '-D_UNICODE', '-DWINVER=0x0A00', '-D_WIN32_WINNT=0x0A00', '-D_WIN32_IE=0x0A00',
    '-DNTDDI_VERSION=0x0A000008', '-D__USE_MINGW_ANSI_STDIO=0', '-DWH_MOD',
    '-Wall', '-Wextra', '-Wno-unused-parameter', '-Wno-missing-field-initializers',
    '-Wno-unknown-pragmas', '-Wno-cast-function-type', '-Wno-sign-compare',
    '-I', $PSScriptRoot, '-I', $root, '-I', $include,
    $src, '-o', $exe, '-static',
    '-lole32', '-lwinhttp', '-lgdiplus', '-lmsimg32', '-luser32', '-lgdi32', '-ladvapi32',
    '-liphlpapi', '-lshell32', '-loleaut32', '-luuid', '-lcomctl32', '-ldwmapi', '-lws2_32',
    '-lversion', '-lpsapi', '-lnetapi32', '-lshlwapi', '-lcrypt32', '-lwtsapi32', '-luserenv',
    '-lwinmm', '-lmingwex', '-lmingw32'
)
if (Test-Path -LiteralPath $err) { Remove-Item -LiteralPath $err -Force }
# Windows PowerShell 5.1 turns native stderr into a terminating error while
# $ErrorActionPreference is Stop; relax it around the compiler call.
$prevEap = $ErrorActionPreference
$ErrorActionPreference = 'Continue'
& $Compiler @argsList 2> $err
$compile = $LASTEXITCODE
$ErrorActionPreference = $prevEap
$diag = if (Test-Path -LiteralPath $err) { (Get-Item -LiteralPath $err).Length } else { 0 }
$warnings = @(Select-String -Path $err -Pattern 'warning:' -ErrorAction SilentlyContinue).Count
Write-Output "$Name compile=$compile warnings=$warnings diagBytes=$diag"
if ($diag -gt 0 -and ($compile -ne 0)) { Get-Content $err | Select-Object -First 40 }
if ($compile -ne 0) { exit 1 }

if ($Run) {
    $store = Join-Path $env:TEMP 'TrayNetworkMeter-tests'
    if ($Name -eq 'tnm_sa_test') {
        # Each run makes its own temp folder; point the schema check at this repo's source.
        $env:TNM_SOURCE_FILE = Join-Path $root 'tray-network-meter.wh.cpp'
    } else {
        New-Item -ItemType Directory -Path $store -Force | Out-Null
        $env:TNM_STORAGE_PATH = $store
    }
    Push-Location $root
    try { & $exe; $code = $LASTEXITCODE } finally { Pop-Location }
    Write-Output "$Name exit=$code"
    exit $code
}
