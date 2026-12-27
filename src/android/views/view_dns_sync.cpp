#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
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
using namespace ui_widgets;
using cclash::i18n::tr;

[[nodiscard]] AnyElement render_dns_upstream_section(
    std::string_view title,
    std::string_view prompt_id,
    std::string_view prompt_title,
    std::string_view prompt_hint,
    std::uint64_t key_base,
    const std::vector<ui::UiDnsUpstreamRow>& rows,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto wrap = div().flex().flex_col().w_full().gap(px(6.0f));

    auto hdr = div().flex().flex_row().items_center().justify_between().w_full().px(px(4.0f));
    hdr.child(text(std::string{title}).size(px(12.0f)).weight(FontWeight::Bold).color(p.text_secondary));
    hdr.child(pill_button(
        "dns_add_up", key_base, tr("添加"), p.accent_soft, p.accent, p.accent_border,
        [pid = std::string{prompt_id}, pt = std::string{prompt_title}, ph = std::string{prompt_hint}, &ctx]() {
            if (ctx.open_prompt) ctx.open_prompt(pid, pt, ph, {});
        },
        ui::UiIcon::Plus, 26.0f));
    wrap.child(std::move(hdr));

    auto card = card_box(p, 13.0f, 4.0f, 14.0f);
    if (rows.empty()) {
        card.child(div().py(px(12.0f)).child(text(std::string{tr("未配置")}).size(px(12.0f)).color(p.muted)));
    } else {
        for (std::size_t i = 0; i < rows.size(); ++i) {
            const auto& r = rows[i];
            auto row = div().id("dns_up_row", key_base + i)
                           .flex().flex_row().items_center().justify_between().gap(px(8.0f))
                           .w_full().py(px(10.0f));
            if (i > 0) row.border_t_1().border_color(p.divider);

            auto info = div().flex().flex_col().flex_1().min_w_0().gap(px(3.0f));
            auto top = div().flex().flex_row().items_center().gap(px(6.0f)).min_w_0();
            top.child(text(r.name).size(px(13.0f)).weight(FontWeight::SemiBold).color(p.text).ellipsis());
            if (!r.protocol_tag.empty()) top.child(status_badge(r.protocol_tag, p.subtle, p.text_secondary, p.card_border));
            if (r.polluted) top.child(status_badge(tr("受污染"), p.danger_bg, p.danger, p.danger_border));
            info.child(std::move(top));
            info.child(text(r.address).font_family(p.font_mono).size(px(10.5f)).color(p.muted).ellipsis());
            row.child(std::move(info));

            auto right = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
            std::string lat_str = "--";
            Hsla lat_fg = p.muted, lat_bg = p.subtle, lat_bd = p.card_border;
            if (r.probing) {
                lat_str = "..."; lat_fg = p.accent; lat_bg = p.accent_soft; lat_bd = p.accent_border;
            } else if (r.delay_ms > 0) {
                lat_str = std::to_string(r.delay_ms) + " ms";
                if (r.delay_ms < 120) { lat_fg = p.success; lat_bg = p.success_bg; lat_bd = p.success_border; }
                else if (r.delay_ms < 300) { lat_fg = p.warn; lat_bg = p.warn_bg; lat_bd = p.warning_border; }
                else { lat_fg = p.danger; lat_bg = p.danger_bg; lat_bd = p.danger_border; }
            } else if (r.delay_ms < 0) {
                lat_str = std::string{tr("超时")};
                lat_fg = p.danger; lat_bg = p.danger_bg; lat_bd = p.danger_border;
            }
            right.child(status_badge(lat_str, lat_bg, lat_fg, lat_bd));

            if (!r.builtin) {
                auto del = div().id("dns_del_up", key_base + i)
                               .flex().items_center().justify_center()
                               .w(px(28.0f)).h(px(28.0f)).rounded(px(8.0f))
                               .bg(p.danger_bg).border_1().border_color(p.danger_border)
                               .on_click([rid = r.id, cb = cbs.on_dns_remove_upstream](const ClickEvent& ev, Window&, App&) {
                                   ev.stop_propagation();
                                   if (cb) cb(rid);
                               });
                del.child(ui::render_icon(ui::UiIcon::Trash, p.danger, 13.0f));
                right.child(std::move(del));
            }
            right.child(switch_toggle(
                "dns_sw_up", key_base + i, r.enabled, p,
                [rid = r.id, next = !r.enabled, cb = cbs.on_dns_toggle_upstream]() { if (cb) cb(rid, next); }));
            row.child(std::move(right));
            card.child(std::move(row));
        }
    }
    wrap.child(std::move(card));
    return into_any_element(std::move(wrap));
}

} // namespace

AnyElement render_dns_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto& dns = vm.dns_page;
    auto page = div().flex().flex_col().flex_1().w_full().min_h(px(0.0f)).bg(p.canvas).overflow_hidden();

    const bool is_redir = (dns.enhanced_mode == domain::DnsEnhancedMode::RedirHost);
    const std::string_view mode_lbl = dns.takeover_enabled
        ? (is_redir ? std::string_view{"Redir-Host"} : std::string_view{"Fake-IP"})
        : tr("关闭");
    page.child(subpage_header(
        tr("智能 DNS", "Smart DNS"), p, ctx.safe_top, [&ctx]() { ctx.navigate_back(); },
        status_badge(mode_lbl, dns.takeover_enabled ? p.accent_soft : p.subtle,
                     dns.takeover_enabled ? p.accent : p.muted, dns.takeover_enabled ? p.accent_border : p.card_border)));

    auto scroll = div().id("dns_scroll").flex().flex_col().flex_1().w_full().min_h(px(0.0f))
                      .overflow_y_scroll().track_scroll(ctx.router.active_scroll()).show_scrollbar(false)
                      .px(px(14.0f)).pt(px(12.0f)).pb(px(16.0f)).gap(px(12.0f));

    auto core_card = card_box(p, 14.0f, 2.0f, 14.0f);
    auto toggle_takeover = [next = !dns.takeover_enabled, cb = cbs.on_dns_set_takeover]() { if (cb) cb(next); };
    core_card.child(setting_row(
        "dns_takeover_row", 0, tr("DNS 接管", "DNS Takeover"),
        tr("由内核统一接管域名解析与防污染分流", "Intercept and split DNS queries inside core"), p,
        switch_toggle("dns_takeover_sw", 0, dns.takeover_enabled, p, toggle_takeover), toggle_takeover, false));

    auto enh_seg = div().flex().flex_row().items_center().gap(px(4.0f)).p(px(3.0f))
                       .rounded(px(10.0f)).bg(p.subtle).flex_shrink_0();
    enh_seg.child(chip_pill("dns_mode_fakeip", 0, "Fake-IP", !is_redir, p,
                            [cb = cbs.on_dns_set_enhanced_mode]() { if (cb) cb(domain::DnsEnhancedMode::FakeIp); }));
    enh_seg.child(chip_pill("dns_mode_redir", 1, "Redir-Host", is_redir, p,
                            [cb = cbs.on_dns_set_enhanced_mode]() { if (cb) cb(domain::DnsEnhancedMode::RedirHost); }));
    core_card.child(setting_row("dns_mode_row", 1, tr("解析模式", "Enhanced Mode"), {}, p, into_any_element(std::move(enh_seg)), {}, true));

    auto toggle_respect = [next = !dns.respect_rules, cb = cbs.on_dns_set_respect_rules]() { if (cb) cb(next); };
    core_card.child(setting_row(
        "dns_respect_row", 2, tr("遵循分流规则"),
        tr("按分流规则决定国内与海外解析通道", "Match domestic/overseas resolver via routing rules"), p,
        switch_toggle("dns_respect_sw", 2, dns.respect_rules, p, toggle_respect), toggle_respect, true));
    scroll.child(std::move(core_card));

    scroll.child(render_dns_upstream_section(
        tr("国内上游"), "dns_add_dom", tr("添加国内上游", "Add Domestic DNS"),
        "https://dns.alidns.com/dns-query", 100, dns.domestic, cbs, ctx));
    scroll.child(render_dns_upstream_section(
        tr("海外上游"), "dns_add_ovr", tr("添加海外上游", "Add Overseas DNS"),
        "https://1.1.1.1/dns-query", 200, dns.overseas, cbs, ctx));

    auto fk_hdr = div().flex().flex_row().items_center().justify_between().w_full().px(px(4.0f));
    fk_hdr.child(text(std::string{tr("Fake-IP 跳过列表", "Fake-IP Filter")})
                     .size(px(12.0f)).weight(FontWeight::Bold).color(p.text_secondary));
    auto fk_acts = div().flex().flex_row().items_center().gap(px(6.0f));
    fk_acts.child(pill_button(
        "dns_fk_add", 0, tr("添加"), p.accent_soft, p.accent, p.accent_border,
        [&ctx]() { if (ctx.open_prompt) ctx.open_prompt("fakeip_add", tr("添加 Fake-IP 跳过项", "Add Fake-IP Filter"), "*.lan", {}); },
        ui::UiIcon::Plus, 26.0f));
    fk_acts.child(pill_button("dns_fk_reset", 1, tr("重置默认"), p.subtle, p.text_secondary, p.card_border,
                              [cb = cbs.on_dns_reset_fakeip_filter]() { if (cb) cb(); }, std::nullopt, 26.0f));
    fk_hdr.child(std::move(fk_acts));
    scroll.child(std::move(fk_hdr));

    auto fk_card = card_box(p, 12.0f, 10.0f, 14.0f);
    auto fk_chips = div().flex().flex_row().flex_wrap().gap(px(6.0f)).w_full();
    for (std::size_t i = 0; i < dns.fake_ip_filter.size(); ++i) {
        const auto& pat = dns.fake_ip_filter[i];
        auto chip = div().id("dns_fk_chip", static_cast<std::uint64_t>(i))
                        .flex().flex_row().items_center().gap(px(5.0f))
                        .h(px(28.0f)).px(px(9.0f)).rounded(px(14.0f))
                        .bg(p.subtle).border_1().border_color(p.card_border)
                        .on_click([val = pat, cb = cbs.on_dns_remove_fakeip_filter](const ClickEvent&, Window&, App&) {
                            if (cb) cb(val);
                        });
        chip.child(text(pat).font_family(p.font_mono).size(px(11.0f)).color(p.text));
        chip.child(ui::render_icon(ui::UiIcon::Close, p.muted, 11.0f));
        fk_chips.child(std::move(chip));
    }
    if (dns.fake_ip_filter.empty()) {
        fk_chips.child(text(std::string{tr("未配置")}).size(px(12.0f)).color(p.muted));
    }
    fk_card.child(std::move(fk_chips));
    scroll.child(std::move(fk_card));
    page.child(std::move(scroll));

    auto dock = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full()
                    .px(px(12.0f)).pt(px(8.0f)).pb(px(std::max(10.0f, ctx.safe_bottom + 6.0f)))
                    .bg(p.sidebar).border_t_1().border_color(p.divider).flex_shrink_0();
    struct StratOpt { domain::DnsRoutingStrategy strat; std::string_view label; };
    const std::array<StratOpt, 3> strats{{
        {domain::DnsRoutingStrategy::SmartConcurrent, tr("智能并发")},
        {domain::DnsRoutingStrategy::FastestSingle, tr("最快")},
        {domain::DnsRoutingStrategy::Manual, tr("手动")},
    }};
    auto seg = div().flex().flex_row().items_center().gap(px(4.0f)).min_w_0();
    for (std::size_t i = 0; i < strats.size(); ++i) {
        seg.child(chip_pill("dns_strat", static_cast<std::uint64_t>(i), strats[i].label,
                            dns.strategy == strats[i].strat, p,
                            [st = strats[i].strat, cb = cbs.on_dns_set_strategy]() { if (cb) cb(st); }));
    }
    dock.child(std::move(seg));
    dock.child(pill_button("dns_probe_fab", 0, dns.probing_all ? tr("测速中") : tr("测速"),
                           p.accent, p.on_accent, p.accent,
                           [cb = cbs.on_dns_run_probe]() { if (cb) cb(); }, ui::UiIcon::Bolt, 36.0f));
    page.child(std::move(dock));
    return into_any_element(std::move(page));
}

AnyElement render_sync_subpage(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto& sy = vm.sync_page;
    auto page = div().flex().flex_col().flex_1().w_full().min_h(px(0.0f)).bg(p.canvas).overflow_hidden();

    std::string_view st_lbl = tr("未配置");
    Hsla st_fg = p.muted, st_bg = p.subtle, st_bd = p.card_border;
    if (sy.busy) { st_lbl = tr("测试中..."); st_fg = p.accent; st_bg = p.accent_soft; st_bd = p.accent_border; }
    else if (sy.connected) { st_lbl = tr("已连接", "Connected"); st_fg = p.success; st_bg = p.success_bg; st_bd = p.success_border; }
    else if (sy.configured) { st_lbl = tr("异常"); st_fg = p.warn; st_bg = p.warn_bg; st_bd = p.warning_border; }
    page.child(subpage_header(
        tr("WebDAV 多端同步", "WebDAV Sync"), p, ctx.safe_top, [&ctx]() { ctx.navigate_back(); },
        status_badge(st_lbl, st_bg, st_fg, st_bd)));

    auto scroll = div().id("sync_scroll").flex().flex_col().flex_1().w_full().min_h(px(0.0f))
                      .overflow_y_scroll().track_scroll(ctx.router.active_scroll()).show_scrollbar(false)
                      .px(px(14.0f)).pt(px(12.0f)).pb(px(16.0f)).gap(px(12.0f));

    auto ep = card_box(p, 14.0f, 12.0f, 14.0f);
    ep.gap(px(10.0f));
    const std::string url_shown = !sy.url_display.empty()
        ? sy.url_display
        : (!vm.settings.webdav_url.empty() ? vm.settings.webdav_url : std::string{tr("未配置 · 点击连接")});
    auto url_row = div().id("sync_url_row").flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full()
                       .on_click([cur = vm.settings.webdav_url, &ctx](const ClickEvent&, Window&, App&) {
                           if (ctx.open_prompt) ctx.open_prompt("webdav_url", tr("WebDAV 连接"), "https://dav.example.com/cclash", cur);
                       });
    auto url_col = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    url_col.child(text(std::string{tr("WebDAV 连接")}).size(px(13.0f)).weight(FontWeight::Bold).color(p.text));
    url_col.child(text(url_shown).font_family(p.font_mono).size(px(11.0f)).color(p.text_secondary).ellipsis());
    url_row.child(std::move(url_col));
    url_row.child(ui::render_icon(ui::UiIcon::EditPen, p.text_secondary, 14.0f));
    ep.child(std::move(url_row));

    auto cred_row = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
    auto cred_l = div().flex().flex_row().items_center().gap(px(6.0f));
    cred_l.child(pill_button(
        "sync_btn_user", 0,
        vm.settings.webdav_username.empty() ? tr("账号") : std::string_view{vm.settings.webdav_username},
        p.subtle, p.text, p.card_border,
        [cur = vm.settings.webdav_username, &ctx]() { if (ctx.open_prompt) ctx.open_prompt("webdav_user", tr("账号"), tr("账号"), cur); },
        std::nullopt, 32.0f));
    cred_l.child(pill_button(
        "sync_btn_pass", 1, tr("密码"), p.subtle, p.text, p.card_border,
        [&ctx]() { if (ctx.open_prompt) ctx.open_prompt("webdav_pass", tr("密码"), tr("密码"), {}); },
        std::nullopt, 32.0f));
    cred_row.child(std::move(cred_l));
    cred_row.child(pill_button(
        "sync_btn_test", 2, sy.busy ? tr("测试中...") : tr("测试连接"),
        p.accent_soft, p.accent, p.accent_border,
        [u = vm.settings.webdav_url, usr = vm.settings.webdav_username, cb = cbs.on_test_webdav_config]() {
            if (cb) cb(u, usr, {});
        },
        ui::UiIcon::CheckCircle, 32.0f));
    ep.child(std::move(cred_row));
    scroll.child(std::move(ep));

    scroll.child(section_title(tr("同步内容"), p));
    auto opt_card = card_box(p, 14.0f, 6.0f, 14.0f);
    auto scopes = div().flex().flex_row().flex_wrap().gap(px(6.0f)).w_full().py(px(8.0f));
    struct ScopeItem { const char* key; std::string_view label; bool on; };
    const std::array<ScopeItem, 4> sc_list{{
        {"profiles", tr("订阅"), sy.sync_profiles},
        {"rules", tr("规则"), sy.sync_rules},
        {"dns", tr("DNS"), sy.sync_dns},
        {"local", tr("本机偏好", "Local Prefs"), sy.sync_local_settings},
    }};
    for (std::size_t i = 0; i < sc_list.size(); ++i) {
        scopes.child(chip_pill(
            "sync_scope", static_cast<std::uint64_t>(i), sc_list[i].label, sc_list[i].on, p,
            [k = std::string{sc_list[i].key}, next = !sc_list[i].on, cb = cbs.on_sync_toggle_scope]() {
                if (cb) cb(k, next);
            }));
    }
    opt_card.child(std::move(scopes));

    auto toggle_chg = [next = !sy.sync_on_change, cb = cbs.on_sync_set_on_change]() { if (cb) cb(next); };
    opt_card.child(setting_row("sync_on_change_row", 0, tr("变更即同步", "Sync on Change"), {}, p,
                               switch_toggle("sync_chg_sw", 0, sy.sync_on_change, p, toggle_chg), toggle_chg, true));

    const std::string sched_sub = std::string{tr("每")} + " " +
        std::to_string(std::max<std::uint32_t>(1u, sy.sync_interval_hours)) + " " + std::string{tr("小时")};
    auto toggle_sch = [next = !sy.scheduled_sync, cb = cbs.on_sync_set_scheduled]() { if (cb) cb(next); };
    opt_card.child(setting_row("sync_sched_row", 1, tr("定时同步"), sched_sub, p,
                               switch_toggle("sync_sch_sw", 1, sy.scheduled_sync, p, toggle_sch), toggle_sch, true));
    scroll.child(std::move(opt_card));

    scroll.child(section_title(tr("快照记录"), p, std::to_string(sy.snapshots.size())));
    if (sy.snapshots.empty()) {
        scroll.child(empty_state_card(ui::UiIcon::Sync, tr("暂无同步快照"), {}, p));
    } else {
        for (std::size_t i = 0; i < sy.snapshots.size(); ++i) {
            const auto& sn = sy.snapshots[i];
            auto sc = card_box(p, 13.0f, 10.0f, 14.0f).id("sync_snap", static_cast<std::uint64_t>(i));
            sc.gap(px(6.0f));
            auto sh = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full();
            auto st = div().flex().flex_row().items_center().gap(px(6.0f)).flex_1().min_w_0();
            st.child(text(sn.title).size(px(13.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());
            st.child(status_badge(sn.is_cloud ? tr("云端") : tr("本地"), p.subtle, p.text_secondary, p.card_border));
            if (sn.is_latest) st.child(status_badge(tr("最新"), p.success_bg, p.success, p.success_border));
            sh.child(std::move(st));
            sh.child(text(sn.time_text).size(px(10.5f)).color(p.muted).no_wrap());
            sc.child(std::move(sh));

            auto sf = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
            sf.child(text(sn.summary).size(px(11.5f)).color(p.text_secondary).ellipsis());
            auto sa = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
            sa.child(pill_button("sync_sn_rest", static_cast<std::uint64_t>(i), tr("恢复"),
                                 p.accent_soft, p.accent, p.accent_border,
                                 [sid = sn.id, cb = cbs.on_sync_restore_snapshot]() { if (cb) cb(sid); },
                                 ui::UiIcon::RestoreHistory, 28.0f));
            sa.child(pill_button("sync_sn_del", static_cast<std::uint64_t>(i), {},
                                 p.danger_bg, p.danger, p.danger_border,
                                 [sid = sn.id, cb = cbs.on_sync_delete_snapshot]() { if (cb) cb(sid); },
                                 ui::UiIcon::Trash, 28.0f));
            sf.child(std::move(sa));
            sc.child(std::move(sf));
            scroll.child(std::move(sc));
        }
    }
    page.child(std::move(scroll));

    auto dock = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full()
                    .px(px(12.0f)).pt(px(8.0f)).pb(px(std::max(10.0f, ctx.safe_bottom + 6.0f)))
                    .bg(p.sidebar).border_t_1().border_color(p.divider).flex_shrink_0();
    auto local_grp = div().flex().flex_row().items_center().gap(px(6.0f));
    local_grp.child(pill_button("sync_dock_export", 0, tr("导出"), p.subtle, p.text, p.card_border,
                                [cb = cbs.on_export_backup]() { if (cb) cb(); }, ui::UiIcon::ExportBox, 36.0f));
    local_grp.child(pill_button("sync_dock_restore", 1, tr("恢复"), p.subtle, p.text, p.card_border,
                                [&ctx, cb = cbs.on_restore_backup]() {
                                    if (ctx.host.open_backup_zip_picker) ctx.host.open_backup_zip_picker();
                                    else if (cb) cb();
                                }, ui::UiIcon::RestoreHistory, 36.0f));
    dock.child(std::move(local_grp));
    dock.child(div().w(px(1.0f)).h(px(22.0f)).bg(p.divider).flex_shrink_0());
    auto cloud_grp = div().flex().flex_row().items_center().gap(px(6.0f));
    cloud_grp.child(pill_button("sync_dock_pull", 2, tr("拉取"), p.accent_soft, p.accent, p.accent_border,
                                [cb = cbs.on_webdav_pull]() { if (cb) cb(); }, ui::UiIcon::CloudPull, 36.0f));
    cloud_grp.child(pill_button("sync_dock_push", 3, tr("上传"), p.accent, p.on_accent, p.accent,
                                [cb = cbs.on_webdav_push]() { if (cb) cb(); }, ui::UiIcon::CloudPush, 36.0f));
    dock.child(std::move(cloud_grp));
    page.child(std::move(dock));
    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
