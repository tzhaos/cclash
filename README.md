# cclash

[![CI](https://github.com/tzhaos/cclash/actions/workflows/ci.yml/badge.svg)](https://github.com/tzhaos/cclash/actions/workflows/ci.yml)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

Native Windows **Mihomo (Clash Meta)** proxy desktop client written in **pure C++23** on top of [**cgui**](https://github.com/tzhaos/cgui), [**cgui-kit**](https://github.com/tzhaos/cgui-kit), and [**caffe**](https://github.com/tzhaos/caffe).

---

## Highlights

- **Pure C++23 & GPU-Accelerated Native Stack (`cgui` + `cgui-kit` + `caffe`)**:
  - Built with C++23 Named Modules, native Windows 11 DirectWrite typography (`Segoe UI Variable Text` with automatic Windows 10 `Segoe UI` and CJK `Microsoft YaHei UI` fallback, plus `Consolas` strictly for raw logs and YAML editing), Yoga Flexbox layout, spring-animated geometry transitions, and 5 interchangeable rendering backends (`D3D11`, `D3D12`, `Vulkan`, `OpenGL`, and headless `CPU`).
  - Powered by [**caffe**](https://github.com/tzhaos/caffe) for native Windows system integration: interactive self-extracting setup & uninstaller (`CCSETUP2` SHA-256 PE overlay), thread-isolated multi-state system tray & sleep-resume observer, registry/autostart/custom URI scheme (`clash://`), named-pipe single-instance IPC, DPAPI user-bound secret encryption, and `SHA256SUMS`-verified self-updates.
- **Native `cgui` Interactive Installer & Windows 11 In-App OOBE**:
  - `cclash-setup-windows-x64.exe` launches a crisp `520×336` native `cgui` installer UI (install path picker, required space estimate, desktop/start-menu shortcuts, automatic UAC elevation for protected directories) while keeping `--auto-update`, `--silent`, `--uninstall-quiet`, and `--sandbox-test` unattended.
  - First launch enters a 3-scene in-app Windows 11 OOBE initialization flow (automatic OS language detection, optional URL/file or consent-gated local Clash subscription import, and core preferences — individually skippable or 1-click skip-all) that transitions straight into the live workbench.
- **Instant In-Place TUN Elevation & Handover**:
  - Enabling `TUN` from an unprivileged desktop session prompts UAC in place, launches the elevated background `cclash --tun-service` worker over authenticated Named-Pipe IPC, and activates `Mihomo` TUN immediately without closing or restarting the GUI.
- **10-Page Workbench (`1040×680` default, fluid `840×560` to 4K)**:
  1. **Overview (`概览`)**: Optically centered empty-subscription starter, status bar (`系统代理`, `TUN`, `规则 / 全局 / 直连`), live dual-curve throughput sparkline, exit IP & subscription quota card, quota/expiry/URL rescue banner, and policy group cards.
  2. **Nodes (`节点`)**: Group rail with **`托管`** managed vs **`自动`** subscription-native badges, crisp native vector mini-flags (`18×13` / `15×11`, zero emoji), dual-entry multi-level **Fixed Region Lock** (`固定地区 [托管]` cross-sub/single-sub pool + one-click primary group region lock), latency/name sorting, timeout filtering, and single-node, per-group, or global concurrent latency probing.
  3. **Profiles (`订阅`)**: Single & multi-subscription fusion (`主力 / 备用 / 停用`), Base64 & raw proxy URI decoder (`vless://`, `trojan://`, `ss://`, `vmess://`, `hysteria2://`, `tuic://`, `socks5://`), 5-state subscription health verification, and pre-flight connectivity canary (`防断网保护`).
  4. **Rules (`规则`)**: Symmetrical 3-stage pipeline (`自定义规则 › 内置规则 › 订阅规则`) with independent master switches, **28 atomic built-in rule packs** across 10 categories, `[卡片 | 列表]` × `[简略 | 详细]` white-box inspection, and `O(1)` copy-on-write virtualized browsing for 10,000+ subscription rules.
  5. **DNS (`DNS`)**: Dedicated Smart DNS workspace with concurrent/fastest/manual upstream strategies, domestic & overseas DoH/DoT/UDP latency probing, and Fake-IP bypass chips.
  6. **Connections (`连接`)**: Virtualized active socket table, optional localized Chinese rule/policy terms, instant process/host/rule filtering, connection inspector, and one-click rule creation.
  7. **Diagnostics (`诊断`)**: 3-layer concurrent network diagnosis (local config / local network / subscription & exit nodes) with root-cause attribution and one-click repair.
  8. **Logs (`日志`)**: Virtualized `Consolas` monospace kernel log stream with level filtering and search.
  9. **Sync (`同步`)**: Vendor-neutral WebDAV workspace with clickable endpoint pill, symmetrical `2 | 2` vector icon toolbar (`[导出] [恢复] | [拉取] [上传]`), and multi-device snapshot history.
  10. **Settings (`设置`)**: Width-clamped (`460px..560px`) single-column stream of **11 focused sections** (`外观 · 常规 · 系统代理 · 端口 · 传输 · TUN · 订阅 · 路由 · 同步 · 更新 · 内核`) with an **11-Key Hover-Expand Piano-Key Outline Navigator**, 12×4 Light & Dark theme presets, configurable hourly schedules, multi-level fixed region policy (`关闭 | 当前订阅 | 跨订阅`, `故障才切 | 择优自动`, `严格阻断 | 回退他区`), and TUN process/CIDR whitelist or blacklist scope.
- **CLI & MCP Server (`cclash-cli`)**:
  - Headless JSON CLI and Model Context Protocol (MCP) server for automated diagnostics, profile management, and proxy control.

---

## Build & Package

Requires **Windows 10 / 11 (x64)**, **Visual Studio 2022+ (MSVC C++23 Modules)**, and [**Xmake 2.9.8+ / 3.0+**](https://xmake.io), with `cgui`, `cgui-kit`, and `caffe` placed as sibling directories (`../cgui`, `../cgui-kit`, `../caffe`):

```powershell
# 1. Stage built-in Mihomo kernel and offline GeoIP/GeoSite databases
pwsh -File packaging/stage-mihomo.ps1

# 2. Configure & build all targets (/W4 /permissive-)
xmake f -p windows -a x64 -m release -y
xmake build -r cclash_ui
xmake build -y

# 3. Run core, headless @2x UI parity, and live Mihomo integration test suites
xmake run cclash_tests

# 4. Package release deliverables (Setup EXE + Portable ZIP + MSI + SHA256SUMS.txt)
pwsh -File packaging/package-windows.ps1 -Arch x64
```

---

## License

Released under the [MIT License](LICENSE).
