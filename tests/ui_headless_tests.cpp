#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/favicon_cache.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/ui/tray_host.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

import cgui;
import cgui.kit;
import cclash.ui;

namespace {

int g_failures = 0;

#define EXPECT_TRUE(expr)                                                                 \
    do {                                                                                  \
        if (!(expr)) {                                                                    \
            std::fprintf(stderr, "[FAIL] %s:%d: %s\n", __FILE__, __LINE__, #expr);        \
            ++g_failures;                                                                 \
        }                                                                                 \
    } while (0)

#define EXPECT_EQ(a, b)                                                                   \
    do {                                                                                  \
        const auto _va = (a);                                                             \
        const auto _vb = (b);                                                             \
        if (!(_va == _vb)) {                                                              \
            std::fprintf(stderr, "[FAIL] %s:%d: %s != %s\n", __FILE__, __LINE__, #a, #b); \
            ++g_failures;                                                                 \
        }                                                                                 \
    } while (0)

bool contains_cjk(std::string_view s) noexcept {
    for (std::size_t i = 0; i + 2 < s.size(); ++i) {
        const auto b0 = static_cast<unsigned char>(s[i]);
        const auto b1 = static_cast<unsigned char>(s[i + 1]);
        const auto b2 = static_cast<unsigned char>(s[i + 2]);
        if ((b0 & 0xF0u) == 0xE0u && (b1 & 0xC0u) == 0x80u && (b2 & 0xC0u) == 0x80u) {
            const std::uint32_t cp =
                ((static_cast<std::uint32_t>(b0 & 0x0Fu)) << 12) |
                ((static_cast<std::uint32_t>(b1 & 0x3Fu)) << 6) |
                (static_cast<std::uint32_t>(b2 & 0x3Fu));
            if ((cp >= 0x4E00u && cp <= 0x9FFFu) || (cp >= 0x3400u && cp <= 0x4DBFu) ||
                (cp >= 0x3000u && cp <= 0x303Fu) || (cp >= 0xFF00u && cp <= 0xFFEFu)) {
                return true;
            }
        }
    }
    return false;
}

bool verify_png_dimensions(const std::filesystem::path& path, std::uint32_t expected_w, std::uint32_t expected_h) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::array<unsigned char, 24> hdr{};
    f.read(reinterpret_cast<char*>(hdr.data()), static_cast<std::streamsize>(hdr.size()));
    if (!f) return false;
    static constexpr std::array<unsigned char, 8> kPngSig{0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
    for (std::size_t i = 0; i < 8; ++i) {
        if (hdr[i] != kPngSig[i]) return false;
    }
    if (hdr[12] != 'I' || hdr[13] != 'H' || hdr[14] != 'D' || hdr[15] != 'R') return false;
    const auto be32 = [&](std::size_t off) -> std::uint32_t {
        return (static_cast<std::uint32_t>(hdr[off]) << 24) |
               (static_cast<std::uint32_t>(hdr[off + 1]) << 16) |
               (static_cast<std::uint32_t>(hdr[off + 2]) << 8) |
               static_cast<std::uint32_t>(hdr[off + 3]);
    };
    const std::uint32_t w = be32(16);
    const std::uint32_t h = be32(20);
    std::error_code ec;
    const auto sz = std::filesystem::file_size(path, ec);
    return !ec && sz > 2048u && w == expected_w && h == expected_h;
}

cclash::ui::WorkbenchState make_base_fixture() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::ui;

    WorkbenchState vm;
    vm.has_profiles = true;
    vm.system_lang_is_zh = true;
    vm.can_go_back = true;
    vm.can_go_forward = false;
    vm.onboarding_active = false;
    vm.onboarding_step = 0;
    vm.core_running = true;
    vm.system_proxy = true;
    vm.tun_enabled = false;
    vm.proxy_mode = ProxyMode::Rule;
    vm.kernel_version = "cproxy 1.0.0";
    vm.mixed_port = 7897;
    vm.endpoint_status = UiCheckStatus::Ok;

    vm.download_speed = "4.82 MB/s";
    vm.upload_speed = "312 KB/s";
    vm.sparkline_peak_label = "5 MB/s";
    vm.active_connections_count = 14;
    vm.total_traffic = "1.84 GB";
    vm.traffic_history = {
        {1.15, 0.35}, {1.80, 0.42}, {2.65, 0.48}, {2.45, 0.40},
        {3.75, 0.58}, {3.35, 0.46}, {2.55, 0.52}, {3.45, 0.65},
        {4.10, 0.54}, {4.45, 0.68}, {4.68, 0.62}, {4.82, 0.66},
    };

    vm.exit_region_code = "JP";
    vm.exit_node_name = "日本东京 01";
    vm.exit_delay_ms = 38;
    vm.exit_ip_text = "103.152.220.48 · Tokyo";
    vm.active_profile_id = "p1";
    vm.active_profile_url = "https://sub.nebula.example/api/v1/client/subscribe";
    vm.active_profile_name = "Nebula Pro";
    vm.active_profile_quota_fraction = 0.362f;
    vm.active_profile_quota_text = "36.2 / 100 GB";
    vm.active_profile_expiry_text = "剩余 24 天";
    vm.has_healthy_backup = true;

    std::vector<UiNodeCard> nodes = {
        {"hk-01", "香港 IEPL 01", "HK", "Trojan · UDP", 22, false, true, false},
        {"hk-02", "香港 IEPL 02", "HK", "VLESS · UDP", 24, false, true, false},
        {"hk-03", "香港 BGP 03", "HK", "Hysteria2 · UDP", 29, false, true, false},
        {"jp-01", "日本东京 01", "JP", "VLESS · UDP", 38, true, true, false},
        {"jp-02", "日本东京 02", "JP", "Trojan · UDP", 41, false, true, false},
        {"jp-03", "日本大阪 02", "JP", "Hysteria2 · UDP", 45, false, true, false},
        {"sg-01", "新加坡 BGP 01", "SG", "VLESS · UDP", 52, false, true, false},
        {"us-01", "美国圣何塞 01", "US", "VLESS · UDP", 142, false, true, false},
        {"de-01", "德国法兰克福 01", "DE", "VLESS · UDP", 184, false, true, false},
        {"jp-to", "日本东京 04", "JP", "Trojan · UDP", -1, false, true, false},
    };

    vm.selected_group = "节点选择";
    vm.sort_mode = SortMode::Default;
    auto make_group = [&](std::string name, std::string type, std::string now_node,
                          std::string region, std::int32_t delay, bool is_auto, bool is_managed = false) {
        return UiGroupItem{
            name,
            display_group_name(name, true),
            std::move(type),
            std::move(now_node),
            std::move(region),
            delay,
            is_auto,
            is_managed,
            nodes,
        };
    };
    vm.groups = {
        make_group("节点选择", "Selector", "日本东京 01", "JP", 38, false, false),
        make_group("自动最快", "URLTest", "香港 IEPL 02", "HK", 24, true, false),
        make_group("固定地区", "Fallback", "美国圣何塞 01", "US", 142, true, true),
        make_group("流媒体", "Selector", "新加坡 BGP 01", "SG", 52, false, false),
        make_group("GitHub", "Selector", "日本大阪 02", "JP", 45, false, false),
        make_group("电报消息", "Selector", "新加坡 BGP 01", "SG", 52, false, false),
    };
    vm.sticky_regions = {{"US", 6}, {"JP", 8}, {"SG", 5}, {"HK", 10}, {"DE", 4}};
    vm.region_lock_sub_count = 2;

    ProfileHealthStatus healthy_st{ProfileHealthKind::Healthy, "", "", 0};
    ProfileHealthStatus warn_st{ProfileHealthKind::Warning, "余量偏低", "Low quota", 0};
    ProfileHealthStatus url_dead_st{ProfileHealthKind::UrlInvalid, "订阅地址已失效 (HTTP 404)", "URL invalid (HTTP 404)", 0};

    vm.profiles = {
        {"p1", "Nebula Pro", "https://sub.nebula.example/api/v1/client/subscribe", false, true, 36,
         "36 节点 · 12 分钟前更新", 0.362f, "36.2 / 100 GB", SubscriptionFusionRole::Primary, healthy_st, "余 63.8 GB"},
        {"p2", "Academic Relay", "https://relay.edu.example/sub", false, false, 18,
         "18 节点 · 3 小时前更新", 0.14f, "28.0 / 200 GB", SubscriptionFusionRole::Backup, healthy_st, "余 172.0 GB"},
        {"p3", "Expired Airport", "https://old.airport.example/sub", false, false, 12,
         "12 节点 · 5 天前更新", -1.0f, "", SubscriptionFusionRole::Backup, url_dead_st, "地址失效"},
        {"p4", "Local Dev.yaml", "", true, false, 6,
         "6 节点 · 2 天前编辑", -1.0f, "", SubscriptionFusionRole::Excluded, warn_st, ""},
    };

    vm.external_profiles = {
        {"ext-1", "Clash Nyanpasu", "GeekCloud", "28 节点", true, false},
        {"ext-2", "FlClash", "FlClash Transit", "16 节点", true, false},
        {"ext-3", "Clash Verge Rev", "Nebula Pro", "已存在", false, true},
    };

    vm.selected_connection_id = "c1";
    vm.connections = {
        {"c1", "claude.exe", "api.anthropic.com:443", "域名后缀 · anthropic.com", "DOMAIN-SUFFIX · anthropic.com",
         "US", "美国圣何塞 01", false, "4.72 MB", " · 160.79.104.10:443 · TCP · ↑ 128 KB ↓ 4.6 MB"},
        {"c2", "chrome.exe", "github.com:443", "域名后缀 · github.com", "DOMAIN-SUFFIX · github.com",
         "JP", "日本大阪 02", false, "1.28 MB", " · 140.82.114.4:443 · TCP · ↑ 42 KB ↓ 1.2 MB"},
        {"c3", "wechat.exe", "szshort.weixin.qq.com:80", "域名分组 · 中国大陆", "GEOSITE · cn",
         "", "直连", true, "192 KB", " · 101.91.42.19:80 · TCP"},
    };

    auto make_custom = [](std::string id, std::string rt, std::string pl, std::string pol, bool en) {
        return UiCustomRuleRow{
            std::move(id),
            rt,
            std::string(display_rule_type(rt, true)),
            pl,
            display_rule_payload(rt, pl, true),
            pol,
            display_policy_name(pol, true),
            en,
        };
    };
    vm.custom_rules = {
        make_custom("0", "DOMAIN-SUFFIX", "internal.corp.example", "DIRECT", true),
        make_custom("1", "PROCESS-NAME", "feishu.exe", "DIRECT", true),
        make_custom("2", "DOMAIN-SUFFIX", "cursor.sh", "固定地区", true),
        make_custom("3", "IP-CIDR", "10.0.0.0/8", "DIRECT", true),
        make_custom("4", "DOMAIN-KEYWORD", "doubleclick", "REJECT", true),
        make_custom("5", "IP-CIDR", "192.168.0.0/16", "DIRECT", false),
    };

    std::vector<std::string> group_names;
    for (const auto& g : vm.groups) group_names.push_back(g.name);
    const auto metas = builtin_rule_packs();
    const auto defs = default_rule_pack_configs();
    vm.rule_packs.reserve(metas.size());
    for (std::size_t i = 0; i < metas.size(); ++i) {
        const auto& meta = metas[i];
        const auto& cfg = defs[i];
        auto [d1, d2] = format_builtin_pack_detail_lines(meta.id, cfg.mode, true);
        const std::string resolved = resolve_rule_pack_target_policy(cfg.id, cfg.mode, cfg.policy_override, group_names);
        vm.rule_packs.push_back(UiRulePackCard{
            std::string(meta.id),
            meta.category,
            std::string(meta.title_zh),
            std::string(meta.subtitle_zh),
            std::string(meta.search_keywords),
            std::move(d1),
            std::move(d2),
            cfg.mode,
            resolved,
            display_policy_name(resolved, true),
            cfg.policy_override,
        });
    }

    auto make_sub_rule = [](std::uint32_t idx, std::string rt, std::string pl, std::string pol) {
        return UiRuleRow{
            idx,
            rt,
            std::string(display_rule_type(rt, true)),
            pl,
            display_rule_payload(rt, pl, true),
            pol,
            display_policy_name(pol, true),
        };
    };
    vm.subscription_rules = std::make_shared<const std::vector<UiRuleRow>>(std::vector<UiRuleRow>{
        make_sub_rule(1, "DOMAIN-SUFFIX", "anthropic.com", "固定地区"),
        make_sub_rule(2, "DOMAIN-SUFFIX", "github.com", "GitHub"),
        make_sub_rule(3, "GEOSITE", "cn", "DIRECT"),
        make_sub_rule(4, "GEOIP", "cn", "DIRECT"),
        make_sub_rule(5, "MATCH", "", "节点选择"),
    });

    // Dedicated Smart DNS Page fixture (aligned with default_*_dns_upstreams & default_fake_ip_filters)
    vm.dns_page.takeover_enabled = true;
    vm.dns_page.enhanced_mode = DnsEnhancedMode::FakeIp;
    vm.dns_page.respect_rules = true;
    vm.dns_page.strategy = DnsRoutingStrategy::SmartConcurrent;
    {
        const auto dom_defs = default_domestic_dns_upstreams();
        const std::array<std::int32_t, 5> dom_delays{11, 15, 22, 9, -1};
        vm.dns_page.domestic.clear();
        for (std::size_t i = 0; i < dom_defs.size(); ++i) {
            const auto& d = dom_defs[i];
            vm.dns_page.domestic.push_back(UiDnsUpstreamRow{
                d.id, d.name, d.address, d.protocol_tag, d.enabled, d.builtin, false, false,
                i < dom_delays.size() ? dom_delays[i] : 0,
            });
        }
        const auto ovs_defs = default_overseas_dns_upstreams();
        const std::array<std::int32_t, 5> ovs_delays{24, 31, 39, 48, 64};
        vm.dns_page.overseas.clear();
        for (std::size_t i = 0; i < ovs_defs.size(); ++i) {
            const auto& d = ovs_defs[i];
            vm.dns_page.overseas.push_back(UiDnsUpstreamRow{
                d.id, d.name, d.address, d.protocol_tag, d.enabled, d.builtin, false,
                d.id == "opendns",
                i < ovs_delays.size() ? ovs_delays[i] : 0,
            });
        }
        vm.dns_page.fake_ip_filter = default_fake_ip_filters();
    }

    // Dedicated Sync Workspace fixture (zero brand-bloat)
    vm.sync_page.configured = true;
    vm.sync_page.connected = true;
    vm.sync_page.busy = false;
    vm.sync_page.url_display = "https://dav.example.com/cclash";
    vm.sync_page.scheduled_sync = true;
    vm.sync_page.sync_interval_hours = 6;
    vm.sync_page.sync_on_change = true;
    vm.sync_page.sync_profiles = true;
    vm.sync_page.sync_rules = true;
    vm.sync_page.sync_dns = true;
    vm.sync_page.sync_local_settings = false;
    vm.sync_page.snapshots = {
        {"snap-1", "Desktop-Win11", true, true, "4 订阅 · 28 规则 · DNS", "12 分钟前"},
        {"snap-2", "Android-Phone", true, false, "4 订阅 · 28 规则 · DNS", "昨天 22:15"},
        {"snap-3", "Laptop-Work", true, false, "3 订阅 · 25 规则 · DNS", "3 天前"},
        {"snap-4", "Home-MiniPC", true, false, "4 订阅 · 28 规则 · DNS", "5 天前"},
        {"snap-5", "backup-20261220.cclash", false, false, "3 订阅 · 22 规则 · DNS · 本机设置", "2026-12-20"},
    };

    vm.tun_scope_mode = TunScopeMode::Whitelist;
    vm.settings.tun_scope_mode = TunScopeMode::Whitelist;
    vm.settings.tun_scope_count = 4;
    vm.settings.kernel_version = "cproxy 1.0.0";
    vm.settings.localize_terms = true;
    vm.settings.auto_update_subscriptions = false;
    vm.settings.subscription_update_interval_hours = 24;
    vm.settings.auto_failover_backup = false;
    vm.settings.preflight_canary_enabled = true;
    vm.settings.sticky_guard_mode = StickyGuardMode::SameRegionFallback;
    vm.settings.webdav_configured = true;
    vm.settings.webdav_connected = true;
    vm.settings.webdav_auto_sync = true;
    vm.settings.webdav_status_text = "WebDAV · 已连接";
    vm.settings.webdav_url = "https://dav.example.com/cclash";
    vm.settings.webdav_username = "user@example.com";

    vm.tun_scope_entries = {
        {TunScopeEntryKind::Process, "git.exe", ""},
        {TunScopeEntryKind::Process, "ssh.exe", ""},
        {TunScopeEntryKind::Process, "claude.exe", ""},
        {TunScopeEntryKind::Cidr, "140.82.112.0/20", "GitHub SSH"},
    };
    vm.running_processes = {"chrome.exe", "code.exe", "pwsh.exe", "WeChat.exe"};

    vm.selected_log_index = 2;
    vm.logs = {
        {"15:24:01", LogLevel::Info, "[TCP] 127.0.0.1:53912 --> api.anthropic.com:443 match DomainSuffix(anthropic.com) -> 固定地区"},
        {"15:24:02", LogLevel::Warning, "[Proxy] dial 日本东京 04 timeout after 3000ms"},
        {"15:24:03", LogLevel::Info, "[URLTest] 自动最快 switched active proxy -> 香港 IEPL 02 (24ms)"},
    };

    vm.diag.headline = "当前节点连接超时，其余备选节点正常";
    vm.diag.elapsed_ms = 380;
    vm.diag.overall_status = UiCheckStatus::Warning;
    vm.diag.repairs = {{"0", "切换至香港 IEPL 02", true}};
    vm.diag.hops = {
        {"本机配置", "3/3 正常", UiCheckStatus::Ok},
        {"当前网络", "3/3 正常", UiCheckStatus::Ok},
        {"订阅与节点", "1 异常", UiCheckStatus::Error},
    };
    vm.diag.groups = {
        {"本机配置", "3/3 正常", false, {
            {"内核与端口", "127.0.0.1:7897", true, "正常", UiCheckStatus::Ok, ""},
        }},
        {"当前网络", "3/3 正常", false, {
            {"DNS 解析", "223.5.5.5", true, "18 ms", UiCheckStatus::Ok, ""},
        }},
        {"订阅与节点", "1 异常", true, {
            {"当前节点", "日本东京 04", false, "超时", UiCheckStatus::Error, "JP"},
        }},
    };

    return vm;
}

void test_i18n_and_tray_types() {
    using namespace cclash::domain;
    using namespace cclash::i18n;
    using namespace cclash::ui;

    set_ui_lang(Language::ZhCn);
    EXPECT_TRUE(is_zh());
    EXPECT_EQ(tr("概览"), "概览");
    EXPECT_EQ(tr("运行中"), "运行中");
    EXPECT_EQ(tr("系统代理"), "系统代理");

    set_ui_lang(Language::EnUs);
    EXPECT_TRUE(!is_zh());
    EXPECT_EQ(tr("概览"), "Overview");
    EXPECT_EQ(tr("运行中"), "Running");
    EXPECT_EQ(tr("策略组"), "Policy Groups");

    // v3.9 bilingual zero-CJK assertions
    const std::array<std::pair<std::string_view, std::string_view>, 8> en_pairs{{
        {"DNS", "DNS"},
        {"同步", "Sync"},
        {"选择语言", "Select Language"},
        {"系统语言", "System"},
        {"快照记录", "Snapshots"},
        {"传输", "Transport"},
        {"系统代理", "System Proxy"},
        {"严格路由", "Strict Route"},
    }};
    for (const auto& [zh_key, expected_en] : en_pairs) {
        const auto got = tr(zh_key);
        EXPECT_EQ(got, expected_en);
        EXPECT_TRUE(!contains_cjk(got));
    }

    const auto g_proxy = display_group_name("节点选择", false);
    const auto g_auto = display_group_name("自动最快", false);
    const auto g_sticky = display_group_name("固定地区", false);
    EXPECT_EQ(g_proxy, "Proxy");
    EXPECT_EQ(g_auto, "Auto Best");
    EXPECT_EQ(g_sticky, "Sticky Region");
    EXPECT_TRUE(!contains_cjk(g_proxy));
    EXPECT_TRUE(!contains_cjk(g_auto));
    EXPECT_TRUE(!contains_cjk(g_sticky));

    set_ui_lang(Language::ZhCn);

    TrayHost tray;
    EXPECT_TRUE(!tray.is_running());
}

void test_headless_scenes(const std::filesystem::path& out_dir) {
    using namespace cgui;
    using namespace cgui::kit;
    using namespace cclash::domain;
    using namespace cclash::i18n;
    using namespace cclash::ui;

    set_ui_lang(Language::ZhCn);

    App app;
    cgui::kit::init(app);
    EXPECT_EQ(cgui::kit::theme_registry(app).names().size(), 12u);

    std::error_code dir_ec;
    std::filesystem::create_directories(out_dir, dir_ec);
    EXPECT_TRUE(!dir_ec);
    WorkbenchCallbacks cbs{};

    auto render_scene = [&](const char* filename,
                            ThemePreset preset,
                            const WorkbenchState& vm,
                            std::function<void(Window&)> post_first_frame = nullptr) {
        constexpr std::uint32_t kLogicalW = 1040u;
        constexpr std::uint32_t kLogicalH = 680u;
        constexpr float kScale = 2.0f;

        WindowOptions scene_opts;
        scene_opts.title = "cclash";
        scene_opts.size = size(px(static_cast<float>(kLogicalW)), px(static_cast<float>(kLogicalH)));
        scene_opts.ui_scale = kScale;
        scene_opts.renderer = RendererBackend::Cpu;
        auto scene_win = cgui::kit::create_headless_window(app, scene_opts);
        EXPECT_TRUE(scene_win != nullptr);
        if (!scene_win) return;

        WorkbenchState local_vm = vm;
        WorkbenchUiHandles local_handles{};
        scene_win->set_root_render([&](Window& w) -> AnyElement {
            return render_workbench(local_vm, cbs, local_handles, w, app);
        });
        cgui::kit::set_theme(app, preset);
        scene_win->draw_frame();
        if (post_first_frame) {
            post_first_frame(*scene_win);
            scene_win->refresh();
            scene_win->draw_frame();
        }
        const auto path = out_dir / filename;
        const bool saved = cgui::kit::save_frame_png(*scene_win, path);
        EXPECT_TRUE(saved);
        EXPECT_TRUE(verify_png_dimensions(path, kLogicalW * 2u, kLogicalH * 2u));
    };

    // 01: OOBE Step 0 Language Light (CCL-22)
    {
        auto vm = make_base_fixture();
        vm.onboarding_active = true;
        vm.onboarding_step = 0;
        render_scene("01_oobe_s0_language_light.png", ThemePreset::FluentLight, vm);
    }

    // 02: OOBE Step 1 Import Consent Light (CCL-16 — unscanned consent prompt)
    {
        auto vm = make_base_fixture();
        vm.onboarding_active = true;
        vm.onboarding_step = 1;
        vm.external_scan_consented = false;
        render_scene("02_oobe_s1_import_consent_light.png", ThemePreset::FluentLight, vm);
    }

    // 03: OOBE Step 2 Preferences Dark (CCL-17)
    {
        auto vm = make_base_fixture();
        vm.onboarding_active = true;
        vm.onboarding_step = 2;
        vm.onboarding_imported_name = "Nebula Pro";
        render_scene("03_oobe_s2_prefs_dark.png", ThemePreset::FluentDark, vm);
    }

    // 04: Overview Light (CCL-01 — 2-row right card, resting hidden edge toggle, no top-right lang icon)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Overview;
        render_scene("04_overview_light.png", ThemePreset::FluentLight, vm);
    }

    // 05: Overview Quota Alert Dark (CCL-14)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Overview;
        vm.active_profile_health = ProfileHealthStatus{
            ProfileHealthKind::Exhausted, "流量已用尽", "Quota exhausted", 0};
        vm.active_profile_quota_fraction = 1.0f;
        vm.active_profile_quota_text = "100.0 / 100 GB";
        vm.has_healthy_backup = true;
        vm.download_speed = "0 B/s";
        vm.upload_speed = "0 B/s";
        vm.traffic_history = {{0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}, {0, 0}};
        render_scene("05_overview_quota_alert_dark.png", ThemePreset::FluentDark, vm);
    }

    // 06: Nodes Expanded + Proximity Edge Pill Light (CCL-03)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Nodes;
        vm.sidebar_mode = SidebarMode::Expanded;
        render_scene("06_nodes_expanded_proximity_light.png", ThemePreset::FluentLight, vm,
                     [](Window& w) {
                         w.dispatch_mouse_move(MouseMoveEvent{Point<Pixels>{px(170.0f), px(340.0f)}});
                         for (int i = 0; i < 6; ++i) {
                             std::this_thread::sleep_for(std::chrono::milliseconds{30});
                             w.refresh();
                             w.draw_frame();
                         }
                     });
    }

    // 07: Nodes Collapsed Rail + Testing Pill + Proximity Edge Pill Light (CCL-20)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Nodes;
        vm.sidebar_mode = SidebarMode::Rail;
        vm.testing_nodes = {"hk-02"};
        render_scene("07_nodes_rail_testing_light.png", ThemePreset::FluentLight, vm,
                     [](Window& w) {
                         w.dispatch_mouse_move(MouseMoveEvent{Point<Pixels>{px(56.0f), px(340.0f)}});
                         for (int i = 0; i < 6; ++i) {
                             std::this_thread::sleep_for(std::chrono::milliseconds{30});
                             w.refresh();
                             w.draw_frame();
                         }
                     });
    }

    // 08: Profiles Multi-Sub + Post-Consent External Import Float Light (CCL-04)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Profiles;
        vm.multi_sub_enabled = true;
        vm.import_tab = 1;
        vm.external_scan_consented = true;
        vm.modal = UiModalState{UiModalKind::ImportProfile};
        render_scene("08_profiles_ext_import_float_light.png", ThemePreset::FluentLight, vm);
    }

    // 09: Dedicated Smart DNS Page Dark (CCL-19)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Dns;
        render_scene("09_dns_page_dark.png", ThemePreset::FluentDark, vm);
    }

    // 10: Dedicated Pure 2|2 Sync Workspace + Pull Hover Tooltip Light (CCL-21)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Sync;
        render_scene("10_sync_workspace_light.png", ThemePreset::FluentLight, vm,
                     [](Window& w) {
                         w.dispatch_mouse_move(MouseMoveEvent{Point<Pixels>{px(949.0f), px(118.0f)}});
                     });
    }

    // 11: Settings Top Light (CCL-07)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Settings;
        render_scene("11_settings_top_light.png", ThemePreset::FluentLight, vm);
    }

    // 12: Settings Mid Network (Ports / Transport / TUN) Light (CCL-18)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Settings;
        render_scene("12_settings_mid_network_light.png", ThemePreset::FluentLight, vm,
                     [](Window& w) {
                         for (int i = 0; i < 4; ++i) {
                             w.dispatch_scroll_wheel(ScrollWheelEvent{
                                 Point<Pixels>{px(560.0f), px(340.0f)},
                                 Point<Pixels>{px(0.0f), px(-220.0f)},
                             });
                         }
                         w.refresh();
                         w.draw_frame();
                     });
    }

    // 13: Settings 11-Key Piano Expanded Dark showing 同步 + 更新 + 内核 (CCL-15)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Settings;
        render_scene("13_settings_piano_dark.png", ThemePreset::FluentDark, vm,
                     [](Window& w) {
                         for (int i = 0; i < 8; ++i) {
                             w.dispatch_scroll_wheel(ScrollWheelEvent{
                                 Point<Pixels>{px(560.0f), px(340.0f)},
                                 Point<Pixels>{px(0.0f), px(-212.0f)},
                             });
                         }
                         w.refresh();
                         w.draw_frame();
                         w.dispatch_mouse_move(MouseMoveEvent{Point<Pixels>{px(1000.0f), px(120.0f)}});
                     });
    }

    // 14: Rules Builtin Cards Compact Light (CCL-08)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Rules;
        vm.rules_tab = RulesTab::Builtin;
        vm.builtin_view_mode = BuiltinViewMode::Cards;
        vm.builtin_detail_level = BuiltinDetailLevel::Compact;
        EXPECT_EQ(vm.rule_packs.size(), 28u);
        render_scene("14_rules_builtin_cards_light.png", ThemePreset::FluentLight, vm);
    }

    // 15: English Overview Light (re-projected English policy group display_name)
    {
        set_ui_lang(Language::EnUs);
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Overview;
        vm.settings.language = Language::EnUs;
        vm.active_profile_expiry_text = "24d left";
        for (auto& g : vm.groups) {
            g.display_name = display_group_name(g.name, false);
        }
        render_scene("15_english_overview_light.png", ThemePreset::FluentLight, vm);
        set_ui_lang(Language::ZhCn);
    }

    // 16: Connections + Context Menu Dark (CCL-05)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Connections;
        vm.context_menu = UiContextMenuState{
            UiContextMenuKind::Connection,
            "c1",
            "api.anthropic.com:443",
            "claude.exe",
            480.0f,
            190.0f,
        };
        render_scene("16_connections_ctx_dark.png", ThemePreset::FluentDark, vm);
    }

    // 17: Diagnostics Light (CCL-06)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Diagnostics;
        render_scene("17_diagnostics_light.png", ThemePreset::FluentLight, vm);
    }

    // 18: Rules Builtin List Detailed Dark (CCL-11)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Rules;
        vm.rules_tab = RulesTab::Builtin;
        vm.builtin_view_mode = BuiltinViewMode::List;
        vm.builtin_detail_level = BuiltinDetailLevel::Detailed;
        render_scene("18_rules_list_detailed_dark.png", ThemePreset::FluentDark, vm);
    }

    // 19: Rules Custom Light (CCL-12)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Rules;
        vm.rules_tab = RulesTab::Custom;
        render_scene("19_rules_custom_light.png", ThemePreset::FluentLight, vm);
    }

    // 20: Settings + TUN Scope Float Dark (CCL-10)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Settings;
        vm.modal = UiModalState{UiModalKind::EditTunScope};
        render_scene("20_tun_scope_float_dark.png", ThemePreset::FluentDark, vm);
    }

    // 21: Empty Overview Optically Centered Light (CCL-24)
    {
        auto vm = make_base_fixture();
        vm.has_profiles = false;
        vm.profiles.clear();
        vm.active_tab = UiTab::Overview;
        render_scene("21_overview_empty_centered_light.png", ThemePreset::FluentLight, vm);
    }

    // 22: Sync Workspace + Centered WebDAV Float Dark (CCL-25)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Sync;
        vm.modal = UiModalState{
            UiModalKind::EditWebDav,
            "",
            "https://dav.example.com/cclash",
            "user@example.com",
            "secret123456",
            0,
            0,
            false,
            "",
            "18 ms",
        };
        render_scene("22_sync_webdav_float_dark.png", ThemePreset::FluentDark, vm);
    }

    // 23: Logs Dark (Consolas monospace verification on raw logs, CCL-09)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Logs;
        render_scene("23_logs_dark.png", ThemePreset::FluentDark, vm);
    }

    // 24: Settings Top at 1.0x DPI (1040x680) — verifies Microsoft YaHei UI CJK fallback & 186px segmented control
    {
        constexpr std::uint32_t kLogicalW = 1040u;
        constexpr std::uint32_t kLogicalH = 680u;
        WindowOptions scene_opts;
        scene_opts.title = "cclash";
        scene_opts.size = size(px(static_cast<float>(kLogicalW)), px(static_cast<float>(kLogicalH)));
        scene_opts.ui_scale = 1.0f;
        scene_opts.renderer = RendererBackend::Cpu;
        auto scene_win = cgui::kit::create_headless_window(app, scene_opts);
        EXPECT_TRUE(scene_win != nullptr);
        if (scene_win) {
            WorkbenchState local_vm = make_base_fixture();
            local_vm.active_tab = UiTab::Settings;
            WorkbenchUiHandles local_handles{};
            scene_win->set_root_render([&](Window& w) -> AnyElement {
                return render_workbench(local_vm, cbs, local_handles, w, app);
            });
            cgui::kit::set_theme(app, ThemePreset::FluentLight);
            scene_win->draw_frame();
            const auto path = out_dir / "24_settings_1x_light.png";
            EXPECT_TRUE(cgui::kit::save_frame_png(*scene_win, path));
            EXPECT_TRUE(verify_png_dimensions(path, kLogicalW, kLogicalH));
        }
    }

    // 01_overview_light.png & 03_nodes_light.png (direct v0.1.1 vector-flag & titlebar parity snapshots)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Overview;
        render_scene("01_overview_light.png", ThemePreset::FluentLight, vm);
    }
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Nodes;
        vm.sidebar_mode = SidebarMode::Expanded;
        render_scene("03_nodes_light.png", ThemePreset::FluentLight, vm);
    }

    // 25: Nodes Fixed Region Lock Dark (CCL-26 — 托管 badge, vector flag selector, Cross-Sub guard & Backup Sub badge)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Nodes;
        vm.selected_group = "固定地区";
        vm.settings.region_lock_scope = RegionLockScope::CrossSubscription;
        vm.settings.region_lock_switch = RegionLockSwitchMode::FailoverOnly;
        vm.settings.region_lock_exhausted = RegionLockExhaustedPolicy::StrictBlock;
        vm.settings.sticky_target_region = "US";
        vm.settings.primary_locked_region = "JP";
        vm.region_lock_sub_count = 2;
        for (auto& g : vm.groups) {
            if (g.name == "固定地区") {
                g.nodes = {
                    {"us-01", "美国圣何塞 01", "US", "VLESS · UDP", 132, true, true, false},
                    {"us-02", "美国洛杉矶 02", "US", "Trojan · UDP", 148, false, true, false},
                    {"us-03", "美国西雅图 03", "US", "Hysteria2 · UDP", 156, false, true, false},
                    {"[Sakura] US-01", "美国硅谷 01", "US", "VLESS · UDP", 164, false, true, true},
                    {"[Sakura] US-02", "美国达拉斯 02", "US", "Trojan · UDP", 178, false, true, true},
                    {"[Sakura] US-03", "美国纽约 03", "US", "VLESS · UDP", 196, false, true, true},
                };
            }
        }
        render_scene("25_nodes_region_lock_dark.png", ThemePreset::FluentDark, vm);
    }

    // 29: Nodes Active Speedtest Progress + Per-Node Spinners + Pinned Fixed Region "恢复自动" Pill Light
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Nodes;
        vm.selected_group = "固定地区";
        vm.settings.region_lock_scope = RegionLockScope::CrossSubscription;
        vm.settings.region_lock_switch = RegionLockSwitchMode::FailoverOnly;
        vm.settings.region_lock_exhausted = RegionLockExhaustedPolicy::StrictBlock;
        vm.settings.sticky_target_region = "US";
        vm.region_lock_sub_count = 2;
        vm.speedtest_running = true;
        vm.speedtest_total = 6;
        vm.speedtest_completed = 2;
        vm.speedtest_group = "固定地区";
        vm.testing_nodes = {"us-02", "us-03"};
        for (auto& g : vm.groups) {
            if (g.name == "固定地区") {
                g.now_node = "美国洛杉矶 02";
                g.fixed_node = "us-02";
                g.nodes = {
                    {"us-01", "美国圣何塞 01", "US", "Hysteria2 · UDP", 132, false, true, false},
                    {"us-02", "美国洛杉矶 02", "US", "Hysteria2 · UDP", 188, true, true, false},
                    {"us-03", "美国西雅图 03", "US", "TUIC · UDP", 0, false, true, false},
                    {"[Sakura] US-01", "美国硅谷 01", "US", "Hysteria2 · UDP", 320, false, true, true},
                    {"[Sakura] US-02", "美国达拉斯 02", "US", "Trojan · UDP", 620, false, true, true},
                    {"[Sakura] US-03", "美国纽约 03", "US", "VLESS · UDP", -1, false, true, true},
                };
            }
        }
        render_scene("29_nodes_speedtest_and_fixed_pin_light.png", ThemePreset::FluentLight, vm);
    }

    // 30: Profiles Card Active Refresh Spinner Motion Light
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Profiles;
        vm.refreshing_profile_ids = {"p1"};
        render_scene("30_profiles_refreshing_motion_light.png", ThemePreset::FluentLight, vm);
    }

    // 26: Settings Routing 6-Row Multi-Level Fixed Region Lock Light (CCL-27)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Settings;
        vm.settings.region_lock_scope = RegionLockScope::CrossSubscription;
        vm.settings.region_lock_switch = RegionLockSwitchMode::FailoverOnly;
        vm.settings.region_lock_exhausted = RegionLockExhaustedPolicy::StrictBlock;
        render_scene("26_settings_routing_light.png", ThemePreset::FluentLight, vm,
                     [](Window& w) {
                         for (int i = 0; i < 6; ++i) {
                             w.dispatch_scroll_wheel(ScrollWheelEvent{
                                 Point<Pixels>{px(560.0f), px(340.0f)},
                                 Point<Pixels>{px(0.0f), px(-220.0f)},
                             });
                         }
                         w.refresh();
                         w.draw_frame();
                     });
    }

    // 27: Titlebar Icons at 1.25x DPI (1300x850) — verifies identical optical weight across Moon/Min/Max/Close
    {
        constexpr std::uint32_t kLogicalW = 1040u;
        constexpr std::uint32_t kLogicalH = 680u;
        WindowOptions scene_opts;
        scene_opts.title = "cclash";
        scene_opts.size = size(px(static_cast<float>(kLogicalW)), px(static_cast<float>(kLogicalH)));
        scene_opts.ui_scale = 1.25f;
        scene_opts.renderer = RendererBackend::Cpu;
        auto scene_win = cgui::kit::create_headless_window(app, scene_opts);
        EXPECT_TRUE(scene_win != nullptr);
        if (scene_win) {
            WorkbenchState local_vm = make_base_fixture();
            local_vm.active_tab = UiTab::Overview;
            WorkbenchUiHandles local_handles{};
            scene_win->set_root_render([&](Window& w) -> AnyElement {
                return render_workbench(local_vm, cbs, local_handles, w, app);
            });
            cgui::kit::set_theme(app, ThemePreset::FluentLight);
            scene_win->draw_frame();
            const auto path = out_dir / "27_titlebar_icons_125x_light.png";
            EXPECT_TRUE(cgui::kit::save_frame_png(*scene_win, path));
            EXPECT_TRUE(verify_png_dimensions(path, 1300u, 850u));
        }
    }

    // 28: Dark Overview (verifies Duotone Sun + unified 16px WinMin/WinMax/WinClose + vector flags on Dark)
    {
        auto vm = make_base_fixture();
        vm.active_tab = UiTab::Overview;
        render_scene("28_titlebar_icons_dark.png", ThemePreset::FluentDark, vm);
    }

    // w37 Visual Verification Scenes (Horizontal Brand Header, Expiry Date, Bottom Zero-Shift Update Capsule & AppUpdate Floating Panel)
    {
        ReleaseUpdateInfo upd_info;
        upd_info.version = "0.1.3";
        upd_info.tag_name = "v0.1.3";
        upd_info.asset_name = "cclash-setup-windows-x64.exe";
        upd_info.asset_size = 37853594ULL; // 36.1 MB
        upd_info.notes =
            "- 横排品牌栏与侧栏底部零位移更新提醒\n"
            "- 完整下载进度条与后台下载支持\n"
            "- 使用中安全替换文件与自动重启恢复代理\n"
            "- 升级失败自动回滚保护";

        // 01_overview_horizontal_light.png: Horizontal 54px brand header + "24 天后于 2027-01-20 到期"
        {
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Overview;
            vm.active_profile_expiry_text = "24 天后于 2027-01-20 到期";
            render_scene("01_overview_horizontal_light.png", ThemePreset::FluentLight, vm);
        }

        // 02_update_available_light.png: CCL-28 Available sidebar capsule + AppUpdate floating panel
        {
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Overview;
            vm.active_profile_expiry_text = "24 天后于 2027-01-20 到期";
            vm.settings.update_state = update_state::Available{upd_info};
            vm.settings.last_update_info = upd_info;
            vm.modal = UiModalState{UiModalKind::AppUpdate};
            render_scene("02_update_available_light.png", ThemePreset::FluentLight, vm);
        }

        // 03_update_downloading_dark.png: CCL-29 Downloading sidebar capsule + Settings inline progress + AppUpdate panel
        {
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Settings;
            vm.settings.update_state = update_state::Downloading{
                upd_info,
                24226300ULL, // 23.1 MB (64%)
                upd_info.asset_size,
                5033164ULL,  // 4.8 MB/s
                3u,
            };
            vm.settings.last_update_info = upd_info;
            vm.modal = UiModalState{UiModalKind::AppUpdate};
            render_scene("03_update_downloading_dark.png", ThemePreset::FluentDark, vm,
                         [](Window& w) {
                             for (int i = 0; i < 8; ++i) {
                                 w.dispatch_scroll_wheel(ScrollWheelEvent{
                                     Point<Pixels>{px(900.0f), px(340.0f)},
                                     Point<Pixels>{px(0.0f), px(-212.0f)},
                                 });
                             }
                             w.refresh();
                             w.draw_frame();
                         });
        }

        // 04_update_ready_light.png: CCL-30 Ready green sidebar capsule + Ready AppUpdate floating panel
        {
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Overview;
            vm.active_profile_expiry_text = "24 天后于 2027-01-20 到期";
            vm.settings.update_state = update_state::Ready{upd_info, std::filesystem::path(L"C:\\Temp\\cclash-setup.exe")};
            vm.settings.last_update_info = upd_info;
            vm.modal = UiModalState{UiModalKind::AppUpdate};
            render_scene("04_update_ready_light.png", ThemePreset::FluentLight, vm);
        }

        // 05_sidebar_rail_downloading_light.png: 56px Rail with 40x36 Downloading capsule (64% + 26x4 bar)
        {
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Overview;
            vm.sidebar_mode = SidebarMode::Rail;
            vm.active_profile_expiry_text = "24 天后于 2027-01-20 到期";
            vm.settings.update_state = update_state::Downloading{
                upd_info,
                24226300ULL,
                upd_info.asset_size,
                5033164ULL,
                3u,
            };
            vm.settings.last_update_info = upd_info;
            render_scene("05_sidebar_rail_downloading_light.png", ThemePreset::FluentLight, vm);
        }

        // w40 Traffic Analytics (Stats) Visual Verification Scenes (CCL-31, CCL-32 & Nav + Update Capsule Zero Overlap)
        {
            // 01_stats_apps_light.png (CCL-31 1:1)
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Stats;
            vm.stats.time_range = StatsTimeRange::Today;
            vm.stats.scope = StatsTrafficScope::All;
            vm.stats.dimension = StatsDimension::App;
            vm.stats.sort_by = StatsSortBy::TotalDesc;
            vm.stats.total_bytes_text = "4.62 GB";
            vm.stats.down_bytes_text = "4.18 GB";
            vm.stats.up_bytes_text = "440 MB";
            vm.stats.proxy_bytes_text = "3.14 GB";
            vm.stats.direct_bytes_text = "1.48 GB";
            vm.stats.proxy_pct_text = "68%";
            vm.stats.direct_pct_text = "32%";
            vm.stats.proxy_fraction = 0.68f;
            vm.stats.total_connections_text = "1,284 次连接";
            vm.stats.peak_rate_text = "峰值 680 MB/h";
            vm.stats.trend_bars = {
                {"00:00", 0.16f, 0.10f, true},
                {"",      0.13f, 0.08f, false},
                {"",      0.09f, 0.06f, false},
                {"06:00", 0.25f, 0.15f, true},
                {"",      0.42f, 0.20f, false},
                {"",      0.58f, 0.24f, false},
                {"12:00", 0.48f, 0.21f, true},
                {"",      0.66f, 0.28f, false},
                {"",      0.72f, 0.28f, false},
                {"18:00", 0.60f, 0.24f, true},
                {"",      0.54f, 0.22f, false},
                {"现在",   0.46f, 0.18f, true},
            };
            vm.stats.rows = {
                {1, "chrome.exe", "184 连接 · 主要经 日本东京 01", StatsRouteKind::Proxy, 1.00f, 0.00f, "34.2%", "1.58 GB", "↓ 1.49 GB  ↑ 92 MB", StatsDimension::App},
                {2, "steam.exe", "42 连接 · 直连规则包", StatsRouteKind::Direct, 0.00f, 0.72f, "24.6%", "1.14 GB", "↓ 1.10 GB  ↑ 41 MB", StatsDimension::App},
                {3, "cursor.exe", "312 连接 · 主要经 美国圣何塞 01", StatsRouteKind::Proxy, 0.50f, 0.00f, "16.8%", "794 MB", "↓ 682 MB  ↑ 112 MB", StatsDimension::App},
                {4, "telegram.exe", "68 连接 · 主要经 新加坡 BGP 03", StatsRouteKind::Proxy, 0.34f, 0.00f, "11.2%", "530 MB", "↓ 448 MB  ↑ 82 MB", StatsDimension::App},
                {5, "onedrive.exe", "95 连接 · 代理 62% / 直连 38%", StatsRouteKind::Mixed, 0.14f, 0.08f, "7.4%", "350 MB", "↓ 240 MB  ↑ 110 MB", StatsDimension::App},
                {6, "git.exe", "29 连接 · GitHub 规则包", StatsRouteKind::Proxy, 0.17f, 0.00f, "5.8%", "274 MB", "↓ 218 MB  ↑ 56 MB", StatsDimension::App},
            };
            render_scene("01_stats_apps_light.png", ThemePreset::FluentLight, vm);
        }

        {
            // 02_stats_domains_dark_menu.png (CCL-32 1:1 with open `···` menu on row #2 github.com)
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Stats;
            vm.stats.time_range = StatsTimeRange::Last7Days;
            vm.stats.scope = StatsTrafficScope::ProxyOnly;
            vm.stats.dimension = StatsDimension::Domain;
            vm.stats.sort_by = StatsSortBy::TotalDesc;
            vm.stats.total_bytes_text = "18.4 GB";
            vm.stats.down_bytes_text = "16.5 GB";
            vm.stats.up_bytes_text = "1.90 GB";
            vm.stats.proxy_bytes_text = "18.4 GB";
            vm.stats.direct_bytes_text = "5.80 GB";
            vm.stats.proxy_pct_text = "76%";
            vm.stats.direct_pct_text = "24%";
            vm.stats.proxy_fraction = 0.76f;
            vm.stats.total_connections_text = "4,820 次连接";
            vm.stats.peak_rate_text = "峰值 920 MB/h";
            vm.stats.trend_bars = {
                {"12-21", 0.35f, 0.14f, true},
                {"",      0.44f, 0.16f, false},
                {"",      0.54f, 0.18f, false},
                {"12-22", 0.46f, 0.16f, true},
                {"",      0.70f, 0.24f, false},
                {"",      0.76f, 0.24f, false},
                {"12-24", 0.62f, 0.20f, true},
                {"",      0.68f, 0.22f, false},
                {"",      0.78f, 0.22f, false},
                {"12-26", 0.58f, 0.18f, true},
                {"",      0.64f, 0.20f, false},
                {"今日",   0.54f, 0.18f, true},
            };
            vm.stats.rows = {
                {1, "googlevideo.com", "412 连接 · 日本东京 01", StatsRouteKind::Proxy, 1.00f, 0.00f, "38.4%", "7.06 GB", "↓ 6.84 GB  ↑ 220 MB", StatsDimension::Domain},
                {2, "github.com", "628 连接 · 日本大阪 02", StatsRouteKind::Proxy, 0.55f, 0.00f, "21.0%", "3.86 GB", "↓ 3.22 GB  ↑ 640 MB", StatsDimension::Domain},
                {3, "api.anthropic.com", "1,042 连接 · 美国圣何塞 01", StatsRouteKind::Proxy, 0.38f, 0.00f, "14.5%", "2.67 GB", "↓ 2.15 GB  ↑ 520 MB", StatsDimension::Domain},
                {4, "cloudfront.net", "276 连接 · 新加坡 BGP 03", StatsRouteKind::Proxy, 0.28f, 0.00f, "10.8%", "1.99 GB", "↓ 1.85 GB  ↑ 140 MB", StatsDimension::Domain},
                {5, "registry-1.docker.io", "154 连接 · 日本东京 01", StatsRouteKind::Proxy, 0.23f, 0.00f, "8.9%", "1.64 GB", "↓ 1.46 GB  ↑ 180 MB", StatsDimension::Domain},
                {6, "discord.com", "388 连接 · 香港 IEPL 02", StatsRouteKind::Proxy, 0.17f, 0.00f, "6.4%", "1.18 GB", "↓ 990 MB  ↑ 190 MB", StatsDimension::Domain},
            };
            vm.context_menu = UiContextMenuState{
                UiContextMenuKind::StatsItem,
                "domain:github.com",
                "github.com",
                "domain",
                838.0f,
                422.0f,
            };
            render_scene("02_stats_domains_dark_menu.png", ThemePreset::FluentDark, vm);
        }

        {
            // 03_overview_stats_nav_update_light.png (verifies 统计 nav + bottom update capsule zero overlap!)
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Overview;
            vm.active_profile_expiry_text = "24 天后于 2027-01-20 到期";
            vm.settings.update_state = update_state::Available{upd_info};
            vm.settings.last_update_info = upd_info;
            render_scene("03_overview_stats_nav_update_light.png", ThemePreset::FluentLight, vm);
        }

        // w43 Refactored 2-Tab Diagnostics Scenes (CCL-06, CCL-33, CCL-34 1:1)
        {
            // 01_diag_link_light.png (CCL-06 1:1)
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Diagnostics;
            vm.endpoint_status = UiCheckStatus::Warning;
            vm.diag.active_tab = DiagnosticsTab::Link;
            vm.diag.headline = "当前节点连接超时";
            vm.diag.elapsed_ms = 380;
            vm.diag.overall_status = UiCheckStatus::Warning;
            vm.diag.repairs = {
                {"0", "切换至香港 IEPL 02", true},
            };
            vm.diag.hops = {
                {"本机配置", "3/3", UiCheckStatus::Ok},
                {"当前网络", "3/3", UiCheckStatus::Ok},
                {"代理节点", "1 异常", UiCheckStatus::Error},
            };
            vm.diag.groups = {
                {"本机配置", "3/3 正常", false, {
                    {"内核端口", "127.0.0.1:7897", true, "正常", UiCheckStatus::Ok, ""},
                    {"系统代理", "规则 · 已开启", false, "正常", UiCheckStatus::Ok, ""},
                    {"系统时钟", "偏差 +0.2s", true, "正常", UiCheckStatus::Ok, ""},
                }},
                {"当前网络", "3/3 正常", false, {
                    {"DNS 解析", "223.5.5.5", true, "18 ms", UiCheckStatus::Ok, ""},
                    {"门户认证", "无劫持", false, "正常", UiCheckStatus::Ok, ""},
                    {"直连外网", "connect.rom.miui.com", true, "31 ms", UiCheckStatus::Ok, ""},
                }},
                {"代理节点", "1 异常", true, {
                    {"当前订阅", "Nebula Pro · 余 63.8 GB", false, "正常", UiCheckStatus::Ok, ""},
                    {"当前节点", "日本东京 04", false, "超时", UiCheckStatus::Error, "JP"},
                    {"备选抽样", "5/5 可达 · 最快香港 IEPL 02", false, "24 ms", UiCheckStatus::Ok, ""},
                }},
            };
            render_scene("01_diag_link_light.png", ThemePreset::FluentLight, vm);
        }

        {
            // w48 Live Favicon Fetch + Cache Smoke Test + Cards/List Dual View Renders
            using C = WebsiteCategory;
            const auto all_sites = cclash::engine::default_mainstream_websites();
            EXPECT_TRUE(all_sites.size() == 32u);

            // Fetch real live favicons into out_dir/live_favicons (non-fatal if offline in sandbox; exercises real WIC ICO/PNG decoding)
            const auto live_cache_dir = out_dir / "live_favicons";
            std::vector<WebsiteProbeTarget> live_sample;
            for (const auto& t : all_sites) {
                if (t.id == "baidu" || t.id == "bilibili" || t.id == "zhihu" || t.id == "taobao" ||
                    t.id == "wechat" || t.id == "netease" || t.id == "apple" || t.id == "github" ||
                    t.id == "cloudflare" || t.id == "docker" || t.id == "google" || t.id == "youtube" ||
                    t.id == "netflix" || t.id == "steam" || t.id == "chatgpt" || t.id == "gemini" ||
                    t.id == "x" || t.id == "scholar" || t.id == "arxiv") {
                    live_sample.push_back(t);
                }
            }

            std::vector<std::pair<std::string, UiFaviconBitmap>> fetched_icons;
            cclash::engine::fetch_favicons_batch(
                live_sample,
                live_cache_dir,
                std::nullopt,
                true,
                [&](const std::string& id, cclash::engine::DecodedFavicon icon) {
                    if (icon.valid()) {
                        fetched_icons.emplace_back(
                            id,
                            UiFaviconBitmap{
                                icon.width, icon.height, icon.cache_hash, icon.dark_glyph, std::move(icon.bgra)});
                    }
                },
                2500u,
                8u);
            std::printf("[INFO] w48 live_favicons fetched & WIC-decoded: %zu / %zu\n",
                        fetched_icons.size(), live_sample.size());

            // Helper to synthesize a crisp dark-glyph icon if a dark-logo site wasn't reachable without proxy
            auto make_synth_favicon = [](std::uint8_t r, std::uint8_t g, std::uint8_t b, bool transparent_margin) {
                std::vector<std::uint8_t> bgra(48u * 48u * 4u, 0u);
                const std::uint32_t pad = transparent_margin ? 8u : 0u;
                for (std::uint32_t y = pad; y < 48u - pad; ++y) {
                    for (std::uint32_t x = pad; x < 48u - pad; ++x) {
                        const std::size_t idx = (static_cast<std::size_t>(y) * 48u + x) * 4u;
                        bgra[idx + 0u] = b;
                        bgra[idx + 1u] = g;
                        bgra[idx + 2u] = r;
                        bgra[idx + 3u] = 0xFFu;
                    }
                }
                auto png = cclash::engine::encode_bgra_to_png(48u, 48u, bgra);
                EXPECT_TRUE(png.has_value());
                auto dec = cclash::engine::decode_favicon_bytes(*png, 48u);
                EXPECT_TRUE(dec.has_value());
                return UiFaviconBitmap{
                    dec->width, dec->height, dec->cache_hash, dec->dark_glyph, std::move(dec->bgra)};
            };

            auto attach_favicons = [&](std::vector<UiWebsiteProbeCard>& cards, bool leave_claude_fallback) {
                for (auto& c : cards) {
                    if (leave_claude_fallback && c.id == "claude") {
                        c.favicon = UiFaviconBitmap{};
                        continue;
                    }
                    for (const auto& [fid, fbmp] : fetched_icons) {
                        if (fid == c.id) {
                            c.favicon = fbmp;
                            break;
                        }
                    }
                    // Guarantee dark-glyph backing-plate test on github even without overseas proxy
                    if (!c.favicon.valid() && (c.id == "github" || c.id == "x")) {
                        c.favicon = make_synth_favicon(0x18u, 0x1Au, 0x1Fu, true);
                    }
                }
            };

            // 02_diag_websites_cards_light.png (CCL-33 Cards View — real cached favicons + fallback badge)
            auto vm = make_base_fixture();
            vm.active_tab = UiTab::Diagnostics;
            vm.diag.active_tab = DiagnosticsTab::Websites;
            vm.diag.site_category = C::All;
            vm.diag.site_view_mode = WebsiteViewMode::Cards;
            vm.diag.websites = {
                {"baidu",       "百度",         "baidu.com",           C::Domestic, false, WebsiteProbeStatus::Reachable, 24,  200, {}},
                {"bilibili",    "哔哩哔哩",     "bilibili.com",        C::Domestic, false, WebsiteProbeStatus::Reachable, 31,  200, {}},
                {"zhihu",       "知乎",         "zhihu.com",           C::Domestic, false, WebsiteProbeStatus::Reachable, 29,  200, {}},
                {"chatgpt",     "ChatGPT",      "chatgpt.com",         C::Ai,       true,  WebsiteProbeStatus::Reachable, 118, 200, {}},
                {"claude",      "Claude",       "claude.ai",           C::Ai,       true,  WebsiteProbeStatus::Reachable, 126, 200, {}},
                {"gemini",      "Gemini",       "gemini.google.com",   C::Ai,       true,  WebsiteProbeStatus::Reachable, 94,  200, {}},
                {"github",      "GitHub",       "github.com",          C::Dev,      true,  WebsiteProbeStatus::Reachable, 74,  200, {}},
                {"cloudflare",  "Cloudflare",   "cloudflare.com",      C::Dev,      true,  WebsiteProbeStatus::Reachable, 48,  200, {}},
                {"docker",      "Docker Hub",   "hub.docker.com",      C::Dev,      true,  WebsiteProbeStatus::Reachable, 88,  200, {}},
                {"youtube",     "YouTube",      "youtube.com",         C::Media,    true,  WebsiteProbeStatus::Reachable, 84,  200, {}},
                {"netflix",     "Netflix",      "netflix.com",         C::Media,    true,  WebsiteProbeStatus::Reachable, 104, 200, {}},
                {"x",           "X",            "x.com",               C::Social,   true,  WebsiteProbeStatus::Reachable, 78,  200, {}},
                {"steam",       "Steam",        "steampowered.com",    C::Gaming,   true,  WebsiteProbeStatus::Reachable, 96,  200, {}},
                {"scholar",     "Google 学术",  "scholar.google.com",  C::Academic, true,  WebsiteProbeStatus::Reachable, 82,  200, {}},
                {"arxiv",       "arXiv",        "arxiv.org",           C::Academic, true,  WebsiteProbeStatus::Reachable, 112, 200, {}},
                {"wechat",      "微信",         "weixin.qq.com",       C::Domestic, false, WebsiteProbeStatus::Reachable, 28,  200, {}},
                {"taobao",      "淘宝",         "taobao.com",          C::Domestic, false, WebsiteProbeStatus::Reachable, 35,  200, {}},
                {"netease",     "网易云音乐",   "music.163.com",       C::Domestic, false, WebsiteProbeStatus::Reachable, 33,  200, {}},
                {"perplexity",  "Perplexity",   "perplexity.ai",       C::Ai,       true,  WebsiteProbeStatus::Reachable, 89,  200, {}},
                {"huggingface", "Hugging Face", "huggingface.co",      C::Ai,       true,  WebsiteProbeStatus::Reachable, 76,  200, {}},
                {"npm",         "npm",          "registry.npmjs.org",  C::Dev,      true,  WebsiteProbeStatus::Reachable, 54,  200, {}},
                {"pypi",        "PyPI",         "pypi.org",            C::Dev,      true,  WebsiteProbeStatus::Reachable, 58,  200, {}},
                {"apple",       "Apple",        "apple.com",           C::Dev,      false, WebsiteProbeStatus::Reachable, 42,  200, {}},
                {"spotify",     "Spotify",      "spotify.com",         C::Media,    true,  WebsiteProbeStatus::Reachable, 71,  200, {}},
                {"twitch",      "Twitch",       "twitch.tv",           C::Media,    true,  WebsiteProbeStatus::Reachable, 86,  200, {}},
                {"google",      "Google",       "google.com",          C::Social,   true,  WebsiteProbeStatus::Reachable, 62,  204, {}},
                {"telegram",    "Telegram",     "telegram.org",        C::Social,   true,  WebsiteProbeStatus::Reachable, 67,  200, {}},
                {"reddit",      "Reddit",       "reddit.com",          C::Social,   true,  WebsiteProbeStatus::Reachable, 73,  200, {}},
                {"discord",     "Discord",      "discord.com",         C::Gaming,   true,  WebsiteProbeStatus::Reachable, 69,  200, {}},
                {"epic",        "Epic Games",   "store.epicgames.com", C::Gaming,   true,  WebsiteProbeStatus::Reachable, 81,  200, {}},
                {"ieee",        "IEEE Xplore",  "ieeexplore.ieee.org", C::Academic, true,  WebsiteProbeStatus::Reachable, 92,  200, {}},
                {"wikipedia",   "Wikipedia",    "wikipedia.org",       C::Academic, true,  WebsiteProbeStatus::Reachable, 64,  200, {}},
            };
            attach_favicons(vm.diag.websites, true);
            render_scene("02_diag_websites_cards_light.png", ThemePreset::FluentLight, vm);

            // 03_diag_websites_list_dark.png (CCL-34 List View — real favicons + dark_glyph light plate + Claude fallback)
            auto vm_dark = make_base_fixture();
            vm_dark.active_tab = UiTab::Diagnostics;
            vm_dark.endpoint_status = UiCheckStatus::Warning;
            vm_dark.diag.active_tab = DiagnosticsTab::Websites;
            vm_dark.diag.site_category = C::All;
            vm_dark.diag.site_view_mode = WebsiteViewMode::List;
            vm_dark.diag.websites = {
                {"baidu",       "百度",         "baidu.com",           C::Domestic, false, WebsiteProbeStatus::Reachable,     26,  200, {}},
                {"bilibili",    "哔哩哔哩",     "bilibili.com",        C::Domestic, false, WebsiteProbeStatus::Reachable,     33,  200, {}},
                {"zhihu",       "知乎",         "zhihu.com",           C::Domestic, false, WebsiteProbeStatus::Reachable,     31,  200, {}},
                {"github",      "GitHub",       "github.com",          C::Dev,      true,  WebsiteProbeStatus::Reachable,     79,  200, {}},
                {"taobao",      "淘宝",         "taobao.com",          C::Domestic, false, WebsiteProbeStatus::Reachable,     37,  200, {}},
                {"netflix",     "Netflix",      "netflix.com",         C::Media,    true,  WebsiteProbeStatus::GeoRestricted, 0,   403, {}},
                {"steam",       "Steam",        "steampowered.com",    C::Gaming,   true,  WebsiteProbeStatus::Reachable,     284, 200, {}},
                {"chatgpt",     "ChatGPT",      "chatgpt.com",         C::Ai,       true,  WebsiteProbeStatus::GeoRestricted, 0,   403, {}},
                {"claude",      "Claude",       "claude.ai",           C::Ai,       true,  WebsiteProbeStatus::Timeout,       0,   0,   {}},
                {"apple",       "Apple",        "apple.com",           C::Dev,      false, WebsiteProbeStatus::Reachable,     45,  200, {}},
                {"wechat",      "微信",         "weixin.qq.com",       C::Domestic, false, WebsiteProbeStatus::Reachable,     29,  200, {}},
                {"netease",     "网易云音乐",   "music.163.com",       C::Domestic, false, WebsiteProbeStatus::Reachable,     35,  200, {}},
                {"gemini",      "Gemini",       "gemini.google.com",   C::Ai,       true,  WebsiteProbeStatus::Reachable,     95,  200, {}},
                {"perplexity",  "Perplexity",   "perplexity.ai",       C::Ai,       true,  WebsiteProbeStatus::Reachable,     88,  200, {}},
                {"huggingface", "Hugging Face", "huggingface.co",      C::Ai,       true,  WebsiteProbeStatus::Reachable,     74,  200, {}},
                {"cloudflare",  "Cloudflare",   "cloudflare.com",      C::Dev,      true,  WebsiteProbeStatus::Reachable,     52,  200, {}},
                {"docker",      "Docker Hub",   "hub.docker.com",      C::Dev,      true,  WebsiteProbeStatus::Reachable,     86,  200, {}},
                {"npm",         "npm",          "registry.npmjs.org",  C::Dev,      true,  WebsiteProbeStatus::Reachable,     56,  200, {}},
                {"pypi",        "PyPI",         "pypi.org",            C::Dev,      true,  WebsiteProbeStatus::Reachable,     59,  200, {}},
                {"youtube",     "YouTube",      "youtube.com",         C::Media,    true,  WebsiteProbeStatus::Reachable,     91,  200, {}},
                {"spotify",     "Spotify",      "spotify.com",         C::Media,    true,  WebsiteProbeStatus::Reachable,     72,  200, {}},
                {"twitch",      "Twitch",       "twitch.tv",           C::Media,    true,  WebsiteProbeStatus::Reachable,     84,  200, {}},
                {"google",      "Google",       "google.com",          C::Social,   true,  WebsiteProbeStatus::Reachable,     68,  204, {}},
                {"x",           "X",            "x.com",               C::Social,   true,  WebsiteProbeStatus::Reachable,     77,  200, {}},
                {"telegram",    "Telegram",     "telegram.org",        C::Social,   true,  WebsiteProbeStatus::Reachable,     69,  200, {}},
                {"reddit",      "Reddit",       "reddit.com",          C::Social,   true,  WebsiteProbeStatus::Reachable,     75,  200, {}},
                {"discord",     "Discord",      "discord.com",         C::Gaming,   true,  WebsiteProbeStatus::Reachable,     71,  200, {}},
                {"epic",        "Epic Games",   "store.epicgames.com", C::Gaming,   true,  WebsiteProbeStatus::Reachable,     82,  200, {}},
                {"scholar",     "Google 学术",  "scholar.google.com",  C::Academic, true,  WebsiteProbeStatus::Reachable,     83,  200, {}},
                {"arxiv",       "arXiv",        "arxiv.org",           C::Academic, true,  WebsiteProbeStatus::Reachable,     114, 200, {}},
                {"ieee",        "IEEE Xplore",  "ieeexplore.ieee.org", C::Academic, true,  WebsiteProbeStatus::Reachable,     93,  200, {}},
                {"wikipedia",   "Wikipedia",    "wikipedia.org",       C::Academic, true,  WebsiteProbeStatus::Reachable,     65,  200, {}},
            };
            attach_favicons(vm_dark.diag.websites, true);
            render_scene("03_diag_websites_list_dark.png", ThemePreset::FluentDark, vm_dark);
        }
    }

    // Stress Test: 12,000-row Subscription Rules + Interactive Vertical Scrollbar Click & Drag (verifies zero freeze & zero 0xC0000005 crash!)
    {
        WindowOptions opts;
        opts.title = "cclash";
        opts.size = size(px(1040.0f), px(680.0f));
        opts.ui_scale = 1.0f;
        opts.renderer = RendererBackend::Cpu;
        auto win = cgui::kit::create_headless_window(app, opts);
        EXPECT_TRUE(win != nullptr);
        if (win) {
            WorkbenchState stress_vm = make_base_fixture();
            stress_vm.active_tab = UiTab::Rules;
            stress_vm.rules_tab = RulesTab::Subscription;
            auto big_rules = std::make_shared<std::vector<UiRuleRow>>();
            big_rules->reserve(12000u);
            for (std::uint32_t i = 0; i < 12000u; ++i) {
                big_rules->push_back(UiRuleRow{
                    i + 1u,
                    "DOMAIN-SUFFIX",
                    "域名后缀",
                    "rule-" + std::to_string(i) + ".example.com",
                    "rule-" + std::to_string(i) + ".example.com",
                    (i % 3u == 0u) ? "DIRECT" : "节点选择",
                    (i % 3u == 0u) ? "直连" : "节点选择",
                });
            }
            stress_vm.subscription_rules = std::move(big_rules);

            WorkbenchUiHandles stress_handles{};
            win->set_root_render([&](Window& w) -> AnyElement {
                return render_workbench(stress_vm, cbs, stress_handles, w, app);
            });
            cgui::kit::set_theme(app, ThemePreset::FluentLight);
            const auto t0 = std::chrono::steady_clock::now();
            win->draw_frame();
            for (int step = 0; step < 5; ++step) {
                win->dispatch_scroll_wheel(ScrollWheelEvent{
                    Point<Pixels>{px(600.0f), px(340.0f)},
                    Point<Pixels>{px(0.0f), px(-400.0f)},
                });
                win->refresh();
                win->draw_frame();
            }
            // Interactive vertical scrollbar click + drag along the right track edge (x = 1011, y = 220 -> 480)
            MouseDownEvent md{};
            md.button = MouseButton::Left;
            md.position = Point<Pixels>{px(1011.0f), px(220.0f)};
            md.click_count = 1;
            win->dispatch_mouse_down(md);
            win->refresh();
            win->draw_frame();
            for (int step = 0; step < 6; ++step) {
                const float drag_y = 220.0f + static_cast<float>(step + 1) * 42.0f;
                win->dispatch_mouse_move(MouseMoveEvent{Point<Pixels>{px(1011.0f), px(drag_y)}});
                win->refresh();
                win->draw_frame();
            }
            MouseUpEvent mu{};
            mu.button = MouseButton::Left;
            mu.position = Point<Pixels>{px(1011.0f), px(472.0f)};
            win->dispatch_mouse_up(mu);
            win->refresh();
            win->draw_frame();
            const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now() - t0)
                                        .count();
            EXPECT_TRUE(elapsed_ms < 5000);
        }
    }

    // Strict 2-mode Sidebar Transition Test: Expanded (172px) -> Rail (56px), NEVER < 55.5f
    {
        WindowOptions opts;
        opts.title = "cclash";
        opts.size = size(px(1040.0f), px(680.0f));
        opts.ui_scale = 1.0f;
        opts.renderer = RendererBackend::Cpu;
        auto win = cgui::kit::create_headless_window(app, opts);
        EXPECT_TRUE(win != nullptr);
        if (!win) return;

        WorkbenchState current_vm = make_base_fixture();
        WorkbenchUiHandles handles{};
        win->set_root_render([&](Window& w) -> AnyElement {
            return render_workbench(current_vm, cbs, handles, w, app);
        });

        auto measure_sidebar_w = [](const Window& w) -> float {
            for (const auto& q : w.scene().quads()) {
                if (q.bounds.origin.x.value <= 0.5f &&
                    q.bounds.origin.y.value <= 0.5f &&
                    q.bounds.size.height.value >= 679.0f &&
                    q.bounds.size.width.value > 1.0f &&
                    q.bounds.size.width.value < 300.0f) {
                    return q.bounds.size.width.value;
                }
            }
            return -1.0f;
        };

        cgui::kit::set_theme(app, ThemePreset::FluentLight);
        current_vm.active_tab = UiTab::Overview;
        current_vm.sidebar_mode = SidebarMode::Expanded;
        win->refresh();
        win->draw_frame();
        const float w_start = measure_sidebar_w(*win);
        EXPECT_TRUE(std::abs(w_start - 172.0f) < 0.5f);

        current_vm.sidebar_mode = SidebarMode::Rail;
        bool saw_intermediate = false;
        float w_last = w_start;
        for (int step = 0; step < 30; ++step) {
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
            win->refresh();
            win->draw_frame();
            const float w_cur = measure_sidebar_w(*win);
            EXPECT_TRUE(w_cur >= 55.5f && w_cur <= 172.5f);
            if (w_cur > 57.0f && w_cur < 171.0f) {
                saw_intermediate = true;
            }
            w_last = w_cur;
            if (saw_intermediate && std::abs(w_cur - 56.0f) < 0.5f) {
                break;
            }
        }
        if (win->animations_enabled()) {
            EXPECT_TRUE(saw_intermediate);
        }
        EXPECT_TRUE(std::abs(w_last - 56.0f) < 0.5f);

        // Verify all 12 cgui_kit theme presets render cleanly across Overview, Dns, Sync, Settings
        const std::array<UiTab, 4> check_tabs{UiTab::Overview, UiTab::Dns, UiTab::Sync, UiTab::Settings};
        for (const ThemePreset preset : kAllThemePresets) {
            cgui::kit::set_theme(app, preset);
            for (const UiTab tab : check_tabs) {
                auto vm = make_base_fixture();
                vm.active_tab = tab;
                vm.settings.theme_preset = std::string{theme_preset_name(preset)};
                current_vm = vm;
                win->draw_frame();
            }
        }
    }
}

} // namespace

#ifdef CCLASH_UNIFIED_TESTS
int run_ui_headless_tests(const std::filesystem::path& renders_dir) {
    g_failures = 0;
    test_i18n_and_tray_types();
    test_headless_scenes(renders_dir);

    if (g_failures == 0) {
        std::printf("[PASS] cclash ui_headless_tests: 29 PNGs (@2x + @1.25x + @1x) + 12k-rule scrollbar drag stress + strict 2-mode sidebar spring + 12x4 theme matrix + zero-CJK bilingual i18n passed\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] cclash ui_headless_tests: %d failure(s)\n", g_failures);
    return 1;
}
#else
int main() {
    std::error_code ec;
    const auto out_dir = std::filesystem::temp_directory_path(ec) / "cclash_headless_renders";
    test_i18n_and_tray_types();
    test_headless_scenes(out_dir);

    if (g_failures == 0) {
        std::printf("[PASS] cclash ui_headless_tests: 29 PNGs + 12k-rule scrollbar drag stress + sidebar spring + 12x4 theme matrix + bilingual i18n passed\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] cclash ui_headless_tests: %d failure(s)\n", g_failures);
    return 1;
}
#endif
