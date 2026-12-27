import cclash.core;
import std;
#include "kernel_regression_helpers.hpp"

namespace kernel_regression {

struct Gate3SoakResult {
    int worker_threads = 32;
    int total_tcp_ops = 0;
    int total_udp_ops = 0;
    int total_ctrl_ops = 0;
    int live_transitions = 0;
    int failures = 0;
    std::size_t residual_conns = 0;
    ProcMetrics mem_before{};
    ProcMetrics mem_peak{};
    ProcMetrics mem_after{};
    bool passed = false;
};

namespace {
std::vector<std::byte> make_ipv4_udp_pkt(std::uint32_t src_ip, std::uint16_t src_port,
                                         std::uint32_t dst_ip, std::uint16_t dst_port,
                                         std::string_view payload) {
    const std::size_t udp_len = 8 + payload.size();
    const std::size_t total = 20 + udp_len;
    std::vector<std::byte> p(total, std::byte{0});
    auto w16 = [&](std::size_t off, std::uint16_t v) {
        p[off] = static_cast<std::byte>(v >> 8);
        p[off + 1] = static_cast<std::byte>(v & 0xFFu);
    };
    auto w32 = [&](std::size_t off, std::uint32_t v) {
        p[off] = static_cast<std::byte>((v >> 24) & 0xFFu);
        p[off + 1] = static_cast<std::byte>((v >> 16) & 0xFFu);
        p[off + 2] = static_cast<std::byte>((v >> 8) & 0xFFu);
        p[off + 3] = static_cast<std::byte>(v & 0xFFu);
    };
    p[0] = std::byte{0x45};
    w16(2, static_cast<std::uint16_t>(total));
    p[8] = std::byte{64};
    p[9] = std::byte{17};
    w32(12, src_ip);
    w32(16, dst_ip);
    std::uint32_t sum = 0;
    for (std::size_t i = 0; i < 20; i += 2)
        sum += (static_cast<std::uint16_t>(p[i]) << 8) | static_cast<std::uint16_t>(p[i + 1]);
    while (sum >> 16) sum = (sum & 0xFFFFu) + (sum >> 16);
    w16(10, static_cast<std::uint16_t>(~sum & 0xFFFFu));
    w16(20, src_port);
    w16(22, dst_port);
    w16(24, static_cast<std::uint16_t>(udp_len));
    std::memcpy(p.data() + 28, payload.data(), payload.size());
    return p;
}
} // namespace

Gate3SoakResult run_gate3_concurrency_soak() {
    Gate3SoakResult res;
    LocalBulkHttpServer http_srv(128, 1024);
    LocalUdpEchoServer udp_srv;

    const std::string yaml_a = R"yaml(
mode: rule
mixed-port: 0
proxies:
  - {name: "N1", type: direct}
  - {name: "N2", type: direct}
proxy-groups:
  - {name: "G1", type: select, proxies: ["N1", "N2", "DIRECT"]}
rules:
  - DOMAIN,soak.a,G1
  - MATCH,DIRECT
)yaml";
    const std::string yaml_b = R"yaml(
mode: rule
mixed-port: 0
proxies:
  - {name: "N1", type: direct}
  - {name: "N2", type: direct}
proxy-groups:
  - {name: "G1", type: select, proxies: ["N2", "N1", "DIRECT"]}
rules:
  - DOMAIN,soak.b,G1
  - MATCH,DIRECT
)yaml";

    cproxy::ProxyKernel kernel;
    if (!kernel.start(yaml_a) || !kernel.start_data_plane(true, 0))
        throw std::runtime_error("Gate3 start_data_plane failed");
    auto ch = std::make_shared<cproxy::ChannelTunDevice>();
    if (!kernel.attach_tun_device(ch))
        throw std::runtime_error("Gate3 attach_tun_device failed");
    const std::string secret = "soak-sec";
    if (!kernel.start_controller("127.0.0.1:0", secret))
        throw std::runtime_error("Gate3 start_controller failed");

    const std::uint16_t mport = kernel.bound_mixed_port();
    const std::uint16_t cport = extract_port(kernel.bound_controller_addr());
    res.mem_before = read_process_metrics();
    res.mem_peak = res.mem_before;

    std::atomic<int> tcp_ok{0}, udp_ok{0}, ctrl_ok{0}, fails{0};
    std::atomic<bool> stop_mutator{false};

    std::thread udp_drain([&] {
        while (!stop_mutator.load(std::memory_order_acquire)) {
            if (auto pkt = ch->receive_packet(10)) {
                if (pkt->size() >= 28 && static_cast<std::uint8_t>((*pkt)[9]) == 17u) {
                    udp_ok.fetch_add(1, std::memory_order_relaxed);
                }
            }
        }
    });

    std::thread mutator([&] {
        for (int i = 0; i < 20; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(25));
            const int step = i % 4;
            if (step == 0) (void)kernel.reload((i / 4) % 2 == 0 ? yaml_b : yaml_a);
            else if (step == 1) (void)kernel.select_proxy("G1", (i % 2) ? "N1" : "N2");
            else if (step == 2) (void)kernel.set_mode((i % 2) ? cproxy::ProxyMode::Direct : cproxy::ProxyMode::Rule);
            else kernel.notify_network_changed();
            auto cur = read_process_metrics();
            if (cur.private_kb > res.mem_peak.private_kb) res.mem_peak = cur;
        }
        (void)kernel.set_mode(cproxy::ProxyMode::Rule);
        res.live_transitions = 20;
    });

    std::vector<std::thread> workers;
    workers.reserve(32);
    for (int w = 0; w < 32; ++w) {
        workers.emplace_back([&, w] {
            for (int iter = 0; iter < 20; ++iter) {
                try {
                    try {
                        (void)socks5_http_fetch(mport, http_srv.port(), "/small", 128);
                    } catch (...) {
                        // A single in-flight connection may be intentionally closed by
                        // notify_network_changed(); immediate retry must self-heal cleanly.
                        (void)socks5_http_fetch(mport, http_srv.port(), "/small", 128);
                    }
                    tcp_ok.fetch_add(1, std::memory_order_relaxed);
                } catch (...) {
                    fails.fetch_add(1, std::memory_order_relaxed);
                }
                if (iter % 4 == 0) {
                    const auto pkt = make_ipv4_udp_pkt(
                        0x0A000001u + static_cast<std::uint32_t>(w),
                        static_cast<std::uint16_t>(40000 + w * 20 + iter),
                        0x7F000001u, udp_srv.port(), "SOAK_UDP_PING");
                    ch->inject_packet(pkt);
                }
                if (iter % 5 == 0) {
                    try {
                        const char* ep = (iter % 15 == 0) ? "/proxies"
                                       : (iter % 10 == 0) ? "/connections" : "/rules";
                        auto r = http_call(cport, "GET", ep, secret);
                        if (r.status == 200) ctrl_ok.fetch_add(1, std::memory_order_relaxed);
                        else fails.fetch_add(1, std::memory_order_relaxed);
                    } catch (...) {
                        fails.fetch_add(1, std::memory_order_relaxed);
                    }
                }
            }
        });
    }

    for (auto& t : workers) t.join();
    mutator.join();
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    stop_mutator.store(true, std::memory_order_release);
    if (udp_drain.joinable()) udp_drain.join();

    kernel.close_all_connections();
    std::this_thread::sleep_for(std::chrono::milliseconds(120));
    res.residual_conns = kernel.query_connections().size();

    kernel.stop_controller();
    kernel.detach_tun();
    kernel.stop_data_plane();
    kernel.stop();
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    res.mem_after = read_process_metrics();

    res.total_tcp_ops = tcp_ok.load();
    res.total_udp_ops = udp_ok.load();
    res.total_ctrl_ops = ctrl_ok.load();
    res.failures = fails.load();
    res.passed = (res.total_tcp_ops + res.total_udp_ops >= 600 &&
                  res.failures == 0 &&
                  res.live_transitions == 20 &&
                  res.residual_conns == 0 &&
                  res.mem_after.handle_count < res.mem_before.handle_count + 200);
    return res;
}

} // namespace kernel_regression
