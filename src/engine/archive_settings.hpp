#pragma once

#include <expected>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"
#include "cclash/infra/json.hpp"

namespace cclash::engine {

[[nodiscard]] std::string next_yaml_file_name();
[[nodiscard]] std::expected<std::vector<domain::ProfileEntry>, std::string> parse_profile_index(std::string_view raw);
[[nodiscard]] std::string profile_index_json(const std::vector<domain::ProfileEntry>& entries);

// Manual backups, sync and LAN transfers share the same device boundary.
inline infra::json::Value build_portable_settings_json(const domain::AppSettings& settings) {
    auto value = infra::json::to_json(settings);
    for (const auto key : {"core_path", "autostart", "silent_start", "register_clash_scheme", "tun_enabled", "webdav",
                           "system_proxy_enabled", "system_proxy_guard", "system_proxy_bypass",
                           "last_update_check_unix", "update_etag", "onboarding_completed"}) {
        value.erase(key);
    }
    return value;
}

inline void preserve_device_settings(
    domain::AppSettings& restored, const domain::AppSettings& local, bool keep_preferences) {
    restored.core_path = local.core_path;
    restored.webdav = local.webdav;
    restored.autostart = local.autostart;
    restored.silent_start = local.silent_start;
    restored.register_clash_scheme = local.register_clash_scheme;
    restored.tun_enabled = local.tun_enabled;
    restored.system_proxy_enabled = local.system_proxy_enabled;
    restored.system_proxy_guard = local.system_proxy_guard;
    restored.system_proxy_bypass = local.system_proxy_bypass;
    restored.last_update_check_unix = local.last_update_check_unix;
    restored.update_etag = local.update_etag;
    restored.onboarding_completed = local.onboarding_completed;
    if (!keep_preferences) return;

    restored.mixed_port = local.mixed_port;
    restored.socks_port_enabled = local.socks_port_enabled;
    restored.socks_port = local.socks_port;
    restored.http_port_enabled = local.http_port_enabled;
    restored.http_port = local.http_port;
    restored.allow_lan = local.allow_lan;
    restored.ipv6_enabled = local.ipv6_enabled;
    restored.tun_stack = local.tun_stack;
    restored.tun_strict_route = local.tun_strict_route;
    restored.tun_mtu = local.tun_mtu;
    restored.tun_scope_mode = local.tun_scope_mode;
    restored.tun_scope_entries = local.tun_scope_entries;
    restored.close_to_tray = local.close_to_tray;
    restored.language = local.language;
    restored.auto_start_core = local.auto_start_core;
    restored.auto_check_app_update = local.auto_check_app_update;
    restored.app_update_interval_hours = local.app_update_interval_hours;
    restored.skipped_update_version = local.skipped_update_version;
    restored.auto_update_geodata = local.auto_update_geodata;
    restored.geodata_update_interval_hours = local.geodata_update_interval_hours;
    restored.appearance_mode = local.appearance_mode;
    restored.theme_preset = local.theme_preset;
    restored.sidebar_mode = local.sidebar_mode;
}

} // namespace cclash::engine
