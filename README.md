# cclash

[![CI](https://github.com/tzhaos/cclash/actions/workflows/ci.yml/badge.svg)](https://github.com/tzhaos/cclash/actions/workflows/ci.yml)
[![C++23](https://img.shields.io/badge/C%2B%2B-23%20Modules-00599C.svg)](https://en.cppreference.com/w/cpp/23)
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20x64%20%7C%20Android%2015%2016KB-2563EB.svg)](#requirements)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

**English** | [简体中文](README.zh-CN.md)

Cross-platform **Windows 11 & Android 15 (16 KB page-size)** native proxy client written in **100% pure C++23 Named Modules** (`import std;`), powered by our built-in native [**cproxy**](https://github.com/tzhaos/cproxy) kernel with **zero Go runtime** (`~7.1 MiB` Windows executable, `< 10 MiB` Android Release APK with embedded GeoIP/GeoSite, and `~7.5 MiB` Android `:vpn` Private Dirty RAM).

---

## C++23 Stack Overview

| Layer | Repository | Module / Target | Role |
| :---: | :--- | :--- | :--- |
| **L0** | [cstd](https://github.com/tzhaos/cstd) | `std` (`cstd_android`) | Cross-platform C++23 `import std;` toolchain glue |
| **L1** | [cbase](https://github.com/tzhaos/cbase) | `cbase` | Headless OS, crypto, HTTP, ZIP, updater, tray & installer foundation |
| **L2** | [cgui](https://github.com/tzhaos/cgui) | `cgui` | GPU-accelerated C++23 UI rendering & Yoga Flexbox engine |
| **L3** | [cgui_kit](https://github.com/tzhaos/cgui_kit) | `cgui.kit` (`cgui_kit`) | Cross-platform UI widgets, themes, virtualized tables & charts |
| **L4** | [cproxy](https://github.com/tzhaos/cproxy) | `cproxy` | Pure C++23 proxy, routing, GeoIP/GeoSite, FakeIP DNS & lwIP TUN kernel |
| **L5** | **[cclash](https://github.com/tzhaos/cclash)** | `cclash.*` | Native Windows & Android proxy client |

---

## Key Capabilities

- **Zero-Go Native Engine (`cproxy 1.0.0`)**: Runs `cproxy::ProxyKernel` directly in-process on Windows and inside an isolated low-RAM `:vpn` process (`libcproxy_vpn.so`, `CClashVpnService` + `CProxyBridge`) on Android, with full Clash/Mihomo YAML compatibility across Shadowsocks, SS-2022, Trojan, VMess, VLESS + Vision + Reality, Hysteria2 + Salamander, and TUIC v5.
- **Shared Application Brain & Bilingual UI (`cclash.core` + `cclash.app` + `cclash.ui.common`)**: Unified `SessionController`, `StateProjector`, `i18n` (`简体中文` / `English` live switching), `TrafficStatsEngine`, and theme/icon system shared cleanly between Windows and Android.
- **Complete Cross-Platform Feature Set**:
  - **Overview & Live Telemetry**: Real-time upload/download curve, active connection count, quick mode switching (`Rule` / `Global` / `Direct`), exit IP check, and subscription quota card.
  - **Nodes & Multi-Level Fixed Region Lock**: Policy group rail, managed vs native group badges, vector region flags, concurrent single/group/global latency probes, and cross-subscription fixed-region failover (`AutoFallback` / `StrictBlock`).
  - **Multi-Subscription Fusion & Fail-Safe Guard**: Primary/backup subscription fusion, URI/Base64 decoder, pre-flight config validation, and automatic last-known-good rollback.
  - **Rules, Smart DNS & Traffic Analytics**: 3-stage routing pipeline (`Custom › Built-in 28 Packs › Subscription`), FakeIP & DoH/DoT latency probing, real-time connections with native Android/Windows app icons, per-app/domain/IP/node traffic stats, and 32-site website reachability probe with real favicons.
  - **WebDAV Sync, Per-App Proxy & CLI/MCP**: Vendor-neutral WebDAV snapshots, Android per-app whitelist/blacklist + Quick Settings tile + boot restore, Windows UAC TUN handover + `cclash-setup` installer + `cclash-cli` JSON/MCP interface.

---

## Repository Layout

```text
cclash/
├── android/                     # Gradle Android 15 16KB app (`MainActivity`, `CClashVpnService`, `CProxyBridge`)
├── apps/
│   ├── cclash/                  # Windows GUI entrypoint
│   ├── cclash-cli/              # Headless JSON CLI & MCP server
│   └── cclash-setup/            # Native Windows self-extracting installer
├── assets/
│   ├── app-icon/                # Windows launcher & 4-state tray icons
│   └── core/                    # Offline GeoIP & GeoSite databases
├── design/                      # Native editable FigCraft (`.figcraft`) design SSOT & exports
├── include/cclash/              # Public headers (`domain/`, `infra/`, `engine/`, `app/`, `ui/`)
├── packaging/                   # Geodata staging, Windows ZIP/Setup/MSI packaging & WiX spec
├── src/
│   ├── cclash_core.ixx          # `export module cclash.core;`
│   ├── domain/                  # Models, i18n, rule packs & text utilities
│   ├── infra/                   # JSON, HTTP/WS networking, `os_win32.cpp` & `os_android.cpp`
│   ├── engine/                  # `KernelEngine`, `KernelSupervisor`, `KernelRpcClient`, YAML, DNS, stats
│   ├── app/                     # `export module cclash.app;` (`SessionController`, `StateProjector`)
│   ├── ui/                      # Shared `cclash.ui.common` & Windows `cclash.ui` views
│   └── android/                 # Modular Android `cclash.android` (`host/`, `shell/`, `views/`)
├── tests/                       # `cclash_core_portable_tests`, `cclash_tests`, `kernel_regression_tests`
├── xmake/                       # Modular Xmake target definitions
└── xmake.lua
```

---

## Requirements

- **Sibling Dependencies**: `../cstd`, `../cbase`, `../cgui`, `../cgui_kit`, `../cproxy` (with `cproxy` BoringSSL & QUIC prebuilts generated)
- **Windows**: Windows 10 / 11 (x64), Visual Studio 2022+ (MSVC C++23 Modules), Xmake 3.0.0+
- **Android**: Android SDK 36, Android NDK `30.0.16248370` (API 29+, `c++_static`, 16 KB `PT_LOAD`), JDK 17

---

## Build & Test

### Windows x64

```powershell
# 1. Stage offline GeoIP/GeoSite databases
pwsh -NoProfile -File packaging/stage-geodata.ps1

# 2. Configure & build Release targets (/W4 /permissive-)
$env:XMAKE_CONFIGDIR = ".xmake-win64"
xmake f -p windows -a x64 -m release -y
xmake build cclash
xmake build cclash-cli
xmake build cclash-setup
xmake build cclash_core_portable_tests
xmake build cclash_tests
xmake build kernel_regression_tests

# 3. Run full test suites
xmake run cclash_core_portable_tests
xmake run cclash_tests
xmake run kernel_regression_tests
```

### Android (`arm64-v8a` & `x86_64`, Android 15 16 KB)

```powershell
# 1. Build stripped 16KB-aligned native libraries (`libcclash_android.so` + `libcproxy_vpn.so`)
pwsh -NoProfile -File android/build-native.ps1 -Mode release -Abis "arm64-v8a,x86_64"

# 2. Build signed Release APKs (< 10 MiB each with embedded geodata)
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

Release outputs:
- Windows: `dist/release/cclash-setup-windows-x64.exe`, `cclash-windows-x64-portable.zip`, `cclash-windows-x64.msi`, `SHA256SUMS.txt`
- Android: `android/app/build/outputs/apk/release/app-arm64-v8a-release.apk`, `app-x86_64-release.apk`

---

## License

Released under the [MIT License](LICENSE).
