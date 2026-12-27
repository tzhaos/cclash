#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"
#include "cclash/engine/yaml_engine.hpp"

namespace cclash::app {

struct HostTrayQuickNode {
    std::string group_name;
    std::string node_name;
    std::string label;
    bool active = false;
};

struct HostTrayTelemetry {
    domain::TrayMode mode = domain::TrayMode::Idle;
    domain::ProxyMode proxy_mode = domain::ProxyMode::Rule;
    bool core_running = false;
    bool system_proxy = false;
    bool tun_enabled = false;
    bool is_zh = true;
    std::string tooltip = "cclash";
    std::string active_group;
    std::string active_node;
    std::uint64_t download_bps = 0;
    std::uint64_t upload_bps = 0;
    std::uint32_t active_connections = 0;
    std::vector<HostTrayQuickNode> quick_nodes;
};

struct HostTrayCallbacks {
    std::function<void()> on_show_main_window;
    std::function<void(bool)> on_toggle_system_proxy;
    std::function<void(bool)> on_toggle_tun;
    std::function<void(domain::ProxyMode)> on_set_proxy_mode;
    std::function<void(std::string, std::string)> on_select_quick_node;
    std::function<void()> on_system_resume;
    std::function<void()> on_quit;
};

struct HostElevationOutcome {
    domain::ElevationStatus status = domain::ElevationStatus::Failed;
    std::string error;

    [[nodiscard]] bool ok() const noexcept { return status == domain::ElevationStatus::Ok; }
};

class PlatformHost {
public:
    virtual ~PlatformHost() = default;

    // Platform identity & paths
    [[nodiscard]] virtual domain::TargetPlatform target_platform() const noexcept = 0;
    [[nodiscard]] virtual std::string_view update_asset_suffix() const noexcept = 0;
    [[nodiscard]] virtual std::filesystem::path data_dir() const = 0;
    [[nodiscard]] virtual std::filesystem::path geodata_dir() const { return data_dir(); }
    [[nodiscard]] virtual std::optional<std::filesystem::path> core_exe_path(
        const std::filesystem::path& resolved_data_dir,
        const std::optional<std::filesystem::path>& configured_path) const = 0;

    // System locale, port probing & OS utilities
    [[nodiscard]] virtual bool is_system_language_zh() const = 0;
    [[nodiscard]] virtual bool wait_for_local_port(
        uint16_t port,
        std::chrono::milliseconds timeout) const = 0;
    [[nodiscard]] virtual std::vector<std::string> list_running_processes() const { return {}; }
    virtual bool open_data_dir(const std::filesystem::path& /*dir*/) { return false; }

    // System proxy (desktop only; Android uses VpnService)
    [[nodiscard]] virtual bool supports_system_proxy() const noexcept { return false; }
    [[nodiscard]] virtual std::expected<void, std::string> enable_system_proxy(
        uint16_t /*port*/,
        std::string_view /*bypass*/) {
        return std::unexpected("System proxy is not supported on this platform");
    }
    [[nodiscard]] virtual std::expected<void, std::string> reassert_system_proxy(
        uint16_t /*port*/,
        std::string_view /*bypass*/) {
        return std::unexpected("System proxy is not supported on this platform");
    }
    [[nodiscard]] virtual std::expected<void, std::string> disable_system_proxy(uint16_t /*port_hint*/) {
        return {};
    }
    [[nodiscard]] virtual bool is_system_proxy_active() const noexcept { return false; }
    [[nodiscard]] virtual bool is_system_proxy_drifted(uint16_t /*expected_port*/) const { return false; }
    virtual void clear_stale_system_proxy(uint16_t /*port*/) {}

    // TUN / Service privilege management (Windows UAC SCM vs Android VpnService)
    [[nodiscard]] virtual bool supports_tun_service() const noexcept { return false; }
    [[nodiscard]] virtual bool is_elevated() const { return false; }
    [[nodiscard]] virtual bool is_tun_service_installed() const { return false; }
    [[nodiscard]] virtual bool is_tun_service_running() const { return false; }
    [[nodiscard]] virtual bool probe_tun_service_ipc() const { return false; }
    [[nodiscard]] virtual HostElevationOutcome ensure_tun_ready(void* /*main_hwnd*/) {
        return HostElevationOutcome{domain::ElevationStatus::Ok, {}};
    }
    [[nodiscard]] virtual HostElevationOutcome uninstall_tun_service(void* /*main_hwnd*/) {
        return HostElevationOutcome{
            domain::ElevationStatus::Failed, "TUN service is not applicable on this platform"};
    }
    [[nodiscard]] virtual std::expected<domain::KernelRunningInfo, std::string> start_core_via_tun_service(
        const std::filesystem::path& /*core_exe*/,
        const std::filesystem::path& /*resolved_data_dir*/,
        std::string_view /*profile_yaml*/,
        const domain::AppSettings& /*settings*/,
        std::span<const engine::SubscriptionSource> /*extra_sources*/,
        bool /*primary_health_unusable*/) {
        return std::unexpected("TUN service is not supported on this platform");
    }
    virtual void stop_core_via_tun_service() {}

    // Tray (Windows) / Foreground Notification & QS Tile (Android)
    virtual void start_tray(
        void* /*main_hwnd*/,
        HostTrayCallbacks /*callbacks*/,
        HostTrayTelemetry /*initial*/) {}
    virtual void update_tray_or_notification(HostTrayTelemetry /*telemetry*/) {}
    virtual void notify_alert(
        std::string_view /*title*/,
        std::string_view /*message*/,
        bool /*is_error*/) {}
    virtual void stop_tray() {}

    // Window / App Lifecycle & OS Integration
    [[nodiscard]] virtual bool is_window_visible(void* /*main_hwnd*/) const { return true; }
    [[nodiscard]] virtual bool is_auto_start_enabled() const { return false; }
    [[nodiscard]] virtual std::expected<void, std::string> set_auto_start(
        bool /*enable*/,
        bool /*silent*/) {
        return {};
    }
    [[nodiscard]] virtual bool is_clash_scheme_registered() const { return false; }
    [[nodiscard]] virtual std::expected<void, std::string> register_clash_scheme(bool /*enable*/) {
        return {};
    }
    [[nodiscard]] virtual std::expected<void, std::string> launch_uwp_loopback_tool() {
        return std::unexpected("UWP loopback tool is Windows-only");
    }

    // App Updater Installer Launcher (Windows setup.exe vs Android APK installer)
    [[nodiscard]] virtual HostElevationOutcome launch_installer(
        const std::filesystem::path& /*installer_path*/,
        std::string_view /*from_version*/,
        std::string_view /*to_version*/,
        bool /*is_dark*/,
        bool /*is_zh*/,
        bool /*is_hidden*/,
        void* /*main_hwnd*/) {
        return HostElevationOutcome{domain::ElevationStatus::Failed, "Installer launch not supported"};
    }
    virtual void launch_installer_on_exit(const std::filesystem::path& /*installer_path*/) {}

    // Background scheduler & mobile OS pickers (no-op on desktop)
    virtual void schedule_background_jobs(
        std::int32_t /*sub_hours*/,
        std::int32_t /*sync_hours*/,
        std::int32_t /*geo_hours*/,
        bool /*auto_start*/) {}
    virtual void open_per_app_picker(
        domain::TunScopeMode /*mode*/,
        const std::vector<domain::TunScopeEntry>& /*entries*/) {}
    virtual void open_system_battery_settings() {}
};

#ifdef _WIN32
[[nodiscard]] std::unique_ptr<PlatformHost> make_win32_platform_host();
#endif

} // namespace cclash::app
