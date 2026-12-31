#include "cclash/infra/net.hpp"

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>
#include <winhttp.h>
#else
#include <arpa/inet.h>
#include <cerrno>
#include <netdb.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cstring>
#include <format>
#include <fstream>

#include "cbase/crypto.hpp"
#include "cbase/net.hpp"
#include "cbase/os.hpp"
#include "cclash/domain/text.hpp"

namespace cclash::infra {

namespace {

#ifdef _WIN32

using NativeSocket = SOCKET;
constexpr NativeSocket kInvalidSocket = INVALID_SOCKET;

struct WsaInit {
    WsaInit() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    }
    ~WsaInit() { WSACleanup(); }
};

void ensure_socket_subsystem() {
    static WsaInit instance;
    (void)instance;
}

void close_native_socket(NativeSocket s) noexcept {
    if (s != kInvalidSocket) closesocket(s);
}

int last_socket_error() noexcept {
    return WSAGetLastError();
}

bool is_retryable_recv_error(int err) noexcept {
    return err == WSAETIMEDOUT || err == WSAEWOULDBLOCK;
}

void set_socket_send_timeout_ms(NativeSocket s, uint32_t ms) noexcept {
    DWORD send_to = ms;
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&send_to), sizeof(send_to));
}

int poll_socket_readable(NativeSocket s, int timeout_ms) noexcept {
    WSAPOLLFD pfd{};
    pfd.fd = s;
    pfd.events = POLLRDNORM;
    return WSAPoll(&pfd, 1, timeout_ms);
}

uint64_t current_pid_u64() noexcept {
    return static_cast<uint64_t>(GetCurrentProcessId());
}

struct WinHttpHandle {
    HINTERNET h = nullptr;
    WinHttpHandle() = default;
    explicit WinHttpHandle(HINTERNET handle) : h(handle) {}
    ~WinHttpHandle() {
        if (h) WinHttpCloseHandle(h);
    }
    WinHttpHandle(const WinHttpHandle&) = delete;
    WinHttpHandle& operator=(const WinHttpHandle&) = delete;
    WinHttpHandle(WinHttpHandle&& other) noexcept : h(other.h) { other.h = nullptr; }
    WinHttpHandle& operator=(WinHttpHandle&& other) noexcept {
        if (this != &other) {
            if (h) WinHttpCloseHandle(h);
            h = other.h;
            other.h = nullptr;
        }
        return *this;
    }
    explicit operator bool() const noexcept { return h != nullptr; }
};

bool is_winhttp_tls_error(DWORD err) noexcept {
    switch (err) {
        case ERROR_WINHTTP_SECURE_FAILURE:
        case ERROR_WINHTTP_SECURE_CERT_DATE_INVALID:
        case ERROR_WINHTTP_SECURE_CERT_CN_INVALID:
        case ERROR_WINHTTP_SECURE_INVALID_CA:
        case ERROR_WINHTTP_SECURE_CERT_REV_FAILED:
        case ERROR_WINHTTP_SECURE_CHANNEL_ERROR:
        case ERROR_WINHTTP_SECURE_INVALID_CERT:
        case ERROR_WINHTTP_SECURE_CERT_REVOKED:
        case ERROR_WINHTTP_SECURE_CERT_WRONG_USAGE:
            return true;
        default:
            return false;
    }
}

std::vector<std::pair<std::string, std::string>> read_response_headers(HINTERNET hRequest) {
    std::vector<std::pair<std::string, std::string>> out;
    DWORD size = 0;
    WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                        nullptr, &size, WINHTTP_NO_HEADER_INDEX);
    if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || size == 0) {
        return out;
    }
    std::wstring raw(size / sizeof(wchar_t), L'\0');
    if (!WinHttpQueryHeaders(hRequest, WINHTTP_QUERY_RAW_HEADERS_CRLF, WINHTTP_HEADER_NAME_BY_INDEX,
                             raw.data(), &size, WINHTTP_NO_HEADER_INDEX)) {
        return out;
    }
    const std::string utf8 = wide_to_utf8(raw);
    size_t pos = 0;
    bool first_line = true;
    while (pos < utf8.size()) {
        const size_t nl = utf8.find('\n', pos);
        std::string_view line = (nl == std::string::npos) ? std::string_view(utf8).substr(pos)
                                                          : std::string_view(utf8).substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (first_line) {
            first_line = false;
        } else if (!line.empty()) {
            if (const auto colon = line.find(':'); colon != std::string_view::npos) {
                std::string k = domain::trim_copy(line.substr(0, colon));
                std::string v = domain::trim_copy(line.substr(colon + 1));
                if (!k.empty()) {
                    out.emplace_back(std::move(k), std::move(v));
                }
            }
        }
        if (nl == std::string::npos) break;
        pos = nl + 1;
    }
    return out;
}

struct PreparedWinHttp {
    WinHttpHandle session;
    WinHttpHandle connect;
    WinHttpHandle request;
};

std::expected<PreparedWinHttp, HttpError> open_and_send_winhttp(const HttpRequest& req) {
    const std::wstring url_w = utf8_to_wide(req.url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    uc.dwSchemeLength = static_cast<DWORD>(-1);
    uc.dwHostNameLength = static_cast<DWORD>(-1);
    uc.dwUrlPathLength = static_cast<DWORD>(-1);
    uc.dwExtraInfoLength = static_cast<DWORD>(-1);

    if (!WinHttpCrackUrl(url_w.c_str(), static_cast<DWORD>(url_w.size()), 0, &uc)) {
        const DWORD err = GetLastError();
        return std::unexpected(HttpError{std::format("Invalid URL: {}", req.url), false, err});
    }
    const bool is_https = (uc.nScheme == INTERNET_SCHEME_HTTPS);
    if (req.https_only && !is_https) {
        return std::unexpected(HttpError{std::format("HTTPS required for URL: {}", req.url), false, 0});
    }
    if (uc.nScheme != INTERNET_SCHEME_HTTP && uc.nScheme != INTERNET_SCHEME_HTTPS) {
        return std::unexpected(HttpError{"Unsupported URL scheme", false, 0});
    }

    const std::wstring host(uc.lpszHostName, uc.dwHostNameLength);
    std::wstring path_and_query = (uc.dwUrlPathLength > 0)
                                      ? std::wstring(uc.lpszUrlPath, uc.dwUrlPathLength)
                                      : std::wstring(L"/");
    if (uc.dwExtraInfoLength > 0) {
        path_and_query.append(uc.lpszExtraInfo, uc.dwExtraInfoLength);
    }

    std::wstring user_agent = L"cclash/0.2.5";
    for (const auto& [k, v] : req.headers) {
        if (domain::iequals(k, "User-Agent")) {
            user_agent = utf8_to_wide(v);
            break;
        }
    }

    DWORD access_type = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
    std::wstring proxy_w;
    LPCWSTR proxy_name = WINHTTP_NO_PROXY_NAME;
    LPCWSTR proxy_bypass = WINHTTP_NO_PROXY_BYPASS;

    if (req.proxy_kind == HttpProxyKind::BypassProxy) {
        access_type = WINHTTP_ACCESS_TYPE_NO_PROXY;
    } else if (req.proxy_kind == HttpProxyKind::NamedProxy && !req.proxy_host_port.empty()) {
        access_type = WINHTTP_ACCESS_TYPE_NAMED_PROXY;
        proxy_w = utf8_to_wide(req.proxy_host_port);
        proxy_name = proxy_w.c_str();
    }

    PreparedWinHttp out;
    out.session = WinHttpHandle(WinHttpOpen(user_agent.c_str(), access_type, proxy_name, proxy_bypass, 0));
    if (!out.session) {
        const DWORD err = GetLastError();
        return std::unexpected(HttpError{std::format("WinHttpOpen failed ({})", err), false, err});
    }

    const int timeout = static_cast<int>(std::max<uint32_t>(500, req.timeout_ms));
    WinHttpSetTimeouts(out.session.h, timeout, timeout, timeout, timeout);

    if (req.max_redirects == 0) {
        DWORD policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
        WinHttpSetOption(out.session.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
    } else {
        DWORD policy = req.https_only ? WINHTTP_OPTION_REDIRECT_POLICY_DISALLOW_HTTPS_TO_HTTP
                                      : WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(out.session.h, WINHTTP_OPTION_REDIRECT_POLICY, &policy, sizeof(policy));
        DWORD max_red = req.max_redirects;
        WinHttpSetOption(out.session.h, WINHTTP_OPTION_MAX_HTTP_AUTOMATIC_REDIRECTS, &max_red, sizeof(max_red));
    }

    out.connect = WinHttpHandle(WinHttpConnect(out.session.h, host.c_str(), uc.nPort, 0));
    if (!out.connect) {
        const DWORD err = GetLastError();
        return std::unexpected(HttpError{std::format("WinHttpConnect failed ({})", err), false, err});
    }

    const std::wstring method_w = utf8_to_wide(req.method.empty() ? "GET" : req.method);
    const DWORD flags = is_https ? WINHTTP_FLAG_SECURE : 0;
    out.request = WinHttpHandle(WinHttpOpenRequest(
        out.connect.h, method_w.c_str(), path_and_query.c_str(), nullptr,
        WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags));
    if (!out.request) {
        const DWORD err = GetLastError();
        return std::unexpected(HttpError{std::format("WinHttpOpenRequest failed ({})", err), false, err});
    }

    for (const auto& [k, v] : req.headers) {
        if (domain::iequals(k, "User-Agent")) continue;
        const std::wstring hdr = utf8_to_wide(std::format("{}: {}\r\n", k, v));
        if (!WinHttpAddRequestHeaders(out.request.h, hdr.c_str(), static_cast<DWORD>(hdr.size()),
                                      WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE)) {
            const DWORD err = GetLastError();
            return std::unexpected(HttpError{std::format("Cannot set HTTP header {} ({})", k, err), false, err});
        }
    }

    LPVOID body_ptr = req.body.empty() ? WINHTTP_NO_REQUEST_DATA : const_cast<char*>(req.body.data());
    const DWORD body_len = static_cast<DWORD>(req.body.size());
    if (!WinHttpSendRequest(out.request.h, WINHTTP_NO_ADDITIONAL_HEADERS, 0,
                            body_ptr, body_len, body_len, 0)) {
        const DWORD err = GetLastError();
        const bool tls = is_winhttp_tls_error(err);
        return std::unexpected(HttpError{
            std::format("{} ({})", tls ? "TLS handshake failed" : "WinHttpSendRequest failed", err),
            tls, err});
    }

    if (!WinHttpReceiveResponse(out.request.h, nullptr)) {
        const DWORD err = GetLastError();
        const bool tls = is_winhttp_tls_error(err);
        return std::unexpected(HttpError{
            std::format("{} ({})", tls ? "TLS verification failed" : "WinHttpReceiveResponse failed", err),
            tls, err});
    }

    return out;
}

#else // POSIX / Android

using NativeSocket = int;
constexpr NativeSocket kInvalidSocket = -1;

void ensure_socket_subsystem() noexcept {}

void close_native_socket(NativeSocket s) noexcept {
    if (s != kInvalidSocket) ::close(s);
}

int last_socket_error() noexcept {
    return errno;
}

bool is_retryable_recv_error(int err) noexcept {
    return err == EAGAIN || err == EWOULDBLOCK || err == EINTR;
}

void set_socket_send_timeout_ms(NativeSocket s, uint32_t ms) noexcept {
    timeval tv{};
    tv.tv_sec = static_cast<time_t>(ms / 1000);
    tv.tv_usec = static_cast<suseconds_t>((ms % 1000) * 1000);
    ::setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

int poll_socket_readable(NativeSocket s, int timeout_ms) noexcept {
    pollfd pfd{};
    pfd.fd = s;
    pfd.events = POLLIN;
    return ::poll(&pfd, 1, timeout_ms);
}

uint64_t current_pid_u64() noexcept {
    return static_cast<uint64_t>(::getpid());
}

cbase::HttpRequest to_cbase_http_request(const HttpRequest& req) {
    cbase::HttpRequest out{};
    out.method = req.method.empty() ? "GET" : req.method;
    out.url = req.url;
    out.user_agent = "cclash/0.2.5";
    out.body = req.body;
    out.timeout_ms = req.timeout_ms;
    out.allow_loopback_http = !req.https_only;
    out.follow_redirects = (req.max_redirects > 0);
    out.max_response_bytes = req.max_response_bytes;

    for (const auto& [k, v] : req.headers) {
        if (domain::iequals(k, "User-Agent")) {
            out.user_agent = v;
        } else {
            out.headers.push_back(cbase::HttpHeader{k, v});
        }
    }

    if (req.proxy_kind == HttpProxyKind::NamedProxy && !req.proxy_host_port.empty()) {
        const auto colon = req.proxy_host_port.rfind(':');
        if (colon != std::string::npos) {
            const std::string_view psv = std::string_view(req.proxy_host_port).substr(colon + 1);
            uint16_t port = 0;
            const auto [ptr, ec] = std::from_chars(psv.data(), psv.data() + psv.size(), port);
            if (ec == std::errc{} && ptr == psv.data() + psv.size() && port > 0) {
                out.local_proxy_port = port;
            }
        }
    }
    return out;
}

#endif // _WIN32

struct SocketGuard {
    NativeSocket s = kInvalidSocket;
    SocketGuard() = default;
    explicit SocketGuard(NativeSocket sock) : s(sock) {}
    ~SocketGuard() { close_native_socket(s); }
    SocketGuard(const SocketGuard&) = delete;
    SocketGuard& operator=(const SocketGuard&) = delete;
};

bool send_all(NativeSocket s, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
#ifdef _WIN32
        const int n = ::send(s, reinterpret_cast<const char*>(data + sent),
                             static_cast<int>(std::min<size_t>(len - sent, 65536)), 0);
#else
        const ssize_t n = ::send(s, data + sent, std::min<size_t>(len - sent, 65536), MSG_NOSIGNAL);
#endif
        if (n <= 0) {
#ifndef _WIN32
            if (n < 0 && errno == EINTR) continue;
#endif
            return false;
        }
        sent += static_cast<size_t>(n);
    }
    return true;
}

std::expected<bool, std::string> recv_exact_cancellable(
    NativeSocket s,
    uint8_t* buf,
    size_t len,
    const std::atomic<bool>& cancel) {
    size_t filled = 0;
    while (filled < len) {
        if (cancel.load(std::memory_order_relaxed)) return false;
        const int pr = poll_socket_readable(s, 200);
        if (pr == 0) continue;
        if (pr < 0) {
#ifndef _WIN32
            if (errno == EINTR) continue;
#endif
            return std::unexpected("WS poll failed");
        }
#ifdef _WIN32
        const int n = ::recv(s, reinterpret_cast<char*>(buf + filled),
                             static_cast<int>(std::min<size_t>(len - filled, 65536)), 0);
#else
        const ssize_t n = ::recv(s, buf + filled, std::min<size_t>(len - filled, 65536), 0);
#endif
        if (n == 0) return false;
        if (n < 0) {
            const int err = last_socket_error();
            if (is_retryable_recv_error(err)) continue;
            return std::unexpected(std::format("WS recv error: {}", err));
        }
        filled += static_cast<size_t>(n);
    }
    return true;
}

std::expected<std::string, std::string> recv_line_cancellable(
    NativeSocket s,
    const std::atomic<bool>& cancel) {
    std::string line;
    while (line.size() < 8192) {
        uint8_t ch = 0;
        auto ok = recv_exact_cancellable(s, &ch, 1, cancel);
        if (!ok) return std::unexpected(ok.error());
        if (!*ok) return std::string{};
        line.push_back(static_cast<char>(ch));
        if (ch == '\n') return line;
    }
    return std::unexpected("WS HTTP header line too long");
}

bool write_masked_ws_frame(NativeSocket s, uint8_t opcode, std::span<const uint8_t> payload) {
    std::vector<uint8_t> frame;
    frame.reserve(payload.size() + 14);
    frame.push_back(static_cast<uint8_t>(0x80 | (opcode & 0x0F)));
    if (payload.size() < 126) {
        frame.push_back(static_cast<uint8_t>(0x80 | payload.size()));
    } else if (payload.size() <= 0xFFFF) {
        frame.push_back(static_cast<uint8_t>(0x80 | 126));
        frame.push_back(static_cast<uint8_t>((payload.size() >> 8) & 0xFF));
        frame.push_back(static_cast<uint8_t>(payload.size() & 0xFF));
    } else {
        frame.push_back(static_cast<uint8_t>(0x80 | 127));
        const uint64_t len64 = payload.size();
        for (int i = 7; i >= 0; --i) {
            frame.push_back(static_cast<uint8_t>((len64 >> (i * 8)) & 0xFF));
        }
    }
    static constexpr std::array<uint8_t, 4> kMask = {0x37, 0xFA, 0x21, 0x3D};
    frame.insert(frame.end(), kMask.begin(), kMask.end());
    for (size_t i = 0; i < payload.size(); ++i) {
        frame.push_back(static_cast<uint8_t>(payload[i] ^ kMask[i % 4]));
    }
    return send_all(s, frame.data(), frame.size());
}

std::string_view extract_url_host_sv(std::string_view url, bool& is_https, bool& is_http) noexcept {
    is_https = false;
    is_http = false;
    std::string_view sv = domain::trim_sv(url);
    if (domain::istarts_with(sv, "https://")) {
        is_https = true;
        sv.remove_prefix(8);
    } else if (domain::istarts_with(sv, "http://")) {
        is_http = true;
        sv.remove_prefix(7);
    } else {
        return {};
    }
    const auto slash = sv.find_first_of("/?#");
    std::string_view authority = (slash == std::string_view::npos) ? sv : sv.substr(0, slash);
    if (const auto at = authority.rfind('@'); at != std::string_view::npos) {
        authority = authority.substr(at + 1);
    }
    if (authority.empty()) return {};
    if (authority.front() == '[') {
        const auto rb = authority.find(']');
        if (rb == std::string_view::npos) return {};
        return authority.substr(1, rb - 1);
    }
    if (const auto colon = authority.rfind(':'); colon != std::string_view::npos) {
        return authority.substr(0, colon);
    }
    return authority;
}

bool is_private_lan_host_sv(std::string_view host) noexcept {
    if (host.empty()) return false;
    if (domain::iequals(host, "localhost") || host == "::1") return true;
    if (domain::iends_with(host, ".local") ||
        domain::iends_with(host, ".lan") ||
        domain::iends_with(host, ".ts.net") ||
        domain::iends_with(host, ".internal") ||
        domain::iends_with(host, ".home.arpa")) {
        return true;
    }
    std::array<uint8_t, 4> ip{};
    if (domain::parse_ipv4(host, ip)) {
        if (ip[0] == 127) return true;                                  // 127.0.0.0/8
        if (ip[0] == 10) return true;                                   // 10.0.0.0/8
        if (ip[0] == 172 && ip[1] >= 16 && ip[1] <= 31) return true;    // 172.16.0.0/12
        if (ip[0] == 192 && ip[1] == 168) return true;                  // 192.168.0.0/16
        if (ip[0] == 100 && ip[1] >= 64 && ip[1] <= 127) return true;   // 100.64.0.0/10 (Tailscale CGNAT)
    }
    return false;
}

} // namespace

std::wstring utf8_to_wide(std::string_view utf8) {
#ifdef _WIN32
    return cbase::utf8_to_wide(utf8);
#else
    std::wstring out;
    out.reserve(utf8.size());
    size_t i = 0;
    while (i < utf8.size()) {
        const auto b0 = static_cast<unsigned char>(utf8[i]);
        uint32_t cp = b0;
        if (b0 < 0x80) {
            i += 1;
        } else if ((b0 & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            cp = ((b0 & 0x1F) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3F);
            i += 2;
        } else if ((b0 & 0xF0) == 0xE0 && i + 2 < utf8.size()) {
            cp = ((b0 & 0x0F) << 12) |
                 ((static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(utf8[i + 2]) & 0x3F);
            i += 3;
        } else if ((b0 & 0xF8) == 0xF0 && i + 3 < utf8.size()) {
            cp = ((b0 & 0x07) << 18) |
                 ((static_cast<unsigned char>(utf8[i + 1]) & 0x3F) << 12) |
                 ((static_cast<unsigned char>(utf8[i + 2]) & 0x3F) << 6) |
                 (static_cast<unsigned char>(utf8[i + 3]) & 0x3F);
            i += 4;
        } else {
            i += 1;
        }
        out.push_back(static_cast<wchar_t>(cp));
    }
    return out;
#endif
}

std::string wide_to_utf8(std::wstring_view wide) {
#ifdef _WIN32
    return cbase::wide_to_utf8(wide);
#else
    std::string out;
    out.reserve(wide.size());
    for (wchar_t wc : wide) {
        const auto cp = static_cast<uint32_t>(wc);
        if (cp < 0x80) {
            out.push_back(static_cast<char>(cp));
        } else if (cp < 0x800) {
            out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else if (cp < 0x10000) {
            out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        } else {
            out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
        }
    }
    return out;
#endif
}

std::string base64_encode(std::span<const uint8_t> bytes) {
    return cbase::base64_encode(bytes);
}

std::optional<std::vector<uint8_t>> base64_decode(std::string_view input) {
    return cbase::base64_decode(input);
}

std::string make_basic_auth_header(std::string_view username, std::string_view password) {
    std::string combined;
    combined.reserve(username.size() + 1 + password.size());
    combined.append(username);
    combined.push_back(':');
    combined.append(password);
    const auto span = std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(combined.data()), combined.size());
    return "Basic " + base64_encode(span);
}

bool is_https_or_private_lan_url(std::string_view url) noexcept {
    bool is_https = false;
    bool is_http = false;
    const std::string_view host = extract_url_host_sv(url, is_https, is_http);
    if (host.empty()) return false;
    if (is_https) return true;
    if (is_http) return is_private_lan_host_sv(host);
    return false;
}

bool is_domestic_or_private_host(std::string_view url) noexcept {
    bool is_https = false;
    bool is_http = false;
    const std::string_view host = extract_url_host_sv(url, is_https, is_http);
    if (host.empty()) return false;
    if (is_private_lan_host_sv(host)) return true;
    return domain::iends_with(host, ".cn") ||
           domain::iequals(host, "jianguoyun.com") ||
           domain::iends_with(host, ".jianguoyun.com") ||
           domain::iends_with(host, ".aliyuncs.com") ||
           domain::iends_with(host, ".myqcloud.com");
}

std::expected<std::array<uint8_t, 32>, std::string> sha256_bytes(std::span<const uint8_t> data) {
    return cbase::sha256_bytes(data);
}

std::expected<std::string, std::string> sha256_hex(std::span<const uint8_t> data) {
    return cbase::sha256_hex(data);
}

std::expected<std::string, std::string> sha256_hex(std::string_view text) {
    return cbase::sha256_hex(text);
}

std::expected<std::string, std::string> compute_file_sha256(const std::filesystem::path& path) {
    return cbase::sha256_file_hex(path);
}

std::optional<std::string> HttpResponse::get_header(std::string_view name) const {
    for (const auto& [k, v] : headers) {
        if (domain::iequals(k, name)) return v;
    }
    return std::nullopt;
}

std::expected<HttpResponse, HttpError> http_request(const HttpRequest& req) {
#ifdef _WIN32
    auto prep = open_and_send_winhttp(req);
    if (!prep) return std::unexpected(prep.error());

    HttpResponse resp;
    DWORD status = 0;
    DWORD status_sz = sizeof(status);
    WinHttpQueryHeaders(prep->request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
    resp.status_code = static_cast<uint16_t>(status);
    resp.headers = read_response_headers(prep->request.h);

    std::array<char, 32 * 1024> buf{};
    while (true) {
        DWORD avail = 0;
        if (!WinHttpQueryDataAvailable(prep->request.h, &avail)) {
            const DWORD err = GetLastError();
            return std::unexpected(HttpError{"WinHttpQueryDataAvailable failed", is_winhttp_tls_error(err), err});
        }
        if (avail == 0) break;
        const DWORD to_read = static_cast<DWORD>(std::min<size_t>(avail, buf.size()));
        DWORD read_n = 0;
        if (!WinHttpReadData(prep->request.h, buf.data(), to_read, &read_n)) {
            const DWORD err = GetLastError();
            return std::unexpected(HttpError{"WinHttpReadData failed", is_winhttp_tls_error(err), err});
        }
        if (read_n == 0) break;
        if (resp.body.size() + read_n > req.max_response_bytes) {
            return std::unexpected(HttpError{"HTTP response exceeded size limit", false, 0});
        }
        resp.body.append(buf.data(), read_n);
    }

    return resp;
#else
    if (req.https_only && !domain::istarts_with(domain::trim_sv(req.url), "https://")) {
        return std::unexpected(HttpError{std::format("HTTPS required for URL: {}", req.url), false, 0});
    }
    auto res = cbase::http_send(to_cbase_http_request(req));
    if (!res) {
        const bool is_tls = domain::icontains(res.error(), "tls") ||
                            domain::icontains(res.error(), "ssl") ||
                            domain::icontains(res.error(), "cert");
        return std::unexpected(HttpError{res.error(), is_tls, 0});
    }
    HttpResponse out;
    out.status_code = res->status_code;
    out.body = std::move(res->body);
    out.headers.reserve(res->headers.size() + (res->etag.empty() ? 0U : 1U));
    bool has_etag = false;
    for (const auto& h : res->headers) {
        if (domain::iequals(h.name, "etag")) has_etag = true;
        out.headers.emplace_back(h.name, h.value);
    }
    if (!has_etag && !res->etag.empty()) {
        out.headers.emplace_back("ETag", res->etag);
    }
    return out;
#endif
}

std::expected<HttpDownloadResult, HttpError> http_download_file(
    const HttpRequest& req,
    const std::filesystem::path& dest_path,
    const std::atomic<bool>& cancel,
    const std::function<void(uint64_t downloaded, uint64_t total)>& on_progress,
    uint64_t size_hint) {
#ifdef _WIN32
    auto prep = open_and_send_winhttp(req);
    if (!prep) return std::unexpected(prep.error());

    DWORD status = 0;
    DWORD status_sz = sizeof(status);
    WinHttpQueryHeaders(prep->request.h, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                        WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_sz, WINHTTP_NO_HEADER_INDEX);
    if (status < 200 || status >= 300) {
        return std::unexpected(HttpError{std::format("Download server returned HTTP {}", status), false, 0});
    }

    uint64_t total = size_hint;
    const auto headers = read_response_headers(prep->request.h);
    for (const auto& [k, v] : headers) {
        if (domain::iequals(k, "Content-Length")) {
            try {
                total = std::stoull(v);
            } catch (...) {
            }
            break;
        }
    }

    std::ofstream ofs(dest_path, std::ios::binary | std::ios::trunc);
    if (!ofs) {
        return std::unexpected(HttpError{"Cannot create destination file", false, 0});
    }

    cbase::Sha256Hasher hasher;

    std::array<char, 64 * 1024> buf{};
    uint64_t downloaded = 0;
    uint64_t last_reported = 0;

    while (true) {
        if (cancel.load(std::memory_order_relaxed)) {
            ofs.close();
            std::error_code ec;
            std::filesystem::remove(dest_path, ec);
            return std::unexpected(HttpError{"Download canceled", false, 0});
        }
        DWORD read_n = 0;
        if (!WinHttpReadData(prep->request.h, buf.data(), static_cast<DWORD>(buf.size()), &read_n)) {
            const DWORD err = GetLastError();
            return std::unexpected(HttpError{std::format("Download interrupted ({})", err),
                                             is_winhttp_tls_error(err), err});
        }
        if (read_n == 0) break;
        ofs.write(buf.data(), static_cast<std::streamsize>(read_n));
        if (!ofs) {
            return std::unexpected(HttpError{"Disk write error", false, 0});
        }
        hasher.update(std::span<const uint8_t>(
            reinterpret_cast<const uint8_t*>(buf.data()), static_cast<size_t>(read_n)));
        downloaded += read_n;
        if (on_progress && (downloaded - last_reported >= 128 * 1024 || downloaded == total)) {
            last_reported = downloaded;
            on_progress(downloaded, std::max(total, downloaded));
        }
    }
    ofs.flush();
    if (!ofs) {
        return std::unexpected(HttpError{"Disk flush error", false, 0});
    }

    if (on_progress) {
        on_progress(downloaded, std::max(total, downloaded));
    }
    return HttpDownloadResult{
        static_cast<uint16_t>(status),
        downloaded,
        hasher.finish_hex(),
    };
#else
    (void)size_hint;
    if (req.https_only && !domain::istarts_with(domain::trim_sv(req.url), "https://")) {
        return std::unexpected(HttpError{std::format("HTTPS required for URL: {}", req.url), false, 0});
    }
    auto res = cbase::http_download_to_file(to_cbase_http_request(req), dest_path, on_progress, &cancel);
    if (!res) {
        const bool is_tls = domain::icontains(res.error(), "tls") ||
                            domain::icontains(res.error(), "ssl") ||
                            domain::icontains(res.error(), "cert");
        return std::unexpected(HttpError{res.error(), is_tls, 0});
    }
    if (res->status_code < 200 || res->status_code >= 300) {
        return std::unexpected(HttpError{std::format("Download server returned HTTP {}", res->status_code), false, 0});
    }
    return HttpDownloadResult{
        res->status_code,
        res->bytes_written,
        std::move(res->sha256_hex),
    };
#endif
}

std::expected<void, std::string> stream_ws_text_frames(
    const WsStreamConfig& cfg,
    const std::atomic<bool>& cancel,
    const std::function<void(std::string_view)>& on_message) {
    ensure_socket_subsystem();

    std::string_view raw_sv = domain::trim_sv(cfg.controller_addr);
    for (std::string_view pfx : {"http://", "https://", "ws://", "wss://"}) {
        if (domain::istarts_with(raw_sv, pfx)) {
            raw_sv.remove_prefix(pfx.size());
            break;
        }
    }
    if (const auto slash = raw_sv.find('/'); slash != std::string_view::npos) {
        raw_sv = raw_sv.substr(0, slash);
    }
    const auto colon = raw_sv.rfind(':');
    if (colon == std::string_view::npos) {
        return std::unexpected(std::format("Invalid WebSocket controller address: {}", cfg.controller_addr));
    }
    std::string host(raw_sv.substr(0, colon));
    const std::string port_str(raw_sv.substr(colon + 1));
    if (domain::iequals(host, "localhost")) host = "127.0.0.1";
    if (host != "127.0.0.1" && host != "::1" && host != "[::1]") {
        return std::unexpected(std::format("Refused non-loopback WebSocket address: {}", host));
    }
    if (host == "[::1]") host = "::1";

    addrinfo hints{};
    hints.ai_family = (host == "::1") ? AF_INET6 : AF_INET;
    hints.ai_socktype = SOCK_STREAM;
    hints.ai_protocol = IPPROTO_TCP;
    addrinfo* res = nullptr;
    if (getaddrinfo(host.c_str(), port_str.c_str(), &hints, &res) != 0 || !res) {
        return std::unexpected(std::format("Cannot resolve WebSocket controller address: {}", cfg.controller_addr));
    }

    SocketGuard sock(::socket(res->ai_family, res->ai_socktype, res->ai_protocol));
    if (sock.s == kInvalidSocket) {
        freeaddrinfo(res);
        return std::unexpected("Failed to create WebSocket socket");
    }

    set_socket_send_timeout_ms(sock.s, 3000);

    if (::connect(sock.s, res->ai_addr, static_cast<int>(res->ai_addrlen)) != 0) {
        const int err = last_socket_error();
        freeaddrinfo(res);
        return std::unexpected(std::format("WS connect failed ({})", err));
    }
    freeaddrinfo(res);

    const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    const uint64_t seed[2] = {static_cast<uint64_t>(now_ns), current_pid_u64()};
    std::string ws_key = "dGhlIHNhbXBsZSBub25jZQ==";
    if (auto dig = sha256_bytes(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(seed), sizeof(seed)))) {
        ws_key = base64_encode(std::span<const uint8_t>(dig->data(), 16));
    }

    std::string handshake = std::format(
        "GET {} HTTP/1.1\r\n"
        "Host: {}:{}\r\n"
        "Upgrade: websocket\r\n"
        "Connection: Upgrade\r\n"
        "Sec-WebSocket-Key: {}\r\n"
        "Sec-WebSocket-Version: 13\r\n",
        cfg.path_and_query, host, port_str, ws_key);
    if (!cfg.secret.empty()) {
        handshake += std::format("Authorization: Bearer {}\r\n", cfg.secret);
    }
    handshake += "\r\n";

    if (!send_all(sock.s, reinterpret_cast<const uint8_t*>(handshake.data()), handshake.size())) {
        return std::unexpected("WS handshake write failed");
    }

    auto status_line = recv_line_cancellable(sock.s, cancel);
    if (!status_line) return std::unexpected(status_line.error());
    if (cancel.load(std::memory_order_relaxed)) return {};
    if (status_line->empty()) return std::unexpected("WS closed before HTTP 101 response");
    if (status_line->find(" 101 ") == std::string::npos) {
        return std::unexpected(std::format("WS upgrade rejected: {}", domain::trim_sv(*status_line)));
    }
    while (!cancel.load(std::memory_order_relaxed)) {
        auto hline = recv_line_cancellable(sock.s, cancel);
        if (!hline) return std::unexpected(hline.error());
        if (hline->empty() || *hline == "\r\n" || *hline == "\n") break;
    }

    constexpr uint8_t kOpText = 0x1;
    constexpr uint8_t kOpClose = 0x8;
    constexpr uint8_t kOpPing = 0x9;
    constexpr uint8_t kOpPong = 0xA;
    constexpr size_t kMaxFrameBytes = 8 * 1024 * 1024;

    std::string frag_buf;
    while (!cancel.load(std::memory_order_relaxed)) {
        uint8_t head[2]{};
        auto ok = recv_exact_cancellable(sock.s, head, 2, cancel);
        if (!ok) return std::unexpected(ok.error());
        if (!*ok) break;

        const bool fin = (head[0] & 0x80) != 0;
        const uint8_t opcode = head[0] & 0x0F;
        const bool masked = (head[1] & 0x80) != 0;
        const uint8_t len_code = head[1] & 0x7F;

        uint64_t payload_len = len_code;
        if (len_code == 126) {
            uint8_t ext[2]{};
            auto eok = recv_exact_cancellable(sock.s, ext, 2, cancel);
            if (!eok) return std::unexpected(eok.error());
            if (!*eok) break;
            payload_len = (static_cast<uint64_t>(ext[0]) << 8) | ext[1];
        } else if (len_code == 127) {
            uint8_t ext[8]{};
            auto eok = recv_exact_cancellable(sock.s, ext, 8, cancel);
            if (!eok) return std::unexpected(eok.error());
            if (!*eok) break;
            payload_len = 0;
            for (int i = 0; i < 8; ++i) {
                payload_len = (payload_len << 8) | ext[i];
            }
        }
        if (payload_len > kMaxFrameBytes) {
            return std::unexpected("WS frame exceeds safety limit");
        }

        uint8_t mask[4]{};
        if (masked) {
            auto mok = recv_exact_cancellable(sock.s, mask, 4, cancel);
            if (!mok) return std::unexpected(mok.error());
            if (!*mok) break;
        }

        std::vector<uint8_t> payload(static_cast<size_t>(payload_len));
        if (payload_len > 0) {
            auto pok = recv_exact_cancellable(sock.s, payload.data(), payload.size(), cancel);
            if (!pok) return std::unexpected(pok.error());
            if (!*pok) break;
            if (masked) {
                for (size_t i = 0; i < payload.size(); ++i) {
                    payload[i] ^= mask[i % 4];
                }
            }
        }

        if (opcode == kOpText || opcode == 0x0) {
            frag_buf.append(reinterpret_cast<const char*>(payload.data()), payload.size());
            if (fin) {
                if (on_message) on_message(frag_buf);
                frag_buf.clear();
            }
        } else if (opcode == kOpPing) {
            write_masked_ws_frame(sock.s, kOpPong, payload);
        } else if (opcode == kOpClose) {
            write_masked_ws_frame(sock.s, kOpClose, {});
            break;
        }
    }
    return {};
}

} // namespace cclash::infra
