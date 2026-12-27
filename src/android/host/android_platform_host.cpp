#include "host/android_platform_host.hpp"

#include <chrono>
#include <utility>

#include "cbase/os.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::android {

namespace {

std::string serialize_packages_json(const std::vector<domain::TunScopeEntry>& entries) {
    std::string out;
    out.push_back('[');
    bool first = true;
    for (const auto& entry : entries) {
        if (entry.kind != domain::TunScopeEntryKind::Process || entry.value.empty()) continue;
        if (!first) out.push_back(',');
        first = false;
        out.push_back('"');
        for (char c : entry.value) {
            if (c == '\\' || c == '"') out.push_back('\\');
            out.push_back(c);
        }
        out.push_back('"');
    }
    out.push_back(']');
    return out;
}

} // namespace

AndroidPlatformHost::AndroidPlatformHost(
    std::filesystem::path data_dir,
    bool system_is_zh,
    AndroidHostActions actions)
    : data_dir_(std::move(data_dir)),
      system_is_zh_(system_is_zh),
      actions_(std::move(actions)) {
    i18n::set_system_language_zh(system_is_zh_);
    if (actions_.get_device_abi) {
        device_abi_ = actions_.get_device_abi();
    }
    if (device_abi_.empty()) {
        device_abi_ = "arm64-v8a";
    }

    engine::AndroidVpnKernelHooks vpn_hooks;
    vpn_hooks.start_vpn = actions_.start_vpn;
    vpn_hooks.stop_vpn = actions_.stop_vpn;
    vpn_hooks.reload_vpn = actions_.reload_vpn;
    vpn_hooks.is_running = actions_.is_vpn_running;
    engine::set_android_vpn_kernel_hooks(std::move(vpn_hooks));
}

AndroidPlatformHost::~AndroidPlatformHost() {
    engine::reset_android_vpn_kernel_hooks();
}

domain::TargetPlatform AndroidPlatformHost::target_platform() const noexcept {
    return domain::TargetPlatform::Android;
}

std::string_view AndroidPlatformHost::update_asset_suffix() const noexcept {
    return device_abi_;
}

std::filesystem::path AndroidPlatformHost::data_dir() const {
    return data_dir_;
}

std::filesystem::path AndroidPlatformHost::geodata_dir() const {
    return data_dir_ / "geodata";
}

std::optional<std::filesystem::path> AndroidPlatformHost::core_exe_path(
    const std::filesystem::path& resolved_data_dir,
    const std::optional<std::filesystem::path>& configured_path) const {
    if (auto probed = engine::discover_existing_core(resolved_data_dir, configured_path)) {
        return probed->path;
    }
    return std::nullopt;
}

bool AndroidPlatformHost::is_system_language_zh() const {
    return system_is_zh_;
}

bool AndroidPlatformHost::wait_for_local_port(
    uint16_t port,
    std::chrono::milliseconds timeout) const {
    return infra::wait_for_local_port(port, timeout);
}

void AndroidPlatformHost::update_tray_or_notification(app::HostTrayTelemetry telemetry) {
    if (!actions_.update_vpn_notification) return;
    if (!telemetry.core_running) {
        last_notif_running_ = false;
        return;
    }

    const auto now = std::chrono::steady_clock::now();
    const bool state_changed = !last_notif_running_ || telemetry.active_node != last_notif_node_;
    const bool elapsed_ok = last_notif_push_.time_since_epoch().count() == 0 ||
                            std::chrono::duration_cast<std::chrono::milliseconds>(now - last_notif_push_).count() >= 1200;
    if (!state_changed && !elapsed_ok) return;

    last_notif_push_ = now;
    last_notif_running_ = true;
    last_notif_node_ = telemetry.active_node;
    actions_.update_vpn_notification(
        telemetry.download_bps,
        telemetry.upload_bps,
        telemetry.active_connections,
        telemetry.active_node);
}

void AndroidPlatformHost::notify_alert(
    std::string_view title,
    std::string_view message,
    bool /*is_error*/) {
    if (!actions_.show_toast) return;
    const std::string_view text = message.empty() ? title : message;
    if (!text.empty()) {
        actions_.show_toast(text);
    }
}

app::HostElevationOutcome AndroidPlatformHost::launch_installer(
    const std::filesystem::path& installer_path,
    std::string_view /*from_version*/,
    std::string_view /*to_version*/,
    bool /*is_dark*/,
    bool /*is_zh*/,
    bool /*is_hidden*/,
    void* /*main_hwnd*/) {
    if (!actions_.install_apk) {
        return app::HostElevationOutcome{
            domain::ElevationStatus::Failed, "Android APK installer bridge unavailable"};
    }
    actions_.install_apk(cbase::path_to_utf8(installer_path));
    return app::HostElevationOutcome{domain::ElevationStatus::Ok, {}};
}

void AndroidPlatformHost::schedule_background_jobs(
    std::int32_t sub_hours,
    std::int32_t sync_hours,
    std::int32_t geo_hours,
    bool auto_start) {
    if (actions_.schedule_background_jobs) {
        actions_.schedule_background_jobs(sub_hours, sync_hours, geo_hours, auto_start);
    }
}

void AndroidPlatformHost::open_per_app_picker(
    domain::TunScopeMode mode,
    const std::vector<domain::TunScopeEntry>& entries) {
    if (!actions_.open_per_app_picker) return;
    actions_.open_per_app_picker(static_cast<int>(mode), serialize_packages_json(entries));
}

void AndroidPlatformHost::open_system_battery_settings() {
    if (actions_.ui_action) {
        actions_.ui_action("battery", 0);
    }
}

std::unique_ptr<app::PlatformHost> make_android_platform_host(
    std::filesystem::path data_dir,
    bool system_is_zh,
    AndroidHostActions actions) {
    return std::make_unique<AndroidPlatformHost>(
        std::move(data_dir), system_is_zh, std::move(actions));
}

} // namespace cclash::android
