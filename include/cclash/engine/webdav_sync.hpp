#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

struct WebDavRemoteMeta {
    int64_t updated_at_unix = 0;
    std::string bundle_sha256;
    std::string device_name;
    uint32_t profile_count = 0;

    [[nodiscard]] bool operator==(const WebDavRemoteMeta&) const = default;
};

struct WebDavPullResult {
    domain::ClashSettings merged_settings;
    WebDavRemoteMeta meta;
    std::filesystem::path local_backup_zip;
};

[[nodiscard]] std::expected<void, std::string> webdav_test_connection(
    const domain::WebDavConfig& cfg,
    std::string_view plaintext_password,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

[[nodiscard]] std::expected<WebDavRemoteMeta, std::string> webdav_push(
    const std::filesystem::path& data_dir,
    const domain::ClashSettings& settings,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

[[nodiscard]] std::expected<std::optional<WebDavRemoteMeta>, std::string> webdav_peek_remote_meta(
    const domain::WebDavConfig& cfg,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

[[nodiscard]] std::expected<WebDavPullResult, std::string> webdav_pull(
    const std::filesystem::path& data_dir,
    const domain::ClashSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe = std::nullopt,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

} // namespace cclash::engine
