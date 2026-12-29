#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <optional>
#include <string>
#include <string_view>

namespace cclash::domain {

struct SubscriptionUserInfo;
struct SanitizedName;

// Zero-allocation constexpr ASCII helpers
[[nodiscard]] constexpr bool is_ascii_space(char c) noexcept {
    return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\v';
}

[[nodiscard]] constexpr char to_lower_char(char c) noexcept {
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

[[nodiscard]] constexpr char to_upper_char(char c) noexcept {
    return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c;
}

[[nodiscard]] constexpr std::string_view trim_sv(std::string_view sv) noexcept {
    while (!sv.empty() && is_ascii_space(sv.front())) sv.remove_prefix(1);
    while (!sv.empty() && is_ascii_space(sv.back())) sv.remove_suffix(1);
    return sv;
}

[[nodiscard]] constexpr std::string_view strip_utf8_bom(std::string_view sv) noexcept {
    if (sv.size() >= 3 &&
        static_cast<unsigned char>(sv[0]) == 0xEF &&
        static_cast<unsigned char>(sv[1]) == 0xBB &&
        static_cast<unsigned char>(sv[2]) == 0xBF) {
        sv.remove_prefix(3);
    }
    return sv;
}

[[nodiscard]] constexpr bool iequals(std::string_view a, std::string_view b) noexcept {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        if (to_lower_char(a[i]) != to_lower_char(b[i])) return false;
    }
    return true;
}

[[nodiscard]] constexpr bool istarts_with(std::string_view s, std::string_view prefix) noexcept {
    if (s.size() < prefix.size()) return false;
    for (size_t i = 0; i < prefix.size(); ++i) {
        if (to_lower_char(s[i]) != to_lower_char(prefix[i])) return false;
    }
    return true;
}

[[nodiscard]] constexpr bool iends_with(std::string_view s, std::string_view suffix) noexcept {
    if (s.size() < suffix.size()) return false;
    const size_t offset = s.size() - suffix.size();
    for (size_t i = 0; i < suffix.size(); ++i) {
        if (to_lower_char(s[offset + i]) != to_lower_char(suffix[i])) return false;
    }
    return true;
}

[[nodiscard]] constexpr bool icontains(std::string_view hay, std::string_view needle) noexcept {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    const size_t limit = hay.size() - needle.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < needle.size(); ++j) {
            if (to_lower_char(hay[i + j]) != to_lower_char(needle[j])) {
                match = false;
                break;
            }
        }
        if (match) return true;
    }
    return false;
}

[[nodiscard]] inline std::string to_lower_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) out.push_back(to_lower_char(c));
    return out;
}

[[nodiscard]] inline std::string to_upper_ascii(std::string_view sv) {
    std::string out;
    out.reserve(sv.size());
    for (char c : sv) out.push_back(to_upper_char(c));
    return out;
}

[[nodiscard]] inline std::string trim_copy(std::string_view sv) {
    return std::string(trim_sv(sv));
}

// Pure IP / host parsing helpers
[[nodiscard]] bool parse_ipv4(std::string_view s, std::array<uint8_t, 4>& octets) noexcept;
[[nodiscard]] bool parse_ipv6(std::string_view s, std::array<uint8_t, 16>& bytes);
[[nodiscard]] bool is_loopback_host(std::string_view host);

// Formatting & domain text utilities (std::format-backed)
[[nodiscard]] std::string format_bytes(uint64_t bytes);
[[nodiscard]] std::string format_speed(uint64_t bytes_per_sec);
[[nodiscard]] std::string format_quota(uint64_t used, uint64_t total);
[[nodiscard]] std::string format_relative_time(int64_t unix_ts, int64_t now_unix = 0);
[[nodiscard]] std::string truncate_utf8(std::string_view text, size_t max_bytes);

[[nodiscard]] std::string classify_region(std::string_view raw_name);
[[nodiscard]] std::string_view region_display_name(std::string_view code, bool is_zh) noexcept;
// For display labels only. Keep the original name for all Mihomo lookups.
[[nodiscard]] std::string normalize_china_display_name(std::string_view raw);
[[nodiscard]] SanitizedName sanitize_display_name(std::string_view raw_name);
[[nodiscard]] bool is_junk_info_node_name(std::string_view name) noexcept;
[[nodiscard]] std::string extract_root_domain(std::string_view host);
[[nodiscard]] std::expected<std::string, std::string> validate_latency_test_url(std::string_view raw);
[[nodiscard]] std::string expected_status_for_delay_url(std::string_view test_url);
[[nodiscard]] std::optional<SubscriptionUserInfo> parse_subscription_userinfo(std::string_view header);

} // namespace cclash::domain
