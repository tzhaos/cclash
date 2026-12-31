#pragma once

#include <atomic>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <variant>
#include <vector>

#include "cclash/domain/types.hpp"
#include "cclash/infra/json.hpp"

namespace cclash::engine {

inline constexpr std::string_view kGithubOwner = "tzhaos";
inline constexpr std::string_view kGithubRepo = "cclash";
inline constexpr std::string_view kGithubReleasesApi =
    "https://api.github.com/repos/tzhaos/cclash/releases/latest";
inline constexpr std::string_view kGithubReleasesPage =
    "https://github.com/tzhaos/cclash/releases";
inline constexpr std::string_view kSetupAssetName = "cclash-setup-windows-x64.exe";
inline constexpr std::string_view kChecksumsAssetName = "SHA256SUMS.txt";

struct ProfileDraft {
    domain::ProfileEntry entry;
    std::string yaml;
};

// While a live mutation is outstanding the published settings are still
// authoritative. Proxy recovery reverses only changes to actual ownership.
enum class ControlUpdate { Kernel, KernelPatch, AcquireProxy, ReleaseProxy };

[[nodiscard]] std::expected<void, std::string> begin_control_update(
    const std::filesystem::path& data_dir, ControlUpdate operation);
[[nodiscard]] std::expected<void, std::string> clear_control_update(const std::filesystem::path& data_dir);

// The settings and index are read from the same published document.
struct LocalState {
    domain::AppSettings settings;
    std::vector<domain::ProfileEntry> profiles;
    bool has_settings = false;
    std::optional<domain::KernelRuntimeState> runtime;
    std::optional<ControlUpdate> pending;
};

// A profile/preference-only write leaves session data untouched. A desktop
// record or Android tunnel revision is published together with its settings.
struct VpnRevision {
    std::string yaml_file;
    bool new_session = false;
};
using SessionUpdate = std::variant<std::monostate, domain::KernelRuntimeState, VpnRevision>;

[[nodiscard]] std::expected<LocalState, std::string> load_local_state(
    const std::filesystem::path& data_dir,
    domain::TargetPlatform platform = domain::default_target_platform());

// A proposed index and its YAML files, in index order. Preparing it never writes live files.
struct ProfileChange {
    domain::AppSettings settings;
    std::vector<domain::ProfileEntry> profiles;
    std::vector<std::string> yaml;

    void append(ProfileDraft draft);
    bool replace(const domain::ProfileEntry& source, ProfileDraft draft);
    void erase(std::size_t index);
};

struct ProfileHealthUpdate {
    std::size_t index;
    domain::ProfileEntry source;
    std::optional<domain::SubscriptionUserInfo> userinfo;
    domain::ProfileHealthStatus health;
    std::optional<std::string> remote_error;

    bool apply(std::vector<domain::ProfileEntry>& entries) const;
};

class ProfileStore {
public:
    explicit ProfileStore(std::filesystem::path data_dir);

    [[nodiscard]] const std::filesystem::path& data_dir() const noexcept { return data_dir_; }
    [[nodiscard]] std::filesystem::path profiles_dir() const { return data_dir_ / "profiles"; }
    [[nodiscard]] std::filesystem::path index_path() const { return data_dir_ / "settings.json"; }
    [[nodiscard]] std::filesystem::path profile_yaml_path(std::string_view file_name) const {
        return profiles_dir() / std::filesystem::path(file_name);
    }

    // Called once by the owner of the application directory, before workers start.
    [[nodiscard]] std::expected<LocalState, std::string> open(domain::TargetPlatform platform) const;
    [[nodiscard]] std::expected<std::vector<domain::ProfileEntry>, std::string> list() const;
    [[nodiscard]] std::expected<std::string, std::string> read_yaml(std::string_view id) const;

    // Short-lived stores share the same index. Hold this across compound reads, never across network I/O.
    [[nodiscard]] static std::unique_lock<std::recursive_mutex> lock();
    [[nodiscard]] std::expected<ProfileChange, std::string> snapshot(const domain::AppSettings& settings) const;
    [[nodiscard]] std::expected<void, std::string> commit(
        const ProfileChange& change, const std::vector<domain::ProfileEntry>& expected_profiles,
        bool persist_settings = true,
        const SessionUpdate& session = {}) const;
    [[nodiscard]] std::expected<domain::ProfileEntry, std::string> save_profile(
        std::optional<std::string> id,
        std::string name,
        std::optional<std::string> url,
        std::string_view yaml_content,
        std::optional<domain::SubscriptionUserInfo> userinfo,
        uint32_t update_interval_hours,
        bool expire_explicit_permanent = false);

    [[nodiscard]] std::expected<void, std::string> rename_profile(
        std::string_view id,
        std::string_view new_name);

    [[nodiscard]] std::expected<std::vector<domain::ProfileEntry>, std::string> update_profile_meta(
        std::string_view id,
        std::string_view new_name,
        std::optional<std::string> new_url,
        uint32_t interval_hours);

    [[nodiscard]] std::expected<std::vector<domain::ProfileEntry>, std::string> reorder(
        size_t from,
        size_t to);

    [[nodiscard]] std::expected<bool, std::string> delete_profile(std::string_view id);
    [[nodiscard]] std::expected<void, std::string> update_profile_health(
        const std::vector<domain::ProfileEntry>& previous, const std::vector<domain::ProfileEntry>& updated);

private:
    [[nodiscard]] std::expected<void, std::string> write_index(
        const std::vector<domain::ProfileEntry>& entries) const;

    std::filesystem::path data_dir_;
};

// Stage immutable YAML revisions before touching the live network. The same
// object owns cleanup of uncommitted files or, after publication, retired files.
class ProfilePublication {
public:
    ProfilePublication(std::filesystem::path data_dir, const ProfileChange& change,
                       const std::vector<domain::ProfileEntry>& previous);
    ~ProfilePublication();
    ProfilePublication(const ProfilePublication&) = delete;
    ProfilePublication& operator=(const ProfilePublication&) = delete;

    [[nodiscard]] std::expected<void, std::string> stage();
    [[nodiscard]] std::expected<void, std::string> publish(bool persist_settings, const SessionUpdate& session);

private:
    ProfileStore store_;
    const ProfileChange& change_;
    const std::vector<domain::ProfileEntry>& previous_;
    std::vector<std::filesystem::path> discard_;
    std::vector<std::filesystem::path> retired_;
};

// Settings & runtime state persistence
[[nodiscard]] domain::AppSettings load_settings(
    const std::filesystem::path& data_dir,
    domain::TargetPlatform platform = domain::default_target_platform());
[[nodiscard]] std::expected<void, std::string> save_settings(
    const std::filesystem::path& data_dir,
    const domain::AppSettings& settings,
    const SessionUpdate& session = {});

[[nodiscard]] std::optional<domain::KernelRuntimeState> load_runtime_state(
    const std::filesystem::path& data_dir);
[[nodiscard]] std::expected<void, std::string> save_runtime_state(
    const std::filesystem::path& data_dir,
    const domain::KernelRuntimeState& state);
[[nodiscard]] std::expected<void, std::string> clear_runtime_state(
    const std::filesystem::path& data_dir);

// Pure in-memory miniz backup ZIP export & import
[[nodiscard]] std::expected<void, std::string> export_backup_zip(
    const std::filesystem::path& data_dir,
    const std::filesystem::path& dest_zip_path);

[[nodiscard]] std::expected<void, std::string> import_backup_zip(
    const std::filesystem::path& src_zip_path,
    const std::filesystem::path& data_dir);

// Remote & local subscription management
[[nodiscard]] ProfileDraft prepare_profile(
    std::string name, std::optional<std::string> url, std::string yaml,
    std::optional<domain::SubscriptionUserInfo> userinfo = std::nullopt,
    uint32_t update_interval_hours = 24, bool expire_explicit_permanent = false);

[[nodiscard]] std::expected<ProfileDraft, std::string> fetch_remote_profile(
    std::string_view url,
    const std::filesystem::path& data_dir,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings,
    const std::optional<domain::SubscriptionUserInfo>& previous_info = std::nullopt);

[[nodiscard]] std::expected<domain::ProfileEntry, std::string> import_remote_profile(
    ProfileStore& store,
    std::optional<std::string_view> name_override,
    std::string_view url,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings);

[[nodiscard]] std::expected<domain::ProfileEntry, std::string> update_remote_profile(
    ProfileStore& store,
    std::string_view profile_id,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings);

[[nodiscard]] std::optional<domain::ExitIpInfo> parse_exit_ip_json(
    const infra::json::Value& v,
    uint32_t latency_ms);

[[nodiscard]] std::expected<domain::ExitIpInfo, std::string> probe_exit_ip(uint16_t mixed_port);

[[nodiscard]] bool has_local_geodata(const std::filesystem::path& data_dir);
[[nodiscard]] std::expected<size_t, std::string> update_geodata_files(
    const std::filesystem::path& data_dir,
    uint16_t mixed_port);

// GitHub Release SHA-256 verified updater
[[nodiscard]] std::optional<std::tuple<uint64_t, uint64_t, uint64_t>> parse_semver(
    std::string_view raw);
[[nodiscard]] bool is_newer_version(std::string_view current, std::string_view candidate);
[[nodiscard]] bool is_allowed_release_url(std::string_view url);
[[nodiscard]] std::optional<std::string> parse_sha256_for_asset(
    std::string_view manifest,
    std::string_view asset_name);

[[nodiscard]] std::expected<domain::UpdateCheckResult, std::string> check_github_release(
    std::string_view current_version,
    std::optional<uint16_t> local_proxy_port = std::nullopt,
    std::string_view if_none_match_etag = {});

[[nodiscard]] std::optional<std::filesystem::path> find_verified_cached_installer(
    const domain::ReleaseUpdateInfo& info,
    const std::filesystem::path& updates_dir,
    std::optional<uint16_t> local_proxy_port = std::nullopt);

[[nodiscard]] std::expected<std::filesystem::path, std::string> download_verified_installer(
    const domain::ReleaseUpdateInfo& info,
    const std::filesystem::path& updates_dir,
    std::optional<uint16_t> local_proxy_port,
    const std::atomic<bool>& cancel,
    const std::function<void(uint64_t downloaded, uint64_t total)>& on_progress = nullptr);

} // namespace cclash::engine
