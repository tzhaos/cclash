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

[[nodiscard]] Hsla check_color(ui::UiCheckStatus st, const ui::UiPalette& p) noexcept {
    switch (st) {
        case ui::UiCheckStatus::Ok:      return p.success;
        case ui::UiCheckStatus::Warning:    return p.warn;
        case ui::UiCheckStatus::Error:   return p.danger;
        case ui::UiCheckStatus::Running: return p.accent;
        case ui::UiCheckStatus::Pending: return p.muted;
    }
    return p.muted;
}

[[nodiscard]] AnyElement tiny_flag(std::string_view code, const ui::UiPalette& p) {
    const std::string_view svg = ui::flag_svg(code);
    if (svg.empty()) return into_any_element(div().w(px(0.0f)).h(px(0.0f)));
    auto box = div().flex().items_center().justify_center().w(px(18.0f)).h(px(13.0f))
                   .rounded(px(2.0f)).overflow_hidden().border_1().border_color(p.card_border).flex_shrink_0();
    box.child(svg_image(svg).w(px(18.0f)).h(px(13.0f)));
    return into_any_element(std::move(box));
}

void build_link_segment(
    Stateful<Div>& scroll, Div& dock,
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto& dg = vm.diag;
    const Hsla ov = check_color(dg.overall_status, p);

    auto sum = card_box(p, 14.0f, 12.0f, 14.0f);
    sum.gap(px(8.0f));
    auto top = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
    auto hl = div().flex().flex_row().items_center().gap(px(8.0f)).flex_1().min_w_0();
    hl.child(div().w(px(9.0f)).h(px(9.0f)).rounded(px(5.0f)).bg(ov).flex_shrink_0());
    const std::string headline = !dg.headline.empty()
        ? dg.headline
        : std::string{dg.running ? tr("检测中...") : tr("点击重新诊断检查全链路状态", "Tap Re-check to inspect full link")};
    hl.child(text(headline).size(px(13.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
    top.child(std::move(hl));
    if (dg.elapsed_ms > 0) top.child(status_badge(std::to_string(dg.elapsed_ms) + " ms", p.subtle, p.text_secondary, p.card_border));
    sum.child(std::move(top));

    if (!dg.repairs.empty()) {
        auto reps = div().flex().flex_row().flex_wrap().gap(px(6.0f)).w_full();
        for (std::size_t i = 0; i < dg.repairs.size(); ++i) {
            const auto& rb = dg.repairs[i];
            reps.child(pill_button(
                "diag_repair", static_cast<std::uint64_t>(i), rb.label,
                rb.primary ? p.accent : p.subtle, rb.primary ? p.on_accent : p.text,
                rb.primary ? p.accent : p.card_border,
                [rid = rb.id, cb = cbs.on_run_repair]() { if (cb) cb(rid); }, std::nullopt, 30.0f));
        }
        sum.child(std::move(reps));
    }
    scroll.child(std::move(sum));

    if (dg.groups.empty()) {
        scroll.child(empty_state_card(ui::UiIcon::Diagnostics, tr("链路诊断"),
                                      tr("点击重新诊断开始检测", "Tap Re-check to run diagnostics"), p));
    } else {
        std::uint64_t ck_idx = 0;
        for (std::size_t g = 0; g < dg.groups.size(); ++g) {
            const auto& grp = dg.groups[g];
            auto gc = card_box(p, 13.0f, 10.0f, 14.0f).id("diag_grp", static_cast<std::uint64_t>(g));
            gc.gap(px(4.0f));
            if (grp.is_error) gc.border_color(p.danger_border);

            auto gh = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full().pb(px(4.0f));
            gh.child(text(grp.title).size(px(13.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());
            if (!grp.summary.empty()) {
                gh.child(status_badge(grp.summary, grp.is_error ? p.danger_bg : p.subtle,
                                      grp.is_error ? p.danger : p.text_secondary, grp.is_error ? p.danger_border : p.card_border));
            }
            gc.child(std::move(gh));

            for (const auto& ck : grp.checks) {
                const Hsla cc = check_color(ck.status, p);
                auto row = div().id("diag_ck", ck_idx++).flex().flex_row().items_center()
                               .justify_between().gap(px(8.0f)).w_full().py(px(7.0f))
                               .border_t_1().border_color(p.divider);
                auto left = div().flex().flex_row().items_center().gap(px(8.0f)).flex_1().min_w_0();
                left.child(div().w(px(7.0f)).h(px(7.0f)).rounded(px(4.0f)).bg(cc).flex_shrink_0());
                auto txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
                txt.child(text(ck.label).size(px(12.5f)).weight(FontWeight::Medium).color(p.text).ellipsis());
                if (!ck.detail.empty()) {
                    auto det = text(ck.detail).size(px(11.0f)).color(p.text_secondary).ellipsis();
                    if (ck.detail_mono) std::move(det).font_family(p.font_mono);
                    txt.child(std::move(det));
                }
                left.child(std::move(txt));
                row.child(std::move(left));

                auto right = div().flex().flex_row().items_center().gap(px(5.0f)).flex_shrink_0();
                if (!ck.region_code.empty()) right.child(tiny_flag(ck.region_code, p));
                if (!ck.badge_text.empty()) right.child(status_badge(ck.badge_text, p.subtle, cc, p.card_border));
                row.child(std::move(right));
                gc.child(std::move(row));
            }
            scroll.child(std::move(gc));
        }
    }

    dock.flex_row().justify_end();
    dock.child(pill_button("diag_recheck_fab", 0, dg.running ? tr("检测中...") : tr("重新诊断"),
                           p.accent, p.on_accent, p.accent,
                           [cb = cbs.on_run_diagnostics]() { if (cb) cb(); }, ui::UiIcon::Refresh, 38.0f));
}

void build_websites_segment(
    Stateful<Div>& scroll, Div& dock,
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto& dg = vm.diag;

    const std::array<domain::WebsiteCategory, 7> cats{{
        domain::WebsiteCategory::All, domain::WebsiteCategory::Domestic,
        domain::WebsiteCategory::Ai, domain::WebsiteCategory::Dev,
        domain::WebsiteCategory::Media, domain::WebsiteCategory::Social,
        domain::WebsiteCategory::Academic,
    }};
    auto cat_bar = div().flex().flex_row().flex_wrap().gap(px(6.0f)).w_full();
    for (std::size_t i = 0; i < cats.size(); ++i) {
        cat_bar.child(chip_pill(
            "site_cat", static_cast<std::uint64_t>(i),
            domain::website_category_label(cats[i], i18n::is_zh()),
            dg.site_category == cats[i], p,
            [cat = cats[i], cb = cbs.on_diag_set_site_category]() { if (cb) cb(cat); }));
    }
    scroll.child(std::move(cat_bar));

    std::vector<const ui::UiWebsiteProbeCard*> filtered;
    std::uint32_t ok_cnt = 0, geo_cnt = 0, to_cnt = 0;
    std::uint64_t lat_sum = 0;
    for (const auto& s : dg.websites) {
        if (dg.site_category != domain::WebsiteCategory::All && s.category != dg.site_category) continue;
        if (!dg.site_search.empty() &&
            !domain::icontains(s.name, dg.site_search) && !domain::icontains(s.host, dg.site_search)) continue;
        filtered.push_back(&s);
        if (s.status == domain::WebsiteProbeStatus::Reachable) { ++ok_cnt; lat_sum += s.latency_ms; }
        else if (s.status == domain::WebsiteProbeStatus::GeoRestricted) { ++geo_cnt; }
        else if (s.status == domain::WebsiteProbeStatus::Timeout) { ++to_cnt; }
    }

    auto sbar = card_box(p, 12.0f, 8.0f, 12.0f);
    auto srow = div().flex().flex_row().flex_wrap().items_center().justify_between().gap(px(6.0f)).w_full();
    srow.child(status_badge(std::to_string(ok_cnt) + " " + std::string{tr("可达")}, p.success_bg, p.success, p.success_border));
    srow.child(status_badge(std::to_string(geo_cnt) + " " + std::string{tr("地区受限")}, p.warn_bg, p.warn, p.warning_border));
    srow.child(status_badge(std::to_string(to_cnt) + " " + std::string{tr("超时")}, p.danger_bg, p.danger, p.danger_border));
    const std::string avg_str = std::string{tr("平均")} + " " + (ok_cnt > 0 ? std::to_string(lat_sum / ok_cnt) + " ms" : "--");
    srow.child(text(avg_str).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.text_secondary));
    sbar.child(std::move(srow));
    scroll.child(std::move(sbar));

    if (filtered.empty()) {
        scroll.child(empty_state_card(ui::UiIcon::Globe, tr("未找到匹配的网站"), {}, p));
    } else {
        for (std::size_t i = 0; i < filtered.size(); i += 2) {
            auto pair = div().flex().flex_row().gap(px(8.0f)).w_full();
            for (std::size_t col = 0; col < 2; ++col) {
                if (i + col >= filtered.size()) { pair.child(div().flex_1().min_w_0()); continue; }
                const auto& site = *filtered[i + col];
                std::string st_txt = std::string{tr("点击测速")};
                Hsla st_fg = p.muted, st_bg = p.subtle, st_bd = p.card_border;
                if (site.status == domain::WebsiteProbeStatus::Reachable) {
                    st_txt = "HTTP " + std::to_string(site.http_status ? site.http_status : 200) +
                             " " + std::to_string(site.latency_ms) + " ms";
                    st_fg = p.success; st_bg = p.success_bg; st_bd = p.success_border;
                } else if (site.status == domain::WebsiteProbeStatus::GeoRestricted) {
                    st_txt = std::string{tr("地区受限")}; st_fg = p.warn; st_bg = p.warn_bg; st_bd = p.warning_border;
                } else if (site.status == domain::WebsiteProbeStatus::Timeout) {
                    st_txt = std::string{tr("超时")}; st_fg = p.danger; st_bg = p.danger_bg; st_bd = p.danger_border;
                } else if (site.status == domain::WebsiteProbeStatus::Probing) {
                    st_txt = std::string{tr("测速中...")}; st_fg = p.accent; st_bg = p.accent_soft; st_bd = p.accent_border;
                }

                auto sc = div().id("site_card", static_cast<std::uint64_t>(i + col))
                              .flex().flex_col().flex_1().min_w_0().gap(px(7.0f))
                              .px(px(11.0f)).py(px(10.0f)).rounded(px(13.0f))
                              .bg(p.card).border_1().border_color(p.card_border)
                              .on_click([sid = site.id, cb = cbs.on_diag_probe_single_website](const ClickEvent&, Window&, App&) {
                                  if (cb) cb(sid);
                              });
                auto sh = div().flex().flex_row().items_center().gap(px(8.0f)).min_w_0();
                sh.child(ui::site_brand_badge(site, p, 24.0f));
                auto nt = div().flex().flex_col().flex_1().min_w_0().gap(px(1.0f));
                nt.child(text(site.name).size(px(12.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
                nt.child(text(site.host).size(px(10.0f)).color(p.muted).ellipsis());
                sh.child(std::move(nt));
                sc.child(std::move(sh));
                sc.child(status_badge(st_txt, st_bg, st_fg, st_bd));
                pair.child(std::move(sc));
            }
            scroll.child(std::move(pair));
        }
    }

    dock.flex_row().items_center().justify_between();
    auto left = div().flex().flex_row().items_center().gap(px(6.0f)).min_w_0();
    left.child(pill_button(
        "site_search_btn", 0, dg.site_search.empty() ? tr("搜索...") : std::string_view{dg.site_search},
        dg.site_search.empty() ? p.subtle : p.accent_soft, dg.site_search.empty() ? p.text_secondary : p.accent,
        dg.site_search.empty() ? p.card_border : p.accent_border,
        [cur = dg.site_search, &ctx]() {
            if (ctx.open_prompt) ctx.open_prompt("site_search", tr("搜索网站或域名..."), "github / openai", cur);
        },
        ui::UiIcon::Search, 36.0f));
    if (!dg.site_search.empty()) {
        left.child(pill_button("site_search_clr", 1, {}, p.subtle, p.text_secondary, p.card_border,
                               [cb = cbs.on_diag_site_search_changed]() { if (cb) cb({}); }, ui::UiIcon::Close, 36.0f));
    }
    dock.child(std::move(left));
    dock.child(pill_button("site_probe_all_fab", 2, dg.websites_running ? tr("测速中...") : tr("全部测速"),
                           p.accent, p.on_accent, p.accent,
                           [cb = cbs.on_diag_probe_websites]() { if (cb) cb(); }, ui::UiIcon::Bolt, 38.0f));
}

void build_logs_segment(
    Stateful<Div>& scroll, Div& dock,
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const Hsla term_bg = hsla(222.0f, 0.30f, 0.09f, 1.0f);
    const Hsla term_bd = hsla(222.0f, 0.22f, 0.20f, 1.0f);
    const Hsla term_fg = hsla(214.0f, 0.25f, 0.90f, 1.0f);
    const Hsla term_ts = hsla(215.0f, 0.16f, 0.58f, 1.0f);

    std::vector<const ui::UiLogRow*> visible;
    for (const auto& row : vm.logs) {
        if (ctx.logs_filter >= 0 && static_cast<int>(row.level) != ctx.logs_filter) continue;
        if (!vm.logs_search.empty() &&
            !domain::icontains(row.payload, vm.logs_search) && !domain::icontains(row.timestamp, vm.logs_search)) continue;
        visible.push_back(&row);
    }
    const std::size_t start_idx = visible.size() > 200u ? (visible.size() - 200u) : 0u;

    auto console = div().flex().flex_col().w_full().px(px(10.0f)).py(px(10.0f)).gap(px(4.0f))
                       .rounded(px(12.0f)).bg(term_bg).border_1().border_color(term_bd);
    if (visible.empty()) {
        console.child(text(std::string{tr("暂无匹配日志", "No matching logs")})
                          .font_family(p.font_mono).size(px(11.0f)).color(term_ts));
    } else {
        for (std::size_t i = start_idx; i < visible.size(); ++i) {
            const auto& lg = *visible[i];
            Hsla lfg = p.accent;
            if (lg.level == domain::LogLevel::Warning) lfg = p.warn;
            else if (lg.level == domain::LogLevel::Error) lfg = p.danger;
            else if (lg.level == domain::LogLevel::Debug) lfg = term_ts;

            const std::string lvl_lbl{domain::log_level_label(lg.level)};
            std::string full_line = "[" + lg.timestamp + "] [" + lvl_lbl + "] " + lg.payload;

            auto line = div().id("log_row", static_cast<std::uint64_t>(i))
                            .flex().flex_row().items_start().gap(px(6.0f)).w_full().py(px(3.0f))
                            .on_click([cp = std::move(full_line), &ctx](const ClickEvent&, Window&, App&) {
                                if (ctx.host.copy_to_clipboard) ctx.host.copy_to_clipboard(cp);
                                if (ctx.host.show_toast) ctx.host.show_toast(tr("已复制日志", "Log copied"));
                            });
            line.child(text(lg.timestamp).font_family(p.font_mono).size(px(10.0f)).color(term_ts).no_wrap());
            line.child(text(lvl_lbl).font_family(p.font_mono).size(px(10.0f)).weight(FontWeight::Bold).color(lfg).no_wrap());
            auto body = div().flex_1().min_w_0();
            body.child(text(lg.payload).font_family(p.font_mono).size(px(10.5f)).color(term_fg));
            line.child(std::move(body));
            console.child(std::move(line));
        }
    }
    scroll.child(std::move(console));

    dock.flex_col().gap(px(6.0f));
    auto flt_row = div().flex().flex_row().items_center().gap(px(5.0f)).w_full();
    struct LvlOpt { int fval; std::optional<domain::LogLevel> lv; std::string_view lbl; };
    const std::array<LvlOpt, 4> opts{{
        {-1, std::nullopt, tr("全部")}, {1, domain::LogLevel::Info, tr("信息")},
        {2, domain::LogLevel::Warning, tr("警告")}, {3, domain::LogLevel::Error, tr("错误")},
    }};
    for (std::size_t i = 0; i < opts.size(); ++i) {
        flt_row.child(chip_pill(
            "log_lvl", static_cast<std::uint64_t>(i), opts[i].lbl, ctx.logs_filter == opts[i].fval, p,
            [fv = opts[i].fval, lv = opts[i].lv, cb = cbs.on_set_log_filter, &ctx]() {
                ctx.logs_filter = fv;
                if (cb) cb(lv);
                if (ctx.request_render) ctx.request_render();
            }));
    }
    dock.child(std::move(flt_row));

    auto act_row = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full();
    auto act_l = div().flex().flex_row().items_center().gap(px(6.0f));
    act_l.child(pill_button(
        "log_pause_btn", 0, ctx.logs_paused ? tr("继续") : tr("暂停"),
        ctx.logs_paused ? p.warn_bg : p.subtle, ctx.logs_paused ? p.warn : p.text,
        ctx.logs_paused ? p.warning_border : p.card_border,
        [cb = cbs.on_toggle_logs_paused, &ctx]() {
            ctx.logs_paused = !ctx.logs_paused;
            if (cb) cb(ctx.logs_paused);
            if (ctx.request_render) ctx.request_render();
        },
        ctx.logs_paused ? ui::UiIcon::Play : ui::UiIcon::Pause, 32.0f));
    act_l.child(pill_button(
        "log_search_btn", 1, vm.logs_search.empty() ? tr("搜索...") : std::string_view{vm.logs_search},
        vm.logs_search.empty() ? p.subtle : p.accent_soft, vm.logs_search.empty() ? p.text_secondary : p.accent,
        vm.logs_search.empty() ? p.card_border : p.accent_border,
        [cur = vm.logs_search, &ctx]() {
            if (ctx.open_prompt) ctx.open_prompt("log_search", tr("搜索日志..."), tr("搜索日志..."), cur);
        },
        ui::UiIcon::Search, 32.0f));
    act_row.child(std::move(act_l));
    act_row.child(pill_button("log_clear_btn", 2, tr("清空"), p.danger_bg, p.danger, p.danger_border,
                              [cb = cbs.on_clear_logs]() { if (cb) cb(); }, ui::UiIcon::Trash, 32.0f));
    dock.child(std::move(act_row));
}

} // namespace

AnyElement render_diagnostics_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const int seg = std::clamp(ctx.active_diag_segment, 0, 2);
    auto page = div().flex().flex_col().flex_1().w_full().min_h(px(0.0f)).bg(p.canvas).overflow_hidden();

    std::string status_str = seg == 0
        ? std::string{vm.diag.running ? tr("检测中...") : (vm.diag.overall_status == ui::UiCheckStatus::Ok ? tr("正常") : tr("异常"))}
        : (seg == 1 ? (vm.diag.websites_running ? std::string{tr("测速中...")} : std::to_string(vm.diag.websites.size()))
                    : std::to_string(vm.logs.size()));
    page.child(subpage_header(
        tr("诊断与日志", "Diagnostics & Logs"), p, ctx.safe_top, [&ctx]() { ctx.navigate_back(); },
        status_badge(status_str, p.subtle, p.text_secondary, p.card_border)));

    auto seg_bar = div().flex().flex_row().items_center().gap(px(4.0f)).w_full()
                       .px(px(14.0f)).py(px(8.0f)).bg(p.titlebar).border_b_1().border_color(p.divider).flex_shrink_0();
    const std::array<std::string_view, 3> seg_labels{tr("链路诊断"), tr("网站测速"), tr("实时日志")};
    auto seg_pill = div().flex().flex_row().items_center().gap(px(4.0f)).w_full().p(px(3.0f)).rounded(px(11.0f)).bg(p.subtle);
    for (int i = 0; i < 3; ++i) {
        const bool active = (seg == i);
        auto btn = div().id("diag_seg", static_cast<std::uint64_t>(i))
                       .flex().flex_1().items_center().justify_center().h(px(30.0f)).rounded(px(8.0f))
                       .bg(active ? p.card : hsla(0.0f, 0.0f, 0.0f, 0.0f))
                       .on_click([i, cb = cbs.on_diag_set_tab, &ctx](const ClickEvent&, Window&, App&) {
                           ctx.active_diag_segment = i;
                           if (cb && i < 2) cb(i == 1 ? domain::DiagnosticsTab::Websites : domain::DiagnosticsTab::Link);
                           ctx.router.reset_active_scroll();
                           if (ctx.request_render) ctx.request_render();
                       });
        if (active) btn.border_1().border_color(p.card_border);
        btn.child(text(std::string{seg_labels[static_cast<std::size_t>(i)]}).size(px(12.0f))
                      .weight(active ? FontWeight::Bold : FontWeight::Medium).color(active ? p.accent : p.text_secondary));
        seg_pill.child(std::move(btn));
    }
    seg_bar.child(std::move(seg_pill));
    page.child(std::move(seg_bar));

    auto scroll = div().id("diag_scroll").flex().flex_col().flex_1().w_full().min_h(px(0.0f))
                      .overflow_y_scroll().track_scroll(ctx.router.active_scroll()).show_scrollbar(false)
                      .px(px(14.0f)).pt(px(12.0f)).pb(px(16.0f)).gap(px(10.0f));
    auto dock = div().flex().gap(px(8.0f)).w_full()
                    .px(px(12.0f)).pt(px(8.0f)).pb(px(std::max(10.0f, ctx.safe_bottom + 6.0f)))
                    .bg(p.sidebar).border_t_1().border_color(p.divider).flex_shrink_0();

    if (seg == 0) build_link_segment(scroll, dock, vm, cbs, ctx);
    else if (seg == 1) build_websites_segment(scroll, dock, vm, cbs, ctx);
    else build_logs_segment(scroll, dock, vm, cbs, ctx);

    page.child(std::move(scroll));
    page.child(std::move(dock));
    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
