#include "session_impl.hpp"

#include <algorithm>
#include <array>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

void SessionController::Impl::copy_proxy_env(std::string_view shell) {
    uint16_t port = 7897;
    {
        std::lock_guard lk(mu);
        port = vm.mixed_port;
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
}

void SessionController::Impl::bind_shell(WorkbenchCallbacks& cbs) {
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

    cbs.on_copy_proxy_env = [this](std::string_view shell) { copy_proxy_env(shell); };
}

void SessionController::Impl::bind_logs(WorkbenchCallbacks& cbs) {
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
}

void SessionController::Impl::bind_stats(WorkbenchCallbacks& cbs) {
    cbs.on_stats_set_time_range = [this](StatsTimeRange range) {
        {
            std::lock_guard lk(mu);
            stats_time_range = range;
            refresh_stats_vm_locked();
        }
        schedule_ui_sync();
    };

    cbs.on_stats_set_scope = [this](StatsTrafficScope scope) {
        {
            std::lock_guard lk(mu);
            stats_scope = scope;
            refresh_stats_vm_locked();
        }
        schedule_ui_sync();
    };

    cbs.on_stats_set_dimension = [this](StatsDimension dim) {
        {
            std::lock_guard lk(mu);
            stats_dimension = dim;
            refresh_stats_vm_locked();
        }
        schedule_ui_sync();
    };

    cbs.on_stats_cycle_sort = [this]() {
        {
            std::lock_guard lk(mu);
            stats_sort_by = static_cast<StatsSortBy>((static_cast<uint8_t>(stats_sort_by) + 1u) % 4u);
            refresh_stats_vm_locked();
        }
        schedule_ui_sync();
    };

    cbs.on_stats_search_changed = [this](std::string q) {
        {
            std::lock_guard lk(mu);
            stats_search = std::move(q);
            refresh_stats_vm_locked();
        }
        schedule_ui_sync();
    };

    cbs.on_stats_clear = [this]() {
        std::filesystem::path stats_path;
        {
            std::lock_guard lk(mu);
            if (!options.isolated) stats_path = data_dir / "traffic_stats.json";
        }
        traffic_stats.clear(stats_path);
        {
            std::lock_guard lk(mu);
            refresh_stats_vm_locked();
        }
        schedule_ui_sync();
        show_toast(std::string(tr("流量统计已清空", "Traffic stats cleared")), false);
    };
}

void SessionController::Impl::bind_appearance(WorkbenchCallbacks& cbs) {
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
                    if (vm.diag.active_tab == DiagnosticsTab::Link) {
                        rerun_diag = true;
                    }
                } else {
                    vm.diag.headline.clear();
                    vm.diag.elapsed_ms = 0;
                    vm.diag.hops.clear();
                    vm.diag.repairs.clear();
                    vm.diag.groups.clear();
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
        if (auto r = host->set_auto_start(enabled, silent); !r) {
            show_toast(r.error(), true);
            return;
        }
        {
            std::lock_guard lk(mu);
            settings.autostart = enabled;
            vm.settings.auto_start = enabled;
            persist_settings_locked(false);
            sync_background_jobs_locked();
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
            if (auto r = host->set_auto_start(true, silent); !r) {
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
}

void SessionController::Impl::bind_overlays(WorkbenchCallbacks& cbs) {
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
        bool stop_qr = false;
        {
            std::lock_guard lk(mu);
            stop_qr = (vm.modal.kind == UiModalKind::LanQrTransfer);
            vm.modal = UiModalState{};
        }
        if (stop_qr) stop_lan_qr_transfer();
        else schedule_ui_sync();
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
            ++toast_seq;
            vm.toast.visible = false;
        }
        schedule_ui_sync();
    };
}

void SessionController::Impl::on_system_dark_changed(bool dark) {
    std::string preset;
    bool apply = false;
    {
        std::lock_guard lk(mu);
        if (settings.appearance_mode == AppearanceMode::System) {
            preset = resolve_preset_for_darkness(settings.theme_preset, dark);
            vm.settings.theme_preset = preset;
            apply = true;
        }
    }
    if (apply) {
        if (bridge.apply_theme) bridge.apply_theme(preset, AppearanceMode::System);
        schedule_ui_sync();
    }
}

} // namespace cclash::app
