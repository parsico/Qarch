# QarchCore for macOS

QarchCore is a separate Go executable with Qarch-specific configuration validation,
readiness events, parent-process lifetime monitoring and bounded shutdown.
It embeds **sing-box v1.14.12**; it is not an independent implementation of
its protocols or cryptography. The sing-box copyright and license are preserved
in SING-BOX-LICENSE; the GPL text is in LICENSE. Upstream: https://github.com/SagerNet/sing-box/tree/v1.14.12

The new Go wrapper is distributed under GPL-3.0-or-later. This notice does not
change the licenses of existing Qarch sources or other dependencies.
The app and core are separate executables. Dependency versions and checksums
are recorded in go.mod and go.sum; packaged binaries include module provenance
and dependency license files. Corresponding Qarch wrapper source is in
https://github.com/parsico/Qarch/tree/main/core/macos and the release source archive.

No Windows executable, Cronet DLL, private signing identity or hosted VPN service
is needed by this macOS build. No custom cryptography is implemented here.
