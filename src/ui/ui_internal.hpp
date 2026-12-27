#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"
#include "cclash/ui/workbench_vm.hpp"

// Note: included by src/ui/*.cpp after `import cgui.kit;`

namespace cclash::ui {

namespace detail {

struct HandlesState {
    bool initialized = false;
    cgui::Entity<cgui::kit::InputState> nodes_search{};
    cgui::Entity<cgui::kit::InputState> connections_search{};
    cgui::Entity<cgui::kit::InputState> rules_search{};
    cgui::Entity<cgui::kit::InputState> logs_search{};
    cgui::Entity<cgui::kit::InputState> onboarding_url{};
    cgui::Entity<cgui::kit::InputState> modal_primary{};
    cgui::Entity<cgui::kit::InputState> modal_secondary{};
    cgui::Entity<cgui::kit::InputState> modal_tertiary{};
    cgui::Entity<cgui::kit::InputState> yaml_override_input{};
    cgui::Entity<cgui::kit::InputState> proxy_bypass_input{};
    cgui::Entity<cgui::kit::InputState> settings_port{};
    cgui::Entity<cgui::kit::InputState> settings_socks_port{};
    cgui::Entity<cgui::kit::InputState> settings_http_port{};
    cgui::Entity<cgui::kit::InputState> settings_mtu{};
    cgui::Entity<cgui::kit::InputState> settings_sub_hours{};
    cgui::Entity<cgui::kit::InputState> settings_app_upd_hours{};
    cgui::Entity<cgui::kit::InputState> settings_geo_upd_hours{};
    cgui::Entity<cgui::kit::InputState> sync_hours{};
    cgui::Entity<cgui::kit::InputState> settings_test_url{};
    cgui::Entity<cgui::kit::InputState> tun_scope_input{};
    cgui::Entity<cgui::kit::InputState> dns_dom_input{};
    cgui::Entity<cgui::kit::InputState> dns_ovs_input{};
    cgui::Entity<cgui::kit::InputState> dns_fakeip_input{};

    cgui::ScrollHandle nodes_rail_scroll{};
    cgui::ScrollHandle nodes_grid_scroll{};
    cgui::ScrollHandle profiles_scroll{};
    cgui::ScrollHandle connections_scroll{};
    cgui::ScrollHandle rules_custom_scroll{};
    cgui::ScrollHandle rules_builtin_scroll{};
    cgui::ScrollHandle rules_sub_scroll{};
    cgui::ScrollHandle rule_cat_rail_scroll{};
    cgui::ScrollHandle logs_scroll{};

    // Cached filtered subscription rule indices (avoids O(N) scan/copy per scroll frame)
    const std::vector<UiRuleRow>* sub_rules_cache_src = nullptr;
    std::string sub_rules_cache_query;
    bool sub_rules_cache_loc = false;
    std::shared_ptr<const std::vector<std::size_t>> sub_rules_cache_indices;
    cgui::ScrollHandle diag_scroll{};
    cgui::ScrollHandle settings_scroll{};
    cgui::ScrollHandle tun_scope_scroll{};
    cgui::ScrollHandle dns_scroll{};
    cgui::ScrollHandle sync_scroll{};
    cgui::ScrollHandle ext_import_scroll{};

    bool endpoint_popover_open = false;
    bool settings_outline_hovered = false;
    float pointer_x = 0.0f;
    float pointer_y = 0.0f;
    bool sidebar_edge_hovered = false;
    std::string sync_hovered_action;

    UiModalKind last_modal_kind = UiModalKind::None;
    std::string last_modal_id;
    std::size_t modal_rule_type_idx = 0;
    std::size_t modal_rule_policy_idx = 0;
    domain::TunScopeMode tun_scope_draft_mode = domain::TunScopeMode::Global;
    std::vector<domain::TunScopeEntry> tun_scope_draft_entries;
    std::string tun_scope_error;

    // Non-modal free-draggable FloatingPanel state
    bool panel_pos_initialized = false;
    float panel_pos_x = 0.0f;
    float panel_pos_y = 0.0f;
    bool panel_dragging = false;
    float drag_start_mouse_x = 0.0f;
    float drag_start_mouse_y = 0.0f;
    float drag_start_pos_x = 0.0f;
    float drag_start_pos_y = 0.0f;

    std::string last_synced_port;
    std::string last_synced_socks_port;
    std::string last_synced_http_port;
    std::string last_synced_mtu;
    std::string last_synced_sub_hours;
    std::string last_synced_app_upd_hours;
    std::string last_synced_geo_upd_hours;
    std::string last_synced_sync_hours;
    std::string last_synced_test_url;

    bool port_was_focused = false;
    bool socks_port_was_focused = false;
    bool http_port_was_focused = false;
    bool mtu_was_focused = false;
    bool sub_hours_was_focused = false;
    bool app_upd_hours_was_focused = false;
    bool geo_upd_hours_was_focused = false;
    bool sync_hours_was_focused = false;
    bool url_was_focused = false;

    std::function<void(std::uint16_t)> port_submit_cb;
    std::function<void(std::uint16_t)> socks_port_submit_cb;
    std::function<void(std::uint16_t)> http_port_submit_cb;
    std::function<void(std::uint16_t)> mtu_submit_cb;
    std::function<void(std::uint32_t)> sub_hours_submit_cb;
    std::function<void(std::uint32_t)> app_upd_hours_submit_cb;
    std::function<void(std::uint32_t)> geo_upd_hours_submit_cb;
    std::function<void(std::uint32_t)> sync_hours_submit_cb;
    std::function<void(std::string)> url_submit_cb;
    std::function<void(std::string)> nodes_search_cb;
    std::function<void(std::string)> conns_search_cb;
    std::function<void(std::string)> rules_search_cb;
    std::function<void(std::string)> logs_search_cb;
    std::vector<cgui::Subscription> input_subs;
};

} // namespace detail

enum class CIcon : std::uint8_t {
    SidebarToggle, Overview, Nodes, Profiles, Connections, Rules, Dns, Logs, Diagnostics, Sync, Settings,
    Sun, Moon, Bolt, Refresh, ChevronRight, ChevronLeft, ChevronDown, ChevronUp, NavBack, NavForward,
    Search, SortUp, EyeOff, Plus, MoreH, Grip, ListView, GridView, Folder, Close, Pause, Play,
    CheckCircle, AlertCircle, Copy, ShieldBlock, ShieldCheck, Globe, Direct,
    WinMin, WinMax, WinClose, ArrowRightLong, ArrowRightSm, Check,
    EditPen, ExportBox, ImportFolder, CloudPull, CloudPush, RestoreHistory,
};

struct UiPalette {
    bool is_dark = false;
    cgui::Hsla sidebar{}, titlebar{}, canvas{}, card{}, card_b{}, div{}, subtle{}, nav_active{};
    cgui::Hsla text{}, sec{}, muted{}, accent{}, accent_soft{}, accent_b{}, on_accent{};
    cgui::Hsla ok{}, ok_bg{}, ok_b{}, warn{}, warn_bg{}, warn_b{}, danger{}, danger_bg{}, danger_b{};
    cgui::Hsla upload{}, switch_off{}, knob{}, backdrop{};
    std::string font_ui = "Segoe UI Variable Text";
    std::string font_mono = "Consolas";
};

// palette_and_icons.cpp
[[nodiscard]] std::string_view cicon_svg(CIcon ic) noexcept;
[[nodiscard]] std::string_view flag_svg(std::string_view code) noexcept;
[[nodiscard]] cgui::SvgDocumentElement cicon(CIcon ic, cgui::Hsla color, float size_px);
[[nodiscard]] cgui::AnyElement brand_badge(cgui::Hsla accent_bg, cgui::Hsla on_accent, float size_px = 36.0f);
[[nodiscard]] UiPalette make_palette(const cgui::kit::Theme& t) noexcept;

// widgets.cpp
void init_handles_state(
    detail::HandlesState& handles,
    cgui::App& app,
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs);
void sync_port_and_url_focus_commit(
    detail::HandlesState& handles,
    const WorkbenchCallbacks& cbs,
    cgui::Window& window,
    cgui::App& app);
[[nodiscard]] cgui::Hsla latency_color(std::int32_t ms, const UiPalette& p) noexcept;
[[nodiscard]] std::string format_delay(std::int32_t ms);
[[nodiscard]] cgui::Hsla status_color(UiCheckStatus st, const UiPalette& p) noexcept;
[[nodiscard]] cgui::AnyElement region_flag(std::string_view code, const UiPalette& p, float w = 18.0f, float h = 13.0f);
[[nodiscard]] cgui::AnyElement region_badge(std::string_view code, const UiPalette& p, bool active);
[[nodiscard]] cgui::AnyElement status_pill(
    std::string_view label,
    cgui::Hsla bg,
    cgui::Hsla fg,
    std::optional<cgui::Hsla> border,
    const UiPalette& p,
    bool mono,
    float h,
    float px_pad,
    float radius,
    float font_sz);
[[nodiscard]] cgui::AnyElement cclash_toggle(
    cgui::Window& window,
    std::string_view id,
    bool on,
    const UiPalette& p,
    std::optional<cgui::Hsla> active_col,
    std::function<void(bool)> on_change);
[[nodiscard]] cgui::AnyElement cclash_segmented(
    cgui::Window& window,
    std::string_view id,
    std::span<const std::string_view> labels,
    std::size_t active_idx,
    const UiPalette& p,
    float h,
    float item_w,
    std::function<void(std::size_t)> on_select);
[[nodiscard]] cgui::AnyElement three_state_pack_pill(
    cgui::Window& window,
    std::string_view id,
    domain::RulePackMode mode,
    const UiPalette& p,
    std::function<void(domain::RulePackMode)> on_select);
[[nodiscard]] cgui::AnyElement fluent_u32_number_box(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id,
    cgui::Entity<cgui::kit::InputState> state_ent,
    std::uint32_t current_val,
    std::uint32_t min_val,
    std::uint32_t max_val,
    std::uint32_t step,
    const UiPalette& p,
    float w,
    float h,
    std::function<void(std::uint32_t)> on_step,
    std::string* last_synced = nullptr);
[[nodiscard]] cgui::AnyElement fluent_number_box(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id,
    cgui::Entity<cgui::kit::InputState> state_ent,
    std::uint16_t current_port,
    const UiPalette& p,
    float w,
    float h,
    std::function<void(std::uint16_t)> on_step,
    std::string* last_synced_port = nullptr);
[[nodiscard]] cgui::AnyElement hourly_schedule_control(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id_prefix,
    cgui::Entity<cgui::kit::InputState> hours_ent,
    std::uint32_t current_hours,
    bool enabled,
    const UiPalette& p,
    std::function<void(std::uint32_t)> on_hours_change,
    std::function<void(bool)> on_toggle,
    std::string* last_synced_hours = nullptr);
[[nodiscard]] cgui::AnyElement fluent_text_box(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id,
    cgui::Entity<cgui::kit::InputState> state_ent,
    std::string placeholder,
    const UiPalette& p,
    float w,
    float h);
[[nodiscard]] cgui::AnyElement render_sparkline(
    const std::vector<UiTrafficPoint>& history,
    std::string peak_label,
    const UiPalette& pal,
    bool flat_danger = false);

// onboarding_oobe.cpp
[[nodiscard]] cgui::AnyElement render_onboarding_oobe(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::Theme& t,
    cgui::Window& window,
    cgui::App& app);

// floating_panels.cpp
[[nodiscard]] cgui::AnyElement render_floating_panel(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::Theme& t,
    cgui::Window& window,
    cgui::App& app,
    float modal_p);

// views_primary.cpp
[[nodiscard]] cgui::AnyElement render_overview_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);
[[nodiscard]] cgui::AnyElement render_nodes_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    float anim_sb_w,
    cgui::Window& window,
    cgui::App& app);
[[nodiscard]] cgui::AnyElement render_profiles_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);

// views_traffic.cpp
[[nodiscard]] cgui::AnyElement render_connections_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);
[[nodiscard]] cgui::AnyElement render_rules_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);
[[nodiscard]] cgui::AnyElement render_logs_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);

// views_dns_sync.cpp
[[nodiscard]] cgui::AnyElement render_dns_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);
[[nodiscard]] cgui::AnyElement render_sync_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);

// views_system.cpp
[[nodiscard]] cgui::AnyElement render_diagnostics_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);
[[nodiscard]] cgui::AnyElement render_settings_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app);

} // namespace cclash::ui
