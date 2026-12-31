#pragma once

#include <cstddef>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

using SubscriptionSource = domain::SubscriptionSource;

[[nodiscard]] std::string generate_minimal_fallback_yaml();

[[nodiscard]] std::expected<void, std::string> validate_clash_yaml(std::string_view raw);

[[nodiscard]] std::expected<void, std::string> validate_service_profile(
    std::string_view profile, std::string_view overrides);

// Automatically converts Base64-encoded or plain multi-line proxy URI lists
// (vless://, trojan://, ss://, vmess://, hysteria2://, hy2://, tuic://, socks5://)
// into a ready-to-use Clash Meta YAML document. Returns nullopt if input is already YAML or unrecognized.
[[nodiscard]] std::optional<std::string> try_convert_uri_subscription_to_yaml(std::string_view raw);

[[nodiscard]] size_t count_yaml_proxies(std::string_view yaml);

[[nodiscard]] std::vector<std::string> extract_yaml_proxy_groups(std::string_view profile_yaml);

[[nodiscard]] std::vector<domain::ParsedNodeEndpoint> extract_yaml_node_endpoints(
    std::string_view profile_yaml);

[[nodiscard]] std::vector<domain::RuleItem> extract_subscription_native_rules(
    std::string_view profile_yaml);

[[nodiscard]] std::string resolve_rule_pack_target_policy(
    std::string_view pack_id,
    domain::RulePackMode mode,
    std::string_view policy_override,
    std::span<const std::string> available_groups);

[[nodiscard]] std::string synthesize_runtime_yaml(
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::string_view controller_addr,
    std::string_view secret,
    std::span<const SubscriptionSource> extra_sources = {},
    bool primary_health_unusable = false,
    domain::TargetPlatform platform = domain::default_target_platform());

// Returns {optional_name, decoded_http_url} if raw is a valid clash:// or mihomo:// deep link.
[[nodiscard]] std::optional<std::pair<std::optional<std::string>, std::string>> parse_clash_deep_link(
    std::string_view raw);

[[nodiscard]] std::string extract_profile_name(
    std::optional<std::string_view> content_disposition,
    std::string_view url);

[[nodiscard]] std::string percent_decode_utf8(std::string_view input);

} // namespace cclash::engine
