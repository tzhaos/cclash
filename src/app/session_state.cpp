#include "session_impl.hpp"
#include "app_time.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

namespace {

std::atomic<uint64_t> g_isolated_seq{1};

} // namespace

void SessionController::Impl::set_active_yaml_locked(std::string yaml) {
    const bool profile_changed = vm.active_profile_id != settings.active_profile_id.value_or("");
    if (profile_changed || yaml != active_profile_yaml_cache) {
        cancel_latency_locked();
        active_profile_yaml_cache = std::move(yaml);
        vm.subscription_rules.reset();
    }
}

void SessionController::Impl::refresh_active_yaml_cache_locked() {
    if (settings.active_profile_id) {
        ProfileStore store(data_dir);
        set_active_yaml_locked(store.read_yaml(*settings.active_profile_id).value_or(""));
    } else {
        set_active_yaml_locked({});
    }
}

void SessionController::Impl::refresh_sync_snapshots_locked() {
    sync_snapshots_cache = list_sync_snapshots(data_dir);
}

void SessionController::Impl::refresh_stats_vm_locked() {
    vm.stats = traffic_stats.build_snapshot(
        stats_time_range,
        stats_scope,
        stats_dimension,
        stats_sort_by,
        stats_search,
        current_unix_secs(),
        is_zh());
}

void SessionController::Impl::init_storage_and_settings() {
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
        auto local = ProfileStore(data_dir).open(host->target_platform());
        if (!local) {
            vm.last_kernel_error = local.error();
            vm.endpoint_status = UiCheckStatus::Error;
            settings.auto_start_core = false;
        } else {
            settings = std::move(local->settings);
            profiles = std::move(local->profiles);
        }
        if (options.force_onboarding) {
            settings.onboarding_completed = false;
        }
        if (host->target_platform() == TargetPlatform::Windows) {
            settings.autostart = host->is_auto_start_enabled();
            settings.register_clash_scheme = host->is_clash_scheme_registered();
        }
    }

    set_ui_lang(settings.language);
    geodata_dir = options.isolated ? data_dir : host->geodata_dir();
    refresh_geodata_status_locked();
    core_exe = host->core_exe_path(data_dir, settings.core_path);

    refresh_active_yaml_cache_locked();
    refresh_sync_snapshots_locked();
    if (!options.isolated) {
        (void)traffic_stats.load(data_dir / "traffic_stats.json");
    }
}

void SessionController::Impl::sync_background_jobs_locked() {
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

void SessionController::Impl::refresh_geodata_status_locked() {
    vm.settings.geodata_status = has_local_geodata(geodata_dir)
        ? tr("已安装", "Installed") : tr("缺少文件", "Missing files");
}

void SessionController::Impl::persist_settings_locked(bool notify_sync) {
    if (options.isolated) return;
    if (notify_sync && settings.webdav.enabled && settings.webdav.auto_sync) monitors.notify_config_mutated();
    if (preferences_dirty) return;
    preferences_dirty = true;
    core_tasks.post([this] { flush_preferences(); });
}

std::expected<void, std::string> SessionController::Impl::write_preferences_locked() const {
    if (options.isolated) return {};
    // Preferences and the kernel share settings.json. A CLI transaction may
    // have committed while its notification was waiting in the UI process.
    auto merged = settings;
    if (host->target_platform() == TargetPlatform::Windows) {
        const auto disk = load_local_state(data_dir);
        if (!disk) return std::unexpected(disk.error());
        static_cast<KernelSettings&>(merged) = disk->settings;
        merged.system_proxy_enabled = disk->settings.system_proxy_enabled;
        merged.system_proxy_bypass = disk->settings.system_proxy_bypass;
    }
    return save_settings(data_dir, merged);
}

void SessionController::Impl::flush_preferences() {
    if (options.isolated) return;
    auto lock = infra::RuntimeLock::acquire();
    std::expected<void, std::string> result;
    {
        std::lock_guard lk(mu);
        if (!preferences_dirty) return;
        preferences_dirty = false;
        result = lock ? write_preferences_locked() : std::unexpected(lock.error());
    }
    if (!result) show_toast(result.error(), true, 5000);
}

KernelRuntimeState SessionController::Impl::runtime_record(
    const KernelRunningInfo& info, const AppSettings& config, bool proxy_active) const {
    return KernelRuntimeState{
        .running = true,
        .controller_addr = info.controller_addr,
        .secret = info.secret,
        .mode = config.mode,
        .system_proxy_enabled = proxy_active,
        .tun_enabled = config.tun_enabled,
        .mixed_port = config.mixed_port,
        .system_proxy_bypass = config.system_proxy_bypass,
        .service_owned = runtime.service_owned(),
    };
}

// Only the Windows CLI consumes this record. The Android restore pointer
// is published with the settings after the VPN service confirms the revision.
void SessionController::Impl::save_runtime_state_locked() {
    if (options.isolated || host->target_platform() != TargetPlatform::Windows) return;
    const auto* info = running_info_locked();
    KernelRuntimeState record;
    if (info) {
        record = runtime_record(*info, settings, vm.system_proxy);
        record.mode = vm.proxy_mode;
        record.tun_enabled = vm.tun_enabled;
        record.mixed_port = vm.mixed_port;
    }
    if (auto saved = save_runtime_state(data_dir, record); !saved) {
        pool.post([this, alive_tok = alive, message = saved.error()] {
            if (alive_tok->load()) show_toast(message, true);
        });
    }
}

std::string SessionController::Impl::effective_theme_preset_locked() const {
    if (settings.appearance_mode == AppearanceMode::Light) {
        return resolve_preset_for_darkness(settings.theme_preset, false);
    }
    if (settings.appearance_mode == AppearanceMode::Dark) {
        return resolve_preset_for_darkness(settings.theme_preset, true);
    }
    const bool sys_dark = bridge.is_system_dark ? bridge.is_system_dark() : false;
    return resolve_preset_for_darkness(settings.theme_preset, sys_dark);
}

void SessionController::Impl::rebuild_vm_static_locked() {
    const bool language_changed = vm.settings.language != settings.language;
    if (language_changed) {
        set_ui_lang(settings.language);
        refresh_geodata_status_locked();
    }
    if (!vm.subscription_rules || language_changed || vm.settings.localize_terms != settings.localize_terms) {
        project_subscription_rules(vm, active_profile_yaml_cache, settings.localize_terms && is_zh());
    }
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
    if (vm.active_tab == UiTab::Stats) refresh_stats_vm_locked();
    ensure_websites_initialized_locked();
}

bool SessionController::Impl::navigate_to_tab_locked(UiTab tab, bool push_history) {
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
        refresh_geodata_status_locked();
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

void SessionController::Impl::schedule_ui_sync() {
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
            tray_snap = build_tray_telemetry(vm, last_down_bps, last_up_bps);
        }
        if (bridge.apply_vm) bridge.apply_vm(std::move(vm_copy));
        host->update_tray_or_notification(std::move(tray_snap));
    });
}

void SessionController::Impl::show_toast(std::string msg, bool is_error, std::uint32_t duration_ms) {
    std::uint64_t seq;
    {
        std::lock_guard lock(mu);
        seq = ++toast_seq;
        vm.toast = UiToast{true, std::move(msg), is_error};
    }
    schedule_ui_sync();
    if (bridge.post_to_ui && bridge.schedule_ui_timer) {
        bridge.post_to_ui([this, alive_tok = alive, seq, duration_ms]() {
            if (!alive_tok->load(std::memory_order_acquire)) return;
            bridge.schedule_ui_timer(duration_ms, [this, alive_tok, seq]() {
                if (!alive_tok->load(std::memory_order_acquire)) return;
                {
                    std::lock_guard lock(mu);
                    if (toast_seq != seq) return;
                    vm.toast.visible = false;
                }
                schedule_ui_sync();
            });
        });
    }
}

void SessionController::Impl::invalidate_route_locked() {
    ++routing_revision;
    vm.refreshing_exit_ip = false;
    vm.exit_ip_text = "--";
    // Nothing measured on the previous route can justify a repair on this one.
    last_repairs.clear();
    last_diag_report.reset();
    auto& diag = vm.diag;
    diag.running = false;
    diag.headline.clear();
    diag.elapsed_ms = 0;
    diag.overall_status = UiCheckStatus::Pending;
    diag.groups.clear();
    diag.hops.clear();
    diag.repairs.clear();
    diag.websites_running = false;
    for (auto& card : diag.websites) {
        card.status = WebsiteProbeStatus::Untested;
        card.latency_ms = 0;
        card.http_status = 0;
    }
    if (vm.dns_page.probing_all) {
        vm.dns_page.probing_all = false;
        project_dns_page(vm, settings.dns, &dns_probe_cache);
    }
}

} // namespace cclash::app
