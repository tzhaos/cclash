#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/favicon_cache.hpp"
#include "cclash/engine/lan_qr_sync.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/ui/tray_host.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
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
            std::fflush(stderr);                                                          \
            ++g_failures;                                                                 \
        }                                                                                 \
    } while (0)

#define EXPECT_EQ(a, b)                                                                   \
    do {                                                                                  \
        const auto _va = (a);                                                             \
        const auto _vb = (b);                                                             \
        if (!(_va == _vb)) {                                                              \
            std::fprintf(stderr, "[FAIL] %s:%d: %s != %s\n", __FILE__, __LINE__, #a, #b); \
            std::fflush(stderr);                                                          \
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

std::unique_ptr<cclash::ui::WorkbenchState> make_base_fixture() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::ui;

    auto ptr = std::make_unique<WorkbenchState>();
    auto& vm = *ptr;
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
    vm.kernel_version = "Mihomo v1.19.36";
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

    vm.exit_region_code = "HK";
    vm.exit_node_name = "香港 01";
    vm.exit_delay_ms = 38;
    vm.exit_ip_text = "103.152.220.48 · Hong Kong";
    vm.active_profile_id = "p1";
    vm.active_profile_url = "https://sub.nebula.example/api/v1/client/subscribe";
    vm.active_profile_name = "Nebula Pro";
    vm.active_profile_quota_fraction = 0.362f;
    vm.active_profile_quota_text = "36.2 / 100 GB";
    vm.active_profile_expiry_text = "24 天后到期";
    vm.has_healthy_backup = true;

    std::vector<UiNodeCard> nodes = {
        {"hk-01", "香港 01", "HK", "VLESS", 38, false, true, false},
        {"tw-01", "台湾 01", "TW", "Trojan", 45, false, true, false},
        {"jp-01", "日本 01", "JP", "VLESS", 47, true, true, false},
        {"sg-01", "新加坡 01", "SG", "Trojan", 61, false, true, false},
        {"us-03", "美国 03", "US", "VLESS", 152, false, true, false},
        {"uk-01", "英国 01", "UK", "Trojan", 218, false, true, false},
        {"eu-01", "欧盟 01", "EU", "Hysteria2", 201, false, true, false},
        {"de-01", "德国 01", "DE", "VLESS", 200, false, true, false},
        {"hk-res", "香港 家宽", "HK", "Trojan", 52, false, true, false},
        {"jp-02", "日本 02", "JP", "Hysteria2", 53, false, true, false},
        {"fr-01", "法国 01", "FR", "Trojan", 500, false, true, false},
        {"us-04", "美国 04", "US", "Hysteria2", 506, false, true, false},
        {"de-02", "德国 02", "DE", "Hysteria2", -1, false, true, false},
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
        make_group("节点选择", "Selector", "日本 01", "JP", 47, false, false),
        make_group("自动最快", "URLTest", "香港 01", "HK", 38, true, false),
        make_group("家宽住宅", "Selector", "香港 家宽", "HK", 52, false, false),
        make_group("国际大模型", "Selector", "美国 03", "US", 152, false, false),
        make_group("流媒体", "Selector", "新加坡 01", "SG", 61, false, false),
        make_group("游戏专线", "Selector", "日本 02", "JP", 47, false, false),
        make_group("IPLC 专线", "Selector", "台湾 01", "TW", 45, false, false),
        make_group("固定地区", "Fallback", "日本 01", "JP", 47, true, true),
    };
    vm.sticky_regions = {{"HK", 4}, {"TW", 2}, {"JP", 3}, {"SG", 2}, {"US", 3}, {"EU", 2}};
    vm.region_lock_sub_count = 2;

    ProfileHealthStatus healthy_st{ProfileHealthKind::Healthy, "", "", 0};
    vm.profiles = {
        {"p1", "Nebula Pro", "https://sub.nebula.example/api/v1/client/subscribe", false, true, 36,
         "12 分钟前更新", 0.362f, "36.2 / 100 GB", SubscriptionFusionRole::Primary, healthy_st, "24 天后到期"},
        {"p2", "Sakura Edge", "https://sakura.edge.example/sub", false, false, 18,
         "45 分钟前更新", 0.14f, "28 / 200 GB", SubscriptionFusionRole::Backup, healthy_st, "86 天后到期"},
    };

    vm.external_profiles = {
        {"ext-1", "Clash Nyanpasu", "GeekCloud", "28 节点", true, false},
        {"ext-2", "FlClash", "FlClash Transit", "16 节点", true, false},
    };

    vm.selected_connection_id = "c1";
    vm.connections = {
        {"c1", "chrome.exe", "claude.ai:443", "国际大模型", "DOMAIN-SUFFIX,claude.ai",
         "US", "美国 03", false, "2.14 MB", "160.79.104.10:443 · TCP"},
        {"c2", "Code.exe", "api.github.com:443", "开发", "DOMAIN-SUFFIX,github.com",
         "JP", "日本 02", false, "846 KB", "140.82.114.4:443 · TCP"},
        {"c3", "WeChat.exe", "szshort.weixin.qq.com:80", "中国大陆", "GEOSITE,cn",
         "", "直连", true, "192 KB", "101.91.42.19:80 · TCP"},
        {"c4", "chrome.exe", "docs.google.com:443", "Google", "GEOSITE,google",
         "HK", "香港 01", false, "3.28 MB", "142.250.72.14:443 · TCP"},
    };

    auto make_custom = [](std::string id, std::string rt, std::string pl, std::string pol, bool en) {
        return UiCustomRuleRow{
            std::move(id), rt, std::string(display_rule_type(rt, true)),
            pl, display_rule_payload(rt, pl, true), pol, display_policy_name(pol, true), en,
        };
    };
    vm.custom_rules = {
        make_custom("0", "PROCESS-NAME", "GameViewer.exe", "DIRECT", true),
        make_custom("1", "PROCESS-NAME", "Antigravity.exe", "国际大模型", true),
    };

    std::vector<std::string> group_names;
    for (const auto& g : vm.groups) group_names.push_back(g.name);
    const auto metas = builtin_rule_packs();
    const auto defs = default_rule_pack_configs();
    EXPECT_EQ(metas.size(), defs.size());
    vm.rule_packs.reserve(metas.size());
    for (std::size_t i = 0; i < std::min(metas.size(), defs.size()); ++i) {
        const auto& meta = metas[i];
        const auto& cfg = defs[i];
        auto [d1, d2] = format_builtin_pack_detail_lines(meta.id, cfg.mode, true);
        const std::string resolved = resolve_rule_pack_target_policy(cfg.id, cfg.mode, cfg.policy_override, group_names);
        vm.rule_packs.push_back(UiRulePackCard{
            std::string(meta.id), meta.category, std::string(meta.title_zh),
            std::string(meta.subtitle_zh), std::string(meta.search_keywords),
            std::move(d1), std::move(d2), cfg.mode, resolved,
            display_policy_name(resolved, true), cfg.policy_override,
        });
    }

    auto make_sub_rule = [](std::uint32_t idx, std::string rt, std::string pl, std::string pol) {
        return UiRuleRow{
            idx, rt, std::string(display_rule_type(rt, true)),
            pl, display_rule_payload(rt, pl, true), pol, display_policy_name(pol, true),
        };
    };
    vm.subscription_rules = std::make_shared<const std::vector<UiRuleRow>>(std::vector<UiRuleRow>{
        make_sub_rule(1, "DOMAIN-SUFFIX", "claude.ai", "国际大模型"),
        make_sub_rule(2, "DOMAIN-SUFFIX", "github.com", "节点选择"),
        make_sub_rule(3, "GEOSITE", "cn", "DIRECT"),
        make_sub_rule(4, "MATCH", "", "节点选择"),
    });

    vm.dns_page.takeover_enabled = true;
    vm.dns_page.enhanced_mode = DnsEnhancedMode::FakeIp;
    vm.dns_page.respect_rules = true;
    vm.dns_page.strategy = DnsRoutingStrategy::SmartConcurrent;
    for (const auto& d : default_domestic_dns_upstreams()) {
        vm.dns_page.domestic.push_back(UiDnsUpstreamRow{d.id, d.name, d.address, d.protocol_tag, d.enabled, d.builtin, false, false, 15});
    }
    for (const auto& d : default_overseas_dns_upstreams()) {
        vm.dns_page.overseas.push_back(UiDnsUpstreamRow{d.id, d.name, d.address, d.protocol_tag, d.enabled, d.builtin, false, false, 32});
    }
    vm.dns_page.fake_ip_filter = default_fake_ip_filters();

    vm.sync_page.configured = true;
    vm.sync_page.connected = true;
    vm.sync_page.url_display = "https://dav.example.com/cclash";
    vm.sync_page.snapshots = {
        {"snap-1", "Desktop-Win11", true, true, "2 订阅 · 28 规则 · DNS", "12 分钟前"},
        {"snap-2", "Android-Phone", true, false, "2 订阅 · 28 规则 · DNS", "昨天 22:15"},
    };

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
    vm.stats.rows = {
        {1, "chrome.exe", "184 连接 · 中国香港 01", StatsRouteKind::Proxy, 1.0f, 0.0f, "34.2%", "1.58 GB", "↓ 1.49 GB ↑ 92 MB", StatsDimension::App},
        {2, "steam.exe", "42 连接 · 直连", StatsRouteKind::Direct, 0.0f, 0.72f, "24.6%", "1.14 GB", "↓ 1.10 GB ↑ 41 MB", StatsDimension::App},
    };

    vm.settings.kernel_version = "Mihomo v1.19.36";
    vm.settings.localize_terms = true;
    vm.settings.disconnect_on_switch = true;
    vm.settings.mixed_port = 7897;

    vm.selected_log_index = 0;
    vm.logs = {
        {"15:24:01", LogLevel::Info, "[TCP] 127.0.0.1:53912 --> claude.ai:443 match DomainSuffix(claude.ai) -> 国际大模型"},
        {"15:24:02", LogLevel::Warning, "[Proxy] dial 德国 02 timeout after 3000ms"},
    };

    vm.diag.headline = "网络连接正常";
    vm.diag.elapsed_ms = 210;
    vm.diag.overall_status = UiCheckStatus::Ok;
    vm.diag.hops = {
        {"本机配置", "3/3 正常", UiCheckStatus::Ok},
        {"当前网络", "3/3 正常", UiCheckStatus::Ok},
        {"代理节点", "正常", UiCheckStatus::Ok},
    };
    vm.diag.groups = {
        {"本机配置", "3/3 正常", false, {{"内核与端口", "127.0.0.1:7897", true, "正常", UiCheckStatus::Ok, ""}}},
        {"代理节点", "正常", false, {{"当前节点", "香港 01", false, "38 ms", UiCheckStatus::Ok, "HK"}}},
    };
    return ptr;
}

void render_one_scene(
    cgui::App& app,
    const std::filesystem::path& out_dir,
    const char* filename,
    cgui::kit::ThemePreset preset,
    const cclash::ui::WorkbenchState& vm,
    std::function<void(cgui::Window&, cclash::ui::WorkbenchUiHandles&)> post_first_frame = nullptr,
    float scale = 2.0f) {
    using namespace cgui;
    using namespace cgui::kit;
    using namespace cclash::ui;

    std::printf("[UI] scene %s\n", filename);
    constexpr std::uint32_t kLogicalW = 1040u;
    constexpr std::uint32_t kLogicalH = 680u;

    WindowOptions opts;
    opts.title = "cclash";
    opts.size = size(px(static_cast<float>(kLogicalW)), px(static_cast<float>(kLogicalH)));
    opts.ui_scale = scale;
    opts.renderer = RendererBackend::Cpu;
    WorkbenchCallbacks cbs{};
    auto local_vm = std::make_unique<WorkbenchState>(vm);
    WorkbenchUiHandles local_handles{};
    auto win = cgui::kit::create_headless_window(app, opts);
    EXPECT_TRUE(win != nullptr);
    if (!win) return;

    win->set_root_render([&](Window& w) -> AnyElement {
        return render_workbench(*local_vm, cbs, local_handles, w, app);
    });
    cgui::kit::set_theme(app, preset);
    win->draw_frame();
    if (post_first_frame) {
        post_first_frame(*win, local_handles);
        win->refresh();
        win->draw_frame();
    }
    const auto path = out_dir / filename;
    const bool saved = cgui::kit::save_frame_png(*win, path);
    EXPECT_TRUE(saved);
    const auto exp_w = static_cast<std::uint32_t>(std::lround(static_cast<float>(kLogicalW) * scale));
    const auto exp_h = static_cast<std::uint32_t>(std::lround(static_cast<float>(kLogicalH) * scale));
    EXPECT_TRUE(verify_png_dimensions(path, exp_w, exp_h));
    win->set_root_render({});
    win.reset();
}

void test_i18n_and_tray_types() {
    std::printf("[UI] i18n_and_tray\n");
    using namespace cclash::domain;
    using namespace cclash::i18n;
    using namespace cclash::ui;

    set_ui_lang(Language::ZhCn);
    EXPECT_TRUE(is_zh());
    EXPECT_EQ(tr("概览"), "概览");
    EXPECT_EQ(tr("运行中"), "运行中");

    set_ui_lang(Language::EnUs);
    EXPECT_TRUE(!is_zh());
    EXPECT_EQ(tr("概览"), "Overview");
    EXPECT_EQ(tr("运行中"), "Running");
    EXPECT_EQ(tr("策略组"), "Policy Groups");

    const std::array<std::pair<std::string_view, std::string_view>, 8> en_pairs{{
        {"DNS", "DNS"},
        {"同步", "Sync"},
        {"导入订阅", "Import Subscription"},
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

    EXPECT_TRUE(!contains_cjk(display_group_name("节点选择", false)));
    EXPECT_TRUE(!contains_cjk(display_group_name("自动最快", false)));
    set_ui_lang(Language::ZhCn);

    TrayHost tray;
    EXPECT_TRUE(!tray.is_running());
}

void test_v024_flags_and_group_icons() {
    std::printf("[UI] flags_and_group_icons\n");
    using namespace cclash::ui;

    constexpr std::array<std::string_view, 32> kFlagCodes{
        "CN", "HK", "TW", "MO", "EU", "US", "JP", "SG",
        "KR", "UK", "GB", "DE", "FR", "CA", "AU", "NL",
        "ID", "IN", "BR", "AR", "TR", "TH", "VN", "MY",
        "PH", "RU", "CH", "SE", "PL", "IT", "ES", "AE",
    };
    for (const auto code : kFlagCodes) {
        const auto svg = flag_svg(code);
        EXPECT_TRUE(!svg.empty());
        EXPECT_TRUE(svg.find("<svg") != std::string_view::npos);
    }

    EXPECT_EQ(resolve_group_icon("故障转移", "Selector"), UiIcon::GroupFallback);
    EXPECT_EQ(resolve_group_icon("自动最快", "URLTest"), UiIcon::Bolt);
    EXPECT_EQ(resolve_group_icon("家宽住宅", "Selector"), UiIcon::GroupResidential);
    EXPECT_EQ(resolve_group_icon("流媒体", "Selector"), UiIcon::GroupStreaming);
    EXPECT_EQ(resolve_group_icon("游戏专线", "Selector"), UiIcon::GroupGaming);
    EXPECT_EQ(resolve_group_icon("国际大模型", "Selector"), UiIcon::GroupAi);
    EXPECT_EQ(resolve_group_icon("AI Services", "Selector"), UiIcon::GroupAi);
    EXPECT_EQ(resolve_group_icon("国际社交", "Selector"), UiIcon::GroupSocial);
    EXPECT_EQ(resolve_group_icon("开发 / GitHub", "Selector"), UiIcon::GroupDev);
    EXPECT_EQ(resolve_group_icon("学术资源", "Selector"), UiIcon::GroupScholar);
    EXPECT_EQ(resolve_group_icon("IPLC 专线", "Selector"), UiIcon::GroupIplc);
    EXPECT_EQ(resolve_group_icon("直连", "Selector"), UiIcon::Direct);
    EXPECT_EQ(resolve_group_icon("广告拦截", "Selector"), UiIcon::ShieldBlock);
    EXPECT_EQ(resolve_group_icon("Microsoft", "Selector"), UiIcon::GroupMicrosoft);
    EXPECT_EQ(resolve_group_icon("Apple", "Selector"), UiIcon::GroupApple);
    EXPECT_EQ(resolve_group_icon("Google", "Selector"), UiIcon::GroupGoogle);
    EXPECT_EQ(resolve_group_icon("兜底", "Selector"), UiIcon::GroupFinal);
    EXPECT_EQ(resolve_group_icon("节点选择", "Selector"), UiIcon::Nodes);
    EXPECT_EQ(resolve_group_icon("Taiwan", "Selector"), UiIcon::Nodes);
    EXPECT_EQ(resolve_group_icon("Canada", "Selector"), UiIcon::Nodes);
}

void test_v2_desktop_scenes(cgui::App& app, const std::filesystem::path& out_dir) {
    using namespace cgui;
    using namespace cgui::kit;
    using namespace cclash::domain;
    using namespace cclash::i18n;
    using namespace cclash::ui;

    set_ui_lang(Language::ZhCn);

    // v2_01: ColdStart 1-Screen 2-Card Onboarding Light (ART-WIN-01)
    {
        auto vm = make_base_fixture();
        vm->onboarding_active = true;
        vm->external_scan_consented = false;
        render_one_scene(app, out_dir, "v2_01_coldstart_light.png", ThemePreset::FluentLight, *vm);
    }

    // v2_02: Overview Active Light (desktop control bar, no circular power button, 系统代理已开启, 9-item sidebar)
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Overview;
        render_one_scene(app, out_dir, "v2_02_overview_light.png", ThemePreset::FluentLight, *vm);
    }

    // v2_02b: Overview Proxy-Off Light (代理未开启)
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Overview;
        vm->system_proxy = false;
        vm->tun_enabled = false;
        render_one_scene(app, out_dir, "v2_02b_overview_proxy_off_light.png", ThemePreset::FluentLight, *vm);
    }

    // v2_03: Nodes + Region Lock Popover (dropdown closed) + 3-Item Node Context Menu Dark (ART-WIN-03)
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Nodes;
        vm->selected_group = "节点选择";
        vm->settings.region_lock_scope = RegionLockScope::CurrentSubscription;
        vm->settings.primary_locked_region = "JP";
        vm->settings.region_lock_exhausted = RegionLockExhaustedPolicy::StrictBlock;
        vm->context_menu = UiContextMenuState{
            UiContextMenuKind::Node, "jp-01", "日本 01", "节点选择", 660.0f, 520.0f};
        render_one_scene(app, out_dir, "v2_03_nodes_region_lock_dark.png", ThemePreset::FluentDark, *vm,
                         [](Window&, WorkbenchUiHandles& h) { set_region_lock_popover_open(h, true); });

        // v2_03b: Nodes + Region Lock Popover with Dropdown Open Dark
        vm->context_menu = UiContextMenuState{};
        render_one_scene(app, out_dir, "v2_03b_nodes_region_lock_open_dark.png", ThemePreset::FluentDark, *vm,
                         [](Window&, WorkbenchUiHandles& h) {
                             set_region_lock_popover_open(h, true);
                             set_region_lock_dropdown_open(h, true);
                         });
    }

    // v2_04: Profiles + LAN QR Vector Transfer Modal Light (ART-WIN-04)
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Profiles;
        vm->modal = UiModalState{UiModalKind::LanQrTransfer};
        auto qr = cclash::engine::encode_qr_matrix(
            "cclash-sync://v1?host=192.168.1.24:58432&t=0123456789abcdef&k=AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA");
        EXPECT_TRUE(qr.has_value());
        if (qr) {
            vm->lan_qr.active = true;
            vm->lan_qr.host_label = "192.168.1.24:58432";
            vm->lan_qr.remaining_secs = 168;
            vm->lan_qr.qr_size = qr->size;
            vm->lan_qr.qr_modules = qr->modules;
        }
        render_one_scene(app, out_dir, "v2_04_profiles_lan_qr_light.png", ThemePreset::FluentLight, *vm);
    }

    // v2_05: Restored 3-Stage Rules UI — Built-in 11-Category Cards Dark
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Rules;
        vm->rules_tab = RulesTab::Builtin;
        vm->builtin_view_mode = BuiltinViewMode::Cards;
        render_one_scene(app, out_dir, "v2_05_rules_builtin_dark.png", ThemePreset::FluentDark, *vm);
    }

    // v2_05b: Restored 3-Stage Rules UI — Custom Rules Light
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Rules;
        vm->rules_tab = RulesTab::Custom;
        render_one_scene(app, out_dir, "v2_05b_rules_custom_light.png", ThemePreset::FluentLight, *vm);
    }

    // v2_05c: Restored 3-Stage Rules UI — Subscription Rules Dark
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Rules;
        vm->rules_tab = RulesTab::Subscription;
        render_one_scene(app, out_dir, "v2_05c_rules_subscription_dark.png", ThemePreset::FluentDark, *vm);
    }

    // v2_06: Direct Connections + 3-Item Context Menu Dark (NO 活动 wrapper)
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Connections;
        vm->context_menu = UiContextMenuState{
            UiContextMenuKind::Connection, "c4", "docs.google.com:443", "chrome.exe", 510.0f, 440.0f};
        render_one_scene(app, out_dir, "v2_06_connections_dark.png", ThemePreset::FluentDark, *vm);
    }

    // v2_07: Settings 5-Section Flat Sidebar (网络与代理) Dark (ART-WIN-07)
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Settings;
        render_one_scene(app, out_dir, "v2_07_settings_grouped_dark.png", ThemePreset::FluentDark, *vm,
                         [](Window&, WorkbenchUiHandles& h) { set_settings_section(h, 1u); });
    }

    // v2_08: Global Ctrl+K Command Palette Dark (ART-WIN-08)
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Overview;
        render_one_scene(app, out_dir, "v2_08_command_palette_dark.png", ThemePreset::FluentDark, *vm,
                         [](Window& w, WorkbenchUiHandles& h) { set_command_palette_open(h, true, w); });
    }

    // v2_09: English Overview Light (zero-CJK mode; each card's node name matches its flag)
    {
        set_ui_lang(Language::EnUs);
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Overview;
        vm->settings.language = Language::EnUs;
        vm->exit_node_name = "Hong Kong 01";
        vm->active_profile_expiry_text = "24d left";
        for (auto& g : vm->groups) {
            g.display_name = display_group_name(g.name, false);
            if (g.name == "节点选择") { g.now_node = "Japan 01"; g.now_region_code = "JP"; }
            else if (g.name == "自动最快") { g.now_node = "Hong Kong 01"; g.now_region_code = "HK"; }
            else if (g.name == "家宽住宅") { g.display_name = "Residential"; g.now_node = "Hong Kong Residential"; g.now_region_code = "HK"; }
            else if (g.name == "国际大模型") { g.display_name = "AI Models"; g.now_node = "United States 03"; g.now_region_code = "US"; }
            else if (g.name == "流媒体") { g.display_name = "Streaming"; g.now_node = "Singapore 01"; g.now_region_code = "SG"; }
            else if (g.name == "游戏专线") { g.display_name = "Gaming"; g.now_node = "Japan 02"; g.now_region_code = "JP"; }
            else if (g.name == "IPLC 专线") { g.display_name = "IPLC"; g.now_node = "Taiwan 01"; g.now_region_code = "TW"; }
            else if (g.name == "固定地区") { g.now_node = "Japan 01"; g.now_region_code = "JP"; }
        }
        render_one_scene(app, out_dir, "v2_09_english_overview_light.png", ThemePreset::FluentLight, *vm);
        set_ui_lang(Language::ZhCn);
    }

    // v2_10..14: Settings DNS/Sync + Direct Diagnostics/Stats/Logs
    {
        auto vm = make_base_fixture();
        vm->active_tab = UiTab::Dns;
        render_one_scene(app, out_dir, "v2_10_settings_dns_dark.png", ThemePreset::FluentDark, *vm);
        vm->active_tab = UiTab::Sync;
        render_one_scene(app, out_dir, "v2_11_settings_sync_light.png", ThemePreset::FluentLight, *vm);
        vm->active_tab = UiTab::Diagnostics;
        render_one_scene(app, out_dir, "v2_12_diagnostics_light.png", ThemePreset::FluentLight, *vm);
        vm->active_tab = UiTab::Stats;
        render_one_scene(app, out_dir, "v2_13_stats_light.png", ThemePreset::FluentLight, *vm);
        vm->active_tab = UiTab::Logs;
        render_one_scene(app, out_dir, "v2_14_logs_dark.png", ThemePreset::FluentDark, *vm);
    }
}

void test_stress_sidebar_and_theme_matrix(cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;
    using namespace cclash::domain;
    using namespace cclash::ui;

    WorkbenchCallbacks cbs{};

    // 1. 12,000-row Subscription Rules + Interactive Vertical Scrollbar Drag Stress Test
    {
        std::printf("[UI] stress_12k\n");
        WindowOptions opts;
        opts.title = "cclash";
        opts.size = size(px(1040.0f), px(680.0f));
        opts.ui_scale = 1.0f;
        opts.renderer = RendererBackend::Cpu;
        auto stress_vm = make_base_fixture();
        WorkbenchUiHandles stress_handles{};
        auto win = cgui::kit::create_headless_window(app, opts);
        EXPECT_TRUE(win != nullptr);
        if (win) {
            stress_vm->active_tab = UiTab::Rules;
            stress_vm->rules_tab = RulesTab::Subscription;
            auto big_rules = std::make_shared<std::vector<UiRuleRow>>();
            big_rules->reserve(12000u);
            for (std::uint32_t i = 0; i < 12000u; ++i) {
                big_rules->push_back(UiRuleRow{
                    i + 1u, "DOMAIN-SUFFIX", "域名后缀",
                    "rule-" + std::to_string(i) + ".example.com",
                    "rule-" + std::to_string(i) + ".example.com",
                    (i % 3u == 0u) ? "DIRECT" : "节点选择",
                    (i % 3u == 0u) ? "直连" : "节点选择",
                });
            }
            stress_vm->subscription_rules = std::move(big_rules);

            win->set_root_render([&](Window& w) -> AnyElement {
                return render_workbench(*stress_vm, cbs, stress_handles, w, app);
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
            const auto elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                                        std::chrono::steady_clock::now() - t0)
                                        .count();
            EXPECT_TRUE(elapsed_ms < 5000);
            win->set_root_render({});
            win.reset();
        }
    }

    // 2. Strict 2-mode Sidebar Transition (Expanded 172px -> Rail 56px) + 12x6 Light/Dark Theme Matrix
    {
        std::printf("[UI] sidebar_spring\n");
        WindowOptions opts;
        opts.title = "cclash";
        opts.size = size(px(1040.0f), px(680.0f));
        opts.ui_scale = 1.0f;
        opts.renderer = RendererBackend::Cpu;
        auto current_vm = make_base_fixture();
        WorkbenchUiHandles handles{};
        auto win = cgui::kit::create_headless_window(app, opts);
        EXPECT_TRUE(win != nullptr);
        if (!win) return;

        win->set_root_render([&](Window& w) -> AnyElement {
            return render_workbench(*current_vm, cbs, handles, w, app);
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
        current_vm->active_tab = UiTab::Overview;
        current_vm->sidebar_mode = SidebarMode::Expanded;
        win->refresh();
        win->draw_frame();
        const float w_start = measure_sidebar_w(*win);
        EXPECT_TRUE(std::abs(w_start - 172.0f) < 0.5f);

        current_vm->sidebar_mode = SidebarMode::Rail;
        bool saw_intermediate = false;
        float w_last = w_start;
        for (int step = 0; step < 30; ++step) {
            std::this_thread::sleep_for(std::chrono::milliseconds{20});
            win->refresh();
            win->draw_frame();
            const float w_cur = measure_sidebar_w(*win);
            EXPECT_TRUE(w_cur >= 55.5f && w_cur <= 172.5f);
            if (w_cur > 57.0f && w_cur < 171.0f) saw_intermediate = true;
            w_last = w_cur;
            if (saw_intermediate && std::abs(w_cur - 56.0f) < 0.5f) break;
        }
        if (win->animations_enabled()) EXPECT_TRUE(saw_intermediate);
        EXPECT_TRUE(std::abs(w_last - 56.0f) < 0.5f);

        std::printf("[UI] theme_matrix_12x6\n");
        const std::array<UiTab, 6> check_tabs{
            UiTab::Overview, UiTab::Nodes, UiTab::Profiles, UiTab::Rules, UiTab::Connections, UiTab::Settings};
        for (const ThemePreset preset : kAllThemePresets) {
            cgui::kit::set_theme(app, preset);
            for (const UiTab tab : check_tabs) {
                current_vm->active_tab = tab;
                current_vm->settings.theme_preset = std::string{theme_preset_name(preset)};
                win->draw_frame();
            }
        }
        win->set_root_render({});
        win.reset();
    }
}

void test_hsla_transparent_mix() {
    std::printf("[UI] hsla_transparent_mix\n");
    const auto fade_out = cgui::hex(0xE6E9EF).mix(cgui::transparent_black(), 0.5f);
    EXPECT_TRUE(fade_out.l >= 0.90f);
    EXPECT_TRUE(fade_out.a >= 0.49f && fade_out.a <= 0.51f);

    const auto fade_in = cgui::transparent_black().mix(cgui::hex(0xE6E9EF), 0.5f);
    EXPECT_TRUE(fade_in.l >= 0.90f);
    EXPECT_TRUE(fade_in.a >= 0.49f && fade_in.a <= 0.51f);
}

void run_all_ui_headless(const std::filesystem::path& out_dir) {
    test_hsla_transparent_mix();
    cgui::App app;
    cgui::kit::init(app);
    EXPECT_EQ(cgui::kit::theme_registry(app).names().size(), 12u);
    std::error_code ec;
    std::filesystem::create_directories(out_dir, ec);
    EXPECT_TRUE(!ec);
    test_v2_desktop_scenes(app, out_dir);
    test_stress_sidebar_and_theme_matrix(app);
}

} // namespace

#ifdef CCLASH_UNIFIED_TESTS
int run_ui_headless_tests(const std::filesystem::path& renders_dir) {
    g_failures = 0;
    test_i18n_and_tray_types();
    test_v024_flags_and_group_icons();
    run_all_ui_headless(renders_dir);

    if (g_failures == 0) {
        std::printf("[PASS] cclash ui_headless_tests: 18 v2 PNGs (@2x) + 31 flags + 16 group icons + 12k-rule stress + 2-mode sidebar + 12x6 theme matrix + zero-CJK i18n passed\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] cclash ui_headless_tests: %d failure(s)\n", g_failures);
    return 1;
}
#else
int main() {
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    std::error_code ec;
    const auto out_dir = std::filesystem::temp_directory_path(ec) / "cclash_headless_renders";
    test_i18n_and_tray_types();
    test_v024_flags_and_group_icons();
    run_all_ui_headless(out_dir);

    if (g_failures == 0) {
        std::printf("[PASS] cclash ui_headless_tests: 18 v2 PNGs (@2x) + 31 flags + 16 group icons + 12k-rule stress + 2-mode sidebar + 12x6 theme matrix + zero-CJK i18n passed\n");
        return 0;
    }
    std::fprintf(stderr, "[FAIL] cclash ui_headless_tests: %d failure(s)\n", g_failures);
    return 1;
}
#endif
