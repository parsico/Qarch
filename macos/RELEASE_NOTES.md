## Qarch for macOS — Preview 1

The first native macOS preview of Qarch, with a separate source-built QarchCore
and one universal application for Apple Silicon and Intel Macs running macOS 13+.

### Included

- Compact five-tab native interface with dark and light themes
- Share-link, subscription, WireGuard and sing-box outbound import
- Click-to-connect server rows, copy actions and TCP latency checks
- Local HTTP/SOCKS proxy and optional authorized macOS HTTP/HTTPS proxy setup
- Direct routing for domains, IP/CIDR ranges and private networks
- Backup import/export, local connection events and GitHub update notifications
- Qarch-specific core lifecycle backed by sing-box 1.14.12

### Downloads

Download **Qarch-macOS-universal-1.1.1-preview.1.zip**, extract it and move
**Qarch.app** into Applications. Verify the ZIP using **SHA256SUMS-macOS.txt**.
Screenshots and the corresponding source archive are provided separately.

### Preview status

This is a prerelease, not a feature-complete port of the Windows application.
The app uses local/system proxy mode. Automatic TUN setup, the Xray sidecar,
Windows-specific WFP/Hotspot features and some advanced tools are not included.
The engine supports TUN configurations via its CLI with appropriate privileges.
DNS uses the macOS resolver. There is no claim of system-wide VPN coverage or a kill switch.

The bundle is **ad-hoc signed**, without Apple Developer ID signing or notarization.
macOS may require approval in Privacy & Security. CI verifies local proxy traffic,
configuration handling, app/core lifecycle, both binary architectures and signatures;
external server connectivity and privileged system-proxy changes still require testing
on a personal Mac. See macos/README.md for usage and limitations.

The existing Windows stable release and its update channel are unchanged.
