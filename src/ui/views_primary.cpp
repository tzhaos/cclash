#include "cclash/domain/text.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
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

std::string_view region_label_zh(std::string_view code) noexcept {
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

std::string_view health_headline(const domain::ProfileHealthStatus& h, bool zh) noexcept {
    if (zh && !h.headline_zh.empty()) return h.headline_zh;
    if (!zh && !h.headline_en.empty()) return h.headline_en;
    if (!h.headline_zh.empty()) return h.headline_zh;
    if (!h.headline_en.empty()) return h.headline_en;
    switch (h.kind) {
        case domain::ProfileHealthKind::Exhausted:  return tr("流量已用尽");
        case domain::ProfileHealthKind::Expired:    return tr("订阅已到期");
        case domain::ProfileHealthKind::UrlInvalid: return tr("订阅地址失效");
        case domain::ProfileHealthKind::Warning:    return tr("余量不足", "Low Quota");
        case domain::ProfileHealthKind::Healthy:    return {};
    }
    return {};
}

} // namespace

// ============================================================================
namespace {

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
            .gap(px(10.0f))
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
            .child(text(tr("导入订阅链接、本地文件或已有 Clash 配置",
                           "Import from a URL, local file, or existing Clash app"))
                       .size(px(12.5f))
                       .color(p.text_secondary)
                       .no_wrap())
            .child(div()
                       .pt(px(6.0f))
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
// 1. Overview View (CCL-01, CCL-02, CCL-14, CCL-24)
// ============================================================================

cgui::AnyElement render_overview_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState&,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app) {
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
        // CCL-14 Authoritative Subscription Health Alert Takeover Card
        std::string_view prefix = tr("流量已用尽");
        if (health_kind == domain::ProfileHealthKind::Expired) prefix = tr("订阅已到期");
        else if (health_kind == domain::ProfileHealthKind::UrlInvalid) prefix = tr("订阅地址失效");

        const std::string alert_title =
            vm.active_profile_name.empty()
                ? std::string(prefix)
                : (std::string(prefix) + " · " + vm.active_profile_name);
        std::string alert_sub =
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
                    .child(text(tr("切换备用")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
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
                       .child(text(tr("更换地址")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap()))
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
                       .child(text(tr("刷新")).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap()));

        top_bar_card = into_any_element(
            div()
                .id("ov-alert-takeover")
                .relative()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .w_full()
                .h(px(64.0f))
                .px(px(16.0f))
                .gap(px(12.0f))
                .flex_shrink_0()
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.danger_border)
                .child(div()
                           .absolute()
                           .left_0()
                           .top(px(12.0f))
                           .bottom(px(12.0f))
                           .w(px(3.0f))
                           .rounded(px(1.5f))
                           .bg(p.danger))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(12.0f))
                           .flex_1()
                           .min_w(px(0.0f))
                           .child(div()
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .w(px(20.0f))
                                      .h(px(20.0f))
                                      .flex_shrink_0()
                                      .rounded_full()
                                      .bg(p.danger.with_alpha(0.22f))
                                      .child(div().w(px(9.0f)).h(px(9.0f)).rounded_full().bg(p.danger)))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .min_w(px(0.0f))
                                      .gap(px(2.0f))
                                      .child(text(alert_title).size(px(15.0f)).weight(FontWeight::Bold).color(p.text).ellipsis())
                                      .child(text(alert_sub)
                                                 .size(px(11.5f))
                                                 .color(p.danger)
                                                 .ellipsis())))
                .child(std::move(rescue_right)));
    } else {
        // Plain-language healthy/normal status bar (CCL-01 & CCL-02): 运行中 / 待机 / 已停止
        std::string_view status_title = tr("待机");
        Hsla dot_col = p.muted;
        if (!vm.core_running) {
            status_title = tr("已停止");
            dot_col = p.danger;
        } else if (vm.system_proxy || vm.tun_enabled) {
            status_title = tr("运行中");
            dot_col = p.success;
        }

        const std::array<std::string_view, 3> mode_labels{tr("规则", "Rule"), tr("全局"), tr("直连")};
        auto mode_seg = cclash_segmented(
            window, "ov-mode-seg", mode_labels, static_cast<std::size_t>(vm.proxy_mode), p, 32.0f, 52.0f,
            [cb = cbs.on_set_proxy_mode](std::size_t idx) {
                if (cb) cb(static_cast<domain::ProxyMode>(idx));
            });

        const Hsla sys_bg = animate_color(
            window, ElementId::from_string("__ov_sys_bg"),
            vm.system_proxy ? p.success_bg : p.subtle, std::chrono::milliseconds{155});
        const Hsla sys_bd = animate_color(
            window, ElementId::from_string("__ov_sys_bd"),
            vm.system_proxy ? p.success_border : p.card_border, std::chrono::milliseconds{155});
        auto sys_pill = div()
                            .id("ov-pill-sysproxy")
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(10.0f))
                            .h(px(32.0f))
                            .px(px(12.0f))
                            .rounded(px(16.0f))
                            .bg(sys_bg)
                            .border_1()
                            .border_color(sys_bd)
                            .cursor_pointer()
                            .on_click([on = vm.system_proxy, cb = cbs.on_toggle_system_proxy](const ClickEvent&, Window&, App&) {
                                if (cb) cb(!on);
                            })
                            .child(text(tr("系统代理"))
                                       .size(px(12.0f))
                                       .weight(FontWeight::SemiBold)
                                       .color(vm.system_proxy ? p.success : p.text_secondary)
                                       .no_wrap())
                            .child(cclash_toggle(window, "ov-sw-sys", vm.system_proxy, p, p.success, cbs.on_toggle_system_proxy));

        const Hsla tun_bg = animate_color(
            window, ElementId::from_string("__ov_tun_bg"),
            vm.tun_enabled ? p.accent_soft : p.subtle, std::chrono::milliseconds{155});
        const Hsla tun_bd = animate_color(
            window, ElementId::from_string("__ov_tun_bd"),
            vm.tun_enabled ? p.accent_border : p.card_border, std::chrono::milliseconds{155});
        auto tun_pill = div()
                            .id("ov-pill-tun")
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(10.0f))
                            .h(px(32.0f))
                            .px(px(12.0f))
                            .rounded(px(16.0f))
                            .bg(tun_bg)
                            .border_1()
                            .border_color(tun_bd)
                            .cursor_pointer()
                            .on_click([on = vm.tun_enabled, cb = cbs.on_toggle_tun](const ClickEvent&, Window&, App&) {
                                if (cb) cb(!on);
                            })
                            .child(text("TUN")
                                       .size(px(12.0f))
                                       .weight(FontWeight::SemiBold)
                                       .color(vm.tun_enabled ? p.accent : p.text_secondary)
                                       .no_wrap())
                            .child(cclash_toggle(window, "ov-sw-tun", vm.tun_enabled, p, p.accent, cbs.on_toggle_tun));

        auto takeover_right = div().flex().flex_row().items_center().gap(px(10.0f));
        if (!vm.core_running) {
            takeover_right.child(div()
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
                                     .child(text(tr("启动内核")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
        }
        takeover_right.child(std::move(sys_pill)).child(std::move(tun_pill)).child(std::move(mode_seg));

        const bool is_live_active = vm.core_running && (vm.system_proxy || vm.tun_enabled);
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
            is_live_active
                ? into_any_element(
                      std::move(status_badge_dot)
                          .with_animation(
                              ElementId::from_string("__ov_live_halo"),
                              Animation{std::chrono::milliseconds{2200}}.repeat().with_easing(
                                  easing::pulsating_between(0.12f, 0.34f)),
                              [dot_col](auto& d, float alpha) { d.bg(dot_col.with_alpha(alpha)); }))
                : into_any_element(std::move(status_badge_dot));

        top_bar_card = into_any_element(
            div()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .w_full()
                .h(px(64.0f))
                .px(px(16.0f))
                .flex_shrink_0()
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.card_border)
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(12.0f))
                           .flex_1()
                           .min_w(px(0.0f))
                           .child(std::move(status_dot_el))
                           .child(text(status_title).size(px(15.0f)).weight(FontWeight::Bold).color(p.text).ellipsis()))
                .child(std::move(takeover_right)));
    }

    // Middle Band
    const bool stack_mid = (rl.content_w < 620.0f);
    const float mid_h = std::clamp(144.0f + std::max(0.0f, rl.viewport_h - 680.0f) * 0.24f, 144.0f, 228.0f);
    const std::string conn_link_str = std::to_string(vm.active_connections_count) + " " + std::string{tr("连接")};
    const std::string cumul_str = std::string{tr("累计")} + " " + vm.total_traffic;

    auto traffic_card =
        div()
            .flex()
            .flex_col()
            .when(!stack_mid, [](auto& d) { d.flex_1().min_w(px(0.0f)); })
            .when(stack_mid, [](auto& d) { d.w_full(); })
            .h(px(mid_h))
            .px(px(16.0f))
            .pt(px(12.0f))
            .pb(px(10.0f))
            .gap(px(6.0f))
            .rounded(px(12.0f))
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
                                  .items_baseline()
                                  .gap(px(14.0f))
                                  .child(text("↓ " + vm.download_speed)
                                             .size(px(15.0f))
                                             .weight(FontWeight::Bold)
                                             .color(is_quota_dead ? p.muted : p.accent)
                                             .no_wrap())
                                  .child(text("↑ " + vm.upload_speed)
                                             .size(px(12.5f))
                                             .weight(FontWeight::Medium)
                                             .color(is_quota_dead ? p.muted : p.text_secondary)
                                             .no_wrap()))
                       .child(div()
                                  .flex()
                                  .flex_col()
                                  .items_end()
                                  .gap(px(2.0f))
                                  .child(div()
                                             .id("ov-jump-conns")
                                             .flex()
                                             .flex_row()
                                             .items_center()
                                             .gap(px(2.0f))
                                             .cursor_pointer()
                                             .on_click([cb = cbs.on_select_tab](const ClickEvent&, Window&, App&) {
                                                 if (cb) cb(UiTab::Connections);
                                             })
                                             .child(text(conn_link_str)
                                                        .size(px(11.5f))
                                                        .weight(FontWeight::Medium)
                                                        .color(is_quota_dead ? p.muted : p.accent)
                                                        .no_wrap())
                                             .child(render_icon(UiIcon::ChevronRight, is_quota_dead ? p.muted : p.accent, 14.0f)))
                                  .child(text(cumul_str)
                                             .size(px(11.0f))
                                             .color(p.muted)
                                             .no_wrap())))
            .child(render_sparkline(vm.traffic_history, vm.sparkline_peak_label, p, is_quota_dead));

    auto chain_row_1 =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .flex_1()
            .px(px(16.0f))
            .gap(px(12.0f))
            .child(text(tr("出口地址")).size(px(12.5f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap())
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .min_w(px(0.0f))
                       .child(is_quota_dead
                                  ? text(tr("不可用")).size(px(12.0f)).color(p.muted).no_wrap()
                                  : text(vm.exit_ip_text)
                                        .size(px(12.0f))
                                        .color(p.text)
                                        .ellipsis())
                       .child(div()
                                  .id("ov-refresh-ip")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(26.0f))
                                  .h(px(26.0f))
                                  .flex_shrink_0()
                                  .rounded(px(6.0f))
                                  .bg(p.subtle)
                                  .cursor_pointer()
                                  .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_refresh_exit_ip](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(vm.refreshing_exit_ip
                                             ? cclash_spinner("ov-spin-ip", 13.0f, 1.8f, p.accent)
                                             : into_any_element(render_icon(UiIcon::Refresh, p.text_secondary, 14.0f)))));

    const float qfrac = is_quota_dead ? 1.0f : std::clamp(vm.active_profile_quota_fraction, 0.0f, 1.0f);
    const float anim_qfrac = animate_float(window, "__ov_qfrac", qfrac, std::chrono::milliseconds{220});
    const bool is_warn_q = (health_kind == domain::ProfileHealthKind::Warning);
    const Hsla qbar_col = is_quota_dead ? p.danger : (is_warn_q ? p.warn : p.accent);
    const Hsla qtxt_col = is_quota_dead ? p.danger : (is_warn_q ? p.warn : p.text_secondary);

    auto sub_meta_line = div()
                             .flex()
                             .flex_row()
                             .items_center()
                             .justify_end()
                             .w_full()
                             .gap(px(8.0f))
                             .child(div()
                                        .min_w(px(0.0f))
                                        .overflow_hidden()
                                        .child(text(vm.active_profile_name)
                                                   .size(px(12.5f))
                                                   .weight(FontWeight::SemiBold)
                                                   .color(p.text)
                                                   .ellipsis()));
    if (!vm.active_profile_expiry_text.empty()) {
        sub_meta_line.child(div()
                                .flex_shrink_0()
                                .child(text(vm.active_profile_expiry_text)
                                           .size(px(11.0f))
                                           .color(p.muted)
                                           .no_wrap()));
    }

    auto sub_quota_line =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_end()
            .gap(px(10.0f))
            .child(div()
                       .w(px(116.0f))
                       .h(px(6.0f))
                       .flex_shrink_0()
                       .rounded(px(3.0f))
                       .bg(is_quota_dead ? p.danger_bg : p.subtle)
                       .overflow_hidden()
                       .child(div().h_full().w(pct(std::clamp(anim_qfrac, 0.0f, 1.0f) * 100.0f)).rounded(px(3.0f)).bg(qbar_col)))
            .child(text(vm.active_profile_quota_text)
                       .size(px(11.0f))
                       .weight((is_quota_dead || is_warn_q) ? FontWeight::SemiBold : FontWeight::Normal)
                       .color(qtxt_col)
                       .no_wrap());

    auto chain_row_2 =
        div()
            .id("ov-chain-sub")
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .flex_1()
            .px(px(16.0f))
            .gap(px(12.0f))
            .cursor_pointer()
            .hover([hv = p.subtle.with_alpha(0.5f)](auto& s) { s.bg(hv); })
            .on_click([cb = cbs.on_select_tab](const ClickEvent&, Window&, App&) {
                if (cb) cb(UiTab::Profiles);
            })
            .child(text(tr("当前订阅")).size(px(12.5f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap())
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_end()
                       .flex_1()
                       .gap(px(8.0f))
                       .min_w(px(0.0f))
                       .child(div()
                                  .flex()
                                  .flex_col()
                                  .items_end()
                                  .flex_1()
                                  .gap(px(5.0f))
                                  .min_w(px(0.0f))
                                  .child(std::move(sub_meta_line))
                                  .child(std::move(sub_quota_line)))
                       .child(div()
                                  .id("ov-refresh-sub")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(26.0f))
                                  .h(px(26.0f))
                                  .flex_shrink_0()
                                  .rounded(px(6.0f))
                                  .bg(p.subtle)
                                  .cursor_pointer()
                                  .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_refresh_active_profile](const ClickEvent& ev, Window&, App&) {
                                      ev.stop_propagation();
                                      if (cb) cb();
                                  })
                                  .child(vm.refreshing_profile
                                             ? cclash_spinner("ov-spin-sub", 13.0f, 1.8f, p.accent)
                                             : into_any_element(render_icon(UiIcon::Refresh, p.text_secondary, 14.0f)))));

    auto chain_card =
        div()
            .flex()
            .flex_col()
            .when(!stack_mid, [](auto& d) { d.flex_1().min_w(px(0.0f)); })
            .when(stack_mid, [](auto& d) { d.w_full(); })
            .h(px(mid_h))
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(is_sub_alert ? p.danger_border : p.card_border)
            .overflow_hidden()
            .child(std::move(chain_row_1))
            .child(div().h(px(1.0f)).mx(px(16.0f)).bg(p.divider))
            .child(std::move(chain_row_2));

    auto mid_band = div()
                        .flex()
                        .when(!stack_mid, [](auto& d) { d.flex_row(); })
                        .when(stack_mid, [](auto& d) { d.flex_col(); })
                        .w_full()
                        .gap(px(14.0f))
                        .flex_shrink_0()
                        .child(std::move(traffic_card))
                        .child(std::move(chain_card));

    // Bottom Section: Policy Groups
    const std::string ov_test_lbl =
        vm.speedtest_running
            ? ((vm.speedtest_total > 0)
                   ? (std::string{tr("测速中 ", "Testing ")} + std::to_string(vm.speedtest_completed) + "/" +
                      std::to_string(vm.speedtest_total))
                   : std::string{tr("测速中", "Testing")})
            : std::string{tr("测速")};

    auto pg_header =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .pt(px(8.0f))
            .child(text(tr("策略组")).size(px(13.5f)).weight(FontWeight::Bold).color(p.text).no_wrap())
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(div()
                                  .id("ov-test-all")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(6.0f))
                                  .h(px(28.0f))
                                  .px(px(12.0f))
                                  .rounded(px(7.0f))
                                  .bg(vm.speedtest_running ? p.accent_soft : p.card)
                                  .border_1()
                                  .border_color(vm.speedtest_running ? p.accent_border : p.card_border)
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_test_all_groups](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(vm.speedtest_running
                                             ? cclash_spinner("ov-spin-test", 13.0f, 1.8f, p.accent)
                                             : into_any_element(render_icon(UiIcon::Bolt, p.accent, 14.0f)))
                                  .child(text(ov_test_lbl)
                                             .size(px(12.0f))
                                             .weight(vm.speedtest_running ? FontWeight::SemiBold : FontWeight::Medium)
                                             .color(vm.speedtest_running ? p.accent : p.text)
                                             .no_wrap()))
                       .child(div()
                                  .id("ov-all-nodes")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(4.0f))
                                  .h(px(28.0f))
                                  .px(px(12.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.subtle)
                                  .cursor_pointer()
                                  .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_select_tab](const ClickEvent&, Window&, App&) {
                                      if (cb) cb(UiTab::Nodes);
                                  })
                                  .child(text(tr("全部")).size(px(12.0f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap())
                                  .child(render_icon(UiIcon::ChevronRight, p.muted, 14.0f))));

    const std::size_t pg_cols = rl.columns(248.0f, 12.0f, 2, 4);
    const std::size_t show_count = std::min<std::size_t>(vm.groups.size(), pg_cols * 2u);
    std::vector<AnyElement> pg_cards;
    pg_cards.reserve(show_count);
    for (std::size_t idx = 0; idx < show_count; ++idx) {
        const auto& g = vm.groups[idx];
        const bool is_act = !is_quota_dead && (g.name == vm.selected_group);

        const std::string_view grp_disp = g.display_name.empty() ? std::string_view{g.name} : std::string_view{g.display_name};
        auto top_left = div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(8.0f))
                            .min_w(px(0.0f))
                            .child(text(grp_disp).size(px(13.0f)).weight(FontWeight::SemiBold).color(p.text).ellipsis());
        if (g.is_managed) {
            top_left.child(status_pill(tr("托管", "Managed"), p.accent_soft, p.accent, p.accent_border, p, false, 18.0f, 6.0f, 4.0f, 10.0f));
        } else if (g.is_auto) {
            top_left.child(div()
                               .flex()
                               .items_center()
                               .justify_center()
                               .h(px(18.0f))
                               .px(px(6.0f))
                               .rounded(px(4.0f))
                               .bg(p.subtle)
                               .child(text(tr("自动")).size(px(10.0f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap()));
        }

        const bool is_to = is_quota_dead || (g.now_delay_ms < 0);
        auto delay_el = is_to
                            ? text(tr("超时")).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.danger).no_wrap()
                            : text(format_delay(g.now_delay_ms))
                                  .size(px(11.5f))
                                  .weight(FontWeight::SemiBold)
                                  .color(latency_color(g.now_delay_ms, p))
                                  .no_wrap();

        const Hsla card_bg = animate_color(
            window, ElementId::from_string("__ov_gbg:" + g.name),
            is_act ? p.accent_soft : p.card, std::chrono::milliseconds{155});
        const Hsla card_bd = animate_color(
            window, ElementId::from_string("__ov_gbd:" + g.name),
            is_act ? p.accent : p.card_border, std::chrono::milliseconds{155});
        auto card = div()
                        .id(ElementId::from_string("ov-grp-" + g.name))
                        .animate_bounds()
                        .flex()
                        .flex_col()
                        .justify_between()
                        .w_full()
                        .min_w(px(0.0f))
                        .h(px(68.0f))
                        .px(px(14.0f))
                        .py(px(11.0f))
                        .rounded(px(11.0f))
                        .bg(card_bg)
                        .border_1()
                        .border_color(card_bd)
                        .cursor_pointer()
                        .hover([hv = is_act ? p.accent_soft : p.subtle.with_alpha(0.55f)](auto& s) { s.bg(hv); })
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
                                   .gap(px(6.0f))
                                   .child(std::move(top_left))
                                   .child(std::move(delay_el)))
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
                                              .child(region_badge(g.now_region_code, p, is_act))
                                              .child(text(g.now_node)
                                                         .size(px(12.0f))
                                                         .weight(is_act ? FontWeight::Medium : FontWeight::Normal)
                                                         .color(is_quota_dead ? p.muted : p.text_secondary)
                                                         .ellipsis()))
                                   .child(render_icon(UiIcon::ChevronRight, is_act ? p.accent : p.muted, 14.0f)));
        pg_cards.push_back(into_any_element(std::move(card)));
    }
    auto pg_grid = responsive_grid(pg_cols, px(14.0f), std::move(pg_cards));

    (void)app;
    return into_any_element(
        div()
            .id("view-overview")
            .flex()
            .flex_col()
            .size_full()
            .px(px(24.0f))
            .py(px(22.0f))
            .gap(px(16.0f))
            .bg(p.canvas)
            .overflow_y_scroll()
            .child(std::move(top_bar_card))
            .child(std::move(mid_band))
            .child(std::move(pg_header))
            .child(std::move(pg_grid)));
}

// ============================================================================
// 2. Nodes View (CCL-03)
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

    const std::array<std::string_view, 3> mode_labels{tr("规则", "Rule"), tr("全局"), tr("直连")};
    auto mode_seg = cclash_segmented(
        window, "nodes-mode-seg", mode_labels, static_cast<std::size_t>(vm.proxy_mode), p, 28.0f, 48.0f,
        [cb = cbs.on_set_proxy_mode](std::size_t idx) {
            if (cb) cb(static_cast<domain::ProxyMode>(idx));
        });

    std::string_view sort_lbl = tr("默认");
    if (vm.sort_mode == domain::SortMode::Latency) sort_lbl = tr("延迟");
    else if (vm.sort_mode == domain::SortMode::Name) sort_lbl = tr("名称");

    const float search_w = std::clamp(rl.content_w * 0.215f, 136.0f, 240.0f);

    const std::string nodes_test_lbl =
        vm.speedtest_running
            ? ((vm.speedtest_total > 0)
                   ? (std::string{tr("测速中 ", "Testing ")} + std::to_string(vm.speedtest_completed) + "/" +
                      std::to_string(vm.speedtest_total))
                   : std::string{tr("测速中", "Testing")})
            : std::string{tr("测速")};

    auto toolbar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(40.0f))
            .px(px(24.0f))
            .flex_shrink_0()
            .bg(p.canvas)
            .border_b_1()
            .border_color(p.divider)
            .child(std::move(mode_seg))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(div()
                                  .w(px(search_w))
                                  .child(SearchField{"nodes-search", handles.nodes_search, std::string{tr("搜索节点...")}}
                                             .small()
                                             .h(px(28.0f))))
                       .child(div()
                                  .id("nodes-sort-btn")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(5.0f))
                                  .h(px(28.0f))
                                  .px(px(10.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.card)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_cycle_sort_mode](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(render_icon(UiIcon::SortUp, p.text_secondary, 14.0f))
                                  .child(text(sort_lbl).size(px(11.5f)).weight(FontWeight::Medium).color(p.text).no_wrap()))
                       .child(div()
                                  .id("nodes-hide-to")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(28.0f))
                                  .h(px(28.0f))
                                  .rounded(px(7.0f))
                                  .bg(animate_color(
                                      window, ElementId::from_string("__nd_hide_bg"),
                                      vm.hide_timeout_nodes ? p.accent_soft : p.card,
                                      std::chrono::milliseconds{145}))
                                  .border_1()
                                  .border_color(animate_color(
                                      window, ElementId::from_string("__nd_hide_bd"),
                                      vm.hide_timeout_nodes ? p.accent_border : p.card_border,
                                      std::chrono::milliseconds{145}))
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
                                  .gap(px(6.0f))
                                  .h(px(28.0f))
                                  .px(px(12.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.accent_soft)
                                  .border_1()
                                  .border_color(animate_color(
                                      window, ElementId::from_string("__nd_test_bd"),
                                      vm.speedtest_running ? p.accent : p.accent_border,
                                      std::chrono::milliseconds{150}))
                                  .cursor_pointer()
                                  .on_click([grp = vm.selected_group, on_view = cbs.on_test_active_view,
                                             on_grp = cbs.on_test_group_latency](
                                                const ClickEvent&, Window&, App&) {
                                      if (on_view) on_view();
                                      else if (on_grp) on_grp(grp);
                                  })
                                  .child(vm.speedtest_running
                                             ? cclash_spinner("nodes-spin-btn", 13.0f, 1.8f, p.accent)
                                             : into_any_element(render_icon(UiIcon::Bolt, p.accent, 14.0f)))
                                  .child(text(nodes_test_lbl)
                                             .size(px(11.5f))
                                             .weight(FontWeight::SemiBold)
                                             .color(p.accent)
                                             .no_wrap())));

    // Responsive Left Policy Group Rail
    const float rail_w = std::clamp(rl.viewport_w * 0.204f, 176.0f, 236.0f);
    auto rail = div()
                    .id("nodes-group-rail")
                    .flex()
                    .flex_col()
                    .w(px(rail_w))
                    .h_full()
                    .flex_shrink_0()
                    .pl(px(12.0f))
                    .pr(px(10.0f))
                    .py(px(12.0f))
                    .gap(px(6.0f))
                    .bg(p.sidebar)
                    .border_r_1()
                    .border_color(p.divider)
                    .overflow_y_scroll()
                    .track_scroll(handles.nodes_rail_scroll);

    const UiGroupItem* active_grp = vm.groups.empty() ? nullptr : &vm.groups.front();
    std::string primary_selector_name;
    for (const auto& g : vm.groups) {
        if (!g.is_auto && !g.is_managed) {
            primary_selector_name = g.name;
            break;
        }
    }
    const bool primary_lock_on =
        (vm.settings.region_lock_scope != domain::RegionLockScope::Off) &&
        !vm.settings.primary_locked_region.empty();

    for (std::size_t i = 0; i < vm.groups.size(); ++i) {
        const auto& g = vm.groups[i];
        const bool sel = (g.name == vm.selected_group) || (vm.selected_group.empty() && i == 0);
        if (sel) active_grp = &g;
        const bool is_primary_locked = primary_lock_on && (g.name == primary_selector_name);

        auto rail_title = div()
                              .flex()
                              .flex_row()
                              .items_center()
                              .gap(px(5.0f))
                              .min_w(px(0.0f))
                              .child(text(g.display_name.empty() ? std::string_view{g.name} : std::string_view{g.display_name})
                                         .size(px(12.5f))
                                         .weight(sel ? FontWeight::SemiBold : FontWeight::Medium)
                                         .color(sel ? p.text : p.text_secondary)
                                         .ellipsis());
        if (g.is_managed) {
            rail_title.child(status_pill(tr("托管", "Managed"), p.accent_soft, p.accent, p.accent_border, p, false, 16.0f, 5.0f, 4.0f, 9.5f));
        } else if (g.is_auto) {
            rail_title.child(status_pill(tr("自动"), p.subtle, p.text_secondary, std::nullopt, p, false, 16.0f, 5.0f, 4.0f, 9.5f));
        }

        AnyElement rail_sub;
        if (is_primary_locked) {
            const std::string_view lock_reg_lbl = region_label_zh(vm.settings.primary_locked_region);
            const std::string sub_txt =
                is_zh()
                    ? ("已锁" + std::string{lock_reg_lbl} + " · " + g.now_node)
                    : ("Locked " + std::string{lock_reg_lbl} + " · " + g.now_node);
            rail_sub = into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(5.0f))
                    .min_w(px(0.0f))
                    .child(region_flag(vm.settings.primary_locked_region, p, 14.0f, 10.0f))
                    .child(text(sub_txt).size(px(11.0f)).color(p.accent).ellipsis()));
        } else {
            rail_sub = into_any_element(
                text(g.now_node)
                    .size(px(11.0f))
                    .color(sel ? p.accent : p.muted)
                    .ellipsis());
        }

        const Hsla rail_bg = animate_color(
            window, ElementId::indexed("__nd_rbg", i),
            sel ? p.nav_active : transparent_black(), std::chrono::milliseconds{145});
        auto item = div()
                        .id(ElementId::indexed("nodes-rail-g", i))
                        .relative()
                        .flex()
                        .flex_col()
                        .justify_center()
                        .w_full()
                        .h(px(50.0f))
                        .px(px(12.0f))
                        .gap(px(3.0f))
                        .flex_shrink_0()
                        .rounded(px(8.0f))
                        .bg(rail_bg)
                        .cursor_pointer()
                        .when(!sel, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                        .on_click([gname = g.name, cb = cbs.on_select_group](const ClickEvent&, Window&, App&) {
                            if (cb) cb(gname);
                        })
                        .child(div()
                                   .flex()
                                   .flex_row()
                                   .items_center()
                                   .justify_between()
                                   .gap(px(4.0f))
                                   .child(std::move(rail_title))
                                   .child(text(format_delay(g.now_delay_ms))
                                              .size(px(11.0f))
                                              .weight(FontWeight::SemiBold)
                                              .color(latency_color(g.now_delay_ms, p))
                                              .no_wrap()))
                        .child(std::move(rail_sub));
        if (sel) {
            item.child(div()
                           .absolute()
                           .left_0()
                           .top(px(11.0f))
                           .w(px(3.0f))
                           .h(px(28.0f))
                           .rounded(px(1.5f))
                           .bg(p.accent));
        }
        rail.child(std::move(item));
    }

    // Right Node Canvas: region filter/lock pills + responsive node cards
    std::vector<UiNodeCard> all_nodes = active_grp ? active_grp->nodes : std::vector<UiNodeCard>{};
    const bool is_sticky_group = active_grp && (active_grp->name == "固定地区");

    std::vector<std::string> reg_order;
    ankerl::unordered_dense::map<std::string, std::size_t> reg_counts;
    for (const auto& n : all_nodes) {
        if (n.region_code.empty()) continue;
        auto [it, inserted] = reg_counts.try_emplace(n.region_code, 0u);
        if (inserted) reg_order.push_back(n.region_code);
        ++it->second;
    }

    auto pills_left = div().flex().flex_row().flex_wrap().items_center().flex_1().min_w(px(0.0f)).gap(px(8.0f));
    auto pills_row = div()
                         .flex()
                         .flex_row()
                         .items_center()
                         .justify_between()
                         .w_full()
                         .flex_shrink_0()
                         .gap(px(10.0f));

    if (is_sticky_group) {
        pills_left.child(text(tr("锁定地区", "Lock Region"))
                             .size(px(11.5f))
                             .weight(FontWeight::SemiBold)
                             .color(p.text_secondary)
                             .no_wrap());
        std::vector<std::pair<std::string, std::size_t>> sticky_opts = vm.sticky_regions;
        if (sticky_opts.empty()) {
            for (const auto& code : reg_order) {
                sticky_opts.emplace_back(code, reg_counts[code]);
            }
        }
        const std::string active_sticky =
            !vm.settings.sticky_target_region.empty()
                ? vm.settings.sticky_target_region
                : (!active_grp->now_region_code.empty()
                       ? active_grp->now_region_code
                       : (!sticky_opts.empty() ? sticky_opts.front().first : std::string{}));

        for (const auto& [code, cnt] : sticky_opts) {
            const bool act = domain::iequals(active_sticky, code);
            const std::string lbl = std::string{region_label_zh(code)} + " " + std::to_string(cnt);
            const Hsla pill_bg = animate_color(
                window, ElementId::from_string("__nd_stk_bg:" + code),
                act ? p.accent_soft : p.card, std::chrono::milliseconds{145});
            const Hsla pill_bd = animate_color(
                window, ElementId::from_string("__nd_stk_bd:" + code),
                act ? p.accent_border : p.card_border, std::chrono::milliseconds{145});
            pills_left.child(
                div()
                    .id("nodes-sticky-" + code)
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_center()
                    .gap(px(5.0f))
                    .h(px(26.0f))
                    .px(px(9.0f))
                    .rounded(px(13.0f))
                    .bg(pill_bg)
                    .border_1()
                    .border_color(pill_bd)
                    .cursor_pointer()
                    .when(!act, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                    .on_click([code, cb = cbs.on_set_sticky_target_region](const ClickEvent&, Window&, App&) {
                        if (cb) cb(code);
                    })
                    .child(region_flag(code, p, 15.0f, 11.0f))
                    .child(text(lbl)
                               .size(px(11.5f))
                               .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                               .color(act ? p.accent : p.text_secondary)
                               .no_wrap()));
        }

        const bool cross_on = (vm.settings.region_lock_scope == domain::RegionLockScope::CrossSubscription);
        const std::string scope_lbl =
            cross_on
                ? (is_zh()
                       ? ("跨订阅守护 · " + std::to_string(std::max<std::uint32_t>(1u, vm.region_lock_sub_count)) + " 订阅")
                       : ("Cross-Sub · " + std::to_string(std::max<std::uint32_t>(1u, vm.region_lock_sub_count)) + " subs"))
                : std::string{tr("当前订阅守护", "Current Sub Guard")};
        auto sticky_right = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
        if (!active_grp->fixed_node.empty()) {
            sticky_right.child(
                div()
                    .id("nodes-clear-fixed-sticky")
                    .flex()
                    .items_center()
                    .justify_center()
                    .h(px(24.0f))
                    .px(px(9.0f))
                    .rounded(px(6.0f))
                    .bg(p.card)
                    .border_1()
                    .border_color(p.accent_border)
                    .cursor_pointer()
                    .hover([hv = p.accent_soft](auto& s) { s.bg(hv); })
                    .on_click([gn = active_grp->name, cb = cbs.on_clear_fixed_node](const ClickEvent&, Window&, App&) {
                        if (cb) cb(gn);
                    })
                    .child(text(tr("恢复自动", "Restore Auto"))
                               .size(px(11.0f))
                               .weight(FontWeight::SemiBold)
                               .color(p.accent)
                               .no_wrap()));
        }
        sticky_right.child(status_pill(scope_lbl, p.accent_soft, p.accent, p.accent_border, p, false, 24.0f, 9.0f, 6.0f, 11.0f));
        pills_row
            .child(std::move(pills_left))
            .child(std::move(sticky_right));
    } else {
        auto make_flt_pill = [&](std::string_view id, std::string label, std::string code, bool act) {
            const bool has_flag = !code.empty();
            const std::string anim_key = std::string(id);
            const Hsla pill_bg = animate_color(
                window, ElementId::from_string("__nd_flt_bg:" + anim_key),
                act ? p.accent_soft : p.card, std::chrono::milliseconds{145});
            const Hsla pill_bd = animate_color(
                window, ElementId::from_string("__nd_flt_bd:" + anim_key),
                act ? p.accent_border : p.card_border, std::chrono::milliseconds{145});
            auto pill = div()
                            .id(id)
                            .flex()
                            .flex_row()
                            .items_center()
                            .justify_center()
                            .gap(px(5.0f))
                            .h(px(26.0f))
                            .px(px(has_flag ? 9.0f : 10.0f))
                            .rounded(px(13.0f))
                            .bg(pill_bg)
                            .border_1()
                            .border_color(pill_bd)
                            .cursor_pointer()
                            .when(!act, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); });
            if (has_flag) {
                pill.child(region_flag(code, p, 15.0f, 11.0f));
            }
            pill.on_click([code = std::move(code), cb = cbs.on_set_region_filter](const ClickEvent&, Window&, App&) {
                if (cb) cb(code);
            });
            pill.child(text(std::move(label))
                           .size(px(11.5f))
                           .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                           .color(act ? p.accent : p.text_secondary)
                           .no_wrap());
            return pill;
        };

        pills_left.child(make_flt_pill(
            "nodes-flt-all",
            std::string{tr("全部")} + " " + std::to_string(all_nodes.size()),
            {},
            vm.region_filter.empty()));
        for (const auto& code : reg_order) {
            std::string lbl = std::string{region_label_zh(code)} + " " + std::to_string(reg_counts[code]);
            pills_left.child(make_flt_pill(
                "nodes-flt-" + code,
                std::move(lbl),
                code,
                vm.region_filter == code));
        }

        pills_row.child(std::move(pills_left));

        if (active_grp && active_grp->is_auto && !active_grp->fixed_node.empty()) {
            pills_row.child(
                div()
                    .id("nodes-clear-fixed")
                    .flex()
                    .items_center()
                    .justify_center()
                    .h(px(26.0f))
                    .px(px(10.0f))
                    .flex_shrink_0()
                    .rounded(px(7.0f))
                    .bg(p.card)
                    .border_1()
                    .border_color(p.accent_border)
                    .cursor_pointer()
                    .hover([hv = p.accent_soft](auto& s) { s.bg(hv); })
                    .on_click([gn = active_grp->name, cb = cbs.on_clear_fixed_node](const ClickEvent&, Window&, App&) {
                        if (cb) cb(gn);
                    })
                    .child(text(tr("恢复自动", "Restore Auto"))
                               .size(px(11.5f))
                               .weight(FontWeight::SemiBold)
                               .color(p.accent)
                               .no_wrap()));
        }

        const bool can_quick_lock =
            active_grp &&
            !active_grp->is_auto &&
            !active_grp->is_managed &&
            (vm.settings.region_lock_scope != domain::RegionLockScope::Off) &&
            (!vm.region_filter.empty() || !vm.settings.primary_locked_region.empty());
        if (can_quick_lock) {
            const std::string target_reg =
                !vm.region_filter.empty() ? vm.region_filter : vm.settings.primary_locked_region;
            const bool is_locked = domain::iequals(vm.settings.primary_locked_region, target_reg);
            const std::string_view rlbl = region_label_zh(target_reg);
            const std::string btn_lbl =
                is_zh()
                    ? (std::string(is_locked ? "已锁" : "锁定") + std::string{rlbl})
                    : (std::string(is_locked ? "Locked " : "Lock ") + std::string{rlbl});
            pills_row.child(
                div()
                    .id("nodes-quick-lock")
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_center()
                    .gap(px(5.0f))
                    .h(px(26.0f))
                    .px(px(10.0f))
                    .flex_shrink_0()
                    .rounded(px(7.0f))
                    .bg(animate_color(
                        window, ElementId::from_string("__nd_qlk_bg"),
                        is_locked ? p.accent_soft : p.card, std::chrono::milliseconds{145}))
                    .border_1()
                    .border_color(animate_color(
                        window, ElementId::from_string("__nd_qlk_bd"),
                        is_locked ? p.accent_border : p.card_border, std::chrono::milliseconds{145}))
                    .cursor_pointer()
                    .on_click([target_reg, cb = cbs.on_toggle_primary_region_lock](const ClickEvent&, Window&, App&) {
                        if (cb) cb(target_reg);
                    })
                    .child(render_icon(UiIcon::ShieldCheck, is_locked ? p.accent : p.text_secondary, 12.5f))
                    .child(text(btn_lbl)
                               .size(px(11.5f))
                               .weight(is_locked ? FontWeight::SemiBold : FontWeight::Medium)
                               .color(is_locked ? p.accent : p.text)
                               .no_wrap()));
        }
    }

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
            if (!domain::icontains(n.display_name, q) &&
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
    const std::size_t node_cols = grid_rl.columns(168.0f, 12.0f, 2, 5);
    std::vector<AnyElement> node_cards;
    node_cards.reserve(filtered.size());
    for (std::size_t idx = 0; idx < filtered.size(); ++idx) {
        const auto& n = filtered[idx];
        const bool is_to = (n.delay_ms < 0);
        const std::string& shown_name = n.display_name.empty() ? n.name : n.display_name;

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
                           .gap(px(6.0f))
                           .min_w(px(0.0f))
                           .child(region_badge(n.region_code, p, n.selected))
                           .child(text(shown_name)
                                      .size(px(12.0f))
                                      .weight(n.selected ? FontWeight::SemiBold : FontWeight::Medium)
                                      .color(is_to ? p.muted : p.text)
                                      .ellipsis()));
        if (n.selected) {
            top_row.child(div().w(px(6.0f)).h(px(6.0f)).flex_shrink_0().rounded_full().bg(p.accent));
        }

        const bool is_testing =
            std::find(vm.testing_nodes.begin(), vm.testing_nodes.end(), n.name) != vm.testing_nodes.end();

        AnyElement delay_pill;
        if (is_testing) {
            delay_pill = into_any_element(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_center()
                    .gap(px(4.5f))
                    .h(px(20.0f))
                    .px(px(7.0f))
                    .flex_shrink_0()
                    .rounded(px(5.0f))
                    .bg(p.accent_soft)
                    .border_1()
                    .border_color(p.accent_border)
                    .child(cclash_spinner("nd-spin-" + n.name, 10.5f, 1.55f, p.accent))
                    .child(text(tr("测速中", "Testing"))
                               .size(px(10.0f))
                               .weight(FontWeight::SemiBold)
                               .color(p.accent)
                               .no_wrap()));
        } else {
            auto delay_txt = text(format_delay(n.delay_ms))
                                 .size(px(10.5f))
                                 .weight(FontWeight::SemiBold)
                                 .color(latency_color(n.delay_ms, p))
                                 .no_wrap();
            delay_pill = into_any_element(
                div()
                    .id(ElementId::from_string("nd-ping-" + n.name))
                    .flex()
                    .items_center()
                    .justify_center()
                    .h(px(20.0f))
                    .px(px(7.0f))
                    .flex_shrink_0()
                    .rounded(px(5.0f))
                    .bg(p.subtle)
                    .cursor_pointer()
                    .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                    .on_click([nname = n.name, on_test = cbs.on_test_single_node](
                                  const ClickEvent& ev, Window&, App&) {
                        ev.stop_propagation();
                        if (on_test) on_test(nname);
                    })
                    .child(std::move(delay_txt)));
        }

        const Hsla card_bg = animate_color(
            window, ElementId::from_string("__nd_bg:" + n.name),
            n.selected ? p.accent_soft : p.card, std::chrono::milliseconds{150});
        const Hsla card_bd = animate_color(
            window, ElementId::from_string("__nd_bd:" + n.name),
            n.selected ? p.accent : p.card_border, std::chrono::milliseconds{150});

        auto card =
            div()
                .id(ElementId::from_string("nd-card-" + n.name))
                .animate_bounds()
                .flex()
                .flex_col()
                .justify_between()
                .w_full()
                .min_w(px(0.0f))
                .h(px(54.0f))
                .px(px(10.0f))
                .py(px(8.0f))
                .rounded(px(9.0f))
                .bg(card_bg)
                .border_1()
                .border_color(card_bd)
                .cursor_pointer()
                .hover([hv = n.selected ? p.accent_soft : p.subtle.with_alpha(0.55f)](auto& s) { s.bg(hv); })
                .on_click([gname, nname = n.name, cb = cbs.on_select_node](const ClickEvent&, Window&, App&) {
                    if (cb) cb(gname, nname);
                })
                .on_mouse_down([nname = n.name, dname = shown_name, open_ctx = cbs.on_open_context_menu](
                                   const MouseDownEvent& ev, Window&, App&) {
                    if (ev.button == MouseButton::Right && open_ctx) {
                        open_ctx(UiContextMenuState{
                            UiContextMenuKind::Node, nname, dname, {}, ev.position.x.value, ev.position.y.value});
                    }
                })
                .child(std::move(top_row))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .gap(px(6.0f))
                           .child(text(n.protocol)
                                      .size(px(10.0f))
                                      .color(p.muted)
                                      .ellipsis())
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap(px(4.0f))
                                      .flex_shrink_0()
                                      .when(n.is_backup_sub, [&](auto& d) {
                                          d.child(status_pill(tr("备用订阅", "Backup Sub"), p.subtle, p.text_secondary, p.card_border, p, false, 18.0f, 5.0f, 4.0f, 9.5f));
                                      })
                                      .child(std::move(delay_pill))));
        if (is_testing) {
            node_cards.push_back(into_any_element(
                std::move(card).with_animation(
                    ElementId::from_string("__nd_pulse:" + n.name),
                    Animation{std::chrono::milliseconds{1100}}.repeat().with_easing(easing::pulsating_between(0.32f, 0.92f)),
                    [accent = p.accent](auto& d, float alpha) {
                        d.border_color(accent.with_alpha(alpha));
                    })));
        } else {
            node_cards.push_back(into_any_element(std::move(card)));
        }
    }
    auto grid = responsive_grid(node_cols, px(12.0f), std::move(node_cards));

    auto right_canvas = div()
                            .id("nodes-grid-canvas")
                            .flex()
                            .flex_col()
                            .flex_1()
                            .min_w(px(0.0f))
                            .h_full()
                            .pl(px(16.0f))
                            .pr(px(24.0f))
                            .py(px(14.0f))
                            .gap(px(12.0f))
                            .bg(p.canvas)
                            .overflow_y_scroll()
                            .track_scroll(handles.nodes_grid_scroll)
                            .child(std::move(pills_row))
                            .child(std::move(grid));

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
                         .child(std::move(right_canvas)));
    return into_any_element(std::move(nodes_root));
}

// ============================================================================
// 3. Profiles View (CCL-04 — Single/Multi-Sub, Inline Roles, 5-State Health)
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

    const std::array<std::string_view, 2> sub_mode_lbls{tr("单订阅"), tr("多订阅")};
    auto sub_mode_seg = cclash_segmented(
        window,
        "prof-multi-seg",
        sub_mode_lbls,
        vm.multi_sub_enabled ? 1u : 0u,
        p,
        28.0f,
        64.0f,
        [cb = cbs.on_set_multi_sub_enabled](std::size_t idx) {
            if (cb) cb(idx == 1u);
        });

    const float view_thumb_x = animate_float(
        window,
        "__prof_view_x",
        vm.profiles_grid_view ? 33.0f : 3.0f,
        std::chrono::milliseconds{155});

    auto toolbar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(40.0f))
            .px(px(24.0f))
            .flex_shrink_0()
            .bg(p.canvas)
            .border_b_1()
            .border_color(p.divider)
            .child(std::move(sub_mode_seg))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(div()
                                  .id("prof-btn-upd-all")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(6.0f))
                                  .h(px(28.0f))
                                  .px(px(12.0f))
                                  .rounded(px(7.0f))
                                  .bg(animate_color(
                                      window, ElementId::from_string("__prof_updall_bg"),
                                      vm.refreshing_all_profiles ? p.accent_soft : p.card,
                                      std::chrono::milliseconds{150}))
                                  .border_1()
                                  .border_color(animate_color(
                                      window, ElementId::from_string("__prof_updall_bd"),
                                      vm.refreshing_all_profiles ? p.accent_border : p.card_border,
                                      std::chrono::milliseconds{150}))
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_update_all_profiles](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(vm.refreshing_all_profiles
                                             ? cclash_spinner("prof-spin-all", 13.0f, 1.8f, p.accent)
                                             : into_any_element(render_icon(UiIcon::Refresh, p.text_secondary, 14.0f)))
                                  .child(text(vm.refreshing_all_profiles ? tr("更新中", "Updating") : tr("更新全部"))
                                             .size(px(12.0f))
                                             .weight(vm.refreshing_all_profiles ? FontWeight::SemiBold : FontWeight::Medium)
                                             .color(vm.refreshing_all_profiles ? p.accent : p.text)
                                             .no_wrap()))
                       .child(div()
                                  .id("prof-btn-import")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(6.0f))
                                  .h(px(28.0f))
                                  .px(px(12.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.accent)
                                  .cursor_pointer()
                                  .on_click([cb = cbs.on_open_modal](const ClickEvent&, Window&, App&) {
                                      if (cb) cb(UiModalState{UiModalKind::ImportProfile});
                                  })
                                  .child(render_icon(UiIcon::Plus, p.on_accent, 14.0f))
                                  .child(text(tr("导入")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()))
                       .child(div()
                                  .relative()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .h(px(28.0f))
                                  .p(px(3.0f))
                                  .gap(px(2.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.subtle)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .child(div()
                                             .absolute()
                                             .left(px(view_thumb_x))
                                             .top(px(3.0f))
                                             .bottom(px(3.0f))
                                             .w(px(28.0f))
                                             .rounded(px(5.0f))
                                             .bg(p.card)
                                             .border_1()
                                             .border_color(p.card_border))
                                  .child(div()
                                             .id("prof-view-list")
                                             .relative()
                                             .flex()
                                             .items_center()
                                             .justify_center()
                                             .w(px(28.0f))
                                             .h(px(22.0f))
                                             .rounded(px(5.0f))
                                             .bg(transparent_black())
                                             .cursor_pointer()
                                             .on_click([cb = cbs.on_set_profiles_grid_view](const ClickEvent&, Window&, App&) {
                                                 if (cb) cb(false);
                                             })
                                             .child(render_icon(UiIcon::ListView, !vm.profiles_grid_view ? p.text : p.muted, 14.0f)))
                                  .child(div()
                                             .id("prof-view-grid")
                                             .relative()
                                             .flex()
                                             .items_center()
                                             .justify_center()
                                             .w(px(28.0f))
                                             .h(px(22.0f))
                                             .rounded(px(5.0f))
                                             .bg(transparent_black())
                                             .cursor_pointer()
                                             .on_click([cb = cbs.on_set_profiles_grid_view](const ClickEvent&, Window&, App&) {
                                                 if (cb) cb(true);
                                             })
                                             .child(render_icon(UiIcon::GridView, vm.profiles_grid_view ? p.text : p.muted, 14.0f)))));

    auto make_role_seg = [&](const UiProfileItem& pr) -> AnyElement {
        const std::array<std::pair<std::string_view, domain::SubscriptionFusionRole>, 3> opts{{
            {tr("主力"), domain::SubscriptionFusionRole::Primary},
            {tr("备用"), domain::SubscriptionFusionRole::Backup},
            {tr("停用"), domain::SubscriptionFusionRole::Excluded},
        }};
        std::size_t active_idx = 0;
        for (std::size_t i = 0; i < opts.size(); ++i) {
            if (pr.fusion_role == opts[i].second) {
                active_idx = i;
                break;
            }
        }
        const float thumb_x = animate_float(
            window, ElementId::from_string("__prof_rx:" + pr.id),
            2.0f + static_cast<float>(active_idx) * 36.0f, std::chrono::milliseconds{155});
        Hsla target_bg = p.accent;
        Hsla target_bd = transparent_black();
        if (pr.fusion_role == domain::SubscriptionFusionRole::Backup) {
            target_bg = p.warn_bg;
            target_bd = p.warning_border;
        } else if (pr.fusion_role == domain::SubscriptionFusionRole::Excluded) {
            target_bg = p.card;
            target_bd = p.card_border;
        }
        const Hsla thumb_bg = animate_color(
            window, ElementId::from_string("__prof_rbg:" + pr.id), target_bg, std::chrono::milliseconds{155});
        const Hsla thumb_bd = animate_color(
            window, ElementId::from_string("__prof_rbd:" + pr.id), target_bd, std::chrono::milliseconds{155});

        auto bar = div()
                       .relative()
                       .flex()
                       .flex_row()
                       .items_center()
                       .h(px(24.0f))
                       .p(px(2.0f))
                       .flex_shrink_0()
                       .rounded(px(6.0f))
                       .bg(p.subtle)
                       .border_1()
                       .border_color(p.card_border)
                       .child(div()
                                  .absolute()
                                  .left(px(thumb_x))
                                  .top(px(2.0f))
                                  .bottom(px(2.0f))
                                  .w(px(36.0f))
                                  .rounded(px(4.5f))
                                  .bg(thumb_bg)
                                  .border_1()
                                  .border_color(thumb_bd));
        for (const auto& [lbl, role] : opts) {
            const bool act = (pr.fusion_role == role);
            Hsla fg = p.muted;
            if (act && role == domain::SubscriptionFusionRole::Primary) {
                fg = p.on_accent;
            } else if (act && role == domain::SubscriptionFusionRole::Backup) {
                fg = p.warn;
            } else if (act && role == domain::SubscriptionFusionRole::Excluded) {
                fg = p.text_secondary;
            }
            bar.child(div()
                          .id(ElementId::indexed("prof-role-" + pr.id, static_cast<std::size_t>(role)))
                          .relative()
                          .flex()
                          .items_center()
                          .justify_center()
                          .w(px(36.0f))
                          .h_full()
                          .rounded(px(4.5f))
                          .bg(transparent_black())
                          .cursor_pointer()
                          .on_click([id = pr.id, role, cb = cbs.on_set_profile_fusion_role](
                                        const ClickEvent& ev, Window&, App&) {
                              ev.stop_propagation();
                              if (cb) cb(id, role);
                          })
                          .child(text(lbl)
                                     .size(px(10.5f))
                                     .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                                     .color(fg)
                                     .no_wrap()));
        }
        return into_any_element(std::move(bar));
    };

    auto make_profile_card = [&](const UiProfileItem& pr, std::size_t idx, bool grid_mode) -> AnyElement {
        const auto hk = pr.health.kind;
        const bool is_inv = (hk == domain::ProfileHealthKind::UrlInvalid);
        const bool is_dead = (hk == domain::ProfileHealthKind::Exhausted || hk == domain::ProfileHealthKind::Expired);
        const bool is_low = (hk == domain::ProfileHealthKind::Warning);
        const bool is_err = is_inv || is_dead;

        auto title_row = div()
                             .flex()
                             .flex_row()
                             .items_center()
                             .gap(px(8.0f))
                             .child(text(pr.name).size(px(14.0f)).weight(FontWeight::SemiBold).color(p.text).ellipsis());
        if (is_inv) {
            const std::string_view btxt = pr.health_badge_text.empty() ? tr("地址失效") : std::string_view{pr.health_badge_text};
            title_row.child(status_pill(btxt, p.danger_bg, p.danger, p.danger_border, p, false, 20.0f, 7.0f, 5.0f, 10.5f));
        } else if (is_dead) {
            const std::string_view btxt = !pr.health_badge_text.empty()
                                              ? std::string_view{pr.health_badge_text}
                                              : (hk == domain::ProfileHealthKind::Expired ? tr("已到期") : tr("流量已用尽"));
            title_row.child(status_pill(btxt, p.danger_bg, p.danger, p.danger_border, p, false, 20.0f, 7.0f, 5.0f, 10.5f));
        } else if (is_low) {
            const std::string_view btxt = pr.health_badge_text.empty() ? tr("余量不足", "Low") : std::string_view{pr.health_badge_text};
            title_row.child(status_pill(btxt, p.warn_bg, p.warn, p.warning_border, p, false, 20.0f, 7.0f, 5.0f, 10.5f));
        } else if (pr.active) {
            title_row.child(status_pill(tr("使用中"), p.success_bg, p.success, p.success_border, p, false, 20.0f, 7.0f, 5.0f, 10.5f));
        } else if (pr.is_local) {
            title_row.child(status_pill(tr("本地"), p.subtle, p.text_secondary, p.card_border, p, false, 20.0f, 7.0f, 5.0f, 10.5f));
        }

        auto make_change_url_btn = [&]() {
            return div()
                .id(ElementId::indexed("prof-change-url", idx))
                .flex()
                .items_center()
                .justify_center()
                .h(px(28.0f))
                .px(px(10.0f))
                .rounded(px(7.0f))
                .bg(p.accent_soft)
                .border_1()
                .border_color(p.accent_border)
                .cursor_pointer()
                .on_click([id = pr.id, url = pr.url, nm = pr.name, cb = cbs.on_open_modal](
                              const ClickEvent& ev, Window&, App&) {
                    ev.stop_propagation();
                    if (cb) {
                        UiModalState ms;
                        ms.kind = UiModalKind::EditProfile;
                        ms.editing_id = id;
                        ms.primary_value = url;
                        ms.secondary_value = nm;
                        cb(std::move(ms));
                    }
                })
                .child(text(tr("更换地址")).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap());
        };

        auto actions = div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_end()
                           .gap(px(8.0f))
                           .flex_shrink_0();
        if (!grid_mode) {
            actions.w(px(64.0f));
        }
        if (grid_mode && is_inv) {
            actions.child(make_change_url_btn());
        }
        const bool is_refreshing =
            std::find(vm.refreshing_profile_ids.begin(), vm.refreshing_profile_ids.end(), pr.id) !=
                vm.refreshing_profile_ids.end() ||
            (pr.active && vm.refreshing_profile);

        if (!pr.is_local) {
            const Hsla ref_bg = animate_color(
                window, ElementId::from_string("__prof_ref_bg:" + pr.id),
                is_refreshing ? p.accent_soft : p.subtle, std::chrono::milliseconds{145});
            const Hsla ref_bd = animate_color(
                window, ElementId::from_string("__prof_ref_bd:" + pr.id),
                is_refreshing ? p.accent_border : transparent_black(), std::chrono::milliseconds{145});
            actions.child(div()
                              .id(ElementId::indexed("prof-ref", idx))
                              .flex()
                              .items_center()
                              .justify_center()
                              .w(px(28.0f))
                              .h(px(28.0f))
                              .rounded(px(7.0f))
                              .bg(ref_bg)
                              .border_1()
                              .border_color(ref_bd)
                              .cursor_pointer()
                              .hover([hv = is_refreshing ? p.accent_soft : p.nav_active](auto& s) { s.bg(hv); })
                              .on_click([id = pr.id, cb = cbs.on_update_profile](const ClickEvent& ev, Window&, App&) {
                                  ev.stop_propagation();
                                  if (cb) cb(id);
                              })
                              .child(is_refreshing
                                         ? cclash_spinner("prof-spin-" + pr.id, 13.5f, 1.85f, p.accent)
                                         : into_any_element(render_icon(UiIcon::Refresh, p.text_secondary, 14.0f))));
        }
        actions.child(div()
                          .id(ElementId::indexed("prof-more", idx))
                          .flex()
                          .items_center()
                          .justify_center()
                          .w(px(28.0f))
                          .h(px(28.0f))
                          .rounded(px(7.0f))
                          .bg(p.subtle)
                          .cursor_pointer()
                          .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                          .on_click([id = pr.id, nm = pr.name, url = pr.url, open_ctx = cbs.on_open_context_menu](
                                        const ClickEvent& ev, Window&, App&) {
                              ev.stop_propagation();
                              if (open_ctx) {
                                  open_ctx(UiContextMenuState{
                                      UiContextMenuKind::Profile, id, nm, url, ev.position.x.value, ev.position.y.value});
                              }
                          })
                          .child(render_icon(UiIcon::MoreH, p.text_secondary, 14.0f)));

        auto quota_box = div()
                             .flex()
                             .flex_row()
                             .items_center()
                             .justify_end()
                             .gap(px(10.0f))
                             .flex_shrink_0();
        if (!grid_mode) {
            quota_box.w(px(212.0f));
        }
        if (!is_inv && pr.quota_fraction >= 0.0f) {
            const float pct_w = std::clamp(pr.quota_fraction, 0.0f, 1.0f) * 100.0f;
            const float anim_pct_w = animate_float(
                window, ElementId::from_string("__prof_q:" + pr.id), pct_w, std::chrono::milliseconds{220});
            const Hsla bar_col = animate_color(
                window, ElementId::from_string("__prof_qcol:" + pr.id),
                is_dead ? p.danger : (is_low ? p.warn : p.accent), std::chrono::milliseconds{180});
            const Hsla txt_col = is_dead ? p.danger : (is_low ? p.warn : p.text_secondary);
            quota_box
                .child(div()
                           .w(px(grid_mode ? 96.0f : 104.0f))
                           .h(px(6.0f))
                           .flex_shrink_0()
                           .rounded(px(3.0f))
                           .bg(is_dead ? p.danger_bg : p.subtle)
                           .overflow_hidden()
                           .child(div().h_full().w(pct(std::clamp(anim_pct_w, 0.0f, 100.0f))).rounded(px(3.0f)).bg(bar_col)))
                .child(div()
                           .when(!grid_mode, [](auto& d) { d.w(px(98.0f)).flex().justify_end().flex_shrink_0(); })
                           .child(text(pr.quota_text)
                                      .size(px(11.5f))
                                      .weight((is_low || is_dead) ? FontWeight::SemiBold : FontWeight::Normal)
                                      .color(txt_col)
                                      .no_wrap()));
        } else if (!grid_mode && is_inv) {
            quota_box.child(make_change_url_btn());
        }

        const Hsla target_card_bd = pr.active ? p.accent : (is_err ? p.danger_border : p.card_border);
        const Hsla card_bd = animate_color(
            window, ElementId::from_string("__prof_bd:" + pr.id), target_card_bd, std::chrono::milliseconds{160});
        auto card = div()
                        .id(ElementId::from_string("prof-card-" + pr.id))
                        .animate_bounds()
                        .relative()
                        .flex()
                        .when(!grid_mode, [](auto& d) {
                            d.flex_row().items_center().justify_between().w_full().h(px(68.0f)).px(px(16.0f)).gap(px(12.0f));
                        })
                        .when(grid_mode, [](auto& d) {
                            d.flex_col().justify_between().w_full().min_w(px(0.0f)).h(px(122.0f)).p(px(16.0f));
                        })
                        .rounded(px(12.0f))
                        .bg(p.card)
                        .border_1()
                        .border_color(card_bd)
                        .cursor_pointer()
                        .hover([hv = p.subtle.with_alpha(0.42f)](auto& s) { s.bg(hv); })
                        .on_click([id = pr.id, cb = cbs.on_activate_profile](const ClickEvent&, Window&, App&) {
                            if (cb) cb(id);
                        });
        if (pr.active || is_err) {
            card.child(div()
                           .absolute()
                           .left_0()
                           .top(px(12.0f))
                           .bottom(px(12.0f))
                           .w(px(3.0f))
                           .rounded(px(1.5f))
                           .bg(is_err ? p.danger : p.accent));
        }

        const std::string sub_meta =
            (is_inv && !health_headline(pr.health, is_zh()).empty())
                ? std::string(health_headline(pr.health, is_zh()))
                : pr.updated_text;

        if (!grid_mode) {
            auto left = div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(10.0f))
                            .flex_1()
                            .min_w(px(0.0f))
                            .child(render_icon(UiIcon::Grip, p.muted, 15.0f))
                            .child(div()
                                       .flex()
                                       .flex_col()
                                       .gap(px(5.0f))
                                       .min_w(px(0.0f))
                                       .child(std::move(title_row))
                                       .child(text(sub_meta)
                                                  .size(px(11.5f))
                                                  .color(is_err ? p.danger : p.muted)
                                                  .ellipsis()));
            auto right = div()
                             .flex()
                             .flex_row()
                             .items_center()
                             .gap(px(14.0f))
                             .flex_shrink_0();
            if (vm.multi_sub_enabled) {
                right.child(div()
                                .flex()
                                .items_center()
                                .justify_start()
                                .w(px(114.0f))
                                .flex_shrink_0()
                                .child(make_role_seg(pr)));
            }
            right.child(std::move(quota_box)).child(std::move(actions));
            card.child(std::move(left)).child(std::move(right));
        } else {
            auto bot_row = div().flex().flex_row().items_center().justify_between().gap(px(8.0f));
            if (vm.multi_sub_enabled) {
                bot_row.child(make_role_seg(pr));
            }
            bot_row.child(std::move(quota_box));

            card.child(div()
                           .flex()
                           .flex_row()
                           .items_start()
                           .justify_between()
                           .gap(px(8.0f))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .gap(px(4.0f))
                                      .min_w(px(0.0f))
                                      .child(std::move(title_row))
                                      .child(text(sub_meta).size(px(11.5f)).color(is_err ? p.danger : p.muted).ellipsis()))
                           .child(std::move(actions)))
                .child(std::move(bot_row));
        }
        return into_any_element(std::move(card));
    };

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

    auto list_area = div()
                         .id("profiles-list-area")
                         .flex()
                         .flex_col()
                         .flex_1()
                         .min_h(px(0.0f))
                         .w_full()
                         .px(px(24.0f))
                         .py(px(14.0f))
                         .gap(px(10.0f))
                         .bg(p.canvas)
                         .overflow_y_scroll()
                         .track_scroll(handles.profiles_scroll);

    if (!vm.profiles_grid_view) {
        for (std::size_t i = 0; i < vm.profiles.size(); ++i) {
            list_area.child(make_profile_card(vm.profiles[i], i, false));
        }
    } else {
        const std::size_t prof_cols = rl.columns(340.0f, 14.0f, 1, 3);
        std::vector<AnyElement> prof_cards;
        prof_cards.reserve(vm.profiles.size());
        for (std::size_t i = 0; i < vm.profiles.size(); ++i) {
            prof_cards.push_back(make_profile_card(vm.profiles[i], i, true));
        }
        list_area.child(responsive_grid(prof_cols, px(14.0f), std::move(prof_cards)));
    }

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
