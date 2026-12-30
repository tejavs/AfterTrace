# Uploads the packaged game to itch.io with butler.
#   1. Get butler (https://itchio.itch.io/butler), add it to PATH, run "butler login" once.
#   2. tools\build.ps1 -Package
#   3. tools\itch.ps1 -User <your itch.io name>            (add -DryRun to check everything without uploading)
param(
    [Parameter(Mandatory)][string]$User,
    [string]$Game = 'aftertrace',
    [switch]$DryRun
)
$ErrorActionPreference = 'Stop'
$root    = Split-Path -Parent $PSScriptRoot
$version = (Get-Content (Join-Path $root 'build\version.txt') -Raw).Trim()
$name    = "AFTERTRACE-$version-win64"
$zip     = Join-Path $root "dist\$name.zip"
if (-not (Test-Path $zip)) { throw "$zip is missing. Run tools\build.ps1 -Package first." }

# Upload the contents of the ZIP, not dist\<folder>: that one may hold your own settings and logs.
$stage = Join-Path ([IO.Path]::GetTempPath()) 'aftertrace-itch'
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
Expand-Archive $zip $stage
$folder = Join-Path $stage $name
$stray = Get-ChildItem $folder -Recurse -Include 'user.cfg', '*.log'
if ($stray) { throw "The package holds personal files: $($stray.Name -join ', ')" }

$target = "$User/${Game}:windows"
Write-Host "Version $version -> $target ($((Get-ChildItem $folder -Recurse -File).Count) files)"
if ($DryRun) { Write-Host 'Dry run: nothing uploaded.' }
else {
    if (-not (Get-Command butler -ErrorAction SilentlyContinue)) { throw 'butler is not on PATH. See the top of this script.' }
    butler push $folder $target --userversion $version
    if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
    butler status $target
}
Remove-Item $stage -Recurse -Force
