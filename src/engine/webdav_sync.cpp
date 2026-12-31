#include "cclash/engine/webdav_sync.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <utility>

#include "cbase/crypto.hpp"
#include "cbase/os.hpp"
#include "cbase/zip.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/infra/net.hpp"

namespace cclash::engine {

namespace {

constexpr std::string_view kSyncBundleName = "cclash-sync-v1.zip";
constexpr size_t kMaxBundleBytes = 32 * 1024 * 1024;
using Headers = std::vector<std::pair<std::string, std::string>>;

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string webdav_url(const domain::WebDavConfig& cfg, std::string_view file = {}) {
    auto base = domain::trim_sv(cfg.url);
    while (base.ends_with('/')) base.remove_suffix(1);
    return std::format("{}/{}", base, file);
}

bool strong_etag(std::string_view tag) {
    if (tag.size() < 2 || tag.front() != '"' || tag.back() != '"') return false;
    return std::ranges::all_of(tag.substr(1, tag.size() - 2), [](unsigned char c) {
        return c == 0x21 || (c >= 0x23 && c <= 0x7e);
    });
}

std::expected<infra::HttpResponse, std::string> send_webdav_request(
    std::string_view method, std::string url, const domain::WebDavConfig& cfg,
    std::string_view password, std::optional<uint16_t> local_proxy_port,
    Headers headers = {}, std::string body = {}) {
    if (!infra::is_https_or_private_lan_url(url)) {
        return std::unexpected("Public WebDAV endpoints require HTTPS");
    }
    infra::HttpRequest req;
    req.method = method;
    req.url = std::move(url);
    req.body = std::move(body);
    req.proxy_kind = infra::HttpProxyKind::BypassProxy;
    if (local_proxy_port && *local_proxy_port && !infra::is_domestic_or_private_host(req.url)) {
        req.proxy_kind = infra::HttpProxyKind::NamedProxy;
        req.proxy_host_port = std::format("127.0.0.1:{}", *local_proxy_port);
    }
    req.timeout_ms = 15000;
    req.max_redirects = 0;
    req.max_response_bytes = kMaxBundleBytes;
    req.headers = std::move(headers);
    req.headers.emplace_back("Authorization", infra::make_basic_auth_header(cfg.username, password));
    req.headers.emplace_back("User-Agent", "cclash-webdav/1.0");
    if (method == "GET") req.headers.emplace_back("Cache-Control", "no-cache");
    auto result = infra::http_request(req);
    if (!result) return std::unexpected(std::format("WebDAV {} failed: {}", method, result.error().message));
    return std::move(*result);
}

std::expected<std::string, std::string> decrypt_webdav_password(const domain::WebDavConfig& cfg) {
    if (domain::trim_sv(cfg.url).empty()) return std::unexpected("WebDAV URL is not configured");
    if (cfg.password_encrypted.empty()) return std::string{};
    return cbase::unprotect_secret_from_base64(cfg.password_encrypted);
}

std::expected<void, std::string> create_collection(
    const domain::WebDavConfig& cfg, std::string_view password, std::optional<uint16_t> port) {
    auto result = send_webdav_request("MKCOL", webdav_url(cfg), cfg, password, port);
    if (!result) return std::unexpected(result.error());
    if (result->status_code != 405 && (result->status_code < 200 || result->status_code >= 300)) {
        return std::unexpected(std::format("WebDAV MKCOL returned HTTP {}", result->status_code));
    }
    return {};
}

std::expected<WebDavRemoteMeta, std::string> read_manifest(
    std::span<const uint8_t> bytes, const domain::WebDavConfig& cfg,
    std::string_view password, std::optional<uint16_t> port) {
    auto files = cbase::extract_zip_bytes_to_map(bytes);
    if (!files) return std::unexpected(files.error());
    auto sha = infra::sha256_hex(bytes);
    if (!sha) return std::unexpected(sha.error());

    const auto manifest = files->find(std::string(kSyncManifestName));
    std::string raw;
    if (manifest != files->end()) {
        raw.assign(manifest->second.begin(), manifest->second.end());
    } else {
        // A pre-manifest ZIP is readable only together with its original matching sidecar.
        auto sidecar = send_webdav_request("GET", webdav_url(cfg, kSyncManifestName), cfg, password, port);
        if (!sidecar) return std::unexpected(sidecar.error());
        if (sidecar->status_code != 200) {
            return std::unexpected(std::format("WebDAV GET metadata returned HTTP {}", sidecar->status_code));
        }
        raw = std::move(sidecar->body);
    }
    auto doc = infra::json::parse(raw);
    if (!doc || !doc->is_object()) return std::unexpected("Invalid WebDAV metadata JSON");
    if (manifest != files->end()) {
        const auto& digests = doc->at_or_null("files");
        if (!digests.is_object() || digests.size() + 1 != files->size()) {
            return std::unexpected("Invalid WebDAV archive manifest");
        }
        for (const auto& [name, data] : *files) {
            if (name == kSyncManifestName) continue;
            auto actual = infra::sha256_hex(data);
            if (!actual) return std::unexpected(actual.error());
            if (*actual != digests.at_or_null(name).as_string()) {
                return std::unexpected("WebDAV file SHA-256 mismatch");
            }
        }
    } else if (!domain::iequals(*sha, doc->at_or_null("bundle_sha256").as_string())) {
        return std::unexpected("WebDAV bundle SHA-256 mismatch");
    }

    WebDavRemoteMeta meta;
    const auto settings = files->find("portable_settings.json");
    if (settings == files->end()) return std::unexpected("Missing WebDAV settings");
    const auto& data = settings->second;
    auto portable = infra::json::parse({reinterpret_cast<const char*>(data.data()), data.size()});
    if (!portable || !portable->is_object()) return std::unexpected("Invalid WebDAV settings");
    domain::AppSettings selection;
    selection.webdav = cfg;
    const auto required = selected_sync_settings(selection);
    meta.includes_selected_items = (!cfg.sync_profiles || files->contains("profiles.json")) &&
        std::ranges::all_of(*required.try_object(), [&](const auto& field) { return portable->contains(field.first); });
    meta.updated_at_unix = doc->at_or_null("updated_at_unix").as_i64();
    if (meta.updated_at_unix <= 0) return std::unexpected("Invalid WebDAV update time");
    meta.device_name = doc->at_or_null("device_name").as_string();
    meta.profile_count = static_cast<uint32_t>(doc->at_or_null("profile_count").as_u64());
    meta.bundle_sha256 = std::move(*sha);
    return meta;
}

} // namespace

void WebDavRemoteMeta::set_baseline(domain::WebDavConfig& cfg, std::string local_sha256) const {
    cfg.last_synced_unix = current_unix_secs();
    cfg.last_synced_sha256 = bundle_sha256;
    cfg.last_synced_etag = etag;
    // Fields absent from a partial cloud backup have never been acknowledged by that device.
    cfg.last_local_sha256 = includes_selected_items ? std::move(local_sha256) : std::string{};
}

std::expected<std::string, std::string> webdav_local_sha256(const ProfileChange& source) {
    // Quota probes, revision filenames and ZIP timestamps do not represent user edits.
    auto document = selected_sync_settings(source.settings);
    if (!source.settings.webdav.sync_profiles) return infra::sha256_hex(document.dump());
    auto profiles = infra::json::Value::array();
    for (size_t i = 0; i < source.profiles.size(); ++i) {
        auto entry = infra::json::to_json(source.profiles[i]);
        for (auto key : {"file_name", "updated_at_unix", "health", "userinfo", "remote_error"}) entry.erase(key);
        auto sha = infra::sha256_hex(source.yaml[i]);
        if (!sha) return std::unexpected(sha.error());
        entry["yaml_sha256"] = std::move(*sha);
        profiles.push_back(std::move(entry));
    }
    document["profiles"] = std::move(profiles);
    return infra::sha256_hex(document.dump());
}

std::expected<void, std::string> webdav_test_connection(
    const domain::WebDavConfig& cfg, std::string_view plaintext_password,
    std::optional<uint16_t> local_proxy_port) {
    if (domain::trim_sv(cfg.url).empty()) return std::unexpected("WebDAV URL must not be empty");
    auto resp = send_webdav_request("PROPFIND", webdav_url(cfg), cfg, plaintext_password,
                                    local_proxy_port, {{"Depth", "0"}});
    if (!resp) return std::unexpected(resp.error());
    if (resp->status_code == 200 || resp->status_code == 207 || resp->status_code == 204) return {};
    if (resp->status_code == 404) return create_collection(cfg, plaintext_password, local_proxy_port);
    return std::unexpected(std::format("WebDAV PROPFIND returned HTTP {}", resp->status_code));
}

std::expected<std::vector<uint8_t>, std::string> build_webdav_snapshot(
    const ProfileChange& source, const WebDavRemoteMeta& meta, std::span<const uint8_t> downloaded) {
    return build_profile_archive(source, false, CloudArchive{
        CloudArchivePurpose::Snapshot, meta.updated_at_unix, meta.device_name,
        meta.includes_selected_items ? std::span<const uint8_t>{} : downloaded});
}

std::expected<std::optional<WebDavArchive>, std::string> download_webdav_archive(
    const domain::WebDavConfig& cfg, std::optional<uint16_t> local_proxy_port, bool check_for_updates) {
    auto password = decrypt_webdav_password(cfg);
    if (!password) return std::unexpected(password.error());
    Headers headers;
    const bool conditional = check_for_updates && strong_etag(cfg.last_synced_etag);
    if (conditional) headers.emplace_back("If-None-Match", cfg.last_synced_etag);
    auto resp = send_webdav_request("GET", webdav_url(cfg, kSyncBundleName), cfg, *password,
                                    local_proxy_port, std::move(headers));
    if (!resp) return std::unexpected(resp.error());
    if (resp->status_code == 404) return std::nullopt;
    if (conditional && resp->status_code == 304) {
        WebDavArchive unchanged;
        unchanged.meta.bundle_sha256 = cfg.last_synced_sha256;
        unchanged.meta.etag = cfg.last_synced_etag;
        return unchanged;
    }
    if (resp->status_code != 200) {
        return std::unexpected(std::format("WebDAV GET bundle returned HTTP {}", resp->status_code));
    }
    const std::span bytes(reinterpret_cast<const uint8_t*>(resp->body.data()), resp->body.size());
    auto meta = read_manifest(bytes, cfg, *password, local_proxy_port);
    if (!meta) return std::unexpected(meta.error());
    if (auto etag = resp->get_header("ETag"); etag && strong_etag(*etag)) meta->etag = std::move(*etag);
    return WebDavArchive{std::move(*meta), std::vector<uint8_t>(bytes.begin(), bytes.end())};
}

std::expected<WebDavRemoteMeta, std::string> upload_webdav_archive(
    const ProfileChange& source, const std::optional<WebDavArchive>& previous,
    std::optional<uint16_t> local_proxy_port) {
    const auto& cfg = source.settings.webdav;
    auto password = decrypt_webdav_password(cfg);
    if (!password) return std::unexpected(password.error());
    Headers headers{{"Content-Type", "application/zip"}};
    if (previous) {
        if (!strong_etag(previous->meta.etag)) {
            return std::unexpected(std::string(i18n::tr("WebDAV 未返回强 ETag，已停止覆盖云端备份",
                "WebDAV did not return a strong ETag. The cloud backup was left unchanged.")));
        }
        if (previous->bytes.empty()) return std::unexpected("Missing WebDAV archive for scoped upload");
        headers.emplace_back("If-Match", previous->meta.etag);
    } else {
        if (auto made = create_collection(cfg, *password, local_proxy_port); !made) return std::unexpected(made.error());
        headers.emplace_back("If-None-Match", "*");
    }

    WebDavRemoteMeta meta;
    meta.updated_at_unix = current_unix_secs();
    meta.device_name = cbase::current_device_name();
    meta.profile_count = cfg.sync_profiles ? static_cast<uint32_t>(source.profiles.size())
                                           : previous ? previous->meta.profile_count : 0u;
    auto bytes = build_profile_archive(source, false, CloudArchive{
        CloudArchivePurpose::Publish, meta.updated_at_unix, meta.device_name,
        previous ? std::span<const uint8_t>(previous->bytes) : std::span<const uint8_t>{}});
    if (!bytes) return std::unexpected(bytes.error());
    if (bytes->size() > kMaxBundleBytes) {
        return std::unexpected(std::string(i18n::tr("WebDAV 备份超过 32 MiB", "WebDAV backup exceeds 32 MiB")));
    }
    auto sha = infra::sha256_hex(*bytes);
    if (!sha) return std::unexpected(sha.error());
    meta.bundle_sha256 = std::move(*sha);

    // Publishing the ZIP and its manifest is one conditional write. Never replay an ambiguous PUT.
    auto resp = send_webdav_request("PUT", webdav_url(cfg, kSyncBundleName), cfg, *password, local_proxy_port,
                                    std::move(headers), std::string(reinterpret_cast<const char*>(bytes->data()), bytes->size()));
    if (!resp) return std::unexpected(resp.error());
    if (resp->status_code == 412) {
        return std::unexpected(std::string(i18n::tr("上传期间云端备份已更改，请手动同步",
            "WebDAV backup changed during upload. Sync manually.")));
    }
    if (resp->status_code != 200 && resp->status_code != 201 && resp->status_code != 204) {
        return std::unexpected(std::format("WebDAV PUT bundle returned HTTP {}", resp->status_code));
    }
    if (auto etag = resp->get_header("ETag"); etag && strong_etag(*etag)) meta.etag = std::move(*etag);
    return meta;
}

std::expected<WebDavRemoteMeta, std::string> webdav_push(
    const std::filesystem::path& data_dir, const domain::AppSettings& settings,
    std::optional<uint16_t> local_proxy_port) {
    auto source = ProfileStore(data_dir).snapshot(settings);
    if (!source) return std::unexpected(source.error());
    auto previous = download_webdav_archive(settings.webdav, local_proxy_port);
    if (!previous) return std::unexpected(previous.error());
    auto uploaded = upload_webdav_archive(*source, *previous, local_proxy_port);
    if (!uploaded) return std::unexpected(uploaded.error());
    if (auto snapshot = build_webdav_snapshot(*source, *uploaded)) {
        (void)record_sync_snapshot(data_dir, uploaded->device_name, true, settings, uploaded->profile_count,
                                   *snapshot, settings.localize_terms);
    }
    return uploaded;
}

std::expected<std::optional<WebDavRemoteMeta>, std::string> webdav_peek_remote_meta(
    const domain::WebDavConfig& cfg, std::optional<uint16_t> local_proxy_port) {
    auto remote = download_webdav_archive(cfg, local_proxy_port);
    if (!remote) return std::unexpected(remote.error());
    if (!*remote) return std::nullopt;
    return std::move((*remote)->meta);
}

std::expected<WebDavPullResult, std::string> webdav_pull(
    const std::filesystem::path& data_dir, const domain::AppSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe, std::optional<uint16_t> local_proxy_port) {
    const auto previous = load_local_state(data_dir);
    if (!previous) return std::unexpected(previous.error());
    auto result = download_webdav_archive(current_local_settings.webdav, local_proxy_port);
    if (!result) return std::unexpected(result.error());
    if (!*result) return std::unexpected("No WebDAV backup found");
    auto& archive = **result;
    auto change = prepare_profile_archive(data_dir, archive.bytes, current_local_settings, ArchiveScope::Selective);
    if (!change) return std::unexpected(change.error());
    auto digest = webdav_local_sha256(*change);
    if (!digest) return std::unexpected(digest.error());
    archive.meta.set_baseline(change->settings.webdav, std::move(*digest));
    auto backup = commit_profile_archive(data_dir, *change, *previous, core_exe);
    if (!backup) return std::unexpected(backup.error());

    if (auto zip = build_webdav_snapshot(*change, archive.meta, archive.bytes)) {
        (void)record_sync_snapshot(data_dir, archive.meta.device_name.empty() ? "WebDAV" : archive.meta.device_name,
            true, change->settings, archive.meta.profile_count, *zip, change->settings.localize_terms);
    }
    return WebDavPullResult{std::move(change->settings), std::move(archive.meta), std::move(*backup)};
}

} // namespace cclash::engine
