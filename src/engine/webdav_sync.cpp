#include "cclash/engine/webdav_sync.hpp"

#include <chrono>
#include <format>
#include <vector>

#include "caffe/install.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/win_os.hpp"

namespace cclash::engine {

namespace {

constexpr std::string_view kSyncBundleName = "cclash-sync-v1.zip";
constexpr std::string_view kSyncMetaName = "cclash-sync-meta.json";
constexpr uint32_t kWebDavTimeoutMs = 15000;

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string normalize_webdav_base_url(std::string_view raw) {
    std::string out = domain::trim_copy(raw);
    while (!out.empty() && out.back() == '/') {
        out.pop_back();
    }
    out.push_back('/');
    return out;
}

std::expected<infra::HttpResponse, std::string> send_webdav_request(
    std::string_view method,
    std::string_view full_url,
    std::string_view username,
    std::string_view plaintext_password,
    std::string_view body,
    std::string_view content_type,
    std::optional<std::string_view> depth_header,
    std::optional<uint16_t> local_proxy_port) {
    if (!infra::is_https_or_private_lan_url(full_url)) {
        return std::unexpected(
            "Refused plaintext http:// WebDAV URL on public network (HTTPS required outside private LAN)");
    }

    const std::string auth = infra::make_basic_auth_header(username, plaintext_password);

    auto attempt = [&](infra::HttpProxyKind kind, std::string proxy_hp) {
        infra::HttpRequest req;
        req.method = std::string(method);
        req.url = std::string(full_url);
        req.body = std::string(body);
        req.proxy_kind = kind;
        req.proxy_host_port = std::move(proxy_hp);
        req.timeout_ms = kWebDavTimeoutMs;
        req.max_redirects = 3;
        req.max_response_bytes = 32 * 1024 * 1024;
        req.headers.emplace_back("Authorization", auth);
        req.headers.emplace_back("User-Agent", "cclash-webdav/1.0");
        if (!content_type.empty()) {
            req.headers.emplace_back("Content-Type", std::string(content_type));
        }
        if (depth_header) {
            req.headers.emplace_back("Depth", std::string(*depth_header));
        }
        return infra::http_request(req);
    };

    const bool domestic_or_lan = infra::is_domestic_or_private_host(full_url);
    const bool has_proxy = local_proxy_port && *local_proxy_port > 0;

    if (domestic_or_lan || !has_proxy) {
        auto r1 = attempt(infra::HttpProxyKind::BypassProxy, {});
        if (r1) return *r1;
        if (has_proxy && !domain::icontains(full_url, "127.0.0.1") && !domain::icontains(full_url, "localhost")) {
            auto r2 = attempt(infra::HttpProxyKind::NamedProxy, std::format("127.0.0.1:{}", *local_proxy_port));
            if (r2) return *r2;
        }
        return std::unexpected(std::format("WebDAV {} failed: {}", method, r1.error().message));
    }

    auto r1 = attempt(infra::HttpProxyKind::NamedProxy, std::format("127.0.0.1:{}", *local_proxy_port));
    if (r1) return *r1;
    auto r2 = attempt(infra::HttpProxyKind::BypassProxy, {});
    if (r2) return *r2;
    return std::unexpected(std::format("WebDAV {} failed: {}", method, r2.error().message));
}

infra::json::Value meta_to_json(const WebDavRemoteMeta& meta) {
    return infra::json::Value::object({
        {"updated_at_unix", meta.updated_at_unix},
        {"bundle_sha256", meta.bundle_sha256},
        {"device_name", meta.device_name},
        {"profile_count", static_cast<uint64_t>(meta.profile_count)},
    });
}

std::expected<WebDavRemoteMeta, std::string> meta_from_json_str(std::string_view raw) {
    auto parsed = infra::json::parse(raw);
    if (!parsed || !parsed->is_object()) {
        return std::unexpected("Invalid WebDAV metadata JSON");
    }
    WebDavRemoteMeta meta;
    meta.updated_at_unix = parsed->at_or_null("updated_at_unix").as_i64(0);
    meta.bundle_sha256 = parsed->at_or_null("bundle_sha256").as_string();
    meta.device_name = parsed->at_or_null("device_name").as_string();
    meta.profile_count = static_cast<uint32_t>(parsed->at_or_null("profile_count").as_u64(0));
    if (meta.bundle_sha256.size() != 64) {
        return std::unexpected("WebDAV metadata missing valid SHA-256 digest");
    }
    return meta;
}

std::expected<std::string, std::string> decrypt_webdav_password(const domain::WebDavConfig& cfg) {
    if (domain::trim_sv(cfg.password_dpapi).empty()) {
        return std::string{};
    }
    return infra::dpapi_unprotect_from_base64(cfg.password_dpapi);
}

} // namespace

std::expected<void, std::string> webdav_test_connection(
    const domain::WebDavConfig& cfg,
    std::string_view plaintext_password,
    std::optional<uint16_t> local_proxy_port) {
    if (domain::trim_sv(cfg.url).empty()) {
        return std::unexpected("WebDAV URL must not be empty");
    }
    const std::string base = normalize_webdav_base_url(cfg.url);
    auto resp = send_webdav_request(
        "PROPFIND", base, cfg.username, plaintext_password, {}, {}, "0", local_proxy_port);
    if (!resp) return std::unexpected(resp.error());

    if (resp->status_code == 200 || resp->status_code == 207 || resp->status_code == 204) {
        return {};
    }
    if (resp->status_code == 401 || resp->status_code == 403) {
        return std::unexpected(std::format("WebDAV authentication failed (HTTP {})", resp->status_code));
    }
    if (resp->status_code == 404) {
        auto mk = send_webdav_request(
            "MKCOL", base, cfg.username, plaintext_password, {}, {}, std::nullopt, local_proxy_port);
        if (!mk) return std::unexpected(mk.error());
        if (mk->status_code == 201 || mk->status_code == 200 || mk->status_code == 204 || mk->status_code == 405) {
            return {};
        }
        return std::unexpected(std::format("WebDAV MKCOL returned HTTP {}", mk->status_code));
    }
    return std::unexpected(std::format("WebDAV PROPFIND returned HTTP {}", resp->status_code));
}

std::expected<WebDavRemoteMeta, std::string> webdav_push(
    const std::filesystem::path& data_dir,
    const domain::ClashSettings& settings,
    std::optional<uint16_t> local_proxy_port) {
    if (domain::trim_sv(settings.webdav.url).empty()) {
        return std::unexpected("WebDAV URL is not configured");
    }
    auto password = decrypt_webdav_password(settings.webdav);
    if (!password) return std::unexpected(password.error());

    const std::string base = normalize_webdav_base_url(settings.webdav.url);

    // 1. Assemble portable archive in memory (ZERO credentials, ZERO machine-local fields)
    uint32_t profile_count = 0;
    auto zip_bytes = build_portable_sync_zip_bytes(data_dir, settings, &profile_count);
    if (!zip_bytes) return std::unexpected(zip_bytes.error());

    auto sha = infra::sha256_hex(*zip_bytes);
    if (!sha) return std::unexpected(sha.error());

    // 2. Ensure remote collection exists (MKCOL tolerates 201 / 405 / 200 / 204)
    auto mk = send_webdav_request(
        "MKCOL", base, settings.webdav.username, *password, {}, {}, std::nullopt, local_proxy_port);
    if (!mk) return std::unexpected(mk.error());
    if (mk->status_code == 401 || mk->status_code == 403) {
        return std::unexpected(std::format("WebDAV authentication failed (HTTP {})", mk->status_code));
    }

    // 3. Upload ZIP bundle first, then metadata JSON (atomic-commit ordering)
    const std::string zip_body(reinterpret_cast<const char*>(zip_bytes->data()), zip_bytes->size());
    auto put_zip = send_webdav_request(
        "PUT",
        base + std::string(kSyncBundleName),
        settings.webdav.username,
        *password,
        zip_body,
        "application/zip",
        std::nullopt,
        local_proxy_port);
    if (!put_zip) return std::unexpected(put_zip.error());
    if (put_zip->status_code < 200 || put_zip->status_code >= 300) {
        return std::unexpected(std::format("WebDAV PUT bundle failed (HTTP {})", put_zip->status_code));
    }

    WebDavRemoteMeta meta;
    meta.updated_at_unix = current_unix_secs();
    meta.bundle_sha256 = std::move(*sha);
    meta.device_name = infra::current_computer_name();
    meta.profile_count = profile_count;

    const std::string meta_body = meta_to_json(meta).dump(2);
    auto put_meta = send_webdav_request(
        "PUT",
        base + std::string(kSyncMetaName),
        settings.webdav.username,
        *password,
        meta_body,
        "application/json",
        std::nullopt,
        local_proxy_port);
    if (!put_meta) return std::unexpected(put_meta.error());
    if (put_meta->status_code < 200 || put_meta->status_code >= 300) {
        return std::unexpected(std::format("WebDAV PUT metadata failed (HTTP {})", put_meta->status_code));
    }

    (void)record_sync_snapshot(
        data_dir,
        meta.device_name,
        true,
        settings,
        profile_count,
        *zip_bytes,
        settings.localize_terms);

    return meta;
}

std::expected<std::optional<WebDavRemoteMeta>, std::string> webdav_peek_remote_meta(
    const domain::WebDavConfig& cfg,
    std::optional<uint16_t> local_proxy_port) {
    if (domain::trim_sv(cfg.url).empty()) {
        return std::unexpected("WebDAV URL is not configured");
    }
    auto password = decrypt_webdav_password(cfg);
    if (!password) return std::unexpected(password.error());

    const std::string base = normalize_webdav_base_url(cfg.url);
    auto resp = send_webdav_request(
        "GET",
        base + std::string(kSyncMetaName),
        cfg.username,
        *password,
        {},
        {},
        std::nullopt,
        local_proxy_port);
    if (!resp) return std::unexpected(resp.error());
    if (resp->status_code == 404) return std::nullopt;
    if (resp->status_code < 200 || resp->status_code >= 300) {
        return std::unexpected(std::format("WebDAV GET metadata returned HTTP {}", resp->status_code));
    }
    auto meta = meta_from_json_str(resp->body);
    if (!meta) return std::unexpected(meta.error());
    return std::optional<WebDavRemoteMeta>(std::move(*meta));
}

std::expected<WebDavPullResult, std::string> webdav_pull(
    const std::filesystem::path& data_dir,
    const domain::ClashSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe,
    std::optional<uint16_t> local_proxy_port) {
    if (domain::trim_sv(current_local_settings.webdav.url).empty()) {
        return std::unexpected("WebDAV URL is not configured");
    }
    auto password = decrypt_webdav_password(current_local_settings.webdav);
    if (!password) return std::unexpected(password.error());

    const std::string base = normalize_webdav_base_url(current_local_settings.webdav.url);

    // 1. Download metadata JSON
    auto meta_resp = send_webdav_request(
        "GET",
        base + std::string(kSyncMetaName),
        current_local_settings.webdav.username,
        *password,
        {},
        {},
        std::nullopt,
        local_proxy_port);
    if (!meta_resp) return std::unexpected(meta_resp.error());
    if (meta_resp->status_code < 200 || meta_resp->status_code >= 300) {
        return std::unexpected(std::format("WebDAV GET metadata returned HTTP {}", meta_resp->status_code));
    }
    auto meta = meta_from_json_str(meta_resp->body);
    if (!meta) return std::unexpected(meta.error());

    // 2. Download sync ZIP bundle into memory & verify SHA-256 BEFORE touching any local file
    auto zip_resp = send_webdav_request(
        "GET",
        base + std::string(kSyncBundleName),
        current_local_settings.webdav.username,
        *password,
        {},
        {},
        std::nullopt,
        local_proxy_port);
    if (!zip_resp) return std::unexpected(zip_resp.error());
    if (zip_resp->status_code < 200 || zip_resp->status_code >= 300) {
        return std::unexpected(std::format("WebDAV GET bundle returned HTTP {}", zip_resp->status_code));
    }

    const auto zip_span = std::span<const uint8_t>(
        reinterpret_cast<const uint8_t*>(zip_resp->body.data()), zip_resp->body.size());
    auto actual_sha = infra::sha256_hex(zip_span);
    if (!actual_sha) return std::unexpected(actual_sha.error());
    if (!domain::iequals(*actual_sha, meta->bundle_sha256)) {
        return std::unexpected("WebDAV bundle SHA-256 integrity mismatch (download corrupted or tampered)");
    }

    // 3. Apply archive selectively (honoring sync_profiles, sync_rules, sync_dns, sync_local_settings)
    std::filesystem::path backup_zip;
    auto merged_res = apply_sync_zip_bytes(
        data_dir, zip_span, current_local_settings, core_exe, &backup_zip);
    if (!merged_res) return std::unexpected(merged_res.error());

    domain::ClashSettings merged = std::move(*merged_res);
    merged.webdav.last_synced_unix = meta->updated_at_unix;
    merged.webdav.last_synced_sha256 = meta->bundle_sha256;
    if (auto sv = save_settings(data_dir, merged); !sv) {
        return std::unexpected(sv.error());
    }

    (void)record_sync_snapshot(
        data_dir,
        meta->device_name.empty() ? "WebDAV" : meta->device_name,
        true,
        merged,
        meta->profile_count,
        zip_span,
        merged.localize_terms);

    return WebDavPullResult{std::move(merged), std::move(*meta), std::move(backup_zip)};
}

} // namespace cclash::engine
