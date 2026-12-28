#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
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

namespace cclash::android::views {

namespace {

using namespace cgui;
using namespace cclash::domain;
using cclash::i18n::tr;
namespace w = cclash::android::ui_widgets;

constexpr std::array<std::string_view, 5> kFingerprints{
    "chrome", "firefox", "safari", "ios", "random",
};

std::string next_fingerprint(std::string_view current) {
    for (std::size_t i = 0; i < kFingerprints.size(); ++i) {
        if (kFingerprints[i] == current) return std::string{kFingerprints[(i + 1u) % kFingerprints.size()]};
    }
    return std::string{kFingerprints[0]};
}

LogLevel next_log_level(LogLevel cur) noexcept {
    switch (cur) {
        case LogLevel::Debug:   return LogLevel::Info;
        case LogLevel::Info:    return LogLevel::Warning;
        case LogLevel::Warning: return LogLevel::Error;
        case LogLevel::Error:   return LogLevel::Debug;
    }
    return LogLevel::Info;
}

std::string_view log_level_text(LogLevel lvl) noexcept {
    switch (lvl) {
        case LogLevel::Debug:   return tr("调试");
        case LogLevel::Info:    return tr("信息");
        case LogLevel::Warning: return tr("警告");
        case LogLevel::Error:   return tr("错误");
    }
    return tr("信息");
}

std::string_view region_label(std::string_view code) noexcept {
    if (code == "HK") return tr("香港");
    if (code == "JP") return tr("日本");
    if (code == "SG") return tr("新加坡");
    if (code == "TW") return tr("台湾");
    if (code == "US") return tr("美国");
    if (code == "DE") return tr("德国");
    if (code == "KR") return tr("韩国");
    if (code == "GB") return tr("英国");
    return code;
}

AnyElement value_chevron(std::string_view val, Hsla val_color, const ui::UiPalette& p) {
    auto box = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
    box.child(text(std::string{val}).size(px(12.5f)).weight(FontWeight::SemiBold).color(val_color));
    box.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 14.0f));
    return into_any_element(std::move(box));
}

AnyElement wide_action_btn(
    std::string_view id, std::uint64_t key, std::string_view label,
    Hsla bg, Hsla fg, Hsla border, std::function<void()> on_click,
    std::optional<ui::UiIcon> icon = std::nullopt) {
    auto btn = div().id(id, key).flex().flex_1().flex_row().items_center().justify_center().gap(px(6.0f))
                   .h(px(40.0f)).px(px(12.0f)).rounded(px(20.0f)).bg(bg).border_1().border_color(border)
                   .active([](StyleRefinement& s) { s.opacity(0.84f); })
                   .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    if (icon) btn.child(ui::render_icon(*icon, fg, 14.0f));
    btn.child(text(std::string{label}).size(px(13.0f)).weight(FontWeight::SemiBold).color(fg).ellipsis());
    return into_any_element(std::move(btn));
}

} // namespace

// Artboard 07 Phone 3 — Clean Grouped Advanced Settings List
AnyElement render_advanced_network_subpage(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto& s = vm.settings;
    auto root = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden().bg(p.canvas);

    root.child(w::subpage_header(
        tr("高级设置", "Advanced Settings"), p, ctx.safe_top, [&ctx]() { ctx.navigate_back(); },
        w::status_badge(s.kernel_version.empty() ? std::string("cproxy 1.0.0") : s.kernel_version,
                        p.subtle, p.text_secondary, p.card_border)));

    auto& scroll = ctx.router.scroll_for(MobileRouter::route_key_for_subpage(SubPage::AdvancedNetwork));
    auto body = div().id("adv_net_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false)
                    .px(px(16.0f)).pt(px(8.0f)).pb(px(18.0f));

    auto inner = div().flex().flex_col().w_full().gap(px(12.0f))
                     .paint_offset({px(0.0f), px(ctx.overscroll_y_dp)});

    // 1. 解析与同步 (Artboard 07 Phone 3)
    inner.child(w::section_title(tr("解析与同步", "DNS & Sync"), p));
    auto dns_sync_card = w::card_box(p, 14.0f, 2.0f, 16.0f);

    const std::string dns_sub = std::string{
        vm.dns_page.enhanced_mode == DnsEnhancedMode::FakeIp ? "Fake-IP" : "Redir-Host"} +
        " · " + std::string{tr("DoH 加密解析", "Encrypted DoH")};
    dns_sync_card.child(w::setting_row(
        "adv_entry_dns", 0, tr("智能 DNS", "Smart DNS"), dns_sub, p,
        value_chevron(vm.dns_page.takeover_enabled ? tr("已启用", "On") : tr("关闭", "Off"),
                      vm.dns_page.takeover_enabled ? p.accent : p.muted, p),
        [&ctx]() { ctx.navigate_subpage(SubPage::Dns); }, false));

    const std::string_view sync_val = vm.sync_page.connected ? tr("已连接", "Connected")
                                      : (vm.sync_page.configured ? tr("已配置", "Configured") : tr("未配置", "Off"));
    dns_sync_card.child(w::setting_row(
        "adv_entry_sync", 1, tr("WebDAV 同步", "WebDAV Sync"),
        tr("跨设备配置备份与还原", "Cross-device backup & restore"), p,
        value_chevron(sync_val, vm.sync_page.connected ? p.success : p.text_secondary, p),
        [&ctx]() { ctx.navigate_subpage(SubPage::Sync); }, true));

    const std::string locked = !s.primary_locked_region.empty() ? s.primary_locked_region : s.sticky_target_region;
    dns_sync_card.child(w::setting_row(
        "adv_entry_rl", 2, tr("固定出口地区", "Fixed Exit Region"),
        tr("锁定地区并支持异常自动切换", "Pin exit country with automatic failover"), p,
        value_chevron(locked.empty() ? tr("未启用", "Off") : region_label(locked),
                      locked.empty() ? p.text_secondary : p.accent, p),
        [&ctx, &vm, locked]() {
            RegionLockSheet rl{
                locked,
                vm.settings.region_lock_switch == RegionLockSwitchMode::AutoFastest ? 1 : 0,
                vm.settings.region_lock_exhausted == RegionLockExhaustedPolicy::FallbackOther ? 1 : 0,
                ctx.sort_nodes_by_delay,
                ctx.hide_timeout_nodes,
            };
            ctx.router.open_sheet(std::move(rl));
            if (ctx.request_render) ctx.request_render();
        }, true));
    inner.child(std::move(dns_sync_card));

    // 2. 连接保护 (Artboard 07 Phone 3)
    inner.child(w::section_title(tr("连接保护", "Connection Protection"), p));
    auto prot_card = w::card_box(p, 14.0f, 2.0f, 16.0f);
    prot_card.child(w::setting_row(
        "adv_canary", 0, tr("防断网保护", "Anti-Disconnect Guard"),
        tr("隧道异常时自动维持基础连通", "Protect connectivity on failure"), p,
        w::switch_toggle("adv_canary_sw", 0, s.preflight_canary_enabled, p, [&cbs, on = s.preflight_canary_enabled]() {
            if (cbs.on_set_preflight_canary) cbs.on_set_preflight_canary(!on);
        }), {}, false));
    prot_card.child(w::setting_row(
        "adv_sniff", 1, tr("域名嗅探", "Domain Sniffer"),
        tr("识别 TLS 与 HTTP 目标域名", "Detect TLS & HTTP target domains"), p,
        w::switch_toggle("adv_sniff_sw", 1, s.sniffer_enabled, p, [&cbs, on = s.sniffer_enabled]() {
            if (cbs.on_set_sniffer_enabled) cbs.on_set_sniffer_enabled(!on);
        }), {}, true));
    prot_card.child(w::setting_row(
        "adv_boot", 2, tr("开机自动恢复 VPN", "Restore VPN on Boot"),
        tr("系统重启后自动恢复代理连接", "Auto-restore VPN after reboot"), p,
        w::switch_toggle("adv_boot_sw", 2, s.auto_start, p, [&cbs, on = s.auto_start]() {
            if (cbs.on_set_auto_start) cbs.on_set_auto_start(!on);
        }), {}, true));
    inner.child(std::move(prot_card));

    // 3. 端口与网络参数
    inner.child(w::section_title(tr("端口与网络参数", "Ports & Network"), p));
    auto port_card = w::card_box(p, 14.0f, 2.0f, 16.0f);
    const std::string mixed_str = std::to_string(s.mixed_port);
    port_card.child(w::setting_row(
        "adv_mixed", 0, tr("混合端口"), tr("HTTP + SOCKS5 统一代理端口", "Unified HTTP + SOCKS5 port"),
        p, value_chevron(mixed_str, p.accent, p), [&ctx, mixed_str]() {
            if (ctx.open_prompt) ctx.open_prompt("adv_mixed_port", tr("混合端口"), "1024-65535", mixed_str);
        }, false));
    port_card.child(w::setting_row(
        "adv_lan", 1, tr("允许局域网共享"), tr("允许同网段设备通过本机代理", "Allow LAN devices to connect"),
        p, w::switch_toggle("adv_lan_sw", 1, s.allow_lan, p, [&cbs, on = s.allow_lan]() {
            if (cbs.on_set_allow_lan) cbs.on_set_allow_lan(!on);
        })));

    const std::string socks_str = std::to_string(s.socks_port);
    auto socks_trail = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
    socks_trail.child(w::pill_button(
        "adv_socks_port_btn", 0, socks_str, p.subtle, s.socks_port_enabled ? p.accent : p.text_secondary, p.card_border,
        [&ctx, socks_str]() {
            if (ctx.open_prompt) ctx.open_prompt("adv_socks_port", tr("SOCKS5 端口"), "1024-65535", socks_str);
        }, std::nullopt, 28.0f));
    socks_trail.child(w::switch_toggle("adv_socks_sw", 2, s.socks_port_enabled, p, [&cbs, on = s.socks_port_enabled]() {
        if (cbs.on_set_socks_port_enabled) cbs.on_set_socks_port_enabled(!on);
    }));
    port_card.child(w::setting_row(
        "adv_socks", 2, tr("SOCKS5 端口"), tr("独立 SOCKS5 监听端口", "Dedicated SOCKS5 listener"),
        p, into_any_element(std::move(socks_trail))));

    const std::string http_str = std::to_string(s.http_port);
    auto http_trail = div().flex().flex_row().items_center().gap(px(8.0f)).flex_shrink_0();
    http_trail.child(w::pill_button(
        "adv_http_port_btn", 1, http_str, p.subtle, s.http_port_enabled ? p.accent : p.text_secondary, p.card_border,
        [&ctx, http_str]() {
            if (ctx.open_prompt) ctx.open_prompt("adv_http_port", tr("HTTP 端口"), "1024-65535", http_str);
        }, std::nullopt, 28.0f));
    http_trail.child(w::switch_toggle("adv_http_sw", 3, s.http_port_enabled, p, [&cbs, on = s.http_port_enabled]() {
        if (cbs.on_set_http_port_enabled) cbs.on_set_http_port_enabled(!on);
    }));
    port_card.child(w::setting_row(
        "adv_http", 3, tr("HTTP 端口"), tr("独立 HTTP 监听端口", "Dedicated HTTP listener"),
        p, into_any_element(std::move(http_trail))));

    port_card.child(w::setting_row(
        "adv_ipv6", 4, tr("IPv6 隧道"), tr("启用 IPv6 路由与 DNS 解析", "Enable IPv6 routing & DNS"),
        p, w::switch_toggle("adv_ipv6_sw", 4, s.ipv6_enabled, p, [&cbs, on = s.ipv6_enabled]() {
            if (cbs.on_set_ipv6_enabled) cbs.on_set_ipv6_enabled(!on);
        })));
    port_card.child(w::setting_row(
        "adv_tcp", 5, tr("TCP 并发"), tr("并发连接多个解析 IP 取最快", "Connect parsed IPs concurrently"),
        p, w::switch_toggle("adv_tcp_sw", 5, s.tcp_concurrent, p, [&cbs, on = s.tcp_concurrent]() {
            if (cbs.on_set_tcp_concurrent) cbs.on_set_tcp_concurrent(!on);
        })));
    port_card.child(w::setting_row(
        "adv_ud", 6, tr("真实延迟测试"), tr("计入握手开销的统一延迟测试", "Include handshake latency in tests"),
        p, w::switch_toggle("adv_ud_sw", 6, s.unified_delay, p, [&cbs, on = s.unified_delay]() {
            if (cbs.on_set_unified_delay) cbs.on_set_unified_delay(!on);
        })));
    const std::string fp_cur = s.global_client_fingerprint.empty() ? "chrome" : s.global_client_fingerprint;
    port_card.child(w::setting_row(
        "adv_fp", 7, tr("uTLS 指纹"), tr("点击切换客户端 TLS 指纹", "Tap to cycle uTLS fingerprint"),
        p, w::pill_button("adv_fp_btn", 0, fp_cur, p.accent_soft, p.accent, p.accent_border, [&cbs, fp_cur]() {
            if (cbs.on_set_client_fingerprint) cbs.on_set_client_fingerprint(next_fingerprint(fp_cur));
        }, std::nullopt, 28.0f)));
    port_card.child(w::setting_row(
        "adv_turl", 8, tr("测速地址"), s.test_url,
        p, into_any_element(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f)), [&ctx, url = s.test_url]() {
            if (ctx.open_prompt) ctx.open_prompt("adv_test_url", tr("测速地址"), "https://...", url);
        }));
    inner.child(std::move(port_card));

    // 4. 内核与系统
    inner.child(w::section_title(tr("内核与系统", "Core & System"), p));
    auto tun_card = w::card_box(p, 14.0f, 6.0f, 16.0f);
    auto stack_row = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full().py(px(8.0f));
    stack_row.child(text(std::string{tr("网络栈")}).size(px(13.5f)).weight(FontWeight::Medium).color(p.text));
    const std::array<std::string_view, 3> stack_labels{{"Mixed", "System", "gVisor"}};
    std::size_t stack_idx = 0;
    if (s.tun_stack == TunStack::System) stack_idx = 1;
    else if (s.tun_stack == TunStack::GVisor) stack_idx = 2;
    auto stack_wrap = div().w(px(196.0f)).flex_shrink_0();
    stack_wrap.child(w::segmented_control(
        "adv_stack_seg", stack_labels, stack_idx, p, ctx,
        [&cbs](std::size_t idx) {
            if (!cbs.on_set_tun_stack) return;
            if (idx == 0) cbs.on_set_tun_stack(TunStack::Mixed);
            else if (idx == 1) cbs.on_set_tun_stack(TunStack::System);
            else cbs.on_set_tun_stack(TunStack::GVisor);
        },
        32.0f, 10.0f, 11.5f));
    stack_row.child(std::move(stack_wrap));
    tun_card.child(std::move(stack_row));

    const std::string mtu_str = std::to_string(s.tun_mtu);
    tun_card.child(w::setting_row(
        "adv_mtu", 0, tr("TUN MTU", "TUN MTU"), tr("虚拟网卡最大传输单元", "Virtual interface MTU (1280-9000)"),
        p, value_chevron(mtu_str, p.accent, p), [&ctx, mtu_str]() {
            if (ctx.open_prompt) ctx.open_prompt("adv_tun_mtu", tr("网卡 MTU"), "1280-9000", mtu_str);
        }));
    tun_card.child(w::setting_row(
        "adv_log", 1, tr("日志级别"), tr("点击切换内核日志详细度", "Tap to cycle kernel log verbosity"),
        p, w::pill_button("adv_log_btn", 0, log_level_text(s.core_log_level), p.subtle, p.text, p.card_border,
                          [&cbs, cur = s.core_log_level]() {
                              if (cbs.on_set_core_log_level) cbs.on_set_core_log_level(next_log_level(cur));
                          }, std::nullopt, 28.0f)));
    tun_card.child(w::setting_row(
        "adv_geo", 2, tr("分流数据库"), s.geo_version,
        p, w::pill_button("adv_geo_btn", 0, tr("更新"), p.accent_soft, p.accent, p.accent_border, [&cbs]() {
            if (cbs.on_update_geodata) cbs.on_update_geodata();
        }, ui::UiIcon::Refresh, 28.0f)));
    tun_card.child(w::setting_row(
        "adv_yaml", 3, tr("全局 YAML 覆写"),
        s.global_yaml_override.empty() ? tr("点击编辑附加 YAML 片段", "Tap to edit extra YAML snippet")
                                       : tr("已配置自定义覆写", "Custom YAML override active"),
        p, into_any_element(ui::render_icon(ui::UiIcon::EditPen, p.accent, 15.0f)), [&ctx, cur = s.global_yaml_override]() {
            if (ctx.open_prompt) ctx.open_prompt("adv_yaml_override", tr("全局 YAML 覆写"), "key: value", cur);
        }));
    tun_card.child(w::setting_row(
        "adv_keepalive", 4, tr("后台保活与更新", "Keep-Alive & Updates"),
        tr("电池优化白名单 · 自动检查版本", "Battery optimization & app updates"),
        p, into_any_element(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f)),
        [&ctx]() { ctx.navigate_subpage(SubPage::SystemIntegration); }));
    inner.child(std::move(tun_card));

    body.child(std::move(inner));
    root.child(std::move(body));

    // Bottom Actions Bar
    auto foot = div().flex().flex_row().items_center().gap(px(10.0f)).w_full()
                    .px(px(16.0f)).pt(px(10.0f)).pb(px(std::max(14.0f, ctx.safe_bottom + 8.0f)))
                    .bg(p.canvas).border_t_1().border_color(p.divider).flex_shrink_0();
    foot.child(wide_action_btn("adv_reset", 0, tr("恢复默认"), p.subtle, p.text, p.card_border, [&cbs]() {
        if (cbs.on_set_mixed_port) cbs.on_set_mixed_port(7897);
        if (cbs.on_set_allow_lan) cbs.on_set_allow_lan(false);
        if (cbs.on_set_socks_port_enabled) cbs.on_set_socks_port_enabled(false);
        if (cbs.on_set_http_port_enabled) cbs.on_set_http_port_enabled(false);
        if (cbs.on_set_ipv6_enabled) cbs.on_set_ipv6_enabled(false);
        if (cbs.on_set_tcp_concurrent) cbs.on_set_tcp_concurrent(true);
        if (cbs.on_set_unified_delay) cbs.on_set_unified_delay(true);
        if (cbs.on_set_client_fingerprint) cbs.on_set_client_fingerprint("chrome");
        if (cbs.on_set_tun_stack) cbs.on_set_tun_stack(TunStack::GVisor);
        if (cbs.on_set_tun_mtu) cbs.on_set_tun_mtu(9000);
        if (cbs.on_set_core_log_level) cbs.on_set_core_log_level(LogLevel::Info);
    }));
    foot.child(wide_action_btn("adv_apply", 1, tr("应用并重启内核"), p.accent, p.on_accent, p.accent, [&cbs]() {
        if (cbs.on_start_core) cbs.on_start_core();
        else if (cbs.on_toggle_vpn_core) cbs.on_toggle_vpn_core();
    }, ui::UiIcon::Restart));
    root.child(std::move(foot));
    return into_any_element(std::move(root));
}

} // namespace cclash::android::views
