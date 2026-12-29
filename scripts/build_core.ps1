[CmdletBinding()]
param(
    [string]$CoreSrc = "",
    [string]$OutDir = "",
    [switch]$DebugCore
)

$ErrorActionPreference = "Stop"

# Ensure refreshed PATH (including Go, protoc, WinGet shims, etc.)
$machinePath = [System.Environment]::GetEnvironmentVariable("Path", "Machine")
$userPath = [System.Environment]::GetEnvironmentVariable("Path", "User")
$goBin = Join-Path $env:USERPROFILE "go\bin"
$env:Path = "$goBin;$machinePath;$userPath;$env:Path"

$repoRoot = Split-Path -Parent $PSScriptRoot
if ([string]::IsNullOrWhiteSpace($OutDir)) {
    $OutDir = Join-Path $repoRoot "runtime"
}
if ([string]::IsNullOrWhiteSpace($CoreSrc)) {
    $candidates = @(
        (Join-Path $repoRoot "core"),
        "C:\Users\r0m4n\.gemini\antigravity\brain\27266ac4-6122-4e83-86f2-57f7747cf555\scratch\Throne\core"
    )
    foreach ($c in $candidates) {
        if (Test-Path (Join-Path $c "main.go")) {
            $CoreSrc = $c
            break
        }
    }
}

if ([string]::IsNullOrWhiteSpace($CoreSrc) -or -not (Test-Path (Join-Path $CoreSrc "main.go"))) {
    throw "Could not locate Throne core Go source directory. Pass -CoreSrc <path>."
}

New-Item -ItemType Directory -Force -Path $OutDir | Out-Null

Write-Host "==> QarchCore source: $CoreSrc"
Write-Host "==> Output runtime dir: $OutDir"

Push-Location $CoreSrc
try {
    $genDir = Join-Path $CoreSrc "gen"
    Push-Location $genDir
    try {
        Write-Host "==> Generating Go protobuf bindings from libcore.proto..."
        & protoc -I . --go_out=. --go-grpc_out=. libcore.proto
        if ($LASTEXITCODE -ne 0) {
            throw "protoc failed with exit code $LASTEXITCODE"
        }
    } finally {
        Pop-Location
    }

    $env:CGO_ENABLED = "0"
    $env:GOOS = "windows"
    $env:GOARCH = "amd64"

    $cronetMod = "github.com/sagernet/cronet-go/lib/windows_amd64"
    Write-Host "==> Ensuring Cronet runtime DLL ($cronetMod)..."
    & go mod download $cronetMod
    if ($LASTEXITCODE -ne 0) {
        throw "go mod download $cronetMod failed with exit code $LASTEXITCODE"
    }
    $cronetDir = (& go list -m -f "{{.Dir}}" $cronetMod).Trim()
    $cronetDll = Join-Path $cronetDir "libcronet.dll"
    if (Test-Path $cronetDll) {
        Copy-Item -Force $cronetDll (Join-Path $OutDir "libcronet.dll")
        Write-Host "==> Copied libcronet.dll from $cronetDir"
    }

    $singboxVersion = (& go list -m -f "{{.Version}}" github.com/sagernet/sing-box).Trim()
    if ([string]::IsNullOrWhiteSpace($singboxVersion)) {
        $singboxVersion = "v1.11.16-qarch"
    }

    $tags = @(
        "with_clash_api",
        "with_gvisor",
        "with_quic",
        "with_wireguard",
        "with_utls",
        "with_dhcp",
        "with_tailscale",
        "with_openvpn",
        "with_openconnect",
        "badlinkname",
        "tfogo_checklinkname0",
        "with_purego",
        "with_naive_outbound",
        "noparentcheck"
    )
    if ($DebugCore) {
        $tags += "debug"
    }
    $tagStr = $tags -join ","

    $outExe = Join-Path $OutDir "QarchCore.exe"
    $ldflags = "-w -s -X 'github.com/sagernet/sing-box/constant.Version=$singboxVersion' -X 'internal/godebug.defaultGODEBUG=multipathtcp=0' -checklinkname=0"

    Write-Host "==> Building QarchCore.exe (tags: $tagStr)..."
    & go build -v -trimpath -tags $tagStr -ldflags $ldflags -o $outExe .
    if ($LASTEXITCODE -ne 0) {
        throw "go build failed with exit code $LASTEXITCODE"
    }

    Write-Host "==> Verifying QarchCore.exe --version..."
    & $outExe --version
    if ($LASTEXITCODE -ne 0) {
        throw "QarchCore.exe --version failed with exit code $LASTEXITCODE"
    }

    $info = Get-Item $outExe
    Write-Host ("==> Built {0} ({1:N0} bytes)" -f $info.FullName, $info.Length)
} finally {
    Pop-Location
}
