#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/ui/i18n.hpp"
#include "cclash/ui/workbench_vm.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

import cgui.kit;

#include "ui_internal.hpp"

namespace cclash::ui {

// ============================================================================
// Non-Modal Free-Draggable Floating Panels
// (ImportProfile w/ Explicit-Consent Clash Importer, EditProfile, EditRule,
//  EditYamlOverride, EditTunScope, EditWebDav, EditProxyBypass)
// ============================================================================

cgui::AnyElement render_floating_panel(
    const WorkbenchVm& vm,
    const WorkbenchCallbacks& cbs,
    detail::HandlesState& handles,
    const UiPalette& p,
    const cgui::kit::Theme& t,
    cgui::Window& window,
    cgui::App& app,
    float modal_p) {
    using namespace cgui;
    using namespace cgui::kit;

    const auto& m = vm.modal;
    if (m.kind == UiModalKind::None) return {};

    const bool is_import = (m.kind == UiModalKind::ImportProfile);
    const bool is_yaml = (m.kind == UiModalKind::EditYamlOverride);
    const bool is_tun_scope = (m.kind == UiModalKind::EditTunScope);
    const bool is_webdav = (m.kind == UiModalKind::EditWebDav);
    const bool is_bypass = (m.kind == UiModalKind::EditProxyBypass);

    const float panel_w = is_yaml ? 540.0f
                        : (is_tun_scope ? 480.0f
                        : (is_import ? 460.0f
                        : (is_bypass ? 460.0f
                        : (is_webdav ? 420.0f : 400.0f))));
    const float est_h = is_yaml ? 360.0f
                      : (is_tun_scope ? 448.0f
                      : (is_import ? 320.0f
                      : (is_bypass ? 316.0f
                      : (is_webdav ? 302.0f : 232.0f))));

    if (handles.last_modal_kind != m.kind || handles.last_modal_id != m.editing_id) {
        handles.last_modal_kind = m.kind;
        handles.last_modal_id = m.editing_id;
        handles.modal_rule_type_idx = m.rule_type_idx;
        handles.modal_rule_policy_idx = m.rule_policy_idx;
        handles.panel_pos_initialized = false;
        handles.panel_dragging = false;

        if (handles.modal_primary.valid()) {
            handles.modal_primary.update(app, [&](InputState& s, Context<InputState>&) { s.set_value(m.primary_value); });
        }
        if (handles.modal_secondary.valid()) {
            handles.modal_secondary.update(app, [&](InputState& s, Context<InputState>&) { s.set_value(m.secondary_value); });
        }
        if (handles.modal_tertiary.valid()) {
            handles.modal_tertiary.update(app, [&](InputState& s, Context<InputState>&) { s.set_value(m.tertiary_value); });
        }
        if (is_yaml && handles.yaml_override_input.valid()) {
            handles.yaml_override_input.update(app, [&](InputState& s, Context<InputState>&) { s.set_value(m.secondary_value); });
        }
        if (is_bypass && handles.proxy_bypass_input.valid()) {
            handles.proxy_bypass_input.update(app, [&](InputState& s, Context<InputState>&) { s.set_value(m.primary_value); });
        }
        if (is_tun_scope) {
            handles.tun_scope_draft_mode = vm.tun_scope_mode;
            handles.tun_scope_draft_entries = vm.tun_scope_entries;
            handles.tun_scope_error.clear();
            if (handles.tun_scope_input.valid()) {
                handles.tun_scope_input.update(app, [&](InputState& s, Context<InputState>&) { s.set_value(""); });
            }
        }
    }

    const auto vp = window.viewport_size();
    const float min_x = 12.0f;
    const float min_y = 44.0f;
    const float max_x = std::max(min_x, vp.width.value - panel_w - 12.0f);
    const float max_y = std::max(min_y, vp.height.value - est_h - 12.0f);

    if (!handles.panel_pos_initialized) {
        handles.panel_pos_initialized = true;
        const float sb_w = (vm.sidebar_mode == domain::SidebarMode::Rail) ? 56.0f : 172.0f;
        const float content_cx = sb_w + (vp.width.value - sb_w - panel_w) * 0.5f;
        handles.panel_pos_x = std::clamp(content_cx, min_x, max_x);
        handles.panel_pos_y = std::clamp((vp.height.value - est_h) * 0.5f, min_y, max_y);
    } else {
        handles.panel_pos_x = std::clamp(handles.panel_pos_x, min_x, max_x);
        handles.panel_pos_y = std::clamp(handles.panel_pos_y, min_y, max_y);
    }

    auto close_panel = [cb = cbs.on_close_modal]() {
        if (cb) cb();
    };

    std::string_view title = tr("导入订阅");
    if (m.kind == UiModalKind::EditProfile) title = tr("编辑订阅");
    else if (m.kind == UiModalKind::EditRule) title = m.editing_id.empty() ? tr("新建规则") : tr("编辑规则");
    else if (is_yaml) title = tr("配置覆写");
    else if (is_tun_scope) title = tr("TUN 范围");
    else if (is_webdav) title = tr("WebDAV 连接", "WebDAV Connection");
    else if (is_bypass) title = tr("绕过地址", "Proxy Bypass");

    // 38px Draggable Title Header Bar (CIcon::Grip + Title + Close X)
    auto header =
        div()
            .id("float-panel-drag-hdr")
            .flex()
            .flex_row()
            .items_center()
            .justify_between()
            .w_full()
            .h(px(38.0f))
            .pl(px(18.0f))
            .pr(px(14.0f))
            .flex_shrink_0()
            .bg(p.sidebar)
            .border_b_1()
            .border_color(p.div)
            .cursor_pointer()
            .on_mouse_down_bounds([&handles](const MouseDownEvent& ev, Bounds<Pixels>, Window&, App&) {
                if (ev.button != MouseButton::Left) return;
                handles.panel_dragging = true;
                handles.drag_start_mouse_x = ev.position.x.value;
                handles.drag_start_mouse_y = ev.position.y.value;
                handles.drag_start_pos_x = handles.panel_pos_x;
                handles.drag_start_pos_y = handles.panel_pos_y;
            })
            .on_pointer_drag([&handles, min_x, min_y, max_x, max_y](
                                 const MouseMoveEvent& ev, Bounds<Pixels>, Window& w, App&) {
                if (!handles.panel_dragging) return;
                const float dx = ev.position.x.value - handles.drag_start_mouse_x;
                const float dy = ev.position.y.value - handles.drag_start_mouse_y;
                handles.panel_pos_x = std::clamp(handles.drag_start_pos_x + dx, min_x, max_x);
                handles.panel_pos_y = std::clamp(handles.drag_start_pos_y + dy, min_y, max_y);
                w.refresh();
            })
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .gap(px(8.0f))
                       .child(cicon(CIcon::Grip, p.muted, 15.0f))
                       .child(text(title).size(px(13.5f)).weight(FontWeight::Bold).color(p.text).no_wrap()))
            .child(div()
                       .id("modal-close-x")
                       .flex()
                       .items_center()
                       .justify_center()
                       .w(px(26.0f))
                       .h(px(26.0f))
                       .rounded(px(6.0f))
                       .cursor_pointer()
                       .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                       .on_click([close_panel](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           close_panel();
                       })
                       .child(cicon(CIcon::Close, p.muted, 14.0f)));

    auto body = div().flex().flex_col().w_full().px(px(20.0f)).py(px(14.0f)).gap(px(12.0f));
    auto footer_left = div().flex().flex_row().items_center().gap(px(8.0f));
    auto footer_right = div().flex().flex_row().items_center().gap(px(10.0f));

    footer_right.child(
        div()
            .id("modal-btn-cancel")
            .flex()
            .items_center()
            .justify_center()
            .h(px(32.0f))
            .px(px(16.0f))
            .rounded(px(7.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.card_b)
            .cursor_pointer()
            .hover([hv = p.subtle](auto& s) { s.bg(hv); })
            .on_click([close_panel](const ClickEvent&, Window&, App&) { close_panel(); })
            .child(text(tr("取消")).size(px(12.0f)).weight(FontWeight::Medium).color(p.sec).no_wrap()));

    if (is_import) {
        const std::array<std::string_view, 2> tab_lbls{
            tr("链接与本地", "URL & File"),
            tr("其他 Clash 软件", "Other Clash Apps"),
        };
        const float tab_w = (panel_w - 40.0f - 8.0f) * 0.5f;
        body.child(cclash_segmented(
            window, "modal-imp-tabs", tab_lbls, vm.import_tab == 1u ? 1u : 0u, p, 30.0f, tab_w,
            [cb = cbs.on_set_import_tab](std::size_t idx) {
                if (cb) cb(static_cast<std::uint8_t>(idx));
            }));

        if (vm.import_tab == 0u) {
            body.child(TextInput{"modal-url", handles.modal_primary}
                           .placeholder(std::string{tr("https://... · clash:// · Base64 节点串")})
                           .h(px(36.0f)));
            body.child(TextInput{"modal-name", handles.modal_secondary}
                           .placeholder(std::string{tr("订阅名称", "Profile name")})
                           .h(px(36.0f)));

            footer_left.child(
                div()
                    .id("modal-btn-local")
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(6.0f))
                    .h(px(32.0f))
                    .px(px(12.0f))
                    .rounded(px(7.0f))
                    .bg(p.subtle)
                    .border_1()
                    .border_color(p.card_b)
                    .cursor_pointer()
                    .on_click([cb = cbs.on_import_local_file, close_panel](const ClickEvent&, Window&, App&) {
                        close_panel();
                        if (cb) cb();
                    })
                    .child(cicon(CIcon::Folder, p.sec, 14.0f))
                    .child(text(tr("本地文件...")).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap()));

            footer_right.child(
                div()
                    .id("modal-btn-confirm")
                    .flex()
                    .items_center()
                    .justify_center()
                    .h(px(32.0f))
                    .px(px(20.0f))
                    .rounded(px(7.0f))
                    .bg(p.accent)
                    .cursor_pointer()
                    .on_click([p_ent = handles.modal_primary, s_ent = handles.modal_secondary,
                               on_imp = cbs.on_import_profile, close_panel](
                                  const ClickEvent&, Window&, App& a) {
                        const std::string url = p_ent.valid() ? p_ent.read(a).value() : std::string{};
                        const std::string nm = s_ent.valid() ? s_ent.read(a).value() : std::string{};
                        close_panel();
                        if (on_imp) on_imp(url, nm);
                    })
                    .child(text(tr("导入")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
        } else {
            // Explicit-Consent External Clash Importer (strictly unscanned by default)
            if (!vm.external_scan_consented) {
                body.child(
                    div()
                        .flex()
                        .flex_col()
                        .items_center()
                        .justify_center()
                        .w_full()
                        .py(px(18.0f))
                        .px(px(16.0f))
                        .gap(px(10.0f))
                        .rounded(px(10.0f))
                        .bg(p.canvas)
                        .border_1()
                        .border_color(p.card_b)
                        .child(div()
                                   .flex()
                                   .items_center()
                                   .justify_center()
                                   .w(px(40.0f))
                                   .h(px(40.0f))
                                   .rounded(px(12.0f))
                                   .bg(p.accent_soft)
                                   .border_1()
                                   .border_color(p.accent_b)
                                   .child(cicon(CIcon::ShieldCheck, p.accent, 20.0f)))
                        .child(text(tr("查找本机 Clash 配置", "Find Local Clash Profiles"))
                                   .size(px(13.0f))
                                   .weight(FontWeight::SemiBold)
                                   .color(p.text))
                        .child(text(tr("点击后只读查找默认目录", "Read-only scan of standard folders upon click"))
                                   .size(px(11.5f))
                                   .color(p.muted))
                        .child(div()
                                   .flex()
                                   .flex_row()
                                   .items_center()
                                   .gap(px(8.0f))
                                   .pt(px(4.0f))
                                   .child(div()
                                              .id("modal-ext-allow-scan")
                                              .flex()
                                              .items_center()
                                              .justify_center()
                                              .h(px(30.0f))
                                              .px(px(14.0f))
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
                                              .id("modal-ext-pick-dir")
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
                                              .border_color(p.card_b)
                                              .cursor_pointer()
                                              .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                              .on_click([cb = cbs.on_pick_external_clash_dir](const ClickEvent&, Window&, App&) {
                                                  if (cb) cb();
                                              })
                                              .child(cicon(CIcon::Folder, p.sec, 13.5f))
                                              .child(text(tr("选择目录...", "Choose Folder..."))
                                                         .size(px(12.0f))
                                                         .weight(FontWeight::Medium)
                                                         .color(p.text)
                                                         .no_wrap()))));
            } else {
                body.child(
                    div()
                        .flex()
                        .flex_row()
                        .items_center()
                        .justify_between()
                        .w_full()
                        .px(px(2.0f))
                        .child(text(tr("本机配置", "Local Profiles"))
                                   .size(px(11.5f))
                                   .weight(FontWeight::Medium)
                                   .color(p.muted)
                                   .no_wrap())
                        .child(div()
                                   .id("modal-ext-rescan")
                                   .cursor_pointer()
                                   .on_click([cb = cbs.on_consent_scan_external_clash](const ClickEvent&, Window&, App&) {
                                       if (cb) cb();
                                   })
                                   .child(text(tr("重新查找", "Rescan"))
                                              .size(px(11.5f))
                                              .weight(FontWeight::SemiBold)
                                              .color(p.accent)
                                              .no_wrap())));

                auto list_box = div()
                                    .id("modal-ext-list")
                                    .flex()
                                    .flex_col()
                                    .w_full()
                                    .h(px(156.0f))
                                    .rounded(px(9.0f))
                                    .bg(p.canvas)
                                    .border_1()
                                    .border_color(p.card_b)
                                    .overflow_y_scroll()
                                    .track_scroll(handles.ext_import_scroll);
                if (vm.external_scan_busy) {
                    list_box.child(div()
                                       .flex()
                                       .items_center()
                                       .justify_center()
                                       .w_full()
                                       .h_full()
                                       .child(text(tr("正在查找...", "Scanning...")).size(px(12.0f)).color(p.muted)));
                } else if (vm.external_profiles.empty()) {
                    list_box.child(div()
                                       .flex()
                                       .items_center()
                                       .justify_center()
                                       .w_full()
                                       .h_full()
                                       .child(text(tr("未发现其他 Clash 配置文件", "No local Clash profiles found"))
                                                  .size(px(12.0f))
                                                  .color(p.muted)));
                } else {
                    for (std::size_t i = 0; i < vm.external_profiles.size(); ++i) {
                        const auto& item = vm.external_profiles[i];
                        auto erow = div()
                                        .id(ElementId::indexed("modal-ext-row", i))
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
                        if (i > 0) erow.border_t_1().border_color(p.div);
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
                                                  .border_color(item.selected ? p.accent : p.card_b)
                                                  .when(item.selected, [&](auto& d) {
                                                      d.child(cicon(CIcon::Check, p.on_accent, 11.0f));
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
                                                                 item.selected ? p.accent_b : p.card_b,
                                                                 p, false, 18.0f, 6.0f, 4.0f, 10.0f)))))
                            .child(text(item.meta_text).size(px(11.5f)).color(p.muted).no_wrap());
                        list_box.child(std::move(erow));
                    }
                }
                body.child(std::move(list_box));

                footer_left
                    .child(div()
                               .id("modal-ext-pick-dir2")
                               .flex()
                               .flex_row()
                               .items_center()
                               .justify_center()
                               .gap(px(6.0f))
                               .h(px(32.0f))
                               .px(px(12.0f))
                               .rounded(px(7.0f))
                               .bg(p.subtle)
                               .border_1()
                               .border_color(p.card_b)
                               .cursor_pointer()
                               .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                               .on_click([cb = cbs.on_pick_external_clash_dir](const ClickEvent&, Window&, App&) {
                                   if (cb) cb();
                               })
                               .child(cicon(CIcon::Folder, p.sec, 13.5f))
                               .child(text(tr("选择目录...", "Choose Folder...")).size(px(12.0f)).weight(FontWeight::Medium).color(p.text).no_wrap()));

                footer_right.child(
                    div()
                        .id("modal-ext-confirm")
                        .flex()
                        .items_center()
                        .justify_center()
                        .h(px(32.0f))
                        .px(px(20.0f))
                        .rounded(px(7.0f))
                        .bg(p.accent)
                        .cursor_pointer()
                        .on_click([cb = cbs.on_confirm_import_external_profiles, close_panel](
                                      const ClickEvent&, Window&, App&) {
                            close_panel();
                            if (cb) cb();
                        })
                        .child(text(tr("导入")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
            }
        }
    } else if (m.kind == UiModalKind::EditProfile) {
        body.child(TextInput{"modal-url", handles.modal_primary}
                       .placeholder(std::string{tr("https://... · clash:// · Base64 节点串")})
                       .h(px(36.0f)));
        body.child(TextInput{"modal-name", handles.modal_secondary}
                       .placeholder(std::string{tr("订阅名称", "Profile name")})
                       .h(px(36.0f)));

        footer_right.child(
            div()
                .id("modal-btn-confirm")
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(20.0f))
                .rounded(px(7.0f))
                .bg(p.accent)
                .cursor_pointer()
                .on_click([id = m.editing_id, p_ent = handles.modal_primary, s_ent = handles.modal_secondary,
                           on_ed = cbs.on_edit_profile, close_panel](
                              const ClickEvent&, Window&, App& a) {
                    const std::string url = p_ent.valid() ? p_ent.read(a).value() : std::string{};
                    const std::string nm = s_ent.valid() ? s_ent.read(a).value() : std::string{};
                    close_panel();
                    if (on_ed) on_ed(id, url, nm);
                })
                .child(text(tr("保存")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
    } else if (m.kind == UiModalKind::EditRule) {
        const bool loc = vm.settings.localize_terms && is_zh();
        const std::vector<std::string> raw_types{
            "DOMAIN-SUFFIX", "DOMAIN-KEYWORD", "DOMAIN", "PROCESS-NAME", "IP-CIDR", "GEOSITE", "GEOIP"};
        std::vector<std::string> disp_types;
        disp_types.reserve(raw_types.size());
        for (const auto& rt : raw_types) {
            disp_types.emplace_back(domain::display_rule_type(rt, loc));
        }

        std::vector<std::string> raw_policies{"DIRECT", "REJECT"};
        for (const auto& g : vm.groups) raw_policies.push_back(g.name);
        std::vector<std::string> disp_policies;
        disp_policies.reserve(raw_policies.size());
        for (const auto& pol : raw_policies) {
            disp_policies.push_back(domain::display_policy_name(pol, loc));
        }

        const std::size_t rt_idx = std::min(handles.modal_rule_type_idx, raw_types.size() - 1);
        const std::size_t pol_idx = std::min(handles.modal_rule_policy_idx, raw_policies.size() - 1);

        body.child(Select{"modal-rule-type", disp_types, rt_idx}
                       .h(px(34.0f))
                       .on_select([&handles](std::size_t idx, Window& w, App&) {
                           handles.modal_rule_type_idx = idx;
                           w.refresh();
                       }));
        body.child(TextInput{"modal-rule-payload", handles.modal_primary}
                       .placeholder(std::string{tr("匹配内容")})
                       .h(px(34.0f)));
        body.child(Select{"modal-rule-policy", disp_policies, pol_idx}
                       .h(px(34.0f))
                       .on_select([&handles](std::size_t idx, Window& w, App&) {
                           handles.modal_rule_policy_idx = idx;
                           w.refresh();
                       }));

        footer_right.child(
            div()
                .id("modal-rule-save")
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(20.0f))
                .rounded(px(7.0f))
                .bg(p.accent)
                .cursor_pointer()
                .on_click([id = m.editing_id, rt = raw_types[rt_idx], pol = raw_policies[pol_idx], loc,
                           p_ent = handles.modal_primary, on_save = cbs.on_save_custom_rule, close_panel](
                              const ClickEvent&, Window&, App& a) {
                    const std::string payload = p_ent.valid() ? p_ent.read(a).value() : std::string{};
                    close_panel();
                    if (on_save) {
                        UiCustomRuleRow row;
                        row.id = id;
                        row.rule_type = rt;
                        row.display_rule_type = std::string(domain::display_rule_type(rt, loc));
                        row.payload = payload;
                        row.display_payload = domain::display_rule_payload(rt, payload, loc);
                        row.policy = pol;
                        row.display_policy = domain::display_policy_name(pol, loc);
                        row.enabled = true;
                        on_save(std::move(row));
                    }
                })
                .child(text(tr("保存")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
    } else if (is_yaml) {
        body.child(TextArea{"modal-yaml-area", handles.yaml_override_input}
                       .placeholder("# Mihomo YAML override...")
                       .area_height(px(240.0f)));

        footer_right.child(
            div()
                .id("modal-yaml-save")
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(20.0f))
                .rounded(px(7.0f))
                .bg(p.accent)
                .cursor_pointer()
                .on_click([y_ent = handles.yaml_override_input, on_save = cbs.on_save_yaml_override, close_panel](
                              const ClickEvent&, Window&, App& a) {
                    const std::string val = y_ent.valid() ? y_ent.read(a).value() : std::string{};
                    close_panel();
                    if (on_save) on_save(val);
                })
                .child(text(tr("保存")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
    } else if (is_bypass) {
        body.child(TextArea{"modal-bypass-area", handles.proxy_bypass_input}
                       .placeholder("localhost;127.*;10.*;192.168.*;<local>")
                       .area_height(px(184.0f)));

        footer_left.child(
            div()
                .id("modal-bypass-reset")
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(12.0f))
                .rounded(px(7.0f))
                .bg(p.subtle)
                .border_1()
                .border_color(p.card_b)
                .cursor_pointer()
                .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                .on_click([ent = handles.proxy_bypass_input](const ClickEvent&, Window& w, App& a) {
                    if (ent.valid()) {
                        ent.update(a, [](InputState& s, Context<InputState>& cx) {
                            s.set_value(domain::default_windows_proxy_bypass());
                            cx.notify();
                        });
                    }
                    w.refresh();
                })
                .child(text(tr("重置")).size(px(12.0f)).weight(FontWeight::Medium).color(p.sec).no_wrap()));

        footer_right.child(
            div()
                .id("modal-bypass-save")
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(20.0f))
                .rounded(px(7.0f))
                .bg(p.accent)
                .cursor_pointer()
                .on_click([ent = handles.proxy_bypass_input, on_save = cbs.on_save_proxy_bypass, close_panel](
                              const ClickEvent&, Window&, App& a) {
                    const std::string val = ent.valid() ? ent.read(a).value() : std::string{};
                    close_panel();
                    if (on_save) on_save(val);
                })
                .child(text(tr("保存")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
    } else if (is_tun_scope) {
        const auto dmode = handles.tun_scope_draft_mode;
        const auto dmode_idx = static_cast<std::size_t>(dmode);

        const std::array<std::string_view, 3> scope_lbls{tr("全部"), tr("白名单"), tr("黑名单")};
        const float slot_w = (panel_w - 40.0f - 2.0f - 6.0f - 6.0f) / 3.0f;
        const float scope_thumb_x = animate_float(
            window,
            "__tun_m_seg_x",
            3.0f + static_cast<float>(dmode_idx) * (slot_w + 3.0f),
            std::chrono::milliseconds{160});
        auto scope_bar = div()
                             .relative()
                             .flex()
                             .flex_row()
                             .items_center()
                             .w_full()
                             .h(px(32.0f))
                             .p(px(3.0f))
                             .gap(px(3.0f))
                             .rounded(px(8.0f))
                             .bg(p.subtle)
                             .border_1()
                             .border_color(p.card_b)
                             .child(div()
                                        .absolute()
                                        .left(px(scope_thumb_x))
                                        .top(px(3.0f))
                                        .bottom(px(3.0f))
                                        .w(px(slot_w))
                                        .rounded(px(6.0f))
                                        .bg(p.accent_soft)
                                        .border_1()
                                        .border_color(p.accent_b));
        for (std::uint8_t i = 0; i < 3; ++i) {
            const auto mode_i = static_cast<domain::TunScopeMode>(i);
            const bool act = (dmode == mode_i);
            auto seg = div()
                           .id(ElementId::indexed("tun-m-seg", i))
                           .relative()
                           .flex()
                           .items_center()
                           .justify_center()
                           .flex_1()
                           .h_full()
                           .rounded(px(6.0f))
                           .bg(transparent_black())
                           .cursor_pointer()
                           .on_click([&handles, mode_i](const ClickEvent&, Window& w, App&) {
                               handles.tun_scope_draft_mode = mode_i;
                               w.refresh();
                           })
                           .child(text(scope_lbls[i])
                                      .size(px(12.0f))
                                      .weight(act ? FontWeight::SemiBold : FontWeight::Normal)
                                      .color(act ? p.accent : p.sec)
                                      .no_wrap());
            if (!act) {
                seg.hover([hv = p.card.with_alpha(0.45f)](auto& s) { s.bg(hv); });
            }
            scope_bar.child(std::move(seg));
        }
        body.child(std::move(scope_bar));

        struct TunPresetDef {
            std::string_view id;
            std::string_view label;
            std::vector<domain::TunScopeEntry> entries;
        };
        const std::vector<TunPresetDef> presets = {
            {"git", "git / ssh", {
                {domain::TunScopeEntryKind::Process, "git.exe", ""},
                {domain::TunScopeEntryKind::Process, "ssh.exe", ""},
                {domain::TunScopeEntryKind::Cidr, "140.82.112.0/20", "GitHub SSH"},
            }},
            {"claude", "Claude", {
                {domain::TunScopeEntryKind::Process, "claude.exe", ""},
            }},
            {"tg", "Telegram", {
                {domain::TunScopeEntryKind::Process, "Telegram.exe", ""},
            }},
            {"wegame", "WeGame", {
                {domain::TunScopeEntryKind::Process, "wegame.exe", ""},
            }},
            {"ts", "Tailscale", {
                {domain::TunScopeEntryKind::Process, "tailscaled.exe", ""},
            }},
        };

        auto has_draft_entry = [&](const domain::TunScopeEntry& target) {
            for (const auto& e : handles.tun_scope_draft_entries) {
                if (e.kind == target.kind && domain::iequals(e.value, target.value)) return true;
            }
            return false;
        };

        body.child(text(tr("快捷预设")).size(px(11.0f)).weight(FontWeight::SemiBold).color(p.muted).no_wrap());
        auto chips = div().flex().flex_row().flex_wrap().items_center().gap(px(8.0f));
        for (const auto& pr : presets) {
            bool all_present = !pr.entries.empty();
            for (const auto& e : pr.entries) {
                if (!has_draft_entry(e)) { all_present = false; break; }
            }
            chips.child(
                div()
                    .id("tun-preset-" + std::string(pr.id))
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(5.0f))
                    .h(px(26.0f))
                    .px(px(10.0f))
                    .rounded(px(13.0f))
                    .bg(all_present ? p.accent_soft : p.subtle)
                    .border_1()
                    .border_color(all_present ? p.accent_b : p.card_b)
                    .cursor_pointer()
                    .on_click([&handles, entries = pr.entries, all_present](const ClickEvent&, Window& w, App&) {
                        if (all_present) {
                            std::erase_if(handles.tun_scope_draft_entries, [&](const domain::TunScopeEntry& cur) {
                                for (const auto& t_e : entries) {
                                    if (cur.kind == t_e.kind && domain::iequals(cur.value, t_e.value)) return true;
                                }
                                return false;
                            });
                        } else {
                            for (const auto& add_e : entries) {
                                bool dup = false;
                                for (const auto& cur : handles.tun_scope_draft_entries) {
                                    if (cur.kind == add_e.kind && domain::iequals(cur.value, add_e.value)) {
                                        dup = true;
                                        break;
                                    }
                                }
                                if (!dup) handles.tun_scope_draft_entries.push_back(add_e);
                            }
                        }
                        handles.tun_scope_error.clear();
                        w.refresh();
                    })
                    .child(cicon(all_present ? CIcon::Check : CIcon::Plus, all_present ? p.accent : p.muted, 11.5f))
                    .child(text(pr.label)
                               .size(px(11.5f))
                               .weight(all_present ? FontWeight::SemiBold : FontWeight::Normal)
                               .color(all_present ? p.accent : p.sec)
                               .no_wrap()));
        }
        body.child(std::move(chips));

        auto list_box = div()
                            .id("tun-scope-list-box")
                            .flex()
                            .flex_col()
                            .w_full()
                            .h(px(148.0f))
                            .rounded(px(9.0f))
                            .bg(p.canvas)
                            .border_1()
                            .border_color(p.card_b)
                            .overflow_y_scroll()
                            .track_scroll(handles.tun_scope_scroll);

        if (handles.tun_scope_draft_entries.empty()) {
            list_box.child(
                div()
                    .flex()
                    .items_center()
                    .justify_center()
                    .w_full()
                    .h_full()
                    .child(text(tr("暂无条目，可点击上方快捷预设或下方添加",
                                   "No entries yet — pick a preset or add below"))
                               .size(px(11.5f))
                               .color(p.muted)));
        } else {
            for (std::size_t ei = 0; ei < handles.tun_scope_draft_entries.size(); ++ei) {
                const auto& e = handles.tun_scope_draft_entries[ei];
                const bool is_cidr = (e.kind == domain::TunScopeEntryKind::Cidr);
                auto erow = div()
                                .id(ElementId::indexed("tun-entry-row", ei))
                                .flex()
                                .flex_row()
                                .items_center()
                                .justify_between()
                                .w_full()
                                .h(px(34.0f))
                                .px(px(12.0f))
                                .flex_shrink_0();
                if (ei > 0) erow.border_t_1().border_color(p.div);

                auto left_part = div()
                                     .flex()
                                     .flex_row()
                                     .items_center()
                                     .gap(px(10.0f))
                                     .min_w(px(0.0f))
                                     .child(status_pill(
                                         is_cidr ? tr("网段") : tr("进程"),
                                         is_cidr ? p.ok_bg : p.accent_soft,
                                         is_cidr ? p.ok : p.accent,
                                         is_cidr ? p.ok_b : p.accent_b,
                                         p, false, 20.0f, 7.0f, 5.0f, 10.5f))
                                     .child(text(e.value)
                                                .size(px(12.0f))
                                                .weight(FontWeight::Medium)
                                                .color(p.text)
                                                .no_wrap());
                if (!e.note.empty()) {
                    left_part.child(text(e.note).size(px(11.0f)).color(p.muted).ellipsis());
                }

                erow.child(std::move(left_part))
                    .child(div()
                               .id(ElementId::indexed("tun-entry-del", ei))
                               .flex()
                               .items_center()
                               .justify_center()
                               .w(px(22.0f))
                               .h(px(22.0f))
                               .rounded(px(5.0f))
                               .cursor_pointer()
                               .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                               .on_click([&handles, ei](const ClickEvent&, Window& w, App&) {
                                   if (ei < handles.tun_scope_draft_entries.size()) {
                                       handles.tun_scope_draft_entries.erase(
                                           handles.tun_scope_draft_entries.begin() + static_cast<std::ptrdiff_t>(ei));
                                       w.refresh();
                                   }
                               })
                               .child(cicon(CIcon::Close, p.muted, 12.0f)));
                list_box.child(std::move(erow));
            }
        }
        body.child(std::move(list_box));

        std::vector<std::string> proc_opts;
        proc_opts.emplace_back(tr("运行中进程"));
        for (const auto& pr : vm.running_processes) {
            proc_opts.push_back(pr);
        }

        body.child(
            div()
                .flex()
                .flex_row()
                .items_center()
                .w_full()
                .gap(px(8.0f))
                .child(div()
                           .flex_1()
                           .min_w(px(0.0f))
                           .child(TextInput{"tun-scope-input", handles.tun_scope_input}
                                      .placeholder(std::string{tr("进程名或 IP/CIDR", "Process or IP/CIDR")})
                                      .small()
                                      .h(px(32.0f))))
                .child(div()
                           .w(px(104.0f))
                           .flex_shrink_0()
                           .child(Select{"tun-proc-select", proc_opts, 0}
                                      .small()
                                      .h(px(32.0f))
                                      .on_select([&handles, proc_opts](std::size_t idx, Window& w, App&) {
                                          if (idx > 0 && idx < proc_opts.size()) {
                                              const std::string& pname = proc_opts[idx];
                                              bool dup = false;
                                              for (const auto& cur : handles.tun_scope_draft_entries) {
                                                  if (cur.kind == domain::TunScopeEntryKind::Process &&
                                                      domain::iequals(cur.value, pname)) {
                                                      dup = true;
                                                      break;
                                                  }
                                              }
                                              if (!dup) {
                                                  handles.tun_scope_draft_entries.push_back(
                                                      domain::TunScopeEntry{domain::TunScopeEntryKind::Process, pname, {}});
                                              }
                                              handles.tun_scope_error.clear();
                                              w.refresh();
                                          }
                                      })))
                .child(div()
                           .id("tun-scope-add")
                           .flex()
                           .items_center()
                           .justify_center()
                           .h(px(32.0f))
                           .px(px(14.0f))
                           .flex_shrink_0()
                           .rounded(px(7.0f))
                           .bg(p.accent_soft)
                           .border_1()
                           .border_color(p.accent_b)
                           .cursor_pointer()
                           .on_click([&handles](const ClickEvent&, Window& w, App& a) {
                               if (!handles.tun_scope_input.valid()) return;
                               const std::string raw = handles.tun_scope_input.read(a).value();
                               if (auto parsed = domain::parse_tun_scope_entry(raw)) {
                                   bool dup = false;
                                   for (const auto& cur : handles.tun_scope_draft_entries) {
                                       if (cur.kind == parsed->kind && domain::iequals(cur.value, parsed->value)) {
                                           dup = true;
                                           break;
                                       }
                                   }
                                   if (!dup) handles.tun_scope_draft_entries.push_back(std::move(*parsed));
                                   handles.tun_scope_error.clear();
                                   handles.tun_scope_input.update(a, [](InputState& s, Context<InputState>&) { s.set_value(""); });
                               } else {
                                   handles.tun_scope_error = parsed.error();
                               }
                               w.refresh();
                           })
                           .child(text(tr("添加")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.accent).no_wrap())));

        if (!handles.tun_scope_error.empty()) {
            body.child(text(handles.tun_scope_error).size(px(11.0f)).color(p.danger));
        }

        footer_right.child(
            div()
                .id("modal-tun-scope-save")
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(20.0f))
                .rounded(px(7.0f))
                .bg(p.accent)
                .cursor_pointer()
                .on_click([&handles, on_save = cbs.on_save_tun_scope, close_panel](
                              const ClickEvent&, Window&, App&) {
                    const auto mode_out = handles.tun_scope_draft_mode;
                    const auto entries_out = handles.tun_scope_draft_entries;
                    close_panel();
                    if (on_save) on_save(mode_out, entries_out);
                })
                .child(text(tr("保存")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
    } else if (is_webdav) {
        body.child(div()
                       .flex()
                       .flex_col()
                       .gap(px(4.0f))
                       .child(text(tr("地址", "URL")).size(px(11.0f)).weight(FontWeight::Medium).color(p.sec))
                       .child(TextInput{"modal-webdav-url", handles.modal_primary}
                                  .placeholder("https://dav.example.com/cclash")
                                  .h(px(34.0f))));
        body.child(div()
                       .flex()
                       .flex_col()
                       .gap(px(4.0f))
                       .child(text(tr("账号", "Username")).size(px(11.0f)).weight(FontWeight::Medium).color(p.sec))
                       .child(TextInput{"modal-webdav-user", handles.modal_secondary}
                                  .placeholder(std::string{tr("账号或邮箱", "Username or email")})
                                  .h(px(34.0f))));
        body.child(div()
                       .flex()
                       .flex_col()
                       .gap(px(4.0f))
                       .child(text(tr("密码", "Password")).size(px(11.0f)).weight(FontWeight::Medium).color(p.sec))
                       .child(TextInput{"modal-webdav-pass", handles.modal_tertiary}
                                  .placeholder(std::string{tr("应用专用密码", "App password")})
                                  .password(true)
                                  .h(px(34.0f))));

        if (!m.error_text.empty()) {
            body.child(text(m.error_text).size(px(11.0f)).color(p.danger));
        }

        footer_left.child(
            div()
                .id("modal-webdav-test")
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(12.0f))
                .rounded(px(7.0f))
                .bg(p.subtle)
                .border_1()
                .border_color(p.card_b)
                .cursor_pointer()
                .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                .on_click([p_ent = handles.modal_primary, s_ent = handles.modal_secondary, t_ent = handles.modal_tertiary,
                           on_test = cbs.on_test_webdav_config](const ClickEvent&, Window&, App& a) {
                    if (!on_test) return;
                    const std::string url = p_ent.valid() ? p_ent.read(a).value() : std::string{};
                    const std::string user = s_ent.valid() ? s_ent.read(a).value() : std::string{};
                    const std::string pass = t_ent.valid() ? t_ent.read(a).value() : std::string{};
                    on_test(url, user, pass);
                })
                .child(text(m.busy ? tr("测试中...", "Testing...") : tr("测试", "Test"))
                           .size(px(12.0f))
                           .weight(FontWeight::Medium)
                           .color(p.text)
                           .no_wrap()));
        if (!m.info_text.empty()) {
            footer_left.child(
                div()
                    .flex()
                    .flex_row()
                    .items_center()
                    .gap(px(6.0f))
                    .child(div().w(px(7.0f)).h(px(7.0f)).rounded_full().bg(p.ok))
                    .child(text(m.info_text).size(px(11.5f)).color(p.text).no_wrap()));
        }

        footer_right.child(
            div()
                .id("modal-webdav-save")
                .flex()
                .items_center()
                .justify_center()
                .h(px(32.0f))
                .px(px(20.0f))
                .rounded(px(7.0f))
                .bg(p.accent)
                .cursor_pointer()
                .on_click([p_ent = handles.modal_primary, s_ent = handles.modal_secondary, t_ent = handles.modal_tertiary,
                           on_save = cbs.on_save_webdav_config, close_panel](const ClickEvent&, Window&, App& a) {
                    const std::string url = p_ent.valid() ? p_ent.read(a).value() : std::string{};
                    const std::string user = s_ent.valid() ? s_ent.read(a).value() : std::string{};
                    const std::string pass = t_ent.valid() ? t_ent.read(a).value() : std::string{};
                    close_panel();
                    if (on_save) on_save(url, user, pass);
                })
                .child(text(tr("保存")).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.on_accent).no_wrap()));
    }

    // Non-modal floating card: .occlude() ONLY on this card; NO backdrop!
    return into_any_element(
        div()
            .id("cclash-floating-panel")
            .absolute()
            .left(px(handles.panel_pos_x))
            .top(px(handles.panel_pos_y))
            .flex()
            .flex_col()
            .w(px(panel_w))
            .rounded(px(12.0f))
            .bg(p.card)
            .border_1()
            .border_color(p.accent_b)
            .shadow(t.shadow_sheet())
            .overflow_hidden()
            .opacity(0.25f + 0.75f * modal_p)
            .paint_offset({px(0.0f), px((1.0f - modal_p) * 5.0f)})
            .occlude()
            .child(std::move(header))
            .child(std::move(body))
            .child(div().h(px(1.0f)).w_full().bg(p.div))
            .child(div()
                       .flex()
                       .flex_row()
                       .items_center()
                       .justify_between()
                       .w_full()
                       .px(px(20.0f))
                       .py(px(12.0f))
                       .child(std::move(footer_left))
                       .child(std::move(footer_right))));
}

} // namespace cclash::ui
