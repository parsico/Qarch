[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$compiler = Join-Path ${env:ProgramFiles(x86)} 'NSIS\makensis.exe'
if (!(Test-Path -LiteralPath $compiler)) { throw 'Install NSIS before building the installer.' }
if (!(Test-Path -LiteralPath "$repo\release\QarchDesktop.exe")) { throw 'Build release first with scripts\build_release.ps1.' }
New-Item -ItemType Directory -Force "$repo\dist" | Out-Null
$projectText = Get-Content "$repo\CMakeLists.txt" -Raw
if ($projectText -notmatch 'VERSION\s+(\d+\.\d+\.\d+)') { throw 'Missing project version' }
$version = $Matches[1]
& $compiler /V3 "/DROOT=$repo" "/DAPP_VERSION=$version" "$repo\installer\qarch.nsi"
if ($LASTEXITCODE) { throw 'Installer compilation failed.' }
Write-Host "Installer ready: $repo\dist\QarchDesktop-Setup-$version.exe"
