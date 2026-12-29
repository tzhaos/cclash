#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "cclash/domain/rules.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/os.hpp"

#ifdef _WIN32
#include <windows.h>
#endif

int run_core_tests();
int run_ui_headless_tests(const std::filesystem::path& renders_dir);

namespace {

#ifdef _WIN32
LONG WINAPI report_unhandled_exception(EXCEPTION_POINTERS* exception) {
    const auto& record = *exception->ExceptionRecord;
    const auto address = record.ExceptionAddress;
    HMODULE module = nullptr;
    char path[MAX_PATH]{};
    unsigned long long offset = 0;
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                               GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           static_cast<LPCSTR>(address), &module)) {
        offset = reinterpret_cast<std::uintptr_t>(address) - reinterpret_cast<std::uintptr_t>(module);
        GetModuleFileNameA(module, path, MAX_PATH);
    }
    std::fprintf(stderr, "[CRASH] Unhandled SEH exception code=0x%08lX addr=%p module=%s+0x%llX\n",
                 record.ExceptionCode, address, path[0] ? path : "?", offset);
    std::fflush(stderr);
    return EXCEPTION_CONTINUE_SEARCH;
}
#endif

int run_suite(const char* name, auto fn) {
    std::printf("[STEP] %s\n", name);
    try {
        return fn();
    } catch (const std::exception& e) {
        std::fprintf(stderr, "[FAIL] %s: %s\n", name, e.what());
    } catch (...) {
        std::fprintf(stderr, "[FAIL] %s: unknown exception\n", name);
    }
    std::fflush(stderr);
    return 1;
}

int run_real_mihomo_lifecycle_test() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    std::error_code ec;
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto temp_dir =
        std::filesystem::temp_directory_path(ec) / ("cclash_mihomo_integ_" + std::to_string(ticks));
    std::filesystem::create_directories(temp_dir, ec);

    struct Cleanup {
        std::filesystem::path dir;
        ~Cleanup() {
            std::error_code e;
            std::filesystem::remove_all(dir, e);
        }
    } cleanup{temp_dir};

    auto probed = discover_existing_core(temp_dir);
    if (!probed) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: built-in Mihomo not discovered\n";
        return 1;
    }
    ensure_bundled_geodata_seeded(probed->path, temp_dir);

    AppSettings settings;
    auto free_port = allocate_free_loopback_port();
    if (!free_port) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: allocate_free_loopback_port failed: "
                  << free_port.error() << "\n";
        return 1;
    }
    settings.mixed_port = *free_port;
    settings.mode = ProxyMode::Rule;
    settings.tun_enabled = false;
    settings.system_proxy_enabled = false;

    KernelSupervisor mgr;

    auto started = mgr.start(probed->path, temp_dir, generate_minimal_fallback_yaml(), settings);
    if (!started) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: start failed: " << started.error() << "\n";
        return 1;
    }

    if (!mgr.is_running() || !mgr.running_info() || started->pid == 0 || started->secret.size() != 32 ||
        !started->controller_addr.starts_with("127.0.0.1:") || started->version != probed->version ||
        started->runtime_yaml_path != temp_dir / "runtime.yaml") {
        std::cerr << "[FAIL] real_mihomo_lifecycle: unexpected process or controller information\n";
        return 1;
    }

    auto api = KernelRpcClient::create(started->controller_addr, started->secret);
    if (!api) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: KernelRpcClient::create failed: " << api.error() << "\n";
        return 1;
    }

    auto ver = api->get_version();
    if (!ver || ver->empty()) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: get_version failed\n";
        return 1;
    }

    auto proxies = api->get_proxies();
    if (!proxies) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: get_proxies failed: " << proxies.error() << "\n";
        return 1;
    }

    if (auto r = api->patch_mode(ProxyMode::Global); !r) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: patch_mode(Global) failed: " << r.error() << "\n";
        return 1;
    }
    auto cfg1 = api->get_configs_summary();
    if (!cfg1 || cfg1->mode != ProxyMode::Global) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: mode did not switch to Global\n";
        return 1;
    }

    if (auto r = api->patch_mode(ProxyMode::Rule); !r) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: patch_mode(Rule) failed: " << r.error() << "\n";
        return 1;
    }
    auto cfg2 = api->get_configs_summary();
    if (!cfg2 || cfg2->mode != ProxyMode::Rule) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: mode did not switch back to Rule\n";
        return 1;
    }

    mgr.stop();
    if (mgr.is_running() || mgr.running_info()) {
        std::cerr << "[FAIL] real_mihomo_lifecycle: core still running after stop()\n";
        return 1;
    }

    std::cout << "[PASS] real_mihomo_lifecycle: " << *ver
              << " (port=" << settings.mixed_port
              << ", proxies=" << proxies->nodes.size()
              << ", mode=Global->Rule, clean stop)\n";
    return 0;
}

int run_real_mihomo_rulepacks_and_tun_scope_test() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    std::error_code ec;
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto temp_dir =
        std::filesystem::temp_directory_path(ec) / ("cclash_mihomo_rp_tun_" + std::to_string(ticks));
    std::filesystem::create_directories(temp_dir, ec);

    struct Cleanup {
        std::filesystem::path dir;
        ~Cleanup() {
            std::error_code e;
            std::filesystem::remove_all(dir, e);
        }
    } cleanup{temp_dir};

    auto probed = discover_existing_core(temp_dir);
    if (!probed) {
        std::cerr << "[FAIL] real_mihomo_rulepacks_tun: built-in Mihomo not discovered\n";
        return 1;
    }
    ensure_bundled_geodata_seeded(probed->path, temp_dir);

    const std::string rich_profile = R"(proxies: []
proxy-groups:
  - name: 节点选择
    type: select
    proxies: [DIRECT, REJECT]
  - name: GitHub
    type: select
    proxies: [DIRECT, REJECT]
  - name: AI 服务
    type: select
    proxies: [DIRECT, REJECT]
  - name: 电报消息
    type: select
    proxies: [DIRECT, REJECT]
rules:
  - MATCH,节点选择
)";

    auto verify_case = [&](const char* label, std::string_view profile_yaml, const AppSettings& st) -> bool {
        const std::string yaml = synthesize_runtime_yaml(profile_yaml, st, "127.0.0.1:49876", "test-sec");
        const auto cfg_path = temp_dir / (std::string(label) + ".yaml");
        if (auto wr = write_atomic_string(cfg_path, yaml); !wr) {
            std::cerr << "[FAIL] " << label << ": write failed: " << wr.error() << "\n";
            return false;
        }
        auto res = KernelSupervisor::test_config(probed->path, temp_dir, cfg_path);
        if (!res) {
            std::cerr << "[FAIL] " << label << ": Mihomo rejected YAML: " << res.error() << "\n";
            return false;
        }
        return true;
    };

    // Case 1: All 6 Rule Packs active + TUN Whitelist multi-entry
    {
        AppSettings st;
        st.tun_enabled = true;
        st.tun_scope_mode = TunScopeMode::Whitelist;
        st.tun_scope_entries = {
            TunScopeEntry{TunScopeEntryKind::Process, "git.exe", ""},
            TunScopeEntry{TunScopeEntryKind::Process, "ssh.exe", ""},
            TunScopeEntry{TunScopeEntryKind::Process, "claude.exe", ""},
            TunScopeEntry{TunScopeEntryKind::Cidr, "140.82.112.0/20", "GitHub SSH"},
        };
        st.custom_rules = {CustomRule{"DOMAIN-SUFFIX", "internal.corp.example", "DIRECT", true}};
        st.rule_packs = {
            {"tencent", RulePackMode::Direct, ""},
            {"github", RulePackMode::Proxy, ""},
            {"google", RulePackMode::Proxy, ""},
            {"ai_cli", RulePackMode::Proxy, ""},
            {"telegram", RulePackMode::Proxy, ""},
            {"steam", RulePackMode::Proxy, ""},
        };
        if (!verify_case("case1_all6_whitelist_multi", rich_profile, st)) return 1;
    }

    // Case 2: TUN Whitelist 1-entry + Steam Direct
    {
        AppSettings st;
        st.tun_enabled = true;
        st.tun_scope_mode = TunScopeMode::Whitelist;
        st.tun_scope_entries = {TunScopeEntry{TunScopeEntryKind::Process, "git.exe", ""}};
        st.rule_packs = {
            {"tencent", RulePackMode::Direct, ""},
            {"github", RulePackMode::Proxy, ""},
            {"google", RulePackMode::Off, ""},
            {"ai_cli", RulePackMode::Off, ""},
            {"telegram", RulePackMode::Off, ""},
            {"steam", RulePackMode::Direct, ""},
        };
        if (!verify_case("case2_whitelist_single_steam_direct", rich_profile, st)) return 1;
    }

    // Case 3: TUN Blacklist + minimal fallback profile
    {
        AppSettings st;
        st.tun_enabled = true;
        st.tun_scope_mode = TunScopeMode::Blacklist;
        st.tun_scope_entries = {
            TunScopeEntry{TunScopeEntryKind::Process, "WeChat.exe", ""},
            TunScopeEntry{TunScopeEntryKind::Cidr, "10.0.0.0/8", "RFC1918"},
            TunScopeEntry{TunScopeEntryKind::Cidr, "192.168.0.0/16", "RFC1918"},
        };
        if (!verify_case("case3_blacklist_fallback_proxy", generate_minimal_fallback_yaml(), st)) return 1;
    }

    // Case 4: TUN Whitelist pure-CIDR + IPv6 CIDR
    {
        AppSettings st;
        st.tun_enabled = true;
        st.tun_scope_mode = TunScopeMode::Whitelist;
        st.tun_scope_entries = {
            TunScopeEntry{TunScopeEntryKind::Cidr, "140.82.112.0/20", "GitHub SSH"},
            TunScopeEntry{TunScopeEntryKind::Cidr, "2001:db8::/32", "IPv6 Test"},
        };
        if (!verify_case("case4_whitelist_pure_cidr_v6", generate_minimal_fallback_yaml(), st)) return 1;
    }

    std::cout << "[PASS] real_mihomo_rulepacks_and_tun_scope: 4/4 synthesized YAMLs validated by Mihomo\n";
    return 0;
}

int run_real_tun_service_ipc_handover_test() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;

    std::error_code ec;
    const auto ticks = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto temp_dir =
        std::filesystem::temp_directory_path(ec) / ("cclash_tun_ipc_integ_" + std::to_string(ticks));
    std::filesystem::create_directories(temp_dir, ec);
    const auto token_path = temp_dir / "service.token";

    auto ipc_port = allocate_free_loopback_port();
    if (!ipc_port) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: allocate_free_loopback_port (ipc) failed: "
                  << ipc_port.error() << "\n";
        std::filesystem::remove_all(temp_dir, ec);
        return 1;
    }
    const std::string ipc_addr = "127.0.0.1:" + std::to_string(*ipc_port);
    auto stop_flag = std::make_shared<std::atomic<bool>>(false);

    struct Cleanup {
        std::string addr;
        std::filesystem::path token;
        std::filesystem::path dir;
        std::shared_ptr<std::atomic<bool>> stop;
        std::jthread server_thread;
        ~Cleanup() {
            (void)client_service_stop_core_on(addr, token);
            if (stop) stop->store(true, std::memory_order_release);
            if (server_thread.joinable()) server_thread.join();
            std::error_code e;
            std::filesystem::remove_all(dir, e);
        }
    } cleanup{ipc_addr, token_path, temp_dir, stop_flag, {}};

    cleanup.server_thread = std::jthread([ipc_addr, token_path, stop_flag]() {
        (void)run_tun_service_ipc_server_on(ipc_addr, token_path, stop_flag);
    });

    // Poll until IPC server responds (!running)
    std::optional<ServiceHealth> initial_health;
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(3000);
    while (std::chrono::steady_clock::now() < deadline) {
        if (auto h = client_probe_service_on(ipc_addr, token_path); h.has_value()) {
            initial_health = std::move(h);
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(40));
    }
    if (!initial_health) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: service IPC did not become ready within 3000ms\n";
        return 1;
    }
    if (initial_health->running) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: expected initial running==false\n";
        return 1;
    }

    // Verify token_path exists and is readable with FILE_GENERIC_READ and contains 64 hex chars
    if (!std::filesystem::exists(token_path, ec)) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: token_path missing\n";
        return 1;
    }
    auto tok_res = read_text_file(token_path);
    if (!tok_res) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: read_text_file(token_path) failed: "
                  << tok_res.error() << "\n";
        return 1;
    }
    const std::string_view tok_trimmed = trim_sv(*tok_res);
    bool tok_valid_hex = (tok_trimmed.size() == 64u);
    for (char ch : tok_trimmed) {
        if (!std::isxdigit(static_cast<unsigned char>(ch))) {
            tok_valid_hex = false;
            break;
        }
    }
    if (!tok_valid_hex) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: invalid service token (len="
                  << tok_trimmed.size() << ")\n";
        return 1;
    }

    // Start Mihomo via service IPC with multi-subscription fusion enabled
    auto probed = discover_existing_core(temp_dir);
    if (!probed) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: built-in Mihomo not discovered\n";
        return 1;
    }
    ensure_bundled_geodata_seeded(probed->path, temp_dir);

    auto mixed_port = allocate_free_loopback_port();
    if (!mixed_port) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: allocate_free_loopback_port (mixed) failed: "
                  << mixed_port.error() << "\n";
        return 1;
    }
    AppSettings st;
    st.mixed_port = *mixed_port;
    st.mode = ProxyMode::Rule;
    st.tun_enabled = false;
    st.system_proxy_enabled = false;
    st.multi_sub_fusion_enabled = true;

    const std::string primary_yaml = generate_minimal_fallback_yaml();
    const std::string backup_yaml = R"(proxies:
  - name: IPC-Backup-Node-01
    type: socks5
    server: 127.0.0.1
    port: 1080
proxy-groups:
  - name: 节点选择
    type: select
    proxies:
      - IPC-Backup-Node-01
      - DIRECT
rules:
  - MATCH,节点选择
)";
    const std::vector<SubscriptionSource> extra_sources{
        SubscriptionSource{
            "sub-backup-1",
            "Backup Relay",
            SubscriptionFusionRole::Backup,
            backup_yaml,
            false,
        },
    };

    auto started = client_service_start_core_on(
        ipc_addr, token_path, probed->path, temp_dir, primary_yaml, st, extra_sources, false);
    if (!started) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: client_service_start_core_on failed: "
                  << started.error() << "\n";
        return 1;
    }

    auto running_health = client_probe_service_on(ipc_addr, token_path);
    if (!running_health || !running_health->running || !running_health->info ||
        running_health->info->controller_addr.empty() || running_health->info->secret.empty()) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: probe after start did not report running info\n";
        return 1;
    }

    auto api = KernelRpcClient::create(running_health->info->controller_addr, running_health->info->secret);
    if (!api) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: KernelRpcClient::create failed: "
                  << api.error() << "\n";
        return 1;
    }
    auto ver = api->get_version();
    if (!ver || ver->empty()) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: /version failed\n";
        return 1;
    }
    auto proxies = api->get_proxies();
    if (!proxies) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: /proxies failed: " << proxies.error() << "\n";
        return 1;
    }

    auto stopped = client_service_stop_core_on(ipc_addr, token_path);
    if (!stopped) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: client_service_stop_core_on failed: "
                  << stopped.error() << "\n";
        return 1;
    }
    auto stopped_health = client_probe_service_on(ipc_addr, token_path);
    if (!stopped_health || stopped_health->running) {
        std::cerr << "[FAIL] real_tun_service_ipc_handover: expected running==false after stop\n";
        return 1;
    }

    stop_flag->store(true, std::memory_order_release);
    if (cleanup.server_thread.joinable()) cleanup.server_thread.join();

    std::cout << "[PASS] real_tun_service_ipc_handover: " << *ver
              << " (ipc=" << ipc_addr
              << ", token=64hex, fused_extra=1, proxies=" << proxies->nodes.size()
              << ", clean handover stop)\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::setvbuf(stderr, nullptr, _IONBF, 0);
    std::cout << std::unitbuf;
    std::cerr << std::unitbuf;
    std::set_terminate([] {
        std::fprintf(stderr, "[FATAL] std::terminate called\n");
        std::fflush(stderr);
        std::_Exit(3);
    });
#ifdef _WIN32
    SetUnhandledExceptionFilter(report_unhandled_exception);
#endif

    std::error_code ec;
    std::filesystem::path renders_dir =
        std::filesystem::temp_directory_path(ec) / "cclash_headless_renders";
    if (ec || renders_dir.empty()) {
        renders_dir = std::filesystem::current_path(ec) / "cclash_headless_renders";
    }
    if (argc >= 2 && argv[1][0] != '\0') {
        renders_dir = std::filesystem::path(argv[1]);
    }
    std::filesystem::create_directories(renders_dir, ec);
    if (ec) {
        std::cerr << "[FAIL] cclash_tests: failed to create renders dir '"
                  << renders_dir.string() << "': " << ec.message() << "\n";
        return 1;
    }

    int rc = 0;
    rc |= run_suite("run_core_tests", run_core_tests);
    rc |= run_suite("run_ui_headless_tests", [&] { return run_ui_headless_tests(renders_dir); });
    rc |= run_suite("run_real_mihomo_lifecycle_test", run_real_mihomo_lifecycle_test);
    rc |= run_suite("run_real_mihomo_rulepacks_and_tun_scope_test", run_real_mihomo_rulepacks_and_tun_scope_test);
    rc |= run_suite("run_real_tun_service_ipc_handover_test", run_real_tun_service_ipc_handover_test);

    if (rc == 0) {
        std::cout << "[PASS] ALL cclash_tests suites passed (core + ui_headless + real_mihomo_lifecycle + real_mihomo_rulepacks_tun + real_tun_service_ipc_handover)\n";
    } else {
        std::cerr << "[FAIL] cclash_tests had failures\n";
    }
    return rc;
}
