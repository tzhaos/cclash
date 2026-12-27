#pragma once

#include <cstdint>
#include <expected>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::domain {

struct BuiltinRulePackMeta {
    std::string_view id;
    RulePackCategory category;
    uint8_t synthesis_order;
    std::string_view title_zh;
    std::string_view title_en;
    std::string_view subtitle_zh;
    std::string_view subtitle_en;
    std::string_view search_keywords;
    RulePackMode default_mode;
};

struct BuiltinRuleEntry {
    std::string_view rule_type; // "PROCESS-NAME", "DOMAIN-SUFFIX", "DOMAIN", "GEOSITE", "GEOIP", "IP-CIDR", "IP-CIDR6"
    std::string_view payload;
    bool force_direct_in_proxy_mode = false;
    bool no_resolve = false;
};

[[nodiscard]] std::span<const BuiltinRulePackMeta> builtin_rule_packs() noexcept;
[[nodiscard]] const BuiltinRulePackMeta* find_builtin_rule_pack(std::string_view id) noexcept;
[[nodiscard]] std::span<const BuiltinRuleEntry> builtin_pack_entries(std::string_view pack_id) noexcept;
[[nodiscard]] std::span<const std::string_view> builtin_pack_android_packages(std::string_view pack_id) noexcept;

// Single-source-of-truth Clash rule line generator used by yaml_engine.
[[nodiscard]] std::vector<std::string> emit_builtin_pack_clash_lines(
    std::string_view pack_id,
    RulePackMode mode,
    std::string_view target_policy,
    TargetPlatform platform = default_target_platform());

// White-box 2-line preview generated from the exact same `builtin_pack_entries` table for UI Detailed View.
[[nodiscard]] std::pair<std::string, std::string> format_builtin_pack_detail_lines(
    std::string_view pack_id,
    RulePackMode mode,
    bool localize_zh);

[[nodiscard]] std::vector<RulePackConfig> default_rule_pack_configs();
[[nodiscard]] std::vector<RulePackConfig> normalize_rule_pack_configs(
    const std::vector<RulePackConfig>& raw);

[[nodiscard]] std::expected<TunScopeEntry, std::string> parse_tun_scope_entry(
    std::string_view raw,
    std::string_view note = {});

} // namespace cclash::domain
