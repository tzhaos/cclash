#pragma once

#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <psapi.h>

namespace kernel_regression {

struct ProcMetrics {
    std::uint64_t working_set_kb = 0;
    std::uint64_t private_kb = 0;
    std::uint32_t handle_count = 0;
};

inline ProcMetrics read_process_metrics() noexcept {
    ProcMetrics m{};
    PROCESS_MEMORY_COUNTERS_EX pmc{};
    pmc.cb = sizeof(pmc);
    if (GetProcessMemoryInfo(GetCurrentProcess(),
                             reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&pmc),
                             sizeof(pmc))) {
        m.working_set_kb = pmc.WorkingSetSize / 1024u;
        m.private_kb = pmc.PrivateUsage / 1024u;
    }
    DWORD hc = 0;
    if (GetProcessHandleCount(GetCurrentProcess(), &hc)) {
        m.handle_count = static_cast<std::uint32_t>(hc);
    }
    return m;
}

struct TempDir {
    std::filesystem::path path;
    explicit TempDir(std::string_view tag) {
        std::error_code ec;
        const auto ts = std::chrono::steady_clock::now().time_since_epoch().count();
        path = std::filesystem::temp_directory_path(ec) /
               std::format("cclash_k4b_{}_{}_{}", tag, GetCurrentProcessId(), ts);
        std::filesystem::remove_all(path, ec);
        std::filesystem::create_directories(path, ec);
    }
    ~TempDir() {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }
};

inline std::filesystem::path find_core_asset(std::string_view filename) {
    std::error_code ec;
    wchar_t exe_buf[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe_buf, MAX_PATH);
    const auto cur = std::filesystem::path(exe_buf).parent_path();
    const std::filesystem::path candidates[] = {
        cur / "resources" / "core" / filename,
        std::filesystem::path("F:/Workspace/Crafts/cclash/assets/core") / filename,
        cur.parent_path().parent_path() / "assets" / "core" / filename,
        cur.parent_path().parent_path().parent_path() / "assets" / "core" / filename,
    };
    for (const auto& c : candidates) {
        if (std::filesystem::is_regular_file(c, ec)) return c;
    }
    throw std::runtime_error("Required core asset not found: " + std::string(filename));
}

inline std::uint16_t pick_free_port() {
    auto l = cproxy::listen_tcp("127.0.0.1", 0);
    if (!l) throw std::runtime_error("pick_free_port failed: " + l.error());
    return l->port;
}

inline std::uint16_t extract_port(std::string_view addr) {
    const auto col = addr.rfind(':');
    if (col == std::string_view::npos) throw std::runtime_error("missing port in " + std::string(addr));
    return static_cast<std::uint16_t>(std::stoi(std::string(addr.substr(col + 1))));
}

struct HttpResp {
    int status = 0;
    std::string body;
};

inline HttpResp http_call(std::uint16_t port, std::string_view method, std::string_view path,
                          std::string_view secret = {}, std::string_view body = {}) {
    auto sock = cproxy::connect_tcp("127.0.0.1", port, {}, 3000);
    if (!sock) throw std::runtime_error("http_call connect failed: " + sock.error());
    std::string req = std::format("{} {} HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nConnection: close\r\n",
                                  method, path, port);
    if (!secret.empty()) req += std::format("Authorization: Bearer {}\r\n", secret);
    if (!body.empty()) {
        req += std::format("Content-Type: application/json\r\nContent-Length: {}\r\n", body.size());
    }
    req += "\r\n";
    req += body;
    if (!cproxy::send_all(sock->native(),
                            {reinterpret_cast<const std::byte*>(req.data()), req.size()}, 3000)) {
        throw std::runtime_error("http_call send failed");
    }
    std::string raw;
    std::array<std::byte, 4096> buf{};
    for (;;) {
        const auto n = cproxy::recv_some(sock->native(), buf, 3000);
        if (n <= 0) break;
        raw.append(reinterpret_cast<const char*>(buf.data()), static_cast<std::size_t>(n));
    }
    const auto sep = raw.find("\r\n\r\n");
    if (sep == std::string::npos) throw std::runtime_error("http_call malformed response");
    const auto sp1 = raw.find(' ');
    HttpResp out;
    if (sp1 != std::string::npos && sp1 + 4 <= sep) {
        out.status = std::stoi(raw.substr(sp1 + 1, 3));
    }
    out.body = raw.substr(sep + 4);
    return out;
}

class LocalBulkHttpServer {
public:
    explicit LocalBulkHttpServer(std::size_t small_len = 128, std::size_t bulk_len = 64u * 1024u * 1024u)
        : small_payload_(small_len, std::byte{0x41}), bulk_len_(bulk_len) {
        auto l = cproxy::listen_tcp("127.0.0.1", 0);
        if (!l) throw std::runtime_error("LocalBulkHttpServer listen failed: " + l.error());
        port_ = l->port;
        listener_ = std::move(l->socket);
        chunk_.assign(262144, std::byte{0x5A});
        thread_ = std::thread([this] { serve(); });
    }
    ~LocalBulkHttpServer() {
        stop_.store(true, std::memory_order_release);
        listener_.shutdown_both();
        listener_.reset();
        if (thread_.joinable()) thread_.join();
    }
    std::uint16_t port() const noexcept { return port_; }

private:
    void serve() {
        while (!stop_.load(std::memory_order_acquire)) {
            std::string ip;
            std::uint16_t pp = 0;
            auto cli = cproxy::accept_tcp(listener_.native(), ip, pp, 30);
            if (!cli) continue;
            std::thread([this, sock = std::move(*cli)]() mutable {
                std::string req;
                std::array<std::byte, 1024> buf{};
                while (req.find("\r\n\r\n") == std::string::npos && req.size() < 4096) {
                    const auto n = cproxy::recv_some(sock.native(), buf, 2000);
                    if (n <= 0) return;
                    req.append(reinterpret_cast<const char*>(buf.data()), static_cast<std::size_t>(n));
                }
                const bool is_bulk = req.starts_with("GET /bulk");
                const std::size_t total = is_bulk ? bulk_len_ : small_payload_.size();
                const std::string hdr = std::format(
                    "HTTP/1.1 200 OK\r\nContent-Length: {}\r\nConnection: close\r\n\r\n", total);
                if (!cproxy::send_all(sock.native(),
                                        {reinterpret_cast<const std::byte*>(hdr.data()), hdr.size()}, 5000)) {
                    return;
                }
                if (!is_bulk) {
                    (void)cproxy::send_all(sock.native(), small_payload_, 5000);
                } else {
                    std::size_t rem = bulk_len_;
                    while (rem > 0 && !stop_.load(std::memory_order_acquire)) {
                        const std::size_t n = std::min(rem, chunk_.size());
                        if (!cproxy::send_all(sock.native(), {chunk_.data(), n}, 15000)) return;
                        rem -= n;
                    }
                }
                sock.shutdown_write();
            }).detach();
        }
    }

    std::vector<std::byte> small_payload_;
    std::vector<std::byte> chunk_;
    std::size_t bulk_len_ = 0;
    cproxy::UniqueSocket listener_;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

class LocalUdpEchoServer {
public:
    LocalUdpEchoServer() {
        cproxy::ensure_net_init();
        SOCKET s = ::socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) throw std::runtime_error("UDP echo socket failed");
        sockaddr_in addr{};
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        addr.sin_port = 0;
        if (::bind(s, reinterpret_cast<const sockaddr*>(&addr), sizeof(addr)) != 0) {
            ::closesocket(s);
            throw std::runtime_error("UDP echo bind failed");
        }
        int len = sizeof(addr);
        ::getsockname(s, reinterpret_cast<sockaddr*>(&addr), &len);
        port_ = ntohs(addr.sin_port);
        sock_ = s;
        thread_ = std::thread([this] { run(); });
    }
    ~LocalUdpEchoServer() {
        stop_.store(true, std::memory_order_release);
        if (sock_ != INVALID_SOCKET) { ::closesocket(sock_); sock_ = INVALID_SOCKET; }
        if (thread_.joinable()) thread_.join();
    }
    std::uint16_t port() const noexcept { return port_; }

private:
    void run() {
        std::array<char, 4096> buf{};
        while (!stop_.load(std::memory_order_acquire)) {
            WSAPOLLFD pfd{};
            pfd.fd = sock_;
            pfd.events = POLLIN;
            if (WSAPoll(&pfd, 1, 25) <= 0) continue;
            sockaddr_in from{};
            int flen = sizeof(from);
            const int n = ::recvfrom(sock_, buf.data(), static_cast<int>(buf.size()), 0,
                                     reinterpret_cast<sockaddr*>(&from), &flen);
            if (n > 0) ::sendto(sock_, buf.data(), n, 0, reinterpret_cast<const sockaddr*>(&from), flen);
        }
    }
    SOCKET sock_ = INVALID_SOCKET;
    std::uint16_t port_ = 0;
    std::atomic<bool> stop_{false};
    std::thread thread_;
};

inline std::pair<std::size_t, double> socks5_http_fetch(
    std::uint16_t proxy_port, std::uint16_t target_port, std::string_view uri_path,
    std::size_t expected_body_bytes) {
    const auto t0 = std::chrono::steady_clock::now();
    auto sock = cproxy::connect_tcp("127.0.0.1", proxy_port, {}, 4000);
    if (!sock) throw std::runtime_error("SOCKS5 connect failed: " + sock.error());

    const std::array<std::byte, 3> greet = {std::byte{0x05}, std::byte{0x01}, std::byte{0x00}};
    std::array<std::byte, 2> grep{};
    if (!cproxy::send_all(sock->native(), greet, 3000) ||
        !cproxy::recv_exact(sock->native(), grep, 3000) ||
        grep[0] != std::byte{0x05} || grep[1] != std::byte{0x00}) {
        throw std::runtime_error("SOCKS5 greet failed");
    }
    const std::array<std::byte, 10> creq = {
        std::byte{0x05}, std::byte{0x01}, std::byte{0x00}, std::byte{0x01},
        std::byte{127}, std::byte{0}, std::byte{0}, std::byte{1},
        static_cast<std::byte>((target_port >> 8) & 0xFFu),
        static_cast<std::byte>(target_port & 0xFFu),
    };
    std::array<std::byte, 10> crep{};
    if (!cproxy::send_all(sock->native(), creq, 3000) ||
        !cproxy::recv_exact(sock->native(), crep, 5000) ||
        crep[0] != std::byte{0x05} || crep[1] != std::byte{0x00}) {
        throw std::runtime_error("SOCKS5 connect req failed");
    }
    const std::string req = std::format(
        "GET {} HTTP/1.1\r\nHost: 127.0.0.1:{}\r\nConnection: close\r\n\r\n", uri_path, target_port);
    if (!cproxy::send_all(sock->native(),
                            {reinterpret_cast<const std::byte*>(req.data()), req.size()}, 5000)) {
        throw std::runtime_error("HTTP req send failed");
    }

    std::vector<std::byte> buf(65536);
    std::size_t body_got = 0;
    bool hdr_done = false;
    double ttfb_ms = 0.0;
    std::string hdr_acc;
    while (body_got < expected_body_bytes) {
        const auto n = cproxy::recv_some(sock->native(), buf, 15000);
        if (n <= 0) break;
        if (ttfb_ms == 0.0) {
            ttfb_ms = std::chrono::duration<double, std::milli>(
                std::chrono::steady_clock::now() - t0).count();
        }
        if (!hdr_done) {
            hdr_acc.append(reinterpret_cast<const char*>(buf.data()), static_cast<std::size_t>(n));
            const auto pos = hdr_acc.find("\r\n\r\n");
            if (pos != std::string::npos) {
                hdr_done = true;
                body_got += hdr_acc.size() - (pos + 4);
                hdr_acc.clear();
            }
        } else {
            body_got += static_cast<std::size_t>(n);
        }
    }
    if (!hdr_done || body_got != expected_body_bytes) {
        throw std::runtime_error(std::format("HTTP body short: got {} expected {}",
                                             body_got, expected_body_bytes));
    }
    return {body_got, ttfb_ms};
}

} // namespace kernel_regression
