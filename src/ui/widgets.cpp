#include "cclash/domain/i18n.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import cgui.kit;
import cclash.ui.common;

#include "ui_internal.hpp"

namespace cclash::ui {

using cclash::i18n::is_zh;
using cclash::i18n::tr;

namespace {

struct FluentLineState {
    cgui::Pixels origin{};
    float offset = 0.0f;
};

bool parse_u32_in_range(std::string_view raw, std::uint32_t min_v, std::uint32_t max_v, std::uint32_t& out) noexcept {
    if (raw.empty()) return false;
    std::uint64_t val = 0;
    for (char ch : raw) {
        if (ch < '0' || ch > '9') return false;
        val = val * 10ull + static_cast<std::uint64_t>(ch - '0');
        if (val > static_cast<std::uint64_t>(max_v)) return false;
    }
    if (val < static_cast<std::uint64_t>(min_v)) return false;
    out = static_cast<std::uint32_t>(val);
    return true;
}

std::vector<cgui::Point<cgui::Pixels>> catmull_rom_curve(
    const std::vector<cgui::Point<cgui::Pixels>>& pts,
    int subdiv = 5) {
    using namespace cgui;
    if (pts.size() < 2) return pts;
    std::vector<Point<Pixels>> out;
    out.reserve((pts.size() - 1) * static_cast<std::size_t>(subdiv) + 1);
    for (std::size_t i = 0; i + 1 < pts.size(); ++i) {
        const auto p0 = (i == 0) ? pts[0] : pts[i - 1];
        const auto p1 = pts[i];
        const auto p2 = pts[i + 1];
        const auto p3 = (i + 2 < pts.size()) ? pts[i + 2] : pts[pts.size() - 1];
        for (int s = 0; s < subdiv; ++s) {
            const float t = static_cast<float>(s) / static_cast<float>(subdiv);
            const float t2 = t * t;
            const float t3 = t2 * t;
            const float x = 0.5f * ((2.0f * p1.x.value) +
                                    (-p0.x.value + p2.x.value) * t +
                                    (2.0f * p0.x.value - 5.0f * p1.x.value + 4.0f * p2.x.value - p3.x.value) * t2 +
                                    (-p0.x.value + 3.0f * p1.x.value - 3.0f * p2.x.value + p3.x.value) * t3);
            const float y = 0.5f * ((2.0f * p1.y.value) +
                                    (-p0.y.value + p2.y.value) * t +
                                    (2.0f * p0.y.value - 5.0f * p1.y.value + 4.0f * p2.y.value - p3.y.value) * t2 +
                                    (-p0.y.value + 3.0f * p1.y.value - 3.0f * p2.y.value + p3.y.value) * t3);
            out.push_back(Point<Pixels>{px(x), px(y)});
        }
    }
    out.push_back(pts.back());
    return out;
}

cgui::AnyElement fluent_inline_text_surface(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id,
    cgui::Entity<cgui::kit::InputState> state_ent,
    std::string placeholder,
    const UiPalette& p,
    float font_sz,
    bool& out_focused) {
    using namespace cgui;
    using namespace cgui::kit;

    FocusHandle fh{};
    if (state_ent.valid()) {
        const auto& rd = state_ent.read(app);
        if (!rd.focus_handle().valid() || rd.is_masked() || rd.is_multiline()) {
            state_ent.update(app, [&](InputState& s, Context<InputState>&) {
                fh = s.ensure_focus_handle(window);
                s.set_masked(false);
                s.set_multiline(false);
            });
        } else {
            fh = rd.focus_handle();
        }
    }

    const bool focused = fh.valid() && window.focus_tree().is_focused(fh);
    out_focused = focused;

    const InputState empty_fallback{};
    const InputState& st = state_ent.valid() ? state_ent.read(app) : empty_fallback;

    std::string shown = st.display_text(false);
    const bool is_empty = shown.empty();
    const bool composing = !st.ime_composition().empty();
    const auto caret = composing ? (st.selection_start() + st.ime_composition().size()) : st.display_offset(st.cursor());
    const auto anchor = composing ? st.selection_start() : st.display_offset(
        st.cursor() == st.selection_start() ? st.selection_end() : st.selection_start());

    TextStyle measure_style{};
    measure_style.font.family = p.font_ui;
    measure_style.font.weight = FontWeight::Medium;
    measure_style.font_size = px(font_sz);
    measure_style.color = is_empty ? p.muted : p.text;
    if (is_empty) {
        shown = std::move(placeholder);
    }

    const auto line_id = ElementId::indexed(id, 0x464C494E);
    auto hit_test_to_cursor = [state_ent, measure_style, line_id](
                                  Point<Pixels> point, bool extend, Window& win, App& a) {
        const auto& line = win.element_states().get_or_create<FluentLineState>(line_id);
        const auto pos_x = px(std::max(0.0f, point.x.value - line.origin.value + line.offset));
        state_ent.update(a, [&](InputState& s, Context<InputState>& cx) {
            const auto off = win.text_system().hit_test_utf8_offset(s.value(), pos_x, measure_style);
            const auto byte = s.value_offset(off);
            if (s.cursor() == byte && (extend || !s.has_selection())) return;
            s.set_cursor_offset(byte, extend);
            cx.notify();
        });
    };

    const Hsla sel_bg = p.accent.with_alpha(p.is_dark ? 0.34f : 0.22f);
    auto surface =
        div()
            .id(id)
            .flex()
            .flex_row()
            .items_center()
            .flex_1()
            .min_w(px(0.0f))
            .h_full()
            .px(px(8.0f))
            .overflow_hidden()
            .when(fh.valid(), [&](auto& d) {
                d.cursor(CursorStyle::IBeam)
                    .track_focus(fh)
                    .tab_stop(true)
                    .key_context("Input")
                    .handle_input(make_entity_input_handler(state_ent))
                    .on_mouse_down_bounds(
                        [hit_test_to_cursor, state_ent](
                            const MouseDownEvent& ev, Bounds<Pixels>, Window& win, App& a) {
                            if (ev.button != MouseButton::Left) return;
                            if (ev.click_count >= 2 && state_ent.valid()) {
                                state_ent.update(a, [](InputState& s, Context<InputState>& cx) {
                                    s.select_all();
                                    cx.notify();
                                });
                                return;
                            }
                            hit_test_to_cursor(ev.position, ev.modifiers.shift, win, a);
                        })
                    .on_pointer_drag(
                        [hit_test_to_cursor](
                            const MouseMoveEvent& ev, Bounds<Pixels>, Window& win, App& a) {
                            hit_test_to_cursor(ev.position, true, win, a);
                        });
            })
            .child(canvas([state_ent, line_id, focused, is_empty, composing, caret, anchor,
                           measure_style, shown = std::move(shown), sel_bg, accent = p.accent](
                              PaintContext& paint) {
                auto& frame = paint.frame_context();
                auto& line = frame.element_state<FluentLineState>(line_id);
                const auto bounds = paint.bounds();
                line.origin = bounds.left();
                const auto dims = paint.measure_text(shown, measure_style);
                const float top = bounds.center().y.value - dims.height.value * 0.5f;
                const float sel_h = measure_style.font_size.value + 4.0f;
                const float middle = bounds.center().y.value;
                const float avail_w = std::max(0.0f, bounds.size.width.value - 1.5f);
                const auto measure_x = [&](std::size_t byte) {
                    return frame.text_system()->measure_caret_x(shown, byte, measure_style).value;
                };
                const float cursor_x = (focused && !is_empty) ? measure_x(caret) : 0.0f;
                if (focused && !is_empty) {
                    line.offset = std::clamp(line.offset, std::max(0.0f, cursor_x - avail_w), cursor_x);
                    line.offset = std::min(line.offset, std::max(0.0f, dims.width.value - avail_w));
                } else {
                    line.offset = 0.0f;
                }
                const float left = bounds.left().value - line.offset;
                if (focused && caret != anchor) {
                    const float other_x = measure_x(anchor);
                    const auto start = px(left + std::min(cursor_x, other_x));
                    const auto len = px(std::abs(cursor_x - other_x));
                    if (composing) {
                        paint.fill_rect({{start, px(middle + sel_h * 0.5f)}, {len, px(1.0f)}}, accent);
                    } else {
                        paint.fill_rect({{start, px(middle - sel_h * 0.5f)}, {len, px(sel_h)}}, sel_bg, px(2.0f));
                    }
                }
                const auto limit = (focused && !is_empty) ? std::nullopt : std::optional<Pixels>{bounds.size.width};
                paint.draw_text({px(left), px(top)}, shown, measure_style, limit);
                if (focused) {
                    const Bounds<Pixels> cb{{px(left + cursor_x), px(middle - 6.5f)}, {px(1.5f), px(13.0f)}};
                    paint.fill_rect(cb, accent);
                    state_ent.update(frame.app(), [&](InputState& s, Context<InputState>&) {
                        s.update_caret_bounds(cb);
                    });
                }
            })
                       .flex_1()
                       .min_w(px(0.0f))
                       .h_full()
                       .overflow_hidden());

    return into_any_element(std::move(surface));
}

void sync_input_if_unfocused(
    cgui::App& app,
    cgui::Entity<cgui::kit::InputState> ent,
    const std::string& next_str,
    std::string& last_synced,
    bool was_focused) {
    if (next_str != last_synced && !was_focused && ent.valid()) {
        last_synced = next_str;
        ent.update(app, [&](cgui::kit::InputState& s, cgui::Context<cgui::kit::InputState>&) {
            s.set_value(next_str);
        });
    }
}

void commit_u32_on_blur(
    cgui::Window& window,
    cgui::App& app,
    cgui::Entity<cgui::kit::InputState> ent,
    std::uint32_t min_v,
    std::uint32_t max_v,
    std::string& last_synced,
    bool& was_focused,
    const std::function<void(std::uint32_t)>& cb) {
    if (!ent.valid()) return;
    const auto& st = ent.read(app);
    const bool focused = st.focus_handle().valid() && window.focus_tree().is_focused(st.focus_handle());
    if (was_focused && !focused && st.value() != last_synced) {
        std::uint32_t parsed = 0;
        if (parse_u32_in_range(st.value(), min_v, max_v, parsed)) {
            last_synced = std::to_string(parsed);
            if (cb) cb(parsed);
        }
    }
    was_focused = focused;
}

void commit_u16_on_blur(
    cgui::Window& window,
    cgui::App& app,
    cgui::Entity<cgui::kit::InputState> ent,
    std::uint16_t min_v,
    std::uint16_t max_v,
    std::string& last_synced,
    bool& was_focused,
    const std::function<void(std::uint16_t)>& cb) {
    if (!ent.valid()) return;
    const auto& st = ent.read(app);
    const bool focused = st.focus_handle().valid() && window.focus_tree().is_focused(st.focus_handle());
    if (was_focused && !focused && st.value() != last_synced) {
        std::uint32_t parsed = 0;
        if (parse_u32_in_range(st.value(), min_v, max_v, parsed)) {
            last_synced = std::to_string(parsed);
            if (cb) cb(static_cast<std::uint16_t>(parsed));
        }
    }
    was_focused = focused;
}

} // namespace

cgui::Hsla latency_color(std::int32_t ms, const UiPalette& p) noexcept {
    if (ms < 0) return p.danger;
    if (ms == 0) return p.muted;
    if (ms <= 200) return p.success;
    if (ms <= 500) return p.warn;
    return p.danger;
}

std::string format_delay(std::int32_t ms) {
    if (ms < 0) return std::string{tr("超时")};
    if (ms == 0) return "--";
    return std::to_string(ms) + " ms";
}

cgui::Hsla status_color(UiCheckStatus st, const UiPalette& p) noexcept {
    switch (st) {
        case UiCheckStatus::Ok:      return p.success;
        case UiCheckStatus::Warning:    return p.warn;
        case UiCheckStatus::Error:   return p.danger;
        case UiCheckStatus::Running: return p.accent;
        case UiCheckStatus::Pending: return p.muted;
    }
    return p.muted;
}

cgui::AnyElement region_flag(std::string_view code, const UiPalette& p, float w, float h) {
    using namespace cgui;
    const std::string_view svg = flag_svg(code);
    const float radius = (w >= 17.0f) ? 2.5f : 2.0f;
    const Hsla border_col = p.is_dark ? white().with_alpha(0.18f) : hex(0x0F172A).with_alpha(0.14f);
    if (!svg.empty()) {
        return into_any_element(
            div()
                .flex()
                .items_center()
                .justify_center()
                .w(px(w))
                .h(px(h))
                .flex_shrink_0()
                .rounded(px(radius))
                .overflow_hidden()
                .border_1()
                .border_color(border_col)
                .child(svg_image(svg).w(px(w)).h(px(h))));
    }
    return into_any_element(
        div()
            .flex()
            .items_center()
            .justify_center()
            .w(px(w))
            .h(px(h))
            .flex_shrink_0()
            .rounded(px(radius))
            .bg(p.subtle)
            .border_1()
            .border_color(border_col)
            .child(render_icon(UiIcon::Globe, p.muted, std::max(8.0f, std::min(w, h) - 2.0f))));
}

cgui::AnyElement region_badge(std::string_view code, const UiPalette& p, bool active) {
    (void)active;
    return region_flag(code, p, 18.0f, 13.0f);
}

cgui::AnyElement status_pill(
    std::string_view label,
    cgui::Hsla bg,
    cgui::Hsla fg,
    std::optional<cgui::Hsla> border,
    const UiPalette& p,
    bool mono,
    float h,
    float px_pad,
    float radius,
    float font_sz) {
    using namespace cgui;
    auto el = div()
                  .flex()
                  .items_center()
                  .justify_center()
                  .h(px(h))
                  .px(px(px_pad))
                  .flex_shrink_0()
                  .rounded(px(radius))
                  .bg(bg);
    if (border.has_value()) {
        el.border_1().border_color(*border);
    }
    (void)mono;
    el.child(text(label).font_family(p.font_ui).size(px(font_sz)).weight(FontWeight::SemiBold).color(fg).no_wrap());
    return into_any_element(std::move(el));
}

cgui::AnyElement cclash_toggle(
    cgui::Window& window,
    std::string_view id,
    bool on,
    const UiPalette& p,
    std::optional<cgui::Hsla> active_col,
    std::function<void(bool)> on_change) {
    using namespace cgui;
    const Hsla target_track = on ? active_col.value_or(p.accent) : p.switch_off;
    const float target_kx = on ? 16.0f : 2.0f;
    const float kx = animate_float(
        window,
        "__sw_k:" + std::string(id),
        target_kx,
        std::chrono::milliseconds{145});
    const Hsla track_col = animate_color(
        window,
        ElementId::from_string("__sw_c:" + std::string(id)),
        target_track,
        std::chrono::milliseconds{145});
    return into_any_element(
        div()
            .id(id)
            .relative()
            .w(px(30.0f))
            .h(px(16.0f))
            .flex_shrink_0()
            .rounded(px(8.0f))
            .bg(track_col)
            .cursor_pointer()
            .on_click([on, cb = std::move(on_change)](const ClickEvent& ev, Window&, App&) {
                ev.stop_propagation();
                if (cb) cb(!on);
            })
            .child(div()
                       .absolute()
                       .left(px(kx))
                       .top(px(2.0f))
                       .w(px(12.0f))
                       .h(px(12.0f))
                       .rounded_full()
                       .bg(p.knob)));
}

cgui::AnyElement cclash_segmented(
    cgui::Window& window,
    std::string_view id,
    std::span<const std::string_view> labels,
    std::size_t active_idx,
    const UiPalette& p,
    float h,
    float item_w,
    std::function<void(std::size_t)> on_select) {
    using namespace cgui;
    const float pad = (h <= 24.0f) ? 2.0f : 3.0f;
    const float inner_r = std::max(4.0f, h * 0.24f - 1.5f);
    const float outer_r = std::max(6.0f, h * 0.25f);
    const float font_sz = (h <= 24.0f) ? 10.5f : 11.5f;
    const std::size_t clamped_idx = labels.empty() ? 0u : std::min(active_idx, labels.size() - 1u);
    const float thumb_x = animate_float(
        window,
        "__seg_x:" + std::string(id),
        pad + static_cast<float>(clamped_idx) * item_w,
        std::chrono::milliseconds{160});
    auto bar = div()
                   .relative()
                   .flex()
                   .flex_row()
                   .items_center()
                   .h(px(h))
                   .p(px(pad))
                   .flex_shrink_0()
                   .rounded(px(outer_r))
                   .bg(p.subtle)
                   .border_1()
                   .border_color(p.card_border);
    if (!labels.empty()) {
        bar.child(div()
                      .absolute()
                      .left(px(thumb_x))
                      .top(px(pad))
                      .bottom(px(pad))
                      .w(px(item_w))
                      .rounded(px(inner_r))
                      .bg(p.card)
                      .border_1()
                      .border_color(p.card_border));
    }
    for (std::size_t i = 0; i < labels.size(); ++i) {
        const bool act = (i == clamped_idx);
        auto seg = div()
                       .id(ElementId::indexed(id, i))
                       .relative()
                       .flex()
                       .items_center()
                       .justify_center()
                       .w(px(item_w))
                       .h_full()
                       .rounded(px(inner_r))
                       .bg(transparent_black())
                       .cursor_pointer()
                       .on_click([i, on_select](const ClickEvent&, Window&, App&) {
                           if (on_select) on_select(i);
                       })
                       .child(text(labels[i])
                                  .size(px(font_sz))
                                  .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                                  .color(act ? p.text : p.text_secondary)
                                  .no_wrap());
        if (!act) {
            seg.hover([hv = p.card.with_alpha(0.45f)](auto& s) { s.bg(hv); });
        }
        bar.child(std::move(seg));
    }
    return into_any_element(std::move(bar));
}

cgui::AnyElement three_state_pack_pill(
    cgui::Window& window,
    std::string_view id,
    domain::RulePackMode mode,
    const UiPalette& p,
    std::function<void(domain::RulePackMode)> on_select) {
    using namespace cgui;
    const float w_off = is_zh() ? 25.0f : 28.0f;
    const float w_dir = is_zh() ? 34.0f : 42.0f;
    const float w_prx = is_zh() ? 34.0f : 42.0f;
    const float target_tx = (mode == domain::RulePackMode::Off)
                                ? 2.0f
                                : ((mode == domain::RulePackMode::Direct) ? (2.0f + w_off) : (2.0f + w_off + w_dir));
    const float target_tw = (mode == domain::RulePackMode::Off)
                                ? w_off
                                : ((mode == domain::RulePackMode::Direct) ? w_dir : w_prx);
    const Hsla target_tbg = (mode == domain::RulePackMode::Off)
                                ? p.card
                                : ((mode == domain::RulePackMode::Direct) ? p.success : p.accent);
    const Hsla target_tbd = (mode == domain::RulePackMode::Off)
                                ? p.card_border
                                : ((mode == domain::RulePackMode::Direct) ? p.success : p.accent);

    const float thumb_x = animate_float(window, "__rp_x:" + std::string(id), target_tx, std::chrono::milliseconds{155});
    const float thumb_w = animate_float(window, "__rp_w:" + std::string(id), target_tw, std::chrono::milliseconds{155});
    const Hsla thumb_bg = animate_color(window, ElementId::from_string("__rp_bg:" + std::string(id)), target_tbg, std::chrono::milliseconds{155});
    const Hsla thumb_bd = animate_color(window, ElementId::from_string("__rp_bd:" + std::string(id)), target_tbd, std::chrono::milliseconds{155});

    auto make_seg = [&](domain::RulePackMode mval, std::string_view lbl, float w_px) {
        const bool act = (mode == mval);
        Hsla fg = p.muted;
        if (act) {
            fg = (mval == domain::RulePackMode::Off) ? p.text : p.on_accent;
        }
        return div()
            .id(ElementId::indexed(id, static_cast<std::size_t>(mval)))
            .relative()
            .flex()
            .items_center()
            .justify_center()
            .w(px(w_px))
            .h_full()
            .rounded(px(4.5f))
            .bg(transparent_black())
            .cursor_pointer()
            .on_click([mval, on_select](const ClickEvent& ev, Window&, App&) {
                ev.stop_propagation();
                if (on_select) on_select(mval);
            })
            .child(text(lbl)
                       .size(px(10.5f))
                       .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                       .color(fg)
                       .no_wrap());
    };

    return into_any_element(
        div()
            .relative()
            .flex()
            .flex_row()
            .items_center()
            .h(px(24.0f))
            .p(px(2.0f))
            .flex_shrink_0()
            .rounded(px(6.5f))
            .bg(p.subtle)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .absolute()
                       .left(px(thumb_x))
                       .top(px(2.0f))
                       .bottom(px(2.0f))
                       .w(px(thumb_w))
                       .rounded(px(4.5f))
                       .bg(thumb_bg)
                       .border_1()
                       .border_color(thumb_bd))
            .child(make_seg(domain::RulePackMode::Off, tr("关"), w_off))
            .child(make_seg(domain::RulePackMode::Direct, tr("直连"), w_dir))
            .child(make_seg(domain::RulePackMode::Proxy, tr("代理"), w_prx)));
}

cgui::AnyElement fluent_u32_number_box(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id,
    cgui::Entity<cgui::kit::InputState> state_ent,
    std::uint32_t current_val,
    std::uint32_t min_val,
    std::uint32_t max_val,
    std::uint32_t step,
    const UiPalette& p,
    float w,
    float h,
    std::function<void(std::uint32_t)> on_step,
    std::string* last_synced) {
    using namespace cgui;
    using namespace cgui::kit;

    const Hsla well_bg = p.is_dark ? hex(0x0A0E14) : hex(0xF1F5F9);
    bool focused = false;
    auto input_surface = fluent_inline_text_surface(
        window, app, id, state_ent, std::to_string(current_val), p, 11.5f, focused);
    const Hsla rail_col = focused ? p.accent : p.text_secondary.with_alpha(0.75f);

    auto apply_delta = [state_ent, current_val, min_val, max_val, step, on_step, last_synced](
                           int dir, Window& win, App& a) {
        std::uint32_t base = current_val;
        if (state_ent.valid()) {
            std::uint32_t parsed = 0;
            if (parse_u32_in_range(state_ent.read(a).value(), min_val, max_val, parsed)) {
                base = parsed;
            }
        }
        const std::int64_t next64 =
            static_cast<std::int64_t>(base) + static_cast<std::int64_t>(dir) * static_cast<std::int64_t>(step);
        const auto next = static_cast<std::uint32_t>(
            std::clamp<std::int64_t>(next64, static_cast<std::int64_t>(min_val), static_cast<std::int64_t>(max_val)));
        const std::string next_str = std::to_string(next);
        if (last_synced) {
            *last_synced = next_str;
        }
        if (state_ent.valid()) {
            state_ent.update(a, [&](InputState& s, Context<InputState>& cx) {
                s.set_value(next_str);
                cx.notify();
            });
        }
        if (on_step) on_step(next);
        win.refresh();
    };

    const float half_h = std::max(9.0f, (h - 2.0f) * 0.5f);
    auto steppers =
        div()
            .flex()
            .flex_col()
            .w(px(20.0f))
            .h_full()
            .flex_shrink_0()
            .border_l_1()
            .border_color(p.divider)
            .child(div()
                       .id(ElementId::indexed(id, 0x5550))
                       .flex()
                       .items_center()
                       .justify_center()
                       .w_full()
                       .h(px(half_h))
                       .cursor_pointer()
                       .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                       .on_click([apply_delta](const ClickEvent& ev, Window& win, App& a) {
                           ev.stop_propagation();
                           apply_delta(+1, win, a);
                       })
                       .child(render_icon(UiIcon::ChevronUp, p.muted, 9.5f)))
            .child(div()
                       .id(ElementId::indexed(id, 0x444E))
                       .flex()
                       .items_center()
                       .justify_center()
                       .w_full()
                       .flex_1()
                       .cursor_pointer()
                       .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                       .on_click([apply_delta](const ClickEvent& ev, Window& win, App& a) {
                           ev.stop_propagation();
                           apply_delta(-1, win, a);
                       })
                       .child(render_icon(UiIcon::ChevronDown, p.muted, 9.5f)));

    return into_any_element(
        div()
            .relative()
            .flex()
            .flex_row()
            .items_center()
            .w(px(w))
            .h(px(h))
            .flex_shrink_0()
            .rounded(px(4.5f))
            .bg(well_bg)
            .border_1()
            .border_color(focused ? p.accent_border : p.card_border)
            .overflow_hidden()
            .child(std::move(input_surface))
            .child(std::move(steppers))
            .child(div()
                       .absolute()
                       .left(px(1.0f))
                       .right(px(1.0f))
                       .bottom_0()
                       .h(px(1.8f))
                       .rounded(px(1.0f))
                       .bg(rail_col)));
}

cgui::AnyElement fluent_number_box(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id,
    cgui::Entity<cgui::kit::InputState> state_ent,
    std::uint16_t current_port,
    const UiPalette& p,
    float w,
    float h,
    std::function<void(std::uint16_t)> on_step,
    std::string* last_synced_port) {
    return fluent_u32_number_box(
        window, app, id, state_ent,
        static_cast<std::uint32_t>(current_port),
        1u, 65535u, 1u, p, w, h,
        [cb = std::move(on_step)](std::uint32_t v) {
            if (cb) cb(static_cast<std::uint16_t>(v));
        },
        last_synced_port);
}

cgui::AnyElement hourly_schedule_control(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id_prefix,
    cgui::Entity<cgui::kit::InputState> hours_ent,
    std::uint32_t current_hours,
    bool enabled,
    const UiPalette& p,
    std::function<void(std::uint32_t)> on_hours_change,
    std::function<void(bool)> on_toggle,
    std::string* last_synced_hours) {
    using namespace cgui;
    const std::string nb_id = std::string(id_prefix) + "-hrs";
    const std::string sw_id = std::string(id_prefix) + "-sw";
    return into_any_element(
        div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(8.0f))
            .flex_shrink_0()
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(5.0f))
                       .opacity(enabled ? 1.0f : 0.52f)
                       .child(text(tr("每")).size(px(11.5f)).color(p.text_secondary).no_wrap())
                       .child(fluent_u32_number_box(
                           window, app, nb_id, hours_ent, current_hours, 1u, 720u, 1u, p, 64.0f, 24.0f,
                           std::move(on_hours_change), last_synced_hours))
                       .child(text(tr("小时")).size(px(11.5f)).color(p.text_secondary).no_wrap()))
            .child(cclash_toggle(window, sw_id, enabled, p, p.accent, std::move(on_toggle))));
}

cgui::AnyElement fluent_text_box(
    cgui::Window& window,
    cgui::App& app,
    std::string_view id,
    cgui::Entity<cgui::kit::InputState> state_ent,
    std::string placeholder,
    const UiPalette& p,
    float w,
    float h) {
    using namespace cgui;
    const Hsla well_bg = p.is_dark ? hex(0x0A0E14) : hex(0xF1F5F9);
    bool focused = false;
    auto input_surface = fluent_inline_text_surface(window, app, id, state_ent, std::move(placeholder), p, 11.0f, focused);
    const Hsla rail_col = focused ? p.accent : p.text_secondary.with_alpha(0.75f);

    return into_any_element(
        div()
            .relative()
            .flex()
            .flex_row()
            .items_center()
            .w(px(w))
            .h(px(h))
            .flex_shrink_0()
            .rounded(px(4.5f))
            .bg(well_bg)
            .border_1()
            .border_color(focused ? p.accent_border : p.card_border)
            .overflow_hidden()
            .child(std::move(input_surface))
            .child(div()
                       .absolute()
                       .left(px(1.0f))
                       .right(px(1.0f))
                       .bottom_0()
                       .h(px(1.8f))
                       .rounded(px(1.0f))
                       .bg(rail_col)));
}

void init_handles_state(
    detail::HandlesState& handles,
    cgui::App& app,
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs) {
    const auto& st = vm.settings;
    const std::string port_str = std::to_string(st.mixed_port);
    const std::string socks_str = std::to_string(st.socks_port);
    const std::string http_str = std::to_string(st.http_port);
    const std::string mtu_str = std::to_string(st.tun_mtu);
    const std::string sub_h_str = std::to_string(st.subscription_update_interval_hours);
    const std::string app_h_str = std::to_string(st.app_update_interval_hours);
    const std::string geo_h_str = std::to_string(st.geodata_update_interval_hours);
    const std::string sync_h_str = std::to_string(vm.sync_page.sync_interval_hours);

    handles.port_submit_cb = cbs.on_set_mixed_port;
    handles.socks_port_submit_cb = cbs.on_set_socks_port;
    handles.http_port_submit_cb = cbs.on_set_http_port;
    handles.mtu_submit_cb = cbs.on_set_tun_mtu;
    handles.sub_hours_submit_cb = cbs.on_set_subscription_update_interval;
    handles.app_upd_hours_submit_cb = cbs.on_set_app_update_interval;
    handles.geo_upd_hours_submit_cb = cbs.on_set_geodata_update_interval;
    handles.sync_hours_submit_cb = cbs.on_sync_set_interval_hours;
    handles.url_submit_cb = cbs.on_set_test_url;
    handles.nodes_search_cb = cbs.on_nodes_search_changed;
    handles.conns_search_cb = cbs.on_connections_search_changed;
    handles.stats_search_cb = cbs.on_stats_search_changed;
    handles.rules_search_cb = cbs.on_rules_search_changed;
    handles.logs_search_cb = cbs.on_logs_search_changed;
    handles.diag_sites_search_cb = cbs.on_diag_site_search_changed;

    if (!handles.initialized) {
        handles.initialized = true;
        handles.last_synced_port = port_str;
        handles.last_synced_socks_port = socks_str;
        handles.last_synced_http_port = http_str;
        handles.last_synced_mtu = mtu_str;
        handles.last_synced_sub_hours = sub_h_str;
        handles.last_synced_app_upd_hours = app_h_str;
        handles.last_synced_geo_upd_hours = geo_h_str;
        handles.last_synced_sync_hours = sync_h_str;
        handles.last_synced_test_url = st.test_url;

        handles.nodes_search           = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.connections_search     = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.stats_search           = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.rules_search           = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.logs_search            = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.diag_sites_search      = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.onboarding_url         = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.modal_primary          = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.modal_secondary        = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.modal_tertiary         = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.yaml_override_input    = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{st.global_yaml_override, true}; });
        handles.proxy_bypass_input     = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{st.system_proxy_bypass, true}; });
        handles.settings_port          = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{port_str}; });
        handles.settings_socks_port    = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{socks_str}; });
        handles.settings_http_port     = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{http_str}; });
        handles.settings_mtu           = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{mtu_str}; });
        handles.settings_sub_hours     = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{sub_h_str}; });
        handles.settings_app_upd_hours = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{app_h_str}; });
        handles.settings_geo_upd_hours = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{geo_h_str}; });
        handles.sync_hours             = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{sync_h_str}; });
        handles.settings_test_url      = app.new_entity<cgui::kit::InputState>([&] { return cgui::kit::InputState{st.test_url}; });
        handles.tun_scope_input        = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.dns_dom_input          = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.dns_ovs_input          = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.dns_fakeip_input       = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });
        handles.command_palette_input  = app.new_entity<cgui::kit::InputState>([] { return cgui::kit::InputState{}; });

        auto* hp = &handles;
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.settings_port, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                std::uint32_t v = 0;
                if (hp->port_submit_cb && parse_u32_in_range(ev.value, 1u, 65535u, v)) {
                    hp->last_synced_port = std::to_string(v);
                    hp->port_submit_cb(static_cast<std::uint16_t>(v));
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.settings_socks_port, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                std::uint32_t v = 0;
                if (hp->socks_port_submit_cb && parse_u32_in_range(ev.value, 1u, 65535u, v)) {
                    hp->last_synced_socks_port = std::to_string(v);
                    hp->socks_port_submit_cb(static_cast<std::uint16_t>(v));
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.settings_http_port, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                std::uint32_t v = 0;
                if (hp->http_port_submit_cb && parse_u32_in_range(ev.value, 1u, 65535u, v)) {
                    hp->last_synced_http_port = std::to_string(v);
                    hp->http_port_submit_cb(static_cast<std::uint16_t>(v));
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.settings_mtu, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                std::uint32_t v = 0;
                if (hp->mtu_submit_cb && parse_u32_in_range(ev.value, 1280u, 9000u, v)) {
                    hp->last_synced_mtu = std::to_string(v);
                    hp->mtu_submit_cb(static_cast<std::uint16_t>(v));
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.settings_sub_hours, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                std::uint32_t v = 0;
                if (hp->sub_hours_submit_cb && parse_u32_in_range(ev.value, 1u, 720u, v)) {
                    hp->last_synced_sub_hours = std::to_string(v);
                    hp->sub_hours_submit_cb(v);
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.settings_app_upd_hours, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                std::uint32_t v = 0;
                if (hp->app_upd_hours_submit_cb && parse_u32_in_range(ev.value, 1u, 720u, v)) {
                    hp->last_synced_app_upd_hours = std::to_string(v);
                    hp->app_upd_hours_submit_cb(v);
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.settings_geo_upd_hours, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                std::uint32_t v = 0;
                if (hp->geo_upd_hours_submit_cb && parse_u32_in_range(ev.value, 1u, 720u, v)) {
                    hp->last_synced_geo_upd_hours = std::to_string(v);
                    hp->geo_upd_hours_submit_cb(v);
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.sync_hours, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                std::uint32_t v = 0;
                if (hp->sync_hours_submit_cb && parse_u32_in_range(ev.value, 1u, 720u, v)) {
                    hp->last_synced_sync_hours = std::to_string(v);
                    hp->sync_hours_submit_cb(v);
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputSubmittedEvent>(
            handles.settings_test_url, [hp](const cgui::kit::InputSubmittedEvent& ev, cgui::App&) {
                if (hp->url_submit_cb) {
                    hp->last_synced_test_url = ev.value;
                    hp->url_submit_cb(ev.value);
                }
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputChangedEvent>(
            handles.nodes_search, [hp](const cgui::kit::InputChangedEvent& ev, cgui::App&) {
                if (hp->nodes_search_cb) hp->nodes_search_cb(ev.value);
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputChangedEvent>(
            handles.connections_search, [hp](const cgui::kit::InputChangedEvent& ev, cgui::App&) {
                if (hp->conns_search_cb) hp->conns_search_cb(ev.value);
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputChangedEvent>(
            handles.stats_search, [hp](const cgui::kit::InputChangedEvent& ev, cgui::App&) {
                if (hp->stats_search_cb) hp->stats_search_cb(ev.value);
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputChangedEvent>(
            handles.rules_search, [hp](const cgui::kit::InputChangedEvent& ev, cgui::App&) {
                if (hp->rules_search_cb) hp->rules_search_cb(ev.value);
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputChangedEvent>(
            handles.logs_search, [hp](const cgui::kit::InputChangedEvent& ev, cgui::App&) {
                if (hp->logs_search_cb) hp->logs_search_cb(ev.value);
            }));
        handles.input_subs.push_back(app.subscribe<cgui::kit::InputChangedEvent>(
            handles.diag_sites_search, [hp](const cgui::kit::InputChangedEvent& ev, cgui::App&) {
                if (hp->diag_sites_search_cb) hp->diag_sites_search_cb(ev.value);
            }));
        return;
    }

    sync_input_if_unfocused(app, handles.settings_port, port_str, handles.last_synced_port, handles.port_was_focused);
    sync_input_if_unfocused(app, handles.settings_socks_port, socks_str, handles.last_synced_socks_port, handles.socks_port_was_focused);
    sync_input_if_unfocused(app, handles.settings_http_port, http_str, handles.last_synced_http_port, handles.http_port_was_focused);
    sync_input_if_unfocused(app, handles.settings_mtu, mtu_str, handles.last_synced_mtu, handles.mtu_was_focused);
    sync_input_if_unfocused(app, handles.settings_sub_hours, sub_h_str, handles.last_synced_sub_hours, handles.sub_hours_was_focused);
    sync_input_if_unfocused(app, handles.settings_app_upd_hours, app_h_str, handles.last_synced_app_upd_hours, handles.app_upd_hours_was_focused);
    sync_input_if_unfocused(app, handles.settings_geo_upd_hours, geo_h_str, handles.last_synced_geo_upd_hours, handles.geo_upd_hours_was_focused);
    sync_input_if_unfocused(app, handles.sync_hours, sync_h_str, handles.last_synced_sync_hours, handles.sync_hours_was_focused);
    sync_input_if_unfocused(app, handles.settings_test_url, st.test_url, handles.last_synced_test_url, handles.url_was_focused);
}

void sync_port_and_url_focus_commit(
    detail::HandlesState& handles,
    const WorkbenchCallbacks& cbs,
    cgui::Window& window,
    cgui::App& app) {
    commit_u16_on_blur(window, app, handles.settings_port, 1u, 65535u, handles.last_synced_port, handles.port_was_focused, cbs.on_set_mixed_port);
    commit_u16_on_blur(window, app, handles.settings_socks_port, 1u, 65535u, handles.last_synced_socks_port, handles.socks_port_was_focused, cbs.on_set_socks_port);
    commit_u16_on_blur(window, app, handles.settings_http_port, 1u, 65535u, handles.last_synced_http_port, handles.http_port_was_focused, cbs.on_set_http_port);
    commit_u16_on_blur(window, app, handles.settings_mtu, 1280u, 9000u, handles.last_synced_mtu, handles.mtu_was_focused, cbs.on_set_tun_mtu);
    commit_u32_on_blur(window, app, handles.settings_sub_hours, 1u, 720u, handles.last_synced_sub_hours, handles.sub_hours_was_focused, cbs.on_set_subscription_update_interval);
    commit_u32_on_blur(window, app, handles.settings_app_upd_hours, 1u, 720u, handles.last_synced_app_upd_hours, handles.app_upd_hours_was_focused, cbs.on_set_app_update_interval);
    commit_u32_on_blur(window, app, handles.settings_geo_upd_hours, 1u, 720u, handles.last_synced_geo_upd_hours, handles.geo_upd_hours_was_focused, cbs.on_set_geodata_update_interval);
    commit_u32_on_blur(window, app, handles.sync_hours, 1u, 720u, handles.last_synced_sync_hours, handles.sync_hours_was_focused, cbs.on_sync_set_interval_hours);

    if (handles.settings_test_url.valid()) {
        const auto& ust = handles.settings_test_url.read(app);
        const bool focused = ust.focus_handle().valid() && window.focus_tree().is_focused(ust.focus_handle());
        if (handles.url_was_focused && !focused && ust.value() != handles.last_synced_test_url) {
            handles.last_synced_test_url = ust.value();
            if (cbs.on_set_test_url) cbs.on_set_test_url(ust.value());
        }
        handles.url_was_focused = focused;
    }
}

cgui::AnyElement render_sparkline(
    const std::vector<UiTrafficPoint>& history,
    std::string peak_label,
    const UiPalette& pal,
    bool flat_danger) {
    using namespace cgui;
    return into_any_element(
        canvas([history, peak_label = std::move(peak_label), pal, flat_danger](PaintContext& paint) {
            const auto b = paint.bounds();
            if (b.size.width.value < 80.0f || b.size.height.value < 32.0f) return;

            const float gutter_w = 46.0f;
            const float chart_l = b.left().value + gutter_w + 6.0f;
            const float chart_r = b.right().value - 6.0f;
            const float chart_t = b.top().value + 6.0f;
            const float chart_b = b.bottom().value - 6.0f;
            const float chart_w = std::max(10.0f, chart_r - chart_l);
            const float chart_h = std::max(10.0f, chart_b - chart_t);
            const float chart_mid = chart_t + chart_h * 0.5f;

            paint.fill_rect({{px(chart_l), px(chart_t)}, {px(chart_w), px(1.0f)}}, pal.divider);
            paint.fill_rect({{px(chart_l), px(chart_mid)}, {px(chart_w), px(1.0f)}}, pal.divider);
            paint.fill_rect({{px(chart_l), px(chart_b)}, {px(chart_w), px(1.0f)}}, pal.divider);

            TextStyle ax_style{};
            ax_style.font.family = pal.font_ui;
            ax_style.font_size = px(9.5f);
            ax_style.color = pal.muted;
            const auto top_sz = paint.measure_text(peak_label, ax_style);
            paint.draw_text({px(chart_l - 8.0f - top_sz.width.value), px(chart_t - top_sz.height.value * 0.45f)},
                            peak_label, ax_style);
            const auto bot_sz = paint.measure_text("0", ax_style);
            paint.draw_text({px(chart_l - 8.0f - bot_sz.width.value), px(chart_b - bot_sz.height.value * 0.55f)},
                            "0", ax_style);

            if (flat_danger) {
                std::vector<Point<Pixels>> flat_pts{{px(chart_l), px(chart_b - 1.0f)}, {px(chart_r), px(chart_b - 1.0f)}};
                paint.stroke_polyline(flat_pts, px(1.5f), pal.danger.with_alpha(0.75f));
                paint.fill_circle(flat_pts.back(), px(4.5f), pal.card);
                paint.fill_circle(flat_pts.back(), px(3.0f), pal.danger);
                return;
            }

            std::vector<UiTrafficPoint> pts = history;
            if (pts.size() < 2) {
                pts = {{1.2, 0.2}, {2.1, 0.35}, {3.4, 0.3}, {2.9, 0.45}, {4.4, 0.38}, {3.6, 0.42}, {4.8, 0.5}};
            }

            double max_v = 1.0;
            for (const auto& tp : pts) {
                max_v = std::max({max_v, tp.download_bps, tp.upload_bps});
            }
            max_v *= 1.15;

            std::vector<Point<Pixels>> dl_raw;
            std::vector<Point<Pixels>> ul_raw;
            dl_raw.reserve(pts.size());
            ul_raw.reserve(pts.size());

            const float denom = static_cast<float>(std::max<std::size_t>(1, pts.size() - 1));
            for (std::size_t i = 0; i < pts.size(); ++i) {
                const float x = chart_l + (static_cast<float>(i) / denom) * chart_w;
                const float dn = std::clamp(static_cast<float>(pts[i].download_bps / max_v), 0.0f, 1.0f);
                const float up = std::clamp(static_cast<float>(pts[i].upload_bps / max_v), 0.0f, 1.0f);
                dl_raw.push_back({px(x), px(chart_b - dn * chart_h)});
                ul_raw.push_back({px(x), px(chart_b - up * chart_h)});
            }

            auto dl_clamped = catmull_rom_curve(dl_raw, 12);
            auto ul_clamped = catmull_rom_curve(ul_raw, 12);
            for (auto& pt : dl_clamped) pt.y = px(std::clamp(pt.y.value, chart_t, chart_b));
            for (auto& pt : ul_clamped) pt.y = px(std::clamp(pt.y.value, chart_t, chart_b));

            paint.fill_area_under_polyline(
                dl_clamped, px(chart_b),
                pal.accent.with_alpha(pal.is_dark ? 0.17f : 0.13f),
                pal.accent.with_alpha(0.01f));
            paint.stroke_polyline(ul_clamped, px(1.35f), pal.upload);
            paint.stroke_polyline(dl_clamped, px(1.9f), pal.accent);

            const auto tip = dl_clamped.back();
            paint.fill_circle(tip, px(6.5f), pal.accent.with_alpha(0.16f));
            paint.fill_circle(tip, px(4.5f), pal.card);
            paint.fill_circle(tip, px(3.0f), pal.accent);
        })
            .w_full()
            .flex_1()
            .min_h(px(76.0f)));
}

cgui::AnyElement cclash_spinner(
    std::string_view id,
    float size,
    float thickness,
    cgui::Hsla color,
    std::optional<cgui::Hsla> track_color) {
    using namespace cgui;
    const Hsla track = track_color.value_or(color.with_alpha(0.20f));
    return into_any_element(
        div()
            .w(px(size))
            .h(px(size))
            .flex_shrink_0()
            .with_animation(
                ElementId::from_string(id),
                Animation{std::chrono::milliseconds{850}}.repeat(),
                [thickness, color, track](Div& d, float t) {
                    const float tau = 2.0f * std::numbers::pi_v<float>;
                    const float start_rad = t * tau - std::numbers::pi_v<float> * 0.5f;
                    const float sweep_rad = 4.15f;
                    d.child(
                        canvas([thickness, color, track, start_rad, sweep_rad](PaintContext& paint) {
                            const auto b = paint.bounds();
                            const float dim = std::min(b.size.width.value, b.size.height.value);
                            const float rad = std::max(1.5f, dim * 0.5f - thickness * 0.6f);
                            const auto center = b.center();
                            paint.stroke_arc(
                                center, px(rad), 0.0f, 2.0f * std::numbers::pi_v<float>,
                                px(thickness), track, 28);
                            paint.stroke_arc(
                                center, px(rad), start_rad, sweep_rad,
                                px(thickness), color, 24);
                        })
                            .size_full());
                }));
}

cgui::AnyElement cclash_progress_bar(
    cgui::Window& window,
    std::string_view id,
    float fraction,
    float height,
    cgui::Hsla track_col,
    cgui::Hsla fill_col,
    float radius) {
    using namespace cgui;
    const float clamped = std::clamp(fraction, 0.0f, 1.0f);
    const float anim_frac = animate_float(
        window,
        "__pb_f:" + std::string(id),
        clamped,
        std::chrono::milliseconds{180});
    const bool active_shimmer = (clamped > 0.0f && clamped < 0.999f);
    auto bar = div()
                   .relative()
                   .w_full()
                   .h(px(height))
                   .flex_shrink_0()
                   .rounded(px(radius))
                   .bg(track_col)
                   .overflow_hidden()
                   .child(div()
                              .h_full()
                              .w(pct(std::clamp(anim_frac, 0.0f, 1.0f) * 100.0f))
                              .rounded(px(radius))
                              .bg(fill_col));
    if (active_shimmer) {
        bar.child(
            div()
                .absolute()
                .top_0()
                .bottom_0()
                .w(pct(28.0f))
                .with_animation(
                    ElementId::from_string("__pb_sh:" + std::string(id)),
                    Animation{std::chrono::milliseconds{1200}}.repeat().with_easing(easing::ease_in_out),
                    [fill_col, radius](Div& d, float t) {
                        d.left(pct(-28.0f + t * 128.0f))
                            .rounded(px(radius))
                            .bg(fill_col.with_alpha(0.32f));
                    }));
    }
    return into_any_element(std::move(bar));
}

} // namespace cclash::ui
