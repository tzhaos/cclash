#pragma once

#include <cstddef>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

#include "cclash/infra/json.hpp"

namespace cclash::engine {

inline constexpr std::string_view kAppVersion = "0.2.1";
inline constexpr std::string_view kMcpProtocolVersion = "2024-11-05";

[[nodiscard]] std::expected<infra::json::Value, std::string> get_status();
[[nodiscard]] std::expected<infra::json::Value, std::string> set_mode(std::string_view raw);
[[nodiscard]] std::expected<infra::json::Value, std::string> set_system_proxy(bool enable);
[[nodiscard]] std::expected<infra::json::Value, std::string> set_tun(bool enable);
[[nodiscard]] std::expected<infra::json::Value, std::string> list_groups();
[[nodiscard]] std::expected<infra::json::Value, std::string> list_nodes(
    std::optional<std::string_view> group_opt);
[[nodiscard]] std::expected<infra::json::Value, std::string> select_node(
    std::string_view group,
    std::string_view node);
[[nodiscard]] std::expected<infra::json::Value, std::string> test_latency(std::string_view target);
[[nodiscard]] std::expected<infra::json::Value, std::string> list_profiles();
[[nodiscard]] std::expected<infra::json::Value, std::string> update_profiles(
    std::optional<std::string_view> id_opt);
[[nodiscard]] std::expected<infra::json::Value, std::string> use_profile(std::string_view id);
[[nodiscard]] std::expected<infra::json::Value, std::string> list_rules();
[[nodiscard]] std::expected<infra::json::Value, std::string> add_rule(
    std::string_view rule_type,
    std::string_view payload,
    std::string_view policy);
[[nodiscard]] std::expected<infra::json::Value, std::string> delete_rule(size_t idx);
[[nodiscard]] std::expected<infra::json::Value, std::string> set_rule_pack(
    std::string_view pack_id,
    std::string_view mode_str,
    std::optional<std::string_view> policy_override = std::nullopt);
[[nodiscard]] std::expected<infra::json::Value, std::string> set_tun_scope(
    std::string_view mode_str,
    std::optional<std::string_view> action = std::nullopt,
    std::optional<std::string_view> entry = std::nullopt);
[[nodiscard]] std::expected<infra::json::Value, std::string> list_connections();
[[nodiscard]] std::expected<infra::json::Value, std::string> close_all_connections();
[[nodiscard]] std::expected<infra::json::Value, std::string> probe_exit_ip_json();
[[nodiscard]] std::expected<infra::json::Value, std::string> diagnose_network();
[[nodiscard]] std::expected<infra::json::Value, std::string> repair_proxy();
[[nodiscard]] std::expected<infra::json::Value, std::string> quit_gui();

// MCP JSON-RPC 2.0 protocol helpers (17 tools, protocol 2024-11-05)
[[nodiscard]] infra::json::Value mcp_tool_definitions();
[[nodiscard]] std::optional<infra::json::Value> handle_mcp_request(const infra::json::Value& req);
[[nodiscard]] std::expected<void, std::string> run_mcp_stdio_server();

} // namespace cclash::engine
