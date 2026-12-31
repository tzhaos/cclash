#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

struct WebDavRemoteMeta {
    int64_t updated_at_unix = 0;
    std::string bundle_sha256;
    std::string device_name;
    uint32_t profile_count = 0;
    std::string etag;
    bool includes_selected_items = true;

    void set_baseline(domain::WebDavConfig& cfg, std::string local_sha256) const;
    [[nodiscard]] bool operator==(const WebDavRemoteMeta&) const = default;
};

struct ProfileChange;

struct WebDavArchive {
    WebDavRemoteMeta meta;
    std::vector<uint8_t> bytes;
};

struct WebDavPullResult {
    domain::AppSettings merged_settings;
    WebDavRemoteMeta meta;
    std::filesystem::path local_backup_zip;
};

[[nodiscard]] std::expected<void, std::string> webdav_test_connection(
    const domain::WebDavConfig& cfg,
    std::string_view plaintext_password,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

[[nodiscard]] std::expected<std::string, std::string> webdav_local_sha256(const ProfileChange& source);

[[nodiscard]] std::expected<std::vector<uint8_t>, std::string> build_webdav_snapshot(
    const ProfileChange& source, const WebDavRemoteMeta& meta, std::span<const uint8_t> downloaded = {});

// A missing resource is nullopt. An unchanged resource (HTTP 304) has no body.
[[nodiscard]] std::expected<std::optional<WebDavArchive>, std::string> download_webdav_archive(
    const domain::WebDavConfig& cfg, std::optional<uint16_t> local_proxy_port,
    bool check_for_updates = false);

[[nodiscard]] std::expected<WebDavRemoteMeta, std::string> upload_webdav_archive(
    const ProfileChange& source,
    const std::optional<WebDavArchive>& previous,
    std::optional<uint16_t> local_proxy_port);

[[nodiscard]] std::expected<WebDavRemoteMeta, std::string> webdav_push(
    const std::filesystem::path& data_dir,
    const domain::AppSettings& settings,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

[[nodiscard]] std::expected<std::optional<WebDavRemoteMeta>, std::string> webdav_peek_remote_meta(
    const domain::WebDavConfig& cfg,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

[[nodiscard]] std::expected<WebDavPullResult, std::string> webdav_pull(
    const std::filesystem::path& data_dir,
    const domain::AppSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe = std::nullopt,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

} // namespace cclash::engine
