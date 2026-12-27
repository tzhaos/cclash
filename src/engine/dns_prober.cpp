#include "cclash/engine/dns_prober.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <fcntl.h>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <format>
#include <future>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/text.hpp"
#include "cclash/infra/net.hpp"

namespace cclash::engine {

namespace {

constexpr uint32_t kDnsProbeTimeoutMs = 1800;
constexpr std::string_view kDomesticProbeDomain = "www.baidu.com";
constexpr std::string_view kOverseasProbeDomain = "example.com";

std::atomic<uint16_t> g_dns_txid{0x3901};

#ifdef _WIN32
using NativeSocket = SOCKET;
constexpr NativeSocket kInvalidSocket = INVALID_SOCKET;

void ensure_dns_sockets() noexcept {
    static struct WsaOnce {
        WsaOnce() {
            WSADATA wsa{};
            WSAStartup(MAKEWORD(2, 2), &wsa);
        }
    } once;
    (void)once;
}

void close_dns_socket(NativeSocket s) noexcept {
    if (s != kInvalidSocket) closesocket(s);
}

void set_socket_nonblocking(NativeSocket s) noexcept {
    u_long nb = 1;
    ioctlsocket(s, FIONBIO, &nb);
}

bool is_connect_in_progress() noexcept {
    return WSAGetLastError() == WSAEWOULDBLOCK;
}

bool wait_socket_writable(NativeSocket s, uint32_t timeout_ms) noexcept {
    WSAPOLLFD pfd{};
    pfd.fd = s;
    pfd.events = POLLWRNORM;
    if (WSAPoll(&pfd, 1, static_cast<INT>(timeout_ms)) <= 0) return false;
    if (!(pfd.revents & POLLWRNORM) || (pfd.revents & (POLLERR | POLLHUP))) return false;
    int so_err = 0;
    int so_len = sizeof(so_err);
    return getsockopt(s, SOL_SOCKET, SO_ERROR, reinterpret_cast<char*>(&so_err), &so_len) == 0 &&
           so_err == 0;
}

bool wait_socket_readable(NativeSocket s, uint32_t timeout_ms) noexcept {
    WSAPOLLFD pfd{};
    pfd.fd = s;
    pfd.events = POLLRDNORM;
    return WSAPoll(&pfd, 1, static_cast<INT>(timeout_ms)) > 0 && (pfd.revents & POLLRDNORM);
}
#else
using NativeSocket = int;
constexpr NativeSocket kInvalidSocket = -1;

void ensure_dns_sockets() noexcept {}

void close_dns_socket(NativeSocket s) noexcept {
    if (s != kInvalidSocket) ::close(s);
}

void set_socket_nonblocking(NativeSocket s) noexcept {
    const int flags = ::fcntl(s, F_GETFL, 0);
    if (flags >= 0) {
        (void)::fcntl(s, F_SETFL, flags | O_NONBLOCK);
    }
}

bool is_connect_in_progress() noexcept {
    return errno == EINPROGRESS || errno == EWOULDBLOCK;
}

bool wait_socket_writable(NativeSocket s, uint32_t timeout_ms) noexcept {
    pollfd pfd{};
    pfd.fd = s;
    pfd.events = POLLOUT;
    if (::poll(&pfd, 1, static_cast<int>(timeout_ms)) <= 0) return false;
    if (!(pfd.revents & POLLOUT) || (pfd.revents & (POLLERR | POLLHUP))) return false;
    int so_err = 0;
    socklen_t so_len = sizeof(so_err);
    return ::getsockopt(s, SOL_SOCKET, SO_ERROR, &so_err, &so_len) == 0 && so_err == 0;
}

bool wait_socket_readable(NativeSocket s, uint32_t timeout_ms) noexcept {
    pollfd pfd{};
    pfd.fd = s;
    pfd.events = POLLIN;
    return ::poll(&pfd, 1, static_cast<int>(timeout_ms)) > 0 && (pfd.revents & POLLIN);
}
#endif

uint16_t read_be16(std::span<const uint8_t> buf, size_t off) noexcept {
    return static_cast<uint16_t>((static_cast<uint16_t>(buf[off]) << 8) | buf[off + 1]);
}

bool skip_dns_name(std::span<const uint8_t> pkt, size_t& offset) noexcept {
    int hops = 0;
    while (offset < pkt.size()) {
        if (++hops > 128) return false;
        const uint8_t len = pkt[offset];
        if (len == 0) {
            ++offset;
            return true;
        }
        if ((len & 0xC0U) == 0xC0U) {
            if (offset + 2 > pkt.size()) return false;
            offset += 2;
            return true;
        }
        if ((len & 0xC0U) != 0) return false;
        if (offset + 1 + len > pkt.size()) return false;
        offset += 1 + len;
    }
    return false;
}

bool split_host_and_port(std::string_view raw, uint16_t default_port, std::string& host, uint16_t& port) {
    std::string_view sv = domain::trim_sv(raw);
    if (const auto hash = sv.find('#'); hash != std::string_view::npos) {
        sv = domain::trim_sv(sv.substr(0, hash));
    }
    if (const auto slash = sv.find('/'); slash != std::string_view::npos) {
        sv = sv.substr(0, slash);
    }
    if (sv.empty()) return false;

    port = default_port;
    if (sv.front() == '[') {
        const auto rb = sv.find(']');
        if (rb == std::string_view::npos) return false;
        host = std::string(sv.substr(1, rb - 1));
        if (rb + 2 < sv.size() && sv[rb + 1] == ':') {
            const std::string_view psv = sv.substr(rb + 2);
            uint16_t p = 0;
            const auto [ptr, ec] = std::from_chars(psv.data(), psv.data() + psv.size(), p);
            if (ec != std::errc() || ptr != psv.data() + psv.size() || p == 0) return false;
            port = p;
        }
        return !host.empty();
    }

    const auto colon = sv.rfind(':');
    if (colon != std::string_view::npos && sv.find(':') == colon) {
        host = std::string(sv.substr(0, colon));
        const std::string_view psv = sv.substr(colon + 1);
        uint16_t p = 0;
        const auto [ptr, ec] = std::from_chars(psv.data(), psv.data() + psv.size(), p);
        if (ec != std::errc() || ptr != psv.data() + psv.size() || p == 0) return false;
        port = p;
    } else {
        host = std::string(sv);
    }
    return !host.empty();
}

DnsProbeResult probe_doh_upstream(
    const domain::DnsUpstreamEntry& entry,
    std::optional<uint16_t> active_mixed_port) {
    DnsProbeResult out;
    out.id = entry.id;

    const uint16_t txid = g_dns_txid.fetch_add(1, std::memory_order_relaxed);
    const std::string_view qdomain = entry.is_domestic ? kDomesticProbeDomain : kOverseasProbeDomain;
    const auto query = build_dns_a_query_packet(qdomain, txid);

    infra::HttpRequest req;
    req.method = "POST";
    req.url = entry.address;
    req.body.assign(reinterpret_cast<const char*>(query.data()), query.size());
    req.headers.emplace_back("Content-Type", "application/dns-message");
    req.headers.emplace_back("Accept", "application/dns-message");
    req.headers.emplace_back("User-Agent", "cclash-dns-probe/1.0");
    req.timeout_ms = kDnsProbeTimeoutMs + 400;
    req.max_redirects = 2;
    req.max_response_bytes = 64 * 1024;
    if (!entry.is_domestic && active_mixed_port && *active_mixed_port > 0) {
        req.proxy_kind = infra::HttpProxyKind::NamedProxy;
        req.proxy_host_port = std::format("127.0.0.1:{}", *active_mixed_port);
    } else {
        req.proxy_kind = infra::HttpProxyKind::BypassProxy;
    }

    const auto t0 = std::chrono::steady_clock::now();
    auto resp = infra::http_request(req);
    const auto elapsed = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0)
            .count());

    if (!resp) {
        out.error = resp.error().message;
        return out;
    }
    if (resp->status_code < 200 || resp->status_code >= 300) {
        out.error = std::format("HTTP {}", resp->status_code);
        return out;
    }

    const auto parsed = parse_dns_a_response_packet(std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(resp->body.data()), resp->body.size()));
    if (!parsed) {
        out.error = "Invalid DNS wire response";
        return out;
    }
    if (parsed->rcode != 0 || parsed->ipv4_answers.empty()) {
        out.reachable = true;
        out.polluted = !entry.is_domestic;
        out.latency_ms = std::max<uint32_t>(1, elapsed);
        out.error = std::format("DNS RCODE {}", parsed->rcode);
        return out;
    }

    out.reachable = true;
    out.latency_ms = std::max<uint32_t>(1, elapsed);
    out.resolved_ip = parsed->ipv4_answers.front();
    if (!entry.is_domestic) {
        out.polluted = std::any_of(
            parsed->ipv4_answers.begin(), parsed->ipv4_answers.end(),
            [](const std::string& ip) { return is_polluted_overseas_ipv4(ip); });
    }
    return out;
}

DnsProbeResult probe_dot_upstream(const domain::DnsUpstreamEntry& entry) {
    DnsProbeResult out;
    out.id = entry.id;

    std::string_view raw = domain::trim_sv(entry.address);
    if (domain::istarts_with(raw, "tls://")) raw.remove_prefix(6);
    std::string host;
    uint16_t port = 853;
    if (!split_host_and_port(raw, 853, host, port)) {
        out.error = "Invalid DoT address";
        return out;
    }

    ensure_dns_sockets();

    addrinfo hints{};
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* res = nullptr;
    const std::string pstr = std::to_string(port);
    if (getaddrinfo(host.c_str(), pstr.c_str(), &hints, &res) != 0 || !res) {
        out.error = "Resolve DoT host failed";
        return out;
    }

    char ipbuf[INET6_ADDRSTRLEN]{};
    if (res->ai_family == AF_INET) {
        const auto* sin = reinterpret_cast<sockaddr_in*>(res->ai_addr);
        inet_ntop(AF_INET, &sin->sin_addr, ipbuf, sizeof(ipbuf));
        out.resolved_ip = ipbuf;
        if (!entry.is_domestic && is_polluted_overseas_ipv4(out.resolved_ip)) {
            out.polluted = true;
        }
    }

    const auto t0 = std::chrono::steady_clock::now();
    NativeSocket s = ::socket(res->ai_family, res->ai_socktype, res->ai_protocol);
    if (s != kInvalidSocket) {
        set_socket_nonblocking(s);
        const int rc = ::connect(s, res->ai_addr, static_cast<int>(res->ai_addrlen));
        bool ok = false;
        if (rc == 0) {
            ok = true;
        } else if (is_connect_in_progress()) {
            ok = wait_socket_writable(s, kDnsProbeTimeoutMs);
        }
        close_dns_socket(s);
        if (ok) {
            const auto elapsed = static_cast<uint32_t>(
                std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - t0)
                    .count());
            out.reachable = true;
            out.latency_ms = std::max<uint32_t>(1, elapsed);
        } else {
            out.error = "TCP :853 connect timeout";
        }
    } else {
        out.error = "Create socket failed";
    }
    freeaddrinfo(res);
    return out;
}

DnsProbeResult probe_udp_upstream(const domain::DnsUpstreamEntry& entry) {
    DnsProbeResult out;
    out.id = entry.id;

    std::string_view raw = domain::trim_sv(entry.address);
    if (domain::istarts_with(raw, "udp://")) raw.remove_prefix(6);
    std::string host;
    uint16_t port = 53;
    if (!split_host_and_port(raw, 53, host, port)) {
        out.error = "Invalid UDP DNS address";
        return out;
    }

    ensure_dns_sockets();

    addrinfo hints{};
    hints.ai_socktype = SOCK_DGRAM;
    hints.ai_protocol = IPPROTO_UDP;
    addrinfo* res = nullptr;
    const std::string pstr = std::to_string(port);
    if (getaddrinfo(host.c_str(), pstr.c_str(), &hints, &res) != 0 || !res) {
        out.error = "Resolve UDP DNS host failed";
        return out;
    }

    NativeSocket s = ::socket(res->ai_family, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kInvalidSocket) {
        freeaddrinfo(res);
        out.error = "Create UDP socket failed";
        return out;
    }

    set_socket_nonblocking(s);

    const uint16_t txid = g_dns_txid.fetch_add(1, std::memory_order_relaxed);
    const std::string_view qdomain = entry.is_domestic ? kDomesticProbeDomain : kOverseasProbeDomain;
    const auto query = build_dns_a_query_packet(qdomain, txid);

    const auto t0 = std::chrono::steady_clock::now();
    const auto sent = ::sendto(
        s,
        reinterpret_cast<const char*>(query.data()),
        static_cast<int>(query.size()),
        0,
        res->ai_addr,
        static_cast<int>(res->ai_addrlen));
    freeaddrinfo(res);

    if (sent <= 0) {
        close_dns_socket(s);
        out.error = "UDP sendto failed";
        return out;
    }

    if (!wait_socket_readable(s, kDnsProbeTimeoutMs)) {
        close_dns_socket(s);
        out.error = "UDP DNS timeout";
        return out;
    }

    std::array<uint8_t, 2048> resp_buf{};
    const auto nread = ::recvfrom(
        s,
        reinterpret_cast<char*>(resp_buf.data()),
        static_cast<int>(resp_buf.size()),
        0,
        nullptr,
        nullptr);
    close_dns_socket(s);

    const auto elapsed = static_cast<uint32_t>(
        std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now() - t0)
            .count());

    if (nread <= 0) {
        out.error = "UDP recvfrom failed";
        return out;
    }

    const auto parsed = parse_dns_a_response_packet(
        std::span<const uint8_t>(resp_buf.data(), static_cast<size_t>(nread)));
    if (!parsed || parsed->txid != txid) {
        out.error = "Malformed or mismatched DNS reply";
        return out;
    }
    if (parsed->rcode != 0 || parsed->ipv4_answers.empty()) {
        out.reachable = true;
        out.polluted = !entry.is_domestic;
        out.latency_ms = std::max<uint32_t>(1, elapsed);
        out.error = std::format("DNS RCODE {}", parsed->rcode);
        return out;
    }

    out.reachable = true;
    out.latency_ms = std::max<uint32_t>(1, elapsed);
    out.resolved_ip = parsed->ipv4_answers.front();
    if (!entry.is_domestic) {
        out.polluted = std::any_of(
            parsed->ipv4_answers.begin(), parsed->ipv4_answers.end(),
            [](const std::string& ip) { return is_polluted_overseas_ipv4(ip); });
    }
    return out;
}

DnsProbeResult probe_single_upstream(
    const domain::DnsUpstreamEntry& entry,
    std::optional<uint16_t> active_mixed_port) {
    const std::string_view addr = domain::trim_sv(entry.address);
    if (domain::istarts_with(addr, "https://") || domain::istarts_with(addr, "http://")) {
        return probe_doh_upstream(entry, active_mixed_port);
    }
    if (domain::istarts_with(addr, "tls://")) {
        return probe_dot_upstream(entry);
    }
    return probe_udp_upstream(entry);
}

void apply_pool_selection(
    std::vector<domain::DnsUpstreamEntry>& pool,
    const ankerl::unordered_dense::map<std::string, const DnsProbeResult*>& by_id,
    size_t keep_count) {
    struct Candidate {
        size_t idx = 0;
        uint32_t latency_ms = 0;
    };
    std::vector<Candidate> good;
    good.reserve(pool.size());
    for (size_t i = 0; i < pool.size(); ++i) {
        const auto it = by_id.find(pool[i].id);
        if (it == by_id.end() || !it->second) continue;
        const DnsProbeResult& r = *it->second;
        if (r.reachable && !r.polluted && r.latency_ms > 0) {
            good.push_back(Candidate{i, r.latency_ms});
        }
    }
    if (good.empty()) {
        return; // Never wipe out all upstreams if offline or probes had no hits
    }
    std::stable_sort(good.begin(), good.end(), [](const Candidate& a, const Candidate& b) {
        return a.latency_ms < b.latency_ms;
    });
    for (auto& u : pool) {
        u.enabled = false;
    }
    const size_t n = std::min(keep_count, good.size());
    for (size_t i = 0; i < n; ++i) {
        pool[good[i].idx].enabled = true;
    }
}

} // namespace

std::vector<uint8_t> build_dns_a_query_packet(std::string_view domain, uint16_t txid) {
    std::vector<uint8_t> pkt;
    pkt.reserve(64);
    // 12-byte RFC 1035 Header
    pkt.push_back(static_cast<uint8_t>((txid >> 8) & 0xFFU));
    pkt.push_back(static_cast<uint8_t>(txid & 0xFFU));
    pkt.push_back(0x01); // Standard query + RD=1
    pkt.push_back(0x00);
    pkt.push_back(0x00);
    pkt.push_back(0x01); // QDCOUNT = 1
    pkt.push_back(0x00);
    pkt.push_back(0x00); // ANCOUNT = 0
    pkt.push_back(0x00);
    pkt.push_back(0x00); // NSCOUNT = 0
    pkt.push_back(0x00);
    pkt.push_back(0x00); // ARCOUNT = 0

    // QNAME labels
    std::string_view clean = domain::trim_sv(domain);
    while (!clean.empty() && clean.back() == '.') clean.remove_suffix(1);
    size_t pos = 0;
    while (pos < clean.size()) {
        const size_t dot = clean.find('.', pos);
        const std::string_view label =
            (dot == std::string_view::npos) ? clean.substr(pos) : clean.substr(pos, dot - pos);
        if (!label.empty() && label.size() <= 63) {
            pkt.push_back(static_cast<uint8_t>(label.size()));
            for (char c : label) pkt.push_back(static_cast<uint8_t>(c));
        }
        if (dot == std::string_view::npos) break;
        pos = dot + 1;
    }
    pkt.push_back(0x00); // Root label

    // QTYPE = A (1), QCLASS = IN (1)
    pkt.push_back(0x00);
    pkt.push_back(0x01);
    pkt.push_back(0x00);
    pkt.push_back(0x01);
    return pkt;
}

std::optional<ParsedDnsAResponse> parse_dns_a_response_packet(std::span<const uint8_t> pkt) {
    if (pkt.size() < 12) return std::nullopt;
    const uint16_t txid = read_be16(pkt, 0);
    const uint16_t flags = read_be16(pkt, 2);
    if ((flags & 0x8000U) == 0) {
        return std::nullopt; // Not a DNS response (QR bit = 0)
    }
    const uint8_t rcode = static_cast<uint8_t>(flags & 0x000FU);
    const uint16_t qdcount = read_be16(pkt, 4);
    const uint16_t ancount = read_be16(pkt, 6);

    size_t off = 12;
    for (uint16_t i = 0; i < qdcount; ++i) {
        if (!skip_dns_name(pkt, off)) return std::nullopt;
        if (off + 4 > pkt.size()) return std::nullopt;
        off += 4; // QTYPE + QCLASS
    }

    ParsedDnsAResponse out;
    out.txid = txid;
    out.rcode = rcode;
    for (uint16_t i = 0; i < ancount; ++i) {
        if (!skip_dns_name(pkt, off)) return std::nullopt;
        if (off + 10 > pkt.size()) return std::nullopt;
        const uint16_t rtype = read_be16(pkt, off);
        const uint16_t rclass = read_be16(pkt, off + 2);
        const uint16_t rdlen = read_be16(pkt, off + 8);
        off += 10;
        if (off + rdlen > pkt.size()) return std::nullopt;
        if (rtype == 1 && rclass == 1 && rdlen == 4) {
            out.ipv4_answers.push_back(std::format(
                "{}.{}.{}.{}", pkt[off], pkt[off + 1], pkt[off + 2], pkt[off + 3]));
        }
        off += rdlen;
    }
    return out;
}

bool is_polluted_overseas_ipv4(std::string_view ipv4) noexcept {
    std::array<uint8_t, 4> o{};
    if (!domain::parse_ipv4(domain::trim_sv(ipv4), o)) return true;

    // Loopback, unspecified, RFC1918 private, CGNAT, Fake-IP/benchmark, link-local, multicast, reserved (240+/243.*)
    if (o[0] == 0 || o[0] == 10 || o[0] == 127) return true;
    if (o[0] == 100 && o[1] >= 64 && o[1] <= 127) return true;
    if (o[0] == 169 && o[1] == 254) return true;
    if (o[0] == 172 && o[1] >= 16 && o[1] <= 31) return true;
    if (o[0] == 192 && o[1] == 168) return true;
    if (o[0] == 198 && (o[1] == 18 || o[1] == 19)) return true;
    if (o[0] >= 224) return true;

    // Known GFW DNS poison sinkholes
    static constexpr std::array<std::array<uint8_t, 4>, 9> kKnownSinkholes = {{
        {203, 98, 7, 65},
        {46, 82, 174, 68},
        {93, 46, 8, 89},
        {37, 61, 54, 158},
        {59, 24, 3, 173},
        {8, 7, 198, 45},
        {159, 106, 121, 75},
        {78, 16, 49, 15},
        {243, 185, 187, 39},
    }};
    for (const auto& bad : kKnownSinkholes) {
        if (o == bad) return true;
    }
    return false;
}

std::vector<DnsProbeResult> probe_dns_upstreams(
    std::span<const domain::DnsUpstreamEntry> entries,
    std::optional<uint16_t> active_mixed_port) {
    std::vector<std::future<DnsProbeResult>> futs;
    futs.reserve(entries.size());
    for (const auto& entry : entries) {
        futs.push_back(std::async(std::launch::async, [entry, active_mixed_port]() {
            return probe_single_upstream(entry, active_mixed_port);
        }));
    }
    std::vector<DnsProbeResult> results;
    results.reserve(futs.size());
    for (auto& f : futs) {
        results.push_back(f.get());
    }
    return results;
}

void apply_dns_strategy_selection(
    domain::DnsConfig& cfg,
    std::span<const DnsProbeResult> results) {
    if (cfg.strategy == domain::DnsRoutingStrategy::Manual) {
        return;
    }
    ankerl::unordered_dense::map<std::string, const DnsProbeResult*> by_id;
    by_id.reserve(results.size());
    for (const auto& r : results) {
        by_id.insert_or_assign(r.id, &r);
    }
    const size_t keep_n = (cfg.strategy == domain::DnsRoutingStrategy::FastestSingle) ? 1U : 2U;
    apply_pool_selection(cfg.domestic_upstreams, by_id, keep_n);
    apply_pool_selection(cfg.overseas_upstreams, by_id, keep_n);
}

} // namespace cclash::engine
