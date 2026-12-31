# Qarch for macOS — 1.1.1-macos.7

A native macOS 13+ application with a universal Apple Silicon and Intel binary.
[Download the universal ZIP](https://github.com/parsico/Qarch/releases/download/v1.1.1-macos.7/Qarch-macOS-universal-1.1.1-macos.7.zip) · [Release notes](RELEASE_NOTES.md)

## Install

Extract Qarch-macOS-universal-1.1.1-macos.7.zip and move Qarch.app into Applications. The application is ad-hoc signed,
not Apple Developer ID signed or notarized. macOS may require explicit approval
in System Settings > Privacy & Security. No Apple security settings are changed
by the app or installer. Review the source before approving an administrator prompt.

## Connect

Paste an HTTPS subscription URL in Import and choose Sync. Profiles also accepts
server links, Base64 lists, WireGuard and sing-box outbounds. To repair an HTTP
proxy saved by an earlier import, right-click it, choose Replace with subscription
and paste the original URL. A failed refresh keeps the previous servers.
Select a row to use it on Connect. Use Connect or Stop on the row to switch
connections. Test checks TCP latency for the visible servers. Sync refreshes
the selected subscription or all subscriptions when All servers is selected.
The default listener is HTTP/SOCKS on 127.0.0.1:2080.

Select **System Proxy** on the dashboard to configure HTTP/HTTPS
proxy settings after macOS authorization. Otherwise configure your application
manually to use the local proxy. Original network-service proxy settings are
saved before changes and restored on disconnect or normal app exit. After a
crash, reopen Qarch and use Restore system proxy. Settings changed by another
application are not overwritten during restoration. Keep Qarch open while using it.

Profiles, subscriptions and preferences are saved in
~/Library/Application Support/Qarch with owner-only permissions. Exported backups
contain server credentials, as do profile QR codes. Keep them private.

## TUN VPN

Select TUN VPN on the dashboard and disconnect any existing VPN first. New installs
default to TUN. Upgrades preserve the previously selected proxy mode. Qarch checks
Apple's HTTPS success page through the selected server before asking macOS for
administrator permission. A separate, hash-checked copy of QarchCore runs with a
fixed dual-stack TUN configuration and forwards to the loopback SOCKS listener.
Only the user process reads profiles. Server bootstrap uses direct DNS over HTTPS
on the original interface. Captured DNS uses the relay with Cloudflare or Quad9.
The app checks both routes and repeats the HTTPS request through system routing.
Disconnect and reconnect after changing networks.
While Qarch stays open, a helper can restart the same tunnel configuration
without another prompt. Disconnect stops the tunnel. Quit ends the helper.
Changing the tunnel settings may require approval again. System Proxy uses
macOS network authorization. Qarch never stores the administrator password.

## Included

- Native five-tab SwiftUI interface with dark/light appearance and compact layout
- Shared C import/export and outbound generation from the Windows project
- QarchCore for macOS, built from source with sing-box 1.14.12
- VLESS, VMess, Trojan, Shadowsocks, Hysteria2, TUIC, AnyTLS and WireGuard where
  supported by the pinned engine and imported options; configuration validation
  rejects incompatible options before a connection is reported as ready
- Manual and optional hourly HTTPS subscription refresh; direct domain/IP/CIDR and private-network rules
- Local connection-event log, TCP handshake latency, backup import/export
- GitHub macOS release checks at startup and hourly while enabled; manual installation
- Core shutdown when the application closes its parent pipe, including app crashes

## Current limits

The VPN does not provide a kill switch. If the relay exits or the route changes,
traffic can resume outside the VPN. No DNS leak guarantee is provided.
Network > App routing accepts exact executable names for blocking or direct routing
in TUN mode. Include helper processes separately. Block rules take priority. DNS
stays on the relay. Process detection is best effort, so these rules cannot serve
as a firewall. Unmatched flows follow the ordinary routing rules.
Activity shows QarchCore sockets and process byte counters in proxy mode. Network > Sharing enables a separate authenticated proxy on a selected private LAN address for trusted networks. It requires proxy configuration on each device.
Xray 26.12.22 handles VLESS, VMess, Trojan and Shadowsocks links. QarchCore handles routing, TUN, LAN sharing and other protocols. A random authenticated SOCKS listener connects the processes on loopback. Sources are available at https://github.com/XTLS/Xray-core/tree/v26.12.22.
No WFP, automatic Wi-Fi hotspot or automatic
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
appropriate macOS privileges. Never run untrusted profiles as administrator.
The engine attribution and license are in core/macos/NOTICE.md.
