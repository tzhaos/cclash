#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/app/platform_host.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/kernel_engine.hpp"
#include "cclash/ui/workbench_state.hpp"

namespace cclash::app {

struct LaunchOptions {
    bool isolated = false;
    bool minimized = false;
    bool enable_tun = false;
    bool force_onboarding = false;
    std::optional<std::string> deep_link;
    std::optional<std::filesystem::path> capture_png;
    std::optional<std::string> post_update_from;
};

struct UiBridge {
    std::function<void(std::function<void()>)> post_to_ui;
    std::function<void(const ui::WorkbenchState&)> apply_vm;
    std::function<void(std::string_view theme_preset, domain::AppearanceMode appearance_mode)> apply_theme;
    std::function<bool()> is_system_dark;
    std::function<void(std::string_view)> set_clipboard_text;
    std::function<std::vector<std::string>(
        std::string_view title,
        std::string_view filter_name,
        std::string_view filter_spec)>
        open_file_dialog;
    std::function<std::optional<std::string>(
        std::string_view title,
        std::string_view default_name,
        std::string_view default_ext,
        std::string_view filter_name,
        std::string_view filter_spec)>
        save_file_dialog;
    std::function<std::optional<std::string>(std::string_view title)>
        open_directory_dialog;
    std::function<void()> show_window;
    std::function<void()> hide_window;
    std::function<void()> quit_app;
    std::function<void(std::uint32_t delay_ms, std::function<void()>)> schedule_ui_timer;
};

class SessionController {
public:
    SessionController(
        LaunchOptions options,
        UiBridge bridge,
        std::unique_ptr<PlatformHost> host = nullptr);
    ~SessionController();

    SessionController(const SessionController&) = delete;
    SessionController& operator=(const SessionController&) = delete;

    [[nodiscard]] ui::WorkbenchState initial_vm() const;
    [[nodiscard]] ui::WorkbenchCallbacks make_callbacks();

    void start(void* main_hwnd);
    void handle_forwarded_args(const std::vector<std::string>& args);
    [[nodiscard]] bool should_close_window();
    void shutdown();

    // Direct controller actions (also wired through WorkbenchCallbacks)
    void refresh_exit_ip();
    void toggle_vpn_core();
    void select_region_lock_apply(std::string region);
    void update_geodata_now();

    // Cross-platform & mobile host lifecycle hooks
    void on_android_vpn_state_changed(
        bool running,
        std::string_view controller_addr,
        std::string_view secret,
        std::string_view version);
    void on_android_vpn_log(std::string_view level, std::string_view message);
    void on_per_app_result(domain::TunScopeMode mode, std::vector<std::string> entries);
    void on_background_tick(int mask);
    void on_deep_link(std::string_view url);
    void on_local_yaml_imported(std::string_view name, std::string_view yaml);
    void on_backup_zip_picked(std::filesystem::path zip_path);
    void on_system_dark_changed(bool dark);

    [[nodiscard]] bool is_quitting() const noexcept;
    [[nodiscard]] const LaunchOptions& options() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cclash::app
