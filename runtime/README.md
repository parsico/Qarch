# Windows runtime dependencies

Download Qarch-build-dependencies.zip from the Qarch 1.1.0 GitHub release
and extract it into the repository root before building the installer.
The archive provides runtime/QarchCore.exe, libcronet.dll, libwinpthread-1.dll
and assets/fonts/AppleColorEmoji.ttf. These binaries are excluded from Git
to keep source transfers small. The release installer already includes them.

To rebuild the compatible core from a separately supplied source tree, use
`scripts/build_core.ps1 -CoreSrc <path>`.
