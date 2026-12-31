<p align="center"><img src="resources/qarch_brand.svg" width="68" alt="Qarch logo"></p>

<h1 align="center">Qarch - Proxy &amp; TUN Client</h1>

<p align="center">A native Windows and macOS client for managing proxy profiles, tunnel connections and network rules in one compact interface.</p>

<p align="center">
<a href="https://github.com/parsico/Qarch/releases/download/v1.1.0/QarchDesktop-Setup-1.1.0.exe">Download for Windows</a> · <a href="https://github.com/parsico/Qarch/releases/download/v1.1.1-macos.6/Qarch-macOS-universal-1.1.1-macos.6.zip">Download for macOS</a> ·
<a href="README.fa.md">راهنمای فارسی</a> ·
<a href="https://github.com/parsico/Qarch/issues">Report an issue</a>
</p>

<p align="center">
<img src="https://img.shields.io/github/v/release/parsico/Qarch?color=008aff&label=release" alt="Latest Qarch release">
<img src="https://img.shields.io/badge/platform-Windows_x64-008aff" alt="Windows x64">
<img src="https://img.shields.io/badge/language-C99-5965a8" alt="Written in C99">
</p>

![Qarch native Windows proxy and TUN client showing Connect and Profiles](docs/images/qarch-banner.png)

**Your profiles. Your routing. One focused window.** Qarch brings connection controls, subscriptions, latency checks and network tools together in a fixed 420 × 760 desktop window, with dark and light themes.

[Get started](#get-started) · [Features](#features) · [Screenshots](#screenshots) · [Build from source](#build-from-source) · [FAQ](#faq)

## Download

| Platform | Availability | Download |
| --- | --- | --- |
| Windows x64 | Installer available | [Windows installer](https://github.com/parsico/Qarch/releases/download/v1.1.0/QarchDesktop-Setup-1.1.0.exe) |
| macOS 13+ | Apple Silicon + Intel | [Universal ZIP](https://github.com/parsico/Qarch/releases/download/v1.1.1-macos.6/Qarch-macOS-universal-1.1.1-macos.6.zip) · [Setup and limitations](https://github.com/parsico/Qarch/releases/tag/v1.1.1-macos.6) |

The Windows installer bundles the runtime dependencies. Qarch is a client: **bring your own server configuration or subscription**. It does not include a VPN service or free servers.

## Features

| Area | What you can do |
| --- | --- |
| Connect | Connect or disconnect, view session time and transfer rates, switch System Proxy or TUN mode |
| Profiles | Import server links, organize groups and subscriptions, search, test latency, copy configurations and share QR codes |
| Activity | Inspect active connections, logs and core status |
| Network | Configure routing, IP/domain bypass, DNS, protection settings and Wi-Fi sharing |
| Settings | Choose appearance, manage preferences and backups, check for updates |

Profile handling includes formats such as VLESS, Trojan, Hysteria2, TUIC and WireGuard. Connection behavior depends on the bundled core, server configuration and selected mode.

### Small details that make daily use easier

- Click a server row to connect; click the connected row again to disconnect.
- Click a flag to select profiles for batch actions, or right-click a row for configuration actions.
- Open profile search with the magnifying-glass button; keep it tucked away when you do not need it.
- Read latency at a glance: green below 500 ms, amber from 500 to 999 ms, red at 1000 ms or above.
- Keep your preferred dark or light appearance in a compact interface with Iconsax icons.

## Screenshots

These images are rendered by Qarch's own UI renderer using bundled demo profiles. Server names, connection states, speeds and latency values are illustrative, not live service measurements. The mobile-sized layout is a Windows desktop window, not an Android or iOS app.

| Connect | Profiles | Network |
| :---: | :---: | :---: |
| <img src="docs/images/connect.png" width="260" alt="Qarch Connect screen with session timer, System Proxy and TUN controls"> | <img src="docs/images/profiles.png" width="260" alt="Qarch server profiles with country flags, selection rings and colored ping values"> | <img src="docs/images/network.png" width="260" alt="Qarch Network screen with routing, DNS and bypass controls"> |

| Activity | Settings | Light theme |
| :---: | :---: | :---: |
| <img src="docs/images/activity.png" width="260" alt="Qarch Activity screen for active network connections"> | <img src="docs/images/settings.png" width="260" alt="Qarch Settings screen and application preferences"> | <img src="docs/images/light-theme.png" width="260" alt="Qarch compact connection dashboard in light theme"> |

## Get started

1. Download the Windows x64 installer from [Releases](https://github.com/parsico/Qarch/releases/tag/v1.1.0) and install Qarch.
2. Open **Profiles** and import your own server link or subscription.
3. Choose the appropriate **System Proxy** or **TUN** mode for your setup.
4. Click a server row to connect. Click that connected row again to disconnect.
5. Use **Network** for routing, bypass and DNS settings; use **Activity** to inspect connections and logs.

Windows may request administrator permission for installation and privileged networking operations. Before installing a newer version, fully exit Qarch from the system tray. The current installer is unsigned.

## In-app update notifications

GitHub Releases is the update source. GitHub-enabled builds check shortly after startup and every hour while running. You can also check manually in **Settings → Updates**.

A new release produces an in-app notice after a successful check. A closed or offline app checks when it next runs and can reach GitHub. Updates currently open the release page for **manual download and installation**; they are not silently installed.

Older builds without the GitHub feed need one manual installation of a GitHub-enabled release. See the [release and update workflow](docs/GITHUB_RELEASES.md) for maintainers.

## Build from source

### Requirements

- Windows x64, CMake 3.18+, Ninja and MinGW-w64 GCC.
- NSIS if you want to build the installer.
- The matching <code>Qarch-build-dependencies.zip</code> release asset, which contains the prebuilt runtime binaries and emoji font omitted from Git.

Clone the repository, download the dependency archive from [v1.1.0](https://github.com/parsico/Qarch/releases/tag/v1.1.0), and extract it into the repository root. Ensure the build tools are available on your PATH.

~~~powershell
git clone https://github.com/parsico/Qarch.git
cd Qarch
powershell -File scripts/build_release.ps1 -Repository parsico/Qarch
ctest --test-dir build --output-on-failure
powershell -File scripts/build_installer.ps1
~~~

The application uses **C99**, **CUI** and **PlutoSVG**, built with **CMake/Ninja**. Windows integration includes Named Pipe IPC, system proxy configuration, TUN and privileged networking helpers.

| Path | Purpose |
| --- | --- |
| src/ui/ | Interface, state and rendering |
| src/core/ | Profiles, storage, configuration and updates |
| src/sys/ | Windows networking and operating-system integration |
| src/ipc/ | Communication with the bundled core |
| tests/ | Core, UI and Hotspot checks |
| scripts/ | Build, packaging and release tools |

The bundled core is distributed as a prebuilt binary. Rebuilding it with <code>scripts/build_core.ps1 -CoreSrc &lt;path&gt;</code> requires a separately supplied compatible Go core source tree; that source is not included in this repository.

## FAQ

**Does Qarch provide servers?**

No. Supply your own compatible server configuration or subscription.

**Is there a Mac version?**

[Qarch for macOS](macos/README.md) supports Local, System Proxy and TUN VPN on macOS 13+. The app is ad-hoc signed and has no Apple notarization or kill switch.

**Does the compact layout mean this is a mobile app?**

Qarch runs on Windows and macOS desktops.

**Are updates installed automatically?**

No. Detection and notifications are automatic while the app is running; downloading and installing the update is manual.

**Where should I report a problem?**

Open an [issue](https://github.com/parsico/Qarch/issues) with your Qarch version, Windows version, steps to reproduce and redacted logs. Remove subscription URLs, credentials and private server details before sharing.

## Contributing and third-party notices

Focused bug reports and pull requests are welcome. Describe the expected behavior, explain the change and run the relevant checks. For interface changes, include screenshots with demo data.

Third-party components retain their own licenses and notices, including [CUI](third_party/CUI/LICENSE), [PlutoSVG](third_party/plutosvg/LICENSE), [PlutoVG](third_party/plutosvg/plutovg/LICENSE), [Iconsax](assets/iconsax/LICENSE) and [flag-icons](assets/flag-icons-LICENSE). Review the applicable notices before redistributing bundled components. This README does not assign a new license to the project.
