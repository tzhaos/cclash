#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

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

namespace cclash::android::views {

namespace {

using namespace cgui;
using namespace cclash::domain;
using cclash::i18n::tr;
namespace w = cclash::android::ui_widgets;

constexpr std::uint32_t kDefaultAccentHex = 0x2563EB;
constexpr std::array<std::uint32_t, 8> kAccentSwatches{
    0x2563EB, 0x6366F1, 0x06B6D4, 0x10B981, 0xF59E0B, 0xF43F5E, 0x7C3AED, 0x475569,
};

std::string build_packages_json(const std::vector<TunScopeEntry>& entries) {
    std::string out = "[";
    bool first = true;
    for (const auto& entry : entries) {
        if (entry.kind != TunScopeEntryKind::Process || entry.value.empty()) continue;
        if (!first) out.push_back(',');
        first = false;
        out.push_back('"');
        for (const char ch : entry.value) {
            if (ch == '"' || ch == '\\') out.push_back('\\');
            out.push_back(ch);
        }
        out.push_back('"');
    }
    out.push_back(']');
    return out;
}

AnyElement wide_btn(
    std::string_view id, std::uint64_t key, std::string_view label,
    Hsla bg, Hsla fg, Hsla border, std::function<void()> on_click) {
    auto btn = div().id(id, key).flex().flex_1().items_center().justify_center()
                   .h(px(38.0f)).px(px(12.0f)).rounded(px(19.0f)).bg(bg).border_1().border_color(border)
                   .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    btn.child(text(std::string{label}).size(px(12.5f)).weight(FontWeight::SemiBold).color(fg).ellipsis());
    return into_any_element(std::move(btn));
}

AnyElement module_tile(
    std::string_view id, std::uint64_t key, ui::UiIcon icon,
    std::string_view title, std::string_view subtitle,
    const ui::UiPalette& p, std::function<void()> on_click) {
    auto badge = div().flex().items_center().justify_center()
                     .w(px(32.0f)).h(px(32.0f)).rounded(px(10.0f)).bg(p.accent_soft);
    badge.child(ui::render_icon(icon, p.accent, 16.0f));
    auto top = div().flex().flex_row().items_center().justify_between().w_full();
    top.child(std::move(badge));
    top.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 14.0f));
    auto tile = div().id(id, key).flex().flex_col().flex_1().min_w_0().gap(px(6.0f))
                    .px(px(13.0f)).py(px(11.0f)).rounded(px(14.0f)).bg(p.card).border_1().border_color(p.card_border)
                    .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    tile.child(std::move(top));
    tile.child(text(std::string{title}).size(px(13.5f)).weight(FontWeight::SemiBold).color(p.text).ellipsis());
    tile.child(text(std::string{subtitle}).size(px(11.0f)).color(p.text_secondary).ellipsis());
    return into_any_element(std::move(tile));
}

AnyElement quick_op_button(
    std::string_view id, std::uint64_t key, ui::UiIcon icon,
    std::string_view label, std::string_view badge_text,
    const ui::UiPalette& p, std::function<void()> on_click) {
    auto icon_row = div().flex().flex_row().items_center().justify_center().gap(px(3.0f));
    icon_row.child(ui::render_icon(icon, p.accent, 16.0f));
    if (!badge_text.empty()) {
        auto dot = div().px(px(5.0f)).py(px(1.0f)).rounded(px(999.0f)).bg(p.accent_soft);
        dot.child(text(std::string{badge_text}).size(px(9.5f)).weight(FontWeight::Bold).color(p.accent));
        icon_row.child(std::move(dot));
    }
    auto btn = div().id(id, key).flex().flex_col().flex_1().min_w_0().items_center().justify_center()
                   .gap(px(5.0f)).py(px(10.0f)).px(px(4.0f)).rounded(px(12.0f)).bg(p.card).border_1().border_color(p.card_border)
                   .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    btn.child(std::move(icon_row));
    btn.child(text(std::string{label}).size(px(11.0f)).weight(FontWeight::Medium).color(p.text).ellipsis());
    return into_any_element(std::move(btn));
}

AnyElement appearance_segment_bar(const ui::WorkbenchState& vm, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const std::array<std::pair<AppearanceMode, std::string_view>, 3> opts{{
        {AppearanceMode::Light, tr("浅色")}, {AppearanceMode::Dark, tr("深色")}, {AppearanceMode::System, tr("跟随系统")},
    }};
    auto seg = div().flex().flex_row().items_center().w_full().gap(px(4.0f)).p(px(4.0f)).rounded(px(11.0f)).bg(p.subtle);
    for (std::size_t i = 0; i < opts.size(); ++i) {
        const bool active = (vm.settings.appearance_mode == opts[i].first);
        auto item = div().id("set_appear", static_cast<std::uint64_t>(i))
                        .flex().flex_1().items_center().justify_center().h(px(32.0f)).rounded(px(8.0f))
                        .bg(active ? p.card : hsla(0.0f, 0.0f, 0.0f, 0.0f))
                        .on_click([&ctx, m = opts[i].first](const ClickEvent&, Window&, App&) {
                            if (ctx.set_appearance) ctx.set_appearance(m);
                        });
        if (active) item.border_1().border_color(p.card_border);
        item.child(text(std::string{opts[i].second}).size(px(12.0f))
                       .weight(active ? FontWeight::SemiBold : FontWeight::Normal).color(active ? p.accent : p.text_secondary));
        seg.child(std::move(item));
    }
    return into_any_element(std::move(seg));
}

std::string per_app_summary(const ui::WorkbenchState& vm) {
    const std::uint32_t cnt = vm.settings.tun_scope_count > 0
                                  ? vm.settings.tun_scope_count
                                  : static_cast<std::uint32_t>(vm.tun_scope_entries.size());
    if (vm.settings.tun_scope_mode == TunScopeMode::Whitelist) return std::string{tr("白名单")} + " · " + std::to_string(cnt);
    if (vm.settings.tun_scope_mode == TunScopeMode::Blacklist) return std::string{tr("黑名单")} + " · " + std::to_string(cnt);
    return std::string{tr("全部应用", "All Apps")};
}

AnyElement build_update_card(const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    std::string status_text = vm.settings.app_version;
    std::string btn_label{tr("检查更新")};
    bool is_primary = false;
    std::function<void()> action = [&cbs]() { if (cbs.on_check_update) cbs.on_check_update(); };

    std::visit([&](const auto& st) {
        using T = std::decay_t<decltype(st)>;
        if constexpr (std::is_same_v<T, update_state::Checking>) {
            status_text = btn_label = std::string{tr("检查中...")};
        } else if constexpr (std::is_same_v<T, update_state::UpToDate>) {
            status_text = vm.settings.app_version + " · " + std::string{tr("已是最新")};
        } else if constexpr (std::is_same_v<T, update_state::Available>) {
            status_text = std::string{tr("发现新版本")} + " " + st.info.version;
            btn_label = std::string{tr("下载更新")};
            is_primary = true;
            action = [&cbs]() { if (cbs.on_start_update_download) cbs.on_start_update_download(); };
        } else if constexpr (std::is_same_v<T, update_state::Downloading>) {
            int pct_v = ctx.update_download_percent;
            if (pct_v < 0 && st.total > 0) pct_v = static_cast<int>((st.downloaded * 100u) / st.total);
            status_text = std::string{tr("正在下载更新")} +
                          (pct_v >= 0 ? (" " + std::to_string(std::clamp(pct_v, 0, 100)) + "%") : std::string{});
            btn_label = std::string{tr("取消下载")};
            action = [&cbs]() { if (cbs.on_cancel_update_download) cbs.on_cancel_update_download(); };
        } else if constexpr (std::is_same_v<T, update_state::Ready>) {
            status_text = std::string{tr("更新已就绪")} + " · " + st.info.version;
            btn_label = std::string{tr("立即安装")};
            is_primary = true;
            const std::string apk = st.installer_path.string();
            action = [&cbs, &ctx, apk]() {
                if (cbs.on_install_update_now) cbs.on_install_update_now();
                else if (ctx.host.install_apk && !apk.empty()) ctx.host.install_apk(apk);
            };
        } else if constexpr (std::is_same_v<T, update_state::Failed>) {
            status_text = st.message.empty() ? std::string{tr("更新失败")} : st.message;
            btn_label = std::string{tr("重试")};
        }
    }, vm.settings.update_state);

    auto card = w::card_box(p, 14.0f, 4.0f, 14.0f);
    auto btn = w::pill_button("sys_upd_btn", 0, btn_label, is_primary ? p.accent : p.subtle,
                              is_primary ? p.on_accent : p.text, is_primary ? p.accent : p.card_border,
                              std::move(action), ui::UiIcon::UpdateArrow, 30.0f);
    card.child(w::setting_row("sys_upd_row", 0, tr("软件版本"), status_text, p, std::move(btn), {}, false));
    return into_any_element(std::move(card));
}

} // namespace

AnyElement render_settings_tab(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto root = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden();
    auto ver_pill = w::status_badge(
        vm.kernel_version.empty()
            ? (vm.settings.kernel_version.empty() ? std::string("cproxy 1.0.0") : vm.settings.kernel_version)
            : vm.kernel_version,
        p.subtle, p.text_secondary, p.card_border);
    root.child(w::tab_header(tr("设置"), p, ctx.safe_top, std::move(ver_pill), true));

    auto& scroll = ctx.router.scroll_for(MobileRouter::route_key_for_tab(MainTab::Settings));
    auto body = div().id("settings_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false)
                    .px(px(14.0f)).py(px(12.0f)).gap(px(10.0f));

    // 2x2 Module Grid
    const std::string prof_sub = vm.active_profile_name.empty()
                                     ? (std::to_string(vm.profiles.size()) + " " + std::string{tr("订阅")})
                                     : vm.active_profile_name;
    const std::string dns_sub = std::string{
        vm.dns_page.enhanced_mode == DnsEnhancedMode::FakeIp ? "Fake-IP" : "Redir-Host"} +
        " · " + std::to_string(vm.dns_page.domestic.size() + vm.dns_page.overseas.size());
    const std::string sync_sub = vm.sync_page.connected ? std::string{tr("已连接", "Connected")}
                                 : (vm.sync_page.configured ? std::string{tr("已配置", "Configured")}
                                                            : std::string{tr("未配置")});
    auto grid1 = div().flex().flex_row().w_full().gap(px(10.0f));
    grid1.child(module_tile("set_mod_prof", 0, ui::UiIcon::Profiles, tr("订阅管理", "Profiles"), prof_sub, p,
                            [&ctx]() { ctx.navigate_subpage(SubPage::Profiles); }));
    grid1.child(module_tile("set_mod_dns", 1, ui::UiIcon::Dns, tr("智能 DNS", "Smart DNS"), dns_sub, p,
                            [&ctx]() { ctx.navigate_subpage(SubPage::Dns); }));
    body.child(std::move(grid1));

    auto grid2 = div().flex().flex_row().w_full().gap(px(10.0f));
    grid2.child(module_tile("set_mod_sync", 2, ui::UiIcon::Sync, tr("WebDAV 同步", "WebDAV Sync"), sync_sub, p,
                            [&ctx]() { ctx.navigate_subpage(SubPage::Sync); }));
    const int scope_mode = static_cast<int>(vm.settings.tun_scope_mode);
    const std::string pkgs_json = build_packages_json(vm.tun_scope_entries);
    grid2.child(module_tile("set_mod_apps", 3, ui::UiIcon::Apps, tr("分应用代理"), per_app_summary(vm), p,
                            [&ctx, scope_mode, pkgs_json]() {
                                if (ctx.host.open_per_app_picker) ctx.host.open_per_app_picker(scope_mode, pkgs_json);
                            }));
    body.child(std::move(grid2));

    // 4-button Quick Ops Strip
    auto ops = div().flex().flex_row().w_full().gap(px(8.0f));
    ops.child(quick_op_button("set_op_stats", 0, ui::UiIcon::Stats, tr("统计"), {}, p, [&ctx]() { ctx.navigate_subpage(SubPage::Stats); }));
    ops.child(quick_op_button("set_op_conns", 1, ui::UiIcon::Connections, tr("连接"), std::to_string(vm.active_connections_count), p,
                              [&ctx]() { ctx.navigate_subpage(SubPage::Connections); }));
    ops.child(quick_op_button("set_op_diag", 2, ui::UiIcon::Diagnostics, tr("诊断日志", "Diag & Logs"), {}, p,
                              [&ctx]() { ctx.navigate_subpage(SubPage::DiagnosticsLogs); }));
    ops.child(quick_op_button("set_op_sys", 3, ui::UiIcon::Tile, tr("系统集成", "System"), {}, p,
                              [&ctx]() { ctx.navigate_subpage(SubPage::SystemIntegration); }));
    body.child(std::move(ops));

    // Prominent Advanced Network & Core Card
    const std::string adv_sub = ":" + std::to_string(vm.settings.mixed_port) +
                                " · IPv6 " + std::string{vm.settings.ipv6_enabled ? tr("开", "On") : tr("关")} +
                                " · " + std::string{tr("中文", "EN")};
    auto adv_card = w::card_box(p, 14.0f, 12.0f, 14.0f);
    auto adv_row = div().id("set_adv_card").flex().flex_row().items_center().justify_between().gap(px(10.0f)).w_full()
                       .on_click([&ctx](const ClickEvent&, Window&, App&) { ctx.navigate_subpage(SubPage::AdvancedNetwork); });
    auto adv_ico = div().flex().items_center().justify_center().w(px(36.0f)).h(px(36.0f)).rounded(px(10.0f)).bg(p.accent_soft).flex_shrink_0();
    adv_ico.child(ui::render_icon(ui::UiIcon::Settings, p.accent, 18.0f));
    auto adv_txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    adv_txt.child(text(std::string{tr("高级网络与内核")}).size(px(14.0f)).weight(FontWeight::SemiBold).color(p.text));
    adv_txt.child(text(adv_sub).size(px(11.5f)).color(p.text_secondary).ellipsis());
    adv_row.child(std::move(adv_ico));
    adv_row.child(std::move(adv_txt));
    adv_row.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 16.0f));
    adv_card.child(std::move(adv_row));
    body.child(std::move(adv_card));

    // Appearance & Quick Switches Card
    auto pref = w::card_box(p, 14.0f, 10.0f, 14.0f);
    pref.gap(px(8.0f));
    pref.child(text(std::string{tr("外观模式")}).size(px(12.5f)).weight(FontWeight::SemiBold).color(p.text_secondary));
    pref.child(appearance_segment_bar(vm, ctx));
    pref.child(w::setting_row("set_sw_canary", 0, tr("防断网保护"), tr("切换或异常时自动保护连通性", "Protect connectivity on failure"),
                              p, w::switch_toggle("sw_canary_t", 0, vm.settings.preflight_canary_enabled, p,
                                                  [&cbs, on = vm.settings.preflight_canary_enabled]() {
                                                      if (cbs.on_set_preflight_canary) cbs.on_set_preflight_canary(!on);
                                                  })));
    pref.child(w::setting_row("set_sw_sniff", 1, tr("域名嗅探"), tr("自动识别 TLS / HTTP 流量域名", "Detect TLS / HTTP domains"),
                              p, w::switch_toggle("sw_sniff_t", 1, vm.settings.sniffer_enabled, p,
                                                  [&cbs, on = vm.settings.sniffer_enabled]() {
                                                      if (cbs.on_set_sniffer_enabled) cbs.on_set_sniffer_enabled(!on);
                                                  })));
    const std::string locked = !vm.settings.primary_locked_region.empty()
                                   ? vm.settings.primary_locked_region : vm.settings.sticky_target_region;
    auto reg_trail = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
    reg_trail.child(w::status_badge(locked.empty() ? tr("未启用") : std::string_view{locked},
                                    locked.empty() ? p.subtle : p.accent_soft, locked.empty() ? p.text_secondary : p.accent,
                                    locked.empty() ? p.card_border : p.accent_border));
    reg_trail.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 14.0f));
    pref.child(w::setting_row("set_region_lock", 2, tr("固定地区"), tr("锁定出口国家与故障切换策略", "Pin exit country and failover"),
                              p, into_any_element(std::move(reg_trail)), [&ctx, &vm, locked]() {
                                  RegionLockSheet s{locked, vm.settings.region_lock_switch == RegionLockSwitchMode::AutoFastest ? 1 : 0,
                                                    vm.settings.region_lock_exhausted == RegionLockExhaustedPolicy::FallbackOther ? 1 : 0,
                                                    ctx.sort_nodes_by_delay, ctx.hide_timeout_nodes};
                                  ctx.router.open_sheet(std::move(s));
                                  if (ctx.request_render) ctx.request_render();
                              }));
    body.child(std::move(pref));
    root.child(std::move(body));
    return into_any_element(std::move(root));
}

AnyElement render_system_integration_subpage(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto root = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden();
    root.child(w::subpage_header(tr("系统集成与外观", "System & Appearance"), p, ctx.safe_top,
                                 [&ctx]() { ctx.navigate_back(); }, w::status_badge("Android", p.accent_soft, p.accent, p.accent_border)));

    auto& scroll = ctx.router.scroll_for(MobileRouter::route_key_for_subpage(SubPage::SystemIntegration));
    auto body = div().id("sys_int_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false)
                    .px(px(14.0f)).py(px(12.0f)).gap(px(10.0f));

    // Quick Settings Tile Live Preview
    body.child(w::section_title(tr("快捷设置磁贴"), p));
    auto qs_card = w::card_box(p, 12.0f, 12.0f, 14.0f);
    auto qs_row = div().flex().flex_row().w_full().gap(px(10.0f));
    auto make_qs = [&](Hsla bg, Hsla fg, Hsla bd, std::string_view sub) {
        auto tile = div().flex().flex_row().flex_1().min_w_0().items_center().gap(px(8.0f))
                        .px(px(12.0f)).py(px(10.0f)).rounded(px(16.0f)).bg(bg).border_1().border_color(bd);
        tile.child(ui::render_icon(ui::UiIcon::Power, fg, 16.0f));
        auto t = div().flex().flex_col().min_w_0();
        t.child(text("cclash").size(px(12.0f)).weight(FontWeight::Bold).color(fg));
        t.child(text(std::string{sub}).size(px(10.5f)).color(fg).ellipsis());
        tile.child(std::move(t));
        return into_any_element(std::move(tile));
    };
    qs_row.child(make_qs(p.accent, p.on_accent, p.accent, vm.exit_node_name.empty() ? tr("运行中") : std::string_view{vm.exit_node_name}));
    qs_row.child(make_qs(p.subtle, p.text_secondary, p.card_border, tr("待机")));
    qs_card.child(std::move(qs_row));
    body.child(std::move(qs_card));

    // Persistent Foreground Notification Preview
    body.child(w::section_title(tr("常驻前台通知"), p));
    auto notif = w::card_box(p, 13.0f, 12.0f, 14.0f);
    notif.gap(px(10.0f));
    auto n_top = div().flex().flex_row().items_center().gap(px(10.0f)).w_full();
    n_top.child(ui::brand_badge(p.accent, p.on_accent, 34.0f));
    auto n_txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    n_txt.child(text("cclash · " + std::string{vm.core_running ? tr("运行中") : tr("待机")}).size(px(13.0f)).weight(FontWeight::Bold).color(p.text));
    n_txt.child(text(vm.download_speed + " / " + vm.upload_speed + " · " + std::to_string(vm.active_connections_count) + " " + std::string{tr("活动")})
                    .size(px(11.0f)).color(p.text_secondary).ellipsis());
    n_top.child(std::move(n_txt));
    notif.child(std::move(n_top));
    auto n_acts = div().flex().flex_row().items_center().gap(px(8.0f));
    n_acts.child(w::pill_button("sys_notif_toggle", 0, vm.core_running ? tr("暂停") : tr("启动内核"), p.accent_soft, p.accent, p.accent_border,
                                [&cbs]() { if (cbs.on_toggle_vpn_core) cbs.on_toggle_vpn_core(); },
                                vm.core_running ? ui::UiIcon::Pause : ui::UiIcon::Play, 28.0f));
    n_acts.child(w::pill_button("sys_notif_nodes", 1, tr("切换节点", "Switch Node"), p.subtle, p.text_secondary, p.card_border,
                                [&ctx]() { ctx.navigate_tab(MainTab::Nodes); }, ui::UiIcon::Nodes, 28.0f));
    notif.child(std::move(n_acts));
    body.child(std::move(notif));

    // 8 Live Interactive Accent Color Dots
    body.child(w::section_title(tr("主题强调色"), p));
    auto acc_card = w::card_box(p, 12.0f, 12.0f, 14.0f);
    auto dots = div().flex().flex_row().flex_wrap().items_center().justify_between().gap(px(8.0f)).w_full();
    const std::uint32_t cur_hex = ctx.accent_hex == 0 ? kDefaultAccentHex : ctx.accent_hex;
    for (std::size_t i = 0; i < kAccentSwatches.size(); ++i) {
        const std::uint32_t sw = kAccentSwatches[i];
        const bool sel = (cur_hex == sw);
        const Hsla chk_fg = (sw == 0x06B6D4 || sw == 0x10B981 || sw == 0xF59E0B) ? hex(0x111318) : white();
        auto ring = div().id("sys_accent_dot", static_cast<std::uint64_t>(i))
                        .flex().items_center().justify_center().w(px(34.0f)).h(px(34.0f)).rounded(px(17.0f))
                        .border_1().border_color(sel ? hex(sw) : hsla(0.0f, 0.0f, 0.0f, 0.0f))
                        .on_click([&ctx, sw](const ClickEvent&, Window&, App&) { if (ctx.set_accent) ctx.set_accent(sw); });
        auto dot = div().flex().items_center().justify_center().w(px(26.0f)).h(px(26.0f)).rounded(px(13.0f)).bg(hex(sw));
        if (sel) dot.child(ui::render_icon(ui::UiIcon::Check, chk_fg, 13.0f));
        ring.child(std::move(dot));
        dots.child(std::move(ring));
    }
    acc_card.child(std::move(dots));
    body.child(std::move(acc_card));

    // App Update Status, Battery Keep-Alive & Reopen OOBE
    body.child(build_update_card(vm, cbs, ctx));
    auto sys_card = w::card_box(p, 14.0f, 4.0f, 14.0f);
    sys_card.child(w::setting_row("sys_battery", 0, tr("后台防杀保活"), tr("忽略电池优化以防止断连", "Ignore battery optimization for VPN"),
                                  p, w::status_badge(ctx.battery_exempt ? tr("已豁免", "Exempt") : tr("未豁免", "Restricted"),
                                                     ctx.battery_exempt ? p.success_bg : p.warn_bg, ctx.battery_exempt ? p.success : p.warn,
                                                     ctx.battery_exempt ? p.success_border : p.warning_border),
                                  [&ctx]() { if (ctx.host.ui_action) ctx.host.ui_action("battery", 0); }, false));
    sys_card.child(w::setting_row("sys_onboarding", 1, tr("重新查看引导"), tr("语言、订阅导入与保护偏好", "Language, import & protection setup"),
                                  p, into_any_element(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f)),
                                  [&ctx]() { ctx.onboarding_step = 0; ctx.navigate_subpage(SubPage::Welcome); }, true));
    body.child(std::move(sys_card));
    root.child(std::move(body));

    auto foot = div().flex().flex_row().items_center().gap(px(10.0f)).w_full()
                    .px(px(14.0f)).pt(px(10.0f)).pb(px(std::max(14.0f, ctx.safe_bottom + 8.0f)))
                    .bg(p.titlebar).border_t_1().border_color(p.divider);
    foot.child(wide_btn("sys_reset_acc", 0, tr("恢复默认"), p.subtle, p.text, p.card_border,
                        [&ctx]() { if (ctx.set_accent) ctx.set_accent(kDefaultAccentHex); }));
    foot.child(wide_btn("sys_save_acc", 1, tr("保存外观设置", "Save Appearance"), p.accent, p.on_accent, p.accent,
                        [&ctx]() { ctx.navigate_back(); }));
    root.child(std::move(foot));
    return into_any_element(std::move(root));
}

} // namespace cclash::android::views
