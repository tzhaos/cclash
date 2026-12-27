#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

struct DnsProbeResult {
    std::string id;
    bool reachable = false;
    bool polluted = false;
    uint32_t latency_ms = 0;
    std::string resolved_ip;
    std::string error;

    [[nodiscard]] bool operator==(const DnsProbeResult&) const = default;
};

struct ParsedDnsAResponse {
    uint16_t txid = 0;
    uint8_t rcode = 0;
    std::vector<std::string> ipv4_answers;

    [[nodiscard]] bool operator==(const ParsedDnsAResponse&) const = default;
};

// RFC 1035 wire-format DNS A-record query builder & response parser
[[nodiscard]] std::vector<uint8_t> build_dns_a_query_packet(
    std::string_view domain,
    uint16_t txid);

[[nodiscard]] std::optional<ParsedDnsAResponse> parse_dns_a_response_packet(
    std::span<const uint8_t> packet);

// Returns true if an IPv4 answer returned for an overseas query is bogon/private/loopback/GFW sinkhole
[[nodiscard]] bool is_polluted_overseas_ipv4(std::string_view ipv4) noexcept;

// Concurrently probes UDP / DoH / DoT DNS upstreams and runs anti-pollution verification
[[nodiscard]] std::vector<DnsProbeResult> probe_dns_upstreams(
    std::span<const domain::DnsUpstreamEntry> entries,
    std::optional<uint16_t> active_mixed_port = std::nullopt);

// Applies DnsRoutingStrategy (SmartConcurrent top-2, FastestSingle top-1, Manual preserve)
void apply_dns_strategy_selection(
    domain::DnsConfig& cfg,
    std::span<const DnsProbeResult> results);

} // namespace cclash::engine
