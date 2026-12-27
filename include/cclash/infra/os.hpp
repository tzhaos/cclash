#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <ctime>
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

namespace cclash::infra {

inline constexpr std::string_view kTunServiceName = "cclashTunService";
inline constexpr std::string_view kServiceIpcAddr = "127.0.0.1:37898";
inline constexpr std::string_view kSingleInstancePipe = R"(\\.\pipe\cclash_single_instance_v1)";

[[nodiscard]] inline std::tm local_time_safe(std::time_t timestamp) noexcept {
    std::tm result{};
#ifdef _WIN32
    localtime_s(&result, &timestamp);
#else
    localtime_r(&timestamp, &result);
#endif
    return result;
}

// Executable & data paths + atomic file I/O
[[nodiscard]] std::filesystem::path current_executable_path();
[[nodiscard]] bool is_portable_mode();
[[nodiscard]] std::filesystem::path default_data_dir();

[[nodiscard]] std::expected<void, std::string> write_atomic_bytes(
    const std::filesystem::path& path,
    std::span<const uint8_t> bytes);

[[nodiscard]] std::expected<void, std::string> write_atomic_string(
    const std::filesystem::path& path,
    std::string_view text);

[[nodiscard]] std::expected<std::vector<uint8_t>, std::string> read_binary_file(
    const std::filesystem::path& path);

[[nodiscard]] std::expected<std::string, std::string> read_text_file(
    const std::filesystem::path& path);

// WinINet system proxy fuse
struct SystemProxySnapshot {
    bool enabled = false;
    std::string server;
    std::string bypass;
    std::string auto_config_url;
    uint32_t raw_flags = 0;

    [[nodiscard]] bool operator==(const SystemProxySnapshot&) const = default;
};

[[nodiscard]] SystemProxySnapshot get_live_system_proxy();
[[nodiscard]] std::expected<void, std::string> set_system_proxy(
    bool enabled,
    std::string_view server,
    std::string_view bypass);
[[nodiscard]] std::expected<void, std::string> restore_system_proxy(
    const SystemProxySnapshot& snapshot);

[[nodiscard]] bool is_loopback_proxy_server(std::string_view server, uint16_t port);
[[nodiscard]] std::expected<bool, std::string> clear_stale_loopback_proxy(uint16_t port);
[[nodiscard]] bool wait_for_local_port(uint16_t port, std::chrono::milliseconds timeout);
[[nodiscard]] bool is_process_elevated();

class SystemProxyController {
public:
    SystemProxyController() = default;
    ~SystemProxyController();
    SystemProxyController(const SystemProxyController&) = delete;
    SystemProxyController& operator=(const SystemProxyController&) = delete;
    SystemProxyController(SystemProxyController&& other) noexcept;
    SystemProxyController& operator=(SystemProxyController&& other) noexcept;

    [[nodiscard]] bool is_active() const noexcept { return active_; }
    [[nodiscard]] uint16_t active_port() const noexcept { return active_port_; }
    [[nodiscard]] const std::optional<SystemProxySnapshot>& original_snapshot() const noexcept {
        return original_snapshot_;
    }

    [[nodiscard]] std::expected<void, std::string> enable(uint16_t port, std::string_view bypass);
    [[nodiscard]] std::expected<void, std::string> reassert(uint16_t port, std::string_view bypass);
    [[nodiscard]] std::expected<void, std::string> disable_and_restore();
    [[nodiscard]] std::expected<void, std::string> disable_and_restore_for_port(uint16_t port_hint);
    [[nodiscard]] bool reconcile_external_state(uint16_t port);

    // Disarms RAII restore on destruction (used by one-shot CLI `proxy on`).
    void disarm() noexcept { active_ = false; }

    [[nodiscard]] static bool is_elevated() { return is_process_elevated(); }

private:
    std::optional<SystemProxySnapshot> original_snapshot_;
    bool active_ = false;
    uint16_t active_port_ = 0;
};

// cclashTunService SCM & authenticated loopback HTTP IPC
[[nodiscard]] std::filesystem::path service_token_path();

struct ServiceHealth {
    bool running = false;
    std::optional<domain::KernelRunningInfo> info;

    [[nodiscard]] bool operator==(const ServiceHealth&) const = default;
};

// Decouples Layer 2 IPC server transport from Layer 3 KernelSupervisor (strict DAG).
struct ServiceCoreCallbacks {
    std::function<std::expected<domain::KernelRunningInfo, std::string>(
        const std::filesystem::path& core_exe,
        const std::filesystem::path& data_dir,
        std::string_view profile_yaml,
        const domain::AppSettings& settings,
        std::span<const domain::SubscriptionSource> extra_sources,
        bool primary_health_unusable)>
        start_core;
    std::function<void()> stop_core;
    std::function<bool()> is_core_running;
};

[[nodiscard]] std::expected<void, std::string> run_service_ipc_server(
    std::shared_ptr<std::atomic<bool>> stop_flag,
    ServiceCoreCallbacks callbacks);

[[nodiscard]] std::expected<void, std::string> run_service_ipc_server_on(
    std::string_view bind_addr,
    const std::filesystem::path& token_path,
    std::shared_ptr<std::atomic<bool>> stop_flag,
    ServiceCoreCallbacks callbacks);

[[nodiscard]] std::optional<ServiceHealth> client_probe_service();
[[nodiscard]] std::optional<ServiceHealth> client_probe_service_on(
    std::string_view addr,
    const std::filesystem::path& token_path);

[[nodiscard]] std::expected<domain::KernelRunningInfo, std::string> client_service_start_core(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::span<const domain::SubscriptionSource> extra_sources = {},
    bool primary_health_unusable = false);

[[nodiscard]] std::expected<domain::KernelRunningInfo, std::string> client_service_start_core_on(
    std::string_view addr,
    const std::filesystem::path& token_path,
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::span<const domain::SubscriptionSource> extra_sources = {},
    bool primary_health_unusable = false);

[[nodiscard]] std::expected<void, std::string> client_service_stop_core();
[[nodiscard]] std::expected<void, std::string> client_service_stop_core_on(
    std::string_view addr,
    const std::filesystem::path& token_path);

[[nodiscard]] domain::TunServiceStatus query_tun_service_status();
[[nodiscard]] std::expected<void, std::string> install_and_start_tun_service(
    const std::filesystem::path& exe_path);
[[nodiscard]] std::expected<void, std::string> stop_and_uninstall_tun_service();
[[nodiscard]] std::expected<void, std::string> run_windows_service_dispatcher(
    void (*worker)(std::shared_ptr<std::atomic<bool>>));
struct ElevationOutcome {
    domain::ElevationStatus status = domain::ElevationStatus::Failed;
    std::string error;

    [[nodiscard]] bool ok() const noexcept { return status == domain::ElevationStatus::Ok; }
    [[nodiscard]] bool operator==(const ElevationOutcome&) const = default;
};

[[nodiscard]] ElevationOutcome request_elevated_service_command_ex(
    const std::filesystem::path& exe_path,
    std::string_view arguments,
    void* parent_hwnd = nullptr);

[[nodiscard]] ElevationOutcome ensure_tun_service_ready_with_uac(void* parent_hwnd = nullptr);

[[nodiscard]] std::expected<void, std::string> request_elevated_service_command(
    const std::filesystem::path& exe_path,
    std::string_view arguments);

// Registry & OS helpers
[[nodiscard]] bool is_autostart_enabled();
[[nodiscard]] std::expected<void, std::string> set_autostart_enabled(
    bool enabled,
    const std::filesystem::path& exe_path,
    bool silent_start = false);

[[nodiscard]] bool is_clash_scheme_registered();
[[nodiscard]] std::expected<void, std::string> set_clash_scheme_registered(
    bool enabled,
    const std::filesystem::path& exe_path);

[[nodiscard]] bool is_system_ui_language_zh();
[[nodiscard]] bool open_in_explorer(const std::filesystem::path& path);
[[nodiscard]] std::vector<std::string> list_running_user_processes();
[[nodiscard]] std::string current_computer_name();

// Windows DPAPI current-user secret encryption (CryptProtectData / CryptUnprotectData, CRYPTPROTECT_UI_FORBIDDEN)
[[nodiscard]] std::expected<std::string, std::string> dpapi_protect_to_base64(std::string_view plaintext);
[[nodiscard]] std::expected<std::string, std::string> dpapi_unprotect_from_base64(std::string_view b64_cipher);

// Named-Pipe single-instance IPC (\\.\pipe\cclash_single_instance_v1)
class SingleInstanceServer {
public:
    using ArgsCallback = std::function<void(const std::vector<std::string>&)>;

    SingleInstanceServer();
    ~SingleInstanceServer();
    SingleInstanceServer(const SingleInstanceServer&) = delete;
    SingleInstanceServer& operator=(const SingleInstanceServer&) = delete;

    [[nodiscard]] std::expected<void, std::string> start(
        ArgsCallback on_args,
        std::string_view pipe_name = kSingleInstancePipe);
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

[[nodiscard]] bool try_forward_to_running(
    const std::vector<std::string>& args,
    std::string_view pipe_name = kSingleInstancePipe);

} // namespace cclash::infra
