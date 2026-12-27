#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"
#include "cclash/ui/workbench_vm.hpp"

namespace cclash::app {

struct LaunchOptions {
    bool isolated = false;
    bool minimized = false;
    bool enable_tun = false;
    bool force_oobe = false;
    std::optional<std::string> deep_link;
    std::optional<std::filesystem::path> capture_png;
};

struct UiBridge {
    std::function<void(std::function<void()>)> post_to_ui;
    std::function<void(const ui::WorkbenchVm&)> apply_vm;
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
    SessionController(LaunchOptions options, UiBridge bridge);
    ~SessionController();

    SessionController(const SessionController&) = delete;
    SessionController& operator=(const SessionController&) = delete;

    [[nodiscard]] ui::WorkbenchVm initial_vm() const;
    [[nodiscard]] ui::WorkbenchCallbacks make_callbacks();

    void start(void* main_hwnd);
    void handle_forwarded_args(const std::vector<std::string>& args);
    [[nodiscard]] bool should_close_window();
    void shutdown();

    [[nodiscard]] bool is_quitting() const noexcept;
    [[nodiscard]] const LaunchOptions& options() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cclash::app
