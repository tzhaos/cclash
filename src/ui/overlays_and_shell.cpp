#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/ui/workbench_state.hpp"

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
#include <variant>

import cgui.kit;
import cclash.ui.common;
import cclash.ui;

#include "ui_internal.hpp"

namespace cclash::ui {

using cclash::i18n::is_zh;
using cclash::i18n::tr;

namespace {

std::string_view tab_title(UiTab tab) noexcept {
    switch (tab) {
        case UiTab::Overview:    return tr("概览", "Overview");
        case UiTab::Nodes:       return tr("节点", "Nodes");
        case UiTab::Profiles:    return tr("订阅", "Profiles");
        case UiTab::Rules:       return tr("规则", "Rules");
        case UiTab::Connections: return tr("连接", "Connections");
        case UiTab::Stats:       return tr("统计", "Stats");
        case UiTab::Diagnostics: return tr("诊断", "Diagnostics");
        case UiTab::Logs:        return tr("日志", "Logs");
        case UiTab::Dns:
        case UiTab::Sync:
        case UiTab::Settings:    return tr("设置", "Settings");
    }
    return tr("概览", "Overview");
}

bool is_settings_family_tab(UiTab tab) noexcept {
    return tab == UiTab::Settings || tab == UiTab::Dns || tab == UiTab::Sync;
}

bool fuzzy_match_ci(std::string_view text, std::string_view query) noexcept {
    if (query.empty()) return true;
    if (domain::icontains(text, query)) return true;
    std::size_t qi = 0;
    for (std::size_t ti = 0; ti < text.size() && qi < query.size(); ++ti) {
        if (domain::to_lower_char(text[ti]) == domain::to_lower_char(query[qi])) {
            ++qi;
        }
    }
    return qi == query.size();
}

cgui::AnyElement render_command_palette(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::Theme& t,
    cgui::Window& window,
    cgui::App& app,
    float pal_p) {
    using namespace cgui;
    using namespace cgui::kit;

    const std::string query =
        handles.command_palette_input.valid()
            ? domain::trim_copy(handles.command_palette_input.read(app).value())
            : std::string{};

    auto close_palette = [&handles, &app](Window& w) {
        handles.command_palette_open = false;
        if (handles.command_palette_input.valid()) {
            handles.command_palette_input.update(app, [](InputState& s, Context<InputState>& cx) {
                s.set_value("");
                cx.notify();
            });
        }
        w.refresh();
    };

    struct PaletteEntry {
        std::string id;
        std::string label;
        std::string search_text;
        std::string region_code;
        std::int32_t delay_ms = 0;
        UiIcon icon = UiIcon::Command;
        bool is_node = false;
        std::function<void()> action;
    };

    std::vector<PaletteEntry> entries;

    // 1. Active group nodes (China-prefixed display names + vector flags)
    const UiGroupItem* active_grp = nullptr;
    for (const auto& g : vm.groups) {
        if (g.name == vm.selected_group && g.name != "固定地区") {
            active_grp = &g;
            break;
        }
    }
    if (!active_grp) {
        for (const auto& g : vm.groups) {
            if (g.name != "固定地区") {
                active_grp = &g;
                break;
            }
        }
    }
    if (active_grp) {
        std::size_t added_nodes = 0;
        const std::size_t max_nodes = query.empty() ? 2u : 6u;
        for (const auto& n : active_grp->nodes) {
            const std::string raw_disp = n.display_name.empty() ? n.name : n.display_name;
            const std::string disp = domain::normalize_china_display_name(raw_disp);
            const std::string reg_disp = std::string(domain::region_display_name(n.region_code, is_zh()));
            const std::string hay = disp + " " + n.name + " " + n.region_code + " " + reg_disp;
            if (!fuzzy_match_ci(hay, query)) continue;
            entries.push_back(PaletteEntry{
                "cp-node-" + n.name,
                disp,
                hay,
                n.region_code,
                n.delay_ms,
                UiIcon::Nodes,
                true,
                [gname = active_grp->name, nname = n.name, cb = cbs.on_select_node]() {
                    if (cb) cb(gname, nname);
                },
            });
            if (++added_nodes >= max_nodes) break;
        }
    }

    // 2. Proxy modes & Quick actions & Pages
    auto add_action = [&](std::string id, std::string_view lbl, std::string kw, UiIcon ic, std::function<void()> fn) {
        const std::string hay = std::string(lbl) + " " + kw;
        if (fuzzy_match_ci(hay, query)) {
            entries.push_back(PaletteEntry{std::move(id), std::string(lbl), hay, {}, 0, ic, false, std::move(fn)});
        }
    };

    add_action("cp-mode-global", tr("切换全局模式", "Switch to Global Mode"), "global mode 全局 模式", UiIcon::Nodes,
               [cb = cbs.on_set_proxy_mode]() { if (cb) cb(domain::ProxyMode::Global); });
    add_action("cp-copy-env", tr("复制终端代理", "Copy Terminal Proxy"), "proxy env terminal powershell bash 复制 终端 代理", UiIcon::Logs,
               [cb = cbs.on_copy_proxy_env]() { if (cb) cb("powershell"); });
    add_action("cp-page-dns", tr("打开 DNS 设置", "Open DNS Settings"), "dns settings 设置", UiIcon::Dns,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Dns); });
    add_action("cp-test-all", tr("测速", "Run Speedtest"), "speedtest latency ping 测速 延迟", UiIcon::Bolt,
               [cb = cbs.on_test_all_groups]() { if (cb) cb(); });
    add_action("cp-upd-subs", tr("更新全部订阅", "Update All Subscriptions"), "update refresh profiles 订阅 更新", UiIcon::Refresh,
               [cb = cbs.on_update_all_profiles]() { if (cb) cb(); });
    add_action("cp-send-phone", tr("传到手机", "Send to Phone"), "qr phone lan transfer 手机 二维码 同步", UiIcon::PhoneTransfer,
               [cb = cbs.on_start_lan_qr_transfer]() { if (cb) cb(); });
    add_action("cp-mode-rule", tr("切换规则模式", "Switch to Rule Mode"), "rule mode 规则 模式", UiIcon::Rules,
               [cb = cbs.on_set_proxy_mode]() { if (cb) cb(domain::ProxyMode::Rule); });
    add_action("cp-mode-direct", tr("切换直连模式", "Switch to Direct Mode"), "direct mode 直连 模式", UiIcon::Direct,
               [cb = cbs.on_set_proxy_mode]() { if (cb) cb(domain::ProxyMode::Direct); });
    add_action("cp-page-overview", tr("打开概览", "Open Overview"), "overview 概览", UiIcon::Overview,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Overview); });
    add_action("cp-page-nodes", tr("打开节点", "Open Nodes"), "nodes 节点", UiIcon::Nodes,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Nodes); });
    add_action("cp-page-profiles", tr("打开订阅", "Open Profiles"), "profiles subscriptions 订阅", UiIcon::Profiles,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Profiles); });
    add_action("cp-page-rules", tr("打开规则", "Open Rules"), "rules 规则", UiIcon::Rules,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Rules); });
    add_action("cp-page-connections", tr("打开连接", "Open Connections"), "connections 连接", UiIcon::Connections,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Connections); });
    add_action("cp-page-stats", tr("打开统计", "Open Stats"), "stats traffic 统计 流量", UiIcon::Stats,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Stats); });
    add_action("cp-page-diagnostics", tr("打开诊断", "Open Diagnostics"), "diagnostics probe 诊断 测速", UiIcon::Diagnostics,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Diagnostics); });
    add_action("cp-page-logs", tr("打开日志", "Open Logs"), "logs 日志", UiIcon::Logs,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Logs); });
    add_action("cp-page-sync", tr("打开同步设置", "Open Sync Settings"), "sync webdav 同步", UiIcon::Sync,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Sync); });
    add_action("cp-page-settings", tr("打开设置", "Open Settings"), "settings 设置", UiIcon::Settings,
               [cb = cbs.on_select_tab]() { if (cb) cb(UiTab::Settings); });

    const std::size_t max_show = query.empty() ? 5u : 8u;
    if (entries.size() > max_show) {
        entries.resize(max_show);
    }

    auto results_col = div().flex().flex_col().w_full().p(px(8.0f)).gap(px(2.0f));
    if (entries.empty()) {
        results_col.child(
            div()
                .flex()
                .items_center()
                .justify_center()
                .w_full()
                .h(px(52.0f))
                .child(text(tr("无匹配结果", "No matching results")).size(px(12.5f)).color(p.muted)));
    } else {
        for (std::size_t i = 0; i < entries.size(); ++i) {
            const auto& e = entries[i];
            const bool highlighted = (i == 0u);
            auto row = div()
                           .id(ElementId::from_string(e.id))
                           .flex()
                           .flex_row()
                           .items_center()
                           .justify_between()
                           .w_full()
                           .h(px(38.0f))
                           .px(px(12.0f))
                           .rounded(px(8.0f))
                           .bg(highlighted ? p.nav_active : transparent_black())
                           .cursor_pointer()
                           .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                           .on_click([act = e.action, close_palette](const ClickEvent&, Window& w, App&) {
                               close_palette(w);
                               if (act) act();
                           });

            auto left = div().flex().flex_row().items_center().gap(px(10.0f)).min_w(px(0.0f));
            if (e.is_node) {
                left.child(region_flag(e.region_code, p, 18.0f, 13.0f));
            } else {
                left.child(render_icon(e.icon, highlighted ? p.text : p.text_secondary, 15.0f));
            }
            left.child(text(e.label)
                           .size(px(13.0f))
                           .weight(highlighted ? FontWeight::SemiBold : FontWeight::Normal)
                           .color(highlighted ? p.text : p.text_secondary)
                           .ellipsis());
            row.child(std::move(left));

            if (e.is_node && e.delay_ms != 0) {
                row.child(text(format_delay(e.delay_ms))
                              .size(px(12.0f))
                              .weight(FontWeight::SemiBold)
                              .color(latency_color(e.delay_ms, p))
                              .no_wrap());
            }
            results_col.child(std::move(row));
        }
    }

    auto card =
        div()
            .id("cclash-command-palette")
            .flex()
            .flex_col()
            .w(px(480.0f))
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_border)
            .shadow(t.shadow_sheet())
            .overflow_hidden()
            .paint_offset({px(0.0f), px((1.0f - pal_p) * -6.0f)})
            .occlude()
            .on_mouse_down([](const MouseDownEvent& ev, Window&, App&) { ev.stop_propagation(); })
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .w_full()
                       .h(px(46.0f))
                       .px(px(14.0f))
                       .gap(px(10.0f))
                       .border_b_1()
                       .border_color(p.divider)
                       .child(render_icon(UiIcon::Search, p.muted, 15.0f))
                       .child(div()
                                  .flex_1()
                                  .min_w(px(0.0f))
                                  .child(TextInput{"cmd-palette-input", handles.command_palette_input}
                                             .placeholder(std::string{tr("搜索节点或操作", "Search nodes or actions")})
                                             .h(px(32.0f))))
                       .child(status_pill("Ctrl+K", p.subtle, p.muted, p.card_border, p, true, 22.0f, 8.0f, 5.0f, 10.5f)))
            .child(std::move(results_col));

    const auto vp = window.viewport_size();
    const float top_off = std::clamp(vp.height.value * 0.22f, 96.0f, 180.0f);

    return into_any_element(
        div()
            .id("cclash-command-palette-backdrop")
            .absolute()
            .inset_0()
            .flex()
            .flex_col()
            .items_center()
            .pt(px(top_off))
            .bg(p.backdrop)
            .occlude()
            .on_mouse_down([close_palette](const MouseDownEvent&, Window& w, App&) { close_palette(w); })
            .child(std::move(card)));
}

cgui::AnyElement render_endpoint_popover(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::Theme& t,
    float ep_p) {
    using namespace cgui;
    auto close_fn = [&handles]() { handles.endpoint_popover_open = false; };
    auto row = [&](std::string_view id, UiIcon ic, std::string_view lbl, std::function<void()> fn) {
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
            .child(render_icon(ic, p.text_secondary, 14.0f))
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
            .border_color(p.card_border)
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
            .child(div().h(px(1.0f)).mx(px(6.0f)).my(px(2.0f)).bg(p.divider))
            .child(row("ep-ps", UiIcon::Copy, tr("复制 PowerShell 代理变量"), [cb = cbs.on_copy_proxy_env]() {
                if (cb) cb("powershell");
            }))
            .child(row("ep-bash", UiIcon::Copy, tr("复制 Bash 代理变量"), [cb = cbs.on_copy_proxy_env]() {
                if (cb) cb("bash");
            }))
            .child(row("ep-cmd", UiIcon::Copy, tr("复制 CMD 代理变量"), [cb = cbs.on_copy_proxy_env]() {
                if (cb) cb("cmd");
            }))
            .child(div().h(px(1.0f)).mx(px(6.0f)).my(px(2.0f)).bg(p.divider))
            .child(row("ep-sys", UiIcon::Direct,
                       vm.system_proxy ? tr("关闭系统代理") : tr("开启系统代理"),
                       [cur = vm.system_proxy, cb = cbs.on_toggle_system_proxy]() {
                           if (cb) cb(!cur);
                       })));
}

cgui::AnyElement render_context_menu(
    const WorkbenchState& vm,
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

    auto mrow = [&](std::string_view id, UiIcon ic, Hsla ic_col, std::string_view lbl,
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
            .child(render_icon(ic, ic_col, 14.0f))
            .child(text(lbl)
                       .size(px(12.0f))
                       .weight((highlighted || danger) ? FontWeight::Medium : FontWeight::Normal)
                       .color(danger ? p.danger : (highlighted ? p.text : p.text_secondary))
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
                    .border_color(p.card_border)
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
        menu.child(mrow("ctx-c-direct-app", UiIcon::Overview, p.text_secondary, tr("直连该应用", "Direct App"), false, true,
                        [proc = cm.target_secondary, cb = cbs.on_direct_app_from_connection, fb = cbs.on_quick_add_rule]() {
                            if (cb) cb(proc);
                            else if (fb) fb("PROCESS-NAME", proc, "DIRECT");
                        }));
        menu.child(mrow("ctx-c-direct-dom", UiIcon::Nodes, p.text_secondary, tr("直连该域名", "Direct Domain"), false, false,
                        [domain_str, cb = cbs.on_direct_domain_from_connection, fb = cbs.on_quick_add_rule]() {
                            if (cb) cb(domain_str);
                            else if (fb) fb("DOMAIN-SUFFIX", domain_str, "DIRECT");
                        }));
        menu.child(mrow("ctx-c-close", UiIcon::Close, p.danger, tr("断开连接", "Close Connection"), true, false,
                        [id = cm.target_id, cb = cbs.on_close_connection]() {
                            if (cb) cb(id);
                        }));
    } else if (cm.kind == UiContextMenuKind::Node) {
        const std::string grp = cm.target_secondary.empty() ? vm.selected_group : cm.target_secondary;
        menu.child(mrow("ctx-n-test", UiIcon::Bolt, p.text_secondary, tr("测速", "Test Latency"), false, false,
                        [id = cm.target_id, cb = cbs.on_test_single_node]() {
                            if (cb) cb(id);
                        }));
        menu.child(mrow("ctx-n-pin", UiIcon::Lock, p.text, tr("固定该节点", "Pin Node"), false, true,
                        [grp, id = cm.target_id, cb = cbs.on_select_node]() {
                            if (cb) cb(grp, id);
                        }));
        menu.child(mrow("ctx-n-auto", UiIcon::Refresh, p.text_secondary, tr("恢复自动", "Restore Auto"), false, false,
                        [grp, cb = cbs.on_clear_fixed_node]() {
                            if (cb) cb(grp);
                        }));
    } else if (cm.kind == UiContextMenuKind::Profile) {
        menu.child(mrow("ctx-p-edit", UiIcon::Settings, p.text_secondary, tr("编辑"), false, true,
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
        menu.child(mrow("ctx-p-copy", UiIcon::Copy, p.text_secondary, tr("复制订阅链接"), false, false,
                        [url = cm.target_secondary, cb = cbs.on_copy_text]() {
                            if (cb) cb(url);
                        }));
        menu.child(mrow("ctx-p-up", UiIcon::SortUp, p.text_secondary, tr("上移"), false, false,
                        [id = cm.target_id, cb = cbs.on_reorder_profile]() {
                            if (cb) cb(id, -1);
                        }));
        menu.child(mrow("ctx-p-dn", UiIcon::ChevronDown, p.text_secondary, tr("下移"), false, false,
                        [id = cm.target_id, cb = cbs.on_reorder_profile]() {
                            if (cb) cb(id, +1);
                        }));
        menu.child(mrow("ctx-p-exp", UiIcon::Folder, p.text_secondary, tr("导出 YAML"), false, false,
                        [id = cm.target_id, cb = cbs.on_export_profile_yaml]() {
                            if (cb) cb(id);
                        }));
        menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.divider));
        menu.child(mrow("ctx-p-del", UiIcon::Close, p.danger, tr("删除"), true, false,
                        [id = cm.target_id, cb = cbs.on_delete_profile]() {
                            if (cb) cb(id);
                        }));
    } else if (cm.kind == UiContextMenuKind::Rule) {
        menu.child(mrow("ctx-r-edit", UiIcon::Settings, p.text_secondary, tr("编辑"), false, true,
                        [id = cm.target_id, pl = cm.target_label, cb = cbs.on_open_modal]() {
                            if (cb) {
                                UiModalState ms;
                                ms.kind = UiModalKind::EditRule;
                                ms.editing_id = id;
                                ms.primary_value = pl;
                                cb(std::move(ms));
                            }
                        }));
        menu.child(mrow("ctx-r-up", UiIcon::SortUp, p.text_secondary, tr("上移"), false, false,
                        [id = cm.target_id, cb = cbs.on_reorder_custom_rule]() {
                            if (cb) cb(id, -1);
                        }));
        menu.child(mrow("ctx-r-dn", UiIcon::ChevronDown, p.text_secondary, tr("下移"), false, false,
                        [id = cm.target_id, cb = cbs.on_reorder_custom_rule]() {
                            if (cb) cb(id, +1);
                        }));
        menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.divider));
        menu.child(mrow("ctx-r-del", UiIcon::Close, p.danger, tr("删除"), true, false,
                        [id = cm.target_id, cb = cbs.on_delete_custom_rule]() {
                            if (cb) cb(id);
                        }));
    } else if (cm.kind == UiContextMenuKind::StatsItem) {
        const std::string& dim = cm.target_secondary;
        const std::string& target = cm.target_label;
        if (dim == "app") {
            menu.child(mrow("ctx-s-direct", UiIcon::Direct, p.success, tr("直连此应用", "Direct App"), false, true,
                            [target, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("PROCESS-NAME", target, "DIRECT");
                            }));
            menu.child(mrow("ctx-s-proxy", UiIcon::Nodes, p.accent, tr("代理此应用", "Proxy App"), false, false,
                            [target, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("PROCESS-NAME", target, "PROXY");
                            }));
            menu.child(mrow("ctx-s-block", UiIcon::ShieldBlock, p.warn, tr("拦截此应用", "Block App"), false, false,
                            [target, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("PROCESS-NAME", target, "REJECT");
                            }));
            menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.divider));
            menu.child(mrow("ctx-s-copy", UiIcon::Copy, p.text_secondary, tr("复制进程名", "Copy Process"), false, false,
                            [target, cb = cbs.on_copy_text]() {
                                if (cb) cb(target);
                            }));
        } else if (dim == "domain") {
            menu.child(mrow("ctx-s-direct", UiIcon::Direct, p.success, tr("直连此域名", "Direct Domain"), false, true,
                            [target, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("DOMAIN-SUFFIX", target, "DIRECT");
                            }));
            menu.child(mrow("ctx-s-proxy", UiIcon::Nodes, p.accent, tr("代理此域名", "Proxy Domain"), false, false,
                            [target, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("DOMAIN-SUFFIX", target, "PROXY");
                            }));
            menu.child(mrow("ctx-s-block", UiIcon::ShieldBlock, p.warn, tr("拦截此域名", "Block Domain"), false, false,
                            [target, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("DOMAIN-SUFFIX", target, "REJECT");
                            }));
            menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.divider));
            menu.child(mrow("ctx-s-copy", UiIcon::Copy, p.text_secondary, tr("复制域名", "Copy Domain"), false, false,
                            [target, cb = cbs.on_copy_text]() {
                                if (cb) cb(target);
                            }));
        } else if (dim == "ip") {
            const std::string cidr = target + ((target.find(':') != std::string::npos) ? "/128" : "/32");
            menu.child(mrow("ctx-s-direct", UiIcon::Direct, p.success, tr("直连此 IP", "Direct IP"), false, true,
                            [cidr, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("IP-CIDR", cidr, "DIRECT");
                            }));
            menu.child(mrow("ctx-s-proxy", UiIcon::Nodes, p.accent, tr("代理此 IP", "Proxy IP"), false, false,
                            [cidr, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("IP-CIDR", cidr, "PROXY");
                            }));
            menu.child(mrow("ctx-s-block", UiIcon::ShieldBlock, p.warn, tr("拦截此 IP", "Block IP"), false, false,
                            [cidr, cb = cbs.on_quick_add_rule]() {
                                if (cb) cb("IP-CIDR", cidr, "REJECT");
                            }));
            menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.divider));
            menu.child(mrow("ctx-s-copy", UiIcon::Copy, p.text_secondary, tr("复制 IP", "Copy IP"), false, false,
                            [target, cb = cbs.on_copy_text]() {
                                if (cb) cb(target);
                            }));
        } else {
            menu.child(mrow("ctx-s-copy", UiIcon::Copy, p.text_secondary, tr("复制节点名称", "Copy Node Name"), false, true,
                            [target, cb = cbs.on_copy_text]() {
                                if (cb) cb(target);
                            }));
        }
    } else if (cm.kind == UiContextMenuKind::RulePackPolicy) {
        menu.child(mrow("ctx-rp-auto", UiIcon::Bolt, p.accent, tr("自动选择策略组"), false, cm.target_secondary.empty(),
                        [id = cm.target_id, cb = cbs.on_set_rule_pack_policy]() {
                            if (cb) cb(id, {});
                        }));
        if (!vm.groups.empty()) {
            menu.child(div().h(px(1.0f)).mx(px(6.0f)).my(px(3.0f)).bg(p.divider));
        }
        for (std::size_t gi = 0; gi < vm.groups.size() && gi < 10; ++gi) {
            const auto& g = vm.groups[gi];
            const bool is_cur = (cm.target_secondary == g.name);
            const std::string_view disp = g.display_name.empty() ? std::string_view{g.name} : std::string_view{g.display_name};
            menu.child(mrow("ctx-rp-g-" + std::to_string(gi), UiIcon::Nodes, is_cur ? p.accent : p.text_secondary,
                            disp, false, is_cur,
                            [id = cm.target_id, gname = g.name, cb = cbs.on_set_rule_pack_policy]() {
                                if (cb) cb(id, gname);
                            }));
        }
    }

    return into_any_element(std::move(menu));
}

cgui::AnyElement render_workbench_impl(
    const WorkbenchState& vm,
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
        return render_onboarding(vm, cbs, handles, p, t, window, app);
    }

    // Strictly 2 Sidebar Modes: 172px Expanded vs 56px Icon-Only Rail (NEVER 0px!)
    const float target_sb_w = (vm.sidebar_mode == domain::SidebarMode::Rail) ? 56.0f : 172.0f;
    const float anim_sb_w = animate_float(window, "__cclash_sb_w", target_sb_w, std::chrono::milliseconds{180});
    const bool is_rail = (anim_sb_w < 96.0f);
    const float sb_label_opacity = std::clamp((anim_sb_w - 92.0f) / 68.0f, 0.0f, 1.0f);
    const auto rl = cgui::kit::measure_responsive_layout(window, anim_sb_w, 76.0f, 48.0f);

    auto make_nav_row = [&](UiTab tab, UiIcon ic, std::string_view lbl, bool act) {
        const Hsla nav_bg = animate_color(
            window, ElementId::indexed("__sb_nav_bg", static_cast<std::size_t>(tab)),
            act ? p.nav_active : p.nav_active.with_alpha(0.0f), std::chrono::milliseconds{150});
        const Hsla nav_ic = animate_color(
            window, ElementId::indexed("__sb_nav_ic", static_cast<std::size_t>(tab)),
            act ? p.accent : p.muted, std::chrono::milliseconds{150});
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
                       .bg(nav_bg)
                       .cursor_pointer()
                       .when(!act, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                       .on_click([tab, cb = cbs.on_select_tab](const ClickEvent&, Window&, App&) {
                           if (cb) cb(tab);
                       })
                       .child(render_icon(ic, nav_ic, 16.0f));
        if (!is_rail) {
            row.child(div()
                          .flex()
                          .items_center()
                          .overflow_hidden()
                          .opacity(sb_label_opacity)
                          .child(text(lbl)
                                     .size(px(13.0f))
                                     .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                                     .color(act ? p.text : p.text_secondary)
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
        else if (vm.system_proxy) ep_dot = p.success;
        else ep_dot = p.muted;
    }

    // 54px Horizontal Top-Left Brand Header (CCL-01 / CCL-28 / CCL-29)
    auto brand_header =
        div()
            .flex()
            .flex_row()
            .items_center()
            .when(is_rail, [](auto& d) { d.justify_center(); })
            .w_full()
            .h(px(54.0f))
            .pl(px(is_rail ? 0.0f : 12.0f))
            .pr(px(is_rail ? 0.0f : 10.0f))
            .flex_shrink_0()
            .child(brand_badge(p.accent, p.on_accent, is_rail ? 28.0f : 26.0f))
            .when(!is_rail, [&](auto& d) {
                d.child(div()
                            .flex()
                            .flex_row()
                            .items_center()
                            .ml(px(8.0f))
                            .overflow_hidden()
                            .opacity(sb_label_opacity)
                            .child(text("cclash")
                                       .size(px(15.5f))
                                       .weight(FontWeight::Bold)
                                       .color(p.text)
                                       .no_wrap())
                            .child(div()
                                       .ml(px(6.0f))
                                       .pt(px(2.5f))
                                       .child(text(std::format("v{}", engine::kAppVersion))
                                                  .size(px(11.0f))
                                                  .weight(FontWeight::Medium)
                                                  .color(p.muted)
                                                  .no_wrap())));
            });

    // Bottom-Anchored Zero-Shift Sidebar Update Capsule (Available / Downloading / Ready ONLY)
    std::optional<AnyElement> update_capsule;
    auto open_update_panel = [cb = cbs.on_open_update_panel, open_m = cbs.on_open_modal]() {
        if (cb) cb();
        else if (open_m) open_m(UiModalState{UiModalKind::AppUpdate});
    };

    if (const auto* avail = std::get_if<domain::update_state::Available>(&vm.settings.update_state)) {
        const std::string lbl =
            is_zh() ? std::format("新版本 v{}", avail->info.version)
                    : std::format("Update v{}", avail->info.version);
        if (is_rail) {
            update_capsule = into_any_element(
                div()
                    .flex()
                    .items_center()
                    .justify_center()
                    .w_full()
                    .mb(px(4.0f))
                    .child(div()
                               .id("sb-update-capsule")
                               .flex()
                               .items_center()
                               .justify_center()
                               .w(px(40.0f))
                               .h(px(28.0f))
                               .rounded(px(7.0f))
                               .bg(p.accent_soft)
                               .border_1()
                               .border_color(p.accent_border)
                               .cursor_pointer()
                               .on_click([open_update_panel](const ClickEvent&, Window&, App&) {
                                   open_update_panel();
                               })
                               .child(render_icon(UiIcon::UpdateArrow, p.accent, 15.0f))));
        } else {
            update_capsule = into_any_element(
                div()
                    .id("sb-update-capsule")
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_between()
                    .w_full()
                    .h(px(28.0f))
                    .px(px(9.0f))
                    .mb(px(4.0f))
                    .rounded(px(7.0f))
                    .bg(p.accent_soft)
                    .border_1()
                    .border_color(p.accent_border)
                    .cursor_pointer()
                    .on_click([open_update_panel](const ClickEvent&, Window&, App&) {
                        open_update_panel();
                    })
                    .child(div()
                               .flex()
                               .flex_row()
                               .items_center()
                               .gap(px(6.0f))
                               .min_w(px(0.0f))
                               .opacity(sb_label_opacity)
                               .child(render_icon(UiIcon::UpdateArrow, p.accent, 13.5f))
                               .child(text(lbl)
                                          .size(px(11.5f))
                                          .weight(FontWeight::SemiBold)
                                          .color(p.accent)
                                          .ellipsis()))
                    .child(render_icon(UiIcon::ChevronRight, p.accent, 12.0f)));
        }
    } else if (const auto* dl = std::get_if<domain::update_state::Downloading>(&vm.settings.update_state)) {
        const uint64_t eff_tot = std::max(dl->total, dl->info.asset_size);
        const int pct_i = (eff_tot > 0)
                              ? static_cast<int>(std::clamp((dl->downloaded * 100ULL) / eff_tot, 0ULL, 100ULL))
                              : 0;
        const float pct_f = static_cast<float>(pct_i);
        const std::string pct_s = std::format("{}%", pct_i);
        if (is_rail) {
            update_capsule = into_any_element(
                div()
                    .flex()
                    .items_center()
                    .justify_center()
                    .w_full()
                    .mb(px(4.0f))
                    .child(div()
                               .id("sb-update-capsule")
                               .flex()
                               .flex_col()
                               .items_center()
                               .justify_between()
                               .w(px(40.0f))
                               .h(px(36.0f))
                               .py(px(5.0f))
                               .rounded(px(7.0f))
                               .bg(p.accent_soft)
                               .border_1()
                               .border_color(p.accent_border)
                               .cursor_pointer()
                               .on_click([open_update_panel](const ClickEvent&, Window&, App&) {
                                   open_update_panel();
                               })
                               .child(text(pct_s)
                                          .size(px(10.0f))
                                          .weight(FontWeight::SemiBold)
                                          .color(p.accent)
                                          .no_wrap())
                               .child(div()
                                          .w(px(26.0f))
                                          .h(px(4.0f))
                                          .rounded(px(2.0f))
                                          .bg(p.accent_border.with_alpha(0.55f))
                                          .overflow_hidden()
                                          .child(div()
                                                     .h_full()
                                                     .w(pct(pct_f))
                                                     .rounded(px(2.0f))
                                                     .bg(p.accent)))));
        } else {
            update_capsule = into_any_element(
                div()
                    .id("sb-update-capsule")
                    .flex()
                    .flex_col()
                    .justify_between()
                    .w_full()
                    .h(px(36.0f))
                    .px(px(9.0f))
                    .py(px(5.0f))
                    .mb(px(4.0f))
                    .rounded(px(7.0f))
                    .bg(p.accent_soft)
                    .border_1()
                    .border_color(p.accent_border)
                    .cursor_pointer()
                    .on_click([open_update_panel](const ClickEvent&, Window&, App&) {
                        open_update_panel();
                    })
                    .child(div()
                               .flex()
                               .flex_row()
                               .items_center()
                               .justify_between()
                               .w_full()
                               .opacity(sb_label_opacity)
                               .child(text(tr("下载中", "Downloading"))
                                          .size(px(11.0f))
                                          .weight(FontWeight::SemiBold)
                                          .color(p.accent)
                                          .no_wrap())
                               .child(text(pct_s)
                                          .size(px(10.5f))
                                          .weight(FontWeight::SemiBold)
                                          .color(p.accent)
                                          .no_wrap()))
                    .child(div()
                               .w_full()
                               .h(px(4.0f))
                               .rounded(px(2.0f))
                               .bg(p.accent_border.with_alpha(0.55f))
                               .overflow_hidden()
                               .child(div()
                                          .h_full()
                                          .w(pct(pct_f))
                                          .rounded(px(2.0f))
                                          .bg(p.accent))));
        }
    } else if (std::holds_alternative<domain::update_state::Ready>(vm.settings.update_state)) {
        if (is_rail) {
            update_capsule = into_any_element(
                div()
                    .flex()
                    .items_center()
                    .justify_center()
                    .w_full()
                    .mb(px(4.0f))
                    .child(div()
                               .id("sb-update-capsule")
                               .flex()
                               .items_center()
                               .justify_center()
                               .w(px(40.0f))
                               .h(px(28.0f))
                               .rounded(px(7.0f))
                               .bg(p.success_bg)
                               .border_1()
                               .border_color(p.success_border)
                               .cursor_pointer()
                               .on_click([open_update_panel](const ClickEvent&, Window&, App&) {
                                   open_update_panel();
                               })
                               .child(render_icon(UiIcon::Restart, p.success, 15.0f))));
        } else {
            update_capsule = into_any_element(
                div()
                    .id("sb-update-capsule")
                    .flex()
                    .flex_row()
                    .items_center()
                    .justify_between()
                    .w_full()
                    .h(px(28.0f))
                    .px(px(9.0f))
                    .mb(px(4.0f))
                    .rounded(px(7.0f))
                    .bg(p.success_bg)
                    .border_1()
                    .border_color(p.success_border)
                    .cursor_pointer()
                    .on_click([open_update_panel](const ClickEvent&, Window&, App&) {
                        open_update_panel();
                    })
                    .child(div()
                               .flex()
                               .flex_row()
                               .items_center()
                               .gap(px(6.0f))
                               .min_w(px(0.0f))
                               .opacity(sb_label_opacity)
                               .child(render_icon(UiIcon::Restart, p.success, 13.5f))
                               .child(text(tr("重启以更新", "Restart to Update"))
                                          .size(px(11.5f))
                                          .weight(FontWeight::SemiBold)
                                          .color(p.success)
                                          .ellipsis()))
                    .child(render_icon(UiIcon::ChevronRight, p.success, 12.0f)));
        }
    }

    auto bottom_pinned =
        div()
            .flex()
            .flex_col()
            .w_full()
            .px(px(is_rail ? 8.0f : 10.0f))
            .pb(px(10.0f))
            .gap(px(6.0f))
            .flex_shrink_0();
    if (update_capsule.has_value()) {
        bottom_pinned.child(std::move(*update_capsule));
    }
    bottom_pinned
        .child(div().h(px(1.0f)).mx(px(2.0f)).mb(px(2.0f)).bg(p.divider))
        .child(make_nav_row(UiTab::Settings, UiIcon::Settings, tr("设置", "Settings"), is_settings_family_tab(vm.active_tab)))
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
                                              .color(p.text_secondary)
                                              .no_wrap()));
                   }));

    // Desktop 9-Item Direct Sidebar (3 Groups + Bottom Settings)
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
            .border_color(p.divider)
            .child(std::move(brand_header))
            .child(div()
                       .id("sb-nav-scroll")
                       .flex()
                       .flex_col()
                       .flex_1()
                       .min_h(px(0.0f))
                       .w_full()
                       .px(px(10.0f))
                       .pt(px(2.0f))
                       .gap(px(3.0f))
                       .overflow_y_scroll()
                       .child(make_nav_row(UiTab::Overview, UiIcon::Overview, tr("概览", "Overview"), vm.active_tab == UiTab::Overview))
                       .child(make_nav_row(UiTab::Nodes, UiIcon::Nodes, tr("节点", "Nodes"), vm.active_tab == UiTab::Nodes))
                       .child(make_nav_row(UiTab::Profiles, UiIcon::Profiles, tr("订阅", "Profiles"), vm.active_tab == UiTab::Profiles))
                       .child(div().h(px(1.0f)).mx(px(2.0f)).my(px(5.0f)).bg(p.divider))
                       .child(make_nav_row(UiTab::Rules, UiIcon::Rules, tr("规则", "Rules"), vm.active_tab == UiTab::Rules))
                       .child(make_nav_row(UiTab::Connections, UiIcon::Connections, tr("连接", "Connections"), vm.active_tab == UiTab::Connections))
                       .child(make_nav_row(UiTab::Stats, UiIcon::Stats, tr("统计", "Stats"), vm.active_tab == UiTab::Stats))
                       .child(div().h(px(1.0f)).mx(px(2.0f)).my(px(5.0f)).bg(p.divider))
                       .child(make_nav_row(UiTab::Diagnostics, UiIcon::Diagnostics, tr("诊断", "Diagnostics"), vm.active_tab == UiTab::Diagnostics))
                       .child(make_nav_row(UiTab::Logs, UiIcon::Logs, tr("日志", "Logs"), vm.active_tab == UiTab::Logs)))
            .child(std::move(bottom_pinned));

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
            .child(render_icon(UiIcon::NavBack, p.text_secondary, 15.0f));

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
            .child(render_icon(UiIcon::NavForward, p.text_secondary, 15.0f));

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
            .border_color(p.divider)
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
                                  .child(render_icon(p.is_dark ? UiIcon::Sun : UiIcon::Moon, p.text_secondary, 16.0f)))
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
                                  .child(render_icon(UiIcon::WinMin, p.text_secondary, 16.0f)))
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
                                  .child(render_icon(UiIcon::WinMax, p.text_secondary, 16.0f)))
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
                                  .child(render_icon(UiIcon::WinClose, p.text_secondary, 16.0f))));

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
    if (is_settings_family_tab(vm.active_tab)) {
        const std::uint8_t active_sec =
            (vm.active_tab == UiTab::Dns) ? 2u
            : ((vm.active_tab == UiTab::Sync) ? 3u
            : ((handles.settings_section == 1u || handles.settings_section == 4u) ? handles.settings_section : 0u));

        const std::array<std::pair<UiIcon, std::string_view>, 5> sec_items{{
            {UiIcon::Settings, tr("常规", "General")},
            {UiIcon::Nodes, tr("网络与代理", "Network & Proxy")},
            {UiIcon::Dns, "DNS"},
            {UiIcon::Sync, tr("同步", "Sync")},
            {UiIcon::Logs, tr("高级", "Advanced")},
        }};

        const float sec_rail_w = is_zh() ? 168.0f : 186.0f;
        auto sec_rail =
            div()
                .id("settings-5sec-sidebar")
                .flex()
                .flex_col()
                .w(px(sec_rail_w))
                .h_full()
                .flex_shrink_0()
                .pl(px(20.0f))
                .pr(px(14.0f))
                .pt(px(8.0f))
                .gap(px(4.0f))
                .bg(p.canvas)
                .border_r_1()
                .border_color(p.divider);

        for (std::uint8_t si = 0; si < 5u; ++si) {
            const bool act = (si == active_sec);
            const Hsla sbg = act ? p.nav_active : transparent_black();
            const Hsla sic = act ? p.accent : p.muted;
            sec_rail.child(
                div()
                    .id(ElementId::indexed("settings-sec-nav", si))
                    .flex()
                    .flex_row()
                    .items_center()
                    .w_full()
                    .h(px(34.0f))
                    .px(px(12.0f))
                    .gap(px(10.0f))
                    .rounded(px(8.0f))
                    .bg(sbg)
                    .cursor_pointer()
                    .when(!act, [hv = p.subtle](auto& d) { d.hover([hv](auto& s) { s.bg(hv); }); })
                    .on_click([si, &handles, cur_tab = vm.active_tab, cb = cbs.on_select_tab](
                                  const ClickEvent&, Window& w, App&) {
                        if (si == 2u) {
                            if (cb) cb(UiTab::Dns);
                        } else if (si == 3u) {
                            if (cb) cb(UiTab::Sync);
                        } else {
                            handles.settings_section = si;
                            if (cur_tab != UiTab::Settings && cb) {
                                cb(UiTab::Settings);
                            } else {
                                w.refresh();
                            }
                        }
                    })
                    .child(render_icon(sec_items[si].first, sic, 15.0f))
                    .child(text(sec_items[si].second)
                               .size(px(13.0f))
                               .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                               .color(act ? p.text : p.text_secondary)
                               .no_wrap()));
        }

        const auto sub_rl = cgui::kit::measure_responsive_layout(window, anim_sb_w + sec_rail_w, 76.0f, 48.0f);
        AnyElement inner_view;
        if (vm.active_tab == UiTab::Dns) {
            inner_view = render_dns_view(vm, cbs, handles, p, sub_rl, window, app);
        } else if (vm.active_tab == UiTab::Sync) {
            inner_view = render_sync_view(vm, cbs, handles, p, sub_rl, window, app);
        } else {
            inner_view = render_settings_view(vm, cbs, handles, p, sub_rl, window, app);
        }

        active_view = into_any_element(
            div()
                .flex()
                .flex_row()
                .size_full()
                .bg(p.canvas)
                .child(std::move(sec_rail))
                .child(div().flex().flex_col().flex_1().min_w(px(0.0f)).h_full().child(std::move(inner_view))));
    } else {
        switch (vm.active_tab) {
            case UiTab::Overview:    active_view = render_overview_view(vm, cbs, handles, p, rl, window, app); break;
            case UiTab::Nodes:       active_view = render_nodes_view(vm, cbs, handles, p, rl, anim_sb_w, window, app); break;
            case UiTab::Profiles:    active_view = render_profiles_view(vm, cbs, handles, p, rl, window, app); break;
            case UiTab::Rules:       active_view = render_rules_view(vm, cbs, handles, p, rl, window, app); break;
            case UiTab::Connections: active_view = render_connections_view(vm, cbs, handles, p, rl, window, app); break;
            case UiTab::Stats:       active_view = render_stats_view(vm, cbs, handles, p, rl, window, app); break;
            case UiTab::Diagnostics: active_view = render_diagnostics_view(vm, cbs, handles, p, rl, window, app); break;
            case UiTab::Logs:        active_view = render_logs_view(vm, cbs, handles, p, rl, window, app); break;
            default:                 active_view = render_overview_view(vm, cbs, handles, p, rl, window, app); break;
        }
    }

    const float tab_p = animate_presence(
        window,
        ElementId::from_string("__cclash_tab_presence"),
        static_cast<std::uint64_t>(vm.active_tab),
        std::chrono::milliseconds{180});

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

    const float pal_p = animate_presence(
        window,
        ElementId::from_string("__cclash_pal_presence"),
        handles.command_palette_open ? 1ull : 0ull,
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
                       .opacity(0.25f + 0.75f * tab_p)
                       .paint_offset({px(0.0f), px((1.0f - tab_p) * 7.0f)})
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
                           .border_color(vm.toast.is_error ? p.danger_border : p.card_border)
                           .shadow(t.shadow_sheet())
                           .opacity(0.2f + 0.8f * toast_p)
                           .paint_offset({px(0.0f), px((1.0f - toast_p) * 5.0f)})
                           .cursor_pointer()
                           .on_click([cb = cbs.on_dismiss_toast](const ClickEvent&, Window&, App&) {
                               if (cb) cb();
                           })
                           .child(render_icon(vm.toast.is_error ? UiIcon::AlertCircle : UiIcon::CheckCircle,
                                        vm.toast.is_error ? p.danger : p.success, 16.0f))
                           .child(text(vm.toast.message).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap())));
    }

    // Proximity-Only Sidebar Edge Toggle (16x32 pill at left = anim_sb_w - 8, top = 326)
    const bool near_edge = handles.sidebar_edge_hovered ||
                           (handles.pointer_x > 1.0f &&
                            std::abs(handles.pointer_x - anim_sb_w) <= 26.0f &&
                            handles.pointer_y >= 54.0f);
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
                             handles.pointer_y >= 54.0f);
                        handles.pointer_x = ev.position.x.value;
                        handles.pointer_y = ev.position.y.value;
                        const bool next_near =
                            handles.sidebar_edge_hovered ||
                            (handles.pointer_x > 1.0f &&
                             std::abs(handles.pointer_x - anim_sb_w) <= 26.0f &&
                             handles.pointer_y >= 54.0f);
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
                .border_color(p.accent_border)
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
                .child(render_icon(is_rail ? UiIcon::ChevronRight : UiIcon::ChevronLeft, p.accent, 12.0f)));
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
    if (handles.command_palette_open) {
        root.child(render_command_palette(vm, cbs, handles, p, t, window, app, pal_p));
    }

    return into_any_element(std::move(root));
}

} // namespace

extern "C++" cgui::AnyElement render_workbench(
    const WorkbenchState& vm,
    const WorkbenchCallbacks& cbs,
    WorkbenchUiHandles& handles,
    cgui::Window& window,
    cgui::App& app) {
    if (!handles.state) {
        handles.state = std::make_shared<detail::HandlesState>();
    }
    return render_workbench_impl(vm, cbs, *handles.state, window, app);
}

extern "C++" void toggle_command_palette(WorkbenchUiHandles& handles, cgui::Window& window) {
    if (!handles.state) handles.state = std::make_shared<detail::HandlesState>();
    handles.state->command_palette_open = !handles.state->command_palette_open;
    window.refresh();
}

extern "C++" void set_command_palette_open(WorkbenchUiHandles& handles, bool open, cgui::Window& window) {
    if (!handles.state) handles.state = std::make_shared<detail::HandlesState>();
    handles.state->command_palette_open = open;
    window.refresh();
}

extern "C++" bool is_command_palette_open(const WorkbenchUiHandles& handles) noexcept {
    return handles.state && handles.state->command_palette_open;
}

extern "C++" void set_settings_section(WorkbenchUiHandles& handles, std::uint8_t section) {
    if (!handles.state) handles.state = std::make_shared<detail::HandlesState>();
    handles.state->settings_section = section;
}

extern "C++" void set_region_lock_popover_open(WorkbenchUiHandles& handles, bool open) {
    if (!handles.state) handles.state = std::make_shared<detail::HandlesState>();
    handles.state->region_lock_popover_open = open;
    if (!open) handles.state->region_lock_dropdown_open = false;
}

extern "C++" void set_region_lock_dropdown_open(WorkbenchUiHandles& handles, bool open) {
    if (!handles.state) handles.state = std::make_shared<detail::HandlesState>();
    handles.state->region_lock_dropdown_open = open;
}

extern "C++" void configure_window_chrome(
    cgui::Window& window,
    std::function<void()> on_cycle_sidebar,
    std::function<bool()> on_should_close,
    std::function<void()> on_nav_back,
    std::function<void()> on_nav_forward,
    std::function<void()> on_toggle_command_palette,
    std::function<bool()> on_escape) {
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
    if (on_cycle_sidebar || on_nav_back || on_nav_forward || on_toggle_command_palette || on_escape) {
        window.set_on_key_down([fn_sb = std::move(on_cycle_sidebar),
                                fn_back = std::move(on_nav_back),
                                fn_fwd = std::move(on_nav_forward),
                                fn_pal = std::move(on_toggle_command_palette),
                                fn_esc = std::move(on_escape)](const KeyDownEvent& ev) {
            if (fn_pal && ev.modifiers.control && !ev.modifiers.alt && !ev.modifiers.shift &&
                (ev.key == "k" || ev.key == "K")) {
                fn_pal();
                return;
            }
            if (fn_esc && !ev.modifiers.control && !ev.modifiers.alt && !ev.modifiers.shift &&
                (ev.key == "Escape" || ev.key == "Esc")) {
                (void)fn_esc();
                return;
            }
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
