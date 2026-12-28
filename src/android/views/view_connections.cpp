#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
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
using namespace ui_widgets;
using cclash::i18n::tr;

[[nodiscard]] std::string strip_host_port(std::string_view raw) {
    const std::string_view sv = domain::trim_sv(raw);
    if (sv.empty()) return {};
    if (sv.front() == '[') {
        if (const auto rb = sv.find(']'); rb != std::string_view::npos) {
            return std::string{sv.substr(1, rb - 1)};
        }
    }
    if (const auto colon = sv.rfind(':'); colon != std::string_view::npos && sv.find(':') == colon) {
        return std::string{sv.substr(0, colon)};
    }
    return std::string{sv};
}

[[nodiscard]] std::pair<std::string, std::string> host_rule_target(std::string_view raw_host) {
    const std::string host = strip_host_port(raw_host);
    std::array<std::uint8_t, 4> ip4{};
    if (domain::parse_ipv4(host, ip4)) return {"IP-CIDR", host + "/32"};
    std::array<std::uint8_t, 16> ip6{};
    if (domain::parse_ipv6(host, ip6)) return {"IP-CIDR6", host + "/128"};
    return {"DOMAIN-SUFFIX", host};
}

[[nodiscard]] AnyElement conn_flag(std::string_view code, const ui::UiPalette& p) {
    const std::string_view svg = ui::flag_svg(code);
    if (svg.empty()) return into_any_element(div().w(px(0.0f)).h(px(0.0f)));
    auto box = div().flex().items_center().justify_center().w(px(16.0f)).h(px(12.0f))
                   .rounded(px(2.0f)).overflow_hidden().border_1().border_color(p.card_border).flex_shrink_0();
    box.child(svg_image(svg).w(px(16.0f)).h(px(12.0f)));
    return into_any_element(std::move(box));
}

} // namespace

AnyElement render_connections_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto page = div().flex().flex_col().flex_1().w_full().min_h(px(0.0f)).bg(p.canvas).overflow_hidden();

    const std::string active_badge =
        std::to_string(vm.active_connections_count) + " " + std::string{tr("活动")};
    page.child(subpage_header(
        tr("流量统计与连接", "Traffic & Connections"), p, ctx.safe_top,
        [&ctx]() { ctx.navigate_back(); },
        status_badge(active_badge, p.accent_soft, p.accent, p.accent_border)));

    const std::array<std::string_view, 2> mode_tabs{{
        tr("流量统计", "Traffic Stats"), tr("实时连接", "Live Connections"),
    }};
    auto mode_wrap = div().flex().flex_row().w_full().px(px(16.0f)).py(px(8.0f))
                         .bg(p.canvas).border_b_1().border_color(p.divider).flex_shrink_0();
    mode_wrap.child(segmented_control(
        "traffic_mode_seg", mode_tabs, 1u, p, ctx,
        [&ctx](std::size_t idx) {
            if (idx == 0u) ctx.replace_subpage(SubPage::Stats);
        },
        36.0f, 11.0f, 12.5f));
    page.child(std::move(mode_wrap));

    // Compute real TCP / UDP breakdown and filtered view
    std::uint32_t tcp_cnt = 0, udp_cnt = 0;
    std::vector<const ui::UiConnectionRow*> filtered;
    filtered.reserve(vm.connections.size());
    const ui::UiConnectionRow* selected_row = nullptr;
    const std::string& cur_sel_id = !ctx.selected_conn_id.empty()
        ? ctx.selected_conn_id
        : vm.selected_connection_id;

    for (const auto& c : vm.connections) {
        if (domain::icontains(c.inspector_meta, "UDP")) ++udp_cnt;
        else ++tcp_cnt;

        if (!cur_sel_id.empty() && c.id == cur_sel_id) selected_row = &c;
        if (!vm.connections_search.empty()) {
            const auto& badge = ctx.icons.resolve(c.process);
            const bool hit = domain::icontains(c.process, vm.connections_search) ||
                             domain::icontains(badge.display_name(), vm.connections_search) ||
                             domain::icontains(c.host, vm.connections_search) ||
                             domain::icontains(c.rule_text, vm.connections_search) ||
                             domain::icontains(c.raw_rule_text, vm.connections_search) ||
                             domain::icontains(c.exit_node, vm.connections_search);
            if (!hit) continue;
        }
        filtered.push_back(&c);
    }

    auto scroll_box = div().id("conns_scroll").flex().flex_col().flex_1().w_full().min_h(px(0.0f))
                          .overflow_y_scroll().track_scroll(ctx.router.active_scroll()).show_scrollbar(false)
                          .px(px(14.0f)).pt(px(12.0f)).pb(px(16.0f));
    auto scroll = div().flex().flex_col().w_full().gap(px(10.0f))
                      .paint_offset({px(0.0f), px(ctx.overscroll_y_dp)});

    // Summary card: active count, TCP/UDP breakdown, rates, pause/resume & close all
    auto sum = card_box(p, 13.0f, 11.0f, 14.0f);
    sum.gap(px(9.0f));
    auto stat_row = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
    auto left_stat = div().flex().flex_row().items_center().gap(px(6.0f)).min_w_0();
    left_stat.child(status_badge("TCP " + std::to_string(tcp_cnt), p.subtle, p.text, p.card_border));
    left_stat.child(status_badge("UDP " + std::to_string(udp_cnt), p.subtle, p.text_secondary, p.card_border));
    stat_row.child(std::move(left_stat));

    auto rates = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
    rates.child(text("↓ " + vm.download_speed).size(px(11.5f)).weight(FontWeight::Bold).color(p.accent).no_wrap());
    rates.child(text("↑ " + vm.upload_speed).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.upload).no_wrap());
    stat_row.child(std::move(rates));
    sum.child(std::move(stat_row));

    auto ctrl_row = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
    ctrl_row.child(pill_button(
        "conn_pause_btn", 0, ctx.conns_paused ? tr("继续") : tr("暂停"),
        ctx.conns_paused ? p.warn_bg : p.subtle,
        ctx.conns_paused ? p.warn : p.text,
        ctx.conns_paused ? p.warning_border : p.card_border,
        [cb = cbs.on_toggle_connections_paused, &ctx]() {
            ctx.conns_paused = !ctx.conns_paused;
            if (cb) cb(ctx.conns_paused);
            if (ctx.request_render) ctx.request_render();
        },
        ctx.conns_paused ? ui::UiIcon::Play : ui::UiIcon::Pause, 32.0f));
    ctrl_row.child(pill_button(
        "conn_close_all_btn", 1, tr("全部断开"), p.danger_bg, p.danger, p.danger_border,
        [cb = cbs.on_close_all_connections, &ctx]() {
            ctx.selected_conn_id.clear();
            if (cb) cb();
        },
        ui::UiIcon::Close, 32.0f));
    sum.child(std::move(ctrl_row));
    scroll.child(std::move(sum));

    // Connection list
    if (filtered.empty()) {
        scroll.child(empty_state_card(
            ui::UiIcon::Connections, tr("暂无活动连接", "No Active Connections"),
            vm.connections_search.empty() ? std::string_view{} : tr("尝试清空搜索条件", "Try clearing search filter"), p));
    } else {
        for (std::size_t i = 0; i < filtered.size(); ++i) {
            const auto& conn = *filtered[i];
            const bool is_sel = (!cur_sel_id.empty() && conn.id == cur_sel_id);
            const auto& badge = ctx.icons.resolve(conn.process);
            const std::string_view app_label = badge.display_name().empty()
                ? tr("未知应用", "Unknown App")
                : badge.display_name();

            auto card = card_box(p, 12.0f, 10.0f, 13.0f).id("conn_card", static_cast<std::uint64_t>(i));
            card.gap(px(6.0f))
                .on_click([cid = conn.id, is_sel, cb = cbs.on_select_connection, &ctx](const ClickEvent&, Window&, App&) {
                    ctx.selected_conn_id = is_sel ? std::string{} : cid;
                    if (cb) cb(ctx.selected_conn_id);
                    if (ctx.request_render) ctx.request_render();
                });
            if (is_sel) card.border_color(p.accent_border).bg(p.accent_soft);

            // Top row: Real Android app icon + localized app label + host + traffic
            auto top = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
            auto app_l = div().flex().flex_row().items_center().gap(px(8.0f)).flex_1().min_w_0();
            app_l.child(ctx.icons.make_icon_element(conn.process, 28.0f, p));
            auto title_col = div().flex().flex_col().flex_1().min_w_0().gap(px(1.5f));
            title_col.child(text(std::string{app_label}).size(px(12.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
            title_col.child(text(conn.host).font_family(p.font_mono).size(px(11.0f)).color(p.text_secondary).ellipsis());
            app_l.child(std::move(title_col));
            top.child(std::move(app_l));
            top.child(text(conn.traffic_text).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.text).no_wrap());
            card.child(std::move(top));

            // Middle row: rule badge + exit node with flag
            auto mid = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full();
            if (!conn.rule_text.empty()) {
                mid.child(status_badge(conn.rule_text, p.subtle, p.text_secondary, p.card_border));
            }
            auto exit_wrap = div().flex().flex_row().items_center().gap(px(5.0f)).min_w_0();
            if (!conn.is_direct && !conn.region_code.empty()) {
                exit_wrap.child(conn_flag(conn.region_code, p));
            }
            exit_wrap.child(text(conn.exit_node).size(px(11.0f)).weight(FontWeight::Medium)
                                .color(conn.is_direct ? p.success : p.accent).ellipsis());
            mid.child(std::move(exit_wrap));
            card.child(std::move(mid));

            if (!conn.inspector_meta.empty()) {
                card.child(text(conn.inspector_meta).font_family(p.font_mono).size(px(10.0f))
                               .color(p.muted).ellipsis());
            }
            scroll.child(std::move(card));
        }
    }
    scroll_box.child(std::move(scroll));
    page.child(std::move(scroll_box));

    // Bottom dock: quick actions for selected connection + search + refresh
    auto dock = div().flex().flex_col().gap(px(6.0f)).w_full()
                    .px(px(12.0f)).pt(px(8.0f)).pb(px(std::max(10.0f, ctx.safe_bottom + 6.0f)))
                    .bg(p.sidebar).border_t_1().border_color(p.divider).flex_shrink_0();

    const bool has_sel = (selected_row != nullptr);
    const std::string sel_id = has_sel ? selected_row->id : std::string{};
    const std::string sel_host = has_sel ? selected_row->host : std::string{};
    const std::string sel_proc = has_sel ? selected_row->process : std::string{};
    auto notify_select = [&ctx]() {
        if (ctx.host.show_toast) ctx.host.show_toast(tr("请先点击选中一条连接", "Select a connection first"));
    };

    auto q_row = div().flex().flex_row().items_center().gap(px(5.0f)).w_full();
    q_row.child(pill_button(
        "conn_act_direct", 0, tr("加直连"),
        has_sel ? p.success_bg : p.subtle, has_sel ? p.success : p.muted, has_sel ? p.success_border : p.card_border,
        [has_sel, sel_host, cb = cbs.on_quick_add_rule, notify_select]() {
            if (!has_sel) { notify_select(); return; }
            auto [rtype, payload] = host_rule_target(sel_host);
            if (cb && !payload.empty()) cb(rtype, payload, "DIRECT");
        },
        std::nullopt, 31.0f));
    q_row.child(pill_button(
        "conn_act_proxy", 1, tr("加代理"),
        has_sel ? p.accent_soft : p.subtle, has_sel ? p.accent : p.muted, has_sel ? p.accent_border : p.card_border,
        [has_sel, sel_host, cb = cbs.on_quick_add_rule, notify_select]() {
            if (!has_sel) { notify_select(); return; }
            auto [rtype, payload] = host_rule_target(sel_host);
            if (cb && !payload.empty()) cb(rtype, payload, "PROXY");
        },
        std::nullopt, 31.0f));
    q_row.child(pill_button(
        "conn_act_block", 2, tr("拦截应用"),
        has_sel ? p.warn_bg : p.subtle, has_sel ? p.warn : p.muted, has_sel ? p.warning_border : p.card_border,
        [has_sel, sel_proc, cb = cbs.on_quick_add_rule, notify_select]() {
            if (!has_sel || sel_proc.empty()) { notify_select(); return; }
            if (cb) cb("PROCESS-NAME", sel_proc, "REJECT");
        },
        std::nullopt, 31.0f));
    q_row.child(pill_button(
        "conn_act_close", 3, tr("断开"),
        has_sel ? p.danger_bg : p.subtle, has_sel ? p.danger : p.muted, has_sel ? p.danger_border : p.card_border,
        [has_sel, sel_id, cb = cbs.on_close_connection, &ctx, notify_select]() {
            if (!has_sel) { notify_select(); return; }
            ctx.selected_conn_id.clear();
            if (cb) cb(sel_id);
        },
        std::nullopt, 31.0f));
    dock.child(std::move(q_row));

    auto util_row = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full();
    auto srch_grp = div().flex().flex_row().items_center().gap(px(6.0f)).min_w_0();
    srch_grp.child(pill_button(
        "conn_search_btn", 0,
        vm.connections_search.empty() ? tr("搜索...") : std::string_view{vm.connections_search},
        vm.connections_search.empty() ? p.subtle : p.accent_soft,
        vm.connections_search.empty() ? p.text_secondary : p.accent,
        vm.connections_search.empty() ? p.card_border : p.accent_border,
        [cur = vm.connections_search, &ctx]() {
            if (ctx.open_prompt) {
                ctx.open_prompt("connection_search", tr("搜索进程 / 域名 / IP / 规则..."), tr("搜索..."), cur);
            }
        },
        ui::UiIcon::Search, 34.0f));
    if (!vm.connections_search.empty()) {
        srch_grp.child(pill_button(
            "conn_search_clr", 1, {}, p.subtle, p.text_secondary, p.card_border,
            [cb = cbs.on_connections_search_changed]() { if (cb) cb({}); },
            ui::UiIcon::Close, 34.0f));
    }
    util_row.child(std::move(srch_grp));
    util_row.child(pill_button(
        "conn_refresh_btn", 2, tr("刷新"), p.accent, p.on_accent, p.accent,
        [&ctx]() {
            if (ctx.host.ui_action) ctx.host.ui_action("connections", 1);
            if (ctx.request_render) ctx.request_render();
        },
        ui::UiIcon::Refresh, 34.0f));
    dock.child(std::move(util_row));
    page.child(std::move(dock));

    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
