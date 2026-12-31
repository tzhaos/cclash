#include "cclash/engine/profile_manager.hpp"

#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <format>
#include <iterator>

#include <ankerl/unordered_dense.h>

#include "archive_settings.hpp"
#include "cbase/crypto.hpp"
#include "cbase/os.hpp"
#include "cbase/update.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/kernel_supervisor.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"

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

bool is_loopback_url(std::string_view url) noexcept {
    std::string_view rest = domain::trim_sv(url);
    if (rest.starts_with("http://")) rest.remove_prefix(7);
    else if (rest.starts_with("https://")) rest.remove_prefix(8);
    else return false;
    const auto slash = rest.find('/');
    const std::string_view hp = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
    if (hp.starts_with("[::1]")) return true;
    const auto colon = hp.find(':');
    const std::string_view host = (colon == std::string_view::npos) ? hp : hp.substr(0, colon);
    return host == "127.0.0.1" || domain::iequals(host, "localhost");
}

std::expected<void, std::string> validate_profile(
    const std::filesystem::path& data_dir,
    std::string_view yaml_content,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings) {
    if (!core_exe || core_exe->empty()) return validate_clash_yaml(yaml_content);
    const auto report = run_shadow_canary_probe(*core_exe, data_dir, yaml_content, settings, {}, false);
    if (!report.syntax_ok) return std::unexpected(report.failure_reason);
    return {};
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
// Profile preparation
// ============================================================================

std::string next_yaml_file_name() {
    static std::atomic<uint64_t> sequence{0};
    return std::format("cclash-rev-{}_{}.yaml", std::chrono::system_clock::now().time_since_epoch().count(),
                       sequence.fetch_add(1, std::memory_order_relaxed));
}

ProfileDraft prepare_profile(
    std::string name, std::optional<std::string> url, std::string yaml,
    std::optional<domain::SubscriptionUserInfo> userinfo, uint32_t interval, bool permanent) {
    if (!permanent && (!userinfo || !userinfo->expire_unix || *userinfo->expire_unix <= 0)) {
        if (auto expiry = extract_expiry_unix_from_yaml_nodes(yaml)) {
            if (!userinfo) userinfo.emplace();
            userinfo->expire_unix = *expiry;
        }
    }
    domain::ProfileEntry entry;
    entry.file_name = next_yaml_file_name();
    entry.id = entry.file_name.substr(0, entry.file_name.size() - 5);
    entry.name = domain::trim_copy(name);
    if (entry.name.empty()) entry.name = entry.id;
    entry.url = std::move(url);
    entry.updated_at_unix = current_unix_secs();
    entry.update_interval_hours = std::max(1u, interval);
    entry.userinfo = std::move(userinfo);
    entry.node_count = count_yaml_proxies(yaml);
    entry.health = evaluate_profile_health(entry.userinfo, yaml, entry.updated_at_unix);
    return {std::move(entry), std::move(yaml)};
}

// ============================================================================
// Manual backup ZIPs
// ============================================================================

std::expected<void, std::string> export_backup_zip(
    const std::filesystem::path& data_dir, const std::filesystem::path& dest_zip_path) {
    auto snapshot = [&]() -> std::expected<ProfileChange, std::string> {
        const auto guard = ProfileStore::lock();
        auto local = load_local_state(data_dir);
        if (!local) return std::unexpected(local.error());
        return ProfileStore(data_dir).snapshot(local->settings);
    }();
    if (!snapshot) return std::unexpected(snapshot.error());
    auto bytes = build_profile_archive(*snapshot, true);
    if (!bytes) return std::unexpected(bytes.error());
    return cbase::write_binary_file_atomic(dest_zip_path, *bytes);
}

std::expected<void, std::string> import_backup_zip(
    const std::filesystem::path& src_zip_path, const std::filesystem::path& data_dir) {
    const auto bytes = cbase::read_binary_file(src_zip_path);
    if (!bytes) return std::unexpected(bytes.error());
    auto runtime_lock = infra::RuntimeLock::acquire();
    if (!runtime_lock) return std::unexpected(runtime_lock.error());
    const auto guard = ProfileStore::lock();
    auto local = load_local_state(data_dir);
    if (!local) return std::unexpected(local.error());
    if (local->runtime) return std::unexpected("Restore running configurations through the session");
    const ProfileStore store(data_dir);
    auto change = prepare_profile_archive(data_dir, *bytes, local->settings,
        local->has_settings ? ArchiveScope::Manual : ArchiveScope::FirstInstall);
    if (!change) return std::unexpected(change.error());
    return store.commit(*change, local->profiles, true, VpnRevision{});
}

// ============================================================================
// Subscriptions, Exit IP & GeoData
// ============================================================================

std::expected<ProfileDraft, std::string> fetch_remote_profile(
    std::string_view url,
    const std::filesystem::path& data_dir,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings,
    const std::optional<domain::SubscriptionUserInfo>& previous_info) {
    const std::string trimmed = domain::trim_copy(url);
    if (!trimmed.starts_with("http://") && !trimmed.starts_with("https://")) {
        return std::unexpected("Subscription URL must start with http:// or https://");
    }

    infra::HttpRequest req;
    req.method = "GET";
    req.url = trimmed;
    req.headers.emplace_back("User-Agent", std::string(kSubscriptionUserAgent));
    req.proxy_kind = is_loopback_url(trimmed) ? infra::HttpProxyKind::BypassProxy : infra::HttpProxyKind::SystemDefault;
    req.timeout_ms = 20000;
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
    if (auto valid = validate_profile(data_dir, yaml_body, core_exe, settings); !valid) {
        return std::unexpected(valid.error());
    }

    auto userinfo = previous_info;
    bool permanent = false;
    if (auto ui_hdr = resp->get_header("Subscription-Userinfo")) {
        permanent = header_marks_permanent_expire(*ui_hdr);
        if (auto parsed = domain::parse_subscription_userinfo(*ui_hdr)) userinfo = *parsed;
    }
    const auto cd = resp->get_header("Content-Disposition");
    auto name = extract_profile_name(cd ? std::optional<std::string_view>(*cd) : std::nullopt, trimmed);
    uint32_t interval = 24;
    if (auto iv_hdr = resp->get_header("Profile-Update-Interval")) {
        const auto value = domain::trim_sv(*iv_hdr);
        uint32_t hours = 0;
        const auto end = value.data() + value.size();
        const auto [ptr, ec] = std::from_chars(value.data(), end, hours);
        if (ec == std::errc{} && ptr == end && hours > 0) {
            interval = hours;
        }
    }
    return prepare_profile(std::move(name), trimmed, std::move(yaml_body), std::move(userinfo), interval, permanent);
}

std::expected<domain::ProfileEntry, std::string> import_remote_profile(
    ProfileStore& store, std::optional<std::string_view> name_override, std::string_view url,
    const std::optional<std::filesystem::path>& core_exe, const domain::AppSettings& settings) {
    auto draft = fetch_remote_profile(url, store.data_dir(), core_exe, settings);
    if (!draft) return std::unexpected(draft.error());
    if (name_override && !domain::trim_sv(*name_override).empty()) draft->entry.name = domain::trim_copy(*name_override);
    const auto guard = ProfileStore::lock();
    auto change = store.snapshot(settings);
    if (!change) return std::unexpected(change.error());
    const auto previous = change->profiles;
    change->append(std::move(*draft));
    if (auto saved = store.commit(*change, previous, false); !saved) return std::unexpected(saved.error());
    return change->profiles.back();
}

std::expected<domain::ProfileEntry, std::string> update_remote_profile(
    ProfileStore& store,
    std::string_view profile_id,
    const std::optional<std::filesystem::path>& core_exe,
    const domain::AppSettings& settings) {
    auto entries = store.list();
    if (!entries) return std::unexpected(entries.error());
    auto source = std::ranges::find(*entries, profile_id, &domain::ProfileEntry::id);
    if (source == entries->end()) return std::unexpected(std::format("Profile not found: {}", profile_id));
    if (!source->url) return std::unexpected("Local profile has no remote subscription URL");
    auto fetched = fetch_remote_profile(*source->url, store.data_dir(), core_exe, settings, source->userinfo);
    if (!fetched) return std::unexpected(fetched.error());
    auto change = store.snapshot(settings);
    if (!change) return std::unexpected(change.error());
    const auto previous = change->profiles;
    if (!change->replace(*source, std::move(*fetched))) return std::unexpected("Profile changed during refresh");
    if (auto saved = store.commit(*change, previous, false); !saved) return std::unexpected(saved.error());
    return *std::ranges::find(change->profiles, profile_id, &domain::ProfileEntry::id);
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
        req.headers.emplace_back("User-Agent", "cclash/0.2.5");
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

bool has_local_geodata(const std::filesystem::path& data_dir) {
    return std::ranges::all_of(kGeodataSources, [&](const auto& source) {
        std::error_code ec;
        const auto bytes = std::filesystem::file_size(data_dir / source.first, ec);
        return !ec && bytes >= kMinValidGeodataBytes;
    });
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
            req.headers.emplace_back("User-Agent", "cclash/0.2.5");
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
