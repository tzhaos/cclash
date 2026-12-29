#include "cclash/domain/i18n.hpp"
#include "cclash/engine/control_ops.hpp"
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
// Desktop v2 1-Screen 2-Card Cold-Start Onboarding (ART-WIN-01)
// Left: cat-and-config vector illustration
// Right: 导入订阅 + Card 1 (订阅链接) + Card 2 (查找本机客户端) + 跳过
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

    const auto vp = window.viewport_size();
    const bool two_col = (vp.width.value >= 860.0f);
    const float right_w = two_col
                              ? std::clamp(vp.width.value - 450.0f, 440.0f, 496.0f)
                              : std::clamp(vp.width.value - 64.0f, 400.0f, 496.0f);

    // 1) 36px Clean Titlebar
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
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .pl(px(14.0f))
                       .gap(px(8.0f))
                       .child(brand_badge(p.accent, p.on_accent, 22.0f))
                       .child(text("cclash").size(px(14.0f)).weight(FontWeight::Bold).color(p.text).no_wrap())
                       .child(text(std::format("v{}", engine::kAppVersion))
                                  .size(px(11.0f))
                                  .weight(FontWeight::Medium)
                                  .color(p.muted)
                                  .no_wrap()))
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

    // 2) Left Cat-and-Config Vector Illustration (ART-WIN-01)
    static constexpr std::string_view kFlowArrowSvg =
        "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 46 38\" fill=\"none\" "
        "stroke=\"currentColor\" stroke-width=\"1.9\" stroke-linecap=\"round\" stroke-linejoin=\"round\">"
        "<path d=\"M2 6 C24 6 28 28 42 28\"/>"
        "<path d=\"M36 23.2 L42.5 28 L36 32.8\"/></svg>";

    auto illustration =
        div()
            .relative()
            .flex()
            .items_center()
            .justify_center()
            .w(px(284.0f))
            .h(px(284.0f))
            .flex_shrink_0()
            .rounded_full()
            .bg(p.accent.with_alpha(p.is_dark ? 0.09f : 0.06f))
            .child(div()
                       .absolute()
                       .left(px(30.0f))
                       .top(px(30.0f))
                       .w(px(224.0f))
                       .h(px(224.0f))
                       .rounded_full()
                       .border_1()
                       .border_color(p.accent.with_alpha(p.is_dark ? 0.22f : 0.16f)))
            .child(div()
                       .absolute()
                       .left(px(50.0f))
                       .top(px(74.0f))
                       .w(px(7.0f))
                       .h(px(7.0f))
                       .rounded_full()
                       .bg(p.accent.with_alpha(0.32f)))
            .child(div()
                       .absolute()
                       .right(px(58.0f))
                       .bottom(px(66.0f))
                       .w(px(7.0f))
                       .h(px(7.0f))
                       .rounded_full()
                       .bg(p.accent))
            .child(div()
                       .relative()
                       .w(px(196.0f))
                       .h(px(124.0f))
                       // Back config sheet
                       .child(div()
                                  .absolute()
                                  .left(px(6.0f))
                                  .top(px(10.0f))
                                  .flex()
                                  .flex_col()
                                  .justify_center()
                                  .gap(px(7.0f))
                                  .w(px(80.0f))
                                  .h(px(56.0f))
                                  .px(px(12.0f))
                                  .rounded(px(10.0f))
                                  .bg(p.card)
                                  .border_1()
                                  .border_color(p.accent_border.with_alpha(0.75f))
                                  .child(div().w(px(34.0f)).h(px(4.0f)).rounded(px(2.0f)).bg(p.accent.with_alpha(0.38f)))
                                  .child(div().w(px(52.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.28f)))
                                  .child(div().w(px(40.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.22f))))
                       // Front active config sheet
                       .child(div()
                                  .absolute()
                                  .left(px(24.0f))
                                  .top(px(46.0f))
                                  .flex()
                                  .flex_col()
                                  .justify_center()
                                  .gap(px(7.0f))
                                  .w(px(84.0f))
                                  .h(px(60.0f))
                                  .px(px(12.0f))
                                  .rounded(px(10.0f))
                                  .bg(p.card)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .shadow(t.shadow_popover())
                                  .child(div()
                                             .flex()
                                             .flex_row()
                                             .items_center()
                                             .gap(px(6.0f))
                                             .child(div().w(px(6.5f)).h(px(6.5f)).rounded_full().bg(p.success))
                                             .child(div().w(px(42.0f)).h(px(4.0f)).rounded(px(2.0f)).bg(p.text.with_alpha(0.72f))))
                                  .child(div().w(px(56.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.35f)))
                                  .child(div().w(px(38.0f)).h(px(3.5f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.24f))))
                       // Flow arrow
                       .child(div()
                                  .absolute()
                                  .left(px(90.0f))
                                  .top(px(30.0f))
                                  .w(px(46.0f))
                                  .h(px(38.0f))
                                  .child(svg_icon_doc(kFlowArrowSvg).w(px(46.0f)).h(px(38.0f)).text_color(p.accent)))
                       // Floating cat badge plate
                       .child(div()
                                  .absolute()
                                  .left(px(136.0f))
                                  .top(px(32.0f))
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(56.0f))
                                  .h(px(56.0f))
                                  .rounded(px(14.0f))
                                  .bg(p.card)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .shadow(t.shadow_sheet())
                                  .child(brand_badge(p.accent, p.on_accent, 42.0f))));

    // 3) Right 2-Card Import Column (ART-WIN-01)
    auto card_url =
        div()
            .flex()
            .flex_col()
            .w_full()
            .p(px(18.0f))
            .gap(px(14.0f))
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(render_icon(UiIcon::Profiles, p.accent, 15.0f))
                       .child(text(tr("订阅链接", "Subscription URL"))
                                  .size(px(13.5f))
                                  .weight(FontWeight::SemiBold)
                                  .color(p.text)
                                  .no_wrap()))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .w_full()
                       .gap(px(10.0f))
                       .child(fluent_text_box(
                           window, app, "onboarding-sub-url", handles.onboarding_url,
                           "https://", p, right_w - 134.0f, 36.0f))
                       .child(div()
                                  .id("onboarding-import-btn")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(88.0f))
                                  .h(px(36.0f))
                                  .flex_shrink_0()
                                  .rounded(px(8.0f))
                                  .bg(p.accent)
                                  .cursor_pointer()
                                  .on_click([ent = handles.onboarding_url,
                                             on_imp = cbs.on_import_profile,
                                             on_fin = cbs.on_onboarding_next_or_finish](
                                                const ClickEvent&, Window&, App& a) {
                                      if (on_imp && ent.valid()) {
                                          const std::string raw = ent.read(a).value();
                                          if (!raw.empty()) {
                                              on_imp(raw, {});
                                              ent.update(a, [](InputState& s, Context<InputState>&) { s.set_value(""); });
                                              if (on_fin) on_fin();
                                          }
                                      }
                                  })
                                  .child(text(tr("导入", "Import"))
                                             .size(px(12.5f))
                                             .weight(FontWeight::SemiBold)
                                             .color(p.on_accent)
                                             .no_wrap())));

    auto card_local =
        div()
            .flex()
            .flex_col()
            .w_full()
            .p(px(18.0f))
            .gap(px(14.0f))
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(8.0f))
                                  .child(render_icon(UiIcon::Folder, p.accent, 15.0f))
                                  .child(text(tr("查找本机客户端", "Find Local Clients"))
                                             .size(px(13.5f))
                                             .weight(FontWeight::SemiBold)
                                             .color(p.text)
                                             .no_wrap()))
                       .when(vm.external_scan_consented, [&](auto& d) {
                           d.child(div()
                                       .id("onboarding-ext-rescan")
                                       .cursor_pointer()
                                       .on_click([cb = cbs.on_consent_scan_external_clash](const ClickEvent&, Window&, App&) {
                                           if (cb) cb();
                                       })
                                       .child(text(tr("重新查找", "Rescan"))
                                                  .size(px(11.5f))
                                                  .weight(FontWeight::SemiBold)
                                                  .color(p.accent)
                                                  .no_wrap()));
                       }));

    if (!vm.external_scan_consented) {
        card_local.child(
            div()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .w_full()
                .gap(px(12.0f))
                .child(text(tr("仅读取 Clash 客户端默认目录中的配置",
                               "Reads default Clash client config folders only"))
                           .size(px(12.5f))
                           .color(p.text_secondary)
                           .ellipsis())
                .child(div()
                           .id("onboarding-ext-allow-scan")
                           .flex()
                           .items_center()
                           .justify_center()
                           .h(px(34.0f))
                           .px(px(16.0f))
                           .flex_shrink_0()
                           .rounded(px(8.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(p.card_border)
                           .cursor_pointer()
                           .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                           .on_click([cb = cbs.on_consent_scan_external_clash](const ClickEvent&, Window&, App&) {
                               if (cb) cb();
                           })
                           .child(text(tr("允许并查找", "Allow & Scan"))
                                      .size(px(12.0f))
                                      .weight(FontWeight::SemiBold)
                                      .color(p.text)
                                      .no_wrap())));
    } else {
        auto list_wrap = div()
                             .id("onboarding-ext-list")
                             .flex()
                             .flex_col()
                             .w_full()
                             .max_h(px(144.0f))
                             .rounded(px(8.0f))
                             .bg(p.canvas)
                             .border_1()
                             .border_color(p.card_border)
                             .overflow_y_scroll()
                             .track_scroll(handles.ext_import_scroll);
        if (vm.external_scan_busy) {
            list_wrap.child(div()
                                .flex()
                                .items_center()
                                .justify_center()
                                .w_full()
                                .h(px(48.0f))
                                .child(text(tr("正在查找...", "Scanning...")).size(px(12.0f)).color(p.muted)));
        } else if (vm.external_profiles.empty()) {
            list_wrap.child(div()
                                .flex()
                                .items_center()
                                .justify_center()
                                .w_full()
                                .h(px(48.0f))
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
                                .h(px(44.0f))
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
                                          .w(px(16.0f))
                                          .h(px(16.0f))
                                          .flex_shrink_0()
                                          .rounded(px(4.5f))
                                          .bg(item.selected ? p.accent : p.card)
                                          .border_1()
                                          .border_color(item.selected ? p.accent : p.card_border)
                                          .when(item.selected, [&](auto& d) {
                                              d.child(render_icon(UiIcon::Check, p.on_accent, 10.0f));
                                          }))
                               .child(text(item.name)
                                          .size(px(12.5f))
                                          .weight(FontWeight::Medium)
                                          .color(item.already_exists ? p.muted : p.text)
                                          .ellipsis())
                               .child(status_pill(
                                   item.source_app, p.subtle, p.text_secondary, p.card_border,
                                   p, false, 18.0f, 6.0f, 4.0f, 10.0f)))
                    .child(text(item.meta_text).size(px(11.0f)).color(p.muted).no_wrap());
                list_wrap.child(std::move(erow));
            }
        }

        std::size_t selected_cnt = 0;
        for (const auto& item : vm.external_profiles) {
            if (item.selected && !item.already_exists) ++selected_cnt;
        }
        const std::string ext_btn_lbl =
            selected_cnt > 0
                ? (is_zh() ? std::format("导入选中 ({})", selected_cnt) : std::format("Import ({})", selected_cnt))
                : std::string(tr("导入", "Import"));

        card_local.child(std::move(list_wrap))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .child(div()
                                  .id("onboarding-ext-pick-dir")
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
                                  .on_click([cb = cbs.on_pick_external_clash_dir](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(render_icon(UiIcon::Folder, p.text_secondary, 13.0f))
                                  .child(text(tr("选择目录...", "Choose Folder...")).size(px(11.5f)).color(p.text).no_wrap()))
                       .child(div()
                                  .id("onboarding-ext-confirm")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .h(px(30.0f))
                                  .px(px(16.0f))
                                  .rounded(px(7.0f))
                                  .bg(selected_cnt > 0 ? p.accent : p.subtle)
                                  .cursor_pointer()
                                  .on_click([cb = cbs.on_confirm_import_external_profiles,
                                             on_fin = cbs.on_onboarding_next_or_finish](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                      if (on_fin) on_fin();
                                  })
                                  .child(text(ext_btn_lbl)
                                             .size(px(12.0f))
                                             .weight(FontWeight::SemiBold)
                                             .color(selected_cnt > 0 ? p.on_accent : p.text_secondary)
                                             .no_wrap())));
    }

    auto right_col =
        div()
            .flex()
            .flex_col()
            .w(px(right_w))
            .gap(px(16.0f))
            .flex_shrink_0()
            .child(text(tr("导入订阅", "Import Subscription"))
                       .size(px(23.0f))
                       .weight(FontWeight::Bold)
                       .color(p.text)
                       .no_wrap())
            .child(std::move(card_url))
            .child(std::move(card_local))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .pt(px(4.0f))
                       .child(div()
                                  .id("onboarding-import-local")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(5.0f))
                                  .h(px(28.0f))
                                  .px(px(8.0f))
                                  .rounded(px(6.0f))
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_import_local_file](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(render_icon(UiIcon::Folder, p.muted, 13.0f))
                                  .child(text(tr("本地文件...", "Local File..."))
                                             .size(px(12.0f))
                                             .color(p.muted)
                                             .no_wrap()))
                       .child(div()
                                  .id("onboarding-skip-all")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .h(px(30.0f))
                                  .px(px(10.0f))
                                  .rounded(px(6.0f))
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_skip_onboarding_all](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(text(tr("跳过", "Skip"))
                                             .size(px(12.5f))
                                             .weight(FontWeight::Medium)
                                             .color(p.text_secondary)
                                             .no_wrap())));

    auto body_stage =
        div()
            .flex()
            .when(two_col, [](auto& d) { d.flex_row().items_center().justify_center().gap(px(64.0f)); })
            .when(!two_col, [](auto& d) { d.flex_col().items_center().justify_center().gap(px(24.0f)); })
            .flex_1()
            .w_full()
            .px(px(32.0f))
            .pb(px(24.0f))
            .bg(p.canvas)
            .child(std::move(illustration))
            .child(std::move(right_col));

    return into_any_element(
        div()
            .id("cclash-onboarding-root")
            .flex()
            .flex_col()
            .size_full()
            .bg(p.canvas)
            .text_color(p.text)
            .child(std::move(onboarding_titlebar))
            .child(std::move(body_stage)));
}

} // namespace cclash::ui
