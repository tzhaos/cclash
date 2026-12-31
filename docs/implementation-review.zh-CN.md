# cclash 实现审查

审查基线为 `main` 的 `5e9c881`，覆盖 Windows 桌面、Android 客户端、共享会话、Mihomo 桥接、系统代理与配置备份。以下结论来自源码调用链、Git 差异和 FigCraft 画板。没有构建应用、运行测试或切换本机网络。

## 一、产品行为

| 场景 | 原有问题 | 本轮处理 |
| --- | --- | --- |
| 切换节点 | 切换完成后再取连接列表，可能断开经过新节点的连接 | 新配置默认保留连接，已有设置保持原值。启用断开旧连接时，仅处理切换前快照中同时匹配策略组和旧节点的连接 ID。见 [select_node](../src/app/session_nodes.cpp#L209) |
| 单条连接设为直连 | 扩大到根域名，随后主动关闭匹配的连接 | 仅写入该主机、单个 IP 或应用的直连规则，保留已经建立的连接。自定义规则关闭时明确提示。见 [add_direct_rule](../src/app/session_rules.cpp#L57) |
| 订阅更新和切换 | 后台刷新能启动已停止的内核。运行中选中另一订阅时，新订阅先于检查结果写入设置 | 更新只重载运行中的内核。运行中显式切换订阅，配置检查和重载成功后才提交活动订阅。定时刷新、用尽自动切备用仍默认关闭 |
| 配置备份 | 手动 ZIP 包含设备加密的 WebDAV 密码 | [备份和同步共用字段筛选](../src/engine/archive_settings.hpp)，排除整个 WebDAV 配置。旧包导入时保留本机凭据。历史 ZIP 未改写，新包仍含订阅数据 |
| 更换 WebDAV 账号或地址 | 空密码可能继续使用旧账号凭据，同步时间也沿用旧值 | 清除旧凭据和同步记录，关闭自动与定时同步。新地址或账号需要重新填写密码并按需启用同步 |

## 二、交互和设计稿

| 依据 | 静态核对结果 |
| --- | --- |
| [桌面 v1](../design/cclash_v1.figcraft) 的 CCL-15、16、17、22 | 仓库规则要求三步引导、10 键大纲。生成稿包含 [11 键大纲](../design/build_figcraft_v1.py#L2669)。发布版采用单屏导入、五组侧栏，存在版本冲突 |
| [桌面 v2](../design/cclash_desktop_v2.figcraft) 的 ART-WIN-01、02、07、08 | 保留现有单屏引导、五组设置和默认 1040×680 窗口。设置正文限宽 460–560。导入失败保留输入，成功后关闭。补齐命令面板键盘操作、托盘复制代理和设置入口。Windows 托盘仍使用系统菜单，设置项比稿中更多，1280×820 参考图与默认窗口不等大 |
| [Android v4](../design/cclash_android_v4.figcraft) 的 ART-AND-02、03、04 | 筛选、排序和测速范围共用一条逻辑。小组件只展示取得的节点延迟。连接行仍显示实际流量，现有连接数据没有单条连接的延迟字段 |

删除空曲线的七个样本、模拟的节点和配额、写死的数据库日期、虚构的更新说明和 HTTP 状态码。站点所属地区只描述地区。历史同步成功只代表曾经完成过同步。桌面出口 IP 检测可由端口菜单或 `Ctrl+K` 主动发起。

## 三、网络与运行状态的交叉审查

本轮把文件发布、云端版本、Windows 进程移交和 Android 接口替换分开审查，再沿失败路径交叉复核。重点核对每次变更由谁确认，何时允许读者看见，以及确认失败时还能恢复哪一版。

| 发现 | 处理和证据 |
| --- | --- |
| 单工作线程仍可能出现跨生产者乱序。部分命令把真正的启动操作再次排入队列，可能落到后发的停止操作之后 | [SessionExecutor](../src/app/session_executor.hpp) 对进入队列的命令按 FIFO 执行。已在队列内的启动、停止、配置提交直接执行，网络下载和测速在后台池运行 |
| 在内核接受配置前保存了端口、DNS、规则、TUN 或活动订阅，失败后界面可能继续显示新值 | [配置事务](../src/app/session_configuration.cpp)在队列中从最新状态生成候选，区分无需切换、启动、热重载、重建 VPN 接口和移交 Windows 服务。内核确认后提交设置。落盘失败时尝试撤销已发生的变更，撤销失败单独报错 |
| Windows GUI 和 CLI 可相互覆盖，配置重载回退可能使用另一个控制器的 YAML | [共用重载流程](../src/engine/runtime_config.cpp)核对运行实例的原配置、模式、TUN、LAN 和监听端口。失败使用该实例修改前的 YAML 恢复并再次核对。CLI 改动运行内核前先通知[桌面进程](../src/app/session_configuration.cpp)，桌面进程等写入者释放互斥锁后核对结果 |
| Windows 服务停止缺少实例核对，内核异常退出会遗留代理 | [Win32 宿主](../src/app/win32_platform_host.cpp)核对 PID 和服务结果。[SessionRuntime](../src/app/session_runtime.cpp)统一处理服务和进程的交接。停机前释放本应用拥有的系统代理。WebSocket 中断后核实进程状态。[WinINet 控制器](../src/infra/os_win32.cpp)用同一份 DPAPI 加密记录保存原始设置及源、目标端口 |
| Android 权限尚未返回时，启动命令可能已经对外报告成功。晚到的服务回调也可能覆盖更新的会话 | [VpnClient](../android/app/src/main/java/dev/cclash/android/vpn/VpnClient.kt)按请求 ID 关联回执。[VPN 服务](../android/app/src/main/java/dev/cclash/android/vpn/CClashVpnService.kt)在单工作线程中操作隧道。重载通过 [Binder](../android/app/src/main/aidl/dev/cclash/android/vpn/IVpnConfig.aidl) 发送只读文件描述符。停止和重载核实会话身份 |
| 重复复制文件描述符导致规则重载也可能重建 TUN，默认网络切换可能主动断开应用连接 | [Go 桥接](../core/mihomo/android/bridge.go)在接口设置相同时保留监听，单独检查实际监听及控制器。默认网络变化只重置解析器。核对了 Mihomo v1.19.36 的[监听器生命周期](https://github.com/MetaCubeX/mihomo/blob/v1.19.36/listener/listener.go#L475-L510)与[配置应用流程](https://github.com/MetaCubeX/mihomo/blob/v1.19.36/hub/executor/executor.go) |
| 订阅刷新可能覆盖已修改的地址或恢复已删除的条目。同步和手动导入各自先写盘 | [ProfileStore](../src/engine/local_state.cpp)按源订阅 ID、URL 和文件版本核对结果，使用新文件名暂存 YAML，再发布索引。[订阅刷新](../src/app/session_profiles.cpp#L179)和[恢复/同步](../src/app/session_sync.cpp)共用候选配置的提交流程 |
| 旧测速、出口 IP、DNS、网站诊断结果在换节点后仍可能回写 | [路由版本](../src/app/session_state.cpp#L326)使旧结果失效，并清理基于旧线路生成的修复建议。旧连接的延迟清理绑定原控制器。普通偏好保存保留磁盘上最新的内核参数 |
| 静态复核发现上一轮 IPv6 解析遗漏输出数组，拆分后两处缺少直接声明 | [单 IP 直连](../src/app/session_rules.cpp)补齐 IPv6 参数。[控制器](../src/app/session_controller.cpp)和[网络设置](../src/app/session_settings.cpp)分别显式引入版本号和 TUN 解析接口 |

## 四、代码结构与性能

原 `session_controller.cpp` 在本轮开始时为 5,920 行。现在 [控制器入口](../src/app/session_controller.cpp)只组织会话启动、IPC、关闭和回调注册。其余职责拆成独立编译单元，由 [Xmake](../xmake/cclash_app_target.lua) 收录。

- [KernelSettings](../include/cclash/domain/types.hpp#L800)包含会影响运行配置的字段。应用偏好与这些字段使用不同的写入路径，避免并发更改的界面偏好被旧快照覆盖。
- [SessionRuntime](../src/app/session_runtime.hpp)负责内核和系统代理的操作结果。[会话状态](../src/app/session_state.cpp)负责向 UI、托盘和运行记录投影。[实时流](../src/app/session_streams.cpp)管理流量、连接与日志的订阅。
- [节点列表](../include/cclash/ui/node_list.hpp)统一筛选和排序。渲染期间仅排序指针。[批量测速](../src/app/node_latency.cpp)跨组去重，限制并发，按 100 毫秒间隔更新进度。没有实测性能数据。
- [规则](../src/app/session_rules.cpp)、[DNS](../src/app/session_dns.cpp)、[网络设置](../src/app/session_settings.cpp)和[订阅](../src/app/session_profiles.cpp)负责描述改动，统一由配置事务处理生效和持久化。
- 移除重复的 Android 内核实现、无调用的路由模拟、订阅网格开关、仅重绘的刷新按钮及无任务的进度轮询。[JSON 公共接口](../include/cclash/infra/json.hpp)不再引入 `yyjson.h`。

### 本轮交叉复核

| 路径 | 复核结论与处理 |
| --- | --- |
| 本地发布 | [本机存储](../src/engine/local_state.cpp)先写不可变的 YAML 新版本，再一次替换 `settings.json`，同时发布偏好、订阅索引和对应的 Windows 运行记录或 Android 恢复指针。内核拒绝或本地写入失败时不发布新索引。运行配置已经生效时按原配置尝试撤销。下次启动只回收本应用版本命名规则内、未被索引引用的文件。 |
| 索引和历史快照 | 读取时拒绝无效文件名、重复订阅和文件名冲突。[CLI](../src/engine/control_ops.cpp) 读不到有效配置时停止写入。[快照存储](../src/engine/sync_snapshots.cpp)在修改前检查索引，避免同一秒重启后复用已有编号。写入新快照和索引成功后再回收旧文件。同步成功但本机快照保存失败会单独提示。 |
| 订阅状态竞态 | [后台监控](../src/app/subscription_monitors.cpp)收集一轮结果，[会话队列](../src/app/session_monitors.cpp)按原订阅版本合并，选路变化、自动切备用和索引一起提交。成功后才记入切换历史并通知用户。纯配额更新不加载 YAML。这样避免在预检完成后插入健康状态写入。预检使用与正式运行相同的主订阅可用状态。只计入候选配置实际取得的 204 响应。某一组地址均不可达时与当前代理访问同组地址的结果比较，确认退化或两组都无法确认时停止切换。检测结果只覆盖这些目标。 |
| WebDAV 并发 | [单个 ZIP](../src/engine/webdav_sync.cpp)内含清单及各文件摘要。创建使用 `If-None-Match: *`，覆盖使用刚读到的强 ETag 与 `If-Match`。收到 412 即中止。上传结果不明时不自动重放写入。[同步流程](../src/app/session_sync.cpp)只记录已发送版本的摘要，本机后续修改仍待同步。首次遇到已有备份、双方都改动、云端删除或备份不完整时需要手动选择。手动上传以本机选中内容为准，保留云端未选内容。 |
| Windows 移交 | [普通内核、服务内核和预检进程](../src/engine/kernel_supervisor.cpp)分开工作目录。服务可用且配置允许时复用同一进程。必须移交时，[SessionRuntime](../src/app/session_runtime.cpp)先在临时环回端口启动目标内核，核对控制器和监听端口后启用 TUN，再释放和重绑固定端口。提交前保留原进程，失败时恢复原监听和代理。代理守护和诊断修复先核对 CLI 最新配置。 |
| Android 移交 | [VPN 服务](../android/app/src/main/java/dev/cclash/android/vpn/CClashVpnService.kt)按实际安装应用和接口参数决定是否替换接口。[Go 桥接](../core/mihomo/android/bridge.go)在建立新接口前完成配置应用及监听检查，单改 TUN 参数跳过全量重载。[客户端](../android/app/src/main/java/dev/cclash/android/vpn/VpnClient.kt)绑定等待 10 秒，交付后等 30 秒，超时查询再等 5 秒。授权由用户决定。超时未确认时报告结果未知，晚到事件按服务会话和版本重新对齐。 |

### 中断与恢复

| 中断点 | 恢复依据和处理 |
| --- | --- |
| Windows 尚未切换监听 | [进程启动](../src/engine/kernel_supervisor.cpp)通过进程创建属性把子进程直接纳入 Job。候选进程和原进程使用独立工作目录。服务持有桌面进程句柄，退出后回收归属该进程的内核。 |
| 固定端口需要交接 | [移交过程](../src/app/session_runtime.cpp)先检查现有连接。端口互不重叠时先启用目标，再释放源监听。若存在活动 UDP 则中止移交。服务卸载还要核对 TCP 连接。旧普通内核停止接收新连接后，通过 [TCP 表](https://learn.microsoft.com/en-us/windows/win32/api/iphlpapi/nf-iphlpapi-getextendedtcptable)及 Mihomo 转发记录判断何时退出，显式停止应用可结束等待。 |
| CLI 已向内核发出修改，进程意外退出 | [本机文档](../src/engine/local_state.cpp)中 `pending_control` 区分内核局部变更、完整重载、取得和释放系统代理。写入前保留已确认设置，成功时连同新设置一起清除标记。恢复时核对会话身份。局部变更按实况补齐，完整变更按已提交的订阅和设置重新生成，避免依据尚未提交的 `runtime.yaml` 恢复。 |
| 新的 YAML 已写，桌面和内核都退出 | 新桌面实例在单实例锁内清理旧进程运行记录，按最近一次完整提交重建内核。代理按 WinINet 实际值和加密记录恢复，其他代理设置保留。 |
| Android 界面进程在服务应用后、提交前退出 | [服务](../android/app/src/main/java/dev/cclash/android/vpn/CClashVpnService.kt)在同一工作队列处理 Binder 死亡或界面注销。已确认版本继续运行，未确认的首次启动停止，未确认的切换按已保存版本恢复。Android 服务自身被系统重启时，重投的启动请求必须与 `started_by` 一致，不能拿上一次的订阅完成本次未提交的启动。 |

### 尽量减少全量加载

- Windows 对照已应用文件、控制器实况和目标 YAML。完全相同时跳过写入及重载。仅受支持的头部字段变化且其余内容一致时使用 [Mihomo 原生 PATCH](https://github.com/MetaCubeX/mihomo/blob/v1.19.36/hub/route/configs.go#L321-L386)。局部变更也可能导致对应监听重建。
- Android 将 [VPN 设备](../core/mihomo/android/device.go)从内核普通监听中分离。系统交接后，如 MTU、地址族、DNS 截获和协议栈一致，替换底层读写端点，沿用原协议栈及连接状态。关闭旧栈时取消 NAT 和 UDP 读任务。应用名单由系统过滤，含 CIDR 的白名单则由完整规则处理。全局代理不能与依赖规则的 CIDR 范围同时生效，混合白名单在规则模式下需要进程匹配。
- [Android 桥接](../core/mihomo/android/bridge.go)可单独应用顶层规则、模式、日志、TCP 并发、统一延迟和进程匹配。规则引用的策略与 provider 先解析，再一次发布。Android 的实际接口状态以 VPN 服务为准，诊断不再使用内核自己的 TUN 标志覆盖服务回执。
- [Mihomo v1.19.36 已移除全局 TLS 指纹](https://github.com/MetaCubeX/mihomo/blob/v1.19.36/config/config.go#L724-L726)。移除会反复产生错误日志的旧输出。新的默认节点指纹初始为 `none`，需要重新选择。仅为未指定指纹的内联 Trojan、开启 TLS 的 VMess 或 VLESS 节点填入默认值，保留节点自己的选择，不改写远程 provider。

## 五、迁移和仍需关注的边界

- **本机数据**　首次打开旧目录时读取原设置和 `profiles.json`，成功发布合并文档后清理旧索引和旧运行记录。Windows 运行记录经 DPAPI 保护。订阅地址和 YAML 仍含敏感信息。升级前请备份数据目录，旧版不能直接读取新格式。单次文件替换保证读者看到完整文档，跨进程网络操作和磁盘写入没有共同的原子提交机制。
- **WebDAV**　服务端须正确执行条件写入。缺少强 ETag 时可读，不能覆盖已有备份。旧格式只在 ZIP 与原独立摘要匹配时读取。旧客户端可能无条件覆盖同名文件，请统一升级。压缩包限制为 32 MiB，当前公共解压接口未限制解压后总大小。文件摘要用于一致性检查。术语本地化现在跟随“本机设置”选项，[旧断言](../tests/core_tests.cpp#L2085)仍预期未选中也同步。
- **Windows**　旧版 TUN 服务需重新安装。服务仅使用配套内核，不接收本地文件型 provider 或额外监听入口。预检进程使用独立目录，依赖主目录相对路径的文件型 provider 可能无法通过预检。卸载服务前先关闭 TUN。同端口重绑仍有短暂空档，最后一次检查后新建的 UDP 仍可能被中断。长期活跃的连接或持续无法读取的状态可能使原进程一直保留到显式停机。CLI 在 RPC 传输途中被强制结束时，内核迟到的请求与恢复动作仍可能交错。
- **Android**　升级后需在应用内成功连接一次，磁贴、小组件及开机恢复只读取[已提交的版本](../android/app/src/main/java/dev/cclash/android/vpn/TunnelConfig.kt)。窗口销毁或回执超时不能撤销已交付的命令。[系统切换接口](https://developer.android.com/reference/android/net/VpnService.Builder#establish())后，恢复原配置需要重建接口。MTU、地址族、DNS 截获或协议栈改变可能中断连接。频繁替换时 gVisor 内部描述符占用仍需实机测量。[上游模式设置](https://github.com/MetaCubeX/mihomo/blob/v1.19.36/tunnel/tunnel.go#L241-L249)使用普通共享变量，调用方不能证明其内部无竞态。节点、DNS、子规则或 provider 变化仍可能触发 [Mihomo 全量重载](https://github.com/MetaCubeX/mihomo/blob/v1.19.36/hub/executor/executor.go#L79-L123)，无法保证已有连接完全无感。
- **验证范围**　核对源码、声明和调用点、锁顺序、JNI/AIDL、构建清单与差异格式。按仓库要求未修改测试、未编译、未运行测试、未切换真实网络。仅检查语法时不再把网络检查标为成功，[旧断言](../tests/core_tests.cpp#L1589)仍预期两项均成功。[指纹旧断言](../tests/core_tests.cpp#L2543)仍要求输出已移除的全局字段。后续构建桌面端时须先按仓库规则刷新 `cclash_ui` BMI。
