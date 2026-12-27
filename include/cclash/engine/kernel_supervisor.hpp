#pragma once

#include <atomic>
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

namespace cclash::engine {

struct KernelProbeResult {
    std::filesystem::path path;
    std::string version;
    bool is_bundled = true;

    [[nodiscard]] bool operator==(const KernelProbeResult&) const = default;
};

[[nodiscard]] std::filesystem::path managed_core_path(const std::filesystem::path& data_dir);
[[nodiscard]] std::vector<std::filesystem::path> bundled_core_candidates();

[[nodiscard]] std::expected<KernelProbeResult, std::string> probe_core_binary(
    const std::filesystem::path& exe_path);

[[nodiscard]] std::optional<KernelProbeResult> discover_existing_core(
    const std::filesystem::path& data_dir,
    const std::optional<std::filesystem::path>& configured = std::nullopt);

void ensure_bundled_geodata_seeded(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir);

[[nodiscard]] std::expected<uint16_t, std::string> allocate_free_loopback_port();
[[nodiscard]] std::string generate_controller_secret();

class KernelSupervisor {
public:
    KernelSupervisor();
    ~KernelSupervisor();
    KernelSupervisor(const KernelSupervisor&) = delete;
    KernelSupervisor& operator=(const KernelSupervisor&) = delete;
    KernelSupervisor(KernelSupervisor&&) noexcept;
    KernelSupervisor& operator=(KernelSupervisor&&) noexcept;

    [[nodiscard]] const std::optional<domain::KernelRunningInfo>& running_info() const noexcept;
    [[nodiscard]] bool is_running();

    [[nodiscard]] static std::expected<void, std::string> test_config(
        const std::filesystem::path& core_exe,
        const std::filesystem::path& data_dir,
        const std::filesystem::path& yaml_path);

    [[nodiscard]] std::expected<domain::KernelRunningInfo, std::string> start(
        const std::filesystem::path& core_exe,
        const std::filesystem::path& data_dir,
        std::string_view profile_yaml,
        const domain::AppSettings& settings,
        std::span<const SubscriptionSource> extra_sources = {},
        bool primary_health_unusable = false);

    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Shadow Canary Live Verifier & Last-Known-Good Rollback
struct CanaryProbeReport {
    bool syntax_ok = false;
    bool direct_ok = false;
    bool proxy_ok = false;
    bool host_offline = false;
    std::optional<std::string> suggested_group;
    std::optional<std::string> suggested_node;
    std::string failure_reason;
    uint32_t elapsed_ms = 0;

    [[nodiscard]] bool operator==(const CanaryProbeReport&) const = default;
};

[[nodiscard]] CanaryProbeReport run_shadow_canary_probe(
    const std::filesystem::path& core_exe,
    const std::filesystem::path& data_dir,
    std::string_view primary_yaml,
    const domain::AppSettings& settings,
    std::span<const SubscriptionSource> extra_sources = {},
    bool run_network_probes = true);

[[nodiscard]] std::filesystem::path last_known_good_yaml_path(const std::filesystem::path& data_dir);
[[nodiscard]] std::expected<void, std::string> save_last_known_good_yaml(
    const std::filesystem::path& data_dir,
    std::string_view runtime_yaml);
[[nodiscard]] std::optional<std::string> load_last_known_good_yaml(
    const std::filesystem::path& data_dir);

// Convenience wrappers wiring KernelSupervisor into Layer 2 Service IPC server.
[[nodiscard]] std::expected<void, std::string> run_tun_service_ipc_server(
    std::shared_ptr<std::atomic<bool>> stop_flag);

[[nodiscard]] std::expected<void, std::string> run_tun_service_ipc_server_on(
    std::string_view bind_addr,
    const std::filesystem::path& token_path,
    std::shared_ptr<std::atomic<bool>> stop_flag);

// Pluggable Android VpnService kernel lifecycle hooks (injected by Kotlin :vpn process).
struct AndroidVpnKernelHooks {
    std::function<std::expected<domain::KernelRunningInfo, std::string>(
        const std::filesystem::path& data_dir,
        const std::filesystem::path& runtime_yaml_path,
        std::string_view controller_addr,
        std::string_view secret,
        const domain::AppSettings& settings)>
        start_vpn;
    std::function<void()> stop_vpn;
    std::function<std::expected<void, std::string>(
        const std::filesystem::path& runtime_yaml_path)>
        reload_vpn;
    std::function<bool()> is_running;
    std::function<std::optional<uint16_t>()> active_mixed_port;
    std::function<std::expected<void, std::string>(
        const std::filesystem::path& data_dir,
        const std::filesystem::path& yaml_path)>
        test_config;
};

void set_android_vpn_kernel_hooks(AndroidVpnKernelHooks hooks);
void reset_android_vpn_kernel_hooks();
[[nodiscard]] AndroidVpnKernelHooks get_android_vpn_kernel_hooks();

} // namespace cclash::engine
