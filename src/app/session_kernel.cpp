#include "session_impl.hpp"

#include <algorithm>

#include "cclash/domain/i18n.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/infra/os.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::ui;

void SessionController::Impl::begin_start() {
    stop_ws_streams();
    {
        std::lock_guard lk(mu);
        cancel_latency_locked();
        invalidate_route_locked();
        kernel_state = kernel_state::Starting{};
        vm.core_running = false;
        vm.last_kernel_error.clear();
        vm.endpoint_status = UiCheckStatus::Running;
    }
    schedule_ui_sync();
}

void SessionController::Impl::publish_running(const KernelRunningInfo& info, const KernelConfigSummary* observed) {
    const bool android = host->target_platform() == TargetPlatform::Android;
    std::uint16_t port;
    {
        std::lock_guard lk(mu);
        port = settings.mixed_port;
    }
    const bool system_proxy = !options.isolated && host->is_system_proxy_active(port);
    {
        std::lock_guard lk(mu);
        kernel_state = kernel_state::Running{info};
        vm.core_running = true;
        vm.system_proxy = system_proxy;
        vm.tun_enabled = android || settings.tun_enabled;
        vm.mixed_port = observed ? observed->mixed_port : settings.mixed_port;
        vm.proxy_mode = observed ? observed->mode : settings.mode;
        vm.endpoint_status = UiCheckStatus::Ok;
        vm.last_kernel_error.clear();
        vm.kernel_version = info.version;
        vm.settings.kernel_version = format_kernel_version(info.version);
    }
    if (!shutting_down.load()) {
        start_ws_streams(info);
        refresh_proxies_async(true);
        schedule_ui_sync();
    }
}

void SessionController::Impl::report_core_failure(std::string error) {
    if (const auto info = kernel.running_info(); info && !runtime.exited()) {
        bool resuming;
        {
            std::lock_guard lk(mu);
            const auto* published = running_info_locked();
            resuming = !published || published->pid != info->pid ||
                       published->controller_addr != info->controller_addr || published->secret != info->secret;
            if (!resuming) kernel_state = kernel_state::Running{*info};
        }
        // The status endpoint does not identify the applied rules or providers.
        // A failed command must not turn a later reconciliation into a no-op.
        applied_bundle.reset();
        bool interrupted = false;
        if (host->target_platform() == TargetPlatform::Windows && !options.isolated) {
            const auto local = load_local_state(data_dir);
            interrupted = local && local->pending.has_value();
        }
        const auto live = kernel.current_config();
        if (resuming) publish_running(*info, live ? &*live : nullptr);
        const bool owned = !options.isolated && live && host->is_system_proxy_active(live->mixed_port);
        {
            std::lock_guard lk(mu);
            vm.system_proxy = owned;
            if (live) {
                vm.proxy_mode = live->mode;
                vm.tun_enabled = host->target_platform() == TargetPlatform::Android || live->tun_enabled;
                vm.mixed_port = live->mixed_port;
            }
            // Android owns the interface in VpnService. REST only describes
            // Mihomo's listeners, not the platform's VPN file descriptor.
            const bool confirmed = !interrupted && live && live->matches_core(settings, host->target_platform());
            vm.last_kernel_error = confirmed ? std::string{} : error;
            vm.endpoint_status = confirmed ? UiCheckStatus::Ok : UiCheckStatus::Error;
            if (!interrupted) save_runtime_state_locked();
        }
        if (interrupted) core_tasks.post([this] { reconcile_runtime(); });
    } else {
        stop_ws_streams();
        runtime.detach();
        applied_bundle.reset();
        if (!options.isolated && host->supports_system_proxy()) {
            if (const auto owned = infra::SystemProxyController::owned_port()) {
                if (auto restored = host->disable_system_proxy(owned); !restored) error += " · " + restored.error();
            }
        }
        {
            std::lock_guard lk(mu);
            vm.last_kernel_error = error;
            reset_runtime_locked();
            kernel_state = kernel_state::Fault{error};
            vm.kernel_version = std::string(tr("内核未运行", "Core stopped"));
        }
    }
    show_toast(std::move(error), true, 5000);
}

void SessionController::Impl::start_core_async() {
    core_tasks.post([this] { start_core(); });
}

void SessionController::Impl::start_core() {
    AppSettings current;
    {
        std::lock_guard lk(mu);
        current = settings;
    }
    apply_config(current, current, ReloadMode::Start, false);
}

void SessionController::Impl::reset_runtime_locked() {
    kernel_state = kernel_state::Stopped{};
    vm.core_running = false;
    vm.proxy_mode = settings.mode;
    vm.mixed_port = settings.mixed_port;
    vm.system_proxy = false;
    vm.tun_enabled = false;
    vm.endpoint_status = vm.last_kernel_error.empty() ? UiCheckStatus::Pending : UiCheckStatus::Error;
    vm.download_speed = "0 B/s";
    vm.upload_speed = "0 B/s";
    vm.sparkline_peak_label = "1 KB/s";
    vm.total_traffic = "0 B";
    vm.active_connections_count = 0;
    invalidate_route_locked();
    proxies_snap = {};
    vm.groups.clear();
    vm.sticky_regions.clear();
    vm.selected_group.clear();
    vm.exit_node_name.clear();
    vm.exit_region_code = "--";
    vm.exit_delay_ms = 0;
    vm.connections.clear();
    vm.selected_connection_id.clear();
    last_connections_snap.reset();
    traffic_ring.clear();
    last_down_bps = 0;
    last_up_bps = 0;
    cancel_latency_locked();
    save_runtime_state_locked();
}

void SessionController::Impl::stop_core_async() {
    core_tasks.post([this] { stop_core(); });
}

void SessionController::Impl::stop_core() {
    std::optional<infra::RuntimeLock> runtime_lock;
    if (!options.isolated && host->target_platform() == TargetPlatform::Windows) {
        auto lock = infra::RuntimeLock::acquire();
        if (!lock) {
            show_toast(lock.error(), true);
            return;
        }
        runtime_lock.emplace(std::move(*lock));
    }
    AppSettings current;
    {
        std::lock_guard lk(mu);
        current = settings;
    }
    const bool release_proxy = !options.isolated && host->supports_system_proxy();
    if (auto released = runtime.release(current, release_proxy); !released) {
        report_core_failure(released.error());
        return;
    }
    stop_ws_streams();
    applied_bundle.reset();
    {
        std::lock_guard lk(mu);
        vm.last_kernel_error.clear();
        reset_runtime_locked();
    }
    schedule_ui_sync();
}

void SessionController::Impl::toggle_vpn_core() {
    core_tasks.post([this] {
        if (runtime.exited()) start_core();
        else stop_core();
    });
}

void SessionController::Impl::toggle_system_proxy(bool enable) {
    core_tasks.post([this, enable] {
        std::uint16_t port;
        std::string bypass;
        {
            std::lock_guard lk(mu);
            port = settings.mixed_port;
            bypass = settings.system_proxy_bypass;
        }
        if (options.isolated || !host->supports_system_proxy()) return;
        auto lock = lock_current_runtime();
        if (!lock) {
            show_toast(lock.error(), true);
            return;
        }
        const bool previous = host->is_system_proxy_active(port);
        if (auto applied = runtime.set_proxy(enable, port, bypass); !applied) {
            show_toast(applied.error(), true);
            return;
        }
        std::expected<void, std::string> saved;
        {
            std::lock_guard lk(mu);
            auto next = settings;
            next.system_proxy_enabled = enable;
            const auto* info = running_info_locked();
            const auto record = info ? runtime_record(*info, next, enable) : KernelRuntimeState{};
            saved = save_settings(data_dir, next, record);
            if (saved) {
                settings.system_proxy_enabled = enable;
                vm.system_proxy = enable;
            }
        }
        if (!saved) {
            auto error = saved.error();
            if (previous != enable) {
                if (auto restored = runtime.set_proxy(previous, port, bypass); !restored) error += " · " + restored.error();
            }
            show_toast(std::move(error), true);
            return;
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::toggle_tun(bool enable) {
    core_tasks.post([this, enable] { set_tun(enable); });
}

void SessionController::Impl::set_tun(bool enable) {
    if (options.isolated) return;
    if (!host->supports_tun_service()) {
        if (enable) start_core();
        else stop_core();
        return;
    }
    if (enable && !host->is_elevated() && !host->probe_tun_service_ipc()) {
        const auto elevation = host->ensure_tun_ready(main_hwnd);
        if (!elevation.ok()) {
            show_toast(elevation.status == ElevationStatus::Canceled
                ? std::string(tr("已取消管理员授权，TUN 未开启", "Administrator prompt canceled"))
                : elevation.error, true);
            return;
        }
    }
    apply_edit([enable](KernelSettings& next) { next.tun_enabled = enable; },
               enable ? ReloadMode::CheckOrStart : ReloadMode::IfRunning, false);
}

void SessionController::Impl::set_proxy_mode(ProxyMode mode) {
    edit_config([mode](KernelSettings& next) { next.mode = mode; });
}

void SessionController::Impl::bind_kernel(WorkbenchCallbacks& cbs) {
    cbs.on_start_core = [this]() { start_core_async(); };
    cbs.on_reconnect_vpn = [this] { hot_reload_core_async(ReloadMode::ReconnectVpn); };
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
        monitors.reset_failover_history();
        hot_reload_core_async(ReloadMode::CheckOrStart, ProfileActivation{
            *backup_id, std::string(tr("切换备用订阅", "Switch to backup")), std::move(backup_name)});
    };
}

void SessionController::Impl::on_android_vpn_state_changed(
    bool running, std::string_view ctrl, std::string_view secret, std::string_view version) {
    KernelRunningInfo event{std::string(version), std::string(ctrl), std::string(secret), 0, {}};
    core_tasks.post([this, running, event = std::move(event)] {
        const auto current = kernel.running_info();
        const bool same = current && current->controller_addr == event.controller_addr && current->secret == event.secret;
        if (running) {
            if (!same) {
                const auto client = KernelRpcClient::create(event.controller_addr, event.secret);
                if (!client) return;
                const auto live = client->get_configs_summary();
                if (!live) return;
                stop_ws_streams();
                kernel.attach_running_info(event);
                {
                    std::lock_guard lk(mu);
                    cancel_latency_locked();
                    invalidate_route_locked();
                }
                publish_running(event, &*live);
            }
            // The service also reports unacknowledged revision changes within
            // a session. Reconcile the published settings, never replay the request.
            applied_bundle.reset();
            AppSettings desired;
            {
                std::lock_guard lk(mu);
                desired = settings;
            }
            apply_config(desired, desired, ReloadMode::IfRunning, false);
        } else if (same) {
            stop_ws_streams();
            runtime.detach();
            applied_bundle.reset();
            {
                std::lock_guard lk(mu);
                reset_runtime_locked();
            }
            schedule_ui_sync();
        }
    });
}

void SessionController::Impl::on_android_vpn_log(std::string_view level, std::string_view message) {
    if (message.empty()) return;
    const LogLevel lvl = parse_log_level(level);
    {
        std::lock_guard lk(mu);
        if (!vm.logs_paused) {
            logs_ring.push(UiLogRow{format_hms_now(), lvl, std::string(message)});
        }

    }
    if (lvl == LogLevel::Error) {
        show_toast(std::string(message), true, 5500);
    } else {
        schedule_ui_sync();
    }
}

} // namespace cclash::app
