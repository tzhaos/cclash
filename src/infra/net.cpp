#include "cclash/infra/net.hpp"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <Windows.h>
#include <bcrypt.h>
#include <winhttp.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstring>
#include <format>
#include <fstream>

#include "caffe/os.hpp"
#include "cclash/domain/text.hpp"

namespace cclash::infra {

namespace {

struct WsaInit {
    WsaInit() {
        WSADATA wsa{};
        WSAStartup(MAKEWORD(2, 2), &wsa);
    }
    ~WsaInit() { WSACleanup(); }
};

void ensure_wsa() {
    static WsaInit instance;
    (void)instance;
}

std::string hex_lower(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(len * 2, '\0');
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0xF];
        out[i * 2 + 1] = kHex[data[i] & 0xF];
    }
    return out;
}

class BcryptSha256 {
public:
    std::expected<void, std::string> init() {
        NTSTATUS st = BCryptOpenAlgorithmProvider(&alg_, BCRYPT_SHA256_ALGORITHM, nullptr, 0);
        if (st < 0) return std::unexpected("BCryptOpenAlgorithmProvider failed");
        DWORD obj_len = 0;
        DWORD cb = 0;
        st = BCryptGetProperty(alg_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&obj_len), sizeof(obj_len), &cb, 0);
        if (st < 0) return std::unexpected("BCryptGetProperty(OBJECT_LENGTH) failed");
        obj_buf_.resize(obj_len);
        st = BCryptCreateHash(alg_, &hash_, obj_buf_.data(), static_cast<ULONG>(obj_buf_.size()), nullptr, 0, 0);
        if (st < 0) return std::unexpected("BCryptCreateHash failed");
        return {};
    }

    std::expected<void, std::string> update(const uint8_t* data, size_t len) {
        if (len == 0) return {};
        const NTSTATUS st = BCryptHashData(hash_, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0);
        if (st < 0) return std::unexpected("BCryptHashData failed");
        return {};
    }

    std::expected<std::array<uint8_t, 32>, std::string> finish() {
        std::array<uint8_t, 32> digest{};
        const NTSTATUS st = BCryptFinishHash(hash_, digest.data(), static_cast<ULONG>(digest.size()), 0);
        if (st < 0) return std::unexpected("BCryptFinishHash failed");
        return digest;
    }

    ~BcryptSha256() {
        if (hash_) BCryptDestroyHash(hash_);
        if (alg_) BCryptCloseAlgorithmProvider(alg_, 0);
    }

private:
    BCRYPT_ALG_HANDLE alg_ = nullptr;
    BCRYPT_HASH_HANDLE hash_ = nullptr;
    std::vector<uint8_t> obj_buf_;
};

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

    std::wstring user_agent = L"cclash/0.1.1";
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
        WinHttpAddRequestHeaders(out.request.h, hdr.c_str(), static_cast<DWORD>(hdr.size()),
                                 WINHTTP_ADDREQ_FLAG_ADD | WINHTTP_ADDREQ_FLAG_REPLACE);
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

struct SocketGuard {
    SOCKET s = INVALID_SOCKET;
    SocketGuard() = default;
    explicit SocketGuard(SOCKET sock) : s(sock) {}
    ~SocketGuard() {
        if (s != INVALID_SOCKET) closesocket(s);
    }
    SocketGuard(const SocketGuard&) = delete;
    SocketGuard& operator=(const SocketGuard&) = delete;
};

bool send_all(SOCKET s, const uint8_t* data, size_t len) {
    size_t sent = 0;
    while (sent < len) {
        const int n = send(s, reinterpret_cast<const char*>(data + sent),
                           static_cast<int>(std::min<size_t>(len - sent, 65536)), 0);
        if (n <= 0) return false;
        sent += static_cast<size_t>(n);
    }
    return true;
}

std::expected<bool, std::string> recv_exact_cancellable(
    SOCKET s,
    uint8_t* buf,
    size_t len,
    const std::atomic<bool>& cancel) {
    size_t filled = 0;
    while (filled < len) {
        if (cancel.load(std::memory_order_relaxed)) return false;
        WSAPOLLFD pfd{};
        pfd.fd = s;
        pfd.events = POLLRDNORM;
        const int pr = WSAPoll(&pfd, 1, 200);
        if (pr == 0) continue;
        if (pr < 0) return std::unexpected("WSAPoll failed");
        const int n = recv(s, reinterpret_cast<char*>(buf + filled),
                           static_cast<int>(std::min<size_t>(len - filled, 65536)), 0);
        if (n == 0) return false;
        if (n < 0) {
            const int err = WSAGetLastError();
            if (err == WSAETIMEDOUT || err == WSAEWOULDBLOCK) continue;
            return std::unexpected(std::format("WS recv error: {}", err));
        }
        filled += static_cast<size_t>(n);
    }
    return true;
}

std::expected<std::string, std::string> recv_line_cancellable(
    SOCKET s,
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

bool write_masked_ws_frame(SOCKET s, uint8_t opcode, std::span<const uint8_t> payload) {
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

} // namespace

std::wstring utf8_to_wide(std::string_view utf8) {
    return caffe::utf8_to_wide(utf8);
}

std::string wide_to_utf8(std::wstring_view wide) {
    return caffe::wide_to_utf8(wide);
}

std::string base64_encode(std::span<const uint8_t> bytes) {
    static constexpr char kTable[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    out.reserve(((bytes.size() + 2) / 3) * 4);
    for (size_t i = 0; i < bytes.size(); i += 3) {
        const uint32_t b0 = bytes[i];
        const uint32_t b1 = (i + 1 < bytes.size()) ? bytes[i + 1] : 0;
        const uint32_t b2 = (i + 2 < bytes.size()) ? bytes[i + 2] : 0;
        const uint32_t n = (b0 << 16) | (b1 << 8) | b2;
        out.push_back(kTable[(n >> 18) & 0x3F]);
        out.push_back(kTable[(n >> 12) & 0x3F]);
        out.push_back((i + 1 < bytes.size()) ? kTable[(n >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < bytes.size()) ? kTable[n & 0x3F] : '=');
    }
    return out;
}

std::optional<std::vector<uint8_t>> base64_decode(std::string_view input) {
    static constexpr auto make_table = []() {
        std::array<int8_t, 256> t{};
        t.fill(-1);
        for (int i = 0; i < 26; ++i) {
            t[static_cast<size_t>('A' + i)] = static_cast<int8_t>(i);
            t[static_cast<size_t>('a' + i)] = static_cast<int8_t>(26 + i);
        }
        for (int i = 0; i < 10; ++i) {
            t[static_cast<size_t>('0' + i)] = static_cast<int8_t>(52 + i);
        }
        t[static_cast<size_t>('+')] = 62;
        t[static_cast<size_t>('-')] = 62;
        t[static_cast<size_t>('/')] = 63;
        t[static_cast<size_t>('_')] = 63;
        return t;
    };
    static constexpr auto kDec = make_table();

    std::vector<uint8_t> out;
    out.reserve((input.size() * 3) / 4);
    uint32_t acc = 0;
    int bits = 0;
    for (unsigned char ch : input) {
        if (domain::is_ascii_space(static_cast<char>(ch)) || ch == '=') continue;
        const int8_t v = kDec[ch];
        if (v < 0) return std::nullopt;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<uint8_t>((acc >> bits) & 0xFFU));
        }
    }
    return out;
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

namespace {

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
    BcryptSha256 h;
    if (auto r = h.init(); !r) return std::unexpected(r.error());
    if (auto r = h.update(data.data(), data.size()); !r) return std::unexpected(r.error());
    return h.finish();
}

std::expected<std::string, std::string> sha256_hex(std::span<const uint8_t> data) {
    auto digest = sha256_bytes(data);
    if (!digest) return std::unexpected(digest.error());
    return hex_lower(digest->data(), digest->size());
}

std::expected<std::string, std::string> sha256_hex(std::string_view text) {
    return sha256_hex(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(text.data()), text.size()));
}

std::expected<std::string, std::string> compute_file_sha256(const std::filesystem::path& path) {
    std::ifstream ifs(path, std::ios::binary);
    if (!ifs) {
        return std::unexpected(std::format("Cannot open file for SHA-256: {}", wide_to_utf8(path.wstring())));
    }
    BcryptSha256 h;
    if (auto r = h.init(); !r) return std::unexpected(r.error());
    std::array<char, 64 * 1024> buf{};
    while (ifs) {
        ifs.read(buf.data(), static_cast<std::streamsize>(buf.size()));
        const auto n = ifs.gcount();
        if (n > 0) {
            if (auto r = h.update(reinterpret_cast<const uint8_t*>(buf.data()), static_cast<size_t>(n)); !r) {
                return std::unexpected(r.error());
            }
        }
    }
    auto digest = h.finish();
    if (!digest) return std::unexpected(digest.error());
    return hex_lower(digest->data(), digest->size());
}

std::optional<std::string> HttpResponse::get_header(std::string_view name) const {
    for (const auto& [k, v] : headers) {
        if (domain::iequals(k, name)) return v;
    }
    return std::nullopt;
}

std::expected<HttpResponse, HttpError> http_request(const HttpRequest& req) {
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
}

std::expected<HttpDownloadResult, HttpError> http_download_file(
    const HttpRequest& req,
    const std::filesystem::path& dest_path,
    const std::atomic<bool>& cancel,
    const std::function<void(uint64_t downloaded, uint64_t total)>& on_progress,
    uint64_t size_hint) {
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

    BcryptSha256 hasher;
    if (auto r = hasher.init(); !r) {
        return std::unexpected(HttpError{r.error(), false, 0});
    }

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
        if (auto hr = hasher.update(reinterpret_cast<const uint8_t*>(buf.data()), read_n); !hr) {
            return std::unexpected(HttpError{hr.error(), false, 0});
        }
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

    auto digest = hasher.finish();
    if (!digest) {
        return std::unexpected(HttpError{digest.error(), false, 0});
    }
    if (on_progress) {
        on_progress(downloaded, std::max(total, downloaded));
    }
    return HttpDownloadResult{
        static_cast<uint16_t>(status),
        downloaded,
        hex_lower(digest->data(), digest->size()),
    };
}

std::expected<void, std::string> stream_ws_text_frames(
    const WsStreamConfig& cfg,
    const std::atomic<bool>& cancel,
    const std::function<void(std::string_view)>& on_message) {
    ensure_wsa();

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

    SocketGuard sock(socket(res->ai_family, res->ai_socktype, res->ai_protocol));
    if (sock.s == INVALID_SOCKET) {
        freeaddrinfo(res);
        return std::unexpected("Failed to create WebSocket socket");
    }

    DWORD send_to = 3000;
    setsockopt(sock.s, SOL_SOCKET, SO_SNDTIMEO, reinterpret_cast<const char*>(&send_to), sizeof(send_to));

    if (connect(sock.s, res->ai_addr, static_cast<int>(res->ai_addrlen)) != 0) {
        const int err = WSAGetLastError();
        freeaddrinfo(res);
        return std::unexpected(std::format("WS connect failed (WSA {})", err));
    }
    freeaddrinfo(res);

    const auto now_ns = std::chrono::steady_clock::now().time_since_epoch().count();
    const uint64_t seed[2] = {static_cast<uint64_t>(now_ns), static_cast<uint64_t>(GetCurrentProcessId())};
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
