#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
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

namespace {

using namespace cgui;
using cclash::i18n::tr;

thread_local Window* g_current_window = nullptr;

struct ScopedRenderWindow {
    Window* prev = nullptr;
    explicit ScopedRenderWindow(Window* next) noexcept : prev(g_current_window) {
        g_current_window = next;
    }
    ~ScopedRenderWindow() noexcept {
        g_current_window = prev;
    }
};

constexpr std::string_view kHomeIconSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M2.5 7.4 L8 2.6 L13.5 7.4 V13.1 C13.5 13.6 13.1 14 12.6 14 H9.8 V10.1 H6.2 V14 H3.4 C2.9 14 2.5 13.6 2.5 13.1 Z"/></svg>)svg";

constexpr std::string_view kSlidersIconSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.4" stroke-linecap="round" stroke-linejoin="round"><path d="M2.5 4.8 H5.8 M9.2 4.8 H13.5 M2.5 11.2 H8.2 M11.6 11.2 H13.5"/><circle cx="7.5" cy="4.8" r="1.7"/><circle cx="9.9" cy="11.2" r="1.7"/></svg>)svg";

} // namespace

Window* current_render_window() noexcept { return g_current_window; }

std::uint64_t stable_id_hash(std::string_view text) noexcept {
    std::uint64_t h = 14695981039346656037ull;
    for (const char c : text) {
        h ^= static_cast<std::uint8_t>(c);
        h *= 1099511628211ull;
    }
    return h == 0 ? 1ull : h;
}

AnyElement render_home_icon(Hsla color, float size_px) {
    return into_any_element(
        svg_icon_doc(kHomeIconSvg)
            .w(px(size_px))
            .h(px(size_px))
            .text_color(color)
            .flex_shrink_0());
}

AnyElement render_sliders_icon(Hsla color, float size_px) {
    return into_any_element(
        svg_icon_doc(kSlidersIconSvg)
            .w(px(size_px))
            .h(px(size_px))
            .text_color(color)
            .flex_shrink_0());
}

AnyElement tab_header(
    std::string_view title,
    const ui::UiPalette& p,
    float safe_top,
    std::optional<AnyElement> trailing,
    bool show_brand,
    std::optional<AnyElement> title_badge) {
    auto left = div().flex().flex_row().items_center().gap(px(10.0f)).min_w_0();
    if (show_brand) left.child(ui::brand_badge(p.accent, p.on_accent, 30.0f));
    left.child(text(std::string{title}).size(px(show_brand ? 19.5f : 22.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());
    if (title_badge) left.child(std::move(*title_badge));

    auto bar = div().flex().flex_row().items_center().justify_between().w_full()
                   .min_h(px(safe_top + 50.0f))
                   .pt(px(safe_top + 10.0f)).pb(px(10.0f)).px(px(16.0f))
                   .bg(p.canvas).flex_shrink_0();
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
                        .w(px(34.0f)).h(px(34.0f)).rounded(px(17.0f)).bg(p.subtle).flex_shrink_0()
                        .active([&p](StyleRefinement& s) { s.bg(p.nav_active); })
                        .on_click([cb = std::move(on_back)](const ClickEvent&, Window&, App&) {
                            if (cb) cb();
                        });
    back_btn.child(ui::render_icon(ui::UiIcon::NavBack, p.text, 16.0f));

    auto left = div().flex().flex_row().items_center().gap(px(10.0f)).flex_1().min_w_0();
    left.child(std::move(back_btn));
    left.child(text(std::string{title}).size(px(18.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());

    auto bar = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full()
                   .pt(px(safe_top + 8.0f)).pb(px(10.0f)).px(px(14.0f))
                   .bg(p.canvas).border_b_1().border_color(p.divider).flex_shrink_0();
    bar.child(std::move(left));
    if (trailing) bar.child(std::move(*trailing));
    return into_any_element(std::move(bar));
}

// Track #1 — 3-Tab Bottom Nav with sliding active capsule pill + color morph
AnyElement bottom_nav_bar(
    MainTab active,
    const ui::UiPalette& p,
    const MobileUiContext& ctx,
    std::function<void(MainTab)> on_select) {
    struct NavItem { MainTab tab; std::string_view label; };
    const std::array<NavItem, 3> items{{
        {MainTab::Home, tr("首页", "Home")},
        {MainTab::Nodes, tr("节点", "Nodes")},
        {MainTab::Settings, tr("设置", "Settings")},
    }};

    const float pad_x = 10.0f;
    const float inner_w = std::max(180.0f, ctx.viewport_w - pad_x * 2.0f);
    const float col_w = inner_w / 3.0f;
    const float pill_w = 58.0f;
    const float pill_h = 28.0f;

    const float target_idx = static_cast<float>(std::clamp(static_cast<int>(active), 0, 2));
    const float anim_idx = ctx.window
        ? animate_float(*ctx.window, "nav_capsule_idx", target_idx, std::chrono::milliseconds{180})
        : target_idx;
    const float pill_x = pad_x + (anim_idx + 0.5f) * col_w - pill_w * 0.5f;

    auto bar = div().relative().flex().flex_row().items_center().w_full()
                   .pt(px(6.0f)).pb(px(std::max(10.0f, ctx.safe_bottom + 4.0f))).px(px(pad_x))
                   .bg(p.sidebar).border_t_1().border_color(p.divider).flex_shrink_0();

    // Sliding active capsule pill
    auto capsule = div().absolute()
                       .left(px(pill_x)).top(px(6.0f))
                       .w(px(pill_w)).h(px(pill_h))
                       .rounded(px(14.0f))
                       .bg(p.accent_soft);
    bar.child(std::move(capsule));

    for (std::size_t i = 0; i < items.size(); ++i) {
        const auto& it = items[i];
        const bool is_cur = (active == it.tab);
        const Hsla target_fg = is_cur ? p.accent : p.text_secondary;
        const Hsla fg = ctx.window
            ? animate_color(*ctx.window, ElementId::indexed("nav_tab_fg", i), target_fg, std::chrono::milliseconds{180})
            : target_fg;
        const float pop_p = (ctx.window && is_cur)
            ? animate_presence(*ctx.window, ElementId::indexed("nav_tab_pop", i), ctx.router.tab_transition_key, std::chrono::milliseconds{180})
            : 1.0f;

        auto icon_holder = div().flex().items_center().justify_center().w(px(pill_w)).h(px(pill_h))
                               .paint_offset({px(0.0f), px(-2.0f * (1.0f - pop_p))});
        if (it.tab == MainTab::Home) {
            icon_holder.child(render_home_icon(fg, 17.0f));
        } else if (it.tab == MainTab::Nodes) {
            icon_holder.child(ui::render_icon(ui::UiIcon::Nodes, fg, 17.0f));
        } else {
            icon_holder.child(ui::render_icon(ui::UiIcon::Settings, fg, 17.0f));
        }

        auto btn = div().id("nav_tab", static_cast<std::uint64_t>(i))
                       .flex().flex_col().flex_1().items_center().justify_center().gap(px(2.5f)).py(px(1.0f))
                       .on_click([cb = on_select, tab = it.tab](const ClickEvent&, Window&, App&) {
                           if (cb) cb(tab);
                       });
        btn.child(std::move(icon_holder));
        btn.child(text(std::string{it.label}).size(px(11.0f))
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
                   .px(px(4.0f)).pt(px(6.0f)).pb(px(2.0f));
    row.child(text(std::string{title}).size(px(12.5f)).weight(FontWeight::Bold).color(p.text_secondary));
    if (!trailing.empty()) row.child(text(std::string{trailing}).size(px(11.0f)).color(p.muted));
    return into_any_element(std::move(row));
}

// Track #5 — Reusable Animated Segmented Control with spring-sliding elevated thumb
AnyElement segmented_control(
    std::string_view id,
    std::span<const std::string_view> labels,
    std::size_t active_index,
    const ui::UiPalette& p,
    const MobileUiContext& ctx,
    std::function<void(std::size_t)> on_select,
    float height_dp,
    float radius_dp,
    float font_size_dp) {
    if (labels.empty()) return into_any_element(div());
    const std::size_t clamped_idx = std::min(active_index, labels.size() - 1u);
    Window* win = ctx.window ? ctx.window : current_render_window();

    const float anim_idx = win
        ? animate_float(*win, ElementId::from_string(id), static_cast<float>(clamped_idx), std::chrono::milliseconds{190})
        : static_cast<float>(clamped_idx);

    const float seg_pct = 100.0f / static_cast<float>(labels.size());
    const float left_pct = std::clamp(anim_idx * seg_pct, 0.0f, std::max(0.0f, 100.0f - seg_pct));
    const float thumb_r = std::max(6.0f, radius_dp - 3.0f);

    auto track = div().flex().flex_row().items_center().w_full()
                     .h(px(height_dp)).p(px(3.0f)).rounded(px(radius_dp))
                     .bg(p.subtle);
    auto stage = div().relative().flex().flex_row().items_center().w_full().h_full();

    // Sliding elevated thumb
    auto thumb = div().absolute()
                     .top_0().bottom_0()
                     .left(pct(left_pct)).w(pct(seg_pct))
                     .rounded(px(thumb_r))
                     .bg(p.card)
                     .border_1().border_color(p.is_dark ? p.card_border : p.card_border.with_alpha(0.7f))
                     .shadow(BoxShadow{
                         Point<Pixels>{px(0.0f), px(1.5f)},
                         px(4.0f),
                         px(0.0f),
                         hsla(0.0f, 0.0f, 0.0f, p.is_dark ? 0.28f : 0.08f)});
    stage.child(std::move(thumb));

    const std::uint64_t base_hash = stable_id_hash(id);
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const bool is_act = (i == clamped_idx);
        const Hsla target_fg = is_act ? p.accent : p.text_secondary;
        const Hsla fg = win
            ? animate_color(*win, ElementId::indexed("seg_fg", base_hash ^ static_cast<std::uint64_t>(i + 1u)),
                            target_fg, std::chrono::milliseconds{180})
            : target_fg;

        auto item = div().id(id, static_cast<std::uint64_t>(i))
                        .flex().flex_1().items_center().justify_center().h_full().rounded(px(thumb_r))
                        .on_click([cb = on_select, i](const ClickEvent& ev, Window&, App&) {
                            ev.stop_propagation();
                            if (cb) cb(i);
                        });
        item.child(text(std::string{labels[i]}).size(px(font_size_dp))
                       .weight(is_act ? FontWeight::Bold : FontWeight::Medium)
                       .color(fg).no_wrap());
        stage.child(std::move(item));
    }

    track.child(std::move(stage));
    return into_any_element(std::move(track));
}

// Track #5 — Animated Switch Toggle (sliding knob + track color morph)
AnyElement switch_toggle(
    std::string_view id, std::uint64_t key, bool checked, const ui::UiPalette& p, std::function<void()> on_toggle) {
    Window* win = current_render_window();
    const ElementId anim_id = ElementId::indexed(id, key);
    const float knob_t = win
        ? animate_float(*win, anim_id, checked ? 1.0f : 0.0f, std::chrono::milliseconds{180})
        : (checked ? 1.0f : 0.0f);
    const Hsla track_bg = win
        ? animate_color(*win, anim_id, checked ? p.accent : p.switch_off, std::chrono::milliseconds{180})
        : (checked ? p.accent : p.switch_off);

    const float clamped_t = std::clamp(knob_t, 0.0f, 1.0f);
    const float knob_left = 3.0f + 18.0f * clamped_t;

    auto track = div().id(id, key).relative()
                     .w(px(44.0f)).h(px(26.0f)).rounded(px(13.0f))
                     .bg(track_bg).flex_shrink_0()
                     .on_click([cb = std::move(on_toggle)](const ClickEvent& ev, Window&, App&) {
                         ev.stop_propagation();
                         if (cb) cb();
                     });
    auto knob = div().absolute()
                    .top(px(3.0f)).left(px(knob_left))
                    .w(px(20.0f)).h(px(20.0f)).rounded(px(10.0f))
                    .bg(p.knob)
                    .shadow(BoxShadow{
                        Point<Pixels>{px(0.0f), px(1.0f)},
                        px(3.0f),
                        px(0.0f),
                        hsla(0.0f, 0.0f, 0.0f, 0.20f)});
    track.child(std::move(knob));
    return into_any_element(std::move(track));
}

AnyElement pill_button(
    std::string_view id, std::uint64_t key, std::string_view label,
    Hsla bg, Hsla fg, Hsla border, std::function<void()> on_click,
    std::optional<ui::UiIcon> icon, float height_dp) {
    auto btn = div().id(id, key).flex().flex_row().items_center().justify_center().gap(px(6.0f))
                   .h(px(height_dp)).px(px(14.0f)).rounded(px(height_dp * 0.5f))
                   .bg(bg).border_1().border_color(border).flex_shrink_0()
                   .active([](StyleRefinement& s) { s.opacity(0.84f); })
                   .on_click([cb = std::move(on_click)](const ClickEvent& ev, Window&, App&) {
                       ev.stop_propagation();
                       if (cb) cb();
                   });
    if (icon) btn.child(ui::render_icon(*icon, fg, 14.0f));
    if (!label.empty()) btn.child(text(std::string{label}).size(px(12.5f)).weight(FontWeight::SemiBold).color(fg));
    return into_any_element(std::move(btn));
}

AnyElement status_badge(std::string_view label, Hsla bg, Hsla fg, Hsla border, bool show_dot) {
    auto b = div().flex().flex_row().items_center().justify_center().gap(px(5.0f))
                 .px(px(10.0f)).py(px(3.5f)).rounded(px(999.0f))
                 .bg(bg).border_1().border_color(border).flex_shrink_0();
    if (show_dot) {
        b.child(div().w(px(6.5f)).h(px(6.5f)).rounded_full().bg(fg).flex_shrink_0());
    }
    b.child(text(std::string{label}).size(px(11.0f)).weight(FontWeight::SemiBold).color(fg).no_wrap());
    return into_any_element(std::move(b));
}

AnyElement chip_pill(
    std::string_view id, std::uint64_t key, std::string_view label,
    bool active, const ui::UiPalette& p, std::function<void()> on_click) {
    return pill_button(
        id, key, label,
        active ? p.accent_soft : p.card,
        active ? p.accent : p.text_secondary,
        active ? p.accent_border : p.card_border,
        std::move(on_click), std::nullopt, 32.0f);
}

AnyElement empty_state_card(
    ui::UiIcon icon, std::string_view title, std::string_view subtitle,
    const ui::UiPalette& p, std::optional<AnyElement> action) {
    auto box = card_box(p, 18.0f, 22.0f, 18.0f);
    box.items_center().gap(px(8.0f));
    auto icon_wrap = div().flex().items_center().justify_center()
                         .w(px(46.0f)).h(px(46.0f)).rounded(px(23.0f)).bg(p.subtle);
    icon_wrap.child(ui::render_icon(icon, p.text_secondary, 20.0f));
    box.child(std::move(icon_wrap));
    box.child(text(std::string{title}).size(px(14.5f)).weight(FontWeight::Bold).color(p.text));
    if (!subtitle.empty()) box.child(text(std::string{subtitle}).size(px(12.0f)).color(p.text_secondary));
    if (action) box.child(std::move(*action));
    return into_any_element(std::move(box));
}

AnyElement setting_row(
    std::string_view id, std::uint64_t key, std::string_view title, std::string_view subtitle,
    const ui::UiPalette& p, AnyElement trailing, std::function<void()> on_click, bool top_divider) {
    auto row = div().id(id, key).flex().flex_row().items_center().justify_between()
                   .gap(px(10.0f)).w_full().py(px(12.0f));
    if (top_divider) row.border_t_1().border_color(p.divider);
    if (on_click) {
        row.active([](StyleRefinement& s) { s.opacity(0.75f); })
            .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    }
    auto texts = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    texts.child(text(std::string{title}).size(px(13.5f)).weight(FontWeight::Medium).color(p.text).ellipsis());
    if (!subtitle.empty()) texts.child(text(std::string{subtitle}).size(px(11.5f)).color(p.text_secondary).ellipsis());
    row.child(std::move(texts));
    row.child(std::move(trailing));
    return into_any_element(std::move(row));
}

// Track #3 — Spring Bottom Sheet with scrim fade + grabber drag-to-dismiss
AnyElement bottom_sheet_backdrop(
    std::string_view id, const ui::UiPalette& p, MobileUiContext& ctx,
    ScrollHandle& scroll, std::function<void()> on_dismiss, Div sheet_content) {
    Window* win = ctx.window ? ctx.window : current_render_window();
    const float rise_p = win
        ? animate_presence(*win, ElementId::from_string("sheet_rise_anim"),
                           ctx.router.sheet_transition_key, std::chrono::milliseconds{260})
        : 1.0f;
    const float drag_y = std::max(0.0f, ctx.router.sheet_drag_offset_y);
    const float slide_y = (1.0f - rise_p) * 260.0f + drag_y;
    const float drag_fade = std::clamp(1.0f - drag_y / 280.0f, 0.15f, 1.0f);
    const float scrim_alpha = 0.45f * rise_p * drag_fade;

    auto sheet = div().id("sheet_surface").max_h(pct(88.0f)).overflow_y_scroll()
                     .track_scroll(scroll).show_scrollbar(false).occlude(true)
                     .flex().flex_col().w_full().px(px(18.0f)).pt(px(10.0f))
                     .pb(px(std::max(18.0f, ctx.safe_bottom + 14.0f))).gap(px(10.0f))
                     .rounded_t(px(24.0f)).bg(p.card).border_t_1().border_color(p.card_border)
                     .paint_offset({px(0.0f), px(slide_y)})
                     .on_click([](const ClickEvent& ev, Window&, App&) { ev.stop_propagation(); });

    // Interactive grabber handle supporting drag-to-dismiss
    auto grabber_drag_start = std::make_shared<float>(0.0f);
    auto grabber = div().id("sheet_grabber").flex().items_center().justify_center()
                       .w_full().py(px(6.0f))
                       .on_mouse_down_bounds([grabber_drag_start](const MouseDownEvent& ev, Bounds<Pixels>, Window&, App&) {
                           *grabber_drag_start = ev.position.y.value;
                       })
                       .on_pointer_drag([&ctx, grabber_drag_start](const MouseMoveEvent& ev, Bounds<Pixels>, Window& w, App&) {
                           const float dy = ev.position.y.value - *grabber_drag_start;
                           ctx.router.sheet_drag_offset_y = std::max(0.0f, dy);
                           w.refresh();
                       })
                       .on_mouse_up([&ctx, on_dismiss](const MouseUpEvent&, Window& w, App&) {
                           if (ctx.router.sheet_drag_offset_y > 72.0f) {
                               ctx.router.sheet_drag_offset_y = 0.0f;
                               if (on_dismiss) on_dismiss();
                           } else {
                               ctx.router.sheet_drag_offset_y = 0.0f;
                               w.refresh();
                           }
                       });
    grabber.child(div().w(px(38.0f)).h(px(4.0f)).rounded(px(2.0f)).bg(p.muted.with_alpha(0.6f)));
    sheet.child(std::move(grabber));
    sheet.child(std::move(sheet_content));

    auto scrim = div().id(id).absolute().inset_0().flex().flex_col().justify_end()
                     .bg(hsla(0.0f, 0.0f, 0.0f, scrim_alpha))
                     .on_click([cb = std::move(on_dismiss)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    scrim.child(std::move(sheet));
    return into_any_element(std::move(scrim));
}

std::string format_bytes_rate(std::uint64_t bps) { return domain::format_speed(bps); }
std::string format_bytes_total(std::uint64_t bytes) { return domain::format_bytes(bytes); }

} // namespace cclash::android::ui_widgets

namespace cclash::android::views {

namespace {

using namespace cgui;

AnyElement render_main_tab_shell(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx,
    bool animate_tab_switch) {
    const auto& p = ctx.palette;
    auto shell = div().flex().flex_col().size_full().overflow_hidden().bg(p.canvas);

    float tab_p = 1.0f;
    if (animate_tab_switch && ctx.window) {
        tab_p = animate_presence(
            *ctx.window,
            ElementId::from_string("tab_body_trans"),
            ctx.router.tab_transition_key,
            std::chrono::milliseconds{180});
    }
    const float slide_x = static_cast<float>(ctx.router.tab_slide_dir) * 14.0f * (1.0f - tab_p);

    auto body = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden()
                    .paint_offset({px(slide_x), px(0.0f)})
                    .opacity(0.65f + 0.35f * tab_p);
    switch (ctx.router.active_tab) {
        case MainTab::Home:     body.child(render_overview_tab(vm, cbs, ctx)); break;
        case MainTab::Nodes:    body.child(render_nodes_tab(vm, cbs, ctx)); break;
        case MainTab::Settings: body.child(render_settings_tab(vm, cbs, ctx)); break;
    }
    shell.child(std::move(body));
    shell.child(ui_widgets::bottom_nav_bar(
        ctx.router.active_tab, p, ctx,
        [&ctx](MainTab next) { ctx.navigate_tab(next); }));
    return into_any_element(std::move(shell));
}

AnyElement render_subpage_content(
    SubPage sp,
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    switch (sp) {
        case SubPage::Profiles:          return render_profiles_subpage(vm, cbs, ctx);
        case SubPage::Rules:             return render_rules_subpage(vm, cbs, ctx);
        case SubPage::Appearance:
        case SubPage::SystemIntegration: return render_system_integration_subpage(vm, cbs, ctx);
        case SubPage::Dns:               return render_dns_subpage(vm, cbs, ctx);
        case SubPage::Sync:              return render_sync_subpage(vm, cbs, ctx);
        case SubPage::Connections:       return render_connections_subpage(vm, cbs, ctx);
        case SubPage::Stats:             return render_stats_subpage(vm, cbs, ctx);
        case SubPage::DiagnosticsLogs:   return render_diagnostics_subpage(vm, cbs, ctx);
        case SubPage::AdvancedNetwork:   return render_advanced_network_subpage(vm, cbs, ctx);
        case SubPage::Welcome:           return render_onboarding_subpage(vm, cbs, ctx);
        case SubPage::None:              return into_any_element(div());
    }
    return into_any_element(div());
}

} // namespace

AnyElement render_mobile_root(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    ui_widgets::ScopedRenderWindow win_guard(ctx.window);
    const auto& p = ctx.palette;
    auto root = div().relative().flex().flex_col().w_full().h_full().bg(p.canvas).overflow_hidden();

    const SubPage sp = ctx.router.current_subpage();
    if (vm.onboarding_active && sp == SubPage::None) {
        root.child(render_onboarding_subpage(vm, cbs, ctx));
    } else if (sp != SubPage::None) {
        // Track #2 — Subpage Push/Pop (240ms ease_out_expo)
        const float raw_p = ctx.window
            ? animate_presence(
                  *ctx.window,
                  ElementId::from_string("subpage_push"),
                  ctx.router.subpage_transition_key,
                  std::chrono::milliseconds{240})
            : 1.0f;
        const float expo_p = (raw_p >= 0.999f) ? 1.0f : (1.0f - std::pow(1.0f - raw_p, 1.6f));

        if (expo_p < 0.995f && ctx.router.subpage_entering) {
            auto under = div().absolute().inset_0()
                             .paint_offset({px(-24.0f * expo_p), px(0.0f)});
            if (vm.onboarding_active) under.child(render_onboarding_subpage(vm, cbs, ctx));
            else under.child(render_main_tab_shell(vm, cbs, ctx, false));
            root.child(std::move(under));
            root.child(div().absolute().inset_0().bg(hsla(0.0f, 0.0f, 0.0f, 0.18f * expo_p)));

            auto fg = div().absolute().inset_0().flex().flex_col().bg(p.canvas)
                          .paint_offset({px(ctx.viewport_w * (1.0f - expo_p)), px(0.0f)})
                          .opacity(0.70f + 0.30f * expo_p);
            fg.child(render_subpage_content(sp, vm, cbs, ctx));
            root.child(std::move(fg));
        } else {
            root.child(render_subpage_content(sp, vm, cbs, ctx));
        }
    } else {
        root.child(render_main_tab_shell(vm, cbs, ctx, true));
    }

    if (ctx.router.has_sheet()) {
        root.child(render_active_sheet(vm, cbs, ctx));
    }

    // Track #8 — Spring Toast (220ms slide-up + fade)
    if (vm.toast.visible && !vm.toast.message.empty()) {
        const float tp = ctx.window
            ? animate_presence(
                  *ctx.window,
                  ElementId::from_string("mobile_toast_anim"),
                  ctx.toast_transition_key,
                  std::chrono::milliseconds{220})
            : 1.0f;
        const bool is_err = vm.toast.is_error;
        const Hsla bg = is_err ? p.danger_bg : (p.is_dark ? hex(0x1E293B) : hex(0x0F172A));
        const Hsla bd = is_err ? p.danger_border : (p.is_dark ? hex(0x334155) : hex(0x1E293B));
        const Hsla fg = is_err ? p.danger : hex(0xF8FAFC);
        const Hsla dot_c = is_err ? p.danger : hex(0x22C55E);

        auto toast_wrap = div().absolute()
                              .left(px(16.0f)).right(px(16.0f))
                              .bottom(px(std::max(18.0f, ctx.safe_bottom + 76.0f)))
                              .flex().items_center().justify_center()
                              .paint_offset({px(0.0f), px(24.0f * (1.0f - tp))})
                              .opacity(tp);

        auto toast_box = div().id("mobile_toast")
                             .flex().flex_row().items_center().gap(px(8.0f))
                             .max_w(pct(100.0f))
                             .px(px(16.0f)).py(px(10.0f)).rounded(px(999.0f))
                             .bg(bg).border_1().border_color(bd)
                             .shadow_md()
                             .on_click([&cbs](const ClickEvent&, Window&, App&) {
                                 if (cbs.on_dismiss_toast) cbs.on_dismiss_toast();
                             });
        toast_box.child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(dot_c).flex_shrink_0());
        toast_box.child(text(vm.toast.message).size(px(12.5f)).weight(FontWeight::Medium).color(fg).ellipsis());
        toast_wrap.child(std::move(toast_box));
        root.child(std::move(toast_wrap));
    }

    return into_any_element(std::move(root));
}

} // namespace cclash::android::views
