# cclash

[![CI](https://github.com/tzhaos/cclash/actions/workflows/ci.yml/badge.svg)](https://github.com/tzhaos/cclash/actions/workflows/ci.yml)
[![C++23](https://img.shields.io/badge/C%2B%2B-23%20Modules-00599C.svg)](https://en.cppreference.com/w/cpp/23)
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20x64%20%7C%20Android%2015%2016KB-2563EB.svg)](#环境要求)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

[English](README.md) | **简体中文**

面向 **Windows 11 与 Android 15（16 KB 页对齐）** 的跨平台原生代理客户端，全栈使用 **纯 C++23 命名模块（`import std;`）** 编写，内置自研 [**cproxy**](https://github.com/tzhaos/cproxy) 原生内核，**零 Go 运行时依赖**（Windows 单体程序约 `7.1 MiB`，内置完整离线 GeoIP/GeoSite 的 Android Release APK 小于 `10 MiB`，Android `:vpn` 后台进程 Private Dirty 内存约 `7.5 MiB`）。

---

## C++23 技术栈总览

| 层级 | 仓库 | 模块 / 目标 | 职责 |
| :---: | :--- | :--- | :--- |
| **L0** | [cstd](https://github.com/tzhaos/cstd) | `std` (`cstd_android`) | 跨平台 C++23 `import std;` 模块构建配置 |
| **L1** | [cbase](https://github.com/tzhaos/cbase) | `cbase` | 无界面跨平台基础库（文件、加密、HTTP、ZIP、更新、托盘、安装器） |
| **L2** | [cgui](https://github.com/tzhaos/cgui) | `cgui` | GPU 加速 C++23 UI 渲染与 Yoga Flexbox 布局引擎 |
| **L3** | [cgui_kit](https://github.com/tzhaos/cgui_kit) | `cgui.kit` (`cgui_kit`) | 跨平台 UI 组件库、主题系统、虚拟列表与图表 |
| **L4** | [cproxy](https://github.com/tzhaos/cproxy) | `cproxy` | 纯 C++23 代理、分流、GeoIP/GeoSite、FakeIP DNS 与 lwIP TUN 内核 |
| **L5** | **[cclash](https://github.com/tzhaos/cclash)** | `cclash.*` | Windows 与 Android 原生代理客户端 |

---

## 核心能力

- **零 Go 原生内核（`cproxy 1.0.0`）**：Windows 端直接进程内驱动 `cproxy::ProxyKernel`，Android 端运行在独立低内存 `:vpn` 进程（`libcproxy_vpn.so`、`CClashVpnService` + `CProxyBridge`），完整兼容 Clash / Mihomo YAML，覆盖 Shadowsocks、SS-2022、Trojan、VMess、VLESS + Vision + Reality、Hysteria2 + Salamander 与 TUIC v5。
- **双端共享业务大脑与中英双语（`cclash.core` + `cclash.app` + `cclash.ui.common`）**：Windows 与 Android 共享同一套 `SessionController`、`StateProjector`、`i18n`（支持实时 `简体中文 ↔ English` 切换）、`TrafficStatsEngine` 与调色板/图标体系。
- **完整跨平台功能矩阵**：
  - **概览与实时遥测**：实时上下行速率曲线、活动连接数、模式切换（`规则` / `全局` / `直连`）、出口 IP 检测与订阅流量配额卡。
  - **节点与多级固定地区锁定**：策略组侧栏、托管/原生标记、矢量国旗、单节点/单组/全局并发测速，以及跨订阅固定地区策略（`自动回退` / `严格阻断`）。
  - **多订阅融合与防断网保护**：主/备订阅融合、主流代理 URI 与 Base64 解码、配置预检校验及失败自动回滚到上一次可用配置。
  - **规则、智能 DNS 与流量统计**：三段式分流流水线（`自定义规则 › 28 个内置规则包 › 订阅规则`）、FakeIP 与 DoH/DoT 测速、带真实系统应用图标的实时连接与分应用/域名/IP/节点流量统计，以及带真实站点图标的 32 站连通性测速。
  - **WebDAV 同步、分应用代理与 CLI/MCP**：通用 WebDAV 配置快照同步、Android 分应用黑白名单 / 快捷设置磁贴 / 开机恢复、Windows 原地 UAC TUN 移交、`cclash-setup` 原生安装器与 `cclash-cli` JSON/MCP 接口。

---

## 目录结构

```text
cclash/
├── android/                     # Android 15 16KB Gradle 工程（`MainActivity`、`CClashVpnService`、`CProxyBridge`）
├── apps/
│   ├── cclash/                  # Windows GUI 入口
│   ├── cclash-cli/              # 无头 JSON CLI 与 MCP 服务
│   └── cclash-setup/            # Windows 原生自解压安装器
├── assets/
│   ├── app-icon/                # Windows 应用与 4 状态托盘图标
│   └── core/                    # 离线 GeoIP 与 GeoSite 数据库
├── design/                      # FigCraft（`.figcraft`）原生可编辑设计稿与导出图
├── include/cclash/              # 公共头文件（`domain/`、`infra/`、`engine/`、`app/`、`ui/`）
├── packaging/                   # 地理库拉取、Windows ZIP/Setup/MSI 打包与 WiX 配置
├── src/
│   ├── cclash_core.ixx          # `export module cclash.core;`
│   ├── domain/                  # 领域模型、i18n、28 个内置规则包与文本工具
│   ├── infra/                   # JSON、HTTP/WS 网络、`os_win32.cpp` 与 `os_android.cpp`
│   ├── engine/                  # `KernelEngine`、`KernelSupervisor`、`KernelRpcClient`、YAML、DNS、统计
│   ├── app/                     # `export module cclash.app;`（`SessionController`、`StateProjector`）
│   ├── ui/                      # 双端共享 `cclash.ui.common` 与 Windows `cclash.ui` 界面
│   └── android/                 # 模块化 Android `cclash.android`（`host/`、`shell/`、`views/`）
├── tests/                       # `cclash_core_portable_tests`、`cclash_tests`、`kernel_regression_tests`
├── xmake/                       # 模块化 Xmake 目标脚本
└── xmake.lua
```

---

## 环境要求

- **同级依赖**：`../cstd`、`../cbase`、`../cgui`、`../cgui_kit`、`../cproxy`（需先构建 `cproxy` 静态 BoringSSL 与 QUIC 库）
- **Windows**：Windows 10 / 11 (x64)，Visual Studio 2022+（MSVC C++23 模块），Xmake 3.0.0+
- **Android**：Android SDK 36，Android NDK `30.0.16248370`（API 29+，`c++_static`，16 KB `PT_LOAD`），JDK 17

---

## 编译与测试

### Windows x64

```powershell
# 1. 拉取离线 GeoIP / GeoSite 数据库
pwsh -NoProfile -File packaging/stage-geodata.ps1

# 2. 配置并编译 Release 目标（/W4 /permissive-）
$env:XMAKE_CONFIGDIR = ".xmake-win64"
xmake f -p windows -a x64 -m release -y
xmake build cclash
xmake build cclash-cli
xmake build cclash-setup
xmake build cclash_core_portable_tests
xmake build cclash_tests
xmake build kernel_regression_tests

# 3. 运行全套测试
xmake run cclash_core_portable_tests
xmake run cclash_tests
xmake run kernel_regression_tests
```

### Android（`arm64-v8a` & `x86_64`，Android 15 16 KB）

```powershell
# 1. 编译并 strip 16KB 对齐原生库（`libcclash_android.so` + `libcproxy_vpn.so`）
pwsh -NoProfile -File android/build-native.ps1 -Mode release -Abis "arm64-v8a,x86_64"

# 2. 构建签名 Release APK（内置离线地理库，单架构 < 10 MiB）
Push-Location android
.\gradlew.bat clean assembleRelease
Pop-Location
```

---

## 打包与发版

```powershell
# Windows：生成 Direct-EXE 安装器 + 便携 ZIP + 可选 WiX MSI + SHA256SUMS.txt
pwsh -NoProfile -File packaging/package-windows.ps1 -Arch x64
```

发版产物：
- Windows：`dist/release/cclash-setup-windows-x64.exe`、`cclash-windows-x64-portable.zip`、`cclash-windows-x64.msi`、`SHA256SUMS.txt`
- Android：`android/app/build/outputs/apk/release/app-arm64-v8a-release.apk`、`app-x86_64-release.apk`

---

## 开源协议

基于 [MIT License](LICENSE) 发布。
