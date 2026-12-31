#include "cclash/engine/sync_snapshots.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <iterator>
#include <mutex>
#include <unordered_map>
#include <vector>

#include "archive_settings.hpp"
#include "cbase/os.hpp"
#include "cbase/zip.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/runtime_config.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::engine {

namespace {

constexpr size_t kMaxSnapshots = 20;
std::mutex snapshots_mutex;
uint64_t snapshot_sequence = 1;

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::filesystem::path snapshots_dir(const std::filesystem::path& data_dir) {
    return data_dir / "snapshots";
}

std::filesystem::path snapshots_index_path(const std::filesystem::path& data_dir) {
    return snapshots_dir(data_dir) / "index.json";
}

infra::json::Value snapshot_to_json(const SyncSnapshotEntry& e) {
    return infra::json::Value::object({
        {"id", e.id},
        {"title", e.title},
        {"is_cloud", e.is_cloud},
        {"is_latest", e.is_latest},
        {"summary", e.summary},
        {"created_at_unix", e.created_at_unix},
        {"file_name", e.file_name},
    });
}

SyncSnapshotEntry snapshot_from_json(const infra::json::Value& v) {
    SyncSnapshotEntry e;
    if (!v.is_object()) return e;
    e.id = v.at_or_null("id").as_string();
    e.title = v.at_or_null("title").as_string();
    e.is_cloud = v.at_or_null("is_cloud").as_bool(false);
    e.is_latest = v.at_or_null("is_latest").as_bool(false);
    e.summary = v.at_or_null("summary").as_string();
    e.created_at_unix = v.at_or_null("created_at_unix").as_i64(0);
    e.file_name = v.at_or_null("file_name").as_string();
    return e;
}

std::expected<void, std::string> write_snapshot_index(
    const std::filesystem::path& data_dir,
    std::vector<SyncSnapshotEntry>& entries) {
    for (size_t i = 0; i < entries.size(); ++i) {
        entries[i].is_latest = (i == 0);
    }
    infra::json::Value arr = infra::json::Value::array();
    for (const auto& e : entries) {
        arr.push_back(snapshot_to_json(e));
    }
    std::error_code ec;
    std::filesystem::create_directories(snapshots_dir(data_dir), ec);
    if (ec) return std::unexpected(std::format("Create snapshots dir: {}", ec.message()));
    return cbase::write_text_file_atomic(
        snapshots_index_path(data_dir),
        infra::json::Value::object({{"snapshots", std::move(arr)}}).dump(2));
}

std::string build_snapshot_summary(
    const domain::AppSettings& settings,
    uint32_t profile_count,
    bool is_zh, bool cloud) {
    const auto& scope = settings.webdav;
    std::string summary;
    const auto add = [&](std::string_view item) {
        if (!summary.empty()) summary += " · ";
        summary += item;
    };
    if (!cloud || scope.sync_profiles) add(std::format("{} {}", profile_count, is_zh ? "订阅" : "profiles"));
    if (!cloud || scope.sync_rules) {
        size_t rule_count = settings.custom_rules.size();
        for (const auto& p : settings.rule_packs) {
            if (p.mode != domain::RulePackMode::Off) ++rule_count;
        }
        add(std::format("{} {}", rule_count, is_zh ? "规则" : "rules"));
    }
    if (!cloud || scope.sync_dns) add("DNS");
    if (cloud && scope.sync_local_settings) add(is_zh ? "本机设置" : "Local preferences");
    return summary;
}

bool selected_key(std::string_view key, const domain::WebDavConfig& scope) {
    constexpr std::string_view profiles[] = {
        "active_profile_id", "multi_sub_fusion_enabled", "auto_update_subscriptions",
        "subscription_update_interval_hours", "auto_failover_backup",
    };
    constexpr std::string_view rules[] = {
        "custom_rules", "rule_packs", "custom_rules_enabled", "builtin_rules_enabled", "subscription_rules_enabled",
        "sticky_guard_mode", "region_lock_scope", "region_lock_switch", "region_lock_exhausted",
        "sticky_target_region", "primary_locked_region", "sticky_allowed_regions", "smart_switch_tolerance_ms",
        "yaml_override", "preflight_canary_enabled",
    };
    if (key == "dns") return scope.sync_dns;
    if (std::ranges::find(profiles, key) != std::end(profiles)) return scope.sync_profiles;
    if (std::ranges::find(rules, key) != std::end(rules)) return scope.sync_rules;
    return scope.sync_local_settings;
}

using ArchiveFiles = std::unordered_map<std::string, std::vector<uint8_t>>;

std::string_view archive_entry(const ArchiveFiles& files, const std::string& name) {
    const auto it = files.find(name);
    if (it == files.end() || it->second.empty()) return {};
    return {reinterpret_cast<const char*>(it->second.data()), it->second.size()};
}

} // namespace

infra::json::Value selected_sync_settings(
    const domain::AppSettings& settings, const infra::json::Value& previous) {
    // Enumerate portable keys only. Never forward arbitrary fields supplied by a remote archive.
    auto portable = build_portable_settings_json(settings);
    auto out = infra::json::Value::object();
    for (auto& [key, value] : *portable.try_object()) {
        if (selected_key(key, settings.webdav)) out[key] = std::move(value);
        else if (const auto* old = previous.find(key)) out[key] = *old;
    }
    return out;
}

domain::AppSettings merge_selective_sync_settings(
    const domain::AppSettings& local_settings, const infra::json::Value& remote_settings_json) {
    auto portable = build_portable_settings_json(local_settings);
    for (auto& [key, value] : *portable.try_object()) {
        if (!selected_key(key, local_settings.webdav)) continue;
        if (const auto* remote = remote_settings_json.find(key)) value = *remote;
    }
    auto merged = infra::json::app_settings_from_json(portable);
    preserve_device_settings(merged, local_settings, false);
    return merged;
}

std::expected<std::vector<uint8_t>, std::string> build_profile_archive(
    const ProfileChange& change, bool manual_backup, std::optional<CloudArchive> cloud) {
    const bool publish = cloud && cloud->purpose == CloudArchivePurpose::Publish;
    ArchiveFiles old_files;
    infra::json::Value old_settings;
    if (cloud && !cloud->source.empty()) {
        auto files = cbase::extract_zip_bytes_to_map(cloud->source);
        if (!files) return std::unexpected(files.error());
        old_files = std::move(*files);
        auto parsed = infra::json::parse(archive_entry(old_files, "portable_settings.json"));
        if (!parsed || !parsed->is_object()) return std::unexpected("Invalid WebDAV settings");
        old_settings = std::move(*parsed);
    }
    auto content = cloud ? selected_sync_settings(change.settings, publish ? old_settings : infra::json::Value{})
                         : build_portable_settings_json(change.settings);
    // A local snapshot must exclude both unchecked items and items missing from a partial download.
    const bool downloaded = cloud && !publish && !cloud->source.empty();
    if (downloaded) {
        std::erase_if(*content.try_object(), [&](const auto& field) { return !old_settings.contains(field.first); });
    }
    const auto portable = content.dump(2);
    auto bytes = [](std::string_view value) {
        return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(value.data()), value.size());
    };
    std::vector<cbase::ZipEntryView> views;
    views.reserve(change.profiles.size() + 3);
    views.push_back({manual_backup ? "settings.json" : "portable_settings.json", bytes(portable)});
    std::string index;
    std::vector<std::string> names;
    if (!cloud || (change.settings.webdav.sync_profiles && (!downloaded || old_files.contains("profiles.json")))) {
        auto profiles = change.profiles;
        names.reserve(profiles.size());
        for (std::size_t i = 0; i < profiles.size(); ++i) {
            profiles[i].file_name = std::format("profile_{}.yaml", i);
            names.push_back("profiles/" + profiles[i].file_name);
            views.push_back({names.back(), bytes(change.yaml[i])});
        }
        index = profile_index_json(profiles);
        views.push_back({"profiles.json", bytes(index)});
    } else if (publish && old_files.contains("profiles.json")) {
        // Preserve the remote index and its referenced YAMLs byte-for-byte.
        const auto raw = archive_entry(old_files, "profiles.json");
        auto profiles = parse_profile_index(raw);
        if (!profiles) return std::unexpected(profiles.error());
        views.push_back({"profiles.json", bytes(raw)});
        names.reserve(profiles->size());
        for (const auto& profile : *profiles) {
            names.push_back("profiles/" + profile.file_name);
            const auto yaml = archive_entry(old_files, names.back());
            if (yaml.empty()) return std::unexpected("Missing WebDAV profile");
            views.push_back({names.back(), bytes(yaml)});
        }
    }
    std::string manifest_text;
    if (cloud) {
        auto digests = infra::json::Value::object();
        for (const auto& entry : views) {
            auto sha = infra::sha256_hex(entry.data);
            if (!sha) return std::unexpected(sha.error());
            digests[entry.name] = std::move(*sha);
        }
        manifest_text = infra::json::Value::object({
            {"updated_at_unix", cloud->updated_at_unix},
            {"device_name", cloud->device_name},
            {"profile_count", static_cast<uint64_t>(names.size())},
            {"files", std::move(digests)},
        }).dump();
        views.push_back({kSyncManifestName, bytes(manifest_text)});
    }
    return cbase::create_zip_from_entries(views);
}

std::expected<std::vector<uint8_t>, std::string> build_portable_sync_zip_bytes(
    const std::filesystem::path& data_dir,
    const domain::AppSettings& settings,
    uint32_t* out_profile_count) {
    auto change = ProfileStore(data_dir).snapshot(settings);
    if (!change) return std::unexpected(change.error());
    if (out_profile_count) *out_profile_count = static_cast<uint32_t>(change->profiles.size());
    return build_profile_archive(*change, false);
}

std::expected<ProfileChange, std::string> prepare_profile_archive(
    const std::filesystem::path& data_dir,
    std::span<const uint8_t> bytes,
    const domain::AppSettings& local,
    ArchiveScope scope) {
    auto files = cbase::extract_zip_bytes_to_map(bytes);
    if (!files) return std::unexpected(files.error());

    auto document = infra::json::parse(archive_entry(*files, files->contains("portable_settings.json")
        ? "portable_settings.json" : "settings.json"));
    if (!document || !document->is_object()) return std::unexpected("Invalid archive settings");

    ProfileChange change;
    const bool webdav = files->contains(std::string(kSyncManifestName));
    if (scope == ArchiveScope::Selective || webdav) {
        auto selected = selected_sync_settings(local);
        if (std::ranges::none_of(*selected.try_object(), [&](const auto& item) { return document->contains(item.first); })) {
            return std::unexpected(std::string(i18n::tr("备份中没有所选同步内容", "No selected items in this backup.")));
        }
        change.settings = merge_selective_sync_settings(local, *document);
        if (!local.webdav.sync_profiles || !files->contains("profiles.json")) {
            if (local.webdav.sync_profiles && change.settings.active_profile_id && document->contains("active_profile_id")) {
                return std::unexpected("Missing profile index");
            }
            change.settings.active_profile_id = local.active_profile_id;
            return ProfileStore(data_dir).snapshot(change.settings);
        }
    } else {
        change.settings = infra::json::app_settings_from_json(*document);
        preserve_device_settings(change.settings, local, scope == ArchiveScope::Manual);
    }
    auto index = parse_profile_index(archive_entry(*files, "profiles.json"));
    if (!index) return std::unexpected(index.error());
    change.profiles = std::move(*index);
    change.yaml.reserve(change.profiles.size());
    for (auto& entry : change.profiles) {
        const auto yaml = archive_entry(*files, "profiles/" + entry.file_name);
        if (auto valid = validate_clash_yaml(yaml); !valid) {
            return std::unexpected(std::format("{}: {}", entry.file_name, valid.error()));
        }
        change.yaml.emplace_back(yaml);
        entry.file_name = next_yaml_file_name();
    }
    auto& active = change.settings.active_profile_id;
    if (active && std::ranges::find(change.profiles, *active, &domain::ProfileEntry::id) == change.profiles.end()) {
        return std::unexpected("Active profile missing from archive");
    }
    if (!change.profiles.empty()) {
        if (!active) active = change.profiles.front().id;
        change.settings.onboarding_completed = true;
    }
    return change;
}

std::expected<domain::AppSettings, std::string> apply_sync_zip_bytes(
    const std::filesystem::path& data_dir,
    std::span<const uint8_t> zip_bytes,
    const domain::AppSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe,
    std::filesystem::path* out_safety_backup, ArchiveScope scope) {
    const auto previous = load_local_state(data_dir);
    if (!previous) return std::unexpected(previous.error());
    auto change = prepare_profile_archive(data_dir, zip_bytes, current_local_settings, scope);
    if (!change) return std::unexpected(change.error());
    auto backup = commit_profile_archive(data_dir, *change, *previous, core_exe);
    if (!backup) return std::unexpected(backup.error());
    if (out_safety_backup) *out_safety_backup = std::move(*backup);
    return std::move(change->settings);
}

std::expected<std::filesystem::path, std::string> commit_profile_archive(
    const std::filesystem::path& data_dir, const ProfileChange& change,
    const LocalState& previous, const std::optional<std::filesystem::path>& core_exe) {
    if (domain::default_target_platform() == domain::TargetPlatform::Android || (core_exe && !core_exe->empty())) {
        auto bundle = make_runtime_bundle(change);
        if (!bundle) return std::unexpected(bundle.error());
        const auto report = run_shadow_canary_probe(core_exe.value_or(std::filesystem::path{}),
            data_dir, bundle->primary_yaml, change.settings, {bundle->extra_sources, bundle->primary_health_unusable}, false);
        if (!report.syntax_ok) return std::unexpected(report.failure_reason);
    }
    auto runtime_lock = infra::RuntimeLock::acquire();
    if (!runtime_lock) return std::unexpected(runtime_lock.error());
    const auto guard = ProfileStore::lock();
    auto current = load_local_state(data_dir);
    if (!current) return std::unexpected(current.error());
    if (current->runtime) return std::unexpected("Restore running configurations through the session");
    if (current->settings != previous.settings || current->profiles != previous.profiles) {
        return std::unexpected("Local configuration changed during restore");
    }
    const auto backup = data_dir / "backups" / "pre-webdav-pull.zip";
    if (auto saved = export_backup_zip(data_dir, backup); !saved) return std::unexpected(saved.error());
    if (auto saved = ProfileStore(data_dir).commit(change, previous.profiles, true, VpnRevision{}); !saved) return std::unexpected(saved.error());
    return backup;
}

namespace {

std::expected<std::vector<SyncSnapshotEntry>, std::string> read_snapshot_index(
    const std::filesystem::path& data_dir) {
    const auto path = snapshots_index_path(data_dir);
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        if (ec) return std::unexpected(ec.message());
        return std::vector<SyncSnapshotEntry>{};
    }
    auto raw = cbase::read_text_file(path);
    if (!raw) return std::unexpected(raw.error());
    auto parsed = infra::json::parse(*raw);
    const auto* arr = parsed ? parsed->at_or_null("snapshots").try_array() : nullptr;
    if (!arr) return std::unexpected("Invalid snapshot index");
    std::vector<SyncSnapshotEntry> out;
    out.reserve(arr->size());
    for (const auto& item : *arr) {
        auto entry = snapshot_from_json(item);
        if (!entry.id.starts_with("snap_") || entry.id.find_first_not_of("0123456789_", 5) != std::string::npos ||
            entry.file_name != entry.id + ".cclash" || std::ranges::find(out, entry.id, &SyncSnapshotEntry::id) != out.end()) {
            return std::unexpected("Invalid snapshot entry");
        }
        entry.is_latest = out.empty();
        out.push_back(std::move(entry));
    }
    return out;
}

} // namespace

std::vector<SyncSnapshotEntry> list_sync_snapshots(const std::filesystem::path& data_dir) {
    return read_snapshot_index(data_dir).value_or(std::vector<SyncSnapshotEntry>{});
}

std::expected<SyncSnapshotEntry, std::string> record_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view title,
    bool is_cloud,
    const domain::AppSettings& settings,
    uint32_t profile_count,
    std::span<const uint8_t> zip_bytes,
    bool is_zh) {
    std::lock_guard guard(snapshots_mutex);
    const auto sdir = snapshots_dir(data_dir);
    std::error_code ec;
    std::filesystem::create_directories(sdir, ec);
    if (ec) return std::unexpected(std::format("Create snapshots dir: {}", ec.message()));

    const int64_t now = current_unix_secs();
    auto index = read_snapshot_index(data_dir);
    if (!index) return std::unexpected(index.error());
    auto& entries = *index;
    SyncSnapshotEntry entry;
    do {
        entry.id = std::format("snap_{}_{}", now, snapshot_sequence++);
    } while (std::ranges::find(entries, entry.id, &SyncSnapshotEntry::id) != entries.end());
    entry.title = domain::trim_copy(title);
    if (entry.title.empty()) {
        entry.title = is_cloud ? cbase::current_device_name() : std::format("backup-{}.cclash", now);
    }
    entry.is_cloud = is_cloud;
    entry.is_latest = true;
    entry.summary = build_snapshot_summary(settings, profile_count, is_zh, is_cloud);
    entry.created_at_unix = now;
    entry.file_name = entry.id + ".cclash";

    const auto archive_path = sdir / cbase::path_from_utf8(entry.file_name);
    if (auto wr = cbase::write_binary_file_atomic(archive_path, zip_bytes); !wr) {
        return std::unexpected(wr.error());
    }

    entries.insert(entries.begin(), entry);
    std::optional<std::filesystem::path> evicted;
    if (entries.size() > kMaxSnapshots) {
        evicted = sdir / cbase::path_from_utf8(entries.back().file_name);
        entries.pop_back();
    }
    if (auto wi = write_snapshot_index(data_dir, entries); !wi) {
        std::filesystem::remove(archive_path, ec);
        return std::unexpected(wi.error());
    }
    if (evicted) std::filesystem::remove(*evicted, ec);
    return entry;
}

std::expected<SyncSnapshot, std::string> read_sync_snapshot(
    const std::filesystem::path& data_dir, std::string_view id) {
    std::lock_guard guard(snapshots_mutex);
    auto index = read_snapshot_index(data_dir);
    if (!index) return std::unexpected(index.error());
    auto& entries = *index;
    const auto it = std::ranges::find(entries, id, &SyncSnapshotEntry::id);
    if (it == entries.end()) return std::unexpected(std::format("Snapshot not found: {}", id));
    auto bytes = cbase::read_binary_file(snapshots_dir(data_dir) / cbase::path_from_utf8(it->file_name));
    if (!bytes) return std::unexpected(bytes.error());
    return SyncSnapshot{it->is_cloud ? ArchiveScope::Selective : ArchiveScope::Manual, std::move(*bytes)};
}

std::expected<domain::AppSettings, std::string> restore_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id,
    const domain::AppSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe) {
    auto snapshot = read_sync_snapshot(data_dir, snapshot_id);
    if (!snapshot) return std::unexpected(snapshot.error());
    return apply_sync_zip_bytes(data_dir, snapshot->bytes, current_local_settings, core_exe, nullptr, snapshot->scope);
}

std::expected<void, std::string> export_sync_snapshot_to_file(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id,
    const std::filesystem::path& dest_path) {
    auto snapshot = read_sync_snapshot(data_dir, snapshot_id);
    if (!snapshot) return std::unexpected(snapshot.error());
    return cbase::write_binary_file_atomic(dest_path, snapshot->bytes);
}

std::expected<bool, std::string> delete_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id) {
    std::lock_guard guard(snapshots_mutex);
    auto index = read_snapshot_index(data_dir);
    if (!index) return std::unexpected(index.error());
    auto& entries = *index;
    const auto it = std::find_if(entries.begin(), entries.end(), [&](const SyncSnapshotEntry& e) {
        return e.id == snapshot_id;
    });
    if (it == entries.end()) return false;

    const auto archive_path = snapshots_dir(data_dir) / cbase::path_from_utf8(it->file_name);
    entries.erase(it);
    if (auto wi = write_snapshot_index(data_dir, entries); !wi) return std::unexpected(wi.error());
    std::error_code ec;
    std::filesystem::remove(archive_path, ec);
    return true;
}

} // namespace cclash::engine
