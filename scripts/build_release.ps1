[CmdletBinding()]
param([string]$Repository = "")
$ErrorActionPreference = 'Stop'
$repo = Split-Path -Parent $PSScriptRoot
$cmake = Get-Command cmake -ErrorAction SilentlyContinue
if (!$cmake) {
    $candidate = Join-Path $env:LOCALAPPDATA 'Android\Sdk\cmake\3.22.1\bin'
    if (Test-Path "$candidate\cmake.exe") { $env:Path = "$candidate;$env:Path" }
}
if (!(Get-Command gcc -ErrorAction SilentlyContinue) -and (Test-Path 'D:\Ruby34-x64\msys64\ucrt64\bin\gcc.exe')) {
    $env:Path = "D:\Ruby34-x64\msys64\ucrt64\bin;$env:Path"
}
$build = Join-Path $repo 'build'
$release = Join-Path $repo 'release'
$feedArgs = @()
if ($Repository) {
    if ($Repository -notmatch '^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$') { throw 'Invalid GitHub owner/repository.' }
    $feedArgs = @("-DQARCH_UPDATE_REPOSITORY=$Repository")
}
& cmake -S $repo -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=gcc -DCMAKE_RC_COMPILER=windres @feedArgs
if ($LASTEXITCODE) { throw 'Configure failed' }
& cmake --build $build -j 8
if ($LASTEXITCODE) { throw 'Build failed' }
New-Item -ItemType Directory -Force $release | Out-Null
Copy-Item -LiteralPath "$build\QarchDesktop.exe" -Destination $release -Force
Copy-Item "$repo\runtime\*.exe","$repo\runtime\*.dll" -Destination $release -Force
Copy-Item "$build\assets","$build\resources" -Destination $release -Recurse -Force
Copy-Item -LiteralPath "$release\QarchDesktop.exe" -Destination "$release\Qarch.exe" -Force
New-Item -ItemType File "$release\portable.flag" -Force | Out-Null
Write-Host "Ready: $release\QarchDesktop.exe"
