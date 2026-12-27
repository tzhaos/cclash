#include "cclash/ui/i18n.hpp"
#include "cclash/ui/workbench_vm.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

import cgui.kit;

#include "ui_internal.hpp"

namespace cclash::ui {

namespace {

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
// 7. Diagnostics View (CCL-06)
// ============================================================================

cgui::AnyElement render_diagnostics_view(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window&,
    cgui::App&) {
    using namespace cgui;
    using namespace cgui::kit;

    const auto& dg = vm.diag;
    const Hsla overall_col = status_color(dg.overall_status, p);
    Hsla hero_border = p.card_b;
    if (dg.overall_status == UiCheckStatus::Warn) hero_border = p.warn_b;
    else if (dg.overall_status == UiCheckStatus::Error) hero_border = p.danger_b;
    else if (dg.overall_status == UiCheckStatus::Ok) hero_border = p.ok_b;

    auto repair_btns = div().flex().flex_row().items_center().gap(px(10.0f));
    for (std::size_t i = 0; i < dg.repairs.size(); ++i) {
        const auto& rb = dg.repairs[i];
        repair_btns.child(
            div()
                .id(ElementId::indexed("diag-repair", i))
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(16.0f))
                .rounded(px(8.0f))
                .bg(rb.primary ? p.accent : p.subtle)
                .when(!rb.primary, [&](auto& d) { d.border_1().border_color(p.card_b); })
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
    repair_btns.child(
        div()
            .id("diag-recheck")
            .flex()
            .flex_row()
            .items_center()
            .justify_center()
            .gap(px(6.0f))
            .h(px(32.0f))
            .px(px(12.0f))
            .rounded(px(8.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_b)
            .cursor_pointer()
            .hover([hv = p.subtle](auto& s) { s.bg(hv); })
            .on_click([cb = cbs.on_run_diagnostics](const ClickEvent&, Window&, App&) {
                if (cb) cb();
            })
            .child(cicon(CIcon::Refresh, p.sec, 14.0f))
            .child(text(tr("重新检测")).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap()));

    auto hops_row = div().flex().flex_row().items_center().w_full().gap(px(8.0f));
    for (std::size_t i = 0; i < dg.hops.size(); ++i) {
        const auto& h = dg.hops[i];
        const bool is_err = (h.status == UiCheckStatus::Error);
        const bool is_warn = (h.status == UiCheckStatus::Warn);
        const Hsla bg = is_err ? p.danger_bg : (is_warn ? p.warn_bg : p.ok_bg);
        const Hsla bd = is_err ? p.danger_b : (is_warn ? p.warn_b : p.ok_b);
        const Hsla fg = is_err ? p.danger : (is_warn ? p.warn : p.ok);

        if (i > 0) {
            hops_row.child(
                div()
                    .flex()
                    .items_center()
                    .justify_center()
                    .w(px(32.0f))
                    .flex_shrink_0()
                    .child(svg_icon_doc(cicon_svg(CIcon::ArrowRightLong))
                               .w(px(30.0f))
                               .h(px(14.0f))
                               .text_color(fg)));
        }
        hops_row.child(
            div()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .flex_1()
                .min_w(px(0.0f))
                .h(px(38.0f))
                .px(px(12.0f))
                .rounded(px(9.0f))
                .bg(bg)
                .border_1()
                .border_color(bd)
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(8.0f))
                           .child(cicon(is_err ? CIcon::AlertCircle : CIcon::CheckCircle, fg, 15.0f))
                           .child(text(h.title).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.text).no_wrap()))
                .child(text(h.summary)
                           .size(px(11.5f))
                           .weight(FontWeight::SemiBold)
                           .color(fg)
                           .no_wrap()));
    }

    auto hero_card =
        div()
            .relative()
            .flex()
            .flex_col()
            .w_full()
            .p(px(16.0f))
            .gap(px(14.0f))
            .flex_shrink_0()
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(hero_border)
            .child(div()
                       .absolute()
                       .left_0()
                       .top(px(14.0f))
                       .w(px(3.0f))
                       .h(px(40.0f))
                       .rounded(px(1.5f))
                       .bg(overall_col))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .gap(px(12.0f))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(10.0f))
                                  .min_w(px(0.0f))
                                  .child(div()
                                             .flex()
                                             .items_center()
                                             .justify_center()
                                             .w(px(20.0f))
                                             .h(px(20.0f))
                                             .flex_shrink_0()
                                             .rounded_full()
                                             .bg(overall_col.with_alpha(0.20f))
                                             .child(div().w(px(9.0f)).h(px(9.0f)).rounded_full().bg(overall_col)))
                                  .child(text(dg.headline).size(px(14.5f)).weight(FontWeight::Bold).color(p.text).ellipsis())
                                  .child(text(std::to_string(dg.elapsed_ms) + " ms")
                                             .size(px(11.5f))
                                             .color(p.muted)
                                             .no_wrap()))
                       .child(std::move(repair_btns)))
            .child(div().h(px(1.0f)).w_full().bg(p.div))
            .child(std::move(hops_row));

    auto page = div()
                    .id("view-diagnostics")
                    .flex()
                    .flex_col()
                    .size_full()
                    .px(px(24.0f))
                    .py(px(14.0f))
                    .gap(px(12.0f))
                    .bg(p.canvas)
                    .overflow_y_scroll()
                    .track_scroll(handles.diag_scroll)
                    .child(std::move(hero_card));

    const std::size_t diag_cols = (rl.content_w >= 1160.0f) ? rl.columns(360.0f, 12.0f, 1, 3) : 1u;
    const float diag_lbl_w = (diag_cols > 1u) ? 88.0f : 144.0f;
    std::vector<AnyElement> diag_cards;
    diag_cards.reserve(dg.groups.size());

    for (const auto& grp : dg.groups) {
        auto gcard = div()
                         .id(ElementId::from_string("diag-grp-" + grp.title))
                         .animate_bounds()
                         .flex()
                         .flex_col()
                         .w_full()
                         .flex_shrink_0()
                         .rounded(px(12.0f))
                         .bg(p.card)
                         .border_1()
                         .border_color(grp.is_error ? p.danger_b : p.card_b)
                         .overflow_hidden()
                         .child(div()
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .justify_between()
                                    .w_full()
                                    .h(px(36.0f))
                                    .px(px(16.0f))
                                    .child(text(grp.title).size(px(12.5f)).weight(FontWeight::Bold).color(p.text).no_wrap())
                                    .child(status_pill(
                                        grp.summary,
                                        grp.is_error ? p.danger_bg : p.ok_bg,
                                        grp.is_error ? p.danger : p.ok,
                                        grp.is_error ? p.danger_b : p.ok_b,
                                        p, false, 20.0f, 8.0f, 10.0f, 10.5f)));

        for (const auto& ck : grp.checks) {
            const bool is_err = (ck.status == UiCheckStatus::Error);
            const bool is_warn = (ck.status == UiCheckStatus::Warn);
            const Hsla b_bg = is_err ? p.danger_bg : (is_warn ? p.warn_bg : p.ok_bg);
            const Hsla b_fg = is_err ? p.danger : (is_warn ? p.warn : p.ok);
            const Hsla b_bd = is_err ? p.danger_b : (is_warn ? p.warn_b : p.ok_b);
            const bool b_mono = ck.badge_text.ends_with("ms");

            auto mid = div().flex().flex_row().items_center().flex_1().min_w(px(0.0f)).gap(px(8.0f));
            if (!ck.region_code.empty()) {
                mid.child(region_badge(ck.region_code, p, false))
                    .child(text(ck.detail).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.text).ellipsis());
            } else {
                mid.child(text(ck.detail).size(px(12.0f)).color(p.text).ellipsis());
            }

            gcard.child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .w_full()
                    .h(px(36.0f))
                    .px(px(16.0f))
                    .bg(is_err ? p.danger_bg : transparent_black())
                    .border_t_1()
                    .border_color(p.div)
                    .child(div().w(px(diag_lbl_w)).flex_shrink_0().child(
                        text(ck.label).size(px(12.0f)).weight(FontWeight::Medium).color(p.sec).no_wrap()))
                    .child(std::move(mid))
                    .child(status_pill(ck.badge_text, b_bg, b_fg, b_bd, p, b_mono, 22.0f, 8.0f, 6.0f, 11.0f)));
        }
        diag_cards.push_back(into_any_element(std::move(gcard)));
    }

    if (diag_cols > 1u) {
        page.child(responsive_grid(diag_cols, px(12.0f), std::move(diag_cards)).flex_shrink_0());
    } else {
        for (auto& dc : diag_cards) {
            page.child(std::move(dc));
        }
    }

    return into_any_element(std::move(page));
}

// ============================================================================
// 8. Lean 11-Section Settings View (CCL-07, CCL-18, CCL-15)
//    - Outer 15px Bold section headings on p.canvas above elevated cards
//    - 12.5px Regular row labels
//    - Exact 11 sections: 外观 · 常规 · 系统代理 · 端口 · 传输 · TUN · 订阅 · 路由 · 同步 · 更新 · 内核
//    - Matching 11-Key Piano-Key Outline Navigator
// ============================================================================

cgui::AnyElement render_settings_view(
    const WorkbenchVm& vm,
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
    const Theme& t = cgui::kit::theme(app);

    const float col_w = std::clamp(rl.content_w - 196.0f, 460.0f, 560.0f);
    constexpr float kSecHeadingH = 26.0f;
    constexpr float kSecHeadingGap = 8.0f;
    constexpr float kRowH = 40.0f;
    constexpr float kSecGap = 16.0f;

    auto setting_row = [&](std::string_view label, AnyElement right_ctrl, bool show_div) {
        auto r = div()
                     .flex()
                     .flex_row()
                     .items_center()
                     .justify_between()
                     .w_full()
                     .h(px(kRowH))
                     .px(px(16.0f))
                     .gap(px(12.0f));
        if (show_div) {
            r.border_t_1().border_color(p.div);
        }
        r.child(text(label).size(px(12.5f)).weight(FontWeight::Normal).color(p.text).no_wrap())
            .child(std::move(right_ctrl));
        return r;
    };

    auto small_btn = [&](std::string_view id, std::string_view label, bool accent, std::function<void()> fn) {
        return div()
            .id(id)
            .flex()
            .items_center()
            .justify_center()
            .min_w(px(68.0f))
            .h(px(26.0f))
            .px(px(12.0f))
            .flex_shrink_0()
            .rounded(px(6.0f))
            .bg(accent ? p.accent_soft : p.subtle)
            .border_1()
            .border_color(accent ? p.accent_b : p.card_b)
            .cursor_pointer()
            .hover([hv = accent ? p.accent_soft : p.nav_active](auto& s) { s.bg(hv); })
            .on_click([fn = std::move(fn)](const ClickEvent&, Window&, App&) {
                if (fn) fn();
            })
            .child(text(label)
                       .size(px(11.5f))
                       .weight(accent ? FontWeight::SemiBold : FontWeight::Medium)
                       .color(accent ? p.accent : p.text)
                       .no_wrap());
    };

    auto make_section = [&](std::string_view title, std::vector<std::pair<std::string_view, AnyElement>> rows) {
        auto card = div()
                        .flex()
                        .flex_col()
                        .w_full()
                        .flex_shrink_0()
                        .rounded(px(11.0f))
                        .bg(p.card)
                        .border_1()
                        .border_color(p.card_b);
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
                       .px(px(0.0f))
                       .child(text(title).size(px(15.0f)).weight(FontWeight::Bold).color(p.text).no_wrap()))
            .child(std::move(card));
    };

    // Theme presets & language options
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

    const std::array<std::string_view, 3> appear_opts{tr("跟随系统"), tr("浅色"), tr("深色")};
    const std::vector<std::string> lang_opts{std::string{"简体中文"}, std::string{"English"}, std::string{tr("跟随系统")}};
    const std::size_t lang_idx = language_to_dropdown_idx(st.language);

    // 1) 外观 (4 rows — uniform 186px right-control column width across Settings)
    const float std_ctrl_w = is_zh() ? 186.0f : 198.0f;
    const float std_seg3_item_w = (std_ctrl_w - 6.0f) / 3.0f;
    std::vector<std::pair<std::string_view, AnyElement>> rows_appear;
    rows_appear.emplace_back(
        tr("外观模式"),
        cclash_segmented(window, "set-appear-mode", appear_opts, static_cast<std::size_t>(st.appearance_mode), p, 26.0f, std_seg3_item_w,
                         [cb = cbs.on_select_appearance_mode](std::size_t idx) {
                             if (cb) cb(static_cast<domain::AppearanceMode>(idx));
                         }));
    rows_appear.emplace_back(
        tr("主题配色"),
        into_any_element(
            div()
                .w(px(std_ctrl_w))
                .child(Select{"set-theme-preset", preset_names, preset_idx}
                           .small()
                           .h(px(26.0f))
                           .on_select([preset_names, cb = cbs.on_select_theme_preset](
                                          std::size_t idx, Window&, App& a) {
                               if (idx < preset_names.size()) {
                                   cgui::kit::set_theme_by_name(a, preset_names[idx]);
                                   if (cb) cb(preset_names[idx]);
                               }
                           }))));
    rows_appear.emplace_back(
        tr("界面语言"),
        into_any_element(
            div()
                .w(px(std_ctrl_w))
                .child(Select{"set-lang", lang_opts, lang_idx}
                           .small()
                           .h(px(26.0f))
                           .on_select([cb = cbs.on_select_language](std::size_t idx, Window&, App&) {
                               if (cb) cb(dropdown_idx_to_language(idx));
                           }))));
    rows_appear.emplace_back(
        tr("中文术语"),
        cclash_toggle(window, "set-localize-terms", st.localize_terms, p, p.accent, cbs.on_set_localize_terms));
    auto sec_1 = make_section(tr("外观"), std::move(rows_appear));

    // 2) 常规 (5 rows)
    std::vector<std::pair<std::string_view, AnyElement>> rows_general;
    rows_general.emplace_back(
        tr("开机自启"),
        cclash_toggle(window, "set-autostart", st.auto_start, p, p.accent, cbs.on_set_auto_start));
    rows_general.emplace_back(
        tr("静默启动"),
        cclash_toggle(window, "set-silent-start", st.silent_start, p, p.accent, cbs.on_set_silent_start));
    rows_general.emplace_back(
        tr("关闭到托盘"),
        cclash_toggle(window, "set-tray", st.close_to_tray, p, p.accent, cbs.on_set_close_to_tray));
    rows_general.emplace_back(
        tr("订阅链接关联"),
        into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(10.0f))
                .child(text("clash://").size(px(11.0f)).color(p.muted).no_wrap())
                .child(cclash_toggle(window, "set-scheme", st.register_clash_scheme, p, p.accent, cbs.on_set_register_clash_scheme))));
    rows_general.emplace_back(
        tr("初始化引导", "Setup Guide"),
        into_any_element(small_btn("set-reopen-oobe", tr("重新打开"), false, cbs.on_reopen_onboarding)));
    auto sec_2 = make_section(tr("常规"), std::move(rows_general));

    // 3) 系统代理 (3 rows)
    std::vector<std::pair<std::string_view, AnyElement>> rows_sysproxy;
    rows_sysproxy.emplace_back(
        tr("代理守护"),
        cclash_toggle(window, "set-proxy-guard", st.system_proxy_guard, p, p.accent, cbs.on_set_system_proxy_guard));
    rows_sysproxy.emplace_back(
        tr("绕过地址"),
        into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(10.0f))
                .child(text("127.* · 10.* · 192.168.*")
                           .size(px(11.0f))
                           .color(p.muted)
                           .no_wrap())
                .child(small_btn("set-proxy-bypass", tr("编辑"), false,
                                 [bypass = st.system_proxy_bypass, cb = cbs.on_open_modal]() {
                                     if (cb) {
                                         UiModalState ms;
                                         ms.kind = UiModalKind::EditProxyBypass;
                                         ms.primary_value = bypass;
                                         cb(std::move(ms));
                                     }
                                 }))));
    rows_sysproxy.emplace_back(
        tr("UWP 回环豁免"),
        into_any_element(small_btn("set-uwp-loopback", tr("解除隔离", "Exempt"), false, cbs.on_uwp_loopback_exempt)));
    auto sec_3 = make_section(tr("系统代理"), std::move(rows_sysproxy));

    // 4) 端口 (4 rows)
    std::vector<std::pair<std::string_view, AnyElement>> rows_port;
    rows_port.emplace_back(
        tr("混合端口"),
        fluent_number_box(
            window, app, "set-port", handles.settings_port, st.mixed_port, p, 92.0f, 26.0f,
            cbs.on_set_mixed_port, &handles.last_synced_port));
    rows_port.emplace_back(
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
                               window, app, "set-socks-port", handles.settings_socks_port, st.socks_port, p, 92.0f, 26.0f,
                               cbs.on_set_socks_port, &handles.last_synced_socks_port)))
                .child(cclash_toggle(window, "set-socks-en", st.socks_port_enabled, p, p.accent,
                                     cbs.on_set_socks_port_enabled))));
    rows_port.emplace_back(
        tr("HTTP 端口"),
        into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(10.0f))
                .child(div()
                           .opacity(st.http_port_enabled ? 1.0f : 0.52f)
                           .child(fluent_number_box(
                               window, app, "set-http-port", handles.settings_http_port, st.http_port, p, 92.0f, 26.0f,
                               cbs.on_set_http_port, &handles.last_synced_http_port)))
                .child(cclash_toggle(window, "set-http-en", st.http_port_enabled, p, p.accent,
                                     cbs.on_set_http_port_enabled))));
    rows_port.emplace_back(
        tr("局域网共享"),
        cclash_toggle(window, "set-lan", st.allow_lan, p, p.accent, cbs.on_set_allow_lan));
    auto sec_4 = make_section(tr("端口"), std::move(rows_port));

    // 5) 传输 (5 rows)
    const std::array<std::string_view, 3> find_proc_opts{tr("智能"), tr("始终"), tr("关闭", "Off")};
    const std::vector<std::string> fp_opts{"chrome", "firefox", "safari", "ios", "edge", "random", "none"};
    std::size_t fp_idx = 0u;
    for (std::size_t i = 0; i < fp_opts.size(); ++i) {
        if (fp_opts[i] == st.global_client_fingerprint) {
            fp_idx = i;
            break;
        }
    }
    const float url_box_w = std::clamp(col_w - 220.0f, 190.0f, 256.0f);

    std::vector<std::pair<std::string_view, AnyElement>> rows_transport;
    rows_transport.emplace_back(
        tr("IPv6"),
        cclash_toggle(window, "set-ipv6", st.ipv6_enabled, p, p.accent, cbs.on_set_ipv6_enabled));
    rows_transport.emplace_back(
        tr("TCP 并发"),
        cclash_toggle(window, "set-tcp-conc", st.tcp_concurrent, p, p.accent, cbs.on_set_tcp_concurrent));
    rows_transport.emplace_back(
        tr("域名嗅探"),
        cclash_toggle(window, "set-sniffer", st.sniffer_enabled, p, p.accent, cbs.on_set_sniffer_enabled));
    rows_transport.emplace_back(
        tr("进程匹配"),
        cclash_segmented(window, "set-find-proc", find_proc_opts, static_cast<std::size_t>(st.find_process_mode), p, 26.0f, std_seg3_item_w,
                         [cb = cbs.on_set_find_process_mode](std::size_t idx) {
                             if (cb) cb(static_cast<domain::FindProcessMode>(idx));
                         }));
    rows_transport.emplace_back(
        tr("TLS 指纹"),
        into_any_element(
            div()
                .w(px(std_ctrl_w))
                .child(Select{"set-tls-fp", fp_opts, fp_idx}
                           .small()
                           .h(px(26.0f))
                           .on_select([fp_opts, cb = cbs.on_set_client_fingerprint](
                                          std::size_t idx, Window&, App&) {
                               if (idx < fp_opts.size() && cb) cb(fp_opts[idx]);
                           }))));
    auto sec_5 = make_section(tr("传输"), std::move(rows_transport));

    // 6) TUN (5 rows)
    const std::array<std::string_view, 3> stack_opts{"Mixed", "System", "gVisor"};
    const std::array<std::string_view, 3> scope_opts{tr("全部"), tr("白名单"), tr("黑名单")};

    std::vector<std::pair<std::string_view, AnyElement>> rows_tun;
    rows_tun.emplace_back(
        tr("网络栈"),
        cclash_segmented(window, "set-tun-stack", stack_opts, static_cast<std::size_t>(st.tun_stack), p, 26.0f, std_seg3_item_w,
                         [cb = cbs.on_set_tun_stack](std::size_t idx) {
                             if (cb) cb(static_cast<domain::TunStack>(idx));
                         }));
    rows_tun.emplace_back(
        tr("作用范围"),
        into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(8.0f))
                .child(cclash_segmented(window, "set-tun-scope", scope_opts, static_cast<std::size_t>(st.tun_scope_mode), p, 24.0f, 54.0f,
                                        [cb = cbs.on_set_tun_scope_mode](std::size_t idx) {
                                            if (cb) cb(static_cast<domain::TunScopeMode>(idx));
                                        }))
                .child(small_btn("set-tun-scope-list", tr("管理"), st.tun_scope_mode != domain::TunScopeMode::Global,
                                 [cb = cbs.on_open_tun_scope_modal, open_m = cbs.on_open_modal]() {
                                     if (cb) cb();
                                     else if (open_m) open_m(UiModalState{UiModalKind::EditTunScope});
                                 }))));
    rows_tun.emplace_back(
        tr("严格路由"),
        cclash_toggle(window, "set-tun-strict", st.tun_strict_route, p, p.accent, cbs.on_set_tun_strict_route));
    rows_tun.emplace_back(
        tr("网卡 MTU", "Network MTU"),
        fluent_u32_number_box(
            window, app, "set-tun-mtu", handles.settings_mtu, static_cast<std::uint32_t>(st.tun_mtu),
            1280u, 9000u, 100u, p, 92.0f, 26.0f,
            [cb = cbs.on_set_tun_mtu](std::uint32_t v) {
                if (cb) cb(static_cast<std::uint16_t>(v));
            },
            &handles.last_synced_mtu));
    rows_tun.emplace_back(
        tr("后台服务"),
        into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(10.0f))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(6.0f))
                           .child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(st.service_installed ? p.ok : p.muted))
                           .child(text(st.service_installed ? tr("已安装") : tr("未安装"))
                                      .size(px(12.0f))
                                      .weight(FontWeight::Normal)
                                      .color(st.service_installed ? p.text : p.muted)
                                      .no_wrap()))
                .child(small_btn("set-svc-btn",
                                 st.service_installed ? tr("卸载") : tr("安装"),
                                 !st.service_installed,
                                 [inst = st.service_installed, cb = cbs.on_toggle_service_mode]() {
                                     if (cb) cb(!inst);
                                 }))));
    auto sec_6 = make_section(tr("TUN"), std::move(rows_tun));

    // 7) 订阅 (2 rows)
    std::vector<std::pair<std::string_view, AnyElement>> rows_sub;
    rows_sub.emplace_back(
        tr("定时刷新"),
        hourly_schedule_control(
            window, app, "set-sub-sched", handles.settings_sub_hours,
            st.subscription_update_interval_hours, st.auto_update_subscriptions, p,
            cbs.on_set_subscription_update_interval, cbs.on_set_auto_update_subscriptions,
            &handles.last_synced_sub_hours));
    rows_sub.emplace_back(
        tr("用尽自动切备用"),
        cclash_toggle(window, "set-auto-failover", st.auto_failover_backup, p, p.accent, cbs.on_set_auto_failover_backup));
    auto sec_7 = make_section(tr("订阅"), std::move(rows_sub));

    // 8) 路由 (6 rows — CCL-27 Multi-Level Fixed Region Lock, uniform 186px right control column)
    const std::array<std::string_view, 3> rlock_scope_opts{tr("关闭", "Off"), tr("当前订阅"), tr("跨订阅", "Cross-Sub")};
    const std::array<std::string_view, 2> rlock_switch_opts{tr("故障才切", "Failover"), tr("择优自动", "Auto Best")};
    const std::array<std::string_view, 2> rlock_exhaust_opts{tr("严格阻断", "Strict Block"), tr("回退他区", "Fallback")};
    const float std_seg2_item_w = (std_ctrl_w - 6.0f) * 0.5f;
    const bool rlock_active = (st.region_lock_scope != domain::RegionLockScope::Off);

    std::vector<std::pair<std::string_view, AnyElement>> rows_route;
    rows_route.emplace_back(
        tr("防断网保护"),
        cclash_toggle(window, "set-canary", st.preflight_canary_enabled, p, p.accent, cbs.on_set_preflight_canary));
    rows_route.emplace_back(
        tr("固定地区", "Region Lock"),
        cclash_segmented(window, "set-rlock-scope", rlock_scope_opts, static_cast<std::size_t>(st.region_lock_scope), p, 26.0f, std_seg3_item_w,
                         [cb = cbs.on_set_region_lock_scope](std::size_t idx) {
                             if (cb) cb(static_cast<domain::RegionLockScope>(idx));
                         }));
    rows_route.emplace_back(
        tr("地区内切换", "In-Region Switch"),
        into_any_element(
            div()
                .opacity(rlock_active ? 1.0f : 0.45f)
                .child(cclash_segmented(window, "set-rlock-switch", rlock_switch_opts, static_cast<std::size_t>(st.region_lock_switch), p, 26.0f, std_seg2_item_w,
                                        [rlock_active, cb = cbs.on_set_region_lock_switch](std::size_t idx) {
                                            if (rlock_active && cb) cb(static_cast<domain::RegionLockSwitchMode>(idx));
                                        }))));
    rows_route.emplace_back(
        tr("同区无可用时", "When Exhausted"),
        into_any_element(
            div()
                .opacity(rlock_active ? 1.0f : 0.45f)
                .child(cclash_segmented(window, "set-rlock-exhaust", rlock_exhaust_opts, static_cast<std::size_t>(st.region_lock_exhausted), p, 26.0f, std_seg2_item_w,
                                        [rlock_active, cb = cbs.on_set_region_lock_exhausted](std::size_t idx) {
                                            if (rlock_active && cb) cb(static_cast<domain::RegionLockExhaustedPolicy>(idx));
                                        }))));
    rows_route.emplace_back(
        tr("切换时断开旧连接"),
        cclash_toggle(window, "set-disc-sw", st.disconnect_on_switch, p, p.accent, cbs.on_set_disconnect_on_switch));
    rows_route.emplace_back(
        tr("隐藏超时节点"),
        cclash_toggle(window, "set-hide-to", st.hide_timeout_nodes, p, p.accent, cbs.on_toggle_hide_timeout));
    auto sec_8 = make_section(tr("路由"), std::move(rows_route));

    // 9) 同步 (3 rows — policy & scope moved from Sync workspace per CCL-15)
    auto make_sync_scope_chip = [&](std::string_view key, std::string_view lbl, bool on) {
        return div()
            .id("set-sync-scope-" + std::string(key))
            .flex()
            .flex_row()
            .items_center()
            .gap(px(4.0f))
            .h(px(24.0f))
            .px(px(8.5f))
            .rounded(px(6.0f))
            .bg(on ? p.accent_soft : p.subtle)
            .border_1()
            .border_color(on ? p.accent_b : p.card_b)
            .cursor_pointer()
            .on_click([k = std::string(key), next = !on, cb = cbs.on_sync_toggle_scope](
                          const ClickEvent&, Window&, App&) {
                if (cb) cb(k, next);
            })
            .child(cicon(on ? CIcon::Check : CIcon::Plus, on ? p.accent : p.muted, 10.5f))
            .child(text(lbl)
                       .size(px(11.0f))
                       .weight(on ? FontWeight::SemiBold : FontWeight::Normal)
                       .color(on ? p.accent : p.sec)
                       .no_wrap());
    };
    std::vector<std::pair<std::string_view, AnyElement>> rows_sync;
    rows_sync.emplace_back(
        tr("同步内容", "Sync Scope"),
        into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(6.0f))
                .child(make_sync_scope_chip("profiles", tr("订阅"), vm.sync_page.sync_profiles))
                .child(make_sync_scope_chip("rules", tr("规则", "Rules"), vm.sync_page.sync_rules))
                .child(make_sync_scope_chip("dns", "DNS", vm.sync_page.sync_dns))
                .child(make_sync_scope_chip(
                    "local",
                    is_zh() ? std::string_view{"本机设置"} : std::string_view{"Local"},
                    vm.sync_page.sync_local_settings))));
    rows_sync.emplace_back(
        tr("变更同步", "Sync on Change"),
        cclash_toggle(window, "set-sync-onchange", vm.sync_page.sync_on_change, p, p.accent,
                      cbs.on_sync_set_on_change));
    rows_sync.emplace_back(
        tr("定时同步", "Scheduled Sync"),
        hourly_schedule_control(
            window, app, "set-sync-sched", handles.sync_hours,
            vm.sync_page.sync_interval_hours, vm.sync_page.scheduled_sync, p,
            cbs.on_sync_set_interval_hours, cbs.on_sync_set_scheduled,
            &handles.last_synced_sync_hours));
    auto sec_sync = make_section(tr("同步"), std::move(rows_sync));

    // 10) 更新 (4 rows)
    const std::string_view upd_btn_lbl = std::visit(
        Overloaded{
            [](const domain::update_state::Idle&) { return tr("检查更新"); },
            [](const domain::update_state::Checking&) { return tr("检查中...", "Checking..."); },
            [](const domain::update_state::UpToDate&) { return tr("已是最新", "Up to Date"); },
            [](const domain::update_state::Available&) { return tr("下载更新", "Download"); },
            [](const domain::update_state::Downloading&) { return tr("下载中...", "Downloading..."); },
            [](const domain::update_state::Ready&) { return tr("立即安装", "Install"); },
            [](const domain::update_state::Failed&) { return tr("检查更新"); },
        },
        st.update_state);

    std::vector<std::pair<std::string_view, AnyElement>> rows_update;
    rows_update.emplace_back(
        tr("软件版本"),
        into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(10.0f))
                .child(text(st.app_version).size(px(11.5f)).color(p.sec).no_wrap())
                .child(small_btn("set-chk-upd", upd_btn_lbl, true, cbs.on_check_update))));
    rows_update.emplace_back(
        tr("自动检查更新"),
        hourly_schedule_control(
            window, app, "set-app-upd-sched", handles.settings_app_upd_hours,
            st.app_update_interval_hours, st.auto_check_app_update, p,
            cbs.on_set_app_update_interval, cbs.on_set_auto_check_app_update,
            &handles.last_synced_app_upd_hours));
    rows_update.emplace_back(
        tr("分流数据库"),
        into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(10.0f))
                .child(text(st.geo_version).size(px(11.5f)).color(p.muted).no_wrap())
                .child(small_btn("set-geo-upd", tr("更新", "Update"), false, cbs.on_update_geodata))));
    rows_update.emplace_back(
        tr("自动更新数据库"),
        hourly_schedule_control(
            window, app, "set-geo-upd-sched", handles.settings_geo_upd_hours,
            st.geodata_update_interval_hours, st.auto_update_geodata, p,
            cbs.on_set_geodata_update_interval, cbs.on_set_auto_update_geodata,
            &handles.last_synced_geo_upd_hours));
    auto sec_9 = make_section(tr("更新"), std::move(rows_update));

    // 10) 内核 (6 rows)
    const std::vector<std::string> log_lvl_opts{
        std::string{tr("调试")},
        std::string{tr("信息")},
        std::string{tr("警告")},
        std::string{tr("错误")},
    };
    std::vector<std::pair<std::string_view, AnyElement>> rows_kernel;
    rows_kernel.emplace_back(
        tr("内核版本"),
        into_any_element(
            text("Mihomo " + st.kernel_version).size(px(11.5f)).color(p.muted).no_wrap()));
    rows_kernel.emplace_back(
        tr("日志级别"),
        into_any_element(
            div()
                .w(px(92.0f))
                .child(Select{"set-core-loglvl", log_lvl_opts, static_cast<std::size_t>(st.core_log_level)}
                           .small()
                           .h(px(26.0f))
                           .on_select([cb = cbs.on_set_core_log_level](std::size_t idx, Window&, App&) {
                               if (cb) cb(static_cast<domain::LogLevel>(idx));
                           }))));
    rows_kernel.emplace_back(
        tr("真实延迟测速"),
        cclash_toggle(window, "set-uni", st.unified_delay, p, p.accent, cbs.on_set_unified_delay));
    rows_kernel.emplace_back(
        tr("测速地址"),
        fluent_text_box(window, app, "set-test-url", handles.settings_test_url,
                        "https://www.gstatic.com/generate_204", p, url_box_w, 26.0f));
    rows_kernel.emplace_back(
        tr("配置覆写"),
        into_any_element(small_btn("set-yaml-edit", tr("编辑"), false,
                                   [yaml = st.global_yaml_override, cb = cbs.on_open_modal]() {
                                       if (cb) {
                                           UiModalState ms;
                                           ms.kind = UiModalKind::EditYamlOverride;
                                           ms.secondary_value = yaml;
                                           cb(std::move(ms));
                                       }
                                   })));
    rows_kernel.emplace_back(
        tr("配置目录"),
        into_any_element(small_btn("set-open-dir", tr("打开"), false, cbs.on_open_config_dir)));
    auto sec_10 = make_section(tr("内核"), std::move(rows_kernel));

    auto inner_col = div()
                         .flex()
                         .flex_col()
                         .w(px(col_w))
                         .gap(px(kSecGap))
                         .pb(px(36.0f))
                         .child(std::move(sec_1))
                         .child(std::move(sec_2))
                         .child(std::move(sec_3))
                         .child(std::move(sec_4))
                         .child(std::move(sec_5))
                         .child(std::move(sec_6))
                         .child(std::move(sec_7))
                         .child(std::move(sec_8))
                         .child(std::move(sec_sync))
                         .child(std::move(sec_9))
                         .child(std::move(sec_10));

    auto scroll_container = div()
                                .id("view-settings")
                                .flex()
                                .flex_col()
                                .items_center()
                                .size_full()
                                .py(px(10.0f))
                                .bg(p.canvas)
                                .overflow_y_scroll()
                                .track_scroll(handles.settings_scroll)
                                .child(std::move(inner_col));

    // Cumulative Y offsets of the 11 sections for Piano-Key Outline active sync + click jump
    constexpr std::array<int, 11> kSecRows{4, 5, 3, 4, 5, 5, 2, 6, 3, 4, 6};
    std::array<float, 11> sec_y{};
    {
        float acc = 0.0f;
        for (std::size_t i = 0; i < 11; ++i) {
            sec_y[i] = acc;
            acc += kSecHeadingH + kSecHeadingGap + static_cast<float>(kSecRows[i]) * kRowH + 2.0f + kSecGap;
        }
    }

    const float cur_scroll_y = handles.settings_scroll.offset().y.value;
    const float max_scroll_y = handles.settings_scroll.max_offset().y.value;
    std::size_t active_sec = 0u;
    if (max_scroll_y > 1.0f && cur_scroll_y >= max_scroll_y - 8.0f) {
        active_sec = 10u;
    } else {
        for (std::size_t i = 0; i < 11; ++i) {
            if (sec_y[i] <= cur_scroll_y + 42.0f) {
                active_sec = i;
            }
        }
    }

    const std::array<std::string_view, 11> sec_labels{
        tr("外观"), tr("常规"), tr("系统代理"), tr("端口"), tr("传输"),
        tr("TUN"), tr("订阅"), tr("路由"), tr("同步"), tr("更新"), tr("内核"),
    };
    constexpr std::array<float, 11> kCollapsedKeyW{
        16.0f, 16.0f, 18.0f, 14.0f, 15.0f, 15.0f, 14.0f, 15.0f, 14.0f, 14.0f, 15.0f,
    };

    auto outer_wrap = div()
                          .relative()
                          .size_full()
                          .bg(p.canvas)
                          .child(std::move(scroll_container));

    if (rl.content_w >= 620.0f) {
        if (!handles.settings_outline_hovered) {
            // Resting 44px 11-Key Evenly-Spaced Piano-Key Pill (CCL-07)
            auto pill = div()
                            .id("settings-piano-nav")
                            .absolute()
                            .right(px(18.0f))
                            .top(px(18.0f))
                            .flex()
                            .flex_col()
                            .items_end()
                            .justify_center()
                            .w(px(44.0f))
                            .py(px(12.0f))
                            .px(px(10.0f))
                            .gap(px(8.0f))
                            .rounded(px(11.0f))
                            .bg(p.card)
                            .border_1()
                            .border_color(p.card_b)
                            .shadow(t.shadow_popover())
                            .occlude()
                            .on_hover([&handles](bool hovered, Window& w, App&) {
                                if (handles.settings_outline_hovered != hovered) {
                                    handles.settings_outline_hovered = hovered;
                                    w.refresh();
                                }
                            });
            for (std::size_t i = 0; i < 11; ++i) {
                const bool is_act = (i == active_sec);
                const std::size_t dist = (i > active_sec) ? (i - active_sec) : (active_sec - i);
                const float bw = is_act ? 24.0f : kCollapsedKeyW[i];
                const float bh = is_act ? 3.0f : (dist <= 3 ? 2.2f : 2.0f);
                const Hsla bcol = is_act ? p.accent : (dist <= 3 ? p.sec : p.muted);
                pill.child(div()
                               .w(px(bw))
                               .h(px(bh))
                               .rounded(px(bh * 0.5f))
                               .bg(bcol));
            }
            outer_wrap.child(std::move(pill));
        } else {
            // Hover-Expanded 124px 11-Item Piano-Key Outline Card (CCL-15)
            auto exp_card = div()
                                .id("settings-piano-nav")
                                .absolute()
                                .right(px(18.0f))
                                .top(px(18.0f))
                                .flex()
                                .flex_col()
                                .w(px(is_zh() ? 124.0f : 146.0f))
                                .p(px(6.0f))
                                .gap(px(1.5f))
                                .rounded(px(12.0f))
                                .bg(p.card)
                                .border_1()
                                .border_color(p.accent_b)
                                .shadow(t.shadow_sheet())
                                .occlude()
                                .on_hover([&handles](bool hovered, Window& w, App&) {
                                    if (handles.settings_outline_hovered != hovered) {
                                        handles.settings_outline_hovered = hovered;
                                        w.refresh();
                                    }
                                })
                                .on_mouse_down_out([&handles](const MouseDownEvent&, Window& w, App&) {
                                    if (handles.settings_outline_hovered) {
                                        handles.settings_outline_hovered = false;
                                        w.refresh();
                                    }
                                });

            for (std::size_t i = 0; i < 11; ++i) {
                const bool is_act = (i == active_sec);
                const float bw = is_act ? 16.0f : 11.0f;
                const float bh = is_act ? 3.0f : 2.0f;
                const Hsla bcol = is_act ? p.accent : p.muted;
                const float target_y = sec_y[i];

                auto row = div()
                               .id(ElementId::indexed("settings-piano-row", i))
                               .flex()
                               .flex_row()
                               .items_center()
                               .w_full()
                               .h(px(23.0f))
                               .px(px(10.0f))
                               .gap(px(8.0f))
                               .rounded(px(6.0f))
                               .bg(is_act ? p.accent_soft : transparent_black())
                               .cursor_pointer()
                               .when(!is_act, [hv = p.nav_active](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                               .on_click([&handles, target_y](const ClickEvent&, Window& w, App&) {
                                   handles.settings_scroll.set_offset(Point<Pixels>{px(0.0f), px(target_y)});
                                   w.refresh();
                               })
                               .child(div()
                                          .flex()
                                          .items_center()
                                          .w(px(16.0f))
                                          .flex_shrink_0()
                                          .child(div()
                                                     .w(px(bw))
                                                     .h(px(bh))
                                                     .rounded(px(bh * 0.5f))
                                                     .bg(bcol)))
                               .child(text(sec_labels[i])
                                          .size(px(11.5f))
                                          .weight(is_act ? FontWeight::Bold : FontWeight::Normal)
                                          .color(is_act ? p.accent : p.sec)
                                          .no_wrap());
                exp_card.child(std::move(row));
            }
            outer_wrap.child(std::move(exp_card));
        }
    }

    return into_any_element(std::move(outer_wrap));
}

} // namespace cclash::ui
