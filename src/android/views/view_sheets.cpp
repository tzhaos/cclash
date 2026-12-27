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

constexpr std::array<std::string_view, 7> kRuleTypes{
    "DOMAIN-SUFFIX", "DOMAIN-KEYWORD", "DOMAIN", "PROCESS-NAME", "IP-CIDR", "GEOSITE", "GEOIP",
};
constexpr std::array<std::string_view, 6> kFallbackRegions{"HK", "JP", "SG", "TW", "US", "GB"};

void close_sheet(MobileUiContext& ctx) {
    ctx.router.close_sheet();
    if (ctx.request_render) ctx.request_render();
}

AnyElement wide_btn(
    std::string_view id, std::uint64_t key, std::string_view label,
    Hsla bg, Hsla fg, Hsla border, std::function<void()> on_click,
    std::optional<ui::UiIcon> icon = std::nullopt) {
    auto btn = div().id(id, key).flex().flex_1().flex_row().items_center().justify_center().gap(px(6.0f))
                   .h(px(40.0f)).px(px(12.0f)).rounded(px(20.0f)).bg(bg).border_1().border_color(border)
                   .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    if (icon) btn.child(ui::render_icon(*icon, fg, 14.0f));
    btn.child(text(std::string{label}).size(px(13.0f)).weight(FontWeight::SemiBold).color(fg).ellipsis());
    return into_any_element(std::move(btn));
}

AnyElement input_box(
    std::string_view id, std::string_view label, std::string_view value,
    std::string_view placeholder, const ui::UiPalette& p, std::function<void()> on_tap,
    std::optional<AnyElement> right_action = std::nullopt) {
    auto wrap = div().flex().flex_col().w_full().gap(px(5.0f));
    auto top = div().flex().flex_row().items_center().justify_between().w_full();
    top.child(text(std::string{label}).size(px(12.0f)).weight(FontWeight::SemiBold).color(p.text_secondary));
    if (right_action) top.child(std::move(*right_action));
    wrap.child(std::move(top));
    auto box = div().id(id).flex().flex_row().items_center().w_full().min_h(px(42.0f))
                   .px(px(12.0f)).py(px(8.0f)).rounded(px(11.0f)).bg(p.subtle).border_1().border_color(p.card_border)
                   .on_click([cb = std::move(on_tap)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    box.child(text(std::string{value.empty() ? placeholder : value}).size(px(13.0f)).color(value.empty() ? p.muted : p.text).ellipsis());
    wrap.child(std::move(box));
    return into_any_element(std::move(wrap));
}

AnyElement action_row(
    std::string_view id, std::uint64_t key, ui::UiIcon icon, std::string_view label,
    const ui::UiPalette& p, std::function<void()> on_click, bool danger = false, bool divider = true) {
    auto row = div().id(id, key).flex().flex_row().items_center().gap(px(10.0f)).w_full().py(px(11.0f))
                   .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    if (divider) row.border_t_1().border_color(p.divider);
    row.child(ui::render_icon(icon, danger ? p.danger : p.accent, 16.0f));
    row.child(text(std::string{label}).size(px(13.5f)).weight(FontWeight::Medium).color(danger ? p.danger : p.text));
    return into_any_element(std::move(row));
}

Div build_import_sheet(const ImportProfileSheet& sheet, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto box = div().flex().flex_col().w_full().gap(px(12.0f));
    auto hdr = div().flex().flex_row().items_center().justify_between().w_full();
    hdr.child(text(std::string{tr("导入订阅")}).size(px(16.0f)).weight(FontWeight::Bold).color(p.text));
    hdr.child(w::status_badge(tr("自动识别 YAML / URI", "Auto YAML / URI"), p.accent_soft, p.accent, p.accent_border));
    box.child(std::move(hdr));

    auto paste = w::pill_button("sheet_paste_clip", 0, tr("剪贴板粘贴"), p.accent_soft, p.accent, p.accent_border, [&ctx]() {
        if (!ctx.host.get_clipboard_text) return;
        const std::string clip = ctx.host.get_clipboard_text();
        if (clip.empty()) { if (ctx.host.show_toast) ctx.host.show_toast(tr("剪贴板为空", "Clipboard is empty")); return; }
        if (auto* cur = std::get_if<ImportProfileSheet>(&ctx.router.active_sheet)) {
            cur->url = clip;
            if (ctx.request_render) ctx.request_render();
        }
    }, ui::UiIcon::Copy, 26.0f);

    box.child(input_box("sheet_imp_url", tr("订阅链接", "Subscription URL"), sheet.url, tr("https://... · clash:// · Base64"), p,
                        [&ctx, cur = sheet.url]() {
                            if (ctx.open_prompt) ctx.open_prompt("import_url", tr("导入订阅"), tr("https://... · clash:// · Base64"), cur);
                        }, std::move(paste)));
    box.child(input_box("sheet_imp_name", tr("订阅名称"), sheet.name, tr("可选备注名称", "Optional profile name"), p,
                        [&ctx, cur = sheet.name]() {
                            if (ctx.open_prompt) ctx.open_prompt("import_name", tr("订阅名称"), tr("订阅名称"), cur);
                        }));

    auto foot = div().flex().flex_row().gap(px(10.0f)).w_full().pt(px(4.0f));
    foot.child(wide_btn("sheet_imp_qr", 0, tr("扫一扫", "Scan QR"), p.subtle, p.text, p.card_border,
                        [&ctx]() { if (ctx.host.ui_action) ctx.host.ui_action("scan", 0); }, ui::UiIcon::QrCode));
    foot.child(wide_btn("sheet_imp_go", 1, tr("立即导入"), p.accent, p.on_accent, p.accent,
                        [&cbs, &ctx, url = sheet.url, name = sheet.name]() {
                            if (url.empty()) { if (ctx.host.show_toast) ctx.host.show_toast(tr("请先输入订阅链接", "Enter URL first")); return; }
                            if (cbs.on_import_profile) cbs.on_import_profile(url, name);
                            close_sheet(ctx);
                        }));
    box.child(std::move(foot));
    return box;
}

Div build_region_lock_sheet(
    const RegionLockSheet& sheet, const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto box = div().flex().flex_col().w_full().gap(px(10.0f));
    auto hdr = div().flex().flex_row().items_center().justify_between().w_full();
    hdr.child(text(std::string{tr("固定出口地区")}).size(px(16.0f)).weight(FontWeight::Bold).color(p.text));
    hdr.child(w::status_badge(sheet.selected_region.empty() ? tr("未启用") : std::string_view{sheet.selected_region},
                              sheet.selected_region.empty() ? p.subtle : p.accent_soft,
                              sheet.selected_region.empty() ? p.text_secondary : p.accent,
                              sheet.selected_region.empty() ? p.card_border : p.accent_border));
    box.child(std::move(hdr));

    std::vector<std::pair<std::string, std::size_t>> regions = vm.sticky_regions;
    if (regions.empty()) for (const auto code : kFallbackRegions) regions.emplace_back(std::string{code}, 0u);
    auto grid = div().flex().flex_row().flex_wrap().gap(px(8.0f)).w_full();
    for (std::size_t i = 0; i < regions.size(); ++i) {
        const auto& [code, cnt] = regions[i];
        const bool sel = (sheet.selected_region == code);
        auto chip = div().id("rl_reg", static_cast<std::uint64_t>(i))
                        .flex().flex_row().items_center().gap(px(6.0f)).px(px(10.0f)).py(px(7.0f)).rounded(px(10.0f))
                        .bg(sel ? p.accent_soft : p.subtle).border_1().border_color(sel ? p.accent_border : p.card_border)
                        .on_click([&ctx, code](const ClickEvent&, Window&, App&) {
                            if (auto* cur = std::get_if<RegionLockSheet>(&ctx.router.active_sheet)) {
                                cur->selected_region = (cur->selected_region == code) ? std::string{} : code;
                                if (ctx.request_render) ctx.request_render();
                            }
                        });
        if (const std::string_view svg = ui::flag_svg(code); !svg.empty()) {
            auto fl = div().w(px(18.0f)).h(px(13.0f)).rounded(px(2.0f)).overflow_hidden().flex_shrink_0();
            fl.child(svg_image(svg).w(px(18.0f)).h(px(13.0f)));
            chip.child(std::move(fl));
        }
        chip.child(text(cnt > 0 ? (code + " (" + std::to_string(cnt) + ")") : code)
                       .size(px(12.0f)).weight(sel ? FontWeight::Bold : FontWeight::Medium).color(sel ? p.accent : p.text));
        grid.child(std::move(chip));
    }
    box.child(std::move(grid));

    auto pair_row = [&](std::string_view title, std::string_view id0, std::string_view l0, bool a0,
                        std::string_view id1, std::string_view l1, bool a1, auto f0, auto f1) {
        auto r = div().flex().flex_row().items_center().justify_between().w_full().pt(px(2.0f));
        r.child(text(std::string{title}).size(px(12.5f)).weight(FontWeight::Medium).color(p.text));
        auto g = div().flex().flex_row().gap(px(6.0f));
        g.child(w::chip_pill(id0, 0, l0, a0, p, std::move(f0)));
        g.child(w::chip_pill(id1, 1, l1, a1, p, std::move(f1)));
        r.child(std::move(g));
        return into_any_element(std::move(r));
    };
    box.child(pair_row(tr("地区内切换"), "rl_sw_0", tr("故障才切"), sheet.switch_mode == 0, "rl_sw_1", tr("择优自动"), sheet.switch_mode == 1,
                       [&ctx]() { if (auto* s = std::get_if<RegionLockSheet>(&ctx.router.active_sheet)) { s->switch_mode = 0; if (ctx.request_render) ctx.request_render(); } },
                       [&ctx]() { if (auto* s = std::get_if<RegionLockSheet>(&ctx.router.active_sheet)) { s->switch_mode = 1; if (ctx.request_render) ctx.request_render(); } }));
    box.child(pair_row(tr("同区无可用时"), "rl_ex_0", tr("严格阻断"), sheet.exhausted_policy == 0, "rl_ex_1", tr("回退他区"), sheet.exhausted_policy == 1,
                       [&ctx]() { if (auto* s = std::get_if<RegionLockSheet>(&ctx.router.active_sheet)) { s->exhausted_policy = 0; if (ctx.request_render) ctx.request_render(); } },
                       [&ctx]() { if (auto* s = std::get_if<RegionLockSheet>(&ctx.router.active_sheet)) { s->exhausted_policy = 1; if (ctx.request_render) ctx.request_render(); } }));
    box.child(w::setting_row("rl_sort", 0, tr("按延迟排序"), {}, p, w::switch_toggle("rl_sort_sw", 0, sheet.sort_by_delay, p, [&ctx]() {
        if (auto* s = std::get_if<RegionLockSheet>(&ctx.router.active_sheet)) { s->sort_by_delay = !s->sort_by_delay; if (ctx.request_render) ctx.request_render(); }
    })));
    box.child(w::setting_row("rl_hide", 1, tr("隐藏超时节点"), {}, p, w::switch_toggle("rl_hide_sw", 1, sheet.hide_timeout, p, [&ctx]() {
        if (auto* s = std::get_if<RegionLockSheet>(&ctx.router.active_sheet)) { s->hide_timeout = !s->hide_timeout; if (ctx.request_render) ctx.request_render(); }
    })));

    auto foot = div().flex().flex_row().gap(px(10.0f)).w_full().pt(px(4.0f));
    foot.child(wide_btn("rl_cancel", 0, tr("取消"), p.subtle, p.text, p.card_border, [&ctx]() { close_sheet(ctx); }));
    foot.child(wide_btn("rl_apply", 1, tr("保存并应用"), p.accent, p.on_accent, p.accent, [&cbs, &ctx, sheet]() {
        if (cbs.on_set_region_lock_switch)
            cbs.on_set_region_lock_switch(sheet.switch_mode == 1 ? RegionLockSwitchMode::AutoFastest : RegionLockSwitchMode::FailoverOnly);
        if (cbs.on_set_region_lock_exhausted)
            cbs.on_set_region_lock_exhausted(sheet.exhausted_policy == 1 ? RegionLockExhaustedPolicy::FallbackOther : RegionLockExhaustedPolicy::StrictBlock);
        if (cbs.on_select_region_lock_apply) cbs.on_select_region_lock_apply(sheet.selected_region);
        if (cbs.on_toggle_hide_timeout) cbs.on_toggle_hide_timeout(sheet.hide_timeout);
        ctx.sort_nodes_by_delay = sheet.sort_by_delay;
        ctx.hide_timeout_nodes = sheet.hide_timeout;
        if (ctx.host.ui_action) ctx.host.ui_action("node_options", (sheet.sort_by_delay ? 1 : 0) | (sheet.hide_timeout ? 2 : 0));
        close_sheet(ctx);
    }));
    box.child(std::move(foot));
    return box;
}

Div build_profile_actions_sheet(
    const ProfileActionsSheet& sheet, const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto box = div().flex().flex_col().w_full().gap(px(2.0f));
    const ui::UiProfileItem* item = nullptr;
    for (const auto& pr : vm.profiles) if (pr.id == sheet.profile_id) { item = &pr; break; }
    const std::string pid = sheet.profile_id, pname = item ? item->name : pid, purl = item ? item->url : std::string{};

    box.child(text(pname).size(px(16.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());
    if (item && !item->updated_text.empty()) box.child(text(item->updated_text).size(px(11.5f)).color(p.text_secondary).ellipsis());
    box.child(action_row("pa_ref", 0, ui::UiIcon::Refresh, tr("单条刷新"), p, [&cbs, &ctx, pid]() {
        if (cbs.on_update_profile) cbs.on_update_profile(pid); close_sheet(ctx);
    }, false, false));
    box.child(action_row("pa_ren", 1, ui::UiIcon::EditPen, tr("编辑名称"), p, [&ctx, pname]() {
        if (ctx.open_prompt) ctx.open_prompt("profile_rename", tr("编辑名称"), tr("订阅名称"), pname);
    }));
    if (!purl.empty()) {
        box.child(action_row("pa_url", 2, ui::UiIcon::Link, tr("更换链接"), p, [&ctx, purl]() {
            if (ctx.open_prompt) ctx.open_prompt("profile_change_url", tr("更换链接"), "https://...", purl);
        }));
        box.child(action_row("pa_cpy", 3, ui::UiIcon::Copy, tr("复制链接"), p, [&ctx, purl]() {
            if (ctx.host.copy_to_clipboard) ctx.host.copy_to_clipboard(purl);
            if (ctx.host.show_toast) ctx.host.show_toast(tr("已复制链接", "URL copied"));
            close_sheet(ctx);
        }));
    }
    box.child(action_row("pa_exp", 4, ui::UiIcon::ExportBox, tr("导出 YAML"), p, [&cbs, &ctx, pid]() {
        if (cbs.on_export_profile_yaml) cbs.on_export_profile_yaml(pid); close_sheet(ctx);
    }));
    box.child(action_row("pa_up", 5, ui::UiIcon::ChevronUp, tr("上移"), p, [&cbs, &ctx, pid]() {
        if (cbs.on_reorder_profile) cbs.on_reorder_profile(pid, -1); close_sheet(ctx);
    }));
    box.child(action_row("pa_dn", 6, ui::UiIcon::ChevronDown, tr("下移"), p, [&cbs, &ctx, pid]() {
        if (cbs.on_reorder_profile) cbs.on_reorder_profile(pid, 1); close_sheet(ctx);
    }));
    box.child(action_row("pa_del", 7, ui::UiIcon::Trash, tr("删除"), p, [&cbs, &ctx, pid]() {
        if (cbs.on_delete_profile) cbs.on_delete_profile(pid); close_sheet(ctx);
    }, true));
    return box;
}

Div build_rule_policy_sheet(
    const RulePolicySheet& sheet, const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto box = div().flex().flex_col().w_full().gap(px(6.0f));
    box.child(text(sheet.pack_title.empty() ? std::string{tr("目标策略")} : sheet.pack_title)
                  .size(px(16.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());
    std::vector<std::pair<std::string, std::string>> opts{
        {"DIRECT", std::string{tr("直连")}}, {"PROXY", std::string{tr("代理")}}, {"REJECT", std::string{tr("拦截")}},
    };
    for (const auto& grp : vm.groups) opts.emplace_back(grp.name, grp.display_name.empty() ? grp.name : grp.display_name);
    for (std::size_t i = 0; i < opts.size(); ++i) {
        const auto& [val, label] = opts[i];
        const bool cur = (sheet.current_policy == val);
        auto row = div().id("rp_opt", static_cast<std::uint64_t>(i))
                       .flex().flex_row().items_center().justify_between().w_full()
                       .px(px(12.0f)).py(px(10.0f)).rounded(px(10.0f)).bg(cur ? p.accent_soft : p.subtle)
                       .on_click([&cbs, &ctx, pid = sheet.pack_id, val](const ClickEvent&, Window&, App&) {
                           if (cbs.on_set_rule_pack_policy) cbs.on_set_rule_pack_policy(pid, val);
                           close_sheet(ctx);
                       });
        row.child(text(label).size(px(13.5f)).weight(cur ? FontWeight::Bold : FontWeight::Medium).color(cur ? p.accent : p.text).ellipsis());
        if (cur) row.child(ui::render_icon(ui::UiIcon::Check, p.accent, 15.0f));
        box.child(std::move(row));
    }
    return box;
}

Div build_stats_action_sheet(const StatsActionSheet& sheet, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    const auto& row = sheet.row;
    auto box = div().flex().flex_col().w_full().gap(px(2.0f));
    box.child(text(row.target).size(px(15.5f)).weight(FontWeight::Bold).color(p.text).ellipsis());
    box.child(text(row.total_text + (row.detail_traffic_text.empty() ? std::string{} : (" · " + row.detail_traffic_text)))
                  .size(px(11.5f)).color(p.text_secondary).ellipsis());
    std::string rtype, payload = row.target;
    if (row.dimension == StatsDimension::App) rtype = "PROCESS-NAME";
    else if (row.dimension == StatsDimension::Domain) rtype = "DOMAIN-SUFFIX";
    else if (row.dimension == StatsDimension::DestinationIp) {
        rtype = "IP-CIDR";
        if (payload.find('/') == std::string::npos) payload += (payload.find(':') != std::string::npos) ? "/128" : "/32";
    }
    if (!rtype.empty() && !payload.empty()) {
        box.child(action_row("sa_dir", 0, ui::UiIcon::Direct, tr("加直连"), p, [&cbs, &ctx, rtype, payload]() {
            if (cbs.on_quick_add_rule) cbs.on_quick_add_rule(rtype, payload, "DIRECT"); close_sheet(ctx);
        }, false, false));
        box.child(action_row("sa_prx", 1, ui::UiIcon::Globe, tr("加代理"), p, [&cbs, &ctx, rtype, payload]() {
            if (cbs.on_quick_add_rule) cbs.on_quick_add_rule(rtype, payload, "PROXY"); close_sheet(ctx);
        }));
        box.child(action_row("sa_rej", 2, ui::UiIcon::ShieldBlock, tr("拦截"), p, [&cbs, &ctx, rtype, payload]() {
            if (cbs.on_quick_add_rule) cbs.on_quick_add_rule(rtype, payload, "REJECT"); close_sheet(ctx);
        }, true));
    }
    box.child(action_row("sa_cpy", 3, ui::UiIcon::Copy, tr("复制", "Copy"), p, [&ctx, target = row.target]() {
        if (ctx.host.copy_to_clipboard) ctx.host.copy_to_clipboard(target);
        if (ctx.host.show_toast) ctx.host.show_toast(tr("已复制", "Copied"));
        close_sheet(ctx);
    }, false, !rtype.empty()));
    return box;
}

Div build_custom_rule_sheet(
    const CustomRuleEditSheet& sheet, const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto box = div().flex().flex_col().w_full().gap(px(10.0f));
    box.child(text(std::string{sheet.is_new ? tr("新建规则") : tr("编辑规则")}).size(px(16.0f)).weight(FontWeight::Bold).color(p.text));
    box.child(w::setting_row("cr_type", 0, tr("规则类型"), tr("点击切换匹配规则类型", "Tap to cycle rule type"), p,
                             w::pill_button("cr_type_btn", 0, sheet.rule_type, p.accent_soft, p.accent, p.accent_border, [&ctx]() {
                                 if (auto* s = std::get_if<CustomRuleEditSheet>(&ctx.router.active_sheet)) {
                                     std::size_t idx = 0;
                                     for (std::size_t i = 0; i < kRuleTypes.size(); ++i)
                                         if (kRuleTypes[i] == s->rule_type) { idx = (i + 1u) % kRuleTypes.size(); break; }
                                     s->rule_type = std::string{kRuleTypes[idx]};
                                     if (ctx.request_render) ctx.request_render();
                                 }
                             }, std::nullopt, 30.0f), {}, false));
    box.child(input_box("cr_payload", tr("匹配内容"), sheet.payload, tr("例如 example.com", "e.g. example.com"), p,
                        [&ctx, cur = sheet.payload]() {
                            if (ctx.open_prompt) ctx.open_prompt("custom_rule_payload", tr("匹配内容"), "example.com", cur);
                        }));
    std::vector<std::string> policies{"DIRECT", "PROXY", "REJECT"};
    for (const auto& grp : vm.groups) policies.push_back(grp.name);
    box.child(w::setting_row("cr_pol", 1, tr("目标策略"), tr("点击切换命中后策略", "Tap to cycle target policy"), p,
                             w::pill_button("cr_pol_btn", 1, sheet.policy, p.subtle, p.text, p.card_border, [&ctx, policies]() {
                                 if (auto* s = std::get_if<CustomRuleEditSheet>(&ctx.router.active_sheet)) {
                                     std::size_t idx = 0;
                                     for (std::size_t i = 0; i < policies.size(); ++i)
                                         if (policies[i] == s->policy) { idx = (i + 1u) % policies.size(); break; }
                                     s->policy = policies[idx];
                                     if (ctx.request_render) ctx.request_render();
                                 }
                             }, std::nullopt, 30.0f)));
    box.child(w::setting_row("cr_en", 2, tr("启用"), {}, p, w::switch_toggle("cr_en_sw", 2, sheet.enabled, p, [&ctx]() {
        if (auto* s = std::get_if<CustomRuleEditSheet>(&ctx.router.active_sheet)) { s->enabled = !s->enabled; if (ctx.request_render) ctx.request_render(); }
    })));

    auto foot = div().flex().flex_row().gap(px(10.0f)).w_full().pt(px(4.0f));
    foot.child(wide_btn("cr_cancel", 0, tr("取消"), p.subtle, p.text, p.card_border, [&ctx]() { close_sheet(ctx); }));
    foot.child(wide_btn("cr_save", 1, tr("保存"), p.accent, p.on_accent, p.accent, [&cbs, &ctx, sheet]() {
        if (sheet.payload.empty()) { if (ctx.host.show_toast) ctx.host.show_toast(tr("请输入匹配内容", "Enter a payload")); return; }
        ui::UiCustomRuleRow row{sheet.is_new ? std::string{} : sheet.editing_id, sheet.rule_type, {}, sheet.payload, {}, sheet.policy, {}, sheet.enabled};
        if (cbs.on_save_custom_rule) cbs.on_save_custom_rule(std::move(row));
        close_sheet(ctx);
    }));
    box.child(std::move(foot));
    return box;
}

} // namespace

AnyElement render_active_sheet(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    auto& scroll = ctx.router.scroll_for(MobileRouter::kSheetRouteKey);
    auto dismiss = [&ctx]() { close_sheet(ctx); };
    return std::visit([&](const auto& sheet) -> AnyElement {
        using T = std::decay_t<decltype(sheet)>;
        if constexpr (std::is_same_v<T, NoSheet>) return into_any_element(div());
        else if constexpr (std::is_same_v<T, ImportProfileSheet>)
            return w::bottom_sheet_backdrop("sheet_import", ctx.palette, ctx.safe_bottom, scroll, dismiss, build_import_sheet(sheet, cbs, ctx));
        else if constexpr (std::is_same_v<T, RegionLockSheet>)
            return w::bottom_sheet_backdrop("sheet_region", ctx.palette, ctx.safe_bottom, scroll, dismiss, build_region_lock_sheet(sheet, vm, cbs, ctx));
        else if constexpr (std::is_same_v<T, ProfileActionsSheet>)
            return w::bottom_sheet_backdrop("sheet_prof_act", ctx.palette, ctx.safe_bottom, scroll, dismiss, build_profile_actions_sheet(sheet, vm, cbs, ctx));
        else if constexpr (std::is_same_v<T, RulePolicySheet>)
            return w::bottom_sheet_backdrop("sheet_rule_pol", ctx.palette, ctx.safe_bottom, scroll, dismiss, build_rule_policy_sheet(sheet, vm, cbs, ctx));
        else if constexpr (std::is_same_v<T, StatsActionSheet>)
            return w::bottom_sheet_backdrop("sheet_stats_act", ctx.palette, ctx.safe_bottom, scroll, dismiss, build_stats_action_sheet(sheet, cbs, ctx));
        else if constexpr (std::is_same_v<T, CustomRuleEditSheet>)
            return w::bottom_sheet_backdrop("sheet_custom_rule", ctx.palette, ctx.safe_bottom, scroll, dismiss, build_custom_rule_sheet(sheet, vm, cbs, ctx));
    }, ctx.router.active_sheet);
}

} // namespace cclash::android::views
