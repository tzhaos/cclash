#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/types.hpp"
#include "cclash/engine/runtime_config.hpp"
#include "cclash/infra/json.hpp"

namespace cclash::engine {

[[nodiscard]] std::string percent_encode_path_segment(std::string_view input);
[[nodiscard]] std::string percent_encode_query_value(std::string_view input);

class KernelRpcClient {
public:
    [[nodiscard]] static std::expected<KernelRpcClient, std::string> create(
        std::string_view controller_addr,
        std::string secret);

    [[nodiscard]] const std::string& base_url() const noexcept { return base_url_; }
    [[nodiscard]] const std::string& secret() const noexcept { return secret_; }

    [[nodiscard]] std::expected<std::string, std::string> get_version() const;
    [[nodiscard]] std::expected<KernelConfigSummary, std::string> get_configs_summary(
        std::optional<uint32_t> timeout_ms = std::nullopt) const;
    [[nodiscard]] std::expected<void, std::string> patch_mode(domain::ProxyMode mode) const;
    [[nodiscard]] std::expected<void, std::string> patch_tun(bool enabled, domain::TunStack stack) const;
    [[nodiscard]] std::expected<void, std::string> apply_tun(bool enabled, domain::TunStack stack) const;
    [[nodiscard]] std::expected<void, std::string> patch_configs(const infra::json::Value& body) const;
    [[nodiscard]] std::expected<void, std::string> reload_config(
        const std::filesystem::path& runtime_path) const;

    [[nodiscard]] std::expected<domain::ProxiesSnapshot, std::string> get_proxies() const;
    [[nodiscard]] std::expected<void, std::string> select_proxy(
        std::string_view group,
        std::string_view node) const;
    [[nodiscard]] std::expected<void, std::string> clear_fixed_proxy(
        std::string_view group) const;

    [[nodiscard]] std::expected<uint32_t, std::string> test_node_delay(
        std::string_view node,
        std::string_view test_url,
        uint32_t timeout_ms) const;

    [[nodiscard]] std::expected<ankerl::unordered_dense::map<std::string, uint32_t>, std::string>
    test_group_delay(
        std::string_view group,
        std::string_view test_url,
        uint32_t timeout_ms) const;

    [[nodiscard]] std::expected<std::vector<domain::RuleItem>, std::string> get_rules() const;
    [[nodiscard]] std::expected<domain::ConnectionsSnapshot, std::string> get_connections(
        std::optional<uint32_t> timeout_ms = std::nullopt) const;
    [[nodiscard]] std::expected<void, std::string> close_connection(std::string_view id) const;
    [[nodiscard]] std::expected<void, std::string> close_all_connections() const;

private:
    KernelRpcClient(std::string base_url, std::string secret);

    [[nodiscard]] std::expected<std::string, std::string> get_raw_body(
        std::string_view path_and_query,
        std::optional<uint32_t> timeout_ms = std::nullopt) const;

    [[nodiscard]] std::expected<infra::json::Value, std::string> get_json(
        std::string_view path_and_query,
        std::optional<uint32_t> timeout_ms = std::nullopt) const;

    [[nodiscard]] std::expected<void, std::string> send_json_no_body(
        std::string_view method,
        std::string_view path_and_query,
        const infra::json::Value& payload) const;

    [[nodiscard]] std::expected<void, std::string> delete_req(std::string_view path_and_query) const;

    std::string base_url_;
    std::string secret_;
};

} // namespace cclash::engine
