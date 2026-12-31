#include "session_impl.hpp"

#include <algorithm>
#include <chrono>
#include <format>

#include "cclash/engine/profile_manager.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;

MonitorSnapshot SessionController::Impl::monitor_snapshot_locked() const {
    return {data_dir, core_exe, settings, profiles, vm.core_running, options.isolated, vm.system_proxy, vm.mixed_port};
}

void SessionController::Impl::commit_health_sweep(
    const std::string& active_id, const std::vector<ProfileHealthUpdate>& updates) {
    MonitorSnapshot proposed;
    {
        std::lock_guard lk(mu);
        proposed = monitor_snapshot_locked();
    }
    const ProfileHealthUpdate* active = nullptr;
    bool eligibility_changed = false;
    bool changed = false;
    for (const auto& update : updates) {
        if (!update.apply(proposed.profiles)) continue;
        if (proposed.settings.active_profile_id == active_id && update.source.id == active_id) active = &update;
        changed |= proposed.profiles[update.index] != update.source;
        eligibility_changed |= update.source.health.is_unusable() != update.health.is_unusable();
    }
    const auto backup = active && !runtime.exited() ? monitors.select_backup(proposed, *active) : std::nullopt;
    ProfileStore store(data_dir);
    if (backup || (eligibility_changed && proposed.settings.multi_sub_fusion_enabled)) {
        // Node eligibility, the selection and the revision used to synthesize
        // the route must change at the same commit point.
        auto change = store.snapshot(proposed.settings);
        if (!change) return show_toast(change.error(), true);
        auto previous = std::move(change->profiles);
        change->profiles = std::move(proposed.profiles);
        if (backup) change->settings.active_profile_id = *backup;
        if (!apply_profile_change(std::move(*change), previous, proposed.settings)) return;
        if (backup && proposed.settings.webdav.enabled && proposed.settings.webdav.auto_sync) {
            monitors.notify_config_mutated();
        }
    } else {
        // Quota-only sweeps do not need to read or regenerate any YAML.
        if (!active && !changed) return;
        auto runtime_lock = lock_current_runtime();
        if (!runtime_lock) return;
        if (changed) {
            std::unique_lock lk(mu);
            auto saved = store.update_profile_health(profiles, proposed.profiles);
            if (!saved) {
                lk.unlock();
                return show_toast(saved.error(), true);
            }
            profiles = std::move(proposed.profiles);
            rebuild_vm_static_locked();
            lk.unlock();
            schedule_ui_sync();
        }
    }
    if (active) monitors.report_health(*active, backup);
}

void SessionController::Impl::start_monitors() {
    if (options.isolated || options.capture_png.has_value()) return;
    MonitorHostHooks mhooks;
    mhooks.get_snapshot = [this]() {
        std::lock_guard lk(mu);
        return monitor_snapshot_locked();
    };
    mhooks.on_health_sweep = [this](std::string active_id, std::vector<ProfileHealthUpdate> updates) {
        core_tasks.post([this, active_id = std::move(active_id), updates = std::move(updates)] {
            if (!shutting_down.load()) commit_health_sweep(active_id, updates);
        });
    };
    mhooks.on_notify_tray_alert = [this](std::string title, std::string msg, bool is_err) {
        host->notify_alert(title, msg, is_err);
        if (!is_err) show_toast(std::format("{} · {}", title, msg), false, 4500);
    };
    mhooks.on_scheduled_refresh = [this](std::vector<std::string> ids) {
        refresh_profiles_async(std::move(ids), true, false);
    };
    mhooks.on_webdav = [this](WebDavOperation op) { sync_webdav_async(op, true); };
    mhooks.on_scheduled_geodata_update = [this] { update_geodata_now_async(true); };
    mhooks.on_scheduled_app_update_check = [this]() {
        check_app_update_async(true);
    };
    mhooks.is_system_proxy_drifted = [this](uint16_t port) {
        return host->supports_system_proxy() && host->is_system_proxy_drifted(port);
    };
    mhooks.on_reassert_system_proxy = [this]() {
        core_tasks.post([this, alive_tok = alive]() {
            if (!alive_tok->load(std::memory_order_acquire) || options.isolated || !host->supports_system_proxy()) return;
            auto runtime_lock = lock_current_runtime();
            if (!runtime_lock) return;
            uint16_t port = 7897;
            std::string bypass;
            bool want_guard = false;
            {
                std::lock_guard lk(mu);
                port = vm.mixed_port;
                bypass = settings.system_proxy_bypass;
                want_guard = vm.core_running && vm.system_proxy &&
                             settings.system_proxy_enabled && settings.system_proxy_guard;
            }
            if (!want_guard || !kernel.is_running() ||
                !host->wait_for_local_port(port, std::chrono::milliseconds(250))) return;
            if (auto result = host->reassert_system_proxy(port, port, bypass); !result) {
                {
                    std::lock_guard lk(mu);
                    vm.system_proxy = host->is_system_proxy_active(port);
                    save_runtime_state_locked();
                }
                show_toast(result.error(), true);
            }
        });
    };
    monitors.start(std::move(mhooks));
}

void SessionController::Impl::on_background_tick(int mask) {
    if (options.isolated) return;
    if ((mask & 3) != 0) monitors.notify_scheduled_jobs((mask & 1) != 0, (mask & 2) != 0);
    if ((mask & 4) != 0) {
        bool enabled = false;
        {
            std::lock_guard lk(mu);
            enabled = settings.auto_update_geodata;
        }
        if (enabled) update_geodata_now_async();
    }
}

} // namespace cclash::app
