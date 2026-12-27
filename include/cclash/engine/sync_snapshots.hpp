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
#include "cclash/infra/json.hpp"

namespace cclash::engine {

struct SyncSnapshotEntry {
    std::string id;
    std::string title; // e.g. "Desktop-Win11" or "backup-20261227.cclash"
    bool is_cloud = false;
    bool is_latest = false;
    std::string summary; // e.g. "4 订阅 · 28 规则 · DNS" or "4 profiles · 28 rules · DNS"
    int64_t created_at_unix = 0;
    std::string file_name;

    [[nodiscard]] bool operator==(const SyncSnapshotEntry&) const = default;
};

// Selective merge helper honoring local_settings.webdav.{sync_profiles, sync_rules, sync_dns, sync_local_settings}.
[[nodiscard]] domain::ClashSettings merge_selective_sync_settings(
    const domain::ClashSettings& local_settings,
    const infra::json::Value& remote_settings_json);

// Builds a portable ZIP archive in memory (ZERO credentials, ZERO core_path).
[[nodiscard]] std::expected<std::vector<uint8_t>, std::string> build_portable_sync_zip_bytes(
    const std::filesystem::path& data_dir,
    const domain::ClashSettings& settings,
    uint32_t* out_profile_count = nullptr);

// Validates & applies a sync/snapshot ZIP archive selectively (with optional mihomo -t precheck & pre-restore safety backup).
[[nodiscard]] std::expected<domain::ClashSettings, std::string> apply_sync_zip_bytes(
    const std::filesystem::path& data_dir,
    std::span<const uint8_t> zip_bytes,
    const domain::ClashSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe = std::nullopt,
    std::filesystem::path* out_safety_backup = nullptr);

[[nodiscard]] std::vector<SyncSnapshotEntry> list_sync_snapshots(
    const std::filesystem::path& data_dir);

[[nodiscard]] std::expected<SyncSnapshotEntry, std::string> record_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view title,
    bool is_cloud,
    const domain::ClashSettings& settings,
    uint32_t profile_count,
    std::span<const uint8_t> zip_bytes,
    bool is_zh = true);

[[nodiscard]] std::expected<domain::ClashSettings, std::string> restore_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id,
    const domain::ClashSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe = std::nullopt);

[[nodiscard]] std::expected<void, std::string> export_sync_snapshot_to_file(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id,
    const std::filesystem::path& dest_path);

[[nodiscard]] std::expected<bool, std::string> delete_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id);

} // namespace cclash::engine
