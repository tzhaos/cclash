#include "cclash/engine/diagnostics.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdlib>
#include <format>
#include <future>
#include <mutex>
#include <sstream>
#include <thread>
#include <vector>

#include "cclash/domain/text.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::engine {

namespace {

using namespace cclash::domain;

constexpr std::string_view kDefaultDelayUrl = "https://www.gstatic.com/generate_204";
constexpr std::array<const char*, 2> kCaptiveUrls = {
    "http://connect.rom.miui.com/generate_204",
    "http://www.msftconnecttest.com/connecttest.txt",
};
constexpr std::array<const char*, 3> kDirectHttpsUrls = {
    "https://connect.rom.miui.com/generate_204",
    "https://connectivitycheck.platform.hicloud.com/generate_204",
    "https://www.baidu.com/",
};
constexpr std::array<const char*, 2> kDnsProbeHosts = {
    "www.baidu.com",
    "www.alidns.com",
};
constexpr uint32_t kElevatedLatencyMs = 280;
constexpr uint32_t kHighLatencyMs = 600;
constexpr uint32_t kHighDirectLatencyMs = 300;
constexpr int64_t kClockSkewWarnSecs = 60;
constexpr size_t kMaxSampleNodes = 6;
constexpr size_t kMaxTcpProbes = 3;

struct ProbeSignals {
    bool core_running = false;
    bool mixed_port_open = false;
    bool stale_loopback_proxy = false;
    std::optional<std::string> corporate_proxy_detected;
    std::optional<std::string> env_proxy_detected;
    bool sys_proxy_active = false;
    bool tun_active = false;
    ProxyMode mode = ProxyMode::Rule;
    bool profile_missing = false;
    std::optional<std::string> profile_id;
    bool profile_is_remote = false;
    bool profile_expired = false;
    bool profile_quota_exhausted = false;
    bool profile_empty_nodes = false;
    bool dns_failed = false;
    bool dns_hijacked = false;
    std::optional<std::string> captive_portal_host;
    bool direct_offline = false;
    std::optional<uint32_t> direct_latency_ms;
    bool tls_mitm = false;
    std::optional<int64_t> clock_skew_secs;
    std::optional<std::string> group_name;
    std::optional<std::string> current_node;
    bool current_is_reject = false;
    std::optional<uint32_t> current_delay_ms;
    bool current_failed = false;
    size_t sampled_total = 0;
    size_t sampled_ok = 0;
    std::optional<std::pair<std::string, uint32_t>> best_alt;
    size_t port443_ok = 0;
    size_t non443_ok = 0;
    size_t non443_fail = 0;
    size_t udp_ok = 0;
    size_t udp_fail = 0;
    size_t tcp_proto_ok = 0;
    size_t raw_tcp_ok = 0;
    size_t raw_tcp_tested = 0;
};

bool is_udp_protocol(std::string_view node_type) noexcept {
    const std::string_view t = trim_sv(node_type);
    return iequals(t, "hysteria") || iequals(t, "hysteria2") || iequals(t, "hy2") ||
           iequals(t, "tuic") || iequals(t, "wireguard");
}

std::optional<uint16_t> extract_loopback_port(std::string_view server) noexcept {
    size_t pos = 0;
    while (pos <= server.size()) {
        const size_t semi = server.find(';', pos);
        const std::string_view part =
            (semi == std::string_view::npos) ? server.substr(pos) : server.substr(pos, semi - pos);
        const auto eq = part.find('=');
        std::string_view val = trim_sv((eq == std::string_view::npos) ? part : part.substr(eq + 1));
        if (istarts_with(val, "http://")) val.remove_prefix(7);
        else if (istarts_with(val, "https://")) val.remove_prefix(8);
        if (!val.empty() && val.back() == '/') val.remove_suffix(1);
        std::string_view pstr;
        if (istarts_with(val, "127.0.0.1:")) pstr = val.substr(10);
        else if (istarts_with(val, "localhost:")) pstr = val.substr(10);
        if (!pstr.empty()) {
            uint16_t num = 0;
            const auto [p, ec] = std::from_chars(pstr.data(), pstr.data() + pstr.size(), num);
            if (ec == std::errc() && p == pstr.data() + pstr.size()) return num;
        }
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    return std::nullopt;
}

std::optional<std::string> extract_host_from_url(std::string_view raw) {
    const auto p = raw.find("://");
    const std::string_view after = (p != std::string_view::npos) ? raw.substr(p + 3) : raw;
    const auto end = after.find_first_of("/?#");
    const std::string_view auth = (end == std::string_view::npos) ? after : after.substr(0, end);
    const auto colon = auth.find(':');
    const std::string_view host = (colon == std::string_view::npos) ? auth : auth.substr(0, colon);
    if (host.empty()) return std::nullopt;
    return std::string(host);
}

bool is_info_banner_node(std::string_view name) noexcept {
    constexpr std::array<std::string_view, 13> kPatterns = {
        "剩余流量", "套餐到期", "到期时间", "过期时间", "距离", "重置",
        "官网", "网址", "公告", "失联", "expire", "traffic", "website",
    };
    for (auto p : kPatterns) {
        if (icontains(name, p)) return true;
    }
    return false;
}

std::optional<int64_t> days_from_civil(int64_t y, int64_t m, int64_t d) noexcept {
    if (m < 1 || m > 12 || d < 1 || d > 31 || y < 1970) return std::nullopt;
    y -= (m <= 2) ? 1 : 0;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const int64_t yoe = y - era * 400;
    const int64_t mp = m + (m > 2 ? -3 : 9);
    const int64_t doy = (153 * mp + 2) / 5 + d - 1;
    const int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

#ifdef _WIN32
using DiagSocket = SOCKET;
constexpr DiagSocket kDiagInvalidSocket = INVALID_SOCKET;

void ensure_diag_sockets() noexcept {
    static struct WsaOnce {
        WsaOnce() {
            WSADATA wsa{};
            WSAStartup(MAKEWORD(2, 2), &wsa);
        }
    } once;
    (void)once;
}

void close_diag_socket(DiagSocket s) noexcept {
    if (s != kDiagInvalidSocket) closesocket(s);
}

void set_diag_nonblocking(DiagSocket s) noexcept {
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
}

bool diag_connect_in_progress() noexcept {
    return WSAGetLastError() == WSAEWOULDBLOCK;
}

bool diag_poll_writable(DiagSocket s, int timeout_ms) noexcept {
    WSAPOLLFD pfd{};
    pfd.fd = s;
    pfd.events = POLLWRNORM;
    if (WSAPoll(&pfd, 1, timeout_ms) <= 0) return false;
    if (!(pfd.revents & POLLWRNORM) || (pfd.revents & (POLLERR | POLLHUP))) return false;
    int so_err = 0;
    int so_len = sizeof(so_err);
    return getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &so_len) == 0 &&
           so_err == 0;
}
#else
using DiagSocket = int;
constexpr DiagSocket kDiagInvalidSocket = -1;

void ensure_diag_sockets() noexcept {}

void close_diag_socket(DiagSocket s) noexcept {
    if (s != kDiagInvalidSocket) ::close(s);
}

void set_diag_nonblocking(DiagSocket s) noexcept {
    const int flags = ::fcntl(s, F_GETFL, 0);
    if (flags >= 0) {
        (void)::fcntl(s, F_SETFL, flags | O_NONBLOCK);
    }
}

bool diag_connect_in_progress() noexcept {
    return errno == EINPROGRESS || errno == EWOULDBLOCK;
}

bool diag_poll_writable(DiagSocket s, int timeout_ms) noexcept {
    pollfd pfd{};
    pfd.fd = s;
    pfd.events = POLLOUT;
    if (::poll(&pfd, 1, timeout_ms) <= 0) return false;
    if (!(pfd.revents & POLLOUT) || (pfd.revents & (POLLERR | POLLHUP))) return false;
    int so_err = 0;
    socklen_t so_len = sizeof(so_err);
    return ::getsockopt(s, SOL_SOCKET, SO_ERROR, &so_err, &so_len) == 0 && so_err == 0;
}
#endif

bool raw_tcp_reachable(const std::string& server, uint16_t port) {
    ensure_diag_sockets();

    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* res = nullptr;
    const std::string pstr = std::to_string(port);
    if (getaddrinfo(server.c_str(), pstr.c_str(), &hints, &res) != 0 || !res) {
        return false;
    }

    bool ok = false;
    if (res->ai_family == AF_INET) {
        const auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
        const uint32_t ip = ntohl(sin->sin_addr.s_addr);
        if ((ip >> 24) == 127 || ip == 0) {
            freeaddrinfo(res);
            return false;
        }
    } else if (res->ai_family == AF_INET6) {
        const auto* sin6 = reinterpret_cast<sockaddr_in6*>(res->ai_addr);
        if (IN6_IS_ADDR_LOOPBACK(&sin6->sin6_addr) || IN6_IS_ADDR_UNSPECIFIED(&sin6->sin6_addr)) {
            freeaddrinfo(res);
            return false;
        }
    }

    DiagSocket s = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s != kDiagInvalidSocket) {
        set_diag_nonblocking(s);
        const int rc = ::connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen));
        if (rc == 0) {
            ok = true;
        } else if (diag_connect_in_progress()) {
            ok = diag_poll_writable(s, 2000);
        }
        close_diag_socket(s);
    }
    freeaddrinfo(res);
    return ok;
}

std::optional<std::string> get_env_str(const char* name) {
#ifdef _MSC_VER
#pragma warning(push)
#pragma warning(disable : 4996)
#endif
    const char* val = std::getenv(name);
#ifdef _MSC_VER
#pragma warning(pop)
#endif
    if (val && val[0] != '\0') {
        std::string t = trim_copy(val);
        if (!t.empty()) return t;
    }
    return std::nullopt;
}

DiagnosisReport make_report(
    DiagnosisCategory cat,
    DiagnosisConfidence conf,
    std::string summary_key,
    std::string summary_detail,
    std::vector<DiagnosisCheck> checks,
    std::vector<std::string> suggestions,
    std::vector<std::string> hypotheses,
    std::vector<RepairAction> repairs) {
    return DiagnosisReport{
        cat,
        conf,
        std::move(summary_key),
        std::move(summary_detail),
        std::move(checks),
        std::move(suggestions),
        std::move(hypotheses),
        std::move(repairs),
        0,
    };
}

DiagnosisReport synthesize_verdict(
    const ProbeSignals& s,
    std::vector<DiagnosisCheck> checks,
    bool zh) {
    auto tx = [zh](const char* z, const char* e) -> std::string {
        return zh ? z : e;
    };

    // 1. Local config & subscription metadata
    if (!s.core_running) {
        std::vector<RepairAction> repairs;
        if (s.stale_loopback_proxy) repairs.push_back(RepairAction::repair_system_proxy());
        repairs.push_back(RepairAction::start_core());
        const std::string summary = s.stale_loopback_proxy
                                        ? tx("内核已停止，系统代理仍指向失效本地端口",
                                             "Kernel is stopped while system proxy points to a dead local port")
                                        : tx("cclash 内核未运行",
                                             "cclash kernel is not running");
        return make_report(
            DiagnosisCategory::LocalConfig, DiagnosisConfidence::High, summary, "",
            std::move(checks),
            {tx("启动内核或修复系统代理以恢复连接",
                "Start the kernel or repair the system proxy to restore connectivity")},
            {tx("后台内核异常退出或被其他程序终止",
                "The background kernel exited unexpectedly or another app stopped it")},
            std::move(repairs));
    }
    if (s.stale_loopback_proxy) {
        return make_report(
            DiagnosisCategory::LocalConfig, DiagnosisConfidence::High,
            tx("系统代理指向不可达的本地端口",
               "System proxy points to an unreachable local port"), "",
            std::move(checks),
            {tx("修复系统代理以清除残留环回地址",
                "Repair system proxy to clear stale loopback settings")},
            {tx("其他代理软件退出时未恢复 Windows 代理配置",
                "Another proxy app exited without restoring Windows proxy settings")},
            {RepairAction::repair_system_proxy()});
    }
    if (s.clock_skew_secs && std::llabs(*s.clock_skew_secs) > kClockSkewWarnSecs && s.current_failed) {
        const std::string detail = std::format("{}{} s", (*s.clock_skew_secs >= 0 ? "+" : ""), *s.clock_skew_secs);
        return make_report(
            DiagnosisCategory::LocalConfig, DiagnosisConfidence::High,
            tx("系统时钟偏差过大", "System clock is out of sync"), detail,
            std::move(checks),
            {tx("在 Windows 设置中开启自动同步时间",
                "Enable automatic time sync in Windows Settings")},
            {tx("时钟偏差超过 60 秒会导致 TLS 与 VMess 拒绝连接",
                "TLS and VMess reject connections when clock drift exceeds 60 seconds")},
            {});
    }
    if (s.profile_missing || s.profile_expired || s.profile_quota_exhausted || s.profile_empty_nodes) {
        const std::string summary = s.profile_expired
                                        ? tx("当前订阅已到期", "Active subscription has expired")
                                        : s.profile_quota_exhausted
                                              ? tx("当前订阅流量已用尽", "Active subscription quota is exhausted")
                                              : s.profile_missing
                                                    ? tx("未选择生效订阅", "No active subscription selected")
                                                    : tx("当前订阅没有可用节点", "Active subscription has no proxy nodes");
        std::vector<RepairAction> repairs;
        if (s.profile_is_remote && s.profile_id) {
            repairs.push_back(RepairAction::update_active_subscription(*s.profile_id));
        }
        return make_report(
            DiagnosisCategory::SubscriptionService, DiagnosisConfidence::High, summary, "",
            std::move(checks),
            {tx("更新订阅或向服务商确认套餐状态",
                "Update the subscription or check plan status with your provider")},
            {tx("若近期已续费，本地订阅信息可能尚未刷新",
                "Subscription metadata may be stale if you recently renewed")},
            std::move(repairs));
    }

    // 2. Direct network
    if (s.captive_portal_host) {
        return make_report(
            DiagnosisCategory::LocalNetwork, DiagnosisConfidence::High,
            tx("当前网络需要网页认证", "Current network requires captive portal login"), *s.captive_portal_host,
            std::move(checks),
            {tx("暂时关闭代理并在浏览器完成登录认证",
                "Temporarily disable proxy and complete login in browser")},
            {tx("酒店、校园或公共 Wi-Fi 在认证前劫持了出站流量",
                "Guest Wi-Fi is redirecting traffic before authentication")},
            {RepairAction::disable_proxy_temporarily()});
    }
    if (s.dns_failed || s.dns_hijacked) {
        return make_report(
            DiagnosisCategory::LocalNetwork, DiagnosisConfidence::High,
            s.dns_hijacked ? tx("本地 DNS 解析疑似被劫持", "DNS resolution appears hijacked")
                           : tx("当前网络 DNS 解析失败", "DNS resolution failed on current network"),
            "",
            std::move(checks),
            {tx("检查网卡 DNS 配置或在智能 DNS 页切换加密上游",
                "Check adapter DNS settings or switch to encrypted DNS upstreams")},
            {tx("本地路由器或内网 DNS 服务器不可达",
                "The local router or corporate DNS server is unreachable"),
             tx("当前网络策略拦截或改写了 DNS 查询",
                "Local network policy is filtering or intercepting DNS queries")},
            {});
    }
    if (s.direct_offline && !s.current_delay_ms && s.sampled_ok == 0) {
        if (s.corporate_proxy_detected) {
            return make_report(
                DiagnosisCategory::LocalNetwork, DiagnosisConfidence::High,
                tx("直连受阻，检测到外部上游代理",
                   "Direct internet is blocked; an external proxy is configured"), *s.corporate_proxy_detected,
                std::move(checks),
                {tx("检查网络连接或切换至手机热点重试",
                    "Check your network connection or try a mobile hotspot")},
                {tx("当前企业网络要求所有出站流量经过上游代理",
                    "Corporate network requires outbound traffic to pass through an upstream proxy"),
                 tx("未配置链式上游时 cclash 无法直连代理节点",
                    "cclash cannot reach proxy nodes without chaining through that proxy")},
                {});
        }
        return make_report(
            DiagnosisCategory::LocalNetwork, DiagnosisConfidence::High,
            tx("当前网络无法直连互联网", "No direct internet connection"), "",
            std::move(checks),
            {tx("检查路由器、Wi-Fi 连接或切换至手机热点测试",
                "Check your router or Wi-Fi connection, or try a mobile hotspot")},
            {tx("本地网络或路由器上行链路已断开",
                "Local Wi-Fi, Ethernet, or router upstream link is disconnected"),
             tx("当前防火墙拦截了出站 HTTPS 443 端口",
                "Current firewall blocks direct outbound HTTPS port 443")},
            {});
    }

    // 3. Routing mode
    if (s.current_is_reject) {
        return make_report(
            DiagnosisCategory::LocalConfig, DiagnosisConfidence::High,
            tx("当前出站节点被设为拦截", "Current node is set to REJECT"), "",
            std::move(checks),
            {tx("切换为可用代理节点或直连", "Switch to an available proxy node or DIRECT")},
            {}, {});
    }
    if (s.mode == ProxyMode::Direct) {
        return make_report(
            DiagnosisCategory::LocalConfig, DiagnosisConfidence::Medium,
            tx("当前为直连模式，流量未经过代理", "Routing mode is Direct; traffic bypasses proxy"), "",
            std::move(checks),
            {tx("将分流模式切换回规则或全局", "Switch routing mode back to Rule or Global")},
            {}, {RepairAction::switch_mode_rule()});
    }
    if (!s.sys_proxy_active && !s.tun_active) {
        return make_report(
            DiagnosisCategory::LocalConfig, DiagnosisConfidence::Medium,
            tx("系统代理与 TUN 模式均未开启", "Neither System Proxy nor TUN mode is enabled"), "",
            std::move(checks),
            {tx("在概览页开启系统代理或 TUN 模式",
                "Enable System Proxy or TUN mode on Overview")},
            {tx("除非应用手动指定端口，否则流量不会经过 cclash",
                "Apps will bypass cclash unless configured with a manual proxy")},
            {});
    }

    // 4. Node failures
    if (s.current_failed) {
        if (s.sampled_ok > 0) {
            std::vector<RepairAction> repairs;
            std::string detail;
            if (s.group_name && s.best_alt) {
                detail = std::format("{} · {} ms", s.best_alt->first, s.best_alt->second);
                repairs.push_back(RepairAction::switch_fastest_node(
                    *s.group_name, s.best_alt->first, s.best_alt->second));
            }
            if (s.udp_fail > 0 && s.udp_ok == 0 && s.tcp_proto_ok > 0) {
                return make_report(
                    DiagnosisCategory::LocalNetwork, DiagnosisConfidence::Medium,
                    tx("UDP 节点超时，TCP 节点正常", "UDP nodes timed out while TCP nodes work"), detail,
                    std::move(checks),
                    {tx("切换为可用的 TCP 节点", "Switch to a working TCP node")},
                    {tx("当前网络可能限速或阻断了 UDP 流量",
                        "Current network likely blocks or throttles UDP traffic")},
                    std::move(repairs));
            }
            if (s.non443_fail > 0 && s.non443_ok == 0 && s.port443_ok > 0) {
                return make_report(
                    DiagnosisCategory::LocalNetwork, DiagnosisConfidence::Medium,
                    tx("非 443 端口节点超时，443 端口正常",
                       "Non-443 ports timed out while port 443 works"), detail,
                    std::move(checks),
                    {tx("切换为 443 端口节点", "Switch to a port 443 node")},
                    {tx("企业或校园防火墙可能仅放行 80 与 443 端口",
                        "Firewall likely restricts outbound ports to 80 and 443")},
                    std::move(repairs));
            }
            return make_report(
                DiagnosisCategory::SubscriptionService, DiagnosisConfidence::High,
                tx("当前节点超时，其他节点正常", "Current node timed out while other nodes work"), detail,
                std::move(checks),
                {tx("切换至最快可用节点", "Switch to the fastest available node")},
                {tx("所选节点可能临时离线、拥塞或被限流",
                    "Selected node may be temporarily offline, overloaded, or rate-limited")},
                std::move(repairs));
        }

        if (s.tls_mitm) {
            return make_report(
                DiagnosisCategory::LocalNetwork, DiagnosisConfidence::Medium,
                tx("直连 HTTPS 证书校验失败，疑似存在 SSL 审计",
                   "Direct HTTPS failed TLS check; possible SSL inspection"), "",
                std::move(checks),
                {tx("切换至手机热点复测以确认当前网络是否拦截 TLS",
                    "Test on a mobile hotspot to confirm whether current network intercepts TLS")},
                {tx("企业防火墙可能启用了 HTTPS 证书中间人审计",
                    "Corporate firewall may be performing HTTPS inspection"),
                 tx("本机时间或系统根证书可能已过期",
                    "Local system clock or root certificates may be outdated")},
                {});
        }

        std::vector<RepairAction> repairs;
        if (s.profile_is_remote && s.profile_id) {
            repairs.push_back(RepairAction::update_active_subscription(*s.profile_id));
        }
        if (s.raw_tcp_tested > 0 && s.raw_tcp_ok > 0) {
            return make_report(
                DiagnosisCategory::SubscriptionService, DiagnosisConfidence::Medium,
                tx("节点端口可达但代理握手超时", "Node ports reachable but proxy handshake timed out"),
                zh ? std::format("{}/{} TCP 连通", s.raw_tcp_ok, s.raw_tcp_tested)
                   : std::format("{}/{} TCP ok", s.raw_tcp_ok, s.raw_tcp_tested),
                std::move(checks),
                {tx("更新订阅以拉取最新节点凭证", "Update subscription to fetch latest credentials"),
                 tx("若仍失败，请切换手机热点复测", "If still failing, test on a mobile hotspot")},
                {tx("服务商可能变更了节点密码、UUID 或端口",
                    "Provider may have rotated node credentials or ports"),
                 tx("节点上游网关临时故障", "Provider upstream gateway is temporarily down"),
                 tx("当前网络在 TCP 握手后丢弃了加密流量",
                    "Current network drops traffic after initial TCP handshake")},
                std::move(repairs));
        }
        return make_report(
            DiagnosisCategory::Inconclusive, DiagnosisConfidence::Medium,
            tx("直连正常，但所有抽检节点均超时", "Direct internet works, but all tested nodes timed out"), "",
            std::move(checks),
            {tx("切换手机热点复测：若热点可用，说明当前网络封锁了代理流量",
                "Test on a mobile hotspot: if it works, current network blocks proxy traffic"),
             tx("尝试更新订阅", "Try updating the subscription")},
            {tx("当前网络防火墙拦截了代理端口或海外 IP",
                "Current firewall blocks proxy ports or overseas IPs"),
             tx("订阅服务商临时故障或套餐受限",
                "Subscription provider outage or account restriction")},
            std::move(repairs));
    }

    // 5. Latency or Healthy
    const uint32_t direct_ms = s.direct_latency_ms.value_or(0);
    if (direct_ms > kHighDirectLatencyMs) {
        return make_report(
            DiagnosisCategory::LocalNetwork, DiagnosisConfidence::Medium,
            tx("本地直连基线延迟偏高", "Direct internet baseline latency is high"),
            zh ? std::format("直连 {} ms", direct_ms) : std::format("Direct {} ms", direct_ms),
            std::move(checks),
            {tx("检查 Wi-Fi 信号或暂停本地大流量下载",
                "Check Wi-Fi signal or pause heavy local downloads")},
            {tx("局域网拥塞或无线信号干扰", "Local Wi-Fi interference or congested LAN"),
             tx("运营商或出口带宽限速", "ISP or upstream bandwidth throttling")},
            {});
    }
    if (s.current_delay_ms && *s.current_delay_ms > kElevatedLatencyMs) {
        const uint32_t cur_ms = *s.current_delay_ms;
        if (s.group_name && s.best_alt && s.best_alt->second + 120 < cur_ms) {
            return make_report(
                DiagnosisCategory::HighLatency, DiagnosisConfidence::High,
                tx("当前节点较慢，存在更快节点", "Current node is slow; a faster node is available"),
                std::format("{} ms -> {} ms", cur_ms, s.best_alt->second),
                std::move(checks),
                {tx("切换至更低延迟节点", "Switch to the faster node")},
                {tx("当前节点负载较高或路由绕行", "Selected node is congested or taking a longer route")},
                {RepairAction::switch_fastest_node(*s.group_name, s.best_alt->first, s.best_alt->second)});
        }
        return make_report(
            DiagnosisCategory::HighLatency, DiagnosisConfidence::Medium,
            cur_ms > kHighLatencyMs ? tx("代理延迟过高", "Proxy latency is very high")
                                    : tx("代理延迟偏高", "Proxy latency is elevated"),
            std::format("{} ms", cur_ms),
            std::move(checks),
            {tx("尝试切换至地理更近地区如香港、日本或新加坡",
                "Try a closer region such as HK, JP, or SG")},
            {tx("国际出口晚高峰拥塞", "Peak-hour congestion on international links"),
             tx("所选节点物理距离较远", "Selected node region is physically distant")},
            {});
    }

    std::string detail;
    if (s.direct_latency_ms && s.current_delay_ms) {
        detail = zh ? std::format("直连 {} ms · 节点 {} ms", *s.direct_latency_ms, *s.current_delay_ms)
                    : std::format("Direct {} ms · Node {} ms", *s.direct_latency_ms, *s.current_delay_ms);
    } else if (s.current_delay_ms) {
        detail = zh ? std::format("节点 {} ms", *s.current_delay_ms)
                    : std::format("Node {} ms", *s.current_delay_ms);
    } else if (s.direct_latency_ms) {
        detail = zh ? std::format("直连 {} ms", *s.direct_latency_ms)
                    : std::format("Direct {} ms", *s.direct_latency_ms);
    }
    std::vector<std::string> hyps;
    if (s.env_proxy_detected) {
        hyps.push_back(zh ? std::format("检测到环境变量代理: {}", *s.env_proxy_detected)
                          : std::format("HTTP_PROXY is set in environment: {}", *s.env_proxy_detected));
    }
    return make_report(
        DiagnosisCategory::Healthy, DiagnosisConfidence::High,
        tx("网络与当前代理节点状态正常", "Network and active proxy node look healthy"), std::move(detail),
        std::move(checks), {}, std::move(hyps), {});
}

} // namespace

std::optional<int64_t> parse_http_date_unix(std::string_view raw) {
    std::istringstream iss{std::string(raw)};
    std::vector<std::string> parts;
    std::string tok;
    while (iss >> tok) parts.push_back(tok);
    if (parts.size() < 5) return std::nullopt;

    int64_t day = 0;
    int64_t year = 0;
    try {
        day = std::stoll(parts[1]);
        year = std::stoll(parts[3]);
    } catch (...) {
        return std::nullopt;
    }

    int64_t month = 0;
    const auto& m = parts[2];
    if (m == "Jan") month = 1;
    else if (m == "Feb") month = 2;
    else if (m == "Mar") month = 3;
    else if (m == "Apr") month = 4;
    else if (m == "May") month = 5;
    else if (m == "Jun") month = 6;
    else if (m == "Jul") month = 7;
    else if (m == "Aug") month = 8;
    else if (m == "Sep") month = 9;
    else if (m == "Oct") month = 10;
    else if (m == "Nov") month = 11;
    else if (m == "Dec") month = 12;
    else return std::nullopt;

    const auto c1 = parts[4].find(':');
    const auto c2 = (c1 != std::string::npos) ? parts[4].find(':', c1 + 1) : std::string::npos;
    if (c1 == std::string::npos || c2 == std::string::npos) return std::nullopt;
    int64_t hour = 0;
    int64_t min = 0;
    int64_t sec = 0;
    try {
        hour = std::stoll(parts[4].substr(0, c1));
        min = std::stoll(parts[4].substr(c1 + 1, c2 - c1 - 1));
        sec = std::stoll(parts[4].substr(c2 + 1));
    } catch (...) {
        return std::nullopt;
    }
    const auto days = days_from_civil(year, month, day);
    if (!days) return std::nullopt;
    return (*days) * 86400 + hour * 3600 + min * 60 + sec;
}

domain::DiagnosisReport run_network_diagnosis(const DiagnosisInput& input) {
    return run_network_diagnosis_with_progress(input, nullptr);
}

domain::DiagnosisReport run_network_diagnosis_with_progress(
    const DiagnosisInput& input,
    const std::function<void(const domain::DiagnosisCheck&)>& on_check) {
    const auto started = std::chrono::steady_clock::now();
    std::mutex cb_mtx;
    auto emit = [&](const DiagnosisCheck& chk) {
        if (on_check) {
            std::lock_guard<std::mutex> lock(cb_mtx);
            on_check(chk);
        }
    };

    const bool zh = input.zh;
    auto tx = [zh](const char* z, const char* e) -> const char* {
        return zh ? z : e;
    };

    ProbeSignals signals;
    signals.mode = input.settings.mode;
    signals.tun_active = input.tun_verified.value_or(input.settings.tun_enabled);
    std::vector<DiagnosisCheck> checks;

    // Layer 1: Core & local port
    std::optional<KernelRpcClient> live_client;
    {
        const uint16_t port = input.settings.mixed_port;
        const bool port_open = infra::wait_for_local_port(port, std::chrono::milliseconds(250));
        signals.mixed_port_open = port_open;
        std::string version_label;
        if (input.controller_addr && !input.controller_addr->empty()) {
            if (auto api = KernelRpcClient::create(*input.controller_addr, input.controller_secret)) {
                if (auto ver = api->get_version()) {
                    if (auto cfg = api->get_configs_summary()) {
                        signals.mode = cfg->mode;
                        signals.tun_active = input.tun_verified.value_or(cfg->tun_enabled);
                    }
                    version_label = *ver;
                    signals.core_running = true;
                    live_client = std::move(*api);
                }
            }
        }
        DiagnosisCheck chk;
        chk.id = "core";
        chk.layer = "local";
        chk.title_key = tx("内核与本地端口", "Core & Local Port");
        if (signals.core_running && port_open) {
            chk.status = CheckStatus::Pass;
            chk.detail = std::format("{} · :{}", version_label, port);
        } else if (signals.core_running) {
            chk.status = CheckStatus::Warning;
            chk.detail = zh ? std::format("{} · :{} 未监听", version_label, port)
                            : std::format("{} · :{} closed", version_label, port);
        } else {
            chk.status = CheckStatus::Fail;
            chk.detail = tx("已停止", "Stopped");
        }
        emit(chk);
        checks.push_back(std::move(chk));
    }

    // Layer 1: System Proxy
    {
        DiagnosisCheck chk;
        chk.id = "system_proxy";
        chk.layer = "local";
        chk.title_key = tx("系统代理与路由", "System Proxy & Route");
        if (input.tun_verified.has_value()) {
            chk.title_key = tx("VPN 接口", "VPN interface");
            chk.status = *input.tun_verified ? CheckStatus::Pass : CheckStatus::Warning;
            chk.detail = *input.tun_verified ? tx("已连接", "Connected") : tx("未连接", "Disconnected");
        } else if (input.skip_os_proxy) {
            signals.sys_proxy_active = input.settings.system_proxy_enabled;
            chk.status = CheckStatus::Skipped;
            chk.detail = tx("已跳过", "Skipped");
        } else {
            for (const char* k : {"HTTPS_PROXY", "HTTP_PROXY", "https_proxy", "http_proxy"}) {
                if (auto v = get_env_str(k)) {
                    signals.env_proxy_detected = v;
                    break;
                }
            }
            const auto snap = infra::get_live_system_proxy();
            const uint16_t port = input.settings.mixed_port;
            if (!snap) {
                chk.status = CheckStatus::Fail;
                chk.detail = snap.error();
            } else if (snap->enabled) {
                const std::string srv = trim_copy(snap->server);
                if (infra::is_loopback_proxy_server(srv, port)) {
                    signals.sys_proxy_active = true;
                    if (signals.mixed_port_open) {
                        chk.status = CheckStatus::Pass;
                        chk.detail = srv;
                    } else {
                        signals.stale_loopback_proxy = true;
                        chk.status = CheckStatus::Fail;
                        chk.detail = zh ? std::format("{} · 端口失效", srv)
                                        : std::format("{} · Dead", srv);
                    }
                } else if (const auto loop_port = extract_loopback_port(srv)) {
                    if (infra::wait_for_local_port(*loop_port, std::chrono::milliseconds(120))) {
                        chk.status = CheckStatus::Warning;
                        chk.detail = zh ? std::format("其他本地代理: {}", srv)
                                        : std::format("Other local: {}", srv);
                    } else {
                        signals.stale_loopback_proxy = true;
                        chk.status = CheckStatus::Fail;
                        chk.detail = zh ? std::format("{} · 端口失效", srv)
                                        : std::format("{} · Dead", srv);
                    }
                } else {
                    signals.corporate_proxy_detected = srv;
                    chk.status = CheckStatus::Warning;
                    chk.detail = zh ? std::format("外部代理: {}", srv)
                                    : std::format("External: {}", srv);
                }
            } else if (signals.tun_active) {
                chk.status = CheckStatus::Pass;
                chk.detail = "TUN";
            } else {
                chk.status = CheckStatus::Warning;
                chk.detail = tx("未开启", "Off");
            }
        }
        emit(chk);
        checks.push_back(std::move(chk));
    }

    // Layer 1: Subscription metadata
    {
        DiagnosisCheck chk;
        chk.id = "subscription";
        chk.layer = "subscription";
        chk.title_key = tx("当前订阅", "Active Subscription");
        if (!input.active_profile) {
            signals.profile_missing = true;
            chk.status = CheckStatus::Fail;
            chk.detail = tx("未选择", "None");
        } else {
            const auto& prof = *input.active_profile;
            signals.profile_id = prof.id;
            signals.profile_is_remote = prof.url.has_value();
            const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                                    std::chrono::system_clock::now().time_since_epoch())
                                    .count();
            if (prof.userinfo && prof.userinfo->expire_unix && *prof.userinfo->expire_unix < now) {
                signals.profile_expired = true;
                chk.status = CheckStatus::Fail;
                chk.detail = zh ? std::format("{} · 已到期", prof.name)
                                : std::format("{} · Expired", prof.name);
            } else if (prof.userinfo && prof.userinfo->total > 0 &&
                       prof.userinfo->used_bytes() >= prof.userinfo->total) {
                signals.profile_quota_exhausted = true;
                chk.status = CheckStatus::Fail;
                chk.detail = zh ? std::format("{} · 流量已用尽", prof.name)
                                : std::format("{} · Quota full", prof.name);
            } else if (prof.node_count == 0) {
                signals.profile_empty_nodes = true;
                chk.status = CheckStatus::Fail;
                chk.detail = zh ? std::format("{} · 0 节点", prof.name)
                                : std::format("{} · 0 nodes", prof.name);
            } else {
                chk.status = CheckStatus::Pass;
                chk.detail = zh ? std::format("{} · {} 节点", prof.name, prof.node_count)
                                : std::format("{} · {} nodes", prof.name, prof.node_count);
            }
        }
        emit(chk);
        checks.push_back(std::move(chk));
    }

    // Reuse yaml-cpp AST endpoint extractor (zero hand-rolled YAML parsing!)
    std::vector<ParsedNodeEndpoint> endpoints;
    if (input.profile_yaml_path) {
        if (auto raw_yaml = infra::read_text_file(*input.profile_yaml_path)) {
            endpoints = extract_yaml_node_endpoints(*raw_yaml);
        }
    }

    const auto valid_url = validate_latency_test_url(input.settings.latency_test_url);
    const std::string test_url = valid_url ? *valid_url : std::string(kDefaultDelayUrl);

    // Concurrent Layers 2 & 3
    auto fut_dns = std::async(std::launch::async, [&]() {
        ensure_diag_sockets();
        bool dns_failed = true;
        bool dns_hijacked = false;
        std::optional<uint32_t> dns_ms;
        std::string detail = tx("解析失败", "Lookup failed");
        const auto t0 = std::chrono::steady_clock::now();
        for (const char* host : kDnsProbeHosts) {
            addrinfo hints{};
            hints.ai_socktype = SOCK_STREAM;
            addrinfo* res = nullptr;
            if (getaddrinfo(host, "443", &hints, &res) == 0 && res) {
                const auto ms = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                          std::chrono::steady_clock::now() - t0)
                                                          .count());
                char ipbuf[INET6_ADDRSTRLEN]{};
                bool bad_ip = false;
                if (res->ai_family == AF_INET) {
                    const auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
                    inet_ntop(AF_INET, &sin->sin_addr, ipbuf, sizeof(ipbuf));
                    const uint32_t ip = ntohl(sin->sin_addr.s_addr);
                    bad_ip = ((ip >> 24) == 127 || ip == 0);
                } else if (res->ai_family == AF_INET6) {
                    const auto* sin6 = reinterpret_cast<sockaddr_in6*>(res->ai_addr);
                    inet_ntop(AF_INET6, &sin6->sin6_addr, ipbuf, sizeof(ipbuf));
                    bad_ip = IN6_IS_ADDR_LOOPBACK(&sin6->sin6_addr) || IN6_IS_ADDR_UNSPECIFIED(&sin6->sin6_addr);
                }
                freeaddrinfo(res);
                dns_failed = false;
                dns_hijacked = bad_ip;
                dns_ms = ms;
                detail = bad_ip ? std::format("{} -> {}", host, ipbuf) : std::string(ipbuf);
                break;
            }
        }
        DiagnosisCheck chk{"dns", "network", tx("DNS 解析", "DNS Resolution"),
                           (dns_failed || dns_hijacked) ? CheckStatus::Fail
                           : (dns_ms && *dns_ms > 400)  ? CheckStatus::Warning
                                                        : CheckStatus::Pass,
                           dns_ms, detail};
        emit(chk);
        return std::make_tuple(dns_failed, dns_hijacked, chk);
    });

    auto fut_captive = std::async(std::launch::async, [&]() {
        std::optional<std::string> captive_host;
        std::optional<uint32_t> captive_ms;
        for (const char* url : kCaptiveUrls) {
            infra::HttpRequest req;
            req.method = "GET";
            req.url = url;
            req.proxy_kind = infra::HttpProxyKind::BypassProxy;
            req.max_redirects = 0;
            req.timeout_ms = 2500;
            req.headers.emplace_back("User-Agent", "cclash/0.2.5");
            const auto t0 = std::chrono::steady_clock::now();
            if (auto resp = infra::http_request(req)) {
                const auto ms = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                          std::chrono::steady_clock::now() - t0)
                                                          .count());
                captive_ms = ms;
                if (resp->status_code == 301 || resp->status_code == 302 ||
                    resp->status_code == 303 || resp->status_code == 307 || resp->status_code == 308) {
                    const auto loc = resp->get_header("Location").value_or("portal");
                    captive_host = extract_host_from_url(loc).value_or("portal");
                    break;
                }
                if (resp->status_code == 204 || resp->status_code == 200) {
                    break;
                }
            }
        }
        DiagnosisCheck chk{"captive_portal", "network", tx("认证门户检测", "Captive Portal"),
                           captive_host ? CheckStatus::Fail : CheckStatus::Pass,
                           captive_ms,
                           captive_host ? (zh ? std::format("重定向至 {}", *captive_host)
                                              : std::format("Redirect -> {}", *captive_host))
                                        : tx("无劫持", "None")};
        emit(chk);
        return std::make_pair(captive_host, chk);
    });

    auto fut_https = std::async(std::launch::async, [&]() {
        struct OneHttps {
            bool offline = true;
            bool tls_err = false;
            std::optional<uint32_t> ms;
            std::optional<int64_t> skew;
            std::string detail;
        };
        std::vector<std::future<OneHttps>> futs;
        for (const char* url : kDirectHttpsUrls) {
            futs.push_back(std::async(std::launch::async, [url, zh]() {
                infra::HttpRequest req;
                req.method = "GET";
                req.url = url;
                req.proxy_kind = infra::HttpProxyKind::BypassProxy;
                req.max_redirects = 1;
                req.timeout_ms = 3000;
                req.headers.emplace_back("User-Agent", "cclash/0.2.5");
                const auto t0 = std::chrono::steady_clock::now();
                auto resp = infra::http_request(req);
                if (resp) {
                    const auto ms = static_cast<uint32_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                              std::chrono::steady_clock::now() - t0)
                                                              .count());
                    std::optional<int64_t> skew;
                    if (auto date = resp->get_header("Date")) {
                        if (auto srv = parse_http_date_unix(*date)) {
                            const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                                                    std::chrono::system_clock::now().time_since_epoch())
                                                    .count();
                            skew = now - *srv;
                        }
                    }
                    return OneHttps{false, false, ms, skew, std::format("HTTP {}", resp->status_code)};
                }
                return OneHttps{!resp.error().is_tls_error, resp.error().is_tls_error,
                                std::nullopt, std::nullopt,
                                resp.error().is_tls_error ? (zh ? "TLS 异常" : "TLS error")
                                                          : (zh ? "无法连接" : "Unreachable")};
            }));
        }

        OneHttps best;
        best.detail = tx("无法连接", "Unreachable");
        bool found_ok = false;
        bool saw_tls = false;
        for (auto& f : futs) {
            OneHttps r = f.get();
            if (r.tls_err) saw_tls = true;
            if (!r.offline && !r.tls_err) {
                if (!found_ok || r.ms.value_or(UINT32_MAX) < best.ms.value_or(UINT32_MAX)) {
                    best = std::move(r);
                    found_ok = true;
                }
            }
        }
        if (!found_ok) {
            best.offline = !saw_tls;
            best.tls_err = saw_tls;
            best.detail = saw_tls ? tx("TLS 异常", "TLS error") : tx("无法连接", "Unreachable");
        }

        DiagnosisCheck https_chk{
            "direct_https", "network", tx("直连互联网", "Direct Internet"),
            (best.offline || best.tls_err) ? CheckStatus::Fail
            : (best.ms && *best.ms > kHighDirectLatencyMs) ? CheckStatus::Warning
                                                           : CheckStatus::Pass,
            best.ms, best.detail};
        emit(https_chk);

        DiagnosisCheck clock_chk;
        clock_chk.id = "clock_skew";
        clock_chk.layer = "local";
        clock_chk.title_key = tx("系统时钟", "System Clock");
        if (best.skew) {
            clock_chk.status = (std::llabs(*best.skew) > kClockSkewWarnSecs) ? CheckStatus::Fail : CheckStatus::Pass;
            clock_chk.detail = std::format("{}{} s", (*best.skew >= 0 ? "+" : ""), *best.skew);
        } else {
            clock_chk.status = CheckStatus::Skipped;
            clock_chk.detail = tx("已跳过", "Skipped");
        }
        emit(clock_chk);
        return std::make_tuple(best.offline, best.tls_err, best.ms, best.skew, https_chk, clock_chk);
    });

    // Layer 3: Proxy & node sample probes
    struct ProxyResult {
        std::vector<DiagnosisCheck> checks;
        std::optional<std::string> group_name;
        std::optional<std::string> current_node;
        bool current_is_reject = false;
        std::optional<uint32_t> current_delay_ms;
        bool current_failed = false;
        size_t sampled_total = 0;
        size_t sampled_ok = 0;
        std::optional<std::pair<std::string, uint32_t>> best_alt;
        size_t port443_ok = 0;
        size_t non443_ok = 0;
        size_t non443_fail = 0;
        size_t udp_ok = 0;
        size_t udp_fail = 0;
        size_t tcp_proto_ok = 0;
        size_t raw_tcp_ok = 0;
        size_t raw_tcp_tested = 0;
    };

    auto fut_proxy = std::async(std::launch::async, [&]() -> ProxyResult {
        ProxyResult res;
        auto emit_skipped = [&]() {
            DiagnosisCheck cur{"current_node", "subscription", tx("当前节点", "Current Node"),
                               CheckStatus::Skipped, std::nullopt, tx("内核已停止", "Core stopped")};
            DiagnosisCheck smp{"sample_nodes", "subscription", tx("其他节点抽检", "Sample Nodes"),
                               CheckStatus::Skipped, std::nullopt, tx("内核已停止", "Core stopped")};
            emit(cur);
            emit(smp);
            res.checks.push_back(std::move(cur));
            res.checks.push_back(std::move(smp));
            return res;
        };
        if (!live_client) return emit_skipped();
        auto snap = live_client->get_proxies();
        if (!snap) return emit_skipped();

        const ProxyGroup* grp = nullptr;
        if (input.primary_group) {
            for (const auto& g : snap->groups) {
                if (g.name == *input.primary_group) {
                    grp = &g;
                    break;
                }
            }
        }
        if (!grp) {
            for (const auto& g : snap->groups) {
                if (!g.hidden && g.group_type.is_selectable()) {
                    grp = &g;
                    break;
                }
            }
        }
        if (!grp) {
            for (const auto& g : snap->groups) {
                if (!g.hidden) {
                    grp = &g;
                    break;
                }
            }
        }
        if (!grp || trim_sv(grp->now).empty()) return res;

        res.group_name = grp->name;
        const std::string now = trim_copy(grp->now);
        res.current_node = now;

        if (now == "REJECT" || now == "REJECT-DROP") {
            res.current_is_reject = true;
            DiagnosisCheck chk{"current_node", "local", tx("当前节点", "Current Node"), CheckStatus::Fail, std::nullopt, now};
            emit(chk);
            res.checks.push_back(std::move(chk));
            return res;
        }

        std::vector<std::string> candidates;
        for (const auto& m : grp->all) {
            if (m == now || m == "DIRECT" || m == "REJECT" || m == "REJECT-DROP" || m == "PASS" ||
                is_info_banner_node(m)) {
                continue;
            }
            if (const auto it = snap->nodes.find(m); it != snap->nodes.end()) {
                const auto& t = it->second.node_type;
                if (t == "Selector" || t == "URLTest" || t == "Fallback" ||
                    t == "LoadBalance" || t == "Relay" || t == "Compatible") {
                    continue;
                }
            }
            candidates.push_back(m);
        }
        std::vector<std::string> samples;
        if (candidates.size() <= kMaxSampleNodes) {
            samples = candidates;
        } else {
            const size_t step = std::max<size_t>(1, candidates.size() / kMaxSampleNodes);
            for (size_t i = 0; i < candidates.size() && samples.size() < kMaxSampleNodes; i += step) {
                samples.push_back(candidates[i]);
            }
            for (const auto& c : candidates) {
                if (samples.size() >= kMaxSampleNodes) break;
                if (std::find(samples.begin(), samples.end(), c) == samples.end()) {
                    samples.push_back(c);
                }
            }
        }

        auto cur_fut = std::async(std::launch::async, [&]() {
            return live_client->test_node_delay(now, test_url, 3500);
        });
        std::vector<std::future<std::pair<std::string, std::optional<uint32_t>>>> smp_futs;
        for (const auto& n : samples) {
            smp_futs.push_back(std::async(std::launch::async, [&, n]() {
                auto d = live_client->test_node_delay(n, test_url, 3500);
                return std::make_pair(n, d ? std::optional<uint32_t>(*d) : std::nullopt);
            }));
        }

        const auto cur_res = cur_fut.get();
        const std::optional<uint32_t> cur_delay =
            (cur_res && *cur_res > 0) ? std::optional<uint32_t>(*cur_res) : std::nullopt;
        if (cur_delay) {
            res.current_delay_ms = *cur_delay;
            DiagnosisCheck chk{"current_node", "subscription", tx("当前节点", "Current Node"),
                               (*cur_delay > kElevatedLatencyMs) ? CheckStatus::Warning : CheckStatus::Pass,
                               *cur_delay, truncate_utf8(now, 24)};
            emit(chk);
            res.checks.push_back(std::move(chk));
        } else {
            res.current_failed = true;
            DiagnosisCheck chk{"current_node", "subscription", tx("当前节点", "Current Node"),
                               CheckStatus::Fail, std::nullopt,
                               zh ? std::format("{} · 超时", truncate_utf8(now, 18))
                                  : std::format("{} · Timeout", truncate_utf8(now, 18))};
            emit(chk);
            res.checks.push_back(std::move(chk));
        }

        auto tally_ep = [&](const std::string& name, bool ok) {
            for (const auto& ep : endpoints) {
                if (ep.name == name) {
                    if (is_udp_protocol(ep.node_type)) {
                        if (ok) ++res.udp_ok; else ++res.udp_fail;
                    } else if (ok) {
                        ++res.tcp_proto_ok;
                    }
                    if (ep.port == 443) {
                        if (ok) ++res.port443_ok;
                    } else {
                        if (ok) ++res.non443_ok; else ++res.non443_fail;
                    }
                    break;
                }
            }
        };

        tally_ep(now, cur_delay.has_value());
        res.sampled_total = smp_futs.size();
        for (auto& sf : smp_futs) {
            auto [name, delay] = sf.get();
            const bool ok = delay && *delay > 0;
            if (ok) {
                ++res.sampled_ok;
                if (!res.best_alt || *delay < res.best_alt->second) {
                    res.best_alt = std::make_pair(name, *delay);
                }
            }
            tally_ep(name, ok);
        }

        if (res.sampled_total == 0) {
            DiagnosisCheck chk{"sample_nodes", "subscription", tx("其他节点抽检", "Sample Nodes"),
                               CheckStatus::Skipped, std::nullopt, tx("无", "None")};
            emit(chk);
            res.checks.push_back(std::move(chk));
        } else {
            const std::string detail = res.best_alt
                                           ? (zh ? std::format("{}/{} 可用 · 最快 {} ms", res.sampled_ok, res.sampled_total, res.best_alt->second)
                                                 : std::format("{}/{} ok · best {} ms", res.sampled_ok, res.sampled_total, res.best_alt->second))
                                           : (zh ? std::format("0/{} 可用", res.sampled_total)
                                                 : std::format("0/{} ok", res.sampled_total));
            const CheckStatus st = (res.sampled_ok == 0) ? CheckStatus::Fail
                                   : (res.sampled_ok * 2 < res.sampled_total) ? CheckStatus::Warning
                                                                              : CheckStatus::Pass;
            DiagnosisCheck chk{"sample_nodes", "subscription", tx("其他节点抽检", "Sample Nodes"), st,
                               res.best_alt ? std::optional<uint32_t>(res.best_alt->second) : std::nullopt, detail};
            emit(chk);
            res.checks.push_back(std::move(chk));
        }

        if (res.current_failed && res.sampled_ok == 0) {
            std::vector<const ParsedNodeEndpoint*> targets;
            std::vector<std::string> names_to_check;
            names_to_check.push_back(now);
            names_to_check.insert(names_to_check.end(), samples.begin(), samples.end());
            for (const auto& nm : names_to_check) {
                if (targets.size() >= kMaxTcpProbes) break;
                for (const auto& ep : endpoints) {
                    if (ep.name == nm && !is_udp_protocol(ep.node_type) && ep.port > 0) {
                        const bool dup = std::any_of(targets.begin(), targets.end(), [&](const ParsedNodeEndpoint* t) {
                            return t->server == ep.server && t->port == ep.port;
                        });
                        if (!dup) targets.push_back(&ep);
                        break;
                    }
                }
            }
            if (!targets.empty()) {
                std::vector<std::future<bool>> tcp_futs;
                for (const auto* ep : targets) {
                    tcp_futs.push_back(std::async(std::launch::async, [s = ep->server, p = ep->port]() {
                        return raw_tcp_reachable(s, p);
                    }));
                }
                size_t ok_n = 0;
                for (auto& tf : tcp_futs) {
                    if (tf.get()) ++ok_n;
                }
                res.raw_tcp_tested = targets.size();
                res.raw_tcp_ok = ok_n;
                DiagnosisCheck chk{"port_contrast", "network", tx("节点 TCP 连通性", "Node TCP Reachability"),
                                   (ok_n == 0) ? CheckStatus::Fail
                                   : (ok_n < targets.size()) ? CheckStatus::Warning
                                                             : CheckStatus::Pass,
                                   std::nullopt,
                                   zh ? std::format("{}/{} TCP 连通", ok_n, targets.size())
                                      : std::format("{}/{} TCP ok", ok_n, targets.size())};
                emit(chk);
                res.checks.push_back(std::move(chk));
            }
        }
        return res;
    });

    auto [dns_failed, dns_hijacked, dns_chk] = fut_dns.get();
    auto [captive_host, captive_chk] = fut_captive.get();
    auto [direct_offline, tls_mitm, direct_ms, clock_skew, https_chk, clock_chk] = fut_https.get();
    ProxyResult proxy_res = fut_proxy.get();

    signals.dns_failed = dns_failed;
    signals.dns_hijacked = dns_hijacked;
    signals.captive_portal_host = captive_host;
    signals.direct_offline = direct_offline;
    signals.direct_latency_ms = direct_ms;
    signals.tls_mitm = tls_mitm;
    signals.clock_skew_secs = clock_skew;

    checks.push_back(std::move(dns_chk));
    checks.push_back(std::move(captive_chk));
    checks.push_back(std::move(https_chk));
    checks.push_back(std::move(clock_chk));
    for (auto& c : proxy_res.checks) checks.push_back(std::move(c));

    signals.group_name = proxy_res.group_name;
    signals.current_node = proxy_res.current_node;
    signals.current_is_reject = proxy_res.current_is_reject;
    signals.current_delay_ms = proxy_res.current_delay_ms;
    signals.current_failed = proxy_res.current_failed;
    signals.sampled_total = proxy_res.sampled_total;
    signals.sampled_ok = proxy_res.sampled_ok;
    signals.best_alt = proxy_res.best_alt;
    signals.port443_ok = proxy_res.port443_ok;
    signals.non443_ok = proxy_res.non443_ok;
    signals.non443_fail = proxy_res.non443_fail;
    signals.udp_ok = proxy_res.udp_ok;
    signals.udp_fail = proxy_res.udp_fail;
    signals.tcp_proto_ok = proxy_res.tcp_proto_ok;
    signals.raw_tcp_ok = proxy_res.raw_tcp_ok;
    signals.raw_tcp_tested = proxy_res.raw_tcp_tested;

    auto report = synthesize_verdict(signals, std::move(checks), zh);
    report.elapsed_ms = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - started)
            .count());
    return report;
}

std::span<const domain::WebsiteProbeTarget> default_mainstream_websites() noexcept {
    using C = domain::WebsiteCategory;
    static const std::array<domain::WebsiteProbeTarget, 32> kTargets = {{
        // Domestic (6, overseas=false)
        {"baidu",       "百度",         "Baidu",          "baidu.com",            "https://www.baidu.com/",                   C::Domestic, false, false},
        {"bilibili",    "哔哩哔哩",     "Bilibili",       "bilibili.com",         "https://www.bilibili.com/",                C::Domestic, false, false},
        {"wechat",      "微信",         "WeChat",         "weixin.qq.com",        "https://weixin.qq.com/",                   C::Domestic, false, false},
        {"taobao",      "淘宝",         "Taobao",         "taobao.com",           "https://www.taobao.com/",                  C::Domestic, false, false},
        {"zhihu",       "知乎",         "Zhihu",          "zhihu.com",            "https://www.zhihu.com/",                   C::Domestic, false, false},
        {"netease",     "网易云音乐",   "NetEase Music",  "music.163.com",        "https://music.163.com/",                   C::Domestic, false, false},
        // AI (5, overseas=true)
        {"chatgpt",     "ChatGPT",      "ChatGPT",        "chatgpt.com",          "https://chatgpt.com/",                     C::Ai,       true,  true},
        {"claude",      "Claude",       "Claude",         "claude.ai",            "https://claude.ai/",                       C::Ai,       true,  true},
        {"gemini",      "Gemini",       "Gemini",         "gemini.google.com",    "https://gemini.google.com/",               C::Ai,       true,  true},
        {"perplexity",  "Perplexity",   "Perplexity",     "perplexity.ai",        "https://www.perplexity.ai/",               C::Ai,       true,  false},
        {"huggingface", "Hugging Face", "Hugging Face",   "huggingface.co",       "https://huggingface.co/",                  C::Ai,       true,  false},
        // Dev (6)
        {"github",      "GitHub",       "GitHub",         "github.com",           "https://github.com/",                      C::Dev,      true,  false},
        {"cloudflare",  "Cloudflare",   "Cloudflare",     "cloudflare.com",       "https://www.cloudflare.com/cdn-cgi/trace", C::Dev,      true,  false},
        {"docker",      "Docker Hub",   "Docker Hub",     "hub.docker.com",       "https://hub.docker.com/",                  C::Dev,      true,  false},
        {"npm",         "npm",          "npm",            "registry.npmjs.org",   "https://registry.npmjs.org/",              C::Dev,      true,  false},
        {"pypi",        "PyPI",         "PyPI",           "pypi.org",             "https://pypi.org/",                        C::Dev,      true,  false},
        {"apple",       "Apple",        "Apple",          "apple.com",            "https://www.apple.com/",                   C::Dev,      false, false},
        // Media (4, overseas=true)
        {"youtube",     "YouTube",      "YouTube",        "youtube.com",          "https://www.youtube.com/generate_204",     C::Media,    true,  false},
        {"netflix",     "Netflix",      "Netflix",        "netflix.com",          "https://www.netflix.com/",                 C::Media,    true,  true},
        {"spotify",     "Spotify",      "Spotify",        "spotify.com",          "https://open.spotify.com/",                C::Media,    true,  true},
        {"twitch",      "Twitch",       "Twitch",         "twitch.tv",            "https://www.twitch.tv/",                   C::Media,    true,  false},
        // Social (4, overseas=true)
        {"google",      "Google",       "Google",         "google.com",           "https://www.google.com/generate_204",      C::Social,   true,  false},
        {"x",           "X",            "X",              "x.com",                "https://x.com/",                           C::Social,   true,  false},
        {"telegram",    "Telegram",     "Telegram",       "telegram.org",         "https://telegram.org/",                    C::Social,   true,  false},
        {"reddit",      "Reddit",       "Reddit",         "reddit.com",           "https://www.reddit.com/",                  C::Social,   true,  false},
        // Gaming (3, overseas=true)
        {"steam",       "Steam",        "Steam",          "steampowered.com",     "https://store.steampowered.com/",          C::Gaming,   true,  false},
        {"discord",     "Discord",      "Discord",        "discord.com",          "https://discord.com/",                     C::Gaming,   true,  false},
        {"epic",        "Epic Games",   "Epic Games",     "store.epicgames.com",  "https://store.epicgames.com/",             C::Gaming,   true,  false},
        // Academic (4, overseas=true)
        {"scholar",     "Google 学术",  "Google Scholar", "scholar.google.com",   "https://scholar.google.com/",              C::Academic, true,  false},
        {"arxiv",       "arXiv",        "arXiv",          "arxiv.org",            "https://arxiv.org/",                       C::Academic, true,  false},
        {"ieee",        "IEEE Xplore",  "IEEE Xplore",    "ieeexplore.ieee.org",  "https://ieeexplore.ieee.org/",             C::Academic, true,  false},
        {"wikipedia",   "Wikipedia",    "Wikipedia",      "wikipedia.org",        "https://www.wikipedia.org/",               C::Academic, true,  false},
    }};
    return kTargets;
}

domain::WebsiteProbeStatus classify_website_http_status(
    uint16_t http_status,
    bool geo_sensitive) noexcept {
    if (http_status == 0 || http_status == 408 || http_status >= 500) {
        return domain::WebsiteProbeStatus::Timeout;
    }
    if (http_status == 451 || (geo_sensitive && http_status == 403)) {
        return domain::WebsiteProbeStatus::GeoRestricted;
    }
    return domain::WebsiteProbeStatus::Reachable;
}

domain::WebsiteProbeResult probe_single_website(
    const domain::WebsiteProbeTarget& target,
    std::optional<uint16_t> local_proxy_port,
    uint32_t timeout_ms) {
    domain::WebsiteProbeResult result;
    result.id = target.id;
    result.status = domain::WebsiteProbeStatus::Timeout;

    infra::HttpRequest req;
    req.method = "HEAD";
    req.url = target.probe_url;
    req.timeout_ms = std::clamp<uint32_t>(timeout_ms, 500u, 15000u);
    req.max_redirects = 2u;
    req.max_response_bytes = 8192u;
    req.https_only = false;
    req.headers.emplace_back(
        "User-Agent",
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36");

    bool loopback_target = false;
    {
        std::string_view u = target.probe_url;
        if (const auto scheme = u.find("://"); scheme != std::string_view::npos) {
            u.remove_prefix(scheme + 3);
        }
        if (const auto slash = u.find('/'); slash != std::string_view::npos) {
            u = u.substr(0, slash);
        }
        if (!u.empty() && u.front() == '[') {
            if (const auto rb = u.find(']'); rb != std::string_view::npos) {
                u = u.substr(1, rb - 1);
            }
        } else if (const auto colon = u.rfind(':'); colon != std::string_view::npos) {
            u = u.substr(0, colon);
        }
        loopback_target = domain::is_loopback_host(u);
    }

    if (local_proxy_port && *local_proxy_port > 0 && !loopback_target) {
        req.proxy_kind = infra::HttpProxyKind::NamedProxy;
        req.proxy_host_port = std::format("127.0.0.1:{}", *local_proxy_port);
    } else {
        req.proxy_kind = infra::HttpProxyKind::BypassProxy;
    }

    auto execute_once = [&](const infra::HttpRequest& r)
        -> std::pair<std::expected<infra::HttpResponse, infra::HttpError>, uint32_t> {
        const auto t0 = std::chrono::steady_clock::now();
        auto resp = infra::http_request(r);
        const auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0)
            .count();
        const uint32_t ms = static_cast<uint32_t>(std::max<int64_t>(1, elapsed));
        return {std::move(resp), ms};
    };

    auto [resp, ms] = execute_once(req);
    if (resp && (resp->status_code == 405 || resp->status_code == 501)) {
        req.method = "GET";
        auto retry = execute_once(req);
        resp = std::move(retry.first);
        ms = retry.second;
    }

    if (!resp) {
        result.status = domain::WebsiteProbeStatus::Timeout;
        result.http_status = 0;
        result.latency_ms = 0;
        return result;
    }

    result.http_status = resp->status_code;
    result.status = classify_website_http_status(resp->status_code, target.geo_sensitive);
    result.latency_ms = (result.status == domain::WebsiteProbeStatus::Timeout) ? 0u : ms;
    return result;
}

std::vector<domain::WebsiteProbeResult> probe_websites_batch(
    std::span<const domain::WebsiteProbeTarget> targets,
    std::optional<uint16_t> local_proxy_port,
    const std::function<void(const domain::WebsiteProbeResult&)>& on_each,
    uint32_t timeout_ms,
    std::size_t max_concurrency) {
    std::vector<domain::WebsiteProbeResult> results(targets.size());
    if (targets.empty()) return results;

    const std::size_t worker_count = std::clamp<std::size_t>(
        max_concurrency == 0u ? 8u : max_concurrency, 1u, targets.size());
    std::atomic<std::size_t> next_idx{0u};
    std::mutex cb_mu;

    std::vector<std::thread> workers;
    workers.reserve(worker_count);
    for (std::size_t w = 0; w < worker_count; ++w) {
        workers.emplace_back([&]() {
            for (;;) {
                const std::size_t i = next_idx.fetch_add(1u, std::memory_order_relaxed);
                if (i >= targets.size()) break;
                auto r = probe_single_website(targets[i], local_proxy_port, timeout_ms);
                results[i] = r;
                if (on_each) {
                    std::lock_guard lk(cb_mu);
                    on_each(r);
                }
            }
        });
    }
    for (auto& th : workers) {
        if (th.joinable()) th.join();
    }
    return results;
}

std::vector<domain::WebsiteProbeResult> probe_mainstream_websites(
    std::optional<uint16_t> local_proxy_port,
    const std::function<void(const domain::WebsiteProbeResult&)>& on_each,
    uint32_t timeout_ms) {
    return probe_websites_batch(default_mainstream_websites(), local_proxy_port, on_each, timeout_ms, 8u);
}

} // namespace cclash::engine
