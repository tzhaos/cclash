#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <shellapi.h>

#include <atomic>
#include <chrono>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <CLI/CLI.hpp>

#include "cclash/app/session_controller.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"
#include "cclash/ui/tray_host.hpp"
#include "cclash/ui/workbench_state.hpp"

import cgui;
import cgui.kit;
import cclash.ui;

namespace {

void service_worker_entry(std::shared_ptr<std::atomic<bool>> stop_flag) {
    (void)cclash::engine::run_tun_service_ipc_server(std::move(stop_flag));
}

int run_quiet_uninstall_cleanup() {
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;
    (void)try_forward_to_running({"__CCLASH_QUIT__"});
    (void)client_service_stop_core();
    if (is_process_elevated() && query_tun_service_status() != TunServiceStatus::NotInstalled) {
        (void)stop_and_uninstall_tun_service();
    }
    const auto data_dir = default_data_dir();
    const auto runtime = load_runtime_state(data_dir);
    const auto restored = clear_stale_loopback_proxy(runtime ? runtime->mixed_port : load_settings(data_dir).mixed_port);
    if (restored) (void)clear_runtime_state(data_dir);
    (void)set_autostart_enabled(false, {});
    (void)set_clash_scheme_registered(false, {});
    return restored ? 0 : 1;
}

std::vector<std::string> parse_cmdline_utf8() {
    std::vector<std::string> out;
    int argc = 0;
    LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    if (!argv) return out;
    out.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i) {
        out.push_back(cclash::infra::wide_to_utf8(argv[i]));
    }
    LocalFree(argv);
    return out;
}

} // namespace

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    using namespace cclash::app;
    using namespace cclash::domain;
    using namespace cclash::engine;
    using namespace cclash::infra;
    using namespace cclash::ui;

    const auto cmd_args = parse_cmdline_utf8();
    std::vector<const char*> argv_ptrs;
    argv_ptrs.reserve(cmd_args.size() + 1u);
    if (cmd_args.empty()) {
        argv_ptrs.push_back("cclash.exe");
    } else {
        for (const auto& s : cmd_args) {
            argv_ptrs.push_back(s.c_str());
        }
    }

    CLI::App cli_app{"cclash — Native C++23 Proxy Desktop Client"};
    cli_app.allow_extras();

    bool run_service = false;
    bool install_service = false;
    bool uninstall_service = false;
    bool uninstall_quiet = false;
    bool silent_flag = false;
    std::string capture_png_str;
    std::string post_update_from_str;
    std::vector<std::string> positionals;
    LaunchOptions opts;

    cli_app.add_flag("--run-service", run_service, "Run as Windows cclashTunService");
    cli_app.add_flag("--install-service", install_service, "Install and start cclashTunService");
    cli_app.add_flag("--uninstall-service", uninstall_service, "Stop and uninstall cclashTunService");
    cli_app.add_flag("--uninstall-quiet", uninstall_quiet, "Perform quiet uninstall cleanup");
    cli_app.add_flag("--isolated", opts.isolated, "Run in isolated temporary sandbox");
    cli_app.add_flag("--oobe", opts.force_onboarding, "Force open first-run OOBE initialization flow");
    cli_app.add_flag("--minimized,--silent", silent_flag, "Start minimized to system tray");
    cli_app.add_flag("--enable-tun", opts.enable_tun, "Enable TUN mode on startup");
    cli_app.add_option("--capture-png", capture_png_str, "Render initial frame to PNG and exit");
    cli_app.add_option("--post-update-from", post_update_from_str, "Previous version after live auto-update");
    cli_app.add_option("deep_link", positionals, "Optional clash:// or mihomo:// deep link");

    try {
        cli_app.parse(static_cast<int>(argv_ptrs.size()), argv_ptrs.data());
    } catch (const CLI::ParseError& error) {
        return error.get_exit_code();
    }

    if (cli_app.count("--capture-png")) {
        if (capture_png_str.empty()) return 1;
        opts.isolated = true;
        opts.capture_png = std::filesystem::path(utf8_to_wide(capture_png_str));
    }
    if (opts.isolated && (run_service || install_service || uninstall_service || uninstall_quiet)) {
        return 1;
    }
    if (run_service) {
        auto r = run_windows_service_dispatcher(&service_worker_entry);
        return r ? 0 : 1;
    }
    if (install_service) {
        auto r = install_and_start_tun_service(current_executable_path());
        return r ? 0 : 1;
    }
    if (uninstall_service) {
        auto r = stop_and_uninstall_tun_service();
        return r ? 0 : 1;
    }
    if (uninstall_quiet) {
        return run_quiet_uninstall_cleanup();
    }

    opts.minimized = silent_flag;
    if (!post_update_from_str.empty()) {
        opts.post_update_from = post_update_from_str;
    }
    for (const auto& candidate : positionals) {
        if (parse_clash_deep_link(candidate).has_value()) {
            opts.deep_link = candidate;
            break;
        }
    }
    if (!opts.deep_link) {
        for (const auto& candidate : cli_app.remaining()) {
            if (parse_clash_deep_link(candidate).has_value()) {
                opts.deep_link = candidate;
                break;
            }
        }
    }

    // Serialize the gap between probing the pipe and publishing our own server.
    SingleInstanceServer single_instance;
    std::optional<RuntimeLock> startup_lock;
    if (!opts.isolated) {
        auto lock = RuntimeLock::acquire();
        if (!lock) return 1;
        startup_lock.emplace(std::move(*lock));
        std::vector<std::string> forward;
        if (opts.deep_link) forward.push_back(*opts.deep_link);
        if (opts.enable_tun) forward.push_back("--enable-tun");
        if (!opts.minimized) forward.push_back("__CCLASH_SHOW__");
        if (try_forward_to_running(forward)) {
            return 0;
        }
    }

    cgui::App app;
    cgui::kit::init(app);

    cgui::WindowHandle<WorkbenchView> handle;
    cgui::Window* win_ptr = nullptr;
    void* hwnd_ptr = nullptr;

    UiBridge bridge;
    bridge.post_to_ui = [&app](std::function<void()> task) {
        app.platform().post_to_foreground(std::move(task));
    };
    bridge.apply_vm = [&app, &handle](WorkbenchState&& next_vm) {
        handle.update(app, [&](WorkbenchView& view, cgui::Window& w, cgui::Context<WorkbenchView>& cx) {
            view.set_vm(std::move(next_vm));
            cx.notify();
            w.refresh();
        });
    };
    bridge.apply_theme = [&app, &win_ptr, &hwnd_ptr](std::string_view preset, AppearanceMode) {
        if (!cgui::kit::set_theme_by_name(app, preset)) {
            cgui::kit::set_theme(app, cgui::kit::ThemePreset::FluentLight);
        }
        const bool is_dark = cgui::kit::theme(app).is_dark;
        if (hwnd_ptr) {
            cgui::kit::sync_win32_dwm_chrome(hwnd_ptr, is_dark);
        }
        if (win_ptr) {
            win_ptr->refresh();
        }
    };
    bridge.is_system_dark = []() -> bool {
        return cgui::kit::detect_system_theme_mode() == cgui::kit::ThemeMode::Dark;
    };
    bridge.set_clipboard_text = [&win_ptr](std::string_view txt) {
        if (win_ptr) win_ptr->set_clipboard_text(txt);
    };
    bridge.open_file_dialog = [&win_ptr](std::string_view title, std::string_view fname, std::string_view fspec)
        -> std::vector<std::string> {
        if (!win_ptr) return {};
        cgui::PathPromptOptions po;
        po.title = std::string(title);
        po.files = true;
        po.directories = false;
        po.multiple = false;
        po.filters.push_back(cgui::FileDialogFilter{std::string(fname), std::string(fspec)});
        return win_ptr->prompt_for_paths(po);
    };
    bridge.open_directory_dialog = [&win_ptr](std::string_view title) -> std::optional<std::string> {
        if (!win_ptr) return std::nullopt;
        cgui::PathPromptOptions po;
        po.title = std::string(title);
        po.files = false;
        po.directories = true;
        po.multiple = false;
        auto res = win_ptr->prompt_for_paths(po);
        return res.empty() ? std::nullopt : std::optional<std::string>(std::move(res.front()));
    };
    bridge.save_file_dialog = [&win_ptr](std::string_view title,
                                         std::string_view default_name,
                                         std::string_view default_ext,
                                         std::string_view fname,
                                         std::string_view fspec) -> std::optional<std::string> {
        if (!win_ptr) return std::nullopt;
        cgui::SavePathPromptOptions so;
        so.title = std::string(title);
        so.default_filename = std::string(default_name);
        so.default_extension = std::string(default_ext);
        so.filters.push_back(cgui::FileDialogFilter{std::string(fname), std::string(fspec)});
        return win_ptr->prompt_for_new_path(so);
    };
    bridge.show_window = [&win_ptr, &hwnd_ptr]() {
        if (hwnd_ptr) show_and_focus_hwnd(hwnd_ptr);
        if (win_ptr) win_ptr->activate();
    };
    bridge.hide_window = [&hwnd_ptr]() {
        if (hwnd_ptr) hide_hwnd(hwnd_ptr);
    };
    bridge.quit_app = [&app]() {
        app.quit();
    };
    bridge.schedule_ui_timer = [&win_ptr](std::uint32_t delay_ms, std::function<void()> fn) {
        if (win_ptr) {
            win_ptr->schedule_at(
                std::chrono::steady_clock::now() + std::chrono::milliseconds(delay_ms),
                std::move(fn));
        }
    };

    auto session = std::make_unique<SessionController>(opts, std::move(bridge), make_win32_platform_host());
    WorkbenchState init_vm = session->initial_vm();
    WorkbenchCallbacks cbs = session->make_callbacks();

    cgui::WindowOptions win_opts;
    win_opts.title = "cclash";
    win_opts.size = cgui::size(cgui::px(1040.0f), cgui::px(680.0f));
    win_opts.min_size = cgui::size(cgui::px(840.0f), cgui::px(560.0f));
    win_opts.borderless = true;
    win_opts.resizable = true;
    win_opts.visible = !opts.minimized;
    win_opts.center = true;
    win_opts.icon_resource_id = 1;
    win_opts.window_class_name = "cclash_main_window";
    win_opts.app_user_model_id = "cclash.desktop";
    win_opts.renderer = cgui::RendererBackend::Auto;

    auto cycle_sidebar = cbs.on_cycle_sidebar;
    auto nav_back = cbs.on_nav_back;
    auto nav_forward = cbs.on_nav_forward;
    handle = app.open_window<WorkbenchView>(
        win_opts,
        [init_vm = std::move(init_vm), cbs = std::move(cbs)](cgui::Window&, cgui::Context<WorkbenchView>&) mutable {
            return WorkbenchView{std::move(init_vm), std::move(cbs)};
        });

    win_ptr = handle.get(app);
    if (!win_ptr) {
        session->shutdown();
        return 1;
    }
    hwnd_ptr = win_ptr->platform_window().native_handle();

    configure_window_chrome(
        *win_ptr,
        std::move(cycle_sidebar),
        [&session]() -> bool {
            return session->should_close_window();
        },
        std::move(nav_back),
        std::move(nav_forward),
        [&app, &handle]() {
            handle.update(app, [](WorkbenchView& view, cgui::Window& w, cgui::Context<WorkbenchView>& cx) {
                toggle_command_palette(view.handles(), w);
                cx.notify();
                w.refresh();
            });
        },
        [&app, &handle]() -> bool {
            bool handled = false;
            handle.update(app, [&](WorkbenchView& view, cgui::Window& w, cgui::Context<WorkbenchView>& cx) {
                if (is_command_palette_open(view.handles())) {
                    set_command_palette_open(view.handles(), false, w);
                    cx.notify();
                    w.refresh();
                    handled = true;
                } else if (view.vm().context_menu.kind != UiContextMenuKind::None) {
                    view.callbacks().on_close_context_menu();
                    handled = true;
                } else if (view.vm().modal.kind != UiModalKind::None) {
                    view.callbacks().on_close_modal();
                    handled = true;
                }
            });
            return handled;
        });

    if (!opts.isolated) {
        auto listening = single_instance.start([&session](const std::vector<std::string>& forwarded) {
            session->handle_forwarded_args(forwarded);
        });
        if (!listening) return 1;
    }

    session->start(hwnd_ptr);
    startup_lock.reset();

    if (opts.capture_png) {
        const auto capture_path = *opts.capture_png;
        win_ptr->schedule_at(
            std::chrono::steady_clock::now() + std::chrono::milliseconds(1800),
            [&app, &session, win_ptr, capture_path]() {
                std::error_code ec;
                if (capture_path.has_parent_path()) {
                    std::filesystem::create_directories(capture_path.parent_path(), ec);
                }
                win_ptr->draw_frame();
                if (!cgui::kit::save_frame_png(*win_ptr, capture_path)) {
                    (void)win_ptr->set_renderer_backend(cgui::RendererBackend::Cpu);
                    win_ptr->draw_frame();
                    (void)cgui::kit::save_frame_png(*win_ptr, capture_path);
                }
                session->shutdown();
                app.quit();
            });
    }

    app.run();

    session->shutdown();
    single_instance.stop();
    return 0;
}
