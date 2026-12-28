#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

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

std::string_view time_range_label(domain::StatsTimeRange r) noexcept {
    switch (r) {
        case domain::StatsTimeRange::Session:    return tr("本次运行");
        case domain::StatsTimeRange::Today:      return tr("今日");
        case domain::StatsTimeRange::Last7Days:  return tr("近 7 天");
        case domain::StatsTimeRange::Last30Days: return tr("近 30 天");
    }
    return tr("今日");
}

std::string_view sort_label(domain::StatsSortBy s) noexcept {
    switch (s) {
        case domain::StatsSortBy::TotalDesc:       return tr("总流量 ↓");
        case domain::StatsSortBy::DownloadDesc:    return tr("下载 ↓");
        case domain::StatsSortBy::UploadDesc:      return tr("上传 ↓");
        case domain::StatsSortBy::ConnectionsDesc: return tr("连接数 ↓");
    }
    return tr("总流量 ↓");
}

AnyElement render_split_bar(float proxy_frac, bool has_data, const ui::UiPalette& p) {
    auto bar = canvas([proxy_frac, has_data, p](PaintContext& paint) {
        const auto b = paint.bounds();
        const float w = b.size.width.value, h = b.size.height.value;
        if (w <= 2.0f || h <= 1.0f) return;
        const float r = h * 0.5f;
        if (!has_data) { paint.fill_rect(b, p.subtle, px(r)); return; }
        const float pf = std::clamp(proxy_frac, 0.0f, 1.0f);
        const float df = std::clamp(1.0f - pf, 0.0f, 1.0f);
        const bool hp = (pf > 0.001f), hd = (df > 0.001f);
        const float seam = (hp && hd) ? 2.5f : 0.0f;
        const float avail = std::max(0.0f, w - seam);
        const float pw = hp ? std::min(avail, std::max(h, avail * pf)) : 0.0f;
        const float dw = hd ? std::max(0.0f, avail - pw) : 0.0f;
        if (hp && pw > 0.5f) paint.fill_rect({{b.origin.x, b.origin.y}, {px(pw), px(h)}}, p.accent, px(r));
        if (hd && dw > 0.5f) paint.fill_rect({{px(b.origin.x.value + pw + seam), b.origin.y}, {px(dw), px(h)}}, p.success, px(r));
    });
    bar.w_full().h(px(8.0f)).flex_shrink_0();
    return into_any_element(std::move(bar));
}

AnyElement render_trend_chart(const std::vector<domain::StatsTrendBar>& bars, const ui::UiPalette& p) {
    auto chart = canvas([bars, p](PaintContext& paint) {
        const auto b = paint.bounds();
        const float w = b.size.width.value, h = b.size.height.value;
        if (w < 60.0f || h < 36.0f) return;
        const float baseline_y = b.bottom().value - 16.0f;
        const float avail_h = std::max(12.0f, baseline_y - b.top().value - 5.0f);
        paint.fill_rect({{b.origin.x, px(baseline_y)}, {px(w), px(1.0f)}}, p.divider);

        const std::size_t n = bars.empty() ? 12u : bars.size();
        const float slot_w = w / static_cast<float>(n);
        const float bar_w = std::clamp(slot_w * 0.56f, 8.0f, 16.0f);
        TextStyle lbl_st{};
        lbl_st.font.family = p.font_ui;
        lbl_st.font_size = px(9.5f);
        lbl_st.color = p.muted;

        for (std::size_t i = 0; i < bars.size(); ++i) {
            const float cx = b.left().value + (static_cast<float>(i) + 0.5f) * slot_w;
            const float bx = cx - bar_w * 0.5f;
            const auto& bar = bars[i];
            const float pf = std::clamp(bar.proxy_fraction, 0.0f, 1.0f);
            const float df = std::clamp(bar.direct_fraction, 0.0f, 1.0f);
            const bool hp = (pf > 0.002f), hd = (df > 0.002f);
            const float seam = (hp && hd) ? 2.0f : 0.0f;
            const float usable = std::max(4.0f, avail_h - seam);
            float ph = hp ? std::max(4.0f, pf * usable) : 0.0f;
            float dh = hd ? std::max(4.0f, df * usable) : 0.0f;
            if (ph + dh > usable && (ph + dh) > 0.0f) {
                const float sc = usable / (ph + dh);
                ph *= sc; dh *= sc;
            }
            const float base_bot = baseline_y - 2.0f;
            if (hp && ph > 0.5f) paint.fill_rect({{px(bx), px(base_bot - ph)}, {px(bar_w), px(ph)}}, p.accent, px(3.0f));
            if (hd && dh > 0.5f) {
                const float db = hp ? (base_bot - ph - seam) : base_bot;
                paint.fill_rect({{px(bx), px(db - dh)}, {px(bar_w), px(dh)}}, p.success, px(3.0f));
            }
            if (bar.show_label && !bar.label.empty()) {
                const auto sz = paint.measure_text(bar.label, lbl_st);
                const float lx = std::clamp(cx - sz.width.value * 0.5f, b.left().value,
                                            std::max(b.left().value, b.right().value - sz.width.value));
                paint.draw_text({px(lx), px(baseline_y + 3.0f)}, bar.label, lbl_st);
            }
        }
    });
    chart.w_full().h(px(108.0f)).flex_shrink_0();
    return into_any_element(std::move(chart));
}

AnyElement make_dim_icon(domain::StatsDimension dim, const ui::UiPalette& p) {
    ui::UiIcon ic = ui::UiIcon::Globe;
    if (dim == domain::StatsDimension::DestinationIp) ic = ui::UiIcon::Diagnostics;
    else if (dim == domain::StatsDimension::Node) ic = ui::UiIcon::Nodes;
    else if (dim == domain::StatsDimension::App) ic = ui::UiIcon::Apps;
    auto wrap = div().flex().items_center().justify_center().w(px(30.0f)).h(px(30.0f))
                    .rounded(px(9.0f)).bg(p.subtle).border_1().border_color(p.card_border).flex_shrink_0();
    wrap.child(ui::render_icon(ic, p.text_secondary, 15.0f));
    return into_any_element(std::move(wrap));
}

AnyElement build_stats_row(const domain::StatsRow& row, std::size_t idx, domain::StatsDimension dim, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto card = ui_widgets::card_box(p, 12.0f, 10.0f, 13.0f).id("stats_row_card", static_cast<std::uint64_t>(idx));
    card.gap(px(7.0f))
        .on_click([router = &ctx.router, req = ctx.request_render, row](const ClickEvent&, Window&, App&) {
            router->open_sheet(StatsActionSheet{row});
            if (req) req();
        });

    std::string title = row.target;
    AnyElement icon_el;
    if (dim == domain::StatsDimension::App) {
        const auto& badge = ctx.icons.resolve(row.target);
        if (!badge.label.empty()) title = badge.label;
        icon_el = ctx.icons.make_icon_element(row.target, 30.0f, p);
    } else {
        icon_el = make_dim_icon(dim, p);
    }

    auto top = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
    auto left = div().flex().flex_row().items_center().gap(px(8.0f)).flex_1().min_w_0();
    auto rk = div().flex().items_center().justify_center().w(px(22.0f)).h(px(22.0f))
                  .rounded(px(11.0f)).bg(idx < 3 ? p.accent_soft : p.subtle).flex_shrink_0();
    rk.child(text(std::to_string(row.rank)).size(px(10.5f)).weight(FontWeight::Bold)
                 .color(idx < 3 ? p.accent : p.text_secondary).no_wrap());
    left.child(std::move(rk));
    left.child(std::move(icon_el));

    auto mid = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    mid.child(text(title).size(px(13.0f)).weight(FontWeight::SemiBold).color(p.text).ellipsis());
    const std::string& sub = !row.sublabel.empty() ? row.sublabel : row.detail_traffic_text;
    if (!sub.empty()) mid.child(text(sub).size(px(10.5f)).color(p.text_secondary).ellipsis());
    left.child(std::move(mid));
    top.child(std::move(left));

    auto right = div().flex().flex_col().items_end().gap(px(3.0f)).flex_shrink_0();
    right.child(text(row.total_text).size(px(12.5f)).weight(FontWeight::Bold).color(p.text).no_wrap());
    auto r_sub = div().flex().flex_row().items_center().gap(px(5.0f));
    std::string_view rl = tr("代理");
    Hsla rbg = p.accent_soft, rfg = p.accent, rbd = p.accent_border;
    if (row.route_kind == domain::StatsRouteKind::Direct) { rl = tr("直连"); rbg = p.success_bg; rfg = p.success; rbd = p.success_border; }
    else if (row.route_kind == domain::StatsRouteKind::Mixed) { rl = tr("混合"); rbg = p.warn_bg; rfg = p.warn; rbd = p.warning_border; }
    r_sub.child(ui_widgets::status_badge(rl, rbg, rfg, rbd));
    if (!row.share_pct_text.empty()) r_sub.child(text(row.share_pct_text).size(px(10.5f)).color(p.muted).no_wrap());
    right.child(std::move(r_sub));
    top.child(std::move(right));
    card.child(std::move(top));

    const float pf = std::clamp(row.proxy_bar_frac, 0.0f, 1.0f);
    const float df = std::clamp(row.direct_bar_frac, 0.0f, 1.0f - pf);
    auto prog = div().flex().flex_row().w_full().h(px(4.5f)).rounded(px(2.5f)).bg(p.subtle).overflow_hidden();
    if (pf > 0.002f) prog.child(div().h_full().w(pct(pf * 100.0f)).bg(p.accent));
    if (df > 0.002f) prog.child(div().h_full().w(pct(df * 100.0f)).bg(p.success));
    card.child(std::move(prog));
    return into_any_element(std::move(card));
}

template <typename EnumT, std::size_t N>
AnyElement make_seg_bar(
    std::string_view id_prefix,
    const std::array<std::pair<EnumT, std::string_view>, N>& items,
    EnumT active,
    const ui::UiPalette& p,
    const std::function<void(EnumT)>& on_select) {
    auto bar = div().flex().flex_row().items_center().w_full().h(px(34.0f)).p(px(3.0f)).gap(px(3.0f))
                   .rounded(px(11.0f)).bg(p.subtle).border_1().border_color(p.card_border);
    for (std::size_t i = 0; i < N; ++i) {
        const bool act = (active == items[i].first);
        auto seg = div().id(id_prefix, static_cast<std::uint64_t>(i))
                       .flex().flex_1().items_center().justify_center().h_full().rounded(px(8.0f))
                       .bg(act ? p.card : hsla(0.0f, 0.0f, 0.0f, 0.0f))
                       .on_click([v = items[i].first, on_select](const ClickEvent&, Window&, App&) {
                           if (on_select) on_select(v);
                       });
        if (act) seg.border_1().border_color(p.card_border);
        seg.child(text(items[i].second).size(px(11.0f))
                      .weight(act ? FontWeight::Bold : FontWeight::Medium).color(act ? p.text : p.text_secondary).no_wrap());
        bar.child(std::move(seg));
    }
    return into_any_element(std::move(bar));
}

} // namespace

AnyElement render_stats_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto& st = vm.stats;

    auto nav_back = [router = &ctx.router, host = &ctx.host, req = ctx.request_render]() {
        const SubPage prev = router->current_subpage();
        (void)router->pop_back();
        if (host->ui_action) {
            const SubPage next = router->current_subpage();
            if ((prev == SubPage::Connections) != (next == SubPage::Connections)) {
                host->ui_action("connections", next == SubPage::Connections ? 1 : 0);
            }
            if ((prev == SubPage::SystemIntegration) != (next == SubPage::SystemIntegration)) {
                host->ui_action("updates", next == SubPage::SystemIntegration ? 1 : 0);
            }
        }
        if (req) req();
    };

    auto hdr_trail = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
    hdr_trail.child(ui_widgets::status_badge(time_range_label(st.time_range), p.accent_soft, p.accent, p.accent_border));
    auto clr_hdr = div().id("stats_hdr_clear").flex().items_center().justify_center()
                       .w(px(30.0f)).h(px(30.0f)).rounded(px(9.0f)).bg(p.subtle)
                       .on_click([cb = cbs.on_stats_clear](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    clr_hdr.child(ui::render_icon(ui::UiIcon::Trash, p.text_secondary, 14.0f));
    hdr_trail.child(std::move(clr_hdr));
    auto header = ui_widgets::subpage_header(
        tr("流量统计与连接", "Traffic & Connections"), p, ctx.safe_top, nav_back, into_any_element(std::move(hdr_trail)));

    // Top 1-tap switcher between Traffic Stats and Live Connections
    const std::array<std::string_view, 2> mode_tabs{{
        tr("流量统计", "Traffic Stats"), tr("实时连接", "Live Connections"),
    }};
    auto mode_wrap = div().flex().flex_row().w_full().px(px(16.0f)).pt(px(8.0f)).pb(px(4.0f))
                         .bg(p.canvas).flex_shrink_0();
    mode_wrap.child(ui_widgets::segmented_control(
        "traffic_mode_seg", mode_tabs, 0u, p, ctx,
        [&ctx](std::size_t idx) {
            if (idx == 1u) ctx.replace_subpage(SubPage::Connections);
        },
        36.0f, 11.0f, 12.5f));

    const std::array<std::pair<domain::StatsTimeRange, std::string_view>, 4> windows{{
        {domain::StatsTimeRange::Session, tr("本次运行")},
        {domain::StatsTimeRange::Today, tr("今日")},
        {domain::StatsTimeRange::Last7Days, tr("近 7 天")},
        {domain::StatsTimeRange::Last30Days, tr("近 30 天")},
    }};
    auto win_wrap = div().flex().flex_row().w_full().px(px(16.0f)).py(px(6.0f))
                        .bg(p.canvas).border_b_1().border_color(p.divider).flex_shrink_0();
    win_wrap.child(make_seg_bar("stats_win", windows, st.time_range, p, cbs.on_stats_set_time_range));

    auto scroll_box = div().id("stats_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                          .overflow_y_scroll()
                          .track_scroll(ctx.router.scroll_for(MobileRouter::route_key_for_subpage(SubPage::Stats)))
                          .show_scrollbar(false).px(px(14.0f)).py(px(12.0f));
    auto body = div().flex().flex_col().w_full().gap(px(12.0f))
                    .paint_offset({px(0.0f), px(ctx.overscroll_y_dp)});

    // KPI Summary Card
    const bool has_split = (st.proxy_bytes_text != "0 B" || st.direct_bytes_text != "0 B");
    auto kpi = ui_widgets::card_box(p, 14.0f, 13.0f, 15.0f);
    kpi.gap(px(10.0f));
    auto kpi_top = div().flex().flex_row().items_baseline().justify_between().gap(px(8.0f)).w_full();
    kpi_top.child(text(st.total_bytes_text).size(px(22.0f)).weight(FontWeight::Bold).color(p.text).no_wrap());
    kpi_top.child(text("↓ " + st.down_bytes_text + "  ↑ " + st.up_bytes_text).size(px(11.5f)).color(p.text_secondary).no_wrap());
    kpi.child(std::move(kpi_top));
    kpi.child(render_split_bar(st.proxy_fraction, has_split, p));

    auto kpi_foot = div().flex().flex_row().items_end().justify_between().gap(px(8.0f)).w_full();
    auto leg_wrap = div().flex().flex_row().items_center().gap(px(16.0f)).flex_1().min_w_0();
    auto make_leg = [&](Hsla dot, std::string_view lbl, const std::string& btxt, const std::string& ptxt) {
        auto col = div().flex().flex_col().gap(px(2.0f));
        auto tl = div().flex().flex_row().items_center().gap(px(5.0f));
        tl.child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(dot));
        tl.child(text(lbl).size(px(11.0f)).color(p.text_secondary).no_wrap());
        col.child(std::move(tl));
        col.child(text(btxt + " · " + ptxt).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.text).no_wrap());
        return into_any_element(std::move(col));
    };
    leg_wrap.child(make_leg(p.accent, tr("代理"), st.proxy_bytes_text, st.proxy_pct_text));
    leg_wrap.child(make_leg(p.success, tr("直连"), st.direct_bytes_text, st.direct_pct_text));
    kpi_foot.child(std::move(leg_wrap));
    if (!st.total_connections_text.empty()) {
        kpi_foot.child(text(st.total_connections_text).size(px(11.0f)).color(p.muted).no_wrap());
    }
    kpi.child(std::move(kpi_foot));
    body.child(into_any_element(std::move(kpi)));

    // 12-Bar Stacked Trend Chart Card
    auto trend = ui_widgets::card_box(p, 14.0f, 12.0f, 15.0f);
    trend.gap(px(8.0f));
    auto thdr = div().flex().flex_row().items_center().justify_between().w_full();
    thdr.child(text(tr("时段趋势")).size(px(13.0f)).weight(FontWeight::Bold).color(p.text).no_wrap());
    if (!st.peak_rate_text.empty()) thdr.child(text(st.peak_rate_text).size(px(11.0f)).color(p.muted).no_wrap());
    trend.child(std::move(thdr));
    trend.child(render_trend_chart(st.trend_bars, p));
    body.child(into_any_element(std::move(trend)));

    // Scope Pills + Dimension Tabs
    const std::array<std::pair<domain::StatsTrafficScope, std::string_view>, 3> scopes{{
        {domain::StatsTrafficScope::All, tr("全部")},
        {domain::StatsTrafficScope::ProxyOnly, tr("仅代理")},
        {domain::StatsTrafficScope::DirectOnly, tr("仅直连")},
    }};
    auto scope_row = div().flex().flex_row().items_center().gap(px(6.0f)).w_full();
    for (std::size_t i = 0; i < scopes.size(); ++i) {
        scope_row.child(ui_widgets::chip_pill(
            "stats_scope", static_cast<std::uint64_t>(i), scopes[i].second, st.scope == scopes[i].first, p,
            [sc = scopes[i].first, cb = cbs.on_stats_set_scope]() { if (cb) cb(sc); }));
    }
    body.child(std::move(scope_row));

    const std::array<std::pair<domain::StatsDimension, std::string_view>, 4> dims{{
        {domain::StatsDimension::App, tr("应用")},
        {domain::StatsDimension::Domain, tr("域名")},
        {domain::StatsDimension::DestinationIp, tr("目标 IP")},
        {domain::StatsDimension::Node, tr("策略节点")},
    }};
    body.child(make_seg_bar("stats_dim", dims, st.dimension, p, cbs.on_stats_set_dimension));

    if (st.rows.empty()) {
        body.child(ui_widgets::empty_state_card(
            ui::UiIcon::Stats, tr("暂无流量统计记录"),
            tr("开启代理后将按应用、域名、IP 与节点汇总流量", "Traffic by app, domain, IP and node appears once active"),
            p));
    } else {
        for (std::size_t i = 0; i < st.rows.size(); ++i) {
            body.child(build_stats_row(st.rows[i], i, st.dimension, ctx));
        }
    }

    // Fixed Bottom Search + Sort + Clear Bar
    auto bot = div().flex().flex_row().items_center().gap(px(7.0f)).w_full()
                   .px(px(14.0f)).pt(px(8.0f)).pb(px(std::max(10.0f, ctx.safe_bottom + 6.0f)))
                   .bg(p.titlebar).border_t_1().border_color(p.divider).flex_shrink_0();
    auto srch = div().id("stats_search_pill").flex().flex_row().items_center().justify_between()
                    .flex_1().min_w_0().h(px(34.0f)).px(px(11.0f)).gap(px(6.0f))
                    .rounded(px(17.0f)).bg(p.card).border_1().border_color(p.card_border)
                    .on_click([open_p = ctx.open_prompt, q = st.search_query](const ClickEvent&, Window&, App&) {
                        if (open_p) open_p("stats_search", tr("搜索应用、域名或 IP"), tr("搜索应用、域名或 IP"), q);
                    });
    auto sl = div().flex().flex_row().items_center().gap(px(6.0f)).flex_1().min_w_0();
    sl.child(ui::render_icon(ui::UiIcon::Search, p.muted, 13.5f));
    sl.child(text(st.search_query.empty() ? std::string{tr("搜索应用、域名或 IP")} : st.search_query)
                 .size(px(11.5f)).color(st.search_query.empty() ? p.muted : p.text).ellipsis());
    srch.child(std::move(sl));
    if (!st.search_query.empty()) {
        auto clr = div().id("stats_srch_clr").flex().items_center().justify_center()
                       .w(px(20.0f)).h(px(20.0f)).rounded(px(10.0f)).bg(p.subtle).flex_shrink_0()
                       .on_click([cb = cbs.on_stats_search_changed](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           if (cb) cb({});
                       });
        clr.child(ui::render_icon(ui::UiIcon::Close, p.text_secondary, 10.5f));
        srch.child(std::move(clr));
    }
    bot.child(std::move(srch));
    bot.child(ui_widgets::pill_button(
        "stats_sort_btn", 0, sort_label(st.sort_by), p.card, p.text, p.card_border,
        [cb = cbs.on_stats_cycle_sort]() { if (cb) cb(); }, std::nullopt, 34.0f));
    bot.child(ui_widgets::pill_button(
        "stats_clear_btn", 0, tr("清空"), p.danger_bg, p.danger, p.danger_border,
        [cb = cbs.on_stats_clear]() { if (cb) cb(); }, std::nullopt, 34.0f));

    scroll_box.child(std::move(body));

    auto page = div().flex().flex_col().size_full().overflow_hidden().bg(p.canvas);
    page.child(std::move(header));
    page.child(std::move(mode_wrap));
    page.child(std::move(win_wrap));
    page.child(std::move(scroll_box));
    page.child(std::move(bot));
    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
