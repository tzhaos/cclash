#pragma once

#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/types.hpp"
#include "cclash/engine/dns_prober.hpp"
#include "cclash/engine/sync_snapshots.hpp"
#include "cclash/ui/tray_host.hpp"
#include "cclash/ui/workbench_vm.hpp"

namespace cclash::app {

[[nodiscard]] bool is_light_preset_name(std::string_view name) noexcept;
[[nodiscard]] std::string resolve_preset_for_darkness(std::string_view current_preset, bool want_dark);
[[nodiscard]] std::string strip_mihomo_prefix(std::string_view ver);
[[nodiscard]] std::string format_hms_now();
[[nodiscard]] std::string format_relative_zh_en(int64_t unix_ts);

[[nodiscard]] std::string format_profile_health_badge(
    const domain::ProfileEntry& entry,
    bool zh,
    int64_t now_unix);

[[nodiscard]] std::string format_webdav_status_text(
    const domain::WebDavConfig& cfg,
    bool zh);

[[nodiscard]] ui::UiCheckStatus to_ui_check_status(domain::CheckStatus st) noexcept;
[[nodiscard]] std::string diag_check_label(std::string_view id, std::string_view title_key);
[[nodiscard]] std::string diag_summary_headline(const domain::DiagnosisReport& report);
[[nodiscard]] std::string repair_button_label(const domain::RepairAction& act);

void project_diagnosis_report(
    ui::UiDiagState& diag,
    const domain::DiagnosisReport& report);

struct StaticProjectionInput {
    const domain::ClashSettings& settings;
    std::span<const domain::ProfileEntry> profiles;
    std::string_view active_profile_yaml;
    const domain::KernelLifecycle& kernel_state;
    const domain::UpdateLifecycle& update_lifecycle;
    std::string_view effective_theme_preset;
    bool service_installed = false;
    std::uint8_t onboarding_step = 0;
    std::string_view onboarding_imported_name;
    const ankerl::unordered_dense::map<std::string, engine::DnsProbeResult>* dns_probe_cache = nullptr;
    std::span<const engine::SyncSnapshotEntry> sync_snapshots = {};
};

void project_rule_packs_and_tun_scope(
    ui::WorkbenchVm& vm,
    const domain::ClashSettings& settings,
    std::string_view active_profile_yaml);

void project_dns_page(
    ui::WorkbenchVm& vm,
    const domain::DnsConfig& dns,
    const ankerl::unordered_dense::map<std::string, engine::DnsProbeResult>* probe_cache);

void project_sync_page(
    ui::WorkbenchVm& vm,
    const domain::WebDavConfig& webdav,
    std::span<const engine::SyncSnapshotEntry> snapshots);

void project_static_state(
    ui::WorkbenchVm& vm,
    const StaticProjectionInput& input);

void project_groups(
    ui::WorkbenchVm& vm,
    const domain::ProxiesSnapshot& snap,
    const domain::ClashSettings& settings,
    std::string_view active_profile_yaml);

[[nodiscard]] std::vector<ui::UiConnectionRow> project_connections(
    const domain::ConnectionsSnapshot& snap,
    bool localize_zh);

[[nodiscard]] ui::TrayStateSnapshot build_tray_snapshot(
    const ui::WorkbenchVm& vm,
    const domain::ClashSettings& settings);

} // namespace cclash::app
