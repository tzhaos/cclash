#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <format>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

import cgui.kit;
import cclash.ui.common;

#include "ui_internal.hpp"

namespace cclash::ui {

using cclash::i18n::is_zh;
using cclash::i18n::tr;

namespace {

#if defined(_MSC_VER)
#define CCLASH_NOINLINE __declspec(noinline)
#else
#define CCLASH_NOINLINE __attribute__((noinline))
#endif

template <class... Ts>
struct Overloaded : Ts... {
    using Ts::operator()...;
};

std::size_t language_to_dropdown_idx(domain::Language lang) noexcept {
    switch (lang) {
        case domain::Language::ZhCn:   return 0u;
        case domain::Language::EnUs:   return 1u;
        case domain::Language::System: return 2u;
    }
    return 2u;
}

domain::Language dropdown_idx_to_language(std::size_t idx) noexcept {
    switch (idx) {
        case 0u: return domain::Language::ZhCn;
        case 1u: return domain::Language::EnUs;
        default: return domain::Language::System;
    }
}

} // namespace

// ============================================================================
// 7. Diagnostics View (Tab 1: 链路诊断 CCL-06 | Tab 2: 网站测速 CCL-33/34)
// ============================================================================

namespace {

CCLASH_NOINLINE cgui::AnyElement render_diagnostics_link_tab(
    const UiDiagnosticState& dg,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::AnyElement tab_seg) {
    using namespace cgui;
    using namespace cgui::kit;

    auto page = div()
                    .id("view-diagnostics")
                    .flex()
                    .flex_col()
                    .size_full()
                    .px(px(24.0f))
                    .py(px(14.0f))
                    .gap(px(14.0f))
                    .bg(p.canvas)
                    .overflow_y_scroll()
                    .track_scroll(handles.diag_scroll);

    // ---- Tab 1: 链路诊断 (CCL-06 1:1) ----
    auto right_actions = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
    for (std::size_t i = 0; i < dg.repairs.size(); ++i) {
        const auto& rb = dg.repairs[i];
        right_actions.child(
            div()
                .id(ElementId::indexed("diag-repair", i))
                .flex()
                .items_center()
                .justify_center()
                .h(px(30.0f))
                .px(px(14.0f))
                .rounded(px(8.0f))
                .bg(rb.primary ? p.accent : p.subtle)
                .when(!rb.primary, [&](auto& d) { d.border_1().border_color(p.card_border); })
                .cursor_pointer()
                .on_click([rid = rb.id, cb = cbs.on_run_repair](const ClickEvent&, Window&, App&) {
                    if (cb) cb(rid);
                })
                .child(text(rb.label)
                           .size(px(12.0f))
                           .weight(FontWeight::SemiBold)
                           .color(rb.primary ? p.on_accent : p.text)
                           .no_wrap()));
    }

    const bool recheck_primary = dg.repairs.empty();
    right_actions.child(
        div()
            .id("diag-recheck")
            .flex()
            .flex_row()
            .items_center()
            .justify_center()
            .gap(px(6.0f))
            .h(px(30.0f))
            .px(px(12.0f))
            .rounded(px(8.0f))
            .bg(recheck_primary ? p.accent : p.card)
            .when(!recheck_primary, [&](auto& d) { d.border_1().border_color(p.card_border); })
            .cursor_pointer()
            .hover([hv = recheck_primary ? p.accent.darken(0.05f) : p.subtle](auto& s) { s.bg(hv); })
            .on_click([cb = cbs.on_run_diagnostics](const ClickEvent&, Window&, App&) {
                if (cb) cb();
            })
            .child(dg.running
                       ? cclash_spinner("diag-spin-recheck", 13.0f, 1.8f, recheck_primary ? p.on_accent : p.accent)
                       : into_any_element(render_icon(UiIcon::Refresh, recheck_primary ? p.on_accent : p.text_secondary, 14.0f)))
            .child(text(dg.running ? tr("诊断中", "Running") : tr("重新诊断"))
                       .size(px(12.0f))
                       .weight(recheck_primary ? FontWeight::SemiBold : FontWeight::Medium)
                       .color(recheck_primary ? p.on_accent : p.text)
                       .no_wrap()));

    page.child(
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(32.0f))
            .gap(px(12.0f))
            .flex_shrink_0()
            .child(std::move(tab_seg))
            .child(std::move(right_actions)));

    // Neutral Summary Strip Card (h=58, rounded 12, neutral card_b border)
    const Hsla overall_col = status_color(dg.overall_status, p);
    auto inline_hops = div().flex().flex_row().items_center().gap(px(18.0f)).flex_shrink_0();
    for (const auto& h : dg.hops) {
        const bool h_err = (h.status == UiCheckStatus::Error);
        const bool h_warn = (h.status == UiCheckStatus::Warning);
        const Hsla dot_col = status_color(h.status, p);
        const Hsla txt_col = h_err ? p.danger : (h_warn ? p.warn : p.text_secondary);
        const std::string lbl = h.summary.empty() ? h.title : (h.title + " " + h.summary);
        inline_hops.child(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(6.0f))
                .child(div().w(px(6.5f)).h(px(6.5f)).rounded_full().bg(dot_col).flex_shrink_0())
                .child(text(lbl)
                           .size(px(12.0f))
                           .weight(h_err ? FontWeight::SemiBold : FontWeight::Medium)
                           .color(txt_col)
                           .no_wrap()));
    }

    auto summary_strip =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(58.0f))
            .px(px(16.0f))
            .gap(px(16.0f))
            .flex_shrink_0()
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(10.0f))
                       .flex_1()
                       .min_w(px(0.0f))
                       .child(dg.running
                                  ? div()
                                        .flex()
                                        .items_center()
                                        .justify_center()
                                        .w(px(20.0f))
                                        .h(px(20.0f))
                                        .flex_shrink_0()
                                        .child(cclash_spinner("diag-spin-hdr", 15.0f, 1.9f, p.accent))
                                  : div()
                                        .flex()
                                        .items_center()
                                        .justify_center()
                                        .w(px(20.0f))
                                        .h(px(20.0f))
                                        .flex_shrink_0()
                                        .rounded_full()
                                        .bg(overall_col.with_alpha(0.18f))
                                        .child(div().w(px(9.0f)).h(px(9.0f)).rounded_full().bg(overall_col)))
                       .child(text(dg.headline)
                                  .size(px(14.5f))
                                  .weight(FontWeight::Bold)
                                  .color(p.text)
                                  .ellipsis())
                       .when(dg.elapsed_ms > 0u, [&](auto& d) {
                           d.child(text(std::format("{} ms", dg.elapsed_ms))
                                       .size(px(12.0f))
                                       .color(p.muted)
                                       .no_wrap());
                       }))
            .child(std::move(inline_hops));

    page.child(std::move(summary_strip));

    // 3 Spacious Layer Cards (本机配置 / 当前网络 / 代理节点)
    const std::size_t diag_cols = (rl.content_w >= 1160.0f) ? rl.columns(360.0f, 14.0f, 1, 3) : 1u;
    const float diag_lbl_w = (diag_cols > 1u) ? 92.0f : 144.0f;
    std::vector<AnyElement> diag_cards;
    diag_cards.reserve(dg.groups.size());

    for (const auto& grp : dg.groups) {
        const Hsla hdr_dot = grp.is_error ? p.danger : p.success;
        const Hsla hdr_txt = grp.is_error ? p.danger : p.text_secondary;
        auto gcard =
            div()
                .id(ElementId::from_string("diag-grp-" + grp.title))
                .animate_bounds()
                .flex()
                .flex_col()
                .w_full()
                .flex_shrink_0()
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(grp.is_error ? p.danger_border : p.card_border)
                .overflow_hidden()
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .w_full()
                           .h(px(38.0f))
                           .px(px(16.0f))
                           .child(text(grp.title).size(px(13.0f)).weight(FontWeight::Bold).color(p.text).no_wrap())
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap(px(6.0f))
                                      .child(div().w(px(6.5f)).h(px(6.5f)).rounded_full().bg(hdr_dot))
                                      .child(text(grp.summary)
                                                 .size(px(12.0f))
                                                 .weight(grp.is_error ? FontWeight::SemiBold : FontWeight::Medium)
                                                 .color(hdr_txt)
                                                 .no_wrap())));

        for (const auto& ck : grp.checks) {
            const bool is_err = (ck.status == UiCheckStatus::Error);
            const bool is_warn = (ck.status == UiCheckStatus::Warning);
            const bool is_pending = (ck.status == UiCheckStatus::Pending || ck.status == UiCheckStatus::Running);
            const bool is_ms = ck.badge_text.ends_with("ms");

            auto mid = div().flex().flex_row().items_center().flex_1().min_w(px(0.0f)).gap(px(6.0f));
            if (!ck.region_code.empty()) {
                mid.child(region_flag(ck.region_code, p, 18.0f, 13.0f))
                    .child(text(domain::normalize_china_display_name(ck.detail))
                               .size(px(12.0f))
                               .weight(FontWeight::SemiBold)
                               .color(p.text)
                               .ellipsis());
            } else {
                mid.child(text(ck.detail).size(px(12.0f)).color(p.text).ellipsis());
            }

            AnyElement right_status = [&]() -> AnyElement {
                if (is_ms) {
                    const Hsla col = is_err ? p.danger : (is_warn ? p.warn : p.success);
                    return into_any_element(
                        text(ck.badge_text).size(px(12.0f)).weight(FontWeight::SemiBold).color(col).no_wrap());
                }
                if (is_err) {
                    return into_any_element(
                        text(ck.badge_text).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.danger).no_wrap());
                }
                if (ck.status == UiCheckStatus::Running) {
                    return into_any_element(
                        div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(5.0f))
                            .flex_shrink_0()
                            .child(cclash_spinner("diag-ck-spin-" + ck.label, 11.0f, 1.6f, p.accent))
                            .child(text(ck.badge_text.empty() ? std::string(tr("检测中", "Checking")) : ck.badge_text)
                                       .size(px(11.5f))
                                       .weight(FontWeight::Medium)
                                       .color(p.accent)
                                       .no_wrap()));
                }
                if (is_pending) {
                    return into_any_element(
                        text(ck.badge_text).size(px(12.0f)).color(p.muted).no_wrap());
                }
                const Hsla dot_c = is_warn ? p.warn : p.success;
                const Hsla txt_c = is_warn ? p.warn : p.text_secondary;
                return into_any_element(
                    div()
                        .flex()
                        .flex_row()
                        .items_center()
                        .gap(px(6.0f))
                        .flex_shrink_0()
                        .child(div().w(px(6.5f)).h(px(6.5f)).rounded_full().bg(dot_c))
                        .child(text(ck.badge_text).size(px(12.0f)).weight(FontWeight::Medium).color(txt_c).no_wrap()));
            }();

            gcard.child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .w_full()
                    .h(px(34.0f))
                    .px(px(16.0f))
                    .bg(is_err ? p.danger_bg : transparent_black())
                    .border_t_1()
                    .border_color(p.divider)
                    .child(div().w(px(diag_lbl_w)).flex_shrink_0().child(
                        text(ck.label).size(px(12.0f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap()))
                    .child(std::move(mid))
                    .child(std::move(right_status)));
        }
        diag_cards.push_back(into_any_element(std::move(gcard)));
    }

    if (diag_cols > 1u) {
        page.child(responsive_grid(diag_cols, px(14.0f), std::move(diag_cards)).flex_shrink_0());
    } else {
        for (auto& dc : diag_cards) {
            page.child(std::move(dc));
        }
    }
    return into_any_element(std::move(page));
}

CCLASH_NOINLINE cgui::AnyElement render_diagnostics_website_cards(
    const std::vector<const UiWebsiteProbeCard*>& visible_sites,
    const WorkbenchCallbacks& cbs,
    const UiPalette& p,
    cgui::Window& window,
    const cgui::kit::ResponsiveLayout& rl) {
    using namespace cgui;
    using namespace cgui::kit;

    const float right_w = std::max(220.0f, rl.content_w - 128.0f);
    const std::size_t site_cols = (right_w >= 630.0f) ? 3u : ((right_w >= 420.0f) ? 2u : 1u);
    std::vector<AnyElement> site_cards;
    site_cards.reserve(visible_sites.size());

    for (const auto* s : visible_sites) {
        const bool is_dir = !s->overseas;
        const Hsla r_bg = is_dir ? p.success_bg : p.accent_soft;
        const Hsla r_fg = is_dir ? p.success : p.accent;
        const Hsla r_bd = is_dir ? p.success_border : p.accent_border;

        Hsla tile_border = p.card_border;
        Hsla http_col = p.muted;
        Hsla val_col = p.muted;
        Hsla bar_col = p.success;
        float bar_w = 0.0f;
        std::string http_txt = "--";
        std::string val_txt = "--";

        switch (s->status) {
            case domain::WebsiteProbeStatus::Untested:
                break;
            case domain::WebsiteProbeStatus::Probing:
                http_txt = std::string(tr("检测中..."));
                val_txt = "...";
                break;
            case domain::WebsiteProbeStatus::Reachable: {
                http_txt = s->http_status > 0u ? std::format("HTTP {}", s->http_status) : "HTTP 200";
                val_txt = std::format("{} ms", s->latency_ms);
                val_col = latency_color(static_cast<std::int32_t>(s->latency_ms), p);
                bar_col = val_col;
                if (s->latency_ms <= 200u) {
                    bar_w = std::clamp(
                        108.0f * (1.0f - static_cast<float>(s->latency_ms) / 360.0f), 48.0f, 100.0f);
                } else if (s->latency_ms <= 500u) {
                    bar_w = std::clamp(
                        108.0f * (0.68f - static_cast<float>(s->latency_ms - 200u) / 680.0f), 26.0f, 54.0f);
                } else {
                    bar_w = 18.0f;
                }
                break;
            }
            case domain::WebsiteProbeStatus::GeoRestricted:
                tile_border = p.warning_border;
                http_col = p.warn;
                http_txt = s->http_status > 0u ? std::format("HTTP {}", s->http_status) : "HTTP 403";
                val_col = p.warn;
                val_txt = std::string(tr("地区受限"));
                bar_col = p.warn;
                bar_w = 22.0f;
                break;
            case domain::WebsiteProbeStatus::Timeout:
                tile_border = p.danger_border;
                http_col = p.danger;
                http_txt = s->http_status > 0u ? std::format("HTTP {}", s->http_status)
                                               : std::string(tr("无响应"));
                val_col = p.danger;
                val_txt = std::string(tr("超时"));
                bar_col = p.danger;
                bar_w = 12.0f;
                break;
        }

        const bool is_probing = (s->status == domain::WebsiteProbeStatus::Probing);
        const float anim_bar_w = animate_float(
            window, ElementId::from_string("__site_bw:" + s->id), bar_w, std::chrono::milliseconds{200});
        const Hsla anim_tile_bd = animate_color(
            window, ElementId::from_string("__site_bd:" + s->id),
            is_probing ? p.accent_border : tile_border, std::chrono::milliseconds{160});
        auto card =
            div()
                .id(ElementId::from_string("diag-site-card-" + s->id))
                .flex()
                .flex_col()
                .w_full()
                .h(px(96.0f))
                .px(px(12.0f))
                .py(px(12.0f))
                .rounded(px(11.0f))
                .bg(p.card)
                .border_1()
                .border_color(anim_tile_bd)
                .cursor_pointer()
                .hover([hb = (tile_border == p.card_border) ? p.accent_border : tile_border](auto& st) {
                    st.border_color(hb);
                })
                .on_click([sid = s->id, cb = cbs.on_diag_probe_single_website](const ClickEvent&, Window&, App&) {
                    if (cb) cb(sid);
                })
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .w_full()
                           .gap(px(6.0f))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap(px(7.0f))
                                      .min_w(px(0.0f))
                                      .child(site_brand_badge(*s, p, 24.0f))
                                      .child(text(s->name)
                                                 .size(px(12.5f))
                                                 .weight(FontWeight::Bold)
                                                 .color(p.text)
                                                 .ellipsis()))
                           .child(status_pill(
                               is_dir ? tr("直连") : tr("代理"),
                               r_bg, r_fg, r_bd, p, false, 18.0f, 6.0f, 5.0f, 10.0f)))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .w_full()
                           .mt(px(7.0f))
                           .gap(px(6.0f))
                           .child(text(s->host).size(px(11.0f)).color(p.muted).ellipsis())
                           .child(text(http_txt).size(px(10.0f)).color(is_probing ? p.accent : http_col).no_wrap()))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .w_full()
                           .mt_auto()
                           .gap(px(8.0f))
                           .child(div()
                                      .w(px(108.0f))
                                      .h(px(4.5f))
                                      .rounded(px(2.25f))
                                      .bg(p.subtle)
                                      .overflow_hidden()
                                      .when(anim_bar_w > 0.5f, [&](auto& trk) {
                                          trk.child(div().w(px(anim_bar_w)).h_full().rounded(px(2.25f)).bg(bar_col));
                                      }))
                           .child(is_probing
                                      ? cclash_spinner("site-card-spin-" + s->id, 12.5f, 1.75f, p.accent)
                                      : into_any_element(text(val_txt)
                                                             .size(px(13.0f))
                                                             .weight(FontWeight::Bold)
                                                             .color(val_col)
                                                             .no_wrap())));

        site_cards.push_back(into_any_element(std::move(card)));
    }

    return into_any_element(responsive_grid(site_cols, px(12.0f), std::move(site_cards)).flex_shrink_0());
}

CCLASH_NOINLINE cgui::AnyElement render_diagnostics_website_list(
    const std::vector<const UiWebsiteProbeCard*>& visible_sites,
    const WorkbenchCallbacks& cbs,
    const UiPalette& p,
    cgui::Window& window) {
    using namespace cgui;
    using namespace cgui::kit;

    // List View (CCL-34 1:1 — single rounded table card, 36px header + 49px rows)
    auto table =
        div()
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
                       .h(px(36.0f))
                       .px(px(16.0f))
                       .bg(p.sidebar)
                       .child(div().w(px(180.0f)).flex_shrink_0().child(
                           text(tr("网站")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                       .child(div().flex_1().min_w(px(0.0f)).child(
                           text(tr("域名")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                       .child(div().w(px(70.0f)).flex_shrink_0().child(
                           text(tr("路径")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                       .child(div().w(px(72.0f)).flex_shrink_0().child(
                           text(tr("状态")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                       .child(div().w(px(122.0f)).flex_shrink_0().flex().justify_end().child(
                           text(tr("延迟")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap()))
                       .child(div().w(px(36.0f)).flex_shrink_0()));

    for (const auto* s : visible_sites) {
        const bool is_dir = !s->overseas;
        const Hsla r_bg = is_dir ? p.success_bg : p.accent_soft;
        const Hsla r_fg = is_dir ? p.success : p.accent;
        const Hsla r_bd = is_dir ? p.success_border : p.accent_border;

        Hsla row_bg = transparent_black();
        std::optional<Hsla> left_bar;
        Hsla http_col = p.muted;
        Hsla val_col = p.muted;
        Hsla bar_col = p.success;
        float bar_w = 0.0f;
        std::string http_txt = "--";
        std::string val_txt = "--";

        switch (s->status) {
            case domain::WebsiteProbeStatus::Untested:
                break;
            case domain::WebsiteProbeStatus::Probing:
                http_txt = std::string(tr("检测中..."));
                val_txt = "...";
                break;
            case domain::WebsiteProbeStatus::Reachable: {
                http_txt = s->http_status > 0u ? std::format("HTTP {}", s->http_status) : "HTTP 200";
                val_txt = std::format("{} ms", s->latency_ms);
                val_col = latency_color(static_cast<std::int32_t>(s->latency_ms), p);
                bar_col = val_col;
                if (s->latency_ms <= 200u) {
                    bar_w = std::clamp(54.0f * (1.0f - static_cast<float>(s->latency_ms) / 360.0f), 24.0f, 50.0f);
                } else if (s->latency_ms <= 500u) {
                    bar_w = std::clamp(54.0f * (0.68f - static_cast<float>(s->latency_ms - 200u) / 680.0f), 14.0f, 28.0f);
                } else {
                    bar_w = 10.0f;
                }
                break;
            }
            case domain::WebsiteProbeStatus::GeoRestricted:
                row_bg = p.warn_bg;
                left_bar = p.warn;
                http_col = p.warn;
                http_txt = s->http_status > 0u ? std::format("HTTP {}", s->http_status) : "HTTP 403";
                val_col = p.warn;
                val_txt = std::string(tr("地区受限"));
                bar_col = p.warn;
                bar_w = 14.0f;
                break;
            case domain::WebsiteProbeStatus::Timeout:
                row_bg = p.danger_bg;
                left_bar = p.danger;
                http_col = p.danger;
                http_txt = s->http_status > 0u ? std::format("HTTP {}", s->http_status)
                                               : std::string(tr("无响应"));
                val_col = p.danger;
                val_txt = std::string(tr("超时"));
                bar_col = p.danger;
                bar_w = 8.0f;
                break;
        }

        auto row =
            div()
                .id(ElementId::from_string("diag-site-row-" + s->id))
                .relative()
                .flex()
                .flex_row()
                .items_center()
                .w_full()
                .h(px(49.0f))
                .px(px(16.0f))
                .bg(row_bg)
                .border_t_1()
                .border_color(p.divider)
                .when(!left_bar.has_value(), [hv = p.subtle.with_alpha(0.45f)](auto& d) {
                    d.hover([hv](auto& st) { st.bg(hv); });
                });

        if (left_bar.has_value()) {
            row.child(div()
                          .absolute()
                          .left_0()
                          .top(px(10.0f))
                          .bottom(px(10.0f))
                          .w(px(3.0f))
                          .rounded(px(1.5f))
                          .bg(*left_bar));
        }

        row.child(div()
                      .flex()
                      .flex_row()
                      .items_center()
                      .w(px(180.0f))
                      .flex_shrink_0()
                      .gap(px(8.0f))
                      .pr(px(8.0f))
                      .child(site_brand_badge(*s, p, 22.0f))
                      .child(div()
                                 .flex()
                                 .flex_col()
                                 .min_w(px(0.0f))
                                 .gap(px(1.0f))
                                 .child(text(s->name)
                                            .size(px(12.5f))
                                            .weight(FontWeight::SemiBold)
                                            .color(p.text)
                                            .ellipsis())
                                 .child(text(domain::website_category_label(s->category, is_zh()))
                                            .size(px(10.5f))
                                            .color(p.muted)
                                            .no_wrap())))
            .child(div()
                       .flex_1()
                       .min_w(px(0.0f))
                       .pr(px(8.0f))
                       .child(text(s->host).size(px(12.0f)).color(p.text_secondary).ellipsis()))
            .child(div()
                       .flex()
                       .items_center()
                       .w(px(70.0f))
                       .flex_shrink_0()
                       .child(status_pill(
                           is_dir ? tr("直连") : tr("代理"),
                           r_bg, r_fg, r_bd, p, false, 19.0f, 7.0f, 5.0f, 10.0f)))
            .child(div()
                       .w(px(72.0f))
                       .flex_shrink_0()
                       .child(text(http_txt).size(px(11.0f)).color(http_col).no_wrap()))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .w(px(122.0f))
                       .flex_shrink_0()
                       .gap(px(6.0f))
                       .child(div()
                                  .w(px(54.0f))
                                  .h(px(4.0f))
                                  .rounded(px(2.0f))
                                  .bg(p.subtle)
                                  .overflow_hidden()
                                  .when(animate_float(window, ElementId::from_string("__site_lbw:" + s->id), bar_w, std::chrono::milliseconds{200}) > 0.5f, [&](auto& trk) {
                                      const float abw = animate_float(
                                          window, ElementId::from_string("__site_lbw:" + s->id),
                                          bar_w, std::chrono::milliseconds{200});
                                      trk.child(div().w(px(abw)).h_full().rounded(px(2.0f)).bg(bar_col));
                                  }))
                       .child(text(val_txt)
                                  .size(px(12.5f))
                                  .weight(FontWeight::Bold)
                                  .color(val_col)
                                  .no_wrap()))
            .child(div()
                       .flex()
                       .items_center()
                       .justify_end()
                       .w(px(36.0f))
                       .flex_shrink_0()
                       .child(div()
                                  .id(ElementId::from_string("diag-site-retest-" + s->id))
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(24.0f))
                                  .h(px(24.0f))
                                  .rounded(px(6.0f))
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& st) { st.bg(hv); })
                                  .on_click([sid = s->id, cb = cbs.on_diag_probe_single_website](
                                                const ClickEvent&, Window&, App&) {
                                      if (cb) cb(sid);
                                  })
                                  .child((s->status == domain::WebsiteProbeStatus::Probing)
                                             ? cclash_spinner("site-row-spin-" + s->id, 12.0f, 1.7f, p.accent)
                                             : into_any_element(render_icon(UiIcon::Restart, p.muted, 13.0f)))));

        table.child(std::move(row));
    }

    return into_any_element(std::move(table));
}

CCLASH_NOINLINE cgui::AnyElement render_diagnostics_websites_tab(
    const UiDiagnosticState& dg,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::AnyElement tab_seg) {
    using namespace cgui;
    using namespace cgui::kit;

    // ---- Tab 2: 网站测速 (CCL-33 Cards / CCL-34 List — Left 7-Category Rail + Search + Dual Views) ----
    const std::string q = domain::trim_copy(dg.site_search);
    std::vector<const UiWebsiteProbeCard*> visible_sites;
    visible_sites.reserve(dg.websites.size());
    for (const auto& s : dg.websites) {
        if (dg.site_category != domain::WebsiteCategory::All && s.category != dg.site_category) {
            continue;
        }
        if (!q.empty()) {
            const bool hit = domain::icontains(s.id, q) || domain::icontains(s.name, q) ||
                             domain::icontains(s.host, q) ||
                             domain::icontains(domain::website_category_label(s.category, true), q) ||
                             domain::icontains(domain::website_category_label(s.category, false), q);
            if (!hit) continue;
        }
        visible_sites.push_back(&s);
    }

    std::size_t reachable_cnt = 0;
    std::size_t geo_cnt = 0;
    std::size_t timeout_cnt = 0;
    std::size_t probing_cnt = 0;
    std::size_t untested_cnt = 0;
    std::uint64_t sum_ms = 0;
    for (const auto* s : visible_sites) {
        switch (s->status) {
            case domain::WebsiteProbeStatus::Reachable:
                ++reachable_cnt;
                sum_ms += s->latency_ms;
                break;
            case domain::WebsiteProbeStatus::GeoRestricted:
                ++geo_cnt;
                break;
            case domain::WebsiteProbeStatus::Timeout:
                ++timeout_cnt;
                break;
            case domain::WebsiteProbeStatus::Probing:
                ++probing_cnt;
                break;
            case domain::WebsiteProbeStatus::Untested:
                ++untested_cnt;
                break;
        }
    }

    std::string summary_text;
    if (dg.websites_running || probing_cnt > 0u) {
        summary_text = std::string(tr("测速中..."));
    } else if (visible_sites.empty() || untested_cnt == visible_sites.size()) {
        summary_text = std::string(tr("点击测速"));
    } else if (geo_cnt == 0u && timeout_cnt == 0u && reachable_cnt > 0u) {
        const std::uint64_t avg_ms = sum_ms / reachable_cnt;
        summary_text = is_zh()
                           ? std::format("{}/{} 可达 · 平均 {} ms", reachable_cnt, visible_sites.size(), avg_ms)
                           : std::format("{}/{} reachable · avg {} ms", reachable_cnt, visible_sites.size(), avg_ms);
    } else {
        summary_text = std::format("{}/{} {}", reachable_cnt, visible_sites.size(), tr("可达"));
        if (geo_cnt > 0u) {
            summary_text += std::format(" · {} {}", geo_cnt, tr("地区受限"));
        }
        if (timeout_cnt > 0u) {
            summary_text += std::format(" · {} {}", timeout_cnt, tr("超时"));
        }
    }

    const bool is_cards = (dg.site_view_mode == domain::WebsiteViewMode::Cards);
    const float vthumb_x = animate_float(
        window, "__diag_sites_view_x", is_cards ? 3.0f : 30.0f, std::chrono::milliseconds{155});

    auto view_toggle =
        div()
            .relative()
            .flex()
            .flex_row()
            .items_center()
            .w(px(58.0f))
            .h(px(30.0f))
            .p(px(3.0f))
            .gap(px(2.0f))
            .flex_shrink_0()
            .rounded(px(7.0f))
            .bg(p.subtle)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .absolute()
                       .left(px(vthumb_x))
                       .top(px(2.0f))
                       .bottom(px(2.0f))
                       .w(px(25.0f))
                       .rounded(px(5.0f))
                       .bg(p.card)
                       .border_1()
                       .border_color(p.card_border))
            .child(div()
                       .id("diag-sites-view-cards")
                       .relative()
                       .flex()
                       .items_center()
                       .justify_center()
                       .w(px(25.0f))
                       .h(px(24.0f))
                       .rounded(px(5.0f))
                       .cursor_pointer()
                       .on_click([cb = cbs.on_diag_set_site_view_mode](const ClickEvent&, Window&, App&) {
                           if (cb) cb(domain::WebsiteViewMode::Cards);
                       })
                       .child(render_icon(UiIcon::GridView, is_cards ? p.text : p.muted, 14.0f)))
            .child(div()
                       .id("diag-sites-view-list")
                       .relative()
                       .flex()
                       .items_center()
                       .justify_center()
                       .w(px(25.0f))
                       .h(px(24.0f))
                       .rounded(px(5.0f))
                       .cursor_pointer()
                       .on_click([cb = cbs.on_diag_set_site_view_mode](const ClickEvent&, Window&, App&) {
                           if (cb) cb(domain::WebsiteViewMode::List);
                       })
                       .child(render_icon(UiIcon::ListView, !is_cards ? p.text : p.muted, 14.0f)));

    auto test_btn =
        div()
            .id("diag-test-all-sites")
            .flex()
            .flex_row()
            .items_center()
            .justify_center()
            .gap(px(5.0f))
            .h(px(30.0f))
            .px(px(12.0f))
            .flex_shrink_0()
            .rounded(px(8.0f))
            .bg(p.accent)
            .cursor_pointer()
            .hover([hv = p.accent.darken(0.05f)](auto& s) { s.bg(hv); })
            .on_click([cb = cbs.on_diag_probe_websites](const ClickEvent&, Window&, App&) {
                if (cb) cb();
            })
            .child(dg.websites_running
                       ? cclash_spinner("diag-spin-sites", 13.0f, 1.8f, p.on_accent)
                       : into_any_element(render_icon(UiIcon::Bolt, p.on_accent, 14.0f)))
            .child(text(dg.websites_running ? tr("测速中", "Testing") : tr("测速"))
                       .size(px(12.0f))
                       .weight(FontWeight::SemiBold)
                       .color(p.on_accent)
                       .no_wrap());

    auto top_bar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(32.0f))
            .gap(px(10.0f))
            .flex_shrink_0()
            .child(std::move(tab_seg))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .min_w(px(0.0f))
                       .child(text(summary_text).size(px(11.5f)).color(p.muted).ellipsis())
                       .child(div()
                                  .w(px(156.0f))
                                  .flex_shrink_0()
                                  .child(SearchField{
                                      "diag-sites-search",
                                      handles.diag_sites_search,
                                      std::string{tr("搜索网站或域名...")}}
                                             .small()
                                             .h(px(30.0f))))
                       .child(std::move(view_toggle))
                       .child(std::move(test_btn)));

    // Left 108px Category Rail (8 rows: 全部, 国内, AI, 开发, 影音, 社媒, 游戏, 学术)
    static constexpr std::array<domain::WebsiteCategory, 8> kSiteCats = {
        domain::WebsiteCategory::All,
        domain::WebsiteCategory::Domestic,
        domain::WebsiteCategory::Ai,
        domain::WebsiteCategory::Dev,
        domain::WebsiteCategory::Media,
        domain::WebsiteCategory::Social,
        domain::WebsiteCategory::Gaming,
        domain::WebsiteCategory::Academic,
    };

    auto cat_rail =
        div()
            .id("diag-sites-cat-rail")
            .flex()
            .flex_col()
            .w(px(116.0f))
            .h_full()
            .flex_shrink_0()
            .pr(px(8.0f))
            .gap(px(4.0f))
            .border_r_1()
            .border_color(p.divider)
            .overflow_y_scroll()
            .track_scroll(handles.diag_cat_rail_scroll);

    for (std::size_t ci = 0; ci < kSiteCats.size(); ++ci) {
        const auto cat = kSiteCats[ci];
        const bool sel = (dg.site_category == cat);
        const Hsla cat_bg = animate_color(
            window, ElementId::indexed("__diag_cat_bg", ci),
            sel ? p.nav_active : p.nav_active.with_alpha(0.0f), std::chrono::milliseconds{145});
        auto row =
            div()
                .id(ElementId::indexed("diag-site-cat", ci))
                .relative()
                .flex()
                .flex_row()
                .items_center()
                .w_full()
                .h(px(32.0f))
                .px(px(14.0f))
                .flex_shrink_0()
                .rounded(px(7.0f))
                .bg(cat_bg)
                .cursor_pointer()
                .when(!sel, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                .on_click([cat, cb = cbs.on_diag_set_site_category](const ClickEvent&, Window&, App&) {
                    if (cb) cb(cat);
                })
                .child(text(domain::website_category_label(cat, is_zh()))
                           .size(px(12.5f))
                           .weight(sel ? FontWeight::SemiBold : FontWeight::Normal)
                           .color(sel ? p.text : p.text_secondary)
                           .no_wrap());
        if (sel) {
            row.child(div()
                          .absolute()
                          .left_0()
                          .top(px(8.0f))
                          .w(px(3.0f))
                          .h(px(16.0f))
                          .rounded(px(1.5f))
                          .bg(p.accent));
        }
        cat_rail.child(std::move(row));
    }

    // Right Scrollable Content Pane
    auto right_pane =
        div()
            .id("diag-sites-content")
            .flex()
            .flex_col()
            .flex_1()
            .min_w(px(0.0f))
            .h_full()
            .pr(px(2.0f))
            .overflow_y_scroll()
            .track_scroll(handles.diag_sites_scroll);

    if (visible_sites.empty()) {
        right_pane.child(
            div()
                .flex()
                .items_center()
                .justify_center()
                .w_full()
                .h(px(160.0f))
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.card_border)
                .child(text(tr("未找到匹配的网站")).size(px(13.0f)).color(p.muted).no_wrap()));
    } else if (is_cards) {
        right_pane.child(render_diagnostics_website_cards(visible_sites, cbs, p, window, rl));
    } else {
        right_pane.child(render_diagnostics_website_list(visible_sites, cbs, p, window));
    }

    auto split_page =
        div()
            .id("view-diagnostics-websites")
            .flex()
            .flex_col()
            .size_full()
            .px(px(24.0f))
            .py(px(14.0f))
            .gap(px(12.0f))
            .bg(p.canvas)
            .child(std::move(top_bar))
            .child(div()
                       .flex()
                       .flex_row()
                       .flex_1()
                       .min_h(px(0.0f))
                       .w_full()
                       .gap(px(12.0f))
                       .child(std::move(cat_rail))
                       .child(std::move(right_pane)));

    return into_any_element(std::move(split_page));
}

} // namespace

cgui::AnyElement render_diagnostics_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App&) {
    using namespace cgui;
    using namespace cgui::kit;

    const auto& dg = vm.diag;
    const bool is_websites = (dg.active_tab == domain::DiagnosticsTab::Websites);
    const std::array<std::string_view, 2> tab_opts{tr("链路诊断"), tr("网站测速")};

    auto tab_seg = cclash_segmented(
        window,
        "diag-tab-seg",
        tab_opts,
        is_websites ? 1u : 0u,
        p,
        30.0f,
        is_zh() ? 82.0f : 90.0f,
        [cb = cbs.on_diag_set_tab](std::size_t idx) {
            if (cb) cb(idx == 1u ? domain::DiagnosticsTab::Websites : domain::DiagnosticsTab::Link);
        });

    if (!is_websites) {
        return render_diagnostics_link_tab(dg, cbs, handles, p, rl, std::move(tab_seg));
    }
    return render_diagnostics_websites_tab(dg, cbs, handles, p, rl, window, std::move(tab_seg));
}

// ============================================================================
// 8. Grouped 5-Section Settings View (ART-WIN-07 — NO piano keys!)
//    Renders section 0 (常规), 1 (网络与代理), or 4 (高级) beside the 5-section sidebar.
//    Sections 2 (DNS) and 3 (同步) switch to render_dns_view / render_sync_view.
// ============================================================================

namespace {

struct SettingsSections {
    const WorkbenchState& vm;
    const WorkbenchCallbacks& cbs;
    detail::HandlesState& handles;
    const UiPalette& p;
    cgui::Window& window;
    cgui::App& app;
    cgui::Div& inner_col;
    float col_w;
    const UiSettingsState& st = vm.settings;
    const float std_ctrl_w = is_zh() ? 186.0f : 198.0f;
    const float std_seg3_item_w = (std_ctrl_w - 6.0f) / 3.0f;
    const float std_seg2_item_w = (std_ctrl_w - 6.0f) * 0.5f;

    auto setting_row(std::string_view label, cgui::AnyElement right_ctrl, bool show_div) const {
        using namespace cgui;
        constexpr float kRowH = 46.0f;
        auto r = div()
                     .flex()
                     .flex_row()
                     .items_center()
                     .justify_between()
                     .w_full()
                     .h(px(kRowH))
                     .px(px(18.0f))
                     .gap(px(14.0f));
        if (show_div) {
            r.border_t_1().border_color(p.divider);
        }
        r.child(text(label).size(px(13.0f)).weight(FontWeight::Normal).color(p.text).no_wrap())
            .child(std::move(right_ctrl));
        return r;
    }

    auto small_btn(std::string_view id, std::string_view label, bool accent, std::function<void()> fn) const {
        using namespace cgui;
        return div()
            .id(id)
            .flex()
            .items_center()
            .justify_center()
            .min_w(px(68.0f))
            .h(px(28.0f))
            .px(px(12.0f))
            .flex_shrink_0()
            .rounded(px(7.0f))
            .bg(accent ? p.accent_soft : p.subtle)
            .border_1()
            .border_color(accent ? p.accent_border : p.card_border)
            .cursor_pointer()
            .hover([hv = accent ? p.accent_soft : p.nav_active](auto& s) { s.bg(hv); })
            .on_click([fn = std::move(fn)](const ClickEvent&, Window&, App&) {
                if (fn) fn();
            })
            .child(text(label)
                       .size(px(12.0f))
                       .weight(accent ? FontWeight::SemiBold : FontWeight::Medium)
                       .color(accent ? p.accent : p.text)
                       .no_wrap());
    }

    auto make_section(std::string_view title, std::vector<std::pair<std::string_view, cgui::AnyElement>> rows) const {
        using namespace cgui;
        constexpr float kSecHeadingH = 26.0f;
        constexpr float kSecHeadingGap = 10.0f;
        auto card = div()
                        .flex()
                        .flex_col()
                        .w_full()
                        .flex_shrink_0()
                        .rounded(px(12.0f))
                        .bg(p.card)
                        .border_1()
                        .border_color(p.card_border);
        for (std::size_t i = 0; i < rows.size(); ++i) {
            card.child(setting_row(rows[i].first, std::move(rows[i].second), i > 0));
        }
        return div()
            .flex()
            .flex_col()
            .w_full()
            .gap(px(kSecHeadingGap))
            .flex_shrink_0()
            .child(div()
                       .flex()
                       .items_center()
                       .h(px(kSecHeadingH))
                       .child(text(title).size(px(14.5f)).weight(FontWeight::Bold).color(p.text).no_wrap()))
            .child(std::move(card));
    }

    CCLASH_NOINLINE void append_settings_general_sections() const {
        using namespace cgui;
        using namespace cgui::kit;

        // Section 0: 常规 (General) — 外观 + 启动与托盘 + 更新
        std::vector<std::string> preset_names;
        preset_names.reserve(cgui::kit::kThemePresetCount);
        std::size_t preset_idx = 0;
        for (std::size_t i = 0; i < cgui::kit::kThemePresetCount; ++i) {
            const std::string_view nm = cgui::kit::theme_preset_name(static_cast<cgui::kit::ThemePreset>(i));
            preset_names.emplace_back(nm.data(), nm.size());
            if (nm.size() == st.theme_preset.size() &&
                std::memcmp(nm.data(), st.theme_preset.data(), nm.size()) == 0) {
                preset_idx = i;
            }
        }
        const std::array<std::string_view, 3> appear_opts{
            tr("跟随系统", "System"), tr("浅色", "Light"), tr("深色", "Dark")};
        const std::vector<std::string> lang_opts{
            std::string{"简体中文"}, std::string{"English"}, std::string{tr("跟随系统", "System")}};
        const std::size_t lang_idx = language_to_dropdown_idx(st.language);

        std::vector<std::pair<std::string_view, AnyElement>> rows_appear;
        rows_appear.emplace_back(
            tr("外观模式", "Appearance"),
            cclash_segmented(window, "set-appear-mode", appear_opts, static_cast<std::size_t>(st.appearance_mode), p, 26.0f, std_seg3_item_w,
                             [cb = cbs.on_select_appearance_mode](std::size_t idx) {
                                 if (cb) cb(static_cast<domain::AppearanceMode>(idx));
                             }));
        rows_appear.emplace_back(
            tr("主题配色", "Theme Preset"),
            into_any_element(
                div()
                    .w(px(std_ctrl_w))
                    .child(Select{"set-theme-preset", preset_names, preset_idx}
                               .small()
                               .h(px(28.0f))
                               .on_select([preset_names, cb = cbs.on_select_theme_preset](
                                              std::size_t idx, Window&, App& a) {
                                   if (idx < preset_names.size()) {
                                       cgui::kit::set_theme_by_name(a, preset_names[idx]);
                                       if (cb) cb(preset_names[idx]);
                                   }
                               }))));
        rows_appear.emplace_back(
            tr("界面语言", "Language"),
            into_any_element(
                div()
                    .w(px(std_ctrl_w))
                    .child(Select{"set-lang", lang_opts, lang_idx}
                               .small()
                               .h(px(28.0f))
                               .on_select([cb = cbs.on_select_language](std::size_t idx, Window&, App&) {
                                   if (cb) cb(dropdown_idx_to_language(idx));
                               }))));
        rows_appear.emplace_back(
            tr("中文术语", "Chinese Terms"),
            cclash_toggle(window, "set-localize-terms", st.localize_terms, p, p.accent, cbs.on_set_localize_terms));
        inner_col.child(make_section(tr("外观", "Appearance"), std::move(rows_appear)));

        std::vector<std::pair<std::string_view, AnyElement>> rows_startup;
        rows_startup.emplace_back(
            tr("开机自启", "Launch at Login"),
            cclash_toggle(window, "set-autostart", st.auto_start, p, p.accent, cbs.on_set_auto_start));
        rows_startup.emplace_back(
            tr("静默启动", "Start Minimized"),
            cclash_toggle(window, "set-silent-start", st.silent_start, p, p.accent, cbs.on_set_silent_start));
        rows_startup.emplace_back(
            tr("关闭到托盘", "Close to Tray"),
            cclash_toggle(window, "set-tray", st.close_to_tray, p, p.accent, cbs.on_set_close_to_tray));
        rows_startup.emplace_back(
            tr("订阅链接关联", "Register clash://"),
            cclash_toggle(window, "set-scheme", st.register_clash_scheme, p, p.accent, cbs.on_set_register_clash_scheme));
        rows_startup.emplace_back(
            tr("初始化引导", "Setup Guide"),
            into_any_element(small_btn("set-reopen-onboarding", tr("重新打开", "Reopen"), false, cbs.on_reopen_onboarding)));
        inner_col.child(make_section(tr("启动与托盘", "Startup & Tray"), std::move(rows_startup)));

        auto open_upd_panel = [cb = cbs.on_open_update_panel, open_m = cbs.on_open_modal]() {
            if (cb) cb();
            else if (open_m) open_m(UiModalState{UiModalKind::AppUpdate});
        };
        AnyElement app_version_ctrl;
        if (const auto* avail = std::get_if<domain::update_state::Available>(&st.update_state)) {
            const std::string lbl = is_zh() ? std::format("发现 v{}", avail->info.version)
                                            : std::format("v{} available", avail->info.version);
            app_version_ctrl = into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(10.0f))
                    .child(text(lbl).size(px(12.0f)).weight(FontWeight::Medium).color(p.accent).no_wrap())
                    .child(small_btn("set-chk-upd", tr("查看更新", "View Update"), true, open_upd_panel)));
        } else if (const auto* dl = std::get_if<domain::update_state::Downloading>(&st.update_state)) {
            const uint64_t eff_tot = std::max(dl->total, dl->info.asset_size);
            const int pct_i = (eff_tot > 0)
                                  ? static_cast<int>(std::clamp((dl->downloaded * 100ULL) / eff_tot, 0ULL, 100ULL))
                                  : 0;
            app_version_ctrl = into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(10.0f))
                    .child(div()
                               .w(px(92.0f))
                               .h(px(5.0f))
                               .rounded(px(2.5f))
                               .bg(p.subtle)
                               .overflow_hidden()
                               .child(div().h_full().w(pct(static_cast<float>(pct_i))).rounded(px(2.5f)).bg(p.accent)))
                    .child(text(std::format("{}%", pct_i)).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap())
                    .child(small_btn("set-chk-upd", tr("查看", "View"), true, open_upd_panel)));
        } else if (const auto* ready = std::get_if<domain::update_state::Ready>(&st.update_state)) {
            app_version_ctrl = into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(10.0f))
                    .child(text(std::format("v{}", ready->info.version)).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.success).no_wrap())
                    .child(small_btn("set-chk-upd", tr("立即重启", "Restart Now"), true, [cb = cbs.on_install_update_now, open_upd_panel]() {
                        if (cb) cb();
                        else open_upd_panel();
                    })));
        } else {
            const bool is_checking_upd = std::holds_alternative<domain::update_state::Checking>(st.update_state);
            const std::string_view upd_lbl = is_checking_upd ? tr("检查中...", "Checking...") : tr("检查更新", "Check Update");
            app_version_ctrl = into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(10.0f))
                    .child(text(st.app_version).size(px(12.0f)).color(p.text_secondary).no_wrap())
                    .child(small_btn("set-chk-upd", upd_lbl, true, cbs.on_check_update)));
        }

        std::vector<std::pair<std::string_view, AnyElement>> rows_update;
        rows_update.emplace_back(tr("软件版本", "App Version"), std::move(app_version_ctrl));
        rows_update.emplace_back(
            tr("自动检查更新", "Auto Check Updates"),
            hourly_schedule_control(
                window, app, "set-app-upd-sched", handles.settings_app_upd_hours,
                st.app_update_interval_hours, st.auto_check_app_update, p,
                cbs.on_set_app_update_interval, cbs.on_set_auto_check_app_update,
                &handles.last_synced_app_upd_hours));
        rows_update.emplace_back(
            tr("分流数据库", "GeoData"),
            into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(10.0f))
                    .child(text(st.geo_version).size(px(12.0f)).color(p.muted).no_wrap())
                    .child(small_btn("set-geo-upd", vm.geodata_updating ? tr("更新中", "Updating") : tr("更新", "Update"),
                                     false, cbs.on_update_geodata))));
        rows_update.emplace_back(
            tr("自动更新数据库", "Auto Update GeoData"),
            hourly_schedule_control(
                window, app, "set-geo-upd-sched", handles.settings_geo_upd_hours,
                st.geodata_update_interval_hours, st.auto_update_geodata, p,
                cbs.on_set_geodata_update_interval, cbs.on_set_auto_update_geodata,
                &handles.last_synced_geo_upd_hours));
        inner_col.child(make_section(tr("更新", "Updates"), std::move(rows_update)));
    }

    CCLASH_NOINLINE void append_settings_network_sections() const {
        using namespace cgui;
        using namespace cgui::kit;

        // Section 1: 网络与代理 (Network & Proxy — ART-WIN-07 1:1)
        const float url_box_w = std::clamp(col_w - 230.0f, 200.0f, 290.0f);

        std::vector<std::pair<std::string_view, AnyElement>> rows_ports;
        rows_ports.emplace_back(
            tr("混合端口", "Mixed Port"),
            fluent_number_box(
                window, app, "set-port", handles.settings_port, st.mixed_port, p, 108.0f, 28.0f,
                cbs.on_set_mixed_port, &handles.last_synced_port));
        rows_ports.emplace_back(
            tr("允许局域网连接", "Allow LAN"),
            cclash_toggle(window, "set-lan", st.allow_lan, p, p.accent, cbs.on_set_allow_lan));
        rows_ports.emplace_back(
            tr("终端代理命令", "Terminal Proxy Env"),
            into_any_element(small_btn("set-copy-term-env", tr("复制", "Copy"), false, [cb = cbs.on_copy_proxy_env]() {
                if (cb) cb("powershell");
            })));
        rows_ports.emplace_back(
            tr("SOCKS5 端口", "SOCKS5 Port"),
            into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(10.0f))
                    .child(div()
                               .opacity(st.socks_port_enabled ? 1.0f : 0.52f)
                               .child(fluent_number_box(
                                   window, app, "set-socks-port", handles.settings_socks_port, st.socks_port, p, 96.0f, 28.0f,
                                   cbs.on_set_socks_port, &handles.last_synced_socks_port)))
                    .child(cclash_toggle(window, "set-socks-en", st.socks_port_enabled, p, p.accent,
                                         cbs.on_set_socks_port_enabled))));
        rows_ports.emplace_back(
            tr("HTTP 端口", "HTTP Port"),
            into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(10.0f))
                    .child(div()
                               .opacity(st.http_port_enabled ? 1.0f : 0.52f)
                               .child(fluent_number_box(
                                   window, app, "set-http-port", handles.settings_http_port, st.http_port, p, 96.0f, 28.0f,
                                   cbs.on_set_http_port, &handles.last_synced_http_port)))
                    .child(cclash_toggle(window, "set-http-en", st.http_port_enabled, p, p.accent,
                                         cbs.on_set_http_port_enabled))));
        inner_col.child(make_section(tr("代理端口", "Proxy Ports"), std::move(rows_ports)));

        std::vector<std::pair<std::string_view, AnyElement>> rows_mode;
        rows_mode.emplace_back(
            tr("系统代理", "System Proxy"),
            cclash_toggle(window, "set-sysproxy", vm.system_proxy, p, p.accent, cbs.on_toggle_system_proxy));
        rows_mode.emplace_back(
            "TUN",
            cclash_toggle(window, "set-tun-en", vm.tun_enabled, p, p.accent, cbs.on_toggle_tun));
        rows_mode.emplace_back(
            tr("代理守护", "Proxy Guard"),
            cclash_toggle(window, "set-proxy-guard", st.system_proxy_guard, p, p.accent, cbs.on_set_system_proxy_guard));
        rows_mode.emplace_back(
            tr("绕过地址", "Proxy Bypass"),
            into_any_element(small_btn("set-proxy-bypass", tr("编辑", "Edit"), false,
                                       [bypass = st.system_proxy_bypass, cb = cbs.on_open_modal]() {
                                           if (cb) {
                                               UiModalState ms;
                                               ms.kind = UiModalKind::EditProxyBypass;
                                               ms.primary_value = bypass;
                                               cb(std::move(ms));
                                           }
                                       })));
        rows_mode.emplace_back(
            tr("UWP 回环豁免", "UWP Loopback"),
            into_any_element(small_btn("set-uwp-loopback", tr("解除隔离", "Exempt"), false, cbs.on_uwp_loopback_exempt)));
        inner_col.child(make_section(tr("代理模式", "Proxy Mode"), std::move(rows_mode)));

        std::vector<std::pair<std::string_view, AnyElement>> rows_conn;
        rows_conn.emplace_back(
            tr("切换节点时断开旧连接", "Close Old Connections on Switch"),
            cclash_toggle(window, "set-disc-sw", st.disconnect_on_switch, p, p.accent, cbs.on_set_disconnect_on_switch));
        rows_conn.emplace_back(
            tr("测速地址", "Latency Test URL"),
            fluent_text_box(window, app, "set-test-url", handles.settings_test_url,
                            "https://www.gstatic.com/generate_204", p, url_box_w, 28.0f));
        rows_conn.emplace_back(
            tr("隐藏超时节点", "Hide Timeout Nodes"),
            cclash_toggle(window, "set-hide-to", st.hide_timeout_nodes, p, p.accent, cbs.on_toggle_hide_timeout));
        inner_col.child(make_section(tr("连接", "Connections"), std::move(rows_conn)));
    }

    CCLASH_NOINLINE void append_settings_advanced_sections() const {
        using namespace cgui;
        using namespace cgui::kit;

        // Section 4: 高级 (Advanced) — 传输 + TUN + 订阅与路由 + 内核
        const std::array<std::string_view, 3> find_proc_opts{
            tr("智能", "Strict"), tr("始终", "Always"), tr("关闭", "Off")};
        const std::vector<std::string> fp_opts{"chrome", "firefox", "safari", "ios", "edge", "random", "none"};
        std::size_t fp_idx = 0u;
        for (std::size_t i = 0; i < fp_opts.size(); ++i) {
            if (fp_opts[i] == st.global_client_fingerprint) {
                fp_idx = i;
                break;
            }
        }
        std::vector<std::pair<std::string_view, AnyElement>> rows_transport;
        rows_transport.emplace_back("IPv6", cclash_toggle(window, "set-ipv6", st.ipv6_enabled, p, p.accent, cbs.on_set_ipv6_enabled));
        rows_transport.emplace_back(tr("TCP 并发", "TCP Concurrent"), cclash_toggle(window, "set-tcp-conc", st.tcp_concurrent, p, p.accent, cbs.on_set_tcp_concurrent));
        rows_transport.emplace_back(tr("域名嗅探", "Sniffer"), cclash_toggle(window, "set-sniffer", st.sniffer_enabled, p, p.accent, cbs.on_set_sniffer_enabled));
        rows_transport.emplace_back(
            tr("进程匹配", "Find Process"),
            cclash_segmented(window, "set-find-proc", find_proc_opts, static_cast<std::size_t>(st.find_process_mode), p, 26.0f, std_seg3_item_w,
                             [cb = cbs.on_set_find_process_mode](std::size_t idx) {
                                 if (cb) cb(static_cast<domain::FindProcessMode>(idx));
                             }));
        rows_transport.emplace_back(
            tr("TLS 指纹", "TLS Fingerprint"),
            into_any_element(
                div()
                    .w(px(std_ctrl_w))
                    .child(Select{"set-tls-fp", fp_opts, fp_idx}
                               .small()
                               .h(px(28.0f))
                               .on_select([fp_opts, cb = cbs.on_set_client_fingerprint](
                                              std::size_t idx, Window&, App&) {
                                   if (idx < fp_opts.size() && cb) cb(fp_opts[idx]);
                               }))));
        rows_transport.emplace_back(tr("真实延迟测速", "Unified Delay"), cclash_toggle(window, "set-uni", st.unified_delay, p, p.accent, cbs.on_set_unified_delay));
        inner_col.child(make_section(tr("传输", "Transport"), std::move(rows_transport)));

        const std::array<std::string_view, 3> stack_opts{"Mixed", "System", "gVisor"};
        const std::array<std::string_view, 3> scope_opts{tr("全部", "All"), tr("白名单", "Allow"), tr("黑名单", "Block")};
        std::vector<std::pair<std::string_view, AnyElement>> rows_tun;
        rows_tun.emplace_back(
            tr("网络栈", "Network Stack"),
            cclash_segmented(window, "set-tun-stack", stack_opts, static_cast<std::size_t>(st.tun_stack), p, 26.0f, std_seg3_item_w,
                             [cb = cbs.on_set_tun_stack](std::size_t idx) {
                                 if (cb) cb(static_cast<domain::TunStack>(idx));
                             }));
        rows_tun.emplace_back(
            tr("作用范围", "Scope"),
            into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(8.0f))
                    .child(cclash_segmented(window, "set-tun-scope", scope_opts, static_cast<std::size_t>(st.tun_scope_mode), p, 26.0f, 54.0f,
                                            [cb = cbs.on_set_tun_scope_mode](std::size_t idx) {
                                                if (cb) cb(static_cast<domain::TunScopeMode>(idx));
                                            }))
                    .child(small_btn("set-tun-scope-list", tr("管理", "Manage"), st.tun_scope_mode != domain::TunScopeMode::Global,
                                     [cb = cbs.on_open_tun_scope_modal, open_m = cbs.on_open_modal]() {
                                         if (cb) cb();
                                         else if (open_m) open_m(UiModalState{UiModalKind::EditTunScope});
                                     }))));
        rows_tun.emplace_back(tr("严格路由", "Strict Route"), cclash_toggle(window, "set-tun-strict", st.tun_strict_route, p, p.accent, cbs.on_set_tun_strict_route));
        rows_tun.emplace_back(
            tr("网卡 MTU", "Network MTU"),
            fluent_u32_number_box(
                window, app, "set-tun-mtu", handles.settings_mtu, static_cast<std::uint32_t>(st.tun_mtu),
                1280u, 9000u, 100u, p, 96.0f, 28.0f,
                [cb = cbs.on_set_tun_mtu](std::uint32_t v) { if (cb) cb(static_cast<std::uint16_t>(v)); },
                &handles.last_synced_mtu));
        rows_tun.emplace_back(
            tr("后台服务", "Background Service"),
            into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(10.0f))
                    .child(text(st.service_installed ? tr("已安装", "Installed") : tr("未安装", "Not Installed"))
                               .size(px(12.0f))
                               .color(st.service_installed ? p.success : p.muted)
                               .no_wrap())
                    .child(small_btn("set-svc-btn", st.service_installed ? tr("卸载", "Uninstall") : tr("安装", "Install"),
                                     !st.service_installed, [inst = st.service_installed, cb = cbs.on_toggle_service_mode]() {
                                         if (cb) cb(!inst);
                                     }))));
        inner_col.child(make_section("TUN", std::move(rows_tun)));

        const std::array<std::string_view, 3> rlock_scope_opts{tr("关闭", "Off"), tr("当前订阅", "Current"), tr("跨订阅", "Cross-Sub")};
        const std::array<std::string_view, 2> rlock_switch_opts{tr("故障才切", "Failover"), tr("择优自动", "Auto Best")};
        const std::array<std::string_view, 2> rlock_exhaust_opts{tr("严格阻断", "Strict Block"), tr("回退他区", "Fallback")};
        const bool rlock_active = (st.region_lock_scope != domain::RegionLockScope::Off);

        std::vector<std::pair<std::string_view, AnyElement>> rows_routing;
        rows_routing.emplace_back(
            tr("定时刷新订阅", "Scheduled Refresh"),
            hourly_schedule_control(
                window, app, "set-sub-sched", handles.settings_sub_hours,
                st.subscription_update_interval_hours, st.auto_update_subscriptions, p,
                cbs.on_set_subscription_update_interval, cbs.on_set_auto_update_subscriptions,
                &handles.last_synced_sub_hours));
        rows_routing.emplace_back(tr("用尽自动切备用", "Auto Failover Backup"), cclash_toggle(window, "set-auto-failover", st.auto_failover_backup, p, p.accent, cbs.on_set_auto_failover_backup));
        rows_routing.emplace_back(tr("防断网保护", "Fail-Safe Guard"), cclash_toggle(window, "set-canary", st.preflight_canary_enabled, p, p.accent, cbs.on_set_preflight_canary));
        rows_routing.emplace_back(
            tr("锁区范围", "Region Lock Scope"),
            cclash_segmented(window, "set-rlock-scope", rlock_scope_opts, static_cast<std::size_t>(st.region_lock_scope), p, 26.0f, std_seg3_item_w,
                             [cb = cbs.on_set_region_lock_scope](std::size_t idx) {
                                 if (cb) cb(static_cast<domain::RegionLockScope>(idx));
                             }));
        rows_routing.emplace_back(
            tr("地区内切换", "In-Region Switch"),
            into_any_element(div().opacity(rlock_active ? 1.0f : 0.45f).child(
                cclash_segmented(window, "set-rlock-switch", rlock_switch_opts, static_cast<std::size_t>(st.region_lock_switch), p, 26.0f, std_seg2_item_w,
                                 [rlock_active, cb = cbs.on_set_region_lock_switch](std::size_t idx) {
                                     if (rlock_active && cb) cb(static_cast<domain::RegionLockSwitchMode>(idx));
                                 }))));
        rows_routing.emplace_back(
            tr("同区无可用时", "When Exhausted"),
            into_any_element(div().opacity(rlock_active ? 1.0f : 0.45f).child(
                cclash_segmented(window, "set-rlock-exhaust", rlock_exhaust_opts, static_cast<std::size_t>(st.region_lock_exhausted), p, 26.0f, std_seg2_item_w,
                                 [rlock_active, cb = cbs.on_set_region_lock_exhausted](std::size_t idx) {
                                     if (rlock_active && cb) cb(static_cast<domain::RegionLockExhaustedPolicy>(idx));
                                 }))));
        inner_col.child(make_section(tr("订阅与路由", "Subscription & Routing"), std::move(rows_routing)));

        const std::vector<std::string> log_lvl_opts{
            std::string{tr("调试", "Debug")},
            std::string{tr("信息", "Info")},
            std::string{tr("警告", "Warn")},
            std::string{tr("错误", "Error")},
        };
        std::vector<std::pair<std::string_view, AnyElement>> rows_kernel;
        rows_kernel.emplace_back(
            tr("日志级别", "Log Level"),
            into_any_element(
                div()
                    .w(px(104.0f))
                    .child(Select{"set-core-loglvl", log_lvl_opts, static_cast<std::size_t>(st.core_log_level)}
                               .small()
                               .h(px(28.0f))
                               .on_select([cb = cbs.on_set_core_log_level](std::size_t idx, Window&, App&) {
                                   if (cb) cb(static_cast<domain::LogLevel>(idx));
                               }))));
        rows_kernel.emplace_back(
            tr("配置覆写", "YAML Override"),
            into_any_element(small_btn("set-yaml-edit", tr("编辑", "Edit"), false,
                                       [yaml = st.global_yaml_override, cb = cbs.on_open_modal]() {
                                           if (cb) {
                                               UiModalState ms;
                                               ms.kind = UiModalKind::EditYamlOverride;
                                               ms.secondary_value = yaml;
                                               cb(std::move(ms));
                                           }
                                       })));
        rows_kernel.emplace_back(
            tr("配置目录", "Config Folder"),
            into_any_element(small_btn("set-open-dir", tr("打开", "Open"), false, cbs.on_open_config_dir)));
        inner_col.child(make_section(tr("内核", "Core"), std::move(rows_kernel)));
    }
};

#undef CCLASH_NOINLINE

} // namespace

cgui::AnyElement render_settings_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    sync_port_and_url_focus_commit(handles, cbs, window, app);

    const auto& st = vm.settings;
    const std::uint8_t sec =
        (handles.settings_section == 1u || handles.settings_section == 4u) ? handles.settings_section : 0u;

    const float col_w = std::clamp(rl.content_w - 48.0f, 440.0f, 620.0f);
    constexpr float kSecGap = 20.0f;

    auto inner_col = div()
                         .flex()
                         .flex_col()
                         .w(px(col_w))
                         .gap(px(kSecGap))
                         .pb(px(28.0f));

    SettingsSections sections{vm, cbs, handles, p, window, app, inner_col, col_w};
    if (sec == 0u) {
        sections.append_settings_general_sections();
    } else if (sec == 1u) {
        sections.append_settings_network_sections();
    } else {
        sections.append_settings_advanced_sections();
    }

    // Version footer: cclash v0.2.4 · Mihomo v1.19.36
    const std::string kernel_ver = st.kernel_version.empty() ? std::string("Mihomo v1.19.36") : st.kernel_version;
    const std::string footer_ver = std::format("cclash v{} · {}", engine::kAppVersion, kernel_ver);
    inner_col.child(
        div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(7.0f))
            .pt(px(6.0f))
            .child(render_icon(UiIcon::Logs, p.muted, 13.0f))
            .child(text(footer_ver).size(px(12.0f)).color(p.muted).no_wrap()));

    return into_any_element(
        div()
            .id("view-settings")
            .flex()
            .flex_col()
            .items_start()
            .size_full()
            .px(px(28.0f))
            .py(px(10.0f))
            .bg(p.canvas)
            .overflow_y_scroll()
            .track_scroll(handles.settings_scroll)
            .child(std::move(inner_col)));
}

} // namespace cclash::ui
