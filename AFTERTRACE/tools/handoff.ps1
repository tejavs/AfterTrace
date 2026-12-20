# Creates dist\AFTERTRACE-<version>-handoff.zip for a developer taking over: the player ZIP, the source and the docs.
# Run tools\build.ps1 -Package first. Left out: build output and art_src (raw art, about 580 MB, in the repository).
$ErrorActionPreference = 'Stop'
$root    = Split-Path -Parent $PSScriptRoot
$version = (Get-Content (Join-Path $root 'build\version.txt') -Raw).Trim()
$dist    = Join-Path $root 'dist'
$player  = Join-Path $dist "AFTERTRACE-$version-win64.zip"
if (-not (Test-Path $player)) { throw "Build the player package first: tools\build.ps1 -Package" }

$name  = "AFTERTRACE-$version-handoff"
$stage = Join-Path ([IO.Path]::GetTempPath()) $name
$zip   = Join-Path $dist "$name.zip"
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
if (Test-Path $zip)   { Remove-Item $zip -Force }
$source = New-Item -ItemType Directory -Force (Join-Path $stage 'source')

Copy-Item $player $stage
Copy-Item (Join-Path $root 'docs\README_PLAYERS.txt'), (Join-Path $root 'docs\TEST_REPORT.md') $stage
foreach ($d in 'assets', 'docs', 'src', 'tests', 'third_party', 'tools') { Copy-Item (Join-Path $root $d) $source -Recurse }
Copy-Item (Join-Path $root 'CMakeLists.txt'), (Join-Path $root 'README.md') $source
@"
AFTERTRACE $version handoff

AFTERTRACE-$version-win64.zip   the game for players (extract, run AFTERTRACE.exe)
README_PLAYERS.txt              player guide
TEST_REPORT.md                  what was tested, what was not, known issues, two-PC checklist
source\                         full source. Start with source\README.md (build steps, design)
source\docs\DEPENDENCIES.md     every library, art and sound pack with its licence
"@ | Set-Content (Join-Path $stage 'START_HERE.txt') -Encoding utf8
Compress-Archive -Path $stage -DestinationPath $zip
Remove-Item $stage -Recurse -Force
Write-Host "Packaged $zip"
