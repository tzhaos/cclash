#include "cclash/domain/text.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <ankerl/unordered_dense.h>

import cgui.kit;
import cclash.ui.common;

#include "ui_internal.hpp"

namespace cclash::ui {

using cclash::i18n::is_zh;
using cclash::i18n::tr;

namespace {

bool is_hidden_group_name(std::string_view name) noexcept {
    return name == "固定地区" || name.starts_with("__cclash_");
}

std::string region_chip_label(std::string_view code) {
    const auto disp = domain::region_display_name(code, is_zh());
    if (!disp.empty()) return std::string(disp);
    return std::string(code);
}

std::string_view health_headline(const domain::ProfileHealthStatus& h, bool zh) noexcept {
    if (zh && !h.headline_zh.empty()) return h.headline_zh;
    if (!zh && !h.headline_en.empty()) return h.headline_en;
    if (!h.headline_zh.empty()) return h.headline_zh;
    if (!h.headline_en.empty()) return h.headline_en;
    switch (h.kind) {
        case domain::ProfileHealthKind::Exhausted:  return tr("流量已用尽", "Quota Exhausted");
        case domain::ProfileHealthKind::Expired:    return tr("订阅已到期", "Subscription Expired");
        case domain::ProfileHealthKind::UrlInvalid: return tr("订阅地址失效", "Subscription URL Invalid");
        case domain::ProfileHealthKind::Warning:    return tr("余量不足", "Low Quota");
        case domain::ProfileHealthKind::Healthy:    return {};
    }
    return {};
}

cgui::AnyElement render_empty_profiles_state(
    const WorkbenchCallbacks& cbs,
    const UiPalette& p,
    float optical_pb) {
    using namespace cgui;
    return into_any_element(
        div()
            .flex()
            .flex_col()
            .items_center()
            .justify_center()
            .size_full()
            .pb(px(optical_pb))
            .gap(px(12.0f))
            .bg(p.canvas)
            .child(div()
                       .flex()
                       .items_center()
                       .justify_center()
                       .w(px(52.0f))
                       .h(px(52.0f))
                       .rounded(px(15.0f))
                       .bg(p.accent_soft)
                       .border_1()
                       .border_color(p.accent_border)
                       .child(render_icon(UiIcon::Profiles, p.accent, 24.0f)))
            .child(text(tr("尚未添加订阅", "No Subscriptions Yet"))
                       .size(px(15.0f))
                       .weight(FontWeight::Bold)
                       .color(p.text)
                       .no_wrap())
            .child(div()
                       .pt(px(4.0f))
                       .child(div()
                                  .id("empty-import-btn")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(6.0f))
                                  .h(px(36.0f))
                                  .px(px(20.0f))
                                  .rounded(px(8.0f))
                                  .bg(p.accent)
                                  .cursor_pointer()
                                  .on_click([cb = cbs.on_open_modal](const ClickEvent&, Window&, App&) {
                                      if (cb) cb(UiModalState{UiModalKind::ImportProfile});
                                  })
                                  .child(render_icon(UiIcon::Plus, p.on_accent, 14.0f))
                                  .child(text(tr("导入订阅", "Import Subscription"))
                                             .size(px(12.5f))
                                             .weight(FontWeight::SemiBold)
                                             .color(p.on_accent)
                                             .no_wrap()))));
}

} // namespace

// ============================================================================
// 1. Overview View (ART-WIN-02)
// ============================================================================

cgui::AnyElement render_overview_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState&,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App&) {
    using namespace cgui;
    using namespace cgui::kit;

    if (!vm.has_profiles && vm.profiles.empty()) {
        return render_empty_profiles_state(cbs, p, 72.0f);
    }

    const auto health_kind = vm.active_profile_health.kind;
    const bool is_sub_alert =
        (health_kind == domain::ProfileHealthKind::Exhausted ||
         health_kind == domain::ProfileHealthKind::Expired ||
         health_kind == domain::ProfileHealthKind::UrlInvalid);
    const bool is_quota_dead = vm.active_profile_health.is_quota_or_time_dead();

    AnyElement top_bar_card;
    if (is_sub_alert) {
        std::string_view prefix = tr("流量已用尽", "Quota Exhausted");
        if (health_kind == domain::ProfileHealthKind::Expired) prefix = tr("订阅已到期", "Subscription Expired");
        else if (health_kind == domain::ProfileHealthKind::UrlInvalid) prefix = tr("订阅地址失效", "Subscription URL Invalid");

        const std::string alert_title =
            vm.active_profile_name.empty()
                ? std::string(prefix)
                : (std::string(prefix) + " · " + vm.active_profile_name);
        const std::string alert_sub =
            (health_kind == domain::ProfileHealthKind::UrlInvalid || vm.active_profile_quota_text.empty())
                ? std::string(health_headline(vm.active_profile_health, is_zh()))
                : vm.active_profile_quota_text;

        auto rescue_right = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
        if (vm.has_healthy_backup) {
            rescue_right.child(
                div()
                    .id("ov-alert-switch-bak")
                    .flex()
                    .items_center()
                    .justify_center()
                    .h(px(32.0f))
                    .px(px(14.0f))
                    .rounded(px(8.0f))
                    .bg(p.accent)
                    .cursor_pointer()
                    .on_click([cb = cbs.on_switch_healthy_backup](const ClickEvent&, Window&, App&) {
                        if (cb) cb();
                    })
                    .child(text(tr("切换备用", "Switch Backup")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
        }
        rescue_right
            .child(div()
                       .id("ov-alert-change-url")
                       .flex()
                       .items_center()
                       .justify_center()
                       .h(px(32.0f))
                       .px(px(12.0f))
                       .rounded(px(8.0f))
                       .bg(p.accent_soft)
                       .border_1()
                       .border_color(p.accent_border)
                       .cursor_pointer()
                       .on_click([id = vm.active_profile_id, url = vm.active_profile_url, nm = vm.active_profile_name,
                                  cb = cbs.on_open_modal](const ClickEvent&, Window&, App&) {
                           if (cb) {
                               UiModalState ms;
                               ms.kind = UiModalKind::EditProfile;
                               ms.editing_id = id;
                               ms.primary_value = url;
                               ms.secondary_value = nm;
                               cb(std::move(ms));
                           }
                       })
                       .child(text(tr("更换地址", "Change URL")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap()))
            .child(div()
                       .id("ov-alert-refresh")
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_center()
                       .gap(px(5.0f))
                       .h(px(32.0f))
                       .px(px(12.0f))
                       .rounded(px(8.0f))
                       .bg(p.subtle)
                       .border_1()
                       .border_color(p.card_border)
                       .cursor_pointer()
                       .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                       .on_click([cb = cbs.on_refresh_active_profile](const ClickEvent&, Window&, App&) {
                           if (cb) cb();
                       })
                       .child(render_icon(UiIcon::Refresh, p.text_secondary, 13.5f))
                       .child(text(tr("刷新", "Refresh")).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap()));

        top_bar_card = into_any_element(
            div()
                .id("ov-alert-takeover")
                .relative()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .w_full()
                .h(px(76.0f))
                .px(px(20.0f))
                .gap(px(12.0f))
                .flex_shrink_0()
                .rounded(px(14.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.danger_border)
                .child(div()
                           .absolute()
                           .left_0()
                           .top(px(14.0f))
                           .bottom(px(14.0f))
                           .w(px(3.0f))
                           .rounded(px(1.5f))
                           .bg(p.danger))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(14.0f))
                           .flex_1()
                           .min_w(px(0.0f))
                           .child(div()
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .w(px(22.0f))
                                      .h(px(22.0f))
                                      .flex_shrink_0()
                                      .rounded_full()
                                      .bg(p.danger.with_alpha(0.20f))
                                      .child(div().w(px(9.0f)).h(px(9.0f)).rounded_full().bg(p.danger)))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .min_w(px(0.0f))
                                      .gap(px(3.0f))
                                      .child(text(alert_title).size(px(15.5f)).weight(FontWeight::Bold).color(p.text).ellipsis())
                                      .child(text(alert_sub).size(px(12.0f)).color(p.danger).ellipsis())))
                .child(std::move(rescue_right)));
    } else {
        const bool active_on = vm.core_running && (vm.system_proxy || vm.tun_enabled);
        Hsla dot_col = p.muted;
        if (!vm.core_running) dot_col = p.danger;
        else if (active_on) dot_col = p.success;

        std::string_view takeover_status = tr("代理未开启", "Proxy Off");
        if (!vm.core_running) takeover_status = tr("内核未运行", "Core Stopped");
        else if (vm.system_proxy && vm.tun_enabled) takeover_status = tr("系统代理 · TUN", "System Proxy · TUN");
        else if (vm.system_proxy) takeover_status = tr("系统代理已开启", "System Proxy On");
        else if (vm.tun_enabled) takeover_status = tr("TUN 已开启", "TUN On");

        const std::array<std::string_view, 3> mode_labels{
            tr("规则", "Rule"), tr("全局", "Global"), tr("直连", "Direct")};
        auto mode_seg = cclash_segmented(
            window, "ov-mode-seg", mode_labels, static_cast<std::size_t>(vm.proxy_mode), p, 32.0f, 54.0f,
            [cb = cbs.on_set_proxy_mode](std::size_t idx) {
                if (cb) cb(static_cast<domain::ProxyMode>(idx));
            });

        auto status_badge_dot =
            div()
                .flex()
                .items_center()
                .justify_center()
                .w(px(20.0f))
                .h(px(20.0f))
                .flex_shrink_0()
                .rounded_full()
                .bg(dot_col.with_alpha(0.18f))
                .child(div().w(px(9.0f)).h(px(9.0f)).rounded_full().bg(dot_col));
        AnyElement status_dot_el =
            active_on
                ? into_any_element(
                      std::move(status_badge_dot)
                          .with_animation(
                              ElementId::from_string("__ov_live_halo"),
                              Animation{std::chrono::milliseconds{2200}}.repeat().with_easing(
                                  easing::pulsating_between(0.12f, 0.34f)),
                              [dot_col](auto& d, float alpha) { d.bg(dot_col.with_alpha(alpha)); }))
                : into_any_element(std::move(status_badge_dot));

        const std::string active_node_disp = domain::normalize_china_display_name(vm.exit_node_name);
        auto node_link =
            div()
                .id("ov-active-node-jump")
                .flex()
                .flex_row()
                .items_center()
                .gap(px(7.0f))
                .min_w(px(0.0f))
                .cursor_pointer()
                .on_click([cb = cbs.on_select_tab](const ClickEvent&, Window&, App&) {
                    if (cb) cb(UiTab::Nodes);
                })
                .child(region_flag(vm.exit_region_code, p, 18.0f, 13.0f))
                .child(text(active_node_disp)
                           .size(px(14.5f))
                           .weight(FontWeight::SemiBold)
                           .color(p.text)
                           .ellipsis())
                .child(text("·").size(px(13.0f)).color(p.muted).no_wrap())
                .child(text(format_delay(vm.exit_delay_ms))
                           .size(px(12.5f))
                           .weight(FontWeight::SemiBold)
                           .color(latency_color(vm.exit_delay_ms, p))
                           .no_wrap())
                .child(render_icon(UiIcon::ChevronRight, p.muted, 13.0f));

        auto right_controls =
            div()
                .flex()
                .flex_row()
                .items_center()
                .gap(px(14.0f))
                .flex_shrink_0();
        if (!vm.core_running) {
            right_controls.child(
                div()
                    .id("ov-start-core")
                    .flex()
                    .items_center()
                    .justify_center()
                    .h(px(32.0f))
                    .px(px(14.0f))
                    .rounded(px(8.0f))
                    .bg(p.accent)
                    .cursor_pointer()
                    .on_click([cb = cbs.on_start_core](const ClickEvent&, Window&, App&) {
                        if (cb) cb();
                    })
                    .child(text(tr("启动内核", "Start Core"))
                               .size(px(12.0f))
                               .weight(FontWeight::SemiBold)
                               .color(p.on_accent)
                               .no_wrap()));
        }
        right_controls
            .child(div()
                       .id("ov-pill-sysproxy")
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .cursor_pointer()
                       .on_click([on = vm.system_proxy, cb = cbs.on_toggle_system_proxy](const ClickEvent&, Window&, App&) {
                           if (cb) cb(!on);
                       })
                       .child(text(tr("系统代理", "System Proxy"))
                                  .size(px(12.5f))
                                  .weight(FontWeight::Medium)
                                  .color(p.text_secondary)
                                  .no_wrap())
                       .child(cclash_toggle(window, "ov-sw-sys", vm.system_proxy, p, p.accent, cbs.on_toggle_system_proxy)))
            .child(div()
                       .id("ov-pill-tun")
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .cursor_pointer()
                       .on_click([on = vm.tun_enabled, cb = cbs.on_toggle_tun](const ClickEvent&, Window&, App&) {
                           if (cb) cb(!on);
                       })
                       .child(text("TUN")
                                  .size(px(12.5f))
                                  .weight(FontWeight::Medium)
                                  .color(p.text_secondary)
                                  .no_wrap())
                       .child(cclash_toggle(window, "ov-sw-tun", vm.tun_enabled, p, p.accent, cbs.on_toggle_tun)))
            .child(div().w(px(1.0f)).h(px(22.0f)).bg(p.divider))
            .child(std::move(mode_seg));

        top_bar_card = into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .w_full()
                .h(px(72.0f))
                .px(px(20.0f))
                .gap(px(14.0f))
                .flex_shrink_0()
                .rounded(px(14.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.card_border)
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(14.0f))
                           .flex_1()
                           .min_w(px(0.0f))
                           .child(std::move(status_dot_el))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .gap(px(3.0f))
                                      .min_w(px(0.0f))
                                      .child(std::move(node_link))
                                      .child(text(takeover_status)
                                                 .size(px(12.0f))
                                                 .color(vm.core_running ? p.text_secondary : p.danger)
                                                 .no_wrap())))
                .child(std::move(right_controls)));
    }

    // Middle Band: Traffic Sparkline (Left) + Active Profile Quota (Right)
    const bool stack_mid = (rl.content_w < 640.0f);
    const float mid_h = std::clamp(158.0f + std::max(0.0f, rl.viewport_h - 680.0f) * 0.22f, 158.0f, 224.0f);
    const std::string conn_link_str =
        is_zh() ? std::format("{} 个连接", vm.active_connections_count)
                : std::format("{} connections", vm.active_connections_count);

    auto traffic_card =
        div()
            .flex()
            .flex_col()
            .when(!stack_mid, [](auto& d) { d.flex_1().min_w(px(0.0f)); })
            .when(stack_mid, [](auto& d) { d.w_full(); })
            .h(px(mid_h))
            .px(px(18.0f))
            .pt(px(14.0f))
            .pb(px(10.0f))
            .gap(px(8.0f))
            .rounded(px(14.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_start()
                       .justify_between()
                       .w_full()
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_start()
                                  .gap(px(28.0f))
                                  .child(div()
                                             .flex()
                                             .flex_col()
                                             .gap(px(3.0f))
                                             .child(text(tr("下载", "Download")).size(px(11.0f)).color(p.muted).no_wrap())
                                             .child(text(vm.download_speed)
                                                        .size(px(16.5f))
                                                        .weight(FontWeight::Bold)
                                                        .color(is_quota_dead ? p.muted : p.accent)
                                                        .no_wrap()))
                                  .child(div()
                                             .flex()
                                             .flex_col()
                                             .gap(px(3.0f))
                                             .child(text(tr("上传", "Upload")).size(px(11.0f)).color(p.muted).no_wrap())
                                             .child(text(vm.upload_speed)
                                                        .size(px(15.5f))
                                                        .weight(FontWeight::SemiBold)
                                                        .color(is_quota_dead ? p.muted : p.text)
                                                        .no_wrap())))
                       .child(div()
                                  .id("ov-jump-conns")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(3.0f))
                                  .pt(px(2.0f))
                                  .cursor_pointer()
                                  .on_click([cb = cbs.on_select_tab](const ClickEvent&, Window&, App&) {
                                      if (cb) cb(UiTab::Connections);
                                  })
                                  .child(text(conn_link_str)
                                             .size(px(12.0f))
                                             .weight(FontWeight::Medium)
                                             .color(p.text_secondary)
                                             .no_wrap())
                                  .child(render_icon(UiIcon::ChevronRight, p.muted, 13.0f))))
            .child(render_sparkline(vm.traffic_history, vm.sparkline_peak_label, p, is_quota_dead));

    const float qfrac = is_quota_dead ? 1.0f : std::clamp(vm.active_profile_quota_fraction, 0.0f, 1.0f);
    const float anim_qfrac = animate_float(window, "__ov_qfrac", qfrac, std::chrono::milliseconds{220});
    const bool is_warn_q = (health_kind == domain::ProfileHealthKind::Warning);
    const Hsla qbar_col = is_quota_dead ? p.danger : (is_warn_q ? p.warn : p.accent);
    const Hsla qtxt_col = is_quota_dead ? p.danger : (is_warn_q ? p.warn : p.text);

    auto profile_card =
        div()
            .id("ov-chain-sub")
            .flex()
            .flex_col()
            .justify_between()
            .when(!stack_mid, [](auto& d) { d.flex_1().min_w(px(0.0f)); })
            .when(stack_mid, [](auto& d) { d.w_full(); })
            .h(px(mid_h))
            .px(px(20.0f))
            .py(px(16.0f))
            .rounded(px(14.0f))
            .bg(p.card)
            .border_1()
            .border_color(is_sub_alert ? p.danger_border : p.card_border)
            .cursor_pointer()
            .hover([hv = p.subtle.with_alpha(0.35f)](auto& s) { s.bg(hv); })
            .on_click([cb = cbs.on_select_tab](const ClickEvent&, Window&, App&) {
                if (cb) cb(UiTab::Profiles);
            })
            .child(div()
                       .flex()
                       .flex_col()
                       .gap(px(6.0f))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_between()
                                  .child(text(tr("当前订阅", "Active Profile")).size(px(11.5f)).color(p.muted).no_wrap())
                                  .child(div()
                                             .id("ov-refresh-sub")
                                             .flex()
                                             .items_center()
                                             .justify_center()
                                             .w(px(24.0f))
                                             .h(px(24.0f))
                                             .rounded(px(6.0f))
                                             .cursor_pointer()
                                             .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                             .on_click([cb = cbs.on_refresh_active_profile](const ClickEvent& ev, Window&, App&) {
                                                 ev.stop_propagation();
                                                 if (cb) cb();
                                             })
                                             .child(vm.refreshing_profile
                                                        ? cclash_spinner("ov-spin-sub", 13.0f, 1.8f, p.accent)
                                                        : into_any_element(render_icon(UiIcon::Refresh, p.text_secondary, 13.5f)))))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_baseline()
                                  .justify_between()
                                  .gap(px(8.0f))
                                  .child(text(vm.active_profile_name)
                                             .size(px(16.5f))
                                             .weight(FontWeight::Bold)
                                             .color(p.text)
                                             .ellipsis())
                                  .when(!vm.active_profile_expiry_text.empty(), [&](auto& d) {
                                      d.child(text(vm.active_profile_expiry_text)
                                                  .size(px(12.0f))
                                                  .color(p.muted)
                                                  .no_wrap());
                                  })))
            .child(div()
                       .flex()
                       .flex_col()
                       .gap(px(8.0f))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_between()
                                  .child(text(tr("已用流量", "Used Traffic")).size(px(11.5f)).color(p.muted).no_wrap())
                                  .child(text(vm.active_profile_quota_text)
                                             .size(px(12.5f))
                                             .weight(FontWeight::SemiBold)
                                             .color(qtxt_col)
                                             .no_wrap()))
                       .child(div()
                                  .w_full()
                                  .h(px(5.0f))
                                  .rounded(px(2.5f))
                                  .bg(is_quota_dead ? p.danger_bg : p.subtle)
                                  .overflow_hidden()
                                  .child(div()
                                             .h_full()
                                             .w(pct(std::clamp(anim_qfrac, 0.0f, 1.0f) * 100.0f))
                                             .rounded(px(2.5f))
                                             .bg(qbar_col))));

    auto mid_band = div()
                        .flex()
                        .when(!stack_mid, [](auto& d) { d.flex_row(); })
                        .when(stack_mid, [](auto& d) { d.flex_col(); })
                        .w_full()
                        .gap(px(14.0f))
                        .flex_shrink_0()
                        .child(std::move(traffic_card))
                        .child(std::move(profile_card));

    // Bottom Section: Policy Groups (ART-WIN-02 — NO scenario presets, NO 固定地区 in list)
    const std::string ov_test_lbl =
        vm.speedtest_running
            ? ((vm.speedtest_total > 0)
                   ? (std::string{tr("测速中 ", "Testing ")} + std::to_string(vm.speedtest_completed) + "/" +
                      std::to_string(vm.speedtest_total))
                   : std::string{tr("测速中", "Testing")})
            : std::string{tr("全部测速", "Test All")};

    auto pg_header =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .pt(px(4.0f))
            .child(text(tr("策略组", "Policy Groups")).size(px(14.0f)).weight(FontWeight::Bold).color(p.text).no_wrap())
            .child(div()
                       .id("ov-test-all")
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_center()
                       .gap(px(5.0f))
                       .h(px(28.0f))
                       .px(px(10.0f))
                       .rounded(px(7.0f))
                       .cursor_pointer()
                       .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                       .on_click([cb = cbs.on_test_all_groups](const ClickEvent&, Window&, App&) {
                           if (cb) cb();
                       })
                       .child(vm.speedtest_running
                                  ? cclash_spinner("ov-spin-test", 13.0f, 1.8f, p.accent)
                                  : into_any_element(render_icon(UiIcon::Bolt, p.text_secondary, 13.5f)))
                       .child(text(ov_test_lbl)
                                  .size(px(12.0f))
                                  .weight(FontWeight::Medium)
                                  .color(vm.speedtest_running ? p.accent : p.text_secondary)
                                  .no_wrap()));

    std::vector<const UiGroupItem*> visible_groups;
    visible_groups.reserve(vm.groups.size());
    for (const auto& g : vm.groups) {
        if (!is_hidden_group_name(g.name)) visible_groups.push_back(&g);
    }

    const std::size_t pg_cols = rl.columns(236.0f, 14.0f, 2, 4);
    const std::size_t show_count = std::min<std::size_t>(visible_groups.size(), pg_cols * 2u);
    std::vector<AnyElement> pg_cards;
    pg_cards.reserve(show_count);
    for (std::size_t idx = 0; idx < show_count; ++idx) {
        const auto& g = *visible_groups[idx];
        const std::string_view grp_disp = g.display_name.empty() ? std::string_view{g.name} : std::string_view{g.display_name};
        const std::string now_disp = domain::normalize_china_display_name(g.now_node);
        const UiIcon grp_icon = resolve_group_icon(g.name, g.type);

        const bool is_to = is_quota_dead || (g.now_delay_ms < 0);
        auto delay_el = is_to
                            ? text(tr("超时", "Timeout")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.danger).no_wrap()
                            : text(format_delay(g.now_delay_ms))
                                  .size(px(12.0f))
                                  .weight(FontWeight::SemiBold)
                                  .color(latency_color(g.now_delay_ms, p))
                                  .no_wrap();

        auto card =
            div()
                .id(ElementId::from_string("ov-grp-" + g.name))
                .animate_bounds()
                .flex()
                .flex_col()
                .justify_between()
                .w_full()
                .min_w(px(0.0f))
                .h(px(74.0f))
                .px(px(16.0f))
                .py(px(13.0f))
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.card_border)
                .cursor_pointer()
                .hover([hv = p.subtle.with_alpha(0.55f)](auto& s) { s.bg(hv); })
                .on_click([gname = g.name, sel_grp = cbs.on_select_group, sel_tab = cbs.on_select_tab](
                              const ClickEvent&, Window&, App&) {
                    if (sel_grp) sel_grp(gname);
                    if (sel_tab) sel_tab(UiTab::Nodes);
                })
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .gap(px(8.0f))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap(px(8.0f))
                                      .min_w(px(0.0f))
                                      .child(render_icon(grp_icon, p.text_secondary, 15.0f))
                                      .child(text(grp_disp).size(px(13.5f)).weight(FontWeight::SemiBold).color(p.text).ellipsis()))
                           .child(render_icon(UiIcon::ChevronRight, p.muted, 13.0f)))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .gap(px(8.0f))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap(px(7.0f))
                                      .min_w(px(0.0f))
                                      .child(region_flag(g.now_region_code, p, 18.0f, 13.0f))
                                      .child(text(now_disp)
                                                 .size(px(12.5f))
                                                 .color(is_quota_dead ? p.muted : p.text_secondary)
                                                 .ellipsis()))
                           .child(std::move(delay_el)));
        pg_cards.push_back(into_any_element(std::move(card)));
    }
    auto pg_grid = responsive_grid(pg_cols, px(14.0f), std::move(pg_cards));

    return into_any_element(
        div()
            .id("view-overview")
            .flex()
            .flex_col()
            .size_full()
            .px(px(24.0f))
            .py(px(12.0f))
            .gap(px(16.0f))
            .bg(p.canvas)
            .overflow_y_scroll()
            .child(std::move(top_bar_card))
            .child(std::move(mid_band))
            .child(std::move(pg_header))
            .child(std::move(pg_grid)));
}

// ============================================================================
// 2. Nodes View (ART-WIN-03 — Group Icons + China-Prefixed Chips + Lock Popover)
// ============================================================================

cgui::AnyElement render_nodes_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    float anim_sb_w,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    const Theme& t = cgui::kit::theme(app);

    const std::array<std::string_view, 3> mode_labels{
        tr("规则", "Rule"), tr("全局", "Global"), tr("直连", "Direct")};
    auto mode_seg = cclash_segmented(
        window, "nodes-mode-seg", mode_labels, static_cast<std::size_t>(vm.proxy_mode), p, 30.0f, 50.0f,
        [cb = cbs.on_set_proxy_mode](std::size_t idx) {
            if (cb) cb(static_cast<domain::ProxyMode>(idx));
        });

    std::string_view sort_lbl = tr("默认", "Default");
    if (vm.sort_mode == domain::SortMode::Latency) sort_lbl = tr("延迟", "Latency");
    else if (vm.sort_mode == domain::SortMode::Name) sort_lbl = tr("名称", "Name");

    const float search_w = std::clamp(rl.content_w * 0.22f, 148.0f, 224.0f);
    const std::string nodes_test_lbl =
        vm.speedtest_running
            ? ((vm.speedtest_total > 0)
                   ? (std::string{tr("测速中 ", "Testing ")} + std::to_string(vm.speedtest_completed) + "/" +
                      std::to_string(vm.speedtest_total))
                   : std::string{tr("测速中", "Testing")})
            : std::string{tr("测速", "Test")};

    auto toolbar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(44.0f))
            .px(px(24.0f))
            .flex_shrink_0()
            .bg(p.canvas)
            .child(std::move(mode_seg))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(div()
                                  .w(px(search_w))
                                  .child(SearchField{"nodes-search", handles.nodes_search, std::string{tr("搜索节点", "Search nodes")}}
                                             .small()
                                             .h(px(30.0f))))
                       .child(div()
                                  .id("nodes-sort-btn")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(5.0f))
                                  .h(px(30.0f))
                                  .px(px(12.0f))
                                  .rounded(px(8.0f))
                                  .bg(p.card)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_cycle_sort_mode](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(render_icon(UiIcon::SortUp, p.text_secondary, 13.5f))
                                  .child(text(sort_lbl).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap()))
                       .child(div()
                                  .id("nodes-hide-to")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(30.0f))
                                  .h(px(30.0f))
                                  .rounded(px(8.0f))
                                  .bg(vm.hide_timeout_nodes ? p.accent_soft : p.card)
                                  .border_1()
                                  .border_color(vm.hide_timeout_nodes ? p.accent_border : p.card_border)
                                  .cursor_pointer()
                                  .on_click([cur = vm.hide_timeout_nodes, cb = cbs.on_toggle_hide_timeout](
                                                const ClickEvent&, Window&, App&) {
                                      if (cb) cb(!cur);
                                  })
                                  .child(render_icon(UiIcon::EyeOff, vm.hide_timeout_nodes ? p.accent : p.text_secondary, 14.0f)))
                       .child(div()
                                  .id("nodes-test-btn")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(5.0f))
                                  .h(px(30.0f))
                                  .px(px(14.0f))
                                  .rounded(px(8.0f))
                                  .bg(p.accent)
                                  .cursor_pointer()
                                  .on_click([grp = vm.selected_group, on_view = cbs.on_test_active_view,
                                             on_grp = cbs.on_test_group_latency](
                                                const ClickEvent&, Window&, App&) {
                                      if (on_view) on_view();
                                      else if (on_grp) on_grp(grp);
                                  })
                                  .child(vm.speedtest_running
                                             ? cclash_spinner("nodes-spin-btn", 12.5f, 1.8f, p.on_accent)
                                             : into_any_element(text(nodes_test_lbl)
                                                                    .size(px(12.0f))
                                                                    .weight(FontWeight::SemiBold)
                                                                    .color(p.on_accent)
                                                                    .no_wrap()))
                                  .when(vm.speedtest_running, [&](auto& d) {
                                      d.child(text(nodes_test_lbl)
                                                  .size(px(12.0f))
                                                  .weight(FontWeight::SemiBold)
                                                  .color(p.on_accent)
                                                  .no_wrap());
                                  })));

    // Real subscription groups only (NEVER display 固定地区 in group list)
    std::vector<const UiGroupItem*> real_groups;
    real_groups.reserve(vm.groups.size());
    for (const auto& g : vm.groups) {
        if (!is_hidden_group_name(g.name)) real_groups.push_back(&g);
    }

    const float rail_w = std::clamp(rl.viewport_w * 0.175f, 160.0f, 196.0f);
    auto rail = div()
                    .id("nodes-group-rail")
                    .flex()
                    .flex_col()
                    .w(px(rail_w))
                    .h_full()
                    .flex_shrink_0()
                    .pl(px(20.0f))
                    .pr(px(12.0f))
                    .py(px(12.0f))
                    .gap(px(4.0f))
                    .bg(p.canvas)
                    .border_r_1()
                    .border_color(p.divider)
                    .overflow_y_scroll()
                    .track_scroll(handles.nodes_rail_scroll);

    const UiGroupItem* active_grp = real_groups.empty() ? nullptr : real_groups.front();
    for (const auto* gp : real_groups) {
        if (gp->name == vm.selected_group) {
            active_grp = gp;
            break;
        }
    }

    for (std::size_t i = 0; i < real_groups.size(); ++i) {
        const auto& g = *real_groups[i];
        const bool sel = (active_grp == &g);
        const UiIcon gic = resolve_group_icon(g.name, g.type);
        const std::string_view gdisp = g.display_name.empty() ? std::string_view{g.name} : std::string_view{g.display_name};
        const Hsla rbg = animate_color(
            window, ElementId::indexed("__nd_rbg", i),
            sel ? p.nav_active : p.nav_active.with_alpha(0.0f), std::chrono::milliseconds{145});
        rail.child(
            div()
                .id(ElementId::indexed("nodes-rail-g", i))
                .flex()
                .flex_row()
                .items_center()
                .w_full()
                .h(px(38.0f))
                .px(px(12.0f))
                .gap(px(10.0f))
                .flex_shrink_0()
                .rounded(px(9.0f))
                .bg(rbg)
                .cursor_pointer()
                .when(!sel, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                .on_click([gname = g.name, cb = cbs.on_select_group](const ClickEvent&, Window&, App&) {
                    if (cb) cb(gname);
                })
                .child(render_icon(gic, sel ? p.accent : p.muted, 15.0f))
                .child(text(gdisp)
                           .size(px(13.0f))
                           .weight(sel ? FontWeight::SemiBold : FontWeight::Normal)
                           .color(sel ? p.text : p.text_secondary)
                           .ellipsis()));
    }

    std::vector<UiNodeCard> all_nodes = active_grp ? active_grp->nodes : std::vector<UiNodeCard>{};
    std::vector<std::string> reg_order;
    ankerl::unordered_dense::map<std::string, std::size_t> reg_counts;
    for (const auto& n : all_nodes) {
        if (n.region_code.empty()) continue;
        auto [it, inserted] = reg_counts.try_emplace(n.region_code, 0u);
        if (inserted) reg_order.push_back(n.region_code);
        ++it->second;
    }

    // Top filter chips (China-prefixed region_display_name) + Right Independent Region Lock Pill
    auto pills_left = div().flex().flex_row().flex_wrap().items_center().flex_1().min_w(px(0.0f)).gap(px(7.0f));
    auto make_flt_pill = [&](std::string_view id, std::string label, std::string code, bool act) {
        const bool has_flag = !code.empty();
        const Hsla pill_bg = animate_color(
            window, ElementId::from_string("__nd_flt_bg:" + std::string(id)),
            act ? p.accent_soft : p.card, std::chrono::milliseconds{145});
        const Hsla pill_bd = animate_color(
            window, ElementId::from_string("__nd_flt_bd:" + std::string(id)),
            act ? p.accent_border : p.card_border, std::chrono::milliseconds{145});
        auto pill = div()
                        .id(id)
                        .flex()
                        .flex_row()
                        .items_center()
                        .justify_center()
                        .gap(px(6.0f))
                        .h(px(28.0f))
                        .px(px(has_flag ? 10.0f : 12.0f))
                        .rounded(px(14.0f))
                        .bg(pill_bg)
                        .border_1()
                        .border_color(pill_bd)
                        .cursor_pointer()
                        .when(!act, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); });
        if (has_flag) pill.child(region_flag(code, p, 16.0f, 11.5f));
        pill.on_click([code = std::move(code), cb = cbs.on_set_region_filter](const ClickEvent&, Window&, App&) {
            if (cb) cb(code);
        });
        pill.child(text(std::move(label))
                       .size(px(12.0f))
                       .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                       .color(act ? p.text : p.text_secondary)
                       .no_wrap());
        return pill;
    };

    pills_left.child(make_flt_pill("nodes-flt-all", std::string(tr("全部", "All")), {}, vm.region_filter.empty()));
    for (const auto& code : reg_order) {
        pills_left.child(make_flt_pill("nodes-flt-" + code, region_chip_label(code), code, vm.region_filter == code));
    }

    const bool lock_enabled = (vm.settings.region_lock_scope != domain::RegionLockScope::Off);
    const std::string locked_code =
        !vm.settings.primary_locked_region.empty() ? vm.settings.primary_locked_region : vm.settings.sticky_target_region;
    const bool lock_active = lock_enabled && !locked_code.empty();
    const std::string lock_pill_lbl =
        lock_active
            ? (is_zh() ? ("锁区: " + region_chip_label(locked_code)) : ("Lock: " + region_chip_label(locked_code)))
            : std::string(tr("锁区", "Region Lock"));

    auto lock_pill =
        div()
            .id("nodes-region-lock-pill")
            .flex()
            .flex_row()
            .items_center()
            .justify_center()
            .gap(px(6.0f))
            .h(px(28.0f))
            .px(px(12.0f))
            .flex_shrink_0()
            .rounded(px(14.0f))
            .bg(lock_active || handles.region_lock_popover_open ? p.accent_soft : p.card)
            .border_1()
            .border_color(lock_active || handles.region_lock_popover_open ? p.accent_border : p.card_border)
            .cursor_pointer()
            .on_click([&handles](const ClickEvent& ev, Window& w, App&) {
                ev.stop_propagation();
                handles.region_lock_popover_open = !handles.region_lock_popover_open;
                if (!handles.region_lock_popover_open) handles.region_lock_dropdown_open = false;
                w.refresh();
            })
            .child(render_icon(UiIcon::Lock, lock_active ? p.accent : p.text_secondary, 13.0f))
            .child(text(lock_pill_lbl)
                       .size(px(12.0f))
                       .weight(lock_active ? FontWeight::SemiBold : FontWeight::Medium)
                       .color(lock_active ? p.accent : p.text_secondary)
                       .no_wrap())
            .child(render_icon(UiIcon::ChevronDown, lock_active ? p.accent : p.muted, 12.0f));

    auto pills_row =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .flex_shrink_0()
            .gap(px(10.0f))
            .child(std::move(pills_left))
            .child(std::move(lock_pill));

    // Filter + Sort nodes
    std::string q = vm.nodes_search;
    if (q.empty() && handles.nodes_search.valid()) {
        q = handles.nodes_search.read(app).value();
    }

    std::vector<UiNodeCard> filtered;
    filtered.reserve(all_nodes.size());
    for (const auto& n : all_nodes) {
        if (!vm.region_filter.empty() && n.region_code != vm.region_filter) continue;
        if (vm.hide_timeout_nodes && n.delay_ms < 0) continue;
        if (!q.empty()) {
            const std::string disp = domain::normalize_china_display_name(n.display_name.empty() ? n.name : n.display_name);
            if (!domain::icontains(disp, q) &&
                !domain::icontains(n.name, q) &&
                !domain::icontains(n.protocol, q) &&
                !domain::icontains(n.region_code, q)) {
                continue;
            }
        }
        filtered.push_back(n);
    }

    if (vm.sort_mode == domain::SortMode::Latency) {
        std::stable_sort(filtered.begin(), filtered.end(), [](const UiNodeCard& a, const UiNodeCard& b) {
            const auto rank = [](std::int32_t d) { return (d > 0) ? d : (d == 0 ? 90000 : 99999); };
            return rank(a.delay_ms) < rank(b.delay_ms);
        });
    } else if (vm.sort_mode == domain::SortMode::Name) {
        std::stable_sort(filtered.begin(), filtered.end(), [](const UiNodeCard& a, const UiNodeCard& b) {
            return a.display_name < b.display_name;
        });
    }

    const std::string gname = active_grp ? active_grp->name : vm.selected_group;
    const auto grid_rl = cgui::kit::measure_responsive_layout(window, anim_sb_w + rail_w, 76.0f, 40.0f);
    const std::size_t node_cols = grid_rl.columns(178.0f, 12.0f, 2, 4);
    std::vector<AnyElement> node_cards;
    node_cards.reserve(filtered.size());

    for (std::size_t idx = 0; idx < filtered.size(); ++idx) {
        const auto& n = filtered[idx];
        const bool is_to = (n.delay_ms < 0);
        const std::string shown_name = domain::normalize_china_display_name(n.display_name.empty() ? n.name : n.display_name);
        const bool is_testing =
            std::find(vm.testing_nodes.begin(), vm.testing_nodes.end(), n.name) != vm.testing_nodes.end();

        auto top_row =
            div()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .gap(px(6.0f))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(7.0f))
                           .min_w(px(0.0f))
                           .child(region_flag(n.region_code, p, 18.0f, 13.0f))
                           .child(text(shown_name)
                                      .size(px(12.5f))
                                      .weight(n.selected ? FontWeight::SemiBold : FontWeight::Medium)
                                      .color(is_to ? p.muted : p.text)
                                      .ellipsis()));
        if (n.selected) {
            top_row.child(render_icon(UiIcon::Check, p.accent, 14.0f));
        }

        AnyElement delay_el;
        if (is_testing) {
            delay_el = into_any_element(cclash_spinner("nd-spin-" + n.name, 12.0f, 1.7f, p.accent));
        } else {
            delay_el = into_any_element(
                div()
                    .id(ElementId::from_string("nd-ping-" + n.name))
                    .cursor_pointer()
                    .on_click([nname = n.name, on_test = cbs.on_test_single_node](
                                  const ClickEvent& ev, Window&, App&) {
                        ev.stop_propagation();
                        if (on_test) on_test(nname);
                    })
                    .child(text(format_delay(n.delay_ms))
                               .size(px(11.5f))
                               .weight(FontWeight::SemiBold)
                               .color(latency_color(n.delay_ms, p))
                               .no_wrap()));
        }

        const Hsla card_bg = animate_color(
            window, ElementId::from_string("__nd_bg:" + n.name),
            n.selected ? p.accent_soft : p.card, std::chrono::milliseconds{150});
        const Hsla card_bd = animate_color(
            window, ElementId::from_string("__nd_bd:" + n.name),
            n.selected ? p.accent : p.card_border, std::chrono::milliseconds{150});

        node_cards.push_back(into_any_element(
            div()
                .id(ElementId::from_string("nd-card-" + n.name))
                .animate_bounds()
                .flex()
                .flex_col()
                .justify_between()
                .w_full()
                .min_w(px(0.0f))
                .h(px(62.0f))
                .px(px(12.0f))
                .py(px(10.0f))
                .rounded(px(10.0f))
                .bg(card_bg)
                .border_1()
                .border_color(card_bd)
                .cursor_pointer()
                .hover([hv = n.selected ? p.accent_soft : p.subtle.with_alpha(0.55f)](auto& s) { s.bg(hv); })
                .on_click([gname, nname = n.name, cb = cbs.on_select_node](const ClickEvent&, Window&, App&) {
                    if (cb) cb(gname, nname);
                })
                .on_mouse_down([nname = n.name, dname = shown_name, gname, open_ctx = cbs.on_open_context_menu](
                                   const MouseDownEvent& ev, Window&, App&) {
                    if (ev.button == MouseButton::Right && open_ctx) {
                        open_ctx(UiContextMenuState{
                            UiContextMenuKind::Node, nname, dname, gname, ev.position.x.value, ev.position.y.value});
                    }
                })
                .child(std::move(top_row))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .gap(px(6.0f))
                           .child(text(n.protocol).size(px(11.0f)).color(p.muted).ellipsis())
                           .child(std::move(delay_el)))));
    }

    auto right_canvas =
        div()
            .id("nodes-grid-canvas")
            .flex()
            .flex_col()
            .flex_1()
            .min_w(px(0.0f))
            .h_full()
            .pl(px(16.0f))
            .pr(px(24.0f))
            .py(px(12.0f))
            .gap(px(12.0f))
            .bg(p.canvas)
            .overflow_y_scroll()
            .track_scroll(handles.nodes_grid_scroll)
            .child(std::move(pills_row))
            .child(responsive_grid(node_cols, px(12.0f), std::move(node_cards)));

    auto right_wrap =
        div()
            .relative()
            .flex()
            .flex_col()
            .flex_1()
            .min_w(px(0.0f))
            .h_full()
            .child(std::move(right_canvas));

    // Independent Region Lock Popover (ART-WIN-03 right side — Dropdown Select Box)
    if (handles.region_lock_popover_open) {
        struct LockRegionOpt {
            std::string code;
            std::size_t count = 0;
        };
        std::vector<LockRegionOpt> lock_regions;
        if (!vm.sticky_regions.empty()) {
            lock_regions.reserve(vm.sticky_regions.size());
            for (const auto& [code, cnt] : vm.sticky_regions) {
                lock_regions.push_back(LockRegionOpt{code, cnt});
            }
        } else {
            lock_regions.reserve(reg_order.size());
            for (const auto& code : reg_order) {
                const auto it = reg_counts.find(code);
                lock_regions.push_back(LockRegionOpt{code, it != reg_counts.end() ? it->second : 0u});
            }
        }

        auto trigger_left = div().flex().flex_row().items_center().gap(px(8.0f)).min_w(px(0.0f));
        if (lock_active) {
            trigger_left
                .child(region_flag(locked_code, p, 20.0f, 13.0f))
                .child(text(region_chip_label(locked_code))
                           .size(px(13.0f))
                           .weight(FontWeight::Medium)
                           .color(p.text)
                           .ellipsis());
        } else {
            trigger_left.child(text(tr("关闭", "Off")).size(px(13.0f)).color(p.text_secondary).no_wrap());
        }

        auto dropdown_block = div().flex().flex_col().w_full().gap(px(6.0f));
        dropdown_block.child(
            div()
                .id("rlock-pop-dropdown-trigger")
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .w_full()
                .h(px(36.0f))
                .px(px(12.0f))
                .gap(px(8.0f))
                .rounded(px(8.0f))
                .bg(p.canvas)
                .border_1()
                .border_color(handles.region_lock_dropdown_open ? p.accent_border : p.card_border)
                .cursor_pointer()
                .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                .on_click([&handles](const ClickEvent& ev, Window& w, App&) {
                    ev.stop_propagation();
                    handles.region_lock_dropdown_open = !handles.region_lock_dropdown_open;
                    w.refresh();
                })
                .child(std::move(trigger_left))
                .child(render_icon(
                    handles.region_lock_dropdown_open ? UiIcon::ChevronUp : UiIcon::ChevronDown,
                    p.muted, 13.0f)));

        if (handles.region_lock_dropdown_open) {
            auto dd_list =
                div()
                    .id("rlock-pop-dropdown-list")
                    .flex()
                    .flex_col()
                    .w_full()
                    .max_h(px(216.0f))
                    .p(px(4.0f))
                    .gap(px(2.0f))
                    .rounded(px(8.0f))
                    .bg(p.canvas)
                    .border_1()
                    .border_color(p.card_border)
                    .overflow_y_scroll()
                    .track_scroll(handles.region_lock_dropdown_scroll);

            auto off_row =
                div()
                    .id("rlock-dd-off")
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_between()
                    .w_full()
                    .h(px(32.0f))
                    .px(px(10.0f))
                    .flex_shrink_0()
                    .rounded(px(6.0f))
                    .bg(!lock_active ? p.accent_soft : p.subtle.with_alpha(0.0f))
                    .cursor_pointer()
                    .when(lock_active, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                    .on_click([&handles, cb_scope = cbs.on_set_region_lock_scope](const ClickEvent& ev, Window& w, App&) {
                        ev.stop_propagation();
                        if (cb_scope) cb_scope(domain::RegionLockScope::Off);
                        handles.region_lock_dropdown_open = false;
                        w.refresh();
                    })
                    .child(text(tr("关闭", "Off"))
                               .size(px(12.5f))
                               .weight(!lock_active ? FontWeight::SemiBold : FontWeight::Normal)
                               .color(!lock_active ? p.text : p.text_secondary)
                               .no_wrap());
            if (!lock_active) {
                off_row.child(render_icon(UiIcon::Check, p.accent, 13.0f));
            }
            dd_list.child(std::move(off_row));

            for (const auto& opt : lock_regions) {
                const bool is_cur = lock_active && domain::iequals(locked_code, opt.code);
                auto row_right = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
                if (opt.count > 0u) {
                    row_right.child(text(std::to_string(opt.count)).size(px(11.5f)).color(p.muted).no_wrap());
                }
                if (is_cur) {
                    row_right.child(render_icon(UiIcon::Check, p.accent, 13.0f));
                }

                dd_list.child(
                    div()
                        .id("rlock-dd-" + opt.code)
                        .flex()
                        .flex_row()
                        .items_center()
                        .justify_between()
                        .w_full()
                        .h(px(32.0f))
                        .px(px(10.0f))
                        .gap(px(8.0f))
                        .flex_shrink_0()
                        .rounded(px(6.0f))
                        .bg(is_cur ? p.accent_soft : p.subtle.with_alpha(0.0f))
                        .cursor_pointer()
                        .when(!is_cur, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                        .on_click([&handles, code = opt.code, lock_enabled,
                                   cb_scope = cbs.on_set_region_lock_scope,
                                   cb_pri = cbs.on_toggle_primary_region_lock,
                                   cb_stk = cbs.on_set_sticky_target_region](const ClickEvent& ev, Window& w, App&) {
                            ev.stop_propagation();
                            if (!lock_enabled && cb_scope) cb_scope(domain::RegionLockScope::CurrentSubscription);
                            if (cb_stk) cb_stk(code);
                            if (cb_pri) cb_pri(code);
                            handles.region_lock_dropdown_open = false;
                            w.refresh();
                        })
                        .child(div()
                                   .flex()
                                   .flex_row()
                                   .items_center()
                                   .gap(px(8.0f))
                                   .min_w(px(0.0f))
                                   .child(region_flag(opt.code, p, 18.0f, 12.0f))
                                   .child(text(region_chip_label(opt.code))
                                              .size(px(12.5f))
                                              .weight(is_cur ? FontWeight::SemiBold : FontWeight::Normal)
                                              .color(is_cur ? p.text : p.text_secondary)
                                              .ellipsis()))
                        .child(std::move(row_right)));
            }
            dropdown_block.child(std::move(dd_list));
        }

        const bool strict_block = (vm.settings.region_lock_exhausted == domain::RegionLockExhaustedPolicy::StrictBlock);
        const float popover_top = (reg_order.size() > 5u) ? 80.0f : 48.0f;
        right_wrap.child(
            div()
                .id("nodes-region-lock-popover")
                .absolute()
                .right(px(24.0f))
                .top(px(popover_top))
                .flex()
                .flex_col()
                .w(px(260.0f))
                .p(px(14.0f))
                .gap(px(12.0f))
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.card_border)
                .shadow(t.shadow_sheet())
                .occlude()
                .on_mouse_down_out([&handles](const MouseDownEvent&, Window& w, App&) {
                    handles.region_lock_popover_open = false;
                    handles.region_lock_dropdown_open = false;
                    w.refresh();
                })
                .child(text(tr("锁区", "Region Lock"))
                           .size(px(12.0f))
                           .weight(FontWeight::SemiBold)
                           .color(p.text_secondary)
                           .no_wrap())
                .child(std::move(dropdown_block))
                .child(div().h(px(1.0f)).w_full().bg(p.divider))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .child(text(tr("严格阻断", "Strict Block"))
                                      .size(px(12.5f))
                                      .weight(FontWeight::Medium)
                                      .color(p.text)
                                      .no_wrap())
                           .child(cclash_toggle(
                               window,
                               "rlock-pop-strict-sw",
                               strict_block,
                               p,
                               p.accent,
                               [cb = cbs.on_set_region_lock_exhausted](bool on) {
                                   if (cb) {
                                       cb(on ? domain::RegionLockExhaustedPolicy::StrictBlock
                                             : domain::RegionLockExhaustedPolicy::FallbackOther);
                                   }
                               }))));
    }

    auto nodes_root = div()
                          .flex()
                          .flex_col()
                          .size_full()
                          .bg(p.canvas)
                          .child(std::move(toolbar));
    if (vm.speedtest_running && vm.speedtest_total > 0) {
        const float progress_frac =
            static_cast<float>(vm.speedtest_completed) /
            static_cast<float>(std::max<std::uint32_t>(1u, vm.speedtest_total));
        nodes_root.child(cclash_progress_bar(
            window, "nodes-speedtest-bar", progress_frac, 3.0f, p.accent_soft, p.accent, 0.0f));
    }
    nodes_root.child(div()
                         .flex()
                         .flex_row()
                         .flex_1()
                         .min_h(px(0.0f))
                         .w_full()
                         .child(std::move(rail))
                         .child(std::move(right_wrap)));
    return into_any_element(std::move(nodes_root));
}

// ============================================================================
// 3. Profiles View (ART-WIN-04 — 主力/备用 Badges + PhoneTransfer LAN QR)
// ============================================================================

cgui::AnyElement render_profiles_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App&) {
    using namespace cgui;
    using namespace cgui::kit;

    auto toolbar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_end()
            .w_full()
            .h(px(44.0f))
            .px(px(24.0f))
            .gap(px(8.0f))
            .flex_shrink_0()
            .bg(p.canvas)
            .child(div()
                       .id("prof-btn-phone-transfer")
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
                       .border_color(p.card_border)
                       .cursor_pointer()
                       .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                       .on_click([cb = cbs.on_start_lan_qr_transfer](const ClickEvent&, Window&, App&) {
                           if (cb) cb();
                       })
                       .child(render_icon(UiIcon::PhoneTransfer, p.accent, 14.5f))
                       .child(text(tr("传到手机", "Send to Phone"))
                                  .size(px(12.0f))
                                  .weight(FontWeight::Medium)
                                  .color(p.text)
                                  .no_wrap()))
            .child(div()
                       .id("prof-btn-upd-all")
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_center()
                       .gap(px(6.0f))
                       .h(px(32.0f))
                       .px(px(14.0f))
                       .rounded(px(8.0f))
                       .bg(vm.refreshing_all_profiles ? p.accent_soft : p.card)
                       .border_1()
                       .border_color(vm.refreshing_all_profiles ? p.accent_border : p.card_border)
                       .cursor_pointer()
                       .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                       .on_click([cb = cbs.on_update_all_profiles](const ClickEvent&, Window&, App&) {
                           if (cb) cb();
                       })
                       .when(vm.refreshing_all_profiles, [&](auto& d) {
                           d.child(cclash_spinner("prof-spin-all", 12.5f, 1.8f, p.accent));
                       })
                       .child(text(vm.refreshing_all_profiles ? tr("更新中", "Updating") : tr("更新全部", "Update All"))
                                  .size(px(12.0f))
                                  .weight(FontWeight::Medium)
                                  .color(vm.refreshing_all_profiles ? p.accent : p.text)
                                  .no_wrap()))
            .child(div()
                       .id("prof-btn-import")
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_center()
                       .gap(px(5.0f))
                       .h(px(32.0f))
                       .px(px(16.0f))
                       .rounded(px(8.0f))
                       .bg(p.accent)
                       .cursor_pointer()
                       .on_click([cb = cbs.on_open_modal](const ClickEvent&, Window&, App&) {
                           if (cb) cb(UiModalState{UiModalKind::ImportProfile});
                       })
                       .child(text(tr("导入", "Import")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));

    if (vm.profiles.empty()) {
        return into_any_element(
            div()
                .flex()
                .flex_col()
                .size_full()
                .bg(p.canvas)
                .child(std::move(toolbar))
                .child(div()
                           .flex()
                           .flex_col()
                           .flex_1()
                           .min_h(px(0.0f))
                           .w_full()
                           .child(render_empty_profiles_state(cbs, p, 52.0f))));
    }

    auto make_role_pill = [&](const UiProfileItem& pr) -> AnyElement {
        const std::array<std::string_view, 2> lbls{tr("主力", "Primary"), tr("备用", "Backup")};
        const std::size_t idx = (pr.fusion_role == domain::SubscriptionFusionRole::Backup) ? 1u : 0u;
        return cclash_segmented(
            window,
            "prof-role-" + pr.id,
            lbls,
            idx,
            p,
            26.0f,
            is_zh() ? 42.0f : 56.0f,
            [id = pr.id, cb = cbs.on_set_profile_fusion_role](std::size_t sel) {
                if (cb) {
                    cb(id, sel == 0u ? domain::SubscriptionFusionRole::Primary
                                     : domain::SubscriptionFusionRole::Backup);
                }
            });
    };

    const std::size_t prof_cols = rl.columns(340.0f, 16.0f, 1, 3);
    std::vector<AnyElement> cards;
    cards.reserve(vm.profiles.size());

    for (std::size_t i = 0; i < vm.profiles.size(); ++i) {
        const auto& pr = vm.profiles[i];
        const auto hk = pr.health.kind;
        const bool is_inv = (hk == domain::ProfileHealthKind::UrlInvalid);
        const bool is_dead = (hk == domain::ProfileHealthKind::Exhausted || hk == domain::ProfileHealthKind::Expired);
        const bool is_low = (hk == domain::ProfileHealthKind::Warning);
        const bool is_err = is_inv || is_dead;

        const bool is_refreshing =
            std::find(vm.refreshing_profile_ids.begin(), vm.refreshing_profile_ids.end(), pr.id) !=
                vm.refreshing_profile_ids.end() ||
            (pr.active && vm.refreshing_profile);

        auto top_right = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
        top_right.child(make_role_pill(pr));
        if (!pr.is_local) {
            top_right.child(
                div()
                    .id(ElementId::indexed("prof-ref", i))
                    .flex()
                    .items_center()
                    .justify_center()
                    .w(px(26.0f))
                    .h(px(26.0f))
                    .rounded(px(6.0f))
                    .cursor_pointer()
                    .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                    .on_click([id = pr.id, cb = cbs.on_update_profile](const ClickEvent& ev, Window&, App&) {
                        ev.stop_propagation();
                        if (cb) cb(id);
                    })
                    .child(is_refreshing
                               ? cclash_spinner("prof-spin-" + pr.id, 13.0f, 1.8f, p.accent)
                               : into_any_element(render_icon(UiIcon::Refresh, p.text_secondary, 14.0f))));
        }
        top_right.child(
            div()
                .id(ElementId::indexed("prof-more", i))
                .flex()
                .items_center()
                .justify_center()
                .w(px(26.0f))
                .h(px(26.0f))
                .rounded(px(6.0f))
                .cursor_pointer()
                .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                .on_click([id = pr.id, nm = pr.name, url = pr.url, open_ctx = cbs.on_open_context_menu](
                              const ClickEvent& ev, Window&, App&) {
                    ev.stop_propagation();
                    if (open_ctx) {
                        open_ctx(UiContextMenuState{
                            UiContextMenuKind::Profile, id, nm, url, ev.position.x.value, ev.position.y.value});
                    }
                })
                .child(render_icon(UiIcon::MoreH, p.text_secondary, 14.0f)));

        const float frac = (pr.quota_fraction >= 0.0f) ? std::clamp(pr.quota_fraction, 0.0f, 1.0f) : 0.0f;
        const float anim_frac = animate_float(
            window, ElementId::from_string("__prof_q:" + pr.id), frac * 100.0f, std::chrono::milliseconds{220});
        const Hsla bar_col = is_dead ? p.danger : (is_low ? p.warn : p.accent);

        std::string left_meta = pr.health_badge_text;
        if (left_meta.empty() && pr.is_local) left_meta = std::string(tr("本地", "Local"));
        else if (left_meta.empty() && pr.active) left_meta = std::string(tr("使用中", "Active"));

        auto card =
            div()
                .id(ElementId::from_string("prof-card-" + pr.id))
                .animate_bounds()
                .flex()
                .flex_col()
                .justify_between()
                .w_full()
                .min_w(px(0.0f))
                .h(px(142.0f))
                .p(px(18.0f))
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(pr.active ? p.accent : (is_err ? p.danger_border : p.card_border))
                .cursor_pointer()
                .hover([hv = p.subtle.with_alpha(0.35f)](auto& s) { s.bg(hv); })
                .on_click([id = pr.id, cb = cbs.on_activate_profile](const ClickEvent&, Window&, App&) {
                    if (cb) cb(id);
                })
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .gap(px(10.0f))
                           .child(text(pr.name).size(px(15.0f)).weight(FontWeight::Bold).color(p.text).ellipsis())
                           .child(std::move(top_right)))
                .child(div()
                           .flex()
                           .flex_col()
                           .gap(px(8.0f))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .justify_between()
                                      .child(text(left_meta)
                                                 .size(px(12.0f))
                                                 .color(is_err ? p.danger : (is_low ? p.warn : p.text_secondary))
                                                 .no_wrap())
                                      .child(text(pr.quota_text)
                                                 .size(px(12.5f))
                                                 .weight(FontWeight::SemiBold)
                                                 .color(is_err ? p.danger : p.text)
                                                 .no_wrap()))
                           .child(div()
                                      .w_full()
                                      .h(px(5.0f))
                                      .rounded(px(2.5f))
                                      .bg(is_dead ? p.danger_bg : p.subtle)
                                      .overflow_hidden()
                                      .when(pr.quota_fraction >= 0.0f, [&](auto& d) {
                                          d.child(div()
                                                      .h_full()
                                                      .w(pct(std::clamp(anim_frac, 0.0f, 100.0f)))
                                                      .rounded(px(2.5f))
                                                      .bg(bar_col));
                                      })))
                .child(text(pr.updated_text).size(px(11.5f)).color(p.muted).ellipsis());

        cards.push_back(into_any_element(std::move(card)));
    }

    auto list_area =
        div()
            .id("profiles-list-area")
            .flex()
            .flex_col()
            .flex_1()
            .min_h(px(0.0f))
            .w_full()
            .px(px(24.0f))
            .py(px(12.0f))
            .bg(p.canvas)
            .overflow_y_scroll()
            .track_scroll(handles.profiles_scroll)
            .child(responsive_grid(prof_cols, px(16.0f), std::move(cards)));

    return into_any_element(
        div()
            .flex()
            .flex_col()
            .size_full()
            .bg(p.canvas)
            .child(std::move(toolbar))
            .child(std::move(list_area)));
}

} // namespace cclash::ui
