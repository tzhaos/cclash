# cclash

[![CI](https://github.com/tzhaos/cclash/actions/workflows/ci.yml/badge.svg)](https://github.com/tzhaos/cclash/actions/workflows/ci.yml)
[![C++23](https://img.shields.io/badge/C%2B%2B-23%20Modules-00599C.svg)](https://en.cppreference.com/w/cpp/23)
[![Platforms](https://img.shields.io/badge/Platforms-Windows%20x64%20%7C%20Android%2015%2016KB-2563EB.svg)](#环境要求)
[![License: MIT](https://img.shields.io/badge/License-MIT-blue.svg)](LICENSE)

[English](README.md) | **简体中文**

面向 **Windows 11 与 Android 15（16 KB 页对齐）** 的跨平台原生代理客户端（`v0.2.5`），客户端全栈使用 **C++23 命名模块（`import std;`）** 编写，底层统一采用固定版本的 [**Mihomo**](https://github.com/MetaCubeX/mihomo)（`v1.19.36`）内核，内置离线 GeoIP 和 GeoSite 数据。

---

## C++23 与内核技术栈总览

| 层级 | 仓库 / 路径 | 模块 / 目标 | 职责 |
| :---: | :--- | :--- | :--- |
| **L0** | [cstd](https://github.com/tzhaos/cstd) | `std` (`cstd_android`) | 跨平台 C++23 `import std;` 模块构建配置 |
| **L1** | [cbase](https://github.com/tzhaos/cbase) | `cbase` | 无界面跨平台基础库（文件、加密、HTTP、ZIP、更新、托盘、安装器） |
| **L2** | [cgui](https://github.com/tzhaos/cgui) | `cgui` | GPU 加速 C++23 UI 渲染与 Yoga Flexbox 布局引擎 |
| **L3** | [cgui_kit](https://github.com/tzhaos/cgui_kit) | `cgui.kit` (`cgui_kit`) | 跨平台 UI 组件库、主题系统、虚拟列表与图表 |
| **L4** | `core/mihomo/` | `mihomo.exe` / `libmihomo_vpn.so` | 固定版本 `MetaCubeX/mihomo v1.19.36` 代理、分流、FakeIP DNS 与 TUN 内核 |
| **L5** | **[cclash](https://github.com/tzhaos/cclash)** | `cclash.*` | Windows 与 Android 原生代理客户端 |

---

## 核心能力

- **统一 Mihomo 内核（`v1.19.36`）**：
  - **Windows 端**：内置 `resources/core/mihomo.exe` 作为受守护独立子进程运行，绑定 Windows Job Object（`KILL_ON_JOB_CLOSE`）避免残留进程，通过环回认证 REST/WebSocket（`127.0.0.1:<port>` + Bearer 密钥）控制，并在 TUN 模式下由 `cclashTunService` 提权拉起。
  - **Android 端**在独立 `:vpn` 进程中运行 16 KB 页对齐的 `libmihomo_vpn.so`。普通规则重载由 VPN 服务确认结果。分应用范围、IPv6 或 MTU 变化需要重建系统接口，可能中断已有连接。升级后请先在应用内成功连接一次。磁贴、小组件和开机恢复只读取 `settings.json` 中已确认的 VPN 版本。
- **双端共享业务大脑与中英双语（`cclash.core` + `cclash.app` + `cclash.ui.common`）**：Windows 与 Android 共享同一套 `SessionController`、`StateProjector`、`i18n`（支持实时 `简体中文 ↔ English` 切换）、`TrafficStatsEngine` 与调色板/图标体系。
- **完整跨平台功能**：
  - **桌面端 v2 与 Android v4 界面**：桌面端左侧采用 3 组 9 项直达导航（`概览 / 节点 / 订阅` | `规则 / 连接 / 统计` | `诊断 / 日志` + 底部 `设置`），`设置` 采用扁平 5 分组侧栏（`常规 / 网络与代理 / DNS / 同步 / 高级`），新增 `Ctrl+K` 直达命令面板与单屏首次导入引导（查找本机客户端需先确认授权）；Android 端统一 `节点筛选` 底部弹窗、4 项连接操作表、2×1 桌面小组件与 `银行、远控应用直连` 分应用预设。
  - **概览**显示内核运行状态、所选节点、代理开关、实时速率、连接数和订阅余量。可从左下角端口菜单或 `Ctrl+K` 发起出口 IP 检测。
  - **节点**支持按名称或延迟排序、地区筛选、固定地区与测速。新配置默认保留旧连接。启用“切换节点时断开旧连接”后，仅尝试断开切换前确认经过该策略组和旧节点的连接。
  - **配置切换**在 Windows 上支持 Mihomo 配置检查和网络探测。Android 在应用阶段由 VPN 服务确认，配置解析失败时保留当前监听。Windows 可对受支持的配置差异做局部更新，移交前若检测到活动 UDP 会保留原内核。Android 在接口参数允许时复用协议栈。固定端口重绑、接口替换和内核全量加载仍可能短暂中断流量。
  - **规则、智能 DNS 与流量统计**：三标签页规则界面（`自定义规则 | 内置规则 | 订阅规则`，右侧单个 `启用` 开关控制当前标签页）、11 分类左侧栏与 28 个内置规则包（`简略/详细`、`卡片/列表`、`重置默认`）、虚拟化 12k 订阅规则列表；FakeIP 与 DoH/DoT 测速、带真实系统应用图标与 3 项右键菜单（`直连该应用` / `直连该域名` / `断开连接`）的实时连接、分应用/域名/IP/节点流量统计，以及带真实站点图标的 32 站连通性测速。
  - **局域网扫码传配置、WebDAV 与 CLI/MCP**：基于 AES-256-GCM 的一次性局域网二维码传输（180 秒有效，桌面端纯 C++23 编码 + Android 端 ZXing 扫码）、使用条件写入的 WebDAV 配置快照、Android 快捷设置磁贴与开机恢复、Windows 原地 UAC TUN 移交、`cclash-setup` 原生安装器与 `cclash-cli` JSON/MCP 接口。

**升级提示**　首次打开会把本机设置和订阅索引合入 `settings.json`。升级前请备份数据目录，旧版无法读取新格式。旧版 Windows TUN 服务需要重新安装。多设备同步请统一升级客户端，WebDAV 服务端须支持条件写入并返回强 ETag 才能覆盖现有备份。默认节点 TLS 指纹初始关闭，节点自身设置保留。详见[迁移和网络切换说明](docs/implementation-review.zh-CN.md#五迁移和仍需关注的边界)。

---

## 目录结构

```text
cclash/
├── android/                     # Android 15 16KB Gradle 工程（`MainActivity`、`CClashVpnService`、`MihomoBridge`）
├── apps/
│   ├── cclash/                  # Windows GUI 入口
│   ├── cclash-cli/              # 无头 JSON CLI 与 MCP 服务
│   └── cclash-setup/            # Windows 原生自解压安装器
├── assets/
│   ├── app-icon/                # Windows 应用与 4 状态托盘图标
│   └── core/                    # 构建产出的 `mihomo.exe` 与离线 GeoIP / GeoSite 数据库
├── core/mihomo/                 # 独立 Mihomo v1.19.36 Go 模块（`cmd/mihomo` 与 `android/` JNI 桥接）
├── design/                      # FigCraft（`.figcraft`）原生可编辑设计稿与导出图
├── include/cclash/              # 公共头文件（`domain/`、`infra/`、`engine/`、`app/`、`ui/`）
├── packaging/                   # Mihomo 构建脚本、地理库拉取、Windows ZIP/Setup/MSI 打包与 WiX 配置
├── src/
│   ├── cclash_core.ixx          # `export module cclash.core;`
│   ├── domain/                  # 领域模型、i18n、28 个内置规则包与文本工具
│   ├── infra/                   # JSON、HTTP/WS 网络、`os_win32.cpp` 与 `os_android.cpp`
│   ├── engine/                  # `KernelEngine`、`KernelSupervisor`、`KernelRpcClient`、YAML、DNS、统计
│   ├── app/                     # `export module cclash.app;`（`SessionController`、`StateProjector`）
│   ├── ui/                      # 双端共享 `cclash.ui.common` 与 Windows `cclash.ui` 界面
│   └── android/                 # 模块化 Android `cclash.android`（`host/`、`shell/`、`views/`）
├── tests/                       # `cclash_core_portable_tests`、`cclash_tests`
├── xmake/                       # 模块化 Xmake 目标脚本
└── xmake.lua
```

---

## 环境要求

- **同级依赖**：`../cstd`、`../cbase`、`../cgui`、`../cgui_kit`
- **Go 工具链**：Go 1.27+（用于从 `core/mihomo` 编译 Windows `mihomo.exe` 与 Android `libmihomo_vpn.so`）
- **Windows**：Windows 10 / 11 (x64)，Visual Studio 2022+（MSVC C++23 模块），Xmake 3.0.0+
- **Android**：Android SDK 36，Android NDK `30.0.16248370`（API 29+，`c++_static`，16 KB `PT_LOAD`），JDK 17

---

## 编译与测试

### Windows x64

```powershell
# 1. 编译 Mihomo v1.19.36 并拉取离线 GeoIP / GeoSite 数据库
pwsh -NoProfile -File packaging/build-mihomo.ps1 -Arch x64
pwsh -NoProfile -File packaging/stage-geodata.ps1

# 2. 配置并编译 Release 目标（/W4 /permissive-）
$env:XMAKE_CONFIGDIR = ".xmake-win64"
xmake f -p windows -a x64 -m release -y
xmake build cclash
xmake build cclash-cli
xmake build cclash-setup
xmake build cclash_core_portable_tests
xmake build cclash_tests

# 3. 运行全套测试（含真实 Mihomo 生命周期、mihomo -t 与 TUN 服务 IPC 交接）
xmake run cclash_core_portable_tests
xmake run cclash_tests
```

### Android（`arm64-v8a` & `x86_64`，Android 15 16 KB）

```powershell
# 1. 编译并 strip 16KB 对齐原生库（`libcclash_android.so` + `libmihomo_vpn.so`）
pwsh -NoProfile -File android/build-native.ps1 -Mode release -Abis "arm64-v8a,x86_64"

# 2. 生成 APK，未配置原发行签名时输出未签名文件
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

Windows 发布目录 `dist/release/` 包含 `cclash-setup-windows-x64.exe`、`cclash-windows-x64-portable.zip`、`cclash-windows-x64.msi`（需要 WiX）和 `SHA256SUMS.txt`。

[远程出包流程](.github/workflows/package.yml)由版本标签或手动触发，分别生成 Windows x64 和 Android 未签名构建产物。流程锁定同级库提交和 Android NDK 版本。Android 构建使用对应 cstd 提交中 LF 格式 `std.cppm` 的校验值。未配置原发行签名的 APK 仅供后续签名，不能直接安装。

---

## 开源协议

基于 [MIT License](LICENSE) 发布。
