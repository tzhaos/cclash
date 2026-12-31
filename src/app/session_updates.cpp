#include "session_impl.hpp"
#include "app_time.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/infra/net.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

void SessionController::Impl::update_geodata_now_async(bool silent) {
    std::uint16_t port;
    {
        std::lock_guard lk(mu);
        if (vm.geodata_updating) return;
        vm.geodata_updating = true;
        port = vm.core_running ? vm.mixed_port : 0;
    }
    schedule_ui_sync();
    pool.post([this, alive_tok = alive, port, silent] {
        if (!alive_tok->load()) return;
        const auto result = update_geodata_files(geodata_dir, port);
        {
            std::lock_guard lk(mu);
            vm.geodata_updating = false;
            refresh_geodata_status_locked();
        }
        schedule_ui_sync();
        if (silent) return;
        if (!result) show_toast(result.error(), true);
        else show_toast(std::string(tr("分流数据库已更新", "GeoData updated")));
    });
}

void SessionController::Impl::check_app_update_async(bool silent) {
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
            port = vm.core_running ? vm.mixed_port : 0;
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

void SessionController::Impl::start_app_update_download_async() {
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
            port = vm.core_running ? vm.mixed_port : 0;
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

void SessionController::Impl::cancel_app_update_download() {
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

void SessionController::Impl::ignore_app_update_version(std::string ver) {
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

void SessionController::Impl::schedule_update_on_exit() {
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

void SessionController::Impl::trigger_live_update_now() {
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

void SessionController::Impl::bind_updates(WorkbenchCallbacks& cbs) {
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
        edit_config([level](KernelSettings& next) { next.core_log_level = level; });
    };

    cbs.on_update_geodata = [this]() { update_geodata_now_async(); };

    cbs.on_open_config_dir = [this]() { (void)host->open_data_dir(data_dir); };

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
        core_tasks.post([this, yaml = std::move(yaml_override)] {
            if (!apply_edit([&](KernelSettings& next) { next.yaml_override = yaml; },
                            ReloadMode::CheckIfRunning)) return;
            {
                std::lock_guard lk(mu);
                if (vm.modal.kind == UiModalKind::EditYamlOverride) vm.modal = {};
            }
            schedule_ui_sync();
        });
    };
}

} // namespace cclash::app
