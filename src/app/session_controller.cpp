#include "cclash/app/session_controller.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <filesystem>
#include <format>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <variant>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "caffe/os.hpp"
#include "cclash/domain/rules.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/clash_importer.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/dns_prober.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/mihomo_client.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/engine/webdav_sync.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/task_runner.hpp"
#include "cclash/infra/win_os.hpp"
#include "cclash/ui/i18n.hpp"
#include "cclash/ui/tray_host.hpp"

#include "subscription_monitors.hpp"
#include "vm_projector.hpp"

namespace cclash::app {

namespace {

using namespace cclash::domain;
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

} // namespace

struct SessionController::Impl {
    LaunchOptions options;
    UiBridge bridge;
    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    std::atomic<bool> shutting_down{false};
    std::atomic<bool> quitting{false};
    std::atomic<bool> ui_sync_pending{false};
    std::atomic<std::uint64_t> toast_seq{0};

    std::filesystem::path data_dir;
    std::optional<std::filesystem::path> core_exe;
    bool using_tun_service = false;

    std::mutex mu;
    ClashSettings settings;
    std::vector<ProfileEntry> profiles;
    std::string active_profile_yaml_cache;
    KernelLifecycle kernel_state = kernel_state::Stopped{};
    UpdateLifecycle update_lifecycle = update_state::Idle{};
    ProxiesSnapshot proxies_snap;
    std::optional<ConnectionsSnapshot> last_connections_snap;
    std::optional<DiagnosisReport> last_diag_report;
    std::vector<DiscoveredExternalProfile> discovered_external_cache;
    ankerl::unordered_dense::map<std::string, DnsProbeResult> dns_probe_cache;
    std::vector<SyncSnapshotEntry> sync_snapshots_cache;
    std::vector<UiTab> tab_history{UiTab::Overview};
    std::size_t tab_history_idx = 0;

    RingBuffer<UiTrafficPoint, 60> traffic_ring;
    RingBuffer<UiLogRow, 500> logs_ring;
    WorkbenchVm vm;
    std::vector<RepairAction> last_repairs;
    std::uint8_t onboarding_step = 0;
    std::string onboarding_imported_name;
    std::atomic<bool> update_cancel{false};
    std::atomic<uint32_t> consecutive_proxy_failures{0};

    ClashCoreManager core_mgr;
    SystemProxyController sys_proxy;
    ClashTrayHost tray;
    SubscriptionMonitors monitors;
    TaskRunner pool{4};

    std::mutex ws_mu;
    std::shared_ptr<std::atomic<bool>> ws_cancel;
    std::jthread ws_traffic;
    std::jthread ws_connections;
    std::jthread ws_logs;

    void* main_hwnd = nullptr;

    Impl(LaunchOptions opts, UiBridge br)
        : options(std::move(opts)), bridge(std::move(br)) {
        vm.core_running = false;
        vm.system_proxy = false;
        vm.tun_enabled = false;
        vm.endpoint_status = UiCheckStatus::Pending;
        vm.dl_speed = "0 B/s";
        vm.ul_speed = "0 B/s";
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

    [[nodiscard]] const CoreRunningInfo* running_info_locked() const noexcept {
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

    void init_storage_and_settings() {
        std::lock_guard lock(mu);
        if (options.isolated) {
            std::error_code ec;
            const auto base = std::filesystem::temp_directory_path(ec);
            const auto ts = std::chrono::steady_clock::now().time_since_epoch().count();
            data_dir = base / std::format("cclash-isolated-{}-{}", ts, g_isolated_seq.fetch_add(1));
            std::filesystem::create_directories(data_dir, ec);
            settings = ClashSettings{};
            if (auto port = allocate_free_loopback_port()) {
                settings.mixed_port = *port;
            }
            settings.system_proxy_enabled = false;
            settings.tun_enabled = false;
            settings.autostart = false;
            settings.register_clash_scheme = false;
            settings.auto_start_core = true;
            settings.onboarding_completed = !options.force_oobe;
        } else {
            data_dir = default_data_dir();
            settings = load_settings(data_dir);
            if (options.force_oobe) {
                settings.onboarding_completed = false;
            }
            settings.autostart = is_autostart_enabled();
            settings.register_clash_scheme = is_clash_scheme_registered();
        }

        set_ui_lang(settings.language);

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
        ClashRuntimeState rt;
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
        const bool svc_installed =
            (!options.isolated) && (query_tun_service_status() != TunServiceStatus::NotInstalled);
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
            });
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
            vm.settings.service_installed =
                (!options.isolated) && (query_tun_service_status() != TunServiceStatus::NotInstalled);
        } else if (tab == UiTab::Sync) {
            refresh_sync_snapshots_locked();
            project_sync_page(vm, settings.webdav, sync_snapshots_cache);
        }
        return (tab == UiTab::Diagnostics && vm.diag.groups.empty() && !vm.diag.running);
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
            WorkbenchVm vm_copy;
            TrayStateSnapshot tray_snap;
            {
                std::lock_guard lock(mu);
                vm_copy = vm;
                vm_copy.traffic_history = traffic_ring.to_vector();
                vm_copy.logs = logs_ring.to_vector();
                tray_snap = build_tray_snapshot(vm, settings);
            }
            if (bridge.apply_vm) bridge.apply_vm(vm_copy);
            tray.update_state(std::move(tray_snap));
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
        ClashSettings st_copy;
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

    std::optional<ClashApiClient> current_api_client() {
        std::string addr;
        std::string secret;
        {
            std::lock_guard lock(mu);
            const auto* info = running_info_locked();
            if (!info) return std::nullopt;
            addr = info->controller_addr;
            secret = info->secret;
        }
        auto cli = ClashApiClient::create(addr, secret);
        if (!cli) return std::nullopt;
        return std::move(*cli);
    }

    struct ActiveYamlBundle {
        std::string primary_yaml;
        std::vector<FusedSubscriptionSource> extra_sources;
        bool primary_health_unusable = false;
    };

    ActiveYamlBundle gather_active_yaml_bundle() {
        ClashSettings st_copy;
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
                if (p.fusion_role == SubFusionRole::Excluded) continue;
                if (auto y = store.read_yaml(p.id); y && !y->empty()) {
                    bundle.extra_sources.push_back(FusedSubscriptionSource{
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

    void start_ws_streams(const CoreRunningInfo& info) {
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
                    auto tick = json::parse_traffic_yyjson(frame);
                    if (!tick) return;
                    const auto now = std::chrono::steady_clock::now();
                    {
                        std::lock_guard lk(mu);
                        vm.dl_speed = format_speed(tick->down_bps);
                        vm.ul_speed = format_speed(tick->up_bps);
                        traffic_ring.push(UiTrafficPoint{
                            static_cast<double>(tick->down_bps),
                            static_cast<double>(tick->up_bps),
                        });
                        double peak = 1024.0;
                        for (std::size_t i = 0; i < traffic_ring.size(); ++i) {
                            const auto& pt = traffic_ring[i];
                            peak = std::max({peak, pt.down_bps, pt.up_bps});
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
            while (!cancel->load(std::memory_order_acquire) && alive_tok->load(std::memory_order_acquire)) {
                (void)stream_ws_text_frames(cfg, *cancel, [&](std::string_view frame) {
                    if (cancel->load(std::memory_order_acquire)) return;
                    const auto now = std::chrono::steady_clock::now();
                    if (now - last_ui < std::chrono::milliseconds(850)) return;
                    auto snap = json::parse_connections_yyjson(frame);
                    if (!snap) return;
                    last_ui = now;

                    std::lock_guard lk(mu);
                    vm.active_connections_count = static_cast<std::uint32_t>(snap->connections.size());
                    vm.total_traffic = format_bytes(snap->download_total + snap->upload_total);
                    if (!vm.connections_paused) {
                        const bool loc_zh = settings.localize_terms && is_zh();
                        vm.connections = project_connections(*snap, loc_zh);
                        last_connections_snap = std::move(*snap);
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
                    auto entry = json::parse_log_yyjson(frame);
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

    void refresh_proxies_async() {
        pool.post([this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            auto api = current_api_client();
            if (!api) return;
            if (auto snap = api->get_proxies()) {
                std::lock_guard lk(mu);
                proxies_snap = std::move(*snap);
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
            ClashSettings st_copy;
            std::filesystem::path dir;
            std::optional<std::filesystem::path> exe_path;
            {
                std::lock_guard lk(mu);
                kernel_state = kernel_state::Starting{};
                st_copy = settings;
                dir = data_dir;
                exe_path = core_exe;
            }

            if (!exe_path) {
                if (auto probed = discover_existing_core(dir, st_copy.core_path)) {
                    exe_path = probed->path;
                    std::lock_guard lk(mu);
                    core_exe = probed->path;
                }
            }
            if (!exe_path) {
                {
                    std::lock_guard lk(mu);
                    kernel_state = kernel_state::Fault{"Bundled Mihomo core not found"};
                }
                show_toast(std::string(tr("未找到内置 Mihomo 内核", "Bundled Mihomo core not found")), true);
                return;
            }

            ensure_bundled_geodata_seeded(*exe_path, dir);
            stop_ws_streams();
            if (using_tun_service) {
                (void)client_service_stop_core();
                using_tun_service = false;
            }
            core_mgr.stop();

            const auto bundle = gather_active_yaml_bundle();
            std::expected<CoreRunningInfo, std::string> started = std::unexpected(std::string("not started"));
            std::optional<std::string> tun_fallback_error;
            const bool elevated = is_process_elevated();
            const bool can_use_service =
                !options.isolated && st_copy.tun_enabled && !elevated &&
                (query_tun_service_status() == TunServiceStatus::Running);
            if (can_use_service) {
                started = client_service_start_core(
                    *exe_path,
                    dir,
                    bundle.primary_yaml,
                    st_copy,
                    bundle.extra_sources,
                    bundle.primary_health_unusable);
                if (started) {
                    using_tun_service = true;
                } else {
                    tun_fallback_error = started.error();
                }
            }
            if (!started) {
                if (st_copy.tun_enabled && !elevated) {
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
                started = core_mgr.start(
                    *exe_path,
                    dir,
                    bundle.primary_yaml,
                    st_copy,
                    bundle.extra_sources,
                    bundle.primary_health_unusable);
            }

            if (!started) {
                {
                    std::lock_guard lk(mu);
                    kernel_state = kernel_state::Fault{started.error()};
                    vm.core_running = false;
                    vm.endpoint_status = UiCheckStatus::Error;
                    vm.kernel_version = std::string(tr("内核启动失败", "Core start failed"));
                }
                schedule_ui_sync();
                show_toast(started.error(), true);
                return;
            }

            CoreRunningInfo info = *started;
            if (!options.isolated) {
                const std::string synthesized = synthesize_runtime_yaml(
                    bundle.primary_yaml, st_copy, info.controller_addr, info.secret,
                    bundle.extra_sources, bundle.primary_health_unusable);
                (void)save_last_known_good_yaml(dir, synthesized);
            }

            {
                std::lock_guard lk(mu);
                kernel_state = kernel_state::Running{info};
                vm.core_running = true;
                vm.tun_enabled = st_copy.tun_enabled;
                vm.endpoint_status = UiCheckStatus::Ok;
                vm.kernel_version = info.version;
                vm.settings.kernel_version = strip_mihomo_prefix(info.version);
                save_runtime_state_locked();
            }

            if (enable_sys_proxy_if_configured && !options.isolated && st_copy.system_proxy_enabled) {
                if (wait_for_local_port(st_copy.mixed_port, std::chrono::milliseconds(3000))) {
                    if (auto r = sys_proxy.enable(st_copy.mixed_port, st_copy.system_proxy_bypass)) {
                        std::lock_guard lk(mu);
                        vm.system_proxy = true;
                        save_runtime_state_locked();
                    }
                }
            }

            if (st_copy.region_lock_scope != RegionLockScope::Off && !st_copy.primary_locked_region.empty()) {
                if (auto api = ClashApiClient::create(info.controller_addr, info.secret)) {
                    if (auto ps = api->get_proxies()) {
                        for (const auto& g : ps->groups) {
                            if (g.hidden || g.group_type.kind != ProxyGroupTypeKind::Selector) continue;
                            if (std::find(g.all.begin(), g.all.end(), "__cclash_primary_lock__") != g.all.end()) {
                                (void)api->select_proxy(g.name, "__cclash_primary_lock__");
                                break;
                            }
                        }
                    }
                }
            }

            schedule_ui_sync();
            refresh_proxies_async();
            start_ws_streams(info);

            if (tun_fallback_error) {
                show_toast(*tun_fallback_error, true, 4500);
            }
        });
    }

    void hot_reload_core_async(bool restart_if_stopped = false, bool run_canary = false) {
        pool.post([this, alive_tok = alive, restart_if_stopped, run_canary]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            std::optional<CoreRunningInfo> info;
            ClashSettings st_copy;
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

            if (run_canary && st_copy.preflight_canary_enabled && exe) {
                const auto report = run_shadow_canary_probe(
                    *exe, dir, bundle.primary_yaml, st_copy, bundle.extra_sources, !options.isolated);
                const bool blocked =
                    !report.syntax_ok || (!report.host_offline && !report.proxy_ok && !report.failure_reason.empty());
                if (blocked) {
                    if (auto lkg = load_last_known_good_yaml(dir)) {
                        (void)write_atomic_string(info->runtime_yaml_path, *lkg);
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
                bundle.extra_sources, bundle.primary_health_unusable);
            if (auto wr = write_atomic_string(info->runtime_yaml_path, synthesized); !wr) {
                show_toast(wr.error(), true);
                return;
            }
            auto api = ClashApiClient::create(info->controller_addr, info->secret);
            if (!api) return;
            if (auto rel = api->reload_config(info->runtime_yaml_path); !rel) {
                if (auto lkg = load_last_known_good_yaml(dir)) {
                    (void)write_atomic_string(info->runtime_yaml_path, *lkg);
                    (void)api->reload_config(info->runtime_yaml_path);
                    show_toast(std::string(tr("配置重载失败，已自动回退到上次可用配置",
                                              "Reload failed, rolled back to last known good config")),
                               true, 4500);
                    return;
                }
                start_core_async(false);
                return;
            }
            if (st_copy.region_lock_scope != RegionLockScope::Off && !st_copy.primary_locked_region.empty()) {
                if (auto ps = api->get_proxies()) {
                    for (const auto& g : ps->groups) {
                        if (g.hidden || g.group_type.kind != ProxyGroupTypeKind::Selector) continue;
                        if (std::find(g.all.begin(), g.all.end(), "__cclash_primary_lock__") != g.all.end()) {
                            (void)api->select_proxy(g.name, "__cclash_primary_lock__");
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
                if (!wait_for_local_port(port, std::chrono::milliseconds(1500))) {
                    show_toast(std::string(tr("内核端口尚未就绪", "Core proxy port is not listening")), true);
                    return;
                }
                if (auto r = sys_proxy.enable(port, bypass); !r) {
                    show_toast(r.error(), true);
                    return;
                }
            } else {
                (void)sys_proxy.disable_and_restore_for_port(port);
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
        pool.post([this, alive_tok = alive, enable]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            if (enable) {
                if (!is_process_elevated()) {
                    const bool svc_ready =
                        (query_tun_service_status() == TunServiceStatus::Running) &&
                        client_probe_service().has_value();
                    if (!svc_ready) {
                        show_toast(
                            std::string(tr("正在请求管理员权限以开启 TUN...",
                                           "Requesting administrator permission for TUN...")),
                            false, 3500);
                        const auto elev = ensure_tun_service_ready_with_uac(main_hwnd);
                        if (elev.status == ElevationResult::Canceled) {
                            {
                                std::lock_guard lk(mu);
                                settings.tun_enabled = false;
                                vm.tun_enabled = false;
                                vm.settings.service_installed =
                                    (query_tun_service_status() != TunServiceStatus::NotInstalled);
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
                                vm.settings.service_installed =
                                    (query_tun_service_status() != TunServiceStatus::NotInstalled);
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

                    auto api = current_api_client();
                    if (!using_tun_service || !api.has_value()) {
                        start_core_async(false);
                        show_toast(std::string(tr("TUN 已开启", "TUN enabled")), false, 2800);
                        return;
                    }
                    if (auto r = api->patch_tun(true, stack); !r) {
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

                if (auto api = current_api_client()) {
                    if (auto r = api->patch_tun(true, stack); !r) {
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

            if (auto api = current_api_client()) {
                if (auto r = api->patch_tun(false, stack); !r) {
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
            if (auto api = current_api_client()) {
                if (auto r = api->patch_mode(mode); !r) {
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
            auto api = current_api_client();
            if (!api) return;
            if (auto r = api->select_proxy(group, node); !r) {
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
                (void)api->close_all_connections();
            }
            if (auto snap = api->get_proxies()) {
                std::lock_guard lk(mu);
                proxies_snap = std::move(*snap);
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
            vm.diag = UiDiagState{};
            vm.diag.running = true;
            vm.diag.overall_status = UiCheckStatus::Running;
            vm.diag.headline = std::string(tr("正在分层检测本机配置、网络与节点...", "Running layered network diagnostics..."));
            vm.diag.hops = {
                {std::string(tr("本机配置", "Local Config")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
                {std::string(tr("当前网络", "Network")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
                {std::string(tr("订阅与节点", "Proxy Nodes")), std::string(tr("检测中...", "Checking...")), UiCheckStatus::Running},
            };
            vm.diag.groups = {
                {std::string(tr("本机配置", "Local Config")), "...", false, {}},
                {std::string(tr("当前网络", "Network")), "...", false, {}},
                {std::string(tr("订阅与节点", "Proxy Nodes")), "...", false, {}},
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

                UiDiagCheck u;
                u.label = diag_check_label(chk.id, chk.title_key);
                u.detail = chk.detail;
                u.detail_mono = (chk.id == "core" || chk.id == "core_process" || chk.id == "mixed_port" ||
                                 chk.id == "clock_skew" || chk.id == "dns" || chk.id == "dns_resolve" ||
                                 chk.id == "direct_https");
                u.status = to_ui_check_status(chk.status);
                if (chk.status == CheckStatus::Fail) {
                    u.badge_text = std::string(tr("异常", "Fail"));
                } else if (chk.status == CheckStatus::Warn) {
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

                std::lock_guard lk(mu);
                if (vm.diag.groups.size() == 3) {
                    vm.diag.groups[gidx].checks.push_back(std::move(u));
                    if (chk.status == CheckStatus::Fail) vm.diag.groups[gidx].is_error = true;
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
                    (void)clear_stale_loopback_proxy(port);
                    if (want_on) (void)sys_proxy.reassert(port, bypass);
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

            ClashSettings st_copy;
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
                } else {
                    show_toast(std::string(tr("请输入有效的 http(s)://、clash:// 或节点分享串",
                                              "Enter a valid http(s)://, clash://, or proxy URI/Base64 payload")),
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
            {
                std::lock_guard lk(mu);
                if (auto list = store.list()) profiles = std::move(*list);
                onboarding_imported_name = res->name;
                if (!settings.active_profile_id || profiles.size() == 1) {
                    settings.active_profile_id = res->id;
                    need_restart = true;
                }
                refresh_active_yaml_cache_locked();
                persist_settings_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            show_toast(std::format("{}{}", tr("已导入订阅：", "Imported profile: "), res->name), false);
            if (need_restart) start_core_async(true);
        });
    }

    void update_profile_async(const std::string& id, bool silent_scheduled) {
        pool.post([this, alive_tok = alive, id, silent_scheduled]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            ClashSettings st_copy;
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
                if (!silent_scheduled) show_toast(res.error(), true, 4500);
                return;
            }
            {
                std::lock_guard lk(mu);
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
            update_lifecycle = update_state::Checking{};
            vm.settings.update_state = update_lifecycle;
        }
        schedule_ui_sync();
        pool.post([this, alive_tok = alive, silent]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            uint16_t port = 0;
            {
                std::lock_guard lk(mu);
                port = vm.core_running ? settings.mixed_port : 0;
            }
            auto res = check_github_release(
                ops::CCLASH_VERSION, port ? std::optional<uint16_t>(port) : std::nullopt);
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
            {
                std::lock_guard lk(mu);
                if (res->available && res->update) {
                    update_lifecycle = update_state::Available{*res->update};
                } else {
                    update_lifecycle = update_state::UpToDate{res->latest_version};
                }
                vm.settings.update_state = update_lifecycle;
            }
            schedule_ui_sync();
            if (!silent || res->available) {
                show_toast(
                    res->available
                        ? std::format("{}{}", tr("发现新版本：", "Update available: "), res->latest_version)
                        : std::string(tr("当前已是最新版本", "Already up to date")),
                    false);
            }
        });
    }

    void test_group_latency_async(const std::string& group) {
        if (group.empty()) return;
        {
            std::lock_guard lk(mu);
            vm.speedtest_running = true;
        }
        schedule_ui_sync();
        pool.post([this, alive_tok = alive, group]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            auto api = current_api_client();
            if (!api) {
                std::lock_guard lk(mu);
                vm.speedtest_running = false;
                schedule_ui_sync();
                return;
            }
            std::string url;
            uint32_t timeout = 5000;
            {
                std::lock_guard lk(mu);
                url = settings.latency_test_url;
                timeout = settings.latency_timeout_ms;
            }
            auto res = api->test_group_delay(group, url, timeout);
            if (!res) {
                {
                    std::lock_guard lk(mu);
                    vm.speedtest_running = false;
                }
                schedule_ui_sync();
                show_toast(res.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                for (const auto& [name, ms] : *res) {
                    if (auto it = proxies_snap.nodes.find(name); it != proxies_snap.nodes.end()) {
                        it->second.delay_ms = ms;
                    }
                }
                vm.speedtest_running = false;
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
            std::lock_guard lk(mu);
            ProfileStore store(data_dir);
            if (auto updated = store.update_profile_health(id, ui_info, health, remote_err)) {
                profiles = std::move(*updated);
            }
            rebuild_vm_static_locked();
            schedule_ui_sync();
        };
        mhooks.on_trigger_auto_failover = [this](std::string target_id, std::string title, std::string msg) {
            activate_profile_with_canary(target_id, true);
            tray.notify_alert(title, msg, false);
            show_toast(std::format("{} · {}", title, msg), false, 4500);
        };
        mhooks.on_notify_tray_alert = [this](std::string title, std::string msg, bool is_err) {
            tray.notify_alert(title, msg, is_err);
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
                meta.device_name.empty() ? current_computer_name() : meta.device_name,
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
                    dir = data_dir;
                    port = settings.mixed_port;
                }
                (void)update_geodata_files(dir, port);
            });
        };
        mhooks.on_scheduled_app_update_check = [this]() {
            check_app_update_async(true);
        };
        mhooks.on_reassert_system_proxy = [this]() {
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire) || options.isolated) return;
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
                    (void)sys_proxy.reassert(port, bypass);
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
            }
            if (bridge.apply_theme) bridge.apply_theme(preset, appear);
        }

        TrayCallbacks tray_cbs;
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

        TrayStateSnapshot init_tray;
        {
            std::lock_guard lk(mu);
            init_tray = build_tray_snapshot(vm, settings);
        }
        if (!options.capture_png.has_value()) {
            (void)tray.start(main_hwnd, std::move(tray_cbs), std::move(init_tray));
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
            if (!options.isolated && !wait_for_local_port(port, std::chrono::milliseconds(15))) {
                (void)clear_stale_loopback_proxy(port);
            }
            if (auto_start) {
                start_core_async(true);
            }
            if (options.enable_tun && !options.isolated) {
                toggle_tun(true);
            }
            if (options.deep_link) {
                handle_forwarded_args({*options.deep_link});
            }
        });
    }

    void shutdown() {
        if (shutting_down.exchange(true, std::memory_order_acq_rel)) return;
        alive->store(false, std::memory_order_release);
        update_cancel.store(true, std::memory_order_release);

        monitors.stop();
        stop_ws_streams();
        pool.stop();
        tray.stop();

        if (!options.isolated) {
            uint16_t port = 7897;
            {
                std::lock_guard lk(mu);
                port = settings.mixed_port;
            }
            if (sys_proxy.is_active()) {
                (void)sys_proxy.disable_and_restore_for_port(port);
            }
            (void)clear_runtime_state(data_dir);
            if (using_tun_service) {
                (void)client_service_stop_core();
                using_tun_service = false;
            }
        }
        core_mgr.stop();
        {
            std::lock_guard lk(mu);
            kernel_state = kernel_state::Stopped{};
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
        cbs.on_toggle_system_proxy = [this](bool on) { toggle_system_proxy(on); };
        cbs.on_toggle_tun = [this](bool on) { toggle_tun(on); };
        cbs.on_set_proxy_mode = [this](ProxyMode m) { set_proxy_mode(m); };

        cbs.on_refresh_exit_ip = [this]() {
            {
                std::lock_guard lk(mu);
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
                    vm.exit_ip_text = res ? res->compact_label() : std::string(tr("获取失败", "Probe failed"));
                }
                schedule_ui_sync();
            });
        };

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
                auto api = current_api_client();
                if (!api) {
                    std::lock_guard lk(mu);
                    std::erase(vm.testing_nodes, node);
                    schedule_ui_sync();
                    return;
                }
                std::string url;
                uint32_t timeout = 5000;
                {
                    std::lock_guard lk(mu);
                    url = settings.latency_test_url;
                    timeout = settings.latency_timeout_ms;
                }
                auto res = api->test_node_delay(node, url, timeout);
                {
                    std::lock_guard lk(mu);
                    std::erase(vm.testing_nodes, node);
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

            {
                std::lock_guard lk(mu);
                vm.speedtest_running = true;
                for (const auto& n : filtered_nodes) {
                    if (std::find(vm.testing_nodes.begin(), vm.testing_nodes.end(), n) == vm.testing_nodes.end()) {
                        vm.testing_nodes.push_back(n);
                    }
                }
            }
            schedule_ui_sync();

            pool.post([this, alive_tok = alive, targets = std::move(filtered_nodes)]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                std::string url;
                uint32_t timeout = 5000;
                {
                    std::lock_guard lk(mu);
                    url = settings.latency_test_url;
                    timeout = settings.latency_timeout_ms;
                }

                std::atomic<std::size_t> next_idx{0};
                const std::size_t workers = std::min<std::size_t>(6u, targets.size());
                {
                    std::vector<std::jthread> threads;
                    threads.reserve(workers);
                    for (std::size_t w = 0; w < workers; ++w) {
                        threads.emplace_back([&, this]() {
                            auto api = current_api_client();
                            while (alive_tok->load(std::memory_order_acquire)) {
                                const std::size_t i = next_idx.fetch_add(1, std::memory_order_relaxed);
                                if (i >= targets.size()) break;
                                const std::string& node_name = targets[i];
                                std::expected<uint32_t, std::string> res =
                                    api ? api->test_node_delay(node_name, url, timeout)
                                        : std::unexpected(std::string("no api"));
                                {
                                    std::lock_guard lk(mu);
                                    std::erase(vm.testing_nodes, node_name);
                                    if (auto it = proxies_snap.nodes.find(node_name);
                                        it != proxies_snap.nodes.end()) {
                                        it->second.delay_ms = res ? *res : 0u;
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
                    for (const auto& n : targets) {
                        std::erase(vm.testing_nodes, n);
                    }
                    vm.speedtest_running = false;
                }
                schedule_ui_sync();
            });
        };

        cbs.on_test_all_groups = [this]() {
            {
                std::lock_guard lk(mu);
                vm.speedtest_running = true;
            }
            schedule_ui_sync();
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                auto api = current_api_client();
                if (!api) {
                    std::lock_guard lk(mu);
                    vm.speedtest_running = false;
                    schedule_ui_sync();
                    return;
                }
                std::vector<std::string> group_names;
                std::string url;
                uint32_t timeout = 5000;
                {
                    std::lock_guard lk(mu);
                    url = settings.latency_test_url;
                    timeout = settings.latency_timeout_ms;
                    for (const auto& g : vm.groups) group_names.push_back(g.name);
                }
                for (const auto& gname : group_names) {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    if (auto res = api->test_group_delay(gname, url, timeout)) {
                        std::lock_guard lk(mu);
                        for (const auto& [name, ms] : *res) {
                            if (auto it = proxies_snap.nodes.find(name); it != proxies_snap.nodes.end()) {
                                it->second.delay_ms = ms;
                            }
                        }
                        rebuild_groups_locked();
                    }
                    schedule_ui_sync();
                }
                {
                    std::lock_guard lk(mu);
                    vm.speedtest_running = false;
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
            std::filesystem::path src(utf8_to_wide(paths.front()));
            pool.post([this, alive_tok = alive, src]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                ClashSettings st_copy;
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
                {
                    std::lock_guard lk(mu);
                    if (auto list = store.list()) profiles = std::move(*list);
                    onboarding_imported_name = res->name;
                    if (!settings.active_profile_id || profiles.size() == 1) {
                        settings.active_profile_id = res->id;
                        need_restart = true;
                    }
                    refresh_active_yaml_cache_locked();
                    persist_settings_locked();
                    rebuild_vm_static_locked();
                }
                schedule_ui_sync();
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

            const std::filesystem::path dir(utf8_to_wide(*chosen));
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
            std::vector<std::size_t> selected_indices;
            std::vector<DiscoveredExternalProfile> to_import;
            std::filesystem::path dir;
            {
                std::lock_guard lk(mu);
                dir = data_dir;
                for (std::size_t i = 0; i < vm.external_profiles.size() && i < discovered_external_cache.size(); ++i) {
                    const auto& row = vm.external_profiles[i];
                    if (row.selected && !row.already_exists) {
                        selected_indices.push_back(i);
                        to_import.push_back(discovered_external_cache[i]);
                    }
                }
            }
            if (to_import.empty()) {
                show_toast(std::string(tr("请先选择要导入的订阅", "Select at least one profile to import")), false);
                return;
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
                    if (!settings.active_profile_id && (preferred_active_id || first_id)) {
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
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                std::vector<std::string> ids;
                std::optional<std::string> active_id;
                ClashSettings st_copy;
                std::filesystem::path dir;
                std::optional<std::filesystem::path> exe;
                {
                    std::lock_guard lk(mu);
                    st_copy = settings;
                    dir = data_dir;
                    exe = core_exe;
                    active_id = settings.active_profile_id;
                    for (const auto& p : profiles) {
                        if (p.url && !p.url->empty()) ids.push_back(p.id);
                    }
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
                }
                {
                    std::lock_guard lk(mu);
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
            if (auto w = write_atomic_string(std::filesystem::path(utf8_to_wide(*dest)), yaml); !w) {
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

        cbs.on_set_profile_fusion_role = [this](std::string id, SubFusionRole role) {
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
                if (auto api = current_api_client()) (void)api->close_all_connections();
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
                if (auto api = current_api_client()) (void)api->close_connection(id);
            });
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
                ClashSettings st_copy;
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
            auto r = export_sync_snapshot_to_file(dir, id, std::filesystem::path(utf8_to_wide(*dest)));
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
                        rerun_diag = true;
                    } else {
                        vm.diag = UiDiagState{};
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
            if (auto r = set_autostart_enabled(enabled, current_executable_path(), silent); !r) {
                show_toast(r.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                settings.autostart = enabled;
                vm.settings.auto_start = enabled;
                persist_settings_locked(false);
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
                if (auto r = set_autostart_enabled(true, current_executable_path(), silent); !r) {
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
            if (reassert_proxy) {
                pool.post([this, alive_tok = alive, port, clean]() {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    (void)sys_proxy.reassert(port, clean);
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
                const std::filesystem::path check_net(L"C:\\Windows\\System32\\CheckNetIsolation.exe");
                const std::filesystem::path admin_flows(L"C:\\Windows\\System32\\SystemSettingsAdminFlows.exe");
                std::expected<void, std::string> res = std::unexpected(std::string("tool not found"));
                if (std::filesystem::exists(check_net)) {
                    res = caffe::launch_detached_process(check_net, "LoopbackExempt -s");
                } else if (std::filesystem::exists(admin_flows)) {
                    res = caffe::launch_detached_process(admin_flows);
                }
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
            if (reassert_proxy) {
                pool.post([this, alive_tok = alive, port, bypass]() {
                    if (!alive_tok->load(std::memory_order_acquire)) return;
                    (void)sys_proxy.reassert(port, bypass);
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
            {
                std::lock_guard lk(mu);
                project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml_cache);
                vm.modal = UiModalState{UiModalKind::EditTunScope};
            }
            schedule_ui_sync();
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                auto procs = list_running_user_processes();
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
            if (options.isolated) {
                show_toast(std::string(tr("隔离模式不支持安装 Windows 服务", "Service Mode disabled in isolated mode")), false);
                return;
            }
            pool.post([this, alive_tok = alive, install]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                if (install) {
                    const auto elev = ensure_tun_service_ready_with_uac(main_hwnd);
                    {
                        std::lock_guard lk(mu);
                        vm.settings.service_installed =
                            (query_tun_service_status() != TunServiceStatus::NotInstalled);
                    }
                    schedule_ui_sync();
                    if (elev.status == ElevationResult::Canceled) {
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
                    (void)client_service_stop_core();
                    using_tun_service = false;
                    {
                        std::lock_guard lk(mu);
                        settings.tun_enabled = false;
                        vm.tun_enabled = false;
                        persist_settings_locked(false);
                    }
                    schedule_ui_sync();
                }

                const auto elev = request_elevated_service_command_ex(
                    current_executable_path(), "--uninstall-service", main_hwnd);
                for (int i = 0; i < 15 && query_tun_service_status() != TunServiceStatus::NotInstalled; ++i) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(100));
                }
                {
                    std::lock_guard lk(mu);
                    vm.settings.service_installed =
                        (query_tun_service_status() != TunServiceStatus::NotInstalled);
                }
                schedule_ui_sync();

                if (was_using_service) {
                    start_core_async(false);
                }
                if (elev.status == ElevationResult::Canceled) {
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
            const std::string target = trim_copy(reg);
            {
                std::lock_guard lk(mu);
                if (iequals(settings.primary_locked_region, target) || target.empty()) {
                    settings.primary_locked_region.clear();
                } else {
                    settings.primary_locked_region = target;
                }
                vm.settings.primary_locked_region = settings.primary_locked_region;
                persist_settings_locked();
            }
            schedule_ui_sync();
            hot_reload_core_async(false);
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
            }
            schedule_ui_sync();
        };

        cbs.on_set_core_log_level = [this](LogLevel level) {
            std::optional<CoreRunningInfo> running_info;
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

        cbs.on_update_geodata = [this]() {
            pool.post([this, alive_tok = alive]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                std::filesystem::path dir;
                uint16_t port = 7897;
                {
                    std::lock_guard lk(mu);
                    dir = data_dir;
                    port = settings.mixed_port;
                }
                auto r = update_geodata_files(dir, port);
                if (!r) show_toast(r.error(), true);
                else show_toast(std::string(tr("Geo 数据库更新完成", "GeoData updated")), false);
            });
        };

        cbs.on_open_config_dir = [this]() { (void)open_in_explorer(data_dir); };

        cbs.on_export_backup = [this]() {
            if (!bridge.save_file_dialog) return;
            auto dest = bridge.save_file_dialog(
                tr("导出配置备份", "Export Backup ZIP"),
                "cclash-backup.zip", "zip", "ZIP (*.zip)", "*.zip");
            if (!dest) return;
            const std::filesystem::path dest_path(utf8_to_wide(*dest));
            auto r = export_backup_zip(data_dir, dest_path);
            if (!r) {
                show_toast(r.error(), true);
                return;
            }
            const std::string title = wide_to_utf8(dest_path.filename().wstring());
            record_current_state_snapshot(title.empty() ? "cclash-backup.zip" : title, false);
            show_toast(std::string(tr("备份导出成功", "Backup exported")), false);
        };

        cbs.on_restore_backup = [this]() {
            if (!bridge.open_file_dialog) return;
            auto paths = bridge.open_file_dialog(
                tr("选择备份文件", "Select Backup ZIP"),
                "ZIP (*.zip)", "*.zip");
            if (paths.empty()) return;
            auto r = import_backup_zip(std::filesystem::path(utf8_to_wide(paths.front())), data_dir);
            if (!r) {
                show_toast(r.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                settings = load_settings(data_dir);
                ProfileStore store(data_dir);
                if (auto list = store.list()) profiles = std::move(*list);
                refresh_active_yaml_cache_locked();
                refresh_sync_snapshots_locked();
                rebuild_vm_static_locked();
            }
            schedule_ui_sync();
            show_toast(std::string(tr("备份已恢复", "Backup restored")), false);
            start_core_async(true);
        };

        cbs.on_check_update = [this]() {
            UpdateLifecycle current_state;
            {
                std::lock_guard lk(mu);
                current_state = update_lifecycle;
            }

            if (const auto* ready = std::get_if<update_state::Ready>(&current_state)) {
                (void)caffe::launch_detached_process(ready->installer_path, "--auto-update");
                return;
            }

            if (const auto* avail = std::get_if<update_state::Available>(&current_state)) {
                const ReleaseUpdateInfo info = avail->info;
                {
                    std::lock_guard lk(mu);
                    update_lifecycle = update_state::Downloading{info, 0, info.asset_size};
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
                    auto res = download_verified_installer(
                        info, dir, port ? std::optional<uint16_t>(port) : std::nullopt, update_cancel);
                    if (!res) {
                        {
                            std::lock_guard lk(mu);
                            update_lifecycle = update_state::Failed{res.error()};
                            vm.settings.update_state = update_lifecycle;
                        }
                        schedule_ui_sync();
                        show_toast(res.error(), true);
                        return;
                    }
                    {
                        std::lock_guard lk(mu);
                        update_lifecycle = update_state::Ready{info, *res};
                        vm.settings.update_state = update_lifecycle;
                    }
                    schedule_ui_sync();
                    show_toast(std::string(tr("更新包校验通过，可点击立即安装", "Update verified and ready to install")), false);
                });
                return;
            }

            check_app_update_async(false);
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
            if (auto r = set_clash_scheme_registered(enabled, current_executable_path()); !r) {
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
                    if (effective_pass.empty() && !settings.webdav.password_dpapi.empty()) {
                        if (auto dec = caffe::dpapi_unprotect_from_base64(settings.webdav.password_dpapi)) {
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
                auto enc = caffe::dpapi_protect_to_base64(pass);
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
                    settings.webdav.password_dpapi = std::move(*encrypted_pw);
                } else if (clean_url.empty()) {
                    settings.webdav.password_dpapi.clear();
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
                ClashSettings st_copy;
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
                    r->device_name.empty() ? current_computer_name() : r->device_name,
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
                ClashSettings st_copy;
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
            {
                std::lock_guard lk(mu);
                vm.modal = UiModalState{};
            }
            schedule_ui_sync();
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
};

SessionController::SessionController(LaunchOptions options, UiBridge bridge)
    : impl_(std::make_unique<Impl>(std::move(options), std::move(bridge))) {}

SessionController::~SessionController() = default;

ui::WorkbenchVm SessionController::initial_vm() const {
    std::lock_guard lock(impl_->mu);
    ui::WorkbenchVm copy = impl_->vm;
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

bool SessionController::is_quitting() const noexcept {
    return impl_->quitting.load(std::memory_order_acquire);
}

const LaunchOptions& SessionController::options() const noexcept {
    return impl_->options;
}

} // namespace cclash::app
