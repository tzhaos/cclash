#include "cclash/engine/kernel_supervisor.hpp"

#include <arpa/inet.h>
#include <cerrno>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <format>
#include <mutex>

#include "cbase/crypto.hpp"
#include "cbase/os.hpp"
#include "cclash/domain/text.hpp"

namespace cclash::engine {

namespace {

std::mutex g_android_hooks_mtx;
AndroidVpnKernelHooks g_android_hooks{};
std::atomic<uint64_t> g_secret_seq{1};

} // namespace

void set_android_vpn_kernel_hooks(AndroidVpnKernelHooks hooks) {
    std::lock_guard<std::mutex> lock(g_android_hooks_mtx);
    g_android_hooks = std::move(hooks);
}

void reset_android_vpn_kernel_hooks() {
    std::lock_guard<std::mutex> lock(g_android_hooks_mtx);
    g_android_hooks = AndroidVpnKernelHooks{};
}

AndroidVpnKernelHooks get_android_vpn_kernel_hooks() {
    std::lock_guard<std::mutex> lock(g_android_hooks_mtx);
    return g_android_hooks;
}

std::filesystem::path managed_core_path(const std::filesystem::path& data_dir) {
    return data_dir / "libmihomo_vpn.so";
}

std::vector<std::filesystem::path> bundled_core_candidates() {
    return {};
}

std::expected<KernelProbeResult, std::string> probe_core_binary(const std::filesystem::path& exe_path) {
    return KernelProbeResult{exe_path, "Mihomo v1.19.36", true};
}

std::optional<KernelProbeResult> discover_existing_core(
    const std::filesystem::path& data_dir,
    const std::optional<std::filesystem::path>& configured) {
    if (configured && !configured->empty()) {
        return KernelProbeResult{*configured, "Mihomo v1.19.36", true};
    }
    return KernelProbeResult{managed_core_path(data_dir), "Mihomo v1.19.36", true};
}

void ensure_bundled_geodata_seeded(
    const std::filesystem::path& /*core_exe*/,
    const std::filesystem::path& /*data_dir*/) {}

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
    const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    const uint64_t seq = g_secret_seq.fetch_add(1, std::memory_order_relaxed);
    const std::string seed = std::format(
        "cclash-android-secret:{}:{}:{}", now_ns, static_cast<long long>(::getpid()), seq);
    auto hex = cbase::sha256_hex(std::string_view{seed});
    if (hex && hex->size() >= 32) {
        return hex->substr(0, 32);
    }
    return "cclashandroidfallbacksecret00001";
}

struct KernelSupervisor::Impl {
    std::optional<domain::KernelRunningInfo> running_info;
};

KernelSupervisor::KernelSupervisor() : impl_(std::make_unique<Impl>()) {}
KernelSupervisor::~KernelSupervisor() {
    stop();
}
KernelSupervisor::KernelSupervisor(KernelSupervisor&&) noexcept = default;
KernelSupervisor& KernelSupervisor::operator=(KernelSupervisor&&) noexcept = default;

const std::optional<domain::KernelRunningInfo>& KernelSupervisor::running_info() const noexcept {
    static const std::optional<domain::KernelRunningInfo> kEmpty;
    return impl_ ? impl_->running_info : kEmpty;
}

bool KernelSupervisor::is_running() {
    const auto hooks = get_android_vpn_kernel_hooks();
    if (hooks.is_running) {
        const bool alive = hooks.is_running();
        if (!alive && impl_) {
            impl_->running_info.reset();
        }
        return alive;
    }
    return impl_ && impl_->running_info.has_value();
}

std::expected<void, std::string> KernelSupervisor::test_config(
    const std::filesystem::path& /*core_exe*/,
    const std::filesystem::path& data_dir,
    const std::filesystem::path& yaml_path) {
    const auto hooks = get_android_vpn_kernel_hooks();
    if (hooks.test_config) {
        return hooks.test_config(data_dir, yaml_path);
    }
    auto text = cbase::read_text_file(yaml_path);
    if (!text) return std::unexpected(text.error());
    return validate_clash_yaml(*text);
}

std::expected<domain::KernelRunningInfo, std::string> KernelSupervisor::start(
    const std::filesystem::path& /*core_exe*/,
    const std::filesystem::path& data_dir,
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::span<const SubscriptionSource> extra_sources,
    bool primary_health_unusable) {
    const auto hooks = get_android_vpn_kernel_hooks();
    if (!hooks.start_vpn) {
        return std::unexpected("AndroidVpnKernelHooks::start_vpn is not registered");
    }

    auto ctrl_port = allocate_free_loopback_port();
    if (!ctrl_port) return std::unexpected(ctrl_port.error());
    const std::string ctrl_addr = std::format("127.0.0.1:{}", *ctrl_port);
    const std::string secret = generate_controller_secret();

    const std::string runtime_yaml = synthesize_runtime_yaml(
        profile_yaml,
        settings,
        ctrl_addr,
        secret,
        extra_sources,
        primary_health_unusable,
        domain::TargetPlatform::Android);

    const auto runtime_path = data_dir / "runtime.yaml";
    if (auto wr = cbase::write_text_file_atomic(runtime_path, runtime_yaml); !wr) {
        return std::unexpected(wr.error());
    }

    auto started = hooks.start_vpn(data_dir, runtime_path, ctrl_addr, secret, settings);
    if (!started) return std::unexpected(started.error());

    (void)save_last_known_good_yaml(data_dir, runtime_yaml);

    if (!impl_) impl_ = std::make_unique<Impl>();
    impl_->running_info = *started;
    return *started;
}

void KernelSupervisor::stop() {
    const auto hooks = get_android_vpn_kernel_hooks();
    if (hooks.stop_vpn) {
        hooks.stop_vpn();
    }
    if (impl_) {
        impl_->running_info.reset();
    }
}

CanaryProbeReport run_shadow_canary_probe(
    const std::filesystem::path& /*core_exe*/,
    const std::filesystem::path& /*data_dir*/,
    std::string_view primary_yaml,
    const domain::AppSettings& settings,
    std::span<const SubscriptionSource> extra_sources,
    bool /*run_network_probes*/) {
    CanaryProbeReport report;
    const std::string synthesized = synthesize_runtime_yaml(
        primary_yaml,
        settings,
        "127.0.0.1:0",
        "canary-android",
        extra_sources,
        false,
        domain::TargetPlatform::Android);
    auto valid = validate_clash_yaml(synthesized);
    report.syntax_ok = valid.has_value();
    if (!valid) {
        report.failure_reason = valid.error();
    } else {
        report.direct_ok = true;
        report.proxy_ok = true;
    }
    return report;
}

std::filesystem::path last_known_good_yaml_path(const std::filesystem::path& data_dir) {
    return data_dir / "last_known_good.yaml";
}

std::expected<void, std::string> save_last_known_good_yaml(
    const std::filesystem::path& data_dir,
    std::string_view runtime_yaml) {
    return cbase::write_text_file_atomic(last_known_good_yaml_path(data_dir), runtime_yaml);
}

std::optional<std::string> load_last_known_good_yaml(const std::filesystem::path& data_dir) {
    auto raw = cbase::read_text_file(last_known_good_yaml_path(data_dir));
    if (!raw || domain::trim_sv(*raw).empty()) return std::nullopt;
    return *raw;
}

std::expected<void, std::string> run_tun_service_ipc_server(
    std::shared_ptr<std::atomic<bool>> /*stop_flag*/) {
    return std::unexpected("Windows TUN service IPC is unavailable on Android");
}

std::expected<void, std::string> run_tun_service_ipc_server_on(
    std::string_view /*bind_addr*/,
    const std::filesystem::path& /*token_path*/,
    std::shared_ptr<std::atomic<bool>> /*stop_flag*/) {
    return std::unexpected("Windows TUN service IPC is unavailable on Android");
}

} // namespace cclash::engine
