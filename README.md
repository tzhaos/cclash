# cclash

[![CI](https://github.com/tzhaos/cclash/actions/workflows/ci.yml/badge.svg)](https://github.com/tzhaos/cclash/actions/workflows/ci.yml)
[![C++23](https://img.shields.io/badge/C%2B%2B-23%20Modules-00599C.svg)](https://en.cppreference.com/w/cpp/23)
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20x64%20%7C%20Android%2015%2016KB-2563EB.svg)](#requirements)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**English** | [简体中文](README.zh-CN.md)

Cross-platform **Windows 11 & Android 15 (16 KB page-size)** native proxy client (`v0.2.5`) written in **C++23 Named Modules** (`import std;`), powered by the pinned [**Mihomo**](https://github.com/MetaCubeX/mihomo) (`v1.19.36`) kernel with offline GeoIP and GeoSite data.

---

## C++23 & Kernel Stack Overview

| Layer | Repository / Path | Module / Target | Role |
| :---: | :--- | :--- | :--- |
| **L0** | [cstd](https://github.com/tzhaos/cstd) | `std` (`cstd_android`) | Cross-platform C++23 `import std;` toolchain glue |
| **L1** | [cbase](https://github.com/tzhaos/cbase) | `cbase` | Headless OS, crypto, HTTP, ZIP, updater, tray & installer foundation |
| **L2** | [cgui](https://github.com/tzhaos/cgui) | `cgui` | GPU-accelerated C++23 UI rendering & Yoga Flexbox engine |
| **L3** | [cgui_kit](https://github.com/tzhaos/cgui_kit) | `cgui.kit` (`cgui_kit`) | Cross-platform UI widgets, themes, virtualized tables & charts |
| **L4** | `core/mihomo/` | `mihomo.exe` / `libmihomo_vpn.so` | Pinned `MetaCubeX/mihomo v1.19.36` proxy, routing, FakeIP DNS & TUN kernel |
| **L5** | **[cclash](https://github.com/tzhaos/cclash)** | `cclash.*` | Native Windows & Android proxy client |

---

## Key Capabilities

- **Unified Mihomo Kernel (`v1.19.36`)**:
  - **Windows**: Runs bundled `resources/core/mihomo.exe` as an isolated child process bound to a Windows Job Object (`KILL_ON_JOB_CLOSE`), controlled over authenticated loopback REST/WebSocket (`127.0.0.1:<port>` + Bearer token), with `cclashTunService` privilege handover for Wintun TUN mode.
  - **Android** runs `libmihomo_vpn.so` in the separate `:vpn` service process. The service confirms rule reloads. Changing per-app routing, IPv6 or the MTU requires replacing the system VPN interface and may interrupt existing connections. After upgrading, connect once in the app. The tile, widget and boot receiver use only the confirmed VPN revision in `settings.json`.
- **Shared Application Brain & Bilingual UI (`cclash.core` + `cclash.app` + `cclash.ui.common`)**: Unified `SessionController`, `StateProjector`, `i18n` (`简体中文` / `English` live switching), `TrafficStatsEngine`, and theme/icon system shared cleanly between Windows and Android.
- **Complete Cross-Platform Feature Set**:
  - **Desktop v2 & Android v4 UI**: 9-item 3-group desktop sidebar (`Overview / Nodes / Profiles` | `Rules / Connections / Stats` | `Diagnostics / Logs` + bottom `Settings`) with flat 5-section Settings sidebar (embedding DNS and Sync), `Ctrl+K` command palette with direct page entries, 1-screen onboarding with explicit-consent local client discovery, Android v4 unified `节点筛选` bottom sheet, 4-item connection action sheet, 2×1 AppWidget, and bank/remote-control per-app direct preset.
  - **Overview** shows kernel state, the selected node, proxy controls, live transfer rates, connection count and subscription quota. Check the exit IP from the port menu or the `Ctrl+K` command palette.
  - **Nodes** supports sorting by latency or name, filtering by region, region locking and latency measurements. Fresh installations keep connections open by default. With disconnect on switch enabled, the app only targets connections observed on the old node and group before switching.
  - **Configuration changes** can use Mihomo validation and network probes on Windows. On Android the VPN service reports the result of applying the configuration and keeps the current listener on a parse error. Windows applies eligible changes with a partial update and blocks handover while UDP sessions are active. Android reuses the protocol stack across compatible interface changes. Port rebinding, interface replacement and full core reloads can still interrupt traffic.
  - **Rules, Smart DNS & Traffic Analytics**: 3-tab rules view (`Custom | Built-in | Subscription`) with a single `Enabled` toggle for the active tab, 11-category rail for 28 built-in packs (`Compact`/`Detailed` and `Cards`/`List` views), virtualized 12k-row subscription rules, FakeIP & DoH/DoT latency probing, real-time connections with native app icons and 3-item right-click menu (`Direct App` / `Direct Domain` / `Close`), per-app/domain/IP/node traffic stats, and 32-site reachability probe.
  - **LAN QR Transfer, WebDAV Sync & CLI/MCP**: One-time AES-256-GCM LAN QR config transfer (180 s TTL, pure C++23 QR encoder on Windows + ZXing scanner on Android), conditional WebDAV snapshot uploads, Android Quick Settings tile & boot restore, Windows UAC TUN handover + `cclash-setup` installer + `cclash-cli` JSON/MCP interface.

**Upgrade notes**  Back up the data directory before the first launch. The app combines local settings and the profile index in `settings.json`. Older versions cannot read this layout. Reinstall an existing Windows TUN service. Upgrade every device sharing a WebDAV destination. Replacing an existing archive requires a server that honors conditional writes and returns a strong ETag. The default node TLS fingerprint is opt-in. Individual node choices are preserved.

---

## Repository Layout

```text
cclash/
├── android/                     # Gradle Android 15 16KB app (`MainActivity`, `CClashVpnService`, `MihomoBridge`)
├── apps/
│   ├── cclash/                  # Windows GUI entrypoint
│   ├── cclash-cli/              # Headless JSON CLI & MCP server
│   └── cclash-setup/            # Native Windows self-extracting installer
├── assets/
│   ├── app-icon/                # Windows launcher & 4-state tray icons
│   └── core/                    # Built `mihomo.exe` & offline GeoIP/GeoSite databases
├── core/mihomo/                 # Self-contained Go module for Mihomo v1.19.36 (`cmd/mihomo` + `android/` JNI)
├── design/                      # Native editable FigCraft (`.figcraft`) design SSOT & exports
├── include/cclash/              # Public headers (`domain/`, `infra/`, `engine/`, `app/`, `ui/`)
├── packaging/                   # Mihomo builder, geodata staging, Windows ZIP/Setup/MSI packaging & WiX spec
├── src/
│   ├── cclash_core.ixx          # `export module cclash.core;`
│   ├── domain/                  # Models, i18n, rule packs & text utilities
│   ├── infra/                   # JSON, HTTP/WS networking, `os_win32.cpp` & `os_android.cpp`
│   ├── engine/                  # `KernelEngine`, `KernelSupervisor`, `KernelRpcClient`, YAML, DNS, stats
│   ├── app/                     # `export module cclash.app;` (`SessionController`, `StateProjector`)
│   ├── ui/                      # Shared `cclash.ui.common` & Windows `cclash.ui` views
│   └── android/                 # Modular Android `cclash.android` (`host/`, `shell/`, `views/`)
├── tests/                       # `cclash_core_portable_tests`, `cclash_tests`
├── xmake/                       # Modular Xmake target definitions
└── xmake.lua
```

---

## Requirements

- **Sibling Dependencies**: `../cstd`, `../cbase`, `../cgui`, `../cgui_kit`
- **Go Toolchain**: Go 1.27+ (builds `core/mihomo` for Windows `mihomo.exe` and Android `libmihomo_vpn.so`)
- **Windows**: Windows 10 / 11 (x64), Visual Studio 2022+ (MSVC C++23 Modules), Xmake 3.0.0+
- **Android**: Android SDK 36, Android NDK `30.0.16248370` (API 29+, `c++_static`, 16 KB `PT_LOAD`), JDK 17

---

## Build & Test

### Windows x64

```powershell
# 1. Build Mihomo v1.19.36 & stage offline GeoIP/GeoSite databases
pwsh -NoProfile -File packaging/build-mihomo.ps1 -Arch x64
pwsh -NoProfile -File packaging/stage-geodata.ps1

# 2. Configure & build Release targets (/W4 /permissive-)
$env:XMAKE_CONFIGDIR = ".xmake-win64"
xmake f -p windows -a x64 -m release -y
xmake build cclash
xmake build cclash-cli
xmake build cclash-setup
xmake build cclash_core_portable_tests
xmake build cclash_tests

# 3. Run full test suites (includes real Mihomo lifecycle, mihomo -t & TUN service IPC handover)
xmake run cclash_core_portable_tests
xmake run cclash_tests
```

### Android (`arm64-v8a` & `x86_64`, Android 15 16 KB)

```powershell
# 1. Build stripped 16KB-aligned native libraries (`libcclash_android.so` + `libmihomo_vpn.so`)
pwsh -NoProfile -File android/build-native.ps1 -Mode release -Abis "arm64-v8a,x86_64"

# 2. Build APKs. Without the original signing configuration these are unsigned.
Push-Location android
.\gradlew.bat clean assembleRelease
Pop-Location
```

---

## Packaging & Release

```powershell
# Windows: Direct-EXE Setup + Portable ZIP + optional WiX MSI + SHA256SUMS.txt
pwsh -NoProfile -File packaging/package-windows.ps1 -Arch x64
```

Windows release output in `dist/release/` includes `cclash-setup-windows-x64.exe`, `cclash-windows-x64-portable.zip`, `cclash-windows-x64.msi` (WiX) and `SHA256SUMS.txt`.

The [release workflow](.github/workflows/package.yml) builds Windows x64 and unsigned Android artifacts on version tags or manual dispatch. It pins sibling libraries and the Android NDK. The Android job uses the checksum of the LF-normalized `std.cppm` in the pinned cstd commit. Android APKs without the release signing key are build artifacts only and cannot be installed directly.

---

## License

Released under the [MIT License](LICENSE).
