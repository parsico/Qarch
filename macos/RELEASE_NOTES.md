# Qarch for macOS 1.1.1-macos.7

[Download the universal ZIP](https://github.com/parsico/Qarch/releases/download/v1.1.1-macos.7/Qarch-macOS-universal-1.1.1-macos.7.zip) for macOS 13 or later on Apple Silicon and Intel. Bring your own server or subscription.

## What's new in macos.7

Switching servers or reconnecting can reuse TUN authorization while Qarch stays open and the tunnel configuration stays the same. Disconnect stops the tunnel. Quit ends the helper. Changes to routing or DNS may require approval again. System Proxy now uses macOS network preferences directly. Qarch does not save your password.

## Features carried over from macos.6

- Choose Local for apps configured to use HTTP/SOCKS on 127.0.0.1:2080, System Proxy for apps that follow macOS proxy settings, or TUN VPN for IPv4 and IPv6 routing with encrypted DNS.
- Xray 26.12.22 handles VLESS, VMess, Trojan and Shadowsocks links. QarchCore (sing-box 1.14.12) handles TUN, routing and other supported protocols including WireGuard, Hysteria2 and TUIC.
- Import HTTPS subscriptions and Base64 lists. Failed refreshes keep existing servers. Search groups, compare TCP latency and enable hourly updates.
- Monitor traffic, configure app routing in TUN and share a password-protected proxy on a trusted LAN. Each device needs manual proxy setup.
- Build 6 adds a compact title bar, redesigned menus and text fields, and direct mode selection in both themes.

## Installation and first connection

1. Download the ZIP and SHA256SUMS.txt into one folder. Run `shasum -a 256 -c SHA256SUMS.txt` there. The ZIP must report OK.
2. Disconnect and quit the old version. Extract the ZIP and move Qarch.app to Applications. This build is ad-hoc signed and has no Apple Developer ID or notarization. Review any macOS security prompt before proceeding.
3. In Profiles, import a server link or paste an HTTPS subscription and choose Sync. If an old subscription appears as an HTTP proxy, right-click it, choose Replace with subscription and re-enter the original URL.
4. Select a server and connection mode, then connect. Disconnect other VPNs before TUN and review the administrator prompt. Keep Qarch open during the session.

## Limits

No kill switch or automatic Wi-Fi hotspot. Traffic can resume outside the VPN if the tunnel drops. App rules are best effort. Keep QR codes and backups private. Updates require manual installation.

## راهنمای فارسی

در این نسخه، هنگام تعویض سرور یا اتصال دوباره، تا وقتی برنامه باز و تنظیمات تونل ثابت باشد، Qarch می‌تواند از مجوز قبلی استفاده کند. قطع اتصال تونل را متوقف می‌کند و خروج کامل از برنامه فرایند کمکی را می‌بندد. تغییر DNS یا مسیریابی ممکن است دوباره مجوز بخواهد. رمز مک ذخیره نمی‌شود.

این بسته برای مک‌های اینتل و اپل سیلیکون با macOS 13 به بالا است. پس از بررسی هش، نسخهٔ قبلی را ببندید، فایل را از حالت فشرده خارج کنید و Qarch را به Applications ببرید. امضای برنامه محلی است و تأیید رسمی اپل ندارد.

در Profiles لینک اشتراک خود را وارد کنید و Sync را بزنید. برای برنامه‌ای که پراکسی آن را دستی تنظیم کرده‌اید Local، برای برنامه‌های تابع تنظیمات مک System Proxy و برای مسیریابی سراسری TUN VPN را انتخاب کنید. پیش از فعال کردن TUN سایر VPNها را قطع کنید. برنامه سرور رایگان، قطع‌کن اضطراری اینترنت یا هات‌اسپات خودکار ندارد. با قطع تونل، ترافیک ممکن است از اینترنت عادی عبور کند.

**SHA-256** `c28bea9ca2927681deef6e5bdb498998095c4f693a03acd7574aac134c3731ee`
