<#
.SYNOPSIS
    Builds the DOS target and runs it in DOSBox-X.
.PARAMETER Config
    Debug or Release (default: Release).
.PARAMETER Keep
    Stay at the DOS prompt after the game exits instead of closing DOSBox-X.
.PARAMETER NoBuild
    Run the existing build without rebuilding.
.PARAMETER DosboxConf
    DOSBox-X config to use (default: scripts\dosbox-486.conf, a 486DX2-66
    with a VLB S3 card).
.NOTES
    DOSBox-X is found via $env:DOSBOX_X, then the PATH, then C:\DOSBox-X.
#>
param(
    [ValidateSet('Debug', 'Release')][string]$Config = 'Release',
    [switch]$Keep,
    [switch]$NoBuild,
    [string]$DosboxConf = (Join-Path $PSScriptRoot 'dosbox-486.conf')
)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$buildDir = Join-Path $root "build\dos\$Config"

if (-not $NoBuild) {
    Push-Location $root
    try {
        if (-not (Test-Path (Join-Path $root 'build\dos\CMakeCache.txt'))) {
            cmake --preset dos
            if ($LASTEXITCODE) { exit $LASTEXITCODE }
        }
        cmake --build --preset "dos-$($Config.ToLower())"
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    } finally {
        Pop-Location
    }
}

$dosbox = $env:DOSBOX_X
if (-not $dosbox) {
    $cmd = Get-Command dosbox-x -ErrorAction SilentlyContinue
    if ($cmd) { $dosbox = $cmd.Source }
}
if (-not $dosbox -and (Test-Path 'C:\DOSBox-X\dosbox-x.exe')) { $dosbox = 'C:\DOSBox-X\dosbox-x.exe' }
if (-not $dosbox) { throw 'DOSBox-X not found. Set DOSBOX_X to the path of dosbox-x.exe.' }

# Passing the program itself makes DOSBox-X mount its folder as C: and run it.
$dosArgs = @(
    '-fastlaunch', '-nopromptfolder',
    '-conf', (Resolve-Path $DosboxConf).Path,
    (Join-Path $buildDir 'FJONES.exe')
)
if (-not $Keep) { $dosArgs += '-exit' }

& $dosbox @dosArgs
