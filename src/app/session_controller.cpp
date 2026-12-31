#include "session_impl.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

SessionController::Impl::Impl(
    LaunchOptions opts,
    UiBridge br,
    std::unique_ptr<PlatformHost> platform_host)
    : options(std::move(opts)),
      bridge(std::move(br)),
      host(std::move(platform_host)) {
    cclash::i18n::set_system_language_zh(host->is_system_language_zh());
    init_storage_and_settings();
    rebuild_vm_static_locked();
}

SessionController::Impl::~Impl() {
    shutdown();
}

const KernelRunningInfo* SessionController::Impl::running_info_locked() const noexcept {
    if (const auto* r = std::get_if<kernel_state::Running>(&kernel_state)) {
        return &r->info;
    }
    return nullptr;
}

void SessionController::Impl::handle_forwarded_args(const std::vector<std::string>& args) {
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
        if (a == "__CCLASH_REFRESH_RUNTIME__" && !options.isolated) {
            core_tasks.post([this] { reconcile_runtime(); });
        } else if (a == "__CCLASH_SHOW__") {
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

void SessionController::Impl::start(void* hwnd) {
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

    ui::TrayCallbacks tray_cbs;
    const auto on_ui = [this, alive_tok = alive](std::function<void()> action) {
        return [this, alive_tok, action = std::move(action)] {
            if (!alive_tok->load() || !bridge.post_to_ui) return;
            bridge.post_to_ui([alive_tok, action] {
                if (alive_tok->load()) action();
            });
        };
    };
    tray_cbs.on_show_main_window = on_ui([this] {
        if (bridge.show_window) bridge.show_window();
    });
    tray_cbs.on_open_settings = on_ui([this] {
        {
            std::lock_guard lk(mu);
            navigate_to_tab_locked(UiTab::Settings, true);
        }
        schedule_ui_sync();
        if (bridge.show_window) bridge.show_window();
    });
    tray_cbs.on_copy_proxy_env = on_ui([this] { copy_proxy_env("powershell"); });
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
    tray_cbs.on_quit = on_ui([this] {
        quitting.store(true, std::memory_order_release);
        shutdown();
        if (bridge.quit_app) bridge.quit_app();
    });

    HostTrayTelemetry init_tray;
    {
        std::lock_guard lk(mu);
        init_tray = build_tray_telemetry(vm, last_down_bps, last_up_bps);
    }
    if (!options.capture_png.has_value()) {
        host->start_tray(main_hwnd, std::move(tray_cbs), std::move(init_tray));
    }

    start_monitors();

    core_tasks.post([this, alive_tok = alive]() {
        if (!alive_tok->load(std::memory_order_acquire)) return;
        uint16_t port = 7897;
        bool auto_start = true;
        {
            std::lock_guard lk(mu);
            port = settings.mixed_port;
            auto_start = settings.auto_start_core;
        }
        if (!options.isolated && host->supports_system_proxy()) {
            if (auto cleared = host->clear_stale_system_proxy(port); !cleared) {
                show_toast(cleared.error(), true);
            }
        }
        if (options.enable_tun && !options.isolated) {
            set_tun(true);
        } else if (auto_start && host->target_platform() == TargetPlatform::Windows) {
            start_core();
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

void SessionController::Impl::shutdown() {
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
    {
        std::lock_guard lk(mu);
        latency_stop.request_stop();
    }
    core_tasks.stop();
    stop_ws_streams();
    pool.stop();
    if (!options.isolated) {
        flush_preferences();
        (void)traffic_stats.save_if_dirty(data_dir / "traffic_stats.json");
    }
    if (host->target_platform() == TargetPlatform::Windows) {
        stop_core();
    } else {
        // Destroying the Activity must not stop its independently running VPN.
        runtime.detach();
    }
    host->stop_tray();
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

WorkbenchCallbacks SessionController::Impl::make_callbacks() {
    WorkbenchCallbacks cbs;
    bind_shell(cbs);
    bind_onboarding(cbs);
    bind_kernel(cbs);
    bind_nodes(cbs);
    bind_profiles(cbs);
    bind_connections(cbs);
    bind_rules(cbs);
    bind_logs(cbs);
    bind_diagnostics(cbs);
    bind_dns(cbs);
    bind_sync(cbs);
    bind_stats(cbs);
    bind_appearance(cbs);
    bind_network(cbs);
    bind_tun(cbs);
    bind_subscriptions(cbs);
    bind_updates(cbs);
    bind_webdav(cbs);
    bind_overlays(cbs);
    return cbs;
}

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

} // namespace cclash::app
