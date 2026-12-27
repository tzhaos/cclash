# cclash Repository Rules (`cclash/AGENTS.md`)

本文件约束 `f:\Workspace\Crafts\cclash` 仓库内的所有设计与 C++23 代码演进（与工作区顶层 `f:\Workspace\AGENTS.md` 共同生效）。

---

## 1. 纯 C++23 五层单向 DAG 架构、`caffe` 底座复用与零宏污染边界

1. **五层单向无环依赖 DAG（`domain -> infra/caffe -> engine -> ui -> app/apps`）**
   - `cclash` 为 100% 纯 C++23 Windows 原生桌面代理客户端，构建工具统一使用 **Xmake 3.0+** + **MSVC C++23 Named Modules**（`/W4 /permissive-` 零警告），依赖同级 `../cgui`、`../cgui-kit` 与公共应用底座库 **`../caffe`**（命名空间与对外文档仅使用名称 `caffe`，严禁拼写任何英文展开全称）。
   - 目录职责严格正交单向依赖，**严禁跨层反向引用、循环依赖、平行重复枚举或遗留兼容转发头**：
     - **`../caffe`（独立无 GUI 依赖公共库）**：统一提供跨应用可复用的自解压覆盖安装/静默卸载引擎（`caffe::install`）、独立消息线程多态系统托盘与睡眠唤醒监听（`caffe::tray`）、注册表事务/开机自启/自定义协议关联/单实例 IPC/DPAPI 本机加密（`caffe::os`）与可插拔 `SHA256SUMS` 校验更新器（`caffe::update`）；
     - **`domain/`**：零 I/O、零平台依赖的全库唯一强类型枚举、`std::variant` 生命周期状态机、28 项 DRY 原子内置规则包真值表（`rules.{hpp,cpp}`）、显示层双向中文术语映射（`terms.{hpp,cpp}`）、TUN 范围校验与 `constexpr`/`std::format` 文本格式化；
     - **`infra/`**：静态链接 **`yyjson`**（高速 JSON）、**`miniz`**（纯内存 ZIP）、**`moodycamel::ConcurrentQueue`**（无锁 `TaskRunner`）与定长 `RingBuffer<T, N>`，以及代理专属系统适配器（`WinHTTP` 含 WebDAV 动词、`WinINet` 代理快照保险丝、`Winsock2` WebSocket、`JobObject`、`SCManager`）；
     - **`engine/`**：静态链接 **`yaml-cpp`**（AST 三阶段规则流水线、订阅净化、Base64/URI 解码与多订阅/固定地区策略组合成）与 **`ankerl::unordered_dense`**（连续内存高速哈希表），承载 Mihomo REST 客户端、带实网预检回退的内核守护（`kernel_supervisor`）、双路权威订阅余量/地址有效性探针（`quota_monitor`）、可移植配置与本机配置严格分离的 WebDAV 多端同步（`webdav_sync`）、三层并发诊断与 17 工具 MCP 控制面；
     - **`ui/`**：`cclash.ui` C++23 模块，直接消费 `cclash::domain` 类型，按职责拆分为独立内聚编译单元（含首次启动全窗口 Windows 11 OOBE 风格初始化画布与无遮罩自由拖拽 `FloatingPanel`，严禁退化回单文件巨石渲染器或全屏锁死 `Modal_Backdrop`）；
     - **`app/` + `apps/*`**：纯函数 `vm_projector`、RAII 后台调度器 `subscription_monitors`、`SessionController` 会话编排，以及基于 **`CLI11`** 与 **`caffe`** 的三大入口程序（`cclash`、`cclash-cli`、`cclash-setup`）。
2. **Win32 与第三方 C 头文件严格隔离铁律**
   - 所有公共头文件（`include/**/*.hpp`）与 C++23 模块导出接口层（`src/**/*.ixx`）**严禁暴露 `<Windows.h>`、`<winsock2.h>`、`<winhttp.h>`、`<wininet.h>`、`<wincrypt.h>` 以及 `<yyjson.h>`、`<miniz.h>`、`<yaml-cpp/yaml.h>` 等底层头**，一律收敛在 `.cpp` 实现单元内并配齐 RAII 资源守卫。
   - 修改任何被 `src/ui/cclash_ui.ixx` 包含的头文件后，构建时必须先执行 `xmake build -r cclash_ui` 刷新 C++23 模块 BMI（`.ifc`）。
3. **安全底线、保守自动化与防断网保险丝**
   - 本地 Mihomo REST 控制器与 WebSocket 必须强制校验 `127.0.0.1` / `localhost` / `::1` 环回地址，且 HTTP 请求固定启用 `WINHTTP_ACCESS_TYPE_NO_PROXY` 防环回死锁。
   - `infra::SystemProxyGuard` 接管前仅保存非自身环回端口的原始 WinINet 快照；正常退出、崩溃重启或执行 `cclash-cli repair-proxy` 时必须无损恢复或清理残留环回代理。
   - **保守自动化与凭证安全**：订阅 `定时刷新`（`auto_update_subscriptions`）与 `用尽自动切备用`（`auto_failover_backup`）**必须默认关闭（`false`）**；WebDAV 密码仅允许经 `caffe` DPAPI 加密落盘，**严禁明文存储或打包进同步/备份 ZIP**；公网 WebDAV 地址强制要求 `https://`。
   - `--isolated` 隔离测试/离屏渲染模式严禁触碰真实 `%LOCALAPPDATA%\cclash`、系统 WinINet 代理、开机自启或 `clash://` 注册表项。

---

## 2. 视觉单一事实来源（Visual SSOT）与直白人话文案红线

1. **以 `design/cclash_v1.figcraft`（`CCL-01..CCL-16`）为唯一视觉事实来源**
   - 窗口默认逻辑尺寸 `1040×680`（最小 `840×560`，支持多分辨率响应式布局与平滑过渡动效），首次未初始化启动时直接以整个主窗口画布呈现 **Windows 11 OOBE 风格初始化引导**（支持单步跳过与一键跳过全部，完成后平滑展开真实主工作台）。
   - `设置` 页采用**居中响应式限宽单列流（`460px ~ 560px`，绝不无界拉伸撑满宽屏）**：10 个独立小类卡片按隐性逻辑顺序排列（**严禁在界面上渲染显性大类标签，严禁在卡片标题前添加装饰性蓝色竖条**），配合右上角独立留白道 **10 键「钢琴键」悬停展开大纲导航**；行内数字/文本编辑框（如端口 `7897`、测速地址）必须采用带底边输入基线与左对齐等宽字体的内凹输入框样式，与居中圆角按钮形成明确视觉区分。
2. **第一性原理与「说人话、零黑话、零废话」铁律**
   - **严禁晦涩黑话与重复状态文案**：禁止使用 `双重接管`、`已接管`、`实网预检回滚`、`敏感粘性锁区`、`多订阅融合` 等拗口术语与「A 与 B」强拼标题；概览顶栏仅显示极简状态（`运行中` / `待机` / `已停止`）。
   - **零教学废话与零 Emoji**：严禁添加冗余灰色统计数；严禁在界面及合成策略组名称中使用 Unicode Emoji。
