#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/kernel_engine.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <unistd.h>

#include <array>
#include <cstring>
#include <format>
#include <mutex>
#include <utility>

#include "cbase/os.hpp"

namespace cclash::engine {

namespace {

std::string random_id() {
    std::array<uint64_t, 2> random{};
    ::arc4random_buf(random.data(), sizeof(random));
    return std::format("{:016x}{:016x}", random[0], random[1]);
}

std::mutex g_android_hooks_mtx;
AndroidVpnKernelHooks g_android_hooks{};

AndroidVpnKernelHooks get_android_vpn_kernel_hooks() {
    std::lock_guard lock(g_android_hooks_mtx);
    return g_android_hooks;
}

} // namespace

void set_android_vpn_kernel_hooks(AndroidVpnKernelHooks hooks) {
    std::lock_guard<std::mutex> lock(g_android_hooks_mtx);
    g_android_hooks = std::move(hooks);
}

void reset_android_vpn_kernel_hooks() {
    std::lock_guard<std::mutex> lock(g_android_hooks_mtx);
    g_android_hooks = AndroidVpnKernelHooks{};
}

std::expected<uint16_t, std::string> allocate_free_loopback_port() {
    const int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, IPPROTO_TCP);
    if (fd < 0) {
        return std::unexpected(std::format("socket failed: {}", std::strerror(errno)));
    }
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = 0;

    if (::bind(fd, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
        const int err = errno;
        ::close(fd);
        return std::unexpected(std::format("bind(127.0.0.1:0) failed: {}", std::strerror(err)));
    }
    sockaddr_in bound{};
    socklen_t len = sizeof(bound);
    if (::getsockname(fd, reinterpret_cast<sockaddr*>(&bound), &len) != 0) {
        const int err = errno;
        ::close(fd);
        return std::unexpected(std::format("getsockname failed: {}", std::strerror(err)));
    }
    const uint16_t port = ntohs(bound.sin_port);
    ::close(fd);
    if (port == 0) {
        return std::unexpected("Allocated loopback port was 0");
    }
    return port;
}

std::string generate_controller_secret() {
    return random_id();
}

std::expected<domain::KernelRunningInfo, std::string> KernelEngine::start(const KernelStartRequest& req) {
    const auto hooks = get_android_vpn_kernel_hooks();
    if (!hooks.start_vpn) return std::unexpected("AndroidVpnKernelHooks::start_vpn is not registered");

    const auto current = running_info();
    std::string ctrl_addr;
    std::string secret;
    if (current) {
        ctrl_addr = current->controller_addr;
        secret = current->secret;
    } else {
        auto port = allocate_free_loopback_port();
        if (!port) return std::unexpected(port.error());
        ctrl_addr = std::format("127.0.0.1:{}", *port);
        secret = generate_controller_secret();
    }
    // The bridge installs the session endpoint after parsing. Keep credentials
    // out of the saved configuration so restoring it does not change its YAML.
    const std::string runtime_yaml = synthesize_runtime_yaml(
        req.profile_yaml, req.settings, {}, {}, req.extra_sources,
        req.primary_health_unusable, domain::TargetPlatform::Android);

    // The app publishes this immutable candidate together with its settings
    // after the service acknowledges it. A delayed Intent keeps its own path.
    const auto runtime_path = req.data_dir / "vpn" / (random_id() + ".yaml");
    if (auto wr = cbase::write_text_file_atomic(runtime_path, runtime_yaml); !wr) {
        return std::unexpected(wr.error());
    }

    auto started = hooks.start_vpn(current.has_value(), req.force_reconnect, runtime_path, ctrl_addr, secret, req.settings);
    if (started) attach_running_info(*started);
    return started;
}

std::expected<void, std::string> KernelEngine::stop() {
    const auto info = running_info();
    if (!info) return {};
    const auto hooks = get_android_vpn_kernel_hooks();
    if (!hooks.stop_vpn) return std::unexpected("AndroidVpnKernelHooks::stop_vpn is not registered");
    auto stopped = hooks.stop_vpn(info->secret);
    if (stopped) clear_running_info();
    return stopped;
}

CanaryProbeReport run_shadow_canary_probe(
    const std::filesystem::path& /*core_exe*/,
    const std::filesystem::path& /*data_dir*/,
    std::string_view primary_yaml,
    const domain::AppSettings& settings,
    CanaryContext context,
    bool /*run_network_probes*/) {
    CanaryProbeReport report;
    if (auto valid = validate_clash_yaml(primary_yaml); !valid) {
        report.failure_reason = valid.error();
        return report;
    }
    const std::string synthesized = synthesize_runtime_yaml(
        primary_yaml,
        settings,
        "127.0.0.1:0",
        "canary-android",
        context.extra,
        context.primary_health_unusable,
        domain::TargetPlatform::Android);
    auto valid = validate_clash_yaml(synthesized);
    report.syntax_ok = valid.has_value();
    if (!valid) report.failure_reason = valid.error();
    // Android checks the configuration only. There is no parallel VPN for network probes.
    return report;
}

} // namespace cclash::engine
