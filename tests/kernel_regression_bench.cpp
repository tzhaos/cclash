import cclash.core;
import std;
#include "kernel_regression_helpers.hpp"

namespace kernel_regression {

struct Gate4Result {
    double reload_valid_avg_ms = 0.0;
    double reload_valid_max_ms = 0.0;
    double network_switch_recovery_ms = 0.0;
    double restart_cycle_ms = 0.0;
    bool passed = false;
};

struct BenchMetric {
    double throughput_mibs = 0.0;
    double p50_ttfb_ms = 0.0;
    double p95_ttfb_ms = 0.0;
};

struct Gate6WinResult {
    BenchMetric cproxy_direct{};
    bool passed = false;
};

struct Gate7WinResult {
    int invalid_put_status = 0;
    bool active_tunnel_survived = false;
    bool passed = false;
};

namespace {

double percentile(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    const auto idx = static_cast<std::size_t>(std::clamp(
        std::ceil(p * static_cast<double>(v.size())) - 1.0, 0.0, static_cast<double>(v.size() - 1)));
    return v[idx];
}

BenchMetric measure_proxy(std::uint16_t proxy_port, std::uint16_t target_port,
                          std::size_t bulk_bytes, std::size_t small_bytes) {
    BenchMetric m{};
    (void)socks5_http_fetch(proxy_port, target_port, "/small", small_bytes);
    std::vector<double> lats;
    lats.reserve(25);
    for (int i = 0; i < 25; ++i) {
        auto [got, ms] = socks5_http_fetch(proxy_port, target_port, "/small", small_bytes);
        (void)got;
        lats.push_back(ms);
    }
    m.p50_ttfb_ms = percentile(lats, 0.50);
    m.p95_ttfb_ms = percentile(lats, 0.95);
    const auto t0 = std::chrono::steady_clock::now();
    (void)socks5_http_fetch(proxy_port, target_port, "/bulk", bulk_bytes);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    m.throughput_mibs = (static_cast<double>(bulk_bytes) / (1024.0 * 1024.0)) / std::max(secs, 1e-6);
    return m;
}

} // namespace

Gate4Result run_gate4_self_healing_latency() {
    Gate4Result res;
    LocalBulkHttpServer http_srv(128, 1024);
    const std::string y1 = "mode: rule\nmixed-port: 0\nrules:\n  - DOMAIN,a.test,DIRECT\n  - MATCH,DIRECT\n";
    const std::string y2 = "mode: rule\nmixed-port: 0\nrules:\n  - DOMAIN,b.test,DIRECT\n  - MATCH,DIRECT\n";

    cproxy::ProxyKernel kernel;
    if (!kernel.start(y1) || !kernel.start_data_plane(true, 0))
        throw std::runtime_error("Gate4 start failed");
    auto ch = std::make_shared<cproxy::ChannelTunDevice>();
    if (!kernel.attach_tun_device(ch)) throw std::runtime_error("Gate4 tun failed");

    double sum_ms = 0.0, max_ms = 0.0;
    for (int i = 0; i < 5; ++i) {
        const auto t0 = std::chrono::steady_clock::now();
        if (!kernel.reload(i % 2 ? y1 : y2)) throw std::runtime_error("Gate4 reload failed");
        const double ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
        sum_ms += ms;
        max_ms = std::max(max_ms, ms);
    }
    res.reload_valid_avg_ms = sum_ms / 5.0;
    res.reload_valid_max_ms = max_ms;

    {
        const auto t0 = std::chrono::steady_clock::now();
        kernel.notify_network_changed();
        (void)socks5_http_fetch(kernel.bound_mixed_port(), http_srv.port(), "/small", 128);
        res.network_switch_recovery_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
    }
    {
        const auto t0 = std::chrono::steady_clock::now();
        kernel.detach_tun();
        kernel.stop_data_plane();
        kernel.stop();
        if (!kernel.start(y1) || !kernel.start_data_plane(true, 0))
            throw std::runtime_error("Gate4 restart failed");
        (void)socks5_http_fetch(kernel.bound_mixed_port(), http_srv.port(), "/small", 128);
        res.restart_cycle_ms = std::chrono::duration<double, std::milli>(
            std::chrono::steady_clock::now() - t0).count();
    }

    kernel.stop_data_plane();
    kernel.stop();
    res.passed = (res.reload_valid_max_ms < 1500.0 &&
                  res.network_switch_recovery_ms < 1500.0 &&
                  res.restart_cycle_ms < 1500.0);
    return res;
}

Gate6WinResult run_gate6_win64_throughput() {
    Gate6WinResult res;
    constexpr std::size_t kBulk = 64u * 1024u * 1024u;
    constexpr std::size_t kSmall = 256u;
    LocalBulkHttpServer target_srv(kSmall, kBulk);

    {
        cproxy::ProxyKernel ck;
        if (!ck.start("mode: direct\nmixed-port: 0\nrules:\n  - MATCH,DIRECT\n") ||
            !ck.start_data_plane(true, 0)) {
            throw std::runtime_error("Gate6 cproxy direct start failed");
        }
        res.cproxy_direct = measure_proxy(ck.bound_mixed_port(), target_srv.port(), kBulk, kSmall);
        ck.stop_data_plane();
        ck.stop();
    }

    res.passed = (res.cproxy_direct.throughput_mibs > 40.0);
    return res;
}

Gate7WinResult run_gate7_preflight_rollback() {
    Gate7WinResult res;
    LocalBulkHttpServer http_srv(128, 1024);
    const std::string good_yaml = R"yaml(
mode: rule
mixed-port: 0
rules:
  - DOMAIN,keep.gate7.test,DIRECT
  - MATCH,DIRECT
)yaml";
    cproxy::ProxyKernel kernel;
    const std::string secret = "gate7-sec";
    if (!kernel.start(good_yaml) || !kernel.start_data_plane(true, 0) ||
        !kernel.start_controller("127.0.0.1:0", secret)) {
        throw std::runtime_error("Gate7 start failed");
    }
    const std::uint16_t cport = extract_port(kernel.bound_controller_addr());
    const std::uint16_t mport = kernel.bound_mixed_port();

    auto r_bad = http_call(cport, "PUT", "/configs?force=true", secret,
                           R"({"payload":"proxies: [broken\nrules:\n  - MATCH,NoGroup\n"})");
    res.invalid_put_status = r_bad.status;

    auto r_rules = http_call(cport, "GET", "/rules", secret);
    const bool rule_intact = (r_rules.status == 200 && r_rules.body.contains("keep.gate7.test"));
    auto [got, ms] = socks5_http_fetch(mport, http_srv.port(), "/small", 128);
    (void)ms;
    res.active_tunnel_survived = (rule_intact && got == 128);
    res.passed = (res.invalid_put_status == 400 && res.active_tunnel_survived);

    kernel.stop_controller();
    kernel.stop_data_plane();
    kernel.stop();
    return res;
}

} // namespace kernel_regression
