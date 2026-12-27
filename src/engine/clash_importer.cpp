#include "cclash/engine/clash_importer.hpp"

#include <Windows.h>
#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/text.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/win_os.hpp"

namespace cclash::engine {

namespace {

std::optional<std::filesystem::path> env_path(const wchar_t* name) {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return std::nullopt;
    return std::filesystem::path(std::wstring_view(buf, n));
}

std::string normalize_url_for_dedup(std::string_view raw) {
    std::string s = domain::trim_copy(raw);
    while (!s.empty() && s.back() == '/') {
        s.pop_back();
    }
    const auto scheme_end = s.find("://");
    if (scheme_end != std::string::npos) {
        const auto host_start = scheme_end + 3;
        const auto host_end = s.find_first_of("/?#", host_start);
        const size_t lim = (host_end == std::string::npos) ? s.size() : host_end;
        for (size_t i = 0; i < lim; ++i) {
            if (s[i] >= 'A' && s[i] <= 'Z') {
                s[i] = static_cast<char>(s[i] - 'A' + 'a');
            }
        }
    }
    return s;
}

bool profile_already_exists(
    const DiscoveredExternalProfile& cand,
    std::span<const domain::ProfileEntry> existing) {
    if (cand.url && !domain::trim_sv(*cand.url).empty()) {
        const std::string cand_norm = normalize_url_for_dedup(*cand.url);
        for (const auto& ex : existing) {
            if (ex.url && !domain::trim_sv(*ex.url).empty()) {
                if (normalize_url_for_dedup(*ex.url) == cand_norm) {
                    return true;
                }
            }
        }
        return false;
    }
    for (const auto& ex : existing) {
        if (!ex.url && domain::iequals(ex.name, cand.name) && ex.node_count == cand.node_count) {
            return true;
        }
    }
    return false;
}

YAML::Node find_yaml_ci(const YAML::Node& map, std::string_view key) {
    if (!map || !map.IsMap()) return YAML::Node();
    if (YAML::Node exact = map[std::string(key)]; exact && exact.IsDefined()) {
        return exact;
    }
    for (const auto& kv : map) {
        if (kv.first.IsScalar() && domain::iequals(kv.first.Scalar(), key)) {
            return kv.second;
        }
    }
    return YAML::Node();
}

std::string yaml_str(const YAML::Node& n) {
    if (!n || !n.IsScalar()) return {};
    return domain::trim_copy(n.Scalar());
}

uint64_t yaml_u64(const YAML::Node& n, uint64_t fallback = 0) noexcept {
    if (!n || !n.IsScalar()) return fallback;
    const std::string_view sv = domain::trim_sv(n.Scalar());
    uint64_t val = fallback;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
    return (ec == std::errc() && ptr == sv.data() + sv.size()) ? val : fallback;
}

int64_t yaml_i64(const YAML::Node& n, int64_t fallback = 0) noexcept {
    if (!n || !n.IsScalar()) return fallback;
    const std::string_view sv = domain::trim_sv(n.Scalar());
    int64_t val = fallback;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), val);
    return (ec == std::errc() && ptr == sv.data() + sv.size()) ? val : fallback;
}

std::optional<domain::SubscriptionUserInfo> parse_yaml_extra_userinfo(const YAML::Node& extra) {
    if (!extra || !extra.IsMap()) return std::nullopt;
    const uint64_t up = yaml_u64(find_yaml_ci(extra, "upload"), 0);
    const uint64_t down = yaml_u64(find_yaml_ci(extra, "download"), 0);
    const uint64_t total = yaml_u64(find_yaml_ci(extra, "total"), 0);
    const int64_t expire = yaml_i64(find_yaml_ci(extra, "expire"), 0);
    if (up == 0 && down == 0 && total == 0 && expire <= 0) {
        return std::nullopt;
    }
    domain::SubscriptionUserInfo ui;
    ui.upload = up;
    ui.download = down;
    ui.total = total;
    if (expire > 0) ui.expire_unix = expire;
    return ui;
}

uint32_t minutes_to_clamped_hours(uint64_t mins, uint32_t fallback = 24) noexcept {
    if (mins == 0) return fallback;
    const uint64_t hours = (mins + 59) / 60;
    return static_cast<uint32_t>(std::clamp<uint64_t>(hours, 1, 720));
}

bool is_safe_relative_subpath(std::string_view raw) noexcept {
    if (raw.empty()) return false;
    if (raw.find("..") != std::string_view::npos) return false;
    if (raw.front() == '/' || raw.front() == '\\') return false;
    if (raw.size() >= 2 && raw[1] == ':') return false;
    return true;
}

std::optional<std::string> read_and_validate_profile_yaml(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::is_regular_file(path, ec)) return std::nullopt;
    auto raw = infra::read_text_file(path);
    if (!raw || domain::trim_sv(*raw).empty()) return std::nullopt;
    if (auto converted = try_convert_uri_subscription_to_yaml(*raw)) {
        *raw = std::move(*converted);
    }
    if (!validate_clash_yaml(*raw)) return std::nullopt;
    return std::move(*raw);
}

int64_t current_unix_epoch() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

int64_t normalize_unix_timestamp(int64_t raw) noexcept {
    if (raw <= 0) return 0;
    if (raw >= 100000000000LL) return raw / 1000;
    return raw;
}

int64_t parse_leading_unix_timestamp(std::string_view raw) noexcept {
    raw = domain::trim_sv(raw);
    size_t digits = 0;
    while (digits < raw.size() && raw[digits] >= '0' && raw[digits] <= '9') {
        ++digits;
    }
    if (digits < 9) return 0;
    int64_t val = 0;
    const auto [ptr, ec] = std::from_chars(raw.data(), raw.data() + digits, val);
    if (ec != std::errc() || ptr != raw.data() + digits) return 0;
    return normalize_unix_timestamp(val);
}

int64_t file_mtime_unix(const std::filesystem::path& path) noexcept {
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(path.c_str(), GetFileExInfoStandard, &fad)) {
        return 0;
    }
    ULARGE_INTEGER uli{};
    uli.LowPart = fad.ftLastWriteTime.dwLowDateTime;
    uli.HighPart = fad.ftLastWriteTime.dwHighDateTime;
    constexpr uint64_t kWinToUnixEpoch100ns = 116444736000000000ULL;
    if (uli.QuadPart <= kWinToUnixEpoch100ns) return 0;
    return static_cast<int64_t>((uli.QuadPart - kWinToUnixEpoch100ns) / 10000000ULL);
}

void push_unique_discovered(
    std::vector<DiscoveredExternalProfile>& out,
    DiscoveredExternalProfile item,
    std::span<const domain::ProfileEntry> existing,
    ankerl::unordered_dense::set<std::string>& seen_keys) {
    item.already_exists = profile_already_exists(item, existing);
    const int64_t now_unix = current_unix_epoch();
    const auto health = evaluate_profile_health(item.userinfo, item.yaml_content, now_unix);
    if (health.kind == domain::ProfileHealthKind::Expired) {
        item.is_expired = true;
    } else if (health.kind == domain::ProfileHealthKind::Exhausted) {
        item.is_exhausted = true;
    }
    if (item.userinfo) {
        if (item.userinfo->expire_unix && *item.userinfo->expire_unix > 0 &&
            *item.userinfo->expire_unix <= now_unix) {
            item.is_expired = true;
        }
        if (item.userinfo->total > 0 &&
            (item.userinfo->upload + item.userinfo->download) >= item.userinfo->total) {
            item.is_exhausted = true;
        }
    }

    std::string dedup_key;
    if (item.url && !domain::trim_sv(*item.url).empty()) {
        dedup_key = "u:" + normalize_url_for_dedup(*item.url);
    } else {
        dedup_key = "l:" + domain::to_lower_ascii(item.name) + ":" + std::to_string(item.node_count);
    }
    if (!seen_keys.insert(dedup_key).second) {
        return;
    }
    out.push_back(std::move(item));
}

void sort_discovered_profiles(std::vector<DiscoveredExternalProfile>& out) {
    if (out.size() <= 1) return;
    ankerl::unordered_dense::map<std::string, int64_t> max_updated_by_app;
    for (const auto& item : out) {
        if (item.is_unusable()) continue;
        auto& cur = max_updated_by_app[item.source_app];
        if (item.updated_at_unix > cur) cur = item.updated_at_unix;
    }
    for (const auto& item : out) {
        if (max_updated_by_app.find(item.source_app) == max_updated_by_app.end()) {
            max_updated_by_app[item.source_app] = item.updated_at_unix;
        } else if (max_updated_by_app[item.source_app] == 0 && item.updated_at_unix > 0) {
            max_updated_by_app[item.source_app] = item.updated_at_unix;
        }
    }

    std::stable_sort(out.begin(), out.end(),
                     [&](const DiscoveredExternalProfile& a, const DiscoveredExternalProfile& b) {
                         if (a.is_unusable() != b.is_unusable()) {
                             return !a.is_unusable();
                         }
                         if (a.source_app != b.source_app) {
                             const int64_t ma = max_updated_by_app[a.source_app];
                             const int64_t mb = max_updated_by_app[b.source_app];
                             if (ma != mb) return ma > mb;
                         }
                         if (a.is_active_in_source != b.is_active_in_source) {
                             return a.is_active_in_source;
                         }
                         return false;
                     });
}

// Schema 1 & 2: Clash Verge Rev / Verge / Clash Nyanpasu (`profiles.yaml` + `profiles/`)
bool try_scan_verge_or_nyanpasu(
    const std::filesystem::path& dir,
    std::string_view label,
    std::span<const domain::ProfileEntry> existing,
    std::vector<DiscoveredExternalProfile>& out,
    ankerl::unordered_dense::set<std::string>& seen_keys) {
    const auto idx_path = dir / L"profiles.yaml";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(idx_path, ec)) return false;

    auto raw_idx = infra::read_text_file(idx_path);
    if (!raw_idx) return false;
    try {
        const YAML::Node root = YAML::Load(*raw_idx);
        const YAML::Node items = find_yaml_ci(root, "items");
        if (!items || !items.IsSequence()) return false;

        const std::string source = label.empty() ? "Clash Verge Rev" : std::string(label);
        const std::string current_uid = yaml_str(find_yaml_ci(root, "current"));
        for (const auto& item : items) {
            if (!item.IsMap()) continue;
            const std::string ptype = domain::to_lower_ascii(yaml_str(find_yaml_ci(item, "type")));
            if (ptype != "remote" && ptype != "local") continue;

            std::string file = yaml_str(find_yaml_ci(item, "file"));
            const std::string uid = yaml_str(find_yaml_ci(item, "uid"));
            if (file.empty() && !uid.empty()) {
                file = uid + ".yaml";
            }
            if (!is_safe_relative_subpath(file)) continue;

            const auto yaml_path = dir / L"profiles" / infra::utf8_to_wide(file);
            auto yaml = read_and_validate_profile_yaml(yaml_path);
            if (!yaml) continue;

            DiscoveredExternalProfile prof;
            prof.source_app = source;
            prof.name = yaml_str(find_yaml_ci(item, "name"));
            if (prof.name.empty()) {
                prof.name = infra::wide_to_utf8(yaml_path.stem().wstring());
            }
            const std::string url = yaml_str(find_yaml_ci(item, "url"));
            if (ptype == "remote" && !url.empty()) {
                prof.url = url;
            }
            prof.userinfo = parse_yaml_extra_userinfo(find_yaml_ci(item, "extra"));
            if (const YAML::Node opt = find_yaml_ci(item, "option"); opt && opt.IsMap()) {
                prof.update_interval_hours =
                    minutes_to_clamped_hours(yaml_u64(find_yaml_ci(opt, "update_interval"), 0), 24);
            }
            prof.is_active_in_source = (!uid.empty() && uid == current_uid);
            const int64_t upd = normalize_unix_timestamp(yaml_i64(find_yaml_ci(item, "updated"), 0));
            prof.updated_at_unix = (upd > 0) ? upd : file_mtime_unix(yaml_path);
            prof.node_count = count_yaml_proxies(*yaml);
            prof.yaml_content = std::move(*yaml);
            push_unique_discovered(out, std::move(prof), existing, seen_keys);
        }
        return true;
    } catch (const YAML::Exception&) {
        return false;
    }
}

// Schema 3: Mihomo Party / Clash Party (`profile.yaml` + `profiles/<id>.yaml`)
bool try_scan_mihomo_party(
    const std::filesystem::path& dir,
    std::string_view label,
    std::span<const domain::ProfileEntry> existing,
    std::vector<DiscoveredExternalProfile>& out,
    ankerl::unordered_dense::set<std::string>& seen_keys) {
    const auto idx_path = dir / L"profile.yaml";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(idx_path, ec)) return false;

    auto raw_idx = infra::read_text_file(idx_path);
    if (!raw_idx) return false;
    try {
        const YAML::Node root = YAML::Load(*raw_idx);
        const YAML::Node items = find_yaml_ci(root, "items");
        if (!items || !items.IsSequence()) return false;

        const std::string source = label.empty() ? "Mihomo Party" : std::string(label);
        const std::string current_id = yaml_str(find_yaml_ci(root, "current"));
        for (const auto& item : items) {
            if (!item.IsMap()) continue;
            const std::string ptype = domain::to_lower_ascii(yaml_str(find_yaml_ci(item, "type")));
            if (!ptype.empty() && ptype != "remote" && ptype != "local") continue;

            const std::string id = yaml_str(find_yaml_ci(item, "id"));
            std::string file = yaml_str(find_yaml_ci(item, "file"));
            if (file.empty() && !id.empty()) {
                file = id + ".yaml";
            }
            if (!is_safe_relative_subpath(file)) continue;

            const auto yaml_path = dir / L"profiles" / infra::utf8_to_wide(file);
            auto yaml = read_and_validate_profile_yaml(yaml_path);
            if (!yaml) continue;

            DiscoveredExternalProfile prof;
            prof.source_app = source;
            prof.name = yaml_str(find_yaml_ci(item, "name"));
            if (prof.name.empty()) prof.name = id.empty() ? "Mihomo Party Profile" : id;
            const std::string url = yaml_str(find_yaml_ci(item, "url"));
            if (!url.empty() && ptype != "local") {
                prof.url = url;
            }
            prof.userinfo = parse_yaml_extra_userinfo(find_yaml_ci(item, "extra"));
            prof.update_interval_hours =
                minutes_to_clamped_hours(yaml_u64(find_yaml_ci(item, "interval"), 0), 24);
            prof.is_active_in_source = (!id.empty() && id == current_id);
            const int64_t upd = normalize_unix_timestamp(yaml_i64(find_yaml_ci(item, "updated"), 0));
            prof.updated_at_unix = (upd > 0) ? upd : file_mtime_unix(yaml_path);
            prof.node_count = count_yaml_proxies(*yaml);
            prof.yaml_content = std::move(*yaml);
            push_unique_discovered(out, std::move(prof), existing, seen_keys);
        }
        return true;
    } catch (const YAML::Exception&) {
        return false;
    }
}

// Schema 4: FlClash (`config.json` + `profiles/<id>.yaml`)
bool try_scan_flclash(
    const std::filesystem::path& dir,
    std::string_view label,
    std::span<const domain::ProfileEntry> existing,
    std::vector<DiscoveredExternalProfile>& out,
    ankerl::unordered_dense::set<std::string>& seen_keys) {
    const auto cfg_path = dir / L"config.json";
    std::error_code ec;
    if (!std::filesystem::is_regular_file(cfg_path, ec)) return false;

    auto raw_cfg = infra::read_text_file(cfg_path);
    if (!raw_cfg) return false;
    auto parsed = infra::json::parse(*raw_cfg);
    if (!parsed || !parsed->is_object()) return false;
    const auto* arr = parsed->at_or_null("profiles").try_array();
    if (!arr) return false;

    const std::string source = label.empty() ? "FlClash" : std::string(label);
    std::string current_id = domain::trim_copy(parsed->at_or_null("currentProfileId").as_string());
    if (current_id.empty()) {
        current_id = domain::trim_copy(parsed->at_or_null("current").as_string());
    }
    for (const auto& item : *arr) {
        if (!item.is_object()) continue;
        const std::string id = domain::trim_copy(item.at_or_null("id").as_string());
        if (!is_safe_relative_subpath(id)) continue;

        auto yaml_path = dir / L"profiles" / infra::utf8_to_wide(id + ".yaml");
        if (!std::filesystem::is_regular_file(yaml_path, ec)) {
            yaml_path = dir / L"profiles" / infra::utf8_to_wide(id + ".yml");
        }
        auto yaml = read_and_validate_profile_yaml(yaml_path);
        if (!yaml) continue;

        DiscoveredExternalProfile prof;
        prof.source_app = source;
        prof.name = domain::trim_copy(item.at_or_null("label").as_string());
        if (prof.name.empty()) {
            prof.name = domain::trim_copy(item.at_or_null("name").as_string());
        }
        if (prof.name.empty()) prof.name = id;

        const std::string url = domain::trim_copy(item.at_or_null("url").as_string());
        if (!url.empty()) {
            prof.url = url;
        }
        if (const auto* si = item.find("subscriptionInfo"); si && si->is_object()) {
            const uint64_t up = si->at_or_null("upload").as_u64(0);
            const uint64_t down = si->at_or_null("download").as_u64(0);
            const uint64_t total = si->at_or_null("total").as_u64(0);
            const int64_t expire = si->at_or_null("expire").as_i64(0);
            if (up > 0 || down > 0 || total > 0 || expire > 0) {
                domain::SubscriptionUserInfo ui;
                ui.upload = up;
                ui.download = down;
                ui.total = total;
                if (expire > 0) ui.expire_unix = expire;
                prof.userinfo = ui;
            }
        }
        if (const auto* dur = item.find("autoUpdateDuration"); dur && dur->is_number()) {
            const uint64_t raw_dur = dur->as_u64(0);
            // FlClash stores Dart Duration in microseconds or milliseconds; handle minutes too.
            if (raw_dur >= 3600000000ULL) {
                prof.update_interval_hours = static_cast<uint32_t>(
                    std::clamp<uint64_t>(raw_dur / 3600000000ULL, 1, 720));
            } else if (raw_dur >= 3600000ULL) {
                prof.update_interval_hours = static_cast<uint32_t>(
                    std::clamp<uint64_t>(raw_dur / 3600000ULL, 1, 720));
            } else if (raw_dur > 0) {
                prof.update_interval_hours = minutes_to_clamped_hours(raw_dur, 24);
            }
        }
        prof.is_active_in_source = (!id.empty() && id == current_id);
        int64_t upd = normalize_unix_timestamp(item.at_or_null("lastUpdateDate").as_i64(0));
        if (upd <= 0) upd = normalize_unix_timestamp(item.at_or_null("updated").as_i64(0));
        prof.updated_at_unix = (upd > 0) ? upd : file_mtime_unix(yaml_path);
        prof.node_count = count_yaml_proxies(*yaml);
        prof.yaml_content = std::move(*yaml);
        push_unique_discovered(out, std::move(prof), existing, seen_keys);
    }
    return true;
}

// Schema 5: Clash for Windows (`list.yml` inside `profiles/` or `<dir>/profiles/list.yml`)
bool try_scan_cfw(
    const std::filesystem::path& dir,
    std::string_view label,
    std::span<const domain::ProfileEntry> existing,
    std::vector<DiscoveredExternalProfile>& out,
    ankerl::unordered_dense::set<std::string>& seen_keys) {
    std::error_code ec;
    std::filesystem::path base_dir = dir;
    std::filesystem::path list_path = dir / L"list.yml";
    if (!std::filesystem::is_regular_file(list_path, ec)) {
        base_dir = dir / L"profiles";
        list_path = base_dir / L"list.yml";
        if (!std::filesystem::is_regular_file(list_path, ec)) return false;
    }

    auto raw_list = infra::read_text_file(list_path);
    if (!raw_list) return false;
    try {
        const YAML::Node root = YAML::Load(*raw_list);
        const YAML::Node files = find_yaml_ci(root, "files");
        if (!files || !files.IsSequence()) return false;

        const std::string source = label.empty() ? "Clash for Windows" : std::string(label);
        const YAML::Node idx_node = find_yaml_ci(root, "index");
        const std::string active_idx_str = yaml_str(idx_node);
        const int64_t active_idx_num = yaml_i64(idx_node, -1);

        for (size_t i = 0; i < files.size(); ++i) {
            const auto& item = files[i];
            if (!item.IsMap()) continue;
            const std::string time_file = yaml_str(find_yaml_ci(item, "time"));
            if (!is_safe_relative_subpath(time_file)) continue;

            std::filesystem::path yaml_path = base_dir / infra::utf8_to_wide(time_file);
            if (!std::filesystem::is_regular_file(yaml_path, ec)) {
                yaml_path = base_dir / infra::utf8_to_wide(time_file + ".yml");
            }
            if (!std::filesystem::is_regular_file(yaml_path, ec)) {
                yaml_path = base_dir / infra::utf8_to_wide(time_file + ".yaml");
            }
            auto yaml = read_and_validate_profile_yaml(yaml_path);
            if (!yaml) continue;

            DiscoveredExternalProfile prof;
            prof.source_app = source;
            prof.name = yaml_str(find_yaml_ci(item, "name"));
            if (prof.name.empty()) prof.name = time_file;
            const std::string url = yaml_str(find_yaml_ci(item, "url"));
            if (!url.empty()) prof.url = url;

            YAML::Node ui_node = find_yaml_ci(item, "subInfo");
            if (!ui_node || !ui_node.IsDefined()) {
                ui_node = find_yaml_ci(item, "userinfo");
            }
            if (ui_node && ui_node.IsDefined()) {
                if (ui_node.IsMap()) {
                    prof.userinfo = parse_yaml_extra_userinfo(ui_node);
                } else if (ui_node.IsScalar()) {
                    prof.userinfo = domain::parse_subscription_userinfo(ui_node.Scalar());
                }
            }
            const uint64_t interval_h = yaml_u64(find_yaml_ci(item, "interval"), 0);
            if (interval_h > 0) {
                prof.update_interval_hours = static_cast<uint32_t>(std::clamp<uint64_t>(interval_h, 1, 720));
            }
            prof.is_active_in_source =
                (!active_idx_str.empty() && active_idx_str == time_file) ||
                (active_idx_num >= 0 && static_cast<size_t>(active_idx_num) == i);
            const int64_t parsed_time = parse_leading_unix_timestamp(time_file);
            prof.updated_at_unix = (parsed_time > 0) ? parsed_time : file_mtime_unix(yaml_path);
            prof.node_count = count_yaml_proxies(*yaml);
            prof.yaml_content = std::move(*yaml);
            push_unique_discovered(out, std::move(prof), existing, seen_keys);
        }
        return true;
    } catch (const YAML::Exception&) {
        return false;
    }
}

void scan_generic_yaml_folder(
    const std::filesystem::path& dir,
    std::string_view label,
    std::span<const domain::ProfileEntry> existing,
    std::vector<DiscoveredExternalProfile>& out,
    ankerl::unordered_dense::set<std::string>& seen_keys) {
    const std::string source = label.empty() ? "Custom Folder" : std::string(label);
    const std::array<std::filesystem::path, 2> dirs = {dir, dir / L"profiles"};
    std::error_code ec;
    for (const auto& d : dirs) {
        if (!std::filesystem::is_directory(d, ec)) continue;
        for (const auto& entry : std::filesystem::directory_iterator(d, ec)) {
            if (!entry.is_regular_file(ec)) continue;
            const std::string ext = infra::wide_to_utf8(entry.path().extension().wstring());
            if (!domain::iequals(ext, ".yaml") && !domain::iequals(ext, ".yml")) continue;
            const std::string fname = infra::wide_to_utf8(entry.path().filename().wstring());
            if (domain::iequals(fname, "profiles.yaml") ||
                domain::iequals(fname, "profile.yaml") ||
                domain::iequals(fname, "list.yml") ||
                domain::iequals(fname, "config.yaml") ||
                domain::iequals(fname, "verge.yaml")) {
                continue;
            }
            auto yaml = read_and_validate_profile_yaml(entry.path());
            if (!yaml) continue;
            const size_t ncount = count_yaml_proxies(*yaml);
            if (ncount == 0) continue;

            DiscoveredExternalProfile prof;
            prof.source_app = source;
            prof.name = infra::wide_to_utf8(entry.path().stem().wstring());
            if (prof.name.empty()) prof.name = "Imported Profile";
            prof.updated_at_unix = file_mtime_unix(entry.path());
            prof.node_count = ncount;
            prof.yaml_content = std::move(*yaml);
            push_unique_discovered(out, std::move(prof), existing, seen_keys);
        }
    }
}

void scan_directory_into(
    const std::filesystem::path& dir,
    std::span<const domain::ProfileEntry> existing,
    std::string_view source_label,
    std::vector<DiscoveredExternalProfile>& out,
    ankerl::unordered_dense::set<std::string>& seen_keys) {
    std::error_code ec;
    if (!std::filesystem::is_directory(dir, ec)) return;

    bool matched_schema = false;
    if (try_scan_verge_or_nyanpasu(dir, source_label, existing, out, seen_keys)) {
        matched_schema = true;
    }
    if (try_scan_mihomo_party(dir, source_label, existing, out, seen_keys)) {
        matched_schema = true;
    }
    if (try_scan_flclash(dir, source_label, existing, out, seen_keys)) {
        matched_schema = true;
    }
    if (try_scan_cfw(dir, source_label, existing, out, seen_keys)) {
        matched_schema = true;
    }
    if (!matched_schema) {
        scan_generic_yaml_folder(dir, source_label, existing, out, seen_keys);
    }
}

} // namespace

std::vector<bool> compute_default_external_selection(
    std::span<const DiscoveredExternalProfile> discovered) {
    std::vector<bool> selected(discovered.size(), false);
    ankerl::unordered_dense::map<std::string, int64_t> max_updated_by_app;
    int64_t freshest_healthy_unix = 0;

    for (const auto& item : discovered) {
        if (item.is_unusable()) continue;
        auto& cur = max_updated_by_app[item.source_app];
        if (item.updated_at_unix > cur) cur = item.updated_at_unix;
        if (item.updated_at_unix > freshest_healthy_unix) {
            freshest_healthy_unix = item.updated_at_unix;
        }
    }

    constexpr int64_t kStaleClientThresholdSecs = 30LL * 86400LL;
    for (size_t i = 0; i < discovered.size(); ++i) {
        const auto& item = discovered[i];
        if (item.already_exists || item.is_unusable()) {
            selected[i] = false;
            continue;
        }
        const auto it = max_updated_by_app.find(item.source_app);
        const int64_t app_newest = (it != max_updated_by_app.end()) ? it->second : 0;
        const bool is_fresh_client =
            (freshest_healthy_unix <= 0) ||
            (app_newest <= 0) ||
            ((freshest_healthy_unix - app_newest) <= kStaleClientThresholdSecs);
        selected[i] = is_fresh_client;
    }
    return selected;
}

std::vector<DiscoveredExternalProfile> scan_external_clash_directory(
    const std::filesystem::path& dir,
    std::span<const domain::ProfileEntry> existing_profiles,
    std::string_view source_label) {
    std::vector<DiscoveredExternalProfile> out;
    ankerl::unordered_dense::set<std::string> seen_keys;
    scan_directory_into(dir, existing_profiles, source_label, out, seen_keys);
    sort_discovered_profiles(out);
    return out;
}

std::vector<DiscoveredExternalProfile> scan_default_external_clash_clients(
    std::span<const domain::ProfileEntry> existing_profiles) {
    std::vector<DiscoveredExternalProfile> out;
    ankerl::unordered_dense::set<std::string> seen_keys;

    if (const auto appdata = env_path(L"APPDATA")) {
        scan_directory_into(*appdata / L"io.github.clash-verge-rev.clash-verge-rev",
                            existing_profiles, "Clash Verge Rev", out, seen_keys);
        scan_directory_into(*appdata / L"io.github.zzzgydi.clash-verge",
                            existing_profiles, "Clash Verge Rev", out, seen_keys);
        scan_directory_into(*appdata / L"clash-nyanpasu",
                            existing_profiles, "Clash Nyanpasu", out, seen_keys);
        scan_directory_into(*appdata / L"mihomo-party",
                            existing_profiles, "Mihomo Party", out, seen_keys);
        scan_directory_into(*appdata / L"clash-party",
                            existing_profiles, "Mihomo Party", out, seen_keys);
        scan_directory_into(*appdata / L"com.follow.clash",
                            existing_profiles, "FlClash", out, seen_keys);
    }

    if (const auto profile_dir = env_path(L"USERPROFILE")) {
        scan_directory_into(*profile_dir / L".config" / L"clash" / L"profiles",
                            existing_profiles, "Clash for Windows", out, seen_keys);
    }

    sort_discovered_profiles(out);
    return out;
}

} // namespace cclash::engine
