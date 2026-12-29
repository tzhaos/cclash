#include "state_projector.hpp"

import cclash.core;
import std;

namespace {

int g_passed = 0;
int g_failed = 0;

void check_impl(bool cond, std::string_view expr, int line) {
    if (!cond) {
        throw std::runtime_error(std::format("Assertion failed at line {}: {}", line, expr));
    }
}

void run_test(std::string_view name, void (*fn)()) {
    try {
        fn();
        ++g_passed;
        std::println("[PASS] {}", name);
    } catch (const std::exception& ex) {
        ++g_failed;
        std::println(std::cerr, "[FAIL] {}: {}", name, ex.what());
    }
}

std::filesystem::path pick_writable_temp_root() {
    std::error_code ec;
    auto sys_tmp = std::filesystem::temp_directory_path(ec);
    if (!ec && !sys_tmp.empty() && std::filesystem::is_directory(sys_tmp, ec)) {
        return sys_tmp;
    }
    const std::filesystem::path android_tmp("/data/local/tmp");
    if (std::filesystem::is_directory(android_tmp, ec)) {
        return android_tmp;
    }
    return std::filesystem::current_path(ec);
}

struct TempDirGuard {
    std::filesystem::path dir;
    explicit TempDirGuard(std::string_view suffix) {
        std::error_code ec;
        const auto ticks = static_cast<std::uint64_t>(
            std::chrono::steady_clock::now().time_since_epoch().count());
        dir = pick_writable_temp_root() /
              cbase::path_from_utf8(std::format("cclash_core_portable_{}_{}", ticks, suffix));
        std::filesystem::remove_all(dir, ec);
        std::filesystem::create_directories(dir, ec);
    }
    ~TempDirGuard() {
        if (!dir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(dir, ec);
        }
    }
};

constexpr std::string_view kSampleBaseYaml = R"yaml(
proxies:
  - name: "HK-01"
    type: ss
    server: 1.1.1.1
    port: 443
    cipher: aes-256-gcm
    password: secret
  - name: "US-01"
    type: ss
    server: 2.2.2.2
    port: 443
    cipher: aes-256-gcm
    password: secret
  - name: "US-02"
    type: ss
    server: 2.2.2.3
    port: 443
    cipher: aes-256-gcm
    password: secret
  - name: "JP-01"
    type: ss
    server: 3.3.3.3
    port: 443
    cipher: aes-256-gcm
    password: secret
proxy-groups:
  - name: "Proxy"
    type: select
    proxies:
      - HK-01
      - US-01
      - US-02
      - JP-01
rules:
  - DOMAIN-SUFFIX,example.org,Proxy
  - MATCH,Proxy
)yaml";

void test_platform_network_defaults() {
    using namespace cclash::domain;
    using cclash::engine::load_settings;
    TempDirGuard tmp("platform_defaults");
    const auto win = load_settings(tmp.dir, TargetPlatform::Windows);
    const auto android = load_settings(tmp.dir, TargetPlatform::Android);
    check_impl(win.tun_stack == TunStack::Mixed && win.find_process_mode == FindProcessMode::Strict,
               "Windows defaults", __LINE__);
    check_impl(android.tun_stack == TunStack::GVisor && android.find_process_mode == FindProcessMode::Always,
               "Android defaults", __LINE__);
    const auto yaml = cclash::engine::synthesize_runtime_yaml(
        kSampleBaseYaml, android, "127.0.0.1:19090", "test", {}, false, TargetPlatform::Android);
    check_impl(yaml.contains("  stack: gvisor") && yaml.contains("find-process-mode: always"),
               "Android YAML defaults", __LINE__);
    const auto read = [&](std::string_view json) {
        check_impl(cclash::infra::write_atomic_string(tmp.dir / "settings.json", json).has_value(),
                   "write test settings", __LINE__);
        return load_settings(tmp.dir, TargetPlatform::Android);
    };
    const auto stack = read(R"({"tun_stack":"mixed"})");
    check_impl(stack.tun_stack == TunStack::Mixed && stack.find_process_mode == FindProcessMode::Always,
               "Explicit mixed, absent process mode", __LINE__);
    const auto mode = read(R"({"find_process_mode":"strict"})");
    check_impl(mode.tun_stack == TunStack::GVisor && mode.find_process_mode == FindProcessMode::Strict,
               "Absent stack, explicit strict", __LINE__);
    const auto both = read(R"({"tun_stack":"system","find_process_mode":"off"})");
    check_impl(both.tun_stack == TunStack::System && both.find_process_mode == FindProcessMode::Off,
               "Explicit settings survive reload", __LINE__);
}

void test_dual_platform_rule_packs_and_yaml_synthesis() {
    const auto packs = cclash::domain::builtin_rule_packs();
    check_impl(packs.size() == 28, "28 builtin rule packs", __LINE__);

    cclash::domain::AppSettings settings;
    settings.mixed_port = 7897;
    settings.custom_rules_enabled = true;
    settings.builtin_rules_enabled = true;
    settings.subscription_rules_enabled = true;
    settings.custom_rules.push_back(cclash::domain::CustomRule{
        "DOMAIN-SUFFIX", "internal.lab", "DIRECT", true});

    // Enable all 28 packs (keep default mode if non-Off, else Direct) to exercise all 59 process entries.
    settings.rule_packs = cclash::domain::default_rule_pack_configs();
    for (auto& pack : settings.rule_packs) {
        if (pack.mode == cclash::domain::RulePackMode::Off) {
            pack.mode = cclash::domain::RulePackMode::Direct;
        }
    }

    const std::string win_yaml = cclash::engine::synthesize_runtime_yaml(
        kSampleBaseYaml,
        settings,
        "127.0.0.1:19090",
        "win-secret",
        {},
        false,
        cclash::domain::TargetPlatform::Windows);

    const std::string android_yaml = cclash::engine::synthesize_runtime_yaml(
        kSampleBaseYaml,
        settings,
        "127.0.0.1:19090",
        "android-secret",
        {},
        false,
        cclash::domain::TargetPlatform::Android);

    check_impl(cclash::engine::validate_clash_yaml(win_yaml).has_value(), "win_yaml valid", __LINE__);
    check_impl(cclash::engine::validate_clash_yaml(android_yaml).has_value(), "android_yaml valid", __LINE__);

    // Windows YAML contains Windows .exe process rules and NO Android package names
    check_impl(win_yaml.find("PROCESS-NAME,WeChat.exe,DIRECT") != std::string::npos, "win has WeChat.exe", __LINE__);
    check_impl(win_yaml.find("PROCESS-NAME,Feishu.exe,DIRECT") != std::string::npos, "win has Feishu.exe", __LINE__);
    check_impl(win_yaml.find("PROCESS-NAME,tailscaled.exe,DIRECT") != std::string::npos, "win has tailscaled.exe", __LINE__);
    check_impl(win_yaml.find("com.tencent.mm") == std::string::npos, "win lacks com.tencent.mm", __LINE__);

    // Android YAML contains ZERO .exe process rules and expands Android packages
    check_impl(android_yaml.find(".exe") == std::string::npos, "android has zero .exe", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.tencent.mm,DIRECT") != std::string::npos, "android has com.tencent.mm", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.tencent.mobileqq,DIRECT") != std::string::npos, "android has com.tencent.mobileqq", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.tencent.wework,DIRECT") != std::string::npos, "android has com.tencent.wework", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.tencent.wemeet.app,DIRECT") != std::string::npos, "android has com.tencent.wemeet.app", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.tencent.qqmusic,DIRECT") != std::string::npos, "android has com.tencent.qqmusic", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.ss.android.lark,DIRECT") != std::string::npos, "android has com.ss.android.lark", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.alibaba.android.rimet,DIRECT") != std::string::npos, "android has com.alibaba.android.rimet", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,cn.wps.moffice_eng,DIRECT") != std::string::npos, "android has cn.wps.moffice_eng", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.tailscale.ipn,DIRECT") != std::string::npos, "android has com.tailscale.ipn", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.zerotier.one,DIRECT") != std::string::npos, "android has com.zerotier.one", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.eg.android.AlipayGphone,DIRECT") != std::string::npos, "android has Alipay", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.taobao.taobao,DIRECT") != std::string::npos, "android has Taobao", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.jingdong.app.mall,DIRECT") != std::string::npos, "android has JD", __LINE__);
    check_impl(android_yaml.find("PROCESS-NAME,com.xunmeng.pinduoduo,DIRECT") != std::string::npos, "android has PDD", __LINE__);

    // Domain / GeoSite / GeoIP / IP-CIDR & 3-stage pipeline ordering are 100% shared
    const auto p_custom = android_yaml.find("DOMAIN-SUFFIX,internal.lab,DIRECT");
    const auto p_builtin = android_yaml.find("GEOSITE,tencent,DIRECT");
    const auto p_sub = android_yaml.find("DOMAIN-SUFFIX,example.org,Proxy");
    check_impl(p_custom != std::string::npos, "stage 1 custom rule present", __LINE__);
    check_impl(p_builtin != std::string::npos, "stage 2 builtin geosite present", __LINE__);
    check_impl(p_sub != std::string::npos, "stage 3 sub rule present", __LINE__);
    check_impl(p_custom < p_builtin && p_builtin < p_sub, "3-stage pipeline order preserved", __LINE__);
    check_impl(android_yaml.find("IP-CIDR,100.64.0.0/10,DIRECT,no-resolve") != std::string::npos, "shared CIDR", __LINE__);
    check_impl(android_yaml.find("GEOIP,private,DIRECT,no-resolve") != std::string::npos, "shared GEOIP", __LINE__);
}

void test_uri_subscription_decode_and_multi_sub_fusion() {
    const std::string raw_uris =
        "vless://11111111-2222-3333-4444-555555555555@us-edge.example.com:443"
        "?security=tls&sni=us-edge.example.com&type=ws&path=%2Fws&fp=chrome#US-VLESS-01\n"
        "hysteria2://hy2pass@jp-edge.example.com:8443?sni=jp-edge.example.com&insecure=0#JP-HY2-01\n"
        "trojan://trojanpass@sg-edge.example.com:443?sni=sg-edge.example.com#SG-TROJAN-01\n";

    const std::string b64_sub = cclash::infra::base64_encode(std::span<const std::uint8_t>(
        reinterpret_cast<const std::uint8_t*>(raw_uris.data()), raw_uris.size()));

    auto converted = cclash::engine::try_convert_uri_subscription_to_yaml(b64_sub);
    check_impl(converted.has_value(), "try_convert_uri_subscription_to_yaml ok", __LINE__);
    check_impl(cclash::engine::validate_clash_yaml(*converted).has_value(), "converted YAML valid", __LINE__);
    check_impl(cclash::engine::count_yaml_proxies(*converted) == 3, "decoded 3 proxies", __LINE__);

    const auto endpoints = cclash::engine::extract_yaml_node_endpoints(*converted);
    check_impl(endpoints.size() == 3, "extracted 3 endpoints", __LINE__);
    bool saw_vless = false;
    bool saw_hy2 = false;
    bool saw_trojan = false;
    for (const auto& ep : endpoints) {
        if (ep.name == "US-VLESS-01" && ep.node_type == "vless" && ep.port == 443) saw_vless = true;
        if (ep.name == "JP-HY2-01" && ep.node_type == "hysteria2" && ep.port == 8443) saw_hy2 = true;
        if (ep.name == "SG-TROJAN-01" && ep.node_type == "trojan" && ep.port == 443) saw_trojan = true;
    }
    check_impl(saw_vless && saw_hy2 && saw_trojan, "all 3 URI protocols decoded", __LINE__);

    // Multi-subscription fusion with backup enabled explicitly
    cclash::domain::AppSettings settings;
    settings.multi_sub_fusion_enabled = true;
    settings.auto_failover_backup = true;

    const std::vector<cclash::engine::SubscriptionSource> extras = {
        cclash::engine::SubscriptionSource{
            "sub_backup",
            "BackupProvider",
            cclash::domain::SubscriptionFusionRole::Backup,
            *converted,
            false,
        },
    };

    const std::string fused = cclash::engine::synthesize_runtime_yaml(
        kSampleBaseYaml,
        settings,
        "127.0.0.1:19091",
        "fusion-secret",
        extras,
        false,
        cclash::domain::TargetPlatform::Android);

    check_impl(cclash::engine::validate_clash_yaml(fused).has_value(), "fused YAML valid", __LINE__);
    check_impl(cclash::engine::count_yaml_proxies(fused) == 7, "4 primary + 3 backup = 7 proxies", __LINE__);
    const auto groups = cclash::engine::extract_yaml_proxy_groups(fused);
    const bool has_cross_failover =
        std::find(groups.begin(), groups.end(), "跨订阅自动") != groups.end();
    check_impl(has_cross_failover, "multi-sub failover group synthesized", __LINE__);
    check_impl(fused.find("US-VLESS-01") != std::string::npos, "fused contains backup VLESS node", __LINE__);
    check_impl(fused.find("JP-HY2-01") != std::string::npos, "fused contains backup HY2 node", __LINE__);
}

void test_fixed_region_managed_proxy_group() {
    cclash::domain::AppSettings settings;
    settings.region_lock_scope = cclash::domain::RegionLockScope::CurrentSubscription;
    settings.region_lock_switch = cclash::domain::RegionLockSwitchMode::FailoverOnly;
    settings.region_lock_exhausted = cclash::domain::RegionLockExhaustedPolicy::StrictBlock;
    settings.sticky_target_region = "US";
    settings.primary_locked_region = "JP";

    const std::string yaml = cclash::engine::synthesize_runtime_yaml(
        kSampleBaseYaml,
        settings,
        "127.0.0.1:19092",
        "region-secret",
        {},
        false,
        cclash::domain::TargetPlatform::Android);

    check_impl(cclash::engine::validate_clash_yaml(yaml).has_value(), "region YAML valid", __LINE__);
    const auto groups = cclash::engine::extract_yaml_proxy_groups(yaml);
    const bool has_sticky = std::find(groups.begin(), groups.end(), "固定地区") != groups.end();
    check_impl(has_sticky, "managed 固定地区 group generated", __LINE__);
    check_impl(yaml.find("US-01") != std::string::npos && yaml.find("US-02") != std::string::npos,
               "US nodes present", __LINE__);
    check_impl(yaml.find("__cclash_primary_lock__") != std::string::npos,
               "primary region lock group generated", __LINE__);
    // StrictBlock appends REJECT to the managed group
    check_impl(yaml.find("REJECT") != std::string::npos, "StrictBlock REJECT present", __LINE__);

    // Conservative defaults invariant check
    cclash::domain::AppSettings defaults;
    check_impl(!defaults.auto_update_subscriptions, "auto_update_subscriptions default false", __LINE__);
    check_impl(!defaults.auto_failover_backup, "auto_failover_backup default false", __LINE__);
}

void test_webdav_snapshot_zip_roundtrip_and_zero_secret_leak() {
    TempDirGuard src_tmp("webdav_src");
    TempDirGuard dst_tmp("webdav_dst");

    // 1. Seed source data directory with profile & settings containing a WebDAV secret
    cclash::engine::ProfileStore src_store(src_tmp.dir);
    auto saved_prof = src_store.save_profile(
        std::nullopt,
        "PortableSub",
        "https://example.com/sub.yaml",
        kSampleBaseYaml,
        std::nullopt,
        24);
    check_impl(saved_prof.has_value(), "save source profile", __LINE__);

    cclash::domain::AppSettings src_settings;
    src_settings.mixed_port = 8899;
    src_settings.active_profile_id = saved_prof->id;
    src_settings.custom_rules.push_back(cclash::domain::CustomRule{
        "DOMAIN", "portable-sync.example.com", "DIRECT", true});
    src_settings.webdav.enabled = true;
    src_settings.webdav.url = "https://dav.example.com/cclash/";
    src_settings.webdav.username = "alice";
    src_settings.webdav.password_encrypted = "TOP_SECRET_WEBDAV_CIPHER_NEVER_SYNC";
    check_impl(cclash::engine::save_settings(src_tmp.dir, src_settings).has_value(), "save src settings", __LINE__);

    // 2. Build portable sync ZIP in memory
    std::uint32_t profile_count = 0;
    auto zip_bytes = cclash::engine::build_portable_sync_zip_bytes(src_tmp.dir, src_settings, &profile_count);
    check_impl(zip_bytes.has_value() && !zip_bytes->empty(), "build_portable_sync_zip_bytes ok", __LINE__);
    check_impl(profile_count == 1, "profile_count == 1", __LINE__);

    // 3. Inspect ZIP contents directly: verify ZERO WebDAV credentials or machine-local fields leaked!
    auto zip_map = cbase::extract_zip_bytes_to_map(*zip_bytes);
    check_impl(zip_map.has_value(), "extract_zip_bytes_to_map ok", __LINE__);
    check_impl(zip_map->contains("portable_settings.json"), "has portable_settings.json", __LINE__);
    check_impl(zip_map->contains("profiles.json"), "has profiles.json", __LINE__);

    const auto& ps_bytes = zip_map->at("portable_settings.json");
    const std::string ps_str(reinterpret_cast<const char*>(ps_bytes.data()), ps_bytes.size());
    check_impl(ps_str.find("TOP_SECRET_WEBDAV_CIPHER_NEVER_SYNC") == std::string::npos,
               "WebDAV password never in ZIP", __LINE__);
    check_impl(ps_str.find("password_encrypted") == std::string::npos,
               "password_encrypted key stripped from ZIP", __LINE__);
    check_impl(ps_str.find("\"webdav\"") == std::string::npos,
               "webdav block stripped from ZIP", __LINE__);
    check_impl(ps_str.find("\"core_path\"") == std::string::npos,
               "core_path stripped from ZIP", __LINE__);

    // 4. Record & restore snapshot on destination device (preserving local port & local WebDAV creds)
    cclash::domain::AppSettings dst_local;
    dst_local.mixed_port = 7897; // Must be preserved when sync_local_settings == false
    dst_local.webdav.enabled = true;
    dst_local.webdav.url = "https://dav.example.com/cclash/";
    dst_local.webdav.username = "bob";
    dst_local.webdav.password_encrypted = "LOCAL_DEVICE_OWN_CREDENTIAL";
    dst_local.webdav.sync_profiles = true;
    dst_local.webdav.sync_rules = true;
    dst_local.webdav.sync_dns = true;
    dst_local.webdav.sync_local_settings = false;
    check_impl(cclash::engine::save_settings(dst_tmp.dir, dst_local).has_value(), "save dst settings", __LINE__);

    auto recorded = cclash::engine::record_sync_snapshot(
        dst_tmp.dir, "Android-Test-Device", true, src_settings, profile_count, *zip_bytes, true);
    check_impl(recorded.has_value(), "record_sync_snapshot ok", __LINE__);

    const auto snaps = cclash::engine::list_sync_snapshots(dst_tmp.dir);
    check_impl(snaps.size() == 1 && snaps.front().id == recorded->id, "list_sync_snapshots ok", __LINE__);

    auto restored = cclash::engine::restore_sync_snapshot(dst_tmp.dir, recorded->id, dst_local);
    check_impl(restored.has_value(), "restore_sync_snapshot ok", __LINE__);

    // Verify selective merge: synced rules + profiles applied; local port & WebDAV secret preserved!
    check_impl(restored->mixed_port == 7897, "local mixed_port preserved", __LINE__);
    check_impl(restored->webdav.password_encrypted == "LOCAL_DEVICE_OWN_CREDENTIAL",
               "local WebDAV credential preserved", __LINE__);
    check_impl(restored->custom_rules.size() == 1 &&
                   restored->custom_rules.front().payload == "portable-sync.example.com",
               "remote custom rules restored", __LINE__);

    cclash::engine::ProfileStore dst_store(dst_tmp.dir);
    auto dst_profiles = dst_store.list();
    check_impl(dst_profiles.has_value() && dst_profiles->size() == 1, "remote profile restored", __LINE__);
    auto dst_yaml = dst_store.read_yaml(dst_profiles->front().id);
    check_impl(dst_yaml.has_value() && dst_yaml->find("HK-01") != std::string::npos,
               "restored profile YAML intact", __LINE__);

    // Security baseline: reject public plaintext http:// WebDAV URLs
    check_impl(!cclash::infra::is_https_or_private_lan_url("http://public-dav.example.com/cclash"),
               "reject public http webdav", __LINE__);
    check_impl(cclash::infra::is_https_or_private_lan_url("https://public-dav.example.com/cclash"),
               "allow public https webdav", __LINE__);
    check_impl(cclash::infra::is_https_or_private_lan_url("http://192.168.1.10:5005/cclash"),
               "allow private LAN http webdav", __LINE__);
}

void test_kernel_engine_contract() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    // 1. Concrete KernelEngine idle state semantics
    KernelEngine kernel;
    check_impl(kernel.engine_name() == "Mihomo v1.19.36", "engine_name == Mihomo v1.19.36", __LINE__);
    check_impl(!kernel.is_running(), "idle kernel not running", __LINE__);
    check_impl(!kernel.running_info().has_value(), "idle kernel has no running_info", __LINE__);

    // 2. Error handling when not running
    const auto stopped = kernel.set_mode(ProxyMode::Global);
    check_impl(!stopped && stopped.error() == "Mihomo is not running", "set_mode stopped error", __LINE__);
    check_impl(!kernel.set_tun(true, TunStack::Mixed).has_value(), "set_tun fails when stopped", __LINE__);
    check_impl(!kernel.select_proxy("Proxy", "HK-01").has_value(), "select_proxy fails when stopped", __LINE__);
    check_impl(!kernel.test_node_delay("HK-01", "https://www.gstatic.com/generate_204", 1000).has_value(),
               "test_node_delay fails when stopped", __LINE__);
    check_impl(!kernel.test_group_delay("Proxy", "https://www.gstatic.com/generate_204", 1000).has_value(),
               "test_group_delay fails when stopped", __LINE__);
    check_impl(!kernel.query_proxies().has_value(), "query_proxies fails when stopped", __LINE__);
    check_impl(!kernel.query_rules().has_value(), "query_rules fails when stopped", __LINE__);
    check_impl(!kernel.query_connections().has_value(), "query_connections fails when stopped", __LINE__);
    check_impl(!kernel.close_connection("conn-1").has_value(), "close_connection fails when stopped", __LINE__);
    check_impl(!kernel.close_all_connections().has_value(), "close_all_connections fails when stopped", __LINE__);
    check_impl(!kernel.reload("nonexistent_runtime.yaml").has_value(), "reload fails when stopped", __LINE__);

    // 3. External lifecycle attach_running_info / clear_running_info (Android :vpn / Win TUN service)
    KernelRunningInfo ext_info;
    ext_info.version = "Mihomo v1.19.36";
    ext_info.controller_addr = "127.0.0.1:19099";
    ext_info.secret = "contract-secret";
    ext_info.pid = 4242;
    ext_info.runtime_yaml_path = std::filesystem::path("runtime.yaml");

    kernel.attach_running_info(ext_info);
    check_impl(kernel.is_running(), "attached kernel reports running", __LINE__);
    check_impl(kernel.running_info().has_value(), "attached kernel exposes running_info", __LINE__);
    check_impl(kernel.running_info()->controller_addr == "127.0.0.1:19099", "attached controller_addr", __LINE__);
    check_impl(kernel.running_info()->secret == "contract-secret", "attached secret", __LINE__);
    check_impl(kernel.running_info()->pid == 4242, "attached pid", __LINE__);

    kernel.clear_running_info();
    check_impl(!kernel.is_running(), "cleared kernel reports stopped", __LINE__);
    check_impl(!kernel.running_info().has_value(), "cleared kernel has no running_info", __LINE__);

    kernel.stop();
    check_impl(!kernel.is_running(), "stop is idempotent when stopped", __LINE__);
}

void test_airport_yaml_sanitization_and_group_synthesis() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    constexpr std::string_view kDirtyAirportYaml = R"yaml(
proxies:
  - name: "剩余流量：88 GB"
    type: ss
    server: 1.2.3.4
    port: 0
    cipher: aes-256-gcm
    password: x
  - name: "EmptyServer"
    type: ss
    server: ""
    port: 443
    cipher: aes-256-gcm
    password: x
  - name: "HY2-Hop"
    type: hysteria2
    server: hy2.example.com
    ports: "20000-30000"
    password: secret
  - name: "HK-01"
    type: ss
    server: 1.1.1.1
    port: 443
    cipher: aes-256-gcm
    password: secret
  - name: "HK-01"
    type: ss
    server: 1.1.1.2
    port: 443
    cipher: aes-256-gcm
    password: secret
  - name: "Proxy"
    type: ss
    server: 1.1.1.3
    port: 443
    cipher: aes-256-gcm
    password: secret
proxy-groups:
  - name: "Proxy"
    type: select
    proxies:
      - "剩余流量：88 GB"
      - "EmptyServer"
      - "HK-01"
      - "HY2-Hop"
      - "GhostNode"
  - name: "EmptyAfterPrune"
    type: fallback
    proxies:
      - "剩余流量：88 GB"
      - "GhostNode"
rules:
  - "  DOMAIN-SUFFIX,dangling.example.com,DeletedGroup  "
  - "DOMAIN-SUFFIX,stray.example.com,Proxy,no-resolve"
  - "IP-CIDR,1.2.3.0/24,GhostNode,no-resolve"
  - "MATCH,MissingFinalGroup"
)yaml";

    AppSettings settings;
    settings.builtin_rules_enabled = false;
    settings.custom_rules_enabled = false;
    settings.subscription_rules_enabled = true;
    settings.region_lock_scope = RegionLockScope::Off;

    const std::string out = synthesize_runtime_yaml(
        kDirtyAirportYaml, settings, "127.0.0.1:19095", "sec", {}, false, TargetPlatform::Android);

    check_impl(validate_clash_yaml(out).has_value(), "sanitized YAML valid", __LINE__);
    check_impl(out.find("剩余流量：88 GB") == std::string::npos, "port 0 junk stripped", __LINE__);
    check_impl(out.find("EmptyServer") == std::string::npos, "empty server stripped", __LINE__);
    check_impl(out.find("GhostNode") == std::string::npos, "dangling member pruned", __LINE__);
    check_impl(out.find("HY2-Hop") != std::string::npos, "hy2 port-hopping preserved", __LINE__);
    check_impl(out.find("HK-01 #2") != std::string::npos, "duplicate proxy deduplicated", __LINE__);
    check_impl(out.find("Proxy #2") != std::string::npos, "proxy/group collision resolved", __LINE__);
    check_impl(out.find("DOMAIN-SUFFIX,dangling.example.com,Proxy") != std::string::npos,
               "dangling rule target remapped", __LINE__);
    check_impl(out.find("DOMAIN-SUFFIX,stray.example.com,Proxy,no-resolve") == std::string::npos,
               "stray no-resolve stripped from non-IP rule", __LINE__);
    check_impl(out.find("DOMAIN-SUFFIX,stray.example.com,Proxy") != std::string::npos,
               "non-IP rule preserved after stripping no-resolve", __LINE__);
    check_impl(out.find("IP-CIDR,1.2.3.0/24,Proxy,no-resolve") != std::string::npos,
               "IP rule keeps no-resolve and remaps dangling target", __LINE__);
    check_impl(out.find("MATCH,Proxy") != std::string::npos, "MATCH dangling target remapped", __LINE__);

    // EmptyAfterPrune had only deleted/ghost members -> must fall back to DIRECT
    const auto pos_empty_grp = out.find("EmptyAfterPrune");
    check_impl(pos_empty_grp != std::string::npos, "EmptyAfterPrune group exists", __LINE__);
    const auto pos_direct_after = out.find("DIRECT", pos_empty_grp);
    check_impl(pos_direct_after != std::string::npos, "EmptyAfterPrune falls back to DIRECT", __LINE__);

    // Subscription omitting proxy-groups -> auto-synthesize 节点选择 and 自动最快
    constexpr std::string_view kNoGroupsYaml = R"yaml(
proxies:
  - name: "SG-01"
    type: ss
    server: 9.9.9.9
    port: 443
    cipher: aes-256-gcm
    password: secret
rules:
  - MATCH,UnknownGroup
)yaml";

    const std::string out_no_groups = synthesize_runtime_yaml(
        kNoGroupsYaml, settings, "127.0.0.1:19096", "sec", {}, false, TargetPlatform::Android);
    check_impl(validate_clash_yaml(out_no_groups).has_value(), "synthesized groups YAML valid", __LINE__);
    const auto groups = extract_yaml_proxy_groups(out_no_groups);
    check_impl(std::find(groups.begin(), groups.end(), "节点选择") != groups.end(),
               "default 节点选择 synthesized", __LINE__);
    check_impl(std::find(groups.begin(), groups.end(), "自动最快") != groups.end(),
               "default 自动最快 synthesized", __LINE__);
    check_impl(out_no_groups.find("MATCH,节点选择") != std::string::npos,
               "MATCH remapped to synthesized 节点选择", __LINE__);
}

void test_project_static_state_active_profile_fallback_and_fault_error() {
    using namespace cclash::app;
    using namespace cclash::domain;
    using namespace cclash::ui;

    AppSettings settings;
    settings.active_profile_id = std::string("stale-missing-id");

    std::vector<ProfileEntry> profiles;
    ProfileEntry p1;
    p1.id = "prof-1";
    p1.name = "Airport Alpha";
    p1.url = "https://example.com/sub";
    p1.node_count = 12;
    profiles.push_back(p1);

    ProfileEntry p2;
    p2.id = "prof-2";
    p2.name = "Backup Beta";
    p2.node_count = 6;
    profiles.push_back(p2);

    WorkbenchState vm;
    KernelLifecycle kstate = kernel_state::Fault{"Mihomo failed: bad config"};
    UpdateLifecycle ustate = update_state::Idle{};

    project_static_state(
        vm,
        StaticProjectionInput{
            settings,
            profiles,
            {},
            kstate,
            ustate,
            "Fluent Light",
            false,
            0,
            {},
            nullptr,
            {},
            nullptr,
        });

    check_impl(vm.has_profiles, "has_profiles true", __LINE__);
    check_impl(vm.active_profile_id == "prof-1", "fallback active_profile_id == prof-1", __LINE__);
    check_impl(vm.active_profile_name == "Airport Alpha", "fallback active_profile_name != '-'", __LINE__);
    check_impl(!vm.profiles.empty() && vm.profiles.front().active, "front profile marked active", __LINE__);
    check_impl(vm.last_kernel_error == "Mihomo failed: bad config", "Fault preserves last_kernel_error", __LINE__);

    // Stopped preserves last_kernel_error
    kstate = kernel_state::Stopped{};
    project_static_state(
        vm,
        StaticProjectionInput{
            settings, profiles, {}, kstate, ustate, "Fluent Light", false, 0, {}, nullptr, {}, nullptr});
    check_impl(vm.last_kernel_error == "Mihomo failed: bad config", "Stopped preserves last_kernel_error", __LINE__);

    check_impl(format_kernel_version("") == "Mihomo v1.19.36", "default kernel version", __LINE__);
    check_impl(format_kernel_version("v1.19.36") == "Mihomo v1.19.36", "raw kernel version", __LINE__);

    // Running clears last_kernel_error
    kstate = kernel_state::Running{KernelRunningInfo{"Mihomo v1.19.36", "127.0.0.1:9090", "sec", 1, {}}};
    project_static_state(
        vm,
        StaticProjectionInput{
            settings, profiles, {}, kstate, ustate, "Fluent Light", false, 0, {}, nullptr, {}, nullptr});
    check_impl(vm.last_kernel_error.empty(), "Running clears last_kernel_error", __LINE__);
    check_impl(vm.settings.kernel_version == "Mihomo v1.19.36", "formatted kernel version", __LINE__);
}

void test_v024_31_regions_and_qr_aes_portable() {
    using namespace cclash::domain;
    using namespace cclash::engine;

    struct RegionCase {
        std::string_view code;
        std::string_view sample;
        std::string_view expected_zh;
    };
    constexpr std::array<RegionCase, 31> kRegions{{
        {"CN", "北京 BGP 01", "中国大陆"},
        {"HK", "香港 IEPL 01", "中国香港"},
        {"TW", "台北 01", "中国台湾"},
        {"MO", "澳门 01", "中国澳门"},
        {"EU", "欧洲 EU-01", "欧盟"},
        {"US", "Los Angeles US-01", "美国"},
        {"JP", "东京 JP-01", "日本"},
        {"SG", "新加坡 SG-01", "新加坡"},
        {"KR", "首尔 KR-01", "韩国"},
        {"UK", "伦敦 GB-01", "英国"},
        {"DE", "法兰克福 DE-01", "德国"},
        {"FR", "巴黎 FR-01", "法国"},
        {"CA", "多伦多 CA-01", "加拿大"},
        {"AU", "悉尼 AU-01", "澳大利亚"},
        {"NL", "阿姆斯特丹 NL-01", "荷兰"},
        {"ID", "雅加达 ID-01", "印度尼西亚"},
        {"IN", "孟买 IN-01", "印度"},
        {"BR", "圣保罗 BR-01", "巴西"},
        {"AR", "布宜诺斯艾利斯 AR-01", "阿根廷"},
        {"TR", "伊斯坦布尔 TR-01", "土耳其"},
        {"TH", "曼谷 TH-01", "泰国"},
        {"VN", "胡志明 VN-01", "越南"},
        {"MY", "吉隆坡 MY-01", "马来西亚"},
        {"PH", "马尼拉 PH-01", "菲律宾"},
        {"RU", "莫斯科 RU-01", "俄罗斯"},
        {"CH", "苏黎世 CH-01", "瑞士"},
        {"SE", "斯德哥尔摩 SE-01", "瑞典"},
        {"PL", "华沙 PL-01", "波兰"},
        {"IT", "米兰 IT-01", "意大利"},
        {"ES", "马德里 ES-01", "西班牙"},
        {"AE", "迪拜 AE-01", "阿联酋"},
    }};

    for (const auto& rc : kRegions) {
        check_impl(classify_region(rc.sample) == rc.code, "classify_region 31 regions", __LINE__);
        check_impl(region_display_name(rc.code, true) == rc.expected_zh, "region_display_name zh", __LINE__);
        check_impl(!region_display_name(rc.code, false).empty(), "region_display_name en non-empty", __LINE__);
    }
    check_impl(region_display_name("GB", true) == "英国", "GB aliases UK", __LINE__);

    // normalize_china_display_name (no double prefix!)
    check_impl(normalize_china_display_name("香港 01") == "中国香港 01", "HK prefix", __LINE__);
    check_impl(normalize_china_display_name("中国香港 01") == "中国香港 01", "HK no double prefix", __LINE__);
    check_impl(normalize_china_display_name("台湾 02") == "中国台湾 02", "TW prefix", __LINE__);
    check_impl(normalize_china_display_name("中国台湾 02") == "中国台湾 02", "TW no double prefix", __LINE__);
    check_impl(normalize_china_display_name("澳门 01") == "中国澳门 01", "MO prefix", __LINE__);
    check_impl(normalize_china_display_name("中国澳门 01") == "中国澳门 01", "MO no double prefix", __LINE__);
    check_impl(normalize_china_display_name("大陆直连") == "中国大陆直连", "CN prefix", __LINE__);
    check_impl(normalize_china_display_name("中国大陆直连") == "中国大陆直连", "CN no double prefix", __LINE__);
    check_impl(normalize_china_display_name("日本 01") == "日本 01", "JP unchanged", __LINE__);

    // encode_qr_matrix size + finder patterns
    const std::string payload = "cclash-sync://v1?host=192.168.1.8:54321&t=abcdef0123456789&k=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA";
    auto qr = encode_qr_matrix(payload);
    check_impl(qr.has_value(), "encode_qr_matrix ok", __LINE__);
    check_impl(qr->size >= 21 && ((qr->size - 17) % 4 == 0), "qr valid version size", __LINE__);
    check_impl(qr->modules.size() == static_cast<std::size_t>(qr->size) * static_cast<std::size_t>(qr->size),
               "qr modules size == n*n", __LINE__);

    auto verify_finder = [&](int ox, int oy) {
        for (int dy = 0; dy < 7; ++dy) {
            for (int dx = 0; dx < 7; ++dx) {
                const bool outer = (dx == 0 || dx == 6 || dy == 0 || dy == 6);
                const bool center = (dx >= 2 && dx <= 4 && dy >= 2 && dy <= 4);
                const std::uint8_t expect = (outer || center) ? 1u : 0u;
                const std::uint8_t actual =
                    qr->modules[static_cast<std::size_t>(oy + dy) * static_cast<std::size_t>(qr->size) +
                                static_cast<std::size_t>(ox + dx)];
                check_impl(actual == expect, "qr 7x7 finder pattern", __LINE__);
            }
        }
    };
    verify_finder(0, 0);
    verify_finder(qr->size - 7, 0);
    verify_finder(0, qr->size - 7);

    // AES-256-GCM round-trip + tamper rejection
    auto key = random_transfer_key();
    check_impl(key.has_value(), "random_transfer_key ok", __LINE__);
    const std::string secret_msg = "cclash v0.2.4 portable lan transfer payload";
    const std::span<const std::uint8_t> pt(
        reinterpret_cast<const std::uint8_t*>(secret_msg.data()), secret_msg.size());
    auto env = encrypt_aes256_gcm(pt, *key);
    check_impl(env.has_value() && env->size() == pt.size() + 28u, "encrypt_aes256_gcm ok", __LINE__);
    auto dec = decrypt_aes256_gcm(*env, *key);
    check_impl(dec.has_value(), "decrypt_aes256_gcm ok", __LINE__);
    check_impl(std::string(reinterpret_cast<const char*>(dec->data()), dec->size()) == secret_msg,
               "aes256-gcm roundtrip exact", __LINE__);

    auto tampered = *env;
    tampered.back() ^= 0x01u;
    check_impl(!decrypt_aes256_gcm(tampered, *key).has_value(), "aes256-gcm rejects tamper", __LINE__);
    auto wrong_key = *key;
    wrong_key[0] ^= 0xFFu;
    check_impl(!decrypt_aes256_gcm(*env, wrong_key).has_value(), "aes256-gcm rejects wrong key", __LINE__);
}

} // namespace

int main() {
    run_test("platform_network_defaults", test_platform_network_defaults);
    run_test("dual_platform_rule_packs_and_yaml_synthesis", test_dual_platform_rule_packs_and_yaml_synthesis);
    run_test("uri_subscription_decode_and_multi_sub_fusion", test_uri_subscription_decode_and_multi_sub_fusion);
    run_test("fixed_region_managed_proxy_group", test_fixed_region_managed_proxy_group);
    run_test("webdav_snapshot_zip_roundtrip_and_zero_secret_leak", test_webdav_snapshot_zip_roundtrip_and_zero_secret_leak);
    run_test("kernel_engine_contract", test_kernel_engine_contract);
    run_test("airport_yaml_sanitization_and_group_synthesis", test_airport_yaml_sanitization_and_group_synthesis);
    run_test("project_static_state_active_profile_fallback_and_fault_error",
             test_project_static_state_active_profile_fallback_and_fault_error);
    run_test("v024_31_regions_and_qr_aes_portable", test_v024_31_regions_and_qr_aes_portable);

    std::println("cclash_core Portable Summary: {}/{} passed, {} failed",
                 g_passed, g_passed + g_failed, g_failed);
    return g_failed == 0 ? 0 : 1;
}
