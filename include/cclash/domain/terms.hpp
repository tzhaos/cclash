#pragma once

#include <string>
#include <string_view>

namespace cclash::domain {

// Pure zero-I/O bijective presentation mapper for Mihomo/Clash routing terminology.
// When `localize_zh == false`, returns exact raw Mihomo syntax untouched.
[[nodiscard]] std::string_view display_rule_type(
    std::string_view raw_type,
    bool localize_zh) noexcept;

[[nodiscard]] std::string display_policy_name(
    std::string_view raw_policy,
    bool localize_zh);

[[nodiscard]] std::string display_rule_payload(
    std::string_view raw_type,
    std::string_view raw_payload,
    bool localize_zh);

[[nodiscard]] std::string display_group_name(
    std::string_view raw_group,
    bool is_zh_ui);

[[nodiscard]] bool matches_bilingual_term(
    std::string_view raw_val,
    std::string_view localized_val,
    std::string_view query) noexcept;

} // namespace cclash::domain
