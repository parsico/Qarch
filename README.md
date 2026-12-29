# Qarch

Native Windows x64 proxy and tunnel client written in C99 with CUI and PlutoSVG.
Includes profile/subscription management, System Proxy, TUN, routing, DNS,
network diagnostics and Wi-Fi sharing in a compact mobile-sized window.

Download the Windows installer from [Releases](https://github.com/parsico/Qarch/releases/latest).
Install this GitHub-enabled version once to receive future in-app update notices.
Checks run after startup and hourly; Settings > Updates also offers a manual check.
Updates are downloaded from GitHub and installed manually. Exit from the tray first.

macOS is not supported yet: networking, IPC and privilege handling require porting.
No macOS binary is currently provided.

## Build on Windows

Requires CMake 3.18+, Ninja, MinGW-w64 GCC and NSIS for the installer.
Vendored UI source and assets are included. Download `Qarch-build-dependencies.zip`
from release v1.1.0 and extract it into the repository root for runtime binaries
and the emoji font before building. The Windows installer already bundles them.

```powershell
powershell -File scripts/build_release.ps1 -Repository parsico/Qarch
ctest --test-dir build --output-on-failure
powershell -File scripts/build_installer.ps1
```

See [release workflow](docs/GITHUB_RELEASES.md) for publishing updates and checksums.
The bundled core is a prebuilt binary; `scripts/build_core.ps1 -CoreSrc <path>`
requires a separately supplied compatible Go core source tree.
Third-party notices and licenses remain alongside their dependencies and assets.
