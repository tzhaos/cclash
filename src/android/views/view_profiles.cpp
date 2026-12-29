#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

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
using namespace ui_widgets;
using cclash::i18n::tr;

struct HealthColors {
    Hsla fg;
    Hsla bg;
    Hsla border;
};

[[nodiscard]] HealthColors health_colors(domain::ProfileHealthKind kind, const ui::UiPalette& p) noexcept {
    switch (kind) {
        case domain::ProfileHealthKind::Healthy:
            return {p.success, p.success_bg, p.success_border};
        case domain::ProfileHealthKind::Warning:
            return {p.warn, p.warn_bg, p.warning_border};
        case domain::ProfileHealthKind::Exhausted:
        case domain::ProfileHealthKind::Expired:
        case domain::ProfileHealthKind::UrlInvalid:
            return {p.danger, p.danger_bg, p.danger_border};
    }
    return {p.success, p.success_bg, p.success_border};
}

[[nodiscard]] std::string_view fallback_health_label(domain::ProfileHealthKind kind) noexcept {
    switch (kind) {
        case domain::ProfileHealthKind::Healthy:    return tr("正常");
        case domain::ProfileHealthKind::Warning:    return tr("余量不足");
        case domain::ProfileHealthKind::Exhausted:  return tr("流量已用尽");
        case domain::ProfileHealthKind::Expired:    return tr("已到期");
        case domain::ProfileHealthKind::UrlInvalid: return tr("地址失效");
    }
    return tr("正常");
}

} // namespace

AnyElement render_profiles_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto page = div().flex().flex_col().flex_1().w_full().min_h(px(0.0f)).bg(p.canvas).overflow_hidden();

    auto multi_pill = pill_button(
        "prof_multi_toggle", 0,
        vm.multi_sub_enabled ? tr("多订阅") : tr("单订阅"),
        vm.multi_sub_enabled ? p.accent_soft : p.subtle,
        vm.multi_sub_enabled ? p.accent : p.text_secondary,
        vm.multi_sub_enabled ? p.accent_border : p.card_border,
        [next = !vm.multi_sub_enabled, cb = cbs.on_set_multi_sub_enabled, &ctx]() {
            if (cb) cb(next);
            if (ctx.request_render) ctx.request_render();
        },
        std::nullopt, 30.0f);

    page.child(subpage_header(
        tr("订阅管理", "Subscriptions"), p, ctx.safe_top,
        [&ctx]() { ctx.navigate_back(); },
        std::move(multi_pill)));

    auto scroll = div().id("profiles_scroll").flex().flex_col().flex_1().w_full().min_h(px(0.0f))
                      .overflow_y_scroll().track_scroll(ctx.router.active_scroll()).show_scrollbar(false)
                      .px(px(14.0f)).pt(px(12.0f)).pb(px(16.0f)).gap(px(10.0f));

    if (vm.profiles.empty()) {
        auto cta = pill_button(
            "prof_empty_import", 0, tr("添加订阅"), p.accent, p.on_accent, p.accent,
            [&ctx]() {
                ctx.router.open_sheet(ImportProfileSheet{});
                if (ctx.request_render) ctx.request_render();
            },
            ui::UiIcon::Plus, 36.0f);
        scroll.child(empty_state_card(
            ui::UiIcon::Profiles, tr("尚未添加订阅"), tr("导入订阅链接、本地文件或已有 Clash 配置"), p,
            std::move(cta)));
    } else {
        const std::string count_str = std::to_string(vm.profiles.size());
        scroll.child(section_title(
            vm.multi_sub_enabled ? tr("多订阅模式") : tr("订阅"), p, count_str));

        for (std::size_t i = 0; i < vm.profiles.size(); ++i) {
            const auto& pr = vm.profiles[i];
            const auto hk = pr.health.kind;
            const bool unhealthy = (hk != domain::ProfileHealthKind::Healthy);
            const auto hc = health_colors(hk, p);

            auto card = card_box(p, 13.0f, 12.0f, 14.0f).id("prof_card", static_cast<std::uint64_t>(i));
            card.gap(px(8.0f));
            if (unhealthy) {
                card.border_color(hc.border);
            } else if (pr.active) {
                card.border_color(p.accent_border);
            }

            // Card header row: name + health/active badges + overflow menu button
            auto hdr = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
            auto title_wrap = div().flex().flex_row().items_center().gap(px(7.0f)).flex_1().min_w_0();
            title_wrap.child(div().w(px(8.0f)).h(px(8.0f)).rounded(px(4.0f)).flex_shrink_0()
                                 .bg(unhealthy ? hc.fg : (pr.active ? p.accent : p.muted)));
            title_wrap.child(text(pr.name).size(px(14.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());
            if (pr.is_local) {
                title_wrap.child(status_badge(tr("本地"), p.subtle, p.text_secondary, p.card_border));
            }
            hdr.child(std::move(title_wrap));

            auto right_hdr = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
            if (!pr.health_badge_text.empty() || unhealthy) {
                const std::string_view htxt = !pr.health_badge_text.empty()
                    ? std::string_view{pr.health_badge_text}
                    : fallback_health_label(hk);
                right_hdr.child(status_badge(htxt, hc.bg, hc.fg, hc.border));
            } else if (pr.active) {
                right_hdr.child(status_badge(tr("使用中"), p.success_bg, p.success, p.success_border));
            }

            auto more_btn = div().id("prof_more", static_cast<std::uint64_t>(i))
                                .flex().items_center().justify_center()
                                .w(px(30.0f)).h(px(30.0f)).rounded(px(9.0f))
                                .bg(p.subtle).border_1().border_color(p.card_border).flex_shrink_0()
                                .on_click([pid = pr.id, &ctx](const ClickEvent& ev, Window&, App&) {
                                    ev.stop_propagation();
                                    ctx.router.open_sheet(ProfileActionsSheet{pid});
                                    if (ctx.request_render) ctx.request_render();
                                });
            more_btn.child(ui::render_icon(ui::UiIcon::MoreH, p.text_secondary, 15.0f));
            right_hdr.child(std::move(more_btn));
            hdr.child(std::move(right_hdr));
            card.child(std::move(hdr));

            // Quota progress bar + meta row
            if (pr.quota_fraction >= 0.0f) {
                const float ratio = std::clamp(pr.quota_fraction, 0.0f, 1.0f);
                auto track = div().w_full().h(px(5.0f)).rounded(px(3.0f)).bg(p.subtle).overflow_hidden();
                track.child(div().h_full().w(pct(ratio * 100.0f)).rounded(px(3.0f))
                                .bg(unhealthy ? hc.fg : p.accent));
                card.child(std::move(track));
            }

            if (!pr.quota_text.empty() || !pr.updated_text.empty()) {
                auto meta = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
                meta.child(text(pr.updated_text).size(px(11.0f)).color(p.text_secondary).ellipsis());
                if (!pr.quota_text.empty()) {
                    meta.child(text(pr.quota_text).size(px(11.0f)).weight(FontWeight::Medium)
                                   .color(unhealthy ? hc.fg : p.muted).no_wrap());
                }
                card.child(std::move(meta));
            }

            // Inline recovery pills on unhealthy cards
            if (unhealthy) {
                auto rec = div().flex().flex_row().items_center().gap(px(8.0f)).w_full();
                if (!pr.is_local) {
                    rec.child(pill_button(
                        "prof_fix_url", static_cast<std::uint64_t>(i), tr("更换地址"),
                        p.accent_soft, p.accent, p.accent_border,
                        [pid = pr.id, url = pr.url, &ctx]() {
                            ctx.router.active_sheet = ProfileActionsSheet{pid};
                            if (ctx.open_prompt) {
                                ctx.open_prompt(
                                    "profile_change_url", tr("更换地址"),
                                    tr("https://... · clash:// · Base64"), url);
                            }
                            ctx.router.close_sheet();
                        },
                        ui::UiIcon::Link, 30.0f));
                }
                rec.child(pill_button(
                    "prof_del_bad", static_cast<std::uint64_t>(i), tr("删除"),
                    p.danger_bg, p.danger, p.danger_border,
                    [pid = pr.id, cb = cbs.on_delete_profile]() {
                        if (cb) cb(pid);
                    },
                    ui::UiIcon::Trash, 30.0f));
                card.child(std::move(rec));
            }

            // Per-card [Primary | Backup | Off] role strip
            struct RoleOpt { domain::SubscriptionFusionRole role; std::string_view label; };
            const std::array<RoleOpt, 3> roles{{
                {domain::SubscriptionFusionRole::Primary, tr("主力")},
                {domain::SubscriptionFusionRole::Backup, tr("备用")},
                {domain::SubscriptionFusionRole::Excluded, tr("停用")},
            }};

            auto role_strip = div().flex().flex_row().items_center().gap(px(4.0f)).w_full()
                                  .p(px(3.0f)).rounded(px(10.0f)).bg(p.subtle);
            for (std::size_t r = 0; r < roles.size(); ++r) {
                const auto& ro = roles[r];
                const bool is_sel = vm.multi_sub_enabled
                    ? (pr.fusion_role == ro.role)
                    : (ro.role == domain::SubscriptionFusionRole::Primary
                           ? pr.active
                           : (!pr.active && pr.fusion_role == ro.role));
                auto rbtn = div().id("prof_role", static_cast<std::uint64_t>(i * 4u + r))
                                .flex().flex_1().items_center().justify_center().h(px(28.0f)).rounded(px(8.0f))
                                .bg(is_sel ? p.card : hsla(0.0f, 0.0f, 0.0f, 0.0f))
                                .on_click([pid = pr.id, role = ro.role, multi = vm.multi_sub_enabled,
                                           cb_role = cbs.on_set_profile_fusion_role,
                                           cb_act = cbs.on_activate_profile](const ClickEvent& ev, Window&, App&) {
                                    ev.stop_propagation();
                                    if (!multi && role == domain::SubscriptionFusionRole::Primary) {
                                        if (cb_act) cb_act(pid);
                                    } else if (cb_role) {
                                        cb_role(pid, role);
                                    }
                                });
                if (is_sel) rbtn.border_1().border_color(p.card_border);
                rbtn.child(text(std::string{ro.label}).size(px(11.5f))
                               .weight(is_sel ? FontWeight::Bold : FontWeight::Medium)
                               .color(is_sel ? p.accent : p.text_secondary));
                role_strip.child(std::move(rbtn));
            }
            card.child(std::move(role_strip));
            scroll.child(std::move(card));
        }
    }

    // Automation settings card
    scroll.child(section_title(tr("自动化", "Automation"), p));
    auto auto_card = card_box(p, 14.0f, 2.0f, 14.0f);
    auto_card.child(setting_row(
        "prof_sw_failover", 0,
        tr("主力耗尽自动切换备用", "Auto Failover Backup"),
        tr("主订阅耗尽或到期时自动切换健康备用", "Switch to healthy backup when primary is exhausted"),
        p,
        switch_toggle(
            "prof_failover_t", 0, vm.settings.auto_failover_backup, p,
            [next = !vm.settings.auto_failover_backup, cb = cbs.on_set_auto_failover_backup]() {
                if (cb) cb(next);
            }),
        [next = !vm.settings.auto_failover_backup, cb = cbs.on_set_auto_failover_backup]() {
            if (cb) cb(next);
        },
        false));

    const std::string interval_sub = std::string{tr("每")} + " " +
        std::to_string(std::max<std::uint32_t>(1u, vm.settings.subscription_update_interval_hours)) +
        " " + std::string{tr("小时")};
    auto_card.child(setting_row(
        "prof_sw_autoupdate", 1,
        tr("后台定时刷新", "Background Auto Refresh"),
        interval_sub,
        p,
        switch_toggle(
            "prof_autoupdate_t", 1, vm.settings.auto_update_subscriptions, p,
            [next = !vm.settings.auto_update_subscriptions, cb = cbs.on_set_auto_update_subscriptions]() {
                if (cb) cb(next);
            }),
        [next = !vm.settings.auto_update_subscriptions, cb = cbs.on_set_auto_update_subscriptions]() {
            if (cb) cb(next);
        },
        true));
    scroll.child(std::move(auto_card));
    page.child(std::move(scroll));

    // Bottom action dock: [Scan] [Link] [File] + blue Refresh button (fits cleanly on 360dp)
    auto dock = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full()
                    .px(px(12.0f)).pt(px(8.0f)).pb(px(std::max(10.0f, ctx.safe_bottom + 6.0f)))
                    .bg(p.sidebar).border_t_1().border_color(p.divider).flex_shrink_0();

    auto compact_dock_btn = [&](std::string_view id, std::uint64_t key, std::string_view label,
                                Hsla bg, Hsla fg, Hsla bd, ui::UiIcon ic, std::function<void()> on_click) {
        auto btn = div().id(id, key).flex().flex_row().items_center().justify_center().gap(px(4.5f))
                       .h(px(36.0f)).px(px(10.5f)).rounded(px(18.0f))
                       .bg(bg).border_1().border_color(bd).flex_shrink_0()
                       .active([](StyleRefinement& s) { s.opacity(0.84f); })
                       .on_click([cb = std::move(on_click)](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           if (cb) cb();
                       });
        btn.child(ui::render_icon(ic, fg, 13.5f));
        btn.child(text(std::string{label}).size(px(12.0f)).weight(FontWeight::SemiBold).color(fg).no_wrap());
        return into_any_element(std::move(btn));
    };

    auto left_btns = div().flex().flex_row().items_center().gap(px(5.0f)).min_w_0();
    left_btns.child(compact_dock_btn(
        "prof_btn_scan", 0, tr("扫码导入", "Scan QR"), p.subtle, p.text, p.card_border, ui::UiIcon::QrCode,
        [&ctx]() { if (ctx.host.ui_action) ctx.host.ui_action("scan", 0); }));
    left_btns.child(compact_dock_btn(
        "prof_btn_link", 1, tr("链接", "Link"), p.subtle, p.text, p.card_border, ui::UiIcon::Link,
        [&ctx]() {
            ctx.router.open_sheet(ImportProfileSheet{});
            if (ctx.request_render) ctx.request_render();
        }));
    left_btns.child(compact_dock_btn(
        "prof_btn_file", 2, tr("文件", "File"), p.subtle, p.text, p.card_border, ui::UiIcon::ImportFolder,
        [&ctx]() { if (ctx.host.open_file_picker) ctx.host.open_file_picker(); }));
    dock.child(std::move(left_btns));

    dock.child(compact_dock_btn(
        "prof_btn_refresh_all", 3, tr("刷新", "Refresh"), p.accent, p.on_accent, p.accent, ui::UiIcon::Refresh,
        [cb = cbs.on_update_all_profiles]() { if (cb) cb(); }));
    page.child(std::move(dock));

    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
