#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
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
using namespace cclash::domain;
using cclash::i18n::tr;
namespace w = cclash::android::ui_widgets;

void finish_onboarding(const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    if (vm.onboarding_active && cbs.on_skip_onboarding_all) cbs.on_skip_onboarding_all();
    if (ctx.router.current_subpage() == SubPage::Welcome) ctx.navigate_back();
    else if (ctx.request_render) ctx.request_render();
}

void set_step(int next_step, const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const int clamped = std::clamp(next_step, 0, 2);
    ctx.onboarding_step = clamped;
    if (vm.onboarding_active && cbs.on_set_onboarding_step) {
        cbs.on_set_onboarding_step(static_cast<std::uint8_t>(clamped));
    }
    if (ctx.request_render) ctx.request_render();
}

AnyElement wide_onboarding_button(
    std::string_view id, std::uint64_t key, std::string_view label,
    Hsla bg, Hsla fg, Hsla border, std::function<void()> on_click) {
    auto btn = div().id(id, key).flex().flex_1().items_center().justify_center()
                   .h(px(40.0f)).px(px(12.0f)).rounded(px(20.0f)).bg(bg).border_1().border_color(border)
                   .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    btn.child(text(std::string{label}).size(px(13.0f)).weight(FontWeight::SemiBold).color(fg));
    return into_any_element(std::move(btn));
}

AnyElement action_card_row(
    std::string_view id, std::uint64_t key, ui::UiIcon icon,
    std::string_view title, std::string_view subtitle,
    const ui::UiPalette& p, std::function<void()> on_click, bool top_divider) {
    auto ico = div().flex().items_center().justify_center()
                   .w(px(32.0f)).h(px(32.0f)).rounded(px(9.0f)).bg(p.accent_soft).flex_shrink_0();
    ico.child(ui::render_icon(icon, p.accent, 16.0f));
    auto row = div().id(id, key).flex().flex_row().items_center().gap(px(10.0f)).w_full().py(px(11.0f))
                   .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    if (top_divider) row.border_t_1().border_color(p.divider);
    row.child(std::move(ico));
    auto txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    txt.child(text(std::string{title}).size(px(13.5f)).weight(FontWeight::SemiBold).color(p.text));
    txt.child(text(std::string{subtitle}).size(px(11.0f)).color(p.text_secondary).ellipsis());
    row.child(std::move(txt));
    row.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f));
    return into_any_element(std::move(row));
}

} // namespace

AnyElement render_onboarding_subpage(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const int step = std::clamp(ctx.onboarding_step, 0, 2);
    auto root = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden();

    root.child(w::subpage_header(
        tr("首次引导", "Welcome"), p, ctx.safe_top,
        [&vm, &cbs, &ctx, step]() {
            if (step > 0) set_step(step - 1, vm, cbs, ctx);
            else finish_onboarding(vm, cbs, ctx);
        }, w::status_badge(tr("简体中文", "English"), p.accent_soft, p.accent, p.accent_border)));

    auto& scroll = ctx.router.scroll_for(MobileRouter::route_key_for_subpage(SubPage::Welcome));
    auto body = div().id("onboarding_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false)
                    .px(px(16.0f)).py(px(16.0f)).gap(px(14.0f));

    // Hero Brand
    auto hero = div().flex().flex_col().items_center().w_full().gap(px(8.0f)).py(px(6.0f));
    hero.child(ui::brand_badge(p.accent, p.on_accent, 56.0f));
    hero.child(text(std::string{tr("欢迎使用 cclash", "Welcome to cclash")})
                   .size(px(20.0f)).weight(FontWeight::Bold).color(p.text));
    hero.child(text(std::string{tr("进入后可随时在设置中更改")}).size(px(12.0f)).color(p.text_secondary));
    body.child(std::move(hero));

    // 3-Step Indicator Pills
    const std::array<std::string_view, 3> step_labels{
        tr("1 语言", "1 Language"), tr("2 导入订阅", "2 Import"), tr("3 启动准备", "3 Ready"),
    };
    auto steps_row = div().flex().flex_row().items_center().justify_center().gap(px(8.0f)).w_full();
    for (int i = 0; i < 3; ++i) {
        steps_row.child(w::chip_pill(
            "onboarding_step_pill", static_cast<std::uint64_t>(i), step_labels[static_cast<std::size_t>(i)],
            step == i, p, [&vm, &cbs, &ctx, i]() { set_step(i, vm, cbs, ctx); }));
    }
    body.child(std::move(steps_row));

    if (step == 0) {
        auto card = w::card_box(p, 14.0f, 12.0f, 16.0f);
        card.gap(px(10.0f));
        card.child(text(std::string{tr("选择语言")}).size(px(14.0f)).weight(FontWeight::Bold).color(p.text));
        const bool is_zh = i18n::is_zh();
        auto lang_row = div().flex().flex_row().w_full().gap(px(10.0f));
        lang_row.child(wide_onboarding_button("onboarding_lang_zh", 0, tr("简体中文", "Chinese"),
                                     is_zh ? p.accent_soft : p.subtle, is_zh ? p.accent : p.text,
                                     is_zh ? p.accent_border : p.card_border, [&cbs]() {
                                         if (cbs.on_select_language) cbs.on_select_language(Language::ZhCn);
                                     }));
        lang_row.child(wide_onboarding_button("onboarding_lang_en", 1, "English",
                                     !is_zh ? p.accent_soft : p.subtle, !is_zh ? p.accent : p.text,
                                     !is_zh ? p.accent_border : p.card_border, [&cbs]() {
                                         if (cbs.on_select_language) cbs.on_select_language(Language::EnUs);
                                     }));
        card.child(std::move(lang_row));
        card.child(w::setting_row(
            "onboarding_terms", 0, tr("中文术语显示"),
            tr("将代理协议与规则类型显示为中文", "Show proxy and rule terms in Chinese"),
            p, w::switch_toggle("onboarding_terms_sw", 0, vm.settings.localize_terms, p,
                                [&cbs, on = vm.settings.localize_terms]() {
                                    if (cbs.on_set_localize_terms) cbs.on_set_localize_terms(!on);
                                })));
        body.child(std::move(card));
    } else if (step == 1) {
        if (!vm.onboarding_imported_name.empty() || !vm.profiles.empty()) {
            const std::string name = !vm.onboarding_imported_name.empty()
                                         ? vm.onboarding_imported_name : vm.profiles.front().name;
            auto ok_bar = div().flex().flex_row().items_center().gap(px(8.0f)).w_full()
                              .px(px(12.0f)).py(px(10.0f)).rounded(px(12.0f))
                              .bg(p.success_bg).border_1().border_color(p.success_border);
            ok_bar.child(ui::render_icon(ui::UiIcon::CheckCircle, p.success, 16.0f));
            ok_bar.child(text(std::string{tr("已导入订阅")} + ": " + name)
                             .size(px(12.5f)).weight(FontWeight::SemiBold).color(p.success).ellipsis());
            body.child(std::move(ok_bar));
        }
        auto card = w::card_box(p, 14.0f, 4.0f, 16.0f);
        card.child(action_card_row(
            "onboarding_imp_url", 0, ui::UiIcon::Link, tr("粘贴订阅链接", "Paste Subscription URL"),
            tr("https://... · clash:// · Base64"), p, [&ctx]() {
                ctx.router.open_sheet(ImportProfileSheet{});
                if (ctx.request_render) ctx.request_render();
            }, false));
        card.child(action_card_row(
            "onboarding_imp_qr", 1, ui::UiIcon::QrCode, tr("扫描二维码", "Scan QR Code"),
            tr("扫码快速导入机场订阅链接", "Scan a subscription QR code"), p, [&ctx]() {
                if (ctx.host.ui_action) ctx.host.ui_action("scan", 0);
            }, true));
        card.child(action_card_row(
            "onboarding_imp_file", 2, ui::UiIcon::ImportFolder, tr("本地文件导入", "Import Local File"),
            tr("选择本地 YAML 配置文件", "Pick a local YAML profile"), p, [&ctx, &cbs]() {
                if (ctx.host.open_file_picker) ctx.host.open_file_picker();
                else if (cbs.on_import_local_file) cbs.on_import_local_file();
            }, true));
        card.child(action_card_row(
            "onboarding_imp_dav", 3, ui::UiIcon::Sync, tr("WebDAV 恢复", "Restore via WebDAV"),
            tr("从云端同步已有订阅与规则", "Sync profiles and rules from WebDAV"), p, [&ctx]() {
                ctx.navigate_subpage(SubPage::Sync);
            }, true));
        body.child(std::move(card));
    } else {
        auto card = w::card_box(p, 14.0f, 4.0f, 16.0f);
        card.child(w::setting_row(
            "onboarding_canary", 0, tr("配置检查", "Check Configuration"),
            tr("应用新配置前检查 YAML 格式", "Check YAML syntax before applying changes"),
            p, w::switch_toggle("onboarding_canary_sw", 0, vm.settings.preflight_canary_enabled, p,
                                [&cbs, on = vm.settings.preflight_canary_enabled]() {
                                    if (cbs.on_set_preflight_canary) cbs.on_set_preflight_canary(!on);
                                }), {}, false));
        card.child(w::setting_row(
            "onboarding_failover", 1, tr("主力耗尽自动切换备用", "Auto Failover to Backup"),
            tr("主力订阅流量用尽或到期时切换", "Switch when primary sub is exhausted"),
            p, w::switch_toggle("onboarding_failover_sw", 1, vm.settings.auto_failover_backup, p,
                                [&cbs, on = vm.settings.auto_failover_backup]() {
                                    if (cbs.on_set_auto_failover_backup) cbs.on_set_auto_failover_backup(!on);
                                })));
        card.child(w::setting_row(
            "onboarding_refresh", 2, tr("后台定时刷新", "Scheduled Background Refresh"),
            tr("定期在后台刷新活跃订阅", "Periodically refresh active subscriptions"),
            p, w::switch_toggle("onboarding_refresh_sw", 2, vm.settings.auto_update_subscriptions, p,
                                [&cbs, on = vm.settings.auto_update_subscriptions]() {
                                    if (cbs.on_set_auto_update_subscriptions) {
                                        cbs.on_set_auto_update_subscriptions(!on);
                                    }
                                })));
        body.child(std::move(card));
    }
    root.child(std::move(body));

    // Bottom Actions Bar
    auto foot = div().flex().flex_row().items_center().gap(px(10.0f)).w_full()
                    .px(px(16.0f)).pt(px(10.0f)).pb(px(std::max(14.0f, ctx.safe_bottom + 8.0f)))
                    .bg(p.titlebar).border_t_1().border_color(p.divider);
    foot.child(wide_onboarding_button("onboarding_skip", 0, tr("跳过引导"), p.subtle, p.text_secondary, p.card_border,
                             [&vm, &cbs, &ctx]() { finish_onboarding(vm, cbs, ctx); }));
    foot.child(wide_onboarding_button("onboarding_next", 1, step < 2 ? tr("下一步") : tr("开始使用"), p.accent, p.on_accent, p.accent,
                             [&vm, &cbs, &ctx, step]() {
                                 if (vm.onboarding_active && ctx.router.current_subpage() == SubPage::None) {
                                     cbs.on_onboarding_next_or_finish();
                                 } else if (step < 2) {
                                     set_step(step + 1, vm, cbs, ctx);
                                 } else {
                                     finish_onboarding(vm, cbs, ctx);
                                 }
                             }));
    root.child(std::move(foot));
    return into_any_element(std::move(root));
}

} // namespace cclash::android::views
