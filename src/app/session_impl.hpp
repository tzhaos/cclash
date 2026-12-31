#pragma once

#include <atomic>
#include <chrono>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <stop_token>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/app/session_controller.hpp"
#include "cclash/engine/clash_importer.hpp"
#include "cclash/engine/dns_prober.hpp"
#include "cclash/engine/lan_qr_sync.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/engine/traffic_stats.hpp"
#include "cclash/engine/webdav_sync.hpp"
#include "cclash/infra/os.hpp"
#include "cclash/infra/task_runner.hpp"

#include "node_latency.hpp"
#include "session_executor.hpp"
#include "session_runtime.hpp"
#include "subscription_monitors.hpp"

namespace cclash::app {

struct SessionController::Impl {
    LaunchOptions options;
    UiBridge bridge;
    std::unique_ptr<PlatformHost> host;
    SessionRuntime runtime{*host, options.isolated};
    engine::KernelEngine& kernel = runtime.kernel;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    std::atomic<bool> shutting_down{false};
    std::atomic<bool> quitting{false};
    std::atomic<bool> ui_sync_pending{false};
    std::uint64_t toast_seq = 0;

    std::filesystem::path data_dir;
    std::filesystem::path geodata_dir;
    std::optional<std::filesystem::path> core_exe;

    std::mutex mu;
    domain::AppSettings settings;
    std::vector<domain::ProfileEntry> profiles;
    ankerl::unordered_dense::set<std::string> pending_imports;
    std::string active_profile_yaml_cache;
    domain::KernelLifecycle kernel_state = domain::kernel_state::Stopped{};
    domain::UpdateLifecycle update_lifecycle = domain::update_state::Idle{};
    std::optional<domain::ReleaseUpdateInfo> last_update_info;
    std::optional<std::filesystem::path> pending_update_on_exit_installer;
    std::atomic<bool> live_update_triggered{false};
    domain::ProxiesSnapshot proxies_snap;
    std::uint64_t routing_revision = 0;
    struct CachedNodeDelay {
        std::uint32_t delay_ms = 0; // 0 = timeout, >0 = measured ms
        std::chrono::steady_clock::time_point updated_at{};
    };
    static constexpr auto kNodeDelayCacheTtl = std::chrono::minutes{15};
    ankerl::unordered_dense::map<std::string, CachedNodeDelay> node_delay_cache;
    std::stop_source latency_stop;
    std::atomic<bool> fixed_region_healing{false};
    std::optional<domain::ConnectionsSnapshot> last_connections_snap;
    std::optional<domain::DiagnosisReport> last_diag_report;
    bool favicons_fetching = false;
    std::vector<engine::DiscoveredExternalProfile> discovered_external_cache;
    ankerl::unordered_dense::map<std::string, engine::DnsProbeResult> dns_probe_cache;
    std::vector<engine::SyncSnapshotEntry> sync_snapshots_cache;
    std::vector<ui::UiTab> tab_history{ui::UiTab::Overview};
    std::size_t tab_history_idx = 0;

    infra::RingBuffer<ui::UiTrafficPoint, 60> traffic_ring;
    infra::RingBuffer<ui::UiLogRow, 500> logs_ring;
    std::uint64_t last_down_bps = 0;
    std::uint64_t last_up_bps = 0;
    ui::WorkbenchState vm;
    std::vector<domain::RepairAction> last_repairs;
    std::uint8_t onboarding_step = 0;
    std::string onboarding_imported_name;
    std::atomic<bool> update_cancel{false};
    std::atomic<uint32_t> consecutive_proxy_failures{0};
    std::unique_ptr<engine::LanQrTransferServer> lan_qr_server;
    std::atomic<std::uint64_t> lan_qr_seq{0};

    SubscriptionMonitors monitors;
    engine::TrafficStatsEngine traffic_stats;
    domain::StatsTimeRange stats_time_range = domain::StatsTimeRange::Today;
    domain::StatsTrafficScope stats_scope = domain::StatsTrafficScope::All;
    domain::StatsDimension stats_dimension = domain::StatsDimension::App;
    domain::StatsSortBy stats_sort_by = domain::StatsSortBy::TotalDesc;
    std::string stats_search;
    infra::TaskRunner pool{6};
    // Starting, stopping and reloading share runtime.yaml and the same kernel instance.
    SessionExecutor core_tasks;

    std::shared_ptr<std::atomic<bool>> ws_cancel;
    std::jthread ws_traffic;
    std::jthread ws_connections;
    std::jthread ws_logs;

    void* main_hwnd = nullptr;

    // Written only on the command worker, after the kernel acknowledges a change.
    std::optional<engine::RuntimeBundle> applied_bundle;

    enum class ReloadMode { IfRunning, CheckIfRunning, CheckOrStart, Start, ReconnectVpn, RemoveService };

    void sync_webdav_async(WebDavOperation operation, bool automatic);
    void refresh_profiles_async(std::vector<std::string> ids, bool scheduled, bool batch);
    bool apply_profile_change(engine::ProfileChange change,
        const std::vector<domain::ProfileEntry>& expected_profiles, const domain::AppSettings& expected_settings);

    Impl(
        LaunchOptions opts,
        UiBridge br,
        std::unique_ptr<PlatformHost> platform_host);
    ~Impl();
    [[nodiscard]] const domain::KernelRunningInfo* running_info_locked() const noexcept;
    void handle_forwarded_args(const std::vector<std::string>& args);
    void start(void* hwnd);
    void shutdown();
    ui::WorkbenchCallbacks make_callbacks();

    void set_active_yaml_locked(std::string yaml);
    void refresh_active_yaml_cache_locked();
    void refresh_sync_snapshots_locked();
    void refresh_stats_vm_locked();
    void init_storage_and_settings();
    void sync_background_jobs_locked();
    void refresh_geodata_status_locked();
    bool preferences_dirty = false;
    void persist_settings_locked(bool notify_sync = true);
    void flush_preferences();
    std::expected<void, std::string> write_preferences_locked() const;
    domain::KernelRuntimeState runtime_record(const domain::KernelRunningInfo& info,
        const domain::AppSettings& config, bool proxy_active) const;
    void save_runtime_state_locked();
    std::string effective_theme_preset_locked() const;
    void rebuild_vm_static_locked();
    bool navigate_to_tab_locked(ui::UiTab tab, bool push_history);
    void schedule_ui_sync();
    void show_toast(std::string msg, bool is_error = false, std::uint32_t duration_ms = 3200);
    void invalidate_route_locked();

    static std::string format_external_profile_meta(const engine::DiscoveredExternalProfile& item, bool already_exists);
    void project_external_profiles_locked();
    void refresh_external_profile_labels_locked();
    void import_profiles_async(std::vector<engine::ProfileDraft> drafts, std::size_t preferred = 0);
    void restore_archive_async(std::vector<std::uint8_t> bytes, bool manual_backup,
        std::optional<engine::WebDavRemoteMeta> remote, MonitorSnapshot before, std::string message);
    void finish_sync(std::string message = {}, bool error = false);
    void import_profile_async(std::string_view input, const std::string& name_override);
    void import_profile(const std::string& trimmed, const std::string& name_override);
    void update_profile_async(const std::string& id, bool silent_scheduled);
    void activate_profile(std::string id);
    bool import_selected_external_profiles_async(bool silent_if_none);
    void finish_onboarding();
    void bind_onboarding(ui::WorkbenchCallbacks& cbs);
    void bind_profiles(ui::WorkbenchCallbacks& cbs);
    void on_local_yaml_imported(std::string_view name, std::string_view yaml_raw);

    MonitorSnapshot monitor_snapshot_locked() const;
    std::optional<MonitorSnapshot> begin_sync();
    bool modify_profiles(std::function<bool(engine::ProfileChange&)> edit);
    void stop_lan_qr_transfer();
    void schedule_lan_qr_tick(std::uint64_t seq);
    void start_lan_qr_transfer_async();
    void import_lan_qr_zip_bytes_async(std::vector<std::uint8_t> zip_bytes);
    void bind_sync(ui::WorkbenchCallbacks& cbs);
    void bind_webdav(ui::WorkbenchCallbacks& cbs);
    void import_backup_zip_path(const std::filesystem::path& zip_path);

    void start_monitors();
    void commit_health_sweep(const std::string& active_id, const std::vector<engine::ProfileHealthUpdate>& updates);
    void on_background_tick(int mask);

    void stop_ws_streams();
    void check_core_after_stream_loss(std::shared_ptr<std::atomic<bool>> cancel);
    void start_ws_streams(const domain::KernelRunningInfo& info);

    void cancel_latency_locked();
    [[nodiscard]] std::string delay_cache_key_locked(std::string_view node_name) const;
    void prune_delay_cache_locked(std::chrono::steady_clock::time_point now);
    void record_node_delay_locked(
        std::string_view node_name,
        std::optional<std::uint32_t> delay_ms,
        std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now());
    void apply_cached_delays_locked(domain::ProxiesSnapshot& snap);
    void rebuild_groups_locked();
    void refresh_proxies_async(bool apply_primary_region_lock = false);
    void auto_heal_fixed_region_async(std::string group_name, std::uint64_t revision);
    void refresh_exit_ip_async();
    void select_node(const std::string& group, const std::string& node);
    void store_latency_locked(const std::string& name, std::uint32_t ms);
    void measure_node_async(std::string node);
    void measure_batch_async(LatencyScope scope);
    void bind_nodes(ui::WorkbenchCallbacks& cbs);

    void begin_start();
    void start_core_async();
    void start_core();
    void stop_core();
    void publish_running(const domain::KernelRunningInfo& info, const engine::KernelConfigSummary* observed = nullptr);
    void reconcile_runtime();
    std::expected<infra::RuntimeLock, std::string> lock_current_runtime();
    void report_core_failure(std::string error);
    void reset_runtime_locked();
    void stop_core_async();
    void toggle_vpn_core();
    void toggle_system_proxy(bool enable);
    void toggle_tun(bool enable);
    void set_tun(bool enable);
    void set_proxy_mode(domain::ProxyMode mode);
    void bind_kernel(ui::WorkbenchCallbacks& cbs);
    void on_android_vpn_state_changed(
        bool running,
        std::string_view ctrl,
        std::string_view secret,
        std::string_view version);
    void on_android_vpn_log(std::string_view level, std::string_view message);

    using ConfigEdit = std::function<void(domain::KernelSettings&)>;
    void edit_config(ConfigEdit edit, ReloadMode mode = ReloadMode::IfRunning, bool notify_sync = true);
    struct ProfileCommit {
        engine::ProfileChange& change;
        const std::vector<domain::ProfileEntry>& previous;
    };
    bool apply_config(const domain::AppSettings& before, domain::AppSettings next, ReloadMode mode,
        bool notify_sync, std::optional<ProfileCommit> profile_commit = std::nullopt);
    bool apply_edit(ConfigEdit edit, ReloadMode mode = ReloadMode::IfRunning, bool notify_sync = true);
    void apply_region_lock(ui::RegionLockChange change);
    void hot_reload_core_async(
        ReloadMode mode = ReloadMode::IfRunning,
        std::optional<ProfileActivation> activation = std::nullopt);
    void save_tun_scope(domain::TunScopeMode mode, std::vector<domain::TunScopeEntry> entries);
    void on_per_app_result(domain::TunScopeMode mode, std::vector<std::string> entries);

    void ensure_websites_initialized_locked();
    void run_diagnostics_async();
    void hydrate_cached_favicons_locked();
    void ensure_website_favicons_async();
    void probe_all_websites_async();
    void probe_single_website_async(const std::string& id);
    void run_repair_by_id(const std::string& id);
    void bind_diagnostics(ui::WorkbenchCallbacks& cbs);

    void update_geodata_now_async(bool silent = false);
    void check_app_update_async(bool silent);
    void start_app_update_download_async();
    void cancel_app_update_download();
    void ignore_app_update_version(std::string ver);
    void schedule_update_on_exit();
    void trigger_live_update_now();
    void bind_updates(ui::WorkbenchCallbacks& cbs);

    void copy_proxy_env(std::string_view shell);
    void bind_shell(ui::WorkbenchCallbacks& cbs);
    void bind_logs(ui::WorkbenchCallbacks& cbs);
    void bind_stats(ui::WorkbenchCallbacks& cbs);
    void bind_appearance(ui::WorkbenchCallbacks& cbs);
    void bind_overlays(ui::WorkbenchCallbacks& cbs);
    void on_system_dark_changed(bool dark);

    void add_direct_rule(std::string type, std::string target);
    void bind_rules(ui::WorkbenchCallbacks& cbs);
    void close_connections_async(std::optional<std::string> id);
    void bind_connections(ui::WorkbenchCallbacks& cbs);

    void bind_dns(ui::WorkbenchCallbacks& cbs);

    void bind_network(ui::WorkbenchCallbacks& cbs);
    void bind_tun(ui::WorkbenchCallbacks& cbs);
    void bind_subscriptions(ui::WorkbenchCallbacks& cbs);
};

} // namespace cclash::app
