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
using cclash::i18n::is_zh;
using cclash::i18n::tr;

Hsla latency_color(std::int32_t ms, const ui::UiPalette& p) noexcept {
    if (ms < 0) return p.danger;
    if (ms == 0) return p.muted;
    return ms < 100 ? p.success : (ms < 260 ? p.warn : p.danger);
}

std::string format_delay(std::int32_t ms) {
    if (ms < 0) return std::string{tr("超时")};
    return ms == 0 ? std::string{"--"} : (std::to_string(ms) + " ms");
}

std::string_view health_headline(const domain::ProfileHealthStatus& h) noexcept {
    if (is_zh() && !h.headline_zh.empty()) return h.headline_zh;
    if (!is_zh() && !h.headline_en.empty()) return h.headline_en;
    if (!h.headline_zh.empty()) return h.headline_zh;
    if (!h.headline_en.empty()) return h.headline_en;
    switch (h.kind) {
        case domain::ProfileHealthKind::Warning:    return tr("余量不足");
        case domain::ProfileHealthKind::Exhausted:  return tr("流量已用尽");
        case domain::ProfileHealthKind::Expired:    return tr("订阅已到期");
        case domain::ProfileHealthKind::UrlInvalid: return tr("订阅地址失效");
        case domain::ProfileHealthKind::Healthy:    return {};
    }
    return {};
}

void sync_monitors(AndroidHostActions* host, SubPage prev, SubPage next) {
    if (!host || !host->ui_action) return;
    if ((prev == SubPage::Connections) != (next == SubPage::Connections)) {
        host->ui_action("connections", next == SubPage::Connections ? 1 : 0);
    }
    if ((prev == SubPage::SystemIntegration) != (next == SubPage::SystemIntegration)) {
        host->ui_action("updates", next == SubPage::SystemIntegration ? 1 : 0);
    }
}

AnyElement make_flag(std::string_view code, const ui::UiPalette& p, float w = 16.0f, float h = 11.5f) {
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

AnyElement render_sparkline(
    const std::vector<ui::UiTrafficPoint>& history,
    std::string peak_label,
    const ui::UiPalette& p,
    bool flat_danger) {
    auto chart = canvas([history, peak_label = std::move(peak_label), p, flat_danger](PaintContext& paint) {
        const auto b = paint.bounds();
        if (b.size.width.value < 60.0f || b.size.height.value < 28.0f) return;
        const float l = b.left().value + 46.0f, r = b.right().value - 4.0f;
        const float t = b.top().value + 5.0f, bot = b.bottom().value - 5.0f;
        const float w = std::max(10.0f, r - l), h = std::max(10.0f, bot - t);

        paint.fill_rect({{px(l), px(t)}, {px(w), px(1.0f)}}, p.divider);
        paint.fill_rect({{px(l), px(t + h * 0.5f)}, {px(w), px(1.0f)}}, p.divider);
        paint.fill_rect({{px(l), px(bot)}, {px(w), px(1.0f)}}, p.divider);

        TextStyle ax{};
        ax.font.family = p.font_ui;
        ax.font_size = px(9.0f);
        ax.color = p.muted;
        if (!peak_label.empty()) {
            const auto sz = paint.measure_text(peak_label, ax);
            paint.draw_text({px(l - 6.0f - sz.width.value), px(t - sz.height.value * 0.4f)}, peak_label, ax);
        }
        const auto zsz = paint.measure_text("0", ax);
        paint.draw_text({px(l - 6.0f - zsz.width.value), px(bot - zsz.height.value * 0.5f)}, "0", ax);

        if (flat_danger || history.size() < 2) {
            const Hsla lc = flat_danger ? p.danger.with_alpha(0.75f) : p.muted.with_alpha(0.45f);
            std::vector<Point<Pixels>> flat{{px(l), px(bot - 1.0f)}, {px(r), px(bot - 1.0f)}};
            paint.stroke_polyline(flat, px(1.5f), lc);
            paint.fill_circle(flat.back(), px(3.0f), flat_danger ? p.danger : p.muted);
            return;
        }

        double max_v = 1.0;
        for (const auto& pt : history) max_v = std::max({max_v, pt.download_bps, pt.upload_bps});
        max_v *= 1.15;

        std::vector<Point<Pixels>> dl_pts, ul_pts;
        dl_pts.reserve(history.size());
        ul_pts.reserve(history.size());
        const float denom = static_cast<float>(history.size() - 1u);
        for (std::size_t i = 0; i < history.size(); ++i) {
            const float x = l + (static_cast<float>(i) / denom) * w;
            const float dn = std::clamp(static_cast<float>(history[i].download_bps / max_v), 0.0f, 1.0f);
            const float up = std::clamp(static_cast<float>(history[i].upload_bps / max_v), 0.0f, 1.0f);
            dl_pts.push_back({px(x), px(bot - dn * h)});
            ul_pts.push_back({px(x), px(bot - up * h)});
        }
        paint.fill_area_under_polyline(
            dl_pts, px(bot), p.accent.with_alpha(p.is_dark ? 0.18f : 0.13f), p.accent.with_alpha(0.01f));
        paint.stroke_polyline(ul_pts, px(1.3f), p.upload);
        paint.stroke_polyline(dl_pts, px(1.8f), p.accent);
        paint.fill_circle(dl_pts.back(), px(4.0f), p.card);
        paint.fill_circle(dl_pts.back(), px(2.6f), p.accent);
    });
    chart.w_full().h(px(72.0f)).flex_shrink_0();
    return into_any_element(std::move(chart));
}

AnyElement build_health_banner(const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto kind = vm.active_profile_health.kind;
    const bool is_warn = (kind == domain::ProfileHealthKind::Warning);
    const Hsla fg = is_warn ? p.warn : p.danger;
    const Hsla bg = is_warn ? p.warn_bg : p.danger_bg;
    const Hsla bd = is_warn ? p.warning_border : p.danger_border;

    std::string_view prefix = tr("余量不足");
    if (kind == domain::ProfileHealthKind::Exhausted) prefix = tr("流量已用尽");
    else if (kind == domain::ProfileHealthKind::Expired) prefix = tr("订阅已到期");
    else if (kind == domain::ProfileHealthKind::UrlInvalid) prefix = tr("订阅地址失效");

    const std::string title = vm.active_profile_name.empty()
                                  ? std::string{prefix}
                                  : (std::string{prefix} + " · " + vm.active_profile_name);
    const std::string_view hl = health_headline(vm.active_profile_health);
    const std::string sub = !hl.empty() ? std::string{hl} : vm.active_profile_quota_text;

    auto box = div().id("ov_health_banner").flex().flex_col().w_full().px(px(14.0f)).py(px(12.0f))
                   .gap(px(8.0f)).rounded(px(14.0f)).bg(bg).border_1().border_color(bd);
    auto top = div().flex().flex_row().items_center().gap(px(8.0f)).w_full();
    top.child(ui::render_icon(ui::UiIcon::AlertCircle, fg, 16.0f));
    auto txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    txt.child(text(title).size(px(13.0f)).weight(FontWeight::Bold).color(fg).ellipsis());
    if (!sub.empty()) txt.child(text(sub).size(px(11.0f)).color(p.text_secondary).ellipsis());
    top.child(std::move(txt));
    box.child(std::move(top));
    auto acts = div().flex().flex_row().flex_wrap().items_center().gap(px(8.0f)).w_full();
    if (vm.has_healthy_backup) {
        acts.child(ui_widgets::pill_button(
            "ov_alert_backup", 0, tr("切换备用"), p.accent, p.on_accent, p.accent,
            [cb = cbs.on_switch_healthy_backup]() { if (cb) cb(); }, std::nullopt, 30.0f));
    }
    acts.child(ui_widgets::pill_button(
        "ov_alert_url", 0, tr("更换地址"), p.card, p.accent, p.accent_border,
        [router = &ctx.router, open_p = ctx.open_prompt, id = vm.active_profile_id, url = vm.active_profile_url]() {
            if (!open_p) return;
            router->open_sheet(ProfileActionsSheet{id});
            open_p("profile_change_url", tr("更换地址"), tr("https://... · clash:// · Base64"), url);
            router->close_sheet();
        },
        std::nullopt, 30.0f));
    acts.child(ui_widgets::pill_button(
        "ov_alert_refresh", 0, tr("刷新"), p.card, p.text, p.card_border,
        [cb = cbs.on_refresh_active_profile]() { if (cb) cb(); }, ui::UiIcon::Refresh, 30.0f));
    box.child(std::move(acts));
    return into_any_element(std::move(box));
}

AnyElement build_group_card(
    const ui::UiGroupItem& g, std::size_t idx, bool is_quota_dead, const ui::UiPalette& p,
    std::function<void(std::string)> on_select_group, std::function<void(MainTab)> nav_tab) {
    auto card = div().id("ov_group_card", static_cast<std::uint64_t>(idx))
                    .flex().flex_col().flex_1().min_w_0().px(px(12.0f)).py(px(10.0f)).gap(px(6.0f))
                    .rounded(px(13.0f)).bg(p.card).border_1().border_color(p.card_border)
                    .on_click([name = g.name, on_grp = std::move(on_select_group), nav = std::move(nav_tab)](
                                  const ClickEvent&, Window&, App&) {
                        if (on_grp) on_grp(name);
                        if (nav) nav(MainTab::Nodes);
                    });
    auto top = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full();
    top.child(text(g.display_name.empty() ? g.name : g.display_name)
                  .size(px(12.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
    if (g.is_managed) top.child(ui_widgets::status_badge(tr("托管"), p.accent_soft, p.accent, p.accent_border));
    else if (g.is_auto) top.child(ui_widgets::status_badge(tr("自动"), p.subtle, p.text_secondary, p.card_border));
    card.child(std::move(top));

    auto mid = div().flex().flex_row().items_center().gap(px(6.0f)).w_full().min_w_0();
    mid.child(make_flag(g.now_region_code, p));
    mid.child(text(g.now_node.empty() ? std::string{"--"} : g.now_node)
                  .size(px(11.5f)).color(is_quota_dead ? p.muted : p.text_secondary).ellipsis());
    card.child(std::move(mid));

    auto bot = div().flex().flex_row().items_center().justify_between().w_full();
    bot.child(text(format_delay(g.now_delay_ms)).size(px(11.0f)).weight(FontWeight::SemiBold)
                  .color(is_quota_dead ? p.muted : latency_color(g.now_delay_ms, p)).no_wrap());
    bot.child(text(std::to_string(g.nodes.size()) + " " + std::string{tr("节点")})
                  .size(px(10.5f)).color(p.muted).no_wrap());
    card.child(std::move(bot));
    return into_any_element(std::move(card));
}

} // namespace

AnyElement render_overview_tab(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const bool is_quota_dead = vm.active_profile_health.is_quota_or_time_dead();

    auto nav_sub = [router = &ctx.router, host = &ctx.host, req = ctx.request_render](SubPage page) {
        const SubPage prev = router->current_subpage();
        router->push_subpage(page);
        sync_monitors(host, prev, router->current_subpage());
        if (req) req();
    };
    auto nav_tab = [router = &ctx.router, host = &ctx.host, req = ctx.request_render](MainTab tab) {
        const SubPage prev = router->current_subpage();
        router->select_tab(tab);
        sync_monitors(host, prev, SubPage::None);
        if (req) req();
    };
    const std::string_view st_lbl = is_quota_dead ? tr("不可用") : (vm.core_running ? tr("运行中") : tr("待机"));
    auto header = ui_widgets::tab_header(
        "cclash", p, ctx.safe_top,
        ui_widgets::status_badge(
            st_lbl, is_quota_dead ? p.danger_bg : (vm.core_running ? p.success_bg : p.subtle),
            is_quota_dead ? p.danger : (vm.core_running ? p.success : p.text_secondary),
            is_quota_dead ? p.danger_border : (vm.core_running ? p.success_border : p.card_border)),
        true);

    auto body = div().id("ov_scroll").flex().flex_col().flex_1().w_full().min_w_0().overflow_y_scroll()
                    .track_scroll(ctx.router.scroll_for(MobileRouter::route_key_for_tab(MainTab::Overview)))
                    .show_scrollbar(false).px(px(14.0f)).py(px(12.0f)).gap(px(12.0f));
    if (vm.active_profile_health.kind != domain::ProfileHealthKind::Healthy) {
        body.child(build_health_banner(vm, cbs, ctx));
    }

    // Live Traffic Card (tap -> SubPage::Stats)
    auto traffic_card = ui_widgets::card_box(p, 14.0f, 12.0f, 15.0f).id("ov_traffic_card");
    traffic_card.gap(px(8.0f))
        .on_click([nav_sub](const ClickEvent&, Window&, App&) { nav_sub(SubPage::Stats); });
    auto rate_row = div().flex().flex_row().items_center().justify_between().w_full().gap(px(8.0f));
    auto rates = div().flex().flex_row().items_baseline().gap(px(12.0f)).min_w_0();
    rates.child(text("↓ " + vm.download_speed).size(px(16.0f)).weight(FontWeight::Bold).color(is_quota_dead ? p.muted : p.accent).no_wrap());
    rates.child(text("↑ " + vm.upload_speed).size(px(13.0f)).weight(FontWeight::SemiBold).color(is_quota_dead ? p.muted : p.upload).no_wrap());
    rate_row.child(std::move(rates));
    auto hint = div().flex().flex_row().items_center().gap(px(3.0f)).flex_shrink_0();
    hint.child(text(tr("统计")).size(px(11.0f)).color(p.text_secondary).no_wrap());
    hint.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 13.0f));
    rate_row.child(std::move(hint));
    traffic_card.child(std::move(rate_row));
    traffic_card.child(render_sparkline(vm.traffic_history, vm.sparkline_peak_label, p, is_quota_dead));

    auto t_foot = div().flex().flex_row().items_center().justify_between().w_full().gap(px(8.0f));
    t_foot.child(text(std::string{tr("累计")} + " " + vm.total_traffic + " · " +
                      std::to_string(vm.active_connections_count) + " " + std::string{tr("连接")})
                     .size(px(11.0f)).color(p.text_secondary).ellipsis());
    const std::string ip_lbl = is_quota_dead ? std::string{tr("不可用")}
                                             : (vm.exit_ip_text.empty() ? std::string{tr("出口地址")} : vm.exit_ip_text);
    auto ip_pill = div().id("ov_exit_ip_pill").flex().flex_row().items_center().gap(px(5.0f))
                       .h(px(24.0f)).px(px(9.0f)).rounded(px(12.0f)).bg(p.subtle).border_1().border_color(p.card_border).flex_shrink_0()
                       .on_click([cb = cbs.on_refresh_exit_ip](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           if (cb) cb();
                       });
    ip_pill.child(text(ip_lbl).size(px(10.5f)).weight(FontWeight::Medium).color(p.text).ellipsis());
    ip_pill.child(ui::render_icon(ui::UiIcon::Refresh, p.text_secondary, 11.5f));
    t_foot.child(std::move(ip_pill));
    traffic_card.child(std::move(t_foot));
    body.child(into_any_element(std::move(traffic_card)));

    // Active Subscription Card (tap -> SubPage::Profiles)
    auto sub_card = ui_widgets::card_box(p, 14.0f, 12.0f, 15.0f).id("ov_profile_card");
    sub_card.gap(px(8.0f))
        .on_click([nav_sub](const ClickEvent&, Window&, App&) { nav_sub(SubPage::Profiles); });
    const bool has_sub = vm.has_profiles && !vm.active_profile_name.empty();
    const float qfrac = is_quota_dead ? 1.0f : std::clamp(vm.active_profile_quota_fraction, 0.0f, 1.0f);
    const bool q_warn = (vm.active_profile_health.kind == domain::ProfileHealthKind::Warning || qfrac >= 0.85f);
    auto sub_top = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
    auto sub_l = div().flex().flex_row().items_center().gap(px(8.0f)).flex_1().min_w_0();
    sub_l.child(ui::render_icon(ui::UiIcon::Profiles, p.accent, 16.0f));
    auto sub_txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    sub_txt.child(text(has_sub ? vm.active_profile_name : std::string{tr("尚未添加订阅")})
                      .size(px(13.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
    sub_txt.child(text(has_sub ? (vm.active_profile_expiry_text.empty() ? std::string{tr("当前订阅")} : vm.active_profile_expiry_text)
                               : std::string{tr("未配置")}).size(px(11.0f)).color(p.text_secondary).ellipsis());
    sub_l.child(std::move(sub_txt));
    sub_top.child(std::move(sub_l));
    auto sub_r = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
    sub_r.child(ui_widgets::status_badge(
        (has_sub && !vm.active_profile_quota_text.empty()) ? vm.active_profile_quota_text : std::string{tr("未配置")},
        is_quota_dead ? p.danger_bg : (q_warn ? p.warn_bg : p.subtle),
        is_quota_dead ? p.danger : (q_warn ? p.warn : p.text_secondary),
        is_quota_dead ? p.danger_border : (q_warn ? p.warning_border : p.card_border)));
    auto ref_btn = div().id("ov_sub_refresh").flex().items_center().justify_center()
                       .w(px(26.0f)).h(px(26.0f)).rounded(px(8.0f)).bg(p.subtle)
                       .on_click([cb = cbs.on_refresh_active_profile](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           if (cb) cb();
                       });
    ref_btn.child(ui::render_icon(ui::UiIcon::Refresh, p.text_secondary, 13.0f));
    sub_r.child(std::move(ref_btn));
    sub_top.child(std::move(sub_r));
    sub_card.child(std::move(sub_top));
    if (has_sub && vm.active_profile_quota_fraction >= 0.0f) {
        auto bar_bg = div().w_full().h(px(5.5f)).rounded(px(3.0f)).bg(is_quota_dead ? p.danger_bg : p.subtle).overflow_hidden();
        bar_bg.child(div().h_full().w(pct(qfrac * 100.0f)).rounded(px(3.0f)).bg(is_quota_dead ? p.danger : (q_warn ? p.warn : p.accent)));
        sub_card.child(std::move(bar_bg));
    }
    body.child(into_any_element(std::move(sub_card)));

    // Strategy Groups Grid (2-col)
    body.child(ui_widgets::section_title(tr("策略组"), p, std::to_string(vm.groups.size())));
    if (vm.groups.empty()) {
        auto act = ui_widgets::pill_button(
            "ov_empty_import", 0, tr("导入订阅"), p.accent, p.on_accent, p.accent,
            [nav_sub]() { nav_sub(SubPage::Profiles); }, ui::UiIcon::Plus, 34.0f);
        body.child(ui_widgets::empty_state_card(
            ui::UiIcon::Nodes, tr("尚未添加订阅"), tr("导入订阅链接、本地文件或已有 Clash 配置"), p, std::move(act)));
    } else {
        for (std::size_t i = 0; i < vm.groups.size(); i += 2u) {
            auto row = div().flex().flex_row().w_full().gap(px(10.0f));
            row.child(build_group_card(vm.groups[i], i, is_quota_dead, p, cbs.on_select_group, nav_tab));
            if (i + 1u < vm.groups.size()) {
                row.child(build_group_card(vm.groups[i + 1u], i + 1u, is_quota_dead, p, cbs.on_select_group, nav_tab));
            } else {
                row.child(div().flex_1().min_w_0());
            }
            body.child(std::move(row));
        }
    }

    // Fixed Bottom Thumb Dock: [Rule | Global | Direct] + Power FAB
    auto dock = div().flex().flex_row().items_center().justify_between().gap(px(10.0f)).w_full()
                    .px(px(14.0f)).py(px(10.0f)).bg(p.titlebar).border_t_1().border_color(p.divider).flex_shrink_0();
    const std::array<std::pair<domain::ProxyMode, std::string_view>, 3> modes{{
        {domain::ProxyMode::Rule, tr("规则", "Rule")}, {domain::ProxyMode::Global, tr("全局")}, {domain::ProxyMode::Direct, tr("直连")},
    }};
    auto mode_bar = div().flex().flex_row().items_center().flex_1().min_w_0().h(px(40.0f)).p(px(3.0f))
                        .gap(px(3.0f)).rounded(px(20.0f)).bg(p.subtle).border_1().border_color(p.card_border);
    for (std::size_t i = 0; i < modes.size(); ++i) {
        const bool act = (vm.proxy_mode == modes[i].first);
        auto seg = div().id("ov_mode_seg", static_cast<std::uint64_t>(i))
                       .flex().flex_1().items_center().justify_center().h_full().rounded(px(17.0f))
                       .bg(act ? p.card : hsla(0.0f, 0.0f, 0.0f, 0.0f))
                       .on_click([m = modes[i].first, cb = cbs.on_set_proxy_mode](const ClickEvent&, Window&, App&) { if (cb) cb(m); });
        if (act) seg.border_1().border_color(p.card_border);
        seg.child(text(modes[i].second).size(px(12.0f)).weight(act ? FontWeight::Bold : FontWeight::Medium).color(act ? p.text : p.text_secondary).no_wrap());
        mode_bar.child(std::move(seg));
    }
    dock.child(std::move(mode_bar));
    const Hsla fab_bg = vm.core_running ? p.success : p.accent;
    dock.child(ui_widgets::pill_button(
        "ov_power_fab", 0, vm.core_running ? tr("运行中") : tr("启动", "Start"), fab_bg, p.on_accent, fab_bg,
        [running = vm.core_running, toggle = cbs.on_toggle_vpn_core, start = cbs.on_start_core, stop = cbs.on_stop_core]() {
            if (toggle) toggle(); else if (running && stop) stop(); else if (!running && start) start();
        },
        ui::UiIcon::Power, 42.0f));

    auto page = div().flex().flex_col().size_full().overflow_hidden();
    page.child(std::move(header));
    page.child(std::move(body));
    page.child(std::move(dock));
    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
