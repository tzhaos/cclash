#pragma once

#include <charconv>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/ui/workbench_state.hpp"
#include "host/android_host_actions.hpp"
#include "shell/mobile_router.hpp"

// Included by android_controller.cpp after `import cgui;`.

namespace cclash::android {

[[nodiscard]] inline std::optional<std::uint16_t> parse_u16_range(
    std::string_view sv,
    std::uint32_t min_v,
    std::uint32_t max_v) noexcept {
    std::uint32_t v = 0;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), v);
    if (ec != std::errc{} || ptr != sv.data() + sv.size() || v < min_v || v > max_v) {
        return std::nullopt;
    }
    return static_cast<std::uint16_t>(v);
}

inline void apply_mobile_prompt_result(
    std::string_view prompt_id,
    std::string_view raw_value,
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileRouter& router,
    const AndroidHostActions& host,
    std::string& selected_conn_id,
    int& rules_sub_page_idx,
    const std::string& pending_profile_id) {
    const std::string trimmed = domain::trim_copy(raw_value);
    auto toast_msg = [&](std::string_view zh, std::string_view en) {
        if (host.show_toast) host.show_toast(i18n::tr(zh, en));
    };

    if (prompt_id == "connection_search") {
        selected_conn_id.clear();
        if (cbs.on_connections_search_changed) cbs.on_connections_search_changed(trimmed);
    } else if (prompt_id == "stats_search") {
        if (cbs.on_stats_search_changed) cbs.on_stats_search_changed(trimmed);
    } else if (prompt_id == "site_search") {
        if (cbs.on_diag_site_search_changed) cbs.on_diag_site_search_changed(trimmed);
    } else if (prompt_id == "log_search") {
        if (cbs.on_logs_search_changed) cbs.on_logs_search_changed(trimmed);
    } else if (prompt_id == "node_search") {
        if (auto* s = std::get_if<NodesFilterSheet>(&router.active_sheet)) s->search = trimmed;
        if (cbs.on_nodes_search_changed) cbs.on_nodes_search_changed(trimmed);
    } else if (prompt_id == "rule_search") {
        rules_sub_page_idx = 0;
        if (cbs.on_rules_search_changed) cbs.on_rules_search_changed(trimmed);
    } else if (prompt_id == "scan_url") {
        router.open_sheet(ImportProfileSheet{trimmed, {}});
    } else if (prompt_id == "import_url") {
        if (auto* s = std::get_if<ImportProfileSheet>(&router.active_sheet)) s->url = trimmed;
    } else if (prompt_id == "import_name") {
        if (auto* s = std::get_if<ImportProfileSheet>(&router.active_sheet)) s->name = trimmed;
    } else if (prompt_id == "custom_rule_payload" || prompt_id == "edit_crule_payload") {
        if (auto* s = std::get_if<CustomRuleEditSheet>(&router.active_sheet)) s->payload = trimmed;
    } else if (prompt_id == "profile_rename" && !trimmed.empty()) {
        for (const auto& pr : vm.profiles) {
            if (pr.id == pending_profile_id && cbs.on_edit_profile) {
                cbs.on_edit_profile(pr.id, pr.url, trimmed);
                break;
            }
        }
    } else if (prompt_id == "profile_change_url" && !trimmed.empty()) {
        for (const auto& pr : vm.profiles) {
            if (pr.id == pending_profile_id && cbs.on_edit_profile) {
                cbs.on_edit_profile(pr.id, trimmed, pr.name);
                break;
            }
        }
    } else if (prompt_id == "webdav_url") {
        if (cbs.on_save_webdav_config) cbs.on_save_webdav_config(trimmed, vm.settings.webdav_username, {});
    } else if (prompt_id == "webdav_user") {
        if (cbs.on_save_webdav_config) cbs.on_save_webdav_config(vm.settings.webdav_url, trimmed, {});
    } else if (prompt_id == "webdav_pass") {
        if (cbs.on_save_webdav_config) cbs.on_save_webdav_config(vm.settings.webdav_url, vm.settings.webdav_username, std::string{raw_value});
    } else if (prompt_id == "fakeip_add" && !trimmed.empty()) {
        if (cbs.on_dns_add_fakeip_filter) cbs.on_dns_add_fakeip_filter(trimmed);
    } else if ((prompt_id == "dns_add_dom" || prompt_id == "dns_add_ovr") && !trimmed.empty()) {
        if (cbs.on_dns_add_upstream) cbs.on_dns_add_upstream(prompt_id == "dns_add_dom", trimmed, trimmed, {});
    } else if (prompt_id == "adv_mixed_port") {
        if (auto port = parse_u16_range(trimmed, 1024, 65535); port && cbs.on_set_mixed_port) cbs.on_set_mixed_port(*port);
        else toast_msg("端口范围须在 1024-65535", "Port must be 1024-65535");
    } else if (prompt_id == "adv_socks_port") {
        if (auto port = parse_u16_range(trimmed, 1024, 65535); port && cbs.on_set_socks_port) cbs.on_set_socks_port(*port);
        else toast_msg("端口范围须在 1024-65535", "Port must be 1024-65535");
    } else if (prompt_id == "adv_http_port") {
        if (auto port = parse_u16_range(trimmed, 1024, 65535); port && cbs.on_set_http_port) cbs.on_set_http_port(*port);
        else toast_msg("端口范围须在 1024-65535", "Port must be 1024-65535");
    } else if (prompt_id == "adv_test_url") {
        if (cbs.on_set_test_url) cbs.on_set_test_url(trimmed);
    } else if (prompt_id == "adv_tun_mtu") {
        if (auto mtu = parse_u16_range(trimmed, 1280, 9000); mtu && cbs.on_set_tun_mtu) cbs.on_set_tun_mtu(*mtu);
        else toast_msg("MTU 范围须在 1280-9000", "MTU must be 1280-9000");
    } else if (prompt_id == "adv_yaml_override") {
        if (cbs.on_save_yaml_override) cbs.on_save_yaml_override(std::string{raw_value});
    }
}

} // namespace cclash::android
