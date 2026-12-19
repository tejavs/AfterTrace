# Builds AFTERTRACE with CMake + Visual Studio 2022 (x64).
# Usage:  .\tools\build.ps1                 (Release build)
#         .\tools\build.ps1 -Config Debug
#         .\tools\build.ps1 -Package        (Release build + portable ZIP in dist\)
param(
    [ValidateSet('Release', 'Debug')][string]$Config = 'Release',
    [switch]$Package
)
$ErrorActionPreference = 'Stop'
$root  = Split-Path -Parent $PSScriptRoot
$build = Join-Path $root 'build'

cmake -S $root -B $build -G "Visual Studio 17 2022" -A x64
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

cmake --build $build --config $Config
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

if ($Package) {
    & (Join-Path $PSScriptRoot 'package.ps1') -Config $Config
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
}
