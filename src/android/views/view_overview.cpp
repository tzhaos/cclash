#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <functional>
#include <numbers>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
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
using cclash::i18n::is_zh;
using cclash::i18n::tr;

Hsla latency_color(std::int32_t ms, const ui::UiPalette& p) noexcept {
    if (ms < 0) return p.danger;
    if (ms == 0) return p.muted;
    return ms <= 200 ? p.success : (ms <= 500 ? p.warn : p.danger);
}

std::string format_delay(std::int32_t ms) {
    if (ms < 0) return std::string{tr("超时")};
    return ms == 0 ? std::string{tr("待测速", "Untested")} : (std::to_string(ms) + " ms");
}

std::string_view health_headline(const domain::ProfileHealthStatus& h) noexcept {
    if (is_zh() && !h.headline_zh.empty()) return h.headline_zh;
    if (!is_zh() && !h.headline_en.empty()) return h.headline_en;
    if (!h.headline_zh.empty()) return h.headline_zh;
    if (!h.headline_en.empty()) return h.headline_en;
    switch (h.kind) {
        case domain::ProfileHealthKind::Warning:    return tr("余量不足");
        case domain::ProfileHealthKind::Exhausted:  return tr("流量已用尽");
        case domain::ProfileHealthKind::Expired:    return tr("订阅已到期");
        case domain::ProfileHealthKind::UrlInvalid: return tr("订阅地址失效");
        case domain::ProfileHealthKind::Healthy:    return {};
    }
    return {};
}

AnyElement make_flag(std::string_view code, const ui::UiPalette& p, float w = 18.0f, float h = 13.0f) {
    const std::string_view svg = ui::flag_svg(code);
    const Hsla bd = p.is_dark ? white().with_alpha(0.18f) : hex(0x0F172A).with_alpha(0.14f);
    auto box = div().flex().items_center().justify_center().w(px(w)).h(px(h))
                   .flex_shrink_0().rounded(px(2.5f)).overflow_hidden().border_1().border_color(bd);
    if (!svg.empty()) {
        box.child(svg_image(svg).w(px(w)).h(px(h)));
    } else {
        box.bg(p.subtle);
        box.child(ui::render_icon(ui::UiIcon::Globe, p.muted, std::max(8.0f, h - 2.0f)));
    }
    return into_any_element(std::move(box));
}

AnyElement build_health_banner(const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto kind = vm.active_profile_health.kind;
    const bool is_warn = (kind == domain::ProfileHealthKind::Warning);
    const Hsla fg = is_warn ? p.warn : p.danger;
    const Hsla bg = is_warn ? p.warn_bg : p.danger_bg;
    const Hsla bd = is_warn ? p.warning_border : p.danger_border;

    std::string_view prefix = tr("余量不足");
    if (kind == domain::ProfileHealthKind::Exhausted) prefix = tr("流量已用尽");
    else if (kind == domain::ProfileHealthKind::Expired) prefix = tr("订阅已到期");
    else if (kind == domain::ProfileHealthKind::UrlInvalid) prefix = tr("订阅地址失效");

    const std::string title = vm.active_profile_name.empty()
                                  ? std::string{prefix}
                                  : (std::string{prefix} + " · " + vm.active_profile_name);
    const std::string_view hl = health_headline(vm.active_profile_health);
    const std::string sub = !hl.empty() ? std::string{hl} : vm.active_profile_quota_text;

    auto box = div().id("ov_health_banner").flex().flex_col().w_full().px(px(14.0f)).py(px(12.0f))
                   .gap(px(8.0f)).rounded(px(16.0f)).bg(bg).border_1().border_color(bd);
    auto top = div().flex().flex_row().items_center().gap(px(8.0f)).w_full();
    top.child(ui::render_icon(ui::UiIcon::AlertCircle, fg, 16.0f));
    auto txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    txt.child(text(title).size(px(13.0f)).weight(FontWeight::Bold).color(fg).ellipsis());
    if (!sub.empty()) txt.child(text(sub).size(px(11.5f)).color(p.text_secondary).ellipsis());
    top.child(std::move(txt));
    box.child(std::move(top));
    auto acts = div().flex().flex_row().flex_wrap().items_center().gap(px(8.0f)).w_full();
    if (vm.has_healthy_backup) {
        acts.child(ui_widgets::pill_button(
            "ov_alert_backup", 0, tr("切换备用"), p.accent, p.on_accent, p.accent,
            [cb = cbs.on_switch_healthy_backup]() { if (cb) cb(); }, std::nullopt, 30.0f));
    }
    acts.child(ui_widgets::pill_button(
        "ov_alert_url", 0, tr("更换地址"), p.card, p.accent, p.accent_border,
        [router = &ctx.router, open_p = ctx.open_prompt, id = vm.active_profile_id, url = vm.active_profile_url]() {
            if (!open_p) return;
            router->open_sheet(ProfileActionsSheet{id});
            open_p("profile_change_url", tr("更换地址"), tr("https://... · clash:// · Base64"), url);
            router->close_sheet();
        },
        std::nullopt, 30.0f));
    acts.child(ui_widgets::pill_button(
        "ov_alert_refresh", 0, tr("刷新"), p.card, p.text, p.card_border,
        [cb = cbs.on_refresh_active_profile]() { if (cb) cb(); }, ui::UiIcon::Refresh, 30.0f));
    box.child(std::move(acts));
    return into_any_element(std::move(box));
}

// Track #4 — Hero Power Button Choreography (92dp circle + concentric pulse rings + smooth color morph)
AnyElement build_hero_power_button(
    bool running,
    bool starting,
    const ui::UiPalette& p,
    const MobileUiContext& ctx,
    std::function<void()> on_press) {
    const Hsla emerald = p.is_dark ? hex(0x22C55E) : hex(0x16A34A);
    const Hsla target_bg = running ? emerald : (starting ? p.accent.lighten(0.06f) : p.accent);
    const Hsla btn_bg = ctx.window
        ? animate_color(*ctx.window, ElementId::from_string("hero_power_bg"), target_bg, std::chrono::milliseconds{260})
        : target_bg;

    auto stage = div().relative().flex().items_center().justify_center()
                     .w(px(156.0f)).h(px(156.0f)).flex_shrink_0();

    if (running || starting) {
        // Dual concentric breathing ripple rings driven at native Choreographer VSync (1400ms loop)
        auto ring_layer = div().absolute().inset_0().with_animation(
            "hero_power_pulse",
            Animation(std::chrono::milliseconds{1400}).repeat(),
            [ring_col = btn_bg, starting](Div wrapper, float delta) {
                auto c = canvas([ring_col, starting, delta](PaintContext& paint) {
                    const auto b = paint.bounds();
                    const Point<Pixels> center{
                        px(b.origin.x.value + b.size.width.value * 0.5f),
                        px(b.origin.y.value + b.size.height.value * 0.5f),
                    };

                    // Static soft inner glow halo
                    paint.fill_circle(center, px(56.0f), ring_col.with_alpha(0.14f));

                    // Dual concentric breathing ripples
                    for (int k = 0; k < 2; ++k) {
                        const float ph = std::fmod(delta + 0.5f * static_cast<float>(k), 1.0f);
                        const float eased = easing::ease_out_cubic(ph);
                        const float r = 46.0f + 30.0f * eased;
                        const float a = (1.0f - eased) * (starting ? 0.24f : 0.20f);
                        if (a > 0.005f) {
                            paint.fill_circle(center, px(r), ring_col.with_alpha(a));
                        }
                    }

                    // Crisp rotating progress arc during handshake / startup
                    if (starting) {
                        const float arc_r = 53.0f;
                        const float start_ang = delta * 2.0f * std::numbers::pi_v<float>;
                        const float sweep = 1.95f; // ~112 deg
                        constexpr int kSteps = 22;
                        std::vector<Point<Pixels>> pts;
                        pts.reserve(kSteps + 1);
                        for (int i = 0; i <= kSteps; ++i) {
                            const float a = start_ang + sweep * (static_cast<float>(i) / static_cast<float>(kSteps));
                            pts.push_back({
                                px(center.x.value + std::cos(a) * arc_r),
                                px(center.y.value + std::sin(a) * arc_r),
                            });
                        }
                        paint.stroke_polyline(pts, px(3.0f), ring_col.with_alpha(0.88f));
                    }
                });
                c.size_full();
                wrapper.child(std::move(c));
                return wrapper;
            });
        stage.child(std::move(ring_layer));
    } else {
        // Calm idle halo — zero animation wakeups when idle
        auto idle_halo = canvas([ring_col = btn_bg](PaintContext& paint) {
            const auto b = paint.bounds();
            const Point<Pixels> center{
                px(b.origin.x.value + b.size.width.value * 0.5f),
                px(b.origin.y.value + b.size.height.value * 0.5f),
            };
            paint.fill_circle(center, px(63.0f), ring_col.with_alpha(0.05f));
            paint.fill_circle(center, px(54.0f), ring_col.with_alpha(0.11f));
        });
        idle_halo.absolute().inset_0();
        stage.child(std::move(idle_halo));
    }

    auto btn = div().id("ov_hero_power_btn")
                   .flex().items_center().justify_center()
                   .w(px(92.0f)).h(px(92.0f)).rounded(px(46.0f))
                   .bg(btn_bg)
                   .shadow(BoxShadow{
                       Point<Pixels>{px(0.0f), px(8.0f)},
                       px(22.0f),
                       px(0.0f),
                       btn_bg.with_alpha(p.is_dark ? 0.36f : 0.28f)})
                   .active([](StyleRefinement& s) { s.opacity(0.86f); })
                   .on_click([cb = std::move(on_press)](const ClickEvent&, Window&, App&) {
                       if (cb) cb();
                   });
    btn.child(ui::render_icon(ui::UiIcon::Power, white(), 36.0f));
    stage.child(std::move(btn));
    return into_any_element(std::move(stage));
}

AnyElement build_empty_welcome_body(const ui::WorkbenchState& /*vm*/, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto col = div().flex().flex_col().w_full().gap(px(14.0f));

    // Calm centered welcome card (Artboard 03 Phone 1)
    auto hero = ui_widgets::card_box(p, 20.0f, 30.0f, 22.0f);
    hero.items_center().gap(px(12.0f));

    auto halo = div().flex().items_center().justify_center()
                    .w(px(76.0f)).h(px(76.0f)).rounded(px(38.0f)).bg(p.accent_soft);
    halo.child(ui::brand_badge(p.accent, p.on_accent, 48.0f));
    hero.child(std::move(halo));

    hero.child(text(std::string{tr("开始使用 cclash", "Get Started with cclash")})
                   .size(px(19.0f)).weight(FontWeight::Bold).color(p.text));
    hero.child(text(std::string{tr("导入订阅即可连接", "Import a subscription to connect")})
                   .size(px(12.5f)).color(p.text_secondary));

    auto cta = div().id("ov_empty_import_cta")
                   .flex().flex_row().items_center().justify_center().gap(px(7.0f))
                   .w(px(210.0f)).h(px(44.0f)).rounded(px(22.0f))
                   .bg(p.accent)
                   .shadow(BoxShadow{
                       Point<Pixels>{px(0.0f), px(6.0f)}, px(16.0f), px(0.0f), p.accent.with_alpha(0.28f)})
                   .active([](StyleRefinement& s) { s.opacity(0.86f); })
                   .on_click([&ctx](const ClickEvent&, Window&, App&) {
                       ctx.router.open_sheet(ImportProfileSheet{});
                       if (ctx.request_render) ctx.request_render();
                   });
    cta.child(ui::render_icon(ui::UiIcon::Plus, p.on_accent, 15.0f));
    cta.child(text(std::string{tr("导入订阅", "Import Subscription")})
                  .size(px(14.0f)).weight(FontWeight::Bold).color(p.on_accent));
    hero.child(std::move(cta));

    hero.child(text(std::string{tr("支持扫码 · 链接 · 本地 YAML 配置", "Supports QR · Link · Local YAML")})
                   .size(px(11.0f)).color(p.muted));
    col.child(std::move(hero));

    // 2 slim hint rows
    auto make_hint = [&](std::string_view id, ui::UiIcon ic, Hsla ic_bg, Hsla ic_fg,
                         std::string_view title, std::string_view sub, std::function<void()> on_tap) {
        auto card = ui_widgets::card_box(p, 14.0f, 13.0f, 16.0f).id(id);
        card.flex_row().items_center().gap(px(12.0f));
        if (on_tap) {
            card.active([](StyleRefinement& s) { s.opacity(0.82f); })
                .on_click([cb = std::move(on_tap)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
        }
        auto badge = div().flex().items_center().justify_center()
                         .w(px(36.0f)).h(px(36.0f)).rounded(px(18.0f)).bg(ic_bg).flex_shrink_0();
        badge.child(ui::render_icon(ic, ic_fg, 16.0f));
        card.child(std::move(badge));
        auto txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.5f));
        txt.child(text(std::string{title}).size(px(13.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
        txt.child(text(std::string{sub}).size(px(11.5f)).color(p.text_secondary).ellipsis());
        card.child(std::move(txt));
        return into_any_element(std::move(card));
    };

    col.child(make_hint(
        "ov_hint_clipboard", ui::UiIcon::Link, p.accent_soft, p.accent,
        tr("剪贴板一键识别", "Quick Clipboard Import"),
        tr("复制订阅地址后打开即可快速导入", "Copy a subscription URL and tap here to import"),
        [&ctx]() {
            std::string clip;
            if (ctx.host.get_clipboard_text) clip = ctx.host.get_clipboard_text();
            ctx.router.open_sheet(ImportProfileSheet{std::move(clip), {}});
            if (ctx.request_render) ctx.request_render();
        }));
    col.child(make_hint(
        "ov_hint_vpn", ui::UiIcon::ShieldCheck, p.success_bg, p.success,
        tr("首次启动自动请求系统 VPN 授权", "Automatic System VPN Permission"),
        tr("所有配置仅保存在本机安全目录", "All profiles stay in your private local storage"),
        {}));

    return into_any_element(std::move(col));
}

AnyElement build_group_row(
    const ui::UiGroupItem& g,
    std::size_t idx,
    bool is_quota_dead,
    bool is_running,
    const ui::UiPalette& p,
    const MobileUiContext& ctx,
    std::function<void(std::string)> on_select_group,
    std::function<void(MainTab)> nav_tab) {
    float reveal_p = 1.0f;
    if (ctx.window && idx < 6u) {
        reveal_p = animate_presence(
            *ctx.window,
            ElementId::indexed("ov_grp_reveal", idx),
            ctx.router.tab_transition_key,
            std::chrono::milliseconds{180 + idx * 24u});
    }

    auto row = div().id("ov_group_card", ui_widgets::stable_id_hash(g.name))
                   .flex().flex_row().items_center().justify_between().gap(px(10.0f)).w_full()
                   .py(px(12.5f))
                   .paint_offset({px(0.0f), px(8.0f * (1.0f - reveal_p))})
                   .opacity(reveal_p)
                   .active([](StyleRefinement& s) { s.opacity(0.75f); })
                   .on_click([name = g.name, on_grp = std::move(on_select_group), nav = std::move(nav_tab)](
                                 const ClickEvent&, Window&, App&) {
                       if (on_grp) on_grp(name);
                       if (nav) nav(MainTab::Nodes);
                   });
    if (idx > 0) row.border_t_1().border_color(p.divider);

    const std::string grp_title = g.display_name.empty() ? g.name : g.display_name;
    auto left = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
    left.child(ui::render_icon(ui::resolve_group_icon(g.name, g.type), p.text_secondary, 16.0f));
    left.child(text(grp_title).size(px(14.0f)).weight(FontWeight::Bold).color(p.text).no_wrap());
    row.child(std::move(left));

    auto mid = div().flex().flex_row().items_center().gap(px(6.0f)).flex_1().min_w_0();
    if (!g.now_node.empty()) {
        if (!g.now_region_code.empty()) mid.child(make_flag(g.now_region_code, p, 18.0f, 13.0f));
        const std::string node_lbl = domain::normalize_china_display_name(g.now_node);
        mid.child(text(node_lbl).size(px(12.5f))
                      .color(is_quota_dead ? p.muted : p.text_secondary).ellipsis());
    } else if (g.is_auto && !is_running) {
        mid.child(text(std::string{tr("待连接", "Idle")})
                      .size(px(12.0f)).color(p.muted).ellipsis());
    } else {
        mid.child(text(std::to_string(g.nodes.size()) + " " + std::string{tr("节点")})
                      .size(px(12.0f)).color(p.text_secondary).ellipsis());
    }
    row.child(std::move(mid));

    auto right = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
    if (is_running && g.now_delay_ms != 0) {
        right.child(text(format_delay(g.now_delay_ms))
                        .size(px(12.5f)).weight(FontWeight::SemiBold)
                        .color(is_quota_dead ? p.muted : latency_color(g.now_delay_ms, p)).no_wrap());
    }
    right.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 14.5f));
    row.child(std::move(right));
    return into_any_element(std::move(row));
}

} // namespace

AnyElement render_overview_tab(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const bool is_quota_dead = vm.active_profile_health.is_quota_or_time_dead();
    const bool has_sub = !vm.profiles.empty() ||
                         (vm.has_profiles && !vm.active_profile_name.empty() && vm.active_profile_name != "-");
    const std::string active_sub_name =
        (!vm.active_profile_name.empty() && vm.active_profile_name != "-")
            ? vm.active_profile_name
            : (!vm.profiles.empty() ? vm.profiles.front().name : std::string{});
    const bool is_starting = !vm.core_running && vm.endpoint_status == ui::UiCheckStatus::Running;

    std::string_view st_lbl = tr("未配置");
    Hsla st_bg = p.subtle, st_fg = p.text_secondary, st_bd = p.card_border;
    bool st_dot = false;
    if (has_sub) {
        st_dot = true;
        if (is_quota_dead) {
            st_lbl = tr("不可用"); st_bg = p.danger_bg; st_fg = p.danger; st_bd = p.danger_border;
        } else if (vm.core_running) {
            st_lbl = tr("运行中"); st_bg = p.success_bg; st_fg = p.success; st_bd = p.success_border;
        } else if (is_starting) {
            st_lbl = tr("启动中", "Starting"); st_bg = p.warn_bg; st_fg = p.warn; st_bd = p.warning_border;
        } else {
            st_lbl = tr("待机"); st_bg = p.subtle; st_fg = p.text_secondary; st_bd = p.card_border;
        }
    }

    auto header = ui_widgets::tab_header(
        "cclash", p, ctx.safe_top,
        ui_widgets::status_badge(st_lbl, st_bg, st_fg, st_bd, st_dot),
        true);

    auto scroll = div().id("ov_scroll").flex().flex_col().flex_1().w_full().min_w_0().overflow_y_scroll()
                      .track_scroll(ctx.router.scroll_for(MobileRouter::route_key_for_tab(MainTab::Home)))
                      .show_scrollbar(false).px(px(16.0f)).pt(px(6.0f)).pb(px(18.0f));

    auto inner = div().flex().flex_col().w_full().gap(px(14.0f))
                     .paint_offset({px(0.0f), px(ctx.overscroll_y_dp)});

    if (!has_sub) {
        inner.child(build_empty_welcome_body(vm, ctx));
    } else {
        if (vm.active_profile_health.kind != domain::ProfileHealthKind::Healthy) {
            inner.child(build_health_banner(vm, cbs, ctx));
        }

        // Hero Connection Card (Artboards 01, 02, 03)
        auto hero = ui_widgets::card_box(p, 16.0f, 18.0f, 22.0f).id("ov_hero_card");
        hero.items_center().gap(px(12.0f));

        auto toggle_vpn = [running = vm.core_running, toggle = cbs.on_toggle_vpn_core,
                           start = cbs.on_start_core, stop = cbs.on_stop_core]() {
            if (toggle) toggle();
            else if (running && stop) stop();
            else if (!running && start) start();
        };
        hero.child(build_hero_power_button(vm.core_running, is_starting, p, ctx, toggle_vpn));

        // Status Headline (strictly locked 24dp height across Standby/Starting/Running)
        auto headline = div().flex().items_center().justify_center().w_full().h(px(24.0f)).flex_shrink_0();
        if (vm.core_running) {
            const std::string dur = ctx.connected_duration_text.empty() ? std::string{"00:00:00"} : ctx.connected_duration_text;
            headline.child(text(std::string{tr("已连接", "Connected")} + " · " + dur)
                               .size(px(17.0f)).weight(FontWeight::Bold).color(p.text).no_wrap());
        } else if (is_starting) {
            headline.child(text(std::string{tr("正在启动隧道...", "Starting tunnel...")})
                               .size(px(17.0f)).weight(FontWeight::Bold).color(p.accent).no_wrap());
        } else {
            headline.child(text(std::string{tr("点击启动", "Tap to Connect")})
                               .size(px(17.0f)).weight(FontWeight::Bold).color(p.text).no_wrap());
        }
        hero.child(std::move(headline));

        // Exit Node Pill (tap -> Nodes tab)
        const std::string raw_exit_name = !vm.exit_node_name.empty()
            ? vm.exit_node_name
            : (!vm.groups.empty() && !vm.groups.front().now_node.empty()
                   ? vm.groups.front().now_node
                   : std::string{tr("自动选择", "Auto Select")});
        const std::string exit_name = domain::normalize_china_display_name(raw_exit_name);
        const std::string exit_reg = !vm.exit_region_code.empty()
            ? vm.exit_region_code
            : (!vm.groups.empty() ? vm.groups.front().now_region_code : std::string{});
        const std::int32_t exit_ms = vm.exit_delay_ms != 0
            ? vm.exit_delay_ms
            : (!vm.groups.empty() ? vm.groups.front().now_delay_ms : 0);

        auto exit_pill = div().id("ov_exit_node_pill")
                             .flex().flex_row().items_center().justify_center().gap(px(8.0f))
                             .max_w(pct(96.0f)).h(px(32.0f)).flex_shrink_0().px(px(14.0f))
                             .rounded(px(999.0f)).bg(p.subtle)
                             .active([](StyleRefinement& s) { s.opacity(0.80f); })
                             .on_click([&ctx](const ClickEvent&, Window&, App&) {
                                 ctx.navigate_tab(MainTab::Nodes);
                             });
        if (!exit_reg.empty()) exit_pill.child(make_flag(exit_reg, p, 18.0f, 13.0f));
        exit_pill.child(text(exit_name).size(px(13.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
        if (is_starting) {
            exit_pill.child(text(std::string{tr("握手", "Handshake")})
                                .size(px(12.5f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap());
        } else {
            const std::string dtxt = (vm.core_running || exit_ms != 0)
                ? format_delay(exit_ms)
                : std::string{tr("待测速", "Untested")};
            const Hsla dcol = (exit_ms != 0 && !is_quota_dead) ? latency_color(exit_ms, p) : p.muted;
            exit_pill.child(text(dtxt).size(px(12.5f)).weight(FontWeight::SemiBold).color(dcol).no_wrap());
            exit_pill.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 13.0f));
        }
        hero.child(std::move(exit_pill));

        // Animated Proxy Mode Segmented Control (Track #5: Rule | Global | Direct)
        const std::array<std::string_view, 3> mode_labels{{
            tr("规则", "Rule"), tr("全局", "Global"), tr("直连", "Direct"),
        }};
        std::size_t active_mode_idx = 0;
        if (vm.proxy_mode == domain::ProxyMode::Global) active_mode_idx = 1;
        else if (vm.proxy_mode == domain::ProxyMode::Direct) active_mode_idx = 2;
        hero.child(ui_widgets::segmented_control(
            "ov_mode_seg", mode_labels, active_mode_idx, p, ctx,
            [cb = cbs.on_set_proxy_mode](std::size_t idx) {
                if (!cb) return;
                if (idx == 0) cb(domain::ProxyMode::Rule);
                else if (idx == 1) cb(domain::ProxyMode::Global);
                else cb(domain::ProxyMode::Direct);
            },
            40.0f, 20.0f, 13.0f));

        // Divider + Fixed-height Single-line Telemetry Footer (strictly 22dp across all states)
        hero.child(div().w_full().h(px(1.0f)).bg(p.divider));
        if (is_starting) {
            auto foot_starting = div().flex().flex_row().items_center().justify_center()
                                     .w_full().h(px(22.0f)).flex_shrink_0();
            foot_starting.child(text(std::string{tr("正在初始化 TUN 网卡与本地 DNS 映射",
                                                    "Initializing TUN interface and local DNS mapping")})
                                    .size(px(12.0f)).color(p.text_secondary).ellipsis());
            hero.child(std::move(foot_starting));
        } else {
            auto foot = div().flex().flex_row().items_center().justify_between()
                            .w_full().h(px(22.0f)).flex_shrink_0().gap(px(8.0f));
            auto rates = div().flex().flex_row().items_center().gap(px(14.0f)).min_w_0();
            const std::string dl_str = vm.core_running ? vm.download_speed : std::string{"0 B/s"};
            const std::string ul_str = vm.core_running ? vm.upload_speed : std::string{"0 B/s"};
            rates.child(text("↓ " + dl_str).size(px(13.0f)).weight(FontWeight::Bold)
                            .color((vm.core_running && !is_quota_dead) ? p.accent : p.muted).no_wrap());
            rates.child(text("↑ " + ul_str).size(px(12.5f)).weight(FontWeight::Medium)
                            .color((vm.core_running && !is_quota_dead) ? p.text_secondary : p.muted).no_wrap());
            foot.child(std::move(rates));

            auto conn_btn = div().id("ov_telemetry_conns")
                                .flex().flex_row().items_center().gap(px(4.0f)).flex_shrink_0()
                                .active([](StyleRefinement& s) { s.opacity(0.75f); })
                                .on_click([&ctx](const ClickEvent&, Window&, App&) {
                                    ctx.navigate_subpage(SubPage::Connections);
                                });
            conn_btn.child(text(std::to_string(vm.active_connections_count) + " " + std::string{tr("连接")})
                               .size(px(12.5f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap());
            conn_btn.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 13.5f));
            foot.child(std::move(conn_btn));
            hero.child(std::move(foot));
        }
        inner.child(std::move(hero));

        // Inline Danger Error Banner (Artboard 03 Phone 3)
        if (!vm.core_running && vm.endpoint_status == ui::UiCheckStatus::Error && !vm.last_kernel_error.empty()) {
            auto err = div().id("ov_kernel_err_banner")
                           .flex().flex_row().items_center().justify_between().gap(px(10.0f)).w_full()
                           .px(px(14.0f)).py(px(12.0f)).rounded(px(16.0f))
                           .bg(p.danger_bg).border_1().border_color(p.danger_border);
            auto err_l = div().flex().flex_row().items_center().gap(px(10.0f)).flex_1().min_w_0();
            err_l.child(ui::render_icon(ui::UiIcon::AlertCircle, p.danger, 18.0f));
            auto err_txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
            err_txt.child(text(std::string{tr("内核启动失败", "Core Start Failed")})
                              .size(px(13.0f)).weight(FontWeight::Bold).color(p.danger).ellipsis());
            err_txt.child(text(vm.last_kernel_error).size(px(11.5f)).color(p.text_secondary).ellipsis());
            err_l.child(std::move(err_txt));
            err.child(std::move(err_l));
            err.child(ui_widgets::pill_button(
                "ov_err_retry", 0, tr("重试", "Retry"), p.danger, white(), p.danger,
                toggle_vpn, std::nullopt, 32.0f));
            inner.child(std::move(err));
        }

        // Slim Active Subscription Card (Artboard 01/02)
        std::uint32_t sub_nodes = 0;
        for (const auto& pr : vm.profiles) {
            if (pr.active || pr.id == vm.active_profile_id || pr.name == active_sub_name) {
                sub_nodes = pr.node_count;
                break;
            }
        }
        if (sub_nodes == 0 && !vm.groups.empty()) {
            sub_nodes = static_cast<std::uint32_t>(vm.groups.front().nodes.size());
        }

        std::string sub_meta;
        if (!vm.active_profile_quota_text.empty()) {
            sub_meta = vm.active_profile_quota_text;
            if (sub_nodes > 0) sub_meta += " · " + std::to_string(sub_nodes) + " " + std::string{tr("节点")};
        } else if (sub_nodes > 0) {
            sub_meta = std::to_string(sub_nodes) + " " + std::string{tr("节点")};
        } else {
            sub_meta = std::string{tr("点击管理订阅配置", "Tap to manage profiles")};
        }

        const float qfrac = is_quota_dead ? 1.0f : std::clamp(vm.active_profile_quota_fraction, 0.0f, 1.0f);
        const bool q_warn = (vm.active_profile_health.kind == domain::ProfileHealthKind::Warning || qfrac >= 0.85f);

        auto sub_card = div().id("ov_profile_card").flex().flex_col().w_full()
                            .rounded(px(16.0f)).bg(p.card).border_1().border_color(p.card_border)
                            .overflow_hidden()
                            .active([&p](StyleRefinement& s) { s.bg(p.subtle); })
                            .on_click([&ctx](const ClickEvent&, Window&, App&) {
                                ctx.navigate_subpage(SubPage::Profiles);
                            });
        auto sub_row = div().flex().flex_row().items_center().justify_between().gap(px(10.0f))
                           .w_full().min_h(px(62.0f)).px(px(14.0f)).py(px(12.0f));
        auto sub_l = div().flex().flex_row().items_center().gap(px(12.0f)).flex_1().min_w_0();
        auto sub_ico = div().flex().items_center().justify_center()
                           .w(px(36.0f)).h(px(36.0f)).rounded(px(10.0f)).bg(p.accent_soft).flex_shrink_0();
        sub_ico.child(ui::render_icon(ui::UiIcon::Profiles, p.accent, 18.0f));
        sub_l.child(std::move(sub_ico));
        auto sub_txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
        sub_txt.child(text(active_sub_name).size(px(14.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
        sub_txt.child(text(sub_meta).size(px(12.0f)).color(p.text_secondary).ellipsis());
        sub_l.child(std::move(sub_txt));
        sub_row.child(std::move(sub_l));

        auto sub_r = div().flex().flex_row().items_center().gap(px(6.0f)).h(px(36.0f)).flex_shrink_0();
        if (!vm.core_running && !is_starting && !is_quota_dead) {
            sub_r.child(ui_widgets::status_badge(tr("已就绪", "Ready"), p.success_bg, p.success, p.success_border));
        }
        sub_r.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f));
        sub_row.child(std::move(sub_r));
        sub_card.child(std::move(sub_row));

        if (vm.active_profile_quota_fraction >= 0.0f) {
            auto bar = div().w_full().h(px(3.0f)).bg(is_quota_dead ? p.danger_bg : p.subtle);
            bar.child(div().h_full().w(pct(qfrac * 100.0f))
                          .bg(is_quota_dead ? p.danger : (q_warn ? p.warn : p.accent)));
            sub_card.child(std::move(bar));
        }
        inner.child(std::move(sub_card));

        // Primary Strategy Groups (Full-width breathable cards matching Artboard 01/02)
        if (!vm.groups.empty() || vm.core_running) {
            inner.child(ui_widgets::section_title(tr("策略组"), p));
        }
        if (vm.groups.empty() && vm.core_running) {
            auto act = ui_widgets::pill_button(
                "ov_empty_refresh", 0, tr("刷新"), p.accent, p.on_accent, p.accent,
                [cb = cbs.on_refresh_proxies]() { if (cb) cb(); }, ui::UiIcon::Refresh, 34.0f);
            inner.child(ui_widgets::empty_state_card(
                ui::UiIcon::Nodes,
                tr("正在加载策略组...", "Loading policy groups..."),
                tr("内核已运行，点击刷新获取策略组列表", "Core is running, tap Refresh to load groups"),
                p, std::move(act)));
        } else if (!vm.groups.empty()) {
            auto grp_card = ui_widgets::card_box(p, 14.0f, 2.0f, 16.0f);
            auto nav_tab = [&ctx](MainTab tab) { ctx.navigate_tab(tab); };
            for (std::size_t i = 0; i < vm.groups.size(); ++i) {
                grp_card.child(build_group_row(
                    vm.groups[i], i, is_quota_dead, vm.core_running, p, ctx,
                    cbs.on_select_group, nav_tab));
            }
            inner.child(std::move(grp_card));
        }
    }

    scroll.child(std::move(inner));

    auto page = div().flex().flex_col().size_full().overflow_hidden().bg(p.canvas);
    page.child(std::move(header));
    page.child(std::move(scroll));
    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
