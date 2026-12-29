#include "cclash/app/session_controller.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <filesystem>
#include <format>
#include <limits>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cbase/crypto.hpp"
#include "cbase/os.hpp"
#include "cclash/domain/i18n.hpp"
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
#include "cclash/engine/lan_qr_sync.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/engine/traffic_stats.hpp"
#include "cclash/engine/webdav_sync.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/task_runner.hpp"

#include "subscription_monitors.hpp"
#include "state_projector.hpp"

namespace cclash::app {

namespace {

using namespace cclash::domain;
using namespace cclash::i18n;
using namespace cclash::engine;
using namespace cclash::infra;
using namespace cclash::ui;

std::atomic<uint64_t> g_isolated_seq{1};

bool looks_like_url_or_deeplink(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    return istarts_with(s, "http://") || istarts_with(s, "https://") ||
           istarts_with(s, "clash://") || istarts_with(s, "mihomo://");
}

std::string infer_dns_protocol_tag(std::string_view addr, std::string_view explicit_tag) {
    const auto trimmed_tag = trim_sv(explicit_tag);
    if (!trimmed_tag.empty()) return std::string(trimmed_tag);
    const auto s = trim_sv(addr);
    if (istarts_with(s, "https://")) return "DoH";
    if (istarts_with(s, "tls://")) return "DoT";
    if (istarts_with(s, "quic://")) return "DoQ";
    return "UDP";
}

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string strip_host_port_and_brackets(std::string_view raw) {
    std::string_view s = trim_sv(raw);
    if (s.empty()) return {};
    if (const auto scheme = s.find("://"); scheme != std::string_view::npos) {
        s.remove_prefix(scheme + 3u);
    }
    if (const auto path = s.find_first_of("/?#"); path != std::string_view::npos) {
        s = s.substr(0, path);
    }
    if (const auto at = s.rfind('@'); at != std::string_view::npos) {
        s.remove_prefix(at + 1u);
    }
    if (!s.empty() && s.front() == '[') {
        if (const auto rb = s.find(']'); rb != std::string_view::npos) {
            s = s.substr(1u, rb - 1u);
        }
    } else if (const auto first_colon = s.find(':');
               first_colon != std::string_view::npos && first_colon == s.rfind(':')) {
        const std::string_view port_part = s.substr(first_colon + 1u);
        const bool all_digits = !port_part.empty() &&
                                std::all_of(port_part.begin(), port_part.end(), [](char c) {
                                    return c >= '0' && c <= '9';
                                });
        if (all_digits) {
            s = s.substr(0, first_colon);
        }
    }
    while (!s.empty() && s.back() == '.') s.remove_suffix(1u);
    return trim_copy(s);
}

bool domain_matches_suffix(std::string_view host, std::string_view suffix) noexcept {
    while (!suffix.empty() && suffix.front() == '.') suffix.remove_prefix(1u);
    if (host.empty() || suffix.empty()) return false;
    if (iequals(host, suffix)) return true;
    return host.size() > suffix.size() &&
           host[host.size() - suffix.size() - 1u] == '.' &&
           iends_with(host, suffix);
}

bool match_ipv4_cidr(const std::array<uint8_t, 4>& ip, std::string_view cidr) noexcept {
    cidr = trim_sv(cidr);
    const auto slash = cidr.find('/');
    if (slash == std::string_view::npos) {
        std::array<uint8_t, 4> exact{};
        return parse_ipv4(cidr, exact) && exact == ip;
    }
    std::array<uint8_t, 4> net{};
    if (!parse_ipv4(cidr.substr(0, slash), net)) return false;
    const std::string_view pfx_sv = trim_sv(cidr.substr(slash + 1u));
    uint32_t prefix = 0;
    const auto [ptr, ec] = std::from_chars(pfx_sv.data(), pfx_sv.data() + pfx_sv.size(), prefix);
    if (ec != std::errc() || ptr != pfx_sv.data() + pfx_sv.size() || prefix > 32u) return false;
    if (prefix == 0u) return true;
    const auto to_u32 = [](const std::array<uint8_t, 4>& o) noexcept -> uint32_t {
        return (static_cast<uint32_t>(o[0]) << 24u) |
               (static_cast<uint32_t>(o[1]) << 16u) |
               (static_cast<uint32_t>(o[2]) << 8u) |
               static_cast<uint32_t>(o[3]);
    };
    const uint32_t mask = (prefix == 32u) ? 0xFFFFFFFFu : (~0u << (32u - prefix));
    return (to_u32(ip) & mask) == (to_u32(net) & mask);
}

bool match_route_rule(
    std::string_view rule_type,
    std::string_view payload,
    std::string_view query_raw,
    std::string_view query_host,
    bool is_ipv4,
    const std::array<uint8_t, 4>& ipv4_octets) noexcept {
    rule_type = trim_sv(rule_type);
    payload = trim_sv(payload);
    if (iequals(rule_type, "MATCH")) return true;
    if (payload.empty()) return false;
    if (iequals(rule_type, "DOMAIN")) {
        return !query_host.empty() && iequals(query_host, payload);
    }
    if (iequals(rule_type, "DOMAIN-SUFFIX")) {
        return domain_matches_suffix(query_host, payload);
    }
    if (iequals(rule_type, "DOMAIN-KEYWORD")) {
        return !query_host.empty() && icontains(query_host, payload);
    }
    if (iequals(rule_type, "PROCESS-NAME")) {
        return !query_raw.empty() && iequals(query_raw, payload);
    }
    if (iequals(rule_type, "IP-CIDR")) {
        return is_ipv4 && match_ipv4_cidr(ipv4_octets, payload);
    }
    return false;
}

std::string format_route_display_rule(
    std::string_view rule_type,
    std::string_view payload,
    bool loc_zh) {
    const std::string_view dt = display_rule_type(rule_type, loc_zh);
    if (payload.empty() || iequals(rule_type, "MATCH")) {
        return std::string(dt);
    }
    return std::format("{} · {}", dt, display_rule_payload(rule_type, payload, loc_zh));
}

#ifndef _WIN32
class NullPlatformHost final : public PlatformHost {
public:
    domain::TargetPlatform target_platform() const noexcept override {
        return domain::default_target_platform();
    }
    std::string_view update_asset_suffix() const noexcept override { return "android-arm64-v8a.apk"; }
    std::filesystem::path data_dir() const override {
        static const cbase::AppIdentity kId{
            "cclash", "cclash", "ArtCraft", "0.2.4",
            "cclash", "cclash-setup", "cclash", "portable.txt",
            cbase::AppIdentity::make_magic("CCSETUP2")};
        return cbase::resolve_app_data_dir(kId);
    }
    std::optional<std::filesystem::path> core_exe_path(
        const std::filesystem::path& resolved_data_dir,
        const std::optional<std::filesystem::path>& configured_path) const override {
        if (auto probed = engine::discover_existing_core(resolved_data_dir, configured_path)) {
            return probed->path;
        }
        return std::nullopt;
    }
    bool is_system_language_zh() const override { return cbase::is_system_locale_zh(); }
    bool wait_for_local_port(uint16_t /*port*/, std::chrono::milliseconds /*timeout*/) const override {
        return true;
    }
};
#endif

std::unique_ptr<PlatformHost> ensure_platform_host(std::unique_ptr<PlatformHost> host) {
    if (host) return host;
#ifdef _WIN32
    return make_win32_platform_host();
#else
    return std::make_unique<NullPlatformHost>();
#endif
}

} // namespace

struct SessionController::Impl {
    LaunchOptions options;
    UiBridge bridge;
    std::unique_ptr<PlatformHost> host;
    engine::KernelEngine kernel;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    std::atomic<bool> shutting_down{false};
    std::atomic<bool> quitting{false};
    std::atomic<bool> ui_sync_pending{false};
    std::atomic<std::uint64_t> toast_seq{0};

    std::filesystem::path data_dir;
    std::optional<std::filesystem::path> core_exe;
    bool using_tun_service = false;

    std::mutex mu;
    AppSettings settings;
    std::vector<ProfileEntry> profiles;
    std::string active_profile_yaml_cache;
    KernelLifecycle kernel_state = kernel_state::Stopped{};
    UpdateLifecycle update_lifecycle = update_state::Idle{};
    std::optional<ReleaseUpdateInfo> last_update_info;
    std::optional<std::filesystem::path> pending_update_on_exit_installer;
    std::atomic<bool> live_update_triggered{false};
    ProxiesSnapshot proxies_snap;
    struct CachedNodeDelay {
        std::uint32_t delay_ms = 0; // 0 = timeout, >0 = measured ms
        std::chrono::steady_clock::time_point updated_at{};
    };
    static constexpr auto kNodeDelayCacheTtl = std::chrono::minutes{15};
    ankerl::unordered_dense::map<std::string, CachedNodeDelay> node_delay_cache;
    std::atomic<std::uint64_t> speedtest_gen{0};
    std::atomic<bool> fixed_region_healing{false};
    std::optional<ConnectionsSnapshot> last_connections_snap;
    std::optional<DiagnosisReport> last_diag_report;
    bool favicons_fetching = false;
    std::vector<DiscoveredExternalProfile> discovered_external_cache;
    ankerl::unordered_dense::map<std::string, DnsProbeResult> dns_probe_cache;
    std::vector<SyncSnapshotEntry> sync_snapshots_cache;
    std::vector<UiTab> tab_history{UiTab::Overview};
    std::size_t tab_history_idx = 0;

    RingBuffer<UiTrafficPoint, 60> traffic_ring;
    RingBuffer<UiLogRow, 500> logs_ring;
    std::uint64_t last_down_bps = 0;
    std::uint64_t last_up_bps = 0;
    WorkbenchState vm;
    std::vector<RepairAction> last_repairs;
    std::uint8_t onboarding_step = 0;
    std::string onboarding_imported_name;
    std::atomic<bool> update_cancel{false};
    std::atomic<uint32_t> consecutive_proxy_failures{0};
    std::unique_ptr<LanQrTransferServer> lan_qr_server;
    std::atomic<std::uint64_t> lan_qr_seq{0};

    SubscriptionMonitors monitors;
    TrafficStatsEngine traffic_stats;
    StatsTimeRange stats_time_range = StatsTimeRange::Today;
    StatsTrafficScope stats_scope = StatsTrafficScope::All;
    StatsDimension stats_dimension = StatsDimension::App;
    StatsSortBy stats_sort_by = StatsSortBy::TotalDesc;
    std::string stats_search;
    TaskRunner pool{6};

    std::mutex ws_mu;
    std::shared_ptr<std::atomic<bool>> ws_cancel;
    std::jthread ws_traffic;
    std::jthread ws_connections;
    std::jthread ws_logs;

    void* main_hwnd = nullptr;

    Impl(
        LaunchOptions opts,
        UiBridge br,
        std::unique_ptr<PlatformHost> platform_host)
        : options(std::move(opts)),
          bridge(std::move(br)),
          host(ensure_platform_host(std::move(platform_host))) {
        cclash::i18n::set_system_language_zh(host->is_system_language_zh());
        vm.core_running = false;
        vm.system_proxy = false;
        vm.tun_enabled = false;
        vm.endpoint_status = UiCheckStatus::Pending;
        vm.download_speed = "0 B/s";
        vm.upload_speed = "0 B/s";
        vm.sparkline_peak_label = "1 KB/s";
        vm.active_connections_count = 0;
        vm.total_traffic = "0 B";
        vm.exit_region_code = "--";
        vm.exit_node_name.clear();
        vm.exit_delay_ms = 0;
        vm.exit_ip_text = "--";
        vm.selected_group.clear();
        vm.can_go_back = false;
        vm.can_go_forward = false;
        init_storage_and_settings();
        rebuild_vm_static_locked();
    }

    ~Impl() {
        shutdown();
    }

    [[nodiscard]] const KernelRunningInfo* running_info_locked() const noexcept {
        if (const auto* r = std::get_if<kernel_state::Running>(&kernel_state)) {
            return &r->info;
        }
        return nullptr;
    }

    void refresh_active_yaml_cache_locked() {
        active_profile_yaml_cache.clear();
        if (settings.active_profile_id) {
            ProfileStore store(data_dir);
            if (auto yaml = store.read_yaml(*settings.active_profile_id); yaml && !yaml->empty()) {
                active_profile_yaml_cache = std::move(*yaml);
            }
        }
    }

    void refresh_sync_snapshots_locked() {
        sync_snapshots_cache = list_sync_snapshots(data_dir);
    }

    void refresh_stats_vm_locked() {
        vm.stats = traffic_stats.build_snapshot(
            stats_time_range,
            stats_scope,
            stats_dimension,
            stats_sort_by,
            stats_search,
            current_unix_secs(),
            is_zh());
    }

    void init_storage_and_settings() {
        std::lock_guard lock(mu);
        if (options.isolated) {
            std::error_code ec;
            const auto base = std::filesystem::temp_directory_path(ec);
            const auto ts = std::chrono::steady_clock::now().time_since_epoch().count();
            data_dir = base / std::format("cclash-isolated-{}-{}", ts, g_isolated_seq.fetch_add(1));
            std::filesystem::create_directories(data_dir, ec);
            settings = json::app_settings_from_json({}, host->target_platform());
            if (auto port = allocate_free_loopback_port()) {
                settings.mixed_port = *port;
            }
            settings.system_proxy_enabled = false;
            settings.tun_enabled = false;
            settings.autostart = false;
            settings.register_clash_scheme = false;
            settings.auto_start_core = true;
            settings.onboarding_completed = !options.force_onboarding;
        } else {
            data_dir = host->data_dir();
            settings = load_settings(data_dir, host->target_platform());
            if (options.force_onboarding) {
                settings.onboarding_completed = false;
            }
            if (host->target_platform() == TargetPlatform::Windows) {
                settings.autostart = host->is_auto_start_enabled();
                settings.register_clash_scheme = host->is_clash_scheme_registered();
            }
        }

        set_ui_lang(settings.language);
        core_exe = host->core_exe_path(data_dir, settings.core_path);

        ProfileStore store(data_dir);
        if (auto list = store.list()) {
            profiles = std::move(*list);
        }
        if (settings.active_profile_id) {
            const bool exists = std::any_of(profiles.begin(), profiles.end(), [&](const ProfileEntry& p) {
                return p.id == *settings.active_profile_id;
            });
            if (!exists) settings.active_profile_id.reset();
        }
        if (!settings.active_profile_id && !profiles.empty()) {
            settings.active_profile_id = profiles.front().id;
        }
        refresh_active_yaml_cache_locked();
        refresh_sync_snapshots_locked();
        if (!options.isolated) {
            (void)traffic_stats.load(data_dir / "traffic_stats.json");
        }
        refresh_stats_vm_locked();
    }

    void sync_background_jobs_locked() {
        if (options.isolated) return;
        const std::int32_t sub_h =
            settings.auto_update_subscriptions
                ? static_cast<std::int32_t>(settings.subscription_update_interval_hours)
                : 0;
        const std::int32_t sync_h =
            (settings.webdav.enabled && settings.webdav.scheduled_sync)
                ? static_cast<std::int32_t>(settings.webdav.sync_interval_hours)
                : 0;
        const std::int32_t geo_h =
            settings.auto_update_geodata
                ? static_cast<std::int32_t>(settings.geodata_update_interval_hours)
                : 0;
        host->schedule_background_jobs(sub_h, sync_h, geo_h, settings.autostart);
    }

    void persist_settings_locked(bool notify_sync = true) {
        if (options.isolated) return;
        (void)save_settings(data_dir, settings);
        if (notify_sync && settings.webdav.enabled && settings.webdav.auto_sync) {
            monitors.notify_config_mutated();
        }
    }

    void save_runtime_state_locked() {
        if (options.isolated) return;
        const auto* info = running_info_locked();
        if (!info) {
            (void)clear_runtime_state(data_dir);
            return;
        }
        KernelRuntimeState rt;
        rt.running = true;
        rt.controller_addr = info->controller_addr;
        rt.secret = info->secret;
        rt.mode = settings.mode;
        rt.system_proxy_enabled = vm.system_proxy;
        rt.tun_enabled = vm.tun_enabled;
        rt.mixed_port = settings.mixed_port;
        rt.system_proxy_bypass = settings.system_proxy_bypass;
        (void)save_runtime_state(data_dir, rt);
    }

    std::string effective_theme_preset_locked() const {
        if (settings.appearance_mode == AppearanceMode::Light) {
            return resolve_preset_for_darkness(settings.theme_preset, false);
        }
        if (settings.appearance_mode == AppearanceMode::Dark) {
            return resolve_preset_for_darkness(settings.theme_preset, true);
        }
        const bool sys_dark = bridge.is_system_dark ? bridge.is_system_dark() : false;
        return resolve_preset_for_darkness(settings.theme_preset, sys_dark);
    }

    void rebuild_vm_static_locked() {
        const bool svc_installed = (!options.isolated) && host->is_tun_service_installed();
        const std::string eff_theme = effective_theme_preset_locked();
        project_static_state(
            vm,
            StaticProjectionInput{
                settings,
                profiles,
                active_profile_yaml_cache,
                kernel_state,
                update_lifecycle,
                eff_theme,
                svc_installed,
                onboarding_step,
                onboarding_imported_name,
                &dns_probe_cache,
                sync_snapshots_cache,
                &last_update_info,
            });
        refresh_stats_vm_locked();
        ensure_websites_initialized_locked();
    }

    void ensure_websites_initialized_locked() {
        const auto targets = default_mainstream_websites();
        const bool zh = is_zh();
        if (vm.diag.websites.empty()) {
            vm.diag.websites.reserve(targets.size());
            for (const auto& t : targets) {
                vm.diag.websites.push_back(UiWebsiteProbeCard{
                    t.id,
                    zh ? t.name_zh : t.name_en,
                    t.host,
                    t.category,
                    t.overseas,
                    WebsiteProbeStatus::Untested,
                    0u,
                    0u,
                });
            }
            return;
        }
        for (auto& card : vm.diag.websites) {
            for (const auto& t : targets) {
                if (card.id == t.id) {
                    card.name = zh ? t.name_zh : t.name_en;
                    card.host = t.host;
                    card.category = t.category;
                    card.overseas = t.overseas;
                    break;
                }
            }
        }
    }

    [[nodiscard]] std::string delay_cache_key_locked(std::string_view node_name) const {
        const std::string_view pid = settings.active_profile_id
                                         ? std::string_view{*settings.active_profile_id}
                                         : std::string_view{};
        std::string key;
        key.reserve(pid.size() + 1u + node_name.size());
        key.append(pid);
        key.push_back('\x1f');
        key.append(node_name);
        return key;
    }

    void prune_delay_cache_locked(std::chrono::steady_clock::time_point now) {
        for (auto it = node_delay_cache.begin(); it != node_delay_cache.end(); ) {
            if (now - it->second.updated_at > kNodeDelayCacheTtl) {
                it = node_delay_cache.erase(it);
            } else {
                ++it;
            }
        }
    }

    void record_node_delay_locked(
        std::string_view node_name,
        std::optional<std::uint32_t> delay_ms,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now()) {
        if (node_name.empty() || node_name == "REJECT" || node_name == "REJECT-DROP") return;
        prune_delay_cache_locked(now);
        const std::uint32_t stored = delay_ms ? *delay_ms : 0u;
        node_delay_cache.insert_or_assign(delay_cache_key_locked(node_name), CachedNodeDelay{stored, now});
    }

    void apply_cached_delays_locked(ProxiesSnapshot& snap) {
        const auto now = std::chrono::steady_clock::now();
        prune_delay_cache_locked(now);
        for (auto& [name, node] : snap.nodes) {
            const std::string key = delay_cache_key_locked(name);
            if (node.delay_ms.has_value() && *node.delay_ms > 0u) {
                node_delay_cache.insert_or_assign(key, CachedNodeDelay{*node.delay_ms, now});
            } else if (!node.delay_ms.has_value()) {
                if (auto it = node_delay_cache.find(key); it != node_delay_cache.end()) {
                    node.delay_ms = it->second.delay_ms;
                }
            }
        }
    }

    void rebuild_groups_locked() {
        project_groups(vm, proxies_snap, settings, active_profile_yaml_cache);
    }

    static std::string format_external_profile_meta(const DiscoveredExternalProfile& item, bool already_exists) {
        if (already_exists) {
            return std::string(tr("已存在", "Already exists"));
        }
        if (item.is_expired) {
            return std::format("{} {} · {}", item.node_count, tr("节点", "nodes"), tr("已过期", "Expired"));
        }
        if (item.is_exhausted) {
            return std::format("{} {} · {}", item.node_count, tr("节点", "nodes"), tr("流量已用尽", "Exhausted"));
        }
        return std::format("{} {}", item.node_count, tr("节点", "nodes"));
    }

    void project_external_profiles_locked() {
        vm.external_profiles.clear();
        vm.external_profiles.reserve(discovered_external_cache.size());
        const auto defaults = compute_default_external_selection(discovered_external_cache);
        for (std::size_t i = 0; i < discovered_external_cache.size(); ++i) {
            const auto& item = discovered_external_cache[i];
            UiExternalProfileItem row;
            row.id = std::to_string(i);
            row.source_app = item.source_app;
            row.name = item.name;
            row.already_exists = item.already_exists;
            row.selected = (i < defaults.size()) ? defaults[i] : false;
            row.meta_text = format_external_profile_meta(item, item.already_exists);
            vm.external_profiles.push_back(std::move(row));
        }
    }

    void refresh_external_profile_labels_locked() {
        for (std::size_t i = 0; i < vm.external_profiles.size() && i < discovered_external_cache.size(); ++i) {
            auto& row = vm.external_profiles[i];
            const auto& item = discovered_external_cache[i];
            row.meta_text = format_external_profile_meta(item, row.already_exists);
        }
    }

    bool navigate_to_tab_locked(UiTab tab, bool push_history) {
        vm.active_tab = tab;
        vm.context_menu.kind = UiContextMenuKind::None;
        if (push_history) {
            if (tab_history.empty()) {
                tab_history.push_back(tab);
                tab_history_idx = 0;
            } else if (tab_history[tab_history_idx] != tab) {
                tab_history.resize(tab_history_idx + 1);
                tab_history.push_back(tab);
                constexpr std::size_t kMaxHistory = 32;
                if (tab_history.size() > kMaxHistory) {
                    tab_history.erase(tab_history.begin());
                }
                tab_history_idx = tab_history.size() - 1;
            }
        }
        vm.can_go_back = (tab_history_idx > 0);
        vm.can_go_forward = (tab_history_idx + 1 < tab_history.size());

        if (tab == UiTab::Settings) {
            vm.settings.service_installed = (!options.isolated) && host->is_tun_service_installed();
        } else if (tab == UiTab::Sync) {
            refresh_sync_snapshots_locked();
            project_sync_page(vm, settings.webdav, sync_snapshots_cache);
        } else if (tab == UiTab::Stats) {
            refresh_stats_vm_locked();
        }
        return (tab == UiTab::Diagnostics &&
                vm.diag.active_tab == DiagnosticsTab::Link &&
                vm.diag.groups.empty() &&
                !vm.diag.running);
    }

    void schedule_ui_sync() {
        if (shutting_down.load(std::memory_order_acquire)) return;
        if (ui_sync_pending.exchange(true, std::memory_order_acq_rel)) return;
        if (!bridge.post_to_ui) {
            ui_sync_pending.store(false, std::memory_order_release);
            return;
        }
        bridge.post_to_ui([this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire) ||
                shutting_down.load(std::memory_order_acquire)) {
                return;
            }
            ui_sync_pending.store(false, std::memory_order_release);
            WorkbenchState vm_copy;
            HostTrayTelemetry tray_snap;
            {
                std::lock_guard lock(mu);
                vm_copy = vm;
                vm_copy.traffic_history = traffic_ring.to_vector();
                vm_copy.logs = logs_ring.to_vector();
                tray_snap = build_tray_telemetry(vm, settings, last_down_bps, last_up_bps);
            }
            if (bridge.apply_vm) bridge.apply_vm(vm_copy);
            host->update_tray_or_notification(std::move(tray_snap));
        });
    }

    void show_toast(std::string msg, bool is_error = false, std::uint32_t duration_ms = 3200) {
        const std::uint64_t seq = ++toast_seq;
        {
            std::lock_guard lock(mu);
            vm.toast = UiToast{true, std::move(msg), is_error};
        }
        schedule_ui_sync();
        if (bridge.post_to_ui && bridge.schedule_ui_timer) {
            bridge.post_to_ui([this, alive_tok = alive, seq, duration_ms]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                bridge.schedule_ui_timer(duration_ms, [this, alive_tok, seq]() {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    if (toast_seq.load(std::memory_order_relaxed) != seq) return;
                    {
                        std::lock_guard lock(mu);
                        vm.toast.visible = false;
                    }
                    schedule_ui_sync();
                });
            });
        }
    }

    void record_current_state_snapshot(std::string_view title, bool is_cloud) {
        AppSettings st_copy;
        std::filesystem::path dir;
        {
            std::lock_guard lk(mu);
            st_copy = settings;
            dir = data_dir;
        }
        uint32_t prof_count = 0;
        auto zip = build_portable_sync_zip_bytes(dir, st_copy, &prof_count);
        if (!zip) return;
        if (auto rec = record_sync_snapshot(dir, title, is_cloud, st_copy, prof_count, *zip, is_zh())) {
            std::lock_guard lk(mu);
            refresh_sync_snapshots_locked();
            project_sync_page(vm, settings.webdav, sync_snapshots_cache);
        }
        schedule_ui_sync();
    }

    struct ActiveYamlBundle {
        std::string primary_yaml;
        std::vector<SubscriptionSource> extra_sources;
        bool primary_health_unusable = false;
    };

    ActiveYamlBundle gather_active_yaml_bundle() {
        AppSettings st_copy;
        std::vector<ProfileEntry> prof_copy;
        std::filesystem::path dir;
        {
            std::lock_guard lock(mu);
            st_copy = settings;
            prof_copy = profiles;
            dir = data_dir;
        }

        ActiveYamlBundle bundle;
        ProfileStore store(dir);
        if (st_copy.active_profile_id) {
            if (auto yaml = store.read_yaml(*st_copy.active_profile_id); yaml && !yaml->empty()) {
                bundle.primary_yaml = std::move(*yaml);
            }
            for (const auto& p : prof_copy) {
                if (p.id == *st_copy.active_profile_id) {
                    bundle.primary_health_unusable = p.health.is_unusable();
                    break;
                }
            }
        }
        if (bundle.primary_yaml.empty()) {
            bundle.primary_yaml = generate_minimal_fallback_yaml();
        }

        if (st_copy.multi_sub_fusion_enabled) {
            for (const auto& p : prof_copy) {
                if (st_copy.active_profile_id && p.id == *st_copy.active_profile_id) continue;
                if (p.fusion_role == SubscriptionFusionRole::Excluded) continue;
                if (auto y = store.read_yaml(p.id); y && !y->empty()) {
                    bundle.extra_sources.push_back(SubscriptionSource{
                        p.id,
                        p.name,
                        p.fusion_role,
                        std::move(*y),
                        p.health.is_unusable(),
                    });
                }
            }
        }
        return bundle;
    }

    void stop_ws_streams() {
        std::lock_guard lock(ws_mu);
        if (ws_cancel) {
            ws_cancel->store(true, std::memory_order_release);
        }
        ws_traffic = std::jthread{};
        ws_connections = std::jthread{};
        ws_logs = std::jthread{};
        ws_cancel.reset();
    }

    void start_ws_streams(const KernelRunningInfo& info) {
        stop_ws_streams();
        LogLevel log_level = LogLevel::Info;
        {
            std::lock_guard lk(mu);
            log_level = settings.core_log_level;
        }
        std::lock_guard lock(ws_mu);
        auto cancel = std::make_shared<std::atomic<bool>>(false);
        ws_cancel = cancel;

        ws_traffic = std::jthread([this, alive_tok = alive, cancel, addr = info.controller_addr, secret = info.secret]() {
            WsStreamConfig cfg{addr, "/traffic", secret};
            auto last_ui = std::chrono::steady_clock::now() - std::chrono::seconds(2);
            while (!cancel->load(std::memory_order_acquire) && alive_tok->load(std::memory_order_acquire)) {
                (void)stream_ws_text_frames(cfg, *cancel, [&](std::string_view frame) {
                    if (cancel->load(std::memory_order_acquire)) return;
                    auto tick = json::parse_traffic_json(frame);
                    if (!tick) return;
                    const auto now = std::chrono::steady_clock::now();
                    {
                        std::lock_guard lk(mu);
                        last_down_bps = tick->download_bps;
                        last_up_bps = tick->upload_bps;
                        vm.download_speed = format_speed(tick->download_bps);
                        vm.upload_speed = format_speed(tick->upload_bps);
                        traffic_ring.push(UiTrafficPoint{
                            static_cast<double>(tick->download_bps),
                            static_cast<double>(tick->upload_bps),
                        });
                        double peak = 1024.0;
                        for (std::size_t i = 0; i < traffic_ring.size(); ++i) {
                            const auto& pt = traffic_ring[i];
                            peak = std::max({peak, pt.download_bps, pt.upload_bps});
                        }
                        vm.sparkline_peak_label = format_speed(static_cast<uint64_t>(peak));
                    }
                    if (now - last_ui >= std::chrono::milliseconds(500)) {
                        last_ui = now;
                        schedule_ui_sync();
                    }
                });
                if (cancel->load(std::memory_order_acquire)) break;
                for (int i = 0; i < 10 && !cancel->load(std::memory_order_acquire); ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }
        });

        ws_connections = std::jthread([this, alive_tok = alive, cancel, addr = info.controller_addr, secret = info.secret]() {
            WsStreamConfig cfg{addr, "/connections", secret};
            auto last_ui = std::chrono::steady_clock::now() - std::chrono::seconds(2);
            auto last_stats_ui = last_ui;
            auto last_stats_save = std::chrono::steady_clock::now();
            while (!cancel->load(std::memory_order_acquire) && alive_tok->load(std::memory_order_acquire)) {
                (void)stream_ws_text_frames(cfg, *cancel, [&](std::string_view frame) {
                    if (cancel->load(std::memory_order_acquire)) return;
                    const auto now = std::chrono::steady_clock::now();
                    if (now - last_ui < std::chrono::milliseconds(850)) return;
                    auto snap = json::parse_connections_json(frame);
                    if (!snap) return;
                    last_ui = now;

                    // Always ingest into TrafficStatsEngine even when Connections list is paused!
                    const int64_t now_unix = current_unix_secs();
                    traffic_stats.ingest_connections(*snap, now_unix);
                    if (!options.isolated && now - last_stats_save >= std::chrono::seconds(60)) {
                        last_stats_save = now;
                        std::filesystem::path stats_path;
                        {
                            std::lock_guard lk(mu);
                            stats_path = data_dir / "traffic_stats.json";
                        }
                        (void)traffic_stats.save_if_dirty(stats_path);
                    }

                    {
                        std::lock_guard lk(mu);
                        vm.active_connections_count = static_cast<std::uint32_t>(snap->connections.size());
                        vm.total_traffic = format_bytes(snap->download_total + snap->upload_total);
                        if (vm.active_tab == UiTab::Stats && now - last_stats_ui >= std::chrono::seconds(1)) {
                            last_stats_ui = now;
                            refresh_stats_vm_locked();
                        }
                        if (!vm.connections_paused) {
                            const bool loc_zh = settings.localize_terms && is_zh();
                            vm.connections = project_connections(*snap, loc_zh);
                            last_connections_snap = std::move(*snap);
                        }
                    }
                    schedule_ui_sync();
                });
                if (cancel->load(std::memory_order_acquire)) break;
                for (int i = 0; i < 10 && !cancel->load(std::memory_order_acquire); ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }
        });

        const std::string log_path = std::format("/logs?level={}", to_api_str(log_level));
        ws_logs = std::jthread([this, alive_tok = alive, cancel, addr = info.controller_addr, secret = info.secret, log_path]() {
            WsStreamConfig cfg{addr, log_path, secret};
            auto last_ui = std::chrono::steady_clock::now() - std::chrono::seconds(2);
            while (!cancel->load(std::memory_order_acquire) && alive_tok->load(std::memory_order_acquire)) {
                (void)stream_ws_text_frames(cfg, *cancel, [&](std::string_view frame) {
                    if (cancel->load(std::memory_order_acquire)) return;
                    auto entry = json::parse_log_json(frame);
                    if (!entry || entry->payload.empty()) return;

                    if (entry->level >= LogLevel::Warning &&
                        (icontains(entry->payload, "dial") || icontains(entry->payload, "EOF") ||
                         icontains(entry->payload, "timeout") || icontains(entry->payload, "refused"))) {
                        if (consecutive_proxy_failures.fetch_add(1, std::memory_order_relaxed) + 1 >= 3) {
                            consecutive_proxy_failures.store(0, std::memory_order_relaxed);
                            monitors.notify_proxy_failure();
                        }
                    } else if (entry->level == LogLevel::Info) {
                        consecutive_proxy_failures.store(0, std::memory_order_relaxed);
                    }

                    const auto now = std::chrono::steady_clock::now();
                    {
                        std::lock_guard lk(mu);
                        if (!vm.logs_paused) {
                            logs_ring.push(UiLogRow{format_hms_now(), entry->level, std::move(entry->payload)});
                        }
                    }
                    if (now - last_ui >= std::chrono::milliseconds(300)) {
                        last_ui = now;
                        schedule_ui_sync();
                    }
                });
                if (cancel->load(std::memory_order_acquire)) break;
                for (int i = 0; i < 10 && !cancel->load(std::memory_order_acquire); ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
            }
        });
    }

    void refresh_proxies_async(bool apply_primary_region_lock = false) {
        pool.post([this, alive_tok = alive, apply_primary_region_lock]() {
            if (!alive_tok->load(std::memory_order_acquire) ||
                shutting_down.load(std::memory_order_acquire)) {
                return;
            }
            std::optional<ProxiesSnapshot> fetched;
            for (int attempt = 0; attempt < 6; ++attempt) {
                if (!alive_tok->load(std::memory_order_acquire) ||
                    shutting_down.load(std::memory_order_acquire) ||
                    !kernel.is_running()) {
                    return;
                }
                if (auto snap = kernel.query_proxies()) {
                    fetched = std::move(*snap);
                    break;
                }
                if (attempt + 1 < 6) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                }
            }
            if (!fetched) {
                schedule_ui_sync();
                return;
            }

            if (apply_primary_region_lock) {
                RegionLockScope scope = RegionLockScope::Off;
                std::string locked_region;
                {
                    std::lock_guard lk(mu);
                    scope = settings.region_lock_scope;
                    locked_region = settings.primary_locked_region;
                }
                if (scope != RegionLockScope::Off && !locked_region.empty()) {
                    for (const auto& g : fetched->groups) {
                        if (g.hidden || g.group_type.kind != ProxyGroupTypeKind::Selector) continue;
                        if (std::find(g.all.begin(), g.all.end(), "__cclash_primary_lock__") != g.all.end()) {
                            if (kernel.select_proxy(g.name, "__cclash_primary_lock__")) {
                                if (auto updated = kernel.query_proxies()) {
                                    fetched = std::move(*updated);
                                }
                            }
                            break;
                        }
                    }
                }
            }

            std::string heal_group;
            {
                std::lock_guard lk(mu);
                proxies_snap = std::move(*fetched);
                apply_cached_delays_locked(proxies_snap);
                rebuild_groups_locked();
                if (!options.isolated && !options.capture_png.has_value() && !vm.speedtest_running) {
                    for (const auto& g : proxies_snap.groups) {
                        const bool is_auto = (g.group_type.kind == ProxyGroupTypeKind::Fallback ||
                                              g.group_type.kind == ProxyGroupTypeKind::UrlTest);
                        if (g.name == "固定地区" && is_auto && g.fixed.empty() && g.all.size() > 1u) {
                            const auto it = proxies_snap.nodes.find(g.now);
                            const bool now_known_live =
                                (it != proxies_snap.nodes.end() && it->second.delay_ms.has_value() &&
                                 *it->second.delay_ms > 0u);
                            if (!now_known_live) {
                                heal_group = g.name;
                            }
                            break;
                        }
                    }
                }
            }
            schedule_ui_sync();
            if (!heal_group.empty()) {
                auto_heal_fixed_region_async(std::move(heal_group));
            }
        });
    }

    void auto_heal_fixed_region_async(std::string group_name) {
        if (fixed_region_healing.exchange(true, std::memory_order_acq_rel)) return;
        pool.post([this, alive_tok = alive, group_name = std::move(group_name)]() {
            struct HealGuard {
                std::atomic<bool>& flag;
                ~HealGuard() { flag.store(false, std::memory_order_release); }
            } guard{fixed_region_healing};
            if (!alive_tok->load(std::memory_order_acquire) ||
                shutting_down.load(std::memory_order_acquire) ||
                !kernel.is_running()) {
                return;
            }
            std::string url;
            std::uint32_t timeout = 3000u;
            {
                std::lock_guard lk(mu);
                url = settings.latency_test_url;
                timeout = std::min<std::uint32_t>(settings.latency_timeout_ms, 3000u);
            }
            auto on_done = [this, alive_tok](std::string_view member, std::optional<std::uint32_t> delay_ms) {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                const std::string mname(member);
                std::lock_guard lk(mu);
                record_node_delay_locked(mname, delay_ms);
                if (auto it = proxies_snap.nodes.find(mname); it != proxies_snap.nodes.end()) {
                    it->second.delay_ms = delay_ms ? *delay_ms : 0u;
                }
            };
            auto res = kernel.test_group_delay(group_name, url, timeout, std::move(on_done));
            if (!res || !alive_tok->load(std::memory_order_acquire)) return;
            if (auto fresh = kernel.query_proxies()) {
                std::lock_guard lk(mu);
                for (const auto& [name, ms] : *res) {
                    record_node_delay_locked(name, ms);
                }
                proxies_snap = std::move(*fresh);
                apply_cached_delays_locked(proxies_snap);
                rebuild_groups_locked();
            }
            schedule_ui_sync();
        });
    }

    void start_core_async(bool enable_sys_proxy_if_configured = true) {
        pool.post([this, alive_tok = alive, enable_sys_proxy_if_configured]() {
            if (!alive_tok->load(std::memory_order_acquire) ||
                shutting_down.load(std::memory_order_acquire)) {
                return;
            }
            AppSettings st_copy;
            std::filesystem::path dir;
            std::optional<std::filesystem::path> exe_path;
            {
                std::lock_guard lk(mu);
                kernel_state = kernel_state::Starting{};
                vm.last_kernel_error.clear();
                vm.endpoint_status = UiCheckStatus::Running;
                st_copy = settings;
                dir = data_dir;
                exe_path = core_exe;
            }
            schedule_ui_sync();

            if (!exe_path || exe_path->empty()) {
                exe_path = host->core_exe_path(dir, st_copy.core_path);
                std::lock_guard lk(mu);
                core_exe = exe_path;
            }
            ensure_bundled_geodata_seeded(exe_path.value_or(std::filesystem::path{}), dir);
            stop_ws_streams();
            if (using_tun_service) {
                host->stop_core_via_tun_service();
                using_tun_service = false;
                kernel.clear_running_info();
            }
            kernel.stop();

            const auto bundle = gather_active_yaml_bundle();
            std::expected<KernelRunningInfo, std::string> started = std::unexpected(std::string("not started"));
            std::optional<std::string> tun_fallback_error;
            const bool elevated = host->is_elevated();
            const bool can_use_service =
                !options.isolated && host->supports_tun_service() && st_copy.tun_enabled &&
                !elevated && host->is_tun_service_running();
            if (can_use_service) {
                started = host->start_core_via_tun_service(
                    exe_path.value_or(std::filesystem::path{}),
                    dir,
                    bundle.primary_yaml,
                    st_copy,
                    bundle.extra_sources,
                    bundle.primary_health_unusable);
                if (started) {
                    using_tun_service = true;
                    kernel.attach_running_info(*started);
                } else {
                    tun_fallback_error = started.error();
                }
            }
            if (!started) {
                if (host->supports_tun_service() && st_copy.tun_enabled && !elevated) {
                    if (!tun_fallback_error) {
                        tun_fallback_error = std::string(
                            tr("TUN 服务未就绪，已回退普通代理模式", "TUN service unavailable, fell back to standard proxy mode"));
                    }
                    st_copy.tun_enabled = false;
                    {
                        std::lock_guard lk(mu);
                        settings.tun_enabled = false;
                        vm.tun_enabled = false;
                        persist_settings_locked(false);
                    }
                }
                KernelStartRequest start_req;
                start_req.data_dir = dir;
                start_req.core_exe = exe_path;
                start_req.profile_yaml = bundle.primary_yaml;
                start_req.settings = st_copy;
                start_req.extra_sources = bundle.extra_sources;
                start_req.primary_health_unusable = bundle.primary_health_unusable;
                started = kernel.start(start_req);
            }

            if (!started) {
                {
                    std::lock_guard lk(mu);
                    kernel_state = kernel_state::Fault{started.error()};
                    vm.core_running = false;
                    vm.endpoint_status = UiCheckStatus::Error;
                    vm.last_kernel_error = started.error();
                    vm.kernel_version = std::string(tr("内核启动失败", "Core start failed"));
                }
                schedule_ui_sync();
                show_toast(started.error(), true);
                return;
            }

            KernelRunningInfo info = *started;
            if (!options.isolated) {
                const std::string synthesized = synthesize_runtime_yaml(
                    bundle.primary_yaml, st_copy, info.controller_addr, info.secret,
                    bundle.extra_sources, bundle.primary_health_unusable, host->target_platform());
                (void)save_last_known_good_yaml(dir, synthesized);
            }

            // On Android, kernel.start() only dispatches VPN consent or startForegroundService
            // asynchronously to :vpn. Stay in Starting until on_android_vpn_state_changed confirms
            // :vpn actually bound tun0 and ControlServer!
            if (host->target_platform() == TargetPlatform::Android) {
                {
                    std::lock_guard lk(mu);
                    if (std::holds_alternative<kernel_state::Starting>(kernel_state)) {
                        vm.core_running = false;
                        vm.endpoint_status = UiCheckStatus::Running;
                    }
                }
                schedule_ui_sync();
                return;
            }

            {
                std::lock_guard lk(mu);
                kernel_state = kernel_state::Running{info};
                vm.core_running = true;
                vm.tun_enabled = st_copy.tun_enabled;
                vm.endpoint_status = UiCheckStatus::Ok;
                vm.last_kernel_error.clear();
                vm.kernel_version = info.version;
                vm.settings.kernel_version = format_kernel_version(info.version);
                save_runtime_state_locked();
            }

            if (enable_sys_proxy_if_configured && !options.isolated && host->supports_system_proxy() &&
                st_copy.system_proxy_enabled) {
                if (host->wait_for_local_port(st_copy.mixed_port, std::chrono::milliseconds(3000))) {
                    if (auto r = host->enable_system_proxy(st_copy.mixed_port, st_copy.system_proxy_bypass)) {
                        std::lock_guard lk(mu);
                        vm.system_proxy = true;
                        save_runtime_state_locked();
                    }
                }
            }

            if (st_copy.region_lock_scope != RegionLockScope::Off && !st_copy.primary_locked_region.empty()) {
                if (auto ps = kernel.query_proxies()) {
                    for (const auto& g : ps->groups) {
                        if (g.hidden || g.group_type.kind != ProxyGroupTypeKind::Selector) continue;
                        if (std::find(g.all.begin(), g.all.end(), "__cclash_primary_lock__") != g.all.end()) {
                            (void)kernel.select_proxy(g.name, "__cclash_primary_lock__");
                            break;
                        }
                    }
                }
            }

            schedule_ui_sync();
            refresh_proxies_async();
            if (!info.controller_addr.empty()) {
                start_ws_streams(info);
            }

            if (tun_fallback_error) {
                show_toast(*tun_fallback_error, true, 4500);
            }
        });
    }

    void stop_core_async() {
        pool.post([this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            stop_ws_streams();
            if (using_tun_service) {
                host->stop_core_via_tun_service();
                using_tun_service = false;
                kernel.clear_running_info();
            }
            kernel.stop();
            uint16_t port = 7897;
            {
                std::lock_guard lk(mu);
                port = settings.mixed_port;
            }
            if (!options.isolated && host->is_system_proxy_active()) {
                (void)host->disable_system_proxy(port);
            }
            {
                std::lock_guard lk(mu);
                kernel_state = kernel_state::Stopped{};
                vm.core_running = false;
                vm.system_proxy = false;
                vm.tun_enabled = false;
                vm.endpoint_status = UiCheckStatus::Pending;
                vm.download_speed = "0 B/s";
                vm.upload_speed = "0 B/s";
                vm.active_connections_count = 0;
                last_down_bps = 0;
                last_up_bps = 0;
                save_runtime_state_locked();
            }
            schedule_ui_sync();
        });
    }

    void toggle_vpn_core() {
        bool running = false;
        {
            std::lock_guard lk(mu);
            running = vm.core_running;
        }
        if (running) {
            stop_core_async();
        } else {
            start_core_async(true);
        }
    }

    void refresh_exit_ip_async() {
        {
            std::lock_guard lk(mu);
            vm.refreshing_exit_ip = true;
            vm.exit_ip_text = std::string(tr("检测中...", "Probing..."));
        }
        schedule_ui_sync();
        pool.post([this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            uint16_t port = 7897;
            {
                std::lock_guard lk(mu);
                port = settings.mixed_port;
            }
            auto res = probe_exit_ip(port);
            {
                std::lock_guard lk(mu);
                vm.refreshing_exit_ip = false;
                vm.exit_ip_text = res ? res->compact_label() : std::string(tr("获取失败", "Probe failed"));
            }
            schedule_ui_sync();
        });
    }

    void update_geodata_now_async() {
        {
            std::lock_guard lk(mu);
            if (vm.geodata_updating) return;
            vm.geodata_updating = true;
        }
        schedule_ui_sync();
        pool.post([this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            std::filesystem::path dir;
            uint16_t port = 7897;
            {
                std::lock_guard lk(mu);
                dir = host->geodata_dir();
                port = settings.mixed_port;
            }
            auto r = update_geodata_files(dir, port);
            {
                std::lock_guard lk(mu);
                vm.geodata_updating = false;
            }
            schedule_ui_sync();
            if (!r) show_toast(r.error(), true);
            else show_toast(std::string(tr("Geo 数据库更新完成", "GeoData updated")), false);
        });
    }

    void select_region_lock_apply(std::string reg) {
        const std::string target = trim_copy(reg);
        {
            std::lock_guard lk(mu);
            if (iequals(settings.primary_locked_region, target) || target.empty()) {
                settings.primary_locked_region.clear();
            } else {
                settings.primary_locked_region = target;
                if (settings.region_lock_scope == RegionLockScope::Off) {
                    settings.region_lock_scope = RegionLockScope::CurrentSubscription;
                    settings.sticky_guard_mode = StickyGuardMode::SameRegionFallback;
                }
            }
            vm.settings.primary_locked_region = settings.primary_locked_region;
            vm.settings.region_lock_scope = settings.region_lock_scope;
            vm.settings.sticky_guard_mode = settings.sticky_guard_mode;
            persist_settings_locked();
        }
        schedule_ui_sync();
        hot_reload_core_async(false);
    }

    void hot_reload_core_async(bool restart_if_stopped = false, bool run_canary = false) {
        pool.post([this, alive_tok = alive, restart_if_stopped, run_canary]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            std::optional<KernelRunningInfo> info;
            AppSettings st_copy;
            std::filesystem::path dir;
            std::optional<std::filesystem::path> exe;
            {
                std::lock_guard lk(mu);
                if (const auto* r = running_info_locked()) info = *r;
                st_copy = settings;
                dir = data_dir;
                exe = core_exe;
            }
            if (!info) {
                if (restart_if_stopped) start_core_async(false);
                return;
            }

            const auto bundle = gather_active_yaml_bundle();

            if (run_canary && st_copy.preflight_canary_enabled) {
                if (!exe || exe->empty()) exe = host->core_exe_path(dir, st_copy.core_path);
                const auto report = run_shadow_canary_probe(
                    exe.value_or(std::filesystem::path{}), dir, bundle.primary_yaml, st_copy,
                    bundle.extra_sources, !options.isolated);
                const bool blocked =
                    !report.syntax_ok || (!report.host_offline && !report.proxy_ok && !report.failure_reason.empty());
                if (blocked) {
                    if (auto lkg = load_last_known_good_yaml(dir)) {
                        (void)cbase::write_text_file_atomic(info->runtime_yaml_path, *lkg);
                    }
                    show_toast(
                        std::format("{}{}",
                                    tr("防断网预检未通过，已保持原配置：", "Canary preflight failed, rolled back: "),
                                    report.failure_reason),
                        true, 4800);
                    return;
                }
            }

            const std::string synthesized = synthesize_runtime_yaml(
                bundle.primary_yaml, st_copy, info->controller_addr, info->secret,
                bundle.extra_sources, bundle.primary_health_unusable, host->target_platform());
            if (auto wr = cbase::write_text_file_atomic(info->runtime_yaml_path, synthesized); !wr) {
                show_toast(wr.error(), true);
                return;
            }
            if (auto rel = kernel.reload(info->runtime_yaml_path); !rel) {
                if (auto lkg = load_last_known_good_yaml(dir)) {
                    (void)cbase::write_text_file_atomic(info->runtime_yaml_path, *lkg);
                    (void)kernel.reload(info->runtime_yaml_path);
                    show_toast(std::string(tr("配置重载失败，已自动回退到上次可用配置",
                                              "Reload failed, rolled back to last known good config")),
                               true, 4500);
                    return;
                }
                start_core_async(false);
                return;
            }
            if (st_copy.region_lock_scope != RegionLockScope::Off && !st_copy.primary_locked_region.empty()) {
                if (auto ps = kernel.query_proxies()) {
                    for (const auto& g : ps->groups) {
                        if (g.hidden || g.group_type.kind != ProxyGroupTypeKind::Selector) continue;
                        if (std::find(g.all.begin(), g.all.end(), "__cclash_primary_lock__") != g.all.end()) {
                            (void)kernel.select_proxy(g.name, "__cclash_primary_lock__");
                            break;
                        }
                    }
                }
            }
            if (!options.isolated) {
                (void)save_last_known_good_yaml(dir, synthesized);
            }
            {
                std::lock_guard lk(mu);
                save_runtime_state_locked();
            }
            refresh_proxies_async();
        });
    }

    void toggle_system_proxy(bool enable) {
        if (!host->supports_system_proxy()) return;
        if (options.isolated) {
            show_toast(std::string(tr("隔离模式不修改全局系统代理", "Isolated mode does not modify global system proxy")), false);
            return;
        }
        pool.post([this, alive_tok = alive, enable]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            uint16_t port = 7897;
            std::string bypass;
            {
                std::lock_guard lk(mu);
                port = settings.mixed_port;
                bypass = settings.system_proxy_bypass;
            }
            if (enable) {
                if (!host->wait_for_local_port(port, std::chrono::milliseconds(1500))) {
                    show_toast(std::string(tr("内核端口尚未就绪", "Core proxy port is not listening")), true);
                    return;
                }
                if (auto r = host->enable_system_proxy(port, bypass); !r) {
                    show_toast(r.error(), true);
                    return;
                }
            } else {
                (void)host->disable_system_proxy(port);
            }
            {
                std::lock_guard lk(mu);
                settings.system_proxy_enabled = enable;
                vm.system_proxy = enable;
                persist_settings_locked(false);
                save_runtime_state_locked();
            }
            schedule_ui_sync();
        });
    }

    void toggle_tun(bool enable) {
        if (options.isolated) {
            show_toast(std::string(tr("隔离模式已禁用 TUN 虚拟网卡", "TUN is disabled in isolated mode")), false);
            return;
        }
        if (!host->supports_tun_service()) {
            if (enable) start_core_async(false);
            else stop_core_async();
            return;
        }
        pool.post([this, alive_tok = alive, enable]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            if (enable) {
                if (!host->is_elevated()) {
                    const bool svc_ready =
                        host->is_tun_service_running() && host->probe_tun_service_ipc();
                    if (!svc_ready) {
                        show_toast(
                            std::string(tr("正在请求管理员权限以开启 TUN...",
                                           "Requesting administrator permission for TUN...")),
                            false, 3500);
                        const auto elev = host->ensure_tun_ready(main_hwnd);
                        if (elev.status == domain::ElevationStatus::Canceled) {
                            {
                                std::lock_guard lk(mu);
                                settings.tun_enabled = false;
                                vm.tun_enabled = false;
                                vm.settings.service_installed = host->is_tun_service_installed();
                            }
                            schedule_ui_sync();
                            show_toast(
                                std::string(tr("已取消管理员授权，TUN 未开启",
                                               "Administrator prompt canceled, TUN remains off")),
                                false, 3200);
                            return;
                        }
                        if (!elev.ok()) {
                            {
                                std::lock_guard lk(mu);
                                settings.tun_enabled = false;
                                vm.tun_enabled = false;
                                vm.settings.service_installed = host->is_tun_service_installed();
                            }
                            schedule_ui_sync();
                            show_toast(
                                elev.error.empty()
                                    ? std::string(tr("TUN 服务安装或启动失败",
                                                     "Failed to install or start TUN service"))
                                    : elev.error,
                                true, 4500);
                            return;
                        }
                    }

                    TunStack stack = TunStack::Mixed;
                    {
                        std::lock_guard lk(mu);
                        settings.tun_enabled = true;
                        vm.tun_enabled = true;
                        vm.settings.service_installed = true;
                        stack = settings.tun_stack;
                        persist_settings_locked(false);
                    }
                    schedule_ui_sync();

                    if (!using_tun_service || !kernel.is_running()) {
                        start_core_async(false);
                        show_toast(std::string(tr("TUN 已开启", "TUN enabled")), false, 2800);
                        return;
                    }
                    if (auto r = kernel.set_tun(true, stack); !r) {
                        start_core_async(false);
                    } else {
                        std::lock_guard lk(mu);
                        save_runtime_state_locked();
                    }
                    show_toast(std::string(tr("TUN 已开启", "TUN enabled")), false, 2800);
                    return;
                }

                // Process is already elevated
                TunStack stack = TunStack::Mixed;
                {
                    std::lock_guard lk(mu);
                    settings.tun_enabled = true;
                    vm.tun_enabled = true;
                    stack = settings.tun_stack;
                    persist_settings_locked(false);
                }
                schedule_ui_sync();

                if (kernel.is_running()) {
                    if (auto r = kernel.set_tun(true, stack); !r) {
                        start_core_async(false);
                    } else {
                        std::lock_guard lk(mu);
                        save_runtime_state_locked();
                    }
                } else {
                    start_core_async(false);
                }
                show_toast(std::string(tr("TUN 已开启", "TUN enabled")), false, 2800);
                return;
            }

            // Disabling TUN
            TunStack stack = TunStack::Mixed;
            {
                std::lock_guard lk(mu);
                settings.tun_enabled = false;
                vm.tun_enabled = false;
                stack = settings.tun_stack;
                persist_settings_locked(false);
            }
            schedule_ui_sync();

            if (kernel.is_running()) {
                if (auto r = kernel.set_tun(false, stack); !r) {
                    start_core_async(false);
                    return;
                }
                std::lock_guard lk(mu);
                save_runtime_state_locked();
            } else {
                start_core_async(false);
            }
        });
    }

    void set_proxy_mode(ProxyMode mode) {
        pool.post([this, alive_tok = alive, mode]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            if (kernel.is_running()) {
                if (auto r = kernel.set_mode(mode); !r) {
                    show_toast(r.error(), true);
                    return;
                }
            }
            {
                std::lock_guard lk(mu);
                settings.mode = mode;
                vm.proxy_mode = mode;
                persist_settings_locked();
                save_runtime_state_locked();
            }
            schedule_ui_sync();
        });
    }

    void select_node(const std::string& group, const std::string& node) {
        pool.post([this, alive_tok = alive, group, node]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            if (!kernel.is_running()) return;
            if (auto r = kernel.select_proxy(group, node); !r) {
                show_toast(r.error(), true);
                return;
            }
            bool close_old = true;
            std::int32_t delay_ms = 0;
            {
                std::lock_guard lk(mu);
                close_old = settings.auto_close_old_connections;
                if (auto it = proxies_snap.nodes.find(node); it != proxies_snap.nodes.end() && it->second.delay_ms) {
                    delay_ms = static_cast<std::int32_t>(*it->second.delay_ms);
                }
            }
            if (close_old) {
                if (auto conns = kernel.query_connections()) {
                    for (const auto& c : conns->connections) {
                        const bool in_group = std::any_of(
                            c.chains.begin(),
                            c.chains.end(),
                            [&](const std::string& ch) { return ch == group; });
                        if (in_group) {
                            (void)kernel.close_connection(c.id);
                        }
                    }
                }
            }
            if (auto snap = kernel.query_proxies()) {
                std::lock_guard lk(mu);
                proxies_snap = std::move(*snap);
                apply_cached_delays_locked(proxies_snap);
                rebuild_groups_locked();
            }
            schedule_ui_sync();

            const auto sn = sanitize_display_name(node);
            const std::string rc = sn.region_badge.empty() ? classify_region(node) : sn.region_badge;
            std::string toast_msg = std::string(tr("已切换至 ", "Switched to "));
            if (!rc.empty()) toast_msg += rc + " ";
            toast_msg += sn.display_name.empty() ? node : sn.display_name;
            if (delay_ms > 0) toast_msg += std::format(" ({} ms)", delay_ms);
            show_toast(std::move(toast_msg), false);
        });
    }

    void run_diagnostics_async() {
        {
            std::lock_guard lk(mu);
            if (vm.diag.running) return;
            vm.diag.running = true;
            vm.diag.elapsed_ms = 0;
            vm.diag.overall_status = UiCheckStatus::Running;
            vm.diag.headline = std::string(tr("正在分层检测本机配置、网络与节点...", "Running layered network diagnostics..."));
            vm.diag.hops = {
                {std::string(tr("本机配置", "Local Config")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
                {std::string(tr("当前网络", "Network")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
                {std::string(tr("代理节点", "Proxy Nodes")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
            };
            vm.diag.repairs.clear();
            vm.diag.groups = {
                {std::string(tr("本机配置", "Local Config")), "...", false, {}},
                {std::string(tr("当前网络", "Network")), "...", false, {}},
                {std::string(tr("代理节点", "Proxy Nodes")), "...", false, {}},
            };
            last_repairs.clear();
            last_diag_report.reset();
        }
        schedule_ui_sync();

        pool.post([this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            DiagnosisInput input;
            {
                std::lock_guard lk(mu);
                input.settings = settings;
                input.skip_os_proxy = options.isolated;
                input.zh = is_zh();
                if (const auto* info = running_info_locked()) {
                    input.controller_addr = info->controller_addr;
                    input.controller_secret = info->secret;
                }
                if (!vm.selected_group.empty()) input.primary_group = vm.selected_group;
                if (settings.active_profile_id) {
                    for (const auto& p : profiles) {
                        if (p.id == *settings.active_profile_id) {
                            input.active_profile = p;
                            ProfileStore store(data_dir);
                            input.profile_yaml_path = store.profile_yaml_path(p.file_name);
                            break;
                        }
                    }
                }
            }

            auto append_check_to_vm = [this](const DiagnosisCheck& chk) {
                std::size_t gidx = 0;
                if (chk.layer == "network") gidx = 1;
                else if (chk.layer == "subscription") gidx = 2;

                UiDiagnosticCheck u;
                u.label = diag_check_label(chk.id, chk.title_key);
                u.detail = chk.detail;
                u.detail_mono = (chk.id == "core" || chk.id == "core_process" || chk.id == "mixed_port" ||
                                 chk.id == "clock_skew" || chk.id == "dns" || chk.id == "dns_resolve" ||
                                 chk.id == "direct_https");
                u.status = to_ui_check_status(chk.status);
                if (chk.status == CheckStatus::Fail) {
                    u.badge_text = (chk.id == "current_node" && !chk.latency_ms)
                                       ? std::string(tr("超时", "Timeout"))
                                       : std::string(tr("异常", "Fail"));
                } else if (chk.status == CheckStatus::Warning) {
                    u.badge_text = chk.latency_ms ? std::format("{} ms", *chk.latency_ms)
                                                  : std::string(tr("警告", "Warn"));
                } else if (chk.status == CheckStatus::Skipped) {
                    u.badge_text = "--";
                } else {
                    u.badge_text = chk.latency_ms ? std::format("{} ms", *chk.latency_ms)
                                                  : std::string(tr("正常", "OK"));
                }
                if (chk.id == "current_node") {
                    u.region_code = classify_region(chk.detail);
                }

                {
                    std::lock_guard lk(mu);
                    if (vm.diag.groups.size() == 3) {
                        vm.diag.groups[gidx].checks.push_back(std::move(u));
                        if (chk.status == CheckStatus::Fail) vm.diag.groups[gidx].is_error = true;
                    }
                }
                schedule_ui_sync();
            };

            DiagnosisReport report = run_network_diagnosis_with_progress(input, append_check_to_vm);

            {
                std::lock_guard lk(mu);
                project_diagnosis_report(vm.diag, report);
                vm.endpoint_status = vm.diag.overall_status;
                last_repairs = report.repairs;
                last_diag_report = std::move(report);
            }
            schedule_ui_sync();
        });
    }

    void hydrate_cached_favicons_locked() {
        if (options.isolated) return;
        const auto cache_dir = data_dir / "favicons";
        for (auto& card : vm.diag.websites) {
            if (card.favicon.valid()) continue;
            if (auto cached = load_cached_favicon(cache_dir, card.id)) {
                card.favicon = UiFaviconBitmap{
                    cached->width,
                    cached->height,
                    cached->cache_hash,
                    cached->dark_glyph,
                    std::move(cached->bgra),
                };
            }
        }
    }

    void ensure_website_favicons_async() {
        std::vector<WebsiteProbeTarget> missing;
        std::optional<uint16_t> proxy_port;
        const std::filesystem::path cache_dir = data_dir / "favicons";
        const bool persist = !options.isolated;
        {
            std::lock_guard lk(mu);
            ensure_websites_initialized_locked();
            hydrate_cached_favicons_locked();
            if (favicons_fetching) return;
            const auto all_targets = default_mainstream_websites();
            for (const auto& t : all_targets) {
                bool has_icon = false;
                for (const auto& card : vm.diag.websites) {
                    if (card.id == t.id) {
                        has_icon = card.favicon.valid();
                        break;
                    }
                }
                if (!has_icon) missing.push_back(t);
            }
            if (missing.empty()) return;
            favicons_fetching = true;
            if (running_info_locked() != nullptr) {
                proxy_port = settings.mixed_port;
            }
        }
        schedule_ui_sync();

        pool.post([this, alive_tok = alive, targets = std::move(missing), cache_dir, proxy_port, persist]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            auto on_each = [this, alive_tok](const std::string& id, DecodedFavicon icon) {
                if (!alive_tok->load(std::memory_order_acquire) || !icon.valid()) return;
                {
                    std::lock_guard lk(mu);
                    for (auto& card : vm.diag.websites) {
                        if (card.id == id) {
                            card.favicon = UiFaviconBitmap{
                                icon.width,
                                icon.height,
                                icon.cache_hash,
                                icon.dark_glyph,
                                std::move(icon.bgra),
                            };
                            break;
                        }
                    }
                }
                schedule_ui_sync();
            };
            fetch_favicons_batch(targets, cache_dir, proxy_port, persist, on_each, 4000u, 6u);
            if (!alive_tok->load(std::memory_order_acquire)) return;
            {
                std::lock_guard lk(mu);
                favicons_fetching = false;
            }
            schedule_ui_sync();
        });
    }

    void probe_all_websites_async() {
        ensure_website_favicons_async();
        std::optional<uint16_t> proxy_port;
        std::vector<WebsiteProbeTarget> batch_targets;
        {
            std::lock_guard lk(mu);
            if (vm.diag.websites_running) return;
            ensure_websites_initialized_locked();

            const auto all_targets = default_mainstream_websites();
            const auto cat = vm.diag.site_category;
            const std::string q = trim_copy(vm.diag.site_search);
            ankerl::unordered_dense::set<std::string> selected_ids;
            for (const auto& t : all_targets) {
                if (cat != WebsiteCategory::All && t.category != cat) continue;
                if (!q.empty()) {
                    const bool hit = icontains(t.id, q) || icontains(t.name_zh, q) ||
                                     icontains(t.name_en, q) || icontains(t.host, q) ||
                                     icontains(website_category_label(t.category, true), q) ||
                                     icontains(website_category_label(t.category, false), q);
                    if (!hit) continue;
                }
                batch_targets.push_back(t);
                selected_ids.insert(t.id);
            }
            if (batch_targets.empty()) return;

            vm.diag.websites_running = true;
            for (auto& card : vm.diag.websites) {
                if (!selected_ids.contains(card.id)) continue;
                card.status = WebsiteProbeStatus::Probing;
                card.latency_ms = 0;
                card.http_status = 0;
            }
            if (running_info_locked() != nullptr) {
                proxy_port = settings.mixed_port;
            }
        }
        schedule_ui_sync();

        pool.post([this, alive_tok = alive, proxy_port, targets = std::move(batch_targets)]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            auto on_each = [this, alive_tok](const WebsiteProbeResult& res) {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                {
                    std::lock_guard lk(mu);
                    for (auto& card : vm.diag.websites) {
                        if (card.id == res.id) {
                            card.status = res.status;
                            card.latency_ms = res.latency_ms;
                            card.http_status = res.http_status;
                            break;
                        }
                    }
                }
                schedule_ui_sync();
            };
            (void)probe_websites_batch(targets, proxy_port, on_each, 4000u, 8u);
            if (!alive_tok->load(std::memory_order_acquire)) return;
            {
                std::lock_guard lk(mu);
                vm.diag.websites_running = false;
            }
            schedule_ui_sync();
        });
    }

    void probe_single_website_async(const std::string& id) {
        std::optional<WebsiteProbeTarget> found_target;
        for (const auto& t : default_mainstream_websites()) {
            if (t.id == id) {
                found_target = t;
                break;
            }
        }
        if (!found_target) return;

        std::optional<uint16_t> proxy_port;
        {
            std::lock_guard lk(mu);
            ensure_websites_initialized_locked();
            for (auto& card : vm.diag.websites) {
                if (card.id == id) {
                    if (card.status == WebsiteProbeStatus::Probing) return;
                    card.status = WebsiteProbeStatus::Probing;
                    card.latency_ms = 0;
                    card.http_status = 0;
                    break;
                }
            }
            if (running_info_locked() != nullptr) {
                proxy_port = settings.mixed_port;
            }
        }
        schedule_ui_sync();

        pool.post([this, alive_tok = alive, target = std::move(*found_target), proxy_port]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            const auto res = probe_single_website(target, proxy_port, 4000u);
            if (!alive_tok->load(std::memory_order_acquire)) return;
            {
                std::lock_guard lk(mu);
                for (auto& card : vm.diag.websites) {
                    if (card.id == res.id) {
                        card.status = res.status;
                        card.latency_ms = res.latency_ms;
                        card.http_status = res.http_status;
                        break;
                    }
                }
            }
            schedule_ui_sync();
        });
    }

    void run_repair_by_id(const std::string& id) {
        std::optional<RepairAction> action;
        {
            std::lock_guard lk(mu);
            try {
                const std::size_t idx = std::stoull(id);
                if (idx < last_repairs.size()) action = last_repairs[idx];
            } catch (...) {
            }
        }
        if (!action) return;

        switch (action->kind) {
            case RepairActionKind::StartCore:
                start_core_async(true);
                break;
            case RepairActionKind::RepairSystemProxy:
                pool.post([this, alive_tok = alive]() {
                    if (!alive_tok->load(std::memory_order_acquire) || options.isolated) return;
                    uint16_t port = 7897;
                    std::string bypass;
                    bool want_on = false;
                    {
                        std::lock_guard lk(mu);
                        port = settings.mixed_port;
                        bypass = settings.system_proxy_bypass;
                        want_on = settings.system_proxy_enabled;
                    }
                    host->clear_stale_system_proxy(port);
                    if (want_on && host->supports_system_proxy()) (void)host->reassert_system_proxy(port, bypass);
                    show_toast(std::string(tr("系统代理已修复", "System proxy repaired")), false);
                    run_diagnostics_async();
                });
                break;
            case RepairActionKind::SwitchModeRule:
                set_proxy_mode(ProxyMode::Rule);
                break;
            case RepairActionKind::SwitchFastestNode:
                select_node(action->group, action->node);
                break;
            case RepairActionKind::UpdateActiveSubscription:
                update_profile_async(action->profile_id, false);
                break;
            case RepairActionKind::DisableProxyTemporarily:
                toggle_system_proxy(false);
                break;
        }
    }

    void import_profile_async(const std::string& raw_input, const std::string& name_override) {
        pool.post([this, alive_tok = alive, raw_input, name_override]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            const std::string trimmed = trim_copy(raw_input);
            if (trimmed.empty()) return;

            AppSettings st_copy;
            std::filesystem::path dir;
            std::optional<std::filesystem::path> exe;
            {
                std::lock_guard lk(mu);
                st_copy = settings;
                dir = data_dir;
                exe = core_exe;
            }
            ProfileStore store(dir);

            std::expected<ProfileEntry, std::string> res = std::unexpected(std::string("Unsupported input"));
            if (!looks_like_url_or_deeplink(trimmed)) {
                if (auto converted = try_convert_uri_subscription_to_yaml(trimmed)) {
                    if (auto valid = validate_clash_yaml(*converted); !valid) {
                        show_toast(valid.error(), true, 4500);
                        return;
                    }
                    std::string final_name = trim_copy(name_override);
                    if (final_name.empty()) {
                        final_name = std::string(tr("节点订阅", "Imported Nodes"));
                    }
                    res = store.save_profile(std::nullopt, std::move(final_name), std::nullopt, *converted, std::nullopt, 24);
                } else if (auto valid = validate_clash_yaml(trimmed); valid) {
                    std::string final_name = trim_copy(name_override);
                    if (final_name.empty()) {
                        final_name = std::string(tr("粘贴配置", "Pasted Config"));
                    }
                    res = store.save_profile(std::nullopt, std::move(final_name), std::nullopt, trimmed, std::nullopt, 24);
                } else {
                    show_toast(std::string(tr("请输入有效的 http(s)://、clash://、Clash YAML 或节点分享串",
                                              "Enter a valid http(s)://, clash://, Clash YAML, or proxy URI/Base64 payload")),
                               true, 4500);
                    return;
                }
            } else {
                std::string url = trimmed;
                std::optional<std::string> final_name =
                    name_override.empty() ? std::nullopt : std::optional<std::string>(name_override);
                if (auto dl = parse_clash_deep_link(trimmed)) {
                    url = dl->second;
                    if (!final_name && dl->first) final_name = dl->first;
                }
                res = import_remote_profile(
                    store,
                    final_name ? std::optional<std::string_view>(*final_name) : std::nullopt,
                    url,
                    exe,
                    st_copy);
            }

            if (!res) {
                show_toast(res.error(), true, 4500);
                return;
            }

            bool need_restart = false;
            bool complete_onboarding = false;
            {
                std::lock_guard lk(mu);
                if (auto list = store.list()) profiles = std::move(*list);
                onboarding_imported_name = res->name;
                complete_onboarding = !settings.onboarding_completed;
                const bool active_exists =
                    settings.active_profile_id &&
                    std::any_of(profiles.begin(), profiles.end(), [&](const ProfileEntry& p) {
                        return p.id == *settings.active_profile_id;
                    });
                if (!active_exists || profiles.size() == 1) {
                    settings.active_profile_id = res->id;
                    need_restart = true;
                }
                refresh_active_yaml_cache_locked();
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            if (complete_onboarding) {
                finish_onboarding();
            } else {
                schedule_ui_sync();
            }
            show_toast(std::format("{}{}", tr("已导入订阅：", "Imported profile: "), res->name), false);
            if (need_restart) start_core_async(true);
        });
    }

    void update_profile_async(const std::string& id, bool silent_scheduled) {
        if (!silent_scheduled) {
            std::lock_guard lk(mu);
            if (settings.active_profile_id && *settings.active_profile_id == id) {
                vm.refreshing_profile = true;
            }
            if (std::find(vm.refreshing_profile_ids.begin(), vm.refreshing_profile_ids.end(), id) ==
                vm.refreshing_profile_ids.end()) {
                vm.refreshing_profile_ids.push_back(id);
            }
        }
        schedule_ui_sync();
        pool.post([this, alive_tok = alive, id, silent_scheduled]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            AppSettings st_copy;
            std::filesystem::path dir;
            std::optional<std::filesystem::path> exe;
            bool is_active = false;
            {
                std::lock_guard lk(mu);
                st_copy = settings;
                dir = data_dir;
                exe = core_exe;
                is_active = (settings.active_profile_id && *settings.active_profile_id == id);
            }
            ProfileStore store(dir);
            auto res = update_remote_profile(store, id, exe, st_copy);
            if (!res) {
                if (!silent_scheduled) {
                    std::lock_guard lk(mu);
                    if (is_active) vm.refreshing_profile = false;
                    std::erase(vm.refreshing_profile_ids, id);
                }
                schedule_ui_sync();
                if (!silent_scheduled) show_toast(res.error(), true, 4500);
                return;
            }
            {
                std::lock_guard lk(mu);
                if (is_active) vm.refreshing_profile = false;
                std::erase(vm.refreshing_profile_ids, id);
                if (auto list = store.list()) profiles = std::move(*list);
                if (is_active) refresh_active_yaml_cache_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            if (!silent_scheduled) {
                show_toast(std::format("{}{}", tr("订阅已更新：", "Updated profile: "), res->name), false);
            }
            if (is_active) hot_reload_core_async(true, st_copy.preflight_canary_enabled);
        });
    }

    void activate_profile_with_canary(const std::string& id, bool is_auto_failover = false) {
        if (!is_auto_failover) {
            monitors.reset_failover_history();
        }
        {
            std::lock_guard lk(mu);
            settings.active_profile_id = id;
            refresh_active_yaml_cache_locked();
            persist_settings_locked();
            rebuild_vm_static_locked();
        }
        schedule_ui_sync();
        hot_reload_core_async(true, true);
    }

    bool import_selected_external_profiles_async(bool silent_if_none) {
        std::vector<std::size_t> selected_indices;
        std::vector<DiscoveredExternalProfile> to_import;
        std::filesystem::path dir;
        {
            std::lock_guard lk(mu);
            dir = data_dir;
            for (std::size_t i = 0; i < vm.external_profiles.size() && i < discovered_external_cache.size(); ++i) {
                auto& row = vm.external_profiles[i];
                if (row.selected && !row.already_exists) {
                    // Claim selection immediately under lock so clicking "Import" followed quickly
                    // by "Continue" never enqueues duplicate imports of the same rows.
                    row.selected = false;
                    selected_indices.push_back(i);
                    to_import.push_back(discovered_external_cache[i]);
                }
            }
        }
        if (to_import.empty()) {
            if (!silent_if_none) {
                show_toast(std::string(tr("请先选择要导入的订阅", "Select at least one profile to import")), false);
            }
            return false;
        }

        pool.post([this, alive_tok = alive, dir, selected_indices = std::move(selected_indices), to_import = std::move(to_import)]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            ProfileStore store(dir);
            std::size_t imported_count = 0;
            std::optional<std::string> first_id;
            std::optional<std::string> preferred_active_id;
            std::string last_name;
            std::vector<std::size_t> succeeded_indices;

            for (std::size_t k = 0; k < to_import.size(); ++k) {
                const auto& item = to_import[k];
                auto saved = store.save_profile(
                    std::nullopt,
                    item.name,
                    item.url,
                    item.yaml_content,
                    item.userinfo,
                    item.update_interval_hours);
                if (saved) {
                    ++imported_count;
                    if (!first_id) first_id = saved->id;
                    if (item.is_active_in_source && (!preferred_active_id || !item.is_unusable())) {
                        preferred_active_id = saved->id;
                    }
                    last_name = saved->name;
                    succeeded_indices.push_back(selected_indices[k]);
                }
            }

            if (imported_count == 0) {
                {
                    std::lock_guard lk(mu);
                    for (std::size_t idx : selected_indices) {
                        if (idx < vm.external_profiles.size() && !vm.external_profiles[idx].already_exists) {
                            vm.external_profiles[idx].selected = true;
                        }
                    }
                }
                schedule_ui_sync();
                show_toast(std::string(tr("导入外部订阅失败", "Failed to import selected profiles")), true);
                return;
            }

            bool need_start_core = false;
            {
                std::lock_guard lk(mu);
                if (auto list = store.list()) profiles = std::move(*list);
                if (vm.modal.kind == UiModalKind::ImportProfile) {
                    vm.modal = UiModalState{};
                }
                onboarding_imported_name = last_name;
                const bool active_exists =
                    settings.active_profile_id &&
                    std::any_of(profiles.begin(), profiles.end(), [&](const ProfileEntry& p) {
                        return p.id == *settings.active_profile_id;
                    });
                if (!active_exists && (preferred_active_id || first_id)) {
                    settings.active_profile_id = preferred_active_id ? *preferred_active_id : *first_id;
                    need_start_core = true;
                }
                for (std::size_t idx : succeeded_indices) {
                    if (idx < discovered_external_cache.size()) {
                        discovered_external_cache[idx].already_exists = true;
                    }
                    if (idx < vm.external_profiles.size()) {
                        vm.external_profiles[idx].already_exists = true;
                        vm.external_profiles[idx].selected = false;
                        vm.external_profiles[idx].meta_text = std::string(tr("已存在", "Already exists"));
                    }
                }
                refresh_active_yaml_cache_locked();
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            show_toast(
                is_zh() ? std::format("已导入 {} 个订阅", imported_count)
                        : std::format("Imported {} profiles", imported_count),
                false);
            if (need_start_core) {
                start_core_async(true);
            } else {
                hot_reload_core_async(false, true);
            }
        });
        return true;
    }

    void finish_onboarding() {
        {
            std::lock_guard lk(mu);
            settings.onboarding_completed = true;
            onboarding_step = 0;
            persist_settings_locked(false);
            rebuild_vm_static_locked();
        }
        schedule_ui_sync();
    }

    void check_app_update_async(bool silent) {
        {
            std::lock_guard lk(mu);
            if (std::holds_alternative<update_state::Checking>(update_lifecycle) ||
                std::holds_alternative<update_state::Downloading>(update_lifecycle)) {
                return;
            }
            if (silent && std::holds_alternative<update_state::Ready>(update_lifecycle)) {
                return;
            }
            update_lifecycle = update_state::Checking{};
            vm.settings.update_state = update_lifecycle;
        }
        schedule_ui_sync();
        pool.post([this, alive_tok = alive, silent]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            uint16_t port = 0;
            std::string etag;
            std::string skipped_ver;
            std::filesystem::path updates_dir;
            {
                std::lock_guard lk(mu);
                port = vm.core_running ? settings.mixed_port : 0;
                if (silent) etag = settings.update_etag;
                skipped_ver = settings.skipped_update_version;
                updates_dir = data_dir / "updates";
            }
            const auto port_opt = port ? std::optional<uint16_t>(port) : std::nullopt;
            auto res = check_github_release(engine::kAppVersion, port_opt, etag);
            if (!res) {
                {
                    std::lock_guard lk(mu);
                    update_lifecycle = update_state::Failed{res.error()};
                    vm.settings.update_state = update_lifecycle;
                }
                schedule_ui_sync();
                if (!silent) show_toast(res.error(), true);
                return;
            }

            const int64_t now_unix = current_unix_secs();
            if (res->not_modified) {
                {
                    std::lock_guard lk(mu);
                    settings.last_update_check_unix = now_unix;
                    if (!res->etag.empty()) settings.update_etag = res->etag;
                    persist_settings_locked(false);
                    if (last_update_info && is_newer_version(engine::kAppVersion, last_update_info->version) &&
                        !(silent && !skipped_ver.empty() && iequals(skipped_ver, last_update_info->version))) {
                        update_lifecycle = update_state::Available{*last_update_info};
                    } else {
                        update_lifecycle = update_state::UpToDate{res->latest_version};
                    }
                    vm.settings.update_state = update_lifecycle;
                }
                schedule_ui_sync();
                return;
            }

            if (res->available && res->update) {
                const ReleaseUpdateInfo info = *res->update;
                const bool skipped_match =
                    silent && !skipped_ver.empty() && iequals(skipped_ver, info.version);
                std::optional<std::filesystem::path> cached_installer;
                if (!skipped_match) {
                    cached_installer = find_verified_cached_installer(info, updates_dir, port_opt);
                }

                {
                    std::lock_guard lk(mu);
                    settings.last_update_check_unix = now_unix;
                    if (!res->etag.empty()) settings.update_etag = res->etag;
                    persist_settings_locked(false);

                    last_update_info = info;
                    vm.settings.last_update_info = last_update_info;
                    if (skipped_match) {
                        update_lifecycle = update_state::Idle{};
                    } else if (cached_installer) {
                        update_lifecycle = update_state::Ready{info, *cached_installer};
                    } else {
                        update_lifecycle = update_state::Available{info};
                    }
                    vm.settings.update_state = update_lifecycle;
                    if (!silent && !skipped_match) {
                        vm.modal = UiModalState{UiModalKind::AppUpdate};
                    }
                }
                schedule_ui_sync();
                if (!silent && !skipped_match) {
                    show_toast(
                        cached_installer
                            ? std::format("{}{}", tr("更新包已就绪：v", "Update ready: v"), info.version)
                            : std::format("{}{}", tr("发现新版本：v", "Update available: v"), info.version),
                        false);
                }
                return;
            }

            {
                std::lock_guard lk(mu);
                settings.last_update_check_unix = now_unix;
                if (!res->etag.empty()) settings.update_etag = res->etag;
                persist_settings_locked(false);
                update_lifecycle = update_state::UpToDate{res->latest_version};
                vm.settings.update_state = update_lifecycle;
            }
            schedule_ui_sync();
            if (!silent) {
                show_toast(std::string(tr("当前已是最新版本", "Already up to date")), false);
            }
        });
    }

    void start_app_update_download_async() {
        std::optional<ReleaseUpdateInfo> target_info;
        {
            std::lock_guard lk(mu);
            if (std::holds_alternative<update_state::Downloading>(update_lifecycle) ||
                std::holds_alternative<update_state::Ready>(update_lifecycle)) {
                return;
            }
            if (const auto* avail = std::get_if<update_state::Available>(&update_lifecycle)) {
                target_info = avail->info;
            } else if (last_update_info.has_value()) {
                target_info = *last_update_info;
            }
        }
        if (!target_info) {
            check_app_update_async(false);
            return;
        }

        const ReleaseUpdateInfo info = *target_info;
        update_cancel.store(false, std::memory_order_release);
        {
            std::lock_guard lk(mu);
            last_update_info = info;
            vm.settings.last_update_info = last_update_info;
            update_lifecycle = update_state::Downloading{info, 0, info.asset_size, 0, 0};
            vm.settings.update_state = update_lifecycle;
        }
        schedule_ui_sync();

        pool.post([this, alive_tok = alive, info]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            uint16_t port = 0;
            std::filesystem::path dir;
            {
                std::lock_guard lk(mu);
                port = vm.core_running ? settings.mixed_port : 0;
                dir = data_dir / "updates";
            }

            auto last_time = std::chrono::steady_clock::now();
            auto last_ui_push = last_time - std::chrono::milliseconds(200);
            uint64_t last_bytes = 0;
            double ema_bps = 0.0;

            auto on_progress = [&](uint64_t downloaded, uint64_t total) {
                if (!alive_tok->load(std::memory_order_acquire) ||
                    update_cancel.load(std::memory_order_acquire)) {
                    return;
                }
                const auto now = std::chrono::steady_clock::now();
                const double dt = std::chrono::duration<double>(now - last_time).count();
                if (dt >= 0.05 && downloaded >= last_bytes) {
                    const double inst = static_cast<double>(downloaded - last_bytes) / dt;
                    ema_bps = (ema_bps <= 1.0) ? inst : (0.3 * inst + 0.7 * ema_bps);
                    last_time = now;
                    last_bytes = downloaded;
                }
                const uint64_t speed_bps = static_cast<uint64_t>(std::max(0.0, ema_bps));
                uint32_t eta_secs = 0;
                const uint64_t eff_total = std::max(total, info.asset_size);
                if (speed_bps > 0 && eff_total > downloaded) {
                    eta_secs = static_cast<uint32_t>(
                        std::min<uint64_t>(99999ULL, (eff_total - downloaded + speed_bps - 1) / speed_bps));
                }
                if (now - last_ui_push >= std::chrono::milliseconds(100) ||
                    (eff_total > 0 && downloaded >= eff_total)) {
                    last_ui_push = now;
                    {
                        std::lock_guard lk(mu);
                        if (std::holds_alternative<update_state::Downloading>(update_lifecycle)) {
                            update_lifecycle = update_state::Downloading{
                                info, downloaded, eff_total, speed_bps, eta_secs};
                            vm.settings.update_state = update_lifecycle;
                        }
                    }
                    schedule_ui_sync();
                }
            };

            auto res = download_verified_installer(
                info,
                dir,
                port ? std::optional<uint16_t>(port) : std::nullopt,
                update_cancel,
                on_progress);

            if (update_cancel.load(std::memory_order_acquire)) {
                {
                    std::lock_guard lk(mu);
                    update_lifecycle = update_state::Available{info};
                    vm.settings.update_state = update_lifecycle;
                }
                schedule_ui_sync();
                return;
            }
            if (!res) {
                {
                    std::lock_guard lk(mu);
                    last_update_info = info;
                    vm.settings.last_update_info = last_update_info;
                    update_lifecycle = update_state::Failed{res.error()};
                    vm.settings.update_state = update_lifecycle;
                }
                schedule_ui_sync();
                show_toast(res.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                last_update_info = info;
                vm.settings.last_update_info = last_update_info;
                update_lifecycle = update_state::Ready{info, *res};
                vm.settings.update_state = update_lifecycle;
            }
            schedule_ui_sync();
            show_toast(
                std::string(tr("更新包校验通过，可立即重启更新", "Update verified and ready to install")),
                false);
        });
    }

    void cancel_app_update_download() {
        update_cancel.store(true, std::memory_order_release);
        {
            std::lock_guard lk(mu);
            if (const auto* dl = std::get_if<update_state::Downloading>(&update_lifecycle)) {
                ReleaseUpdateInfo info = dl->info;
                update_lifecycle = update_state::Available{std::move(info)};
                vm.settings.update_state = update_lifecycle;
            }
        }
        schedule_ui_sync();
    }

    void ignore_app_update_version(std::string ver) {
        {
            std::lock_guard lk(mu);
            settings.skipped_update_version = std::move(ver);
            persist_settings_locked(false);
            update_lifecycle = update_state::Idle{};
            vm.settings.update_state = update_lifecycle;
            if (vm.modal.kind == UiModalKind::AppUpdate) {
                vm.modal = UiModalState{};
            }
        }
        schedule_ui_sync();
    }

    void schedule_update_on_exit() {
        bool scheduled = false;
        {
            std::lock_guard lk(mu);
            if (const auto* ready = std::get_if<update_state::Ready>(&update_lifecycle)) {
                pending_update_on_exit_installer = ready->installer_path;
                scheduled = true;
            }
            if (vm.modal.kind == UiModalKind::AppUpdate) {
                vm.modal = UiModalState{};
            }
        }
        schedule_ui_sync();
        if (scheduled) {
            show_toast(
                std::string(tr("已安排在退出 cclash 时自动更新", "Update scheduled for exit")),
                false);
        }
    }

    void trigger_live_update_now() {
        std::filesystem::path installer_path;
        ReleaseUpdateInfo info;
        bool is_dark = false;
        bool zh = is_zh();
        {
            std::lock_guard lk(mu);
            const auto* ready = std::get_if<update_state::Ready>(&update_lifecycle);
            if (!ready) return;
            installer_path = ready->installer_path;
            info = ready->info;
            is_dark = !is_light_preset_name(effective_theme_preset_locked());
        }

        const bool is_hidden = !host->is_window_visible(main_hwnd);
        const auto launched = host->launch_installer(
            installer_path, engine::kAppVersion, info.version, is_dark, zh, is_hidden, main_hwnd);
        if (launched.status == domain::ElevationStatus::Canceled) {
            show_toast(
                std::string(tr("已取消管理员授权，当前代理保持运行", "Elevation canceled; proxy remains active")),
                false);
            return;
        }
        if (!launched.ok()) {
            show_toast(launched.error.empty() ? std::string(tr("更新安装程序启动失败", "Failed to launch installer"))
                                              : launched.error,
                       true);
            return;
        }

        if (host->target_platform() == TargetPlatform::Android) {
            return;
        }

        live_update_triggered.store(true, std::memory_order_release);
        quitting.store(true, std::memory_order_release);
        if (bridge.post_to_ui) {
            bridge.post_to_ui([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                shutdown();
                if (bridge.quit_app) bridge.quit_app();
            });
        } else {
            shutdown();
            if (bridge.quit_app) bridge.quit_app();
        }
    }

    void test_group_latency_async(const std::string& group) {
        if (group.empty()) return;
        const std::uint64_t my_gen = speedtest_gen.fetch_add(1, std::memory_order_acq_rel) + 1u;
        std::vector<std::string> members;
        {
            std::lock_guard lk(mu);
            vm.testing_nodes.clear();
            for (const auto& g : proxies_snap.groups) {
                if (g.name != group) continue;
                for (const auto& m : g.all) {
                    if (m == "REJECT" || m == "REJECT-DROP" || m.starts_with("__cclash_")) continue;
                    members.push_back(m);
                    if (std::find(vm.testing_nodes.begin(), vm.testing_nodes.end(), m) == vm.testing_nodes.end()) {
                        vm.testing_nodes.push_back(m);
                    }
                }
                break;
            }
            vm.speedtest_running = true;
            vm.speedtest_group = group;
            vm.speedtest_total = static_cast<std::uint32_t>(members.size());
            vm.speedtest_completed = 0u;
        }
        schedule_ui_sync();
        pool.post([this, alive_tok = alive, my_gen, group, members = std::move(members)]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            if (speedtest_gen.load(std::memory_order_acquire) != my_gen) return;
            if (!kernel.is_running()) {
                {
                    std::lock_guard lk(mu);
                    if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                        for (const auto& m : members) std::erase(vm.testing_nodes, m);
                        vm.speedtest_running = false;
                        vm.speedtest_total = 0u;
                        vm.speedtest_completed = 0u;
                        vm.speedtest_group.clear();
                    }
                }
                schedule_ui_sync();
                return;
            }
            std::string url;
            uint32_t timeout = 3500;
            {
                std::lock_guard lk(mu);
                url = settings.latency_test_url;
                timeout = std::min<std::uint32_t>(settings.latency_timeout_ms, 3500u);
            }
            auto on_node_done = [this, alive_tok, my_gen](std::string_view member, std::optional<uint32_t> delay_ms) {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                const std::string mname(member);
                {
                    std::lock_guard lk(mu);
                    record_node_delay_locked(mname, delay_ms);
                    if (auto it = proxies_snap.nodes.find(mname); it != proxies_snap.nodes.end()) {
                        it->second.delay_ms = delay_ms ? *delay_ms : 0u;
                    }
                    if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                        std::erase(vm.testing_nodes, mname);
                        if (vm.speedtest_completed < vm.speedtest_total) {
                            ++vm.speedtest_completed;
                        }
                    }
                    rebuild_groups_locked();
                }
                schedule_ui_sync();
            };
            auto res = kernel.test_group_delay(group, url, timeout, std::move(on_node_done));
            if (!res) {
                {
                    std::lock_guard lk(mu);
                    if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                        for (const auto& m : members) std::erase(vm.testing_nodes, m);
                        vm.speedtest_running = false;
                        vm.speedtest_total = 0u;
                        vm.speedtest_completed = 0u;
                        vm.speedtest_group.clear();
                    }
                }
                schedule_ui_sync();
                show_toast(res.error(), true);
                return;
            }
            auto fresh_snap = kernel.query_proxies();
            {
                std::lock_guard lk(mu);
                for (const auto& m : members) {
                    if (auto delay_it = res->find(m); delay_it != res->end()) {
                        record_node_delay_locked(m, delay_it->second);
                    } else {
                        record_node_delay_locked(m, std::nullopt);
                    }
                }
                for (const auto& [name, ms] : *res) {
                    record_node_delay_locked(name, ms);
                }
                if (fresh_snap) {
                    proxies_snap = std::move(*fresh_snap);
                }
                apply_cached_delays_locked(proxies_snap);
                if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                    for (const auto& m : members) std::erase(vm.testing_nodes, m);
                    vm.speedtest_running = false;
                    vm.speedtest_completed = vm.speedtest_total;
                }
                rebuild_groups_locked();
            }
            schedule_ui_sync();
        });
    }

    void handle_forwarded_args(const std::vector<std::string>& args) {
        for (const auto& a : args) {
            if (a == "__CCLASH_QUIT__") {
                quitting.store(true, std::memory_order_release);
                if (bridge.post_to_ui) {
                    bridge.post_to_ui([this, alive_tok = alive]() {
                        if (!alive_tok->load(std::memory_order_acquire)) return;
                        shutdown();
                        if (bridge.quit_app) bridge.quit_app();
                    });
                }
                return;
            }
            if (a == "__CCLASH_SHOW__") {
                if (bridge.post_to_ui) {
                    bridge.post_to_ui([this, alive_tok = alive]() {
                        if (!alive_tok->load(std::memory_order_acquire)) return;
                        if (bridge.show_window) bridge.show_window();
                    });
                }
            } else if (a == "--enable-tun") {
                toggle_tun(true);
            } else if (parse_clash_deep_link(a).has_value()) {
                if (bridge.post_to_ui) {
                    bridge.post_to_ui([this, alive_tok = alive]() {
                        if (!alive_tok->load(std::memory_order_acquire)) return;
                        if (bridge.show_window) bridge.show_window();
                    });
                }
                import_profile_async(a, {});
            }
        }
    }

    void start_monitors() {
        if (options.isolated || options.capture_png.has_value()) return;
        MonitorHostHooks mhooks;
        mhooks.get_snapshot = [this]() {
            std::lock_guard lk(mu);
            return MonitorSnapshot{
                data_dir, core_exe, settings, profiles, vm.core_running, options.isolated, vm.system_proxy};
        };
        mhooks.on_profile_health_updated = [this](
                                               std::string id,
                                               std::optional<SubscriptionUserInfo> ui_info,
                                               ProfileHealthStatus health,
                                               std::optional<std::string> remote_err) {
            {
                std::lock_guard lk(mu);
                ProfileStore store(data_dir);
                if (auto updated = store.update_profile_health(id, ui_info, health, remote_err)) {
                    profiles = std::move(*updated);
                }
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
        };
        mhooks.on_trigger_auto_failover = [this](std::string target_id, std::string title, std::string msg) {
            activate_profile_with_canary(target_id, true);
            host->notify_alert(title, msg, false);
            show_toast(std::format("{} · {}", title, msg), false, 4500);
        };
        mhooks.on_notify_tray_alert = [this](std::string title, std::string msg, bool is_err) {
            host->notify_alert(title, msg, is_err);
        };
        mhooks.on_scheduled_refresh_profile = [this](std::string pid) {
            update_profile_async(pid, true);
        };
        mhooks.on_webdav_auto_pushed = [this](WebDavRemoteMeta meta) {
            {
                std::lock_guard lk(mu);
                settings.webdav.last_synced_unix = meta.updated_at_unix;
                settings.webdav.last_synced_sha256 = std::move(meta.bundle_sha256);
                persist_settings_locked(false);
                rebuild_vm_static_locked();
            }
            record_current_state_snapshot(
                meta.device_name.empty() ? cbase::current_device_name() : meta.device_name,
                true);
        };
        mhooks.on_webdav_auto_pulled = [this](WebDavPullResult pulled) {
            const std::string dev = pulled.meta.device_name.empty() ? "WebDAV" : pulled.meta.device_name;
            {
                std::lock_guard lk(mu);
                settings = std::move(pulled.merged_settings);
                ProfileStore store(data_dir);
                if (auto list = store.list()) profiles = std::move(*list);
                refresh_active_yaml_cache_locked();
                rebuild_vm_static_locked();
            }
            record_current_state_snapshot(dev, true);
            hot_reload_core_async(false, true);
        };
        mhooks.on_scheduled_geodata_update = [this]() {
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                std::filesystem::path dir;
                uint16_t port = 7897;
                {
                    std::lock_guard lk(mu);
                    dir = host->geodata_dir();
                    port = settings.mixed_port;
                }
                (void)update_geodata_files(dir, port);
            });
        };
        mhooks.on_scheduled_app_update_check = [this]() {
            check_app_update_async(true);
        };
        mhooks.is_system_proxy_drifted = [this](uint16_t port) {
            return host->supports_system_proxy() && host->is_system_proxy_drifted(port);
        };
        mhooks.on_reassert_system_proxy = [this]() {
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire) || options.isolated || !host->supports_system_proxy()) return;
                uint16_t port = 7897;
                std::string bypass;
                bool want_guard = false;
                {
                    std::lock_guard lk(mu);
                    port = settings.mixed_port;
                    bypass = settings.system_proxy_bypass;
                    want_guard = vm.core_running && vm.system_proxy &&
                                 settings.system_proxy_enabled && settings.system_proxy_guard;
                }
                if (want_guard) {
                    (void)host->reassert_system_proxy(port, bypass);
                }
            });
        };
        monitors.start(std::move(mhooks));
    }

    void start(void* hwnd) {
        main_hwnd = hwnd;

        {
            std::string preset;
            AppearanceMode appear = AppearanceMode::System;
            {
                std::lock_guard lk(mu);
                preset = effective_theme_preset_locked();
                appear = settings.appearance_mode;
                sync_background_jobs_locked();
            }
            if (bridge.apply_theme) bridge.apply_theme(preset, appear);
        }

        HostTrayCallbacks tray_cbs;
        tray_cbs.on_show_main_window = [this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            if (bridge.post_to_ui) {
                bridge.post_to_ui([this, alive_tok]() {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    if (bridge.show_window) bridge.show_window();
                });
            }
        };
        tray_cbs.on_toggle_system_proxy = [this, alive_tok = alive](bool on) {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            toggle_system_proxy(on);
        };
        tray_cbs.on_toggle_tun = [this, alive_tok = alive](bool on) {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            toggle_tun(on);
        };
        tray_cbs.on_set_proxy_mode = [this, alive_tok = alive](ProxyMode m) {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            set_proxy_mode(m);
        };
        tray_cbs.on_select_quick_node = [this, alive_tok = alive](std::string g, std::string n) {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            select_node(g, n);
        };
        tray_cbs.on_system_resume = [this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            monitors.notify_system_resume();
        };
        tray_cbs.on_quit = [this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            quitting.store(true, std::memory_order_release);
            if (bridge.post_to_ui) {
                bridge.post_to_ui([this, alive_tok]() {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    shutdown();
                    if (bridge.quit_app) bridge.quit_app();
                });
            }
        };

        HostTrayTelemetry init_tray;
        {
            std::lock_guard lk(mu);
            init_tray = build_tray_telemetry(vm, settings, last_down_bps, last_up_bps);
        }
        if (!options.capture_png.has_value()) {
            host->start_tray(main_hwnd, std::move(tray_cbs), std::move(init_tray));
        }

        start_monitors();

        pool.post([this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            uint16_t port = 7897;
            bool auto_start = true;
            {
                std::lock_guard lk(mu);
                port = settings.mixed_port;
                auto_start = settings.auto_start_core;
            }
            if (!options.isolated && host->supports_system_proxy() &&
                !host->wait_for_local_port(port, std::chrono::milliseconds(15))) {
                host->clear_stale_system_proxy(port);
            }
            if (auto_start && host->target_platform() == TargetPlatform::Windows) {
                start_core_async(true);
            }
            if (options.enable_tun && !options.isolated) {
                toggle_tun(true);
            }
            if (options.post_update_from && !options.isolated) {
                std::error_code rm_ec;
                std::filesystem::remove_all(data_dir / "updates", rm_ec);
                {
                    std::lock_guard lk(mu);
                    if (!settings.skipped_update_version.empty() &&
                        (iequals(settings.skipped_update_version, engine::kAppVersion) ||
                         !is_newer_version(engine::kAppVersion, settings.skipped_update_version))) {
                        settings.skipped_update_version.clear();
                        persist_settings_locked(false);
                    }
                }
                show_toast(
                    is_zh() ? std::format("已更新至 v{}", engine::kAppVersion)
                            : std::format("Updated to v{}", engine::kAppVersion),
                    false,
                    4200);
            }
            if (options.deep_link) {
                handle_forwarded_args({*options.deep_link});
            }
        });
    }

    void stop_lan_qr_transfer() {
        lan_qr_seq.fetch_add(1, std::memory_order_acq_rel);
        std::unique_ptr<LanQrTransferServer> old_server;
        {
            std::lock_guard lk(mu);
            old_server = std::move(lan_qr_server);
            vm.lan_qr.active = false;
            vm.lan_qr.remaining_secs = 0;
        }
        if (old_server) old_server->stop();
        schedule_ui_sync();
    }

    void schedule_lan_qr_tick(std::uint64_t seq) {
        if (!bridge.post_to_ui || !bridge.schedule_ui_timer) return;
        bridge.post_to_ui([this, alive_tok = alive, seq]() {
            if (!alive_tok->load(std::memory_order_acquire) ||
                shutting_down.load(std::memory_order_acquire) ||
                lan_qr_seq.load(std::memory_order_acquire) != seq) {
                return;
            }
            bridge.schedule_ui_timer(1000u, [this, alive_tok, seq]() {
                if (!alive_tok->load(std::memory_order_acquire) ||
                    shutting_down.load(std::memory_order_acquire) ||
                    lan_qr_seq.load(std::memory_order_acquire) != seq) {
                    return;
                }
                bool keep_ticking = false;
                std::unique_ptr<LanQrTransferServer> to_stop;
                {
                    std::lock_guard lk(mu);
                    if (!lan_qr_server || vm.modal.kind != UiModalKind::LanQrTransfer) {
                        to_stop = std::move(lan_qr_server);
                        vm.lan_qr.active = false;
                        vm.lan_qr.remaining_secs = 0;
                    } else {
                        const bool done = lan_qr_server->consumed();
                        const int rem = lan_qr_server->remaining_secs();
                        vm.lan_qr.consumed = done;
                        vm.lan_qr.remaining_secs = rem;
                        if (done || rem <= 0) {
                            to_stop = std::move(lan_qr_server);
                            vm.lan_qr.active = false;
                        } else {
                            keep_ticking = true;
                        }
                    }
                }
                if (to_stop) to_stop->stop();
                schedule_ui_sync();
                if (keep_ticking) {
                    schedule_lan_qr_tick(seq);
                }
            });
        });
    }

    void start_lan_qr_transfer_async() {
        const std::uint64_t seq = lan_qr_seq.fetch_add(1, std::memory_order_acq_rel) + 1u;
        std::unique_ptr<LanQrTransferServer> prev_server;
        AppSettings st_copy;
        std::filesystem::path dir;
        {
            std::lock_guard lk(mu);
            prev_server = std::move(lan_qr_server);
            st_copy = settings;
            dir = data_dir;
            vm.lan_qr = UiLanQrState{};
            vm.modal = UiModalState{UiModalKind::LanQrTransfer};
        }
        if (prev_server) prev_server->stop();
        schedule_ui_sync();

        pool.post([this, alive_tok = alive, seq, st_copy = std::move(st_copy), dir = std::move(dir)]() {
            if (!alive_tok->load(std::memory_order_acquire) ||
                lan_qr_seq.load(std::memory_order_acquire) != seq) {
                return;
            }
            auto fail = [&](std::string msg) {
                if (lan_qr_seq.load(std::memory_order_acquire) == seq) {
                    {
                        std::lock_guard lk(mu);
                        vm.lan_qr.active = false;
                        vm.lan_qr.error_text = msg;
                    }
                    schedule_ui_sync();
                    show_toast(std::move(msg), true, 4500);
                }
            };

            auto zip = build_portable_sync_zip_bytes(dir, st_copy);
            if (!zip) { fail(zip.error()); return; }
            auto key = random_transfer_key();
            if (!key) { fail(key.error()); return; }
            auto encrypted = encrypt_aes256_gcm(*zip, *key);
            if (!encrypted) { fail(encrypted.error()); return; }

            auto server = std::make_unique<LanQrTransferServer>();
            if (auto started = server->start(std::move(*encrypted), *key); !started) {
                fail(started.error());
                return;
            }
            auto qr = encode_qr_matrix(server->uri());
            if (!qr) {
                server->stop();
                fail(qr.error());
                return;
            }

            if (!alive_tok->load(std::memory_order_acquire) ||
                shutting_down.load(std::memory_order_acquire) ||
                lan_qr_seq.load(std::memory_order_acquire) != seq) {
                server->stop();
                return;
            }

            bool attached = false;
            {
                std::lock_guard lk(mu);
                if (lan_qr_seq.load(std::memory_order_acquire) == seq &&
                    vm.modal.kind == UiModalKind::LanQrTransfer) {
                    vm.lan_qr.active = true;
                    vm.lan_qr.uri = std::string(server->uri());
                    vm.lan_qr.host_label = std::string(server->host_label());
                    vm.lan_qr.remaining_secs = server->remaining_secs();
                    vm.lan_qr.qr_size = qr->size;
                    vm.lan_qr.qr_modules = std::move(qr->modules);
                    vm.lan_qr.consumed = false;
                    vm.lan_qr.error_text.clear();
                    lan_qr_server = std::move(server);
                    attached = true;
                }
            }
            if (!attached) {
                server->stop();
                return;
            }
            schedule_ui_sync();
            schedule_lan_qr_tick(seq);
        });
    }

    void import_lan_qr_zip_bytes_async(std::vector<std::uint8_t> zip_bytes) {
        if (zip_bytes.empty()) {
            show_toast(std::string(tr("同步数据为空", "Sync payload is empty")), true);
            return;
        }
        pool.post([this, alive_tok = alive, zip_bytes = std::move(zip_bytes)]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            AppSettings st_copy;
            std::filesystem::path dir;
            std::optional<std::filesystem::path> exe;
            bool was_running = false;
            {
                std::lock_guard lk(mu);
                st_copy = settings;
                dir = data_dir;
                exe = core_exe;
                was_running = vm.core_running;
            }
            auto applied = apply_sync_zip_bytes(dir, zip_bytes, st_copy, exe);
            if (!applied) {
                show_toast(applied.error(), true, 4500);
                return;
            }
            bool has_profiles = false;
            {
                std::lock_guard lk(mu);
                settings = std::move(*applied);
                set_ui_lang(settings.language);
                ProfileStore store(dir);
                if (auto list = store.list()) profiles = std::move(*list);
                if (settings.active_profile_id) {
                    const bool exists = std::any_of(profiles.begin(), profiles.end(), [&](const ProfileEntry& p) {
                        return p.id == *settings.active_profile_id;
                    });
                    if (!exists) settings.active_profile_id.reset();
                }
                if (!settings.active_profile_id && !profiles.empty()) {
                    settings.active_profile_id = profiles.front().id;
                }
                has_profiles = !profiles.empty();
                refresh_active_yaml_cache_locked();
                refresh_sync_snapshots_locked();
                persist_settings_locked(false);
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            if (was_running) {
                hot_reload_core_async(true, true);
            } else if (has_profiles) {
                start_core_async(true);
            }
            show_toast(std::string(tr("已通过局域网扫码导入配置", "Imported config via LAN QR transfer")), false);
        });
    }

    void shutdown() {
        if (shutting_down.exchange(true, std::memory_order_acq_rel)) return;
        alive->store(false, std::memory_order_release);
        update_cancel.store(true, std::memory_order_release);
        lan_qr_seq.fetch_add(1, std::memory_order_acq_rel);
        {
            std::unique_ptr<LanQrTransferServer> old_server;
            {
                std::lock_guard lk(mu);
                old_server = std::move(lan_qr_server);
            }
            if (old_server) old_server->stop();
        }

        monitors.stop();
        stop_ws_streams();
        pool.stop();
        host->stop_tray();

        if (!options.isolated) {
            (void)traffic_stats.save_if_dirty(data_dir / "traffic_stats.json");
            uint16_t port = 7897;
            {
                std::lock_guard lk(mu);
                port = settings.mixed_port;
            }
            if (host->is_system_proxy_active()) {
                (void)host->disable_system_proxy(port);
            }
            (void)clear_runtime_state(data_dir);
            if (using_tun_service) {
                host->stop_core_via_tun_service();
                using_tun_service = false;
                kernel.clear_running_info();
            }
        }
        kernel.stop();
        std::optional<std::filesystem::path> exit_installer;
        {
            std::lock_guard lk(mu);
            kernel_state = kernel_state::Stopped{};
            exit_installer = pending_update_on_exit_installer;
            pending_update_on_exit_installer.reset();
        }

        if (!options.isolated && !live_update_triggered.load(std::memory_order_acquire) &&
            exit_installer && !exit_installer->empty()) {
            host->launch_installer_on_exit(*exit_installer);
        }

        if (options.isolated && !data_dir.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(data_dir, ec);
        }
    }

    WorkbenchCallbacks make_callbacks() {
        WorkbenchCallbacks cbs;

        // Shell & Window
        cbs.on_select_tab = [this](UiTab tab) {
            bool run_diag = false;
            {
                std::lock_guard lk(mu);
                run_diag = navigate_to_tab_locked(tab, true);
            }
            schedule_ui_sync();
            if (run_diag) run_diagnostics_async();
        };

        cbs.on_nav_back = [this]() {
            bool run_diag = false;
            {
                std::lock_guard lk(mu);
                if (tab_history_idx == 0 || tab_history.empty()) return;
                --tab_history_idx;
                run_diag = navigate_to_tab_locked(tab_history[tab_history_idx], false);
            }
            schedule_ui_sync();
            if (run_diag) run_diagnostics_async();
        };

        cbs.on_nav_forward = [this]() {
            bool run_diag = false;
            {
                std::lock_guard lk(mu);
                if (tab_history_idx + 1 >= tab_history.size()) return;
                ++tab_history_idx;
                run_diag = navigate_to_tab_locked(tab_history[tab_history_idx], false);
            }
            schedule_ui_sync();
            if (run_diag) run_diagnostics_async();
        };

        cbs.on_cycle_sidebar = [this]() {
            {
                std::lock_guard lk(mu);
                const auto next = (vm.sidebar_mode == SidebarMode::Expanded)
                                      ? SidebarMode::Rail
                                      : SidebarMode::Expanded;
                vm.sidebar_mode = next;
                settings.sidebar_mode = next;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_toggle_light_dark = [this]() {
            std::string preset;
            AppearanceMode mode = AppearanceMode::Light;
            {
                std::lock_guard lk(mu);
                const std::string cur = effective_theme_preset_locked();
                const bool want_dark = is_light_preset_name(cur);
                mode = want_dark ? AppearanceMode::Dark : AppearanceMode::Light;
                settings.appearance_mode = mode;
                settings.theme_preset = resolve_preset_for_darkness(settings.theme_preset, want_dark);
                preset = settings.theme_preset;
                vm.settings.theme_preset = preset;
                vm.settings.appearance_mode = mode;
                persist_settings_locked(false);
            }
            if (bridge.apply_theme) bridge.apply_theme(preset, mode);
            schedule_ui_sync();
        };

        cbs.on_close_requested = [this]() {
            bool hide = false;
            {
                std::lock_guard lk(mu);
                hide = settings.close_to_tray && !quitting.load(std::memory_order_acquire) &&
                       !options.capture_png.has_value();
            }
            if (hide) {
                if (bridge.hide_window) bridge.hide_window();
            } else {
                quitting.store(true, std::memory_order_release);
                shutdown();
                if (bridge.quit_app) bridge.quit_app();
            }
        };

        cbs.on_copy_proxy_env = [this](std::string_view shell) {
            uint16_t port = 7897;
            {
                std::lock_guard lk(mu);
                port = settings.mixed_port;
            }
            std::string cmd;
            if (shell == "bash") {
                cmd = std::format(
                    "export http_proxy=http://127.0.0.1:{0} https_proxy=http://127.0.0.1:{0} all_proxy=socks5://127.0.0.1:{0}",
                    port);
            } else if (shell == "cmd") {
                cmd = std::format(
                    "set http_proxy=http://127.0.0.1:{0} & set https_proxy=http://127.0.0.1:{0}",
                    port);
            } else {
                cmd = std::format(
                    "$env:http_proxy=\"http://127.0.0.1:{0}\"; $env:https_proxy=\"http://127.0.0.1:{0}\"; $env:all_proxy=\"socks5://127.0.0.1:{0}\"",
                    port);
            }
            if (bridge.set_clipboard_text) bridge.set_clipboard_text(cmd);
            show_toast(std::string(tr("已复制代理环境变量", "Copied proxy env command")), false);
        };

        // OOBE First-Run Initialization (3 scenes: 0, 1, 2)
        cbs.on_set_onboarding_step = [this](std::uint8_t step) {
            {
                std::lock_guard lk(mu);
                onboarding_step = std::min<std::uint8_t>(step, 2u);
                vm.onboarding_step = onboarding_step;
            }
            schedule_ui_sync();
        };

        cbs.on_onboarding_skip_step = [this]() {
            bool done = false;
            {
                std::lock_guard lk(mu);
                if (onboarding_step < 2u) {
                    ++onboarding_step;
                    vm.onboarding_step = onboarding_step;
                } else {
                    done = true;
                }
            }
            if (done) finish_onboarding();
            else schedule_ui_sync();
        };

        cbs.on_onboarding_next_or_finish = [this]() {
            bool should_auto_import_ext = false;
            bool done = false;
            {
                std::lock_guard lk(mu);
                if (onboarding_step == 1u) {
                    should_auto_import_ext = std::any_of(
                        vm.external_profiles.begin(),
                        vm.external_profiles.end(),
                        [](const UiExternalProfileItem& row) { return row.selected && !row.already_exists; });
                }
                if (onboarding_step < 2u) {
                    ++onboarding_step;
                    vm.onboarding_step = onboarding_step;
                } else {
                    done = true;
                }
            }
            if (should_auto_import_ext) {
                (void)import_selected_external_profiles_async(true);
            }
            if (done) finish_onboarding();
            else schedule_ui_sync();
        };

        cbs.on_skip_onboarding_all = [this]() { finish_onboarding(); };

        cbs.on_reopen_onboarding = [this]() {
            {
                std::lock_guard lk(mu);
                settings.onboarding_completed = false;
                onboarding_step = 0;
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
        };

        // Core & Proxy Control
        cbs.on_start_core = [this]() { start_core_async(true); };
        cbs.on_stop_core = [this]() { stop_core_async(); };
        cbs.on_toggle_vpn_core = [this]() { toggle_vpn_core(); };
        cbs.on_toggle_system_proxy = [this](bool on) { toggle_system_proxy(on); };
        cbs.on_toggle_tun = [this](bool on) { toggle_tun(on); };
        cbs.on_set_proxy_mode = [this](ProxyMode m) { set_proxy_mode(m); };

        cbs.on_refresh_exit_ip = [this]() { refresh_exit_ip_async(); };
        cbs.on_refresh_proxies = [this]() { refresh_proxies_async(); };

        cbs.on_refresh_active_profile = [this]() {
            std::optional<std::string> id;
            {
                std::lock_guard lk(mu);
                id = settings.active_profile_id;
            }
            if (id) update_profile_async(*id, false);
        };

        cbs.on_switch_healthy_backup = [this]() {
            std::optional<std::string> backup_id;
            std::string backup_name;
            {
                std::lock_guard lk(mu);
                backup_id = select_healthy_backup_profile_id(
                    profiles, settings.active_profile_id.value_or(""));
                if (backup_id) {
                    for (const auto& p : profiles) {
                        if (p.id == *backup_id) {
                            backup_name = p.name;
                            break;
                        }
                    }
                }
            }
            if (!backup_id) {
                show_toast(std::string(tr("暂无可用健康备用订阅", "No healthy backup profile available")), true);
                return;
            }
            activate_profile_with_canary(*backup_id, false);
            show_toast(std::format("{}{}", tr("已切换至备用订阅：", "Switched to backup: "), backup_name), false);
        };

        // Nodes & Policy Groups
        cbs.on_select_group = [this](std::string group) {
            {
                std::lock_guard lk(mu);
                vm.selected_group = std::move(group);
                rebuild_groups_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_select_node = [this](std::string group, std::string node) { select_node(group, node); };

        cbs.on_clear_fixed_node = [this](std::string group) {
            pool.post([this, alive_tok = alive, group = std::move(group)]() {
                if (!alive_tok->load(std::memory_order_acquire) || !kernel.is_running()) return;
                if (auto r = kernel.clear_fixed_proxy(group); !r) {
                    show_toast(r.error(), true);
                    return;
                }
                if (auto snap = kernel.query_proxies()) {
                    std::lock_guard lk(mu);
                    proxies_snap = std::move(*snap);
                    apply_cached_delays_locked(proxies_snap);
                    rebuild_groups_locked();
                }
                schedule_ui_sync();
                show_toast(std::string(tr("已恢复自动选优", "Auto selection restored")), false);
            });
        };

        cbs.on_set_region_filter = [this](std::string rc) {
            {
                std::lock_guard lk(mu);
                vm.region_filter = std::move(rc);
            }
            schedule_ui_sync();
        };

        cbs.on_cycle_sort_mode = [this]() {
            {
                std::lock_guard lk(mu);
                vm.sort_mode = static_cast<SortMode>((static_cast<std::uint8_t>(vm.sort_mode) + 1u) % 3u);
            }
            schedule_ui_sync();
        };

        cbs.on_toggle_hide_timeout = [this](bool hide) {
            {
                std::lock_guard lk(mu);
                settings.hide_unavailable_nodes = hide;
                vm.hide_timeout_nodes = hide;
                vm.settings.hide_timeout_nodes = hide;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_test_group_latency = [this](std::string group) {
            test_group_latency_async(group);
        };

        cbs.on_test_single_node = [this](std::string node) {
            if (node.empty()) return;
            {
                std::lock_guard lk(mu);
                if (std::find(vm.testing_nodes.begin(), vm.testing_nodes.end(), node) == vm.testing_nodes.end()) {
                    vm.testing_nodes.push_back(node);
                }
            }
            schedule_ui_sync();

            pool.post([this, alive_tok = alive, node]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                if (!kernel.is_running()) {
                    {
                        std::lock_guard lk(mu);
                        std::erase(vm.testing_nodes, node);
                    }
                    schedule_ui_sync();
                    return;
                }
                std::string url;
                uint32_t timeout = 3500;
                {
                    std::lock_guard lk(mu);
                    url = settings.latency_test_url;
                    timeout = std::min<std::uint32_t>(settings.latency_timeout_ms, 3500u);
                }
                auto res = kernel.test_node_delay(node, url, timeout);
                {
                    std::lock_guard lk(mu);
                    std::erase(vm.testing_nodes, node);
                    record_node_delay_locked(node, res ? std::optional<std::uint32_t>(*res) : std::nullopt);
                    if (auto it = proxies_snap.nodes.find(node); it != proxies_snap.nodes.end()) {
                        it->second.delay_ms = res ? *res : 0u;
                    }
                    rebuild_groups_locked();
                }
                schedule_ui_sync();
            });
        };

        cbs.on_test_active_view = [this]() {
            std::string selected_group;
            std::vector<std::string> filtered_nodes;
            bool unfiltered = false;
            {
                std::lock_guard lk(mu);
                selected_group = vm.selected_group;
                unfiltered = vm.region_filter.empty() && trim_sv(vm.nodes_search).empty();
                if (!unfiltered) {
                    const std::string query = trim_copy(vm.nodes_search);
                    for (const auto& g : vm.groups) {
                        if (g.name != selected_group) continue;
                        for (const auto& card : g.nodes) {
                            if (vm.hide_timeout_nodes && card.delay_ms < 0) continue;
                            if (!vm.region_filter.empty() && !iequals(card.region_code, vm.region_filter)) {
                                continue;
                            }
                            if (!query.empty() &&
                                !icontains(card.name, query) &&
                                !icontains(card.display_name, query) &&
                                !icontains(card.region_code, query) &&
                                !icontains(card.protocol, query)) {
                                continue;
                            }
                            filtered_nodes.push_back(card.name);
                        }
                        break;
                    }
                }
            }

            if (unfiltered) {
                test_group_latency_async(selected_group);
                return;
            }
            if (filtered_nodes.empty()) return;

            const std::uint64_t my_gen = speedtest_gen.fetch_add(1, std::memory_order_acq_rel) + 1u;
            {
                std::lock_guard lk(mu);
                vm.testing_nodes.clear();
                vm.speedtest_running = true;
                vm.speedtest_group = selected_group;
                vm.speedtest_total = static_cast<std::uint32_t>(filtered_nodes.size());
                vm.speedtest_completed = 0u;
                for (const auto& n : filtered_nodes) {
                    if (std::find(vm.testing_nodes.begin(), vm.testing_nodes.end(), n) == vm.testing_nodes.end()) {
                        vm.testing_nodes.push_back(n);
                    }
                }
            }
            schedule_ui_sync();

            pool.post([this, alive_tok = alive, my_gen, targets = std::move(filtered_nodes)]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                if (speedtest_gen.load(std::memory_order_acquire) != my_gen) return;
                std::string url;
                uint32_t timeout = 3500;
                {
                    std::lock_guard lk(mu);
                    url = settings.latency_test_url;
                    timeout = std::min<std::uint32_t>(settings.latency_timeout_ms, 3500u);
                }

                std::atomic<std::size_t> next_idx{0};
                const std::size_t workers = std::min<std::size_t>(16u, targets.size());
                {
                    std::vector<std::jthread> threads;
                    threads.reserve(workers);
                    for (std::size_t w = 0; w < workers; ++w) {
                        threads.emplace_back([&, this]() {
                            while (alive_tok->load(std::memory_order_acquire) &&
                                   speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                                const std::size_t i = next_idx.fetch_add(1, std::memory_order_relaxed);
                                if (i >= targets.size()) break;
                                const std::string& node_name = targets[i];
                                std::expected<uint32_t, std::string> res =
                                    kernel.test_node_delay(node_name, url, timeout);
                                {
                                    std::lock_guard lk(mu);
                                    record_node_delay_locked(
                                        node_name, res ? std::optional<std::uint32_t>(*res) : std::nullopt);
                                    if (auto it = proxies_snap.nodes.find(node_name);
                                        it != proxies_snap.nodes.end()) {
                                        it->second.delay_ms = res ? *res : 0u;
                                    }
                                    if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                                        std::erase(vm.testing_nodes, node_name);
                                        if (vm.speedtest_completed < vm.speedtest_total) {
                                            ++vm.speedtest_completed;
                                        }
                                    }
                                    rebuild_groups_locked();
                                }
                                schedule_ui_sync();
                            }
                        });
                    }
                }

                {
                    std::lock_guard lk(mu);
                    if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                        for (const auto& n : targets) {
                            std::erase(vm.testing_nodes, n);
                        }
                        vm.speedtest_running = false;
                        vm.speedtest_completed = vm.speedtest_total;
                    }
                }
                schedule_ui_sync();
            });
        };

        cbs.on_test_all_groups = [this]() {
            const std::uint64_t my_gen = speedtest_gen.fetch_add(1, std::memory_order_acq_rel) + 1u;
            std::vector<std::string> unique_leaf_nodes;
            {
                std::lock_guard lk(mu);
                vm.testing_nodes.clear();
                ankerl::unordered_dense::set<std::string> group_name_set;
                for (const auto& g : proxies_snap.groups) {
                    group_name_set.insert(g.name);
                }
                ankerl::unordered_dense::set<std::string> seen;
                for (const auto& g : vm.groups) {
                    for (const auto& n : g.nodes) {
                        if (n.name == "DIRECT" || n.name == "REJECT" || n.name == "REJECT-DROP" ||
                            n.name.starts_with("__cclash_") || group_name_set.contains(n.name)) {
                            continue;
                        }
                        if (seen.insert(n.name).second) {
                            unique_leaf_nodes.push_back(n.name);
                            vm.testing_nodes.push_back(n.name);
                        }
                    }
                }
                vm.speedtest_running = !unique_leaf_nodes.empty();
                vm.speedtest_group.clear();
                vm.speedtest_total = static_cast<std::uint32_t>(unique_leaf_nodes.size());
                vm.speedtest_completed = 0u;
            }
            schedule_ui_sync();
            if (unique_leaf_nodes.empty()) return;

            pool.post([this, alive_tok = alive, my_gen, targets = std::move(unique_leaf_nodes)]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                if (speedtest_gen.load(std::memory_order_acquire) != my_gen) return;
                if (!kernel.is_running()) {
                    {
                        std::lock_guard lk(mu);
                        if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                            for (const auto& m : targets) std::erase(vm.testing_nodes, m);
                            vm.speedtest_running = false;
                            vm.speedtest_total = 0u;
                            vm.speedtest_completed = 0u;
                        }
                    }
                    schedule_ui_sync();
                    return;
                }
                std::string url;
                uint32_t timeout = 3500;
                {
                    std::lock_guard lk(mu);
                    url = settings.latency_test_url;
                    timeout = std::min<std::uint32_t>(settings.latency_timeout_ms, 3500u);
                }

                // Probe every unique leaf node strictly ONCE across up to 16 workers.
                std::atomic<std::size_t> next_idx{0};
                ankerl::unordered_dense::map<std::string, std::uint32_t> live_delays;
                std::mutex live_mu;
                const std::size_t workers = std::min<std::size_t>(16u, targets.size());
                {
                    std::vector<std::jthread> threads;
                    threads.reserve(workers);
                    for (std::size_t w = 0; w < workers; ++w) {
                        threads.emplace_back([&, this]() {
                            while (alive_tok->load(std::memory_order_acquire) &&
                                   speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                                const std::size_t i = next_idx.fetch_add(1, std::memory_order_relaxed);
                                if (i >= targets.size()) break;
                                const std::string& node_name = targets[i];
                                auto res = kernel.test_node_delay(node_name, url, timeout);
                                if (res) {
                                    std::lock_guard dlk(live_mu);
                                    live_delays.insert_or_assign(node_name, *res);
                                }
                                {
                                    std::lock_guard lk(mu);
                                    record_node_delay_locked(
                                        node_name, res ? std::optional<std::uint32_t>(*res) : std::nullopt);
                                    if (auto it = proxies_snap.nodes.find(node_name);
                                        it != proxies_snap.nodes.end()) {
                                        it->second.delay_ms = res ? *res : 0u;
                                    }
                                    if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                                        std::erase(vm.testing_nodes, node_name);
                                        if (vm.speedtest_completed < vm.speedtest_total) {
                                            ++vm.speedtest_completed;
                                        }
                                    }
                                    rebuild_groups_locked();
                                }
                                schedule_ui_sync();
                            }
                        });
                    }
                }

                if (alive_tok->load(std::memory_order_acquire) &&
                    speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                    // Promote best/first live node for unpinned Fallback / URLTest groups using our measured map.
                    std::vector<std::pair<std::string, std::string>> promotions;
                    {
                        std::lock_guard lk(mu);
                        for (const auto& g : proxies_snap.groups) {
                            if (!g.fixed.empty()) continue;
                            if (g.group_type.kind != ProxyGroupTypeKind::Fallback &&
                                g.group_type.kind != ProxyGroupTypeKind::UrlTest) {
                                continue;
                            }
                            std::string best_node;
                            std::uint32_t best_ms = std::numeric_limits<std::uint32_t>::max();
                            for (const auto& member : g.all) {
                                auto it = live_delays.find(member);
                                if (it == live_delays.end() || it->second == 0u) continue;
                                if (g.group_type.kind == ProxyGroupTypeKind::Fallback) {
                                    best_node = member;
                                    break;
                                }
                                if (it->second < best_ms) {
                                    best_ms = it->second;
                                    best_node = member;
                                }
                            }
                            if (!best_node.empty() && best_node != g.now) {
                                promotions.emplace_back(g.name, std::move(best_node));
                            }
                        }
                    }
                    for (const auto& [gname, node] : promotions) {
                        (void)kernel.promote_auto_selection(gname, node);
                    }
                }

                auto fresh_snap = kernel.query_proxies();
                {
                    std::lock_guard lk(mu);
                    if (fresh_snap) {
                        proxies_snap = std::move(*fresh_snap);
                    }
                    apply_cached_delays_locked(proxies_snap);
                    if (speedtest_gen.load(std::memory_order_acquire) == my_gen) {
                        for (const auto& m : targets) std::erase(vm.testing_nodes, m);
                        vm.speedtest_running = false;
                        vm.speedtest_completed = vm.speedtest_total;
                    }
                    rebuild_groups_locked();
                }
                schedule_ui_sync();
            });
        };

        cbs.on_nodes_search_changed = [this](std::string q) {
            {
                std::lock_guard lk(mu);
                vm.nodes_search = std::move(q);
            }
            schedule_ui_sync();
        };

        // Profiles & Explicit-Consent External Clash Importer
        cbs.on_import_profile = [this](std::string url, std::string name) {
            if (!trim_sv(url).empty()) import_profile_async(url, name);
        };

        cbs.on_import_local_file = [this]() {
            if (!bridge.open_file_dialog) return;
            auto paths = bridge.open_file_dialog(
                tr("选择 Clash YAML 配置文件", "Select Clash YAML Profile"),
                "YAML (*.yaml;*.yml)",
                "*.yaml;*.yml");
            if (paths.empty()) return;
            std::filesystem::path src = cbase::path_from_utf8(paths.front());
            pool.post([this, alive_tok = alive, src]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                AppSettings st_copy;
                std::filesystem::path dir;
                std::optional<std::filesystem::path> exe;
                {
                    std::lock_guard lk(mu);
                    st_copy = settings;
                    dir = data_dir;
                    exe = core_exe;
                }
                ProfileStore store(dir);
                auto res = import_local_yaml_profile(store, src, std::nullopt, exe, st_copy);
                if (!res) {
                    show_toast(res.error(), true, 4500);
                    return;
                }
                bool need_restart = false;
                bool complete_onboarding = false;
                {
                    std::lock_guard lk(mu);
                    if (auto list = store.list()) profiles = std::move(*list);
                    onboarding_imported_name = res->name;
                    complete_onboarding = !settings.onboarding_completed;
                    const bool active_exists =
                        settings.active_profile_id &&
                        std::any_of(profiles.begin(), profiles.end(), [&](const ProfileEntry& p) {
                            return p.id == *settings.active_profile_id;
                        });
                    if (!active_exists || profiles.size() == 1) {
                        settings.active_profile_id = res->id;
                        need_restart = true;
                    }
                    refresh_active_yaml_cache_locked();
                    persist_settings_locked();
                    rebuild_vm_static_locked();
                }
                if (complete_onboarding) {
                    finish_onboarding();
                } else {
                    schedule_ui_sync();
                }
                show_toast(std::format("{}{}", tr("已导入本地配置：", "Imported local profile: "), res->name), false);
                if (need_restart) start_core_async(true);
            });
        };

        cbs.on_set_import_tab = [this](std::uint8_t tab) {
            {
                std::lock_guard lk(mu);
                vm.import_tab = tab;
            }
            schedule_ui_sync();
        };

        cbs.on_consent_scan_external_clash = [this]() {
            std::vector<ProfileEntry> existing;
            {
                std::lock_guard lk(mu);
                vm.external_scan_consented = true;
                vm.external_scan_busy = true;
                existing = profiles;
            }
            schedule_ui_sync();

            pool.post([this, alive_tok = alive, existing = std::move(existing)]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                auto found = scan_default_external_clash_clients(existing);
                {
                    std::lock_guard lk(mu);
                    discovered_external_cache = std::move(found);
                    project_external_profiles_locked();
                    vm.external_scan_busy = false;
                }
                schedule_ui_sync();
            });
        };

        cbs.on_pick_external_clash_dir = [this]() {
            if (!bridge.open_directory_dialog) {
                show_toast(std::string(tr("当前环境不支持目录选择器", "Directory picker is unavailable")), true);
                return;
            }
            auto chosen = bridge.open_directory_dialog(
                tr("选择 Clash 配置目录", "Select Clash Config Folder"));
            if (!chosen || trim_sv(*chosen).empty()) return;

            std::vector<ProfileEntry> existing;
            {
                std::lock_guard lk(mu);
                vm.external_scan_consented = true;
                vm.external_scan_busy = true;
                existing = profiles;
            }
            schedule_ui_sync();

            const std::filesystem::path dir = cbase::path_from_utf8(*chosen);
            pool.post([this, alive_tok = alive, dir, existing = std::move(existing)]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                auto found = scan_external_clash_directory(dir, existing);
                {
                    std::lock_guard lk(mu);
                    discovered_external_cache = std::move(found);
                    project_external_profiles_locked();
                    vm.external_scan_busy = false;
                }
                schedule_ui_sync();
            });
        };

        cbs.on_toggle_external_profile_select = [this](std::string id, bool selected) {
            {
                std::lock_guard lk(mu);
                for (auto& row : vm.external_profiles) {
                    if (row.id == id && !row.already_exists) {
                        row.selected = selected;
                        break;
                    }
                }
            }
            schedule_ui_sync();
        };

        cbs.on_confirm_import_external_profiles = [this]() {
            (void)import_selected_external_profiles_async(false);
        };

        cbs.on_edit_profile = [this](std::string id, std::string url, std::string name) {
            monitors.reset_failover_history();
            pool.post([this, alive_tok = alive, id, url, name]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                std::filesystem::path dir;
                std::string prev_url;
                bool was_url_dead = false;
                {
                    std::lock_guard lk(mu);
                    dir = data_dir;
                    for (const auto& p : profiles) {
                        if (p.id == id) {
                            prev_url = p.url.value_or("");
                            was_url_dead = p.health.is_url_dead();
                            break;
                        }
                    }
                }
                const std::string trimmed_url = trim_copy(url);
                ProfileStore store(dir);
                auto res = store.update_profile_meta(
                    id, name, trimmed_url.empty() ? std::nullopt : std::optional<std::string>(trimmed_url), 24);
                if (!res) {
                    show_toast(res.error(), true);
                    return;
                }
                bool notify_dav = false;
                {
                    std::lock_guard lk(mu);
                    profiles = std::move(*res);
                    notify_dav = settings.webdav.enabled && settings.webdav.auto_sync;
                    rebuild_vm_static_locked();
                }
                if (notify_dav) {
                    monitors.notify_config_mutated();
                }
                schedule_ui_sync();

                if (!trimmed_url.empty() && (trimmed_url != prev_url || was_url_dead)) {
                    update_profile_async(id, false);
                }
            });
        };

        cbs.on_activate_profile = [this](std::string id) {
            activate_profile_with_canary(id, false);
        };

        cbs.on_update_profile = [this](std::string id) { update_profile_async(id, false); };

        cbs.on_update_all_profiles = [this]() {
            std::vector<std::string> ids;
            {
                std::lock_guard lk(mu);
                if (vm.refreshing_all_profiles) return;
                for (const auto& p : profiles) {
                    if (p.url && !p.url->empty()) {
                        ids.push_back(p.id);
                        if (std::find(vm.refreshing_profile_ids.begin(), vm.refreshing_profile_ids.end(), p.id) ==
                            vm.refreshing_profile_ids.end()) {
                            vm.refreshing_profile_ids.push_back(p.id);
                        }
                    }
                }
                if (ids.empty()) return;
                vm.refreshing_all_profiles = true;
                if (settings.active_profile_id &&
                    std::find(ids.begin(), ids.end(), *settings.active_profile_id) != ids.end()) {
                    vm.refreshing_profile = true;
                }
            }
            schedule_ui_sync();
            pool.post([this, alive_tok = alive, ids = std::move(ids)]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                std::optional<std::string> active_id;
                AppSettings st_copy;
                std::filesystem::path dir;
                std::optional<std::filesystem::path> exe;
                {
                    std::lock_guard lk(mu);
                    st_copy = settings;
                    dir = data_dir;
                    exe = core_exe;
                    active_id = settings.active_profile_id;
                }
                ProfileStore store(dir);
                size_t ok_n = 0;
                bool active_updated = false;
                for (const auto& id : ids) {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    if (auto r = update_remote_profile(store, id, exe, st_copy)) {
                        ++ok_n;
                        if (active_id && *active_id == id) active_updated = true;
                    }
                    {
                        std::lock_guard lk(mu);
                        std::erase(vm.refreshing_profile_ids, id);
                        if (active_id && *active_id == id) vm.refreshing_profile = false;
                    }
                    schedule_ui_sync();
                }
                {
                    std::lock_guard lk(mu);
                    vm.refreshing_all_profiles = false;
                    vm.refreshing_profile = false;
                    for (const auto& id : ids) std::erase(vm.refreshing_profile_ids, id);
                    if (auto list = store.list()) profiles = std::move(*list);
                    if (active_updated) refresh_active_yaml_cache_locked();
                    rebuild_vm_static_locked();
                }
                schedule_ui_sync();
                show_toast(std::format("{}{}/{}", tr("已更新订阅：", "Updated profiles: "), ok_n, ids.size()), false);
                if (active_updated) hot_reload_core_async(true, st_copy.preflight_canary_enabled);
            });
        };

        cbs.on_delete_profile = [this](std::string id) {
            bool reload = false;
            std::optional<std::string> err;
            {
                std::lock_guard lk(mu);
                ProfileStore store(data_dir);
                if (auto r = store.delete_profile(id); !r) {
                    err = r.error();
                } else {
                    if (auto list = store.list()) profiles = std::move(*list);
                    if (settings.active_profile_id && *settings.active_profile_id == id) {
                        settings.active_profile_id =
                            profiles.empty() ? std::nullopt : std::optional<std::string>(profiles.front().id);
                        reload = true;
                    }
                    if (profiles.empty()) {
                        proxies_snap = ProxiesSnapshot{};
                        vm.groups.clear();
                        vm.exit_node_name.clear();
                        vm.exit_region_code = "--";
                        vm.exit_delay_ms = 0;
                    }
                    refresh_active_yaml_cache_locked();
                    persist_settings_locked();
                    rebuild_vm_static_locked();
                }
            }
            if (err) {
                show_toast(*err, true);
                return;
            }
            schedule_ui_sync();
            if (reload) hot_reload_core_async(false, false);
        };

        cbs.on_reorder_profile = [this](std::string id, int delta) {
            {
                std::lock_guard lk(mu);
                std::size_t idx = profiles.size();
                for (std::size_t i = 0; i < profiles.size(); ++i) {
                    if (profiles[i].id == id) { idx = i; break; }
                }
                if (idx >= profiles.size()) return;
                const int target = static_cast<int>(idx) + delta;
                if (target < 0 || target >= static_cast<int>(profiles.size())) return;
                ProfileStore store(data_dir);
                if (auto r = store.reorder(idx, static_cast<std::size_t>(target))) {
                    profiles = std::move(*r);
                    rebuild_vm_static_locked();
                }
            }
            schedule_ui_sync();
        };

        cbs.on_export_profile_yaml = [this](std::string id) {
            if (!bridge.save_file_dialog) return;
            std::string yaml;
            std::string default_name = "profile.yaml";
            std::optional<std::string> err;
            {
                std::lock_guard lk(mu);
                ProfileStore store(data_dir);
                auto y = store.read_yaml(id);
                if (!y) {
                    err = y.error();
                } else {
                    yaml = std::move(*y);
                    for (const auto& p : profiles) {
                        if (p.id == id && !p.name.empty()) {
                            default_name = p.name + ".yaml";
                            break;
                        }
                    }
                }
            }
            if (err) {
                show_toast(*err, true);
                return;
            }
            auto dest = bridge.save_file_dialog(
                tr("导出 YAML 配置", "Export YAML Profile"),
                default_name, "yaml", "YAML (*.yaml)", "*.yaml");
            if (!dest) return;
            if (auto w = cbase::write_text_file_atomic(cbase::path_from_utf8(*dest), yaml); !w) {
                show_toast(w.error(), true);
                return;
            }
            show_toast(std::string(tr("已导出 YAML", "Exported YAML")), false);
        };

        cbs.on_set_profiles_grid_view = [this](bool grid) {
            {
                std::lock_guard lk(mu);
                settings.profiles_grid_view = grid;
                vm.profiles_grid_view = grid;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_set_multi_sub_enabled = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.multi_sub_fusion_enabled = enabled;
                vm.multi_sub_enabled = enabled;
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false, true);
        };

        cbs.on_set_profile_fusion_role = [this](std::string id, SubscriptionFusionRole role) {
            bool reload = false;
            {
                std::lock_guard lk(mu);
                ProfileStore store(data_dir);
                if (auto r = store.set_fusion_role(id, role)) {
                    profiles = std::move(*r);
                    reload = settings.multi_sub_fusion_enabled;
                    if (settings.webdav.enabled && settings.webdav.auto_sync) {
                        monitors.notify_config_mutated();
                    }
                    rebuild_vm_static_locked();
                }
            }
            schedule_ui_sync();
            if (reload) hot_reload_core_async(false, true);
        };

        // Connections
        cbs.on_connections_search_changed = [this](std::string q) {
            {
                std::lock_guard lk(mu);
                vm.connections_search = std::move(q);
            }
            schedule_ui_sync();
        };

        cbs.on_toggle_connections_paused = [this](bool paused) {
            {
                std::lock_guard lk(mu);
                vm.connections_paused = paused;
            }
            schedule_ui_sync();
        };

        cbs.on_close_all_connections = [this]() {
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                if (kernel.is_running()) (void)kernel.close_all_connections();
            });
        };

        cbs.on_select_connection = [this](std::string id) {
            {
                std::lock_guard lk(mu);
                vm.selected_connection_id = std::move(id);
            }
            schedule_ui_sync();
        };

        cbs.on_close_connection = [this](std::string id) {
            pool.post([this, alive_tok = alive, id]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                if (kernel.is_running()) (void)kernel.close_connection(id);
            });
        };

        cbs.on_test_route = [this](std::string query) {
            const auto t0 = std::chrono::steady_clock::now();
            {
                std::lock_guard lk(mu);
                const std::string trimmed = trim_copy(query);
                if (trimmed.empty()) {
                    vm.route_test = UiRouteTestResult{};
                } else {
                    const std::string clean_host = strip_host_port_and_brackets(trimmed);
                    std::array<uint8_t, 4> ipv4_octets{};
                    const bool is_ipv4 = parse_ipv4(clean_host, ipv4_octets);
                    const bool loc_zh = settings.localize_terms && is_zh();

                    bool matched = false;
                    std::string m_type;
                    std::string m_payload;
                    std::string m_policy;

                    if (settings.custom_rules_enabled) {
                        for (const auto& r : settings.custom_rules) {
                            if (!r.enabled) continue;
                            if (match_route_rule(r.rule_type, r.payload, trimmed, clean_host, is_ipv4, ipv4_octets)) {
                                m_type = r.rule_type;
                                m_payload = r.payload;
                                m_policy = r.policy;
                                matched = true;
                                break;
                            }
                        }
                    }

                    if (!matched && settings.builtin_rules_enabled) {
                        const auto metas = builtin_rule_packs();
                        const auto normalized = normalize_rule_pack_configs(settings.rule_packs);
                        std::vector<std::size_t> order(metas.size());
                        for (std::size_t i = 0; i < metas.size(); ++i) order[i] = i;
                        std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b) {
                            return metas[a].synthesis_order < metas[b].synthesis_order;
                        });

                        std::vector<std::string> avail_groups;
                        avail_groups.reserve(vm.groups.size());
                        for (const auto& g : vm.groups) avail_groups.push_back(g.name);
                        if (avail_groups.empty() && !active_profile_yaml_cache.empty()) {
                            avail_groups = extract_yaml_proxy_groups(active_profile_yaml_cache);
                        }

                        for (const std::size_t idx : order) {
                            const auto& meta = metas[idx];
                            const auto& cfg = normalized[idx];
                            if (cfg.mode == RulePackMode::Off) continue;
                            const std::string resolved_policy = resolve_rule_pack_target_policy(
                                cfg.id, cfg.mode, cfg.policy_override, avail_groups);
                            for (const auto& entry : builtin_pack_entries(meta.id)) {
                                if (match_route_rule(entry.rule_type, entry.payload, trimmed, clean_host, is_ipv4, ipv4_octets)) {
                                    m_type = std::string(entry.rule_type);
                                    m_payload = std::string(entry.payload);
                                    m_policy = (cfg.mode == RulePackMode::Direct || entry.force_direct_in_proxy_mode)
                                                   ? "DIRECT"
                                                   : resolved_policy;
                                    matched = true;
                                    break;
                                }
                            }
                            if (matched) break;
                        }
                    }

                    if (!matched && settings.subscription_rules_enabled && vm.subscription_rules) {
                        for (const auto& row : *vm.subscription_rules) {
                            if (match_route_rule(row.rule_type, row.payload, trimmed, clean_host, is_ipv4, ipv4_octets)) {
                                m_type = row.rule_type;
                                m_payload = row.payload;
                                m_policy = row.policy;
                                matched = true;
                                break;
                            }
                        }
                    }

                    if (!matched) {
                        m_type = "MATCH";
                        m_payload.clear();
                        if (!vm.selected_group.empty()) m_policy = vm.selected_group;
                        else if (!vm.groups.empty()) m_policy = vm.groups.front().name;
                        else m_policy = "DIRECT";
                    }

                    const auto elapsed_us = std::chrono::duration_cast<std::chrono::microseconds>(
                                                std::chrono::steady_clock::now() - t0)
                                                .count();
                    vm.route_test = UiRouteTestResult{
                        trimmed,
                        true,
                        m_type,
                        m_payload,
                        format_route_display_rule(m_type, m_payload, loc_zh),
                        m_policy,
                        display_policy_name(m_policy, loc_zh),
                        iequals(m_policy, "DIRECT"),
                        elapsed_us,
                    };
                }
            }
            schedule_ui_sync();
        };

        cbs.on_clear_route_test = [this]() {
            {
                std::lock_guard lk(mu);
                vm.route_test = UiRouteTestResult{};
            }
            schedule_ui_sync();
        };

        cbs.on_direct_app_from_connection = [this](std::string proc) {
            const std::string clean_proc = trim_copy(proc);
            if (clean_proc.empty()) return;
            {
                std::lock_guard lk(mu);
                auto it = std::find_if(
                    settings.custom_rules.begin(),
                    settings.custom_rules.end(),
                    [&](const CustomRule& r) {
                        return iequals(r.rule_type, "PROCESS-NAME") && iequals(r.payload, clean_proc);
                    });
                if (it != settings.custom_rules.end()) {
                    CustomRule rule = std::move(*it);
                    settings.custom_rules.erase(it);
                    rule.rule_type = "PROCESS-NAME";
                    rule.payload = clean_proc;
                    rule.policy = "DIRECT";
                    rule.enabled = true;
                    settings.custom_rules.insert(settings.custom_rules.begin(), std::move(rule));
                } else {
                    settings.custom_rules.insert(
                        settings.custom_rules.begin(),
                        CustomRule{"PROCESS-NAME", clean_proc, "DIRECT", true});
                }

                if (settings.tun_enabled && settings.tun_scope_mode == TunScopeMode::Blacklist) {
                    const bool exists = std::any_of(
                        settings.tun_scope_entries.begin(),
                        settings.tun_scope_entries.end(),
                        [&](const TunScopeEntry& e) {
                            return e.kind == TunScopeEntryKind::Process && iequals(e.value, clean_proc);
                        });
                    if (!exists) {
                        settings.tun_scope_entries.push_back(
                            TunScopeEntry{TunScopeEntryKind::Process, clean_proc, ""});
                    }
                }
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            pool.post([this, alive_tok = alive, clean_proc]() {
                if (!alive_tok->load(std::memory_order_acquire) || !kernel.is_running()) return;
                if (auto conns = kernel.query_connections()) {
                    for (const auto& c : conns->connections) {
                        if (iequals(trim_sv(c.process), clean_proc)) {
                            (void)kernel.close_connection(c.id);
                        }
                    }
                }
            });
            show_toast(
                is_zh() ? std::format("已将应用 {} 设为直连", clean_proc)
                        : std::format("Set app {} to DIRECT", clean_proc),
                false);
        };

        cbs.on_direct_domain_from_connection = [this](std::string host) {
            const std::string clean_host = strip_host_port_and_brackets(host);
            const std::string root = trim_copy(extract_root_domain(clean_host));
            if (root.empty()) return;
            {
                std::lock_guard lk(mu);
                auto it = std::find_if(
                    settings.custom_rules.begin(),
                    settings.custom_rules.end(),
                    [&](const CustomRule& r) {
                        return iequals(r.rule_type, "DOMAIN-SUFFIX") && iequals(r.payload, root);
                    });
                if (it != settings.custom_rules.end()) {
                    CustomRule rule = std::move(*it);
                    settings.custom_rules.erase(it);
                    rule.rule_type = "DOMAIN-SUFFIX";
                    rule.payload = root;
                    rule.policy = "DIRECT";
                    rule.enabled = true;
                    settings.custom_rules.insert(settings.custom_rules.begin(), std::move(rule));
                } else {
                    settings.custom_rules.insert(
                        settings.custom_rules.begin(),
                        CustomRule{"DOMAIN-SUFFIX", root, "DIRECT", true});
                }
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            pool.post([this, alive_tok = alive, root]() {
                if (!alive_tok->load(std::memory_order_acquire) || !kernel.is_running()) return;
                if (auto conns = kernel.query_connections()) {
                    for (const auto& c : conns->connections) {
                        const std::string ch = strip_host_port_and_brackets(c.host);
                        if (domain_matches_suffix(ch, root)) {
                            (void)kernel.close_connection(c.id);
                        }
                    }
                }
            });
            show_toast(
                is_zh() ? std::format("已将域名 {} 设为直连", root)
                        : std::format("Set domain {} to DIRECT", root),
                false);
        };

        cbs.on_start_lan_qr_transfer = [this]() {
            start_lan_qr_transfer_async();
        };

        cbs.on_stop_lan_qr_transfer = [this]() {
            stop_lan_qr_transfer();
        };

        cbs.on_import_lan_qr_zip_bytes = [this](std::vector<std::uint8_t> zip_bytes) {
            import_lan_qr_zip_bytes_async(std::move(zip_bytes));
        };

        cbs.on_quick_add_rule = [this](std::string rtype, std::string payload, std::string policy) {
            if (rtype == "DOMAIN-SUFFIX") payload = extract_root_domain(payload);
            {
                std::lock_guard lk(mu);
                if (policy == "PROXY" && !vm.selected_group.empty()) policy = vm.selected_group;
                settings.custom_rules.insert(
                    settings.custom_rules.begin(),
                    CustomRule{rtype, payload, policy, true});
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            show_toast(std::format("{}{},{},{}", tr("已添加规则：", "Added rule: "), rtype, payload, policy), false);
        };

        // Rules (3-Stage Pipeline)
        cbs.on_set_rules_tab = [this](RulesTab t) {
            {
                std::lock_guard lk(mu);
                vm.rules_tab = t;
            }
            schedule_ui_sync();
        };

        cbs.on_toggle_custom_rules_stage = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.custom_rules_enabled = enabled;
                vm.custom_rules_enabled = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_toggle_builtin_rules_stage = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.builtin_rules_enabled = enabled;
                vm.builtin_rules_enabled = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_toggle_subscription_rules_stage = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.subscription_rules_enabled = enabled;
                vm.subscription_rules_enabled = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_builtin_category = [this](RulePackCategory cat) {
            {
                std::lock_guard lk(mu);
                vm.builtin_category = cat;
            }
            schedule_ui_sync();
        };

        cbs.on_set_builtin_view_mode = [this](BuiltinViewMode mode) {
            {
                std::lock_guard lk(mu);
                settings.builtin_view_mode = mode;
                vm.builtin_view_mode = mode;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_set_builtin_detail_level = [this](BuiltinDetailLevel level) {
            {
                std::lock_guard lk(mu);
                settings.builtin_detail_level = level;
                vm.builtin_detail_level = level;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_reset_builtin_rules = [this]() {
            {
                std::lock_guard lk(mu);
                settings.rule_packs = default_rule_pack_configs();
                persist_settings_locked();
                project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            show_toast(std::string(tr("已恢复默认内置规则", "Reset built-in rules to defaults")), false);
        };

        cbs.on_rules_search_changed = [this](std::string q) {
            {
                std::lock_guard lk(mu);
                vm.rules_search = std::move(q);
            }
            schedule_ui_sync();
        };

        cbs.on_set_rule_pack_mode = [this](std::string id, RulePackMode next_mode) {
            {
                std::lock_guard lk(mu);
                settings.rule_packs = normalize_rule_pack_configs(settings.rule_packs);
                for (auto& pk : settings.rule_packs) {
                    if (pk.id == id) { pk.mode = next_mode; break; }
                }
                persist_settings_locked();
                project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_rule_pack_policy = [this](std::string id, std::string policy_override) {
            {
                std::lock_guard lk(mu);
                settings.rule_packs = normalize_rule_pack_configs(settings.rule_packs);
                for (auto& pk : settings.rule_packs) {
                    if (pk.id == id) { pk.policy_override = std::move(policy_override); break; }
                }
                persist_settings_locked();
                project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_save_custom_rule = [this](UiCustomRuleRow row) {
            if (trim_sv(row.payload).empty()) return;
            {
                std::lock_guard lk(mu);
                bool updated = false;
                if (!row.id.empty()) {
                    try {
                        const std::size_t idx = std::stoull(row.id);
                        if (idx < settings.custom_rules.size()) {
                            settings.custom_rules[idx] = CustomRule{row.rule_type, row.payload, row.policy, row.enabled};
                            updated = true;
                        }
                    } catch (...) {
                    }
                }
                if (!updated) {
                    settings.custom_rules.insert(
                        settings.custom_rules.begin(),
                        CustomRule{row.rule_type, row.payload, row.policy, row.enabled});
                }
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_toggle_custom_rule = [this](std::string id, bool enabled) {
            {
                std::lock_guard lk(mu);
                try {
                    const std::size_t idx = std::stoull(id);
                    if (idx < settings.custom_rules.size()) {
                        settings.custom_rules[idx].enabled = enabled;
                        persist_settings_locked();
                        rebuild_vm_static_locked();
                    }
                } catch (...) {
                }
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_reorder_custom_rule = [this](std::string id, int delta) {
            {
                std::lock_guard lk(mu);
                try {
                    const std::size_t idx = std::stoull(id);
                    const int target = static_cast<int>(idx) + delta;
                    if (idx < settings.custom_rules.size() && target >= 0 &&
                        target < static_cast<int>(settings.custom_rules.size())) {
                        std::swap(settings.custom_rules[idx], settings.custom_rules[static_cast<std::size_t>(target)]);
                        persist_settings_locked();
                        rebuild_vm_static_locked();
                    }
                } catch (...) {
                }
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_delete_custom_rule = [this](std::string id) {
            {
                std::lock_guard lk(mu);
                try {
                    const std::size_t idx = std::stoull(id);
                    if (idx < settings.custom_rules.size()) {
                        settings.custom_rules.erase(settings.custom_rules.begin() + static_cast<std::ptrdiff_t>(idx));
                        persist_settings_locked();
                        rebuild_vm_static_locked();
                    }
                } catch (...) {
                }
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        // Logs
        cbs.on_set_log_filter = [this](std::optional<LogLevel> lvl) {
            {
                std::lock_guard lk(mu);
                vm.log_filter = lvl;
            }
            schedule_ui_sync();
        };

        cbs.on_logs_search_changed = [this](std::string q) {
            {
                std::lock_guard lk(mu);
                vm.logs_search = std::move(q);
            }
            schedule_ui_sync();
        };

        cbs.on_toggle_logs_paused = [this](bool paused) {
            {
                std::lock_guard lk(mu);
                vm.logs_paused = paused;
            }
            schedule_ui_sync();
        };

        cbs.on_clear_logs = [this]() {
            {
                std::lock_guard lk(mu);
                logs_ring.clear();
                vm.logs.clear();
                vm.selected_log_index.reset();
            }
            schedule_ui_sync();
        };

        cbs.on_select_log = [this](std::size_t idx) {
            std::string line;
            {
                std::lock_guard lk(mu);
                vm.selected_log_index = idx;
                if (idx < logs_ring.size()) {
                    const auto& row = logs_ring[idx];
                    line = std::format("{} {}", row.timestamp, row.payload);
                }
            }
            if (!line.empty() && bridge.set_clipboard_text) bridge.set_clipboard_text(line);
            schedule_ui_sync();
        };

        // Diagnostics
        cbs.on_run_diagnostics = [this]() { run_diagnostics_async(); };
        cbs.on_run_repair = [this](std::string id) { run_repair_by_id(id); };
        cbs.on_diag_set_tab = [this](DiagnosticsTab tab) {
            bool auto_probe_sites = false;
            bool auto_run_link = false;
            bool ensure_icons = false;
            {
                std::lock_guard lk(mu);
                vm.diag.active_tab = tab;
                ensure_websites_initialized_locked();
                if (tab == DiagnosticsTab::Websites) {
                    hydrate_cached_favicons_locked();
                    ensure_icons = true;
                    if (!vm.diag.websites_running) {
                        const bool all_untested = std::all_of(
                            vm.diag.websites.begin(), vm.diag.websites.end(),
                            [](const UiWebsiteProbeCard& c) {
                                return c.status == WebsiteProbeStatus::Untested;
                            });
                        auto_probe_sites = all_untested;
                    }
                } else if (tab == DiagnosticsTab::Link && vm.diag.groups.empty() && !vm.diag.running) {
                    auto_run_link = true;
                }
            }
            schedule_ui_sync();
            if (ensure_icons) ensure_website_favicons_async();
            if (auto_probe_sites) probe_all_websites_async();
            if (auto_run_link) run_diagnostics_async();
        };
        cbs.on_diag_set_site_category = [this](WebsiteCategory cat) {
            {
                std::lock_guard lk(mu);
                vm.diag.site_category = cat;
            }
            schedule_ui_sync();
        };
        cbs.on_diag_set_site_view_mode = [this](WebsiteViewMode mode) {
            {
                std::lock_guard lk(mu);
                vm.diag.site_view_mode = mode;
            }
            schedule_ui_sync();
        };
        cbs.on_diag_site_search_changed = [this](std::string query) {
            {
                std::lock_guard lk(mu);
                vm.diag.site_search = std::move(query);
            }
            schedule_ui_sync();
        };
        cbs.on_diag_probe_websites = [this]() { probe_all_websites_async(); };
        cbs.on_diag_probe_single_website = [this](std::string id) { probe_single_website_async(id); };

        // Dedicated Smart DNS Page
        cbs.on_dns_set_takeover = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.dns.takeover_enabled = enabled;
                persist_settings_locked();
                project_dns_page(vm, settings.dns, &dns_probe_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_dns_set_enhanced_mode = [this](DnsEnhancedMode mode) {
            {
                std::lock_guard lk(mu);
                settings.dns.enhanced_mode = mode;
                persist_settings_locked();
                project_dns_page(vm, settings.dns, &dns_probe_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_dns_set_respect_rules = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.dns.respect_rules = enabled;
                persist_settings_locked();
                project_dns_page(vm, settings.dns, &dns_probe_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_dns_set_strategy = [this](DnsRoutingStrategy strategy) {
            {
                std::lock_guard lk(mu);
                settings.dns.strategy = strategy;
                if (!dns_probe_cache.empty()) {
                    std::vector<DnsProbeResult> cached;
                    cached.reserve(dns_probe_cache.size());
                    for (const auto& [k, v] : dns_probe_cache) {
                        cached.push_back(v);
                    }
                    apply_dns_strategy_selection(settings.dns, cached);
                }
                persist_settings_locked();
                project_dns_page(vm, settings.dns, &dns_probe_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_dns_run_probe = [this]() {
            std::vector<DnsUpstreamEntry> dom;
            std::vector<DnsUpstreamEntry> ov;
            std::optional<uint16_t> proxy_port;
            {
                std::lock_guard lk(mu);
                if (vm.dns_page.probing_all) return;
                vm.dns_page.probing_all = true;
                for (auto& r : vm.dns_page.domestic) r.probing = true;
                for (auto& r : vm.dns_page.overseas) r.probing = true;
                dom = settings.dns.domestic_upstreams;
                ov = settings.dns.overseas_upstreams;
                if (vm.core_running && settings.mixed_port > 0) {
                    proxy_port = settings.mixed_port;
                }
            }
            schedule_ui_sync();

            pool.post([this, alive_tok = alive, dom = std::move(dom), ov = std::move(ov), proxy_port]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                auto dom_res = probe_dns_upstreams(dom, proxy_port);
                auto ov_res = probe_dns_upstreams(ov, proxy_port);

                std::vector<DnsProbeResult> all_res;
                all_res.reserve(dom_res.size() + ov_res.size());
                uint32_t best_dom_ms = 0;
                uint32_t best_ov_ms = 0;

                for (const auto& r : dom_res) {
                    if (r.reachable && !r.polluted && (best_dom_ms == 0 || r.latency_ms < best_dom_ms)) {
                        best_dom_ms = r.latency_ms;
                    }
                    all_res.push_back(r);
                }
                for (const auto& r : ov_res) {
                    if (r.reachable && !r.polluted && (best_ov_ms == 0 || r.latency_ms < best_ov_ms)) {
                        best_ov_ms = r.latency_ms;
                    }
                    all_res.push_back(r);
                }

                {
                    std::lock_guard lk(mu);
                    for (const auto& r : all_res) {
                        dns_probe_cache[r.id] = r;
                    }
                    apply_dns_strategy_selection(settings.dns, all_res);
                    vm.dns_page.probing_all = false;
                    persist_settings_locked();
                    project_dns_page(vm, settings.dns, &dns_probe_cache);
                }
                schedule_ui_sync();
                hot_reload_core_async(false);

                const std::string dom_txt = best_dom_ms > 0 ? std::format("{} ms", best_dom_ms) : "--";
                const std::string ov_txt = best_ov_ms > 0 ? std::format("{} ms", best_ov_ms) : "--";
                show_toast(
                    is_zh() ? std::format("DNS 测速完成 · 国内最快 {} / 海外最快 {}", dom_txt, ov_txt)
                            : std::format("DNS probe complete · Domestic {} / Overseas {}", dom_txt, ov_txt),
                    false);
            });
        };

        cbs.on_dns_toggle_upstream = [this](std::string id, bool enabled) {
            bool changed = false;
            {
                std::lock_guard lk(mu);
                for (auto& e : settings.dns.domestic_upstreams) {
                    if (e.id == id) { e.enabled = enabled; changed = true; break; }
                }
                if (!changed) {
                    for (auto& e : settings.dns.overseas_upstreams) {
                        if (e.id == id) { e.enabled = enabled; changed = true; break; }
                    }
                }
                if (changed) {
                    settings.dns.strategy = DnsRoutingStrategy::Manual;
                    persist_settings_locked();
                    project_dns_page(vm, settings.dns, &dns_probe_cache);
                }
            }
            if (changed) {
                schedule_ui_sync();
                hot_reload_core_async(false);
            }
        };

        cbs.on_dns_add_upstream = [this](bool is_domestic, std::string name, std::string address, std::string protocol_tag) {
            const std::string clean_addr = trim_copy(address);
            if (clean_addr.empty()) return;
            std::string clean_name = trim_copy(name);
            if (clean_name.empty()) clean_name = clean_addr;
            const std::string tag = infer_dns_protocol_tag(clean_addr, protocol_tag);
            const auto seq = std::chrono::steady_clock::now().time_since_epoch().count();
            const std::string id = std::format("custom-{}-{}", is_domestic ? "cn" : "ov", seq);

            {
                std::lock_guard lk(mu);
                auto& pool_vec = is_domestic ? settings.dns.domestic_upstreams : settings.dns.overseas_upstreams;
                const bool dup = std::any_of(pool_vec.begin(), pool_vec.end(), [&](const DnsUpstreamEntry& e) {
                    return iequals(e.address, clean_addr);
                });
                if (dup) {
                    return;
                }
                pool_vec.push_back(DnsUpstreamEntry{
                    id,
                    std::move(clean_name),
                    clean_addr,
                    tag,
                    is_domestic,
                    true,
                    false,
                });
                persist_settings_locked();
                project_dns_page(vm, settings.dns, &dns_probe_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            show_toast(std::string(tr("已添加自定义 DNS 上游", "Added custom DNS upstream")), false);
        };

        cbs.on_dns_remove_upstream = [this](std::string id) {
            bool removed = false;
            {
                std::lock_guard lk(mu);
                auto remove_from = [&](std::vector<DnsUpstreamEntry>& vec) {
                    const auto n = std::erase_if(vec, [&](const DnsUpstreamEntry& e) {
                        return e.id == id && !e.builtin;
                    });
                    return n > 0;
                };
                removed = remove_from(settings.dns.domestic_upstreams) ||
                          remove_from(settings.dns.overseas_upstreams);
                if (removed) {
                    dns_probe_cache.erase(id);
                    persist_settings_locked();
                    project_dns_page(vm, settings.dns, &dns_probe_cache);
                }
            }
            if (removed) {
                schedule_ui_sync();
                hot_reload_core_async(false);
            }
        };

        cbs.on_dns_add_fakeip_filter = [this](std::string pattern) {
            const std::string clean = trim_copy(pattern);
            if (clean.empty()) return;
            bool added = false;
            {
                std::lock_guard lk(mu);
                const bool exists = std::any_of(
                    settings.dns.fake_ip_filter.begin(),
                    settings.dns.fake_ip_filter.end(),
                    [&](const std::string& s) { return iequals(s, clean); });
                if (!exists) {
                    settings.dns.fake_ip_filter.push_back(clean);
                    added = true;
                    persist_settings_locked();
                    project_dns_page(vm, settings.dns, &dns_probe_cache);
                }
            }
            if (added) {
                schedule_ui_sync();
                hot_reload_core_async(false);
            }
        };

        cbs.on_dns_remove_fakeip_filter = [this](std::string pattern) {
            bool removed = false;
            {
                std::lock_guard lk(mu);
                removed = std::erase_if(settings.dns.fake_ip_filter, [&](const std::string& s) {
                              return s == pattern;
                          }) > 0;
                if (removed) {
                    persist_settings_locked();
                    project_dns_page(vm, settings.dns, &dns_probe_cache);
                }
            }
            if (removed) {
                schedule_ui_sync();
                hot_reload_core_async(false);
            }
        };

        cbs.on_dns_reset_fakeip_filter = [this]() {
            {
                std::lock_guard lk(mu);
                settings.dns.fake_ip_filter = default_fake_ip_filters();
                persist_settings_locked();
                project_dns_page(vm, settings.dns, &dns_probe_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            show_toast(std::string(tr("已恢复默认 Fake-IP 豁免列表", "Reset Fake-IP filter to defaults")), false);
        };

        // Dedicated Sync & Snapshots Page
        cbs.on_sync_set_scheduled = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.webdav.scheduled_sync = enabled;
                persist_settings_locked(false);
                sync_background_jobs_locked();
                project_sync_page(vm, settings.webdav, sync_snapshots_cache);
            }
            schedule_ui_sync();
        };

        cbs.on_sync_set_interval_hours = [this](std::uint32_t hours) {
            const uint32_t clamped = std::clamp(hours, 1u, 720u);
            {
                std::lock_guard lk(mu);
                settings.webdav.sync_interval_hours = clamped;
                persist_settings_locked(false);
                sync_background_jobs_locked();
                project_sync_page(vm, settings.webdav, sync_snapshots_cache);
            }
            schedule_ui_sync();
        };

        cbs.on_sync_set_on_change = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.webdav.auto_sync = enabled;
                vm.settings.webdav_auto_sync = enabled;
                persist_settings_locked(false);
                project_sync_page(vm, settings.webdav, sync_snapshots_cache);
            }
            schedule_ui_sync();
        };

        cbs.on_sync_toggle_scope = [this](std::string scope, bool enabled) {
            {
                std::lock_guard lk(mu);
                if (scope == "profiles") settings.webdav.sync_profiles = enabled;
                else if (scope == "rules") settings.webdav.sync_rules = enabled;
                else if (scope == "dns") settings.webdav.sync_dns = enabled;
                else if (scope == "local") settings.webdav.sync_local_settings = enabled;
                persist_settings_locked(false);
                project_sync_page(vm, settings.webdav, sync_snapshots_cache);
            }
            schedule_ui_sync();
        };

        cbs.on_sync_restore_snapshot = [this](std::string id) {
            {
                std::lock_guard lk(mu);
                vm.sync_page.busy = true;
            }
            schedule_ui_sync();

            pool.post([this, alive_tok = alive, id = std::move(id)]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                AppSettings st_copy;
                std::filesystem::path dir;
                std::optional<std::filesystem::path> exe;
                {
                    std::lock_guard lk(mu);
                    st_copy = settings;
                    dir = data_dir;
                    exe = core_exe;
                }
                auto restored = restore_sync_snapshot(dir, id, st_copy, exe);
                if (!restored) {
                    {
                        std::lock_guard lk(mu);
                        vm.sync_page.busy = false;
                    }
                    schedule_ui_sync();
                    show_toast(restored.error(), true, 4500);
                    return;
                }
                {
                    std::lock_guard lk(mu);
                    settings = std::move(*restored);
                    ProfileStore store(dir);
                    if (auto list = store.list()) profiles = std::move(*list);
                    refresh_active_yaml_cache_locked();
                    refresh_sync_snapshots_locked();
                    vm.sync_page.busy = false;
                    rebuild_vm_static_locked();
                }
                schedule_ui_sync();
                hot_reload_core_async(true, true);
                show_toast(std::string(tr("已恢复快照配置", "Snapshot restored")), false);
            });
        };

        cbs.on_sync_export_snapshot = [this](std::string id) {
            if (!bridge.save_file_dialog) return;
            std::filesystem::path dir;
            std::string default_name = "cclash-snapshot.zip";
            {
                std::lock_guard lk(mu);
                dir = data_dir;
                for (const auto& s : sync_snapshots_cache) {
                    if (s.id == id && !s.title.empty()) {
                        default_name = s.title;
                        if (!iends_with(default_name, ".zip") && !iends_with(default_name, ".cclash")) {
                            default_name += ".zip";
                        }
                        break;
                    }
                }
            }
            auto dest = bridge.save_file_dialog(
                tr("导出配置快照", "Export Config Snapshot"),
                default_name, "zip", "ZIP (*.zip;*.cclash)", "*.zip;*.cclash");
            if (!dest) return;
            auto r = export_sync_snapshot_to_file(dir, id, cbase::path_from_utf8(*dest));
            if (!r) show_toast(r.error(), true);
            else show_toast(std::string(tr("快照导出成功", "Snapshot exported")), false);
        };

        cbs.on_sync_delete_snapshot = [this](std::string id) {
            std::filesystem::path dir;
            {
                std::lock_guard lk(mu);
                dir = data_dir;
            }
            auto r = delete_sync_snapshot(dir, id);
            if (!r) {
                show_toast(r.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                refresh_sync_snapshots_locked();
                project_sync_page(vm, settings.webdav, sync_snapshots_cache);
            }
            schedule_ui_sync();
            show_toast(std::string(tr("已删除快照", "Snapshot deleted")), false);
        };

        // Dedicated Traffic Analytics (Stats) Page
        cbs.on_stats_set_time_range = [this](StatsTimeRange range) {
            {
                std::lock_guard lk(mu);
                stats_time_range = range;
                refresh_stats_vm_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_stats_set_scope = [this](StatsTrafficScope scope) {
            {
                std::lock_guard lk(mu);
                stats_scope = scope;
                refresh_stats_vm_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_stats_set_dimension = [this](StatsDimension dim) {
            {
                std::lock_guard lk(mu);
                stats_dimension = dim;
                refresh_stats_vm_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_stats_cycle_sort = [this]() {
            {
                std::lock_guard lk(mu);
                stats_sort_by = static_cast<StatsSortBy>((static_cast<uint8_t>(stats_sort_by) + 1u) % 4u);
                refresh_stats_vm_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_stats_search_changed = [this](std::string q) {
            {
                std::lock_guard lk(mu);
                stats_search = std::move(q);
                refresh_stats_vm_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_stats_clear = [this]() {
            std::filesystem::path stats_path;
            {
                std::lock_guard lk(mu);
                if (!options.isolated) stats_path = data_dir / "traffic_stats.json";
            }
            traffic_stats.clear(stats_path);
            {
                std::lock_guard lk(mu);
                refresh_stats_vm_locked();
            }
            schedule_ui_sync();
            show_toast(std::string(tr("流量统计已清空", "Traffic stats cleared")), false);
        };

        // Settings (Lean 10-Section)
        cbs.on_select_theme_preset = [this](std::string preset) {
            AppearanceMode appear = AppearanceMode::Light;
            {
                std::lock_guard lk(mu);
                settings.theme_preset = preset;
                appear = is_light_preset_name(preset) ? AppearanceMode::Light : AppearanceMode::Dark;
                settings.appearance_mode = appear;
                vm.settings.theme_preset = preset;
                vm.settings.appearance_mode = appear;
                persist_settings_locked(false);
            }
            if (bridge.apply_theme) bridge.apply_theme(preset, appear);
            schedule_ui_sync();
        };

        cbs.on_select_appearance_mode = [this](AppearanceMode mode) {
            std::string preset;
            {
                std::lock_guard lk(mu);
                settings.appearance_mode = mode;
                preset = effective_theme_preset_locked();
                settings.theme_preset = preset;
                vm.settings.appearance_mode = mode;
                vm.settings.theme_preset = preset;
                persist_settings_locked(false);
            }
            if (bridge.apply_theme) bridge.apply_theme(preset, mode);
            schedule_ui_sync();
        };

        cbs.on_select_language = [this](Language lang) {
            bool rerun_diag = false;
            {
                std::lock_guard lk(mu);
                const bool prev_zh = is_zh();
                settings.language = lang;
                set_ui_lang(lang);
                const bool lang_changed = (is_zh() != prev_zh);
                persist_settings_locked();
                rebuild_vm_static_locked();
                rebuild_groups_locked();
                refresh_external_profile_labels_locked();

                if (last_connections_snap) {
                    vm.connections = project_connections(*last_connections_snap, settings.localize_terms && is_zh());
                }
                if (lang_changed && !vm.diag.groups.empty() && !vm.diag.running) {
                    if (vm.active_tab == UiTab::Diagnostics) {
                        if (last_diag_report) {
                            project_diagnosis_report(vm.diag, *last_diag_report);
                        }
                        if (vm.diag.active_tab == DiagnosticsTab::Link) {
                            rerun_diag = true;
                        }
                    } else {
                        vm.diag.headline.clear();
                        vm.diag.elapsed_ms = 0;
                        vm.diag.hops.clear();
                        vm.diag.repairs.clear();
                        vm.diag.groups.clear();
                        last_diag_report.reset();
                    }
                }
            }
            schedule_ui_sync();
            if (rerun_diag) {
                run_diagnostics_async();
            }
        };

        cbs.on_set_localize_terms = [this](bool loc) {
            {
                std::lock_guard lk(mu);
                settings.localize_terms = loc;
                persist_settings_locked();
                rebuild_vm_static_locked();
                rebuild_groups_locked();
                if (last_connections_snap) {
                    vm.connections = project_connections(*last_connections_snap, settings.localize_terms && is_zh());
                }
            }
            schedule_ui_sync();
        };

        cbs.on_set_auto_start = [this](bool enabled) {
            if (options.isolated) {
                show_toast(std::string(tr("隔离模式不修改开机自启", "Isolated mode does not modify autostart")), false);
                return;
            }
            bool silent = false;
            {
                std::lock_guard lk(mu);
                silent = settings.silent_start;
            }
            if (auto r = host->set_auto_start(enabled, silent); !r) {
                show_toast(r.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                settings.autostart = enabled;
                vm.settings.auto_start = enabled;
                persist_settings_locked(false);
                sync_background_jobs_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_set_silent_start = [this](bool silent) {
            bool update_reg = false;
            {
                std::lock_guard lk(mu);
                settings.silent_start = silent;
                vm.settings.silent_start = silent;
                update_reg = !options.isolated && settings.autostart;
                persist_settings_locked(false);
            }
            if (update_reg) {
                if (auto r = host->set_auto_start(true, silent); !r) {
                    show_toast(r.error(), true);
                }
            }
            schedule_ui_sync();
        };

        cbs.on_set_close_to_tray = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.close_to_tray = enabled;
                vm.settings.close_to_tray = enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_set_system_proxy_guard = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.system_proxy_guard = enabled;
                vm.settings.system_proxy_guard = enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_save_proxy_bypass = [this](std::string bypass) {
            std::string clean = trim_copy(bypass);
            if (clean.empty()) clean = default_windows_proxy_bypass();
            bool reassert_proxy = false;
            uint16_t port = 7897;
            {
                std::lock_guard lk(mu);
                settings.system_proxy_bypass = clean;
                vm.settings.system_proxy_bypass = clean;
                reassert_proxy = !options.isolated && vm.system_proxy;
                port = settings.mixed_port;
                persist_settings_locked();
            }
            schedule_ui_sync();
            if (reassert_proxy && host->supports_system_proxy()) {
                pool.post([this, alive_tok = alive, port, clean]() {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    (void)host->reassert_system_proxy(port, clean);
                });
            }
            show_toast(std::string(tr("系统代理绕过列表已保存", "System proxy bypass list saved")), false);
        };

        cbs.on_uwp_loopback_exempt = [this]() {
            if (options.isolated) {
                show_toast(std::string(tr("隔离模式已禁用 UWP 回环配置", "UWP loopback tool disabled in isolated mode")), false);
                return;
            }
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                auto res = host->launch_uwp_loopback_tool();
                if (!res) {
                    show_toast(res.error(), true);
                } else {
                    show_toast(
                        std::string(tr("已调用 Windows UWP 回环隔离工具", "Launched Windows UWP Loopback tool")),
                        false);
                }
            });
        };

        cbs.on_set_mixed_port = [this](std::uint16_t port) {
            if (port == 0) return;
            bool reassert_proxy = false;
            std::string bypass;
            {
                std::lock_guard lk(mu);
                if (settings.mixed_port == port) return;
                settings.mixed_port = port;
                vm.mixed_port = port;
                vm.settings.mixed_port = port;
                reassert_proxy = !options.isolated && vm.system_proxy;
                bypass = settings.system_proxy_bypass;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            if (reassert_proxy && host->supports_system_proxy()) {
                pool.post([this, alive_tok = alive, port, bypass]() {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    (void)host->reassert_system_proxy(port, bypass);
                });
            }
        };

        cbs.on_set_socks_port_enabled = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.socks_port_enabled = enabled;
                vm.settings.socks_port_enabled = enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_socks_port = [this](std::uint16_t port) {
            if (port == 0) return;
            bool reload = false;
            {
                std::lock_guard lk(mu);
                if (settings.socks_port == port) return;
                settings.socks_port = port;
                vm.settings.socks_port = port;
                reload = settings.socks_port_enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
            if (reload) hot_reload_core_async(false);
        };

        cbs.on_set_http_port_enabled = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.http_port_enabled = enabled;
                vm.settings.http_port_enabled = enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_http_port = [this](std::uint16_t port) {
            if (port == 0) return;
            bool reload = false;
            {
                std::lock_guard lk(mu);
                if (settings.http_port == port) return;
                settings.http_port = port;
                vm.settings.http_port = port;
                reload = settings.http_port_enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
            if (reload) hot_reload_core_async(false);
        };

        cbs.on_set_allow_lan = [this](bool allow) {
            {
                std::lock_guard lk(mu);
                settings.allow_lan = allow;
                vm.settings.allow_lan = allow;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_ipv6_enabled = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.ipv6_enabled = enabled;
                vm.settings.ipv6_enabled = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_tcp_concurrent = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.tcp_concurrent = enabled;
                vm.settings.tcp_concurrent = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_sniffer_enabled = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.sniffer_enabled = enabled;
                vm.settings.sniffer_enabled = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_find_process_mode = [this](FindProcessMode mode) {
            {
                std::lock_guard lk(mu);
                settings.find_process_mode = mode;
                vm.settings.find_process_mode = mode;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_client_fingerprint = [this](std::string fp) {
            const std::string clean = trim_copy(fp);
            {
                std::lock_guard lk(mu);
                settings.global_client_fingerprint = clean;
                vm.settings.global_client_fingerprint = clean;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_unified_delay = [this](bool unified) {
            {
                std::lock_guard lk(mu);
                settings.unified_delay = unified;
                vm.settings.unified_delay = unified;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_test_url = [this](std::string raw_url) {
            auto valid = validate_latency_test_url(raw_url);
            if (!valid) {
                show_toast(valid.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                settings.latency_test_url = *valid;
                vm.settings.test_url = *valid;
                persist_settings_locked();
            }
            schedule_ui_sync();
            show_toast(std::string(tr("测速地址已保存", "Test URL saved")), false);
        };

        cbs.on_set_tun_stack = [this](TunStack stack) {
            {
                std::lock_guard lk(mu);
                settings.tun_stack = stack;
                vm.settings.tun_stack = stack;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_tun_strict_route = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.tun_strict_route = enabled;
                vm.settings.tun_strict_route = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_tun_mtu = [this](std::uint16_t mtu) {
            const std::uint16_t clamped = std::clamp<std::uint16_t>(mtu, 1280u, 9000u);
            {
                std::lock_guard lk(mu);
                settings.tun_mtu = clamped;
                vm.settings.tun_mtu = clamped;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_tun_scope_mode = [this](TunScopeMode next) {
            {
                std::lock_guard lk(mu);
                settings.tun_scope_mode = next;
                persist_settings_locked();
                project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_open_tun_scope_modal = [this]() {
            if (host->target_platform() == TargetPlatform::Android) {
                TunScopeMode mode = TunScopeMode::Global;
                std::vector<TunScopeEntry> entries;
                {
                    std::lock_guard lk(mu);
                    mode = settings.tun_scope_mode;
                    entries = settings.tun_scope_entries;
                }
                host->open_per_app_picker(mode, entries);
                return;
            }
            {
                std::lock_guard lk(mu);
                project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml_cache);
                vm.modal = UiModalState{UiModalKind::EditTunScope};
            }
            schedule_ui_sync();
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                auto procs = host->list_running_processes();
                {
                    std::lock_guard lk(mu);
                    vm.running_processes = std::move(procs);
                }
                schedule_ui_sync();
            });
        };

        cbs.on_save_tun_scope = [this](TunScopeMode next, std::vector<TunScopeEntry> raw_entries) {
            std::vector<TunScopeEntry> normalized;
            normalized.reserve(raw_entries.size());
            for (const auto& ue : raw_entries) {
                auto parsed = parse_tun_scope_entry(ue.value, ue.note);
                if (!parsed) continue;
                const bool dup = std::any_of(normalized.begin(), normalized.end(), [&](const TunScopeEntry& e) {
                    return e.kind == parsed->kind && iequals(e.value, parsed->value);
                });
                if (!dup) normalized.push_back(std::move(*parsed));
            }
            {
                std::lock_guard lk(mu);
                settings.tun_scope_mode = next;
                settings.tun_scope_entries = std::move(normalized);
                persist_settings_locked();
                project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml_cache);
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            show_toast(std::string(tr("TUN 接管范围已更新", "TUN scope updated")), false);
        };

        cbs.on_toggle_service_mode = [this](bool install) {
            if (!host->supports_tun_service()) return;
            if (options.isolated) {
                show_toast(std::string(tr("隔离模式不支持安装 Windows 服务", "Service Mode disabled in isolated mode")), false);
                return;
            }
            pool.post([this, alive_tok = alive, install]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                if (install) {
                    const auto elev = host->ensure_tun_ready(main_hwnd);
                    {
                        std::lock_guard lk(mu);
                        vm.settings.service_installed = host->is_tun_service_installed();
                    }
                    schedule_ui_sync();
                    if (elev.status == domain::ElevationStatus::Canceled) {
                        show_toast(std::string(tr("已取消管理员授权", "Administrator prompt canceled")), false);
                    } else if (!elev.ok()) {
                        show_toast(elev.error, true, 4500);
                    } else {
                        show_toast(std::string(tr("TUN 服务模式已安装并启动", "TUN Service Mode installed and running")), false);
                    }
                    return;
                }

                // Uninstalling service
                const bool was_using_service = using_tun_service;
                if (was_using_service) {
                    host->stop_core_via_tun_service();
                    using_tun_service = false;
                    kernel.clear_running_info();
                    {
                        std::lock_guard lk(mu);
                        settings.tun_enabled = false;
                        vm.tun_enabled = false;
                        persist_settings_locked(false);
                    }
                    schedule_ui_sync();
                }

                const auto elev = host->uninstall_tun_service(main_hwnd);
                {
                    std::lock_guard lk(mu);
                    vm.settings.service_installed = host->is_tun_service_installed();
                }
                schedule_ui_sync();

                if (was_using_service) {
                    start_core_async(false);
                }
                if (elev.status == domain::ElevationStatus::Canceled) {
                    show_toast(std::string(tr("已取消管理员授权", "Administrator prompt canceled")), false);
                } else if (!elev.ok()) {
                    show_toast(elev.error, true, 4500);
                } else {
                    show_toast(std::string(tr("TUN 服务模式已卸载", "TUN Service Mode uninstalled")), false);
                }
            });
        };

        cbs.on_set_auto_update_subscriptions = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.auto_update_subscriptions = enabled;
                vm.settings.auto_update_subscriptions = enabled;
                persist_settings_locked();
                sync_background_jobs_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_set_subscription_update_interval = [this](std::uint32_t hours) {
            const uint32_t clamped = std::clamp(hours, 1u, 720u);
            {
                std::lock_guard lk(mu);
                settings.subscription_update_interval_hours = clamped;
                vm.settings.subscription_update_interval_hours = clamped;
                persist_settings_locked();
                sync_background_jobs_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_set_auto_failover_backup = [this](bool enabled) {
            bool reload = false;
            {
                std::lock_guard lk(mu);
                settings.auto_failover_backup = enabled;
                vm.settings.auto_failover_backup = enabled;
                reload = settings.multi_sub_fusion_enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
            if (reload) hot_reload_core_async(false, true);
        };

        cbs.on_set_preflight_canary = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.preflight_canary_enabled = enabled;
                vm.settings.preflight_canary_enabled = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_set_sticky_guard_mode = [this](StickyGuardMode mode) {
            {
                std::lock_guard lk(mu);
                settings.sticky_guard_mode = mode;
                vm.settings.sticky_guard_mode = mode;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_region_lock_scope = [this](RegionLockScope scope) {
            {
                std::lock_guard lk(mu);
                settings.region_lock_scope = scope;
                vm.settings.region_lock_scope = scope;
                settings.sticky_guard_mode = (scope == RegionLockScope::Off)
                                                 ? StickyGuardMode::Off
                                                 : StickyGuardMode::SameRegionFallback;
                vm.settings.sticky_guard_mode = settings.sticky_guard_mode;
                if (scope == RegionLockScope::Off) {
                    settings.primary_locked_region.clear();
                    vm.settings.primary_locked_region.clear();
                }
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_region_lock_switch = [this](RegionLockSwitchMode mode) {
            {
                std::lock_guard lk(mu);
                settings.region_lock_switch = mode;
                vm.settings.region_lock_switch = mode;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_region_lock_exhausted = [this](RegionLockExhaustedPolicy policy) {
            {
                std::lock_guard lk(mu);
                settings.region_lock_exhausted = policy;
                vm.settings.region_lock_exhausted = policy;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_set_sticky_target_region = [this](std::string reg) {
            {
                std::lock_guard lk(mu);
                settings.sticky_target_region = trim_copy(reg);
                vm.settings.sticky_target_region = settings.sticky_target_region;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
        };

        cbs.on_toggle_primary_region_lock = [this](std::string reg) {
            select_region_lock_apply(std::move(reg));
        };

        cbs.on_select_region_lock_apply = [this](std::string reg) {
            select_region_lock_apply(std::move(reg));
        };

        cbs.on_set_auto_check_app_update = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.auto_check_app_update = enabled;
                vm.settings.auto_check_app_update = enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_set_app_update_interval = [this](std::uint32_t hours) {
            const uint32_t clamped = std::clamp(hours, 1u, 720u);
            {
                std::lock_guard lk(mu);
                settings.app_update_interval_hours = clamped;
                vm.settings.app_update_interval_hours = clamped;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_set_auto_update_geodata = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.auto_update_geodata = enabled;
                vm.settings.auto_update_geodata = enabled;
                persist_settings_locked(false);
                sync_background_jobs_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_set_geodata_update_interval = [this](std::uint32_t hours) {
            const uint32_t clamped = std::clamp(hours, 1u, 720u);
            {
                std::lock_guard lk(mu);
                settings.geodata_update_interval_hours = clamped;
                vm.settings.geodata_update_interval_hours = clamped;
                persist_settings_locked(false);
                sync_background_jobs_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_set_core_log_level = [this](LogLevel level) {
            std::optional<KernelRunningInfo> running_info;
            {
                std::lock_guard lk(mu);
                settings.core_log_level = level;
                vm.settings.core_log_level = level;
                if (const auto* info = running_info_locked()) running_info = *info;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
            if (running_info) {
                start_ws_streams(*running_info);
            }
        };

        cbs.on_update_geodata = [this]() { update_geodata_now_async(); };

        cbs.on_open_config_dir = [this]() { (void)host->open_data_dir(data_dir); };

        cbs.on_export_backup = [this]() {
            if (!bridge.save_file_dialog) return;
            auto dest = bridge.save_file_dialog(
                tr("导出配置备份", "Export Backup ZIP"),
                "cclash-backup.zip", "zip", "ZIP (*.zip)", "*.zip");
            if (!dest) return;
            const std::filesystem::path dest_path = cbase::path_from_utf8(*dest);
            auto r = export_backup_zip(data_dir, dest_path);
            if (!r) {
                show_toast(r.error(), true);
                return;
            }
            const std::string title = cbase::path_to_utf8(dest_path.filename());
            record_current_state_snapshot(title.empty() ? "cclash-backup.zip" : title, false);
            show_toast(std::string(tr("备份导出成功", "Backup exported")), false);
        };

        cbs.on_restore_backup = [this]() {
            if (!bridge.open_file_dialog) return;
            auto paths = bridge.open_file_dialog(
                tr("选择备份文件", "Select Backup ZIP"),
                "ZIP (*.zip)", "*.zip");
            if (paths.empty()) return;
            import_backup_zip_path(cbase::path_from_utf8(paths.front()));
        };

        cbs.on_check_update = [this]() {
            UpdateLifecycle current_state;
            {
                std::lock_guard lk(mu);
                current_state = update_lifecycle;
            }
            if (std::holds_alternative<update_state::Available>(current_state) ||
                std::holds_alternative<update_state::Downloading>(current_state) ||
                std::holds_alternative<update_state::Ready>(current_state)) {
                {
                    std::lock_guard lk(mu);
                    vm.modal = UiModalState{UiModalKind::AppUpdate};
                }
                schedule_ui_sync();
                return;
            }
            check_app_update_async(false);
        };

        cbs.on_open_update_panel = [this]() {
            {
                std::lock_guard lk(mu);
                vm.modal = UiModalState{UiModalKind::AppUpdate};
            }
            schedule_ui_sync();
        };

        cbs.on_start_update_download = [this]() {
            start_app_update_download_async();
        };

        cbs.on_cancel_update_download = [this]() {
            cancel_app_update_download();
        };

        cbs.on_ignore_update_version = [this](std::string ver) {
            ignore_app_update_version(std::move(ver));
        };

        cbs.on_install_update_now = [this]() {
            trigger_live_update_now();
        };

        cbs.on_install_update_on_exit = [this]() {
            schedule_update_on_exit();
        };

        cbs.on_set_disconnect_on_switch = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.auto_close_old_connections = enabled;
                vm.settings.disconnect_on_switch = enabled;
                persist_settings_locked();
            }
            schedule_ui_sync();
        };

        cbs.on_set_register_clash_scheme = [this](bool enabled) {
            if (options.isolated) {
                show_toast(std::string(tr("隔离模式不修改协议注册", "Isolated mode does not modify scheme registration")), false);
                return;
            }
            if (auto r = host->register_clash_scheme(enabled); !r) {
                show_toast(r.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                settings.register_clash_scheme = enabled;
                vm.settings.register_clash_scheme = enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_save_yaml_override = [this](std::string yaml_override) {
            {
                std::lock_guard lk(mu);
                settings.yaml_override = std::move(yaml_override);
                vm.settings.global_yaml_override = settings.yaml_override;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false, true);
            show_toast(std::string(tr("全局 YAML 覆写已应用", "YAML override applied")), false);
        };

        // WebDAV Floating Panel & Sync
        cbs.on_test_webdav_config = [this](std::string url, std::string user, std::string pass) {
            {
                std::lock_guard lk(mu);
                vm.modal.busy = true;
                vm.modal.error_text.clear();
                vm.modal.info_text.clear();
            }
            schedule_ui_sync();
            pool.post([this, alive_tok = alive, url, user, pass]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                WebDavConfig cfg;
                cfg.enabled = true;
                cfg.url = trim_copy(url);
                cfg.username = trim_copy(user);
                std::string effective_pass = pass;
                uint16_t port = 0;
                {
                    std::lock_guard lk(mu);
                    port = vm.core_running ? settings.mixed_port : 0;
                    if (effective_pass.empty() && !settings.webdav.password_encrypted.empty()) {
                        if (auto dec = cbase::unprotect_secret_from_base64(settings.webdav.password_encrypted)) {
                            effective_pass = std::move(*dec);
                        }
                    }
                }
                auto r = webdav_test_connection(
                    cfg, effective_pass, port ? std::optional<uint16_t>(port) : std::nullopt);
                {
                    std::lock_guard lk(mu);
                    vm.modal.busy = false;
                    if (r) {
                        vm.modal.info_text = std::string(tr("WebDAV 连接测试成功", "WebDAV connection succeeded"));
                    } else {
                        vm.modal.error_text = r.error();
                    }
                }
                schedule_ui_sync();
            });
        };

        cbs.on_save_webdav_config = [this](std::string url, std::string user, std::string pass) {
            const std::string clean_url = trim_copy(url);
            const std::string clean_user = trim_copy(user);
            std::optional<std::string> encrypted_pw;
            if (!pass.empty()) {
                auto enc = cbase::protect_secret_to_base64(pass);
                if (!enc) {
                    show_toast(enc.error(), true);
                    return;
                }
                encrypted_pw = std::move(*enc);
            }
            {
                std::lock_guard lk(mu);
                settings.webdav.url = clean_url;
                settings.webdav.username = clean_user;
                settings.webdav.enabled = !clean_url.empty();
                if (encrypted_pw) {
                    settings.webdav.password_encrypted = std::move(*encrypted_pw);
                } else if (clean_url.empty()) {
                    settings.webdav.password_encrypted.clear();
                    settings.webdav.auto_sync = false;
                }
                persist_settings_locked(false);
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            show_toast(std::string(tr("WebDAV 配置已保存", "WebDAV settings saved")), false);
        };

        cbs.on_set_webdav_auto_sync = [this](bool enabled) {
            {
                std::lock_guard lk(mu);
                settings.webdav.auto_sync = enabled;
                vm.settings.webdav_auto_sync = enabled;
                vm.sync_page.sync_on_change = enabled;
                persist_settings_locked(false);
            }
            schedule_ui_sync();
        };

        cbs.on_webdav_push = [this]() {
            {
                std::lock_guard lk(mu);
                vm.sync_page.busy = true;
            }
            schedule_ui_sync();

            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                AppSettings st_copy;
                std::filesystem::path dir;
                uint16_t port = 0;
                {
                    std::lock_guard lk(mu);
                    st_copy = settings;
                    dir = data_dir;
                    port = vm.core_running ? settings.mixed_port : 0;
                }
                auto r = webdav_push(dir, st_copy, port ? std::optional<uint16_t>(port) : std::nullopt);
                if (!r) {
                    {
                        std::lock_guard lk(mu);
                        vm.sync_page.busy = false;
                    }
                    schedule_ui_sync();
                    show_toast(r.error(), true, 4500);
                    return;
                }
                {
                    std::lock_guard lk(mu);
                    settings.webdav.last_synced_unix = r->updated_at_unix;
                    settings.webdav.last_synced_sha256 = r->bundle_sha256;
                    vm.sync_page.busy = false;
                    persist_settings_locked(false);
                    rebuild_vm_static_locked();
                }
                record_current_state_snapshot(
                    r->device_name.empty() ? cbase::current_device_name() : r->device_name,
                    true);
                show_toast(std::string(tr("配置已上传至 WebDAV", "Uploaded config to WebDAV")), false);
            });
        };

        cbs.on_webdav_pull = [this]() {
            {
                std::lock_guard lk(mu);
                vm.sync_page.busy = true;
            }
            schedule_ui_sync();

            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                AppSettings st_copy;
                std::filesystem::path dir;
                std::optional<std::filesystem::path> exe;
                uint16_t port = 0;
                {
                    std::lock_guard lk(mu);
                    st_copy = settings;
                    dir = data_dir;
                    exe = core_exe;
                    port = vm.core_running ? settings.mixed_port : 0;
                }
                auto r = webdav_pull(dir, st_copy, exe, port ? std::optional<uint16_t>(port) : std::nullopt);
                if (!r) {
                    {
                        std::lock_guard lk(mu);
                        vm.sync_page.busy = false;
                    }
                    schedule_ui_sync();
                    show_toast(r.error(), true, 4500);
                    return;
                }
                const std::string dev = r->meta.device_name.empty() ? "WebDAV" : r->meta.device_name;
                {
                    std::lock_guard lk(mu);
                    settings = std::move(r->merged_settings);
                    ProfileStore store(dir);
                    if (auto list = store.list()) profiles = std::move(*list);
                    refresh_active_yaml_cache_locked();
                    vm.sync_page.busy = false;
                    rebuild_vm_static_locked();
                }
                record_current_state_snapshot(dev, true);
                hot_reload_core_async(true, true);
                show_toast(std::string(tr("已从 WebDAV 同步配置", "Synced config from WebDAV")), false);
            });
        };

        // Floating Panels, Context Menus & Toast
        cbs.on_open_modal = [this](UiModalState ms) {
            {
                std::lock_guard lk(mu);
                if (ms.kind == UiModalKind::EditRule && !ms.editing_id.empty()) {
                    try {
                        const std::size_t idx = std::stoull(ms.editing_id);
                        if (idx < settings.custom_rules.size()) {
                            const auto& r = settings.custom_rules[idx];
                            ms.primary_value = r.payload;
                            static constexpr std::array<std::string_view, 7> kTypes{
                                "DOMAIN-SUFFIX", "DOMAIN-KEYWORD", "DOMAIN", "PROCESS-NAME",
                                "IP-CIDR", "GEOSITE", "GEOIP"};
                            for (std::size_t i = 0; i < kTypes.size(); ++i) {
                                if (kTypes[i] == r.rule_type) { ms.rule_type_idx = i; break; }
                            }
                            if (r.policy == "DIRECT") ms.rule_policy_idx = 0;
                            else if (r.policy == "REJECT") ms.rule_policy_idx = 1;
                            else {
                                for (std::size_t i = 0; i < vm.groups.size(); ++i) {
                                    if (vm.groups[i].name == r.policy) { ms.rule_policy_idx = i + 2; break; }
                                }
                            }
                        }
                    } catch (...) {
                    }
                } else if (ms.kind == UiModalKind::EditProxyBypass && ms.primary_value.empty()) {
                    ms.primary_value = settings.system_proxy_bypass;
                }
                vm.modal = std::move(ms);
            }
            schedule_ui_sync();
        };

        cbs.on_close_modal = [this]() {
            bool stop_qr = false;
            {
                std::lock_guard lk(mu);
                stop_qr = (vm.modal.kind == UiModalKind::LanQrTransfer);
                vm.modal = UiModalState{};
            }
            if (stop_qr) stop_lan_qr_transfer();
            else schedule_ui_sync();
        };

        cbs.on_open_context_menu = [this](UiContextMenuState cm) {
            {
                std::lock_guard lk(mu);
                vm.context_menu = std::move(cm);
            }
            schedule_ui_sync();
        };

        cbs.on_close_context_menu = [this]() {
            {
                std::lock_guard lk(mu);
                vm.context_menu = UiContextMenuState{};
            }
            schedule_ui_sync();
        };

        cbs.on_copy_text = [this](std::string s) {
            if (bridge.set_clipboard_text) bridge.set_clipboard_text(s);
            show_toast(std::string(tr("已复制到剪贴板", "Copied to clipboard")), false);
        };

        cbs.on_dismiss_toast = [this]() {
            {
                std::lock_guard lk(mu);
                vm.toast.visible = false;
            }
            schedule_ui_sync();
        };

        return cbs;
    }

    void import_backup_zip_path(const std::filesystem::path& zip_path) {
        auto r = import_backup_zip(zip_path, data_dir);
        if (!r) {
            show_toast(r.error(), true);
            return;
        }
        {
            std::lock_guard lk(mu);
            settings = load_settings(data_dir, host->target_platform());
            ProfileStore store(data_dir);
            if (auto list = store.list()) profiles = std::move(*list);
            refresh_active_yaml_cache_locked();
            refresh_sync_snapshots_locked();
            rebuild_vm_static_locked();
        }
        schedule_ui_sync();
        show_toast(std::string(tr("备份已恢复", "Backup restored")), false);
        start_core_async(true);
    }

    void on_android_vpn_state_changed(
        bool running,
        std::string_view ctrl,
        std::string_view secret,
        std::string_view version) {
        if (running) {
            KernelRunningInfo info;
            info.controller_addr = std::string(ctrl);
            info.secret = std::string(secret);
            info.version = version.empty() ? "Mihomo v1.19.36" : std::string(version);
            {
                std::lock_guard lk(mu);
                info.runtime_yaml_path = data_dir / "runtime.yaml";
            }
            // Attach running info FIRST so kernel.is_running() immediately returns true
            kernel.attach_running_info(info);

            bool need_streams = false;
            {
                std::lock_guard lk(mu);
                const auto* prev = running_info_locked();
                need_streams = !info.controller_addr.empty() &&
                               (!prev || prev->controller_addr != info.controller_addr ||
                                prev->secret != info.secret);
                kernel_state = kernel_state::Running{info};
                vm.core_running = true;
                vm.tun_enabled = true;
                vm.endpoint_status = UiCheckStatus::Ok;
                vm.last_kernel_error.clear();
                vm.kernel_version = info.version;
                vm.settings.kernel_version = format_kernel_version(info.version);
                save_runtime_state_locked();
            }
            if (!need_streams && !info.controller_addr.empty()) {
                std::lock_guard ws_lk(ws_mu);
                if (!ws_cancel || ws_cancel->load(std::memory_order_acquire)) {
                    need_streams = true;
                }
            }
            schedule_ui_sync();
            refresh_proxies_async(true);
            if (need_streams) {
                start_ws_streams(info);
            }
            return;
        }

        stop_ws_streams();
        kernel.clear_running_info();
        {
            std::lock_guard lk(mu);
            kernel_state = kernel_state::Stopped{};
            vm.core_running = false;
            vm.tun_enabled = false;
            vm.endpoint_status = vm.last_kernel_error.empty()
                                     ? UiCheckStatus::Pending
                                     : UiCheckStatus::Error;
            vm.download_speed = "0 B/s";
            vm.upload_speed = "0 B/s";
            vm.active_connections_count = 0;
            last_down_bps = 0;
            last_up_bps = 0;
            save_runtime_state_locked();
        }
        schedule_ui_sync();
    }

    void on_android_vpn_log(std::string_view level, std::string_view message) {
        if (message.empty()) return;
        const LogLevel lvl = parse_log_level(level);
        {
            std::lock_guard lk(mu);
            if (!vm.logs_paused) {
                logs_ring.push(UiLogRow{format_hms_now(), lvl, std::string(message)});
            }
            if (lvl == LogLevel::Error) {
                vm.last_kernel_error = std::string(message);
                if (!vm.core_running) {
                    vm.endpoint_status = UiCheckStatus::Error;
                }
            }
        }
        if (lvl == LogLevel::Error) {
            show_toast(std::string(message), true, 5500);
        } else {
            schedule_ui_sync();
        }
    }

    void on_per_app_result(TunScopeMode mode, std::vector<std::string> entries) {
        std::vector<TunScopeEntry> parsed;
        parsed.reserve(entries.size());
        for (const auto& pkg : entries) {
            const std::string clean = trim_copy(pkg);
            if (clean.empty()) continue;
            const bool dup = std::any_of(parsed.begin(), parsed.end(), [&](const TunScopeEntry& e) {
                return e.kind == TunScopeEntryKind::Process && iequals(e.value, clean);
            });
            if (!dup) {
                parsed.push_back(TunScopeEntry{TunScopeEntryKind::Process, clean, {}});
            }
        }
        {
            std::lock_guard lk(mu);
            settings.tun_scope_mode = mode;
            settings.tun_scope_entries = std::move(parsed);
            persist_settings_locked();
            project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml_cache);
        }
        schedule_ui_sync();
        hot_reload_core_async(false);
        show_toast(std::string(tr("分应用代理配置已更新", "Per-app proxy updated")), false);
    }

    void on_background_tick(int mask) {
        if (options.isolated) return;
        if ((mask & 1) != 0) {
            std::vector<std::string> ids;
            {
                std::lock_guard lk(mu);
                if (settings.auto_update_subscriptions) {
                    for (const auto& p : profiles) {
                        if (p.url && !trim_sv(*p.url).empty() && p.fusion_role != SubscriptionFusionRole::Excluded) {
                            ids.push_back(p.id);
                        }
                    }
                }
            }
            for (const auto& id : ids) update_profile_async(id, true);
        }
        if ((mask & 2) != 0) {
            monitors.notify_system_resume();
        }
        if ((mask & 4) != 0) {
            bool enabled = false;
            {
                std::lock_guard lk(mu);
                enabled = settings.auto_update_geodata;
            }
            if (enabled) update_geodata_now_async();
        }
    }

    void on_local_yaml_imported(std::string_view name, std::string_view yaml_raw) {
        const std::string raw_copy(yaml_raw);
        const std::string name_copy = trim_copy(name);
        pool.post([this, alive_tok = alive, name_copy, raw_copy]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            std::string yaml = raw_copy;
            if (auto converted = try_convert_uri_subscription_to_yaml(raw_copy)) {
                yaml = std::move(*converted);
            }
            if (auto valid = validate_clash_yaml(yaml); !valid) {
                show_toast(valid.error(), true, 4500);
                return;
            }
            std::filesystem::path dir;
            {
                std::lock_guard lk(mu);
                dir = data_dir;
            }
            ProfileStore store(dir);
            std::string final_name = name_copy.empty() ? std::string(tr("本地配置", "Local Profile")) : name_copy;
            auto saved = store.save_profile(std::nullopt, std::move(final_name), std::nullopt, yaml, std::nullopt, 24);
            if (!saved) {
                show_toast(saved.error(), true, 4500);
                return;
            }
            bool need_start = false;
            bool complete_onboarding = false;
            {
                std::lock_guard lk(mu);
                if (auto list = store.list()) profiles = std::move(*list);
                onboarding_imported_name = saved->name;
                complete_onboarding = !settings.onboarding_completed;
                const bool active_exists =
                    settings.active_profile_id &&
                    std::any_of(profiles.begin(), profiles.end(), [&](const ProfileEntry& p) {
                        return p.id == *settings.active_profile_id;
                    });
                if (!active_exists || profiles.size() == 1) {
                    settings.active_profile_id = saved->id;
                    need_start = true;
                }
                refresh_active_yaml_cache_locked();
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            if (complete_onboarding) {
                finish_onboarding();
            } else {
                schedule_ui_sync();
            }
            show_toast(std::format("{}{}", tr("已导入本地配置：", "Imported local profile: "), saved->name), false);
            if (need_start) start_core_async(true);
        });
    }

    void on_system_dark_changed(bool dark) {
        std::string preset;
        bool apply = false;
        {
            std::lock_guard lk(mu);
            if (settings.appearance_mode == AppearanceMode::System) {
                preset = resolve_preset_for_darkness(settings.theme_preset, dark);
                vm.settings.theme_preset = preset;
                apply = true;
            }
        }
        if (apply) {
            if (bridge.apply_theme) bridge.apply_theme(preset, AppearanceMode::System);
            schedule_ui_sync();
        }
    }
};

SessionController::SessionController(
    LaunchOptions options,
    UiBridge bridge,
    std::unique_ptr<PlatformHost> host)
    : impl_(std::make_unique<Impl>(
          std::move(options),
          std::move(bridge),
          std::move(host))) {}

SessionController::~SessionController() = default;

ui::WorkbenchState SessionController::initial_vm() const {
    std::lock_guard lock(impl_->mu);
    ui::WorkbenchState copy = impl_->vm;
    copy.traffic_history = impl_->traffic_ring.to_vector();
    copy.logs = impl_->logs_ring.to_vector();
    return copy;
}

ui::WorkbenchCallbacks SessionController::make_callbacks() {
    return impl_->make_callbacks();
}

void SessionController::start(void* main_hwnd) {
    impl_->start(main_hwnd);
}

void SessionController::handle_forwarded_args(const std::vector<std::string>& args) {
    impl_->handle_forwarded_args(args);
}

bool SessionController::should_close_window() {
    if (impl_->quitting.load(std::memory_order_acquire) ||
        impl_->options.capture_png.has_value()) {
        impl_->shutdown();
        return true;
    }
    bool hide = false;
    {
        std::lock_guard lock(impl_->mu);
        hide = impl_->settings.close_to_tray;
    }
    if (hide) {
        if (impl_->bridge.hide_window) impl_->bridge.hide_window();
        return false;
    }
    impl_->quitting.store(true, std::memory_order_release);
    impl_->shutdown();
    return true;
}

void SessionController::shutdown() {
    impl_->shutdown();
}

void SessionController::refresh_exit_ip() {
    impl_->refresh_exit_ip_async();
}

void SessionController::toggle_vpn_core() {
    impl_->toggle_vpn_core();
}

void SessionController::select_region_lock_apply(std::string region) {
    impl_->select_region_lock_apply(std::move(region));
}

void SessionController::update_geodata_now() {
    impl_->update_geodata_now_async();
}

void SessionController::on_android_vpn_state_changed(
    bool running,
    std::string_view controller_addr,
    std::string_view secret,
    std::string_view version) {
    impl_->on_android_vpn_state_changed(running, controller_addr, secret, version);
}

void SessionController::on_android_vpn_log(std::string_view level, std::string_view message) {
    impl_->on_android_vpn_log(level, message);
}

void SessionController::on_per_app_result(domain::TunScopeMode mode, std::vector<std::string> entries) {
    impl_->on_per_app_result(mode, std::move(entries));
}

void SessionController::on_background_tick(int mask) {
    impl_->on_background_tick(mask);
}

void SessionController::on_deep_link(std::string_view url) {
    impl_->handle_forwarded_args({std::string(url)});
}

void SessionController::on_local_yaml_imported(std::string_view name, std::string_view yaml) {
    impl_->on_local_yaml_imported(name, yaml);
}

void SessionController::on_backup_zip_picked(std::filesystem::path zip_path) {
    impl_->import_backup_zip_path(zip_path);
}

void SessionController::on_system_dark_changed(bool dark) {
    impl_->on_system_dark_changed(dark);
}

bool SessionController::is_quitting() const noexcept {
    return impl_->quitting.load(std::memory_order_acquire);
}

const LaunchOptions& SessionController::options() const noexcept {
    return impl_->options;
}

} // namespace cclash::app
