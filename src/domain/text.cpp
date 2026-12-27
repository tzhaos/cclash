#include "cclash/domain/text.hpp"
#include "cclash/domain/types.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <chrono>
#include <format>
#include <vector>

namespace cclash::domain {

namespace {

bool next_utf8_cp(std::string_view s, size_t& pos, uint32_t& cp) noexcept {
    if (pos >= s.size()) return false;
    const auto b0 = static_cast<unsigned char>(s[pos]);
    if (b0 < 0x80) {
        cp = b0;
        pos += 1;
        return true;
    }
    if ((b0 & 0xE0) == 0xC0 && pos + 1 < s.size()) {
        cp = ((b0 & 0x1F) << 6) | (static_cast<unsigned char>(s[pos + 1]) & 0x3F);
        pos += 2;
        return true;
    }
    if ((b0 & 0xF0) == 0xE0 && pos + 2 < s.size()) {
        cp = ((b0 & 0x0F) << 12) |
             ((static_cast<unsigned char>(s[pos + 1]) & 0x3F) << 6) |
             (static_cast<unsigned char>(s[pos + 2]) & 0x3F);
        pos += 3;
        return true;
    }
    if ((b0 & 0xF8) == 0xF0 && pos + 3 < s.size()) {
        cp = ((b0 & 0x07) << 18) |
             ((static_cast<unsigned char>(s[pos + 1]) & 0x3F) << 12) |
             ((static_cast<unsigned char>(s[pos + 2]) & 0x3F) << 6) |
             (static_cast<unsigned char>(s[pos + 3]) & 0x3F);
        pos += 4;
        return true;
    }
    cp = b0;
    pos += 1;
    return true;
}

constexpr bool is_emoji_or_flag_cp(uint32_t cp) noexcept {
    if (cp >= 0x1F1E6 && cp <= 0x1F1FF) return true;
    if (cp >= 0x1F300 && cp <= 0x1FAFF) return true;
    if (cp >= 0x2600 && cp <= 0x27BF) return true;
    if (cp == 0xFE0E || cp == 0xFE0F || cp == 0x200D) return true;
    return false;
}

bool contains_word_token(std::string_view upper, std::string_view token) noexcept {
    size_t pos = 0;
    while ((pos = upper.find(token, pos)) != std::string_view::npos) {
        const bool left_ok = (pos == 0) || !std::isalpha(static_cast<unsigned char>(upper[pos - 1]));
        const size_t end = pos + token.size();
        const bool right_ok = (end == upper.size()) || !std::isalpha(static_cast<unsigned char>(upper[end]));
        if (left_ok && right_ok) return true;
        pos += 1;
    }
    return false;
}

} // namespace

bool parse_ipv4(std::string_view s, std::array<uint8_t, 4>& octets) noexcept {
    size_t pos = 0;
    for (int i = 0; i < 4; ++i) {
        if (pos >= s.size()) return false;
        const size_t dot = (i < 3) ? s.find('.', pos) : s.size();
        if (i < 3 && dot == std::string_view::npos) return false;
        const std::string_view part = s.substr(pos, dot - pos);
        if (part.empty() || part.size() > 3) return false;
        uint32_t val = 0;
        const auto [p, ec] = std::from_chars(part.data(), part.data() + part.size(), val);
        if (ec != std::errc() || p != part.data() + part.size() || val > 255) return false;
        octets[static_cast<size_t>(i)] = static_cast<uint8_t>(val);
        pos = dot + 1;
    }
    return pos == s.size() + 1;
}

bool parse_ipv6(std::string_view s, std::array<uint8_t, 16>& bytes) {
    bytes.fill(0);
    std::string work(s);
    const auto last_colon = work.rfind(':');
    bool has_v4_tail = false;
    std::array<uint8_t, 4> v4{};
    if (last_colon != std::string::npos && work.find('.', last_colon) != std::string::npos) {
        if (!parse_ipv4(std::string_view(work).substr(last_colon + 1), v4)) return false;
        has_v4_tail = true;
        work.resize(last_colon);
        if (work.empty() || work.back() == ':') {
            work.push_back(':');
        }
    }
    const auto dcolon = work.find("::");
    if (dcolon != std::string::npos && work.find("::", dcolon + 2) != std::string::npos) {
        return false;
    }
    auto parse_groups = [](std::string_view part, std::vector<uint16_t>& out) -> bool {
        if (part.empty()) return true;
        size_t pos = 0;
        while (pos <= part.size()) {
            const size_t colon = part.find(':', pos);
            const std::string_view tok =
                (colon == std::string_view::npos) ? part.substr(pos) : part.substr(pos, colon - pos);
            if (tok.empty() || tok.size() > 4) return false;
            uint16_t v = 0;
            const auto [p, ec] = std::from_chars(tok.data(), tok.data() + tok.size(), v, 16);
            if (ec != std::errc() || p != tok.data() + tok.size()) return false;
            out.push_back(v);
            if (colon == std::string_view::npos) break;
            pos = colon + 1;
        }
        return true;
    };

    const size_t max_groups = has_v4_tail ? 6 : 8;
    std::vector<uint16_t> left;
    std::vector<uint16_t> right;
    if (dcolon == std::string::npos) {
        if (!parse_groups(work, left) || left.size() != max_groups) return false;
    } else {
        const std::string_view lpart(work.data(), dcolon);
        std::string_view rpart(work.data() + dcolon + 2, work.size() - dcolon - 2);
        if (has_v4_tail && !rpart.empty() && rpart.back() == ':') {
            rpart.remove_suffix(1);
        }
        if (!parse_groups(lpart, left) || !parse_groups(rpart, right)) return false;
        if (left.size() + right.size() > max_groups) return false;
    }

    std::array<uint16_t, 8> groups{};
    for (size_t i = 0; i < left.size(); ++i) groups[i] = left[i];
    const size_t rstart = max_groups - right.size();
    for (size_t i = 0; i < right.size(); ++i) groups[rstart + i] = right[i];
    if (has_v4_tail) {
        groups[6] = static_cast<uint16_t>((static_cast<uint16_t>(v4[0]) << 8) | v4[1]);
        groups[7] = static_cast<uint16_t>((static_cast<uint16_t>(v4[2]) << 8) | v4[3]);
    }
    for (size_t i = 0; i < 8; ++i) {
        bytes[i * 2] = static_cast<uint8_t>((groups[i] >> 8) & 0xFF);
        bytes[i * 2 + 1] = static_cast<uint8_t>(groups[i] & 0xFF);
    }
    return true;
}

bool is_loopback_host(std::string_view host) {
    std::string lc = to_lower_ascii(trim_sv(host));
    while (!lc.empty() && lc.back() == '.') lc.pop_back();
    if (lc == "localhost" || lc.ends_with(".localhost")) {
        return true;
    }
    std::array<uint8_t, 4> v4{};
    if (parse_ipv4(lc, v4)) {
        return v4[0] == 127 || (v4[0] == 0 && v4[1] == 0 && v4[2] == 0 && v4[3] == 0);
    }
    std::array<uint8_t, 16> v6{};
    if (parse_ipv6(lc, v6)) {
        bool all_zero_15 = true;
        for (size_t i = 0; i < 15; ++i) {
            if (v6[i] != 0) {
                all_zero_15 = false;
                break;
            }
        }
        if (all_zero_15 && (v6[15] == 0 || v6[15] == 1)) return true;
        bool mapped = true;
        for (size_t i = 0; i < 10; ++i) {
            if (v6[i] != 0) mapped = false;
        }
        if (mapped && v6[10] == 0xFF && v6[11] == 0xFF) {
            return v6[12] == 127 || (v6[12] == 0 && v6[13] == 0 && v6[14] == 0 && v6[15] == 0);
        }
    }
    return false;
}

std::string format_bytes(uint64_t bytes) {
    constexpr std::array<std::string_view, 5> kUnits = {"B", "KB", "MB", "GB", "TB"};
    double val = static_cast<double>(bytes);
    size_t unit = 0;
    while (val >= 1024.0 && unit + 1 < kUnits.size()) {
        val /= 1024.0;
        ++unit;
    }
    if (unit == 0) {
        return std::format("{} B", bytes);
    }
    if (val >= 100.0) {
        return std::format("{:.0f} {}", val, kUnits[unit]);
    }
    if (val >= 10.0) {
        return std::format("{:.1f} {}", val, kUnits[unit]);
    }
    return std::format("{:.2f} {}", val, kUnits[unit]);
}

std::string format_speed(uint64_t bytes_per_sec) {
    return std::format("{}/s", format_bytes(bytes_per_sec));
}

std::string format_quota(uint64_t used, uint64_t total) {
    if (total == 0) return format_bytes(used);
    return std::format("{} / {}", format_bytes(used), format_bytes(total));
}

std::string format_relative_time(int64_t unix_ts, int64_t now_unix) {
    if (unix_ts <= 0) return "-";
    if (now_unix <= 0) {
        now_unix = std::chrono::duration_cast<std::chrono::seconds>(
                       std::chrono::system_clock::now().time_since_epoch())
                       .count();
    }
    const int64_t diff = now_unix - unix_ts;
    if (diff < 0) {
        const int64_t fut = -diff;
        if (fut < 3600) return std::format("in {}m", std::max<int64_t>(1, fut / 60));
        if (fut < 86400) return std::format("in {}h", fut / 3600);
        return std::format("in {}d", fut / 86400);
    }
    if (diff < 60) return "just now";
    if (diff < 3600) return std::format("{}m ago", diff / 60);
    if (diff < 86400) return std::format("{}h ago", diff / 3600);
    return std::format("{}d ago", diff / 86400);
}

std::string truncate_utf8(std::string_view text, size_t max_bytes) {
    if (text.size() <= max_bytes) return std::string(text);
    size_t pos = 0;
    size_t last_valid = 0;
    while (pos < text.size()) {
        size_t next = pos;
        uint32_t cp = 0;
        if (!next_utf8_cp(text, next, cp)) break;
        if (next > max_bytes) break;
        last_valid = next;
        pos = next;
    }
    return std::format("{}...", text.substr(0, last_valid));
}

std::string classify_region(std::string_view raw_name) {
    size_t pos = 0;
    uint32_t prev_ri = 0;
    while (pos < raw_name.size()) {
        uint32_t cp = 0;
        if (!next_utf8_cp(raw_name, pos, cp)) break;
        if (cp >= 0x1F1E6 && cp <= 0x1F1FF) {
            if (prev_ri != 0) {
                const char c1 = static_cast<char>('A' + (prev_ri - 0x1F1E6));
                const char c2 = static_cast<char>('A' + (cp - 0x1F1E6));
                const std::string code{c1, c2};
                if (code == "HK" || code == "JP" || code == "SG" || code == "TW" ||
                    code == "US" || code == "KR" || code == "DE" || code == "GB" ||
                    code == "UK" || code == "FR" || code == "NL" || code == "CA" ||
                    code == "AU") {
                    return code == "GB" ? "UK" : code;
                }
                prev_ri = 0;
            } else {
                prev_ri = cp;
            }
        } else {
            prev_ri = 0;
        }
    }

    const std::string upper = to_upper_ascii(raw_name);
    if (raw_name.find("香港") != std::string_view::npos ||
        upper.find("HONG KONG") != std::string::npos ||
        upper.find("HONGKONG") != std::string::npos ||
        contains_word_token(upper, "HK")) {
        return "HK";
    }
    if (raw_name.find("日本") != std::string_view::npos ||
        raw_name.find("东京") != std::string_view::npos ||
        raw_name.find("大阪") != std::string_view::npos ||
        upper.find("JAPAN") != std::string::npos ||
        upper.find("TOKYO") != std::string::npos ||
        upper.find("OSAKA") != std::string::npos ||
        contains_word_token(upper, "JP")) {
        return "JP";
    }
    if (raw_name.find("新加坡") != std::string_view::npos ||
        raw_name.find("狮城") != std::string_view::npos ||
        upper.find("SINGAPORE") != std::string::npos ||
        contains_word_token(upper, "SG")) {
        return "SG";
    }
    if (raw_name.find("台湾") != std::string_view::npos ||
        raw_name.find("台灣") != std::string_view::npos ||
        raw_name.find("台北") != std::string_view::npos ||
        upper.find("TAIWAN") != std::string::npos ||
        upper.find("TAIPEI") != std::string::npos ||
        contains_word_token(upper, "TW")) {
        return "TW";
    }
    if (raw_name.find("美国") != std::string_view::npos ||
        raw_name.find("美國") != std::string_view::npos ||
        raw_name.find("洛杉矶") != std::string_view::npos ||
        raw_name.find("硅谷") != std::string_view::npos ||
        raw_name.find("西雅图") != std::string_view::npos ||
        upper.find("UNITED STATES") != std::string::npos ||
        upper.find("AMERICA") != std::string::npos ||
        contains_word_token(upper, "US") ||
        contains_word_token(upper, "USA")) {
        return "US";
    }
    if (raw_name.find("韩国") != std::string_view::npos ||
        raw_name.find("韓國") != std::string_view::npos ||
        raw_name.find("首尔") != std::string_view::npos ||
        upper.find("KOREA") != std::string::npos ||
        upper.find("SEOUL") != std::string::npos ||
        contains_word_token(upper, "KR")) {
        return "KR";
    }
    if (raw_name.find("德国") != std::string_view::npos ||
        raw_name.find("德國") != std::string_view::npos ||
        raw_name.find("法兰克福") != std::string_view::npos ||
        upper.find("GERMANY") != std::string::npos ||
        upper.find("FRANKFURT") != std::string::npos ||
        contains_word_token(upper, "DE")) {
        return "DE";
    }
    return {};
}

SanitizedName sanitize_display_name(std::string_view raw_name) {
    SanitizedName res;
    res.region_badge = classify_region(raw_name);

    size_t pos = 0;
    while (pos < raw_name.size()) {
        size_t next = pos;
        uint32_t cp = 0;
        if (!next_utf8_cp(raw_name, next, cp)) break;
        if (is_emoji_or_flag_cp(cp) || cp == ' ' || cp == '\t' || cp == '|' || cp == '-' || cp == '_') {
            pos = next;
        } else {
            break;
        }
    }
    std::string cleaned = trim_copy(raw_name.substr(pos));
    if (cleaned.empty()) {
        cleaned = trim_copy(raw_name);
    }
    res.display_name = std::move(cleaned);
    return res;
}

bool is_junk_info_node_name(std::string_view name) noexcept {
    constexpr std::array<std::string_view, 19> kPatterns = {
        "剩余流量", "套餐到期", "距离下次重置", "到期时间", "过期时间",
        "到期", "过期", "流量重置", "距离", "重置",
        "官网", "网址", "公告", "失联", "频道", "群组",
        "traffic", "expire", "website",
    };
    for (auto p : kPatterns) {
        if (icontains(name, p)) return true;
    }
    return false;
}

std::string extract_root_domain(std::string_view host) {
    std::string lc = to_lower_ascii(trim_sv(host));
    while (!lc.empty() && lc.back() == '.') lc.pop_back();
    if (lc.empty()) return {};
    if (lc.front() != '[') {
        if (const auto c = lc.find(':'); c != std::string::npos) {
            lc.resize(c);
        }
    }
    std::array<uint8_t, 4> v4{};
    if (parse_ipv4(lc, v4) || lc.find(':') != std::string::npos) {
        return lc;
    }
    std::vector<std::string_view> labels;
    size_t pos = 0;
    while (pos <= lc.size()) {
        const size_t dot = lc.find('.', pos);
        if (dot == std::string::npos) {
            labels.push_back(std::string_view(lc).substr(pos));
            break;
        }
        labels.push_back(std::string_view(lc).substr(pos, dot - pos));
        pos = dot + 1;
    }
    if (labels.size() <= 2) return lc;
    const auto last = labels[labels.size() - 1];
    const auto penult = labels[labels.size() - 2];
    const bool multi_tld = (last.size() == 2) &&
                           (penult == "co" || penult == "com" || penult == "org" ||
                            penult == "net" || penult == "gov" || penult == "edu" || penult == "ac");
    if (multi_tld && labels.size() >= 3) {
        return std::format("{}.{}.{}", labels[labels.size() - 3], penult, last);
    }
    return std::format("{}.{}", penult, last);
}

std::expected<std::string, std::string> validate_latency_test_url(std::string_view raw) {
    const std::string trimmed = trim_copy(raw);
    std::string_view rest;
    if (trimmed.size() > 8 && istarts_with(trimmed, "https://")) {
        rest = std::string_view(trimmed).substr(8);
    } else if (trimmed.size() > 7 && istarts_with(trimmed, "http://")) {
        rest = std::string_view(trimmed).substr(7);
    } else {
        return std::unexpected("Latency test URL must start with http:// or https://");
    }

    for (unsigned char c : trimmed) {
        if (std::isspace(c) || c < 0x20 || c == 0x7F) {
            return std::unexpected("Latency test URL is invalid");
        }
    }

    const size_t auth_end = rest.find_first_of("/?#");
    const std::string_view authority =
        (auth_end == std::string_view::npos) ? rest : rest.substr(0, auth_end);
    if (authority.empty() || authority.find('@') != std::string_view::npos) {
        return std::unexpected("Latency test URL is invalid");
    }

    std::string_view host;
    if (authority.front() == '[') {
        const auto close = authority.find(']');
        if (close == std::string_view::npos) {
            return std::unexpected("Latency test URL is invalid");
        }
        host = authority.substr(1, close - 1);
    } else {
        const auto colon = authority.find(':');
        host = (colon == std::string_view::npos) ? authority : authority.substr(0, colon);
    }
    if (host.empty()) {
        return std::unexpected("Latency test URL is invalid");
    }
    if (is_loopback_host(host)) {
        return std::unexpected("Latency test URL cannot target localhost or loopback");
    }
    return trimmed;
}

std::string expected_status_for_delay_url(std::string_view test_url) {
    const auto scheme_pos = test_url.find("://");
    const std::string_view after =
        (scheme_pos != std::string_view::npos) ? test_url.substr(scheme_pos + 3) : test_url;
    const auto path_start = after.find('/');
    const std::string_view path_and_query =
        (path_start != std::string_view::npos) ? after.substr(path_start) : std::string_view{};
    const auto path_end = path_and_query.find_first_of("?#");
    const std::string_view path =
        (path_end != std::string_view::npos) ? path_and_query.substr(0, path_end) : path_and_query;
    if (iends_with(path, "/generate_204") || iends_with(path, "/gen_204") ||
        iequals(path, "generate_204") || iequals(path, "gen_204")) {
        return "204";
    }
    return "200-399";
}

std::optional<SubscriptionUserInfo> parse_subscription_userinfo(std::string_view header) {
    SubscriptionUserInfo info;
    bool matched_any = false;
    size_t pos = 0;
    while (pos <= header.size()) {
        const size_t semi = header.find(';', pos);
        const std::string_view part =
            (semi == std::string_view::npos) ? header.substr(pos) : header.substr(pos, semi - pos);
        if (const auto eq = part.find('='); eq != std::string_view::npos) {
            const std::string_view key = trim_sv(part.substr(0, eq));
            const std::string_view val = trim_sv(part.substr(eq + 1));
            if (iequals(key, "upload")) {
                uint64_t n = 0;
                const auto [p, ec] = std::from_chars(val.data(), val.data() + val.size(), n);
                if (ec == std::errc() && p == val.data() + val.size()) {
                    info.upload = n;
                    matched_any = true;
                }
            } else if (iequals(key, "download")) {
                uint64_t n = 0;
                const auto [p, ec] = std::from_chars(val.data(), val.data() + val.size(), n);
                if (ec == std::errc() && p == val.data() + val.size()) {
                    info.download = n;
                    matched_any = true;
                }
            } else if (iequals(key, "total")) {
                uint64_t n = 0;
                const auto [p, ec] = std::from_chars(val.data(), val.data() + val.size(), n);
                if (ec == std::errc() && p == val.data() + val.size()) {
                    info.total = n;
                    matched_any = true;
                }
            } else if (iequals(key, "expire")) {
                int64_t ts = 0;
                const auto [p, ec] = std::from_chars(val.data(), val.data() + val.size(), ts);
                if (ec == std::errc() && p == val.data() + val.size()) {
                    info.expire_unix = (ts > 0) ? std::optional<int64_t>(ts) : std::nullopt;
                    matched_any = true;
                }
            }
        }
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    return matched_any ? std::optional<SubscriptionUserInfo>(info) : std::nullopt;
}

std::string ExitIpInfo::compact_label() const {
    std::string loc;
    if (!country_code.empty() && !city.empty()) {
        loc = std::format("{} {}", country_code, city);
    } else if (!country_code.empty()) {
        loc = country_code;
    } else if (!city.empty()) {
        loc = city;
    } else {
        loc = country;
    }
    if (loc.empty()) {
        return std::format("{} · {}ms", ip, latency_ms);
    }
    return std::format("{} · {} · {}ms", loc, ip, latency_ms);
}

} // namespace cclash::domain
