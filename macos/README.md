# Qarch for macOS — Preview 1

A native macOS 13+ application with a universal Apple Silicon and Intel binary.
This is an initial macOS implementation, not a feature-complete Windows port.

## Install

Download Qarch-macOS-universal-1.1.1-preview.1.zip from the macOS preview release,
extract it and move Qarch.app into Applications. The application is ad-hoc signed,
not Apple Developer ID signed or notarized. macOS may require explicit approval
in System Settings > Privacy & Security. No Apple security settings are changed
by the app or installer. Review the source before approving this preview.

## Connect

Import your server links, Base64 subscription, WireGuard configuration or
sing-box outbounds in Profiles. Click a row to connect and click the active row
to disconnect. Right-click for copy, TCP latency and delete actions.
The default listener is HTTP/SOCKS on 127.0.0.1:2080.

Enable **Network > Set macOS system proxy on connect** to configure HTTP/HTTPS
proxy settings after macOS authorization. Otherwise configure your application
manually to use the local proxy. Original network-service proxy settings are
saved before changes and restored on disconnect or normal app exit. After a
crash, reopen Qarch and use Restore system proxy. Settings changed by another
application are not overwritten during restoration. Keep Qarch open while using it.

Profiles, subscriptions and preferences are saved in
~/Library/Application Support/Qarch with owner-only permissions. Exported backups
contain server credentials. This preview uses the macOS DNS resolver; it does
not promise DNS leak protection, a kill switch or system-wide VPN coverage.

## Included

- Native five-tab SwiftUI interface with dark/light appearance and compact layout
- Shared C import/export and outbound generation from the Windows project
- QarchCore for macOS, built from source with sing-box 1.14.12
- VLESS, VMess, Trojan, Shadowsocks, Hysteria2, TUIC, AnyTLS and WireGuard where
  supported by the pinned engine and imported options; configuration validation
  rejects incompatible options before a connection is reported as ready
- Manual HTTPS subscription refresh; direct domain/IP/CIDR and private-network rules
- Local connection-event log, TCP handshake latency, backup import/export
- GitHub macOS release checks at startup and hourly while enabled; manual installation
- Core shutdown when the application closes its parent pipe, including app crashes

## Current limits

The UI supports local/system proxy mode. The engine includes TUN support but
its automatic privileged helper and GUI flow are not implemented in this preview.
No Xray sidecar, WFP, Wi-Fi sharing, per-application enforcement, traffic charts,
active-connection inspector, QR sharing, subscription scheduling or automatic
installer is included. The Windows edition keeps its current features and update channel.
No real external VPN server or privileged network-setting change was tested in CI.

## Build and test on macOS

Requirements: Xcode command-line tools with Swift 5.9+, Go 1.26 and macOS 13+.
Run from the repository root:

```sh
bash macos/build.sh
```

The script tests the shared parser/configuration, native core lifecycle and
actual HTTP traffic through a local mixed proxy. It builds both architectures,
combines them with lipo, ad-hoc signs the bundle, verifies signatures and exports
screenshots of all five tabs in both themes. Outputs are in dist/macos.
GitHub Actions executes the same script on a macOS runner before publishing.

## Core CLI

```sh
Qarch.app/Contents/Helpers/QarchCore check --config configuration.json
Qarch.app/Contents/Helpers/QarchCore run --config configuration.json
```

The core accepts native sing-box configuration. TUN configurations require
appropriate macOS privileges; the GUI does not elevate the core in this release.
The engine attribution and license are in core/macos/NOTICE.md.
