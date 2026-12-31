#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::ui {

struct TrayQuickNode {
    std::string group_name;
    std::string node_name;
    std::string label;
    bool active = false;

    bool operator==(const TrayQuickNode&) const = default;
};

struct TrayStateSnapshot {
    domain::TrayMode mode = domain::TrayMode::Idle;
    domain::ProxyMode proxy_mode = domain::ProxyMode::Rule;
    bool core_running = false;
    bool core_starting = false;
    bool system_proxy = false;
    bool tun_enabled = false;
    bool is_zh = true;
    std::string tooltip = "cclash";
    std::string active_group;
    std::string active_node;
    std::vector<TrayQuickNode> quick_nodes;

    bool operator==(const TrayStateSnapshot&) const = default;
};

struct TrayCallbacks {
    std::function<void()> on_show_main_window;
    std::function<void()> on_open_settings;
    std::function<void()> on_copy_proxy_env;
    std::function<void(bool)> on_toggle_system_proxy;
    std::function<void(bool)> on_toggle_tun;
    std::function<void(domain::ProxyMode)> on_set_proxy_mode;
    std::function<void(std::string, std::string)> on_select_quick_node;
    std::function<void()> on_system_resume;
    std::function<void()> on_quit;
};

void hide_hwnd(void* hwnd) noexcept;
void show_and_focus_hwnd(void* hwnd) noexcept;

class TrayHost {
public:
    TrayHost();
    ~TrayHost();

    TrayHost(const TrayHost&) = delete;
    TrayHost& operator=(const TrayHost&) = delete;
    TrayHost(TrayHost&&) noexcept;
    TrayHost& operator=(TrayHost&&) noexcept;

    bool start(void* main_hwnd, TrayCallbacks callbacks, TrayStateSnapshot initial_state = {});
    void update_state(TrayStateSnapshot state);
    void notify_alert(std::string_view title, std::string_view message, bool is_error = false);
    void stop();

    [[nodiscard]] bool is_running() const noexcept;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace cclash::ui
