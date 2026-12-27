#pragma once

#include "cclash/ui/workbench_state.hpp"
#include "shell/mobile_ui_context.hpp"

// Note: included after `import cgui; import cgui.kit; import cclash.ui.common;`.

namespace cclash::android::views {

// Root dispatcher implemented in mobile_widgets.cpp.
[[nodiscard]] cgui::AnyElement render_mobile_root(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

// Step R2-2a views (Overview, Nodes, Rules, Traffic Stats)
[[nodiscard]] cgui::AnyElement render_overview_tab(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_nodes_tab(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_rules_tab(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_stats_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

// Step R2-2b views (Profiles, DNS, Sync, Diagnostics/Logs, Connections, Settings, System, Advanced, OOBE, Sheets)
[[nodiscard]] cgui::AnyElement render_profiles_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_dns_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_sync_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_diagnostics_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_connections_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_settings_tab(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_system_integration_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_advanced_network_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_onboarding_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

[[nodiscard]] cgui::AnyElement render_active_sheet(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx);

} // namespace cclash::android::views
