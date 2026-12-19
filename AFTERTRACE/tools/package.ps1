# Creates the portable player package: dist\AFTERTRACE-<version>-win64.zip
# Contents: AFTERTRACE.exe, assets\, README.txt. No installer, no runtime redistributable needed.
param([ValidateSet('Release', 'Debug')][string]$Config = 'Release')
$ErrorActionPreference = 'Stop'
$root    = Split-Path -Parent $PSScriptRoot
$build   = Join-Path $root 'build'
$binDir  = Join-Path $build $Config
$version = (Get-Content (Join-Path $build 'version.txt') -Raw).Trim()

$name    = "AFTERTRACE-$version-win64"
$dist    = Join-Path $root 'dist'
$stage   = Join-Path $dist $name
$zip     = Join-Path $dist "$name.zip"

if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
if (Test-Path $zip)   { Remove-Item $zip -Force }
New-Item -ItemType Directory -Force $stage | Out-Null

Copy-Item (Join-Path $binDir 'AFTERTRACE.exe') $stage
Copy-Item (Join-Path $binDir 'assets') $stage -Recurse
# Third-party license notices (MIT requires them to travel with the program).
$licenses = Join-Path $stage 'licenses'
New-Item -ItemType Directory -Force $licenses | Out-Null
Copy-Item (Join-Path $root 'third_party\enet\LICENSE') (Join-Path $licenses 'ENet-LICENSE.txt')
Copy-Item (Join-Path $root 'third_party\imgui\LICENSE.txt') (Join-Path $licenses 'DearImGui-LICENSE.txt')

$readme = Join-Path $root 'docs\README_PLAYERS.txt'
if (Test-Path $readme) { Copy-Item $readme (Join-Path $stage 'README.txt') }

Compress-Archive -Path $stage -DestinationPath $zip
Write-Host "Packaged $zip"
