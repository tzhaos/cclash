#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/ui/i18n.hpp"
#include "cclash/ui/workbench_vm.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

import cgui.kit;
import cclash.ui;

#include "ui_internal.hpp"

namespace cclash::ui {

namespace {

std::string_view tab_title(UiTab tab) noexcept {
    switch (tab) {
        case UiTab::Overview:    return tr("概览");
        case UiTab::Nodes:       return tr("节点");
        case UiTab::Profiles:    return tr("订阅");
        case UiTab::Rules:       return tr("规则", "Rules");
        case UiTab::Dns:         return tr("DNS", "DNS");
        case UiTab::Connections: return tr("连接", "Connections");
        case UiTab::Diagnostics: return tr("诊断");
        case UiTab::Logs:        return tr("日志");
        case UiTab::Sync:        return tr("同步");
        case UiTab::Settings:    return tr("设置");
    }
    return tr("概览");
}

cgui::AnyElement render_endpoint_popover(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::Theme& t,
    float ep_p) {
    using namespace cgui;
    auto close_fn = [&handles]() { handles.endpoint_popover_open = false; };
    auto row = [&](std::string_view id, CIcon ic, std::string_view lbl, std::function<void()> fn) {
        return div()
            .id(id)
            .flex()
            .flex_row()
            .items_center()
            .gap(px(8.0f))
            .h(px(30.0f))
            .px(px(10.0f))
            .rounded(px(6.0f))
            .cursor_pointer()
            .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
            .on_click([fn = std::move(fn), close_fn](const ClickEvent&, Window& w, App&) {
                close_fn();
                if (fn) fn();
                w.refresh();
            })
            .child(cicon(ic, p.sec, 14.0f))
            .child(text(lbl).size(px(12.0f)).color(p.text).no_wrap());
    };

    const std::string port_hdr = "127.0.0.1:" + std::to_string(vm.mixed_port);
    return into_any_element(
        div()
            .id("endpoint-popover")
            .absolute()
            .left(px(10.0f))
            .bottom(px(44.0f))
            .flex()
            .flex_col()
            .w(px(214.0f))
            .p(px(6.0f))
            .gap(px(2.0f))
            .rounded(px(10.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_b)
            .shadow(t.shadow_popover())
            .opacity(0.2f + 0.8f * ep_p)
            .paint_offset({px(0.0f), px((1.0f - ep_p) * 5.0f)})
            .occlude()
            .on_mouse_down_out([&handles](const MouseDownEvent&, Window& w, App&) {
                handles.endpoint_popover_open = false;
                w.refresh();
            })
            .child(div()
                       .px(px(10.0f))
                       .py(px(4.0f))
                       .child(text(port_hdr).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted)))
            .child(div().h(px(1.0f)).mx(px(6.0f)).my(px(2.0f)).bg(p.div))
            .child(row("ep-ps", CIcon::Copy, tr("复制 PowerShell 代理变量"), [cb = cbs.on_copy_proxy_env]() {
                if (cb) cb("powershell");
            }))
            .child(row("ep-bash", CIcon::Copy, tr("复制 Bash 代理变量"), [cb = cbs.on_copy_proxy_env]() {
                if (cb) cb("bash");
            }))
            .child(row("ep-cmd", CIcon::Copy, tr("复制 CMD 代理变量"), [cb = cbs.on_copy_proxy_env]() {
                if (cb) cb("cmd");
            }))
            .child(div().h(px(1.0f)).mx(px(6.0f)).my(px(2.0f)).bg(p.div))
            .child(row("ep-sys", CIcon::Direct,
                       vm.system_proxy ? tr("关闭系统代理") : tr("开启系统代理"),
                       [cur = vm.system_proxy, cb = cbs.on_toggle_system_proxy]() {
                           if (cb) cb(!cur);
                       })));
}

cgui::AnyElement render_context_menu(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    const UiPalette& p,
    const cgui::kit::Theme& t,
    cgui::Window& window,
    float ctx_p) {
    using namespace cgui;
    const auto& cm = vm.context_menu;
    if (cm.kind == UiContextMenuKind::None) return {};

    auto dismiss = [cb = cbs.on_close_context_menu]() {
        if (cb) cb();
    };

    auto mrow = [&](std::string_view id, CIcon ic, Hsla ic_col, std::string_view lbl,
                    bool danger, bool highlighted, std::function<void()> fn) {
        return div()
            .id(id)
            .flex()
            .flex_row()
            .items_center()
            .gap(px(10.0f))
            .h(px(30.0f))
            .px(px(10.0f))
            .rounded(px(6.0f))
            .bg(highlighted ? p.nav_active : transparent_black())
            .cursor_pointer()
            .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
            .on_click([fn = std::move(fn), dismiss](const ClickEvent&, Window&, App&) {
                dismiss();
                if (fn) fn();
            })
            .child(cicon(ic, ic_col, 14.0f))
            .child(text(lbl)
                       .size(px(12.0f))
                       .weight((highlighted || danger) ? FontWeight::Medium : FontWeight::Normal)
                       .color(danger ? p.danger : (highlighted ? p.text : p.sec))
                       .no_wrap());
    };

    const auto vp = window.viewport_size();
    const float max_x = std::max(12.0f, vp.width.value - 200.0f);
    const float max_y = std::max(40.0f, vp.height.value - 200.0f);
    auto menu = div()
                    .id("cclash-context-menu")
                    .absolute()
                    .left(px(std::clamp(cm.anchor_x, 12.0f, max_x)))
                    .top(px(std::clamp(cm.anchor_y, 40.0f, max_y)))
                    .flex()
                    .flex_col()
                    .w(px(174.0f))
                    .p(px(6.0f))
                    .gap(px(2.0f))
                    .rounded(px(10.0f))
                    .bg(p.card)
                    .border_1()
                    .border_color(p.card_b)
                    .shadow(t.shadow_sheet())
                    .opacity(0.2f + 0.8f * ctx_p)
                    .paint_offset({px(0.0f), px((1.0f - ctx_p) * 5.0f)})
                    .occlude()
                    .on_mouse_down_out([dismiss](const MouseDownEvent&, Window&, App&) { dismiss(); });

    if (cm.kind == UiContextMenuKind::Connection) {
        std::string domain_str = cm.target_label;
        if (const auto colon = domain_str.find(':'); colon != std::string::npos) {
            domain_str = domain_str.substr(0, colon);
        }
        menu.child(mrow("ctx-c-proxy", CIcon::Nodes, p.accent, tr("代理此域名"), false, true,
                        [domain_str, cb = cbs.on_quick_add_rule]() {
                            if (cb) cb("DOMAIN-SUFFIX", domain_str, "PROXY");
                        }));
        menu.child(mrow("ctx-c-direct", CIcon::Direct, p.ok, tr("直连此域名"), false, false,
                        [domain_str, cb = cbs.on_quick_add_rule]() {
                            if (cb) cb("DOMAIN-SUFFIX", domain_str, "DIRECT");
                        }));
        menu.child(mrow("ctx-c-block", CIcon::ShieldBlock, p.warn, tr("拦截此进程"), false, false,
                        [proc = cm.target_secondary, cb = cbs.on_quick_add_rule]() {
                            if (cb) cb("PROCESS-NAME", proc, "REJECT");
                        }));
        menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.div));
        menu.child(mrow("ctx-c-copy", CIcon::Copy, p.sec, tr("复制目标地址"), false, false,
                        [lbl = cm.target_label, cb = cbs.on_copy_text]() {
                            if (cb) cb(lbl);
                        }));
        menu.child(mrow("ctx-c-close", CIcon::Close, p.danger, tr("断开连接"), true, false,
                        [id = cm.target_id, cb = cbs.on_close_connection]() {
                            if (cb) cb(id);
                        }));
    } else if (cm.kind == UiContextMenuKind::Node) {
        menu.child(mrow("ctx-n-test", CIcon::Bolt, p.accent, tr("测速此节点"), false, true,
                        [id = cm.target_id, cb = cbs.on_test_single_node]() {
                            if (cb) cb(id);
                        }));
        menu.child(mrow("ctx-n-copy", CIcon::Copy, p.sec, tr("复制名称"), false, false,
                        [lbl = cm.target_label, cb = cbs.on_copy_text]() {
                            if (cb) cb(lbl);
                        }));
    } else if (cm.kind == UiContextMenuKind::Profile) {
        menu.child(mrow("ctx-p-edit", CIcon::Settings, p.sec, tr("编辑"), false, true,
                        [id = cm.target_id, nm = cm.target_label, url = cm.target_secondary, cb = cbs.on_open_modal]() {
                            if (cb) {
                                UiModalState ms;
                                ms.kind = UiModalKind::EditProfile;
                                ms.editing_id = id;
                                ms.primary_value = url;
                                ms.secondary_value = nm;
                                cb(std::move(ms));
                            }
                        }));
        menu.child(mrow("ctx-p-copy", CIcon::Copy, p.sec, tr("复制订阅链接"), false, false,
                        [url = cm.target_secondary, cb = cbs.on_copy_text]() {
                            if (cb) cb(url);
                        }));
        menu.child(mrow("ctx-p-up", CIcon::SortUp, p.sec, tr("上移"), false, false,
                        [id = cm.target_id, cb = cbs.on_reorder_profile]() {
                            if (cb) cb(id, -1);
                        }));
        menu.child(mrow("ctx-p-dn", CIcon::ChevronDown, p.sec, tr("下移"), false, false,
                        [id = cm.target_id, cb = cbs.on_reorder_profile]() {
                            if (cb) cb(id, +1);
                        }));
        menu.child(mrow("ctx-p-exp", CIcon::Folder, p.sec, tr("导出 YAML"), false, false,
                        [id = cm.target_id, cb = cbs.on_export_profile_yaml]() {
                            if (cb) cb(id);
                        }));
        menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.div));
        menu.child(mrow("ctx-p-del", CIcon::Close, p.danger, tr("删除"), true, false,
                        [id = cm.target_id, cb = cbs.on_delete_profile]() {
                            if (cb) cb(id);
                        }));
    } else if (cm.kind == UiContextMenuKind::Rule) {
        menu.child(mrow("ctx-r-edit", CIcon::Settings, p.sec, tr("编辑"), false, true,
                        [id = cm.target_id, pl = cm.target_label, cb = cbs.on_open_modal]() {
                            if (cb) {
                                UiModalState ms;
                                ms.kind = UiModalKind::EditRule;
                                ms.editing_id = id;
                                ms.primary_value = pl;
                                cb(std::move(ms));
                            }
                        }));
        menu.child(mrow("ctx-r-up", CIcon::SortUp, p.sec, tr("上移"), false, false,
                        [id = cm.target_id, cb = cbs.on_reorder_custom_rule]() {
                            if (cb) cb(id, -1);
                        }));
        menu.child(mrow("ctx-r-dn", CIcon::ChevronDown, p.sec, tr("下移"), false, false,
                        [id = cm.target_id, cb = cbs.on_reorder_custom_rule]() {
                            if (cb) cb(id, +1);
                        }));
        menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.div));
        menu.child(mrow("ctx-r-del", CIcon::Close, p.danger, tr("删除"), true, false,
                        [id = cm.target_id, cb = cbs.on_delete_custom_rule]() {
                            if (cb) cb(id);
                        }));
    } else if (cm.kind == UiContextMenuKind::RulePackPolicy) {
        menu.child(mrow("ctx-rp-auto", CIcon::Bolt, p.accent, tr("自动选择策略组"), false, cm.target_secondary.empty(),
                        [id = cm.target_id, cb = cbs.on_set_rule_pack_policy]() {
                            if (cb) cb(id, {});
                        }));
        if (!vm.groups.empty()) {
            menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.div));
        }
        for (std::size_t gi = 0; gi < vm.groups.size() && gi < 10; ++gi) {
            const auto& g = vm.groups[gi];
            const bool is_cur = (cm.target_secondary == g.name);
            const std::string_view disp = g.display_name.empty() ? std::string_view{g.name} : std::string_view{g.display_name};
            menu.child(mrow("ctx-rp-g-" + std::to_string(gi), CIcon::Nodes, is_cur ? p.accent : p.sec,
                            disp, false, is_cur,
                            [id = cm.target_id, gname = g.name, cb = cbs.on_set_rule_pack_policy]() {
                                if (cb) cb(id, gname);
                            }));
        }
    }

    return into_any_element(std::move(menu));
}

cgui::AnyElement render_workbench_impl(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    cgui::Window& window,
    cgui::App& app) {
    using namespace cgui;
    using namespace cgui::kit;

    init_handles_state(handles, app, vm, cbs);

    const Theme& t = cgui::kit::theme(app);
    const UiPalette p = make_palette(t);

    // Full-Window Windows 11 OOBE Initialization Canvas (CCL-22, CCL-16, CCL-17)
    if (vm.onboarding_active) {
        return render_onboarding_oobe(vm, cbs, handles, p, t, window, app);
    }

    // Strictly 2 Sidebar Modes: 172px Expanded vs 56px Icon-Only Rail (NEVER 0px!)
    const float target_sb_w = (vm.sidebar_mode == domain::SidebarMode::Rail) ? 56.0f : 172.0f;
    const float anim_sb_w = animate_float(window, "__cclash_sb_w", target_sb_w, std::chrono::milliseconds{180});
    const bool is_rail = (anim_sb_w < 96.0f);
    const float sb_label_opacity = std::clamp((anim_sb_w - 92.0f) / 68.0f, 0.0f, 1.0f);
    const auto rl = cgui::kit::measure_responsive_layout(window, anim_sb_w, 76.0f, 48.0f);

    auto make_nav_row = [&](UiTab tab, CIcon ic, std::string_view lbl) {
        const bool act = (vm.active_tab == tab);
        auto row = div()
                       .id(ElementId::indexed("sb-nav", static_cast<std::size_t>(tab)))
                       .relative()
                       .flex()
                       .flex_row()
                       .items_center()
                       .when(is_rail, [](auto& d) { d.justify_center(); })
                       .w_full()
                       .h(px(32.0f))
                       .px(px(is_rail ? 0.0f : 12.0f))
                       .gap(px(10.0f))
                       .rounded(px(8.0f))
                       .bg(act ? p.nav_active : transparent_black())
                       .cursor_pointer()
                       .when(!act, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                       .on_click([tab, cb = cbs.on_select_tab](const ClickEvent&, Window&, App&) {
                           if (cb) cb(tab);
                       })
                       .child(cicon(ic, act ? p.accent : p.muted, 16.0f));
        if (!is_rail) {
            row.child(div()
                          .flex()
                          .items_center()
                          .overflow_hidden()
                          .opacity(sb_label_opacity)
                          .child(text(lbl)
                                     .size(px(13.0f))
                                     .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                                     .color(act ? p.text : p.sec)
                                     .no_wrap()));
        }
        if (act) {
            row.child(div()
                          .absolute()
                          .left_0()
                          .top(px(8.0f))
                          .w(px(3.0f))
                          .h(px(16.0f))
                          .rounded(px(1.5f))
                          .bg(p.accent));
        }
        return row;
    };

    Hsla ep_dot = status_color(vm.endpoint_status, p);
    if (vm.active_profile_health.is_quota_or_time_dead() || vm.active_profile_health.is_url_dead()) {
        ep_dot = p.danger;
    } else if (vm.endpoint_status == UiCheckStatus::Ok) {
        if (!vm.core_running) ep_dot = p.muted;
        else if (vm.system_proxy && vm.tun_enabled) ep_dot = t.colors.status_purple;
        else if (vm.tun_enabled) ep_dot = p.accent;
        else if (vm.system_proxy) ep_dot = p.ok;
        else ep_dot = p.muted;
    }

    // 68px Top-Left Brand Zone
    auto brand_header =
        div()
            .flex()
            .flex_row()
            .items_center()
            .when(is_rail, [](auto& d) { d.justify_center(); })
            .w_full()
            .h(px(68.0f))
            .px(px(is_rail ? 0.0f : 10.0f))
            .gap(px(10.0f))
            .flex_shrink_0()
            .child(brand_badge(p.accent, p.on_accent, is_rail ? 32.0f : 36.0f))
            .when(!is_rail, [&](auto& d) {
                d.child(div()
                            .flex()
                            .flex_col()
                            .items_end()
                            .justify_center()
                            .gap(px(1.0f))
                            .overflow_hidden()
                            .opacity(sb_label_opacity)
                            .child(text("cclash")
                                       .size(px(16.5f))
                                       .weight(FontWeight::Bold)
                                       .color(p.text)
                                       .no_wrap())
                            .child(text(std::format("v{}", ops::CCLASH_VERSION))
                                       .size(px(11.0f))
                                       .color(p.muted)
                                       .no_wrap()));
            });

    // 9+1 Sidebar Nav Items (CCL-01 Exact Order)
    auto sidebar =
        div()
            .id("cclash-sidebar")
            .relative()
            .flex()
            .flex_col()
            .w(px(anim_sb_w))
            .h_full()
            .flex_shrink_0()
            .overflow_hidden()
            .bg(p.sidebar)
            .border_r_1()
            .border_color(p.div)
            .child(std::move(brand_header))
            .child(div()
                       .flex()
                       .flex_col()
                       .flex_1()
                       .w_full()
                       .px(px(10.0f))
                       .pt(px(2.0f))
                       .gap(px(3.0f))
                       .child(make_nav_row(UiTab::Overview, CIcon::Overview, tr("概览")))
                       .child(make_nav_row(UiTab::Nodes, CIcon::Nodes, tr("节点")))
                       .child(make_nav_row(UiTab::Profiles, CIcon::Profiles, tr("订阅")))
                       .child(div().h(px(1.0f)).mx(px(2.0f)).my(px(5.0f)).bg(p.div))
                       .child(make_nav_row(UiTab::Rules, CIcon::Rules, tr("规则", "Rules")))
                       .child(make_nav_row(UiTab::Dns, CIcon::Dns, tr("DNS", "DNS")))
                       .child(make_nav_row(UiTab::Connections, CIcon::Connections, tr("连接", "Connections")))
                       .child(div().h(px(1.0f)).mx(px(2.0f)).my(px(5.0f)).bg(p.div))
                       .child(make_nav_row(UiTab::Diagnostics, CIcon::Diagnostics, tr("诊断")))
                       .child(make_nav_row(UiTab::Logs, CIcon::Logs, tr("日志")))
                       .child(make_nav_row(UiTab::Sync, CIcon::Sync, tr("同步"))))
            .child(div()
                       .flex()
                       .flex_col()
                       .w_full()
                       .px(px(10.0f))
                       .pb(px(10.0f))
                       .gap(px(6.0f))
                       .child(div().h(px(1.0f)).mx(px(2.0f)).mb(px(2.0f)).bg(p.div))
                       .child(make_nav_row(UiTab::Settings, CIcon::Settings, tr("设置")))
                       .child(div()
                                  .id("sb-endpoint-pill")
                                  .flex()
                                  .flex_row()
                                  .items_center()
                                  .when(is_rail, [](auto& d) { d.justify_center(); })
                                  .w_full()
                                  .h(px(28.0f))
                                  .px(px(is_rail ? 0.0f : 12.0f))
                                  .gap(px(10.0f))
                                  .rounded(px(7.0f))
                                  .bg(p.subtle)
                                  .cursor_pointer()
                                  .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                  .on_click([&handles](const ClickEvent&, Window& w, App&) {
                                      handles.endpoint_popover_open = !handles.endpoint_popover_open;
                                      w.refresh();
                                  })
                                  .child(div()
                                             .flex()
                                             .items_center()
                                             .justify_center()
                                             .w(px(16.0f))
                                             .h(px(16.0f))
                                             .flex_shrink_0()
                                             .child(div()
                                                        .flex()
                                                        .items_center()
                                                        .justify_center()
                                                        .w(px(12.0f))
                                                        .h(px(12.0f))
                                                        .rounded_full()
                                                        .bg(ep_dot.with_alpha(0.22f))
                                                        .child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(ep_dot))))
                                  .when(!is_rail, [&](auto& d) {
                                      d.child(div()
                                                  .flex()
                                                  .items_center()
                                                  .overflow_hidden()
                                                  .opacity(sb_label_opacity)
                                                  .child(text(":" + std::to_string(vm.mixed_port))
                                                             .size(px(11.5f))
                                                             .weight(FontWeight::Medium)
                                                             .color(p.sec)
                                                             .no_wrap()));
                                  })));

    // 36px Top Titlebar: ONLY [←][→] on left, ONLY Moon/Sun + Win11 [- □ ×] on right
    auto nav_back_btn =
        div()
            .id("tb-nav-back")
            .flex()
            .items_center()
            .justify_center()
            .w(px(26.0f))
            .h(px(26.0f))
            .rounded(px(6.0f))
            .opacity(vm.can_go_back ? 1.0f : 0.35f)
            .when(vm.can_go_back, [hv = p.subtle, cb = cbs.on_nav_back](auto& d) {
                d.cursor_pointer()
                    .hover([hv](auto& s) { s.bg(hv); })
                    .on_click([cb](const ClickEvent&, Window&, App&) {
                        if (cb) cb();
                    });
            })
            .child(cicon(CIcon::NavBack, p.sec, 15.0f));

    auto nav_fwd_btn =
        div()
            .id("tb-nav-fwd")
            .flex()
            .items_center()
            .justify_center()
            .w(px(26.0f))
            .h(px(26.0f))
            .rounded(px(6.0f))
            .opacity(vm.can_go_forward ? 1.0f : 0.35f)
            .when(vm.can_go_forward, [hv = p.subtle, cb = cbs.on_nav_forward](auto& d) {
                d.cursor_pointer()
                    .hover([hv](auto& s) { s.bg(hv); })
                    .on_click([cb](const ClickEvent&, Window&, App&) {
                        if (cb) cb();
                    });
            })
            .child(cicon(CIcon::NavForward, p.sec, 15.0f));

    auto titlebar =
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
            .border_color(p.div)
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .pl(px(19.0f))
                       .gap(px(4.0f))
                       .child(std::move(nav_back_btn))
                       .child(std::move(nav_fwd_btn)))
            .child(div().flex_1().h_full())
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .h_full()
                       .child(div()
                                  .id("tb-theme-toggle")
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
                                  .child(cicon(p.is_dark ? CIcon::Sun : CIcon::Moon, p.sec, 16.0f)))
                       .child(div()
                                  .id("tb-win-min")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(46.0f))
                                  .h_full()
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([](const ClickEvent&, Window& w, App&) { w.minimize(); })
                                  .child(cicon(CIcon::WinMin, p.sec, 16.0f)))
                       .child(div()
                                  .id("tb-win-max")
                                  .flex()
                                  .items_center()
                                  .justify_center()
                                  .w(px(46.0f))
                                  .h_full()
                                  .cursor_pointer()
                                  .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                  .on_click([](const ClickEvent&, Window& w, App&) { w.toggle_maximize(); })
                                  .child(cicon(CIcon::WinMax, p.sec, 16.0f)))
                       .child(div()
                                  .id("tb-win-close")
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
                                  .child(cicon(CIcon::WinClose, p.sec, 16.0f))));

    // 40px Exclusive Main-Content Page Header
    auto page_header =
        div()
            .flex()
            .flex_row()
            .items_center()
            .w_full()
            .h(px(40.0f))
            .px(px(24.0f))
            .flex_shrink_0()
            .bg(p.canvas)
            .child(text(tab_title(vm.active_tab))
                       .size(px(18.5f))
                       .weight(FontWeight::Bold)
                       .color(p.text)
                       .no_wrap());

    AnyElement active_view;
    switch (vm.active_tab) {
        case UiTab::Overview:    active_view = render_overview_view(vm, cbs, handles, p, rl, window, app); break;
        case UiTab::Nodes:       active_view = render_nodes_view(vm, cbs, handles, p, rl, anim_sb_w, window, app); break;
        case UiTab::Profiles:    active_view = render_profiles_view(vm, cbs, handles, p, rl, window, app); break;
        case UiTab::Rules:       active_view = render_rules_view(vm, cbs, handles, p, rl, window, app); break;
        case UiTab::Dns:         active_view = render_dns_view(vm, cbs, handles, p, rl, window, app); break;
        case UiTab::Connections: active_view = render_connections_view(vm, cbs, handles, p, rl, window, app); break;
        case UiTab::Diagnostics: active_view = render_diagnostics_view(vm, cbs, handles, p, rl, window, app); break;
        case UiTab::Logs:        active_view = render_logs_view(vm, cbs, handles, p, rl, window, app); break;
        case UiTab::Sync:        active_view = render_sync_view(vm, cbs, handles, p, rl, window, app); break;
        case UiTab::Settings:    active_view = render_settings_view(vm, cbs, handles, p, rl, window, app); break;
    }

    const float tab_p = animate_presence(
        window,
        ElementId::from_string("__cclash_tab_presence"),
        static_cast<std::uint64_t>(vm.active_tab),
        std::chrono::milliseconds{135});

    const std::uint64_t toast_key = (vm.toast.visible && !vm.toast.message.empty())
                                        ? (ElementId::from_string(vm.toast.message).hash | 1ull)
                                        : 0ull;
    const float toast_p = animate_presence(
        window,
        ElementId::from_string("__cclash_toast_presence"),
        toast_key,
        std::chrono::milliseconds{135});

    const float ep_p = animate_presence(
        window,
        ElementId::from_string("__cclash_ep_presence"),
        handles.endpoint_popover_open ? 1ull : 0ull,
        std::chrono::milliseconds{135});

    const std::uint64_t ctx_key =
        (vm.context_menu.kind == UiContextMenuKind::None)
            ? 0ull
            : (static_cast<std::uint64_t>(vm.context_menu.kind) |
               (ElementId::from_string(vm.context_menu.target_id).hash << 8));
    const float ctx_p = animate_presence(
        window,
        ElementId::from_string("__cclash_ctx_presence"),
        ctx_key,
        std::chrono::milliseconds{135});

    const std::uint64_t modal_key =
        (vm.modal.kind == UiModalKind::None)
            ? 0ull
            : (static_cast<std::uint64_t>(vm.modal.kind) |
               (ElementId::from_string(vm.modal.editing_id).hash << 8));
    const float modal_p = animate_presence(
        window,
        ElementId::from_string("__cclash_modal_presence"),
        modal_key,
        std::chrono::milliseconds{135});

    auto right_pane =
        div()
            .relative()
            .flex()
            .flex_col()
            .flex_1()
            .min_w(px(0.0f))
            .h_full()
            .child(std::move(titlebar))
            .child(std::move(page_header))
            .child(div()
                       .flex()
                       .flex_col()
                       .flex_1()
                       .min_h(px(0.0f))
                       .w_full()
                       .h_full()
                       .opacity(0.35f + 0.65f * tab_p)
                       .paint_offset({px(0.0f), px((1.0f - tab_p) * 5.0f)})
                       .child(std::move(active_view)));

    if (vm.toast.visible && !vm.toast.message.empty()) {
        right_pane.child(
            div()
                .absolute()
                .left_0()
                .right_0()
                .bottom(px(22.0f))
                .flex()
                .items_center()
                .justify_center()
                .child(div()
                           .id("cclash-toast-pill")
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(8.0f))
                           .h(px(36.0f))
                           .px(px(14.0f))
                           .rounded(px(18.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(vm.toast.is_error ? p.danger_b : p.card_b)
                           .shadow(t.shadow_sheet())
                           .opacity(0.2f + 0.8f * toast_p)
                           .paint_offset({px(0.0f), px((1.0f - toast_p) * 5.0f)})
                           .cursor_pointer()
                           .on_click([cb = cbs.on_dismiss_toast](const ClickEvent&, Window&, App&) {
                               if (cb) cb();
                           })
                           .child(cicon(vm.toast.is_error ? CIcon::AlertCircle : CIcon::CheckCircle,
                                        vm.toast.is_error ? p.danger : p.ok, 16.0f))
                           .child(text(vm.toast.message).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap())));
    }

    // Proximity-Only Sidebar Edge Toggle (16x32 pill at left = anim_sb_w - 8, top = 326)
    const bool near_edge = handles.sidebar_edge_hovered ||
                           (handles.pointer_x > 1.0f &&
                            std::abs(handles.pointer_x - anim_sb_w) <= 26.0f &&
                            handles.pointer_y >= 68.0f);
    const float edge_opacity = animate_float(
        window,
        "__cclash_sb_edge_op",
        near_edge ? 1.0f : 0.0f,
        std::chrono::milliseconds{130});

    auto root = div()
                    .relative()
                    .flex()
                    .flex_row()
                    .size_full()
                    .bg(p.canvas)
                    .text_color(p.text)
                    .on_mouse_move([&handles, anim_sb_w](const MouseMoveEvent& ev, Window& w, App&) {
                        const bool prev_near =
                            handles.sidebar_edge_hovered ||
                            (handles.pointer_x > 1.0f &&
                             std::abs(handles.pointer_x - anim_sb_w) <= 26.0f &&
                             handles.pointer_y >= 68.0f);
                        handles.pointer_x = ev.position.x.value;
                        handles.pointer_y = ev.position.y.value;
                        const bool next_near =
                            handles.sidebar_edge_hovered ||
                            (handles.pointer_x > 1.0f &&
                             std::abs(handles.pointer_x - anim_sb_w) <= 26.0f &&
                             handles.pointer_y >= 68.0f);
                        if (prev_near != next_near) {
                            w.refresh();
                        }
                    })
                    .child(std::move(sidebar))
                    .child(std::move(right_pane));

    if (edge_opacity > 0.01f) {
        root.child(
            div()
                .id("sb-edge-toggle")
                .absolute()
                .left(px(anim_sb_w - 8.0f))
                .top(px(326.0f))
                .flex()
                .items_center()
                .justify_center()
                .w(px(16.0f))
                .h(px(32.0f))
                .rounded(px(8.0f))
                .bg(p.card)
                .border_1()
                .border_color(p.accent_b)
                .shadow(t.shadow_popover())
                .opacity(edge_opacity)
                .cursor_pointer()
                .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                .on_hover([&handles](bool hovered, Window& w, App&) {
                    if (handles.sidebar_edge_hovered != hovered) {
                        handles.sidebar_edge_hovered = hovered;
                        w.refresh();
                    }
                })
                .on_click([cb = cbs.on_cycle_sidebar](const ClickEvent& ev, Window&, App&) {
                    ev.stop_propagation();
                    if (cb) cb();
                })
                .child(cicon(is_rail ? CIcon::ChevronRight : CIcon::ChevronLeft, p.accent, 12.0f)));
    }

    if (handles.endpoint_popover_open) {
        root.child(render_endpoint_popover(vm, cbs, handles, p, t, ep_p));
    }
    if (vm.context_menu.kind != UiContextMenuKind::None) {
        root.child(render_context_menu(vm, cbs, p, t, window, ctx_p));
    }
    if (vm.modal.kind != UiModalKind::None) {
        root.child(render_floating_panel(vm, cbs, handles, p, t, window, app, modal_p));
    } else {
        handles.last_modal_kind = UiModalKind::None;
        handles.last_modal_id.clear();
        handles.panel_pos_initialized = false;
        handles.panel_dragging = false;
    }

    return into_any_element(std::move(root));
}

} // namespace

extern "C++" cgui::AnyElement render_workbench(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    WorkbenchUiHandles& handles,
    cgui::Window& window,
    cgui::App& app) {
    if (!handles.state) {
        handles.state = std::make_shared<detail::HandlesState>();
    }
    return render_workbench_impl(vm, cbs, *handles.state, window, app);
}

extern "C++" void configure_window_chrome(
    cgui::Window& window,
    std::function<void()> on_cycle_sidebar,
    std::function<bool()> on_should_close,
    std::function<void()> on_nav_back,
    std::function<void()> on_nav_forward) {
    using namespace cgui;
    window.set_on_hit_test([&window](Point<Pixels> pt) -> HitTestArea {
        if (pt.y.value < 36.0f && !window.is_client_interactive_at(pt)) {
            return HitTestArea::Caption;
        }
        return HitTestArea::Client;
    });
    if (on_should_close) {
        window.set_on_should_close(std::move(on_should_close));
    }
    if (on_cycle_sidebar || on_nav_back || on_nav_forward) {
        window.set_on_key_down([fn_sb = std::move(on_cycle_sidebar),
                                fn_back = std::move(on_nav_back),
                                fn_fwd = std::move(on_nav_forward)](const KeyDownEvent& ev) {
            if (fn_sb && ev.modifiers.control && !ev.modifiers.alt && !ev.modifiers.shift &&
                (ev.key == "b" || ev.key == "B")) {
                fn_sb();
                return;
            }
            if (fn_back && ev.modifiers.alt && !ev.modifiers.control && !ev.modifiers.shift &&
                (ev.key == "Left" || ev.key == "ArrowLeft")) {
                fn_back();
                return;
            }
            if (fn_fwd && ev.modifiers.alt && !ev.modifiers.control && !ev.modifiers.shift &&
                (ev.key == "Right" || ev.key == "ArrowRight")) {
                fn_fwd();
                return;
            }
        });
    }
}

} // namespace cclash::ui
