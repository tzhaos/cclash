#include "cclash/domain/text.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/ui/workbench_state.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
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

std::string infer_dns_protocol(std::string_view raw) {
    const auto trimmed = domain::trim_sv(raw);
    if (trimmed.size() >= 8 && domain::iequals(trimmed.substr(0, 8), "https://")) return "DoH";
    if (trimmed.size() >= 6 && domain::iequals(trimmed.substr(0, 6), "tls://")) return "DoT";
    return "UDP";
}

std::string infer_dns_name(std::string_view raw) {
    std::string_view s = domain::trim_sv(raw);
    if (const auto pos = s.find("://"); pos != std::string_view::npos) {
        s = s.substr(pos + 3);
    }
    if (const auto slash = s.find('/'); slash != std::string_view::npos) {
        s = s.substr(0, slash);
    }
    if (!s.empty() && s.front() != '[') {
        if (const auto colon = s.find(':'); colon != std::string_view::npos) {
            s = s.substr(0, colon);
        }
    }
    return s.empty() ? std::string{"Custom DNS"} : std::string{s};
}

std::string concise_dns_address(std::string_view raw) {
    std::string_view s = domain::trim_sv(raw);
    if (s.size() >= 8 && domain::iequals(s.substr(0, 8), "https://")) {
        s = s.substr(8);
    } else if (s.size() >= 6 && domain::iequals(s.substr(0, 6), "tls://")) {
        s = s.substr(6);
    }
    if (s.size() >= 10 && domain::iequals(s.substr(s.size() - 10), "/dns-query")) {
        s = s.substr(0, s.size() - 10);
    }
    return std::string{s};
}

} // namespace

// ============================================================================
// Dedicated Smart DNS Page (CCL-19)
// ============================================================================

cgui::AnyElement render_dns_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    const auto& dns = vm.dns_page;

    const std::array<std::string_view, 2> enh_lbls{"Fake-IP", "Redir-Host"};
    const std::array<std::string_view, 3> strat_lbls{
        tr("智能", "Smart"),
        tr("最快", "Fastest"),
        tr("手动", "Manual"),
    };

    auto top_bar =
        div()
            .flex()
            .flex_row()
            .flex_wrap()
            .items_center()
            .justify_between()
            .w_full()
            .min_h(px(50.0f))
            .px(px(16.0f))
            .py(px(8.0f))
            .gap(px(12.0f))
            .flex_shrink_0()
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(14.0f))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(8.0f))
                                  .child(text(tr("接管", "Takeover")).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap())
                                  .child(cclash_toggle(window, "dns-sw-takeover", dns.takeover_enabled, p, p.accent,
                                                       cbs.on_dns_set_takeover)))
                       .child(div().w(px(1.0f)).h(px(16.0f)).bg(p.divider))
                       .child(cclash_segmented(
                           window, "dns-enh-seg", enh_lbls,
                           dns.enhanced_mode == domain::DnsEnhancedMode::RedirHost ? 1u : 0u,
                           p, 26.0f, 76.0f,
                           [cb = cbs.on_dns_set_enhanced_mode](std::size_t idx) {
                               if (cb) cb(idx == 1u ? domain::DnsEnhancedMode::RedirHost : domain::DnsEnhancedMode::FakeIp);
                           }))
                       .child(div().w(px(1.0f)).h(px(16.0f)).bg(p.divider))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(8.0f))
                                  .child(text(tr("遵循规则", "Respect Rules")).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap())
                                  .child(cclash_toggle(window, "dns-sw-respect", dns.respect_rules, p, p.accent,
                                                       cbs.on_dns_set_respect_rules))))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(10.0f))
                       .child(cclash_segmented(
                           window, "dns-strat-seg", strat_lbls, static_cast<std::size_t>(dns.strategy),
                           p, 26.0f, is_zh() ? 48.0f : 56.0f,
                           [cb = cbs.on_dns_set_strategy](std::size_t idx) {
                               if (cb) cb(static_cast<domain::DnsRoutingStrategy>(idx));
                           }))
                       .child(div()
                                  .id("dns-btn-probe")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .justify_center()
                                  .gap(px(5.0f))
                                  .h(px(28.0f))
                                  .px(px(12.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.accent)
                                  .cursor_pointer()
                                  .on_click([cb = cbs.on_dns_run_probe](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(dns.probing_all
                                             ? cclash_spinner("dns-spin-btn", 13.0f, 1.8f, p.on_accent)
                                             : into_any_element(render_icon(UiIcon::Bolt, p.on_accent, 13.5f)))
                                  .child(text(dns.probing_all ? tr("测速中", "Testing") : tr("测速", "Test"))
                                             .size(px(11.5f))
                                             .weight(FontWeight::SemiBold)
                                             .color(p.on_accent)
                                             .no_wrap())));

    const bool stack_pools = (rl.content_w < 680.0f);

    auto make_pool_card = [&](std::string_view card_id, std::string_view title, bool is_domestic,
                              const std::vector<UiDnsUpstreamRow>& rows,
                              Entity<InputState> input_ent) -> AnyElement {
        auto card = div()
                        .id(card_id)
                        .flex()
                        .flex_col()
                        .when(!stack_pools, [](auto& d) { d.flex_1().min_w(px(0.0f)); })
                        .when(stack_pools, [](auto& d) { d.w_full(); })
                        .rounded(px(12.0f))
                        .bg(p.card)
                        .border_1()
                        .border_color(p.card_border)
                        .overflow_hidden()
                        .child(div()
                                   .flex()
                                   .flex_row()
                                   .items_center()
                                   .justify_between()
                                   .w_full()
                                   .h(px(38.0f))
                                   .px(px(16.0f))
                                   .border_b_1()
                                   .border_color(p.divider)
                                   .child(text(title).size(px(13.0f)).weight(FontWeight::Bold).color(p.text).no_wrap()));

        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& r = rows[i];

            AnyElement status_el;
            if (r.probing) {
                status_el = into_any_element(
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
                        .child(cclash_spinner("dns-spin-" + r.id, 10.5f, 1.55f, p.accent))
                        .child(text(tr("测速中", "Testing"))
                                   .size(px(10.0f))
                                   .weight(FontWeight::SemiBold)
                                   .color(p.accent)
                                   .no_wrap()));
            } else if (r.polluted) {
                status_el = status_pill(tr("受污染", "Polluted"), p.danger_bg, p.danger, p.danger_border, p, false, 20.0f, 7.0f, 5.0f, 10.5f);
            } else if (r.delay_ms < 0) {
                status_el = status_pill(tr("超时", "Timeout"), p.danger_bg, p.danger, p.danger_border, p, false, 20.0f, 7.0f, 5.0f, 10.5f);
            } else if (r.delay_ms > 0) {
                status_el = into_any_element(
                    text(format_delay(r.delay_ms))
                        .size(px(11.0f))
                        .weight(FontWeight::SemiBold)
                        .color(latency_color(r.delay_ms, p))
                        .no_wrap());
            } else {
                status_el = into_any_element(
                    text("--").size(px(11.0f)).color(p.muted).no_wrap());
            }

            auto right_side = div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(6.0f))
                                  .flex_shrink_0()
                                  .child(std::move(status_el));

            if (!r.builtin) {
                right_side.child(
                    div()
                        .id(ElementId::from_string("dns-del-" + r.id))
                        .flex()
                        .items_center()
                        .justify_center()
                        .w(px(20.0f))
                        .h(px(20.0f))
                        .rounded(px(5.0f))
                        .cursor_pointer()
                        .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                        .on_click([id = r.id, cb = cbs.on_dns_remove_upstream](const ClickEvent& ev, Window&, App&) {
                            ev.stop_propagation();
                            if (cb) cb(id);
                        })
                        .child(render_icon(UiIcon::Close, p.muted, 11.5f)));
            }

            auto row_el =
                div()
                    .id(ElementId::from_string("dns-up-" + r.id))
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_between()
                    .w_full()
                    .h(px(48.0f))
                    .px(px(16.0f))
                    .gap(px(10.0f))
                    .cursor_pointer()
                    .hover([hv = p.subtle.with_alpha(0.45f)](auto& s) { s.bg(hv); })
                    .on_click([id = r.id, next = !r.enabled, cb = cbs.on_dns_toggle_upstream](
                                  const ClickEvent&, Window&, App&) {
                        if (cb) cb(id, next);
                    });
            if (i > 0) row_el.border_t_1().border_color(p.divider);

            row_el.child(div()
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
                                        .bg(animate_color(
                                            window, ElementId::from_string("__dns_chk_bg:" + r.id),
                                            r.enabled ? p.accent : p.card, std::chrono::milliseconds{145}))
                                        .border_1()
                                        .border_color(animate_color(
                                            window, ElementId::from_string("__dns_chk_bd:" + r.id),
                                            r.enabled ? p.accent : p.card_border, std::chrono::milliseconds{145}))
                                        .when(r.enabled, [&](auto& d) {
                                            d.child(render_icon(UiIcon::Check, p.on_accent, 11.0f));
                                        }))
                             .child(div()
                                        .flex()
                                        .flex_col()
                                        .justify_center()
                                        .gap(px(2.0f))
                                        .flex_1()
                                        .min_w(px(0.0f))
                                        .child(div()
                                                   .flex()
                                                   .flex_row()
                                                   .items_center()
                                                   .gap(px(6.0f))
                                                   .child(text(r.name)
                                                              .size(px(12.5f))
                                                              .weight(FontWeight::SemiBold)
                                                              .color(r.enabled ? p.text : p.text_secondary)
                                                              .no_wrap())
                                                   .child(status_pill(
                                                       r.protocol_tag,
                                                       r.enabled ? p.accent_soft : p.subtle,
                                                       r.enabled ? p.accent : p.text_secondary,
                                                       r.enabled ? p.accent_border : p.card_border,
                                                       p, true, 17.0f, 6.0f, 4.0f, 9.5f)))
                                        .child(text(concise_dns_address(r.address))
                                                   .size(px(11.0f))
                                                   .color(p.muted)
                                                   .ellipsis())))
                .child(std::move(right_side));
            card.child(std::move(row_el));
        }

        // Bottom Add Upstream Input + [添加]
        const std::string add_in_id = is_domestic ? "dns-add-dom-in" : "dns-add-ovs-in";
        const std::string add_btn_id = is_domestic ? "dns-add-dom-btn" : "dns-add-ovs-btn";
        card.child(
            div()
                .flex()
                .flex_row()
                .items_center()
                .w_full()
                .px(px(16.0f))
                .py(px(10.0f))
                .gap(px(8.0f))
                .border_t_1()
                .border_color(p.divider)
                .child(div()
                           .flex_1()
                           .min_w(px(0.0f))
                           .child(TextInput{add_in_id, input_ent}
                                      .placeholder(is_domestic ? std::string{"https://... · tls://... · IP"}
                                                               : std::string{"https://... · tls://..."})
                                      .small()
                                      .h(px(30.0f))))
                .child(div()
                           .id(add_btn_id)
                           .flex()
                           .items_center()
                           .justify_center()
                           .w(px(58.0f))
                           .h(px(30.0f))
                           .flex_shrink_0()
                           .rounded(px(7.0f))
                           .bg(p.accent_soft)
                           .border_1()
                           .border_color(p.accent_border)
                           .cursor_pointer()
                           .on_click([is_domestic, input_ent, cb = cbs.on_dns_add_upstream](
                                         const ClickEvent&, Window& w, App& a) {
                               if (!input_ent.valid()) return;
                               const std::string raw = std::string{domain::trim_sv(input_ent.read(a).value())};
                               if (raw.empty()) return;
                               const std::string proto = infer_dns_protocol(raw);
                               const std::string name = infer_dns_name(raw);
                               input_ent.update(a, [](InputState& s, Context<InputState>& cx) {
                                   s.set_value("");
                                   cx.notify();
                               });
                               if (cb) cb(is_domestic, name, raw, proto);
                               w.refresh();
                           })
                           .child(text(tr("添加")).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap())));

        return into_any_element(std::move(card));
    };

    auto pools_row =
        div()
            .flex()
            .when(!stack_pools, [](auto& d) { d.flex_row().items_start(); })
            .when(stack_pools, [](auto& d) { d.flex_col(); })
            .w_full()
            .gap(px(14.0f))
            .flex_shrink_0()
            .child(make_pool_card("dns-pool-dom", tr("国内上游", "Domestic Upstreams"), true, dns.domestic, handles.dns_dom_input))
            .child(make_pool_card("dns-pool-ovs", tr("海外上游", "Overseas Upstreams"), false, dns.overseas, handles.dns_ovs_input));

    // Bottom Card: Fake-IP 豁免
    auto filter_pills = div().flex().flex_row().flex_wrap().items_center().w_full().gap(px(8.0f));
    for (std::size_t i = 0; i < dns.fake_ip_filter.size(); ++i) {
        const auto& dom = dns.fake_ip_filter[i];
        filter_pills.child(
            div()
                .id(ElementId::indexed("dns-fip-pill", i))
                .flex()
                .flex_row()
                .items_center()
                .gap(px(6.0f))
                .h(px(26.0f))
                .pl(px(10.0f))
                .pr(px(6.0f))
                .rounded(px(6.0f))
                .bg(p.subtle)
                .border_1()
                .border_color(p.card_border)
                .child(text(dom).size(px(11.0f)).color(p.text).no_wrap())
                .child(div()
                           .id(ElementId::indexed("dns-fip-del", i))
                           .flex()
                           .items_center()
                           .justify_center()
                           .w(px(16.0f))
                           .h(px(16.0f))
                           .rounded(px(4.0f))
                           .cursor_pointer()
                           .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                           .on_click([dom, cb = cbs.on_dns_remove_fakeip_filter](const ClickEvent&, Window&, App&) {
                               if (cb) cb(dom);
                           })
                           .child(render_icon(UiIcon::Close, p.muted, 10.0f))));
    }

    auto fakeip_card =
        div()
            .flex()
            .flex_col()
            .w_full()
            .flex_shrink_0()
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .overflow_hidden()
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .w_full()
                       .h(px(38.0f))
                       .px(px(16.0f))
                       .border_b_1()
                       .border_color(p.divider)
                       .child(text(tr("Fake-IP 豁免", "Fake-IP Filter")).size(px(13.0f)).weight(FontWeight::Bold).color(p.text).no_wrap())
                       .child(div()
                                  .id("dns-fip-reset")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(58.0f))
                                  .h(px(24.0f))
                                  .rounded(px(6.0f))
                                  .bg(p.subtle)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .cursor_pointer()
                                  .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                  .on_click([cb = cbs.on_dns_reset_fakeip_filter](const ClickEvent&, Window&, App&) {
                                      if (cb) cb();
                                  })
                                  .child(text(tr("重置")).size(px(11.0f)).weight(FontWeight::Medium).color(p.text_secondary).no_wrap())))
            .child(div()
                       .flex()
                       .flex_col()
                       .w_full()
                       .px(px(16.0f))
                       .py(px(14.0f))
                       .gap(px(12.0f))
                       .child(std::move(filter_pills))
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .w_full()
                                  .gap(px(8.0f))
                                  .child(div()
                                             .flex_1()
                                             .min_w(px(0.0f))
                                             .child(TextInput{"dns-fip-in", handles.dns_fakeip_input}
                                                        .placeholder("+.example.internal")
                                                        .small()
                                                        .h(px(30.0f))))
                                  .child(div()
                                             .id("dns-fip-add")
                                             .flex()
                                             .items_center()
                                             .justify_center()
                                             .w(px(58.0f))
                                             .h(px(30.0f))
                                             .flex_shrink_0()
                                             .rounded(px(7.0f))
                                             .bg(p.accent_soft)
                                             .border_1()
                                             .border_color(p.accent_border)
                                             .cursor_pointer()
                                             .on_click([ent = handles.dns_fakeip_input, cb = cbs.on_dns_add_fakeip_filter](
                                                           const ClickEvent&, Window& w, App& a) {
                                                 if (!ent.valid()) return;
                                                 const std::string raw = std::string{domain::trim_sv(ent.read(a).value())};
                                                 if (raw.empty()) return;
                                                 ent.update(a, [](InputState& s, Context<InputState>& cx) {
                                                     s.set_value("");
                                                     cx.notify();
                                                 });
                                                 if (cb) cb(raw);
                                                 w.refresh();
                                             })
                                             .child(text(tr("添加")).size(px(11.5f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap()))));

    const std::string kernel_ver = vm.settings.kernel_version.empty() ? std::string("Mihomo v1.19.36") : vm.settings.kernel_version;
    const std::string footer_ver = std::format("cclash v{} · {}", engine::kAppVersion, kernel_ver);
    (void)app;
    return into_any_element(
        div()
            .id("view-dns")
            .flex()
            .flex_col()
            .size_full()
            .px(px(28.0f))
            .py(px(10.0f))
            .gap(px(14.0f))
            .bg(p.canvas)
            .overflow_y_scroll()
            .track_scroll(handles.dns_scroll)
            .child(std::move(top_bar))
            .child(std::move(pools_row))
            .child(std::move(fakeip_card))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(7.0f))
                       .pt(px(6.0f))
                       .pb(px(18.0f))
                       .child(render_icon(UiIcon::Logs, p.muted, 13.0f))
                       .child(text(footer_ver).size(px(12.0f)).color(p.muted).no_wrap())));
}

// ============================================================================
// Dedicated Sync & Snapshots Page (CCL-21 & CCL-25 — Pure 2 | 2 Workspace)
// ============================================================================

cgui::AnyElement render_sync_view(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::ResponsiveLayout& rl,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    sync_port_and_url_focus_commit(handles, cbs, window, app);
    (void)rl;
    (void)app;

    const auto& sp = vm.sync_page;
    const Hsla dot_col = animate_color(
        window, ElementId::from_string("__sync_dot_col"),
        sp.connected ? p.success : (sp.configured ? p.warn : p.muted),
        std::chrono::milliseconds{180});
    const std::string_view url_lbl =
        sp.url_display.empty() ? tr("未配置 · 点击连接", "Not set · Click to connect") : std::string_view{sp.url_display};

    auto icon_action_btn = [&](std::string_view id,
                               std::string_view tooltip_key,
                               std::string_view tooltip_lbl,
                               UiIcon ic,
                               int kind /* 0=subtle, 1=card_pull, 2=primary_accent */,
                               std::function<void()> fn) {
        const bool is_hov = (handles.sync_hovered_action == tooltip_key);
        const bool show_spin = sp.busy && (kind == 1 || kind == 2);
        const Hsla btn_bg = (kind == 2)
                                ? p.accent
                                : ((kind == 1) ? ((is_hov || show_spin) ? p.accent_soft : p.card) : p.subtle);
        const Hsla btn_bd = (kind == 1 && (is_hov || show_spin)) ? p.accent_border : p.card_border;
        const Hsla ic_col = (kind == 2) ? p.on_accent : ((kind == 1) ? p.accent : p.text_secondary);

        auto btn = div()
                       .id(id)
                       .flex()
                       .items_center()
                       .justify_center()
                       .w(px(30.0f))
                       .h(px(30.0f))
                       .flex_shrink_0()
                       .rounded(px(7.0f))
                       .bg(btn_bg)
                       .cursor_pointer()
                       .on_hover([&handles, key = std::string(tooltip_key)](bool hovered, Window& w, App&) {
                           if (hovered) {
                               if (handles.sync_hovered_action != key) {
                                   handles.sync_hovered_action = key;
                                   w.refresh();
                               }
                           } else if (handles.sync_hovered_action == key) {
                               handles.sync_hovered_action.clear();
                               w.refresh();
                           }
                       })
                       .on_click([fn = std::move(fn)](const ClickEvent&, Window&, App&) {
                           if (fn) fn();
                       })
                       .child(show_spin
                                  ? cclash_spinner("sync-spin-" + std::string(tooltip_key), 13.5f, 1.85f, ic_col)
                                  : into_any_element(render_icon(ic, ic_col, 15.0f)));
        if (kind == 0) {
            btn.border_1().border_color(btn_bd).hover([hv = p.nav_active](auto& s) { s.bg(hv); });
        } else if (kind == 1) {
            btn.border_1().border_color(btn_bd).hover([hv = p.accent_soft, bd = p.accent_border](auto& s) {
                s.bg(hv).border_color(bd);
            });
        }

        const float tip_op = animate_float(
            window, ElementId::from_string("__sync_tip:" + std::string(tooltip_key)),
            is_hov ? 1.0f : 0.0f, std::chrono::milliseconds{115});

        auto wrap = div()
                        .relative()
                        .w(px(30.0f))
                        .h(px(30.0f))
                        .flex_shrink_0()
                        .child(std::move(btn));
        if (tip_op > 0.02f) {
            auto tip_pill = div()
                                .flex()
                                .items_center()
                                .justify_center()
                                .h(px(24.0f))
                                .px(px(9.0f))
                                .rounded(px(6.0f))
                                .bg(p.is_dark ? p.card : hex(0x181A1F))
                                .when(p.is_dark, [&](auto& d) { d.border_1().border_color(p.card_border); })
                                .opacity(tip_op)
                                .paint_offset({px(0.0f), px((1.0f - tip_op) * 4.0f)})
                                .child(text(tooltip_lbl)
                                           .size(px(11.0f))
                                           .weight(FontWeight::Medium)
                                           .color(p.is_dark ? p.text : hex(0xFFFFFF))
                                           .no_wrap());
            wrap.child(div()
                           .absolute()
                           .top(px(35.0f))
                           .left(px(-28.0f))
                           .w(px(86.0f))
                           .flex()
                           .items_center()
                           .justify_center()
                           .child(std::move(tip_pill)));
        }
        return wrap;
    };

    // 1) Top Card (56px): WebDAV Status + Clickable Endpoint Pill + Pure 2 | 2 Action Icons
    auto top_card =
        div()
            .relative()
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(56.0f))
            .px(px(16.0f))
            .gap(px(12.0f))
            .flex_shrink_0()
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(10.0f))
                       .flex_1()
                       .min_w(px(0.0f))
                       .child(div().w(px(8.0f)).h(px(8.0f)).flex_shrink_0().rounded_full().bg(dot_col))
                       .child(text(tr("WebDAV", "WebDAV"))
                                  .size(px(13.5f))
                                  .weight(FontWeight::Bold)
                                  .color(p.text)
                                  .no_wrap())
                       .child(div()
                                  .id("sync-endpoint-pill")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .h(px(28.0f))
                                  .px(px(10.0f))
                                  .gap(px(8.0f))
                                  .max_w(px(420.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.subtle)
                                  .border_1()
                                  .border_color(p.card_border)
                                  .cursor_pointer()
                                  .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                  .on_click([url = vm.settings.webdav_url, user = vm.settings.webdav_username,
                                             cb = cbs.on_open_modal](const ClickEvent&, Window&, App&) {
                                      if (cb) {
                                          UiModalState ms;
                                          ms.kind = UiModalKind::EditWebDav;
                                          ms.primary_value = url;
                                          ms.secondary_value = user;
                                          cb(std::move(ms));
                                      }
                                  })
                                  .child(text(url_lbl)
                                             .size(px(11.5f))
                                             .color(sp.url_display.empty() ? p.text_secondary : p.text)
                                             .ellipsis())
                                  .child(render_icon(UiIcon::EditPen, p.text_secondary, 12.5f))))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(6.0f))
                       .flex_shrink_0()
                       .child(icon_action_btn("sync-btn-exp", "exp", tr("导出"), UiIcon::ExportBox, 0, cbs.on_export_backup))
                       .child(icon_action_btn("sync-btn-res", "res", tr("恢复"), UiIcon::ImportFolder, 0, cbs.on_restore_backup))
                       .child(div().w(px(1.0f)).h(px(16.0f)).mx(px(4.0f)).bg(p.divider))
                       .child(icon_action_btn("sync-btn-pull", "pull", tr("拉取"), UiIcon::CloudPull, 1, cbs.on_webdav_pull))
                       .child(icon_action_btn("sync-btn-push", "push", tr("上传"), UiIcon::CloudPush, 2, cbs.on_webdav_push)));

    // 2) Sync Policy Card (cleanly grouped inside Settings -> 同步)
    auto make_scope_chip = [&](std::string_view key, std::string_view lbl, bool on) {
        return div()
            .id("sync-scope-" + std::string(key))
            .flex()
            .flex_row()
            .items_center()
            .gap(px(4.0f))
            .h(px(24.0f))
            .px(px(8.5f))
            .rounded(px(6.0f))
            .bg(on ? p.accent_soft : p.subtle)
            .border_1()
            .border_color(on ? p.accent_border : p.card_border)
            .cursor_pointer()
            .on_click([k = std::string(key), next = !on, cb = cbs.on_sync_toggle_scope](
                          const ClickEvent&, Window&, App&) {
                if (cb) cb(k, next);
            })
            .child(render_icon(on ? UiIcon::Check : UiIcon::Plus, on ? p.accent : p.muted, 10.5f))
            .child(text(lbl)
                       .size(px(11.0f))
                       .weight(on ? FontWeight::SemiBold : FontWeight::Normal)
                       .color(on ? p.accent : p.text_secondary)
                       .no_wrap());
    };

    auto policy_card =
        div()
            .flex()
            .flex_col()
            .w_full()
            .flex_shrink_0()
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .w_full()
                       .h(px(44.0f))
                       .px(px(16.0f))
                       .child(text(tr("同步内容", "Sync Scope")).size(px(12.5f)).color(p.text).no_wrap())
                       .child(div()
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .gap(px(6.0f))
                                  .child(make_scope_chip("profiles", tr("订阅", "Profiles"), sp.sync_profiles))
                                  .child(make_scope_chip("rules", tr("规则", "Rules"), sp.sync_rules))
                                  .child(make_scope_chip("dns", "DNS", sp.sync_dns))
                                  .child(make_scope_chip("local", tr("本机设置", "Local"), sp.sync_local_settings))))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .w_full()
                       .h(px(44.0f))
                       .px(px(16.0f))
                       .border_t_1()
                       .border_color(p.divider)
                       .child(text(tr("变更同步", "Sync on Change")).size(px(12.5f)).color(p.text).no_wrap())
                       .child(cclash_toggle(window, "sync-sw-onchange", sp.sync_on_change, p, p.accent,
                                            cbs.on_sync_set_on_change)))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .w_full()
                       .h(px(44.0f))
                       .px(px(16.0f))
                       .border_t_1()
                       .border_color(p.divider)
                       .child(text(tr("定时同步", "Scheduled Sync")).size(px(12.5f)).color(p.text).no_wrap())
                       .child(hourly_schedule_control(
                           window, app, "sync-sched", handles.sync_hours,
                           sp.sync_interval_hours, sp.scheduled_sync, p,
                           cbs.on_sync_set_interval_hours, cbs.on_sync_set_scheduled,
                           &handles.last_synced_sync_hours)));

    // 3) Snapshots Section
    auto col = div()
                   .flex()
                   .flex_col()
                   .w_full()
                   .gap(px(12.0f))
                   .pb(px(28.0f))
                   .child(std::move(top_card))
                   .child(std::move(policy_card))
                   .child(div()
                              .pt(px(6.0f))
                              .child(text(tr("快照记录", "Snapshots"))
                                         .size(px(13.5f))
                                         .weight(FontWeight::Bold)
                                         .color(p.text)
                                         .no_wrap()));

    if (sp.snapshots.empty()) {
        col.child(
            div()
                .flex()
                .flex_col()
                .items_center()
                .justify_center()
                .w_full()
                .h(px(140.0f))
                .gap(px(12.0f))
                .rounded(px(12.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.card_border)
                .child(text(tr("暂无同步快照", "No sync snapshots yet")).size(px(12.5f)).color(p.muted))
                .child(div()
                           .id("sync-open-dir")
                           .flex()
                           .items_center()
                           .justify_center()
                           .h(px(30.0f))
                           .px(px(12.0f))
                           .rounded(px(7.0f))
                           .bg(p.subtle)
                           .border_1()
                           .border_color(p.card_border)
                           .cursor_pointer()
                           .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                           .on_click([cb = cbs.on_open_config_dir](const ClickEvent&, Window&, App&) {
                               if (cb) cb();
                           })
                           .child(text(tr("打开数据目录", "Open Data Folder"))
                                      .size(px(12.0f))
                                      .weight(FontWeight::Medium)
                                      .color(p.text)
                                      .no_wrap())));
    } else {
        for (std::size_t i = 0; i < sp.snapshots.size(); ++i) {
            const auto& snap = sp.snapshots[i];
            auto title_row =
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(8.0f))
                    .child(text(snap.title)
                               .size(px(13.0f))
                               .weight(FontWeight::SemiBold)
                               .color(p.text)
                               .ellipsis())
                    .child(status_pill(
                        snap.is_cloud ? tr("云端", "Cloud") : tr("本地", "Local"),
                        snap.is_cloud ? p.accent_soft : p.subtle,
                        snap.is_cloud ? p.accent : p.text_secondary,
                        snap.is_cloud ? p.accent_border : p.card_border,
                        p, false, 20.0f, 7.0f, 5.0f, 10.5f));
            if (snap.is_latest) {
                title_row.child(status_pill(tr("最新", "Latest"), p.success_bg, p.success, p.success_border, p, false, 20.0f, 7.0f, 5.0f, 10.5f));
            }

            auto meta_row =
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(6.0f))
                    .child(text(snap.summary).size(px(11.5f)).color(p.muted).ellipsis())
                    .child(text("·").size(px(11.5f)).color(p.muted).no_wrap())
                    .child(text(snap.time_text).size(px(11.5f)).color(p.muted).no_wrap());

            auto snap_actions =
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(6.0f))
                    .flex_shrink_0();
            if (snap.is_latest) {
                snap_actions.child(
                    div()
                        .id(ElementId::indexed("sync-snap-exp", i))
                        .flex()
                        .items_center()
                        .justify_center()
                        .w(px(28.0f))
                        .h(px(28.0f))
                        .rounded(px(7.0f))
                        .bg(p.subtle)
                        .border_1()
                        .border_color(p.card_border)
                        .cursor_pointer()
                        .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                        .on_click([id = snap.id, cb = cbs.on_sync_export_snapshot](
                                      const ClickEvent&, Window&, App&) {
                            if (cb) cb(id);
                        })
                        .child(render_icon(UiIcon::ExportBox, p.text_secondary, 14.0f)));
            } else {
                snap_actions.child(
                    div()
                        .id(ElementId::indexed("sync-snap-res", i))
                        .flex()
                        .items_center()
                        .justify_center()
                        .w(px(28.0f))
                        .h(px(28.0f))
                        .rounded(px(7.0f))
                        .bg(p.subtle)
                        .border_1()
                        .border_color(p.card_border)
                        .cursor_pointer()
                        .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                        .on_click([id = snap.id, cb = cbs.on_sync_restore_snapshot](
                                      const ClickEvent&, Window&, App&) {
                            if (cb) cb(id);
                        })
                        .child(render_icon(UiIcon::RestoreHistory, p.text_secondary, 14.0f)));
            }
            snap_actions.child(
                div()
                    .id(ElementId::indexed("sync-snap-del", i))
                    .flex()
                    .items_center()
                    .justify_center()
                    .w(px(28.0f))
                    .h(px(28.0f))
                    .rounded(px(7.0f))
                    .bg(p.subtle)
                    .border_1()
                    .border_color(p.card_border)
                    .cursor_pointer()
                    .hover([hv = p.danger_bg](auto& s) { s.bg(hv); })
                    .on_click([id = snap.id, cb = cbs.on_sync_delete_snapshot](
                                  const ClickEvent&, Window&, App&) {
                        if (cb) cb(id);
                    })
                    .child(render_icon(UiIcon::Close, p.text_secondary, 13.0f)));

            auto snap_card =
                div()
                    .id(ElementId::indexed("sync-snap", i))
                    .relative()
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_between()
                    .w_full()
                    .h(px(60.0f))
                    .px(px(16.0f))
                    .gap(px(12.0f))
                    .flex_shrink_0()
                    .rounded(px(12.0f))
                    .bg(p.card)
                    .border_1()
                    .border_color(snap.is_latest ? p.accent : p.card_border)
                    .when(snap.is_latest, [&](auto& d) {
                        d.child(div()
                                    .absolute()
                                    .left_0()
                                    .top(px(11.0f))
                                    .bottom(px(11.0f))
                                    .w(px(3.0f))
                                    .rounded(px(1.5f))
                                    .bg(p.accent));
                    })
                    .child(div()
                               .flex()
                               .flex_col()
                               .justify_center()
                               .gap(px(4.0f))
                               .flex_1()
                               .min_w(px(0.0f))
                               .child(std::move(title_row))
                               .child(std::move(meta_row)))
                    .child(std::move(snap_actions));
            col.child(std::move(snap_card));
        }
    }

    const std::string kernel_ver = vm.settings.kernel_version.empty() ? std::string("Mihomo v1.19.36") : vm.settings.kernel_version;
    const std::string footer_ver = std::format("cclash v{} · {}", engine::kAppVersion, kernel_ver);
    col.child(
        div()
            .flex()
            .flex_row()
            .items_center()
            .gap(px(7.0f))
            .pt(px(6.0f))
            .child(render_icon(UiIcon::Logs, p.muted, 13.0f))
            .child(text(footer_ver).size(px(12.0f)).color(p.muted).no_wrap()));

    return into_any_element(
        div()
            .id("view-sync")
            .flex()
            .flex_col()
            .size_full()
            .px(px(28.0f))
            .py(px(10.0f))
            .bg(p.canvas)
            .overflow_y_scroll()
            .track_scroll(handles.sync_scroll)
            .child(std::move(col)));
}

} // namespace cclash::ui
