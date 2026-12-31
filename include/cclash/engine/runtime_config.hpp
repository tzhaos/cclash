#pragma once

#include <array>
#include <chrono>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

struct ProfileChange;
class KernelRpcClient;
enum class ControlUpdate;

// VpnService owns UID filters. A whitelist containing both apps and addresses
// must admit all packets so that Mihomo can evaluate the OR expression.
struct AndroidTunScope {
    domain::TunScopeMode mode;
    std::string packages;
    [[nodiscard]] static domain::TunScopeMode mode_for(const domain::KernelSettings& settings) noexcept;
};

[[nodiscard]] AndroidTunScope android_tun_scope(const domain::KernelSettings& settings);

// The controllable subset shared by the YAML generator, GET /configs and
// PATCH /configs. Every other setting stays in the full configuration.
struct KernelConfigSummary {
    domain::ProxyMode mode = domain::ProxyMode::Rule;
    uint16_t mixed_port = 0;
    bool allow_lan = false;
    bool tun_enabled = false;
    uint16_t socks_port = 0;
    uint16_t http_port = 0;
    domain::LogLevel log_level = domain::LogLevel::Info;
    bool tcp_concurrent = true;
    domain::FindProcessMode find_process_mode = domain::FindProcessMode::Strict;
    domain::TunStack tun_stack = domain::TunStack::Mixed;
    bool tun_strict_route = true;
    uint16_t tun_mtu = 9000;

    [[nodiscard]] static KernelConfigSummary from_settings(const domain::KernelSettings& settings) noexcept;
    [[nodiscard]] bool matches_core(const domain::KernelSettings& settings, domain::TargetPlatform platform) const noexcept;
    [[nodiscard]] std::string yaml_header() const;
    [[nodiscard]] const char* bind_address() const noexcept { return allow_lan ? "*" : "127.0.0.1"; }
    [[nodiscard]] std::array<uint16_t, 3> ports() const noexcept { return {mixed_port, socks_port, http_port}; }
    [[nodiscard]] bool listeners_ready(std::chrono::milliseconds timeout) const;
    [[nodiscard]] bool operator==(const KernelConfigSummary&) const = default;
};

[[nodiscard]] std::filesystem::path runtime_config_path(
    const std::filesystem::path& data_dir, bool service_owned);

struct RuntimeBundle {
    std::string primary_yaml;
    std::vector<domain::SubscriptionSource> extra_sources;
    bool primary_health_unusable = false;

    bool operator==(const RuntimeBundle&) const = default;
};

[[nodiscard]] std::expected<RuntimeBundle, std::string> load_runtime_bundle(
    const std::filesystem::path& data_dir, const domain::AppSettings& settings);
[[nodiscard]] std::expected<RuntimeBundle, std::string> make_runtime_bundle(const ProfileChange& change);

// The caller holds RuntimeLock through application and publication. A nonempty
// control_dir records the operation until the caller commits the runtime record.
[[nodiscard]] std::expected<void, std::string> reload_runtime_config(
    const std::filesystem::path& path, std::string_view yaml, const domain::KernelSettings& next,
    const KernelRpcClient& client, const std::function<std::expected<void, std::string>()>& commit,
    const std::filesystem::path& control_dir = {});

// An interrupted command can leave a healthy process running an
// uncommitted configuration. Rebuild from the published document only.
[[nodiscard]] std::expected<void, std::string> recover_runtime_config(
    const std::filesystem::path& path, std::string_view yaml, const domain::KernelSettings& settings,
    const KernelRpcClient& client, ControlUpdate operation);

} // namespace cclash::engine
