#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/ui/node_list.hpp"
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
    if (ms <= 200) return p.success;
    if (ms <= 500) return p.warn;
    return p.danger;
}

std::string format_delay_text(std::int32_t ms) {
    if (ms < 0) return std::string{tr("超时")};
    if (ms == 0) return "--";
    return std::to_string(ms) + " ms";
}

AnyElement make_flag_box(std::string_view code, const ui::UiPalette& p, float w = 24.0f, float h = 17.0f) {
    const std::string_view svg = ui::flag_svg(code);
    const Hsla bd = p.is_dark ? white().with_alpha(0.18f) : hex(0x0F172A).with_alpha(0.14f);
    auto box = div().flex().items_center().justify_center().w(px(w)).h(px(h))
                   .flex_shrink_0().rounded(px(3.0f)).overflow_hidden().border_1().border_color(bd);
    if (!svg.empty()) {
        box.child(svg_image(svg).w(px(w)).h(px(h)));
    } else {
        box.bg(p.subtle);
        box.child(ui::render_icon(ui::UiIcon::Globe, p.muted, std::max(10.0f, h - 3.0f)));
    }
    return into_any_element(std::move(box));
}

AnyElement build_node_card(
    const ui::UiNodeCard& node,
    std::size_t idx,
    std::uint64_t reveal_key,
    const std::string& group_name,
    bool testing,
    const ui::UiPalette& p,
    const MobileUiContext& ctx,
    std::function<void(std::string, std::string)> on_select_node,
    std::function<void(std::string)> on_test_single) {
    const std::string title = domain::normalize_china_display_name(
        node.display_name.empty() ? node.name : node.display_name);
    const std::uint64_t nid = ui_widgets::stable_id_hash(node.name);

    const Hsla target_bg = node.selected ? p.accent_soft : p.card;
    const Hsla target_bd = node.selected ? p.accent : p.card_border;
    const Hsla card_bg = ctx.window
        ? animate_color(*ctx.window, ElementId::indexed("node_bg", nid), target_bg, std::chrono::milliseconds{180})
        : target_bg;
    const Hsla card_bd = ctx.window
        ? animate_color(*ctx.window, ElementId::indexed("node_bd", nid), target_bd, std::chrono::milliseconds{180})
        : target_bd;

    float enter_p = 1.0f;
    if (ctx.window && idx < 6u) {
        enter_p = animate_presence(
            *ctx.window,
            ElementId::indexed("node_enter", idx),
            reveal_key,
            std::chrono::milliseconds{180 + idx * 24u});
    }

    auto card = div().id("node_card", nid)
                    .animate_bounds(std::chrono::milliseconds{180})
                    .flex().flex_row().items_center().justify_between().gap(px(12.0f)).w_full()
                    .px(px(14.0f)).py(px(10.0f)).rounded(px(14.0f))
                    .bg(card_bg).border_1().border_color(card_bd)
                    .paint_offset({px(0.0f), px(10.0f * (1.0f - enter_p))})
                    .opacity(enter_p)
                    .active([&p](StyleRefinement& s) { s.bg(p.subtle); })
                    .on_click([grp = group_name, nm = node.name, cb = std::move(on_select_node)](
                                  const ClickEvent&, Window&, App&) {
                        if (cb) cb(grp, nm);
                    });

    auto left = div().flex().flex_row().items_center().gap(px(12.0f)).flex_1().min_w_0();
    left.child(make_flag_box(node.region_code, p));

    auto info = div().flex().flex_col().flex_1().min_w_0().gap(px(6.0f));
    info.child(text(title).size(px(14.5f)).weight(FontWeight::Bold)
                   .color(node.selected ? p.accent : p.text).ellipsis());

    auto meta_row = div().flex().flex_row().items_center().gap(px(6.0f)).min_w_0();
    if (!node.protocol.empty()) {
        std::string_view proto = node.protocol;
        if (const auto dot_pos = proto.find(" · "); dot_pos != std::string_view::npos) {
            proto = proto.substr(0, dot_pos);
        }
        meta_row.child(text(std::string{proto}).font_family(p.font_mono).size(px(10.5f))
                           .color(p.text_secondary).no_wrap());
    }
    if (node.is_backup_sub) {
        meta_row.child(ui_widgets::status_badge(tr("备用"), p.warn_bg, p.warn, p.warning_border));
    }
    info.child(std::move(meta_row));
    left.child(std::move(info));
    card.child(std::move(left));

    auto right = div().flex().flex_row().items_center().gap(px(10.0f)).flex_shrink_0();
    if (node.selected) right.child(ui::render_icon(ui::UiIcon::Check, p.accent, 14.0f));
    const std::string delay_lbl = testing ? std::string{tr("测速中")} : format_delay_text(node.delay_ms);
    const Hsla target_lat_fg = testing ? p.accent : latency_color(node.delay_ms, p);
    const Hsla lat_fg = ctx.window
        ? animate_color(*ctx.window, ElementId::indexed("node_lat_c", nid), target_lat_fg, std::chrono::milliseconds{200})
        : target_lat_fg;

    auto delay_btn = div().id("node_delay_pill", nid)
                         .flex().items_center().justify_center().px(px(6.0f)).py(px(4.0f)).rounded(px(8.0f))
                         .active([&p](StyleRefinement& s) { s.bg(p.subtle); })
                         .on_click([nm = node.name, cb = std::move(on_test_single)](
                                       const ClickEvent& ev, Window&, App&) {
                             ev.stop_propagation();
                             if (cb) cb(nm);
                         });
    delay_btn.child(text(delay_lbl).size(px(13.0f)).weight(FontWeight::SemiBold).color(lat_fg).no_wrap());

    if (testing) {
        right.child(std::move(delay_btn).with_animation(
            ElementId::indexed("node_test_pulse", nid),
            Animation(std::chrono::milliseconds{900}).repeat().with_easing(pulsating_between(0.42f, 1.0f)),
            [](Stateful<Div> el, float alpha) {
                return std::move(el).opacity(alpha);
            }));
    } else {
        right.child(std::move(delay_btn));
    }

    card.child(std::move(right));
    return into_any_element(std::move(card));
}

// Track #7 — Floating Speedtest Pill FAB with 1000ms spinning vector progress ring
AnyElement build_speedtest_fab(
    bool running,
    const ui::UiPalette& p,
    std::function<void()> on_test) {
    auto fab = div().id("nodes_test_fab")
                   .absolute().right(px(16.0f)).bottom(px(14.0f))
                   .flex().flex_row().items_center().justify_center().gap(px(7.0f))
                   .h(px(44.0f)).px(px(20.0f)).rounded(px(22.0f))
                   .bg(p.accent)
                   .shadow(BoxShadow{
                       Point<Pixels>{px(0.0f), px(8.0f)},
                       px(20.0f),
                       px(0.0f),
                       p.accent.with_alpha(p.is_dark ? 0.42f : 0.34f)})
                   .active([](StyleRefinement& s) { s.opacity(0.86f); })
                   .on_click([cb = std::move(on_test)](const ClickEvent&, Window&, App&) {
                       if (cb) cb();
                   });

    if (running) {
        auto spinner = div().w(px(18.0f)).h(px(18.0f)).flex_shrink_0().with_animation(
            "speedtest_fab_spin",
            Animation(std::chrono::milliseconds{1000}).repeat(),
            [fg = p.on_accent](Div box, float delta) {
                auto c = canvas([fg, delta](PaintContext& paint) {
                    const auto b = paint.bounds();
                    const Point<Pixels> ctr{
                        px(b.origin.x.value + b.size.width.value * 0.5f),
                        px(b.origin.y.value + b.size.height.value * 0.5f),
                    };
                    const float r = std::min(b.size.width.value, b.size.height.value) * 0.40f;
                    const float start_ang = delta * 2.0f * std::numbers::pi_v<float>;
                    const float sweep = 4.4f; // ~250 deg
                    constexpr std::size_t kSegs = 20;
                    std::array<Point<Pixels>, kSegs + 1> pts{};
                    for (std::size_t i = 0; i <= kSegs; ++i) {
                        const float ang = start_ang + sweep * (static_cast<float>(i) / static_cast<float>(kSegs));
                        pts[i] = {
                            px(ctr.x.value + std::cos(ang) * r),
                            px(ctr.y.value + std::sin(ang) * r),
                        };
                    }
                    paint.stroke_polyline(pts, px(2.2f), fg);
                });
                c.size_full();
                box.child(std::move(c));
                return box;
            });
        fab.child(std::move(spinner));
        fab.child(text(std::string{tr("测速中", "Testing")})
                      .size(px(14.0f)).weight(FontWeight::Bold).color(p.on_accent).no_wrap());
    } else {
        fab.child(ui::render_icon(ui::UiIcon::Bolt, p.on_accent, 15.0f));
        fab.child(text(std::string{tr("测速", "Test")})
                      .size(px(14.0f)).weight(FontWeight::Bold).color(p.on_accent).no_wrap());
    }
    return into_any_element(std::move(fab));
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

    const auto visible_nodes = active_grp ? ui::visible_nodes(active_grp->nodes, vm, vm.nodes_search)
                                          : std::vector<const ui::UiNodeCard*>{};
    const bool lock_on = vm.settings.region_lock_scope != domain::RegionLockScope::Off &&
                         !vm.settings.primary_locked_region.empty();
    const bool filter_active = !vm.nodes_search.empty() || !vm.region_filter.empty() || vm.hide_timeout_nodes ||
                               lock_on || vm.sort_mode != domain::SortMode::Latency;

    auto filter_btn = div().id("nodes_filter_btn").relative()
                          .flex().items_center().justify_center()
                          .w(px(36.0f)).h(px(36.0f)).rounded(px(18.0f))
                          .bg(p.card).border_1().border_color(filter_active ? p.accent_border : p.card_border)
                          .flex_shrink_0()
                          .active([&p](StyleRefinement& s) { s.bg(p.subtle); })
                          .on_click([&ctx, &vm](const ClickEvent&, Window&, App&) {
                              NodesFilterSheet sheet;
                              sheet.search = vm.nodes_search;
                              sheet.region = vm.region_filter;
                              sheet.sort_mode = vm.sort_mode;
                              sheet.hide_timeout = vm.hide_timeout_nodes;
                              if (vm.settings.region_lock_scope != domain::RegionLockScope::Off) {
                                  sheet.locked_region = vm.settings.primary_locked_region;
                              }
                              sheet.strict_block =
                                  (vm.settings.region_lock_exhausted == domain::RegionLockExhaustedPolicy::StrictBlock);
                              ctx.router.open_sheet(std::move(sheet));
                              if (ctx.request_render) ctx.request_render();
                          });
    filter_btn.child(ui_widgets::render_sliders_icon(filter_active ? p.accent : p.text, 16.0f));
    if (filter_active) {
        filter_btn.child(div().absolute().top(px(2.0f)).right(px(2.0f))
                             .w(px(7.0f)).h(px(7.0f)).rounded_full().bg(p.accent));
    }

    auto header = ui_widgets::tab_header(
        tr("节点"), p, ctx.safe_top,
        into_any_element(std::move(filter_btn)), false);

    auto page = div().relative().flex().flex_col().size_full().overflow_hidden().bg(p.canvas);
    page.child(std::move(header));

    // Single horizontal Group chip row (Artboard 04)
    if (!vm.groups.empty()) {
        auto grp_strip = div().id("nodes_group_strip").flex().flex_row().items_center().gap(px(8.0f))
                             .w_full().h(px(46.0f)).px(px(16.0f)).pt(px(2.0f)).pb(px(10.0f))
                             .overflow_x_scroll().show_scrollbar(false).flex_shrink_0();
        for (std::size_t i = 0; i < vm.groups.size(); ++i) {
            const auto& g = vm.groups[i];
            const bool act = (active_grp && g.name == active_grp->name);
            const std::string lbl = g.display_name.empty() ? g.name : g.display_name;
            auto chip = div().id("nodes_grp_chip", static_cast<std::uint64_t>(i))
                            .flex().flex_row().items_center().justify_center().gap(px(6.0f))
                            .h(px(34.0f)).px(px(14.0f)).rounded(px(17.0f))
                            .bg(act ? p.accent : p.card)
                            .border_1().border_color(act ? p.accent : p.card_border)
                            .flex_shrink_0()
                            .active([](StyleRefinement& s) { s.opacity(0.84f); })
                            .on_click([nm = g.name, cb = cbs.on_select_group](const ClickEvent&, Window&, App&) {
                                if (cb) cb(nm);
                            });
            chip.child(ui::render_icon(
                ui::resolve_group_icon(g.name, g.type),
                act ? p.on_accent : p.text_secondary, 14.0f));
            chip.child(text(lbl).size(px(13.0f))
                           .weight(act ? FontWeight::Bold : FontWeight::Medium)
                           .color(act ? p.on_accent : p.text_secondary).no_wrap());
            grp_strip.child(std::move(chip));
        }
        page.child(std::move(grp_strip));
    }

    // Airy Scrollable Node List (~72% screen area, Track #6 + Track #8)
    auto list = div().id("nodes_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll()
                    .track_scroll(ctx.router.scroll_for(MobileRouter::route_key_for_tab(MainTab::Nodes)))
                    .show_scrollbar(false).px(px(16.0f)).pt(px(2.0f)).pb(px(80.0f));

    auto inner = div().flex().flex_col().w_full().gap(px(10.0f))
                     .paint_offset({px(0.0f), px(ctx.overscroll_y_dp)});

    if (!active_grp) {
        const bool has_sub = !vm.profiles.empty() ||
                             (vm.has_profiles && !vm.active_profile_name.empty() && vm.active_profile_name != "-");
        const std::string active_sub_name =
            (!vm.active_profile_name.empty() && vm.active_profile_name != "-")
                ? vm.active_profile_name
                : (!vm.profiles.empty() ? vm.profiles.front().name : std::string{});
        const bool is_starting = !vm.core_running && vm.endpoint_status == ui::UiCheckStatus::Running;
        auto start_action = [start = cbs.on_start_core, toggle = cbs.on_toggle_vpn_core]() {
            if (start) start();
            else if (toggle) toggle();
        };

        if (!has_sub) {
            auto act = ui_widgets::pill_button(
                "nodes_empty_import", 0, tr("导入订阅"), p.accent, p.on_accent, p.accent,
                [&ctx]() { ctx.navigate_subpage(SubPage::Profiles); },
                ui::UiIcon::Plus, 36.0f);
            inner.child(ui_widgets::empty_state_card(
                ui::UiIcon::Nodes, tr("尚未添加订阅"),
                tr("导入订阅链接、本地文件或已有 Clash 配置"), p, std::move(act)));
        } else if (is_starting) {
            inner.child(ui_widgets::empty_state_card(
                ui::UiIcon::Power,
                tr("正在启动隧道...", "Starting tunnel..."),
                tr("正在加载订阅与策略组，请稍候", "Loading subscription and policy groups, please wait"),
                p, std::nullopt));
        } else if (!vm.core_running && vm.endpoint_status == ui::UiCheckStatus::Error && !vm.last_kernel_error.empty()) {
            auto act = ui_widgets::pill_button(
                "nodes_empty_retry", 0, tr("重新启动", "Restart"), p.accent, p.on_accent, p.accent,
                std::move(start_action), ui::UiIcon::Power, 36.0f);
            inner.child(ui_widgets::empty_state_card(
                ui::UiIcon::AlertCircle,
                tr("内核启动失败", "Core start failed"),
                vm.last_kernel_error, p, std::move(act)));
        } else if (!vm.core_running) {
            const std::string ready_sub =
                active_sub_name.empty()
                    ? std::string{tr("点击启动以连接并加载节点列表", "Tap Start to connect and load nodes")}
                    : (active_sub_name + " · " +
                       std::string{tr("点击启动以连接并加载节点列表", "Tap Start to connect and load nodes")});
            auto act = ui_widgets::pill_button(
                "nodes_empty_start", 0, tr("启动", "Start"), p.accent, p.on_accent, p.accent,
                std::move(start_action), ui::UiIcon::Power, 36.0f);
            inner.child(ui_widgets::empty_state_card(
                ui::UiIcon::Power,
                tr("订阅已就绪", "Subscription Ready"),
                ready_sub, p, std::move(act)));
        } else {
            auto act = ui_widgets::pill_button(
                "nodes_empty_refresh", 0, tr("刷新"), p.accent, p.on_accent, p.accent,
                [cb = cbs.on_refresh_proxies]() { if (cb) cb(); }, ui::UiIcon::Refresh, 36.0f);
            inner.child(ui_widgets::empty_state_card(
                ui::UiIcon::Nodes,
                tr("正在加载策略组...", "Loading policy groups..."),
                tr("内核已运行，点击刷新获取策略组列表", "Core is running, tap Refresh to load groups"),
                p, std::move(act)));
        }
    } else if (visible_nodes.empty()) {
        auto reset_btn = ui_widgets::pill_button(
            "nodes_clear_filters", 0, tr("重置筛选", "Reset Filters"), p.accent_soft, p.accent, p.accent_border,
            [s_cb = cbs.on_nodes_search_changed, r_cb = cbs.on_set_region_filter, h_cb = cbs.on_toggle_hide_timeout]() {
                if (s_cb) s_cb({});
                if (r_cb) r_cb({});
                if (h_cb) h_cb(false);
            },
            std::nullopt, 34.0f);
        inner.child(ui_widgets::empty_state_card(
            ui::UiIcon::Search, tr("暂无匹配节点", "No Matching Nodes"),
            tr("清除筛选条件以查看全部节点", "Clear active filters to view all nodes"),
            p, std::move(reset_btn)));
    } else {
        const std::uint64_t reveal_key =
            ui_widgets::stable_id_hash(active_grp->name) ^ (ctx.router.tab_transition_key * 1315423911ull);
        for (std::size_t i = 0; i < visible_nodes.size(); ++i) {
            const auto& n = *visible_nodes[i];
            inner.child(build_node_card(
                n, i, reveal_key, active_grp->name,
                vm.testing_nodes.contains(n.name), p, ctx,
                cbs.on_select_node, cbs.on_test_single_node));
        }
    }

    list.child(std::move(inner));
    page.child(std::move(list));

    if (!visible_nodes.empty()) {
        page.child(build_speedtest_fab(vm.speedtest_running, p,
            active_grp->name.empty() ? cbs.on_test_all_groups : cbs.on_test_active_view));
    }

    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
