#include "session_impl.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::ui;
using i18n::tr;

namespace {

enum class Transition { None, Start, Reload, ReconnectVpn, Transfer };

Transition choose_transition(bool running, bool start_requested, bool changed,
                             const PlatformHost& host, const SessionRuntime& runtime,
                             const KernelSettings& next) {
    if (!running) return start_requested ? Transition::Start : Transition::None;
    if (!changed) return Transition::None;
    if (host.target_platform() == TargetPlatform::Android) return Transition::Reload;
    if (next.tun_enabled && !runtime.service_owned() && !host.is_elevated()) {
        return Transition::Transfer;
    }
    return Transition::Reload;
}

bool ports_overlap(const KernelSettings& config) {
    return (config.socks_port_enabled && config.socks_port == config.mixed_port) ||
           (config.http_port_enabled && config.http_port == config.mixed_port) ||
           (config.socks_port_enabled && config.http_port_enabled && config.socks_port == config.http_port);
}

} // namespace

void SessionController::Impl::reconcile_runtime() {
    auto lock = infra::RuntimeLock::acquire(&shutting_down);
    if (shutting_down.load()) return;
    if (!lock) {
        show_toast(lock.error(), true);
        return;
    }
    auto local = load_local_state(data_dir, host->target_platform());
    if (!local) {
        show_toast(local.error(), true);
        return;
    }
    const auto& saved = local->settings;
    const auto& record = local->runtime;
    if ((record || local->pending) && runtime.exited()) {
        runtime.detach();
        report_core_failure(std::string(tr("内核意外退出", "The core stopped unexpectedly")));
        return;
    }
    const auto current = kernel.running_info();
    const bool online = current.has_value();
    if (online && (!record || current->controller_addr != record->controller_addr ||
                   current->secret != record->secret || runtime.service_owned() != record->service_owned)) return;
    auto bundle = load_runtime_bundle(data_dir, saved);
    if (!bundle) {
        show_toast(bundle.error(), true);
        return;
    }
    if (online) {
        const auto reconcile = [&]() -> std::expected<void, std::string> {
            if (local->pending == ControlUpdate::Kernel || local->pending == ControlUpdate::KernelPatch) {
                auto client = KernelRpcClient::create(current->controller_addr, current->secret);
                if (!client) return std::unexpected(client.error());
                const auto yaml = synthesize_runtime_yaml(bundle->primary_yaml, saved, current->controller_addr,
                    current->secret, bundle->extra_sources, bundle->primary_health_unusable);
                if (auto recovered = recover_runtime_config(current->runtime_yaml_path, yaml, saved, *client, *local->pending);
                    !recovered) return recovered;
                // A failed port migration may have moved our own WinINet
                // lease. Leave unrelated system settings alone.
                const auto owned = infra::SystemProxyController::owned_port();
                if (owned && owned != saved.mixed_port) {
                    if (auto moved = host->reassert_system_proxy(owned, saved.mixed_port, saved.system_proxy_bypass);
                        !moved) return moved;
                }
            } else {
                const auto live = kernel.current_config();
                if (!live) return std::unexpected(live.error());
                if (KernelConfigSummary::from_settings(saved) != *live) {
                    return std::unexpected(std::string(tr("内核配置与保存的设置不符", "Running configuration differs from saved settings")));
                }
                if (local->pending) {
                    const bool owned_before = *local->pending == ControlUpdate::ReleaseProxy;
                    if (host->is_system_proxy_active(record->mixed_port) != owned_before) {
                        if (auto restored = runtime.set_proxy(owned_before, record->mixed_port,
                                                              record->system_proxy_bypass); !restored) return restored;
                    }
                }
            }
            if (local->pending) return clear_control_update(data_dir);
            return {};
        };
        if (auto result = reconcile(); !result) {
            applied_bundle.reset();
            {
                std::lock_guard lk(mu);
                vm.endpoint_status = UiCheckStatus::Error;
                vm.last_kernel_error = result.error();
            }
            show_toast(result.error(), true);
            return;
        }
    }
    const bool proxy = online && host->is_system_proxy_active(saved.mixed_port);
    {
        std::lock_guard lk(mu);
        static_cast<KernelSettings&>(settings) = saved;
        settings.system_proxy_enabled = saved.system_proxy_enabled;
        settings.system_proxy_bypass = saved.system_proxy_bypass;
        vm.system_proxy = proxy;
        vm.mixed_port = saved.mixed_port;
        vm.proxy_mode = saved.mode;
        vm.tun_enabled = online && saved.tun_enabled;
        profiles = std::move(local->profiles);
        set_active_yaml_locked(saved.active_profile_id ? bundle->primary_yaml : std::string{});
        if (online) {
            applied_bundle.emplace(std::move(*bundle));
            vm.endpoint_status = UiCheckStatus::Ok;
            vm.last_kernel_error.clear();
        }
        cancel_latency_locked();
        invalidate_route_locked();
        rebuild_vm_static_locked();
    }
    schedule_ui_sync();
    refresh_proxies_async();
}

// Always acquire the process lock before mu. A queued CLI notification can be
// behind this command, so compare the published state before touching listeners.
std::expected<infra::RuntimeLock, std::string> SessionController::Impl::lock_current_runtime() {
    auto lock = infra::RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto disk = load_local_state(data_dir);
    if (!disk) return std::unexpected(disk.error());
    {
        std::lock_guard lk(mu);
        if (!disk->pending && profiles == disk->profiles &&
            static_cast<const KernelSettings&>(disk->settings) == static_cast<const KernelSettings&>(settings) &&
            disk->settings.system_proxy_enabled == settings.system_proxy_enabled &&
            disk->settings.system_proxy_bypass == settings.system_proxy_bypass) return lock;
    }
    core_tasks.post([this] { reconcile_runtime(); });
    return std::unexpected(std::string(tr("本机配置已更改，请重新操作", "Local configuration changed. Retry the operation.")));
}

void SessionController::Impl::edit_config(ConfigEdit edit, ReloadMode mode, bool notify_sync) {
    core_tasks.post([this, edit = std::move(edit), mode, notify_sync] {
        apply_edit(edit, mode, notify_sync);
    });
}

bool SessionController::Impl::apply_edit(ConfigEdit edit, ReloadMode mode, bool notify_sync) {
    AppSettings before;
    {
        std::lock_guard lk(mu);
        before = settings;
    }
    auto next = before;
    edit(next);
    if (before == next && mode != ReloadMode::CheckOrStart && mode != ReloadMode::Start && mode != ReloadMode::RemoveService) return true;
    return apply_config(before, std::move(next), mode, notify_sync);
}

void SessionController::Impl::hot_reload_core_async(
    ReloadMode mode, std::optional<ProfileActivation> activation) {
    core_tasks.post([this, mode, activation = std::move(activation)] {
        AppSettings before;
        {
            std::lock_guard lk(mu);
            before = settings;
        }
        auto next = before;
        if (activation) next.active_profile_id = activation->id;
        if (!apply_config(before, std::move(next), mode, activation.has_value())) return;
        if (activation && !activation->alert_title.empty()) {
            host->notify_alert(activation->alert_title, activation->alert_message, false);
            show_toast(std::format("{} · {}", activation->alert_title, activation->alert_message), false, 4500);
        }
    });
}

bool SessionController::Impl::apply_profile_change(
    ProfileChange change, const std::vector<ProfileEntry>& expected_profiles, const AppSettings& expected_settings) {
    return apply_config(expected_settings, change.settings, ReloadMode::CheckIfRunning,
                        false, ProfileCommit{change, expected_profiles});
}

bool SessionController::Impl::apply_config(
    const AppSettings& before, AppSettings next, ReloadMode mode, bool notify_sync,
    std::optional<ProfileCommit> profile_commit) {
    // Commands run in FIFO order. No session mutex is held across remote calls.
    const auto fail = [this](std::string message) {
        show_toast(std::move(message), true, 4800);
        return false;
    };
    const auto with_kernel_edit = [&](AppSettings local) {
        static_cast<KernelSettings&>(local) = static_cast<const KernelSettings&>(next);
        return local;
    };
    const bool replace_preferences = profile_commit && with_kernel_edit(before) != next;
    const auto conflict = [&] {
        if (profile_commit && profiles != profile_commit->previous) return true;
        if (replace_preferences) return settings != before;
        return static_cast<const KernelSettings&>(settings) != static_cast<const KernelSettings&>(before);
    };
    const auto stale = std::string(tr("配置已变更，请重新操作", "Configuration changed. Retry the operation."));
    std::optional<std::filesystem::path> exe;
    {
        std::unique_lock lk(mu);
        if (conflict()) {
            lk.unlock();
            return fail(stale);
        }
        exe = core_exe;
    }
    const bool running = !runtime.exited();
    const bool android = host->target_platform() == TargetPlatform::Android;
    if (mode == ReloadMode::ReconnectVpn && (!android || !running)) return false;
    if (next.yaml_override != before.yaml_override && !trim_sv(next.yaml_override).empty()) {
        if (auto valid = validate_clash_yaml(next.yaml_override); !valid) return fail(valid.error());
    }
    if (ports_overlap(next)) {
        return fail(std::string(tr("代理端口冲突", "Conflicting proxy ports")));
    }
    auto bundle = profile_commit ? make_runtime_bundle(profile_commit->change) : load_runtime_bundle(data_dir, next);
    if (!bundle) return fail(bundle.error());
    const auto& old_config = static_cast<const KernelSettings&>(before);
    const bool new_options = old_config != static_cast<const KernelSettings&>(next);
    bool changed = new_options || !applied_bundle || *applied_bundle != *bundle;
    if (android && !running && profile_commit && !new_options) {
        auto old = load_runtime_bundle(data_dir, before);
        changed = !old || *old != *bundle;
    }
    const auto transition = mode == ReloadMode::ReconnectVpn ? Transition::ReconnectVpn
        : mode == ReloadMode::RemoveService && running && runtime.service_owned() ? Transition::Transfer
        : choose_transition(running, mode == ReloadMode::CheckOrStart || mode == ReloadMode::Start,
                            changed, *host, runtime, next);
    const bool handover = transition == Transition::Transfer;
    const bool launch = handover || transition == Transition::ReconnectVpn || transition == Transition::Start;
    const bool check = mode == ReloadMode::CheckIfRunning || mode == ReloadMode::CheckOrStart;
    if (transition != Transition::None && check && next.preflight_canary_enabled) {
        CanaryContext context{bundle->extra_sources, bundle->primary_health_unusable};
        if (running) context.current_port = before.mixed_port;
        const auto report = run_shadow_canary_probe(exe.value_or(std::filesystem::path{}), data_dir,
            bundle->primary_yaml, next, context, !options.isolated);
        if (!report.syntax_ok || !report.failure_reason.empty()) return fail(report.failure_reason);
    }

    // The desktop owns the whole transaction, including service IPC and publication.
    std::optional<infra::RuntimeLock> runtime_lock;
    if (!android && !options.isolated) {
        auto lock = lock_current_runtime();
        if (!lock) return fail(lock.error());
        runtime_lock.emplace(std::move(*lock));
    }
    if (shutting_down.load()) return false;
    std::optional<ProfilePublication> staged;
    if (profile_commit) {
        staged.emplace(data_dir, profile_commit->change, profile_commit->previous);
        if (auto prepared = staged->stage(); !prepared) return fail(prepared.error());
    }
    if (running && transition != Transition::None && !applied_bundle) {
        auto old = load_runtime_bundle(data_dir, before);
        if (!old) return fail(old.error());
        applied_bundle.emplace(std::move(*old));
    }

    // Only the current desktop owner can publish or recover a live reload.
    // A prewarmed candidate has its own lifecycle and no published record.
    const auto control_dir = !android && !options.isolated ? data_dir : std::filesystem::path{};
    std::unique_ptr<SessionRuntime> previous;
    if (handover) {
        auto transferred = runtime.transfer(data_dir, exe, before, next, *bundle);
        if (!transferred) {
            report_core_failure(transferred.error());
            return false;
        }
        previous = std::move(*transferred);
    } else if (launch) {
        begin_start();
        auto launched = runtime.launch(data_dir, exe, next, *bundle, transition == Transition::ReconnectVpn);
        if (!launched) {
            report_core_failure(launched.error());
            return false;
        }
    } else if (transition == Transition::Reload) {
        auto result = android ? runtime.launch(data_dir, exe, next, *bundle)
                              : runtime.reload(before, next, *bundle, control_dir);
        if (!result) {
            report_core_failure(result.error());
            return false;
        }
    }

    // Merge only kernel fields. UI preferences may have changed during the RPC.
    const bool log_changed = next.core_log_level != before.core_log_level;
    std::expected<void, std::string> saved;
    const bool enable_proxy = transition == Transition::Start && next.system_proxy_enabled &&
                              !options.isolated && host->supports_system_proxy();
    if (enable_proxy) saved = runtime.set_proxy(true, next.mixed_port, next.system_proxy_bypass);
    const bool acquired_proxy = enable_proxy && saved.has_value();
    const auto active = (launch || running) && !runtime.exited() ? kernel.running_info() : std::nullopt;
    if (saved && (launch || running) && !active) {
        saved = std::unexpected(std::string(tr("内核已退出，配置未提交", "Core exited before configuration commit")));
    }
    SessionUpdate publication;
    if (saved && !options.isolated) {
        if (!android) {
            publication = active ? runtime_record(*active, next, host->is_system_proxy_active(next.mixed_port))
                                 : KernelRuntimeState{};
        } else if (active && transition != Transition::None) {
            publication = VpnRevision{active->runtime_yaml_path.filename().string(), transition == Transition::Start};
        } else if (!active && changed) {
            // Offline edits must not leave a shortcut to the previous route.
            publication = VpnRevision{};
        }
    }
    if (saved) {
        std::lock_guard lk(mu);
        if (conflict()) {
            saved = std::unexpected(stale);
        } else if (staged) {
            if (!replace_preferences && settings != before) {
                next = with_kernel_edit(settings);
                profile_commit->change.settings = next;
            }
            saved = staged->publish(!options.isolated, publication);
        } else {
            auto merged = with_kernel_edit(settings);
            if (!options.isolated && (merged != settings || launch || transition == Transition::Reload)) {
                saved = save_settings(data_dir, merged, publication);
            }
            next = std::move(merged);
        }
        if (saved) {
            settings = std::move(next);
            if (profile_commit) {
                profiles = std::move(profile_commit->change.profiles);
                sync_background_jobs_locked();
            }
            set_active_yaml_locked(settings.active_profile_id ? bundle->primary_yaml : std::string{});
            if (changed && transition == Transition::None) invalidate_route_locked();
            if (transition != Transition::None) {
                applied_bundle.emplace(std::move(*bundle));
                cancel_latency_locked();
                invalidate_route_locked();
                if (settings.active_profile_id != before.active_profile_id) {
                    proxies_snap = {};
                    vm.groups.clear();
                    vm.sticky_regions.clear();
                    vm.exit_node_name.clear();
                    vm.exit_delay_ms = 0;
                    vm.exit_region_code = "--";
                }
            }
            if (notify_sync && !options.isolated && settings.webdav.enabled && settings.webdav.auto_sync) {
                monitors.notify_config_mutated();
            }
            rebuild_vm_static_locked();
            if (transition == Transition::Reload) {
                kernel_state = kernel_state::Running{*active};
                vm.tun_enabled = android || settings.tun_enabled;
                vm.mixed_port = settings.mixed_port;
                vm.proxy_mode = settings.mode;
                vm.endpoint_status = UiCheckStatus::Ok;
                vm.last_kernel_error.clear();
                if (const auto* record = std::get_if<KernelRuntimeState>(&publication)) {
                    vm.system_proxy = record->system_proxy_enabled;
                }
            }
        }
    }
    if (!saved) {
        // Persistence failed after application. Compensate before accepting the next command.
        std::expected<void, std::string> restored;
        if (transition == Transition::Start) restored = runtime.release(next, acquired_proxy);
        else if (handover) restored = runtime.undo_transfer(std::move(previous), before, next);
        else if (launch) restored = runtime.launch(data_dir, exe, before, *applied_bundle);
        else if (transition == Transition::Reload) {
            restored = android ? runtime.launch(data_dir, exe, before, *applied_bundle)
                               : runtime.reload(next, before, *applied_bundle);
            if (restored && !control_dir.empty()) restored = clear_control_update(data_dir);
        }
        if (launch || !restored) {
            report_core_failure(restored ? saved.error() : std::format("{} · {}", saved.error(), restored.error()));
            return false;
        }
        return fail(saved.error());
    }
    if (previous) {
        if (auto retired = runtime.retire(std::move(previous), before); !retired) show_toast(retired.error(), true);
    }
    if (launch) {
        publish_running(*active);
    } else if (transition == Transition::Reload) {
        if (auto info = kernel.running_info(); info && log_changed) {
            start_ws_streams(*info);
        }
        refresh_proxies_async(true);
    }
    schedule_ui_sync();
    return true;
}

void SessionController::Impl::apply_region_lock(RegionLockChange change) {
    edit_config([change = std::move(change)](KernelSettings& next) {
        if (change.scope) next.region_lock_scope = *change.scope;
        if (change.region) {
            next.primary_locked_region = trim_copy(*change.region);
            next.sticky_target_region = next.primary_locked_region;
            if (next.primary_locked_region.empty()) next.region_lock_scope = RegionLockScope::Off;
            else if (next.region_lock_scope == RegionLockScope::Off) {
                next.region_lock_scope = RegionLockScope::CurrentSubscription;
            }
        }
        if (change.switch_mode) next.region_lock_switch = *change.switch_mode;
        if (change.exhausted) next.region_lock_exhausted = *change.exhausted;
        if (next.region_lock_scope == RegionLockScope::Off) {
            next.primary_locked_region.clear();
            next.sticky_target_region.clear();
            next.sticky_guard_mode = StickyGuardMode::Off;
        } else {
            next.sticky_guard_mode = StickyGuardMode::SameRegionFallback;
        }
    });
}

void SessionController::Impl::save_tun_scope(TunScopeMode mode, std::vector<TunScopeEntry> entries) {
    edit_config([mode, entries = std::move(entries)](KernelSettings& next) {
        next.tun_scope_mode = mode;
        next.tun_scope_entries = entries;
    });
}

void SessionController::Impl::on_per_app_result(TunScopeMode mode, std::vector<std::string> entries) {
    std::vector<TunScopeEntry> parsed;
    ankerl::unordered_dense::set<std::string> seen;
    for (const auto& pkg : entries) {
        auto clean = trim_copy(pkg);
        if (!clean.empty() && seen.insert(to_lower_ascii(clean)).second) {
            parsed.push_back({TunScopeEntryKind::Process, std::move(clean), {}});
        }
    }
    save_tun_scope(mode, std::move(parsed));
}

} // namespace cclash::app
