#include <algorithm>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/i18n.hpp"
#include "cclash/ui/workbench_state.hpp"
#include "host/android_host_actions.hpp"

import std;
import cgui;
import cgui.kit;
import cclash.core;
import cclash.ui.common;

#include "host/app_icon_cache.hpp"
#include "shell/mobile_router.hpp"
#include "shell/mobile_ui_context.hpp"
#include "views/mobile_widgets.hpp"
#include "views/views_registry.hpp"

namespace cclash::android::views {

namespace {

using namespace cgui;
using cclash::i18n::tr;

Hsla latency_color(std::int32_t ms, const ui::UiPalette& p) noexcept {
    if (ms < 0) return p.danger;
    if (ms == 0) return p.muted;
    if (ms < 100) return p.success;
    if (ms < 260) return p.warn;
    return p.danger;
}

std::string format_delay_text(std::int32_t ms) {
    if (ms < 0) return std::string{tr("超时")};
    if (ms == 0) return "--";
    return std::to_string(ms) + " ms";
}

std::string_view region_label(std::string_view code) noexcept {
    if (code == "HK") return tr("香港");
    if (code == "JP") return tr("日本");
    if (code == "SG") return tr("新加坡");
    if (code == "TW") return tr("台湾");
    if (code == "US") return tr("美国");
    if (code == "DE") return tr("德国");
    if (code == "KR") return tr("韩国");
    if (code == "GB") return tr("英国");
    return code;
}

std::string_view sort_label(domain::SortMode mode) noexcept {
    switch (mode) {
        case domain::SortMode::Default: return tr("默认");
        case domain::SortMode::Latency: return tr("延迟");
        case domain::SortMode::Name:    return tr("名称");
    }
    return tr("默认");
}

AnyElement make_flag_box(std::string_view code, const ui::UiPalette& p, float w = 18.0f, float h = 13.0f) {
    const std::string_view svg = ui::flag_svg(code);
    const Hsla bd = p.is_dark ? white().with_alpha(0.18f) : hex(0x0F172A).with_alpha(0.14f);
    auto box = div().flex().items_center().justify_center().w(px(w)).h(px(h))
                   .flex_shrink_0().rounded(px(2.5f)).overflow_hidden().border_1().border_color(bd);
    if (!svg.empty()) {
        box.child(svg_image(svg).w(px(w)).h(px(h)));
    } else {
        box.bg(p.subtle);
        box.child(ui::render_icon(ui::UiIcon::Globe, p.muted, std::max(8.0f, h - 2.0f)));
    }
    return into_any_element(std::move(box));
}

bool is_node_testing(const std::vector<std::string>& testing, std::string_view name) noexcept {
    return std::any_of(testing.begin(), testing.end(), [name](const std::string& s) { return s == name; });
}

AnyElement build_node_card(
    const ui::UiNodeCard& node,
    std::size_t idx,
    const std::string& group_name,
    bool testing,
    const ui::UiPalette& p,
    std::function<void(std::string, std::string)> on_select_node,
    std::function<void(std::string)> on_test_single) {
    const std::string title = node.display_name.empty() ? node.name : node.display_name;

    auto card = div().id("node_card", static_cast<std::uint64_t>(idx))
                    .flex().flex_row().items_center().justify_between().gap(px(10.0f)).w_full()
                    .px(px(12.0f)).py(px(11.0f)).rounded(px(13.0f))
                    .bg(node.selected ? p.accent_soft : p.card)
                    .border_1().border_color(node.selected ? p.accent_border : p.card_border)
                    .on_click([grp = group_name, nm = node.name, cb = std::move(on_select_node)](
                                  const ClickEvent&, Window&, App&) {
                        if (cb) cb(grp, nm);
                    });

    auto left = div().flex().flex_row().items_center().gap(px(10.0f)).flex_1().min_w_0();
    left.child(make_flag_box(node.region_code, p, 20.0f, 14.0f));

    auto info = div().flex().flex_col().flex_1().min_w_0().gap(px(3.0f));
    auto name_row = div().flex().flex_row().items_center().gap(px(6.0f)).min_w_0();
    if (node.selected) name_row.child(ui::render_icon(ui::UiIcon::Check, p.accent, 13.0f));
    name_row.child(text(title).size(px(13.0f))
                       .weight(node.selected ? FontWeight::Bold : FontWeight::Medium)
                       .color(node.selected ? p.accent : p.text).ellipsis());
    info.child(std::move(name_row));

    auto meta_row = div().flex().flex_row().items_center().gap(px(6.0f)).min_w_0();
    if (!node.protocol.empty()) {
        meta_row.child(text(node.protocol).size(px(10.5f)).color(p.text_secondary).ellipsis());
    }
    if (node.is_backup_sub) {
        meta_row.child(ui_widgets::status_badge(tr("备用订阅"), p.warn_bg, p.warn, p.warning_border));
    }
    info.child(std::move(meta_row));
    left.child(std::move(info));
    card.child(std::move(left));

    const std::string delay_lbl = testing ? std::string{tr("测速中")} : format_delay_text(node.delay_ms);
    const Hsla delay_fg = testing ? p.accent : latency_color(node.delay_ms, p);
    auto delay_pill = div().id("node_delay_pill", static_cast<std::uint64_t>(idx))
                          .flex().items_center().justify_center().h(px(28.0f)).px(px(10.0f))
                          .rounded(px(14.0f)).bg(p.subtle).border_1().border_color(p.card_border).flex_shrink_0()
                          .on_click([nm = node.name, cb = std::move(on_test_single)](
                                        const ClickEvent& ev, Window&, App&) {
                              ev.stop_propagation();
                              if (cb) cb(nm);
                          });
    delay_pill.child(text(delay_lbl).size(px(11.0f)).weight(FontWeight::SemiBold).color(delay_fg).no_wrap());
    card.child(std::move(delay_pill));
    return into_any_element(std::move(card));
}

} // namespace

AnyElement render_nodes_tab(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;

    const ui::UiGroupItem* active_grp = nullptr;
    for (const auto& g : vm.groups) {
        if (g.name == vm.selected_group) {
            active_grp = &g;
            break;
        }
    }
    if (!active_grp && !vm.groups.empty()) active_grp = &vm.groups.front();

    std::vector<std::string> reg_order;
    ankerl::unordered_dense::map<std::string, std::size_t> reg_counts;
    std::vector<const ui::UiNodeCard*> visible_nodes;
    if (active_grp) {
        visible_nodes.reserve(active_grp->nodes.size());
        for (const auto& n : active_grp->nodes) {
            if (!n.region_code.empty()) {
                auto [it, ins] = reg_counts.try_emplace(n.region_code, 0u);
                if (ins) reg_order.push_back(n.region_code);
                ++it->second;
            }
            if (!vm.region_filter.empty() && !domain::iequals(n.region_code, vm.region_filter)) continue;
            if (vm.hide_timeout_nodes && n.delay_ms < 0) continue;
            if (!vm.nodes_search.empty()) {
                const bool m = domain::icontains(n.display_name, vm.nodes_search) ||
                               domain::icontains(n.name, vm.nodes_search) ||
                               domain::icontains(n.region_code, vm.nodes_search) ||
                               domain::icontains(n.protocol, vm.nodes_search);
                if (!m) continue;
            }
            visible_nodes.push_back(&n);
        }
    }

    const std::string cnt_str = active_grp
                                    ? (std::to_string(visible_nodes.size()) + " / " +
                                       std::to_string(active_grp->nodes.size()))
                                    : std::string{"0"};
    auto header = ui_widgets::tab_header(
        tr("节点"), p, ctx.safe_top, ui_widgets::status_badge(cnt_str, p.subtle, p.text_secondary, p.card_border), true);

    // Top search + sort + group selector strip
    auto top_ctrl = div().flex().flex_col().w_full().px(px(14.0f)).pt(px(10.0f)).pb(px(8.0f))
                        .gap(px(8.0f)).bg(p.canvas).border_b_1().border_color(p.divider).flex_shrink_0();

    auto search_row = div().flex().flex_row().items_center().gap(px(8.0f)).w_full();
    auto search_pill = div().id("nodes_search_bar").flex().flex_row().items_center().justify_between()
                           .flex_1().min_w_0().h(px(34.0f)).px(px(12.0f)).gap(px(8.0f))
                           .rounded(px(17.0f)).bg(p.card).border_1().border_color(p.card_border)
                           .on_click([open_p = ctx.open_prompt, q = vm.nodes_search](
                                         const ClickEvent&, Window&, App&) {
                               if (open_p) open_p("node_search", tr("搜索节点..."), tr("搜索节点..."), q);
                           });
    auto srch_l = div().flex().flex_row().items_center().gap(px(7.0f)).flex_1().min_w_0();
    srch_l.child(ui::render_icon(ui::UiIcon::Search, p.muted, 14.0f));
    srch_l.child(text(vm.nodes_search.empty() ? std::string{tr("搜索节点...")} : vm.nodes_search)
                     .size(px(12.0f)).color(vm.nodes_search.empty() ? p.muted : p.text).ellipsis());
    search_pill.child(std::move(srch_l));
    if (!vm.nodes_search.empty()) {
        auto clr = div().id("nodes_search_clear").flex().items_center().justify_center()
                       .w(px(22.0f)).h(px(22.0f)).rounded(px(11.0f)).bg(p.subtle).flex_shrink_0()
                       .on_click([cb = cbs.on_nodes_search_changed](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           if (cb) cb({});
                       });
        clr.child(ui::render_icon(ui::UiIcon::Close, p.text_secondary, 11.0f));
        search_pill.child(std::move(clr));
    }
    search_row.child(std::move(search_pill));

    search_row.child(ui_widgets::pill_button(
        "nodes_sort_btn", 0, sort_label(vm.sort_mode), p.card, p.text, p.card_border,
        [cb = cbs.on_cycle_sort_mode]() { if (cb) cb(); }, ui::UiIcon::SortUp, 34.0f));
    top_ctrl.child(std::move(search_row));

    if (!vm.groups.empty()) {
        auto grp_strip = div().id("nodes_group_strip").flex().flex_row().items_center().gap(px(7.0f))
                             .w_full().overflow_x_scroll().show_scrollbar(false);
        for (std::size_t i = 0; i < vm.groups.size(); ++i) {
            const auto& g = vm.groups[i];
            const bool act = (active_grp && g.name == active_grp->name);
            const std::string lbl = g.display_name.empty() ? g.name : g.display_name;
            grp_strip.child(ui_widgets::chip_pill(
                "nodes_grp_chip", static_cast<std::uint64_t>(i), lbl, act, p,
                [nm = g.name, cb = cbs.on_select_group]() { if (cb) cb(nm); }));
        }
        top_ctrl.child(std::move(grp_strip));
    }

    // Scrollable Node List
    auto list = div().id("nodes_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll()
                    .track_scroll(ctx.router.scroll_for(MobileRouter::route_key_for_tab(MainTab::Nodes)))
                    .show_scrollbar(false).px(px(14.0f)).py(px(10.0f)).gap(px(8.0f));

    if (!active_grp) {
        auto act = ui_widgets::pill_button(
            "nodes_empty_import", 0, tr("导入订阅"), p.accent, p.on_accent, p.accent,
            [router = &ctx.router, req = ctx.request_render]() {
                router->push_subpage(SubPage::Profiles);
                if (req) req();
            },
            ui::UiIcon::Plus, 34.0f);
        list.child(ui_widgets::empty_state_card(
            ui::UiIcon::Nodes, tr("尚未添加订阅"),
            tr("导入订阅链接、本地文件或已有 Clash 配置"), p, std::move(act)));
    } else if (visible_nodes.empty()) {
        auto reset_btn = ui_widgets::pill_button(
            "nodes_clear_filters", 0, tr("重置"), p.accent_soft, p.accent, p.accent_border,
            [s_cb = cbs.on_nodes_search_changed, r_cb = cbs.on_set_region_filter]() {
                if (s_cb) s_cb({});
                if (r_cb) r_cb({});
            },
            std::nullopt, 32.0f);
        list.child(ui_widgets::empty_state_card(
            ui::UiIcon::Search, tr("暂无匹配节点", "No Matching Nodes"),
            tr("清除搜索条件或地区筛选以查看全部节点", "Clear search or region filter to view all nodes"),
            p, std::move(reset_btn)));
    } else {
        for (std::size_t i = 0; i < visible_nodes.size(); ++i) {
            const auto& n = *visible_nodes[i];
            list.child(build_node_card(
                n, i, active_grp->name, is_node_testing(vm.testing_nodes, n.name), p,
                cbs.on_select_node, cbs.on_test_single_node));
        }
    }

    // Bottom Thumb Dock: dynamic region chips + Region Lock button + Speedtest FAB
    auto dock = div().flex().flex_col().w_full().px(px(14.0f)).pt(px(8.0f)).pb(px(10.0f))
                    .gap(px(8.0f)).bg(p.titlebar).border_t_1().border_color(p.divider).flex_shrink_0();

    if (!reg_order.empty()) {
        auto reg_strip = div().id("nodes_region_strip").flex().flex_row().items_center().gap(px(6.0f))
                             .w_full().overflow_x_scroll().show_scrollbar(false);
        reg_strip.child(ui_widgets::chip_pill(
            "nodes_reg_all", 0, tr("全部"), vm.region_filter.empty(), p,
            [cb = cbs.on_set_region_filter]() { if (cb) cb({}); }));
        for (std::size_t i = 0; i < reg_order.size(); ++i) {
            const std::string& code = reg_order[i];
            const bool act = domain::iequals(vm.region_filter, code);
            const std::string lbl = std::string{region_label(code)} + " " + std::to_string(reg_counts[code]);
            reg_strip.child(ui_widgets::chip_pill(
                "nodes_reg_chip", static_cast<std::uint64_t>(i + 1u), lbl, act, p,
                [code, cb = cbs.on_set_region_filter]() { if (cb) cb(code); }));
        }
        dock.child(std::move(reg_strip));
    }

    auto act_row = div().flex().flex_row().items_center().justify_between().gap(px(10.0f)).w_full();
    const std::string locked_reg = !vm.settings.primary_locked_region.empty()
                                       ? vm.settings.primary_locked_region
                                       : vm.settings.sticky_target_region;
    const std::string lock_lbl = locked_reg.empty()
                                     ? (std::string{tr("固定地区")} + " · " + std::string{tr("托管")})
                                     : (std::string{tr("固定地区")} + " · " + std::string{region_label(locked_reg)});
    const bool lock_on = (vm.settings.region_lock_scope != domain::RegionLockScope::Off && !locked_reg.empty());
    act_row.child(ui_widgets::pill_button(
        "nodes_region_lock_btn", 0, lock_lbl,
        lock_on ? p.accent_soft : p.subtle,
        lock_on ? p.accent : p.text,
        lock_on ? p.accent_border : p.card_border,
        [router = &ctx.router, req = ctx.request_render, locked_reg,
         sw = vm.settings.region_lock_switch, ex = vm.settings.region_lock_exhausted,
         by_delay = (vm.sort_mode == domain::SortMode::Latency), hide_to = vm.hide_timeout_nodes]() {
            RegionLockSheet sheet;
            sheet.selected_region = locked_reg;
            sheet.switch_mode = (sw == domain::RegionLockSwitchMode::AutoFastest) ? 1 : 0;
            sheet.exhausted_policy = (ex == domain::RegionLockExhaustedPolicy::FallbackOther) ? 1 : 0;
            sheet.sort_by_delay = by_delay;
            sheet.hide_timeout = hide_to;
            router->open_sheet(std::move(sheet));
            if (req) req();
        },
        ui::UiIcon::ShieldCheck, 38.0f));

    const std::string grp_for_test = active_grp ? active_grp->name : vm.selected_group;
    act_row.child(ui_widgets::pill_button(
        "nodes_test_fab", 0, vm.speedtest_running ? tr("测速中") : tr("测速"),
        p.accent, p.on_accent, p.accent,
        [grp_for_test, on_grp = cbs.on_test_group_latency, on_all = cbs.on_test_all_groups]() {
            if (!grp_for_test.empty() && on_grp) on_grp(grp_for_test);
            else if (on_all) on_all();
        },
        ui::UiIcon::Bolt, 38.0f));
    dock.child(std::move(act_row));

    auto page = div().flex().flex_col().size_full().overflow_hidden();
    page.child(std::move(header));
    page.child(std::move(top_ctrl));
    page.child(std::move(list));
    page.child(std::move(dock));
    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
