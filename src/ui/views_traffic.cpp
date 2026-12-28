#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import cgui.kit;
import cclash.ui.common;

#include "ui_internal.hpp"

namespace cclash::ui {

using cclash::i18n::is_zh;
using cclash::i18n::tr;

namespace {

std::string compact_host_port(std::string_view host, std::size_t max_chars = 32) {
    auto count_cp = [](std::string_view sv) -> std::size_t {
        std::size_t n = 0;
        for (std::size_t i = 0; i < sv.size(); ++i) {
            if ((static_cast<unsigned char>(sv[i]) & 0xC0u) != 0x80u) ++n;
        }
        return n;
    };
    auto take_cp = [](std::string_view sv, std::size_t limit) -> std::string_view {
        std::size_t n = 0;
        std::size_t i = 0;
        while (i < sv.size() && n < limit) {
            const unsigned char b = static_cast<unsigned char>(sv[i]);
            std::size_t step = 1;
            if ((b & 0xE0u) == 0xC0u) step = 2;
            else if ((b & 0xF0u) == 0xE0u) step = 3;
            else if ((b & 0xF8u) == 0xF0u) step = 4;
            if (i + step > sv.size()) break;
            i += step;
            ++n;
        }
        return sv.substr(0, i);
    };

    if (count_cp(host) <= max_chars) return std::string(host);

    std::string_view port_suffix;
    std::string_view host_part = host;
    if (const auto colon = host.rfind(':'); colon != std::string_view::npos && colon + 1 < host.size()) {
        const auto after = host.substr(colon + 1);
        bool all_digits = !after.empty();
        for (char ch : after) {
            if (ch < '0' || ch > '9') { all_digits = false; break; }
        }
        const auto rbracket = host.rfind(']');
        const bool is_bare_ipv6 = (host.find(':') != colon) && (rbracket == std::string_view::npos || colon < rbracket);
        if (all_digits && !is_bare_ipv6) {
            port_suffix = host.substr(colon);
            host_part = host.substr(0, colon);
        }
    }

    const std::size_t suffix_cp = count_cp(port_suffix);
    if (!port_suffix.empty() && max_chars > suffix_cp + 2) {
        const std::size_t keep = max_chars - suffix_cp - 1;
        std::string out(take_cp(host_part, keep));
        out.append("\xE2\x80\xA6");
        out.append(port_suffix);
        return out;
    }

    const std::size_t keep = (max_chars > 1) ? (max_chars - 1) : 1;
    std::string out(take_cp(host, keep));
    out.append("\xE2\x80\xA6");
    return out;
}

std::size_t log_filter_to_seg_idx(std::optional<domain::LogLevel> filter) noexcept {
    if (!filter) return 0u;
    switch (*filter) {
        case domain::LogLevel::Info:    return 1u;
        case domain::LogLevel::Warning: return 2u;
        case domain::LogLevel::Error:   return 3u;
        case domain::LogLevel::Debug:   return 0u;
    }
    return 0u;
}

std::optional<domain::LogLevel> seg_idx_to_log_filter(std::size_t idx) noexcept {
    switch (idx) {
        case 1u: return domain::LogLevel::Info;
        case 2u: return domain::LogLevel::Warning;
        case 3u: return domain::LogLevel::Error;
        default: return std::nullopt;
    }
}

} // namespace

// ============================================================================
// 4. Connections View (CCL-05 — Localized Terms & Bilingual Search)
// ============================================================================

cgui::AnyElement render_connections_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window&,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    const bool loc = vm.settings.localize_terms && is_zh();
    const std::string active_cnt_str = std::to_string(vm.active_connections_count) + " " + std::string{tr("活动")} + " ·";
    const float conn_search_w = std::clamp(rl.content_w * 0.292f, 156.0f, 320.0f);

    auto toolbar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(40.0f))
            .px(px(24.0f))
            .flex_shrink_0()
            .bg(p.canvas)
            .border_b_1()
            .border_color(p.divider)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(12.0f))
                       .child(div()
                                  .w(px(conn_search_w))
                                  .child(SearchField{"conn-search", handles.connections_search,
                                                     std::string{tr("搜索进程 / 域名 / IP / 规则...")}}
                                             .small()
                                             .h(px(28.0f))))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(10.0f))
                                  .child(text(active_cnt_str)
                                             .size(px(11.5f))
                                             .color(p.text_secondary)
                                             .no_wrap())
                                  .child(text("↓ " + vm.download_speed)
                                             .size(px(11.5f))
                                             .weight(FontWeight::SemiBold)
                                             .color(p.accent)
                                             .no_wrap())
                                  .child(text("↑ " + vm.upload_speed)
                                             .size(px(11.5f))
                                             .color(p.text_secondary)
                                             .no_wrap())))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(div()
                                  .id("conn-btn-pause")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(6.0f))
                                  .h(px(28.0f))
                                  .px(px(10.0f))
                                  .rounded(px(7.0f))
                                  .bg(vm.connections_paused ? p.accent_soft : p.card)
                                  .border_1()
                                  .border_color(vm.connections_paused ? p.accent_border : p.card_border)
                                  .cursor_pointer()
                                  .on_click([paused = vm.connections_paused, cb = cbs.on_toggle_connections_paused](
                                                const ClickEvent&, Window&, App&) {
                                      if (cb) cb(!paused);
                                  })
                                  .child(render_icon(vm.connections_paused ? UiIcon::Play : UiIcon::Pause,
                                               vm.connections_paused ? p.accent : p.text_secondary, 13.0f))
                                  .child(text(vm.connections_paused ? tr("继续") : tr("暂停"))
                                             .size(px(11.5f))
                                             .weight(FontWeight::Medium)
                                             .color(vm.connections_paused ? p.accent : p.text)
                                             .no_wrap()))
                       .child(div()
                                  .id("conn-btn-close-all")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .h(px(28.0f))
                                  .px(px(12.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.danger_bg)
                                  .border_1()
                                  .border_color(p.danger_border)
                                  .cursor_pointer()
                                  .on_click([cb = cbs.on_close_all_connections](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(text(tr("全部断开"))
                                             .size(px(11.5f))
                                             .weight(FontWeight::SemiBold)
                                             .color(p.danger)
                                             .no_wrap())));

    std::string q = vm.connections_search;
    if (q.empty() && handles.connections_search.valid()) {
        q = handles.connections_search.read(app).value();
    }

    std::vector<UiConnectionRow> rows;
    rows.reserve(vm.connections.size());
    for (const auto& r : vm.connections) {
        if (!q.empty()) {
            const std::string direct_loc = domain::display_policy_name("DIRECT", loc);
            const bool match =
                domain::icontains(r.process, q) ||
                domain::icontains(r.host, q) ||
                domain::matches_bilingual_term(r.raw_rule_text, r.rule_text, q) ||
                domain::matches_bilingual_term(r.is_direct ? "DIRECT" : r.exit_node, r.is_direct ? direct_loc : r.exit_node, q);
            if (!match) continue;
        }
        rows.push_back(r);
    }

    const float proc_w = std::clamp(rl.content_w * 0.144f, 102.0f, 168.0f);
    const float rule_w = std::clamp(rl.content_w * 0.256f, 156.0f, 340.0f);
    const float exit_w = std::clamp(rl.content_w * 0.173f, 126.0f, 210.0f);
    const std::size_t host_max_chars = static_cast<std::size_t>(
        std::clamp(std::floor((rl.content_w - 490.0f) / 7.2f) + 17.0f, 20.0f, 90.0f));

    auto header = div()
                      .flex()
                      .flex_row()
                      .items_center()
                      .w_full()
                      .h(px(30.0f))
                      .px(px(24.0f))
                      .flex_shrink_0()
                      .bg(p.sidebar)
                      .border_b_1()
                      .border_color(p.divider)
                      .child(div().w(px(proc_w)).flex_shrink_0().child(
                          text(tr("进程")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                      .child(div().flex_1().min_w(px(120.0f)).pr(px(10.0f)).child(
                          text(tr("目标地址")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                      .child(div().w(px(rule_w)).flex_shrink_0().pr(px(10.0f)).child(
                          text(tr("命中规则")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                      .child(div().w(px(exit_w)).flex_shrink_0().child(
                          text(tr("出口节点")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                      .child(div().w(px(86.0f)).flex_shrink_0().flex().justify_end().child(
                          text(tr("流量")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()));

    const std::string sel_id = vm.selected_connection_id;
    auto list =
        uniform_list(
            rows.size(),
            px(38.0f),
            [rows, sel_id, p, loc, proc_w, rule_w, exit_w, host_max_chars,
             on_sel = cbs.on_select_connection, on_ctx = cbs.on_open_context_menu](
                std::size_t first, std::size_t end) {
                std::vector<AnyElement> out;
                out.reserve(end - first);
                for (std::size_t i = first; i < end; ++i) {
                    const auto& r = rows[i];
                    const bool sel = (!sel_id.empty() && r.id == sel_id) || (sel_id.empty() && i == 0);

                    auto exit_cell = div().flex().flex_row().items_center().gap(px(6.0f)).w(px(exit_w)).flex_shrink_0().overflow_hidden();
                    if (r.is_direct || r.region_code.empty()) {
                        const std::string dir_lbl = domain::display_policy_name("DIRECT", loc);
                        exit_cell.child(status_pill(dir_lbl, p.success_bg, p.success, p.success_border, p, !loc, 20.0f, 8.0f, 5.0f, 10.5f));
                    } else {
                        exit_cell.child(region_badge(r.region_code, p, sel));
                        exit_cell.child(text(std::string_view{r.exit_node})
                                            .size(px(11.5f))
                                            .color(sel ? p.text : p.text_secondary)
                                            .ellipsis());
                    }

                    const std::string display_host = compact_host_port(r.host, host_max_chars);

                    auto row_el =
                        div()
                            .id(ElementId::indexed("conn-row", i))
                            .relative()
                            .flex()
                            .flex_row()
                            .items_center()
                            .w_full()
                            .h(px(38.0f))
                            .px(px(24.0f))
                            .bg(sel ? p.accent_soft : transparent_black())
                            .border_b_1()
                            .border_color(p.divider)
                            .cursor_pointer()
                            .when(!sel, [hv = p.subtle.with_alpha(0.45f)](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                            .on_click([id = r.id, on_sel](const ClickEvent&, Window&, App&) {
                                if (on_sel) on_sel(id);
                            })
                            .on_mouse_down([id = r.id, host = r.host, proc = r.process, on_sel, on_ctx](
                                               const MouseDownEvent& ev, Window&, App&) {
                                if (ev.button == MouseButton::Right) {
                                    if (on_sel) on_sel(id);
                                    if (on_ctx) {
                                        on_ctx(UiContextMenuState{
                                            UiContextMenuKind::Connection, id, host, proc,
                                            ev.position.x.value, ev.position.y.value});
                                    }
                                }
                            })
                            .child(div().w(px(proc_w)).flex_shrink_0().pr(px(8.0f)).overflow_hidden().child(
                                text(r.process)
                                    .size(px(11.5f))
                                    .weight(sel ? FontWeight::SemiBold : FontWeight::Medium)
                                    .color(sel ? p.text : p.text_secondary)
                                    .ellipsis()))
                            .child(div().flex_1().min_w(px(120.0f)).pr(px(10.0f)).overflow_hidden().child(
                                text(display_host)
                                    .size(px(11.5f))
                                    .color(p.text)
                                    .ellipsis()))
                            .child(div().w(px(rule_w)).flex_shrink_0().pr(px(10.0f)).overflow_hidden().child(
                                text(r.rule_text)
                                    .size(px(11.0f))
                                    .color(p.muted)
                                    .ellipsis()))
                            .child(std::move(exit_cell))
                            .child(div().w(px(86.0f)).flex_shrink_0().flex().justify_end().child(
                                text(r.traffic_text)
                                    .size(px(11.5f))
                                    .color(sel ? p.text : p.text_secondary)
                                    .no_wrap()));
                    if (sel) {
                        row_el.child(div().absolute().left_0().top_0().bottom_0().w(px(3.0f)).bg(p.accent));
                    }
                    out.push_back(into_any_element(std::move(row_el)));
                }
                return out;
            })
            .track_scroll(handles.connections_scroll)
            .scrollbar_color(p.muted.with_alpha(0.35f))
            .flex_1()
            .w_full()
            .min_h(px(0.0f));

    // Bottom 36px Inspector Bar
    const UiConnectionRow* inspected = nullptr;
    for (const auto& r : rows) {
        if (!sel_id.empty() && r.id == sel_id) {
            inspected = &r;
            break;
        }
    }
    if (!inspected && !rows.empty()) inspected = &rows.front();

    auto inspector = div()
                         .flex()
                         .flex_row()
                         .items_center()
                         .justify_between()
                         .w_full()
                         .h(px(36.0f))
                         .px(px(24.0f))
                         .flex_shrink_0()
                         .bg(p.sidebar)
                         .border_t_1()
                         .border_color(p.divider);
    if (inspected) {
        inspector
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .flex_1()
                       .min_w(px(0.0f))
                       .child(text(inspected->process)
                                  .size(px(11.5f))
                                  .weight(FontWeight::SemiBold)
                                  .color(p.text)
                                  .no_wrap())
                       .child(text(inspected->inspector_meta.empty()
                                       ? std::string{}
                                       : (" · " + inspected->inspector_meta))
                                  .size(px(11.5f))
                                  .color(p.text_secondary)
                                  .ellipsis()))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(div()
                                  .id("conn-ins-add-rule")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(4.0f))
                                  .h(px(26.0f))
                                  .px(px(10.0f))
                                  .rounded(px(6.0f))
                                  .bg(p.accent_soft)
                                  .border_1()
                                  .border_color(p.accent_border)
                                  .cursor_pointer()
                                  .on_click([id = inspected->id, host = inspected->host, proc = inspected->process,
                                             on_ctx = cbs.on_open_context_menu](const ClickEvent& ev, Window&, App&) {
                                      if (on_ctx) {
                                          on_ctx(UiContextMenuState{
                                              UiContextMenuKind::Connection, id, host, proc,
                                              ev.position.x.value - 90.0f, ev.position.y.value - 180.0f});
                                      }
                                  })
                                  .child(text(tr("加规则")).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap())
                                  .child(render_icon(UiIcon::ChevronDown, p.accent, 13.0f)))
                       .child(div()
                                  .id("conn-ins-close")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .h(px(26.0f))
                                  .px(px(12.0f))
                                  .rounded(px(6.0f))
                                  .bg(p.danger_bg)
                                  .border_1()
                                  .border_color(p.danger_border)
                                  .cursor_pointer()
                                  .on_click([id = inspected->id, cb = cbs.on_close_connection](const ClickEvent&, Window&, App&) {
                                      if (cb) cb(id);
                                  })
                                  .child(text(tr("断开")).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.danger).no_wrap())));
    }

    return into_any_element(
        div()
            .flex()
            .flex_col()
            .size_full()
            .bg(p.canvas)
            .child(std::move(toolbar))
            .child(std::move(header))
            .child(std::move(list))
            .child(std::move(inspector)));
}

// ============================================================================
// 5. Rules View — Symmetrical 3-Stage Routing Pipeline (CCL-08, 11, 12, 13)
// ============================================================================

cgui::AnyElement render_rules_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    const bool loc = vm.settings.localize_terms && is_zh();

    // Symmetrical 3-Stage Pipeline Bar: [自定义规则 (●) › 内置规则 (●) › 订阅规则 (●)]
    auto make_stage_pill = [&](domain::RulesTab tab, std::string_view id, std::string_view label,
                               bool stage_on, float stage_w, std::function<void(bool)> on_toggle) {
        const bool is_act = (vm.rules_tab == tab);
        const Hsla sw_track = stage_on ? p.accent : p.switch_off;
        const float sw_op = stage_on ? (is_act ? 1.0f : 0.78f) : 1.0f;
        const float kx = animate_float(
            window,
            "__rst_k:" + std::string(id),
            stage_on ? 14.0f : 2.0f,
            std::chrono::milliseconds{145});

        auto mini_sw =
            div()
                .id(std::string(id) + "-sw")
                .relative()
                .w(px(26.0f))
                .h(px(14.0f))
                .flex_shrink_0()
                .rounded(px(7.0f))
                .bg(sw_track)
                .opacity(sw_op)
                .cursor_pointer()
                .on_click([stage_on, on_toggle = std::move(on_toggle)](const ClickEvent& ev, Window&, App&) {
                    ev.stop_propagation();
                    if (on_toggle) on_toggle(!stage_on);
                })
                .child(div()
                           .absolute()
                           .left(px(kx))
                           .top(px(2.0f))
                           .w(px(10.0f))
                           .h(px(10.0f))
                           .rounded_full()
                           .bg(p.knob));

        auto stage = div()
                         .id(id)
                         .flex()
                         .flex_row()
                         .items_center()
                         .justify_between()
                         .w(px(stage_w))
                         .h(px(28.0f))
                         .px(px(8.0f))
                         .rounded(px(6.5f))
                         .bg(is_act ? p.card : transparent_black())
                         .cursor_pointer()
                         .when(!is_act, [hv = p.card.with_alpha(0.45f)](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                         .on_click([tab, cb = cbs.on_set_rules_tab](const ClickEvent&, Window&, App&) {
                             if (cb) cb(tab);
                         })
                         .child(text(label)
                                    .size(px(11.5f))
                                    .weight(is_act ? FontWeight::SemiBold : (stage_on ? FontWeight::Medium : FontWeight::Normal))
                                    .color(is_act ? (stage_on ? p.text : p.text_secondary) : (stage_on ? p.text_secondary : p.muted))
                                    .no_wrap())
                         .child(std::move(mini_sw));
        if (is_act) {
            stage.border_1().border_color(p.accent);
        }
        return stage;
    };

    const float stg_w0 = is_zh() ? 118.0f : 128.0f;
    const float stg_w1 = is_zh() ? 110.0f : 128.0f;
    const float stg_w2 = is_zh() ? 110.0f : 128.0f;
    auto pipeline_bar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .h(px(34.0f))
            .p(px(3.0f))
            .flex_shrink_0()
            .rounded(px(9.0f))
            .bg(p.subtle)
            .border_1()
            .border_color(p.card_border)
            .child(make_stage_pill(domain::RulesTab::Custom, "rules-stage-0", tr("自定义规则"),
                                   vm.custom_rules_enabled, stg_w0, cbs.on_toggle_custom_rules_stage))
            .child(div().flex().items_center().justify_center().w(px(12.0f)).child(render_icon(UiIcon::ChevronRight, p.muted, 13.0f)))
            .child(make_stage_pill(domain::RulesTab::Builtin, "rules-stage-1", tr("内置规则"),
                                   vm.builtin_rules_enabled, stg_w1, cbs.on_toggle_builtin_rules_stage))
            .child(div().flex().items_center().justify_center().w(px(12.0f)).child(render_icon(UiIcon::ChevronRight, p.muted, 13.0f)))
            .child(make_stage_pill(domain::RulesTab::Subscription, "rules-stage-2", tr("订阅规则"),
                                   vm.subscription_rules_enabled, stg_w2, cbs.on_toggle_subscription_rules_stage));

    auto tb_right = div().flex().flex_row().items_center().gap(px(8.0f));
    if (vm.rules_tab == domain::RulesTab::Builtin) {
        const float sw = std::clamp(rl.content_w - (is_zh() ? 640.0f : 720.0f), 118.0f, 180.0f);
        const std::array<std::string_view, 2> det_lbls{tr("简略"), tr("详细")};
        const bool is_grid = (vm.builtin_view_mode == domain::BuiltinViewMode::Cards);
        const float vthumb_x = animate_float(window, "__rb_view_x", is_grid ? 3.0f : 31.0f, std::chrono::milliseconds{155});

        tb_right
            .child(div()
                       .w(px(sw))
                       .child(SearchField{"rules-search", handles.rules_search, std::string{tr("搜索...")}}
                                  .small()
                                  .h(px(28.0f))))
            .child(cclash_segmented(
                window,
                "rules-detail-seg",
                det_lbls,
                vm.builtin_detail_level == domain::BuiltinDetailLevel::Detailed ? 1u : 0u,
                p,
                28.0f,
                is_zh() ? 40.0f : 62.0f,
                [cb = cbs.on_set_builtin_detail_level](std::size_t idx) {
                    if (cb) cb(idx == 1u ? domain::BuiltinDetailLevel::Detailed : domain::BuiltinDetailLevel::Compact);
                }))
            .child(div()
                       .relative()
                       .flex()
                       .flex_row()
                       .items_center()
                       .h(px(28.0f))
                       .p(px(3.0f))
                       .gap(px(2.0f))
                       .rounded(px(7.0f))
                       .bg(p.subtle)
                       .border_1()
                       .border_color(p.card_border)
                       .child(div()
                                  .absolute()
                                  .left(px(vthumb_x))
                                  .top(px(3.0f))
                                  .bottom(px(3.0f))
                                  .w(px(26.0f))
                                  .rounded(px(5.0f))
                                  .bg(p.card)
                                  .border_1()
                                  .border_color(p.card_border))
                       .child(div()
                                  .id("rules-view-cards")
                                  .relative()
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(26.0f))
                                  .h(px(22.0f))
                                  .rounded(px(5.0f))
                                  .cursor_pointer()
                                  .on_click([cb = cbs.on_set_builtin_view_mode](const ClickEvent&, Window&, App&) {
                                      if (cb) cb(domain::BuiltinViewMode::Cards);
                                  })
                                  .child(render_icon(UiIcon::GridView, is_grid ? p.text : p.muted, 14.0f)))
                       .child(div()
                                  .id("rules-view-list")
                                  .relative()
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(26.0f))
                                  .h(px(22.0f))
                                  .rounded(px(5.0f))
                                  .cursor_pointer()
                                  .on_click([cb = cbs.on_set_builtin_view_mode](const ClickEvent&, Window&, App&) {
                                      if (cb) cb(domain::BuiltinViewMode::List);
                                  })
                                  .child(render_icon(UiIcon::ListView, !is_grid ? p.text : p.muted, 14.0f))))
            .child(div()
                       .id("rules-btn-reset")
                       .flex()
                       .items_center()
                       .justify_center()
                       .h(px(28.0f))
                       .px(px(12.0f))
                       .rounded(px(7.0f))
                       .bg(p.subtle)
                       .border_1()
                       .border_color(p.card_border)
                       .cursor_pointer()
                       .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                       .on_click([cb = cbs.on_reset_builtin_rules](const ClickEvent&, Window&, App&) {
                           if (cb) cb();
                       })
                       .child(text(tr("重置")).size(px(11.5f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap()));
    } else if (vm.rules_tab == domain::RulesTab::Custom) {
        tb_right
            .child(div()
                       .w(px(180.0f))
                       .child(SearchField{"rules-search", handles.rules_search, std::string{tr("搜索...")}}
                                  .small()
                                  .h(px(28.0f))))
            .child(div()
                       .id("rules-btn-new")
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_center()
                       .gap(px(5.0f))
                       .h(px(28.0f))
                       .px(px(12.0f))
                       .rounded(px(7.0f))
                       .bg(p.accent)
                       .cursor_pointer()
                       .on_click([cb = cbs.on_open_modal](const ClickEvent&, Window&, App&) {
                           if (cb) cb(UiModalState{UiModalKind::EditRule});
                       })
                       .child(render_icon(UiIcon::Plus, p.on_accent, 14.0f))
                       .child(text(tr("新建")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
    } else {
        tb_right.child(div()
                           .w(px(180.0f))
                           .child(SearchField{"rules-search", handles.rules_search, std::string{tr("搜索...")}}
                                      .small()
                                      .h(px(28.0f))));
    }

    auto toolbar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(46.0f))
            .px(px(24.0f))
            .flex_shrink_0()
            .bg(p.canvas)
            .border_b_1()
            .border_color(p.divider)
            .child(std::move(pipeline_bar))
            .child(std::move(tb_right));

    std::string q = vm.rules_search;
    if (q.empty() && handles.rules_search.valid()) {
        q = handles.rules_search.read(app).value();
    }

    auto make_policy_pill = [&](const std::string& raw_pol, const std::string& disp_override, bool enabled) -> AnyElement {
        const std::string shown = !disp_override.empty()
                                      ? disp_override
                                      : domain::display_policy_name(raw_pol, loc);
        Hsla bg = p.accent_soft;
        Hsla fg = p.accent;
        Hsla bd = p.accent_border;
        if (domain::iequals(raw_pol, "DIRECT")) {
            bg = p.success_bg; fg = p.success; bd = p.success_border;
        } else if (domain::iequals(raw_pol, "REJECT") || domain::iequals(raw_pol, "REJECT-DROP")) {
            bg = p.danger_bg; fg = p.danger; bd = p.danger_border;
        }
        if (!enabled) {
            bg = p.subtle; fg = p.muted; bd = p.card_border;
        }
        return status_pill(shown, bg, fg, bd, p, false, 22.0f, 9.0f, 6.0f, 11.0f);
    };

    AnyElement body;

    if (vm.rules_tab == domain::RulesTab::Custom) {
        // Stage 1: Custom Rules (CCL-12)
        const float rtype_w = (rl.content_w < 700.0f) ? 128.0f : 164.0f;
        const float rpol_w = (rl.content_w < 700.0f) ? 120.0f : 166.0f;

        auto card = div()
                        .flex()
                        .flex_col()
                        .w_full()
                        .flex_shrink_0()
                        .rounded(px(12.0f))
                        .bg(p.card)
                        .border_1()
                        .border_color(p.card_border)
                        .overflow_hidden()
                        .child(div()
                                   .flex()
                                   .flex_row()
                                   .items_center()
                                   .w_full()
                                   .h(px(34.0f))
                                   .bg(p.sidebar)
                                   .child(div().w(px(40.0f)).flex_shrink_0())
                                   .child(div().w(px(rtype_w)).flex_shrink_0().child(
                                       text(tr("规则类型")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                                   .child(div().flex_1().min_w(px(120.0f)).child(
                                       text(tr("匹配内容")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                                   .child(div().w(px(rpol_w)).flex_shrink_0().child(
                                       text(tr("目标策略")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                                   .child(div().w(px(114.0f)).flex_shrink_0().child(
                                       text(tr("启用")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap())));

        for (std::size_t i = 0; i < vm.custom_rules.size(); ++i) {
            const auto& r = vm.custom_rules[i];
            const std::string disp_type = !r.display_rule_type.empty()
                                              ? r.display_rule_type
                                              : std::string(domain::display_rule_type(r.rule_type, loc));
            const std::string disp_payload = !r.display_payload.empty()
                                                 ? r.display_payload
                                                 : domain::display_rule_payload(r.rule_type, r.payload, loc);
            const std::string disp_pol = !r.display_policy.empty()
                                             ? r.display_policy
                                             : domain::display_policy_name(r.policy, loc);
            if (!q.empty()) {
                const bool match =
                    domain::matches_bilingual_term(r.rule_type, disp_type, q) ||
                    domain::matches_bilingual_term(r.payload, disp_payload, q) ||
                    domain::matches_bilingual_term(r.policy, disp_pol, q);
                if (!match) continue;
            }
            card.child(
                div()
                    .id(ElementId::indexed("custom-rule-row", i))
                    .flex()
                    .flex_row()
                    .items_center()
                    .w_full()
                    .h(px(48.0f))
                    .border_t_1()
                    .border_color(p.divider)
                    .child(div().w(px(40.0f)).flex().items_center().justify_center().flex_shrink_0().child(
                        render_icon(UiIcon::Grip, p.muted, 15.0f)))
                    .child(div().w(px(rtype_w)).flex_shrink_0().pr(px(8.0f)).child(
                        text(disp_type)
                            .size(px(12.0f))
                            .weight(FontWeight::SemiBold)
                            .color(r.enabled ? p.text_secondary : p.muted)
                            .no_wrap()))
                    .child(div().flex_1().min_w(px(120.0f)).pr(px(10.0f)).child(
                        text(disp_payload)
                            .size(px(12.0f))
                            .weight(r.enabled ? FontWeight::Medium : FontWeight::Normal)
                            .color(r.enabled ? p.text : p.muted)
                            .ellipsis()))
                    .child(div().w(px(rpol_w)).flex().flex_row().items_center().flex_shrink_0().child(
                        make_policy_pill(r.policy, disp_pol, r.enabled)))
                    .child(div().w(px(64.0f)).flex().items_center().flex_shrink_0().child(
                        cclash_toggle(window, "rule-sw-" + r.id, r.enabled, p, p.accent,
                                      [id = r.id, cb = cbs.on_toggle_custom_rule](bool next) {
                                          if (cb) cb(id, next);
                                      })))
                    .child(div().w(px(50.0f)).flex().items_center().justify_center().flex_shrink_0().child(
                        div()
                            .id(ElementId::indexed("rule-more", i))
                            .flex()
                            .items_center()
                            .justify_center()
                            .w(px(28.0f))
                            .h(px(28.0f))
                            .rounded(px(7.0f))
                            .cursor_pointer()
                            .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                            .on_click([id = r.id, pl = r.payload, open_ctx = cbs.on_open_context_menu](
                                          const ClickEvent& ev, Window&, App&) {
                                if (open_ctx) {
                                    open_ctx(UiContextMenuState{
                                        UiContextMenuKind::Rule, id, pl, {},
                                        ev.position.x.value - 130.0f, ev.position.y.value + 6.0f});
                                }
                            })
                            .child(render_icon(UiIcon::MoreH, p.muted, 15.0f)))));
        }

        body = into_any_element(
            div()
                .id("rules-custom-scroll")
                .flex()
                .flex_col()
                .flex_1()
                .min_h(px(0.0f))
                .w_full()
                .px(px(24.0f))
                .py(px(16.0f))
                .opacity(vm.custom_rules_enabled ? 1.0f : 0.55f)
                .overflow_y_scroll()
                .track_scroll(handles.rules_custom_scroll)
                .child(std::move(card)));
    } else if (vm.rules_tab == domain::RulesTab::Builtin) {
        // Stage 2: Built-in Rules (CCL-08 & CCL-11 — 128px 11-Category Rail + 4-Mode Grid/List)
        constexpr std::array<domain::RulePackCategory, 11> kCats{
            domain::RulePackCategory::All,
            domain::RulePackCategory::Lan,
            domain::RulePackCategory::Office,
            domain::RulePackCategory::System,
            domain::RulePackCategory::Game,
            domain::RulePackCategory::Scholar,
            domain::RulePackCategory::Dev,
            domain::RulePackCategory::Ai,
            domain::RulePackCategory::Comm,
            domain::RulePackCategory::Media,
            domain::RulePackCategory::Download,
        };

        auto cat_rail = div()
                            .id("rules-cat-rail")
                            .flex()
                            .flex_col()
                            .w(px(132.0f))
                            .h_full()
                            .flex_shrink_0()
                            .pl(px(12.0f))
                            .pr(px(10.0f))
                            .py(px(12.0f))
                            .gap(px(3.0f))
                            .bg(p.sidebar)
                            .border_r_1()
                            .border_color(p.divider)
                            .overflow_y_scroll()
                            .track_scroll(handles.rule_cat_rail_scroll);

        for (std::size_t ci = 0; ci < kCats.size(); ++ci) {
            const auto cat = kCats[ci];
            const bool sel = (vm.builtin_category == cat);
            auto row = div()
                           .id(ElementId::indexed("rules-cat", ci))
                           .relative()
                           .flex()
                           .flex_row()
                           .items_center()
                           .w_full()
                           .h(px(32.0f))
                           .px(px(12.0f))
                           .flex_shrink_0()
                           .rounded(px(7.0f))
                           .bg(animate_color(
                               window, ElementId::indexed("__rl_cat_bg", static_cast<std::size_t>(cat)),
                               sel ? p.nav_active : transparent_black(), std::chrono::milliseconds{145}))
                           .cursor_pointer()
                           .when(!sel, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                           .on_click([cat, cb = cbs.on_set_builtin_category](const ClickEvent&, Window&, App&) {
                               if (cb) cb(cat);
                           })
                           .child(text(domain::category_label(cat, is_zh()))
                                      .size(px(12.0f))
                                      .weight(sel ? FontWeight::SemiBold : FontWeight::Medium)
                                      .color(sel ? p.text : p.text_secondary)
                                      .no_wrap());
            if (sel) {
                row.child(div()
                              .absolute()
                              .left_0()
                              .top(px(7.0f))
                              .w(px(3.0f))
                              .h(px(18.0f))
                              .rounded(px(1.5f))
                              .bg(p.accent));
            }
            cat_rail.child(std::move(row));
        }

        // Filter 28 atomic packs by category & bilingual search
        std::vector<const UiRulePackCard*> visible_packs;
        visible_packs.reserve(vm.rule_packs.size());
        for (const auto& pk : vm.rule_packs) {
            if (vm.builtin_category != domain::RulePackCategory::All && pk.category != vm.builtin_category) {
                continue;
            }
            if (!q.empty()) {
                const bool match =
                    domain::icontains(pk.title, q) ||
                    domain::icontains(pk.subtitle, q) ||
                    domain::icontains(pk.search_keywords, q) ||
                    domain::icontains(pk.detail_line_1, q) ||
                    domain::icontains(pk.detail_line_2, q) ||
                    domain::matches_bilingual_term(pk.resolved_policy, pk.display_policy, q);
                if (!match) continue;
            }
            visible_packs.push_back(&pk);
        }

        const bool is_detailed = (vm.builtin_detail_level == domain::BuiltinDetailLevel::Detailed);
        const bool is_list = (vm.builtin_view_mode == domain::BuiltinViewMode::List);

        auto resolve_pack_details = [&](const UiRulePackCard& pk) -> std::pair<std::string, std::string> {
            if (!pk.detail_line_1.empty() || !pk.detail_line_2.empty()) {
                return {pk.detail_line_1, pk.detail_line_2};
            }
            return domain::format_builtin_pack_detail_lines(pk.id, pk.mode, loc);
        };

        auto resolve_pack_policy_label = [&](const UiRulePackCard& pk) -> std::string {
            if (pk.mode == domain::RulePackMode::Off) return std::string{tr("未启用")};
            if (pk.mode == domain::RulePackMode::Direct) return domain::display_policy_name("DIRECT", loc);
            if (!pk.display_policy.empty()) return pk.display_policy;
            const std::string raw = pk.resolved_policy.empty() ? std::string{"PROXY"} : pk.resolved_policy;
            return domain::display_policy_name(raw, loc);
        };

        auto right_canvas = div()
                                .id("rules-builtin-scroll")
                                .flex()
                                .flex_col()
                                .flex_1()
                                .min_w(px(0.0f))
                                .h_full()
                                .pl(px(16.0f))
                                .pr(px(24.0f))
                                .py(px(14.0f))
                                .opacity(vm.builtin_rules_enabled ? 1.0f : 0.55f)
                                .overflow_y_scroll()
                                .track_scroll(handles.rules_builtin_scroll);

        if (!is_list) {
            // Cards View (Compact = CCL-08, Detailed = Expanded White-Box Cards)
            const float right_grid_w = std::max(260.0f, (rl.content_w + 48.0f) - 132.0f - 40.0f);
            const std::size_t pack_cols = std::clamp<std::size_t>(
                static_cast<std::size_t>((right_grid_w + 12.0f) / (336.0f + 12.0f)), 1u, 4u);
            std::vector<AnyElement> cards;
            cards.reserve(visible_packs.size());

            for (const UiRulePackCard* pkp : visible_packs) {
                const auto& pk = *pkp;
                const bool is_dir = (pk.mode == domain::RulePackMode::Direct);
                const bool is_prx = (pk.mode == domain::RulePackMode::Proxy);
                const Hsla target_bd = is_prx ? p.accent_border : (is_dir ? p.success_border : p.card_border);
                const Hsla card_bd = animate_color(
                    window, ElementId::from_string("__rp_cbd:" + pk.id), target_bd, std::chrono::milliseconds{155});
                auto bot_row = div()
                                   .flex()
                                   .flex_row()
                                   .items_center()
                                   .justify_between()
                                   .gap(px(8.0f))
                                   .child(text(pk.subtitle).size(px(11.0f)).color(p.muted).ellipsis());
                if (is_prx) {
                    const std::string pol_lbl = resolve_pack_policy_label(pk);
                    bot_row.child(
                        div()
                            .id("rp-pol-" + pk.id)
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(3.0f))
                            .rounded(px(4.0f))
                            .px(px(3.0f))
                            .py(px(1.0f))
                            .cursor_pointer()
                            .hover([hv = p.accent_soft](auto& s) { s.bg(hv); })
                            .on_click([id = pk.id, ttl = pk.title, ov = pk.policy_override,
                                       open_ctx = cbs.on_open_context_menu](
                                          const ClickEvent& ev, Window&, App&) {
                                if (open_ctx) {
                                    open_ctx(UiContextMenuState{
                                        UiContextMenuKind::RulePackPolicy, id, ttl, ov,
                                        ev.position.x.value - 110.0f, ev.position.y.value + 8.0f});
                                }
                            })
                            .child(render_icon(UiIcon::ArrowRightSm, p.accent, 11.0f))
                            .child(text(pol_lbl)
                                       .size(px(10.5f))
                                       .weight(FontWeight::SemiBold)
                                       .color(p.accent)
                                       .no_wrap()));
                }

                auto card = div()
                                .id(ElementId::from_string("rp-card-" + pk.id))
                                .animate_bounds()
                                .relative()
                                .flex()
                                .flex_col()
                                .justify_between()
                                .w_full()
                                .min_w(px(0.0f))
                                .h(px(is_detailed ? 104.0f : 71.0f))
                                .px(px(14.0f))
                                .py(px(11.0f))
                                .rounded(px(10.0f))
                                .bg(p.card)
                                .border_1()
                                .border_color(card_bd)
                                .child(div()
                                           .flex()
                                           .flex_row()
                                           .items_center()
                                           .justify_between()
                                           .gap(px(8.0f))
                                           .child(text(pk.title)
                                                      .size(px(13.0f))
                                                      .weight(FontWeight::SemiBold)
                                                      .color(pk.mode == domain::RulePackMode::Off ? p.text_secondary : p.text)
                                                      .ellipsis())
                                           .child(three_state_pack_pill(
                                               window, "rp-seg-" + pk.id, pk.mode, p,
                                               [id = pk.id, cb = cbs.on_set_rule_pack_mode](domain::RulePackMode next) {
                                                   if (cb) cb(id, next);
                                               })))
                                .child(std::move(bot_row));

                if (is_detailed) {
                    const auto [d1, d2] = resolve_pack_details(pk);
                    card.child(
                        div()
                            .flex()
                            .flex_col()
                            .gap(px(2.0f))
                            .pt(px(4.0f))
                            .border_t_1()
                            .border_color(p.divider)
                            .child(text(d1).size(px(10.0f)).color(p.text_secondary).ellipsis())
                            .child(text(d2).size(px(10.0f)).color(p.muted).ellipsis()));
                }

                if (is_prx || is_dir) {
                    card.child(div()
                                   .absolute()
                                   .left_0()
                                   .top(px(12.0f))
                                   .bottom(px(12.0f))
                                   .w(px(3.0f))
                                   .rounded(px(1.5f))
                                   .bg(is_prx ? p.accent : p.success));
                }

                cards.push_back(into_any_element(std::move(card)));
            }

            right_canvas.child(responsive_grid(pack_cols, px(12.0f), std::move(cards)).flex_shrink_0());
        } else {
            // List View (Compact = 44px rows, Detailed = CCL-11 67px white-box rows)
            auto tbl = div()
                           .flex()
                           .flex_col()
                           .w_full()
                           .flex_shrink_0()
                           .rounded(px(12.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(p.card_border)
                           .overflow_hidden()
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .w_full()
                                      .h(px(32.0f))
                                      .px(px(16.0f))
                                      .bg(p.sidebar)
                                      .child(div().w(px(108.0f)).flex_shrink_0().child(
                                          text(tr("名称")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                                      .child(div().flex_1().min_w(px(160.0f)).pr(px(10.0f)).child(
                                          text(is_detailed ? tr("规则明细") : tr("覆盖范围"))
                                              .size(px(11.0f))
                                              .weight(FontWeight::SemiBold)
                                              .color(p.muted)
                                              .no_wrap()))
                                      .child(div().w(px(100.0f)).flex_shrink_0().child(
                                          text(tr("目标策略")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                                      .child(div().w(px(100.0f)).flex_shrink_0().child(
                                          text(tr("模式")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap())));

            for (std::size_t idx = 0; idx < visible_packs.size(); ++idx) {
                const auto& pk = *visible_packs[idx];
                const bool is_dir = (pk.mode == domain::RulePackMode::Direct);
                const bool is_prx = (pk.mode == domain::RulePackMode::Proxy);

                AnyElement mid_cell;
                if (is_detailed) {
                    const auto [d1, d2] = resolve_pack_details(pk);
                    mid_cell = into_any_element(
                        div()
                            .flex()
                            .flex_col()
                            .justify_center()
                            .flex_1()
                            .min_w(px(160.0f))
                            .pr(px(10.0f))
                            .gap(px(4.0f))
                            .child(text(d1).size(px(10.0f)).color(p.text_secondary).ellipsis())
                            .child(text(d2).size(px(10.0f)).color(p.muted).ellipsis()));
                } else {
                    mid_cell = into_any_element(
                        div()
                            .flex_1()
                            .min_w(px(160.0f))
                            .pr(px(10.0f))
                            .child(text(pk.subtitle).size(px(11.5f)).color(p.text_secondary).ellipsis()));
                }

                auto pol_cell = div()
                                    .id(ElementId::indexed("rpl-pol", idx))
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .w(px(100.0f))
                                    .flex_shrink_0();
                if (is_prx) {
                    const std::string pol_lbl = resolve_pack_policy_label(pk);
                    pol_cell
                        .cursor_pointer()
                        .on_click([id = pk.id, ttl = pk.title, ov = pk.policy_override,
                                   open_ctx = cbs.on_open_context_menu](const ClickEvent& ev, Window&, App&) {
                            if (open_ctx) {
                                open_ctx(UiContextMenuState{
                                    UiContextMenuKind::RulePackPolicy, id, ttl, ov,
                                    ev.position.x.value - 110.0f, ev.position.y.value + 8.0f});
                            }
                        })
                        .child(status_pill(pol_lbl, p.accent_soft, p.accent, p.accent_border, p, false, 22.0f, 8.0f, 6.0f, 10.5f));
                } else {
                    pol_cell.child(text("—").size(px(11.5f)).color(p.muted).no_wrap());
                }

                auto row = div()
                               .id(ElementId::indexed("rpl-row", idx))
                               .relative()
                               .flex()
                               .flex_row()
                               .items_center()
                               .w_full()
                               .h(px(is_detailed ? 67.0f : 44.0f))
                               .px(px(16.0f))
                               .border_t_1()
                               .border_color(p.divider)
                               .child(div()
                                          .flex()
                                          .flex_col()
                                          .justify_center()
                                          .w(px(108.0f))
                                          .flex_shrink_0()
                                          .pr(px(8.0f))
                                          .gap(px(2.0f))
                                          .child(text(pk.title)
                                                     .size(px(12.5f))
                                                     .weight(FontWeight::SemiBold)
                                                     .color(pk.mode == domain::RulePackMode::Off ? p.text_secondary : p.text)
                                                     .ellipsis())
                                          .child(text(domain::category_label(pk.category, is_zh()))
                                                     .size(px(10.0f))
                                                     .color(p.muted)
                                                     .no_wrap()))
                               .child(std::move(mid_cell))
                               .child(std::move(pol_cell))
                               .child(div()
                                          .flex()
                                          .items_center()
                                          .w(px(100.0f))
                                          .flex_shrink_0()
                                          .child(three_state_pack_pill(
                                              window, "rpl-seg-" + pk.id, pk.mode, p,
                                              [id = pk.id, cb = cbs.on_set_rule_pack_mode](domain::RulePackMode next) {
                                                  if (cb) cb(id, next);
                                              })));
                if (is_prx || is_dir) {
                    row.child(div()
                                  .absolute()
                                  .left_0()
                                  .top(px(10.0f))
                                  .bottom(px(10.0f))
                                  .w(px(3.0f))
                                  .rounded(px(1.5f))
                                  .bg(is_prx ? p.accent : p.success));
                }
                tbl.child(std::move(row));
            }
            right_canvas.child(std::move(tbl));
        }

        body = into_any_element(
            div()
                .flex()
                .flex_row()
                .flex_1()
                .min_h(px(0.0f))
                .w_full()
                .child(std::move(cat_rail))
                .child(std::move(right_canvas)));
    } else {
        // Stage 3: Subscription Rules (CCL-13 — O(1) shared_ptr render, zero per-frame O(N) copy)
        static const auto kEmptyRules = std::make_shared<const std::vector<UiRuleRow>>();
        const auto src_rules = vm.subscription_rules ? vm.subscription_rules : kEmptyRules;

        std::shared_ptr<const std::vector<std::size_t>> filtered_indices;
        if (!q.empty()) {
            if (handles.sub_rules_cache_src != src_rules.get() ||
                handles.sub_rules_cache_query != q ||
                handles.sub_rules_cache_loc != loc ||
                !handles.sub_rules_cache_indices) {
                auto idx_vec = std::make_shared<std::vector<std::size_t>>();
                idx_vec->reserve(std::min<std::size_t>(src_rules->size(), 256u));
                for (std::size_t i = 0; i < src_rules->size(); ++i) {
                    const auto& r = (*src_rules)[i];
                    const std::string_view dt = !r.display_rule_type.empty()
                                                    ? std::string_view{r.display_rule_type}
                                                    : domain::display_rule_type(r.rule_type, loc);
                    const std::string dp = !r.display_payload.empty()
                                               ? r.display_payload
                                               : domain::display_rule_payload(r.rule_type, r.payload, loc);
                    const std::string dpol = !r.display_policy.empty()
                                                 ? r.display_policy
                                                 : domain::display_policy_name(r.policy, loc);
                    if (domain::matches_bilingual_term(r.rule_type, dt, q) ||
                        domain::matches_bilingual_term(r.payload, dp, q) ||
                        domain::matches_bilingual_term(r.policy, dpol, q)) {
                        idx_vec->push_back(i);
                    }
                }
                handles.sub_rules_cache_src = src_rules.get();
                handles.sub_rules_cache_query = q;
                handles.sub_rules_cache_loc = loc;
                handles.sub_rules_cache_indices = std::move(idx_vec);
            }
            filtered_indices = handles.sub_rules_cache_indices;
        }

        const std::size_t row_count = filtered_indices ? filtered_indices->size() : src_rules->size();

        auto hdr = div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .w_full()
                       .h(px(34.0f))
                       .px(px(18.0f))
                       .flex_shrink_0()
                       .bg(p.sidebar)
                       .border_b_1()
                       .border_color(p.divider)
                       .child(div().w(px(66.0f)).flex_shrink_0().child(
                           text("#").size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted)))
                       .child(div().w(px(148.0f)).flex_shrink_0().child(
                           text(tr("规则类型")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted)))
                       .child(div().flex_1().min_w(px(160.0f)).child(
                           text(tr("匹配内容")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted)))
                       .child(div().w(px(150.0f)).flex_shrink_0().child(
                           text(tr("目标策略")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted)));

        auto vlist =
            uniform_list(
                row_count,
                px(42.0f),
                [src_rules, filtered_indices, p, loc](std::size_t first, std::size_t end) {
                    std::vector<AnyElement> out;
                    out.reserve(end - first);
                    for (std::size_t i = first; i < end; ++i) {
                        const std::size_t row_idx = filtered_indices ? (*filtered_indices)[i] : i;
                        if (row_idx >= src_rules->size()) continue;
                        const auto& r = (*src_rules)[row_idx];
                        const std::string disp_type = !r.display_rule_type.empty()
                                                          ? r.display_rule_type
                                                          : std::string(domain::display_rule_type(r.rule_type, loc));
                        const std::string disp_payload = !r.display_payload.empty()
                                                             ? r.display_payload
                                                             : domain::display_rule_payload(r.rule_type, r.payload, loc);
                        const std::string disp_pol = !r.display_policy.empty()
                                                         ? r.display_policy
                                                         : domain::display_policy_name(r.policy, loc);
                        Hsla bg = p.accent_soft, fg = p.accent, bd = p.accent_border;
                        if (domain::iequals(r.policy, "DIRECT")) {
                            bg = p.success_bg; fg = p.success; bd = p.success_border;
                        } else if (domain::iequals(r.policy, "REJECT") || domain::iequals(r.policy, "REJECT-DROP")) {
                            bg = p.danger_bg; fg = p.danger; bd = p.danger_border;
                        }
                        const bool is_match = domain::iequals(r.rule_type, "MATCH");

                        out.push_back(into_any_element(
                            div()
                                .flex()
                                .flex_row()
                                .items_center()
                                .w_full()
                                .h(px(42.0f))
                                .px(px(18.0f))
                                .border_b_1()
                                .border_color(p.divider)
                                .child(div().w(px(66.0f)).flex_shrink_0().child(
                                    text("#" + std::to_string(r.index))
                                        .size(px(11.0f))
                                        .color(p.muted)))
                                .child(div().w(px(148.0f)).flex_shrink_0().child(
                                    text(disp_type)
                                        .size(px(12.0f))
                                        .weight(FontWeight::SemiBold)
                                        .color(p.text_secondary)))
                                .child(div().flex_1().min_w(px(160.0f)).pr(px(10.0f)).child(
                                    text(disp_payload)
                                        .size(px(12.0f))
                                        .color(is_match ? p.muted : p.text)
                                        .ellipsis()))
                                .child(div().w(px(150.0f)).flex().flex_row().items_center().flex_shrink_0().child(
                                    status_pill(disp_pol, bg, fg, bd, p, false, 22.0f, 9.0f, 6.0f, 11.0f)))));
                    }
                    return out;
                })
                .track_scroll(handles.rules_sub_scroll)
                .scrollbar_color(p.muted.with_alpha(0.35f))
                .flex_1()
                .w_full()
                .min_h(px(0.0f));

        body = into_any_element(
            div()
                .flex()
                .flex_col()
                .flex_1()
                .min_h(px(0.0f))
                .w_full()
                .px(px(24.0f))
                .py(px(14.0f))
                .opacity(vm.subscription_rules_enabled ? 1.0f : 0.55f)
                .child(div()
                           .flex()
                           .flex_col()
                           .flex_1()
                           .min_h(px(0.0f))
                           .w_full()
                           .rounded(px(12.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(p.card_border)
                           .overflow_hidden()
                           .child(std::move(hdr))
                           .child(std::move(vlist))));
    }

    return into_any_element(
        div()
            .flex()
            .flex_col()
            .size_full()
            .bg(p.canvas)
            .child(std::move(toolbar))
            .child(std::move(body)));
}

// ============================================================================
// 6. Logs View (CCL-09)
// ============================================================================

cgui::AnyElement render_logs_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    const std::array<std::string_view, 4> lvl_labels{tr("全部"), tr("信息"), tr("警告"), tr("错误")};
    const std::size_t active_lvl = log_filter_to_seg_idx(vm.log_filter);
    auto seg = cclash_segmented(
        window, "logs-lvl-seg", lvl_labels, active_lvl, p, 28.0f, is_zh() ? 46.0f : 56.0f,
        [cb = cbs.on_set_log_filter](std::size_t idx) {
            if (cb) cb(seg_idx_to_log_filter(idx));
        });

    const float logs_search_w = std::clamp(rl.content_w * 0.22f, 136.0f, 240.0f);

    auto toolbar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(40.0f))
            .px(px(24.0f))
            .flex_shrink_0()
            .bg(p.canvas)
            .border_b_1()
            .border_color(p.divider)
            .child(std::move(seg))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(div()
                                  .w(px(logs_search_w))
                                  .child(SearchField{"logs-search", handles.logs_search, std::string{tr("搜索日志...")}}
                                             .small()
                                             .h(px(28.0f))))
                       .child(div()
                                  .id("logs-btn-pause")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(6.0f))
                                  .h(px(28.0f))
                                  .px(px(10.0f))
                                  .rounded(px(7.0f))
                                  .bg(animate_color(
                                      window, ElementId::from_string("__logs_pause_bg"),
                                      vm.logs_paused ? p.accent_soft : p.card, std::chrono::milliseconds{145}))
                                  .border_1()
                                  .border_color(animate_color(
                                      window, ElementId::from_string("__logs_pause_bd"),
                                      vm.logs_paused ? p.accent_border : p.card_border, std::chrono::milliseconds{145}))
                                  .cursor_pointer()
                                  .on_click([paused = vm.logs_paused, cb = cbs.on_toggle_logs_paused](
                                                const ClickEvent&, Window&, App&) {
                                      if (cb) cb(!paused);
                                  })
                                  .child(render_icon(vm.logs_paused ? UiIcon::Play : UiIcon::Pause,
                                               vm.logs_paused ? p.accent : p.text_secondary, 13.0f))
                                  .child(text(vm.logs_paused ? tr("继续") : tr("暂停"))
                                             .size(px(11.5f))
                                             .weight(FontWeight::Medium)
                                             .color(vm.logs_paused ? p.accent : p.text)
                                             .no_wrap()))
                       .child(div()
                                  .id("logs-btn-clear")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .h(px(28.0f))
                                  .px(px(12.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.card)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_clear_logs](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(text(tr("清空")).size(px(11.5f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap())));

    std::string q = vm.logs_search;
    if (q.empty() && handles.logs_search.valid()) {
        q = handles.logs_search.read(app).value();
    }

    struct IndexedLog {
        std::size_t orig_idx;
        UiLogRow row;
    };
    std::vector<IndexedLog> filtered;
    filtered.reserve(vm.logs.size());
    for (std::size_t i = 0; i < vm.logs.size(); ++i) {
        const auto& l = vm.logs[i];
        if (vm.log_filter.has_value() && l.level != *vm.log_filter) continue;
        if (!q.empty()) {
            if (!domain::icontains(l.timestamp, q) && !domain::icontains(l.payload, q)) continue;
        }
        filtered.push_back(IndexedLog{i, l});
    }

    auto vlist =
        uniform_list(
            filtered.size(),
            px(30.0f),
            [filtered, sel_idx = vm.selected_log_index, p, on_sel = cbs.on_select_log, on_copy = cbs.on_copy_text](
                std::size_t first, std::size_t end) {
                std::vector<AnyElement> out;
                out.reserve(end - first);
                for (std::size_t i = first; i < end; ++i) {
                    const auto& item = filtered[i];
                    const bool sel = sel_idx.has_value() && (*sel_idx == item.orig_idx);

                    std::string_view lvl_str = "INFO";
                    Hsla lcol = p.accent;
                    switch (item.row.level) {
                        case domain::LogLevel::Warning: lvl_str = "WARN"; lcol = p.warn; break;
                        case domain::LogLevel::Error:   lvl_str = "ERR";  lcol = p.danger; break;
                        case domain::LogLevel::Debug:   lvl_str = "DBG";  lcol = p.muted; break;
                        case domain::LogLevel::Info:    lvl_str = "INFO"; lcol = p.accent; break;
                    }

                    auto row_el =
                        div()
                            .id(ElementId::indexed("log-row", i))
                            .relative()
                            .flex()
                            .flex_row()
                            .items_center()
                            .w_full()
                            .h(px(30.0f))
                            .px(px(24.0f))
                            .bg(sel ? p.accent_soft : transparent_black())
                            .cursor_pointer()
                            .when(!sel, [hv = p.subtle.with_alpha(0.4f)](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                            .on_click([orig = item.orig_idx, payload = item.row.payload, on_sel, on_copy](
                                          const ClickEvent&, Window&, App&) {
                                if (on_sel) on_sel(orig);
                                if (on_copy) on_copy(payload);
                            })
                            .child(div().w(px(70.0f)).flex_shrink_0().child(
                                text(item.row.timestamp).font_family(p.font_mono).size(px(11.0f)).color(p.muted).no_wrap()))
                            .child(div().w(px(44.0f)).flex_shrink_0().child(
                                text(lvl_str).font_family(p.font_mono).size(px(11.0f)).weight(FontWeight::Bold).color(lcol).no_wrap()))
                            .child(div().flex_1().min_w(px(0.0f)).child(
                                text(item.row.payload)
                                    .font_family(p.font_mono)
                                    .size(px(11.0f))
                                    .color(sel ? p.text : p.text_secondary)
                                    .ellipsis()));
                    if (sel) {
                        row_el.child(div().absolute().left_0().top_0().bottom_0().w(px(2.5f)).bg(p.accent));
                    }
                    out.push_back(into_any_element(std::move(row_el)));
                }
                return out;
            })
            .track_scroll(handles.logs_scroll)
            .scrollbar_color(p.muted.with_alpha(0.35f))
            .flex_1()
            .w_full()
            .min_h(px(0.0f));

    return into_any_element(
        div()
            .flex()
            .flex_col()
            .size_full()
            .bg(p.canvas)
            .child(std::move(toolbar))
            .child(div().flex().flex_col().flex_1().min_h(px(0.0f)).w_full().pt(px(6.0f)).child(std::move(vlist))));
}

} // namespace cclash::ui
