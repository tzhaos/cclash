#include "session_impl.hpp"

#include <algorithm>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/yaml_engine.hpp"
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

void SessionController::Impl::bind_network(WorkbenchCallbacks& cbs) {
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
        core_tasks.post([this, alive_tok = alive, clean = trim_copy(bypass)]() mutable {
            if (!alive_tok->load()) return;
            if (clean.empty()) clean = default_windows_proxy_bypass();
            if (options.isolated) return;
            auto lock = lock_current_runtime();
            if (!lock) {
                show_toast(lock.error(), true);
                return;
            }
            std::uint16_t port;
            std::string previous;
            {
                std::lock_guard lk(mu);
                port = vm.mixed_port;
                previous = settings.system_proxy_bypass;
            }
            const bool owned = !options.isolated && host->is_system_proxy_active(port);
            if (owned) {
                if (auto result = host->reassert_system_proxy(port, port, clean); !result) {
                    show_toast(result.error(), true);
                    return;
                }
            }
            std::expected<void, std::string> saved;
            {
                std::lock_guard lk(mu);
                auto next = settings;
                next.system_proxy_bypass = clean;
                if (!options.isolated) {
                    const auto* info = running_info_locked();
                    const auto record = info ? runtime_record(*info, next, owned) : KernelRuntimeState{};
                    saved = save_settings(data_dir, next, record);
                }
                if (saved) {
                    settings.system_proxy_bypass = clean;
                    vm.settings.system_proxy_bypass = std::move(clean);
                }
            }
            if (!saved) {
                auto error = saved.error();
                if (owned) {
                    if (auto restored = host->reassert_system_proxy(port, port, previous); !restored) {
                        error += " · " + restored.error();
                    }
                }
                show_toast(std::move(error), true);
                return;
            }
            show_toast(std::string(tr("系统代理绕过列表已保存", "System proxy bypass list saved")));
        });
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

    cbs.on_reset_network_settings = [this] {
        const auto platform = host->target_platform();
        edit_config([platform](KernelSettings& next) {
            const auto defaults = json::app_settings_from_json({}, platform);
            next.mixed_port = defaults.mixed_port;
            next.allow_lan = defaults.allow_lan;
            next.socks_port_enabled = defaults.socks_port_enabled;
            next.http_port_enabled = defaults.http_port_enabled;
            next.ipv6_enabled = defaults.ipv6_enabled;
            next.tcp_concurrent = defaults.tcp_concurrent;
            next.unified_delay = defaults.unified_delay;
            next.global_client_fingerprint = defaults.global_client_fingerprint;
            next.tun_stack = defaults.tun_stack;
            next.tun_mtu = defaults.tun_mtu;
            next.core_log_level = defaults.core_log_level;
        });
    };

    auto port = [this](std::uint16_t KernelSettings::*field) {
        return [this, field](std::uint16_t value) {
            if (!value) return;
            edit_config([field, value](KernelSettings& next) { next.*field = value; }, ReloadMode::IfRunning, false);
        };
    };
    cbs.on_set_mixed_port = port(&KernelSettings::mixed_port);
    cbs.on_set_socks_port = port(&KernelSettings::socks_port);
    cbs.on_set_http_port = port(&KernelSettings::http_port);

    auto option = [this]<typename T>(T KernelSettings::*field) {
        return [this, field](T value) {
            edit_config([field, value](KernelSettings& next) { next.*field = value; });
        };
    };
    cbs.on_set_socks_port_enabled = option(&KernelSettings::socks_port_enabled);
    cbs.on_set_http_port_enabled = option(&KernelSettings::http_port_enabled);
    cbs.on_set_allow_lan = option(&KernelSettings::allow_lan);
    cbs.on_set_ipv6_enabled = option(&KernelSettings::ipv6_enabled);
    cbs.on_set_tcp_concurrent = option(&KernelSettings::tcp_concurrent);
    cbs.on_set_sniffer_enabled = option(&KernelSettings::sniffer_enabled);
    cbs.on_set_find_process_mode = option(&KernelSettings::find_process_mode);
    cbs.on_set_unified_delay = option(&KernelSettings::unified_delay);

    cbs.on_set_client_fingerprint = [this](std::string fp) {
        edit_config([value = trim_copy(fp)](KernelSettings& next) { next.global_client_fingerprint = value; });
    };
    cbs.on_set_test_url = [this](std::string raw_url) {
        auto valid = validate_latency_test_url(raw_url);
        if (!valid) {
            show_toast(valid.error(), true);
            return;
        }
        edit_config([url = std::move(*valid)](KernelSettings& next) { next.latency_test_url = url; });
    };
}

void SessionController::Impl::bind_tun(WorkbenchCallbacks& cbs) {
    cbs.on_set_tun_stack = [this](TunStack stack) {
        edit_config([stack](KernelSettings& next) { next.tun_stack = stack; });
    };
    cbs.on_set_tun_strict_route = [this](bool enabled) {
        edit_config([enabled](KernelSettings& next) { next.tun_strict_route = enabled; });
    };
    cbs.on_set_tun_mtu = [this](std::uint16_t mtu) {
        edit_config([mtu](KernelSettings& next) { next.tun_mtu = std::clamp<std::uint16_t>(mtu, 1280u, 9000u); });
    };
    cbs.on_set_tun_scope_mode = [this](TunScopeMode scope) {
        edit_config([scope](KernelSettings& next) { next.tun_scope_mode = scope; });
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
        save_tun_scope(next, std::move(normalized));
    };

    cbs.on_toggle_service_mode = [this](bool install) {
        if (!host->supports_tun_service()) return;
        if (options.isolated) {
            show_toast(std::string(tr("隔离模式不支持安装 Windows 服务", "Service Mode disabled in isolated mode")), false);
            return;
        }
        core_tasks.post([this, alive_tok = alive, install]() {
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

            if (runtime.service_owned() && !runtime.exited()) {
                AppSettings current;
                {
                    std::lock_guard lk(mu);
                    current = settings;
                }
                if (current.tun_enabled) {
                    show_toast(std::string(tr("请先关闭 TUN，再卸载服务", "Turn off TUN before removing the service")), true);
                    return;
                }
                if (!apply_config(current, current, ReloadMode::RemoveService, false)) return;
            }

            const auto elev = host->uninstall_tun_service(main_hwnd);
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
                if (runtime.exited() &&
                    !apply_edit([](KernelSettings& next) { next.tun_enabled = false; }, ReloadMode::IfRunning, false)) return;
                show_toast(std::string(tr("TUN 服务模式已卸载", "TUN Service Mode uninstalled")), false);
            }
        });
    };
}

void SessionController::Impl::bind_subscriptions(WorkbenchCallbacks& cbs) {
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
        edit_config([enabled](KernelSettings& next) { next.auto_failover_backup = enabled; },
                    ReloadMode::CheckIfRunning);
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

    cbs.on_apply_region_lock = [this](RegionLockChange change) {
        apply_region_lock(std::move(change));
    };
}

} // namespace cclash::app
