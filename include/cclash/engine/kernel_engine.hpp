#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ankerl/unordered_dense.h>

#ifdef _WIN32
#include <cproxy/core/proxy_kernel.hpp>
#endif

#include "cclash/domain/types.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/yaml_engine.hpp"

namespace cclash::engine {

struct KernelStartRequest {
    std::filesystem::path data_dir;
    std::string profile_yaml;
    domain::AppSettings settings;
    std::vector<SubscriptionSource> extra_sources;
    bool primary_health_unusable = false;
};

class KernelEngine {
public:
#ifdef _WIN32
    explicit KernelEngine(cproxy::HostHooks hooks = {});
#else
    KernelEngine();
#endif
    ~KernelEngine();

    KernelEngine(const KernelEngine&) = delete;
    KernelEngine& operator=(const KernelEngine&) = delete;

    [[nodiscard]] std::string_view engine_name() const noexcept;
    [[nodiscard]] bool is_running();
    [[nodiscard]] const std::optional<domain::KernelRunningInfo>& running_info() const noexcept;

    [[nodiscard]] std::expected<void, std::string> test_config(
        const std::filesystem::path& data_dir,
        const std::filesystem::path& yaml_path);

    [[nodiscard]] std::expected<domain::KernelRunningInfo, std::string> start(
        const KernelStartRequest& request);

    [[nodiscard]] std::expected<void, std::string> reload(
        const std::filesystem::path& runtime_yaml_path);

    void stop();

    [[nodiscard]] std::expected<void, std::string> set_mode(domain::ProxyMode mode);
    [[nodiscard]] std::expected<void, std::string> set_tun(bool enabled, domain::TunStack stack);
    [[nodiscard]] std::expected<void, std::string> select_proxy(
        std::string_view group,
        std::string_view node);
    [[nodiscard]] std::expected<void, std::string> clear_fixed_proxy(
        std::string_view group);
    bool promote_auto_selection(std::string_view group, std::string_view node);

    using DelayProgressCallback =
        std::function<void(std::string_view node, std::optional<uint32_t> delay_ms)>;

    [[nodiscard]] std::expected<uint32_t, std::string> test_node_delay(
        std::string_view node,
        std::string_view test_url,
        uint32_t timeout_ms);

    [[nodiscard]] std::expected<ankerl::unordered_dense::map<std::string, uint32_t>, std::string>
    test_group_delay(
        std::string_view group,
        std::string_view test_url,
        uint32_t timeout_ms,
        DelayProgressCallback on_node_done = {});

    [[nodiscard]] std::expected<domain::ProxiesSnapshot, std::string> query_proxies();
    [[nodiscard]] std::expected<std::vector<domain::RuleItem>, std::string> query_rules();
    [[nodiscard]] std::expected<domain::ConnectionsSnapshot, std::string> query_connections();

    [[nodiscard]] std::expected<void, std::string> close_connection(std::string_view id);
    [[nodiscard]] std::expected<void, std::string> close_all_connections();

    void attach_running_info(domain::KernelRunningInfo info);
    void clear_running_info();

#ifdef _WIN32
    [[nodiscard]] const cproxy::ProxyKernel& raw_kernel() const noexcept { return kernel_; }
    [[nodiscard]] std::uint16_t active_mixed_port() const noexcept;
#endif

private:
    [[nodiscard]] std::expected<KernelRpcClient, std::string> create_rpc_client() const;

    mutable std::mutex state_mu_;
#ifdef _WIN32
    cproxy::ProxyKernel kernel_;
    std::shared_ptr<const cproxy::KernelPlan> active_plan_;
    std::uint16_t mixed_port_ = 0;
    bool running_ = false;
    bool tun_attached_ = false;
#endif
    std::optional<domain::KernelRunningInfo> cached_running_info_;
    bool externally_attached_ = false;
};

} // namespace cclash::engine
