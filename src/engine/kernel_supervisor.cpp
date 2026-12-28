#include "cclash/engine/kernel_supervisor.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <format>
#include <future>
#include <mutex>

#include <cproxy/core/proxy_kernel.hpp>

#include "cclash/domain/text.hpp"
#include "cclash/engine/kernel_engine.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::engine {

namespace {

constexpr std::array<const wchar_t*, 4> kBundledGeodataFiles = {
    L"geoip.metadb", L"geosite.dat", L"country.mmdb", L"geoip.dat",
};

std::atomic<uint64_t> g_secret_counter{1};

bool same_path_ci(const std::filesystem::path& a, const std::filesystem::path& b) {
    return _wcsicmp(a.wstring().c_str(), b.wstring().c_str()) == 0;
}

bool probe_http_204_ok(
    std::string_view url, infra::HttpProxyKind kind, std::string_view proxy_hp, uint32_t timeout_ms) {
    infra::HttpRequest req;
    req.method = "GET";
    req.url = std::string(url);
    req.proxy_kind = kind;
    req.proxy_host_port = std::string(proxy_hp);
    req.timeout_ms = timeout_ms;
    req.max_redirects = 1;
    req.headers.emplace_back("User-Agent", "cclash/0.2.1");
    auto resp = infra::http_request(req);
    return resp && resp->status_code >= 200 && resp->status_code < 400;
}

std::filesystem::path builtin_kernel_marker() {
    auto cur = infra::current_executable_path();
    return cur.empty() ? std::filesystem::path(L"cproxy") : cur;
}

std::mutex g_android_hooks_mtx;
AndroidVpnKernelHooks g_android_hooks{};

} // namespace

std::filesystem::path managed_core_path(const std::filesystem::path& data_dir) {
    return data_dir / L"core";
}

std::vector<std::filesystem::path> bundled_core_candidates() {
    std::vector<std::filesystem::path> out;
    const auto cur_exe = infra::current_executable_path();
    if (!cur_exe.empty()) {
        const auto dir = cur_exe.parent_path();
        out.push_back(dir / L"resources" / L"core");
        out.push_back(dir / L"core");
        out.push_back(dir);
        const auto p2 = dir.parent_path().parent_path();
        if (!p2.empty()) out.push_back(p2 / L"assets" / L"core");
        const auto p3 = p2.parent_path();
        if (!p3.empty()) out.push_back(p3 / L"assets" / L"core");
        const auto p4 = p3.parent_path();
        if (!p4.empty()) out.push_back(p4 / L"assets" / L"core");
    }
    return out;
}

std::expected<KernelProbeResult, std::string> probe_core_binary(const std::filesystem::path& exe_path) {
    const auto p = exe_path.empty() ? builtin_kernel_marker() : exe_path;
    return KernelProbeResult{p, std::string(cproxy::ProxyKernel::version()), true};
}

std::optional<KernelProbeResult> discover_existing_core(
    const std::filesystem::path&, const std::optional<std::filesystem::path>&) {
    return KernelProbeResult{builtin_kernel_marker(), std::string(cproxy::ProxyKernel::version()), true};
}

void ensure_bundled_geodata_seeded(
    const std::filesystem::path& core_exe, const std::filesystem::path& data_dir) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir, ec);
    std::vector<std::filesystem::path> search_dirs;
    auto push_dir = [&](const std::filesystem::path& d) {
        if (!d.empty() && std::filesystem::is_directory(d, ec) &&
            std::none_of(search_dirs.begin(), search_dirs.end(), [&](const auto& x) { return same_path_ci(x, d); })) {
            search_dirs.push_back(d);
        }
    };
    if (!core_exe.empty()) push_dir(std::filesystem::is_directory(core_exe, ec) ? core_exe : core_exe.parent_path());
    for (const auto& cand : bundled_core_candidates()) push_dir(cand);

    for (const wchar_t* file_name : kBundledGeodataFiles) {
        const auto dest = data_dir / file_name;
        if (std::filesystem::is_regular_file(dest, ec) && std::filesystem::file_size(dest, ec) > 64) continue;
        for (const auto& dir : search_dirs) {
            const auto src = dir / file_name;
            if (std::filesystem::is_regular_file(src, ec) && std::filesystem::file_size(src, ec) > 64) {
                const auto tmp = data_dir / (std::wstring(file_name) + L".tmp." + std::to_wstring(GetCurrentProcessId()));
                if (std::filesystem::copy_file(src, tmp, std::filesystem::copy_options::overwrite_existing, ec)) {
                    MoveFileExW(tmp.c_str(), dest.c_str(), MOVEFILE_REPLACE_EXISTING);
                } else {
                    std::filesystem::remove(tmp, ec);
                }
                break;
            }
        }
    }
}

std::expected<uint16_t, std::string> allocate_free_loopback_port() {
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return std::unexpected("Allocate loopback port: socket failed");
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        closesocket(s);
        return std::unexpected("Allocate loopback port: bind failed");
    }
    int len = sizeof(addr);
    if (getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len) != 0) {
        closesocket(s);
        return std::unexpected("Allocate loopback port: getsockname failed");
    }
    const uint16_t port = ntohs(addr.sin_port);
    closesocket(s);
    return port;
}

std::string generate_controller_secret() {
    const uint64_t seq = g_secret_counter.fetch_add(1, std::memory_order_relaxed);
    const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    const std::string seed = std::format("cclash-secret-v1:{}:{}:{}", now_ns, GetCurrentProcessId(), seq);
    auto hex = infra::sha256_hex(seed);
    return (hex && hex->size() >= 32) ? hex->substr(0, 32) : "cclashfallbacksecret000000000001";
}

struct KernelSupervisor::Impl {
    KernelEngine engine;
    std::optional<domain::KernelRunningInfo> running;
};

KernelSupervisor::KernelSupervisor() : impl_(std::make_unique<Impl>()) {}
KernelSupervisor::~KernelSupervisor() = default;
KernelSupervisor::KernelSupervisor(KernelSupervisor&&) noexcept = default;
KernelSupervisor& KernelSupervisor::operator=(KernelSupervisor&&) noexcept = default;

const std::optional<domain::KernelRunningInfo>& KernelSupervisor::running_info() const noexcept {
    return impl_->running;
}

bool KernelSupervisor::is_running() {
    if (!impl_) return false;
    const bool alive = impl_->engine.is_running();
    if (!alive) impl_->running.reset();
    return alive;
}

std::expected<void, std::string> KernelSupervisor::test_config(
    const std::filesystem::path&, const std::filesystem::path&, const std::filesystem::path& yaml_path) {
    auto yaml = infra::read_text_file(yaml_path);
    if (!yaml) return std::unexpected(std::format("Read config YAML: {}", yaml.error()));
    auto parsed = cproxy::ProxyKernel::test_config(*yaml);
    if (!parsed) return std::unexpected(std::move(parsed.error()));
    return {};
}

std::expected<domain::KernelRunningInfo, std::string> KernelSupervisor::start(
    const std::filesystem::path&,
    const std::filesystem::path& data_dir,
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::span<const SubscriptionSource> extra_sources,
    bool primary_health_unusable) {
    stop();
    KernelStartRequest req;
    req.data_dir = data_dir;
    req.profile_yaml = std::string(profile_yaml);
    req.settings = settings;
    req.extra_sources.assign(extra_sources.begin(), extra_sources.end());
    req.primary_health_unusable = primary_health_unusable;
    auto info = impl_->engine.start(req);
    if (!info) return std::unexpected(info.error());
    impl_->running = *info;
    return *info;
}

void KernelSupervisor::stop() {
    if (!impl_) return;
    impl_->engine.stop();
    impl_->running.reset();
}

CanaryProbeReport run_shadow_canary_probe(
    const std::filesystem::path&,
    const std::filesystem::path& data_dir,
    std::string_view primary_yaml,
    const domain::AppSettings& settings,
    std::span<const SubscriptionSource> extra_sources,
    bool run_network_probes) {
    const auto t0 = std::chrono::steady_clock::now();
    CanaryProbeReport report;
    auto finish = [&]() {
        report.elapsed_ms = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count());
        return report;
    };
    if (auto valid = validate_clash_yaml(primary_yaml); !valid) {
        report.failure_reason = valid.error();
        return finish();
    }
    const std::string check_yaml = synthesize_runtime_yaml(
        primary_yaml, settings, "127.0.0.1:0", "canary-syntax", extra_sources);
    if (auto parsed = cproxy::ProxyKernel::test_config(check_yaml); !parsed) {
        report.failure_reason = std::move(parsed.error());
        return finish();
    }
    report.syntax_ok = true;
    if (!run_network_probes) {
        report.direct_ok = report.proxy_ok = true;
        return finish();
    }

    domain::AppSettings shadow_settings = settings;
    shadow_settings.mixed_port = 0;
    shadow_settings.tun_enabled = false;
    shadow_settings.allow_lan = false;
    KernelEngine shadow;
    KernelStartRequest req{data_dir, std::string(primary_yaml), shadow_settings,
                           {extra_sources.begin(), extra_sources.end()}, false};
    if (auto started = shadow.start(req); !started) {
        report.failure_reason = started.error();
        return finish();
    }
    const std::string proxy_hp = std::format("127.0.0.1:{}", shadow.active_mixed_port());
    const std::string delay_url = domain::validate_latency_test_url(settings.latency_test_url)
                                      .value_or("https://www.gstatic.com/generate_204");

    auto fut_direct = std::async(std::launch::async, [&]() -> std::pair<bool, bool> {
        if (probe_http_204_ok("http://connect.rom.miui.com/generate_204", infra::HttpProxyKind::NamedProxy, proxy_hp, 2000) ||
            probe_http_204_ok("http://wifi.vivo.com.cn/generate_204", infra::HttpProxyKind::NamedProxy, proxy_hp, 2000)) {
            return {true, false};
        }
        const bool bypass_ok = probe_http_204_ok(
            "http://connect.rom.miui.com/generate_204", infra::HttpProxyKind::BypassProxy, "", 1200);
        return {false, !bypass_ok};
    });

    auto fut_proxy = std::async(std::launch::async, [&]() -> std::tuple<bool, std::optional<std::string>, std::optional<std::string>> {
        if (probe_http_204_ok("https://cp.cloudflare.com/generate_204", infra::HttpProxyKind::NamedProxy, proxy_hp, 2200) ||
            probe_http_204_ok("https://www.gstatic.com/generate_204", infra::HttpProxyKind::NamedProxy, proxy_hp, 2200)) {
            return {true, std::nullopt, std::nullopt};
        }
        if (auto snap = shadow.query_proxies()) {
            for (const auto& g : snap->groups) {
                if (g.hidden || !g.group_type.is_selectable()) continue;
                size_t tested = 0;
                for (const auto& m : g.all) {
                    if (tested >= 4) break;
                    if (m == "DIRECT" || m == "REJECT" || m == "REJECT-DROP" || m == "PASS" ||
                        domain::is_junk_info_node_name(m)) continue;
                    if (const auto it = snap->nodes.find(m); it != snap->nodes.end()) {
                        const auto& t = it->second.node_type;
                        if (t == "Selector" || t == "URLTest" || t == "Fallback" || t == "LoadBalance") continue;
                    }
                    ++tested;
                    if (auto d = shadow.test_node_delay(m, delay_url, 1500); d && *d > 0) {
                        (void)shadow.select_proxy(g.name, m);
                        return {true, g.name, m};
                    }
                }
                break;
            }
        }
        return {false, std::nullopt, std::nullopt};
    });

    const auto [direct_ok, host_offline] = fut_direct.get();
    auto [proxy_ok, sug_grp, sug_node] = fut_proxy.get();
    shadow.stop();
    report.direct_ok = direct_ok; report.host_offline = host_offline; report.proxy_ok = proxy_ok;
    report.suggested_group = std::move(sug_grp); report.suggested_node = std::move(sug_node);
    if (!direct_ok && !host_offline) report.failure_reason = "Shadow canary direct plane failed while host network is online";
    else if (!proxy_ok && !host_offline) report.failure_reason = "Shadow canary proxy plane timed out on all tested nodes";
    return finish();
}

std::filesystem::path last_known_good_yaml_path(const std::filesystem::path& data_dir) { return data_dir / L"last_known_good.yaml"; }
std::expected<void, std::string> save_last_known_good_yaml(const std::filesystem::path& data_dir, std::string_view runtime_yaml) {
    return infra::write_atomic_string(last_known_good_yaml_path(data_dir), runtime_yaml);
}
std::optional<std::string> load_last_known_good_yaml(const std::filesystem::path& data_dir) {
    auto raw = infra::read_text_file(last_known_good_yaml_path(data_dir));
    if (!raw || domain::trim_sv(*raw).empty()) return std::nullopt;
    return *raw;
}
std::expected<void, std::string> run_tun_service_ipc_server(std::shared_ptr<std::atomic<bool>> stop_flag) {
    return run_tun_service_ipc_server_on(infra::kServiceIpcAddr, infra::service_token_path(), std::move(stop_flag));
}

std::expected<void, std::string> run_tun_service_ipc_server_on(
    std::string_view bind_addr, const std::filesystem::path& token_path, std::shared_ptr<std::atomic<bool>> stop_flag) {
    KernelSupervisor core_mgr;
    infra::ServiceCoreCallbacks cbs;
    cbs.start_core = [&](const std::filesystem::path& exe, const std::filesystem::path& dir, std::string_view yaml,
                         const domain::AppSettings& st, std::span<const domain::SubscriptionSource> extra,
                         bool pri_bad) {
        return core_mgr.start(exe, dir, yaml, st, extra, pri_bad);
    };
    cbs.stop_core = [&]() { core_mgr.stop(); };
    cbs.is_core_running = [&]() { return core_mgr.is_running(); };
    return infra::run_service_ipc_server_on(bind_addr, token_path, std::move(stop_flag), std::move(cbs));
}

void set_android_vpn_kernel_hooks(AndroidVpnKernelHooks hooks) {
    std::lock_guard<std::mutex> lock(g_android_hooks_mtx);
    g_android_hooks = std::move(hooks);
}
void reset_android_vpn_kernel_hooks() {
    std::lock_guard<std::mutex> lock(g_android_hooks_mtx);
    g_android_hooks = AndroidVpnKernelHooks{};
}
AndroidVpnKernelHooks get_android_vpn_kernel_hooks() {
    std::lock_guard<std::mutex> lock(g_android_hooks_mtx);
    return g_android_hooks;
}

} // namespace cclash::engine
