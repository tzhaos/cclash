#include "cclash/ui/i18n.hpp"
#include "cclash/infra/win_os.hpp"

#include <atomic>

namespace cclash::ui {

namespace {

std::atomic<std::uint8_t> g_lang{static_cast<std::uint8_t>(domain::Language::ZhCn)};

struct Entry {
    std::string_view zh;
    std::string_view en;
};

constexpr Entry kTable[] = {
    // Navigation & Shell
    {"概览", "Overview"},
    {"节点", "Nodes"},
    {"订阅", "Profiles"},
    {"规则", "Rules"},
    {"DNS", "DNS"},
    {"连接", "Connections"},
    {"诊断", "Diagnostics"},
    {"日志", "Logs"},
    {"同步", "Sync"},
    {"设置", "Settings"},
    {"复制 PowerShell 代理变量", "Copy PowerShell Proxy Env"},
    {"复制 Bash 代理变量", "Copy Bash Proxy Env"},
    {"复制 CMD 代理变量", "Copy CMD Proxy Env"},
    {"开启系统代理", "Enable System Proxy"},
    {"关闭系统代理", "Disable System Proxy"},

    // 3-Scene Win11 OOBE (CCL-22, CCL-16, CCL-17)
    {"选择语言", "Select Language"},
    {"已自动匹配当前系统语言", "Automatically matched your system language"},
    {"系统语言", "System"},
    {"中文术语", "Chinese Terms"},
    {"导入订阅", "Import Subscription"},
    {"尚未添加订阅", "No Subscriptions Yet"},
    {"导入订阅链接、本地文件或已有 Clash 配置", "Import from a URL, local file, or existing Clash app"},
    {"迁移已有配置或添加订阅链接", "Migrate existing profiles or add a subscription URL"},
    {"进入后可随时在设置中更改", "Change anytime later in Settings"},
    {"已有客户端", "Existing Clients"},
    {"本机配置", "Local Profiles"},
    {"查找本机 Clash 配置", "Find Local Clash Profiles"},
    {"点击后只读查找默认目录", "Read-only scan of standard folders upon click"},
    {"允许并查找", "Allow & Scan"},
    {"指定目录...", "Choose Folder..."},
    {"选择目录...", "Choose Folder..."},
    {"重新查找", "Rescan"},
    {"正在查找...", "Scanning..."},
    {"未发现其他 Clash 配置文件", "No local Clash profiles found"},
    {"添加订阅", "Add Subscription"},
    {"已导入订阅", "Subscription Imported"},
    {"运行偏好", "Preferences"},
    {"内置分流规则", "Built-in Routing Rules"},
    {"全部跳过", "Skip All"},
    {"跳过", "Skip"},
    {"继续", "Continue"},
    {"开始使用", "Get Started"},
    {"初始向导", "Setup Wizard"},
    {"初始化引导", "Setup Guide"},
    {"重新打开", "Reopen"},
    {"每", "Every"},
    {"小时", "h"},

    // Overview & Plain-Language Status (CCL-01, CCL-02, CCL-14)
    {"运行中", "Running"},
    {"待机", "Standby"},
    {"已停止", "Stopped"},
    {"启动内核", "Start Core"},
    {"系统代理", "System Proxy"},
    {"全局", "Global"},
    {"直连", "Direct"},
    {"拦截", "Reject"},
    {"策略组", "Policy Groups"},
    {"出口节点", "Exit Node"},
    {"出口地址", "Exit IP"},
    {"当前订阅", "Active Profile"},
    {"测速", "Test"},
    {"测速中", "Testing"},
    {"全部", "All"},
    {"自动", "Auto"},
    {"累计", "Total"},
    {"已阻断", "Blocked"},
    {"不可用", "Unavailable"},
    {"切换备用", "Switch Backup"},
    {"更换地址", "Change URL"},
    {"刷新", "Refresh"},
    {"流量已用尽", "Quota Exhausted"},
    {"订阅已到期", "Subscription Expired"},
    {"订阅地址失效", "Subscription URL Invalid"},
    {"余量不足", "Low Quota"},

    // Nodes (CCL-03, CCL-20)
    {"搜索节点...", "Search nodes..."},
    {"默认", "Default"},
    {"延迟", "Latency"},
    {"名称", "Name"},
    {"超时", "Timeout"},
    {"测速此节点", "Test Node"},
    {"复制名称", "Copy Name"},
    {"香港", "HK"},
    {"日本", "JP"},
    {"新加坡", "SG"},
    {"台湾", "TW"},
    {"美国", "US"},
    {"德国", "DE"},
    {"韩国", "KR"},
    {"英国", "GB"},

    // Profiles & Floating Panels (CCL-04)
    {"单订阅", "Single"},
    {"多订阅", "Multi-Sub"},
    {"主力", "Primary"},
    {"备用", "Backup"},
    {"停用", "Off"},
    {"导入", "Import"},
    {"更新全部", "Update All"},
    {"使用中", "Active"},
    {"本地", "Local"},
    {"已到期", "Expired"},
    {"已过期", "Expired"},
    {"地址失效", "URL Invalid"},
    {"链接与本地", "URL & File"},
    {"其他 Clash 软件", "Other Clash Apps"},
    {"编辑订阅", "Edit Subscription"},
    {"https://... · clash:// · Base64 节点串", "https://... · clash:// · Base64 URI"},
    {"https://... · clash:// · Base64", "https://... · clash:// · Base64"},
    {"订阅名称", "Profile name"},
    {"本地文件...", "Local File..."},
    {"取消", "Cancel"},
    {"保存", "Save"},
    {"编辑", "Edit"},
    {"复制订阅链接", "Copy URL"},
    {"上移", "Move Up"},
    {"下移", "Move Down"},
    {"导出 YAML", "Export YAML"},
    {"删除", "Delete"},

    // Connections (CCL-05)
    {"搜索进程 / 域名 / IP / 规则...", "Search process / host / IP / rule..."},
    {"活动", "active"},
    {"暂停", "Pause"},
    {"全部断开", "Close All"},
    {"进程", "Process"},
    {"目标地址", "Host"},
    {"命中规则", "Rule"},
    {"流量", "Traffic"},
    {"加规则", "Add Rule"},
    {"断开", "Close"},
    {"代理此域名", "Proxy Domain"},
    {"直连此域名", "Direct Domain"},
    {"拦截此进程", "Block Process"},
    {"复制目标地址", "Copy Host"},
    {"断开连接", "Close Connection"},

    // Rules (3-Stage Pipeline: CCL-08, 11, 12, 13)
    {"自定义规则", "Custom"},
    {"内置规则", "Built-in"},
    {"订阅规则", "Subscription"},
    {"搜索...", "Search..."},
    {"简略", "Compact"},
    {"详细", "Detailed"},
    {"重置", "Reset"},
    {"新建", "New"},
    {"覆盖范围", "Scope"},
    {"规则明细", "Rules"},
    {"模式", "Mode"},
    {"关", "Off"},
    {"代理", "Proxy"},
    {"未启用", "Off"},
    {"自动选择策略组", "Auto Policy Group"},
    {"规则类型", "Rule Type"},
    {"匹配内容", "Payload"},
    {"目标策略", "Policy"},
    {"启用", "Enabled"},
    {"新建规则", "New Rule"},
    {"编辑规则", "Edit Rule"},

    // Logs (CCL-09)
    {"调试", "Debug"},
    {"信息", "Info"},
    {"警告", "Warn"},
    {"错误", "Error"},
    {"搜索日志...", "Search logs..."},
    {"清空", "Clear"},

    // Diagnostics (CCL-06)
    {"重新检测", "Recheck"},
    {"本机配置", "Local Config"},
    {"当前网络", "Network"},
    {"代理节点", "Proxy Nodes"},
    {"正常", "OK"},
    {"异常", "Issue"},

    // Dedicated DNS Page (CCL-19)
    {"接管", "Takeover"},
    {"遵循规则", "Respect Rules"},
    {"智能", "Smart"},
    {"最快", "Fastest"},
    {"手动", "Manual"},
    {"国内上游", "Domestic Upstreams"},
    {"海外上游", "Overseas Upstreams"},
    {"受污染", "Polluted"},
    {"Fake-IP 豁免", "Fake-IP Filter"},
    {"添加", "Add"},

    // Dedicated Sync Page (CCL-21)
    {"WebDAV", "WebDAV"},
    {"WebDAV 连接", "WebDAV Connection"},
    {"连接设置", "Connection"},
    {"地址", "URL"},
    {"账号", "Username"},
    {"密码", "Password"},
    {"测试", "Test"},
    {"测试中...", "Testing..."},
    {"导出", "Export"},
    {"恢复", "Restore"},
    {"拉取", "Pull"},
    {"上传", "Upload"},
    {"定时同步", "Scheduled Sync"},
    {"变更同步", "Sync on Change"},
    {"同步内容", "Scope"},
    {"本机设置", "Local Settings"},
    {"快照记录", "Snapshots"},
    {"云端", "Cloud"},
    {"最新", "Latest"},
    {"打开数据目录", "Open Data Folder"},
    {"暂无同步快照", "No sync snapshots yet"},
    {"未配置", "Not Set"},
    {"未配置 · 点击连接", "Not set · Click to connect"},
    {"本地配置", "Local"},

    // Lean 11-Section Settings (CCL-07, CCL-18, CCL-15)
    {"外观", "Appearance"},
    {"常规", "General"},
    {"端口", "Ports"},
    {"传输", "Transport"},
    {"TUN", "TUN"},
    {"路由", "Routing"},
    {"更新", "Updates"},
    {"内核", "Kernel"},

    {"外观模式", "Appearance"},
    {"跟随系统", "System"},
    {"浅色", "Light"},
    {"深色", "Dark"},
    {"主题配色", "Theme"},
    {"界面语言", "Language"},

    {"开机自启", "Start on Login"},
    {"静默启动", "Silent Start"},
    {"关闭到托盘", "Close to Tray"},
    {"订阅链接关联", "URI Association"},

    {"代理守护", "Proxy Guard"},
    {"绕过地址", "Proxy Bypass"},
    {"UWP 回环豁免", "UWP Loopback"},
    {"解除隔离", "Exempt"},
    {"豁免", "Exempt"},

    {"混合端口", "Mixed Port"},
    {"SOCKS5 端口", "SOCKS5 Port"},
    {"HTTP 端口", "HTTP Port"},
    {"局域网共享", "Allow LAN"},

    {"IPv6", "IPv6"},
    {"TCP 并发", "TCP Concurrent"},
    {"域名嗅探", "Sniffer"},
    {"进程匹配", "Find Process"},
    {"严格", "Strict"},
    {"始终", "Always"},
    {"关闭", "Off"},
    {"TLS 指纹", "TLS Fingerprint"},
    {"真实延迟测速", "Unified Delay"},
    {"测速地址", "Test URL"},

    {"网络栈", "Network Stack"},
    {"严格路由", "Strict Route"},
    {"网卡 MTU", "Network MTU"},
    {"MTU", "MTU"},
    {"作用范围", "Scope"},
    {"白名单", "Whitelist"},
    {"黑名单", "Blacklist"},
    {"管理", "Manage"},
    {"TUN 范围", "TUN Scope"},
    {"快捷预设", "Quick Presets"},
    {"网段", "CIDR"},
    {"运行中进程", "Running Apps"},
    {"进程名或 IP/CIDR", "Process or IP/CIDR"},
    {"后台服务", "Service"},
    {"已安装", "Installed"},
    {"未安装", "Not Installed"},
    {"安装", "Install"},
    {"卸载", "Uninstall"},

    {"定时刷新", "Auto Refresh"},
    {"定时刷新订阅", "Scheduled Refresh"},
    {"用尽自动切备用", "Auto Failover Backup"},

    {"防断网保护", "Fail-Safe Guard"},
    {"固定出口地区", "Pin Exit Region"},
    {"固定地区", "Region Lock"},
    {"跨订阅", "Cross-Sub"},
    {"地区内切换", "In-Region Switch"},
    {"故障才切", "Failover"},
    {"择优自动", "Auto Best"},
    {"同区无可用时", "When Exhausted"},
    {"严格阻断", "Strict Block"},
    {"回退他区", "Fallback"},
    {"托管", "Managed"},
    {"锁定地区", "Lock Region"},
    {"备用订阅", "Backup Sub"},
    {"当前订阅守护", "Current Sub Guard"},
    {"跨订阅守护", "Cross-Sub Guard"},
    {"同区备选", "Same Region"},
    {"固定节点", "Fixed Node"},
    {"切换时断开旧连接", "Close Old Conns"},
    {"隐藏超时节点", "Hide Timeouts"},

    {"软件版本", "App Version"},
    {"检查更新", "Check Update"},
    {"检查中...", "Checking..."},
    {"已是最新", "Up to Date"},
    {"下载更新", "Download"},
    {"下载中...", "Downloading..."},
    {"立即安装", "Install"},
    {"自动检查更新", "Auto Check Update"},
    {"分流数据库", "Geo Database"},
    {"自动更新数据库", "Auto Update Geo"},

    {"内核版本", "Core Version"},
    {"日志级别", "Log Level"},
    {"配置覆写", "YAML Override"},
    {"配置目录", "Config Folder"},
    {"打开", "Open"},
};

} // namespace

void set_ui_lang(domain::Language lang) noexcept {
    g_lang.store(static_cast<std::uint8_t>(lang), std::memory_order_relaxed);
}

domain::Language ui_lang() noexcept {
    return static_cast<domain::Language>(g_lang.load(std::memory_order_relaxed));
}

bool is_zh() noexcept {
    switch (ui_lang()) {
        case domain::Language::ZhCn:   return true;
        case domain::Language::EnUs:   return false;
        case domain::Language::System: return infra::is_system_ui_language_zh();
    }
    return true;
}

std::string_view tr(std::string_view key) noexcept {
    const bool zh = is_zh();
    for (const auto& e : kTable) {
        if (e.zh == key || e.en == key) {
            return zh ? e.zh : e.en;
        }
    }
    return key;
}

} // namespace cclash::ui
