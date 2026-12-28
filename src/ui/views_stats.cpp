#include "cclash/domain/i18n.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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

std::string_view sort_button_label(domain::StatsSortBy sort_by) noexcept {
    switch (sort_by) {
        case domain::StatsSortBy::TotalDesc:       return tr("总流量 ↓", "Total ↓");
        case domain::StatsSortBy::DownloadDesc:    return tr("下载 ↓", "Down ↓");
        case domain::StatsSortBy::UploadDesc:      return tr("上传 ↓", "Up ↓");
        case domain::StatsSortBy::ConnectionsDesc: return tr("连接数 ↓", "Conns ↓");
    }
    return tr("总流量 ↓", "Total ↓");
}

std::string_view dimension_tag(domain::StatsDimension dim) noexcept {
    switch (dim) {
        case domain::StatsDimension::App:    return "app";
        case domain::StatsDimension::Domain: return "domain";
        case domain::StatsDimension::DestinationIp: return "ip";
        case domain::StatsDimension::Node:   return "node";
    }
    return "app";
}

} // namespace

// ============================================================================
// Traffic Analytics (Stats) View — 1:1 Fidelity with CCL-31 & CCL-32
// ============================================================================

cgui::AnyElement render_stats_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    const auto& st = vm.stats;
    const Theme& t = cgui::kit::theme(app);
    const bool zh = is_zh();

    // 1) Top Toolbar: Time Range Segmented + Traffic Scope Segmented + Clear Stats Button
    const std::array<std::string_view, 4> time_labels{
        tr("本次运行", "Session"),
        tr("今日", "Today"),
        tr("近 7 天", "7 Days"),
        tr("近 30 天", "30 Days"),
    };
    const std::array<std::string_view, 3> scope_labels{
        tr("全部", "All"),
        tr("仅代理", "Proxy"),
        tr("仅直连", "Direct"),
    };

    auto toolbar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(32.0f))
            .gap(px(10.0f))
            .flex_shrink_0()
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(10.0f))
                       .child(cclash_segmented(
                           window,
                           "stats-time-seg",
                           time_labels,
                           static_cast<std::size_t>(st.time_range),
                           p,
                           30.0f,
                           zh ? 58.0f : 62.0f,
                           [cb = cbs.on_stats_set_time_range](std::size_t idx) {
                               if (cb) cb(static_cast<domain::StatsTimeRange>(idx));
                           }))
                       .child(cclash_segmented(
                           window,
                           "stats-scope-seg",
                           scope_labels,
                           static_cast<std::size_t>(st.scope),
                           p,
                           30.0f,
                           zh ? 50.0f : 56.0f,
                           [cb = cbs.on_stats_set_scope](std::size_t idx) {
                               if (cb) cb(static_cast<domain::StatsTrafficScope>(idx));
                           })))
            .child(div()
                       .id("stats-btn-clear")
                       .flex()
                       .items_center()
                       .justify_center()
                       .h(px(30.0f))
                       .px(px(12.0f))
                       .flex_shrink_0()
                       .rounded(px(7.0f))
                       .bg(p.card)
                       .border_1()
                       .border_color(p.card_border)
                       .cursor_pointer()
                       .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                       .on_click([cb = cbs.on_stats_clear](const ClickEvent&, Window&, App&) {
                           if (cb) cb();
                       })
                       .child(text(tr("清空统计", "Clear Stats"))
                                  .size(px(12.0f))
                                  .weight(FontWeight::Medium)
                                  .color(p.text_secondary)
                                  .no_wrap()));

    // 2) Band 1: Left Summary Card + Right 12-Bar Stacked Trend Card (equal width, h=136)
    const bool has_split_data = (st.proxy_bytes_text != "0 B" || st.direct_bytes_text != "0 B");
    const float raw_p_frac = has_split_data ? std::clamp(st.proxy_fraction, 0.0f, 1.0f) : 0.0f;
    const float p_frac = std::clamp(
        animate_float(window, "__stats_p_frac", raw_p_frac, std::chrono::milliseconds{220}), 0.0f, 1.0f);
    const float d_frac = has_split_data ? std::clamp(1.0f - p_frac, 0.0f, 1.0f) : 0.0f;

    auto split_bar_canvas =
        canvas([p_frac, d_frac, has_split_data, p](PaintContext& paint) {
            const auto b = paint.bounds();
            const float w = b.size.width.value;
            const float h = b.size.height.value;
            if (w <= 2.0f || h <= 1.0f) return;
            const float r = h * 0.5f;
            if (!has_split_data) {
                paint.fill_rect(b, p.subtle, px(r));
                return;
            }
            const bool has_p = (p_frac > 0.001f);
            const bool has_d = (d_frac > 0.001f);
            const float seam = (has_p && has_d) ? 2.5f : 0.0f;
            const float avail = std::max(0.0f, w - seam);
            const float pw = has_p ? std::max(h, avail * p_frac) : 0.0f;
            const float clamped_pw = std::min(pw, avail);
            const float dw = has_d ? std::max(0.0f, avail - clamped_pw) : 0.0f;
            if (has_p && clamped_pw > 0.5f) {
                paint.fill_rect({{b.origin.x, b.origin.y}, {px(clamped_pw), px(h)}}, p.accent, px(r));
            }
            if (has_d && dw > 0.5f) {
                paint.fill_rect(
                    {{px(b.origin.x.value + clamped_pw + seam), b.origin.y}, {px(dw), px(h)}},
                    p.success,
                    px(r));
            }
        })
            .w_full()
            .h(px(8.0f))
            .flex_shrink_0();

    const std::string proxy_sub = st.proxy_bytes_text + " · " + st.proxy_pct_text;
    const std::string direct_sub = st.direct_bytes_text + " · " + st.direct_pct_text;
    const std::string dn_up_str = "↓ " + st.down_bytes_text + "   ↑ " + st.up_bytes_text;

    auto summary_card =
        div()
            .flex()
            .flex_col()
            .justify_between()
            .flex_1()
            .min_w(px(0.0f))
            .h(px(136.0f))
            .px(px(18.0f))
            .py(px(16.0f))
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_baseline()
                       .justify_between()
                       .w_full()
                       .gap(px(8.0f))
                       .child(text(st.total_bytes_text)
                                  .size(px(22.0f))
                                  .weight(FontWeight::Bold)
                                  .color(p.text)
                                  .no_wrap())
                       .child(text(dn_up_str)
                                  .size(px(12.0f))
                                  .color(p.text_secondary)
                                  .no_wrap()))
            .child(std::move(split_bar_canvas))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_end()
                       .justify_between()
                       .w_full()
                       .gap(px(10.0f))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(28.0f))
                                  .child(div()
                                             .flex()
                                             .flex_col()
                                             .gap(px(4.0f))
                                             .child(div()
                                                        .flex()
                                                        .flex_row()
                                                        .items_center()
                                                        .gap(px(6.0f))
                                                        .child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(p.accent))
                                                        .child(text(tr("代理", "Proxy")).size(px(11.5f)).color(p.text_secondary).no_wrap()))
                                             .child(text(proxy_sub)
                                                        .size(px(12.5f))
                                                        .weight(FontWeight::SemiBold)
                                                        .color(p.text)
                                                        .no_wrap()))
                                  .child(div()
                                             .flex()
                                             .flex_col()
                                             .gap(px(4.0f))
                                             .child(div()
                                                        .flex()
                                                        .flex_row()
                                                        .items_center()
                                                        .gap(px(6.0f))
                                                        .child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(p.success))
                                                        .child(text(tr("直连", "Direct")).size(px(11.5f)).color(p.text_secondary).no_wrap()))
                                             .child(text(direct_sub)
                                                        .size(px(12.5f))
                                                        .weight(FontWeight::SemiBold)
                                                        .color(p.text)
                                                        .no_wrap())))
                       .child(text(st.total_connections_text)
                                  .size(px(11.5f))
                                  .color(p.muted)
                                  .no_wrap()));

    auto trend_canvas =
        canvas([bars = st.trend_bars, p](PaintContext& paint) {
            const auto b = paint.bounds();
            const float w = b.size.width.value;
            const float h = b.size.height.value;
            if (w < 60.0f || h < 36.0f) return;

            const float label_h = 16.0f;
            const float baseline_y = b.bottom().value - label_h;
            const float top_y = b.top().value + 2.0f;
            const float avail_h = std::max(12.0f, baseline_y - top_y - 3.0f);

            // Hairline baseline
            paint.fill_rect({{b.origin.x, px(baseline_y)}, {px(w), px(1.0f)}}, p.divider);

            const std::size_t n = bars.empty() ? 12u : bars.size();
            const float slot_w = w / static_cast<float>(n);
            const float bar_w = std::clamp(slot_w * 0.56f, 10.0f, 18.0f);

            TextStyle lbl_style{};
            lbl_style.font.family = p.font_ui;
            lbl_style.font_size = px(10.0f);
            lbl_style.color = p.muted;

            for (std::size_t i = 0; i < n; ++i) {
                const float cx = b.left().value + (static_cast<float>(i) + 0.5f) * slot_w;
                const float bx = cx - bar_w * 0.5f;

                if (i < bars.size()) {
                    const auto& bar = bars[i];
                    const float pf = std::clamp(bar.proxy_fraction, 0.0f, 1.0f);
                    const float df = std::clamp(bar.direct_fraction, 0.0f, 1.0f);
                    const bool has_p = (pf > 0.002f);
                    const bool has_d = (df > 0.002f);
                    const float seam = (has_p && has_d) ? 2.0f : 0.0f;
                    const float usable_h = std::max(4.0f, avail_h - seam);

                    float ph = has_p ? std::max(4.0f, pf * usable_h) : 0.0f;
                    float dh = has_d ? std::max(4.0f, df * usable_h) : 0.0f;
                    if (ph + dh > usable_h && (ph + dh) > 0.0f) {
                        const float scale = usable_h / (ph + dh);
                        ph *= scale;
                        dh *= scale;
                    }

                    const float base_bottom = baseline_y - 2.0f;
                    if (has_p && ph > 0.5f) {
                        paint.fill_rect(
                            {{px(bx), px(base_bottom - ph)}, {px(bar_w), px(ph)}},
                            p.accent,
                            px(3.0f));
                    }
                    if (has_d && dh > 0.5f) {
                        const float d_bottom = has_p ? (base_bottom - ph - seam) : base_bottom;
                        paint.fill_rect(
                            {{px(bx), px(d_bottom - dh)}, {px(bar_w), px(dh)}},
                            p.success,
                            px(3.0f));
                    }

                    if (bar.show_label && !bar.label.empty()) {
                        const auto sz = paint.measure_text(bar.label, lbl_style);
                        const float raw_lx = cx - sz.width.value * 0.5f;
                        const float clamped_lx = std::clamp(
                            raw_lx,
                            b.left().value,
                            std::max(b.left().value, b.right().value - sz.width.value));
                        paint.draw_text({px(clamped_lx), px(baseline_y + 4.0f)}, bar.label, lbl_style);
                    }
                }
            }
        })
            .w_full()
            .flex_1()
            .min_h(px(76.0f));

    auto trend_card =
        div()
            .flex()
            .flex_col()
            .flex_1()
            .min_w(px(0.0f))
            .h(px(136.0f))
            .px(px(18.0f))
            .pt(px(14.0f))
            .pb(px(10.0f))
            .gap(px(8.0f))
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .w_full()
                       .child(text(tr("时段趋势", "Traffic Trend"))
                                  .size(px(13.5f))
                                  .weight(FontWeight::Bold)
                                  .color(p.text)
                                  .no_wrap())
                       .child(text(st.peak_rate_text)
                                  .size(px(11.5f))
                                  .color(p.muted)
                                  .no_wrap()))
            .child(std::move(trend_canvas));

    auto band1 =
        div()
            .flex()
            .flex_row()
            .w_full()
            .gap(px(14.0f))
            .flex_shrink_0()
            .child(std::move(summary_card))
            .child(std::move(trend_card));

    // 3) Band 2: Full-Width Leaderboard Card
    const std::array<std::string_view, 4> dim_labels{
        tr("应用", "Apps"),
        tr("域名", "Domains"),
        tr("目标 IP", "Dest IPs"),
        tr("策略节点", "Nodes"),
    };

    const float search_w = std::clamp(rl.content_w * 0.24f, 168.0f, 224.0f);
    auto lb_header =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(48.0f))
            .px(px(14.0f))
            .gap(px(10.0f))
            .flex_shrink_0()
            .border_b_1()
            .border_color(p.divider)
            .child(cclash_segmented(
                window,
                "stats-dim-seg",
                dim_labels,
                static_cast<std::size_t>(st.dimension),
                p,
                30.0f,
                zh ? 64.0f : 68.0f,
                [cb = cbs.on_stats_set_dimension](std::size_t idx) {
                    if (cb) cb(static_cast<domain::StatsDimension>(idx));
                }))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(div()
                                  .w(px(search_w))
                                  .child(SearchField{"stats-search", handles.stats_search,
                                                     std::string{tr("搜索应用、域名或 IP", "Search app, domain or IP")}}
                                             .small()
                                             .h(px(30.0f))))
                       .child(div()
                                  .id("stats-sort-btn")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .h(px(30.0f))
                                  .px(px(11.0f))
                                  .flex_shrink_0()
                                  .rounded(px(7.0f))
                                  .bg(p.subtle)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .cursor_pointer()
                                  .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_stats_cycle_sort](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(text(sort_button_label(st.sort_by))
                                             .size(px(11.5f))
                                             .weight(FontWeight::Medium)
                                             .color(p.text)
                                             .no_wrap())));

    auto rows_list =
        div()
            .id("stats-rows-scroll")
            .flex()
            .flex_col()
            .flex_1()
            .min_h(px(0.0f))
            .w_full()
            .overflow_y_scroll()
            .track_scroll(handles.stats_scroll);

    if (st.rows.empty()) {
        rows_list.child(
            div()
                .flex()
                .flex_col()
                .items_center()
                .justify_center()
                .w_full()
                .flex_1()
                .py(px(64.0f))
                .gap(px(8.0f))
                .child(render_icon(UiIcon::Stats, p.muted, 24.0f))
                .child(text(tr("暂无流量统计记录", "No traffic records yet"))
                           .size(px(12.5f))
                           .color(p.muted)
                           .no_wrap()));
    } else {
        const Hsla purple_fg = t.colors.status_purple;
        const Hsla purple_bg = purple_fg.with_alpha(p.is_dark ? 0.16f : 0.11f);
        const Hsla purple_bd = purple_fg.with_alpha(p.is_dark ? 0.40f : 0.30f);

        for (std::size_t i = 0; i < st.rows.size(); ++i) {
            const auto& r = st.rows[i];
            const std::string_view dim_str = dimension_tag(r.dimension);
            const std::string row_key = std::string(dim_str) + ":" + r.target;
            const bool is_ctx_active =
                (vm.context_menu.kind == UiContextMenuKind::StatsItem &&
                 vm.context_menu.target_id == row_key);
            const bool top3 = (r.rank <= 3u);

            Hsla badge_bg = p.accent_soft;
            Hsla badge_fg = p.accent;
            Hsla badge_bd = p.accent_border;
            std::string_view badge_lbl = tr("代理", "Proxy");
            if (r.route_kind == domain::StatsRouteKind::Direct) {
                badge_bg = p.success_bg;
                badge_fg = p.success;
                badge_bd = p.success_border;
                badge_lbl = tr("直连", "Direct");
            } else if (r.route_kind == domain::StatsRouteKind::Mixed) {
                badge_bg = purple_bg;
                badge_fg = purple_fg;
                badge_bd = purple_bd;
                badge_lbl = tr("混合", "Mixed");
            }

            auto usage_bar =
                canvas([pf = r.proxy_bar_frac, df = r.direct_bar_frac, p](PaintContext& paint) {
                    const auto b = paint.bounds();
                    const float w = b.size.width.value;
                    const float h = b.size.height.value;
                    if (w <= 2.0f || h <= 1.0f) return;
                    const float rad = h * 0.5f;
                    paint.fill_rect(b, p.subtle, px(rad));
                    const bool has_p = (pf > 0.002f);
                    const bool has_d = (df > 0.002f);
                    const float seam = (has_p && has_d) ? 2.0f : 0.0f;
                    float pw = has_p ? std::max(h, std::clamp(pf, 0.0f, 1.0f) * w) : 0.0f;
                    float dw = has_d ? std::max(h, std::clamp(df, 0.0f, 1.0f) * w) : 0.0f;
                    if (pw + seam + dw > w) {
                        const float avail = std::max(0.0f, w - seam);
                        const float sum = std::max(0.001f, pw + dw);
                        pw = avail * (pw / sum);
                        dw = avail * (dw / sum);
                    }
                    if (has_p && pw > 0.5f) {
                        paint.fill_rect({{b.origin.x, b.origin.y}, {px(pw), px(h)}}, p.accent, px(rad));
                    }
                    if (has_d && dw > 0.5f) {
                        const float dx = has_p ? (b.origin.x.value + pw + seam) : b.origin.x.value;
                        paint.fill_rect({{px(dx), b.origin.y}, {px(dw), px(h)}}, p.success, px(rad));
                    }
                })
                    .w(px(180.0f))
                    .h(px(6.0f))
                    .flex_shrink_0();

            auto row_div =
                div()
                    .id(ElementId::indexed("stats-row", i))
                    .relative()
                    .flex()
                    .flex_row()
                    .items_center()
                    .w_full()
                    .h(px(54.0f))
                    .px(px(16.0f))
                    .gap(px(12.0f))
                    .flex_shrink_0()
                    .bg(is_ctx_active ? p.accent_soft.with_alpha(p.is_dark ? 0.55f : 0.65f) : transparent_black())
                    .when(!is_ctx_active, [hv = p.subtle.with_alpha(0.45f)](auto& d) {
                        d.hover([hv](auto& s) { s.bg(hv); });
                    });
            if (i > 0) {
                row_div.border_t_1().border_color(p.divider);
            }
            if (is_ctx_active) {
                row_div.child(div()
                                  .absolute()
                                  .left_0()
                                  .top(px(6.0f))
                                  .bottom(px(6.0f))
                                  .w(px(3.0f))
                                  .rounded(px(1.5f))
                                  .bg(p.accent));
            }

            // Rank pill
            auto rank_pill = div()
                                 .flex()
                                 .items_center()
                                 .justify_center()
                                 .w(px(24.0f))
                                 .h(px(24.0f))
                                 .flex_shrink_0()
                                 .rounded(px(6.0f))
                                 .bg(top3 ? p.accent_soft : p.subtle);
            if (top3) {
                rank_pill.border_1().border_color(p.accent_border);
            }
            rank_pill.child(text(std::to_string(r.rank))
                                .size(px(11.5f))
                                .weight(top3 ? FontWeight::Bold : FontWeight::Medium)
                                .color(top3 ? p.accent : p.muted)
                                .no_wrap());

            // Target + Badge + Subline
            auto target_col =
                div()
                    .flex()
                    .flex_col()
                    .justify_center()
                    .flex_1()
                    .min_w(px(0.0f))
                    .gap(px(3.0f))
                    .child(div()
                               .flex()
                               .flex_row()
                               .items_center()
                               .gap(px(7.0f))
                               .min_w(px(0.0f))
                               .child(text(r.target)
                                          .size(px(13.0f))
                                          .weight(FontWeight::SemiBold)
                                          .color(p.text)
                                          .ellipsis())
                               .child(status_pill(badge_lbl, badge_bg, badge_fg, badge_bd, p, false, 19.0f, 6.0f, 5.0f, 10.5f)))
                    .child(text(r.sublabel)
                               .size(px(11.5f))
                               .color(p.muted)
                               .ellipsis());

            // More button -> opens UiContextMenuKind::StatsItem right-aligned below `···`
            auto more_btn =
                div()
                    .id(ElementId::indexed("stats-more", i))
                    .flex()
                    .items_center()
                    .justify_center()
                    .w(px(28.0f))
                    .h(px(28.0f))
                    .flex_shrink_0()
                    .rounded(px(7.0f))
                    .bg(is_ctx_active ? p.accent_soft : p.subtle)
                    .when(is_ctx_active, [&](auto& d) { d.border_1().border_color(p.accent_border); })
                    .cursor_pointer()
                    .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                    .on_click([row_key, target = r.target, dim = std::string(dim_str),
                               open_ctx = cbs.on_open_context_menu](const ClickEvent& ev, Window&, App&) {
                        ev.stop_propagation();
                        if (open_ctx) {
                            open_ctx(UiContextMenuState{
                                UiContextMenuKind::StatsItem,
                                row_key,
                                target,
                                dim,
                                ev.position.x.value - 154.0f,
                                ev.position.y.value + 16.0f,
                            });
                        }
                    })
                    .child(render_icon(UiIcon::MoreH, is_ctx_active ? p.accent : p.text_secondary, 14.0f));

            row_div
                .child(std::move(rank_pill))
                .child(std::move(target_col))
                .child(std::move(usage_bar))
                .child(div()
                           .flex()
                           .items_center()
                           .justify_end()
                           .w(px(46.0f))
                           .flex_shrink_0()
                           .child(text(r.share_pct_text)
                                      .size(px(12.0f))
                                      .weight(FontWeight::Medium)
                                      .color(p.text_secondary)
                                      .no_wrap()))
                .child(div()
                           .flex()
                           .flex_col()
                           .items_end()
                           .justify_center()
                           .w(px(124.0f))
                           .flex_shrink_0()
                           .gap(px(2.0f))
                           .child(text(r.total_text)
                                      .size(px(13.0f))
                                      .weight(FontWeight::Bold)
                                      .color(p.text)
                                      .no_wrap())
                           .child(text(r.detail_traffic_text)
                                      .size(px(10.5f))
                                      .color(p.muted)
                                      .no_wrap()))
                .child(std::move(more_btn));

            rows_list.child(std::move(row_div));
        }
    }

    auto leaderboard_card =
        div()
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
            .child(std::move(lb_header))
            .child(std::move(rows_list));

    return into_any_element(
        div()
            .id("view-stats")
            .flex()
            .flex_col()
            .size_full()
            .px(px(24.0f))
            .pt(px(6.0f))
            .pb(px(16.0f))
            .gap(px(14.0f))
            .bg(p.canvas)
            .child(std::move(toolbar))
            .child(std::move(band1))
            .child(std::move(leaderboard_card)));
}

} // namespace cclash::ui
