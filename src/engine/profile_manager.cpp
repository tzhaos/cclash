#include "cclash/engine/profile_manager.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <format>

#include "cbase/crypto.hpp"
#include "cbase/os.hpp"
#include "cbase/update.hpp"
#include "cbase/zip.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"

namespace cclash::engine {

namespace {

constexpr std::string_view kSubscriptionUserAgent = "clash.meta/1.19 (cclash)";
constexpr size_t kMaxSubscriptionBytes = 16 * 1024 * 1024;
constexpr size_t kMaxGeodataBytes = 64 * 1024 * 1024;
constexpr size_t kMinValidGeodataBytes = 64 * 1024;

constexpr std::array<std::pair<const char*, const char*>, 2> kGeodataSources = {{
    {"geoip.metadb", "https://github.com/MetaCubeX/meta-rules-dat/releases/latest/download/geoip.metadb"},
    {"geosite.dat", "https://github.com/MetaCubeX/meta-rules-dat/releases/latest/download/geosite.dat"},
}};

constexpr std::array<std::string_view, 5> kAllowedDownloadHosts = {
    "github.com",
    "api.github.com",
    "objects.githubusercontent.com",
    "release-assets.githubusercontent.com",
    "github-releases.githubusercontent.com",
};

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string generate_profile_id(const std::vector<domain::ProfileEntry>& existing, int64_t now_unix) {
    uint32_t seq = 1;
    while (true) {
        std::string cand = std::format("p{}_{}", now_unix, seq);
        const bool exists = std::any_of(existing.begin(), existing.end(), [&](const domain::ProfileEntry& p) {
            return p.id == cand;
        });
        if (!exists) return cand;
        ++seq;
    }
}

bool is_loopback_url(std::string_view url) noexcept {
    std::string_view rest = domain::trim_sv(url);
    if (rest.starts_with("http://")) rest.remove_prefix(7);
    else if (rest.starts_with("https://")) rest.remove_prefix(8);
    else return false;
    const auto slash = rest.find('/');
    const std::string_view hp = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
    const auto colon = hp.find(':');
    const std::string_view host = (colon == std::string_view::npos) ? hp : hp.substr(0, colon);
    return host == "127.0.0.1" || domain::iequals(host, "localhost");
}

std::atomic<uint64_t> g_precheck_seq{1};

std::expected<void, std::string> precheck_yaml_with_core(
    const std::filesystem::path& data_dir,
    std::string_view yaml_content,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings) {
    std::error_code ec;
    if (!core_exe || !std::filesystem::is_regular_file(*core_exe, ec)) {
        return {};
    }
    std::filesystem::create_directories(data_dir, ec);
    if (ec) return std::unexpected(std::format("Create cclash dir: {}", ec.message()));
    const uint64_t seq = g_precheck_seq.fetch_add(1, std::memory_order_relaxed);
    const auto staged = data_dir / cbase::path_from_utf8(std::format("precheck_{}.yaml", seq));
    const std::string synthesized = synthesize_runtime_yaml(yaml_content, settings, "127.0.0.1:0", "precheck");
    if (auto wr = cbase::write_text_file_atomic(staged, synthesized); !wr) {
        return std::unexpected(std::format("Write precheck YAML: {}", wr.error()));
    }
    auto res = KernelSupervisor::test_config(*core_exe, data_dir, staged);
    std::filesystem::remove(staged, ec);
    return res;
}

bool header_marks_permanent_expire(std::string_view header) noexcept {
    size_t pos = 0;
    while (pos <= header.size()) {
        const size_t semi = header.find(';', pos);
        const std::string_view part =
            (semi == std::string_view::npos) ? header.substr(pos) : header.substr(pos, semi - pos);
        if (const auto eq = part.find('='); eq != std::string_view::npos) {
            const std::string_view key = domain::trim_sv(part.substr(0, eq));
            const std::string_view val = domain::trim_sv(part.substr(eq + 1));
            if (domain::iequals(key, "expire")) {
                int64_t ts = -1;
                const auto [p, ec] = std::from_chars(val.data(), val.data() + val.size(), ts);
                if (ec == std::errc() && p == val.data() + val.size() && ts == 0) {
                    return true;
                }
            }
        }
        if (semi == std::string_view::npos) break;
        pos = semi + 1;
    }
    return false;
}

cbase::UpdateSourceConfig make_update_source_config(
    std::optional<uint16_t> local_proxy_port,
    std::string_view if_none_match_etag = {}) {
    cbase::UpdateSourceConfig cfg;
    cfg.github_owner = std::string(kGithubOwner);
    cfg.github_repo = std::string(kGithubRepo);
    cfg.target_asset_name = std::string(kSetupAssetName);
    cfg.checksums_asset_name = std::string(kChecksumsAssetName);
    cfg.allowed_hosts = {
        "github.com",
        "api.github.com",
        "objects.githubusercontent.com",
        "release-assets.githubusercontent.com",
        "github-releases.githubusercontent.com",
    };
    cfg.user_agent = std::format("cclash/{}", kAppVersion);
    cfg.local_proxy_port = local_proxy_port;
    cfg.timeout_ms = 15000;
    cfg.if_none_match_etag = std::string(if_none_match_etag);
    return cfg;
}

} // namespace

// ============================================================================
// ProfileStore & Settings / Runtime State Persistence
// ============================================================================

ProfileStore::ProfileStore(std::filesystem::path data_dir) : data_dir_(std::move(data_dir)) {}

std::expected<std::vector<domain::ProfileEntry>, std::string> ProfileStore::list() const {
    const auto path = index_path();
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return std::vector<domain::ProfileEntry>{};
    }
    auto raw = cbase::read_text_file(path);
    if (!raw) return std::unexpected(std::format("Read profiles.json: {}", raw.error()));
    auto parsed = infra::json::parse(*raw);
    if (!parsed) return std::unexpected(std::format("Parse profiles.json: {}", parsed.error()));

    std::vector<domain::ProfileEntry> out;
    if (const auto* arr = parsed->at_or_null("profiles").try_array()) {
        out.reserve(arr->size());
        for (const auto& item : *arr) {
            out.push_back(infra::json::profile_entry_from_json(item));
        }
    }
    return out;
}

std::expected<std::string, std::string> ProfileStore::read_yaml(std::string_view id) const {
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    for (const auto& p : *entries) {
        if (p.id == id) {
            auto yaml = cbase::read_text_file(profile_yaml_path(p.file_name));
            if (!yaml) return std::unexpected(std::format("Read profile YAML: {}", yaml.error()));
            return yaml;
        }
    }
    return std::unexpected(std::format("Profile not found: {}", id));
}

std::expected<domain::ProfileEntry, std::string> ProfileStore::save_profile(
    std::optional<std::string> id,
    std::string name,
    std::optional<std::string> url,
    std::string_view yaml_content,
    std::optional<domain::SubscriptionUserInfo> userinfo,
    uint32_t update_interval_hours,
    bool expire_explicit_permanent) {
    std::error_code ec;
    std::filesystem::create_directories(profiles_dir(), ec);
    if (ec) return std::unexpected(std::format("Create profiles dir: {}", ec.message()));

    auto entries_res = list();
    std::vector<domain::ProfileEntry> entries =
        entries_res ? std::move(*entries_res) : std::vector<domain::ProfileEntry>{};

    const int64_t now_unix = current_unix_secs();
    const std::string profile_id =
        (id && !id->empty()) ? std::move(*id) : generate_profile_id(entries, now_unix);
    std::string file_name = std::format("{}.yaml", profile_id);
    const auto yaml_path = profile_yaml_path(file_name);

    if (auto wr = cbase::write_text_file_atomic(yaml_path, yaml_content); !wr) {
        return std::unexpected(wr.error());
    }

    if (!expire_explicit_permanent &&
        (!userinfo || !userinfo->expire_unix || *userinfo->expire_unix <= 0)) {
        if (auto fallback_exp = extract_expiry_unix_from_yaml_nodes(yaml_content)) {
            if (!userinfo) userinfo = domain::SubscriptionUserInfo{};
            userinfo->expire_unix = *fallback_exp;
        }
    }

    std::string display_name = domain::trim_copy(name);
    if (display_name.empty()) display_name = profile_id;

    domain::ProfileEntry entry;
    entry.id = profile_id;
    entry.name = std::move(display_name);
    entry.url = std::move(url);
    entry.file_name = std::move(file_name);
    entry.updated_at_unix = now_unix;
    entry.update_interval_hours = std::max<uint32_t>(1, update_interval_hours);
    entry.userinfo = userinfo;
    entry.node_count = count_yaml_proxies(yaml_content);
    entry.health = evaluate_profile_health(entry.userinfo, yaml_content, now_unix);
    entry.remote_error.reset();

    bool updated = false;
    for (auto& existing : entries) {
        if (existing.id == entry.id) {
            entry.fusion_role = existing.fusion_role;
            existing = entry;
            updated = true;
            break;
        }
    }
    if (!updated) {
        entries.push_back(entry);
    }

    if (auto wi = write_index(entries); !wi) {
        return std::unexpected(wi.error());
    }
    return entry;
}

std::expected<void, std::string> ProfileStore::rename_profile(
    std::string_view id,
    std::string_view new_name) {
    new_name = domain::trim_sv(new_name);
    if (new_name.empty()) {
        return std::unexpected("Profile name cannot be empty");
    }
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    bool found = false;
    for (auto& p : *entries) {
        if (p.id == id) {
            p.name = std::string(new_name);
            found = true;
            break;
        }
    }
    if (!found) return std::unexpected(std::format("Profile not found: {}", id));
    return write_index(*entries);
}

std::expected<std::vector<domain::ProfileEntry>, std::string> ProfileStore::update_profile_meta(
    std::string_view id,
    std::string_view new_name,
    std::optional<std::string> new_url,
    uint32_t interval_hours) {
    new_name = domain::trim_sv(new_name);
    if (new_name.empty()) {
        return std::unexpected("Profile name cannot be empty");
    }
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    bool found = false;
    for (auto& p : *entries) {
        if (p.id == id) {
            p.name = std::string(new_name);
            if (new_url) {
                const std::string_view u = domain::trim_sv(*new_url);
                p.url = u.empty() ? std::nullopt : std::optional<std::string>(std::string(u));
            }
            p.update_interval_hours = interval_hours;
            found = true;
            break;
        }
    }
    if (!found) return std::unexpected(std::format("Profile not found: {}", id));
    if (auto wi = write_index(*entries); !wi) return std::unexpected(wi.error());
    return entries;
}

std::expected<std::vector<domain::ProfileEntry>, std::string> ProfileStore::reorder(size_t from, size_t to) {
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    if (from >= entries->size() || to >= entries->size() || from == to) {
        return entries;
    }
    auto item = std::move((*entries)[from]);
    entries->erase(entries->begin() + static_cast<ptrdiff_t>(from));
    entries->insert(entries->begin() + static_cast<ptrdiff_t>(to), std::move(item));
    if (auto wi = write_index(*entries); !wi) return std::unexpected(wi.error());
    return entries;
}

std::expected<std::vector<domain::ProfileEntry>, std::string> ProfileStore::refresh_local_meta(
    std::string_view id) {
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    bool found = false;
    for (auto& p : *entries) {
        if (p.id == id) {
            auto raw = cbase::read_text_file(profile_yaml_path(p.file_name));
            if (!raw) return std::unexpected(std::format("Read profile YAML: {}", raw.error()));
            p.node_count = count_yaml_proxies(*raw);
            p.updated_at_unix = current_unix_secs();
            found = true;
            break;
        }
    }
    if (!found) return std::unexpected(std::format("Profile not found: {}", id));
    if (auto wi = write_index(*entries); !wi) return std::unexpected(wi.error());
    return entries;
}

std::expected<std::vector<domain::ProfileEntry>, std::string> ProfileStore::set_fusion_role(
    std::string_view id,
    domain::SubscriptionFusionRole role) {
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    bool found = false;
    for (auto& p : *entries) {
        if (p.id == id) {
            p.fusion_role = role;
            found = true;
            break;
        }
    }
    if (!found) return std::unexpected(std::format("Profile not found: {}", id));
    if (auto wi = write_index(*entries); !wi) return std::unexpected(wi.error());
    return entries;
}

std::expected<std::vector<domain::ProfileEntry>, std::string> ProfileStore::update_profile_health(
    std::string_view id,
    const std::optional<domain::SubscriptionUserInfo>& userinfo,
    const domain::ProfileHealthStatus& health,
    const std::optional<std::string>& remote_error) {
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    bool found = false;
    for (auto& p : *entries) {
        if (p.id == id) {
            if (userinfo) p.userinfo = userinfo;
            p.health = health;
            p.remote_error = remote_error;
            found = true;
            break;
        }
    }
    if (!found) return std::unexpected(std::format("Profile not found: {}", id));
    if (auto wi = write_index(*entries); !wi) return std::unexpected(wi.error());
    return entries;
}

std::expected<bool, std::string> ProfileStore::delete_profile(std::string_view id) {
    auto entries = list();
    if (!entries) return std::unexpected(entries.error());
    const auto it = std::find_if(entries->begin(), entries->end(), [&](const domain::ProfileEntry& p) {
        return p.id == id;
    });
    if (it == entries->end()) return false;
    const auto yaml_path = profile_yaml_path(it->file_name);
    entries->erase(it);
    std::error_code ec;
    std::filesystem::remove(yaml_path, ec);
    if (auto wi = write_index(*entries); !wi) return std::unexpected(wi.error());
    return true;
}

std::expected<void, std::string> ProfileStore::write_index(
    const std::vector<domain::ProfileEntry>& entries) const {
    std::error_code ec;
    std::filesystem::create_directories(data_dir_, ec);
    if (ec) return std::unexpected(std::format("Create clash dir: {}", ec.message()));
    infra::json::Value arr = infra::json::Value::array();
    for (const auto& e : entries) {
        arr.push_back(infra::json::to_json(e));
    }
    const infra::json::Value root = infra::json::Value::object({{"profiles", std::move(arr)}});
    return cbase::write_text_file_atomic(index_path(), root.dump(2));
}

domain::AppSettings load_settings(const std::filesystem::path& data_dir, domain::TargetPlatform platform) {
    const auto settings_path = data_dir / "settings.json";
    std::error_code ec;
    if (!std::filesystem::exists(settings_path, ec)) {
        auto st = infra::json::app_settings_from_json({}, platform);
        st.language = domain::Language::System;
        st.localize_terms = cbase::is_system_locale_zh();
        return st;
    }
    auto raw = cbase::read_text_file(settings_path);
    if (!raw) return infra::json::app_settings_from_json({}, platform);
    auto parsed = infra::json::parse(*raw);
    if (!parsed || !parsed->is_object()) return infra::json::app_settings_from_json({}, platform);
    domain::AppSettings s = infra::json::app_settings_from_json(*parsed, platform);
    // Existing users upgrading from an earlier settings.json without onboarding_completed skip OOBE.
    if (!parsed->contains("onboarding_completed")) {
        s.onboarding_completed = true;
    }
    return s;
}

std::expected<void, std::string> save_settings(
    const std::filesystem::path& data_dir,
    const domain::AppSettings& settings) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir, ec);
    if (ec) return std::unexpected(std::format("Create cclash data dir: {}", ec.message()));
    return cbase::write_text_file_atomic(data_dir / "settings.json", infra::json::to_json(settings).dump(2));
}

std::filesystem::path runtime_state_path(const std::filesystem::path& data_dir) {
    return data_dir / "runtime_state.json";
}

std::optional<domain::KernelRuntimeState> load_runtime_state(const std::filesystem::path& data_dir) {
    auto raw = cbase::read_text_file(runtime_state_path(data_dir));
    if (!raw) return std::nullopt;
    auto parsed = infra::json::parse(*raw);
    if (!parsed) return std::nullopt;
    return infra::json::runtime_state_from_json(*parsed);
}

std::expected<void, std::string> save_runtime_state(
    const std::filesystem::path& data_dir,
    const domain::KernelRuntimeState& state) {
    std::error_code ec;
    std::filesystem::create_directories(data_dir, ec);
    if (ec) return std::unexpected(std::format("Create cclash data dir: {}", ec.message()));
    return cbase::write_text_file_atomic(runtime_state_path(data_dir), infra::json::to_json(state).dump(2));
}

std::expected<void, std::string> clear_runtime_state(const std::filesystem::path& data_dir) {
    const auto p = runtime_state_path(data_dir);
    std::error_code ec;
    if (!std::filesystem::exists(p, ec)) return {};
    if (!std::filesystem::remove(p, ec) && ec) {
        return std::unexpected(std::format("Remove runtime_state.json: {}", ec.message()));
    }
    return {};
}

// ============================================================================
// Pure in-memory miniz Backup ZIP Export / Import (zero tar.exe subprocesses!)
// ============================================================================

std::expected<void, std::string> export_backup_zip(
    const std::filesystem::path& data_dir,
    const std::filesystem::path& dest_zip_path) {
    std::error_code ec;
    struct OwnedEntry {
        std::string name;
        std::vector<uint8_t> bytes;
    };
    std::vector<OwnedEntry> owned;

    auto add_string = [&](std::string name, std::string_view text) {
        std::vector<uint8_t> b(text.size());
        if (!text.empty()) {
            std::copy(text.begin(), text.end(), reinterpret_cast<char*>(b.data()));
        }
        owned.push_back(OwnedEntry{std::move(name), std::move(b)});
    };

    if (auto raw = cbase::read_binary_file(data_dir / "settings.json")) {
        owned.push_back(OwnedEntry{"settings.json", std::move(*raw)});
    } else {
        add_string("settings.json", infra::json::to_json(domain::AppSettings{}).dump(2));
    }

    if (auto raw = cbase::read_binary_file(data_dir / "profiles.json")) {
        owned.push_back(OwnedEntry{"profiles.json", std::move(*raw)});
    } else {
        add_string("profiles.json", "{\"profiles\":[]}");
    }

    const auto profiles_dir_src = data_dir / "profiles";
    if (std::filesystem::is_directory(profiles_dir_src, ec)) {
        for (const auto& entry : std::filesystem::directory_iterator(profiles_dir_src, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string ext_u8 = cbase::path_to_utf8(entry.path().extension());
            if (domain::iequals(ext_u8, ".yaml") || domain::iequals(ext_u8, ".yml")) {
                if (auto raw = cbase::read_binary_file(entry.path())) {
                    owned.push_back(OwnedEntry{
                        std::format("profiles/{}", cbase::path_to_utf8(entry.path().filename())),
                        std::move(*raw),
                    });
                }
            }
        }
    }

    std::vector<cbase::ZipEntryView> views;
    views.reserve(owned.size());
    for (const auto& item : owned) {
        views.push_back(cbase::ZipEntryView{item.name, item.bytes});
    }
    return cbase::write_zip_file(dest_zip_path, views);
}

std::expected<void, std::string> import_backup_zip(
    const std::filesystem::path& src_zip_path,
    const std::filesystem::path& data_dir) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(src_zip_path, ec)) {
        return std::unexpected("Backup zip not found");
    }

    auto files = cbase::extract_zip_file_to_map(src_zip_path);
    if (!files) {
        return std::unexpected(std::format("Backup extract failed: {}", files.error()));
    }

    const auto it_settings = files->find("settings.json");
    const auto it_profiles = files->find("profiles.json");
    const bool has_settings = (it_settings != files->end());
    const bool has_profiles = (it_profiles != files->end());
    if (!has_settings && !has_profiles) {
        return std::unexpected("Backup archive does not contain settings.json or profiles.json");
    }

    auto as_sv = [](const std::vector<uint8_t>& b) {
        return std::string_view(reinterpret_cast<const char*>(b.data()), b.size());
    };

    if (has_profiles && !infra::json::parse(as_sv(it_profiles->second))) {
        return std::unexpected("Invalid profiles.json in backup");
    }
    if (has_settings && !infra::json::parse(as_sv(it_settings->second))) {
        return std::unexpected("Invalid settings.json in backup");
    }

    std::filesystem::create_directories(data_dir / "profiles", ec);

    // Atomically restore profiles/*.yaml first
    for (const auto& [name, bytes] : *files) {
        if (name.starts_with("profiles/") && name.size() > 9 && name.find('/', 9) == std::string::npos) {
            const std::string_view fname = std::string_view(name).substr(9);
            if (auto wr = cbase::write_binary_file_atomic(data_dir / "profiles" / cbase::path_from_utf8(fname), bytes); !wr) {
                return std::unexpected(std::format("Failed restoring profile '{}': {}", fname, wr.error()));
            }
        }
    }

    if (has_profiles) {
        if (auto wr = cbase::write_binary_file_atomic(data_dir / "profiles.json", it_profiles->second); !wr) {
            return std::unexpected(std::format("Failed restoring profiles.json: {}", wr.error()));
        }
    }

    if (has_settings) {
        if (auto wr = cbase::write_binary_file_atomic(data_dir / "settings.json", it_settings->second); !wr) {
            return std::unexpected(std::format("Failed restoring settings.json: {}", wr.error()));
        }
    }

    return {};
}

// ============================================================================
// Subscriptions, Exit IP & GeoData
// ============================================================================

std::expected<FetchedSubscription, std::string> fetch_subscription_url(
    std::string_view url,
    uint32_t timeout_secs) {
    const std::string trimmed = domain::trim_copy(url);
    if (!trimmed.starts_with("http://") && !trimmed.starts_with("https://")) {
        return std::unexpected("Subscription URL must start with http:// or https://");
    }

    infra::HttpRequest req;
    req.method = "GET";
    req.url = trimmed;
    req.headers.emplace_back("User-Agent", std::string(kSubscriptionUserAgent));
    req.proxy_kind = is_loopback_url(trimmed) ? infra::HttpProxyKind::BypassProxy : infra::HttpProxyKind::SystemDefault;
    req.timeout_ms = std::max<uint32_t>(5, timeout_secs) * 1000;
    req.max_response_bytes = kMaxSubscriptionBytes;

    auto resp = infra::http_request(req);
    if (!resp) {
        return std::unexpected(std::format("Failed to download subscription: {}", resp.error().message));
    }
    if (resp->status_code < 200 || resp->status_code >= 300) {
        return std::unexpected(std::format("Subscription server returned HTTP {}", resp->status_code));
    }

    std::string yaml_body = std::move(resp->body);
    if (auto converted = try_convert_uri_subscription_to_yaml(yaml_body)) {
        yaml_body = std::move(*converted);
    }
    if (auto valid = validate_clash_yaml(yaml_body); !valid) {
        return std::unexpected(valid.error());
    }

    FetchedSubscription out;
    out.yaml = std::move(yaml_body);
    if (auto ui_hdr = resp->get_header("Subscription-Userinfo")) {
        out.expire_explicit_permanent = header_marks_permanent_expire(*ui_hdr);
        out.userinfo = domain::parse_subscription_userinfo(*ui_hdr);
    }
    const auto cd = resp->get_header("Content-Disposition");
    out.suggested_name = extract_profile_name(
        cd ? std::optional<std::string_view>(*cd) : std::nullopt,
        trimmed);
    out.update_interval_hours = 24;
    if (auto iv_hdr = resp->get_header("Profile-Update-Interval")) {
        try {
            const unsigned long h = std::stoul(domain::trim_copy(*iv_hdr));
            if (h > 0) out.update_interval_hours = static_cast<uint32_t>(h);
        } catch (...) {
        }
    }
    return out;
}

std::expected<domain::ProfileEntry, std::string> import_remote_profile(
    ProfileStore& store,
    std::optional<std::string_view> name_override,
    std::string_view url,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings) {
    auto fetched = fetch_subscription_url(url, 20);
    if (!fetched) return std::unexpected(fetched.error());
    if (auto chk = precheck_yaml_with_core(store.data_dir(), fetched->yaml, core_exe, settings); !chk) {
        return std::unexpected(chk.error());
    }
    std::string name = fetched->suggested_name;
    if (name_override) {
        std::string ov = domain::trim_copy(*name_override);
        if (!ov.empty()) name = std::move(ov);
    }
    return store.save_profile(
        std::nullopt,
        std::move(name),
        domain::trim_copy(url),
        fetched->yaml,
        fetched->userinfo,
        fetched->update_interval_hours,
        fetched->expire_explicit_permanent);
}

std::expected<domain::ProfileEntry, std::string> update_remote_profile(
    ProfileStore& store,
    std::string_view profile_id,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings) {
    auto entries = store.list();
    if (!entries) return std::unexpected(entries.error());

    std::optional<domain::ProfileEntry> existing;
    for (const auto& p : *entries) {
        if (p.id == profile_id) {
            existing = p;
            break;
        }
    }
    if (!existing) {
        return std::unexpected(std::format("Profile not found: {}", profile_id));
    }
    if (!existing->url || domain::trim_sv(*existing->url).empty()) {
        return std::unexpected("Local profile has no remote subscription URL");
    }

    auto fetched = fetch_subscription_url(*existing->url, 20);
    if (!fetched) return std::unexpected(fetched.error());
    if (auto chk = precheck_yaml_with_core(store.data_dir(), fetched->yaml, core_exe, settings); !chk) {
        return std::unexpected(chk.error());
    }
    return store.save_profile(
        existing->id,
        existing->name,
        existing->url,
        fetched->yaml,
        fetched->userinfo ? fetched->userinfo : existing->userinfo,
        fetched->update_interval_hours,
        fetched->expire_explicit_permanent);
}

std::expected<domain::ProfileEntry, std::string> import_local_yaml_profile(
    ProfileStore& store,
    const std::filesystem::path& src_path,
    std::optional<std::string_view> name_override,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings) {
    auto yaml = cbase::read_text_file(src_path);
    if (!yaml) return std::unexpected(std::format("Read local YAML: {}", yaml.error()));
    if (auto converted = try_convert_uri_subscription_to_yaml(*yaml)) {
        *yaml = std::move(*converted);
    }
    if (auto valid = validate_clash_yaml(*yaml); !valid) {
        return std::unexpected(valid.error());
    }
    if (auto chk = precheck_yaml_with_core(store.data_dir(), *yaml, core_exe, settings); !chk) {
        return std::unexpected(chk.error());
    }
    std::string fallback_name = cbase::path_to_utf8(src_path.stem());
    if (domain::trim_sv(fallback_name).empty()) fallback_name = "Local Profile";
    std::string name = fallback_name;
    if (name_override) {
        std::string ov = domain::trim_copy(*name_override);
        if (!ov.empty()) name = std::move(ov);
    }
    return store.save_profile(std::nullopt, std::move(name), std::nullopt, *yaml, std::nullopt, 24);
}

std::optional<domain::ExitIpInfo> parse_exit_ip_json(const infra::json::Value& v, uint32_t latency_ms) {
    if (!v.is_object()) return std::nullopt;
    std::string ip = domain::trim_copy(v.at_or_null("ip").as_string());
    if (ip.empty()) return std::nullopt;

    std::string cc;
    if (const auto* p = v.find("country_code"); p && p->is_string()) {
        cc = domain::to_upper_ascii(domain::trim_sv(p->as_string()));
    } else if (const auto* p2 = v.find("country"); p2 && p2->is_string()) {
        std::string cand = domain::to_upper_ascii(domain::trim_sv(p2->as_string()));
        if (cand.size() <= 3) cc = std::move(cand);
    }
    if (cc.size() > 3) cc.clear();

    std::string country = domain::trim_copy(v.at_or_null("country").as_string());
    std::string city = domain::trim_copy(v.at_or_null("city").as_string());
    std::string isp;
    if (const auto* conn = v.find("connection"); conn && conn->is_object()) {
        if (const auto* i = conn->find("isp"); i && i->is_string()) isp = domain::trim_copy(i->as_string());
        if (isp.empty()) {
            if (const auto* o = conn->find("org"); o && o->is_string()) isp = domain::trim_copy(o->as_string());
        }
    }
    if (isp.empty()) {
        isp = domain::trim_copy(v.at_or_null("org").as_string());
    }

    return domain::ExitIpInfo{
        std::move(ip),
        std::move(cc),
        std::move(country),
        std::move(city),
        std::move(isp),
        latency_ms,
    };
}

std::expected<domain::ExitIpInfo, std::string> probe_exit_ip(uint16_t mixed_port) {
    constexpr std::array<const char*, 2> kEndpoints = {
        "https://ipwho.is/",
        "https://ipinfo.io/json",
    };
    std::string last_err = "Exit IP probe failed";
    for (const char* url : kEndpoints) {
        infra::HttpRequest req;
        req.method = "GET";
        req.url = url;
        req.headers.emplace_back("User-Agent", "cclash/0.2.1");
        req.headers.emplace_back("Accept", "application/json");
        req.timeout_ms = 10000;
        req.max_response_bytes = 64 * 1024;
        if (mixed_port > 0) {
            req.proxy_kind = infra::HttpProxyKind::NamedProxy;
            req.proxy_host_port = std::format("127.0.0.1:{}", mixed_port);
        } else {
            req.proxy_kind = infra::HttpProxyKind::SystemDefault;
        }

        const auto t0 = std::chrono::steady_clock::now();
        auto resp = infra::http_request(req);
        const auto elapsed = static_cast<uint32_t>(
            std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0)
                .count());
        if (resp && resp->status_code >= 200 && resp->status_code < 300) {
            if (auto parsed = infra::json::parse(resp->body)) {
                if (auto info = parse_exit_ip_json(*parsed, elapsed)) {
                    return *info;
                }
            }
            last_err = std::format("Unexpected JSON payload from {}", url);
        } else if (!resp) {
            last_err = std::format("{}: {}", url, resp.error().message);
        } else {
            last_err = std::format("{}: HTTP {}", url, resp->status_code);
        }
    }
    return std::unexpected(last_err);
}

std::expected<size_t, std::string> update_geodata_files(
    const std::filesystem::path& data_dir,
    uint16_t mixed_port) {
    size_t updated = 0;
    for (const auto& [file_name, url] : kGeodataSources) {
        auto fetch_one = [&](bool use_proxy) {
            infra::HttpRequest req;
            req.method = "GET";
            req.url = url;
            req.headers.emplace_back("User-Agent", "cclash/0.2.1");
            req.timeout_ms = 45000;
            req.max_response_bytes = kMaxGeodataBytes;
            if (use_proxy && mixed_port > 0) {
                req.proxy_kind = infra::HttpProxyKind::NamedProxy;
                req.proxy_host_port = std::format("127.0.0.1:{}", mixed_port);
            } else {
                req.proxy_kind = infra::HttpProxyKind::BypassProxy;
            }
            return infra::http_request(req);
        };

        auto resp = (mixed_port > 0) ? fetch_one(true) : fetch_one(false);
        if ((!resp || resp->status_code < 200 || resp->status_code >= 300) && mixed_port > 0) {
            resp = fetch_one(false);
        }
        const std::string fname_utf8(file_name);
        if (!resp) {
            return std::unexpected(std::format("Failed downloading {}: {}", fname_utf8, resp.error().message));
        }
        if (resp->status_code < 200 || resp->status_code >= 300) {
            return std::unexpected(std::format("Failed downloading {}: HTTP {}", fname_utf8, resp->status_code));
        }
        if (resp->body.size() < kMinValidGeodataBytes) {
            return std::unexpected(std::format("Downloaded {} is unexpectedly small ({} bytes)",
                                               fname_utf8, resp->body.size()));
        }
        if (auto wr = cbase::write_text_file_atomic(data_dir / cbase::path_from_utf8(fname_utf8), resp->body); !wr) {
            return std::unexpected(std::format("Failed saving {}: {}", fname_utf8, wr.error()));
        }
        ++updated;
    }
    return updated;
}

// ============================================================================
// GitHub Release Updater
// ============================================================================

std::optional<std::tuple<uint64_t, uint64_t, uint64_t>> parse_semver(std::string_view raw) {
    std::string_view sv = domain::trim_sv(raw);
    while (!sv.empty() && (sv.front() == 'v' || sv.front() == 'V')) sv.remove_prefix(1);
    if (const auto sep = sv.find_first_of("-+"); sep != std::string_view::npos) {
        sv = sv.substr(0, sep);
    }
    if (sv.empty()) return std::nullopt;

    auto parse_u64 = [](std::string_view part) -> std::optional<uint64_t> {
        if (part.empty()) return std::nullopt;
        uint64_t val = 0;
        const auto [p, ec] = std::from_chars(part.data(), part.data() + part.size(), val);
        if (ec != std::errc() || p != part.data() + part.size()) return std::nullopt;
        return val;
    };

    const auto d1 = sv.find('.');
    if (d1 == std::string_view::npos) {
        const auto maj = parse_u64(sv);
        if (!maj) return std::nullopt;
        return std::make_tuple(*maj, 0ULL, 0ULL);
    }
    const auto maj = parse_u64(sv.substr(0, d1));
    if (!maj) return std::nullopt;
    const std::string_view rest = sv.substr(d1 + 1);
    const auto d2 = rest.find('.');
    if (d2 == std::string_view::npos) {
        const auto min = parse_u64(rest);
        if (!min) return std::nullopt;
        return std::make_tuple(*maj, *min, 0ULL);
    }
    const auto min = parse_u64(rest.substr(0, d2));
    const auto pat = parse_u64(rest.substr(d2 + 1));
    if (!min || !pat) return std::nullopt;
    return std::make_tuple(*maj, *min, *pat);
}

bool is_newer_version(std::string_view current, std::string_view candidate) {
    return cbase::compare_semver(current, candidate) < 0;
}

bool is_allowed_release_url(std::string_view url) {
    const std::string_view t = domain::trim_sv(url);
    if (!t.starts_with("https://")) return false;
    const std::string_view rest = t.substr(8);
    const auto slash = rest.find('/');
    const std::string_view authority = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
    if (authority.empty() || authority.find('@') != std::string_view::npos) return false;
    const auto colon = authority.find(':');
    const std::string_view host = (colon == std::string_view::npos) ? authority : authority.substr(0, colon);
    for (auto allowed : kAllowedDownloadHosts) {
        if (domain::iequals(host, allowed)) return true;
    }
    return false;
}

std::optional<std::string> parse_sha256_for_asset(
    std::string_view manifest,
    std::string_view asset_name) {
    return cbase::parse_sha256sums_for_asset(manifest, asset_name);
}

std::expected<domain::UpdateCheckResult, std::string> check_github_release(
    std::string_view current_version,
    std::optional<uint16_t> local_proxy_port,
    std::string_view if_none_match_etag) {
    const auto cfg = make_update_source_config(local_proxy_port, if_none_match_etag);
    auto res = cbase::check_for_update(cfg, current_version);
    if (!res) return std::unexpected(res.error());

    domain::UpdateCheckResult out;
    out.available = res->available;
    out.not_modified = res->not_modified;
    out.current_version = std::move(res->current_version);
    out.latest_version = std::move(res->latest_version);
    out.etag = std::move(res->etag);
    if (out.not_modified) {
        return out;
    }
    if (res->available && res->release && !res->release->download_url.empty()) {
        if (!is_allowed_release_url(res->release->download_url)) {
            return std::unexpected("Release asset URL is not hosted on GitHub");
        }
        domain::ReleaseUpdateInfo u;
        u.version = res->release->version;
        u.tag_name = res->release->tag_name;
        u.html_url = is_allowed_release_url(res->release->html_url)
                         ? res->release->html_url
                         : std::string(kGithubReleasesPage);
        u.notes = res->release->notes;
        u.asset_name = res->release->asset_name;
        u.download_url = res->release->download_url;
        u.asset_size = res->release->asset_size;
        if (!res->release->checksums_url.empty() && is_allowed_release_url(res->release->checksums_url)) {
            u.checksums_url = res->release->checksums_url;
        }
        out.update = std::move(u);
    } else if (res->available) {
        return std::unexpected(std::format("Release {} does not contain {}", out.latest_version, kSetupAssetName));
    }
    return out;
}

std::optional<std::filesystem::path> find_verified_cached_installer(
    const domain::ReleaseUpdateInfo& info,
    const std::filesystem::path& updates_dir,
    std::optional<uint16_t> local_proxy_port) {
    if (info.asset_name.empty() || !info.checksums_url || info.checksums_url->empty()) {
        return std::nullopt;
    }
    if (!is_allowed_release_url(*info.checksums_url)) {
        return std::nullopt;
    }
    const auto candidate = updates_dir / cbase::path_from_utf8(info.asset_name);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(candidate, ec)) {
        return std::nullopt;
    }

    const auto cfg = make_update_source_config(local_proxy_port);
    cbase::ReleaseInfo rel;
    rel.version = info.version;
    rel.tag_name = info.tag_name;
    rel.html_url = info.html_url;
    rel.notes = info.notes;
    rel.asset_name = info.asset_name;
    rel.download_url = info.download_url;
    rel.asset_size = info.asset_size;
    rel.checksums_url = *info.checksums_url;

    auto expected_sha = cbase::fetch_expected_asset_sha256(cfg, rel);
    if (!expected_sha) return std::nullopt;
    auto actual_sha = cbase::sha256_file_hex(candidate);
    if (!actual_sha) return std::nullopt;
    if (!domain::iequals(*actual_sha, *expected_sha)) {
        return std::nullopt;
    }
    return candidate;
}

std::expected<std::filesystem::path, std::string> download_verified_installer(
    const domain::ReleaseUpdateInfo& info,
    const std::filesystem::path& updates_dir,
    std::optional<uint16_t> local_proxy_port,
    const std::atomic<bool>& cancel,
    const std::function<void(uint64_t downloaded, uint64_t total)>& on_progress) {
    if (!is_allowed_release_url(info.download_url)) {
        return std::unexpected("Blocked non-GitHub installer URL");
    }
    const auto cfg = make_update_source_config(local_proxy_port);
    cbase::ReleaseInfo rel;
    rel.version = info.version;
    rel.tag_name = info.tag_name;
    rel.html_url = info.html_url;
    rel.notes = info.notes;
    rel.asset_name = info.asset_name;
    rel.download_url = info.download_url;
    rel.asset_size = info.asset_size;
    rel.checksums_url = info.checksums_url.value_or("");
    return cbase::download_verified_update(cfg, rel, updates_dir, on_progress, &cancel);
}

} // namespace cclash::engine
