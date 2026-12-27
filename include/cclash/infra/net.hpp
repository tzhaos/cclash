#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cclash::infra {

// SHA-256 via Windows BCrypt (bcrypt.lib)
[[nodiscard]] std::expected<std::array<uint8_t, 32>, std::string> sha256_bytes(
    std::span<const uint8_t> data);
[[nodiscard]] std::expected<std::string, std::string> sha256_hex(std::span<const uint8_t> data);
[[nodiscard]] std::expected<std::string, std::string> sha256_hex(std::string_view text);
[[nodiscard]] std::expected<std::string, std::string> compute_file_sha256(
    const std::filesystem::path& path);

enum class HttpProxyKind : uint8_t {
    BypassProxy = 0,
    NamedProxy = 1,
    SystemDefault = 2,
};

struct HttpRequest {
    std::string method = "GET";
    std::string url;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    HttpProxyKind proxy_kind = HttpProxyKind::SystemDefault;
    std::string proxy_host_port; // e.g. "127.0.0.1:7897" when proxy_kind == NamedProxy
    uint32_t timeout_ms = 10000;
    uint32_t max_redirects = 5;
    size_t max_response_bytes = 16 * 1024 * 1024;
    bool https_only = false;
};

struct HttpResponse {
    uint16_t status_code = 0;
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    bool is_tls_error = false;

    [[nodiscard]] std::optional<std::string> get_header(std::string_view name) const;
};

struct HttpError {
    std::string message;
    bool is_tls_error = false;
    uint32_t win32_error = 0;
};

[[nodiscard]] std::expected<HttpResponse, HttpError> http_request(const HttpRequest& req);

struct HttpDownloadResult {
    uint16_t status_code = 0;
    uint64_t bytes_written = 0;
    std::string sha256_hex;
};

[[nodiscard]] std::expected<HttpDownloadResult, HttpError> http_download_file(
    const HttpRequest& req,
    const std::filesystem::path& dest_path,
    const std::atomic<bool>& cancel,
    const std::function<void(uint64_t downloaded, uint64_t total)>& on_progress = nullptr,
    uint64_t size_hint = 0);

// RFC 6455 loopback WebSocket client via Winsock2 (ws2_32.lib)
struct WsStreamConfig {
    std::string controller_addr;
    std::string path_and_query;
    std::string secret;
};

[[nodiscard]] std::expected<void, std::string> stream_ws_text_frames(
    const WsStreamConfig& cfg,
    const std::atomic<bool>& cancel,
    const std::function<void(std::string_view)>& on_message);

// UTF-8 / UTF-16 helpers (implemented with Win32 MultiByteToWideChar in src/infra/net.cpp)
[[nodiscard]] std::wstring utf8_to_wide(std::string_view utf8);
[[nodiscard]] std::string wide_to_utf8(std::wstring_view wide);

// Base64 & HTTP auth/URL security helpers (used by DPAPI, WebDAV, and WS)
[[nodiscard]] std::string base64_encode(std::span<const uint8_t> bytes);
[[nodiscard]] std::optional<std::vector<uint8_t>> base64_decode(std::string_view input);
[[nodiscard]] std::string make_basic_auth_header(std::string_view username, std::string_view password);
[[nodiscard]] bool is_https_or_private_lan_url(std::string_view url) noexcept;
[[nodiscard]] bool is_domestic_or_private_host(std::string_view url) noexcept;

} // namespace cclash::infra
