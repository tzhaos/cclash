#include "cclash/engine/sync_snapshots.hpp"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <format>
#include <vector>

#include "caffe/install.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/win_os.hpp"

namespace cclash::engine {

namespace {

constexpr size_t kMaxSnapshots = 20;
std::atomic<uint64_t> g_snap_seq{1};

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::filesystem::path snapshots_dir(const std::filesystem::path& data_dir) {
    return data_dir / L"snapshots";
}

std::filesystem::path snapshots_index_path(const std::filesystem::path& data_dir) {
    return snapshots_dir(data_dir) / L"index.json";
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
    return infra::write_atomic_string(
        snapshots_index_path(data_dir),
        infra::json::Value::object({{"snapshots", std::move(arr)}}).dump(2));
}

infra::json::Value build_portable_settings_json(const domain::ClashSettings& s) {
    infra::json::Value v = infra::json::to_json(s);
    // Strip ALL machine-local binaries & WebDAV credentials so they NEVER leave this device!
    v.erase("core_path");
    v.erase("autostart");
    v.erase("silent_start");
    v.erase("register_clash_scheme");
    v.erase("tun_enabled");
    v.erase("webdav");
    return v;
}

std::string build_snapshot_summary(
    const domain::ClashSettings& settings,
    uint32_t profile_count,
    bool is_zh) {
    size_t rule_count = settings.custom_rules.size();
    for (const auto& p : settings.rule_packs) {
        if (p.mode != domain::RulePackMode::Off) ++rule_count;
    }
    if (is_zh) {
        return std::format("{} 订阅 · {} 规则 · DNS", profile_count, rule_count);
    }
    return std::format("{} profiles · {} rules · DNS", profile_count, rule_count);
}

} // namespace

domain::ClashSettings merge_selective_sync_settings(
    const domain::ClashSettings& local_settings,
    const infra::json::Value& remote_settings_json) {
    const domain::ClashSettings remote = infra::json::clash_settings_from_json(remote_settings_json);
    domain::ClashSettings merged = remote;

    const auto& scope = local_settings.webdav;

    // 1. Profiles scope
    if (!scope.sync_profiles) {
        merged.active_profile_id = local_settings.active_profile_id;
        merged.multi_sub_fusion_enabled = local_settings.multi_sub_fusion_enabled;
        merged.auto_update_subscriptions = local_settings.auto_update_subscriptions;
        merged.subscription_update_interval_hours = local_settings.subscription_update_interval_hours;
        merged.auto_failover_backup = local_settings.auto_failover_backup;
        merged.profiles_grid_view = local_settings.profiles_grid_view;
    }

    // 2. Rules scope
    if (!scope.sync_rules) {
        merged.custom_rules = local_settings.custom_rules;
        merged.rule_packs = local_settings.rule_packs;
        merged.custom_rules_enabled = local_settings.custom_rules_enabled;
        merged.builtin_rules_enabled = local_settings.builtin_rules_enabled;
        merged.subscription_rules_enabled = local_settings.subscription_rules_enabled;
        merged.sticky_guard_mode = local_settings.sticky_guard_mode;
        merged.region_lock_scope = local_settings.region_lock_scope;
        merged.region_lock_switch = local_settings.region_lock_switch;
        merged.region_lock_exhausted = local_settings.region_lock_exhausted;
        merged.sticky_target_region = local_settings.sticky_target_region;
        merged.primary_locked_region = local_settings.primary_locked_region;
        merged.sticky_allowed_regions = local_settings.sticky_allowed_regions;
        merged.smart_switch_tolerance_ms = local_settings.smart_switch_tolerance_ms;
        merged.yaml_override = local_settings.yaml_override;
        merged.preflight_canary_enabled = local_settings.preflight_canary_enabled;
    }

    // 3. Smart DNS scope
    if (!scope.sync_dns) {
        merged.dns = local_settings.dns;
    }

    // 4. Local device settings scope (default FALSE: strictly preserve local port/TUN/theme/startup!)
    if (!scope.sync_local_settings) {
        merged.mixed_port = local_settings.mixed_port;
        merged.socks_port_enabled = local_settings.socks_port_enabled;
        merged.socks_port = local_settings.socks_port;
        merged.http_port_enabled = local_settings.http_port_enabled;
        merged.http_port = local_settings.http_port;
        merged.allow_lan = local_settings.allow_lan;
        merged.tun_enabled = local_settings.tun_enabled;
        merged.tun_stack = local_settings.tun_stack;
        merged.tun_strict_route = local_settings.tun_strict_route;
        merged.tun_mtu = local_settings.tun_mtu;
        merged.tun_scope_mode = local_settings.tun_scope_mode;
        merged.tun_scope_entries = local_settings.tun_scope_entries;
        merged.system_proxy_enabled = local_settings.system_proxy_enabled;
        merged.system_proxy_guard = local_settings.system_proxy_guard;
        merged.system_proxy_bypass = local_settings.system_proxy_bypass;
        merged.autostart = local_settings.autostart;
        merged.silent_start = local_settings.silent_start;
        merged.close_to_tray = local_settings.close_to_tray;
        merged.register_clash_scheme = local_settings.register_clash_scheme;
        merged.appearance_mode = local_settings.appearance_mode;
        merged.theme_preset = local_settings.theme_preset;
        merged.sidebar_mode = local_settings.sidebar_mode;
    }

    // ALWAYS preserve machine-specific core binary path and local WebDAV credentials/config
    merged.core_path = local_settings.core_path;
    merged.webdav = local_settings.webdav;
    return merged;
}

std::expected<std::vector<uint8_t>, std::string> build_portable_sync_zip_bytes(
    const std::filesystem::path& data_dir,
    const domain::ClashSettings& settings,
    uint32_t* out_profile_count) {
    struct OwnedEntry {
        std::string name;
        std::vector<uint8_t> bytes;
    };
    std::vector<OwnedEntry> owned;

    const std::string portable_settings_str = build_portable_settings_json(settings).dump(2);
    owned.push_back(OwnedEntry{
        "portable_settings.json",
        std::vector<uint8_t>(portable_settings_str.begin(), portable_settings_str.end()),
    });

    uint32_t profile_count = 0;
    ProfileStore store(data_dir);
    if (auto profiles = store.list()) {
        profile_count = static_cast<uint32_t>(profiles->size());
        if (auto idx_bytes = infra::read_binary_file(store.index_path())) {
            owned.push_back(OwnedEntry{"profiles.json", std::move(*idx_bytes)});
        }
        for (const auto& p : *profiles) {
            if (auto yaml_bytes = infra::read_binary_file(store.profile_yaml_path(p.file_name))) {
                owned.push_back(OwnedEntry{
                    std::format("profiles/{}", p.file_name),
                    std::move(*yaml_bytes),
                });
            }
        }
    }
    if (out_profile_count) *out_profile_count = profile_count;

    std::vector<caffe::ZipEntryView> views;
    views.reserve(owned.size());
    for (const auto& o : owned) {
        views.push_back(caffe::ZipEntryView{o.name, o.bytes});
    }
    return caffe::create_zip_from_entries(views);
}

std::expected<domain::ClashSettings, std::string> apply_sync_zip_bytes(
    const std::filesystem::path& data_dir,
    std::span<const uint8_t> zip_bytes,
    const domain::ClashSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe,
    std::filesystem::path* out_safety_backup) {
    auto files = caffe::extract_zip_bytes_to_map(zip_bytes);
    if (!files) return std::unexpected(files.error());

    auto settings_it = files->find("portable_settings.json");
    if (settings_it == files->end()) {
        settings_it = files->find("settings.json");
    }
    if (settings_it == files->end()) {
        return std::unexpected("Sync archive missing portable_settings.json");
    }

    const std::string_view portable_sv(
        reinterpret_cast<const char*>(settings_it->second.data()),
        settings_it->second.size());
    auto parsed_settings = infra::json::parse(portable_sv);
    if (!parsed_settings || !parsed_settings->is_object()) {
        return std::unexpected("Corrupt settings JSON in sync archive");
    }

    domain::ClashSettings merged = merge_selective_sync_settings(current_local_settings, *parsed_settings);

    // Pre-validate active profile + merged settings with mihomo -t when available
    std::error_code ec;
    if (core_exe && std::filesystem::is_regular_file(*core_exe, ec)) {
        std::string active_yaml = generate_minimal_fallback_yaml();
        if (merged.active_profile_id) {
            if (current_local_settings.webdav.sync_profiles) {
                const std::string key = std::format("profiles/{}.yaml", *merged.active_profile_id);
                if (const auto it = files->find(key); it != files->end()) {
                    active_yaml.assign(reinterpret_cast<const char*>(it->second.data()), it->second.size());
                }
            } else {
                ProfileStore local_store(data_dir);
                if (auto y = local_store.read_yaml(*merged.active_profile_id)) {
                    active_yaml = std::move(*y);
                }
            }
        }
        std::filesystem::create_directories(data_dir, ec);
        const auto staged = data_dir / L"sync_precheck.yaml";
        const std::string runtime = synthesize_runtime_yaml(active_yaml, merged, "127.0.0.1:0", "sync-check");
        if (auto wr = infra::write_atomic_string(staged, runtime); !wr) {
            return std::unexpected(wr.error());
        }
        auto check = ClashCoreManager::test_config(*core_exe, data_dir, staged);
        std::filesystem::remove(staged, ec);
        if (!check) {
            return std::unexpected(std::format("Sync archive failed mihomo -t precheck: {}", check.error()));
        }
    }

    // Create local safety backup BEFORE modifying any local file
    const auto backup_dir = data_dir / L"backups";
    std::filesystem::create_directories(backup_dir, ec);
    const auto backup_zip = backup_dir / L"pre-webdav-pull.zip";
    if (auto bk = export_backup_zip(data_dir, backup_zip); !bk) {
        return std::unexpected(std::format("Create local pre-restore backup failed: {}", bk.error()));
    }
    if (out_safety_backup) *out_safety_backup = backup_zip;

    // Selectively apply profiles only when sync_profiles is enabled
    if (current_local_settings.webdav.sync_profiles) {
        const auto profiles_dir = data_dir / L"profiles";
        std::filesystem::create_directories(profiles_dir, ec);
        for (const auto& [name, bytes] : *files) {
            if (name.starts_with("profiles/") && (name.ends_with(".yaml") || name.ends_with(".yml"))) {
                const std::string_view fname = std::string_view(name).substr(9);
                if (fname.empty() || fname.find('/') != std::string_view::npos ||
                    fname.find('\\') != std::string_view::npos || fname.find("..") != std::string_view::npos) {
                    continue;
                }
                if (auto wr = infra::write_atomic_bytes(profiles_dir / infra::utf8_to_wide(fname), bytes); !wr) {
                    return std::unexpected(wr.error());
                }
            }
        }
        if (const auto pit = files->find("profiles.json"); pit != files->end()) {
            if (auto wr = infra::write_atomic_bytes(data_dir / L"profiles.json", pit->second); !wr) {
                return std::unexpected(wr.error());
            }
        }
    }

    if (auto sv = save_settings(data_dir, merged); !sv) {
        return std::unexpected(sv.error());
    }
    return merged;
}

std::vector<SyncSnapshotEntry> list_sync_snapshots(const std::filesystem::path& data_dir) {
    auto raw = infra::read_text_file(snapshots_index_path(data_dir));
    if (!raw) return {};
    auto parsed = infra::json::parse(*raw);
    if (!parsed || !parsed->is_object()) return {};

    std::vector<SyncSnapshotEntry> out;
    if (const auto* arr = parsed->at_or_null("snapshots").try_array()) {
        out.reserve(arr->size());
        for (const auto& item : *arr) {
            auto e = snapshot_from_json(item);
            if (!e.id.empty() && !e.file_name.empty()) {
                out.push_back(std::move(e));
            }
        }
    }
    for (size_t i = 0; i < out.size(); ++i) {
        out[i].is_latest = (i == 0);
    }
    return out;
}

std::expected<SyncSnapshotEntry, std::string> record_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view title,
    bool is_cloud,
    const domain::ClashSettings& settings,
    uint32_t profile_count,
    std::span<const uint8_t> zip_bytes,
    bool is_zh) {
    const auto sdir = snapshots_dir(data_dir);
    std::error_code ec;
    std::filesystem::create_directories(sdir, ec);
    if (ec) return std::unexpected(std::format("Create snapshots dir: {}", ec.message()));

    const int64_t now = current_unix_secs();
    const uint64_t seq = g_snap_seq.fetch_add(1, std::memory_order_relaxed);
    SyncSnapshotEntry entry;
    entry.id = std::format("snap_{}_{}", now, seq);
    entry.title = domain::trim_copy(title);
    if (entry.title.empty()) {
        entry.title = is_cloud ? infra::current_computer_name() : std::format("backup-{}.cclash", now);
    }
    entry.is_cloud = is_cloud;
    entry.is_latest = true;
    entry.summary = build_snapshot_summary(settings, profile_count, is_zh);
    entry.created_at_unix = now;
    entry.file_name = entry.id + ".cclash";

    const auto archive_path = sdir / infra::utf8_to_wide(entry.file_name);
    if (auto wr = infra::write_atomic_bytes(archive_path, zip_bytes); !wr) {
        return std::unexpected(wr.error());
    }

    auto entries = list_sync_snapshots(data_dir);
    entries.insert(entries.begin(), entry);
    while (entries.size() > kMaxSnapshots) {
        const auto old_file = sdir / infra::utf8_to_wide(entries.back().file_name);
        std::filesystem::remove(old_file, ec);
        entries.pop_back();
    }
    if (auto wi = write_snapshot_index(data_dir, entries); !wi) {
        return std::unexpected(wi.error());
    }
    return entry;
}

std::expected<domain::ClashSettings, std::string> restore_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id,
    const domain::ClashSettings& current_local_settings,
    const std::optional<std::filesystem::path>& core_exe) {
    const auto entries = list_sync_snapshots(data_dir);
    const auto it = std::find_if(entries.begin(), entries.end(), [&](const SyncSnapshotEntry& e) {
        return e.id == snapshot_id;
    });
    if (it == entries.end()) {
        return std::unexpected(std::format("Snapshot not found: {}", snapshot_id));
    }
    const auto archive_path = snapshots_dir(data_dir) / infra::utf8_to_wide(it->file_name);
    auto zip_bytes = infra::read_binary_file(archive_path);
    if (!zip_bytes) {
        return std::unexpected(std::format("Read snapshot archive: {}", zip_bytes.error()));
    }
    return apply_sync_zip_bytes(data_dir, *zip_bytes, current_local_settings, core_exe);
}

std::expected<void, std::string> export_sync_snapshot_to_file(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id,
    const std::filesystem::path& dest_path) {
    const auto entries = list_sync_snapshots(data_dir);
    const auto it = std::find_if(entries.begin(), entries.end(), [&](const SyncSnapshotEntry& e) {
        return e.id == snapshot_id;
    });
    if (it == entries.end()) {
        return std::unexpected(std::format("Snapshot not found: {}", snapshot_id));
    }
    const auto archive_path = snapshots_dir(data_dir) / infra::utf8_to_wide(it->file_name);
    auto zip_bytes = infra::read_binary_file(archive_path);
    if (!zip_bytes) {
        return std::unexpected(std::format("Read snapshot archive: {}", zip_bytes.error()));
    }
    return infra::write_atomic_bytes(dest_path, *zip_bytes);
}

std::expected<bool, std::string> delete_sync_snapshot(
    const std::filesystem::path& data_dir,
    std::string_view snapshot_id) {
    auto entries = list_sync_snapshots(data_dir);
    const auto it = std::find_if(entries.begin(), entries.end(), [&](const SyncSnapshotEntry& e) {
        return e.id == snapshot_id;
    });
    if (it == entries.end()) return false;

    const auto archive_path = snapshots_dir(data_dir) / infra::utf8_to_wide(it->file_name);
    entries.erase(it);
    std::error_code ec;
    std::filesystem::remove(archive_path, ec);
    if (auto wi = write_snapshot_index(data_dir, entries); !wi) {
        return std::unexpected(wi.error());
    }
    return true;
}

} // namespace cclash::engine
