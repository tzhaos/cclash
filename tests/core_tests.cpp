#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <format>
#include <iostream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "cbase/app_identity.hpp"
#include "cbase/install.hpp"
#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/clash_importer.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/dns_prober.hpp"
#include "cclash/engine/favicon_cache.hpp"
#include "cclash/engine/kernel_engine.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/lan_qr_sync.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/engine/traffic_stats.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/engine/webdav_sync.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/task_runner.hpp"
#include "cclash/infra/os.hpp"
#ifdef CCLASH_UNIFIED_TESTS
#include "cclash/app/session_controller.hpp"
#endif

namespace {

int g_passed = 0;
int g_failed = 0;

#define EXPECT_TRUE(cond)                                                                         \
    do {                                                                                          \
        if (!(cond)) {                                                                            \
            std::cerr << "[FAIL] " << __func__ << ":" << __LINE__ << " EXPECT_TRUE(" #cond ")\n"; \
            ++g_failed;                                                                           \
            return;                                                                               \
        }                                                                                         \
    } while (0)

#define EXPECT_EQ(a, b)                                                                            \
    do {                                                                                           \
        const auto& _va = (a);                                                                     \
        const auto& _vb = (b);                                                                     \
        if (!(_va == _vb)) {                                                                       \
            std::cerr << "[FAIL] " << __func__ << ":" << __LINE__ << " EXPECT_EQ(" #a ", " #b ")\n"; \
            ++g_failed;                                                                            \
            return;                                                                                \
        }                                                                                          \
    } while (0)

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(const char* name) {
        std::error_code ec;
        const auto base = std::filesystem::temp_directory_path(ec);
        const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
        path = base / std::format("cclash_test_{}_{}_{}", name, GetCurrentProcessId(), ticks);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

void test_yyjson_roundtrip_and_stream_parsers() {
    using namespace cclash::infra::json;
    const std::string raw = R"({"str":"hello\n\"world\"\\\/\b\f\r\t\u0041\uD83D\uDE00","neg":-42,"big":18446744073709551610,"flt":3.1415,"arr":[null,true,false,1],"obj":{"k":"v"}})";
    auto parsed = parse(raw);
    EXPECT_TRUE(parsed.has_value());
    EXPECT_TRUE(parsed->is_object());
    EXPECT_EQ(parsed->at_or_null("neg").as_i64(), -42);
    EXPECT_EQ(parsed->at_or_null("big").as_u64(), 18446744073709551610ULL);
    EXPECT_TRUE(std::abs(parsed->at_or_null("flt").as_double() - 3.1415) < 1e-6);

    const std::string s = parsed->at_or_null("str").as_string();
    EXPECT_TRUE(s.find("A\xF0\x9F\x98\x80") != std::string::npos);

    const std::string dumped = parsed->dump(2);
    auto reparsed = parse(dumped);
    EXPECT_TRUE(reparsed.has_value());
    EXPECT_EQ(*parsed, *reparsed);

    // Reject trailing garbage & malformed escapes
    EXPECT_TRUE(!parse("{\"a\":1} trailing").has_value());
    EXPECT_TRUE(!parse("\"\\uD800\"").has_value());

    // Direct zero-copy yyjson stream parsers
    auto tr = parse_traffic_json(R"({"up":4096,"down":65536})");
    EXPECT_TRUE(tr.has_value());
    EXPECT_EQ(tr->upload_bps, 4096ULL);
    EXPECT_EQ(tr->download_bps, 65536ULL);

    auto lg = parse_log_json(R"({"type":"warning","payload":"dns timeout"})", 1700000000);
    EXPECT_TRUE(lg.has_value());
    EXPECT_EQ(lg->level, cclash::domain::LogLevel::Warning);
    EXPECT_EQ(lg->payload, "dns timeout");
    EXPECT_EQ(lg->timestamp_secs, 1700000000LL);
    ++g_passed;
}

void test_domain_helpers_sum_types_and_userinfo() {
    using namespace cclash::domain;
    // Constexpr text helpers
    static_assert(trim_sv("  hello \t\n") == "hello");
    static_assert(iequals("Rule", "RULE"));
    static_assert(istarts_with("HTTPS://example.com", "https://"));
    static_assert(iends_with("config.YAML", ".yaml"));
    static_assert(icontains("GitHub-Proxy", "github"));

    // Strong enum roundtrips
    EXPECT_EQ(parse_tun_stack(to_api_str(TunStack::GVisor)), TunStack::GVisor);
    EXPECT_EQ(parse_language(to_api_str(Language::ZhCn)), Language::ZhCn);
    EXPECT_EQ(parse_appearance_mode(to_api_str(AppearanceMode::Dark)), AppearanceMode::Dark);

    // Sum types (UpdateLifecycle / KernelLifecycle)
    UpdateLifecycle ul = update_state::Idle{};
    EXPECT_TRUE(std::holds_alternative<update_state::Idle>(ul));
    ul = update_state::Ready{ReleaseUpdateInfo{"0.2.0", "v0.2.0", {}, {}, {}, {}, 1024, std::nullopt},
                             std::filesystem::path(L"cclash-setup-0.2.0.exe")};
    EXPECT_TRUE(std::holds_alternative<update_state::Ready>(ul));
    EXPECT_EQ(std::get<update_state::Ready>(ul).info.version, "0.2.0");

    KernelLifecycle kl = kernel_state::Stopped{};
    EXPECT_TRUE(std::holds_alternative<kernel_state::Stopped>(kl));
    kl = kernel_state::Running{KernelRunningInfo{"v1.19.36", "127.0.0.1:9090", "sec", 42, {}}};
    EXPECT_TRUE(std::holds_alternative<kernel_state::Running>(kl));

    auto full = parse_subscription_userinfo(
        "upload=1073741824; download=2147483648; total=10737418240; expire=1767225600");
    EXPECT_TRUE(full.has_value());
    EXPECT_EQ(full->used_bytes(), 3221225472ULL);
    EXPECT_TRUE(std::abs(full->used_fraction() - 0.3f) < 0.002f);
    EXPECT_EQ(full->expire_unix.value_or(0), 1767225600LL);

    auto zero_exp = parse_subscription_userinfo("total=100; expire=0");
    EXPECT_TRUE(zero_exp.has_value());
    EXPECT_TRUE(!zero_exp->expire_unix.has_value());
    EXPECT_TRUE(!parse_subscription_userinfo("not-a-header").has_value());

    EXPECT_TRUE(validate_latency_test_url("  https://www.gstatic.com/generate_204 ").has_value());
    EXPECT_TRUE(validate_latency_test_url("http://cp.cloudflare.com/generate_204").has_value());
    for (const char* bad : {
             "", "file:///etc/passwd", "ftp://example.com/a", "https://example.com/a b",
             "https://user:pass@example.com/a", "https://", "https://[::1",
             "http://localhost/generate_204", "http://sub.localhost./generate_204",
             "http://127.0.0.1:8080/test", "http://127.0.0.2/test", "http://0.0.0.0/test",
             "http://[::1]:9090/test", "http://[::ffff:127.0.0.1]/test"}) {
        EXPECT_TRUE(!validate_latency_test_url(bad).has_value());
    }
    EXPECT_EQ(expected_status_for_delay_url("https://www.gstatic.com/generate_204"), "204");
    EXPECT_EQ(expected_status_for_delay_url("https://connectivitycheck.gstatic.com/gen_204?t=1"), "204");
    EXPECT_EQ(expected_status_for_delay_url("https://example.com/health"), "200-399");

    const auto s1 = sanitize_display_name("\xF0\x9F\x87\xAD\xF0\x9F\x87\xB0 HK-IPLC-01");
    EXPECT_EQ(s1.region_badge, "HK");
    EXPECT_EQ(s1.display_name, "HK-IPLC-01");
    EXPECT_EQ(classify_region("Tokyo JP-02"), "JP");
    EXPECT_EQ(classify_region("Singapore Edge"), "SG");
    EXPECT_EQ(classify_region("Frankfurt DE-1"), "DE");

    EXPECT_EQ(extract_root_domain("api.v2.github.com"), "github.com");
    EXPECT_EQ(extract_root_domain("news.bbc.co.uk"), "bbc.co.uk");
    EXPECT_EQ(format_bytes(512), "512 B");
    EXPECT_EQ(format_bytes(2ULL * 1024 * 1024 * 1024), "2.00 GB");
    EXPECT_EQ(format_speed(1024), "1.00 KB/s");
    EXPECT_EQ(format_relative_time(1000, 1300), "5m ago");
    ++g_passed;
}

void test_miniz_zip_and_ccsetup2_overlay() {
    using namespace cclash::infra;
    const auto kMagic = cbase::AppIdentity::make_magic("CCSETUP2");
    const std::string f1 = "hello cclash miniz!";
    const std::string f2 = "proxies:\n  - name: Node1\n";
    const std::array<cbase::ZipEntryView, 2> entries = {{
        {"settings.json", std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(f1.data()), f1.size())},
        {"profiles/p1.yaml", std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(f2.data()), f2.size())},
    }};
    auto zip_bytes = cbase::create_zip_from_entries(entries);
    EXPECT_TRUE(zip_bytes.has_value());
    EXPECT_TRUE(zip_bytes->size() > 4 && (*zip_bytes)[0] == 'P' && (*zip_bytes)[1] == 'K');

    // Path traversal rejection on write
    const std::array<cbase::ZipEntryView, 1> bad_entries = {{
        {"../escape.txt", std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(f1.data()), f1.size())},
    }};
    EXPECT_TRUE(!cbase::create_zip_from_entries(bad_entries).has_value());

    // Roundtrip extract to memory map
    auto map = cbase::extract_zip_bytes_to_map(*zip_bytes);
    EXPECT_TRUE(map.has_value());
    EXPECT_EQ(map->size(), 2U);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(map->at("settings.json").data()),
                          map->at("settings.json").size()), f1);
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(map->at("profiles/p1.yaml").data()),
                          map->at("profiles/p1.yaml").size()), f2);

    // CCSETUP2 48-byte SHA-256 PE overlay pack -> inspect -> verify -> extract
    std::vector<uint8_t> fake_stub{'M', 'Z', 0x90, 0x00, 0x03, 0x00, 0x00, 0x00};
    auto packed = cbase::pack_pe_overlay(fake_stub, *zip_bytes, kMagic);
    EXPECT_TRUE(packed.has_value());
    EXPECT_EQ(packed->size(), fake_stub.size() + zip_bytes->size() + cbase::kOverlayTrailerSize);

    auto bounds = cbase::inspect_pe_overlay(*packed, kMagic);
    EXPECT_TRUE(bounds.has_value());
    EXPECT_EQ(bounds->stub_len, fake_stub.size());
    EXPECT_EQ(bounds->zip_len, zip_bytes->size());

    TempDir out_dir("ccsetup2");
    auto ext_bounds = cbase::extract_pe_overlay_to_dir(*packed, out_dir.path, kMagic);
    EXPECT_TRUE(ext_bounds.has_value());
    EXPECT_EQ(read_text_file(out_dir.path / "settings.json").value_or(""), f1);
    EXPECT_EQ(read_text_file(out_dir.path / "profiles" / "p1.yaml").value_or(""), f2);

    // Tampering with 1 byte of the ZIP payload must fail SHA-256 verification!
    (*packed)[fake_stub.size() + 1] ^= 0xFF;
    EXPECT_TRUE(!cbase::extract_pe_overlay_to_dir(*packed, out_dir.path, kMagic).has_value());
    ++g_passed;
}

void test_task_runner_and_ring_buffer() {
    using namespace cclash::infra;
    // RingBuffer<int, 60> wrap-around semantics
    RingBuffer<int, 60> rb;
    EXPECT_TRUE(rb.empty());
    for (int i = 0; i < 100; ++i) {
        rb.push(i);
    }
    EXPECT_EQ(rb.size(), 60U);
    EXPECT_EQ(rb[0], 40);
    EXPECT_EQ(rb[59], 99);
    EXPECT_EQ(rb.back(), 99);
    const auto vec = rb.to_vector();
    EXPECT_EQ(vec.size(), 60U);
    EXPECT_EQ(vec.front(), 40);
    EXPECT_EQ(vec.back(), 99);
    rb.clear();
    EXPECT_TRUE(rb.empty());

    // Lock-free TaskRunner (moodycamel::ConcurrentQueue) stress test
    std::atomic<int> counter{0};
    constexpr int kTasks = 400;
    {
        TaskRunner runner(4);
        for (int i = 0; i < kTasks; ++i) {
            runner.post([&counter]() {
                counter.fetch_add(1, std::memory_order_relaxed);
            });
        }
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
        while (counter.load(std::memory_order_relaxed) < kTasks &&
               std::chrono::steady_clock::now() < deadline) {
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        runner.stop();
    }
    EXPECT_EQ(counter.load(), kTasks);
    ++g_passed;
}

void test_yaml_engine_anchors_overrides_and_mihomo_check() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    const std::string raw = R"(---
x-base: &base
  type: ss
  cipher: aes-256-gcm
  password: "secret"
  port: 443
port: 7890
socks-port: 7891
mixed-port: 9999
allow-lan: true
mode: global
external-controller: 0.0.0.0:9090
secret: "old-secret"
tun:
  enable: false
  stack: system
dns:
  enable: true
  nameserver:
    - 114.114.114.114
proxies:
  - <<: *base
    name: "HK-01"
    server: 1.2.3.4
  - { name: "JP-01", type: vmess, server: 5.6.7.8, port: 8443, uuid: "00000000-0000-0000-0000-000000000001", alterId: 0, cipher: auto }
proxy-groups:
  - name: PROXY
    type: select
    proxies:
      - HK-01
      - JP-01
rules:
  - DOMAIN-SUFFIX,google.com,PROXY
  - MATCH,DIRECT
)";
    EXPECT_EQ(count_yaml_proxies(raw), 2U);

    // YAML anchor merge key resolution in extract_yaml_node_endpoints
    const auto endpoints = extract_yaml_node_endpoints(raw);
    EXPECT_EQ(endpoints.size(), 2U);
    EXPECT_EQ(endpoints[0].name, "HK-01");
    EXPECT_EQ(endpoints[0].node_type, "ss");
    EXPECT_EQ(endpoints[0].server, "1.2.3.4");
    EXPECT_EQ(endpoints[0].port, 443);
    EXPECT_EQ(endpoints[1].name, "JP-01");
    EXPECT_EQ(endpoints[1].port, 8443);

    AppSettings settings;
    settings.mixed_port = 7897;
    settings.allow_lan = false;
    settings.mode = ProxyMode::Rule;
    settings.tun_enabled = true;
    settings.tun_stack = TunStack::GVisor;
    settings.custom_rules = {
        CustomRule{"DOMAIN-SUFFIX", "corp.internal", "DIRECT", true},
        CustomRule{"IP-CIDR", "10.0.0.0/8", "DIRECT", true},
        CustomRule{"DOMAIN", "disabled.example", "REJECT", false},
    };
    settings.yaml_override = "dns:\n  enable: true\n  enhanced-mode: fake-ip\n  nameserver:\n    - 223.5.5.5\n";

    const std::string out = synthesize_runtime_yaml(raw, settings, "127.0.0.1:41234", "sec-xyz");
    EXPECT_TRUE(out.find("mixed-port: 7897") != std::string::npos);
    EXPECT_TRUE(out.find("bind-address: \"127.0.0.1\"") != std::string::npos);
    EXPECT_TRUE(out.find("external-controller: \"127.0.0.1:41234\"") != std::string::npos);
    EXPECT_TRUE(out.find("secret: \"sec-xyz\"") != std::string::npos);
    EXPECT_TRUE(out.find("  enable: true") != std::string::npos);
    EXPECT_TRUE(out.find("  stack: gvisor") != std::string::npos);
    EXPECT_TRUE(out.find("mixed-port: 9999") == std::string::npos);
    EXPECT_TRUE(out.find("old-secret") == std::string::npos);
    EXPECT_TRUE(out.find("114.114.114.114") == std::string::npos);
    EXPECT_TRUE(out.find("enhanced-mode: fake-ip") != std::string::npos);
    EXPECT_TRUE(out.find("disabled.example") == std::string::npos);

    const auto p_custom = out.find("DOMAIN-SUFFIX,corp.internal,DIRECT");
    const auto p_cidr = out.find("IP-CIDR,10.0.0.0/8,DIRECT,no-resolve");
    const auto p_match = out.find("MATCH,DIRECT");
    EXPECT_TRUE(p_custom != std::string::npos && p_cidr != std::string::npos && p_match != std::string::npos);
    EXPECT_TRUE(p_custom < p_match && p_cidr < p_match);

    const auto dl = parse_clash_deep_link(
        "clash://install-config?url=https%3A%2F%2Fedge.example.com%2Fsub%3Ftoken%3Dabc&name=Nebula+Pro");
    EXPECT_TRUE(dl.has_value());
    EXPECT_EQ(dl->first.value_or(""), "Nebula Pro");
    EXPECT_EQ(dl->second, "https://edge.example.com/sub?token=abc");
    EXPECT_TRUE(!validate_clash_yaml("<html><body>502</body></html>").has_value());

    // Validate synthesized YAML with real mihomo.exe -t when bundled core is available
    TempDir mihomo_dir("mihomo_t");
    if (auto core = discover_existing_core(mihomo_dir.path)) {
        const auto cfg_path = mihomo_dir.path / L"runtime.yaml";
        EXPECT_TRUE(cclash::infra::write_atomic_string(cfg_path, out).has_value());
        auto chk = KernelSupervisor::test_config(core->path, mihomo_dir.path, cfg_path);
        if (!chk) {
            std::cerr << "[mihomo -t error]: " << chk.error() << "\n";
        }
        EXPECT_TRUE(chk.has_value());
    }
    ++g_passed;
}

void test_profile_store_and_miniz_backup_zip() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    TempDir dir("store");
    ProfileStore store(dir.path);

    auto init = store.list();
    EXPECT_TRUE(init.has_value() && init->empty());

    const std::string yaml1 = "proxies:\n  - name: NodeA\n    type: ss\n  - name: NodeB\n    type: trojan\n";
    const SubscriptionUserInfo ui{100, 200, 1000, 1800000000};
    auto p1 = store.save_profile(std::nullopt, "My Sub", "https://example.com/sub", yaml1, ui, 12);
    EXPECT_TRUE(p1.has_value());
    EXPECT_EQ(p1->name, "My Sub");
    EXPECT_EQ(p1->node_count, 2U);

    auto p2 = store.save_profile(std::nullopt, "Second", std::nullopt, "proxies:\n  - name: X\n", std::nullopt, 24);
    EXPECT_TRUE(p2.has_value());

    EXPECT_TRUE(store.rename_profile(p1->id, "Renamed Sub").has_value());
    auto reordered = store.reorder(0, 1);
    EXPECT_TRUE(reordered.has_value() && reordered->size() == 2);
    EXPECT_EQ((*reordered)[0].id, p2->id);
    EXPECT_EQ((*reordered)[1].name, "Renamed Sub");

    AppSettings settings;
    settings.mixed_port = 7899;
    settings.theme_preset = "Nord";
    settings.language = Language::EnUs;
    settings.appearance_mode = AppearanceMode::Dark;
    settings.tun_stack = TunStack::System;
    settings.active_profile_id = p1->id;
    EXPECT_TRUE(save_settings(dir.path, settings).has_value());

    const auto zip_path = dir.path / "backup.zip";
    EXPECT_TRUE(export_backup_zip(dir.path, zip_path).has_value());
    EXPECT_TRUE(std::filesystem::is_regular_file(zip_path));

    TempDir restored_dir("restored");
    EXPECT_TRUE(import_backup_zip(zip_path, restored_dir.path).has_value());

    const auto loaded_settings = load_settings(restored_dir.path);
    EXPECT_EQ(loaded_settings.mixed_port, 7899);
    EXPECT_EQ(loaded_settings.theme_preset, "Nord");
    EXPECT_EQ(loaded_settings.language, Language::EnUs);
    EXPECT_EQ(loaded_settings.appearance_mode, AppearanceMode::Dark);
    EXPECT_EQ(loaded_settings.tun_stack, TunStack::System);
    EXPECT_EQ(loaded_settings.active_profile_id.value_or(""), p1->id);

    ProfileStore restored_store(restored_dir.path);
    auto restored_yaml = restored_store.read_yaml(p1->id);
    EXPECT_TRUE(restored_yaml.has_value());
    EXPECT_EQ(*restored_yaml, yaml1);

    auto del = store.delete_profile(p1->id);
    EXPECT_TRUE(del.has_value() && *del);
    ++g_passed;
}

void test_api_client_mock_loopback() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    EXPECT_TRUE(!KernelRpcClient::create("192.168.1.5:9090", "sec").has_value());
    EXPECT_TRUE(!KernelRpcClient::create("http://example.com:9090", "sec").has_value());

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    EXPECT_TRUE(listen_sock != INVALID_SOCKET);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    EXPECT_EQ(bind(listen_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)), 0);
    int len = sizeof(addr);
    getsockname(listen_sock, reinterpret_cast<sockaddr*>(&addr), &len);
    const uint16_t port = ntohs(addr.sin_port);
    EXPECT_EQ(listen(listen_sock, 16), 0);

    std::atomic<int> handled{0};
    constexpr int kExpectedReqs = 10;
    std::thread server([&]() {
        for (int i = 0; i < kExpectedReqs; ++i) {
            SOCKET c = accept(listen_sock, nullptr, nullptr);
            if (c == INVALID_SOCKET) break;
            std::string raw;
            char buf[4096];
            while (raw.find("\r\n\r\n") == std::string::npos) {
                const int n = recv(c, buf, sizeof(buf), 0);
                if (n <= 0) break;
                raw.append(buf, static_cast<size_t>(n));
            }
            const auto eol = raw.find("\r\n");
            const std::string req_line = (eol == std::string::npos) ? raw : raw.substr(0, eol);
            const bool auth_ok = raw.find("Authorization: Bearer test-secret-42") != std::string::npos;

            std::string status = "404 Not Found";
            std::string body = R"({"message":"not found"})";
            if (!auth_ok) {
                status = "401 Unauthorized";
                body = R"({"message":"Unauthorized"})";
            } else if (req_line.starts_with("GET /version ")) {
                status = "200 OK";
                body = R"({"meta":true,"version":"v1.19.2"})";
            } else if (req_line.starts_with("GET /configs ")) {
                status = "200 OK";
                body = R"({"mode":"global","mixed-port":7897,"allow-lan":true,"tun":{"enable":true,"stack":"mixed"}})";
            } else if (req_line.starts_with("GET /proxies ")) {
                status = "200 OK";
                body = R"({"proxies":{"GLOBAL":{"type":"Selector","now":"PROXY","all":["PROXY","DIRECT"]},"PROXY":{"type":"Selector","now":"HK-01","all":["HK-01","DIRECT"]},"HK-01":{"type":"Shadowsocks","udp":true,"history":[{"delay":42}]},"DIRECT":{"type":"Direct","udp":true}}})";
            } else if (req_line.starts_with("PUT /proxies/PROXY ") ||
                       req_line.starts_with("PATCH /configs ") ||
                       req_line.starts_with("DELETE /connections/c1 ") ||
                       req_line.starts_with("DELETE /connections ")) {
                status = "204 No Content";
                body = "";
            } else if (req_line.starts_with("GET /proxies/HK-01/delay?")) {
                status = "200 OK";
                body = R"({"delay":38})";
            } else if (req_line.starts_with("GET /rules ")) {
                status = "200 OK";
                body = R"({"rules":[{"type":"DomainSuffix","payload":"google.com","proxy":"PROXY"}]})";
            } else if (req_line.starts_with("GET /connections ")) {
                status = "200 OK";
                body = R"({"downloadTotal":1000,"uploadTotal":200,"connections":[{"id":"c1","metadata":{"process":"chrome.exe","host":"example.com","destinationIP":"93.184.216.34","destinationPort":"443","network":"tcp","type":"HTTP"},"chains":["HK-01","PROXY"],"rule":"MATCH","rulePayload":"","upload":10,"download":50,"start":"2026-01-01T00:00:00Z"}]})";
            }

            const std::string resp = std::format(
                "HTTP/1.1 {}\r\nContent-Type: application/json\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
                status, body.size(), body);
            send(c, resp.data(), static_cast<int>(resp.size()), 0);
            closesocket(c);
            ++handled;
        }
        closesocket(listen_sock);
    });

    auto client = KernelRpcClient::create(std::format("127.0.0.1:{}", port), "test-secret-42");
    EXPECT_TRUE(client.has_value());

    auto ver = client->get_version();
    EXPECT_TRUE(ver.has_value() && *ver == "v1.19.2");

    EXPECT_TRUE(client->patch_tun(true, TunStack::Mixed).has_value());
    auto cfg = client->get_configs_summary();
    EXPECT_TRUE(cfg.has_value());
    EXPECT_EQ(cfg->mode, ProxyMode::Global);
    EXPECT_EQ(cfg->mixed_port, 7897);
    EXPECT_TRUE(cfg->allow_lan && cfg->tun_enabled);

    auto px = client->get_proxies();
    EXPECT_TRUE(px.has_value() && px->groups.size() == 2);
    EXPECT_EQ(px->groups[0].name, "PROXY");
    EXPECT_EQ(px->nodes.at("HK-01").delay_ms.value_or(0), 42U);

    EXPECT_TRUE(client->select_proxy("PROXY", "HK-01").has_value());
    auto delay = client->test_node_delay("HK-01", "https://www.gstatic.com/generate_204", 3000);
    EXPECT_TRUE(delay.has_value() && *delay == 38U);

    auto rules = client->get_rules();
    EXPECT_TRUE(rules.has_value() && rules->size() == 1 && (*rules)[0].payload == "google.com");

    auto conns = client->get_connections();
    EXPECT_TRUE(conns.has_value() && conns->connections.size() == 1 && conns->connections[0].process == "chrome.exe");

    EXPECT_TRUE(client->close_connection("c1").has_value());
    EXPECT_TRUE(client->close_all_connections().has_value());

    server.join();
    EXPECT_EQ(handled.load(), kExpectedReqs);
    ++g_passed;
}

void test_ws_stream_mock_loopback() {
    using namespace cclash::infra;
    std::atomic<bool> dummy_cancel{false};
    auto reject = stream_ws_text_frames(WsStreamConfig{"192.168.1.99:9090", "/traffic", "s"}, dummy_cancel, nullptr);
    EXPECT_TRUE(!reject.has_value());

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    bind(listen_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    int len = sizeof(addr);
    getsockname(listen_sock, reinterpret_cast<sockaddr*>(&addr), &len);
    const uint16_t port = ntohs(addr.sin_port);
    listen(listen_sock, 4);

    std::thread server([&]() {
        SOCKET c = accept(listen_sock, nullptr, nullptr);
        if (c == INVALID_SOCKET) {
            closesocket(listen_sock);
            return;
        }
        std::string raw;
        char buf[2048];
        while (raw.find("\r\n\r\n") == std::string::npos) {
            const int n = recv(c, buf, sizeof(buf), 0);
            if (n <= 0) break;
            raw.append(buf, static_cast<size_t>(n));
        }
        if (raw.find("Authorization: Bearer ws-sec") == std::string::npos) {
            const char* unauth = "HTTP/1.1 401 Unauthorized\r\n\r\n";
            send(c, unauth, static_cast<int>(strlen(unauth)), 0);
        } else {
            const char* ok =
                "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Accept: dummy\r\n\r\n";
            send(c, ok, static_cast<int>(strlen(ok)), 0);
            auto send_text = [&](std::string_view text) {
                std::vector<uint8_t> frame;
                frame.push_back(0x81);
                frame.push_back(static_cast<uint8_t>(text.size()));
                frame.insert(frame.end(), text.begin(), text.end());
                send(c, reinterpret_cast<const char*>(frame.data()), static_cast<int>(frame.size()), 0);
            };
            send_text(R"({"up":1024,"down":20480})");
            send_text(R"({"up":4096,"down":65536})");
            std::this_thread::sleep_for(std::chrono::milliseconds(350));
        }
        closesocket(c);
        closesocket(listen_sock);
    });

    std::atomic<bool> cancel{false};
    std::vector<std::string> msgs;
    auto res = stream_ws_text_frames(
        WsStreamConfig{std::format("127.0.0.1:{}", port), "/traffic", "ws-sec"},
        cancel,
        [&](std::string_view m) {
            msgs.emplace_back(m);
            if (msgs.size() >= 2) {
                cancel.store(true, std::memory_order_relaxed);
            }
        });
    server.join();
    EXPECT_TRUE(res.has_value());
    EXPECT_EQ(msgs.size(), 2U);
    EXPECT_EQ(msgs[0], R"({"up":1024,"down":20480})");
    EXPECT_EQ(msgs[1], R"({"up":4096,"down":65536})");
    ++g_passed;
}

void test_service_ipc_auth_and_401() {
    using namespace cclash::engine;
    using namespace cclash::infra;
    TempDir dir("svc");
    const auto token_path = dir.path / "service.token";
    auto port = allocate_free_loopback_port();
    EXPECT_TRUE(port.has_value());
    const std::string addr = std::format("127.0.0.1:{}", *port);

    auto stop = std::make_shared<std::atomic<bool>>(false);
    std::thread srv([&]() {
        (void)run_tun_service_ipc_server_on(addr, token_path, stop);
    });

    std::optional<ServiceHealth> health;
    for (int i = 0; i < 40; ++i) {
        health = client_probe_service_on(addr, token_path);
        if (health) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
    }
    EXPECT_TRUE(health.has_value());
    EXPECT_TRUE(!health->running);

    HttpRequest bad_req;
    bad_req.method = "GET";
    bad_req.url = std::format("http://{}/health", addr);
    bad_req.proxy_kind = HttpProxyKind::BypassProxy;
    bad_req.timeout_ms = 2000;
    bad_req.headers.emplace_back("Authorization", "Bearer wrong-token");
    auto bad_resp = http_request(bad_req);
    EXPECT_TRUE(bad_resp.has_value());
    EXPECT_EQ(bad_resp->status_code, 401);

    EXPECT_TRUE(client_service_stop_core_on(addr, token_path).has_value());
    stop->store(true, std::memory_order_release);
    srv.join();
    ++g_passed;
}

void test_system_proxy_matcher_and_updater_and_sha256() {
    using namespace cclash::engine;
    using namespace cclash::infra;
    EXPECT_TRUE(is_loopback_proxy_server("127.0.0.1:7897", 7897));
    EXPECT_TRUE(is_loopback_proxy_server("http://127.0.0.1:7897/", 7897));
    EXPECT_TRUE(is_loopback_proxy_server("localhost:7897", 7897));
    EXPECT_TRUE(is_loopback_proxy_server("http=127.0.0.1:7897;https=127.0.0.1:7897", 7897));
    EXPECT_TRUE(!is_loopback_proxy_server("127.0.0.1:7890", 7897));
    EXPECT_TRUE(!is_loopback_proxy_server("corp.proxy.local:8080", 7897));
    EXPECT_TRUE(!is_loopback_proxy_server("", 7897));

    SystemProxyController ctrl;
    EXPECT_TRUE(!ctrl.is_active());
    EXPECT_TRUE(!ctrl.enable(0, "").has_value());

    auto h = sha256_hex("abc");
    EXPECT_TRUE(h.has_value());
    EXPECT_EQ(*h, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");

    EXPECT_TRUE(is_newer_version("0.1.0", "v0.1.1"));
    EXPECT_TRUE(is_newer_version("1.0.0", "v1.1.0-rc.1"));
    EXPECT_TRUE(!is_newer_version("1.2.0", "v1.1.9"));

    const std::string good_hex = "a1b2c3d4e5f60718293a4b5c6d7e8f90a1b2c3d4e5f60718293a4b5c6d7e8f90";
    const std::string manifest = std::format("# checksums\n{}  cclash-setup-windows-x64.exe\ndeadbeef  other.exe\n", good_hex);
    EXPECT_EQ(parse_sha256_for_asset(manifest, kSetupAssetName).value_or(""), good_hex);
    EXPECT_TRUE(!parse_sha256_for_asset(manifest, "other.exe").has_value());

    EXPECT_TRUE(is_allowed_release_url(kGithubReleasesApi));
    EXPECT_TRUE(is_allowed_release_url("https://objects.githubusercontent.com/release/asset"));
    EXPECT_TRUE(!is_allowed_release_url("http://github.com/tzhaos/cclash/releases/latest"));
    EXPECT_TRUE(!is_allowed_release_url("https://evil.example.com/cclash-setup.exe"));

    EXPECT_EQ(parse_http_date_unix("Thu, 01 Jan 1970 00:00:10 GMT").value_or(-1), 10LL);
    EXPECT_EQ(parse_http_date_unix("Thu, 17 Dec 2026 08:55:00 GMT").value_or(-1), 1797497700LL);
    ++g_passed;
}

void test_mcp_protocol_and_single_instance() {
    using namespace cclash::infra::json;
    using namespace cclash::engine;

    auto init = handle_mcp_request(Value::object({
        {"jsonrpc", "2.0"}, {"id", 1}, {"method", "initialize"},
    }));
    EXPECT_TRUE(init.has_value());
    EXPECT_EQ(init->at_or_null("result").at_or_null("protocolVersion").as_string(), "2024-11-05");
    EXPECT_EQ(init->at_or_null("result").at_or_null("serverInfo").at_or_null("name").as_string(), "cclash");
    EXPECT_EQ(init->at_or_null("result").at_or_null("serverInfo").at_or_null("version").as_string(), "0.2.4");

    auto notif = handle_mcp_request(Value::object({
        {"jsonrpc", "2.0"}, {"method", "notifications/initialized"},
    }));
    EXPECT_TRUE(!notif.has_value());

    auto list = handle_mcp_request(Value::object({
        {"jsonrpc", "2.0"}, {"id", 2}, {"method", "tools/list"},
    }));
    EXPECT_TRUE(list.has_value());
    const auto* tools = list->at_or_null("result").at_or_null("tools").try_array();
    EXPECT_TRUE(tools != nullptr && tools->size() == 17);
    bool has_rule_pack = false;
    bool has_tun_scope = false;
    for (const auto& t : *tools) {
        const auto nm = t.at_or_null("name").as_string();
        if (nm == "set_rule_pack") has_rule_pack = true;
        if (nm == "set_tun_scope") has_tun_scope = true;
    }
    EXPECT_TRUE(has_rule_pack && has_tun_scope);

    auto call_status = handle_mcp_request(Value::object({
        {"jsonrpc", "2.0"},
        {"id", 3},
        {"method", "tools/call"},
        {"params", Value::object({{"name", "get_status"}, {"arguments", Value::object()}})},
    }));
    EXPECT_TRUE(call_status.has_value());
    EXPECT_TRUE(!call_status->at_or_null("result").at_or_null("isError").as_bool(true));

    auto call_bad = handle_mcp_request(Value::object({
        {"jsonrpc", "2.0"},
        {"id", 4},
        {"method", "tools/call"},
        {"params", Value::object({{"name", "nonexistent_tool"}, {"arguments", Value::object()}})},
    }));
    EXPECT_TRUE(call_bad.has_value());
    EXPECT_TRUE(call_bad->at_or_null("result").at_or_null("isError").as_bool(false));

    const std::string test_pipe = std::format(R"(\\.\pipe\cclash_test_pipe_{})", GetCurrentProcessId());
    std::mutex mtx;
    std::vector<std::string> received;
    cclash::infra::SingleInstanceServer srv;
    auto started = srv.start([&](const std::vector<std::string>& args) {
        std::lock_guard<std::mutex> lk(mtx);
        received = args;
    }, test_pipe);
    EXPECT_TRUE(started.has_value());
    const bool forwarded = cclash::infra::try_forward_to_running({"__CCLASH_QUIT__", "clash://test"}, test_pipe);
    if (!forwarded) {
        const DWORD error = GetLastError();
        std::cerr << "[single instance] forwarding failed (Win32 " << error << ")\n";
    }
    EXPECT_TRUE(forwarded);
    for (int i = 0; i < 30; ++i) {
        {
            std::lock_guard<std::mutex> lk(mtx);
            if (!received.empty()) break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
    srv.stop();
    EXPECT_EQ(received.size(), 2U);
    EXPECT_EQ(received[0], "__CCLASH_QUIT__");
    ++g_passed;
}

void test_subscriptions_rollback_and_exit_ip() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    auto v1 = cclash::infra::json::parse(
        R"({"ip":"203.0.113.42","country":"Japan","country_code":"JP","city":"Tokyo","connection":{"isp":"Example Cloud JP"}})");
    EXPECT_TRUE(v1.has_value());
    auto ip1 = parse_exit_ip_json(*v1, 48);
    EXPECT_TRUE(ip1.has_value());
    EXPECT_EQ(ip1->compact_label(), "JP Tokyo · 203.0.113.42 · 48ms");

    auto v2 = cclash::infra::json::parse(
        R"({"ip":"198.51.100.7","city":"Singapore","country":"SG","org":"AS13335 Cloudflare"})");
    EXPECT_TRUE(v2.has_value());
    auto ip2 = parse_exit_ip_json(*v2, 62);
    EXPECT_TRUE(ip2.has_value());
    EXPECT_EQ(ip2->compact_label(), "SG Singapore · 198.51.100.7 · 62ms");

    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    bind(listen_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    int len = sizeof(addr);
    getsockname(listen_sock, reinterpret_cast<sockaddr*>(&addr), &len);
    const uint16_t port = ntohs(addr.sin_port);
    listen(listen_sock, 4);

    std::thread server([&]() {
        for (int i = 0; i < 2; ++i) {
            SOCKET c = accept(listen_sock, nullptr, nullptr);
            if (c == INVALID_SOCKET) break;
            std::string raw;
            char buf[2048];
            while (raw.find("\r\n\r\n") == std::string::npos) {
                const int n = recv(c, buf, sizeof(buf), 0);
                if (n <= 0) break;
                raw.append(buf, static_cast<size_t>(n));
            }
            const bool ua_ok = raw.find("clash.meta/1.19") != std::string::npos;
            std::string resp;
            if (!ua_ok) {
                resp = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (i == 0) {
                const std::string body = "proxies:\n  - name: HK-1\n    type: ss\n  - name: JP-1\n    type: vmess\nrules:\n  - MATCH,DIRECT\n";
                resp = std::format(
                    "HTTP/1.1 200 OK\r\n"
                    "Content-Type: text/yaml\r\n"
                    "Content-Disposition: attachment; filename*=UTF-8''My%20Airport.yaml\r\n"
                    "Subscription-Userinfo: upload=1024; download=2048; total=1048576; expire=1800000000\r\n"
                    "Profile-Update-Interval: 12\r\n"
                    "Content-Length: {}\r\nConnection: close\r\n\r\n{}",
                    body.size(), body);
            } else {
                const std::string html = "<!DOCTYPE html><html><body>502 Bad Gateway</body></html>";
                resp = std::format(
                    "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
                    html.size(), html);
            }
            send(c, resp.data(), static_cast<int>(resp.size()), 0);
            closesocket(c);
        }
        closesocket(listen_sock);
    });

    TempDir dir("sub");
    ProfileStore store(dir.path);
    AppSettings settings;
    const std::string url = std::format("http://127.0.0.1:{}/sub", port);
    auto imp = import_remote_profile(store, std::nullopt, url, std::nullopt, settings);
    EXPECT_TRUE(imp.has_value());
    EXPECT_EQ(imp->name, "My Airport");
    EXPECT_EQ(imp->node_count, 2U);
    EXPECT_EQ(imp->update_interval_hours, 12U);
    EXPECT_TRUE(imp->userinfo.has_value() && imp->userinfo->used_bytes() == 3072ULL);

    auto orig_yaml = store.read_yaml(imp->id);
    EXPECT_TRUE(orig_yaml.has_value());

    auto upd = update_remote_profile(store, imp->id, std::nullopt, settings);
    EXPECT_TRUE(!upd.has_value());
    EXPECT_EQ(store.read_yaml(imp->id).value_or(""), *orig_yaml);
    server.join();
    ++g_passed;
}

void test_rule_packs_and_tun_scope_model_and_synth() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    // 1. Canonical 28 atomic built-in rule packs across 10 single-noun categories (zero "与")
    const auto metas = builtin_rule_packs();
    EXPECT_EQ(metas.size(), 28U);
    std::array<size_t, 11> cat_counts{};
    for (const auto& m : metas) {
        EXPECT_TRUE(m.title_zh.find("与") == std::string_view::npos);
        EXPECT_TRUE(!builtin_pack_entries(m.id).empty());
        ++cat_counts[static_cast<size_t>(m.category)];
    }
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Lan)], 2U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Office)], 3U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::System)], 4U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Game)], 4U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Scholar)], 3U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Dev)], 3U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Ai)], 2U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Comm)], 3U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Media)], 2U);
    EXPECT_EQ(cat_counts[static_cast<size_t>(RulePackCategory::Download)], 2U);

    const auto defaults = default_rule_pack_configs();
    EXPECT_EQ(defaults.size(), 28U);
    auto find_pack = [](const std::vector<RulePackConfig>& list, std::string_view id) -> const RulePackConfig* {
        for (const auto& p : list) {
            if (p.id == id) return &p;
        }
        return nullptr;
    };
    EXPECT_TRUE(find_pack(defaults, "lan_private") && find_pack(defaults, "lan_private")->mode == RulePackMode::Direct);
    EXPECT_TRUE(find_pack(defaults, "mesh_vpn") && find_pack(defaults, "mesh_vpn")->mode == RulePackMode::Direct);
    EXPECT_TRUE(find_pack(defaults, "tencent") && find_pack(defaults, "tencent")->mode == RulePackMode::Direct);
    EXPECT_TRUE(find_pack(defaults, "github") && find_pack(defaults, "github")->mode == RulePackMode::Proxy);
    EXPECT_TRUE(find_pack(defaults, "steam") && find_pack(defaults, "steam")->mode == RulePackMode::Proxy);
    EXPECT_TRUE(find_pack(defaults, "ai_cn") && find_pack(defaults, "ai_cn")->mode == RulePackMode::Direct);

    // Legacy pack ID migration (lan_mesh -> lan_private + mesh_vpn; cn_work_media -> cn_collab/cn_finance/cn_media)
    const auto norm = normalize_rule_pack_configs({
        RulePackConfig{"steam", RulePackMode::Proxy, "GameGroup"},
        RulePackConfig{"lan_mesh", RulePackMode::Off, ""},
        RulePackConfig{"cn_work_media", RulePackMode::Off, ""},
    });
    EXPECT_EQ(norm.size(), 28U);
    EXPECT_EQ(find_pack(norm, "tencent")->mode, RulePackMode::Direct);
    EXPECT_EQ(find_pack(norm, "steam")->mode, RulePackMode::Proxy);
    EXPECT_EQ(find_pack(norm, "steam")->policy_override, "GameGroup");
    EXPECT_EQ(find_pack(norm, "lan_private")->mode, RulePackMode::Off);
    EXPECT_EQ(find_pack(norm, "mesh_vpn")->mode, RulePackMode::Off);
    EXPECT_EQ(find_pack(norm, "cn_collab")->mode, RulePackMode::Off);
    EXPECT_EQ(find_pack(norm, "cn_finance")->mode, RulePackMode::Off);
    EXPECT_EQ(find_pack(norm, "cn_media")->mode, RulePackMode::Off);

    auto e_ipv4_bare = parse_tun_scope_entry("1.1.1.1", "Cloudflare");
    EXPECT_TRUE(e_ipv4_bare.has_value());
    EXPECT_EQ(e_ipv4_bare->kind, TunScopeEntryKind::Cidr);
    EXPECT_EQ(e_ipv4_bare->value, "1.1.1.1/32");
    EXPECT_EQ(e_ipv4_bare->note, "Cloudflare");

    auto e_ipv4_cidr = parse_tun_scope_entry(" 140.82.112.0/20 ", "GitHub SSH");
    EXPECT_TRUE(e_ipv4_cidr.has_value());
    EXPECT_EQ(e_ipv4_cidr->kind, TunScopeEntryKind::Cidr);
    EXPECT_EQ(e_ipv4_cidr->value, "140.82.112.0/20");

    auto e_ipv6_cidr = parse_tun_scope_entry("2001:db8::/32");
    EXPECT_TRUE(e_ipv6_cidr.has_value());
    EXPECT_EQ(e_ipv6_cidr->kind, TunScopeEntryKind::Cidr);
    EXPECT_EQ(e_ipv6_cidr->value, "2001:db8::/32");

    auto e_ipv6_bare = parse_tun_scope_entry("2001:db8::1");
    EXPECT_TRUE(e_ipv6_bare.has_value());
    EXPECT_EQ(e_ipv6_bare->kind, TunScopeEntryKind::Cidr);
    EXPECT_EQ(e_ipv6_bare->value, "2001:db8::1/128");

    auto e_proc_auto = parse_tun_scope_entry("git");
    EXPECT_TRUE(e_proc_auto.has_value());
    EXPECT_EQ(e_proc_auto->kind, TunScopeEntryKind::Process);
    EXPECT_EQ(e_proc_auto->value, "git.exe");

    auto e_proc_path = parse_tun_scope_entry(R"("C:\Program Files\Git\cmd\git.exe")");
    EXPECT_TRUE(e_proc_path.has_value());
    EXPECT_EQ(e_proc_path->kind, TunScopeEntryKind::Process);
    EXPECT_EQ(e_proc_path->value, "git.exe");

    for (const char* bad : {"", "   ", "999.1.1.1/24", "10.0.0.1/33", "2001:db8::/129", "256.0.0.1", "a,b.exe", "bad(1).exe"}) {
        EXPECT_TRUE(!parse_tun_scope_entry(bad).has_value());
    }

    const std::string multi_pg_yaml = R"(
proxies: []
proxy-groups:
  - name: 自动最快
    type: url-test
    proxies: [DIRECT]
  - name: "节点选择"
    type: select
    proxies: [DIRECT]
  - { name: "AI 服务", type: select, proxies: [DIRECT] }
  - { name: 'GitHub', type: select, proxies: [DIRECT] }
rules:
  - MATCH,节点选择
)";
    const auto groups = extract_yaml_proxy_groups(multi_pg_yaml);
    EXPECT_EQ(groups.size(), 4U);
    EXPECT_EQ(groups[0], "自动最快");
    EXPECT_EQ(groups[1], "节点选择");
    EXPECT_EQ(groups[2], "AI 服务");
    EXPECT_EQ(groups[3], "GitHub");

    EXPECT_EQ(resolve_rule_pack_target_policy("tencent", RulePackMode::Direct, "", groups), "DIRECT");
    EXPECT_EQ(resolve_rule_pack_target_policy("steam", RulePackMode::Off, "", groups), "");
    EXPECT_EQ(resolve_rule_pack_target_policy("github", RulePackMode::Proxy, "", groups), "GitHub");
    EXPECT_EQ(resolve_rule_pack_target_policy("ai_cli", RulePackMode::Proxy, "", groups), "AI 服务");
    EXPECT_EQ(resolve_rule_pack_target_policy("telegram", RulePackMode::Proxy, "", groups), "节点选择");
    EXPECT_EQ(resolve_rule_pack_target_policy("google", RulePackMode::Proxy, "AI 服务", groups), "AI 服务");
    EXPECT_EQ(resolve_rule_pack_target_policy("google", RulePackMode::Proxy, "NonExistent", groups), "节点选择");

    std::vector<std::string> empty_groups;
    EXPECT_EQ(resolve_rule_pack_target_policy("github", RulePackMode::Proxy, "", empty_groups), "DIRECT");

    AppSettings st;
    st.tun_scope_mode = TunScopeMode::Whitelist;
    st.tun_scope_entries = {*e_proc_auto, *e_ipv4_cidr};
    st.rule_packs = norm;
    st.preflight_canary_enabled = false;
    st.multi_sub_fusion_enabled = true;
    st.sticky_guard_mode = StickyGuardMode::StrictPin;
    st.sticky_allowed_regions = "US,JP,SG";
    st.smart_switch_tolerance_ms = 180;
    st.custom_rules_enabled = false;
    st.builtin_rules_enabled = true;
    st.subscription_rules_enabled = false;
    st.localize_terms = false;
    st.builtin_view_mode = BuiltinViewMode::List;
    st.builtin_detail_level = BuiltinDetailLevel::Detailed;
    const auto st_json = json::to_json(st);
    const auto st_back = json::app_settings_from_json(st_json);
    EXPECT_EQ(st_back.tun_scope_mode, TunScopeMode::Whitelist);
    EXPECT_EQ(st_back.tun_scope_entries.size(), 2U);
    EXPECT_EQ(st_back.rule_packs.size(), 28U);
    EXPECT_EQ(find_pack(st_back.rule_packs, "steam")->mode, RulePackMode::Proxy);
    EXPECT_EQ(find_pack(st_back.rule_packs, "steam")->policy_override, "GameGroup");
    EXPECT_EQ(st_back.preflight_canary_enabled, false);
    EXPECT_EQ(st_back.multi_sub_fusion_enabled, true);
    EXPECT_EQ(st_back.sticky_guard_mode, StickyGuardMode::StrictPin);
    EXPECT_EQ(st_back.sticky_allowed_regions, "US,JP,SG");
    EXPECT_EQ(st_back.smart_switch_tolerance_ms, 180U);
    EXPECT_EQ(st_back.custom_rules_enabled, false);
    EXPECT_EQ(st_back.subscription_rules_enabled, false);
    EXPECT_EQ(st_back.localize_terms, false);
    EXPECT_EQ(st_back.builtin_view_mode, BuiltinViewMode::List);
    EXPECT_EQ(st_back.builtin_detail_level, BuiltinDetailLevel::Detailed);

    const auto legacy = json::app_settings_from_json(json::Value::object({{"mixed_port", 7898}}));
    EXPECT_EQ(legacy.mixed_port, 7898);
    EXPECT_EQ(legacy.rule_packs.size(), 28U);
    EXPECT_EQ(legacy.tun_scope_mode, TunScopeMode::Global);
    EXPECT_EQ(legacy.preflight_canary_enabled, true);
    EXPECT_EQ(legacy.multi_sub_fusion_enabled, false);
    EXPECT_EQ(legacy.sticky_guard_mode, StickyGuardMode::SameRegionFallback);
    EXPECT_EQ(legacy.smart_switch_tolerance_ms, 120U);
    EXPECT_EQ(legacy.auto_update_subscriptions, false);
    EXPECT_EQ(legacy.subscription_update_interval_hours, 24U);
    EXPECT_EQ(legacy.auto_failover_backup, false);
    EXPECT_EQ(legacy.custom_rules_enabled, true);
    EXPECT_EQ(legacy.builtin_rules_enabled, true);
    EXPECT_EQ(legacy.subscription_rules_enabled, true);
    EXPECT_EQ(legacy.localize_terms, true);

    // Explicit round-trip via save_settings / load_settings + interval normalization
    {
        TempDir st_dir("settings_auto_flags");
        AppSettings fresh;
        EXPECT_EQ(fresh.auto_update_subscriptions, false);
        EXPECT_EQ(fresh.subscription_update_interval_hours, 24U);
        EXPECT_EQ(fresh.auto_failover_backup, false);
        fresh.auto_update_subscriptions = true;
        fresh.subscription_update_interval_hours = 12;
        fresh.auto_failover_backup = true;
        EXPECT_TRUE(save_settings(st_dir.path, fresh).has_value());
        const auto loaded = load_settings(st_dir.path);
        EXPECT_EQ(loaded.auto_update_subscriptions, true);
        EXPECT_EQ(loaded.subscription_update_interval_hours, 12U);
        EXPECT_EQ(loaded.auto_failover_backup, true);
    }

    // YAML synthesis order + real mihomo -t verification on Whitelist & Blacklist
    AppSettings wl_st;
    wl_st.tun_enabled = true;
    wl_st.tun_scope_mode = TunScopeMode::Whitelist;
    wl_st.tun_scope_entries = {
        TunScopeEntry{TunScopeEntryKind::Process, "git.exe", ""},
        TunScopeEntry{TunScopeEntryKind::Cidr, "140.82.112.0/20", "GitHub SSH"},
    };
    wl_st.custom_rules = {CustomRule{"DOMAIN-SUFFIX", "internal.corp.example", "DIRECT", true}};
    const std::string wl_yaml = synthesize_runtime_yaml(multi_pg_yaml, wl_st, "127.0.0.1:41000", "sec");
    const auto p_gate = wl_yaml.find("AND,((IN-TYPE,TUN),(NOT,((OR,((PROCESS-NAME,git.exe),(IP-CIDR,140.82.112.0/20,no-resolve)))))),DIRECT");
    const auto p_custom = wl_yaml.find("DOMAIN-SUFFIX,internal.corp.example,DIRECT");
    const auto p_priv = wl_yaml.find("GEOSITE,private,DIRECT");
    const auto p_tencent = wl_yaml.find("GEOSITE,tencent,DIRECT");
    const auto p_github = wl_yaml.find("GEOSITE,github,GitHub");
    const auto p_match = wl_yaml.find("MATCH,节点选择");
    EXPECT_TRUE(p_gate != std::string::npos);
    EXPECT_TRUE(p_custom != std::string::npos);
    EXPECT_TRUE(p_priv != std::string::npos);
    EXPECT_TRUE(p_tencent != std::string::npos);
    EXPECT_TRUE(p_github != std::string::npos);
    EXPECT_TRUE(p_match != std::string::npos);
    EXPECT_TRUE(p_gate < p_custom && p_custom < p_priv && p_priv < p_tencent && p_tencent < p_github && p_github < p_match);

    AppSettings bl_st;
    bl_st.tun_enabled = true;
    bl_st.tun_scope_mode = TunScopeMode::Blacklist;
    bl_st.tun_scope_entries = {
        TunScopeEntry{TunScopeEntryKind::Process, "WeChat.exe", ""},
        TunScopeEntry{TunScopeEntryKind::Cidr, "10.0.0.0/8", "RFC1918"},
    };
    const std::string bl_yaml = synthesize_runtime_yaml(multi_pg_yaml, bl_st, "127.0.0.1:41000", "sec");
    EXPECT_TRUE(bl_yaml.find("  route-exclude-address:\n    - 10.0.0.0/8\n") != std::string::npos);
    EXPECT_TRUE(bl_yaml.find("AND,((IN-TYPE,TUN),(OR,((PROCESS-NAME,WeChat.exe),(IP-CIDR,10.0.0.0/8,no-resolve)))),DIRECT") != std::string::npos);

    AppSettings cidr_wl_st;
    cidr_wl_st.tun_enabled = true;
    cidr_wl_st.tun_scope_mode = TunScopeMode::Whitelist;
    cidr_wl_st.tun_scope_entries = {TunScopeEntry{TunScopeEntryKind::Cidr, "140.82.112.0/20", ""}};
    const std::string cidr_wl_yaml = synthesize_runtime_yaml(multi_pg_yaml, cidr_wl_st, "127.0.0.1:41000", "sec");
    EXPECT_TRUE(cidr_wl_yaml.find("  route-address:\n    - 140.82.112.0/20\n") != std::string::npos);
    EXPECT_TRUE(cidr_wl_yaml.find("AND,((IN-TYPE,TUN),(NOT,((IP-CIDR,140.82.112.0/20,no-resolve)))),DIRECT") != std::string::npos);

    TempDir mihomo_dir("mihomo_rules");
    if (auto core = discover_existing_core(mihomo_dir.path)) {
        for (const auto& [tag, yml] : std::array<std::pair<const wchar_t*, const std::string*>, 3>{{
                 {L"wl.yaml", &wl_yaml}, {L"bl.yaml", &bl_yaml}, {L"cidr_wl.yaml", &cidr_wl_yaml}}}) {
            const auto p = mihomo_dir.path / tag;
            EXPECT_TRUE(write_atomic_string(p, *yml).has_value());
            auto chk = KernelSupervisor::test_config(core->path, mihomo_dir.path, p);
            if (!chk) {
                std::cerr << "[mihomo -t error]: " << chk.error() << "\n";
            }
            EXPECT_TRUE(chk.has_value());
        }
    }

    const auto procs = list_running_user_processes();
    EXPECT_TRUE(!procs.empty());
    for (const auto& p : procs) {
        EXPECT_TRUE(p != "svchost.exe" && p != "System");
    }
    ++g_passed;
}

void test_v4_28_atomic_packs_dry_detail_and_3stage_pipeline() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    const std::string base_yaml = R"(
proxies:
  - name: "US-01"
    type: ss
    server: 203.0.113.10
    port: 443
    cipher: aes-256-gcm
    password: "pass"
proxy-groups:
  - name: "节点选择"
    type: select
    proxies: [US-01, DIRECT]
  - name: "GitHub"
    type: select
    proxies: [US-01, DIRECT]
rule-providers:
  bloat-set:
    type: http
    behavior: domain
    url: "https://example.invalid/bloat.yaml"
    path: ./bloat.yaml
rules:
  - DOMAIN-SUFFIX,airport-native.example,节点选择
  - MATCH,节点选择
)";

    // 1. extract_subscription_native_rules parses airport's own rules cleanly
    const auto native_rules = extract_subscription_native_rules(base_yaml);
    EXPECT_EQ(native_rules.size(), 2U);
    EXPECT_EQ(native_rules[0].rule_type, "DOMAIN-SUFFIX");
    EXPECT_EQ(native_rules[0].payload, "airport-native.example");
    EXPECT_EQ(native_rules[0].proxy, "节点选择");
    EXPECT_EQ(native_rules[1].rule_type, "MATCH");
    EXPECT_EQ(native_rules[1].proxy, "节点选择");

    // 2. DRY detail preview for all 28 packs
    for (const auto& meta : builtin_rule_packs()) {
        const auto [l1, l2] = format_builtin_pack_detail_lines(meta.id, meta.default_mode, true);
        EXPECT_TRUE(!l1.empty() && !l2.empty());
    }
    const auto [dev_l1, dev_l2] = format_builtin_pack_detail_lines("dev_tools", RulePackMode::Proxy, true);
    EXPECT_TRUE(dev_l2.find("豁免直连") != std::string::npos);

    // 3. Default 3-stage pipeline: verify LAN/Mesh protections + Tier 2->6 topological priority
    AppSettings settings;
    settings.tun_enabled = true;
    settings.custom_rules = {CustomRule{"DOMAIN-SUFFIX", "my-custom.corp", "DIRECT", true}};
    const std::string out = synthesize_runtime_yaml(base_yaml, settings, "127.0.0.1:41200", "sec");

    EXPECT_TRUE(out.find("+.ts.net") != std::string::npos);
    EXPECT_TRUE(out.find("+.home.arpa") != std::string::npos);
    EXPECT_TRUE(out.find("time.windows.com") != std::string::npos);
    EXPECT_TRUE(out.find("100.64.0.0/10") != std::string::npos);
    EXPECT_TRUE(out.find("fd7a:115c:a1e0::/48") != std::string::npos);

    const auto p_custom = out.find("DOMAIN-SUFFIX,my-custom.corp,DIRECT");
    const auto p_lan = out.find("GEOSITE,private,DIRECT");
    const auto p_mesh = out.find("GEOSITE,tailscale,DIRECT");
    const auto p_booster = out.find("GEOSITE,category-game-accelerator-cn,DIRECT");
    const auto p_ms_cdn = out.find("GEOSITE,win-update,DIRECT");
    const auto p_game_dl = out.find("DOMAIN-SUFFIX,steamcontent.com,DIRECT");
    const auto p_sch_cn = out.find("GEOSITE,category-scholar-cn,DIRECT");
    const auto p_sch_pub = out.find("GEOSITE,ieee,DIRECT");
    const auto p_ai_cn = out.find("GEOSITE,deepseek,DIRECT");
    const auto p_tencent = out.find("GEOSITE,tencent,DIRECT");
    const auto p_ai_cli = out.find("GEOSITE,openai,");
    const auto p_sch_glb = out.find("GEOSITE,google-scholar,");
    const auto p_github = out.find("GEOSITE,github,GitHub");
    const auto p_steam = out.find("DOMAIN-SUFFIX,steamcommunity.com,");
    const auto p_ms = out.find("GEOSITE,microsoft,DIRECT");
    const auto p_stream = out.find("GEOSITE,netflix,");
    const auto p_native = out.find("DOMAIN-SUFFIX,airport-native.example,节点选择");
    EXPECT_TRUE(p_custom != std::string::npos && p_lan != std::string::npos &&
                p_mesh != std::string::npos && p_booster != std::string::npos &&
                p_ms_cdn != std::string::npos && p_game_dl != std::string::npos &&
                p_sch_cn != std::string::npos && p_sch_pub != std::string::npos &&
                p_ai_cn != std::string::npos && p_tencent != std::string::npos &&
                p_ai_cli != std::string::npos && p_sch_glb != std::string::npos &&
                p_github != std::string::npos && p_steam != std::string::npos &&
                p_ms != std::string::npos && p_stream != std::string::npos &&
                p_native != std::string::npos);
    EXPECT_TRUE(p_custom < p_lan && p_lan < p_mesh && p_mesh < p_booster);
    EXPECT_TRUE(p_ms_cdn < p_ms && p_game_dl < p_steam);
    EXPECT_TRUE(p_sch_cn < p_sch_glb && p_sch_pub < p_sch_glb);
    EXPECT_TRUE(p_ai_cn < p_ai_cli && p_github < p_ms && p_stream < p_native);

    // 4. Verify ALL 2^3 = 8 combinations of 3-Stage Pipeline switches pass real mihomo.exe -t!
    TempDir dir("v4_28packs_8combos");
    auto core = discover_existing_core(dir.path);
    for (int mask = 0; mask < 8; ++mask) {
        AppSettings s = settings;
        s.custom_rules_enabled = (mask & 1) != 0;
        s.builtin_rules_enabled = (mask & 2) != 0;
        s.subscription_rules_enabled = (mask & 4) != 0;
        const std::string yml = synthesize_runtime_yaml(base_yaml, s, "127.0.0.1:41200", "sec");

        EXPECT_EQ(yml.find("my-custom.corp") != std::string::npos, s.custom_rules_enabled);
        EXPECT_EQ(yml.find("GEOSITE,github,GitHub") != std::string::npos, s.builtin_rules_enabled);
        EXPECT_EQ(yml.find("airport-native.example") != std::string::npos, s.subscription_rules_enabled);
        EXPECT_EQ(yml.find("rule-providers:") != std::string::npos, s.subscription_rules_enabled);
        if (!s.subscription_rules_enabled) {
            EXPECT_TRUE(yml.find("GEOSITE,cn,DIRECT") != std::string::npos);
            EXPECT_TRUE(yml.find("MATCH,节点选择") != std::string::npos);
        }

        if (core) {
            const auto cfg = dir.path / std::format(L"combo_{}.yaml", mask);
            EXPECT_TRUE(write_atomic_string(cfg, yml).has_value());
            auto chk = KernelSupervisor::test_config(core->path, dir.path, cfg);
            if (!chk) std::cerr << "[mihomo -t combo " << mask << "]: " << chk.error() << "\n";
            EXPECT_TRUE(chk.has_value());
        }
    }
    ++g_passed;
}

void test_v3_base64_uri_auto_conversion() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    // Base64 helper for test input
    auto b64 = [](std::string_view in) {
        static constexpr char kT[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
        std::string out;
        for (size_t i = 0; i < in.size(); i += 3) {
            const uint32_t b0 = static_cast<unsigned char>(in[i]);
            const uint32_t b1 = (i + 1 < in.size()) ? static_cast<unsigned char>(in[i + 1]) : 0;
            const uint32_t b2 = (i + 2 < in.size()) ? static_cast<unsigned char>(in[i + 2]) : 0;
            const uint32_t n = (b0 << 16) | (b1 << 8) | b2;
            out.push_back(kT[(n >> 18) & 0x3F]);
            out.push_back(kT[(n >> 12) & 0x3F]);
            out.push_back((i + 1 < in.size()) ? kT[(n >> 6) & 0x3F] : '=');
            out.push_back((i + 2 < in.size()) ? kT[n & 0x3F] : '=');
        }
        return out;
    };

    const std::string vmess_json = R"({"v":"2","ps":"US-VMess-01","add":"203.0.113.21","port":"443","id":"11111111-1111-1111-1111-111111111111","aid":"0","scy":"auto","net":"ws","host":"ws.example.com","path":"/v2","tls":"tls","sni":"ws.example.com"})";
    const std::string ss_userinfo = b64("aes-256-gcm:my-ss-pass");
    const std::string plain_uris =
        "vless://22222222-2222-2222-2222-222222222222@203.0.113.20:443?type=tcp&security=reality&sni=www.microsoft.com&fp=chrome&pbk=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA&sid=01ab&flow=xtls-rprx-vision#JP-VLESS-01\n"
        "trojan://tr-secret@203.0.113.22:443?sni=tr.example.com&type=ws&path=/tr&host=tr.example.com#SG-Trojan-01\n"
        "ss://" + ss_userinfo + "@203.0.113.23:8388#HK-SS-01\n"
        "vmess://" + b64(vmess_json) + "\n"
        "hy2://hy2-secret@203.0.113.24:443?sni=hy2.example.com&insecure=1#DE-Hy2-01\n";

    const std::string encoded_sub = b64(plain_uris);
    auto converted = try_convert_uri_subscription_to_yaml(encoded_sub);
    EXPECT_TRUE(converted.has_value());
    EXPECT_TRUE(validate_clash_yaml(*converted).has_value());
    EXPECT_EQ(count_yaml_proxies(*converted), 5U);

    const auto groups = extract_yaml_proxy_groups(*converted);
    EXPECT_EQ(groups.size(), 7U);
    EXPECT_EQ(groups[0], "节点选择");

    const auto eps = extract_yaml_node_endpoints(*converted);
    EXPECT_EQ(eps.size(), 5U);
    EXPECT_EQ(eps[0].name, "JP-VLESS-01");
    EXPECT_EQ(eps[0].node_type, "vless");
    EXPECT_EQ(eps[4].name, "DE-Hy2-01");
    EXPECT_EQ(eps[4].node_type, "hysteria2");

    // Verify converted YAML passes real mihomo -t!
    TempDir dir("v3_uri_b64");
    if (auto core = discover_existing_core(dir.path)) {
        AppSettings settings;
        const std::string synth = synthesize_runtime_yaml(*converted, settings, "127.0.0.1:41201", "sec");
        const auto cfg = dir.path / L"runtime.yaml";
        EXPECT_TRUE(write_atomic_string(cfg, synth).has_value());
        auto chk = KernelSupervisor::test_config(core->path, dir.path, cfg);
        if (!chk) std::cerr << "[mihomo -t v3 uri]: " << chk.error() << "\n";
        EXPECT_TRUE(chk.has_value());
    }
    ++g_passed;
}

void test_v3_subscription_sanitizer_and_dangling_rules() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    const std::string hostile_yaml = R"(
interface-name: eth0
routing-mark: 6666
ebpf:
  redirect-to-tun:
    - eth0
dns:
  enable: true
  respect-rules: true
  enhanced-mode: fake-ip
  default-nameserver:
    - tls://dns.google
    - https://cloudflare-dns.com/dns-query
  nameserver:
    - https://dns.google/dns-query
proxies:
  - name: "剩余流量：99 GB"
    type: ss
    server: 127.0.0.1
    port: 1
    cipher: aes-256-gcm
    password: "x"
  - name: "官网：https://example.com"
    type: ss
    server: baidu.com
    port: 443
    cipher: aes-256-gcm
    password: "x"
  - name: "JP Tokyo 01"
    type: ss
    server: 203.0.113.30
    port: 443
    cipher: aes-256-gcm
    password: "pass"
proxy-groups:
  - name: "主节点"
    type: select
    proxies: ["自动测速", "JP Tokyo 01", DIRECT]
  - name: "自动测速"
    type: url-test
    url: https://www.gstatic.com/generate_204
    interval: 300
    proxies: ["剩余流量：99 GB", "官网：https://example.com", "JP Tokyo 01"]
rules:
  - MATCH,主节点
)";

    AppSettings settings;
    settings.custom_rules = {
        CustomRule{"DOMAIN-SUFFIX", "example.org", "不存在的策略组", true},
    };
    const std::string out = synthesize_runtime_yaml(hostile_yaml, settings, "127.0.0.1:41202", "sec");

    // 1. OS-hostile keys stripped
    EXPECT_TRUE(out.find("interface-name") == std::string::npos);
    EXPECT_TRUE(out.find("routing-mark") == std::string::npos);
    EXPECT_TRUE(out.find("ebpf:") == std::string::npos);

    // 2. DNS bootstrap fixed (domain URLs stripped from default-nameserver, pure IPs & proxy-server-nameserver added)
    EXPECT_TRUE(out.find("tls://dns.google") == std::string::npos);
    EXPECT_TRUE(out.find("223.5.5.5") != std::string::npos);
    EXPECT_TRUE(out.find("proxy-server-nameserver:") != std::string::npos);

    // 3. Dangling custom rule policy auto-remapped to primary selectable group ("主节点")
    EXPECT_TRUE(out.find("不存在的策略组") == std::string::npos);
    EXPECT_TRUE(out.find("DOMAIN-SUFFIX,example.org,主节点") != std::string::npos);

    // 4. Junk info nodes quarantined out of url-test group (check that after "name: 自动测速" block, junk isn't in its proxies)
    const auto auto_pos = out.find("name: 自动测速");
    EXPECT_TRUE(auto_pos != std::string::npos);
    const auto after_auto = out.substr(auto_pos, 300);
    EXPECT_TRUE(after_auto.find("剩余流量") == std::string::npos);
    EXPECT_TRUE(after_auto.find("官网") == std::string::npos);

    TempDir dir("v3_sanitizer");
    if (auto core = discover_existing_core(dir.path)) {
        const auto cfg = dir.path / L"runtime.yaml";
        EXPECT_TRUE(write_atomic_string(cfg, out).has_value());
        auto chk = KernelSupervisor::test_config(core->path, dir.path, cfg);
        if (!chk) std::cerr << "[mihomo -t v3 sanitizer]: " << chk.error() << "\n";
        EXPECT_TRUE(chk.has_value());
    }
    ++g_passed;
}

void test_v3_multi_sub_fusion_and_sticky_guard() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    const std::string sub_primary = R"(
proxies:
  - name: "HK IEPL 01"
    type: ss
    server: 203.0.113.40
    port: 443
    cipher: aes-256-gcm
    password: "p1"
  - name: "US SanJose 01"
    type: ss
    server: 203.0.113.41
    port: 443
    cipher: aes-256-gcm
    password: "p1"
  - name: "JP Tokyo 01"
    type: ss
    server: 203.0.113.42
    port: 443
    cipher: aes-256-gcm
    password: "p1"
proxy-groups:
  - name: "节点选择"
    type: select
    proxies: ["HK IEPL 01", "US SanJose 01", "JP Tokyo 01", DIRECT]
rules:
  - MATCH,节点选择
)";

    const std::string sub_backup = R"(
proxies:
  - name: "HK BGP 01"
    type: ss
    server: 203.0.113.50
    port: 443
    cipher: aes-256-gcm
    password: "p2"
  - name: "US Seattle 01"
    type: ss
    server: 203.0.113.51
    port: 443
    cipher: aes-256-gcm
    password: "p2"
  - name: "SG Edge 01"
    type: ss
    server: 203.0.113.52
    port: 443
    cipher: aes-256-gcm
    password: "p2"
)";

    AppSettings settings;
    settings.multi_sub_fusion_enabled = true;
    settings.region_lock_scope = RegionLockScope::CrossSubscription;
    settings.region_lock_switch = RegionLockSwitchMode::FailoverOnly;
    settings.region_lock_exhausted = RegionLockExhaustedPolicy::FallbackOther;
    settings.sticky_guard_mode = StickyGuardMode::SameRegionFallback;
    settings.sticky_allowed_regions = "US,JP,SG";
    settings.smart_switch_tolerance_ms = 120;

    const std::array<SubscriptionSource, 1> extras = {{
        {"p_backup", "Sakura", SubscriptionFusionRole::Backup, sub_backup, false},
    }};

    // 0. Default auto_failover_backup == false: Backup subscription MUST NOT be leaked into active pools,
    //    and single-sub mode MUST NOT synthesize `智能容灾`!
    EXPECT_EQ(settings.auto_failover_backup, false);
    const std::string no_backup_out = synthesize_runtime_yaml(sub_primary, settings, "127.0.0.1:41203", "sec", extras);
    EXPECT_TRUE(no_backup_out.find("[Sakura]") == std::string::npos);
    EXPECT_TRUE(no_backup_out.find("__cclash_backup_pool") == std::string::npos);
    EXPECT_TRUE(no_backup_out.find("name: 智能容灾") == std::string::npos);

    // 1. Enable auto_failover_backup == true: Multi-Sub Fusion groups present (`跨订阅自动`, pure emoji-free names!)
    settings.auto_failover_backup = true;
    const std::string out = synthesize_runtime_yaml(sub_primary, settings, "127.0.0.1:41203", "sec", extras);

    EXPECT_TRUE(out.find("name: __cclash_primary_pool") != std::string::npos);
    EXPECT_TRUE(out.find("name: __cclash_backup_pool") != std::string::npos);
    EXPECT_TRUE(out.find("name: 跨订阅自动") != std::string::npos);
    EXPECT_TRUE(out.find("name: 智能容灾") == std::string::npos);
    EXPECT_TRUE(out.find("⚡") == std::string::npos);
    EXPECT_TRUE(out.find("🔒") == std::string::npos);
    EXPECT_TRUE(out.find("tolerance: 120") != std::string::npos);
    EXPECT_TRUE(out.find("[Sakura] US Seattle 01") != std::string::npos);

    // 2. Sticky Guard group present (CrossSub + FailoverOnly + FallbackOther), US first then other regions, and ai_cli routes to 固定地区!
    const auto sticky_pos = out.find("name: 固定地区");
    EXPECT_TRUE(sticky_pos != std::string::npos);
    const auto sticky_end = out.find("rules:", sticky_pos);
    const std::string sticky_block = out.substr(sticky_pos, sticky_end - sticky_pos);
    EXPECT_TRUE(sticky_block.find("type: fallback") != std::string::npos);
    const auto p_us1 = sticky_block.find("US SanJose 01");
    const auto p_us2 = sticky_block.find("[Sakura] US Seattle 01");
    const auto p_jp = sticky_block.find("JP Tokyo 01");
    const auto p_sg = sticky_block.find("[Sakura] SG Edge 01");
    EXPECT_TRUE(p_us1 != std::string::npos && p_us2 != std::string::npos &&
                p_jp != std::string::npos && p_sg != std::string::npos);
    EXPECT_TRUE(p_us1 < p_us2 && p_us2 < p_jp);
    EXPECT_TRUE(out.find("GEOSITE,openai,固定地区") != std::string::npos);

    // 2b. CurrentSub + AutoFastest + StrictBlock (`REJECT` tail, zero cross-sub backup & zero other-region leak!)
    //     + sticky_target_region = "JP" + primary_locked_region = "US" (`__cclash_primary_lock__` hidden & prepended)
    AppSettings strict_st = settings;
    strict_st.region_lock_scope = RegionLockScope::CurrentSubscription;
    strict_st.region_lock_switch = RegionLockSwitchMode::AutoFastest;
    strict_st.region_lock_exhausted = RegionLockExhaustedPolicy::StrictBlock;
    strict_st.sticky_target_region = "JP";
    strict_st.primary_locked_region = "US";
    const std::string strict_out = synthesize_runtime_yaml(sub_primary, strict_st, "127.0.0.1:41203", "sec", extras);
    {
        const auto sp = strict_out.find("name: 固定地区");
        EXPECT_TRUE(sp != std::string::npos);
        const auto pl_pos = strict_out.find("name: __cclash_primary_lock__", sp);
        EXPECT_TRUE(pl_pos != std::string::npos);
        const std::string sblock = strict_out.substr(sp, pl_pos - sp);
        EXPECT_TRUE(sblock.find("type: url-test") != std::string::npos);
        EXPECT_TRUE(sblock.find("JP Tokyo 01") != std::string::npos);
        EXPECT_TRUE(sblock.find("REJECT") != std::string::npos);
        EXPECT_TRUE(sblock.find("US SanJose 01") == std::string::npos);
        EXPECT_TRUE(sblock.find("[Sakura]") == std::string::npos);

        const std::string plblock = strict_out.substr(pl_pos, strict_out.find("rules:", pl_pos) - pl_pos);
        EXPECT_TRUE(plblock.find("hidden: true") != std::string::npos);
        EXPECT_TRUE(plblock.find("type: url-test") != std::string::npos);
        EXPECT_TRUE(plblock.find("US SanJose 01") != std::string::npos);
        EXPECT_TRUE(plblock.find("REJECT") != std::string::npos);
        EXPECT_TRUE(plblock.find("JP Tokyo 01") == std::string::npos);
    }

    // 3. Exhausted/Expired primary subscription automatic demotion in favor of healthy Backup!
    const std::string demoted_out =
        synthesize_runtime_yaml(sub_primary, settings, "127.0.0.1:41203", "sec", extras, true);
    const auto ds_pos = demoted_out.find("name: 固定地区");
    EXPECT_TRUE(ds_pos != std::string::npos);
    const std::string ds_block = demoted_out.substr(ds_pos, demoted_out.find("rules:", ds_pos) - ds_pos);
    EXPECT_TRUE(ds_block.find("US SanJose 01") == std::string::npos);
    EXPECT_TRUE(ds_block.find("[Sakura] US Seattle 01") != std::string::npos);

    TempDir dir("v3_fusion");
    if (auto core = discover_existing_core(dir.path)) {
        const auto cfg = dir.path / L"runtime.yaml";
        EXPECT_TRUE(write_atomic_string(cfg, out).has_value());
        auto chk = KernelSupervisor::test_config(core->path, dir.path, cfg);
        if (!chk) std::cerr << "[mihomo -t v3 fusion]: " << chk.error() << "\n";
        EXPECT_TRUE(chk.has_value());

        const auto cfg2 = dir.path / L"runtime_strict.yaml";
        EXPECT_TRUE(write_atomic_string(cfg2, strict_out).has_value());
        auto chk2 = KernelSupervisor::test_config(core->path, dir.path, cfg2);
        if (!chk2) std::cerr << "[mihomo -t v3 strict region lock]: " << chk2.error() << "\n";
        EXPECT_TRUE(chk2.has_value());
    }
    ++g_passed;
}

void test_v3_shadow_canary_and_last_known_good() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    TempDir dir("v3_canary");
    // 1. last_known_good.yaml atomic roundtrip
    EXPECT_TRUE(!load_last_known_good_yaml(dir.path).has_value());
    const std::string good_yml = generate_minimal_fallback_yaml();
    EXPECT_TRUE(save_last_known_good_yaml(dir.path, good_yml).has_value());
    EXPECT_EQ(load_last_known_good_yaml(dir.path).value_or(""), good_yml);

    // 2. Shadow Canary Verifier (fast syntax mode: run_network_probes=false)
    if (auto core = discover_existing_core(dir.path)) {
        AppSettings settings;
        const auto bad_rep = run_shadow_canary_probe(
            core->path, dir.path, "<html>502 Bad Gateway</html>", settings, {}, false);
        EXPECT_TRUE(!bad_rep.syntax_ok);
        EXPECT_TRUE(!bad_rep.failure_reason.empty());

        const auto bad_yaml_rep = run_shadow_canary_probe(
            core->path, dir.path, "proxies:\n  - name: [broken\n", settings, {}, false);
        EXPECT_TRUE(!bad_yaml_rep.syntax_ok);

        const auto ok_rep = run_shadow_canary_probe(
            core->path, dir.path, good_yml, settings, {}, false);
        EXPECT_TRUE(ok_rep.syntax_ok && ok_rep.direct_ok && ok_rep.proxy_ok);
    }

    // 3. ProfileEntry::fusion_role JSON roundtrip & legacy default
    ProfileEntry pe;
    pe.id = "p1";
    pe.name = "BackupSub";
    pe.file_name = "p1.yaml";
    pe.fusion_role = SubscriptionFusionRole::Backup;
    const auto pe_back = json::profile_entry_from_json(json::to_json(pe));
    EXPECT_EQ(pe_back.fusion_role, SubscriptionFusionRole::Backup);
    const auto pe_legacy = json::profile_entry_from_json(json::Value::object({{"id", "p0"}, {"name", "Old"}}));
    EXPECT_EQ(pe_legacy.fusion_role, SubscriptionFusionRole::Primary);
    ++g_passed;
}

void test_v4_terms_localizer_and_dpapi_secrets() {
    using namespace cclash::domain;
    using namespace cclash::infra;

    // 1. Bijective terms localization
    EXPECT_EQ(display_rule_type("DOMAIN-SUFFIX", true), "域名后缀");
    EXPECT_EQ(display_rule_type("DOMAIN-SUFFIX", false), "DOMAIN-SUFFIX");
    EXPECT_EQ(display_rule_type("PROCESS-NAME", true), "应用进程");
    EXPECT_EQ(display_rule_type("GEOSITE", true), "站点分类");
    EXPECT_EQ(display_rule_type("MATCH", true), "默认兜底");

    EXPECT_EQ(display_policy_name("DIRECT", true), "直连");
    EXPECT_EQ(display_policy_name("DIRECT", false), "DIRECT");
    EXPECT_EQ(display_policy_name("REJECT", true), "拦截");
    EXPECT_EQ(display_policy_name("PROXY", true), "默认代理");
    EXPECT_EQ(display_policy_name("Fallback", true), "故障转移");
    EXPECT_EQ(display_policy_name("香港 IEPL 01", true), "香港 IEPL 01");

    EXPECT_EQ(display_rule_payload("MATCH", "", true), "默认全局");
    EXPECT_EQ(display_rule_payload("MATCH", "", false), "All");
    EXPECT_EQ(display_rule_payload("GEOSITE", "cn", true), "中国大陆");
    EXPECT_EQ(display_rule_payload("GEOIP", "private", true), "局域私网");
    EXPECT_EQ(display_rule_payload("GEOSITE", "steam@cn", true), "steam 中国区");
    EXPECT_EQ(display_rule_payload("DOMAIN-SUFFIX", "github.com", true), "github.com");

    EXPECT_EQ(display_group_name("节点选择", false), "Proxy");
    EXPECT_EQ(display_group_name("自动最快", false), "Auto Best");
    EXPECT_EQ(display_group_name("固定地区", false), "Sticky Region");
    EXPECT_EQ(display_group_name("跨订阅自动", false), "Multi-Sub Auto");
    EXPECT_EQ(display_group_name("跨订阅容灾", false), "Multi-Sub Failover");
    EXPECT_EQ(display_group_name("兜底策略", false), "Final");
    EXPECT_EQ(display_group_name("节点选择", true), "节点选择");
    EXPECT_EQ(display_group_name("CustomGroup", false), "CustomGroup");

    EXPECT_TRUE(matches_bilingual_term("DOMAIN-SUFFIX", "域名后缀", "suffix"));
    EXPECT_TRUE(matches_bilingual_term("DOMAIN-SUFFIX", "域名后缀", "后缀"));
    EXPECT_TRUE(!matches_bilingual_term("DOMAIN-SUFFIX", "域名后缀", "网段"));

    // 2. DPAPI roundtrip + tamper rejection
    const std::string secret = "app-password-s3cr3t-!@#";
    auto enc = dpapi_protect_to_base64(secret);
    EXPECT_TRUE(enc.has_value() && !enc->empty());
    EXPECT_TRUE(enc->find(secret) == std::string::npos);

    auto dec = dpapi_unprotect_from_base64(*enc);
    EXPECT_TRUE(dec.has_value());
    EXPECT_EQ(*dec, secret);

    std::string tampered = *enc;
    tampered[tampered.size() / 2] = (tampered[tampered.size() / 2] == 'A') ? 'B' : 'A';
    auto bad_dec = dpapi_unprotect_from_base64(tampered);
    EXPECT_TRUE(!bad_dec.has_value());

    EXPECT_EQ(dpapi_protect_to_base64("").value_or("x"), "");
    EXPECT_EQ(dpapi_unprotect_from_base64("").value_or("x"), "");
    ++g_passed;
}

void test_v4_quota_monitor_authoritative_and_url_invalid() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    const int64_t now = 1800000000LL;
    const uint64_t gib = 1024ULL * 1024ULL * 1024ULL;

    // 1. Pure evaluate_profile_health state machine
    SubscriptionUserInfo healthy_ui{10 * gib, 20 * gib, 100 * gib, now + 30 * 86400};
    auto h1 = evaluate_profile_health(healthy_ui, {}, now);
    EXPECT_EQ(h1.kind, ProfileHealthKind::Healthy);
    EXPECT_TRUE(!h1.is_unusable());

    SubscriptionUserInfo warn_ui{50 * gib, 48 * gib, 100 * gib, now + 30 * 86400};
    auto h2 = evaluate_profile_health(warn_ui, {}, now);
    EXPECT_EQ(h2.kind, ProfileHealthKind::Warning);

    SubscriptionUserInfo exhausted_ui{60 * gib, 40 * gib, 100 * gib, now + 30 * 86400};
    auto h3 = evaluate_profile_health(exhausted_ui, {}, now);
    EXPECT_EQ(h3.kind, ProfileHealthKind::Exhausted);
    EXPECT_TRUE(h3.is_quota_or_time_dead() && h3.is_unusable());

    SubscriptionUserInfo expired_ui{1 * gib, 1 * gib, 100 * gib, now - 10};
    auto h4 = evaluate_profile_health(expired_ui, {}, now);
    EXPECT_EQ(h4.kind, ProfileHealthKind::Expired);
    EXPECT_TRUE(h4.is_quota_or_time_dead() && h4.is_unusable());

    // Adaptive poll cadence: 60m when healthy, 15m when <5 GiB or <15% or <72h
    ProfileEntry p_healthy;
    p_healthy.id = "p1";
    p_healthy.url = "https://a.example/sub";
    p_healthy.userinfo = healthy_ui;
    p_healthy.health = h1;
    std::array<ProfileEntry, 1> arr1 = {p_healthy};
    EXPECT_EQ(recommended_quota_poll_interval(arr1, now).count(), 60);

    ProfileEntry p_low = p_healthy;
    p_low.userinfo = warn_ui;
    p_low.health = h2;
    std::array<ProfileEntry, 1> arr2 = {p_low};
    EXPECT_EQ(recommended_quota_poll_interval(arr2, now).count(), 15);

    // select_healthy_backup_profile_id: prefers healthy Backup, skips Exhausted/Expired/UrlInvalid/Excluded
    {
        ProfileEntry cur; cur.id = "p_cur"; cur.fusion_role = SubscriptionFusionRole::Primary; cur.health.kind = ProfileHealthKind::Exhausted;
        ProfileEntry dead_b1; dead_b1.id = "p_b_ex"; dead_b1.fusion_role = SubscriptionFusionRole::Backup; dead_b1.health.kind = ProfileHealthKind::Exhausted;
        ProfileEntry dead_b2; dead_b2.id = "p_b_url"; dead_b2.fusion_role = SubscriptionFusionRole::Backup; dead_b2.health.kind = ProfileHealthKind::UrlInvalid;
        ProfileEntry excl; excl.id = "p_excl"; excl.fusion_role = SubscriptionFusionRole::Excluded; excl.health.kind = ProfileHealthKind::Healthy;
        ProfileEntry ok_pri; ok_pri.id = "p_pri_ok"; ok_pri.fusion_role = SubscriptionFusionRole::Primary; ok_pri.health.kind = ProfileHealthKind::Healthy;
        ProfileEntry ok_bak; ok_bak.id = "p_bak_ok"; ok_bak.fusion_role = SubscriptionFusionRole::Backup; ok_bak.health.kind = ProfileHealthKind::Healthy;

        std::array<ProfileEntry, 6> mix = {cur, dead_b1, dead_b2, excl, ok_pri, ok_bak};
        EXPECT_EQ(select_healthy_backup_profile_id(mix, "p_cur").value_or(""), "p_bak_ok");

        std::array<ProfileEntry, 5> no_bak = {cur, dead_b1, dead_b2, excl, ok_pri};
        EXPECT_EQ(select_healthy_backup_profile_id(no_bak, "p_cur").value_or(""), "p_pri_ok");

        std::array<ProfileEntry, 4> none_ok = {cur, dead_b1, dead_b2, excl};
        EXPECT_TRUE(!select_healthy_backup_profile_id(none_ok, "p_cur").has_value());
    }

    // 2. Live ephemeral loopback HTTP server testing HEAD / 405->GET / 404 / 401 / 403 / HTML / URL recovery!
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    bind(listen_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    int len = sizeof(addr);
    getsockname(listen_sock, reinterpret_cast<sockaddr*>(&addr), &len);
    const uint16_t port = ntohs(addr.sin_port);
    listen(listen_sock, 16);

    std::atomic<bool> stop_srv{false};
    std::thread server([&]() {
        DWORD tv = 150;
        setsockopt(listen_sock, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&tv), sizeof(tv));
        while (!stop_srv.load(std::memory_order_acquire)) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(listen_sock, &rfds);
            timeval to{0, 100000};
            if (select(0, &rfds, nullptr, nullptr, &to) <= 0) continue;
            SOCKET c = accept(listen_sock, nullptr, nullptr);
            if (c == INVALID_SOCKET) continue;
            std::string raw;
            char buf[4096];
            while (raw.find("\r\n\r\n") == std::string::npos) {
                const int n = recv(c, buf, sizeof(buf), 0);
                if (n <= 0) break;
                raw.append(buf, static_cast<size_t>(n));
            }
            const auto sp1 = raw.find(' ');
            const auto sp2 = (sp1 != std::string::npos) ? raw.find(' ', sp1 + 1) : std::string::npos;
            const std::string method = (sp1 != std::string::npos) ? raw.substr(0, sp1) : "";
            const std::string path = (sp2 != std::string::npos) ? raw.substr(sp1 + 1, sp2 - sp1 - 1) : "";

            std::string resp;
            if (path == "/head-ok") {
                resp = std::format(
                    "HTTP/1.1 200 OK\r\n"
                    "Subscription-Userinfo: upload=1073741824; download=2147483648; total=107374182400; expire={}\r\n"
                    "Content-Length: 0\r\nConnection: close\r\n\r\n",
                    now + 86400 * 10);
            } else if (path == "/head-exhausted") {
                resp = std::format(
                    "HTTP/1.1 200 OK\r\n"
                    "Subscription-Userinfo: upload=53687091200; download=53687091200; total=107374182400; expire={}\r\n"
                    "Content-Length: 0\r\nConnection: close\r\n\r\n",
                    now + 86400 * 10);
            } else if (path == "/head-405-fake-zero") {
                if (method == "HEAD") {
                    resp = "HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                } else {
                    const std::string body =
                        "proxies:\n  - name: \"剩余流量：0 B\"\n    type: ss\n    server: 127.0.0.1\n    port: 1\nrules:\n  - MATCH,DIRECT\n";
                    resp = std::format("HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", body.size(), body);
                }
            } else if (path == "/err-404") {
                resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (path == "/err-401") {
                resp = "HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (path == "/err-403-expired") {
                const std::string body = "Subscription expired";
                resp = (method == "HEAD")
                           ? std::format("HTTP/1.1 403 Forbidden\r\nContent-Length: {}\r\nConnection: close\r\n\r\n", body.size())
                           : std::format("HTTP/1.1 403 Forbidden\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", body.size(), body);
            } else if (path == "/html-parked") {
                if (method == "HEAD") {
                    resp = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                } else {
                    const std::string html = "<html><body>Login / Domain Parked</body></html>";
                    resp = std::format("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}", html.size(), html);
                }
            } else if (path == "/recovered-sub") {
                const std::string body =
                    "proxies:\n  - name: \"JP-01\"\n    type: ss\n    server: 203.0.113.10\n    port: 443\n    cipher: aes-256-gcm\n    password: p\nrules:\n  - MATCH,DIRECT\n";
                resp = std::format(
                    "HTTP/1.1 200 OK\r\n"
                    "Subscription-Userinfo: upload=0; download=1048576; total=107374182400; expire={}\r\n"
                    "Content-Length: {}\r\nConnection: close\r\n\r\n{}",
                    now + 86400 * 30, body.size(), body);
            }
            send(c, resp.data(), static_cast<int>(resp.size()), 0);
            closesocket(c);
        }
        closesocket(listen_sock);
    });
    struct QuotaJoinGuard {
        std::atomic<bool>& stop;
        std::thread& t;
        ~QuotaJoinGuard() {
            stop.store(true, std::memory_order_release);
            if (t.joinable()) t.join();
        }
    } quota_guard{stop_srv, server};

    auto check_path = [&](std::string_view p) {
        ProfileEntry pe;
        pe.id = "p_test";
        pe.url = std::format("http://127.0.0.1:{}{}", port, p);
        return refresh_profile_quota_authoritative(pe, std::nullopt, 2500);
    };

    auto r_ok = check_path("/head-ok");
    EXPECT_TRUE(r_ok.has_value() && r_ok->health.kind == ProfileHealthKind::Healthy);
    EXPECT_TRUE(r_ok->userinfo.has_value() && r_ok->userinfo->total == 100 * gib);

    auto r_ex = check_path("/head-exhausted");
    EXPECT_TRUE(r_ex.has_value() && r_ex->health.kind == ProfileHealthKind::Exhausted);

    auto r_fake = check_path("/head-405-fake-zero");
    EXPECT_TRUE(r_fake.has_value() && r_fake->health.kind == ProfileHealthKind::Exhausted);

    auto r_404 = check_path("/err-404");
    EXPECT_TRUE(r_404.has_value() && r_404->health.kind == ProfileHealthKind::UrlInvalid && r_404->health.is_url_dead());

    auto r_401 = check_path("/err-401");
    EXPECT_TRUE(r_401.has_value() && r_401->health.kind == ProfileHealthKind::UrlInvalid && r_401->http_auth_rejected);

    auto r_403_exp = check_path("/err-403-expired");
    EXPECT_TRUE(r_403_exp.has_value() && r_403_exp->health.kind == ProfileHealthKind::Expired);

    auto r_html = check_path("/html-parked");
    EXPECT_TRUE(r_html.has_value() && r_html->health.kind == ProfileHealthKind::UrlInvalid);

    // 3. Verify updating a dead URL via update_profile_meta + update_remote_profile clears UrlInvalid & preserves id + SubscriptionFusionRole!
    TempDir dir("url_recover");
    ProfileStore store(dir.path);
    auto saved = store.save_profile(
        "p_keep_id", "MyBackup", std::format("http://127.0.0.1:{}/err-404", port),
        generate_minimal_fallback_yaml(), std::nullopt, 24);
    EXPECT_TRUE(saved.has_value());
    // Persist Backup role + UrlInvalid health on disk
    {
        auto list = store.list();
        EXPECT_TRUE(list.has_value() && list->size() == 1);
        (*list)[0].fusion_role = SubscriptionFusionRole::Backup;
        (*list)[0].health = ProfileHealthStatus{ProfileHealthKind::UrlInvalid, "地址失效", "Invalid URL", now};
        json::Value arr = json::Value::array();
        arr.push_back(json::to_json((*list)[0]));
        EXPECT_TRUE(write_atomic_string(store.index_path(), json::Value::object({{"profiles", std::move(arr)}}).dump(2)).has_value());
    }

    auto meta_upd = store.update_profile_meta("p_keep_id", "MyBackup", std::format("http://127.0.0.1:{}/recovered-sub", port), 12);
    EXPECT_TRUE(meta_upd.has_value());
    AppSettings settings;
    auto rec = update_remote_profile(store, "p_keep_id", std::nullopt, settings);
    EXPECT_TRUE(rec.has_value());
    EXPECT_EQ(rec->id, "p_keep_id");
    EXPECT_EQ(rec->fusion_role, SubscriptionFusionRole::Backup);
    EXPECT_EQ(rec->health.kind, ProfileHealthKind::Healthy);
    ++g_passed;
}

void test_v4_webdav_sync_end_to_end_and_security() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    // 1. Security policy: reject plaintext http:// on public internet; allow https:// and private LAN http://
    EXPECT_TRUE(!is_https_or_private_lan_url("http://example.com/dav/cclash/"));
    EXPECT_TRUE(is_https_or_private_lan_url("https://dav.jianguoyun.com/dav/cclash/"));
    EXPECT_TRUE(is_https_or_private_lan_url("http://127.0.0.1:8080/dav/cclash/"));
    EXPECT_TRUE(is_https_or_private_lan_url("http://192.168.1.10:5005/dav/"));
    EXPECT_TRUE(is_https_or_private_lan_url("http://100.64.0.5:5005/dav/"));
    EXPECT_TRUE(is_https_or_private_lan_url("http://nas.local/dav/"));

    WebDavConfig bad_cfg;
    bad_cfg.url = "http://example.com/dav/cclash/";
    bad_cfg.username = "user";
    EXPECT_TRUE(!webdav_test_connection(bad_cfg, "secret").has_value());

    // 2. Ephemeral loopback WebDAV server (PROPFIND / MKCOL / PUT / GET)
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);
    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    bind(listen_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr));
    int len = sizeof(addr);
    getsockname(listen_sock, reinterpret_cast<sockaddr*>(&addr), &len);
    const uint16_t port = ntohs(addr.sin_port);
    listen(listen_sock, 16);

    const std::string expected_auth = make_basic_auth_header("davuser", "super-secret-dav-pass");
    std::mutex srv_mtx;
    ankerl::unordered_dense::map<std::string, std::string> dav_files;
    bool col_created = false;
    std::atomic<bool> stop_srv{false};

    std::thread server([&]() {
        while (!stop_srv.load(std::memory_order_acquire)) {
            fd_set rfds;
            FD_ZERO(&rfds);
            FD_SET(listen_sock, &rfds);
            timeval to{0, 100000};
            if (select(0, &rfds, nullptr, nullptr, &to) <= 0) continue;
            SOCKET c = accept(listen_sock, nullptr, nullptr);
            if (c == INVALID_SOCKET) continue;

            std::string raw;
            char buf[8192];
            size_t hdr_end = std::string::npos;
            while (hdr_end == std::string::npos) {
                const int n = recv(c, buf, sizeof(buf), 0);
                if (n <= 0) break;
                raw.append(buf, static_cast<size_t>(n));
                hdr_end = raw.find("\r\n\r\n");
            }
            if (hdr_end == std::string::npos) {
                closesocket(c);
                continue;
            }
            const std::string head = raw.substr(0, hdr_end);
            size_t content_len = 0;
            if (const auto cl_pos = head.find("Content-Length:"); cl_pos != std::string::npos) {
                try {
                    content_len = std::stoull(head.substr(cl_pos + 15));
                } catch (...) {
                }
            }
            std::string body = raw.substr(hdr_end + 4);
            while (body.size() < content_len) {
                const int n = recv(c, buf, sizeof(buf), 0);
                if (n <= 0) break;
                body.append(buf, static_cast<size_t>(n));
            }
            if (body.size() > content_len) body.resize(content_len);

            const auto sp1 = head.find(' ');
            const auto sp2 = head.find(' ', sp1 + 1);
            const std::string method = head.substr(0, sp1);
            const std::string path = head.substr(sp1 + 1, sp2 - sp1 - 1);

            std::string resp;
            if (head.find(expected_auth) == std::string::npos) {
                resp = "HTTP/1.1 401 Unauthorized\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (method == "PROPFIND") {
                std::lock_guard<std::mutex> lk(srv_mtx);
                resp = col_created
                           ? "HTTP/1.1 207 Multi-Status\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                           : "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (method == "MKCOL") {
                std::lock_guard<std::mutex> lk(srv_mtx);
                const bool existed = col_created;
                col_created = true;
                resp = existed
                           ? "HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n"
                           : "HTTP/1.1 201 Created\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (method == "PUT") {
                std::lock_guard<std::mutex> lk(srv_mtx);
                dav_files[path] = body;
                resp = "HTTP/1.1 201 Created\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (method == "GET") {
                std::lock_guard<std::mutex> lk(srv_mtx);
                const auto it = dav_files.find(path);
                if (it == dav_files.end()) {
                    resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                } else {
                    resp = std::format("HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n{}",
                                       it->second.size(), it->second);
                }
            }
            send(c, resp.data(), static_cast<int>(resp.size()), 0);
            closesocket(c);
        }
        closesocket(listen_sock);
    });
    struct DavJoinGuard {
        std::atomic<bool>& stop;
        std::thread& t;
        ~DavJoinGuard() {
            stop.store(true, std::memory_order_release);
            if (t.joinable()) t.join();
        }
    } dav_guard{stop_srv, server};

    // Device A setup
    TempDir dev_a("webdav_dev_a");
    ProfileStore store_a(dev_a.path);
    const std::string sample_yaml =
        "proxies:\n  - name: \"US-01\"\n    type: ss\n    server: 203.0.113.10\n    port: 443\n    cipher: aes-256-gcm\n    password: p\n"
        "proxy-groups:\n  - name: \"PROXY\"\n    type: select\n    proxies: [US-01, DIRECT]\n"
        "rules:\n  - MATCH,PROXY\n";
    auto p_a = store_a.save_profile("p_sync_1", "Nebula", "https://sub.example/a", sample_yaml, std::nullopt, 12);
    EXPECT_TRUE(p_a.has_value());

    auto enc_pw = dpapi_protect_to_base64("super-secret-dav-pass");
    EXPECT_TRUE(enc_pw.has_value());

    AppSettings st_a;
    st_a.active_profile_id = p_a->id;
    st_a.core_path = std::filesystem::path(L"C:\\DeviceA\\mihomo.exe");
    st_a.autostart = false;
    st_a.tun_enabled = false;
    st_a.mixed_port = 7897;
    st_a.custom_rules = {CustomRule{"DOMAIN-SUFFIX", "synced.example.com", "DIRECT", true}};
    st_a.localize_terms = false;
    st_a.auto_update_subscriptions = true;
    st_a.subscription_update_interval_hours = 6;
    st_a.auto_failover_backup = true;
    st_a.webdav.enabled = true;
    st_a.webdav.url = std::format("http://127.0.0.1:{}/dav/cclash/", port);
    st_a.webdav.username = "davuser";
    st_a.webdav.password_encrypted = *enc_pw;
    EXPECT_TRUE(save_settings(dev_a.path, st_a).has_value());

    // Test connection + push
    EXPECT_TRUE(webdav_test_connection(st_a.webdav, "super-secret-dav-pass").has_value());
    auto pushed = webdav_push(dev_a.path, st_a);
    EXPECT_TRUE(pushed.has_value());
    EXPECT_EQ(pushed->profile_count, 1U);
    EXPECT_EQ(pushed->bundle_sha256.size(), 64U);

    // Security audit on uploaded ZIP bytes: ZERO credential or machine-local path leakage!
    {
        std::lock_guard<std::mutex> lk(srv_mtx);
        const auto it = dav_files.find("/dav/cclash/cclash-sync-v1.zip");
        EXPECT_TRUE(it != dav_files.end());
        auto extracted = cbase::extract_zip_bytes_to_map(std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(it->second.data()), it->second.size()));
        EXPECT_TRUE(extracted.has_value());
        const auto sit = extracted->find("portable_settings.json");
        EXPECT_TRUE(sit != extracted->end());
        const std::string ps(reinterpret_cast<const char*>(sit->second.data()), sit->second.size());
        EXPECT_TRUE(ps.find("super-secret-dav-pass") == std::string::npos);
        EXPECT_TRUE(ps.find(*enc_pw) == std::string::npos);
        EXPECT_TRUE(ps.find("webdav") == std::string::npos);
        EXPECT_TRUE(ps.find("DeviceA") == std::string::npos);
    }

    // Peek remote metadata
    auto peeked = webdav_peek_remote_meta(st_a.webdav);
    EXPECT_TRUE(peeked.has_value() && peeked->has_value());
    EXPECT_EQ((*peeked)->bundle_sha256, pushed->bundle_sha256);

    // Device B pull: preserves Device B's own core_path, tun_enabled, autostart, mixed_port, and creates pre-webdav-pull.zip!
    TempDir dev_b("webdav_dev_b");
    AppSettings st_b;
    st_b.core_path = std::filesystem::path(L"D:\\DeviceB\\mihomo.exe");
    st_b.autostart = true;
    st_b.tun_enabled = true;
    st_b.mixed_port = 7899;
    st_b.webdav = st_a.webdav;
    EXPECT_TRUE(save_settings(dev_b.path, st_b).has_value());

    std::optional<std::filesystem::path> core_opt;
    if (auto core = discover_existing_core(dev_b.path)) {
        core_opt = core->path;
    }
    auto pulled = webdav_pull(dev_b.path, st_b, core_opt);
    EXPECT_TRUE(pulled.has_value());
    EXPECT_TRUE(std::filesystem::is_regular_file(pulled->local_backup_zip));
    EXPECT_EQ(pulled->merged_settings.active_profile_id.value_or(""), "p_sync_1");
    EXPECT_EQ(pulled->merged_settings.custom_rules.size(), 1U);
    EXPECT_EQ(pulled->merged_settings.custom_rules[0].payload, "synced.example.com");
    EXPECT_EQ(pulled->merged_settings.localize_terms, false);
    EXPECT_EQ(pulled->merged_settings.auto_update_subscriptions, true);
    EXPECT_EQ(pulled->merged_settings.subscription_update_interval_hours, 6U);
    EXPECT_EQ(pulled->merged_settings.auto_failover_backup, true);
    // Machine-local fields strictly preserved on Device B!
    EXPECT_EQ(pulled->merged_settings.core_path.value_or(L""), std::filesystem::path(L"D:\\DeviceB\\mihomo.exe"));
    EXPECT_EQ(pulled->merged_settings.autostart, true);
    EXPECT_EQ(pulled->merged_settings.tun_enabled, true);
    EXPECT_EQ(pulled->merged_settings.mixed_port, 7899);
    EXPECT_EQ(pulled->merged_settings.webdav.last_synced_sha256, pushed->bundle_sha256);

    ProfileStore store_b(dev_b.path);
    auto b_list = store_b.list();
    EXPECT_TRUE(b_list.has_value() && b_list->size() == 1 && (*b_list)[0].name == "Nebula");
    EXPECT_TRUE(store_b.read_yaml("p_sync_1").has_value());
    ++g_passed;
}

void benchmark_yyjson_connections_and_unordered_dense() {
    using namespace cclash::infra::json;
    // Synthesize a realistic 500-connection Mihomo /connections JSON snapshot
    std::string payload = R"({"downloadTotal":9876543210,"uploadTotal":1234567890,"connections":[)";
    constexpr int kConnCount = 500;
    for (int i = 0; i < kConnCount; ++i) {
        if (i > 0) payload.push_back(',');
        payload += std::format(
            R"({{"id":"conn-{:04d}","metadata":{{"network":"tcp","type":"HTTP","host":"api{}.github.com","destinationIP":"140.82.112.{}","destinationPort":"443","process":"chrome.exe","processPath":"C:\\Program Files\\Google\\Chrome\\chrome.exe"}},"upload":{},"download":{},"start":"2026-12-26T12:00:00Z","chains":["HK-IPLC-{:02d}","PROXY"],"rule":"GEOSITE","rulePayload":"github"}})",
            i, i % 32, (i % 250) + 1, 1024ULL * (i + 1), 8192ULL * (i + 1), i % 20);
    }
    payload += "]}";

    // Warm-up + correctness check
    auto first = parse_connections_json(payload);
    EXPECT_TRUE(first.has_value());
    EXPECT_EQ(first->connections.size(), static_cast<size_t>(kConnCount));

    constexpr int kIterations = 200;
    const auto t0 = std::chrono::steady_clock::now();
    size_t sink = 0;
    for (int it = 0; it < kIterations; ++it) {
        auto snap = parse_connections_json(payload);
        if (!snap) {
            EXPECT_TRUE(false);
            return;
        }
        ankerl::unordered_dense::map<std::string_view, uint64_t> by_chain;
        by_chain.reserve(32);
        for (const auto& c : snap->connections) {
            const std::string_view key = c.chains.empty() ? std::string_view("DIRECT") : std::string_view(c.chains.front());
            by_chain[key] += c.download;
        }
        sink += by_chain.size();
    }
    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                std::chrono::steady_clock::now() - t0)
                                .count();
    const double us_per_snap = static_cast<double>(elapsed_us) / static_cast<double>(kIterations);
    const double total_mb = (static_cast<double>(payload.size()) * kIterations) / (1024.0 * 1024.0);
    const double mb_per_sec = (elapsed_us > 0) ? (total_mb / (static_cast<double>(elapsed_us) / 1e6)) : 0.0;

    std::cout << std::format(
        "[BENCH] parse_connections_json + unordered_dense (500 conns, {:.1f} KB): {:.1f} us/snapshot, {:.1f} MB/s (groups={})\n",
        static_cast<double>(payload.size()) / 1024.0, us_per_snap, mb_per_sec, sink / kIterations);
    EXPECT_TRUE(sink > 0);
    ++g_passed;
}

void test_onboarding_completed_upgrade_compat() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    // 1. Brand-new data_dir with no settings.json -> onboarding_completed == false (triggers OOBE)
    TempDir fresh_dir("onboarding_fresh");
    const AppSettings fresh_st = load_settings(fresh_dir.path);
    EXPECT_TRUE(!fresh_st.onboarding_completed);

    // 2. Existing settings.json without onboarding_completed key (legacy upgrade) -> onboarding_completed == true
    TempDir upgrade_dir("onboarding_upgrade");
    EXPECT_TRUE(write_atomic_string(
        upgrade_dir.path / L"settings.json",
        R"({"mixed_port": 7897, "mode": "rule"})").has_value());
    const AppSettings upgraded_st = load_settings(upgrade_dir.path);
    EXPECT_TRUE(upgraded_st.onboarding_completed);

    // 3. Explicit saved onboarding_completed == false persists as false
    AppSettings saved_false;
    saved_false.onboarding_completed = false;
    EXPECT_TRUE(save_settings(fresh_dir.path, saved_false).has_value());
    EXPECT_TRUE(!load_settings(fresh_dir.path).onboarding_completed);

    // 4. Explicit saved onboarding_completed == true persists as true
    saved_false.onboarding_completed = true;
    EXPECT_TRUE(save_settings(fresh_dir.path, saved_false).has_value());
    EXPECT_TRUE(load_settings(fresh_dir.path).onboarding_completed);
    ++g_passed;
}

void test_v39_external_clash_importer_all_5_schemas_and_dedup() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    const std::string valid_yaml_2 =
        "proxies:\n"
        "  - name: \"HK-01\"\n    type: ss\n    server: 203.0.113.1\n    port: 443\n    cipher: aes-256-gcm\n    password: p\n"
        "  - name: \"JP-01\"\n    type: ss\n    server: 203.0.113.2\n    port: 443\n    cipher: aes-256-gcm\n    password: p\n"
        "proxy-groups:\n  - name: PROXY\n    type: select\n    proxies: [HK-01, JP-01]\n"
        "rules:\n  - MATCH,PROXY\n";
    const std::string valid_yaml_1 =
        "proxies:\n"
        "  - name: \"US-01\"\n    type: ss\n    server: 203.0.113.3\n    port: 443\n    cipher: aes-256-gcm\n    password: p\n"
        "proxy-groups:\n  - name: PROXY\n    type: select\n    proxies: [US-01]\n"
        "rules:\n  - MATCH,PROXY\n";

    std::vector<ProfileEntry> existing;
    {
        ProfileEntry e1;
        e1.id = "ex1";
        e1.name = "Existing Sub";
        e1.url = "https://Sub.Example.COM/verge/";
        e1.node_count = 2;
        existing.push_back(e1);

        ProfileEntry e2;
        e2.id = "ex2";
        e2.name = "LocalDup";
        e2.node_count = 1;
        existing.push_back(e2);
    }

    // 1. Clash Verge Rev (`profiles.yaml` + `profiles/`, skips merge/script)
    {
        TempDir d("imp_verge");
        std::error_code ec;
        std::filesystem::create_directories(d.path / L"profiles", ec);
        EXPECT_TRUE(write_atomic_string(d.path / L"profiles" / L"r1.yaml", valid_yaml_2).has_value());
        EXPECT_TRUE(write_atomic_string(d.path / L"profiles" / L"l1.yaml", valid_yaml_1).has_value());
        EXPECT_TRUE(write_atomic_string(d.path / L"profiles" / L"m1.yaml", "prepend-rules: []\n").has_value());
        const std::string idx = R"(
items:
  - uid: r1
    type: remote
    name: Verge Remote
    file: r1.yaml
    url: https://sub.example.com/verge
    extra:
      upload: 100
      download: 200
      total: 1000
      expire: 1900000000
    option:
      update_interval: 720
  - uid: l1
    type: local
    name: LocalDup
    file: l1.yaml
  - uid: m1
    type: merge
    name: MergeSkip
    file: m1.yaml
  - uid: s1
    type: script
    name: ScriptSkip
    file: s1.js
)";
        EXPECT_TRUE(write_atomic_string(d.path / L"profiles.yaml", idx).has_value());
        auto found = scan_external_clash_directory(d.path, existing, "Clash Verge Rev");
        EXPECT_EQ(found.size(), 2U);
        EXPECT_EQ(found[0].source_app, "Clash Verge Rev");
        EXPECT_EQ(found[0].name, "Verge Remote");
        EXPECT_EQ(found[0].node_count, 2U);
        EXPECT_EQ(found[0].update_interval_hours, 12U);
        EXPECT_TRUE(found[0].userinfo.has_value() && found[0].userinfo->total == 1000ULL);
        EXPECT_TRUE(found[0].already_exists); // normalized URL match!
        EXPECT_EQ(found[1].name, "LocalDup");
        EXPECT_TRUE(found[1].already_exists); // local name + node_count match!
    }

    // 2. Clash Nyanpasu (`profiles.yaml` + `profiles/`)
    {
        TempDir d("imp_nyan");
        std::error_code ec;
        std::filesystem::create_directories(d.path / L"profiles", ec);
        EXPECT_TRUE(write_atomic_string(d.path / L"profiles" / L"n1.yaml", valid_yaml_1).has_value());
        EXPECT_TRUE(write_atomic_string(
            d.path / L"profiles.yaml",
            "items:\n  - uid: n1\n    type: remote\n    name: Nyan Sub\n    url: https://nyan.example/sub\n").has_value());
        auto found = scan_external_clash_directory(d.path, existing, "Clash Nyanpasu");
        EXPECT_EQ(found.size(), 1U);
        EXPECT_EQ(found[0].source_app, "Clash Nyanpasu");
        EXPECT_EQ(found[0].name, "Nyan Sub");
        EXPECT_TRUE(!found[0].already_exists);
    }

    // 3. Mihomo Party (`profile.yaml` + `profiles/<id>.yaml`)
    {
        TempDir d("imp_party");
        std::error_code ec;
        std::filesystem::create_directories(d.path / L"profiles", ec);
        EXPECT_TRUE(write_atomic_string(d.path / L"profiles" / L"mp1.yaml", valid_yaml_2).has_value());
        EXPECT_TRUE(write_atomic_string(
            d.path / L"profile.yaml",
            "items:\n  - id: mp1\n    type: remote\n    name: Party Pro\n    url: https://party.example/sub\n    extra:\n      upload: 10\n      download: 20\n      total: 500\n").has_value());
        auto found = scan_external_clash_directory(d.path, existing, "Mihomo Party");
        EXPECT_EQ(found.size(), 1U);
        EXPECT_EQ(found[0].source_app, "Mihomo Party");
        EXPECT_EQ(found[0].name, "Party Pro");
        EXPECT_EQ(found[0].node_count, 2U);
        EXPECT_TRUE(found[0].userinfo.has_value() && found[0].userinfo->total == 500ULL);
    }

    // 4. FlClash (`config.json` + `profiles/<id>.yaml`)
    {
        TempDir d("imp_flclash");
        std::error_code ec;
        std::filesystem::create_directories(d.path / L"profiles", ec);
        EXPECT_TRUE(write_atomic_string(d.path / L"profiles" / L"fc1.yaml", valid_yaml_1).has_value());
        EXPECT_TRUE(write_atomic_string(
            d.path / L"config.json",
            R"({"profiles":[{"id":"fc1","label":"FlClash Sub","url":"https://fl.example/sub","subscriptionInfo":{"upload":5,"download":15,"total":200,"expire":1900000000}}]})").has_value());
        auto found = scan_external_clash_directory(d.path, existing, "FlClash");
        EXPECT_EQ(found.size(), 1U);
        EXPECT_EQ(found[0].source_app, "FlClash");
        EXPECT_EQ(found[0].name, "FlClash Sub");
        EXPECT_EQ(found[0].url.value_or(""), "https://fl.example/sub");
        EXPECT_TRUE(found[0].userinfo.has_value() && found[0].userinfo->total == 200ULL);
    }

    // 5. Clash for Windows (`list.yml` + `<time>` file)
    {
        TempDir d("imp_cfw");
        EXPECT_TRUE(write_atomic_string(d.path / L"1700000001.yml", valid_yaml_2).has_value());
        EXPECT_TRUE(write_atomic_string(
            d.path / L"list.yml",
            "files:\n  - time: 1700000001.yml\n    name: CFW Classic\n    url: https://cfw.example/sub\n    selected: []\n").has_value());
        auto found = scan_external_clash_directory(d.path, existing, "Clash for Windows");
        EXPECT_EQ(found.size(), 1U);
        EXPECT_EQ(found[0].source_app, "Clash for Windows");
        EXPECT_EQ(found[0].name, "CFW Classic");
        EXPECT_EQ(found[0].node_count, 2U);
    }

    // 6. Generic custom folder fallback (skips config.yaml & 0-node yaml)
    {
        TempDir d("imp_generic");
        EXPECT_TRUE(write_atomic_string(d.path / L"config.yaml", valid_yaml_1).has_value());
        EXPECT_TRUE(write_atomic_string(d.path / L"empty.yaml", "proxies: []\n").has_value());
        EXPECT_TRUE(write_atomic_string(d.path / L"my_airport.yaml", valid_yaml_2).has_value());
        auto found = scan_external_clash_directory(d.path, existing);
        EXPECT_EQ(found.size(), 1U);
        EXPECT_EQ(found[0].source_app, "Custom Folder");
        EXPECT_EQ(found[0].name, "my_airport");
        EXPECT_EQ(found[0].node_count, 2U);
    }

    // 7. v0.1.1: CFW `subInfo` expiry detection + Verge `current` priority + stale-client default deselection
    {
        TempDir d_verge("imp_v011_verge");
        std::error_code ec;
        std::filesystem::create_directories(d_verge.path / L"profiles", ec);
        EXPECT_TRUE(write_atomic_string(d_verge.path / L"profiles" / L"loc0.yaml", valid_yaml_1).has_value());
        EXPECT_TRUE(write_atomic_string(d_verge.path / L"profiles" / L"rem1.yaml", valid_yaml_2).has_value());
        const std::string verge_idx = R"(
current: rem1
items:
  - uid: loc0
    type: local
    name: Local Scratch
    file: loc0.yaml
    updated: 1790000000
  - uid: rem1
    type: remote
    name: Active Remote Sub
    file: rem1.yaml
    url: https://active.example.com/sub
    updated: 1790000100
    extra:
      upload: 100
      download: 200
      total: 10000
      expire: 2100000000
)";
        EXPECT_TRUE(write_atomic_string(d_verge.path / L"profiles.yaml", verge_idx).has_value());
        auto verge_found = scan_external_clash_directory(d_verge.path, {}, "Clash Verge Rev");
        EXPECT_EQ(verge_found.size(), 2U);
        EXPECT_EQ(verge_found[0].name, "Active Remote Sub"); // `current: rem1` sorted first!
        EXPECT_TRUE(verge_found[0].is_active_in_source);
        EXPECT_TRUE(!verge_found[0].is_unusable());
        EXPECT_TRUE(!verge_found[1].is_active_in_source);

        TempDir d_cfw("imp_v011_cfw");
        EXPECT_TRUE(write_atomic_string(d_cfw.path / L"1650000000.yml", valid_yaml_2).has_value());
        EXPECT_TRUE(write_atomic_string(d_cfw.path / L"1650000100.yml", valid_yaml_1).has_value());
        const std::string cfw_idx = R"(
index: 1650000000.yml
files:
  - time: 1650000000.yml
    name: Old Expired CFW
    url: https://old-expired.example.com/sub
    subInfo:
      upload: 50
      download: 150
      total: 5000
      expire: 1660000000
  - time: 1650000100.yml
    name: Old Stale CFW
    url: https://old-stale.example.com/sub
)";
        EXPECT_TRUE(write_atomic_string(d_cfw.path / L"list.yml", cfw_idx).has_value());
        auto cfw_found = scan_external_clash_directory(d_cfw.path, {}, "Clash for Windows");
        EXPECT_EQ(cfw_found.size(), 2U);
        // Healthy Old Stale CFW sorted ahead of expired Old Expired CFW
        EXPECT_EQ(cfw_found[0].name, "Old Stale CFW");
        EXPECT_TRUE(!cfw_found[0].is_expired);
        EXPECT_EQ(cfw_found[1].name, "Old Expired CFW");
        EXPECT_TRUE(cfw_found[1].userinfo.has_value() && cfw_found[1].userinfo->expire_unix == 1660000000LL);
        EXPECT_TRUE(cfw_found[1].is_expired);
        EXPECT_TRUE(cfw_found[1].is_unusable());
        EXPECT_TRUE(cfw_found[1].is_active_in_source);

        // Combine Verge (fresh 1790000100) + CFW (stale 1650000100 >30d older, plus expired)
        std::vector<DiscoveredExternalProfile> combined = verge_found;
        combined.insert(combined.end(), cfw_found.begin(), cfw_found.end());
        const auto defaults = compute_default_external_selection(combined);
        EXPECT_EQ(defaults.size(), 4U);
        EXPECT_TRUE(defaults[0]);  // Fresh healthy Verge Active Remote Sub -> selected
        EXPECT_TRUE(defaults[1]);  // Fresh healthy Verge Local Scratch -> selected
        EXPECT_TRUE(!defaults[2]); // Stale CFW (>30d older than freshest client) -> deselected
        EXPECT_TRUE(!defaults[3]); // Expired CFW -> deselected
    }
    ++g_passed;
}

void test_v39_dns_prober_wire_codec_strategy_and_yaml_synth() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    // 1. Wire-format DNS A-record query builder & response parser
    const auto query = build_dns_a_query_packet("example.com", 0xABCD);
    EXPECT_TRUE(query.size() > 16);
    EXPECT_EQ(query[0], 0xAB);
    EXPECT_EQ(query[1], 0xCD);
    EXPECT_EQ(query[5], 0x01); // QDCOUNT = 1

    // Craft a realistic DNS response with compression pointer 0xC0 0x0C and A answer 93.184.216.34
    std::vector<uint8_t> reply = query;
    reply[2] = 0x81; // QR=1, RD=1
    reply[3] = 0x80; // RA=1, RCODE=0
    reply[7] = 0x01; // ANCOUNT=1
    const std::array<uint8_t, 16> answer = {
        0xC0, 0x0C,       // NAME pointer to offset 12
        0x00, 0x01,       // TYPE A
        0x00, 0x01,       // CLASS IN
        0x00, 0x00, 0x00, 0x3C, // TTL 60
        0x00, 0x04,       // RDLENGTH 4
        93, 184, 216, 34, // RDATA 93.184.216.34
    };
    reply.insert(reply.end(), answer.begin(), answer.end());

    auto parsed = parse_dns_a_response_packet(reply);
    EXPECT_TRUE(parsed.has_value());
    EXPECT_EQ(parsed->txid, 0xABCD);
    EXPECT_EQ(parsed->rcode, 0);
    EXPECT_EQ(parsed->ipv4_answers.size(), 1U);
    EXPECT_EQ(parsed->ipv4_answers[0], "93.184.216.34");
    EXPECT_TRUE(!is_polluted_overseas_ipv4("93.184.216.34"));
    EXPECT_TRUE(is_polluted_overseas_ipv4("127.0.0.1"));
    EXPECT_TRUE(is_polluted_overseas_ipv4("198.18.0.1"));
    EXPECT_TRUE(is_polluted_overseas_ipv4("203.98.7.65"));
    EXPECT_TRUE(is_polluted_overseas_ipv4("243.185.187.39"));

    // 2. apply_dns_strategy_selection: SmartConcurrent (top 2), FastestSingle (top 1), Manual (preserve), anti-pollution
    const std::vector<DnsProbeResult> results = {
        {"alidns", true, false, 35, "110.242.68.66", ""},
        {"dnspod", true, false, 18, "110.242.68.66", ""},
        {"volc", true, false, 12, "110.242.68.66", ""},
        {"ali_udp", false, false, 0, "", "timeout"},
        {"114_udp", true, false, 50, "110.242.68.66", ""},
        {"cloudflare", true, true, 5, "203.98.7.65", ""}, // fast but POLLUTED -> MUST be excluded!
        {"google", true, false, 60, "93.184.216.34", ""},
        {"adguard", true, false, 40, "93.184.216.34", ""},
        {"quad9", true, false, 25, "93.184.216.34", ""},
        {"opendns", false, false, 0, "", "timeout"},
    };

    DnsConfig cfg;
    cfg.strategy = DnsRoutingStrategy::SmartConcurrent;
    apply_dns_strategy_selection(cfg, results);
    auto is_enabled = [](const std::vector<DnsUpstreamEntry>& pool, std::string_view id) {
        for (const auto& u : pool) if (u.id == id) return u.enabled;
        return false;
    };
    // Domestic top-2: volc (12ms), dnspod (18ms)
    EXPECT_TRUE(is_enabled(cfg.domestic_upstreams, "volc"));
    EXPECT_TRUE(is_enabled(cfg.domestic_upstreams, "dnspod"));
    EXPECT_TRUE(!is_enabled(cfg.domestic_upstreams, "alidns"));
    // Overseas top-2 non-polluted: quad9 (25ms), adguard (40ms); polluted cloudflare (5ms) MUST be disabled!
    EXPECT_TRUE(!is_enabled(cfg.overseas_upstreams, "cloudflare"));
    EXPECT_TRUE(is_enabled(cfg.overseas_upstreams, "quad9"));
    EXPECT_TRUE(is_enabled(cfg.overseas_upstreams, "adguard"));
    EXPECT_TRUE(!is_enabled(cfg.overseas_upstreams, "google"));

    cfg.strategy = DnsRoutingStrategy::FastestSingle;
    apply_dns_strategy_selection(cfg, results);
    EXPECT_TRUE(is_enabled(cfg.domestic_upstreams, "volc"));
    EXPECT_TRUE(!is_enabled(cfg.domestic_upstreams, "dnspod"));
    EXPECT_TRUE(is_enabled(cfg.overseas_upstreams, "quad9"));
    EXPECT_TRUE(!is_enabled(cfg.overseas_upstreams, "adguard"));

    // Manual preserves exact user flags
    cfg.strategy = DnsRoutingStrategy::Manual;
    cfg.domestic_upstreams[0].enabled = true;
    apply_dns_strategy_selection(cfg, results);
    EXPECT_TRUE(cfg.domestic_upstreams[0].enabled);

    // 3. Full v3.9 yaml_engine synthesis + real mihomo.exe -t check
    const std::string base_yaml = R"(
proxies:
  - name: "JP-01"
    type: ss
    server: 203.0.113.10
    port: 443
    cipher: aes-256-gcm
    password: "pass"
proxy-groups:
  - name: "节点选择"
    type: select
    proxies: [JP-01, DIRECT]
rules:
  - MATCH,节点选择
)";
    AppSettings st;
    st.mixed_port = 7897;
    st.socks_port_enabled = true;
    st.socks_port = 7898;
    st.http_port_enabled = true;
    st.http_port = 7899;
    st.ipv6_enabled = true;
    st.tcp_concurrent = true;
    st.sniffer_enabled = true;
    st.find_process_mode = FindProcessMode::Always;
    st.global_client_fingerprint = "firefox";
    st.tun_enabled = true;
    st.tun_strict_route = false;
    st.tun_mtu = 1500;
    st.core_log_level = LogLevel::Warning;
    st.dns.takeover_enabled = true;
    st.dns.enhanced_mode = DnsEnhancedMode::FakeIp;
    st.dns.respect_rules = true;

    const std::string synth = synthesize_runtime_yaml(base_yaml, st, "127.0.0.1:41239", "sec-v39");
    EXPECT_TRUE(synth.find("socks-port: 7898") != std::string::npos);
    EXPECT_TRUE(synth.find("port: 7899") != std::string::npos);
    EXPECT_TRUE(synth.find("ipv6: true") != std::string::npos);
    EXPECT_TRUE(synth.find("tcp-concurrent: true") != std::string::npos);
    EXPECT_TRUE(synth.find("find-process-mode: always") != std::string::npos);
    EXPECT_TRUE(synth.find("global-client-fingerprint: \"firefox\"") != std::string::npos);
    EXPECT_TRUE(synth.find("log-level: warning") != std::string::npos);
    EXPECT_TRUE(synth.find("sniffer:\n  enable: true") != std::string::npos);
    EXPECT_TRUE(synth.find("  strict-route: false") != std::string::npos);
    EXPECT_TRUE(synth.find("  mtu: 1500") != std::string::npos);
    EXPECT_TRUE(synth.find("respect-rules: true") != std::string::npos);
    EXPECT_TRUE(synth.find("proxy-server-nameserver:") != std::string::npos);
    EXPECT_TRUE(synth.find("https://cloudflare-dns.com/dns-query") != std::string::npos);

    TempDir dir("v39_mihomo_t");
    if (auto core = discover_existing_core(dir.path)) {
        const auto cfg_path = dir.path / L"runtime_v39.yaml";
        EXPECT_TRUE(write_atomic_string(cfg_path, synth).has_value());
        auto chk = KernelSupervisor::test_config(core->path, dir.path, cfg_path);
        if (!chk) std::cerr << "[mihomo -t v39]: " << chk.error() << "\n";
        EXPECT_TRUE(chk.has_value());
    }
    ++g_passed;
}

void test_v39_selective_sync_and_unified_snapshots() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    TempDir dev_src("v39_snap_src");
    ProfileStore store_src(dev_src.path);
    const std::string yaml_a =
        "proxies:\n  - name: \"SG-01\"\n    type: ss\n    server: 203.0.113.5\n    port: 443\n    cipher: aes-256-gcm\n    password: p\n"
        "proxy-groups:\n  - name: PROXY\n    type: select\n    proxies: [SG-01]\n"
        "rules:\n  - MATCH,PROXY\n";
    auto p1 = store_src.save_profile("p_remote_1", "CloudSub", "https://cloud.example/sub", yaml_a, std::nullopt, 12);
    EXPECT_TRUE(p1.has_value());

    AppSettings remote_st;
    remote_st.active_profile_id = p1->id;
    remote_st.custom_rules = {CustomRule{"DOMAIN-SUFFIX", "remote-rule.example", "DIRECT", true}};
    remote_st.dns.enhanced_mode = DnsEnhancedMode::RedirHost;
    remote_st.mixed_port = 8888;
    remote_st.socks_port_enabled = true;
    remote_st.socks_port = 8889;
    remote_st.tun_enabled = true;
    remote_st.tun_mtu = 1400;
    remote_st.appearance_mode = AppearanceMode::Dark;
    remote_st.theme_preset = "Nord";
    remote_st.sidebar_mode = SidebarMode::Rail;
    EXPECT_TRUE(save_settings(dev_src.path, remote_st).has_value());

    uint32_t pcount = 0;
    auto zip_bytes = build_portable_sync_zip_bytes(dev_src.path, remote_st, &pcount);
    EXPECT_TRUE(zip_bytes.has_value());
    EXPECT_EQ(pcount, 1U);

    // Record, list, export, restore (selective!), delete snapshots on Device B
    TempDir dev_dst("v39_snap_dst");
    auto snap = record_sync_snapshot(dev_dst.path, "Desktop-Win11", true, remote_st, pcount, *zip_bytes, true);
    EXPECT_TRUE(snap.has_value());
    EXPECT_TRUE(snap->is_latest && snap->is_cloud);

    const auto listed = list_sync_snapshots(dev_dst.path);
    EXPECT_EQ(listed.size(), 1U);
    EXPECT_EQ(listed[0].id, snap->id);

    const auto exported = dev_dst.path / L"exported.cclash";
    EXPECT_TRUE(export_sync_snapshot_to_file(dev_dst.path, snap->id, exported).has_value());
    EXPECT_TRUE(std::filesystem::is_regular_file(exported));

    // Device B local settings: sync_local_settings = false, sync_profiles/rules/dns = true
    AppSettings local_st;
    local_st.mixed_port = 7897;
    local_st.socks_port_enabled = false;
    local_st.socks_port = 7898;
    local_st.tun_enabled = false;
    local_st.tun_mtu = 9000;
    local_st.appearance_mode = AppearanceMode::Light;
    local_st.theme_preset = "Fluent";
    local_st.sidebar_mode = SidebarMode::Expanded;
    local_st.webdav.sync_profiles = true;
    local_st.webdav.sync_rules = true;
    local_st.webdav.sync_dns = true;
    local_st.webdav.sync_local_settings = false;

    auto restored = restore_sync_snapshot(dev_dst.path, snap->id, local_st);
    EXPECT_TRUE(restored.has_value());
    // Synced scopes updated:
    EXPECT_EQ(restored->active_profile_id.value_or(""), "p_remote_1");
    EXPECT_EQ(restored->custom_rules.size(), 1U);
    EXPECT_EQ(restored->custom_rules[0].payload, "remote-rule.example");
    EXPECT_EQ(restored->dns.enhanced_mode, DnsEnhancedMode::RedirHost);
    // Local device settings strictly preserved when sync_local_settings == false:
    EXPECT_EQ(restored->mixed_port, 7897);
    EXPECT_EQ(restored->socks_port_enabled, false);
    EXPECT_EQ(restored->tun_enabled, false);
    EXPECT_EQ(restored->tun_mtu, 9000);
    EXPECT_EQ(restored->appearance_mode, AppearanceMode::Light);
    EXPECT_EQ(restored->theme_preset, "Fluent");
    EXPECT_EQ(restored->sidebar_mode, SidebarMode::Expanded);

    // Now test disabling sync_dns & sync_rules keeps local values untouched
    AppSettings local_iso = local_st;
    local_iso.dns.enhanced_mode = DnsEnhancedMode::FakeIp;
    local_iso.custom_rules = {CustomRule{"DOMAIN", "stay-local.example", "REJECT", true}};
    local_iso.webdav.sync_profiles = false;
    local_iso.webdav.sync_rules = false;
    local_iso.webdav.sync_dns = false;
    auto restored_iso = restore_sync_snapshot(dev_dst.path, snap->id, local_iso);
    EXPECT_TRUE(restored_iso.has_value());
    EXPECT_EQ(restored_iso->dns.enhanced_mode, DnsEnhancedMode::FakeIp);
    EXPECT_EQ(restored_iso->custom_rules.size(), 1U);
    EXPECT_EQ(restored_iso->custom_rules[0].payload, "stay-local.example");

    auto del = delete_sync_snapshot(dev_dst.path, snap->id);
    EXPECT_TRUE(del.has_value() && *del);
    EXPECT_TRUE(list_sync_snapshots(dev_dst.path).empty());
    ++g_passed;
}

void test_v39_bilingual_terms_and_diagnostics() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    // Zero parenthetical clutter in all localized GeoSite/GeoIP tags
    for (const char* tag : {"cn", "private", "gfw", "geolocation-!cn", "geolocation-cn",
                            "category-ads-all", "win-update", "steam@cn"}) {
        const std::string disp = display_rule_payload("GEOSITE", tag, true);
        EXPECT_TRUE(!disp.empty());
        EXPECT_TRUE(disp.find('(') == std::string::npos);
        EXPECT_TRUE(disp.find(')') == std::string::npos);
    }

    // Diagnostics bilingual output (stopped core + isolated OS proxy)
    DiagnosisInput in_zh;
    in_zh.skip_os_proxy = true;
    in_zh.zh = true;
    const auto rep_zh = run_network_diagnosis(in_zh);
    EXPECT_EQ(rep_zh.category, DiagnosisCategory::LocalConfig);
    EXPECT_TRUE(rep_zh.summary_key.find("内核") != std::string::npos);
    EXPECT_TRUE(!rep_zh.checks.empty() && rep_zh.checks[0].detail == "已停止");

    DiagnosisInput in_en = in_zh;
    in_en.zh = false;
    const auto rep_en = run_network_diagnosis(in_en);
    EXPECT_EQ(rep_en.category, DiagnosisCategory::LocalConfig);
    EXPECT_TRUE(rep_en.summary_key.find("kernel") != std::string::npos);
    EXPECT_TRUE(!rep_en.checks.empty() && rep_en.checks[0].detail == "Stopped");
    ++g_passed;
}

void test_v39_sidebar_clamp_and_settings_json_roundtrip() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    // Strict 2-mode Sidebar clamping (0 -> Expanded, 1 -> Rail, 2+/legacy Hidden -> Expanded)
    EXPECT_EQ(parse_sidebar_mode(0), SidebarMode::Expanded);
    EXPECT_EQ(parse_sidebar_mode(1), SidebarMode::Rail);
    EXPECT_EQ(parse_sidebar_mode(2), SidebarMode::Expanded);
    EXPECT_EQ(parse_sidebar_mode(99), SidebarMode::Expanded);

    // Full v3.9 AppSettings JSON roundtrip + clamping
    AppSettings s;
    s.sidebar_mode = SidebarMode::Rail;
    s.system_proxy_guard = false;
    s.socks_port_enabled = true;
    s.socks_port = 10808;
    s.http_port_enabled = true;
    s.http_port = 10809;
    s.ipv6_enabled = true;
    s.tcp_concurrent = false;
    s.sniffer_enabled = false;
    s.find_process_mode = FindProcessMode::Off;
    s.global_client_fingerprint = "safari";
    s.tun_strict_route = false;
    s.tun_mtu = 1480;
    s.auto_update_subscriptions = true;
    s.subscription_update_interval_hours = 36;
    s.auto_check_app_update = true;
    s.app_update_interval_hours = 168;
    s.auto_update_geodata = true;
    s.geodata_update_interval_hours = 240;
    s.core_log_level = LogLevel::Debug;
    s.dns.takeover_enabled = true;
    s.dns.enhanced_mode = DnsEnhancedMode::RedirHost;
    s.dns.respect_rules = false;
    s.dns.strategy = DnsRoutingStrategy::FastestSingle;
    s.dns.fake_ip_filter.push_back("+.custom.lan");
    s.webdav.scheduled_sync = true;
    s.webdav.sync_interval_hours = 18;
    s.webdav.sync_profiles = false;
    s.webdav.sync_rules = true;
    s.webdav.sync_dns = false;
    s.webdav.sync_local_settings = true;

    const auto dumped = json::to_json(s);
    const auto back = json::app_settings_from_json(dumped);
    EXPECT_EQ(back, s);

    // Out-of-range clamping verification (hours 1..720, tun_mtu 1280..9000)
    json::Value extreme = dumped;
    extreme["tun_mtu"] = 500;
    extreme["app_update_interval_hours"] = 9999;
    extreme["geodata_update_interval_hours"] = 0;
    extreme["subscription_update_interval_hours"] = 0;
    extreme["sidebar_mode"] = 2;
    const auto clamped = json::app_settings_from_json(extreme);
    EXPECT_EQ(clamped.tun_mtu, 1280);
    EXPECT_EQ(clamped.app_update_interval_hours, 720U);
    EXPECT_EQ(clamped.geodata_update_interval_hours, 1U);
    EXPECT_EQ(clamped.subscription_update_interval_hours, 1U);
    EXPECT_EQ(clamped.sidebar_mode, SidebarMode::Expanded);

    // First-run smart system language default
    TempDir fresh("v39_fresh_lang");
    const auto fresh_st = load_settings(fresh.path);
    EXPECT_EQ(fresh_st.language, Language::System);
    EXPECT_EQ(fresh_st.localize_terms, is_system_ui_language_zh());
    EXPECT_TRUE(fresh_st.auto_check_app_update);
    ++g_passed;
}

void test_w37_auto_update_settings_and_yaml_expiry_fallback() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    // 1. AppSettings auto_check_app_update defaults to true (both struct default & missing JSON key)
    {
        AppSettings def;
        EXPECT_TRUE(def.auto_check_app_update);
        EXPECT_EQ(def.last_update_check_unix, 0LL);
        EXPECT_TRUE(def.update_etag.empty());
        EXPECT_TRUE(def.skipped_update_version.empty());

        const auto empty_json = json::parse("{}");
        EXPECT_TRUE(empty_json.has_value());
        const auto parsed_def = json::app_settings_from_json(*empty_json);
        EXPECT_TRUE(parsed_def.auto_check_app_update);

        AppSettings st;
        st.auto_check_app_update = false;
        st.last_update_check_unix = 1798350000LL;
        st.update_etag = "W/\"abc123def\"";
        st.skipped_update_version = "0.1.3";
        const auto roundtrip = json::app_settings_from_json(json::to_json(st));
        EXPECT_EQ(roundtrip, st);
        EXPECT_TRUE(!roundtrip.auto_check_app_update);
        EXPECT_EQ(roundtrip.last_update_check_unix, 1798350000LL);
        EXPECT_EQ(roundtrip.update_etag, "W/\"abc123def\"");
        EXPECT_EQ(roundtrip.skipped_update_version, "0.1.3");
    }

    // 2. extract_expiry_unix_from_yaml_nodes: Chinese/English dates + permanent node exclusion
    {
        const std::string yaml_zh = R"(proxies:
  - name: "套餐到期：2027-01-20"
    type: ss
    server: 1.1.1.1
    port: 443
  - name: "HK 01"
    type: ss
    server: 2.2.2.2
    port: 443
)";
        const auto ts_zh = extract_expiry_unix_from_yaml_nodes(yaml_zh);
        EXPECT_TRUE(ts_zh.has_value());
        if (ts_zh) {
            const std::time_t tt = static_cast<std::time_t>(*ts_zh);
            const std::tm tm_loc = cclash::infra::local_time_safe(tt);
            EXPECT_EQ(tm_loc.tm_year + 1900, 2027);
            EXPECT_EQ(tm_loc.tm_mon + 1, 1);
            EXPECT_EQ(tm_loc.tm_mday, 20);
            EXPECT_EQ(tm_loc.tm_hour, 23);
            EXPECT_EQ(tm_loc.tm_min, 59);
            EXPECT_EQ(tm_loc.tm_sec, 59);
        }

        const std::string yaml_en = R"(proxies:
  - name: "Valid Until 2028/03/15"
    type: trojan
    server: 1.1.1.1
    port: 0
)";
        const auto ts_en = extract_expiry_unix_from_yaml_nodes(yaml_en);
        EXPECT_TRUE(ts_en.has_value());
        if (ts_en) {
            const std::time_t tt = static_cast<std::time_t>(*ts_en);
            const std::tm tm_loc = cclash::infra::local_time_safe(tt);
            EXPECT_EQ(tm_loc.tm_year + 1900, 2028);
            EXPECT_EQ(tm_loc.tm_mon + 1, 3);
            EXPECT_EQ(tm_loc.tm_mday, 15);
        }

        const std::string yaml_perm = R"(proxies:
  - name: "套餐到期：长期有效 2027-01-20"
    type: ss
    server: 1.1.1.1
    port: 443
  - name: "Never Expire 2028-05-01"
    type: ss
    server: 1.1.1.1
    port: 443
)";
        EXPECT_TRUE(!extract_expiry_unix_from_yaml_nodes(yaml_perm).has_value());

        // ProfileStore::save_profile fallback populates expire_unix when header omitted expire
        TempDir dir("w37_expiry_store");
        ProfileStore store(dir.path);
        SubscriptionUserInfo partial_ui;
        partial_ui.total = 100ULL * 1024 * 1024 * 1024;
        auto saved = store.save_profile(std::nullopt, "TestSub", std::nullopt, yaml_zh, partial_ui, 24, false);
        EXPECT_TRUE(saved.has_value());
        EXPECT_TRUE(saved->userinfo.has_value() && saved->userinfo->expire_unix.has_value());
        EXPECT_EQ(*saved->userinfo->expire_unix, *ts_zh);

        // Explicitly permanent header (expire=0) must NOT be overridden by YAML fallback
        auto saved_perm = store.save_profile(std::nullopt, "PermSub", std::nullopt, yaml_zh, partial_ui, 24, true);
        EXPECT_TRUE(saved_perm.has_value());
        EXPECT_TRUE(saved_perm->userinfo.has_value() && !saved_perm->userinfo->expire_unix.has_value());
    }
    ++g_passed;
}

void test_w40_traffic_stats_engine() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(
                            std::chrono::system_clock::now().time_since_epoch())
                            .count();

    TrafficStatsEngine eng;

    // Seed an old 45-day-ago connection first -> must be pruned once today's ticks arrive
    ConnectionsSnapshot old_s;
    old_s.connections = {
        ActiveConnection{"old1", "legacy.exe", "old.example", "8.8.8.8", "443", "tcp", "HTTPS", "", "", {"DIRECT"}, 100, 900, ""},
    };
    eng.ingest_connections(old_s, now - 45LL * 86400LL);

    // Tick 1: c1 (proxy, chrome.exe, github.com, 140.82.114.4) + c2 (direct, steam.exe, raw IP host 1.2.3.4)
    ConnectionsSnapshot s1;
    s1.connections = {
        ActiveConnection{"c1", "C:\\Program Files\\Chrome\\Chrome.exe", "github.com:443", "140.82.114.4", "443", "tcp", "HTTPS", "DOMAIN-SUFFIX", "github.com", {"日本东京 01", "节点选择"}, 500, 1000, ""},
        ActiveConnection{"c2", "steam.exe", "1.2.3.4:443", "1.2.3.4", "443", "tcp", "HTTPS", "GEOIP", "cn", {"DIRECT"}, 200, 2000, ""},
    };
    eng.ingest_connections(s1, now);

    // Tick 2: c1 grows cumulatively to up=900, down=3000 (delta: +400 up, +2000 down); c2 closed (disappears!)
    ConnectionsSnapshot s2;
    s2.connections = {
        ActiveConnection{"c1", "Chrome.exe", "github.com:443", "140.82.114.4", "443", "tcp", "HTTPS", "DOMAIN-SUFFIX", "github.com", {"日本东京 01", "节点选择"}, 900, 3000, ""},
    };
    eng.ingest_connections(s2, now + 5);

    // Total must be c1(3900) + c2(2200) = 6100 B, NEVER double-counted, and 45-day-old old1 pruned!
    {
        auto snap = eng.build_snapshot(StatsTimeRange::Today, StatsTrafficScope::All, StatsDimension::App, StatsSortBy::TotalDesc, "", now + 5, true);
        EXPECT_EQ(snap.total_bytes_text, format_bytes(6100));
        EXPECT_EQ(snap.proxy_bytes_text, format_bytes(3900));
        EXPECT_EQ(snap.direct_bytes_text, format_bytes(2200));
        EXPECT_EQ(snap.trend_bars.size(), 12u);
        EXPECT_EQ(snap.rows.size(), 2u);
        EXPECT_EQ(snap.rows[0].target, "chrome.exe");
        EXPECT_EQ(snap.rows[0].route_kind, StatsRouteKind::Proxy);
        EXPECT_EQ(snap.rows[1].target, "steam.exe");
        EXPECT_EQ(snap.rows[1].route_kind, StatsRouteKind::Direct);
    }

    // Domain dimension must include github.com and EXCLUDE raw IP literal 1.2.3.4
    {
        auto dom = eng.build_snapshot(StatsTimeRange::Today, StatsTrafficScope::All, StatsDimension::Domain, StatsSortBy::TotalDesc, "", now + 5, true);
        EXPECT_EQ(dom.rows.size(), 1u);
        EXPECT_EQ(dom.rows[0].target, "github.com");

        auto ips = eng.build_snapshot(StatsTimeRange::Today, StatsTrafficScope::All, StatsDimension::DestinationIp, StatsSortBy::TotalDesc, "", now + 5, true);
        EXPECT_EQ(ips.rows.size(), 2u);
        EXPECT_EQ(ips.rows[0].target, "140.82.114.4");
        EXPECT_EQ(ips.rows[1].target, "1.2.3.4");

        auto nodes = eng.build_snapshot(StatsTimeRange::Today, StatsTrafficScope::All, StatsDimension::Node, StatsSortBy::TotalDesc, "", now + 5, true);
        EXPECT_EQ(nodes.rows.size(), 2u);
    }

    // Scope & Search filtering
    {
        auto direct_only = eng.build_snapshot(StatsTimeRange::Today, StatsTrafficScope::DirectOnly, StatsDimension::App, StatsSortBy::TotalDesc, "", now + 5, false);
        EXPECT_EQ(direct_only.total_bytes_text, format_bytes(2200));
        EXPECT_EQ(direct_only.rows.size(), 1u);
        EXPECT_EQ(direct_only.rows[0].target, "steam.exe");

        auto searched = eng.build_snapshot(StatsTimeRange::Today, StatsTrafficScope::All, StatsDimension::App, StatsSortBy::TotalDesc, "chr", now + 5, true);
        EXPECT_EQ(searched.rows.size(), 1u);
        EXPECT_EQ(searched.rows[0].target, "chrome.exe");
    }

    // 30-day rolling retention + JSON persistence roundtrip + clear() baseline preservation
    {
        TempDir dir("w40_stats_persist");
        const auto json_path = dir.path / "traffic_stats.json";

        EXPECT_TRUE(eng.save_if_dirty(json_path).has_value());
        EXPECT_TRUE(!eng.is_dirty());

        TrafficStatsEngine reloaded;
        EXPECT_TRUE(reloaded.load(json_path).has_value());
        auto snap30 = reloaded.build_snapshot(StatsTimeRange::Last30Days, StatsTrafficScope::All, StatsDimension::App, StatsSortBy::TotalDesc, "", now + 10, true);
        EXPECT_EQ(snap30.total_bytes_text, format_bytes(6100));
        EXPECT_EQ(snap30.rows.size(), 2u);

        // Critical clear() baseline test: clear while c1 is STILL open at up=900, down=3000
        eng.clear(json_path);
        EXPECT_TRUE(!std::filesystem::exists(json_path));
        auto empty_snap = eng.build_snapshot(StatsTimeRange::Session, StatsTrafficScope::All, StatsDimension::App, StatsSortBy::TotalDesc, "", now + 12, true);
        EXPECT_EQ(empty_snap.total_bytes_text, "0 B");
        EXPECT_TRUE(empty_snap.rows.empty());

        // Next tick: c1 grows from 900/3000 -> 1100/3500 => ONLY +200/+500 = 700 B credited!
        ConnectionsSnapshot s3;
        s3.connections = {
            ActiveConnection{"c1", "Chrome.exe", "github.com:443", "140.82.114.4", "443", "tcp", "HTTPS", "DOMAIN-SUFFIX", "github.com", {"日本东京 01", "节点选择"}, 1100, 3500, ""},
        };
        eng.ingest_connections(s3, now + 15);
        auto post_clear = eng.build_snapshot(StatsTimeRange::Session, StatsTrafficScope::All, StatsDimension::App, StatsSortBy::TotalDesc, "", now + 15, true);
        EXPECT_EQ(post_clear.total_bytes_text, format_bytes(700));
        EXPECT_EQ(post_clear.down_bytes_text, format_bytes(500));
        EXPECT_EQ(post_clear.up_bytes_text, format_bytes(200));
    }
    ++g_passed;
}

void test_w43_mainstream_website_prober() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    // 1. Default curated 32 mainstream websites across all 7 categories
    const auto sites = default_mainstream_websites();
    EXPECT_EQ(sites.size(), 32u);
    std::array<size_t, 8> cat_counts{};
    size_t domestic_route_cnt = 0;
    size_t overseas_route_cnt = 0;
    size_t geo_cnt = 0;
    for (const auto& s : sites) {
        EXPECT_TRUE(!s.id.empty());
        EXPECT_TRUE(!s.name_zh.empty());
        EXPECT_TRUE(!s.name_en.empty());
        EXPECT_TRUE(!s.host.empty());
        EXPECT_TRUE(s.probe_url.starts_with("https://"));
        const auto ci = static_cast<size_t>(s.category);
        EXPECT_TRUE(ci >= 1u && ci <= 7u);
        ++cat_counts[ci];
        if (s.overseas) ++overseas_route_cnt;
        else ++domestic_route_cnt;
        if (s.geo_sensitive) ++geo_cnt;
    }
    EXPECT_EQ(cat_counts[static_cast<size_t>(WebsiteCategory::Domestic)], 6u);
    EXPECT_EQ(cat_counts[static_cast<size_t>(WebsiteCategory::Ai)], 5u);
    EXPECT_EQ(cat_counts[static_cast<size_t>(WebsiteCategory::Dev)], 6u);
    EXPECT_EQ(cat_counts[static_cast<size_t>(WebsiteCategory::Media)], 4u);
    EXPECT_EQ(cat_counts[static_cast<size_t>(WebsiteCategory::Social)], 4u);
    EXPECT_EQ(cat_counts[static_cast<size_t>(WebsiteCategory::Gaming)], 3u);
    EXPECT_EQ(cat_counts[static_cast<size_t>(WebsiteCategory::Academic)], 4u);
    EXPECT_EQ(domestic_route_cnt, 7u);
    EXPECT_EQ(overseas_route_cnt, 25u);
    EXPECT_EQ(geo_cnt, 5u);

    // 2. HTTP status classification
    EXPECT_EQ(classify_website_http_status(200, false), WebsiteProbeStatus::Reachable);
    EXPECT_EQ(classify_website_http_status(204, true), WebsiteProbeStatus::Reachable);
    EXPECT_EQ(classify_website_http_status(301, false), WebsiteProbeStatus::Reachable);
    EXPECT_EQ(classify_website_http_status(403, false), WebsiteProbeStatus::Reachable);
    EXPECT_EQ(classify_website_http_status(403, true), WebsiteProbeStatus::GeoRestricted);
    EXPECT_EQ(classify_website_http_status(451, false), WebsiteProbeStatus::GeoRestricted);
    EXPECT_EQ(classify_website_http_status(408, false), WebsiteProbeStatus::Timeout);
    EXPECT_EQ(classify_website_http_status(500, false), WebsiteProbeStatus::Timeout);
    EXPECT_EQ(classify_website_http_status(0, false), WebsiteProbeStatus::Timeout);

    // 3. Real loopback HTTP probe (204 Reachable, 403 GeoRestricted, 405 HEAD->GET retry, bounded batch, closed Timeout)
    WSADATA wsa{};
    EXPECT_EQ(WSAStartup(MAKEWORD(2, 2), &wsa), 0);

    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    EXPECT_TRUE(listen_sock != INVALID_SOCKET);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    EXPECT_EQ(bind(listen_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)), 0);
    int addr_len = sizeof(addr);
    EXPECT_EQ(getsockname(listen_sock, reinterpret_cast<sockaddr*>(&addr), &addr_len), 0);
    const uint16_t port = ntohs(addr.sin_port);
    EXPECT_EQ(listen(listen_sock, 16), 0);

    std::atomic<bool> stop_srv{false};
    std::thread srv([&]() {
        while (!stop_srv.load(std::memory_order_acquire)) {
            SOCKET c = accept(listen_sock, nullptr, nullptr);
            if (c == INVALID_SOCKET) break;
            char buf[1024]{};
            const int n = recv(c, buf, sizeof(buf) - 1, 0);
            if (n > 0) {
                std::string_view req(buf, static_cast<size_t>(n));
                std::string resp;
                if (req.find(" /ok204 ") != std::string_view::npos) {
                    resp = "HTTP/1.1 204 No Content\r\nConnection: close\r\n\r\n";
                } else if (req.find(" /geo403 ") != std::string_view::npos) {
                    resp = "HTTP/1.1 403 Forbidden\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                } else if (req.starts_with("HEAD /head405 ")) {
                    resp = "HTTP/1.1 405 Method Not Allowed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                } else if (req.starts_with("GET /head405 ")) {
                    resp = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\nConnection: close\r\n\r\nOK";
                } else {
                    resp = "HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                }
                send(c, resp.data(), static_cast<int>(resp.size()), 0);
            }
            closesocket(c);
        }
    });

    WebsiteProbeTarget t_ok{"ok", "OK", "OK", "127.0.0.1", std::format("http://127.0.0.1:{}/ok204", port), WebsiteCategory::Social, true, false};
    WebsiteProbeTarget t_geo{"geo", "Geo", "Geo", "127.0.0.1", std::format("http://127.0.0.1:{}/geo403", port), WebsiteCategory::Ai, true, true};
    WebsiteProbeTarget t_retry{"retry", "Retry", "Retry", "127.0.0.1", std::format("http://127.0.0.1:{}/head405", port), WebsiteCategory::Dev, false, false};

    std::vector<WebsiteProbeTarget> batch{t_ok, t_geo, t_retry};
    std::atomic<size_t> streamed_cnt{0u};
    auto batch_res = probe_websites_batch(
        batch,
        std::nullopt,
        [&](const WebsiteProbeResult&) { streamed_cnt.fetch_add(1u, std::memory_order_relaxed); },
        2000u,
        2u);
    EXPECT_EQ(batch_res.size(), 3u);
    EXPECT_EQ(streamed_cnt.load(), 3u);
    EXPECT_EQ(batch_res[0].status, WebsiteProbeStatus::Reachable);
    EXPECT_EQ(batch_res[0].http_status, 204u);
    EXPECT_TRUE(batch_res[0].latency_ms >= 1u);
    EXPECT_EQ(batch_res[1].status, WebsiteProbeStatus::GeoRestricted);
    EXPECT_EQ(batch_res[1].http_status, 403u);
    EXPECT_EQ(batch_res[2].status, WebsiteProbeStatus::Reachable);
    EXPECT_EQ(batch_res[2].http_status, 200u);

    stop_srv.store(true, std::memory_order_release);
    closesocket(listen_sock);
    srv.join();

    // Closed port -> Timeout
    WebsiteProbeTarget t_closed{"closed", "Closed", "Closed", "127.0.0.1", std::format("http://127.0.0.1:{}/ok204", port), WebsiteCategory::Social, true, false};
    auto r_closed = probe_single_website(t_closed, std::nullopt, 1000u);
    EXPECT_EQ(r_closed.status, WebsiteProbeStatus::Timeout);
    EXPECT_EQ(r_closed.http_status, 0u);
    EXPECT_EQ(r_closed.latency_ms, 0u);

    WSACleanup();
    ++g_passed;
}

void test_w48_favicon_cache_and_wic() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    // 1. Reject empty & HTML garbage cleanly
    {
        const std::vector<uint8_t> empty;
        EXPECT_TRUE(!decode_favicon_bytes(empty).has_value());
        constexpr std::string_view kHtml = "<!DOCTYPE html><html><body>404 Not Found</body></html>";
        const std::span<const uint8_t> html_bytes(
            reinterpret_cast<const uint8_t*>(kHtml.data()), kHtml.size());
        EXPECT_TRUE(!decode_favicon_bytes(html_bytes).has_value());
    }

    // 2. Dark-glyph transparent logo -> dark_glyph == true, normalized to 48x48 BGRA
    std::vector<uint8_t> dark_bgra(32u * 32u * 4u, 0u);
    for (uint32_t y = 6u; y < 26u; ++y) {
        for (uint32_t x = 6u; x < 26u; ++x) {
            const size_t idx = (static_cast<size_t>(y) * 32u + x) * 4u;
            dark_bgra[idx + 0u] = 0x16u; // B
            dark_bgra[idx + 1u] = 0x12u; // G
            dark_bgra[idx + 2u] = 0x10u; // R
            dark_bgra[idx + 3u] = 0xFFu; // A
        }
    }
    auto dark_png = encode_bgra_to_png(32u, 32u, dark_bgra);
    EXPECT_TRUE(dark_png.has_value());
    EXPECT_TRUE(dark_png->size() > 32u);

    auto decoded_dark = decode_favicon_bytes(*dark_png, 48u);
    EXPECT_TRUE(decoded_dark.has_value());
    EXPECT_TRUE(decoded_dark->valid());
    EXPECT_EQ(decoded_dark->width, 48u);
    EXPECT_EQ(decoded_dark->height, 48u);
    EXPECT_EQ(decoded_dark->source_size, 32u);
    EXPECT_TRUE(decoded_dark->dark_glyph);
    EXPECT_TRUE(decoded_dark->cache_hash != 0ull);

    // 3. Vibrant opaque logo -> dark_glyph == false
    std::vector<uint8_t> bright_bgra(32u * 32u * 4u, 0u);
    for (size_t i = 0u; i < 32u * 32u; ++i) {
        bright_bgra[i * 4u + 0u] = 0xEBu; // B
        bright_bgra[i * 4u + 1u] = 0x63u; // G
        bright_bgra[i * 4u + 2u] = 0x25u; // R
        bright_bgra[i * 4u + 3u] = 0xFFu; // A
    }
    auto bright_png = encode_bgra_to_png(32u, 32u, bright_bgra);
    EXPECT_TRUE(bright_png.has_value());
    auto decoded_bright = decode_favicon_bytes(*bright_png, 48u);
    EXPECT_TRUE(decoded_bright.has_value());
    EXPECT_TRUE(decoded_bright->valid());
    EXPECT_TRUE(!decoded_bright->dark_glyph);

    // 4. Loopback HTTP fetch_and_cache_favicon + disk cache roundtrip + 404 rejection
    WSADATA wsa{};
    EXPECT_EQ(WSAStartup(MAKEWORD(2, 2), &wsa), 0);

    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    EXPECT_TRUE(listen_sock != INVALID_SOCKET);
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;
    EXPECT_EQ(bind(listen_sock, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)), 0);
    int addr_len = sizeof(addr);
    EXPECT_EQ(getsockname(listen_sock, reinterpret_cast<sockaddr*>(&addr), &addr_len), 0);
    const uint16_t port = ntohs(addr.sin_port);
    EXPECT_EQ(listen(listen_sock, 8), 0);

    std::atomic<bool> stop_srv{false};
    std::thread srv([&]() {
        while (!stop_srv.load(std::memory_order_acquire)) {
            SOCKET c = accept(listen_sock, nullptr, nullptr);
            if (c == INVALID_SOCKET) break;
            char buf[1024]{};
            const int n = recv(c, buf, sizeof(buf) - 1, 0);
            if (n > 0) {
                std::string_view req(buf, static_cast<size_t>(n));
                if (req.find(" /icon.png ") != std::string_view::npos) {
                    const std::string hdr = std::format(
                        "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: {}\r\nConnection: close\r\n\r\n",
                        bright_png->size());
                    send(c, hdr.data(), static_cast<int>(hdr.size()), 0);
                    send(c, reinterpret_cast<const char*>(bright_png->data()),
                         static_cast<int>(bright_png->size()), 0);
                } else {
                    const std::string resp =
                        "HTTP/1.1 404 Not Found\r\nContent-Length: 9\r\nConnection: close\r\n\r\nNot Found";
                    send(c, resp.data(), static_cast<int>(resp.size()), 0);
                }
            }
            closesocket(c);
        }
    });

    TempDir tmp("favicons_w48");
    const auto cache_dir = tmp.path / "favicons";

    WebsiteProbeTarget t_ok{
        "testok", "TestOK", "TestOK", "127.0.0.1",
        std::format("http://127.0.0.1:{}/icon.png", port),
        WebsiteCategory::Dev, false, false};
    auto fetched = fetch_and_cache_favicon(t_ok, cache_dir, std::nullopt, true, 2000u);
    EXPECT_TRUE(fetched.has_value());
    EXPECT_TRUE(fetched->valid());
    EXPECT_TRUE(std::filesystem::is_regular_file(cache_dir / "testok.png"));

    auto reloaded = load_cached_favicon(cache_dir, "testok");
    EXPECT_TRUE(reloaded.has_value());
    EXPECT_EQ(reloaded->width, 48u);
    EXPECT_EQ(reloaded->height, 48u);
    EXPECT_EQ(reloaded->cache_hash, fetched->cache_hash);

    WebsiteProbeTarget t_404{
        "test404", "Test404", "Test404", "127.0.0.1",
        std::format("http://127.0.0.1:{}/missing.ico", port),
        WebsiteCategory::Dev, false, false};
    auto missing = fetch_and_cache_favicon(t_404, cache_dir, std::nullopt, true, 2000u);
    EXPECT_TRUE(!missing.has_value());
    EXPECT_TRUE(!std::filesystem::exists(cache_dir / "test404.png"));

    stop_srv.store(true, std::memory_order_release);
    closesocket(listen_sock);
    srv.join();
    WSACleanup();
    ++g_passed;
}

// The test profiles resolve latency.test locally. The public URL validator
// must continue to reject literal loopback targets.
struct DelayResponder {
    SOCKET listener = INVALID_SOCKET;
    std::jthread worker;
    std::string url;
    bool initialized = false;

    bool start() {
        WSADATA wsa{};
        initialized = WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
        if (!initialized) return false;
        listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (listener == INVALID_SOCKET) return false;
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        int len = sizeof(addr);
        if (bind(listener, reinterpret_cast<sockaddr*>(&addr), len) != 0 ||
            getsockname(listener, reinterpret_cast<sockaddr*>(&addr), &len) != 0 ||
            listen(listener, 8) != 0) return false;
        url = std::format("http://latency.test:{}/generate_204", ntohs(addr.sin_port));
        worker = std::jthread([sock = listener](std::stop_token stop) {
            while (!stop.stop_requested()) {
                WSAPOLLFD fd{sock, POLLRDNORM, 0};
                if (WSAPoll(&fd, 1, 50) <= 0) continue;
                SOCKET client = accept(sock, nullptr, nullptr);
                if (client == INVALID_SOCKET) break;
                const DWORD timeout = 1000;
                setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char*>(&timeout), sizeof(timeout));
                char buf[1024]{};
                if (recv(client, buf, sizeof(buf), 0) > 0) {
                    // A zero-millisecond history entry denotes a failed probe.
                    std::this_thread::sleep_for(std::chrono::milliseconds(10));
                    constexpr char resp[] = "HTTP/1.1 204 No Content\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
                    (void)send(client, resp, static_cast<int>(sizeof(resp) - 1), 0);
                }
                closesocket(client);
            }
        });
        return true;
    }

    ~DelayResponder() {
        worker.request_stop();
        if (worker.joinable()) worker.join();
        if (listener != INVALID_SOCKET) closesocket(listener);
        if (initialized) WSACleanup();
    }
};

void test_v022_uu_remote_dns_policy_anytls_and_group_delay() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    // 1. UU Remote / GameViewer rules, Android packages, fake-ip-filter & proxy bypass
    const auto* gb = find_builtin_rule_pack("game_booster");
    EXPECT_TRUE(gb != nullptr);
    EXPECT_EQ(gb->title_zh, "网游加速器");
    EXPECT_TRUE(gb->title_zh.find("与") == std::string_view::npos);

    const auto win_lines = emit_builtin_pack_clash_lines(
        "game_booster", RulePackMode::Direct, "DIRECT", TargetPlatform::Windows);
    auto has_line = [](const std::vector<std::string>& v, std::string_view needle) {
        for (const auto& s : v) {
            if (s == needle) return true;
        }
        return false;
    };
    EXPECT_TRUE(has_line(win_lines, "PROCESS-NAME,GameViewer.exe,DIRECT"));
    EXPECT_TRUE(has_line(win_lines, "DOMAIN-SUFFIX,uuyc.163.com,DIRECT"));
    EXPECT_TRUE(has_line(win_lines, "DOMAIN-SUFFIX,gameviewer.cn,DIRECT"));

    const auto android_lines = emit_builtin_pack_clash_lines(
        "game_booster", RulePackMode::Direct, "DIRECT", TargetPlatform::Android);
    EXPECT_TRUE(has_line(android_lines, "PROCESS-NAME,com.netease.uuremote,DIRECT"));
    EXPECT_TRUE(has_line(android_lines, "PROCESS-NAME,com.netease.gameviewer,DIRECT"));

    const auto fip = default_fake_ip_filters();
    EXPECT_TRUE(has_line(fip, "+.uuyc.163.com"));
    EXPECT_TRUE(has_line(fip, "+.gameviewer.cn"));
    const auto bypass = default_windows_proxy_bypass();
    EXPECT_TRUE(bypass.find("*.uuyc.163.com;") != std::string::npos);

    // 2. synthesize_runtime_yaml() preserves dns.nameserver-policy when takeover_enabled == true
    //    AND merges non-colliding nameserver-policy entries from fused extra_sources
    const std::string primary_yaml = R"(
dns:
  enable: true
  nameserver-policy:
    "+.split.example":
      - "https://doh.example:2096/dns-query/tok#skip-cert-verify=true"
proxies:
  - name: "US-01"
    type: ss
    server: 203.0.113.10
    port: 443
    cipher: aes-256-gcm
    password: "pass"
proxy-groups:
  - name: "Proxy"
    type: select
    proxies: [US-01, DIRECT]
rules:
  - MATCH,Proxy
)";
    const std::string extra_yaml = R"(
dns:
  enable: true
  nameserver-policy:
    "+.split.example":
      - "https://collide.example/dns-query"
    "+.fused.example":
      - "https://fused-doh.example/dns-query"
proxies:
  - name: "JP-01"
    type: ss
    server: 203.0.113.20
    port: 443
    cipher: aes-256-gcm
    password: "pass"
)";
    AppSettings s;
    s.dns.takeover_enabled = true;
    s.dns.fake_ip_filter.clear(); // verify kLanMeshFakeIpFilters still injects UU Remote bypass
    s.multi_sub_fusion_enabled = true;
    std::vector<SubscriptionSource> extras{
        SubscriptionSource{"extra-1", "ExtraSub", SubscriptionFusionRole::Primary, extra_yaml, false},
    };
    const std::string synth = synthesize_runtime_yaml(primary_yaml, s, "127.0.0.1:41299", "sec", extras);
    EXPECT_TRUE(synth.find("nameserver-policy:") != std::string::npos);
    EXPECT_TRUE(synth.find("+.split.example") != std::string::npos);
    EXPECT_TRUE(synth.find("https://doh.example:2096/dns-query/tok#skip-cert-verify=true") != std::string::npos);
    EXPECT_TRUE(synth.find("https://collide.example/dns-query") == std::string::npos);
    EXPECT_TRUE(synth.find("+.fused.example") != std::string::npos);
    EXPECT_TRUE(synth.find("https://fused-doh.example/dns-query") != std::string::npos);
    EXPECT_TRUE(synth.find("+.uuyc.163.com") != std::string::npos);
    EXPECT_TRUE(synth.find("+.gameviewer.cn") != std::string::npos);

    // 3. KernelEngine reports "AnyTLS" (not "Unknown") in query_proxies()
    //    and surfaces cached group delay after a local test_node_delay on a nested group
    DelayResponder responder;
    EXPECT_TRUE(responder.start());

    const std::string kernel_yaml = R"(
hosts:
  latency.test: 127.0.0.1
proxies:
  - name: "AnyTLS-Node"
    type: anytls
    server: 203.0.113.99
    port: 443
    password: "test-password"
    sni: "example.com"
    skip-cert-verify: true
proxy-groups:
  - name: "Nested-Group"
    type: select
    proxies: [DIRECT, AnyTLS-Node]
  - name: "Root-Group"
    type: select
    proxies: [Nested-Group, DIRECT]
rules:
  - MATCH,Root-Group
)";
    TempDir tmp("v022_anytls_delay");
    KernelStartRequest req;
    req.data_dir = tmp.path;
    req.profile_yaml = kernel_yaml;
    req.settings.latency_test_url = responder.url;
    req.settings.tun_enabled = false;
    req.settings.mixed_port = 0;

    KernelEngine kernel;
    auto started = kernel.start(req);
    EXPECT_TRUE(started.has_value());

    auto snap1 = kernel.query_proxies();
    EXPECT_TRUE(snap1.has_value());
    auto it_anytls = snap1->nodes.find("AnyTLS-Node");
    EXPECT_TRUE(it_anytls != snap1->nodes.end());
    EXPECT_EQ(it_anytls->second.node_type, "AnyTLS");

    auto d = kernel.test_node_delay("Nested-Group", responder.url, 2000u);
    if (!d) std::cerr << "[Nested-Group delay] " << d.error() << '\n';
    EXPECT_TRUE(d.has_value());

    auto snap2 = kernel.query_proxies();
    EXPECT_TRUE(snap2.has_value());
    auto it_grp = snap2->nodes.find("Nested-Group");
    EXPECT_TRUE(it_grp != snap2->nodes.end());
    EXPECT_TRUE(it_grp->second.delay_ms.has_value());
    EXPECT_EQ(*it_grp->second.delay_ms, *d);

    kernel.stop();
    ++g_passed;
}

void test_v023_fixed_region_pinning_and_streaming_delay() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    // 1. Verify parse_proxies_json decodes Mihomo `fixed` field cleanly.
    const std::string sample_json = R"({
      "proxies": {
        "固定地区": {
          "type": "Fallback",
          "now": "US-02",
          "fixed": "US-02",
          "all": ["US-01", "US-02"]
        },
        "US-01": {"type": "Hysteria2", "udp": true, "history": [{"delay": 110}]},
        "US-02": {"type": "Hysteria2", "udp": true, "history": [{"delay": 95}]}
      }
    })";
    auto parsed = json::parse_proxies_json(sample_json);
    EXPECT_TRUE(parsed.has_value());
    bool saw_fixed_json = false;
    for (const auto& g : parsed->groups) {
        if (g.name == "固定地区") {
            EXPECT_TRUE(g.group_type.is_pinnable());
            EXPECT_EQ(g.now, "US-02");
            EXPECT_EQ(g.fixed, "US-02");
            saw_fixed_json = true;
        }
    }
    EXPECT_TRUE(saw_fixed_json);

    // 2. A fallback pin only persists while the selected proxy is healthy.
    DelayResponder responder;
    EXPECT_TRUE(responder.start());
    const std::string yaml = R"yaml(
hosts:
  latency.test: 127.0.0.1
proxies:
  - {name: "US-01", type: direct}
  - {name: "US-02", type: direct}
proxy-groups:
  - {name: "节点选择", type: select, proxies: ["US-01", "US-02"]}
rules:
  - MATCH,节点选择
)yaml";
    TempDir tmp("v023_fixed_region_pin");
    KernelStartRequest req;
    req.data_dir = tmp.path;
    req.profile_yaml = yaml;
    req.settings.tun_enabled = false;
    req.settings.system_proxy_enabled = false;
    req.settings.mixed_port = 0;
    req.settings.region_lock_scope = RegionLockScope::CurrentSubscription;
    req.settings.latency_test_url = responder.url;
    req.settings.region_lock_switch = RegionLockSwitchMode::FailoverOnly;
    req.settings.sticky_target_region = "US";

    KernelEngine kernel;
    auto started = kernel.start(req);
    EXPECT_TRUE(started.has_value());

    auto snap1 = kernel.query_proxies();
    EXPECT_TRUE(snap1.has_value());
    const ProxyGroup* fixed_grp = nullptr;
    for (const auto& g : snap1->groups) {
        if (g.name == "固定地区") {
            fixed_grp = &g;
            break;
        }
    }
    EXPECT_TRUE(fixed_grp != nullptr);
    EXPECT_TRUE(fixed_grp->group_type.is_pinnable());
    EXPECT_TRUE(fixed_grp->all.size() >= 2u);
    EXPECT_TRUE(fixed_grp->fixed.empty());

    const std::string target = fixed_grp->all[1];
    auto sel = kernel.select_proxy("固定地区", target);
    EXPECT_TRUE(sel.has_value());

    auto snap2 = kernel.query_proxies();
    EXPECT_TRUE(snap2.has_value());
    bool pinned_ok = false;
    for (const auto& g : snap2->groups) {
        if (g.name == "固定地区") {
            pinned_ok = (g.now == target && g.fixed == target);
        }
    }
    EXPECT_TRUE(pinned_ok);

    // Strict mode includes REJECT, which has no successful delay in Mihomo.
    std::vector<std::string> completed;
    bool rejected = false;
    auto delays = kernel.test_group_delay(
        "固定地区", responder.url, 2000u,
        [&](std::string_view name, std::optional<uint32_t> ms) {
            completed.emplace_back(name);
            if (name == "REJECT") rejected = !ms;
        });
    if (!delays) std::cerr << "[fixed group delay] " << delays.error() << '\n';
    EXPECT_TRUE(delays.has_value());
    EXPECT_TRUE(delays->contains("US-01") && delays->contains("US-02"));
    EXPECT_TRUE(rejected);
    EXPECT_EQ(completed, fixed_grp->all);

    // Clear pin restores auto selection mode.
    auto clr = kernel.clear_fixed_proxy("固定地区");
    EXPECT_TRUE(clr.has_value());
    auto snap3 = kernel.query_proxies();
    EXPECT_TRUE(snap3.has_value());
    bool cleared_ok = false;
    for (const auto& g : snap3->groups) {
        if (g.name == "固定地区") {
            cleared_ok = g.fixed.empty();
        }
    }
    EXPECT_TRUE(cleared_ok);

    kernel.stop();
    ++g_passed;
}

#ifdef CCLASH_UNIFIED_TESTS
class IsolatedTestHost final : public cclash::app::PlatformHost {
public:
    explicit IsolatedTestHost(std::filesystem::path dir) : dir_(std::move(dir)) {}
    cclash::domain::TargetPlatform target_platform() const noexcept override {
        return cclash::domain::TargetPlatform::Windows;
    }
    std::string_view update_asset_suffix() const noexcept override { return "windows-x64.exe"; }
    std::filesystem::path data_dir() const override { return dir_; }
    std::optional<std::filesystem::path> core_exe_path(
        const std::filesystem::path&,
        const std::optional<std::filesystem::path>&) const override {
        return std::nullopt;
    }
    bool is_system_language_zh() const override { return true; }
    bool wait_for_local_port(uint16_t, std::chrono::milliseconds) const override { return false; }

private:
    std::filesystem::path dir_;
};

void test_oobe_step1_next_auto_imports_checked_external_profiles() {
    using namespace cclash::app;
    using namespace cclash::domain;
    using namespace cclash::infra;
    using namespace cclash::ui;

    TempDir data_tmp("oobe_ext_data");
    TempDir ext_tmp("oobe_ext_verge");
    std::filesystem::create_directories(ext_tmp.path / L"profiles");

    const std::string sample_yaml =
        "proxies:\n"
        "  - {name: HK-01, type: ss, server: 1.1.1.1, port: 443, cipher: aes-128-gcm, password: secret}\n"
        "proxy-groups:\n"
        "  - {name: Proxy, type: select, proxies: [HK-01]}\n"
        "rules:\n"
        "  - MATCH,Proxy\n";
    EXPECT_TRUE(write_atomic_string(ext_tmp.path / L"profiles" / L"r1.yaml", sample_yaml).has_value());
    EXPECT_TRUE(write_atomic_string(ext_tmp.path / L"profiles" / L"l1.yaml", sample_yaml).has_value());

    const std::string idx = R"(current: r1
items:
  - uid: r1
    type: remote
    name: Alpha Sub
    file: r1.yaml
    url: https://example.com/sub-alpha
  - uid: l1
    type: local
    name: Beta Local
    file: l1.yaml
)";
    EXPECT_TRUE(write_atomic_string(ext_tmp.path / L"profiles.yaml", idx).has_value());

    std::mutex vm_mu;
    WorkbenchState latest_vm;

    UiBridge bridge;
    bridge.post_to_ui = [](std::function<void()> fn) {
        if (fn) fn();
    };
    bridge.apply_vm = [&](const WorkbenchState& vm) {
        std::lock_guard lk(vm_mu);
        latest_vm = vm;
    };
    bridge.is_system_dark = []() { return false; };
    bridge.open_directory_dialog = [p = ext_tmp.path](std::string_view) -> std::optional<std::string> {
        return wide_to_utf8(p.wstring());
    };

    LaunchOptions opts;
    opts.isolated = true;
    opts.force_onboarding = true;

    SessionController controller(opts, std::move(bridge), std::make_unique<IsolatedTestHost>(data_tmp.path));
    {
        std::lock_guard lk(vm_mu);
        latest_vm = controller.initial_vm();
    }
    auto cbs = controller.make_callbacks();

    // Advance OOBE Step 0 -> Step 1 (Subscription Import)
    cbs.on_onboarding_next_or_finish();
    // Pick external Clash directory (explicit consent path)
    cbs.on_pick_external_clash_dir();

    const auto wait_until = [&](auto&& pred, int timeout_ms) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            {
                std::lock_guard lk(vm_mu);
                if (pred(latest_vm)) return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::lock_guard lk(vm_mu);
        return pred(latest_vm);
    };

    EXPECT_TRUE(wait_until([](const WorkbenchState& vm) {
        return !vm.external_scan_busy && vm.external_profiles.size() == 2u;
    }, 3000));

    // User clicks primary "Continue" on Step 1 WITHOUT manually clicking the small "Import" button,
    // then finishes Step 2. Checked external profiles must auto-import and populate Overview!
    cbs.on_onboarding_next_or_finish();
    cbs.on_onboarding_next_or_finish();

    EXPECT_TRUE(wait_until([](const WorkbenchState& vm) {
        return !vm.onboarding_active && vm.has_profiles && vm.profiles.size() == 2u &&
               !vm.active_profile_name.empty() && vm.active_profile_name != "-";
    }, 5000));

    {
        std::lock_guard lk(vm_mu);
        EXPECT_TRUE(!latest_vm.onboarding_active);
        EXPECT_TRUE(latest_vm.has_profiles);
        EXPECT_EQ(latest_vm.profiles.size(), 2u);
        EXPECT_EQ(latest_vm.active_profile_name, "Alpha Sub");
    }

    controller.shutdown();
    ++g_passed;
}

void test_v024_antigravity_rules_and_delay_persistence() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::ui;
    using namespace cclash::app;

    // 1. Verify Antigravity client processes & domains are unified in ai_cli -> 固定地区.
    const std::string base_yaml = R"(
proxies:
  - { name: "JP-01", type: socks5, server: 198.51.100.1, port: 1080 }
  - { name: "JP-02", type: socks5, server: 198.51.100.2, port: 1080 }
proxy-groups:
  - { name: "节点选择", type: select, proxies: [JP-01, JP-02] }
rules:
  - MATCH,节点选择
)";
    AppSettings st;
    st.mixed_port = 0;
    st.tun_enabled = false;
    st.system_proxy_enabled = false;
    st.sticky_target_region = "JP";
    const std::string synth = synthesize_runtime_yaml(base_yaml, st, "127.0.0.1:0", "sec");
    EXPECT_TRUE(synth.find("PROCESS-NAME,Antigravity.exe,固定地区") != std::string::npos);
    EXPECT_TRUE(synth.find("PROCESS-NAME,language_server.exe,固定地区") != std::string::npos);
    EXPECT_TRUE(synth.find("PROCESS-NAME,language_server_windows_x64.exe,固定地区") != std::string::npos);
    EXPECT_TRUE(synth.find("DOMAIN-SUFFIX,cloudcode-pa.googleapis.com,固定地区") != std::string::npos);
    EXPECT_TRUE(synth.find("DOMAIN-SUFFIX,antigravity.google,固定地区") != std::string::npos);
    EXPECT_TRUE(synth.find("DOMAIN-SUFFIX,generativelanguage.googleapis.com,固定地区") != std::string::npos);

    // 2. Verify speedtest delay cache (including timeout -> -1) persists across tab switches & proxy refreshes.
    TempDir data_tmp("v024_delay_persist");
    std::mutex vm_mu;
    WorkbenchState latest_vm;
    UiBridge bridge;
    bridge.post_to_ui = [](std::function<void()> fn) { if (fn) fn(); };
    bridge.apply_vm = [&](const WorkbenchState& vm) {
        std::lock_guard lk(vm_mu);
        latest_vm = vm;
    };
    bridge.is_system_dark = []() { return false; };

    LaunchOptions opts;
    opts.isolated = true;
    SessionController controller(opts, std::move(bridge), std::make_unique<IsolatedTestHost>(data_tmp.path));
    {
        std::lock_guard lk(vm_mu);
        latest_vm = controller.initial_vm();
    }
    auto cbs = controller.make_callbacks();

    const auto wait_until = [&](auto&& pred, int timeout_ms) {
        const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);
        while (std::chrono::steady_clock::now() < deadline) {
            {
                std::lock_guard lk(vm_mu);
                if (pred(latest_vm)) return true;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
        }
        std::lock_guard lk(vm_mu);
        return pred(latest_vm);
    };

    controller.on_local_yaml_imported("TestSub", base_yaml);
    EXPECT_TRUE(wait_until([](const WorkbenchState& vm) {
        if (!vm.core_running) return false;
        for (const auto& g : vm.groups) {
            for (const auto& n : g.nodes) {
                if (n.name == "JP-01") return true;
            }
        }
        return false;
    }, 8000));

    // Probe JP-01 (TEST-NET-2 times out within hard cap -> recorded as timeout = -1).
    cbs.on_test_single_node("JP-01");
    auto jp01_delay = [](const WorkbenchState& vm) -> std::int32_t {
        for (const auto& g : vm.groups) {
            for (const auto& n : g.nodes) {
                if (n.name == "JP-01") return n.delay_ms;
            }
        }
        return 0;
    };
    EXPECT_TRUE(wait_until([&](const WorkbenchState& vm) {
        return jp01_delay(vm) == -1;
    }, 8000));

    // Switch pages and trigger refresh_proxies -> cached timeout (-1) MUST survive!
    cbs.on_select_tab(UiTab::Profiles);
    cbs.on_select_tab(UiTab::Overview);
    cbs.on_select_tab(UiTab::Nodes);
    cbs.on_refresh_proxies();
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    {
        std::lock_guard lk(vm_mu);
        EXPECT_EQ(jp01_delay(latest_vm), -1);
    }

    controller.shutdown();
    ++g_passed;
}
#endif

void test_v024_regions_qr_aes_and_lan_transfer_server() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    // 1. All 31 regions classify_region + region_display_name + normalize_china_display_name
    constexpr std::array<std::pair<std::string_view, std::string_view>, 31> kExpectedZh{{
        {"CN", "中国大陆"}, {"HK", "中国香港"}, {"TW", "中国台湾"}, {"MO", "中国澳门"},
        {"EU", "欧盟"},     {"US", "美国"},     {"JP", "日本"},     {"SG", "新加坡"},
        {"KR", "韩国"},     {"UK", "英国"},     {"DE", "德国"},     {"FR", "法国"},
        {"CA", "加拿大"},   {"AU", "澳大利亚"}, {"NL", "荷兰"},     {"ID", "印度尼西亚"},
        {"IN", "印度"},     {"BR", "巴西"},     {"AR", "阿根廷"},   {"TR", "土耳其"},
        {"TH", "泰国"},     {"VN", "越南"},     {"MY", "马来西亚"}, {"PH", "菲律宾"},
        {"RU", "俄罗斯"},   {"CH", "瑞士"},     {"SE", "瑞典"},     {"PL", "波兰"},
        {"IT", "意大利"},   {"ES", "西班牙"},   {"AE", "阿联酋"},
    }};
    for (const auto& [code, zh] : kExpectedZh) {
        EXPECT_EQ(region_display_name(code, true), zh);
        EXPECT_TRUE(!region_display_name(code, false).empty());
        EXPECT_EQ(classify_region(std::string(zh) + " 01"), code);
    }
    EXPECT_EQ(normalize_china_display_name("香港 01"), "中国香港 01");
    EXPECT_EQ(normalize_china_display_name("中国香港 01"), "中国香港 01");
    EXPECT_EQ(normalize_china_display_name("台湾 01"), "中国台湾 01");
    EXPECT_EQ(normalize_china_display_name("中国台湾 01"), "中国台湾 01");
    EXPECT_EQ(normalize_china_display_name("澳门 01"), "中国澳门 01");
    EXPECT_EQ(normalize_china_display_name("大陆 01"), "中国大陆 01");

    // 2. QR matrix + AES-256-GCM + LanQrTransferServer single-use fetch & wrong-token rejection
    auto key = random_transfer_key();
    EXPECT_TRUE(key.has_value());
    const std::string plaintext = "PK\x03\x04" "cclash-lan-sync-test-archive-payload";
    const std::span<const std::uint8_t> pt(
        reinterpret_cast<const std::uint8_t*>(plaintext.data()), plaintext.size());
    auto encrypted = encrypt_aes256_gcm(pt, *key);
    EXPECT_TRUE(encrypted.has_value());

    LanQrTransferServer srv;
    auto started = srv.start(*encrypted, *key);
    if (!started) {
        // Offline host without non-loopback IPv4: still verify QR & AES roundtrip.
        auto qr = encode_qr_matrix("cclash-sync://v1?host=127.0.0.1:12345&t=abc&k=xyz");
        EXPECT_TRUE(qr.has_value() && qr->size >= 21);
        auto dec = decrypt_aes256_gcm(*encrypted, *key);
        EXPECT_TRUE(dec.has_value());
        EXPECT_EQ(std::string(reinterpret_cast<const char*>(dec->data()), dec->size()), plaintext);
        ++g_passed;
        return;
    }

    const std::string uri(srv.uri());
    const std::string host_lbl(srv.host_label());
    EXPECT_TRUE(uri.starts_with("cclash-sync://v1?host="));
    EXPECT_TRUE(srv.remaining_secs() > 0 && srv.remaining_secs() <= 180);
    EXPECT_TRUE(!srv.consumed());

    auto qr = encode_qr_matrix(uri);
    EXPECT_TRUE(qr.has_value() && qr->size >= 21 && qr->modules.size() == static_cast<size_t>(qr->size * qr->size));

    const auto colon = host_lbl.rfind(':');
    EXPECT_TRUE(colon != std::string::npos);
    const uint16_t port = static_cast<uint16_t>(std::stoi(host_lbl.substr(colon + 1)));
    const auto t_pos = uri.find("&t=");
    const auto k_pos = uri.find("&k=");
    EXPECT_TRUE(t_pos != std::string::npos && k_pos != std::string::npos && k_pos > t_pos);
    const std::string token = uri.substr(t_pos + 3, k_pos - (t_pos + 3));
    const std::string key_b64 = uri.substr(k_pos + 3);
    auto dec_key = base64url_decode(key_b64);
    EXPECT_TRUE(dec_key.has_value() && dec_key->size() == 32u);

    auto http_fetch = [&](const std::string& req_token) -> std::pair<int, std::vector<std::uint8_t>> {
        SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == INVALID_SOCKET) return {0, {}};
        sockaddr_in sa{};
        sa.sin_family = AF_INET;
        sa.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        sa.sin_port = htons(port);
        if (connect(s, reinterpret_cast<sockaddr*>(&sa), sizeof(sa)) != 0) {
            closesocket(s);
            return {0, {}};
        }
        const std::string req =
            "GET /transfer?t=" + req_token + " HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n";
        send(s, req.data(), static_cast<int>(req.size()), 0);
        std::string raw;
        char buf[4096];
        for (;;) {
            const int n = recv(s, buf, sizeof(buf), 0);
            if (n <= 0) break;
            raw.append(buf, static_cast<size_t>(n));
        }
        closesocket(s);
        const auto sp1 = raw.find(' ');
        const int code = (sp1 != std::string::npos && sp1 + 4 <= raw.size())
                             ? std::stoi(raw.substr(sp1 + 1, 3))
                             : 0;
        const auto sep = raw.find("\r\n\r\n");
        std::vector<std::uint8_t> body;
        if (sep != std::string::npos) {
            const auto* p = reinterpret_cast<const std::uint8_t*>(raw.data() + sep + 4);
            body.assign(p, p + (raw.size() - (sep + 4)));
        }
        return {code, std::move(body)};
    };

    // Wrong token -> rejected (403) and server remains unconsumed
    const auto [bad_code, bad_body] = http_fetch("wrong-token-value");
    EXPECT_EQ(bad_code, 403);
    EXPECT_TRUE(bad_body.empty());
    EXPECT_TRUE(!srv.consumed());

    // Valid token -> 200 OK, decrypts to exact plaintext, server marked consumed
    const auto [ok_code, ok_body] = http_fetch(token);
    EXPECT_EQ(ok_code, 200);
    auto decrypted = decrypt_aes256_gcm(ok_body, *dec_key);
    EXPECT_TRUE(decrypted.has_value());
    EXPECT_EQ(std::string(reinterpret_cast<const char*>(decrypted->data()), decrypted->size()), plaintext);
    EXPECT_TRUE(srv.consumed());

    // Second fetch with the SAME valid token -> rejected (single-use!)
    const auto [reuse_code, reuse_body] = http_fetch(token);
    EXPECT_EQ(reuse_code, 403);
    EXPECT_TRUE(reuse_body.empty());

    srv.stop();
    ++g_passed;
}

} // namespace

#ifdef CCLASH_UNIFIED_TESTS
int run_core_tests() {
#else
int main() {
#endif
    test_yyjson_roundtrip_and_stream_parsers();
    test_domain_helpers_sum_types_and_userinfo();
    test_miniz_zip_and_ccsetup2_overlay();
    test_task_runner_and_ring_buffer();
    test_yaml_engine_anchors_overrides_and_mihomo_check();
    test_profile_store_and_miniz_backup_zip();
    test_api_client_mock_loopback();
    test_ws_stream_mock_loopback();
    test_service_ipc_auth_and_401();
    test_system_proxy_matcher_and_updater_and_sha256();
    test_mcp_protocol_and_single_instance();
    test_subscriptions_rollback_and_exit_ip();
    test_rule_packs_and_tun_scope_model_and_synth();
    test_v4_28_atomic_packs_dry_detail_and_3stage_pipeline();
    test_v3_base64_uri_auto_conversion();
    test_v3_subscription_sanitizer_and_dangling_rules();
    test_v3_multi_sub_fusion_and_sticky_guard();
    test_v3_shadow_canary_and_last_known_good();
    test_v4_terms_localizer_and_dpapi_secrets();
    test_v4_quota_monitor_authoritative_and_url_invalid();
    test_v4_webdav_sync_end_to_end_and_security();
    test_onboarding_completed_upgrade_compat();
    test_v39_external_clash_importer_all_5_schemas_and_dedup();
    test_v39_dns_prober_wire_codec_strategy_and_yaml_synth();
    test_v39_selective_sync_and_unified_snapshots();
    test_v39_bilingual_terms_and_diagnostics();
    test_v39_sidebar_clamp_and_settings_json_roundtrip();
    test_w37_auto_update_settings_and_yaml_expiry_fallback();
    test_w40_traffic_stats_engine();
    test_w43_mainstream_website_prober();
    test_w48_favicon_cache_and_wic();
    test_v022_uu_remote_dns_policy_anytls_and_group_delay();
    test_v023_fixed_region_pinning_and_streaming_delay();
#ifdef CCLASH_UNIFIED_TESTS
    test_oobe_step1_next_auto_imports_checked_external_profiles();
    test_v024_antigravity_rules_and_delay_persistence();
#endif
    test_v024_regions_qr_aes_and_lan_transfer_server();
    benchmark_yyjson_connections_and_unordered_dense();

    std::cout << "cclash_core_tests: " << g_passed << " passed, " << g_failed << " failed\n";
    return g_failed == 0 ? 0 : 1;
}
