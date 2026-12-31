#include "cclash/engine/profile_manager.hpp"

#include <algorithm>
#include <format>
#include <iterator>
#include <utility>

#include <ankerl/unordered_dense.h>

#include "archive_settings.hpp"
#include "cbase/crypto.hpp"
#include "cbase/os.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/runtime_config.hpp"

namespace cclash::engine {

namespace {

using infra::json::Value;
using domain::AppSettings;
using domain::KernelRuntimeState;
using domain::ProfileEntry;

bool vpn_revision_name(std::string_view name) {
    return name.size() == 37 && name.ends_with(".yaml") &&
           name.substr(0, 32).find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

bool profile_revision_name(std::string_view name) {
    constexpr std::string_view prefix = "cclash-rev-";
    if (!name.starts_with(prefix) || !name.ends_with(".yaml")) return false;
    name.remove_prefix(prefix.size());
    name.remove_suffix(5);
    const auto digits = [](std::string_view part) {
        return !part.empty() && part.find_first_not_of("0123456789") == std::string_view::npos;
    };
    const auto split = name.find('_');
    return split != name.npos && digits(name.substr(0, split)) && digits(name.substr(split + 1));
}

Value encode_profiles(const std::vector<ProfileEntry>& entries) {
    auto array = Value::array();
    for (const auto& entry : entries) array.push_back(infra::json::to_json(entry));
    return array;
}

std::expected<std::vector<ProfileEntry>, std::string> decode_profiles(const Value& value) {
    const auto* arr = value.try_array();
    if (!arr) return std::unexpected("Invalid profile index");

    ankerl::unordered_dense::set<std::string> ids;
    ankerl::unordered_dense::set<std::string> files;
    std::vector<domain::ProfileEntry> entries;
    entries.reserve(arr->size());
    for (const auto& item : *arr) {
        auto entry = infra::json::profile_entry_from_json(item);
        const auto& name = entry.file_name;
        if (entry.id.empty() || !ids.insert(entry.id).second ||
            name.find_first_of("/\\:\0", 0, 4) != std::string::npos ||
            !(domain::iends_with(name, ".yaml") || domain::iends_with(name, ".yml")) ||
            !files.insert(domain::to_lower_ascii(name)).second) {
            return std::unexpected("Invalid or duplicate profile in profile index");
        }
        entries.push_back(std::move(entry));
    }
    return entries;
}

// One publication point. The immutable YAML files referenced here are written
// before this document is replaced. No reader follows a partially staged index.
struct Document {
    Value root;
    bool split_layout = false;
    std::vector<ProfileEntry> entries{};

    std::optional<ControlUpdate> pending() const {
        const auto* action = root.at_or_null("pending_control").try_string();
        if (!action) return std::nullopt;
        if (*action == "claim") return ControlUpdate::AcquireProxy;
        if (*action == "release") return ControlUpdate::ReleaseProxy;
        return *action == "patch" ? ControlUpdate::KernelPatch : ControlUpdate::Kernel;
    }

    static std::expected<Document, std::string> read(const std::filesystem::path& dir) {
        Document result{Value::object()};
        const auto path = dir / "settings.json";
        std::error_code ec;
        const bool has_settings = std::filesystem::exists(path, ec);
        if (ec) return std::unexpected(ec.message());
        if (has_settings) {
            auto raw = cbase::read_text_file(path);
            if (!raw) return std::unexpected(raw.error());
            auto parsed = infra::json::parse(*raw);
            if (!parsed || !parsed->is_object()) return std::unexpected("Invalid settings.json");
            if (parsed->contains("profiles")) {
                if (parsed->contains("settings") && !parsed->at_or_null("settings").is_object()) {
                    return std::unexpected("Invalid local configuration document");
                }
                auto index = decode_profiles(parsed->at_or_null("profiles"));
                if (!index) return std::unexpected(index.error());
                return Document{std::move(*parsed), false, std::move(*index)};
            }
            if (parsed->contains("settings")) return std::unexpected("Missing local profile index");
            result.root["settings"] = std::move(*parsed);
        }

        // One-way conversion. Even an empty published index supersedes the old
        // profiles.json, so an interrupted cleanup cannot resurrect deleted rows.
        const auto split = dir / "profiles.json";
        if (std::filesystem::exists(split, ec)) {
            auto raw = cbase::read_text_file(split);
            if (!raw) return std::unexpected(raw.error());
            auto entries = parse_profile_index(*raw);
            if (!entries) return std::unexpected(entries.error());
            result.root["profiles"] = encode_profiles(*entries);
            result.entries = std::move(*entries);
            result.split_layout = true;
        } else {
            if (ec) return std::unexpected(ec.message());
            result.root["profiles"] = Value::array();
            result.split_layout = has_settings;
        }
        return result;
    }

    std::expected<void, std::string> publish(
        const std::filesystem::path& dir, const SessionUpdate& session = {},
        const AppSettings* settings = nullptr) {
        if (settings) root["settings"] = infra::json::to_json(*settings);
        std::string retired;
        if (const auto* runtime = std::get_if<KernelRuntimeState>(&session)) {
            // Publication and acknowledgement have the same commit point.
            if (!runtime->running || settings) root.erase("pending_control");
            if (runtime->running) {
                auto sealed = cbase::protect_secret_to_base64(infra::json::to_json(*runtime).dump());
                if (!sealed) return std::unexpected(sealed.error());
                root["runtime_protected"] = std::move(*sealed);
            } else {
                root.erase("runtime_protected");
            }
        } else if (const auto* vpn = std::get_if<VpnRevision>(&session)) {
            if (!settings) return std::unexpected("Missing VPN settings");
            retired = root.at_or_null("vpn").at_or_null("yaml_file").as_string();
            if (vpn->yaml_file.empty()) {
                root.erase("vpn");
            } else {
                if (!vpn_revision_name(vpn->yaml_file)) return std::unexpected("Invalid VPN revision");
                auto scope = android_tun_scope(*settings);
                // Android can redeliver the initial start after the service
                // process dies. Anchor it across edits without retaining secrets.
                const auto started_by = vpn->new_session ? vpn->yaml_file :
                    root.at_or_null("vpn").at_or_null("started_by").as_string();
                root["vpn"] = Value::object({
                    {"started_by", started_by},
                    {"yaml_file", vpn->yaml_file},
                    {"scope", static_cast<int>(scope.mode)},
                    {"packages", std::move(scope.packages)},
                    {"ipv6", settings->ipv6_enabled},
                    {"mtu", settings->tun_mtu},
                });
                if (retired == vpn->yaml_file) retired.clear();
            }
        }
        if (auto written = cbase::write_text_file_atomic(dir / "settings.json", root.dump(2)); !written) {
            return written;
        }
        std::error_code ec;
        if (vpn_revision_name(retired)) std::filesystem::remove(dir / "vpn" / retired, ec);
        if (split_layout) {
            std::filesystem::remove(dir / "profiles.json", ec);
            std::filesystem::remove(dir / "runtime_state.json", ec);
        }
        return {};
    }
};

std::optional<KernelRuntimeState> read_runtime(const Document& document) {
    const auto* sealed = document.root.at_or_null("runtime_protected").try_string();
    if (!sealed) return std::nullopt;
    auto raw = cbase::unprotect_secret_from_base64(*sealed);
    if (!raw) return std::nullopt;
    const auto parsed = infra::json::parse(*raw);
    if (!parsed || !parsed->is_object()) return std::nullopt;
    return infra::json::runtime_state_from_json(*parsed);
}

LocalState decode_local_state(Document& document, domain::TargetPlatform platform) {
    auto& entries = document.entries;
    const auto& root = document.root.at_or_null("settings");
    const bool configured = root.is_object();
    auto settings = infra::json::app_settings_from_json(root, platform);
    if (!configured) {
        settings.language = domain::Language::System;
        settings.localize_terms = cbase::is_system_locale_zh();
    } else if (!root.contains("onboarding_completed")) {
        settings.onboarding_completed = true;
    }
    if (settings.active_profile_id &&
        std::ranges::find(entries, *settings.active_profile_id, &ProfileEntry::id) == entries.end()) {
        settings.active_profile_id.reset();
    }
    if (!settings.active_profile_id && !entries.empty()) settings.active_profile_id = entries.front().id;
    return LocalState{std::move(settings), std::move(entries), configured, read_runtime(document), document.pending()};
}

} // namespace

std::expected<std::vector<ProfileEntry>, std::string> parse_profile_index(std::string_view raw) {
    const auto parsed = infra::json::parse(raw);
    if (!parsed) return std::unexpected(parsed.error());
    return decode_profiles(parsed->at_or_null("profiles"));
}

std::string profile_index_json(const std::vector<ProfileEntry>& entries) {
    return Value::object({{"profiles", encode_profiles(entries)}}).dump(2);
}

void ProfileChange::append(ProfileDraft draft) {
    profiles.push_back(std::move(draft.entry));
    yaml.push_back(std::move(draft.yaml));
}

bool ProfileChange::replace(const domain::ProfileEntry& source, ProfileDraft draft) {
    const auto it = std::ranges::find(profiles, source.id, &domain::ProfileEntry::id);
    if (it == profiles.end() || it->url != source.url || it->file_name != source.file_name) return false;
    draft.entry.id = it->id;
    draft.entry.name = it->name;
    draft.entry.fusion_role = it->fusion_role;
    draft.entry.update_interval_hours = it->update_interval_hours;
    yaml[static_cast<std::size_t>(it - profiles.begin())] = std::move(draft.yaml);
    *it = std::move(draft.entry);
    return true;
}

void ProfileChange::erase(std::size_t index) {
    const auto offset = static_cast<std::ptrdiff_t>(index);
    profiles.erase(profiles.begin() + offset);
    yaml.erase(yaml.begin() + offset);
}

ProfileStore::ProfileStore(std::filesystem::path data_dir) : data_dir_(std::move(data_dir)) {}

std::unique_lock<std::recursive_mutex> ProfileStore::lock() {
    static std::recursive_mutex storage;
    return std::unique_lock(storage);
}

std::expected<LocalState, std::string> ProfileStore::open(domain::TargetPlatform platform) const {
    const auto guard = lock();
    auto doc = Document::read(data_dir_);
    if (!doc) return std::unexpected(doc.error());
    // The startup owner has the single-instance lock. A previous desktop's
    // job and service lease cannot be used to discover the new core.
    const bool retired = platform == domain::TargetPlatform::Windows &&
                         (doc->root.contains("runtime_protected") || doc->pending());
    if (retired || doc->split_layout) {
        if (retired) {
            doc->root.erase("runtime_protected");
            doc->root.erase("pending_control");
        }
        if (auto migrated = doc->publish(data_dir_); !migrated) return std::unexpected(migrated.error());
    }
    auto local = decode_local_state(*doc, platform);

    // Only collect revisions in the app's namespace, never arbitrary user files.
    // The startup owner holds the desktop instance lock. No candidate is being written.
    std::error_code ec;
    if (!std::filesystem::exists(index_path(), ec)) return local;
    std::filesystem::remove(data_dir_ / "profiles.json", ec);
    std::filesystem::remove(data_dir_ / "runtime_state.json", ec);
    ankerl::unordered_dense::set<std::string> active;
    for (const auto& entry : local.profiles) active.insert(domain::to_lower_ascii(entry.file_name));
    const auto collect = [&](const std::filesystem::path& dir, auto unused) {
        if (!std::filesystem::is_directory(std::filesystem::symlink_status(dir, ec))) return;
        std::filesystem::directory_iterator it(dir, ec);
        const std::filesystem::directory_iterator end;
        while (!ec && it != end) {
            const auto name = cbase::path_to_utf8(it->path().filename());
            if (unused(name) && it->is_regular_file(ec)) std::filesystem::remove(it->path(), ec);
            it.increment(ec);
        }
    };
    collect(profiles_dir(), [&](const std::string& file) {
        return profile_revision_name(file) && !active.contains(domain::to_lower_ascii(file));
    });
    if (platform == domain::TargetPlatform::Android) {
        const auto committed = doc->root.at_or_null("vpn").at_or_null("yaml_file").as_string();
        collect(data_dir_ / "vpn", [&](const std::string& file) {
            return vpn_revision_name(file) && file != committed;
        });
        std::filesystem::remove(data_dir_ / "vpn_session.json", ec);
    }
    return local;
}

std::expected<std::vector<ProfileEntry>, std::string> ProfileStore::list() const {
    const auto guard = lock();
    auto doc = Document::read(data_dir_);
    if (!doc) return std::unexpected(doc.error());
    return std::move(doc->entries);
}

std::expected<std::string, std::string> ProfileStore::read_yaml(std::string_view id) const {
    const auto guard = lock();
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    const auto it = std::ranges::find(*entries, id, &domain::ProfileEntry::id);
    if (it == entries->end()) return std::unexpected(std::format("Profile not found: {}", id));
    return cbase::read_text_file(profile_yaml_path(it->file_name));
}

std::expected<ProfileChange, std::string> ProfileStore::snapshot(const domain::AppSettings& settings) const {
    const auto guard = lock();
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    ProfileChange change{settings, std::move(*entries), {}};
    change.yaml.reserve(change.profiles.size());
    for (const auto& entry : change.profiles) {
        auto yaml = cbase::read_text_file(profile_yaml_path(entry.file_name));
        if (!yaml) return std::unexpected(std::format("Read {}: {}", entry.file_name, yaml.error()));
        change.yaml.push_back(std::move(*yaml));
    }
    return change;
}

std::expected<void, std::string> ProfileStore::commit(
    const ProfileChange& change, const std::vector<ProfileEntry>& expected_profiles,
    bool persist_settings, const SessionUpdate& session) const {
    ProfilePublication publication(data_dir_, change, expected_profiles);
    if (auto staged = publication.stage(); !staged) return staged;
    return publication.publish(persist_settings, session);
}

ProfilePublication::ProfilePublication(
    std::filesystem::path data_dir, const ProfileChange& change, const std::vector<ProfileEntry>& previous)
    : store_(std::move(data_dir)), change_(change), previous_(previous) {}

ProfilePublication::~ProfilePublication() {
    std::error_code ec;
    for (const auto& path : discard_) std::filesystem::remove(path, ec);
}

std::expected<void, std::string> ProfilePublication::stage() {
    if (change_.profiles.size() != change_.yaml.size()) return std::unexpected("Incomplete profile change");
    ankerl::unordered_dense::set<std::string_view> ids;
    ankerl::unordered_dense::set<std::string_view> remaining;
    for (const auto& entry : previous_) remaining.insert(entry.file_name);
    for (std::size_t i = 0; i < change_.profiles.size(); ++i) {
        const auto& entry = change_.profiles[i];
        if (entry.id.empty() || !ids.insert(entry.id).second) return std::unexpected("Invalid profile ID");
        const auto& name = entry.file_name;
        if (remaining.erase(name)) continue;
        if (!profile_revision_name(name)) return std::unexpected("Invalid profile revision");
        const auto path = store_.profile_yaml_path(name);
        std::error_code ec;
        if (std::filesystem::exists(path, ec) || ec) {
            return std::unexpected("Profile revision already exists or is inaccessible");
        }
        if (auto result = cbase::write_text_file_atomic(path, change_.yaml[i]); !result) return result;
        discard_.push_back(path);
    }
    for (const auto name : remaining) retired_.push_back(store_.profile_yaml_path(name));
    return {};
}

std::expected<void, std::string> ProfilePublication::publish(
    bool persist_settings, const SessionUpdate& session) {
    const auto guard = ProfileStore::lock();
    auto doc = Document::read(store_.data_dir());
    if (!doc) return std::unexpected(doc.error());
    if (doc->entries != previous_) return std::unexpected("Profiles changed during the operation");
    doc->root["profiles"] = encode_profiles(change_.profiles);
    if (std::holds_alternative<KernelRuntimeState>(session)) doc->root.erase("pending_control");
    auto saved = doc->publish(store_.data_dir(), session, persist_settings ? &change_.settings : nullptr);
    if (saved) discard_ = std::move(retired_);
    return saved;
}

std::expected<domain::ProfileEntry, std::string> ProfileStore::save_profile(
    std::optional<std::string> id, std::string name, std::optional<std::string> url,
    std::string_view yaml, std::optional<domain::SubscriptionUserInfo> userinfo,
    uint32_t interval, bool permanent) {
    auto draft = prepare_profile(std::move(name), std::move(url), std::string(yaml), std::move(userinfo), interval, permanent);
    const auto guard = lock();
    auto change = snapshot({});
    if (!change) return std::unexpected(change.error());
    const auto previous = change->profiles;
    if (id && !id->empty()) draft.entry.id = *id;
    auto it = std::ranges::find(change->profiles, draft.entry.id, &domain::ProfileEntry::id);
    if (it == change->profiles.end()) {
        change->append(std::move(draft));
        it = std::prev(change->profiles.end());
    } else {
        draft.entry.fusion_role = it->fusion_role;
        *it = std::move(draft.entry);
        change->yaml[static_cast<std::size_t>(it - change->profiles.begin())] = std::move(draft.yaml);
    }
    if (auto saved = commit(*change, previous, false); !saved) return std::unexpected(saved.error());
    return *it;
}

std::expected<void, std::string> ProfileStore::rename_profile(std::string_view id, std::string_view name) {
    const auto guard = lock();
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    auto it = std::ranges::find(*entries, id, &domain::ProfileEntry::id);
    if (it == entries->end()) return std::unexpected("Profile not found");
    it->name = domain::trim_copy(name);
    if (it->name.empty()) return std::unexpected("Profile name cannot be empty");
    return write_index(*entries);
}

std::expected<std::vector<domain::ProfileEntry>, std::string> ProfileStore::update_profile_meta(
    std::string_view id, std::string_view name, std::optional<std::string> url, uint32_t interval) {
    const auto guard = lock();
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    auto it = std::ranges::find(*entries, id, &domain::ProfileEntry::id);
    if (it == entries->end()) return std::unexpected("Profile not found");
    it->name = domain::trim_copy(name);
    if (it->name.empty()) return std::unexpected("Profile name cannot be empty");
    if (url) {
        auto trimmed = domain::trim_copy(*url);
        it->url = trimmed.empty() ? std::nullopt : std::optional(std::move(trimmed));
    }
    it->update_interval_hours = interval;
    if (auto saved = write_index(*entries); !saved) return std::unexpected(saved.error());
    return entries;
}

std::expected<std::vector<domain::ProfileEntry>, std::string> ProfileStore::reorder(size_t from, size_t to) {
    const auto guard = lock();
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    if (from >= entries->size() || to >= entries->size() || from == to) return entries;
    auto item = std::move((*entries)[from]);
    entries->erase(entries->begin() + static_cast<std::ptrdiff_t>(from));
    entries->insert(entries->begin() + static_cast<std::ptrdiff_t>(to), std::move(item));
    if (auto saved = write_index(*entries); !saved) return std::unexpected(saved.error());
    return entries;
}

std::expected<bool, std::string> ProfileStore::delete_profile(std::string_view id) {
    const auto guard = lock();
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    const auto it = std::ranges::find(*entries, id, &domain::ProfileEntry::id);
    if (it == entries->end()) return false;
    const auto path = profile_yaml_path(it->file_name);
    entries->erase(it);
    if (auto saved = write_index(*entries); !saved) return std::unexpected(saved.error());
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return true;
}

bool ProfileHealthUpdate::apply(std::vector<ProfileEntry>& entries) const {
    if (index >= entries.size() || entries[index] != source) return false;
    auto& entry = entries[index];
    if (userinfo) entry.userinfo = userinfo;
    entry.health = health;
    entry.remote_error = remote_error;
    return true;
}

std::expected<void, std::string> ProfileStore::update_profile_health(
    const std::vector<ProfileEntry>& previous, const std::vector<ProfileEntry>& updated) {
    const auto guard = lock();
    auto doc = Document::read(data_dir_);
    if (!doc) return std::unexpected(doc.error());
    if (doc->entries != previous || updated.size() != previous.size()) {
        return std::unexpected("Profiles changed during quota check");
    }
    doc->root["profiles"] = encode_profiles(updated);
    return doc->publish(data_dir_);
}

std::expected<void, std::string> ProfileStore::write_index(
    const std::vector<ProfileEntry>& entries) const {
    auto doc = Document::read(data_dir_);
    if (!doc) return std::unexpected(doc.error());
    doc->root["profiles"] = encode_profiles(entries);
    return doc->publish(data_dir_);
}

std::expected<void, std::string> begin_control_update(
    const std::filesystem::path& dir, ControlUpdate operation) {
    const auto guard = ProfileStore::lock();
    auto doc = Document::read(dir);
    if (!doc) return std::unexpected(doc.error());
    if (doc->pending()) return std::unexpected("The previous command needs reconciliation");
    doc->root["pending_control"] = operation == ControlUpdate::AcquireProxy ? "claim" :
                                   operation == ControlUpdate::ReleaseProxy ? "release" :
                                   operation == ControlUpdate::KernelPatch ? "patch" : "kernel";
    return doc->publish(dir);
}

std::expected<void, std::string> clear_control_update(const std::filesystem::path& dir) {
    const auto guard = ProfileStore::lock();
    auto doc = Document::read(dir);
    if (!doc) return std::unexpected(doc.error());
    doc->root.erase("pending_control");
    return doc->publish(dir);
}

std::expected<LocalState, std::string> load_local_state(
    const std::filesystem::path& data_dir, domain::TargetPlatform platform) {
    const auto guard = ProfileStore::lock();
    auto doc = Document::read(data_dir);
    if (!doc) return std::unexpected(doc.error());
    return decode_local_state(*doc, platform);
}

AppSettings load_settings(const std::filesystem::path& data_dir, domain::TargetPlatform platform) {
    auto local = load_local_state(data_dir, platform);
    return local ? std::move(local->settings) : infra::json::app_settings_from_json({}, platform);
}

std::expected<void, std::string> save_settings(
    const std::filesystem::path& data_dir, const AppSettings& settings, const SessionUpdate& session) {
    const auto guard = ProfileStore::lock();
    auto doc = Document::read(data_dir);
    if (!doc) return std::unexpected(doc.error());
    return doc->publish(data_dir, session, &settings);
}

std::optional<KernelRuntimeState> load_runtime_state(const std::filesystem::path& data_dir) {
    const auto guard = ProfileStore::lock();
    const auto doc = Document::read(data_dir);
    if (!doc) return std::nullopt;
    return read_runtime(*doc);
}

std::expected<void, std::string> save_runtime_state(
    const std::filesystem::path& data_dir, const KernelRuntimeState& state) {
    const auto guard = ProfileStore::lock();
    auto doc = Document::read(data_dir);
    if (!doc) return std::unexpected(doc.error());
    if (!state.running && !doc->root.contains("runtime_protected") && !doc->pending()) return {};
    return doc->publish(data_dir, state);
}

std::expected<void, std::string> clear_runtime_state(const std::filesystem::path& data_dir) {
    return save_runtime_state(data_dir, {});
}

} // namespace cclash::engine
