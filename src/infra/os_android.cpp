#include "cclash/infra/os.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <format>
#include <thread>

#include "cbase/app_identity.hpp"
#include "cbase/crypto.hpp"
#include "cbase/os.hpp"
#include "cclash/domain/text.hpp"

namespace cclash::infra {

namespace {

const cbase::AppIdentity& cclash_app_identity() {
    static const cbase::AppIdentity kId{
        "cclash",
        "cclash",
        "ArtCraft",
        "0.2.0",
        "cclash",
        "cclash-setup",
        "cclash — Native C++23 Proxy Client",
        "portable.txt",
        cbase::AppIdentity::make_magic("CCSETUP2"),
    };
    return kId;
}

bool try_connect_loopback_port_once(uint16_t port, int timeout_ms) noexcept {
    if (port == 0) return false;
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    if (fd < 0) return false;

    const int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        (void)::fcntl(fd, F_SETFL, flags | O_NONBLOCK);
    }

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    bool ok = false;
    const int rc = ::connect(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr));
    if (rc == 0) {
        ok = true;
    } else if (errno == EINPROGRESS || errno == EWOULDBLOCK) {
        pollfd pfd{};
        pfd.fd = fd;
        pfd.events = POLLOUT;
        if (::poll(&pfd, 1, timeout_ms) > 0 &&
            (pfd.revents & POLLOUT) &&
            !(pfd.revents & (POLLERR | POLLHUP))) {
            int so_err = 0;
            socklen_t so_len = sizeof(so_err);
            if (::getsockopt(fd, SOL_SOCKET, SO_ERROR, &so_err, &so_len) == 0 && so_err == 0) {
                ok = true;
            }
        }
    }
    ::close(fd);
    return ok;
}

} // namespace

// ============================================================================
// Paths & Atomic File I/O (delegated to cbase cross-platform primitives)
// ============================================================================

std::filesystem::path current_executable_path() {
    return cbase::current_executable_path();
}

bool is_portable_mode() {
    return false;
}

std::filesystem::path default_data_dir() {
    return cbase::resolve_app_data_dir(cclash_app_identity());
}

std::expected<void, std::string> write_atomic_bytes(
    const std::filesystem::path& path,
    std::span<const uint8_t> bytes) {
    return cbase::write_binary_file_atomic(path, bytes);
}

std::expected<void, std::string> write_atomic_string(
    const std::filesystem::path& path,
    std::string_view text) {
    return cbase::write_text_file_atomic(path, text);
}

std::expected<std::vector<uint8_t>, std::string> read_binary_file(
    const std::filesystem::path& path) {
    return cbase::read_binary_file(path);
}

std::expected<std::string, std::string> read_text_file(
    const std::filesystem::path& path) {
    return cbase::read_text_file(path);
}

// ============================================================================
// System Proxy & Loopback Port Helpers (Android uses VpnService, not WinINet)
// ============================================================================

SystemProxySnapshot get_live_system_proxy() {
    return SystemProxySnapshot{};
}

std::expected<void, std::string> set_system_proxy(
    bool /*enabled*/,
    std::string_view /*server*/,
    std::string_view /*bypass*/) {
    return std::unexpected("System proxy is not supported on Android; use VpnService");
}

std::expected<void, std::string> restore_system_proxy(const SystemProxySnapshot& /*snapshot*/) {
    return {};
}

bool is_loopback_proxy_server(std::string_view server, uint16_t port) {
    if (port == 0) return false;
    const std::string target_ip = std::format("127.0.0.1:{}", port);
    const std::string target_lh = std::format("localhost:{}", port);
    size_t pos = 0;
    while (pos <= server.size()) {
        const size_t semi = server.find(';', pos);
        std::string_view part =
            (semi == std::string_view::npos) ? server.substr(pos) : server.substr(pos, semi - pos);
        if (const auto eq = part.find('='); eq != std::string_view::npos) {
            part = part.substr(eq + 1);
        }
        part = domain::trim_sv(part);
        if (domain::istarts_with(part, "http://")) part.remove_prefix(7);
        else if (domain::istarts_with(part, "https://")) part.remove_prefix(8);
        while (!part.empty() && part.back() == '/') part.remove_suffix(1);
        if (domain::iequals(part, target_ip) || domain::iequals(part, target_lh)) {
            return true;
        }
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    return false;
}

std::expected<bool, std::string> clear_stale_loopback_proxy(uint16_t /*port*/) {
    return false;
}

bool wait_for_local_port(uint16_t port, std::chrono::milliseconds timeout) {
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (true) {
        const auto now = std::chrono::steady_clock::now();
        const auto rem_ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - now).count();
        const int slice = static_cast<int>(std::clamp<int64_t>(rem_ms, 10, 100));
        if (try_connect_loopback_port_once(port, slice)) {
            return true;
        }
        if (std::chrono::steady_clock::now() >= deadline) {
            return false;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    }
}

bool is_process_elevated() {
    return false;
}

SystemProxyController::~SystemProxyController() = default;

SystemProxyController::SystemProxyController(SystemProxyController&& other) noexcept
    : original_snapshot_(std::move(other.original_snapshot_)),
      active_(other.active_),
      active_port_(other.active_port_) {
    other.active_ = false;
    other.active_port_ = 0;
}

SystemProxyController& SystemProxyController::operator=(SystemProxyController&& other) noexcept {
    if (this != &other) {
        original_snapshot_ = std::move(other.original_snapshot_);
        active_ = other.active_;
        active_port_ = other.active_port_;
        other.active_ = false;
        other.active_port_ = 0;
    }
    return *this;
}

std::expected<void, std::string> SystemProxyController::enable(
    uint16_t /*port*/,
    std::string_view /*bypass*/) {
    return std::unexpected("System proxy is not supported on Android; use VpnService");
}

std::expected<void, std::string> SystemProxyController::reassert(
    uint16_t /*port*/,
    std::string_view /*bypass*/) {
    return std::unexpected("System proxy is not supported on Android; use VpnService");
}

std::expected<void, std::string> SystemProxyController::disable_and_restore() {
    active_ = false;
    active_port_ = 0;
    original_snapshot_.reset();
    return {};
}

std::expected<void, std::string> SystemProxyController::disable_and_restore_for_port(
    uint16_t /*port_hint*/) {
    return disable_and_restore();
}

bool SystemProxyController::reconcile_external_state(uint16_t /*port*/) {
    return false;
}

// ============================================================================
// Windows SCM / IPC / Registry Stubs (Not Applicable on Android)
// ============================================================================

std::filesystem::path service_token_path() {
    return default_data_dir() / "service.token";
}

std::expected<void, std::string> run_service_ipc_server(
    std::shared_ptr<std::atomic<bool>> /*stop_flag*/,
    ServiceCoreCallbacks /*callbacks*/) {
    return std::unexpected("Windows TUN service IPC is unavailable on Android");
}

std::expected<void, std::string> run_service_ipc_server_on(
    std::string_view /*bind_addr*/,
    const std::filesystem::path& /*token_path*/,
    std::shared_ptr<std::atomic<bool>> /*stop_flag*/,
    ServiceCoreCallbacks /*callbacks*/) {
    return std::unexpected("Windows TUN service IPC is unavailable on Android");
}

std::optional<ServiceHealth> client_probe_service() {
    return std::nullopt;
}

std::optional<ServiceHealth> client_probe_service_on(
    std::string_view /*addr*/,
    const std::filesystem::path& /*token_path*/) {
    return std::nullopt;
}

std::expected<domain::KernelRunningInfo, std::string> client_service_start_core(
    const std::filesystem::path& /*core_exe*/,
    const std::filesystem::path& /*data_dir*/,
    std::string_view /*profile_yaml*/,
    const domain::AppSettings& /*settings*/,
    std::span<const domain::SubscriptionSource> /*extra_sources*/,
    bool /*primary_health_unusable*/) {
    return std::unexpected("Windows TUN service is unavailable on Android");
}

std::expected<domain::KernelRunningInfo, std::string> client_service_start_core_on(
    std::string_view /*addr*/,
    const std::filesystem::path& /*token_path*/,
    const std::filesystem::path& /*core_exe*/,
    const std::filesystem::path& /*data_dir*/,
    std::string_view /*profile_yaml*/,
    const domain::AppSettings& /*settings*/,
    std::span<const domain::SubscriptionSource> /*extra_sources*/,
    bool /*primary_health_unusable*/) {
    return std::unexpected("Windows TUN service is unavailable on Android");
}

std::expected<void, std::string> client_service_stop_core() {
    return std::unexpected("Windows TUN service is unavailable on Android");
}

std::expected<void, std::string> client_service_stop_core_on(
    std::string_view /*addr*/,
    const std::filesystem::path& /*token_path*/) {
    return std::unexpected("Windows TUN service is unavailable on Android");
}

domain::TunServiceStatus query_tun_service_status() {
    return domain::TunServiceStatus::NotInstalled;
}

std::expected<void, std::string> install_and_start_tun_service(
    const std::filesystem::path& /*exe_path*/) {
    return std::unexpected("Windows TUN service is unavailable on Android");
}

std::expected<void, std::string> stop_and_uninstall_tun_service() {
    return std::unexpected("Windows TUN service is unavailable on Android");
}

std::expected<void, std::string> run_windows_service_dispatcher(
    void (* /*worker*/)(std::shared_ptr<std::atomic<bool>>)) {
    return std::unexpected("Windows SCM dispatcher is unavailable on Android");
}

ElevationOutcome request_elevated_service_command_ex(
    const std::filesystem::path& /*exe_path*/,
    std::string_view /*arguments*/,
    void* /*parent_hwnd*/) {
    return ElevationOutcome{domain::ElevationStatus::Failed, "UAC elevation is unavailable on Android"};
}

ElevationOutcome ensure_tun_service_ready_with_uac(void* /*parent_hwnd*/) {
    return ElevationOutcome{domain::ElevationStatus::Failed, "Windows TUN service is unavailable on Android"};
}

std::expected<void, std::string> request_elevated_service_command(
    const std::filesystem::path& /*exe_path*/,
    std::string_view /*arguments*/) {
    return std::unexpected("UAC elevation is unavailable on Android");
}

bool is_autostart_enabled() {
    return false;
}

std::expected<void, std::string> set_autostart_enabled(
    bool /*enabled*/,
    const std::filesystem::path& /*exe_path*/,
    bool /*silent_start*/) {
    return std::unexpected("Windows autostart registry is unavailable on Android");
}

bool is_clash_scheme_registered() {
    return false;
}

std::expected<void, std::string> set_clash_scheme_registered(
    bool /*enabled*/,
    const std::filesystem::path& /*exe_path*/) {
    return std::unexpected("Windows URI scheme registry is unavailable on Android");
}

bool is_system_ui_language_zh() {
    return cbase::is_system_locale_zh();
}

bool open_in_explorer(const std::filesystem::path& /*path*/) {
    return false;
}

std::vector<std::string> list_running_user_processes() {
    return {};
}

std::string current_computer_name() {
    return cbase::current_device_name();
}

std::expected<std::string, std::string> dpapi_protect_to_base64(std::string_view plaintext) {
    return cbase::protect_secret_to_base64(plaintext);
}

std::expected<std::string, std::string> dpapi_unprotect_from_base64(std::string_view b64_cipher) {
    return cbase::unprotect_secret_from_base64(b64_cipher);
}

struct SingleInstanceServer::Impl {};

SingleInstanceServer::SingleInstanceServer() = default;
SingleInstanceServer::~SingleInstanceServer() = default;

std::expected<void, std::string> SingleInstanceServer::start(
    ArgsCallback /*on_args*/,
    std::string_view /*pipe_name*/) {
    return std::unexpected("Named-pipe single-instance IPC is unavailable on Android");
}

void SingleInstanceServer::stop() {}

bool try_forward_to_running(
    const std::vector<std::string>& /*args*/,
    std::string_view /*pipe_name*/) {
    return false;
}

} // namespace cclash::infra
