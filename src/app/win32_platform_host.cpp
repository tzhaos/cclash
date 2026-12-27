#include "cclash/app/platform_host.hpp"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>

#include <chrono>
#include <filesystem>
#include <format>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "cbase/install.hpp"
#include "cbase/os.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"
#include "cclash/ui/tray_host.hpp"

namespace cclash::app {

namespace {

std::string quote_cli_arg(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    out.push_back('"');
    for (char c : s) {
        if (c == '"') out.append("\\\"");
        else out.push_back(c);
    }
    if (!s.empty() && s.back() == '\\') {
        out.push_back('\\');
    }
    out.push_back('"');
    return out;
}

HostElevationOutcome to_host_elevation(const infra::ElevationOutcome& eo) {
    HostElevationOutcome out;
    switch (eo.status) {
        case domain::ElevationStatus::Ok:       out.status = domain::ElevationStatus::Ok; break;
        case domain::ElevationStatus::Canceled: out.status = domain::ElevationStatus::Canceled; break;
        case domain::ElevationStatus::Failed:   out.status = domain::ElevationStatus::Failed; break;
    }
    out.error = eo.error;
    return out;
}

ui::TrayStateSnapshot to_win32_tray_snapshot(const HostTrayTelemetry& t) {
    ui::TrayStateSnapshot snap;
    switch (t.mode) {
        case domain::TrayMode::Idle:        snap.mode = domain::TrayMode::Idle; break;
        case domain::TrayMode::SystemProxy: snap.mode = domain::TrayMode::SystemProxy; break;
        case domain::TrayMode::Tun:         snap.mode = domain::TrayMode::Tun; break;
        case domain::TrayMode::Dual:        snap.mode = domain::TrayMode::Dual; break;
    }
    snap.proxy_mode = t.proxy_mode;
    snap.system_proxy = t.system_proxy;
    snap.tun_enabled = t.tun_enabled;
    snap.is_zh = t.is_zh;
    snap.tooltip = t.tooltip;
    snap.active_group = t.active_group;
    snap.quick_nodes.reserve(t.quick_nodes.size());
    for (const auto& qn : t.quick_nodes) {
        snap.quick_nodes.push_back(ui::TrayQuickNode{
            qn.group_name, qn.node_name, qn.label, qn.active});
    }
    return snap;
}

class Win32PlatformHost final : public PlatformHost {
public:
    Win32PlatformHost() {
        cclash::i18n::set_system_language_zh(infra::is_system_ui_language_zh());
    }

    ~Win32PlatformHost() override {
        tray_.stop();
    }

    domain::TargetPlatform target_platform() const noexcept override {
        return domain::TargetPlatform::Windows;
    }

    std::string_view update_asset_suffix() const noexcept override {
        return "windows-x64.exe";
    }

    std::filesystem::path data_dir() const override {
        return infra::default_data_dir();
    }

    std::optional<std::filesystem::path> core_exe_path(
        const std::filesystem::path& resolved_data_dir,
        const std::optional<std::filesystem::path>& configured_path) const override {
        if (auto probed = engine::discover_existing_core(resolved_data_dir, configured_path)) {
            return probed->path;
        }
        return std::nullopt;
    }

    bool is_system_language_zh() const override {
        return infra::is_system_ui_language_zh();
    }

    bool wait_for_local_port(uint16_t port, std::chrono::milliseconds timeout) const override {
        return infra::wait_for_local_port(port, timeout);
    }

    std::vector<std::string> list_running_processes() const override {
        return infra::list_running_user_processes();
    }

    bool open_data_dir(const std::filesystem::path& dir) override {
        return infra::open_in_explorer(dir);
    }

    bool supports_system_proxy() const noexcept override { return true; }

    std::expected<void, std::string> enable_system_proxy(
        uint16_t port,
        std::string_view bypass) override {
        return sys_proxy_.enable(port, bypass);
    }

    std::expected<void, std::string> reassert_system_proxy(
        uint16_t port,
        std::string_view bypass) override {
        return sys_proxy_.reassert(port, bypass);
    }

    std::expected<void, std::string> disable_system_proxy(uint16_t port_hint) override {
        return sys_proxy_.disable_and_restore_for_port(port_hint);
    }

    bool is_system_proxy_active() const noexcept override {
        return sys_proxy_.is_active();
    }

    bool is_system_proxy_drifted(uint16_t expected_port) const override {
        const auto live = infra::get_live_system_proxy();
        return !live.enabled || !infra::is_loopback_proxy_server(live.server, expected_port);
    }

    void clear_stale_system_proxy(uint16_t port) override {
        (void)infra::clear_stale_loopback_proxy(port);
    }

    bool supports_tun_service() const noexcept override { return true; }

    bool is_elevated() const override {
        return infra::is_process_elevated();
    }

    bool is_tun_service_installed() const override {
        return infra::query_tun_service_status() != domain::TunServiceStatus::NotInstalled;
    }

    bool is_tun_service_running() const override {
        return infra::query_tun_service_status() == domain::TunServiceStatus::Running;
    }

    bool probe_tun_service_ipc() const override {
        return infra::client_probe_service().has_value();
    }

    HostElevationOutcome ensure_tun_ready(void* main_hwnd) override {
        return to_host_elevation(infra::ensure_tun_service_ready_with_uac(main_hwnd));
    }

    HostElevationOutcome uninstall_tun_service(void* main_hwnd) override {
        const auto elev = infra::request_elevated_service_command_ex(
            infra::current_executable_path(), "--uninstall-service", main_hwnd);
        for (int i = 0; i < 15 && infra::query_tun_service_status() != domain::TunServiceStatus::NotInstalled; ++i) {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        return to_host_elevation(elev);
    }

    std::expected<domain::KernelRunningInfo, std::string> start_core_via_tun_service(
        const std::filesystem::path& core_exe,
        const std::filesystem::path& resolved_data_dir,
        std::string_view profile_yaml,
        const domain::AppSettings& settings,
        std::span<const engine::SubscriptionSource> extra_sources,
        bool primary_health_unusable) override {
        return infra::client_service_start_core(
            core_exe,
            resolved_data_dir,
            profile_yaml,
            settings,
            extra_sources,
            primary_health_unusable);
    }

    void stop_core_via_tun_service() override {
        (void)infra::client_service_stop_core();
    }

    void start_tray(
        void* main_hwnd,
        HostTrayCallbacks callbacks,
        HostTrayTelemetry initial) override {
        ui::TrayCallbacks cbs;
        cbs.on_show_main_window = std::move(callbacks.on_show_main_window);
        cbs.on_toggle_system_proxy = std::move(callbacks.on_toggle_system_proxy);
        cbs.on_toggle_tun = std::move(callbacks.on_toggle_tun);
        cbs.on_set_proxy_mode = std::move(callbacks.on_set_proxy_mode);
        cbs.on_select_quick_node = std::move(callbacks.on_select_quick_node);
        cbs.on_system_resume = std::move(callbacks.on_system_resume);
        cbs.on_quit = std::move(callbacks.on_quit);
        (void)tray_.start(main_hwnd, std::move(cbs), to_win32_tray_snapshot(initial));
    }

    void update_tray_or_notification(HostTrayTelemetry telemetry) override {
        tray_.update_state(to_win32_tray_snapshot(telemetry));
    }

    void notify_alert(std::string_view title, std::string_view message, bool is_error) override {
        tray_.notify_alert(title, message, is_error);
    }

    void stop_tray() override {
        tray_.stop();
    }

    bool is_window_visible(void* main_hwnd) const override {
        if (!main_hwnd) return true;
        return IsWindowVisible(static_cast<HWND>(main_hwnd)) != FALSE;
    }

    bool is_auto_start_enabled() const override {
        return infra::is_autostart_enabled();
    }

    std::expected<void, std::string> set_auto_start(bool enable, bool silent) override {
        return infra::set_autostart_enabled(enable, infra::current_executable_path(), silent);
    }

    bool is_clash_scheme_registered() const override {
        return infra::is_clash_scheme_registered();
    }

    std::expected<void, std::string> register_clash_scheme(bool enable) override {
        return infra::set_clash_scheme_registered(enable, infra::current_executable_path());
    }

    std::expected<void, std::string> launch_uwp_loopback_tool() override {
        const std::filesystem::path check_net(L"C:\\Windows\\System32\\CheckNetIsolation.exe");
        const std::filesystem::path admin_flows(L"C:\\Windows\\System32\\SystemSettingsAdminFlows.exe");
        if (std::filesystem::exists(check_net)) {
            return cbase::launch_detached_process(check_net, "LoopbackExempt -s");
        }
        if (std::filesystem::exists(admin_flows)) {
            return cbase::launch_detached_process(admin_flows);
        }
        return std::unexpected(std::string("Windows UWP Loopback tool not found"));
    }

    HostElevationOutcome launch_installer(
        const std::filesystem::path& installer_path,
        std::string_view from_version,
        std::string_view to_version,
        bool is_dark,
        bool is_zh,
        bool is_hidden,
        void* main_hwnd) override {
        const auto target_dir = infra::current_executable_path().parent_path();
        const std::string target_dir_u8 = cbase::path_to_utf8(target_dir);
        const uint32_t self_pid = static_cast<uint32_t>(GetCurrentProcessId());

        std::string args = std::format(
            "--update-ui --parent-pid {} --install-dir {} --from-version {} --to-version {} --theme {} --lang {}",
            self_pid,
            quote_cli_arg(target_dir_u8),
            quote_cli_arg(from_version),
            quote_cli_arg(to_version),
            is_dark ? "dark" : "light",
            is_zh ? "zh" : "en");
        if (is_hidden) {
            args += " --launch-minimized";
        }

        if (!cbase::is_process_elevated() && cbase::directory_requires_elevation(target_dir)) {
            auto launched = cbase::launch_elevated_detached(installer_path, args, main_hwnd);
            if (!launched) {
                return HostElevationOutcome{domain::ElevationStatus::Canceled, launched.error()};
            }
            return HostElevationOutcome{domain::ElevationStatus::Ok, {}};
        }

        auto launched = cbase::launch_detached_process(installer_path, args);
        if (!launched) {
            return HostElevationOutcome{domain::ElevationStatus::Failed, launched.error()};
        }
        return HostElevationOutcome{domain::ElevationStatus::Ok, {}};
    }

    void launch_installer_on_exit(const std::filesystem::path& installer_path) override {
        std::error_code ex_ec;
        if (!std::filesystem::is_regular_file(installer_path, ex_ec)) return;
        const auto target_dir = infra::current_executable_path().parent_path();
        const std::string target_dir_u8 = cbase::path_to_utf8(target_dir);
        const uint32_t self_pid = static_cast<uint32_t>(GetCurrentProcessId());
        const std::string args = std::format(
            "--auto-update --no-launch --preserve-portable --parent-pid {} --install-dir {}",
            self_pid,
            quote_cli_arg(target_dir_u8));
        if (!cbase::is_process_elevated() && cbase::directory_requires_elevation(target_dir)) {
            (void)cbase::launch_elevated_detached(installer_path, args, nullptr);
        } else {
            (void)cbase::launch_detached_process(installer_path, args);
        }
    }

private:
    infra::SystemProxyController sys_proxy_;
    ui::TrayHost tray_;
};

} // namespace

std::unique_ptr<PlatformHost> make_win32_platform_host() {
    return std::make_unique<Win32PlatformHost>();
}

} // namespace cclash::app
