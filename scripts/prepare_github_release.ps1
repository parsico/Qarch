[CmdletBinding()]
param(
    [Parameter(Mandatory=$true)][string]$Repository,
    [Parameter(Mandatory=$true)][string]$NotesFile
)
$ErrorActionPreference = "Stop"
if ($Repository -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') { throw "Invalid repository" }
$repo = Split-Path -Parent $PSScriptRoot
$notes = Get-Content -LiteralPath $NotesFile -Raw
if ($notes.Length -gt 1000) { throw "Release notes must fit the 1000 character update summary." }
& "$PSScriptRoot/build_release.ps1" -Repository $Repository
if ($LASTEXITCODE) { throw "Release build failed" }
& cmake -E chdir "$repo/build" ctest --output-on-failure
if ($LASTEXITCODE) { throw "Tests failed; release stopped" }
& "$PSScriptRoot/build_installer.ps1"
if ($LASTEXITCODE) { throw "Installer failed" }
$projectText = Get-Content "$repo/CMakeLists.txt" -Raw
if ($projectText -notmatch 'VERSION\s+(\d+\.\d+\.\d+)') { throw "Missing version" }
$version = $Matches[1]
$name = "QarchDesktop-Setup-$version.exe"
$installer = Join-Path "$repo/dist" $name
$hash = (Get-FileHash -LiteralPath $installer -Algorithm SHA256).Hash.ToLowerInvariant()
$manifest = [ordered]@{
    version = $version
    release_date = [DateTime]::UtcNow.ToString("yyyy-MM-dd")
    notes = $notes.Trim()
    download_url = "https://github.com/$Repository/releases/download/v$version/$name"
    sha256 = $hash
}
$utf8 = New-Object System.Text.UTF8Encoding($false)
[IO.File]::WriteAllText("$repo/dist/update-manifest.json", ($manifest | ConvertTo-Json), $utf8)
[IO.File]::WriteAllText("$repo/dist/SHA256SUMS.txt", "$hash  $name`n", $utf8)
$check = Get-Content "$repo/dist/update-manifest.json" -Raw | ConvertFrom-Json
if ($check.sha256 -ne (Get-FileHash $installer -Algorithm SHA256).Hash.ToLowerInvariant()) { throw "Manifest checksum mismatch" }
Write-Host "Ready for GitHub release v$version : installer, update-manifest.json, SHA256SUMS.txt"
