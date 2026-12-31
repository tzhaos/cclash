#pragma once

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/app/platform_host.hpp"
#include "host/android_host_actions.hpp"

namespace cclash::android {

class AndroidPlatformHost final : public app::PlatformHost {
public:
    AndroidPlatformHost(
        std::filesystem::path data_dir,
        bool system_is_zh,
        AndroidHostActions actions);
    ~AndroidPlatformHost() override;

    [[nodiscard]] domain::TargetPlatform target_platform() const noexcept override;
    [[nodiscard]] std::string_view update_asset_suffix() const noexcept override;
    [[nodiscard]] std::filesystem::path data_dir() const override;
    [[nodiscard]] std::filesystem::path geodata_dir() const override;
    [[nodiscard]] std::optional<std::filesystem::path> core_exe_path(
        const std::filesystem::path& resolved_data_dir,
        const std::optional<std::filesystem::path>& configured_path) const override;

    [[nodiscard]] bool is_system_language_zh() const override;
    [[nodiscard]] bool wait_for_local_port(
        uint16_t port,
        std::chrono::milliseconds timeout) const override;

    void update_tray_or_notification(app::HostTrayTelemetry telemetry) override;
    void notify_alert(
        std::string_view title,
        std::string_view message,
        bool is_error) override;

    [[nodiscard]] app::HostElevationOutcome launch_installer(
        const std::filesystem::path& installer_path,
        std::string_view from_version,
        std::string_view to_version,
        bool is_dark,
        bool is_zh,
        bool is_hidden,
        void* main_hwnd) override;

    void schedule_background_jobs(
        std::int32_t sub_hours,
        std::int32_t sync_hours,
        std::int32_t geo_hours,
        bool auto_start) override;

    void open_per_app_picker(
        domain::TunScopeMode mode,
        const std::vector<domain::TunScopeEntry>& entries) override;

    void open_system_battery_settings() override;

private:
    std::filesystem::path data_dir_;
    bool system_is_zh_ = true;
    AndroidHostActions actions_;
    std::string device_abi_;
    std::chrono::steady_clock::time_point last_notif_push_{};
    std::string last_notif_node_;
    std::int32_t last_notif_delay_ms_ = 0;
    bool last_notif_running_ = false;
};

[[nodiscard]] std::unique_ptr<app::PlatformHost> make_android_platform_host(
    std::filesystem::path data_dir,
    bool system_is_zh,
    AndroidHostActions actions);

} // namespace cclash::android
