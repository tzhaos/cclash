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

namespace cclash::android::ui_widgets {

using namespace cgui;
using cclash::i18n::tr;

AnyElement tab_header(
    std::string_view title,
    const ui::UiPalette& p,
    float safe_top,
    std::optional<AnyElement> trailing,
    bool show_brand) {
    auto left = div().flex().flex_row().items_center().gap(px(10.0f)).min_w_0();
    if (show_brand) left.child(ui::brand_badge(p.accent, p.on_accent, 28.0f));
    left.child(text(std::string{title}).size(px(19.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());

    auto bar = div().flex().flex_row().items_center().justify_between().w_full()
                   .pt(px(safe_top + 10.0f)).pb(px(10.0f)).px(px(16.0f))
                   .bg(p.titlebar).border_b_1().border_color(p.divider);
    bar.child(std::move(left));
    if (trailing) bar.child(std::move(*trailing));
    return into_any_element(std::move(bar));
}

AnyElement subpage_header(
    std::string_view title,
    const ui::UiPalette& p,
    float safe_top,
    std::function<void()> on_back,
    std::optional<AnyElement> trailing) {
    auto back_btn = div().id("subpage_back_btn").flex().items_center().justify_center()
                        .w(px(34.0f)).h(px(34.0f)).rounded(px(10.0f)).bg(p.subtle).flex_shrink_0()
                        .on_click([cb = std::move(on_back)](const ClickEvent&, Window&, App&) {
                            if (cb) cb();
                        });
    back_btn.child(ui::render_icon(ui::UiIcon::NavBack, p.text, 16.0f));

    auto left = div().flex().flex_row().items_center().gap(px(10.0f)).flex_1().min_w_0();
    left.child(std::move(back_btn));
    left.child(text(std::string{title}).size(px(17.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());

    auto bar = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full()
                   .pt(px(safe_top + 8.0f)).pb(px(10.0f)).px(px(14.0f))
                   .bg(p.titlebar).border_b_1().border_color(p.divider);
    bar.child(std::move(left));
    if (trailing) bar.child(std::move(*trailing));
    return into_any_element(std::move(bar));
}

AnyElement bottom_nav_bar(
    MainTab active,
    const ui::UiPalette& p,
    float safe_bottom,
    std::function<void(MainTab)> on_select) {
    struct NavItem { MainTab tab; ui::UiIcon icon; std::string_view label; };
    const std::array<NavItem, 4> items{{
        {MainTab::Overview, ui::UiIcon::Overview, tr("概览", "Overview")},
        {MainTab::Nodes, ui::UiIcon::Nodes, tr("节点", "Nodes")},
        {MainTab::Rules, ui::UiIcon::Rules, tr("规则", "Rules")},
        {MainTab::Settings, ui::UiIcon::Settings, tr("设置", "Settings")},
    }};

    auto bar = div().flex().flex_row().items_center().w_full()
                   .pt(px(6.0f)).pb(px(std::max(8.0f, safe_bottom + 4.0f))).px(px(8.0f))
                   .bg(p.sidebar).border_t_1().border_color(p.divider);

    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        const bool is_cur = (active == it.tab);
        const Hsla fg = is_cur ? p.accent : p.text_secondary;

        auto pill = div().flex().items_center().justify_center().w(px(46.0f)).h(px(26.0f))
                        .rounded(px(13.0f)).bg(is_cur ? p.accent_soft : hsla(0.0f, 0.0f, 0.0f, 0.0f));
        pill.child(ui::render_icon(it.icon, fg, 16.0f));

        auto btn = div().id("nav_tab", static_cast<std::uint64_t>(i))
                       .flex().flex_col().flex_1().items_center().justify_center().gap(px(3.0f)).py(px(2.0f))
                       .on_click([cb = on_select, tab = it.tab](const ClickEvent&, Window&, App&) {
                           if (cb) cb(tab);
                       });
        btn.child(std::move(pill));
        btn.child(text(std::string{it.label}).size(px(10.5f))
                      .weight(is_cur ? FontWeight::Bold : FontWeight::Medium).color(fg));
        bar.child(std::move(btn));
    }
    return into_any_element(std::move(bar));
}

Div card_box(const ui::UiPalette& p, float pad_x, float pad_y, float radius) {
    return div().flex().flex_col().w_full().px(px(pad_x)).py(px(pad_y))
        .rounded(px(radius)).bg(p.card).border_1().border_color(p.card_border);
}

AnyElement section_title(std::string_view title, const ui::UiPalette& p, std::string_view trailing) {
    auto row = div().flex().flex_row().items_center().justify_between().w_full()
                   .px(px(4.0f)).pt(px(4.0f)).pb(px(2.0f));
    row.child(text(std::string{title}).size(px(12.0f)).weight(FontWeight::Bold).color(p.text_secondary));
    if (!trailing.empty()) row.child(text(std::string{trailing}).size(px(11.0f)).color(p.muted));
    return into_any_element(std::move(row));
}

AnyElement switch_toggle(
    std::string_view id, std::uint64_t key, bool checked, const ui::UiPalette& p, std::function<void()> on_toggle) {
    auto track = div().id(id, key).flex().flex_row().items_center()
                     .w(px(42.0f)).h(px(24.0f)).px(px(3.0f)).rounded(px(12.0f))
                     .bg(checked ? p.accent : p.switch_off).flex_shrink_0()
                     .on_click([cb = std::move(on_toggle)](const ClickEvent& ev, Window&, App&) {
                         ev.stop_propagation();
                         if (cb) cb();
                     });
    if (checked) track.justify_end();
    else track.justify_start();
    track.child(div().w(px(18.0f)).h(px(18.0f)).rounded(px(9.0f)).bg(p.knob));
    return into_any_element(std::move(track));
}

AnyElement pill_button(
    std::string_view id, std::uint64_t key, std::string_view label,
    Hsla bg, Hsla fg, Hsla border, std::function<void()> on_click,
    std::optional<ui::UiIcon> icon, float height_dp) {
    auto btn = div().id(id, key).flex().flex_row().items_center().justify_center().gap(px(6.0f))
                   .h(px(height_dp)).px(px(13.0f)).rounded(px(height_dp * 0.5f))
                   .bg(bg).border_1().border_color(border).flex_shrink_0()
                   .on_click([cb = std::move(on_click)](const ClickEvent& ev, Window&, App&) {
                       ev.stop_propagation();
                       if (cb) cb();
                   });
    if (icon) btn.child(ui::render_icon(*icon, fg, 13.5f));
    if (!label.empty()) btn.child(text(std::string{label}).size(px(12.0f)).weight(FontWeight::SemiBold).color(fg));
    return into_any_element(std::move(btn));
}

AnyElement status_badge(std::string_view label, Hsla bg, Hsla fg, Hsla border) {
    auto b = div().flex().flex_row().items_center().justify_center()
                 .px(px(8.0f)).py(px(2.5f)).rounded(px(999.0f))
                 .bg(bg).border_1().border_color(border).flex_shrink_0();
    b.child(text(std::string{label}).size(px(10.5f)).weight(FontWeight::SemiBold).color(fg));
    return into_any_element(std::move(b));
}

AnyElement chip_pill(
    std::string_view id, std::uint64_t key, std::string_view label,
    bool active, const ui::UiPalette& p, std::function<void()> on_click) {
    return pill_button(
        id, key, label,
        active ? p.accent_soft : p.subtle,
        active ? p.accent : p.text_secondary,
        active ? p.accent_border : p.card_border,
        std::move(on_click), std::nullopt, 30.0f);
}

AnyElement empty_state_card(
    ui::UiIcon icon, std::string_view title, std::string_view subtitle,
    const ui::UiPalette& p, std::optional<AnyElement> action) {
    auto box = card_box(p, 18.0f, 22.0f, 16.0f);
    box.items_center().gap(px(8.0f));
    auto icon_wrap = div().flex().items_center().justify_center()
                         .w(px(44.0f)).h(px(44.0f)).rounded(px(22.0f)).bg(p.subtle);
    icon_wrap.child(ui::render_icon(icon, p.text_secondary, 20.0f));
    box.child(std::move(icon_wrap));
    box.child(text(std::string{title}).size(px(14.0f)).weight(FontWeight::Bold).color(p.text));
    if (!subtitle.empty()) box.child(text(std::string{subtitle}).size(px(12.0f)).color(p.text_secondary));
    if (action) box.child(std::move(*action));
    return into_any_element(std::move(box));
}

AnyElement setting_row(
    std::string_view id, std::uint64_t key, std::string_view title, std::string_view subtitle,
    const ui::UiPalette& p, AnyElement trailing, std::function<void()> on_click, bool top_divider) {
    auto row = div().id(id, key).flex().flex_row().items_center().justify_between()
                   .gap(px(10.0f)).w_full().py(px(11.0f));
    if (top_divider) row.border_t_1().border_color(p.divider);
    if (on_click) {
        row.on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    }
    auto texts = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    texts.child(text(std::string{title}).size(px(13.0f)).weight(FontWeight::Medium).color(p.text).ellipsis());
    if (!subtitle.empty()) texts.child(text(std::string{subtitle}).size(px(11.0f)).color(p.text_secondary).ellipsis());
    row.child(std::move(texts));
    row.child(std::move(trailing));
    return into_any_element(std::move(row));
}

AnyElement bottom_sheet_backdrop(
    std::string_view id, const ui::UiPalette& p, float safe_bottom,
    ScrollHandle& scroll, std::function<void()> on_dismiss, Div sheet_content) {
    auto sheet = div().id("sheet_surface").max_h(pct(90.0f)).overflow_y_scroll()
                     .track_scroll(scroll).show_scrollbar(false).occlude(true)
                     .flex().flex_col().w_full().px(px(18.0f)).pt(px(10.0f))
                     .pb(px(std::max(16.0f, safe_bottom + 14.0f))).gap(px(10.0f))
                     .rounded_t(px(22.0f)).bg(p.card).border_t_1().border_color(p.card_border)
                     .on_click([](const ClickEvent& ev, Window&, App&) { ev.stop_propagation(); });

    auto grabber = div().flex().items_center().justify_center().w_full().pb(px(4.0f));
    grabber.child(div().w(px(38.0f)).h(px(4.0f)).rounded(px(2.0f)).bg(p.muted));
    sheet.child(std::move(grabber));
    sheet.child(std::move(sheet_content));

    auto scrim = div().id(id).absolute().inset_0().flex().flex_col().justify_end().bg(p.backdrop)
                     .on_click([cb = std::move(on_dismiss)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    scrim.child(std::move(sheet));
    return into_any_element(std::move(scrim));
}

std::string format_bytes_rate(std::uint64_t bps) { return domain::format_speed(bps); }
std::string format_bytes_total(std::uint64_t bytes) { return domain::format_bytes(bytes); }

} // namespace cclash::android::ui_widgets

namespace cclash::android::views {

using namespace cgui;

AnyElement render_mobile_root(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto root = div().relative().flex().flex_col().w_full().h_full().bg(p.canvas).overflow_hidden();

    const SubPage sp = ctx.router.current_subpage();
    if (vm.onboarding_active || sp == SubPage::Welcome) {
        root.child(render_onboarding_subpage(vm, cbs, ctx));
    } else if (sp != SubPage::None) {
        switch (sp) {
            case SubPage::Profiles:          root.child(render_profiles_subpage(vm, cbs, ctx)); break;
            case SubPage::Dns:               root.child(render_dns_subpage(vm, cbs, ctx)); break;
            case SubPage::Sync:              root.child(render_sync_subpage(vm, cbs, ctx)); break;
            case SubPage::Connections:       root.child(render_connections_subpage(vm, cbs, ctx)); break;
            case SubPage::Stats:             root.child(render_stats_subpage(vm, cbs, ctx)); break;
            case SubPage::DiagnosticsLogs:   root.child(render_diagnostics_subpage(vm, cbs, ctx)); break;
            case SubPage::SystemIntegration: root.child(render_system_integration_subpage(vm, cbs, ctx)); break;
            case SubPage::AdvancedNetwork:   root.child(render_advanced_network_subpage(vm, cbs, ctx)); break;
            case SubPage::Welcome:
            case SubPage::None:              break;
        }
    } else {
        auto body = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden();
        switch (ctx.router.active_tab) {
            case MainTab::Overview: body.child(render_overview_tab(vm, cbs, ctx)); break;
            case MainTab::Nodes:    body.child(render_nodes_tab(vm, cbs, ctx)); break;
            case MainTab::Rules:    body.child(render_rules_tab(vm, cbs, ctx)); break;
            case MainTab::Settings: body.child(render_settings_tab(vm, cbs, ctx)); break;
        }
        root.child(std::move(body));
        root.child(ui_widgets::bottom_nav_bar(
            ctx.router.active_tab, p, ctx.safe_bottom,
            [&ctx](MainTab next) { ctx.navigate_tab(next); }));
    }

    if (ctx.router.has_sheet()) {
        root.child(render_active_sheet(vm, cbs, ctx));
    }

    if (vm.toast.visible && !vm.toast.message.empty()) {
        const Hsla bg = vm.toast.is_error ? p.danger_bg : p.card;
        const Hsla bd = vm.toast.is_error ? p.danger_border : p.card_border;
        const Hsla fg = vm.toast.is_error ? p.danger : p.text;
        auto toast_box = div().id("mobile_toast").absolute()
                             .left(px(16.0f)).right(px(16.0f))
                             .bottom(px(std::max(18.0f, ctx.safe_bottom + 70.0f)))
                             .flex().flex_row().items_center().justify_between().gap(px(8.0f))
                             .px(px(14.0f)).py(px(10.0f)).rounded(px(12.0f))
                             .bg(bg).border_1().border_color(bd)
                             .on_click([&cbs](const ClickEvent&, Window&, App&) {
                                 if (cbs.on_dismiss_toast) cbs.on_dismiss_toast();
                             });
        toast_box.child(text(vm.toast.message).size(px(12.0f)).weight(FontWeight::Medium).color(fg).ellipsis());
        root.child(std::move(toast_box));
    }

    return into_any_element(std::move(root));
}

} // namespace cclash::android::views
