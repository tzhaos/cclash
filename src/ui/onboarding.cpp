#include "cclash/domain/i18n.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

import cgui.kit;
import cclash.ui.common;

#include "ui_internal.hpp"

namespace cclash::ui {

using cclash::i18n::is_zh;
using cclash::i18n::tr;

// ============================================================================
// Authentic 3-Scene Windows 11 Two-Zone Conversational OOBE
// (CCL-22 Language -> CCL-16 Import Subscription -> CCL-17 Preferences)
// Zero 1-2-3-4 numbered step pills / progress bar!
// ============================================================================

cgui::AnyElement render_onboarding(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::Theme& t,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    sync_port_and_url_focus_commit(handles, cbs, window, app);

    const std::uint8_t step = std::min<std::uint8_t>(vm.onboarding_step, 2u);
    const auto vp = window.viewport_size();
    const bool two_col = (vp.width.value >= 860.0f);
    const float right_w = two_col
                              ? std::clamp(vp.width.value - 380.0f, 440.0f, 520.0f)
                              : std::clamp(vp.width.value - 64.0f, 420.0f, 520.0f);

    // 1) 36px OOBE Titlebar: Left [←] (when step > 0) + 22x22 Brand + cclash; Right ONLY Moon/Sun + Win11 [- □ ×]
    auto tb_left = div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .pl(px(12.0f))
                       .gap(px(8.0f));
    if (step > 0u) {
        tb_left.child(
            div()
                .id("onboarding-tb-back")
                .flex()
                .items_center()
                .justify_center()
                .w(px(28.0f))
                .h(px(26.0f))
                .rounded(px(6.0f))
                .bg(p.subtle)
                .cursor_pointer()
                .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                .on_click([prev = static_cast<std::uint8_t>(step - 1u), cb = cbs.on_set_onboarding_step](
                              const ClickEvent&, Window&, App&) {
                    if (cb) cb(prev);
                })
                .child(render_icon(UiIcon::NavBack, p.text_secondary, 15.0f)));
    }
    tb_left
        .child(brand_badge(p.accent, p.on_accent, 22.0f))
        .child(text("cclash").size(px(13.5f)).weight(FontWeight::Bold).color(p.text).no_wrap());

    auto onboarding_titlebar =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(36.0f))
            .flex_shrink_0()
            .bg(p.titlebar)
            .border_b_1()
            .border_color(p.divider)
            .child(std::move(tb_left))
            .child(div().flex_1().h_full())
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .h_full()
                       .child(div()
                                  .id("onboarding-theme-toggle")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(28.0f))
                                  .h(px(26.0f))
                                  .mr(px(8.0f))
                                  .rounded(px(6.0f))
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_toggle_light_dark](const ClickEvent&, Window&, App& a) {
                                      if (cb) {
                                          cb();
                                      } else {
                                          const bool cur_dark = cgui::kit::theme(a).is_dark;
                                          cgui::kit::set_theme(a, cur_dark ? ThemePreset::FluentLight : ThemePreset::FluentDark);
                                      }
                                  })
                                  .child(render_icon(p.is_dark ? UiIcon::Sun : UiIcon::Moon, p.text_secondary, 16.0f)))
                       .child(div()
                                  .id("onboarding-win-min")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(46.0f))
                                  .h_full()
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([](const ClickEvent&, Window& w, App&) { w.minimize(); })
                                  .child(render_icon(UiIcon::WinMin, p.text_secondary, 16.0f)))
                       .child(div()
                                  .id("onboarding-win-max")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(46.0f))
                                  .h_full()
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([](const ClickEvent&, Window& w, App&) { w.toggle_maximize(); })
                                  .child(render_icon(UiIcon::WinMax, p.text_secondary, 16.0f)))
                       .child(div()
                                  .id("onboarding-win-close")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(46.0f))
                                  .h_full()
                                  .cursor_pointer()
                                  .hover([bg = p.danger, fg = p.on_accent](auto& s) { s.bg(bg).text_color(fg); })
                                  .on_click([cb = cbs.on_close_requested](const ClickEvent&, Window& w, App&) {
                                      if (cb) cb();
                                      else w.close();
                                  })
                                  .child(render_icon(UiIcon::WinClose, p.text_secondary, 16.0f))));

    // 2) Left Hero Zone Authentic 180x136 Layered Win11 Artwork + 24px Bold Headline + 13px Subtitle
    static constexpr std::string_view kFlowArrowSvg =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 42 36\" fill=\"none\" "
        "stroke=\"currentColor\" stroke-width=\"1.8\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
        "<path d=\"M2 6 C24 6 26 28 39 28\"/>"
        "<path d=\"M33 23.5 L39.5 28 L33 32.5\"/></svg>";

    auto make_cat_plate = [&]() {
        return div()
            .absolute()
            .left(px(124.0f))
            .top(px(34.0f))
            .flex()
            .items_center()
            .justify_center()
            .w(px(56.0f))
            .h(px(56.0f))
            .rounded(px(15.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.accent_border)
            .shadow(t.shadow_sheet())
            .child(brand_badge(p.accent, p.on_accent, 48.0f));
    };

    AnyElement hero_artwork;
    std::string_view headline;
    std::string_view subtitle;

    if (step == 0u) {
        headline = tr("选择语言", "Select Language");
        subtitle = tr("已自动匹配当前系统语言", "Automatically matched your system language");
        hero_artwork = into_any_element(
            div()
                .relative()
                .w(px(180.0f))
                .h(px(136.0f))
                .flex_shrink_0()
                .child(div()
                           .absolute()
                           .left(px(0.0f))
                           .top(px(10.0f))
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .w(px(76.0f))
                           .h(px(56.0f))
                           .px(px(14.0f))
                           .rounded(px(12.0f))
                           .bg(p.accent_soft)
                           .border_1()
                           .border_color(p.accent_border)
                           .child(render_icon(UiIcon::Globe, p.accent, 22.0f))
                           .child(text("A").size(px(18.0f)).weight(FontWeight::Bold).color(p.accent).no_wrap()))
                .child(div()
                           .absolute()
                           .left(px(16.0f))
                           .top(px(50.0f))
                           .flex()
                           .flex_col()
                           .justify_between()
                           .w(px(80.0f))
                           .h(px(62.0f))
                           .px(px(11.0f))
                           .py(px(10.0f))
                           .rounded(px(12.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(p.accent_border)
                           .shadow(t.shadow_popover())
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap(px(6.0f))
                                      .child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(p.success))
                                      .child(div().w(px(40.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.35f))))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .justify_between()
                                      .child(text("文").size(px(21.0f)).weight(FontWeight::Bold).color(p.accent).no_wrap())
                                      .child(div()
                                                 .flex()
                                                 .flex_col()
                                                 .gap(px(5.0f))
                                                 .child(div().w(px(24.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.text.with_alpha(0.65f)))
                                                 .child(div().w(px(18.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.4f))))))
                .child(div()
                           .absolute()
                           .left(px(82.0f))
                           .top(px(36.0f))
                           .w(px(42.0f))
                           .h(px(36.0f))
                           .child(svg_icon_doc(kFlowArrowSvg).w(px(42.0f)).h(px(36.0f)).text_color(p.accent)))
                .child(make_cat_plate()));
    } else if (step == 1u) {
        headline = tr("导入订阅", "Import Subscription");
        subtitle = tr("迁移已有配置或添加订阅链接", "Migrate existing profiles or add a subscription URL");
        hero_artwork = into_any_element(
            div()
                .relative()
                .w(px(180.0f))
                .h(px(136.0f))
                .flex_shrink_0()
                .child(div()
                           .absolute()
                           .left(px(0.0f))
                           .top(px(14.0f))
                           .flex()
                           .flex_col()
                           .justify_center()
                           .gap(px(7.0f))
                           .w(px(78.0f))
                           .h(px(56.0f))
                           .px(px(12.0f))
                           .rounded(px(12.0f))
                           .bg(p.accent_soft)
                           .border_1()
                           .border_color(p.accent_border)
                           .child(div().w(px(36.0f)).h(px(4.0f)).rounded(px(2.0f)).bg(p.accent.with_alpha(0.45f)))
                           .child(div().w(px(52.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.accent.with_alpha(0.25f)))
                           .child(div().w(px(42.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.accent.with_alpha(0.25f))))
                .child(div()
                           .absolute()
                           .left(px(14.0f))
                           .top(px(52.0f))
                           .flex()
                           .flex_col()
                           .justify_center()
                           .gap(px(8.0f))
                           .w(px(82.0f))
                           .h(px(60.0f))
                           .px(px(12.0f))
                           .rounded(px(12.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(p.accent_border)
                           .shadow(t.shadow_popover())
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap(px(6.0f))
                                      .child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(p.success))
                                      .child(div().w(px(42.0f)).h(px(4.0f)).rounded(px(2.0f)).bg(p.text.with_alpha(0.75f))))
                           .child(div().w(px(56.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.4f)))
                           .child(div().w(px(40.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.28f))))
                .child(div()
                           .absolute()
                           .left(px(82.0f))
                           .top(px(36.0f))
                           .w(px(42.0f))
                           .h(px(36.0f))
                           .child(svg_icon_doc(kFlowArrowSvg).w(px(42.0f)).h(px(36.0f)).text_color(p.accent)))
                .child(make_cat_plate()));
    } else {
        headline = tr("运行偏好", "Preferences");
        subtitle = tr("进入后可随时在设置中更改", "Change anytime later in Settings");
        auto slider_row = [&](float y_top, float fill_w, Hsla fill_col, float knob_x, Hsla knob_bg, Hsla knob_bd) {
            return div()
                .absolute()
                .left(px(0.0f))
                .top(px(y_top - 4.0f))
                .w(px(148.0f))
                .h(px(12.0f))
                .child(div()
                           .absolute()
                           .left(px(18.0f))
                           .top(px(4.0f))
                           .w(px(112.0f))
                           .h(px(4.0f))
                           .rounded(px(2.0f))
                           .bg(p.subtle)
                           .overflow_hidden()
                           .child(div().w(px(fill_w)).h_full().rounded(px(2.0f)).bg(fill_col)))
                .child(div()
                           .absolute()
                           .left(px(knob_x))
                           .top(px(0.0f))
                           .w(px(12.0f))
                           .h(px(12.0f))
                           .rounded_full()
                           .bg(knob_bg)
                           .border_2()
                           .border_color(knob_bd));
        };
        hero_artwork = into_any_element(
            div()
                .relative()
                .w(px(180.0f))
                .h(px(136.0f))
                .flex_shrink_0()
                .child(div()
                           .absolute()
                           .left(px(24.0f))
                           .top(px(6.0f))
                           .w(px(136.0f))
                           .h(px(92.0f))
                           .rounded(px(14.0f))
                           .bg(p.accent_soft)
                           .border_1()
                           .border_color(p.accent_border)
                           .opacity(0.85f))
                .child(div()
                           .absolute()
                           .left(px(0.0f))
                           .top(px(30.0f))
                           .relative()
                           .w(px(148.0f))
                           .h(px(92.0f))
                           .rounded(px(14.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(p.accent_border)
                           .shadow(t.shadow_sheet())
                           .child(slider_row(22.0f, 74.0f, p.accent, 86.0f, p.accent, p.card))
                           .child(slider_row(46.0f, 92.0f, p.success, 104.0f, p.success, p.card))
                           .child(slider_row(70.0f, 38.0f, p.text_secondary, 50.0f, p.card, p.text_secondary)))
                .child(div()
                           .absolute()
                           .left(px(122.0f))
                           .top(px(12.0f))
                           .flex()
                           .items_center()
                           .justify_center()
                           .w(px(48.0f))
                           .h(px(48.0f))
                           .rounded(px(14.0f))
                           .bg(p.success_bg)
                           .border_1()
                           .border_color(p.success_border)
                           .shadow(t.shadow_popover())
                           .child(render_icon(UiIcon::ShieldCheck, p.success, 24.0f))));
    }

    auto hero_zone =
        div()
            .flex()
            .flex_col()
            .when(two_col, [](auto& d) { d.w(px(268.0f)).items_start(); })
            .when(!two_col, [](auto& d) { d.w(px(520.0f)).items_start(); })
            .gap(px(14.0f))
            .flex_shrink_0()
            .child(std::move(hero_artwork))
            .child(text(headline).size(px(24.0f)).weight(FontWeight::Bold).color(p.text))
            .child(text(subtitle).size(px(13.0f)).color(p.text_secondary));

    // 3) Right Cards Zone
    auto cards_col = div()
                         .flex()
                         .flex_col()
                         .w(px(right_w))
                         .gap(px(12.0f))
                         .flex_shrink_0();

    if (step == 0u) {
        // Scene 0 (CCL-22 — Language Selection)
        const bool sel_zh = is_zh();
        auto make_lang_row = [&](std::string_view id, std::string_view title,
                                 bool selected, bool is_sys_lang,
                                 domain::Language target_lang, bool target_loc_terms) {
            auto row = div()
                           .id(id)
                           .relative()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .w_full()
                           .h(px(62.0f))
                           .px(px(18.0f))
                           .bg(transparent_black())
                           .cursor_pointer()
                           .hover([hv = p.subtle.with_alpha(0.45f)](auto& s) { s.bg(hv); })
                           .on_click([target_lang, target_loc_terms,
                                      on_lang = cbs.on_select_language,
                                      on_loc = cbs.on_set_localize_terms](const ClickEvent&, Window&, App&) {
                               if (on_lang) on_lang(target_lang);
                               if (on_loc) on_loc(target_loc_terms);
                           });
            if (selected) {
                row.child(div()
                              .absolute()
                              .left_0()
                              .top(px(16.0f))
                              .w(px(3.0f))
                              .h(px(30.0f))
                              .rounded(px(1.5f))
                              .bg(p.accent));
            }

            auto left = div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .gap(px(12.0f))
                            .child(div()
                                       .flex()
                                       .items_center()
                                       .justify_center()
                                       .w(px(18.0f))
                                       .h(px(18.0f))
                                       .rounded_full()
                                       .bg(selected ? p.accent : transparent_black())
                                       .border_1()
                                       .border_color(selected ? p.accent : p.card_border)
                                       .when(selected, [&](auto& d) {
                                           d.child(render_icon(UiIcon::Check, p.on_accent, 10.5f));
                                       }))
                            .child(text(title)
                                       .size(px(14.0f))
                                       .weight(selected ? FontWeight::SemiBold : FontWeight::Medium)
                                       .color(p.text)
                                       .no_wrap());
            row.child(std::move(left));
            if (is_sys_lang) {
                row.child(status_pill(
                    tr("系统语言", "System"),
                    p.accent_soft,
                    p.accent,
                    p.accent_border,
                    p, false, 20.0f, 8.0f, 6.0f, 10.5f));
            }
            return row;
        };

        auto lang_card = div()
                             .flex()
                             .flex_col()
                             .w_full()
                             .rounded(px(12.0f))
                             .bg(p.card)
                             .border_1()
                             .border_color(p.card_border)
                             .overflow_hidden()
                             .child(make_lang_row("onboarding-lang-zh", "简体中文",
                                                  sel_zh, vm.system_lang_is_zh, domain::Language::ZhCn, true))
                             .child(div().h(px(1.0f)).mx(px(18.0f)).bg(p.divider))
                             .child(make_lang_row("onboarding-lang-en", "English",
                                                  !sel_zh, !vm.system_lang_is_zh, domain::Language::EnUs, false));

        auto terms_card = div()
                              .flex()
                              .flex_row()
                              .items_center()
                              .justify_between()
                              .w_full()
                              .h(px(52.0f))
                              .px(px(18.0f))
                              .rounded(px(12.0f))
                              .bg(p.card)
                              .border_1()
                              .border_color(p.card_border)
                              .child(text(tr("中文术语", "Chinese Terms"))
                                         .size(px(13.0f))
                                         .weight(FontWeight::Medium)
                                         .color(p.text)
                                         .no_wrap())
                              .child(cclash_toggle(window, "onboarding-sw-terms", vm.settings.localize_terms, p, p.accent,
                                                   cbs.on_set_localize_terms));

        cards_col.child(std::move(lang_card)).child(std::move(terms_card));
    } else if (step == 1u) {
        // Scene 1 (CCL-16 — Import Subscription: Explicit-Consent Existing Clients + Add Subscription)
        cards_col.child(text(tr("已有客户端", "Existing Clients"))
                            .size(px(13.5f))
                            .weight(FontWeight::Bold)
                            .color(p.text)
                            .no_wrap());

        if (!vm.external_scan_consented) {
            auto consent_card =
                div()
                    .flex()
                    .flex_col()
                    .w_full()
                    .p(px(18.0f))
                    .rounded(px(12.0f))
                    .bg(p.card)
                    .border_1()
                    .border_color(p.card_border)
                    .child(div()
                               .flex()
                               .flex_row()
                               .items_start()
                               .gap(px(12.0f))
                               .child(div()
                                          .flex()
                                          .items_center()
                                          .justify_center()
                                          .w(px(32.0f))
                                          .h(px(32.0f))
                                          .mt(px(2.0f))
                                          .flex_shrink_0()
                                          .rounded(px(8.0f))
                                          .bg(p.accent_soft)
                                          .border_1()
                                          .border_color(p.accent_border)
                                          .child(render_icon(UiIcon::ShieldCheck, p.accent, 17.0f)))
                               .child(div()
                                          .flex()
                                          .flex_col()
                                          .gap(px(2.0f))
                                          .flex_1()
                                          .min_w(px(0.0f))
                                          .child(text(tr("查找本机 Clash 配置", "Find Local Clash Profiles"))
                                                     .size(px(13.5f))
                                                     .weight(FontWeight::SemiBold)
                                                     .color(p.text)
                                                     .ellipsis())
                                          .child(text(tr("点击后只读查找默认目录", "Read-only scan of standard folders upon click"))
                                                     .size(px(12.0f))
                                                     .color(p.text_secondary)
                                                     .ellipsis())
                                          .child(div()
                                                     .flex()
                                                     .flex_row()
                                                     .items_center()
                                                     .justify_start()
                                                     .pt(px(10.0f))
                                                     .gap(px(10.0f))
                                                     .child(div()
                                                                .id("onboarding-ext-allow-scan")
                                                                .flex()
                                                                .items_center()
                                                                .justify_center()
                                                                .h(px(30.0f))
                                                                .px(px(18.0f))
                                                                .rounded(px(7.0f))
                                                                .bg(p.accent)
                                                                .cursor_pointer()
                                                                .on_click([cb = cbs.on_consent_scan_external_clash](const ClickEvent&, Window&, App&) {
                                                                    if (cb) cb();
                                                                })
                                                                .child(text(tr("允许并查找", "Allow & Scan"))
                                                                           .size(px(12.0f))
                                                                           .weight(FontWeight::SemiBold)
                                                                           .color(p.on_accent)
                                                                           .no_wrap()))
                                                     .child(div()
                                                                .id("onboarding-ext-pick-dir")
                                                                .flex()
                                                                .flex_row()
                                                                .items_center()
                                                                .justify_center()
                                                                .gap(px(6.0f))
                                                                .h(px(30.0f))
                                                                .px(px(12.0f))
                                                                .rounded(px(7.0f))
                                                                .bg(p.subtle)
                                                                .border_1()
                                                                .border_color(p.card_border)
                                                                .cursor_pointer()
                                                                .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                                                .on_click([cb = cbs.on_pick_external_clash_dir](const ClickEvent&, Window&, App&) {
                                                                    if (cb) cb();
                                                                })
                                                                .child(render_icon(UiIcon::Folder, p.text_secondary, 13.5f))
                                                                .child(text(tr("指定目录...", "Choose Folder..."))
                                                                           .size(px(12.0f))
                                                                           .weight(FontWeight::Medium)
                                                                           .color(p.text)
                                                                           .no_wrap())))));
            cards_col.child(std::move(consent_card));
        } else {
            auto list_wrap = div()
                                 .id("onboarding-ext-list")
                                 .flex()
                                 .flex_col()
                                 .w_full()
                                 .max_h(px(156.0f))
                                 .rounded(px(9.0f))
                                 .bg(p.canvas)
                                 .border_1()
                                 .border_color(p.card_border)
                                 .overflow_y_scroll()
                                 .track_scroll(handles.ext_import_scroll);
            if (vm.external_scan_busy) {
                list_wrap.child(
                    div()
                        .flex()
                        .items_center()
                        .justify_center()
                        .w_full()
                        .h(px(56.0f))
                        .child(text(tr("正在查找...", "Scanning...")).size(px(12.0f)).color(p.muted)));
            } else if (vm.external_profiles.empty()) {
                list_wrap.child(
                    div()
                        .flex()
                        .items_center()
                        .justify_center()
                        .w_full()
                        .h(px(56.0f))
                        .child(text(tr("未发现其他 Clash 配置文件", "No local Clash profiles found"))
                                   .size(px(12.0f))
                                   .color(p.muted)));
            } else {
                for (std::size_t i = 0; i < vm.external_profiles.size(); ++i) {
                    const auto& item = vm.external_profiles[i];
                    auto erow = div()
                                    .id(ElementId::indexed("onboarding-ext-row", i))
                                    .flex()
                                    .flex_row()
                                    .items_center()
                                    .justify_between()
                                    .w_full()
                                    .h(px(50.0f))
                                    .px(px(12.0f))
                                    .gap(px(10.0f))
                                    .flex_shrink_0()
                                    .cursor_pointer()
                                    .hover([hv = p.subtle.with_alpha(0.5f)](auto& s) { s.bg(hv); })
                                    .on_click([id = item.id, next = !item.selected, cb = cbs.on_toggle_external_profile_select](
                                                  const ClickEvent&, Window&, App&) {
                                        if (cb) cb(id, next);
                                    });
                    if (i > 0) erow.border_t_1().border_color(p.divider);
                    erow.child(div()
                                   .flex()
                                   .flex_row()
                                   .items_center()
                                   .gap(px(10.0f))
                                   .flex_1()
                                   .min_w(px(0.0f))
                                   .child(div()
                                              .flex()
                                              .items_center()
                                              .justify_center()
                                              .w(px(18.0f))
                                              .h(px(18.0f))
                                              .flex_shrink_0()
                                              .rounded(px(5.0f))
                                              .bg(item.selected ? p.accent : p.card)
                                              .border_1()
                                              .border_color(item.selected ? p.accent : p.card_border)
                                              .when(item.selected, [&](auto& d) {
                                                  d.child(render_icon(UiIcon::Check, p.on_accent, 11.0f));
                                              }))
                                   .child(div()
                                              .flex()
                                              .flex_col()
                                              .justify_center()
                                              .gap(px(3.0f))
                                              .flex_1()
                                              .min_w(px(0.0f))
                                              .child(text(item.name)
                                                         .size(px(13.0f))
                                                         .weight(FontWeight::SemiBold)
                                                         .color(item.already_exists ? p.muted : p.text)
                                                         .ellipsis())
                                              .child(div()
                                                         .flex()
                                                         .flex_row()
                                                         .items_center()
                                                         .child(status_pill(
                                                             item.source_app,
                                                             item.selected ? p.accent_soft : p.subtle,
                                                             item.selected ? p.accent : p.muted,
                                                             item.selected ? p.accent_border : p.card_border,
                                                             p, false, 18.0f, 6.0f, 4.0f, 10.0f)))))
                        .child(text(item.meta_text).size(px(11.5f)).color(p.muted).no_wrap());
                    list_wrap.child(std::move(erow));
                }
            }

            std::size_t selected_ext_count = 0;
            bool all_ext_imported = !vm.external_profiles.empty();
            for (const auto& item : vm.external_profiles) {
                if (item.selected && !item.already_exists) ++selected_ext_count;
                if (!item.already_exists) all_ext_imported = false;
            }
            const std::string ext_btn_label =
                selected_ext_count > 0
                    ? (is_zh() ? std::format("导入选中 ({})", selected_ext_count)
                               : std::format("Import Selected ({})", selected_ext_count))
                    : (all_ext_imported ? std::string(tr("已导入", "Imported"))
                                        : std::string(tr("导入", "Import")));
            const auto ext_btn_bg = (selected_ext_count > 0) ? p.accent : p.subtle;
            const auto ext_btn_fg = (selected_ext_count > 0) ? p.on_accent : p.text_secondary;

            auto disc_card =
                div()
                    .flex()
                    .flex_col()
                    .w_full()
                    .p(px(14.0f))
                    .gap(px(10.0f))
                    .rounded(px(12.0f))
                    .bg(p.card)
                    .border_1()
                    .border_color(p.card_border)
                    .child(div()
                               .flex()
                               .flex_row()
                               .items_center()
                               .justify_between()
                               .px(px(2.0f))
                               .child(text(tr("本机配置", "Local Profiles"))
                                          .size(px(11.5f))
                                          .weight(FontWeight::Medium)
                                          .color(p.muted)
                                          .no_wrap())
                               .child(div()
                                          .id("onboarding-ext-rescan")
                                          .cursor_pointer()
                                          .on_click([cb = cbs.on_consent_scan_external_clash](const ClickEvent&, Window&, App&) {
                                              if (cb) cb();
                                          })
                                          .child(text(tr("重新查找", "Rescan"))
                                                     .size(px(11.5f))
                                                     .weight(FontWeight::SemiBold)
                                                     .color(p.accent)
                                                     .no_wrap())))
                    .child(std::move(list_wrap))
                    .child(div()
                               .flex()
                               .flex_row()
                               .items_center()
                               .justify_between()
                               .gap(px(8.0f))
                               .child(div()
                                          .id("onboarding-ext-pick-dir2")
                                          .flex()
                                          .flex_row()
                                          .items_center()
                                          .justify_center()
                                          .gap(px(6.0f))
                                          .h(px(28.0f))
                                          .px(px(10.0f))
                                          .rounded(px(6.0f))
                                          .bg(p.subtle)
                                          .border_1()
                                          .border_color(p.card_border)
                                          .cursor_pointer()
                                          .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                          .on_click([cb = cbs.on_pick_external_clash_dir](const ClickEvent&, Window&, App&) {
                                              if (cb) cb();
                                          })
                                          .child(render_icon(UiIcon::Folder, p.text_secondary, 13.0f))
                                          .child(text(tr("指定目录...", "Choose Folder...")).size(px(11.5f)).color(p.text).no_wrap()))
                               .child(div()
                                          .id("onboarding-ext-confirm")
                                          .flex()
                                          .items_center()
                                          .justify_center()
                                          .h(px(28.0f))
                                          .px(px(14.0f))
                                          .rounded(px(6.0f))
                                          .bg(ext_btn_bg)
                                          .cursor_pointer()
                                          .on_click([cb = cbs.on_confirm_import_external_profiles](const ClickEvent&, Window&, App&) {
                                              if (cb) cb();
                                          })
                                          .child(text(ext_btn_label)
                                                     .size(px(11.5f))
                                                     .weight(FontWeight::SemiBold)
                                                     .color(ext_btn_fg)
                                                     .no_wrap())));
            cards_col.child(std::move(disc_card));
        }

        cards_col.child(text(tr("添加订阅", "Add Subscription"))
                            .size(px(13.5f))
                            .weight(FontWeight::Bold)
                            .color(p.text)
                            .no_wrap());

        auto manual_card =
            div()
                .flex()
                .flex_col()
                .w_full()
                .p(px(16.0f))
                .gap(px(12.0f))
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.card_border)
                .child(fluent_text_box(
                    window, app, "onboarding-sub-url", handles.onboarding_url,
                    "https://... · clash:// · Base64", p, right_w - 32.0f, 34.0f))
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .gap(px(8.0f))
                           .child(div()
                                      .id("onboarding-import-local")
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .gap(px(6.0f))
                                      .h(px(30.0f))
                                      .px(px(12.0f))
                                      .rounded(px(7.0f))
                                      .bg(p.subtle)
                                      .border_1()
                                      .border_color(p.card_border)
                                      .cursor_pointer()
                                      .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                      .on_click([cb = cbs.on_import_local_file](const ClickEvent&, Window&, App&) {
                                          if (cb) cb();
                                      })
                                      .child(render_icon(UiIcon::Folder, p.text_secondary, 13.5f))
                                      .child(text(tr("本地文件...", "Local File...")).size(px(11.5f)).weight(FontWeight::Medium).color(p.text).no_wrap()))
                           .child(div()
                                      .id("onboarding-import-btn")
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .h(px(30.0f))
                                      .px(px(16.0f))
                                      .rounded(px(7.0f))
                                      .bg(p.accent)
                                      .cursor_pointer()
                                      .on_click([ent = handles.onboarding_url, cb = cbs.on_import_profile](
                                                    const ClickEvent&, Window&, App& a) {
                                          if (cb && ent.valid()) {
                                              cb(ent.read(a).value(), {});
                                          }
                                      })
                                      .child(text(tr("导入", "Import"))
                                                 .size(px(11.5f))
                                                 .weight(FontWeight::SemiBold)
                                                 .color(p.on_accent)
                                                 .no_wrap())));
        cards_col.child(std::move(manual_card));

        if (!vm.onboarding_imported_name.empty()) {
            cards_col.child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(8.0f))
                    .w_full()
                    .px(px(14.0f))
                    .py(px(10.0f))
                    .rounded(px(10.0f))
                    .bg(p.success_bg)
                    .border_1()
                    .border_color(p.success_border)
                    .child(render_icon(UiIcon::CheckCircle, p.success, 15.0f))
                    .child(text(tr("已导入订阅", "Subscription Imported"))
                               .size(px(12.0f))
                               .weight(FontWeight::SemiBold)
                               .color(p.success)
                               .no_wrap())
                    .child(text(vm.onboarding_imported_name)
                               .size(px(12.0f))
                               .weight(FontWeight::Medium)
                               .color(p.text)
                               .ellipsis()));
        }
    } else {
        // Scene 2 (CCL-17 — Preferences: Card 1 (2 rows) + Card 2 (3 rows), inset dividers)
        const auto& st = vm.settings;
        auto pref_row = [&](std::string_view label, AnyElement ctrl) {
            return div()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .w_full()
                .h(px(48.0f))
                .px(px(18.0f))
                .gap(px(12.0f))
                .child(text(label).size(px(13.0f)).weight(FontWeight::Medium).color(p.text).no_wrap())
                .child(std::move(ctrl));
        };

        auto card1 = div()
                         .flex()
                         .flex_col()
                         .w_full()
                         .rounded(px(12.0f))
                         .bg(p.card)
                         .border_1()
                         .border_color(p.card_border)
                         .overflow_hidden()
                         .child(pref_row(
                             tr("内置分流规则", "Built-in Routing Rules"),
                             cclash_toggle(window, "onboarding-sw-builtin", vm.builtin_rules_enabled, p, p.accent,
                                           cbs.on_toggle_builtin_rules_stage)))
                         .child(div().h(px(1.0f)).mx(px(18.0f)).bg(p.divider))
                         .child(pref_row(
                             tr("防断网保护", "Fail-Safe Guard"),
                             cclash_toggle(window, "onboarding-sw-canary", st.preflight_canary_enabled, p, p.accent,
                                           cbs.on_set_preflight_canary)));

        auto card2 = div()
                         .flex()
                         .flex_col()
                         .w_full()
                         .rounded(px(12.0f))
                         .bg(p.card)
                         .border_1()
                         .border_color(p.card_border)
                         .overflow_hidden()
                         .child(pref_row(
                             tr("定时刷新订阅", "Scheduled Refresh"),
                             hourly_schedule_control(
                                 window, app, "onboarding-sub-sched", handles.settings_sub_hours,
                                 st.subscription_update_interval_hours, st.auto_update_subscriptions, p,
                                 cbs.on_set_subscription_update_interval, cbs.on_set_auto_update_subscriptions,
                                 &handles.last_synced_sub_hours)))
                         .child(div().h(px(1.0f)).mx(px(18.0f)).bg(p.divider))
                         .child(pref_row(
                             tr("用尽自动切备用", "Auto Failover Backup"),
                             cclash_toggle(window, "onboarding-sw-failover", st.auto_failover_backup, p, p.accent,
                                           cbs.on_set_auto_failover_backup)))
                         .child(div().h(px(1.0f)).mx(px(18.0f)).bg(p.divider))
                         .child(pref_row(
                             tr("混合端口", "Mixed Port"),
                             fluent_number_box(
                                 window, app, "onboarding-in-port", handles.settings_port, st.mixed_port, p, 96.0f, 26.0f,
                                 cbs.on_set_mixed_port, &handles.last_synced_port)));

        cards_col.child(std::move(card1)).child(std::move(card2));
    }

    // 4) Bottom Footer Row
    auto footer_left = div().flex().flex_row().items_center();
    if (step < 2u) {
        footer_left.child(
            div()
                .id("onboarding-skip-all")
                .flex()
                .items_center()
                .justify_center()
                .h(px(36.0f))
                .ml(px(-10.0f))
                .px(px(10.0f))
                .rounded(px(8.0f))
                .cursor_pointer()
                .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                .on_click([cb = cbs.on_skip_onboarding_all](const ClickEvent&, Window&, App&) {
                    if (cb) cb();
                })
                .child(text(tr("全部跳过", "Skip All")).size(px(12.5f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap()));
    }

    auto footer_right = div().flex().flex_row().items_center().gap(px(10.0f));
    if (step >= 1u) {
        footer_right.child(
            div()
                .id("onboarding-skip-step")
                .flex()
                .items_center()
                .justify_center()
                .h(px(36.0f))
                .min_w(px(82.0f))
                .px(px(18.0f))
                .rounded(px(8.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.card_border)
                .cursor_pointer()
                .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                .on_click([step, on_skip = cbs.on_onboarding_skip_step, on_all = cbs.on_skip_onboarding_all](
                              const ClickEvent&, Window&, App&) {
                    if (step >= 2u && on_all) on_all();
                    else if (on_skip) on_skip();
                    else if (on_all) on_all();
                })
                .child(text(tr("跳过", "Skip")).size(px(12.5f)).weight(FontWeight::Medium).color(p.text).no_wrap()));
    }
    footer_right.child(
        div()
            .id("onboarding-next")
            .flex()
            .items_center()
            .justify_center()
            .h(px(36.0f))
            .min_w(px(104.0f))
            .px(px(22.0f))
            .rounded(px(8.0f))
            .bg(p.accent)
            .cursor_pointer()
            .on_click([step,
                       ent = handles.onboarding_url,
                       on_import = cbs.on_import_profile,
                       cb = cbs.on_onboarding_next_or_finish](const ClickEvent&, Window&, App& a) {
                if (step == 1u && on_import && ent.valid()) {
                    const std::string raw = ent.read(a).value();
                    if (std::any_of(raw.begin(), raw.end(), [](unsigned char ch) {
                            return ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n';
                        })) {
                        on_import(raw, {});
                        ent.update(a, [](InputState& s, Context<InputState>&) { s.set_value(""); });
                    }
                }
                if (cb) cb();
            })
            .child(text(step < 2u ? tr("继续", "Continue") : tr("开始使用", "Get Started"))
                       .size(px(12.5f))
                       .weight(FontWeight::SemiBold)
                       .color(p.on_accent)
                       .no_wrap()));

    const float footer_w = two_col ? (268.0f + 48.0f + right_w) : right_w;
    auto bottom_footer =
        div()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w(px(footer_w))
            .h(px(40.0f))
            .flex_shrink_0()
            .child(std::move(footer_left))
            .child(std::move(footer_right));

    auto stage_body =
        div()
            .flex()
            .when(two_col, [](auto& d) { d.flex_row().items_center().justify_center().gap(px(48.0f)); })
            .when(!two_col, [](auto& d) { d.flex_col().items_center().justify_center().gap(px(20.0f)); })
            .flex_1()
            .w_full()
            .px(px(32.0f))
            .child(std::move(hero_zone))
            .child(std::move(cards_col));

    auto onboarding_canvas =
        div()
            .relative()
            .flex()
            .flex_col()
            .items_center()
            .justify_between()
            .flex_1()
            .min_h(px(0.0f))
            .w_full()
            .pb(px(32.0f))
            .bg(p.canvas)
            .overflow_hidden()
            .child(div()
                       .absolute()
                       .left(px(16.0f))
                       .top(px(36.0f))
                       .w(px(260.0f))
                       .h(px(260.0f))
                       .rounded_full()
                       .bg(p.accent.with_alpha(p.is_dark ? 0.07f : 0.05f)))
            .child(div()
                       .absolute()
                       .left(px(148.0f))
                       .top(px(172.0f))
                       .w(px(200.0f))
                       .h(px(200.0f))
                       .rounded_full()
                       .bg(p.success.with_alpha(p.is_dark ? 0.05f : 0.035f)))
            .child(std::move(stage_body))
            .child(std::move(bottom_footer));

    return into_any_element(
        div()
            .id("cclash-onboarding-root")
            .flex()
            .flex_col()
            .size_full()
            .bg(p.canvas)
            .text_color(p.text)
            .child(std::move(onboarding_titlebar))
            .child(std::move(onboarding_canvas)));
}

} // namespace cclash::ui
