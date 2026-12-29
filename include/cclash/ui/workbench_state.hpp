#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::ui {

enum class UiTab : std::uint8_t {
    Overview = 0,
    Nodes,
    Profiles,
    Rules,
    Dns,
    Connections,
    Stats,
    Diagnostics,
    Logs,
    Sync,
    Settings,
};

struct UiRulePackCard {
    std::string id;
    domain::RulePackCategory category = domain::RulePackCategory::All;
    std::string title;
    std::string subtitle;
    std::string search_keywords;
    std::string detail_line_1;
    std::string detail_line_2;
    domain::RulePackMode mode = domain::RulePackMode::Off;
    std::string resolved_policy;
    std::string display_policy;
    std::string policy_override;
};

struct UiNodeCard {
    std::string name;
    std::string display_name;
    std::string region_code;   // 2-letter uppercase: HK, JP, SG, TW, US, DE
    std::string protocol;      // e.g. "VLESS · UDP"
    std::int32_t delay_ms = 0; // >0 = ms, -1 = timeout, 0 = untested
    bool selected = false;
    bool udp = true;
    bool is_backup_sub = false;
};

struct UiGroupItem {
    std::string name;
    std::string display_name;  // Localized display title (raw `name` stays Mihomo API key)
    std::string type;          // Selector, URLTest, Fallback, etc.
    std::string now_node;
    std::string now_region_code;
    std::int32_t now_delay_ms = 0;
    bool is_auto = false;
    bool is_managed = false;
    std::vector<UiNodeCard> nodes;
    std::string fixed_node;    // Non-empty when an auto group (URLTest/Fallback) has a manual pin
};

struct UiExternalProfileItem {
    std::string id;
    std::string source_app;
    std::string name;
    std::string meta_text; // e.g. "28 节点" or "已存在"
    bool selected = false;
    bool already_exists = false;
};

struct UiDnsUpstreamRow {
    std::string id;
    std::string name;
    std::string address;
    std::string protocol_tag; // "DoH" | "DoT" | "UDP"
    bool enabled = true;
    bool builtin = true;
    bool probing = false;
    bool polluted = false;
    std::int32_t delay_ms = 0; // >0 ms, -1 timeout, 0 untested
};

struct UiDnsPageState {
    bool takeover_enabled = true;
    domain::DnsEnhancedMode enhanced_mode = domain::DnsEnhancedMode::FakeIp;
    bool respect_rules = true;
    domain::DnsRoutingStrategy strategy = domain::DnsRoutingStrategy::SmartConcurrent;
    bool probing_all = false;
    std::vector<UiDnsUpstreamRow> domestic;
    std::vector<UiDnsUpstreamRow> overseas;
    std::vector<std::string> fake_ip_filter;
};

using UiStatsTrendBar = domain::StatsTrendBar;
using UiStatsRow = domain::StatsRow;
using UiStatsPageState = domain::StatsSnapshot;

struct UiSyncSnapshotItem {
    std::string id;
    std::string title;
    bool is_cloud = false;
    bool is_latest = false;
    std::string summary;
    std::string time_text;
};

struct UiSyncPageState {
    bool configured = false;
    bool connected = false;
    bool busy = false;
    std::string url_display;
    bool scheduled_sync = false;
    std::uint32_t sync_interval_hours = 6;
    bool sync_on_change = false;
    bool sync_profiles = true;
    bool sync_rules = true;
    bool sync_dns = true;
    bool sync_local_settings = false;
    std::vector<UiSyncSnapshotItem> snapshots;
};

struct UiProfileItem {
    std::string id;
    std::string name;
    std::string url;
    bool is_local = false;
    bool active = false;
    std::uint32_t node_count = 0;
    std::string updated_text;     // e.g. "36 节点 · 12 分钟前更新"
    float quota_fraction = -1.0f; // < 0 means hide progress bar
    std::string quota_text;       // e.g. "36.2 / 100 GB"
    domain::SubscriptionFusionRole fusion_role = domain::SubscriptionFusionRole::Primary;
    domain::ProfileHealthStatus health;
    std::string health_badge_text; // e.g. "余 3.2 GB", "流量已用尽", "已到期", "地址失效"
};

struct UiConnectionRow {
    std::string id;
    std::string process;
    std::string host;
    std::string rule_text;      // e.g. "域名后缀 · anthropic.com" or "DOMAIN-SUFFIX · anthropic.com"
    std::string raw_rule_text;  // optional raw Mihomo rule string for bilingual search
    std::string region_code;    // empty if DIRECT
    std::string exit_node;      // e.g. "美国圣何塞 01" or "直连"/"DIRECT"
    bool is_direct = false;
    std::string traffic_text;   // e.g. "4.72 MB"
    std::string inspector_meta; // e.g. " · 160.79.104.10:443 · TCP · ↑ 128 KB ↓ 4.6 MB"
};

struct UiCustomRuleRow {
    std::string id;
    std::string rule_type; // raw Mihomo type: DOMAIN-SUFFIX, PROCESS-NAME, etc.
    std::string display_rule_type;
    std::string payload;   // raw payload
    std::string display_payload;
    std::string policy;    // raw policy: DIRECT, REJECT, group
    std::string display_policy;
    bool enabled = true;
};

struct UiRuleRow {
    std::uint32_t index = 0;
    std::string rule_type;
    std::string display_rule_type;
    std::string payload;
    std::string display_payload;
    std::string policy;
    std::string display_policy;
};

struct UiLogRow {
    std::string timestamp; // "15:24:01"
    domain::LogLevel level = domain::LogLevel::Info;
    std::string payload;
};

struct UiTrafficPoint {
    double download_bps = 0.0;
    double upload_bps = 0.0;
};

enum class UiCheckStatus : std::uint8_t {
    Ok = 0,
    Warning = 1,
    Error = 2,
    Running = 3,
    Pending = 4,
};

struct UiDiagnosticCheck {
    std::string label;
    std::string detail;
    bool detail_mono = false;
    std::string badge_text;
    UiCheckStatus status = UiCheckStatus::Ok;
    std::string region_code;
};

struct UiDiagnosticHop {
    std::string title;
    std::string summary;
    UiCheckStatus status = UiCheckStatus::Ok;
};

struct UiRepairButton {
    std::string id;
    std::string label;
    bool primary = true;
};

struct UiDiagnosticGroup {
    std::string title;
    std::string summary;
    bool is_error = false;
    std::vector<UiDiagnosticCheck> checks;
};

struct UiFaviconBitmap {
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::uint64_t cache_hash = 0;
    bool dark_glyph = false;
    std::shared_ptr<const std::vector<std::uint8_t>> bgra;

    [[nodiscard]] bool valid() const noexcept {
        return width > 0u && height > 0u && bgra &&
               bgra->size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u;
    }
};

struct UiWebsiteProbeCard {
    std::string id;
    std::string name;
    std::string host;
    domain::WebsiteCategory category = domain::WebsiteCategory::Domestic;
    bool overseas = false;
    domain::WebsiteProbeStatus status = domain::WebsiteProbeStatus::Untested;
    std::uint32_t latency_ms = 0;
    std::uint16_t http_status = 0;
    UiFaviconBitmap favicon{};
};

struct UiDiagnosticState {
    domain::DiagnosticsTab active_tab = domain::DiagnosticsTab::Link;
    domain::WebsiteCategory site_category = domain::WebsiteCategory::All;
    domain::WebsiteViewMode site_view_mode = domain::WebsiteViewMode::Cards;
    std::string site_search;
    bool websites_running = false;
    std::vector<UiWebsiteProbeCard> websites;

    std::string headline;
    std::uint32_t elapsed_ms = 0;
    UiCheckStatus overall_status = UiCheckStatus::Ok;
    bool running = false;
    std::vector<UiDiagnosticHop> hops;
    std::vector<UiRepairButton> repairs;
    std::vector<UiDiagnosticGroup> groups;
};

struct UiSettingsState {
    // 1. 外观 (Appearance)
    std::string theme_preset = "Fluent Light";
    domain::AppearanceMode appearance_mode = domain::AppearanceMode::Light;
    domain::Language language = domain::Language::ZhCn;
    bool localize_terms = true;

    // 2. 常规 (General)
    bool auto_start = false;
    bool silent_start = false;
    bool close_to_tray = true;
    bool register_clash_scheme = false;

    // 3. 系统代理 (System Proxy)
    bool system_proxy_guard = true;
    std::string system_proxy_bypass;

    // 4. 端口 (Ports)
    std::uint16_t mixed_port = 7897;
    bool socks_port_enabled = false;
    std::uint16_t socks_port = 7898;
    bool http_port_enabled = false;
    std::uint16_t http_port = 7899;
    bool allow_lan = false;

    // 5. 传输 (Transport)
    bool ipv6_enabled = false;
    bool tcp_concurrent = true;
    bool sniffer_enabled = true;
    domain::FindProcessMode find_process_mode = domain::FindProcessMode::Strict;
    std::string global_client_fingerprint = "chrome";
    bool unified_delay = true;
    std::string test_url = "https://www.gstatic.com/generate_204";

    // 6. TUN
    domain::TunStack tun_stack = domain::TunStack::Mixed;
    bool tun_strict_route = true;
    std::uint16_t tun_mtu = 9000;
    domain::TunScopeMode tun_scope_mode = domain::TunScopeMode::Global;
    std::uint32_t tun_scope_count = 0;
    bool service_installed = false;

    // 7. 订阅 (Subscription automation, default OFF)
    bool auto_update_subscriptions = false;
    std::uint32_t subscription_update_interval_hours = 24;
    bool auto_failover_backup = false;

    // 8. 路由 (Routing guards & multi-level fixed region lock)
    bool preflight_canary_enabled = true;
    domain::StickyGuardMode sticky_guard_mode = domain::StickyGuardMode::SameRegionFallback;
    domain::RegionLockScope region_lock_scope = domain::RegionLockScope::CurrentSubscription;
    domain::RegionLockSwitchMode region_lock_switch = domain::RegionLockSwitchMode::FailoverOnly;
    domain::RegionLockExhaustedPolicy region_lock_exhausted = domain::RegionLockExhaustedPolicy::StrictBlock;
    std::string sticky_target_region;
    std::string primary_locked_region;
    bool disconnect_on_switch = true;
    bool hide_timeout_nodes = false;

    // 9. 更新 (Updates)
    bool auto_check_app_update = true;
    std::uint32_t app_update_interval_hours = 24;
    bool auto_update_geodata = false;
    std::uint32_t geodata_update_interval_hours = 72;

    // 10. 内核 (Kernel)
    domain::LogLevel core_log_level = domain::LogLevel::Info;

    // WebDAV summary fields (mirrored for modal/status)
    bool webdav_configured = false;
    bool webdav_connected = false;
    bool webdav_auto_sync = false;
    std::string webdav_status_text = "未配置";
    std::string webdav_url;
    std::string webdav_username;

    std::string geo_version = "2026-12";
    std::string app_version = "cclash v0.2.4";
    std::string kernel_version = "Mihomo v1.19.36";
    domain::UpdateLifecycle update_state = domain::update_state::Idle{};
    std::optional<domain::ReleaseUpdateInfo> last_update_info;
    std::string global_yaml_override;
};

enum class UiModalKind : std::uint8_t {
    None = 0,
    ImportProfile = 1,
    EditProfile = 2,
    EditRule = 3,
    EditYamlOverride = 4,
    EditTunScope = 5,
    EditWebDav = 6,
    EditProxyBypass = 7,
    AppUpdate = 8,
    LanQrTransfer = 9,
};

struct UiModalState {
    UiModalKind kind = UiModalKind::None;
    std::string editing_id{};
    std::string primary_value{};
    std::string secondary_value{};
    std::string tertiary_value{};
    std::size_t rule_type_idx = 0;
    std::size_t rule_policy_idx = 0;
    bool busy = false;
    std::string error_text{};
    std::string info_text{};
};

enum class UiContextMenuKind : std::uint8_t {
    None = 0,
    Node = 1,
    Connection = 2,
    Profile = 3,
    Rule = 4,
    Endpoint = 5,
    RulePackPolicy = 6,
    StatsItem = 7,
};

struct UiContextMenuState {
    UiContextMenuKind kind = UiContextMenuKind::None;
    std::string target_id;
    std::string target_label;
    std::string target_secondary;
    float anchor_x = 0.0f;
    float anchor_y = 0.0f;
};

struct UiToast {
    bool visible = false;
    std::string message;
    bool is_error = false;
};

struct UiRouteTestResult {
    std::string query;
    bool has_result = false;
    std::string rule_type;
    std::string rule_payload;
    std::string display_rule;
    std::string policy;
    std::string display_policy;
    bool is_direct = false;
    std::int64_t elapsed_us = 0;
};

struct UiLanQrState {
    bool active = false;
    std::string uri;
    std::string host_label;
    int remaining_secs = 0;
    int qr_size = 0;
    std::vector<std::uint8_t> qr_modules;
    bool consumed = false;
    std::string error_text;
};

struct WorkbenchState {
    UiTab active_tab = UiTab::Overview;
    domain::SidebarMode sidebar_mode = domain::SidebarMode::Expanded;
    bool can_go_back = false;
    bool can_go_forward = false;
    bool has_profiles = true;
    bool system_lang_is_zh = true;

    // Full-Window Windows 11 OOBE First-Run Initialization (CCL-16)
    bool onboarding_active = false;
    std::uint8_t onboarding_step = 0; // 0: 语言与外观, 1: 接入订阅, 2: 分流偏好, 3: 启动就绪
    std::string onboarding_imported_name;

    // Core & Proxy Status
    bool core_running = true;
    bool system_proxy = true;
    bool tun_enabled = false;
    domain::TunScopeMode tun_scope_mode = domain::TunScopeMode::Global;
    domain::ProxyMode proxy_mode = domain::ProxyMode::Rule;
    std::string kernel_version = "Mihomo v1.19.36";
    std::string last_kernel_error;
    std::uint16_t mixed_port = 7897;
    UiCheckStatus endpoint_status = UiCheckStatus::Ok;

    // Live Traffic & Active Chain (Overview / CCL-01, CCL-02, CCL-14)
    std::string download_speed = "4.82 MB/s";
    std::string upload_speed = "312 KB/s";
    std::string sparkline_peak_label = "5 MB/s";
    std::uint32_t active_connections_count = 14;
    std::string total_traffic = "1.84 GB";
    std::vector<UiTrafficPoint> traffic_history;

    std::string exit_region_code = "JP";
    std::string exit_node_name = "日本东京 01";
    std::int32_t exit_delay_ms = 38;
    std::string exit_ip_text = "103.152.220.48 · Tokyo";
    domain::ProfileHealthStatus active_profile_health;
    std::string active_profile_id;
    std::string active_profile_url;
    std::string active_profile_name = "Nebula Pro";
    float active_profile_quota_fraction = 0.362f;
    std::string active_profile_quota_text = "36.2 / 100 GB";
    std::string active_profile_expiry_text;
    bool has_healthy_backup = false;
    bool multi_sub_enabled = false;

    // Policy Groups & Nodes
    std::string selected_group = "节点选择";
    std::string region_filter; // empty = All
    domain::SortMode sort_mode = domain::SortMode::Latency;
    bool hide_timeout_nodes = false;
    std::string nodes_search;
    bool speedtest_running = false;
    std::uint32_t speedtest_total = 0;
    std::uint32_t speedtest_completed = 0;
    std::string speedtest_group;
    bool refreshing_exit_ip = false;
    bool refreshing_profile = false;
    std::vector<std::string> testing_nodes;
    std::vector<UiGroupItem> groups;
    std::vector<std::pair<std::string, std::size_t>> sticky_regions; // (region_code, node_count)
    std::uint32_t region_lock_sub_count = 1;

    // Profiles & Explicit-Consent External Clash Importer (strictly unscanned by default)
    bool profiles_grid_view = false;
    std::vector<UiProfileItem> profiles;
    std::uint8_t import_tab = 0; // 0: 链接与本地, 1: 其他 Clash 软件
    bool external_scan_consented = false;
    bool external_scan_busy = false;
    std::vector<UiExternalProfileItem> external_profiles;

    // Connections
    std::string connections_search;
    bool connections_paused = false;
    std::string selected_connection_id;
    std::vector<UiConnectionRow> connections;

    // Rules (3-Stage Pipeline: Custom -> Builtin -> Subscription)
    domain::RulesTab rules_tab = domain::RulesTab::Builtin;
    bool custom_rules_enabled = true;
    bool builtin_rules_enabled = true;
    bool subscription_rules_enabled = true;
    domain::RulePackCategory builtin_category = domain::RulePackCategory::All;
    domain::BuiltinViewMode builtin_view_mode = domain::BuiltinViewMode::Cards;
    domain::BuiltinDetailLevel builtin_detail_level = domain::BuiltinDetailLevel::Compact;
    std::string rules_search;
    std::vector<UiRulePackCard> rule_packs;
    std::vector<UiCustomRuleRow> custom_rules;
    std::shared_ptr<const std::vector<UiRuleRow>> subscription_rules;

    // TUN Scope
    std::vector<domain::TunScopeEntry> tun_scope_entries;
    std::vector<std::string> running_processes;

    // Logs (std::nullopt = All)
    std::optional<domain::LogLevel> log_filter;
    std::string logs_search;
    bool logs_paused = false;
    std::optional<std::size_t> selected_log_index;
    std::vector<UiLogRow> logs;

    // Diagnostics
    UiDiagnosticState diag;

    // Dedicated Smart DNS Page
    UiDnsPageState dns_page;

    // Dedicated Sync & Snapshots Page
    UiSyncPageState sync_page;

    // Dedicated Traffic Analytics (Stats) Page
    UiStatsPageState stats;

    // Settings
    UiSettingsState settings;

    // Transient UI Overlays
    UiRouteTestResult route_test;
    UiLanQrState lan_qr;
    UiModalState modal;
    UiContextMenuState context_menu;
    UiToast toast;

    // Fine-grained busy indicators for UI motion feedback
    std::vector<std::string> refreshing_profile_ids;
    bool refreshing_all_profiles = false;
    bool geodata_updating = false;
};

struct WorkbenchCallbacks {
    // Shell & Window
    std::function<void(UiTab)> on_select_tab;
    std::function<void()> on_nav_back;
    std::function<void()> on_nav_forward;
    std::function<void()> on_cycle_sidebar;
    std::function<void()> on_toggle_light_dark;
    std::function<void()> on_close_requested;
    std::function<void(std::string_view)> on_copy_proxy_env; // "powershell" | "bash" | "cmd"

    // OOBE First-Run Initialization
    std::function<void(std::uint8_t)> on_set_onboarding_step;
    std::function<void()> on_onboarding_skip_step;
    std::function<void()> on_onboarding_next_or_finish;
    std::function<void()> on_skip_onboarding_all;
    std::function<void()> on_reopen_onboarding;

    // Core & Proxy Control
    std::function<void()> on_start_core;
    std::function<void()> on_stop_core;
    std::function<void()> on_toggle_vpn_core;
    std::function<void(bool)> on_toggle_system_proxy;
    std::function<void(bool)> on_toggle_tun;
    std::function<void(domain::ProxyMode)> on_set_proxy_mode;
    std::function<void()> on_refresh_exit_ip;
    std::function<void()> on_refresh_proxies;
    std::function<void()> on_refresh_active_profile;
    std::function<void()> on_switch_healthy_backup;

    // Nodes & Policy Groups
    std::function<void(std::string)> on_select_group;
    std::function<void(std::string, std::string)> on_select_node;
    std::function<void(std::string)> on_clear_fixed_node;
    std::function<void(std::string)> on_set_region_filter;
    std::function<void()> on_cycle_sort_mode;
    std::function<void(bool)> on_toggle_hide_timeout;
    std::function<void(std::string)> on_test_group_latency;
    std::function<void(std::string)> on_test_single_node;
    std::function<void()> on_test_active_view;
    std::function<void()> on_test_all_groups;
    std::function<void(std::string)> on_nodes_search_changed;

    // Profiles & Explicit-Consent External Clash Importer
    std::function<void(std::string, std::string)> on_import_profile; // url_or_uri, name
    std::function<void()> on_import_local_file;
    std::function<void(std::uint8_t)> on_set_import_tab;
    std::function<void()> on_consent_scan_external_clash;
    std::function<void()> on_pick_external_clash_dir;
    std::function<void(std::string, bool)> on_toggle_external_profile_select;
    std::function<void()> on_confirm_import_external_profiles;
    std::function<void(std::string, std::string, std::string)> on_edit_profile; // id, url, name
    std::function<void(std::string)> on_activate_profile;
    std::function<void(std::string)> on_update_profile;
    std::function<void()> on_update_all_profiles;
    std::function<void(std::string)> on_delete_profile;
    std::function<void(std::string, int)> on_reorder_profile; // id, delta (-1 or +1)
    std::function<void(std::string)> on_export_profile_yaml;
    std::function<void(bool)> on_set_profiles_grid_view;
    std::function<void(bool)> on_set_multi_sub_enabled;
    std::function<void(std::string, domain::SubscriptionFusionRole)> on_set_profile_fusion_role;

    // Connections
    std::function<void(std::string)> on_connections_search_changed;
    std::function<void(bool)> on_toggle_connections_paused;
    std::function<void()> on_close_all_connections;
    std::function<void(std::string)> on_select_connection;
    std::function<void(std::string)> on_close_connection;
    std::function<void(std::string)> on_test_route;
    std::function<void()> on_clear_route_test;
    std::function<void(std::string)> on_direct_app_from_connection;
    std::function<void(std::string)> on_direct_domain_from_connection;
    std::function<void()> on_start_lan_qr_transfer;
    std::function<void()> on_stop_lan_qr_transfer;
    std::function<void(std::vector<std::uint8_t>)> on_import_lan_qr_zip_bytes;
    std::function<void(std::string, std::string, std::string)> on_quick_add_rule; // type, payload, policy

    // Rules (3-Stage Pipeline)
    std::function<void(domain::RulesTab)> on_set_rules_tab;
    std::function<void(bool)> on_toggle_custom_rules_stage;
    std::function<void(bool)> on_toggle_builtin_rules_stage;
    std::function<void(bool)> on_toggle_subscription_rules_stage;
    std::function<void(domain::RulePackCategory)> on_set_builtin_category;
    std::function<void(domain::BuiltinViewMode)> on_set_builtin_view_mode;
    std::function<void(domain::BuiltinDetailLevel)> on_set_builtin_detail_level;
    std::function<void()> on_reset_builtin_rules;
    std::function<void(std::string)> on_rules_search_changed;
    std::function<void(std::string, domain::RulePackMode)> on_set_rule_pack_mode;
    std::function<void(std::string, std::string)> on_set_rule_pack_policy;
    std::function<void(UiCustomRuleRow)> on_save_custom_rule;
    std::function<void(std::string, bool)> on_toggle_custom_rule;
    std::function<void(std::string, int)> on_reorder_custom_rule;
    std::function<void(std::string)> on_delete_custom_rule;

    // Logs
    std::function<void(std::optional<domain::LogLevel>)> on_set_log_filter;
    std::function<void(std::string)> on_logs_search_changed;
    std::function<void(bool)> on_toggle_logs_paused;
    std::function<void()> on_clear_logs;
    std::function<void(std::size_t)> on_select_log;

    // Diagnostics
    std::function<void()> on_run_diagnostics;
    std::function<void(std::string)> on_run_repair;
    std::function<void(domain::DiagnosticsTab)> on_diag_set_tab;
    std::function<void(domain::WebsiteCategory)> on_diag_set_site_category;
    std::function<void(domain::WebsiteViewMode)> on_diag_set_site_view_mode;
    std::function<void(std::string)> on_diag_site_search_changed;
    std::function<void()> on_diag_probe_websites;
    std::function<void(std::string)> on_diag_probe_single_website;

    // Dedicated Smart DNS Page
    std::function<void(bool)> on_dns_set_takeover;
    std::function<void(domain::DnsEnhancedMode)> on_dns_set_enhanced_mode;
    std::function<void(bool)> on_dns_set_respect_rules;
    std::function<void(domain::DnsRoutingStrategy)> on_dns_set_strategy;
    std::function<void()> on_dns_run_probe;
    std::function<void(std::string, bool)> on_dns_toggle_upstream; // id, enabled
    std::function<void(bool, std::string, std::string, std::string)> on_dns_add_upstream; // is_domestic, name, address, protocol_tag
    std::function<void(std::string)> on_dns_remove_upstream; // id
    std::function<void(std::string)> on_dns_add_fakeip_filter;
    std::function<void(std::string)> on_dns_remove_fakeip_filter;
    std::function<void()> on_dns_reset_fakeip_filter;

    // Dedicated Sync & Snapshots Page
    std::function<void(bool)> on_sync_set_scheduled;
    std::function<void(std::uint32_t)> on_sync_set_interval_hours;
    std::function<void(bool)> on_sync_set_on_change;
    std::function<void(std::string, bool)> on_sync_toggle_scope; // "profiles"|"rules"|"dns"|"local", enabled
    std::function<void(std::string)> on_sync_restore_snapshot;
    std::function<void(std::string)> on_sync_export_snapshot;
    std::function<void(std::string)> on_sync_delete_snapshot;

    // Dedicated Traffic Analytics (Stats) Page
    std::function<void(domain::StatsTimeRange)> on_stats_set_time_range;
    std::function<void(domain::StatsTrafficScope)> on_stats_set_scope;
    std::function<void(domain::StatsDimension)> on_stats_set_dimension;
    std::function<void()> on_stats_cycle_sort;
    std::function<void(std::string)> on_stats_search_changed;
    std::function<void()> on_stats_clear;

    // Settings (Lean 10-Section) & WebDAV
    std::function<void(std::string)> on_select_theme_preset;
    std::function<void(domain::AppearanceMode)> on_select_appearance_mode;
    std::function<void(domain::Language)> on_select_language;
    std::function<void(bool)> on_set_localize_terms;
    std::function<void(bool)> on_set_auto_start;
    std::function<void(bool)> on_set_silent_start;
    std::function<void(bool)> on_set_close_to_tray;
    std::function<void(bool)> on_set_system_proxy_guard;
    std::function<void(std::string)> on_save_proxy_bypass;
    std::function<void()> on_uwp_loopback_exempt;
    std::function<void(std::uint16_t)> on_set_mixed_port;
    std::function<void(bool)> on_set_socks_port_enabled;
    std::function<void(std::uint16_t)> on_set_socks_port;
    std::function<void(bool)> on_set_http_port_enabled;
    std::function<void(std::uint16_t)> on_set_http_port;
    std::function<void(bool)> on_set_allow_lan;
    std::function<void(bool)> on_set_ipv6_enabled;
    std::function<void(bool)> on_set_tcp_concurrent;
    std::function<void(bool)> on_set_sniffer_enabled;
    std::function<void(domain::FindProcessMode)> on_set_find_process_mode;
    std::function<void(std::string)> on_set_client_fingerprint;
    std::function<void(bool)> on_set_unified_delay;
    std::function<void(std::string)> on_set_test_url;
    std::function<void(domain::TunStack)> on_set_tun_stack;
    std::function<void(bool)> on_set_tun_strict_route;
    std::function<void(std::uint16_t)> on_set_tun_mtu;
    std::function<void(domain::TunScopeMode)> on_set_tun_scope_mode;
    std::function<void()> on_open_tun_scope_modal;
    std::function<void(domain::TunScopeMode, std::vector<domain::TunScopeEntry>)> on_save_tun_scope;
    std::function<void(bool)> on_toggle_service_mode;
    std::function<void(bool)> on_set_auto_update_subscriptions;
    std::function<void(std::uint32_t)> on_set_subscription_update_interval;
    std::function<void(bool)> on_set_auto_failover_backup;
    std::function<void(bool)> on_set_preflight_canary;
    std::function<void(domain::StickyGuardMode)> on_set_sticky_guard_mode;
    std::function<void(domain::RegionLockScope)> on_set_region_lock_scope;
    std::function<void(domain::RegionLockSwitchMode)> on_set_region_lock_switch;
    std::function<void(domain::RegionLockExhaustedPolicy)> on_set_region_lock_exhausted;
    std::function<void(std::string)> on_set_sticky_target_region;
    std::function<void(std::string)> on_toggle_primary_region_lock;
    std::function<void(std::string)> on_select_region_lock_apply;
    std::function<void(bool)> on_set_auto_check_app_update;
    std::function<void(std::uint32_t)> on_set_app_update_interval;
    std::function<void(bool)> on_set_auto_update_geodata;
    std::function<void(std::uint32_t)> on_set_geodata_update_interval;
    std::function<void(domain::LogLevel)> on_set_core_log_level;
    std::function<void()> on_update_geodata;
    std::function<void()> on_open_config_dir;
    std::function<void()> on_export_backup;
    std::function<void()> on_restore_backup;
    std::function<void()> on_check_update;
    std::function<void()> on_open_update_panel;
    std::function<void()> on_start_update_download;
    std::function<void()> on_cancel_update_download;
    std::function<void(std::string)> on_ignore_update_version;
    std::function<void()> on_install_update_now;
    std::function<void()> on_install_update_on_exit;
    std::function<void(bool)> on_set_disconnect_on_switch;
    std::function<void(bool)> on_set_register_clash_scheme;
    std::function<void(std::string)> on_save_yaml_override;

    std::function<void(std::string, std::string, std::string)> on_save_webdav_config;
    std::function<void(std::string, std::string, std::string)> on_test_webdav_config;
    std::function<void(bool)> on_set_webdav_auto_sync;
    std::function<void()> on_webdav_push;
    std::function<void()> on_webdav_pull;

    // Floating Panels, Context Menus & Toast
    std::function<void(UiModalState)> on_open_modal;
    std::function<void()> on_close_modal;
    std::function<void(UiContextMenuState)> on_open_context_menu;
    std::function<void()> on_close_context_menu;
    std::function<void(std::string)> on_copy_text;
    std::function<void()> on_dismiss_toast;
};

} // namespace cclash::ui
