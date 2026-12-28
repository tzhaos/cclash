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

std::string_view accent_name(std::uint32_t hex_val) noexcept {
    switch (hex_val == 0 ? kDefaultAccentHex : hex_val) {
        case 0x2563EB: return tr("钴蓝", "Cobalt");
        case 0x6366F1: return tr("靛蓝", "Indigo");
        case 0x06B6D4: return tr("青蓝", "Cyan");
        case 0x10B981: return tr("翠绿", "Emerald");
        case 0xF59E0B: return tr("琥珀", "Amber");
        case 0xF43F5E: return tr("玫红", "Rose");
        case 0x7C3AED: return tr("紫罗兰", "Violet");
        case 0x475569: return tr("岩灰", "Slate");
        default:       return tr("自定义", "Custom");
    }
}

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

std::string per_app_summary(const ui::WorkbenchState& vm) {
    const std::uint32_t cnt = vm.settings.tun_scope_count > 0
                                  ? vm.settings.tun_scope_count
                                  : static_cast<std::uint32_t>(vm.tun_scope_entries.size());
    if (vm.settings.tun_scope_mode == TunScopeMode::Whitelist) return std::string{tr("白名单")} + " · " + std::to_string(cnt);
    if (vm.settings.tun_scope_mode == TunScopeMode::Blacklist) return std::string{tr("黑名单")} + " · " + std::to_string(cnt);
    return std::string{tr("全部应用", "All Apps")};
}

AnyElement grouped_icon_row(
    std::string_view id,
    std::uint64_t key,
    AnyElement icon_el,
    Hsla icon_bg,
    std::string_view title,
    std::string_view subtitle,
    AnyElement trailing,
    const ui::UiPalette& p,
    std::function<void()> on_click,
    bool top_divider) {
    auto row = div().id(id, key).flex().flex_row().items_center().justify_between()
                   .gap(px(12.0f)).w_full().py(px(10.5f));
    if (top_divider) row.border_t_1().border_color(p.divider);
    if (on_click) {
        row.active([](StyleRefinement& s) { s.opacity(0.75f); })
            .on_click([cb = std::move(on_click)](const ClickEvent&, Window&, App&) { if (cb) cb(); });
    }

    auto left = div().flex().flex_row().items_center().gap(px(12.0f)).flex_1().min_w_0();
    auto badge = div().flex().items_center().justify_center()
                     .w(px(34.0f)).h(px(34.0f)).rounded(px(10.0f)).bg(icon_bg).flex_shrink_0();
    badge.child(std::move(icon_el));
    left.child(std::move(badge));

    auto texts = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
    texts.child(text(std::string{title}).size(px(14.5f)).weight(FontWeight::Medium).color(p.text).ellipsis());
    if (!subtitle.empty()) {
        texts.child(text(std::string{subtitle}).size(px(11.5f)).color(p.text_secondary).ellipsis());
    }
    left.child(std::move(texts));

    row.child(std::move(left));
    row.child(std::move(trailing));
    return into_any_element(std::move(row));
}

AnyElement text_chevron(std::string_view val, const ui::UiPalette& p, std::optional<Hsla> dot = std::nullopt) {
    auto right = div().flex().flex_row().items_center().gap(px(7.0f)).flex_shrink_0();
    if (!val.empty()) {
        right.child(text(std::string{val}).size(px(13.0f)).color(p.text_secondary).no_wrap());
    }
    if (dot) {
        right.child(div().w(px(11.0f)).h(px(11.0f)).rounded_full().bg(*dot).flex_shrink_0());
    }
    right.child(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f));
    return into_any_element(std::move(right));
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

    auto card = w::card_box(p, 14.0f, 4.0f, 16.0f);
    auto btn = w::pill_button("sys_upd_btn", 0, btn_label, is_primary ? p.accent : p.subtle,
                              is_primary ? p.on_accent : p.text, is_primary ? p.accent : p.card_border,
                              std::move(action), ui::UiIcon::UpdateArrow, 32.0f);
    card.child(w::setting_row("sys_upd_row", 0, tr("软件版本"), status_text, p, std::move(btn), {}, false));
    return into_any_element(std::move(card));
}

} // namespace

// Artboard 06 — Clean 3-Group Grouped Settings List (ZERO 2x2 tile wall, ZERO 4-button strip!)
AnyElement render_settings_tab(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& /*cbs*/, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto root = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden().bg(p.canvas);

    const std::string kernel_ver = vm.kernel_version.empty()
        ? (vm.settings.kernel_version.empty() ? std::string{"cproxy 1.0.0"} : vm.settings.kernel_version)
        : vm.kernel_version;
    root.child(w::tab_header(
        tr("设置"), p, ctx.safe_top,
        w::status_badge(kernel_ver, p.subtle, p.text_secondary, p.card_border),
        false));

    auto& scroll = ctx.router.scroll_for(MobileRouter::route_key_for_tab(MainTab::Settings));
    auto body = div().id("settings_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false)
                    .px(px(16.0f)).pt(px(4.0f)).pb(px(18.0f));

    auto inner = div().flex().flex_col().w_full().gap(px(12.0f))
                     .paint_offset({px(0.0f), px(ctx.overscroll_y_dp)});

    // Group 1: 核心管理 (订阅管理 · 分应用代理 · 分流规则)
    inner.child(w::section_title(tr("核心管理", "Core Management"), p));
    auto core_card = w::card_box(p, 14.0f, 2.0f, 16.0f);

    std::uint32_t active_nodes = 0;
    for (const auto& pr : vm.profiles) {
        if (pr.active || pr.id == vm.active_profile_id) { active_nodes = pr.node_count; break; }
    }
    if (active_nodes == 0 && !vm.groups.empty()) active_nodes = static_cast<std::uint32_t>(vm.groups.front().nodes.size());
    const std::string prof_val = vm.active_profile_name.empty() || vm.active_profile_name == "-"
        ? (std::to_string(vm.profiles.size()) + " " + std::string{tr("订阅")})
        : (vm.active_profile_name + (active_nodes > 0 ? (" · " + std::to_string(active_nodes) + " " + std::string{tr("节点")}) : std::string{}));
    core_card.child(grouped_icon_row(
        "set_row_prof", 0,
        into_any_element(ui::render_icon(ui::UiIcon::Profiles, p.accent, 17.0f)), p.accent_soft,
        tr("订阅管理", "Subscriptions"), {},
        text_chevron(prof_val, p), p,
        [&ctx]() { ctx.navigate_subpage(SubPage::Profiles); }, false));

    const int scope_mode = static_cast<int>(vm.settings.tun_scope_mode);
    const std::string pkgs_json = build_packages_json(vm.tun_scope_entries);
    core_card.child(grouped_icon_row(
        "set_row_apps", 1,
        into_any_element(ui::render_icon(ui::UiIcon::Apps, p.accent, 17.0f)), p.accent_soft,
        tr("分应用代理", "Per-App Proxy"), {},
        text_chevron(per_app_summary(vm), p), p,
        [&ctx, scope_mode, pkgs_json]() {
            if (ctx.host.open_per_app_picker) ctx.host.open_per_app_picker(scope_mode, pkgs_json);
        }, true));

    const std::string rules_val = std::to_string(vm.rule_packs.size()) + " " +
        std::string{tr("组内置", "built-in")} + " · " +
        std::string{vm.builtin_rules_enabled ? tr("已启用", "On") : tr("已停用", "Off")};
    core_card.child(grouped_icon_row(
        "set_row_rules", 2,
        into_any_element(ui::render_icon(ui::UiIcon::Rules, p.success, 17.0f)), p.success_bg,
        tr("分流规则", "Routing Rules"), {},
        text_chevron(rules_val, p), p,
        [&ctx]() { ctx.navigate_subpage(SubPage::Rules); }, true));
    inner.child(std::move(core_card));

    // Group 2: 外观与语言 (外观 inline animated 3-segment · 语言与强调色)
    inner.child(w::section_title(tr("外观与语言", "Appearance & Language"), p));
    auto app_card = w::card_box(p, 14.0f, 2.0f, 16.0f);

    const std::array<std::string_view, 3> theme_labels{{
        tr("浅色", "Light"), tr("深色", "Dark"), tr("自动", "Auto"),
    }};
    std::size_t theme_idx = 2;
    if (vm.settings.appearance_mode == AppearanceMode::Light) theme_idx = 0;
    else if (vm.settings.appearance_mode == AppearanceMode::Dark) theme_idx = 1;

    auto theme_seg_wrap = div().w(px(164.0f)).flex_shrink_0();
    theme_seg_wrap.child(w::segmented_control(
        "set_appear_seg", theme_labels, theme_idx, p, ctx,
        [&ctx](std::size_t idx) {
            if (!ctx.set_appearance) return;
            if (idx == 0) ctx.set_appearance(AppearanceMode::Light);
            else if (idx == 1) ctx.set_appearance(AppearanceMode::Dark);
            else ctx.set_appearance(AppearanceMode::System);
        },
        32.0f, 10.0f, 11.5f));

    app_card.child(grouped_icon_row(
        "set_row_appear", 0,
        into_any_element(ui::render_icon(ui::UiIcon::Palette, p.accent, 17.0f)), p.accent_soft,
        tr("外观", "Theme"), {},
        into_any_element(std::move(theme_seg_wrap)), p, {}, false));

    const std::uint32_t cur_hex = ctx.accent_hex == 0 ? kDefaultAccentHex : ctx.accent_hex;
    const std::string lang_accent_val =
        std::string{i18n::is_zh() ? "简体中文" : "English"} + " · " + std::string{accent_name(cur_hex)};
    app_card.child(grouped_icon_row(
        "set_row_lang_accent", 1,
        into_any_element(ui::render_icon(ui::UiIcon::Globe, p.accent, 17.0f)), p.accent_soft,
        tr("语言与强调色", "Language & Accent"), {},
        text_chevron(lang_accent_val, p, hex(cur_hex)), p,
        [&ctx]() { ctx.navigate_subpage(SubPage::Appearance); }, true));
    inner.child(std::move(app_card));

    // Group 3: 工具与高级 (流量统计与连接 · 诊断与日志 · 高级设置)
    inner.child(w::section_title(tr("工具与高级", "Tools & Advanced"), p));
    auto tools_card = w::card_box(p, 14.0f, 2.0f, 16.0f);

    const std::string stats_sub = std::string{tr("累计")} + " " + vm.total_traffic + " · " +
        std::to_string(vm.active_connections_count) + " " + std::string{tr("连接")};
    tools_card.child(grouped_icon_row(
        "set_row_stats", 0,
        into_any_element(ui::render_icon(ui::UiIcon::Stats, p.accent, 17.0f)), p.accent_soft,
        tr("流量统计与连接", "Traffic & Connections"), stats_sub,
        into_any_element(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f)), p,
        [&ctx]() { ctx.navigate_subpage(SubPage::Stats); }, false));

    tools_card.child(grouped_icon_row(
        "set_row_diag", 1,
        into_any_element(ui::render_icon(ui::UiIcon::Diagnostics, p.success, 17.0f)), p.success_bg,
        tr("诊断与日志", "Diagnostics & Logs"),
        tr("连通性检测与内核日志", "Link checks, website probe & logs"),
        into_any_element(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f)), p,
        [&ctx]() { ctx.navigate_subpage(SubPage::DiagnosticsLogs); }, true));

    tools_card.child(grouped_icon_row(
        "set_row_adv", 2,
        w::render_sliders_icon(p.text_secondary, 17.0f), p.subtle,
        tr("高级设置", "Advanced Settings"),
        tr("DNS · 同步 · 固定地区 · 内核", "DNS · Sync · Region Lock · Core"),
        into_any_element(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f)), p,
        [&ctx]() { ctx.navigate_subpage(SubPage::AdvancedNetwork); }, true));
    inner.child(std::move(tools_card));

    // Centered footer caption
    auto footer = div().flex().items_center().justify_center().w_full().pt(px(6.0f)).pb(px(12.0f));
    footer.child(text(vm.settings.app_version + " · " + kernel_ver)
                     .size(px(12.0f)).color(p.muted));
    inner.child(std::move(footer));

    body.child(std::move(inner));
    root.child(std::move(body));
    return into_any_element(std::move(root));
}

// Clean Language, Accent, Keep-Alive & Update Subpage (NO decorative fake QS/notification preview cards!)
AnyElement render_system_integration_subpage(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    auto root = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden().bg(p.canvas);
    root.child(w::subpage_header(
        tr("语言、外观与更新", "Language, Accent & Update"), p, ctx.safe_top,
        [&ctx]() { ctx.navigate_back(); }));

    auto& scroll = ctx.router.scroll_for(MobileRouter::route_key_for_subpage(ctx.router.current_subpage()));
    auto body = div().id("sys_int_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false)
                    .px(px(16.0f)).pt(px(10.0f)).pb(px(18.0f));

    auto inner = div().flex().flex_col().w_full().gap(px(12.0f))
                     .paint_offset({px(0.0f), px(ctx.overscroll_y_dp)});

    // 1. Language
    inner.child(w::section_title(tr("界面语言", "Language"), p));
    auto lang_card = w::card_box(p, 14.0f, 10.0f, 16.0f);
    lang_card.gap(px(6.0f));
    const std::array<std::string_view, 2> lang_labels{{"简体中文", "English"}};
    lang_card.child(w::segmented_control(
        "sys_lang_seg", lang_labels, i18n::is_zh() ? 0u : 1u, p, ctx,
        [&cbs](std::size_t idx) {
            if (cbs.on_select_language) cbs.on_select_language(idx == 0 ? Language::ZhCn : Language::EnUs);
        },
        36.0f, 10.0f, 12.5f));
    lang_card.child(w::setting_row(
        "sys_terms", 0, tr("中文术语显示"),
        tr("将规则与策略类型翻译为通俗中文", "Translate rule & policy terms to Chinese"),
        p, w::switch_toggle("sys_terms_sw", 0, vm.settings.localize_terms, p,
                            [&cbs, on = vm.settings.localize_terms]() {
                                if (cbs.on_set_localize_terms) cbs.on_set_localize_terms(!on);
                            }),
        {}, true));
    inner.child(std::move(lang_card));

    // 2. 8 Live Interactive Accent Color Dots
    inner.child(w::section_title(tr("主题强调色", "Accent Color"), p));
    auto acc_card = w::card_box(p, 14.0f, 14.0f, 16.0f);
    acc_card.gap(px(10.0f));
    auto dots = div().flex().flex_row().flex_wrap().items_center().justify_between().gap(px(8.0f)).w_full();
    const std::uint32_t cur_hex = ctx.accent_hex == 0 ? kDefaultAccentHex : ctx.accent_hex;
    for (std::size_t i = 0; i < kAccentSwatches.size(); ++i) {
        const std::uint32_t sw = kAccentSwatches[i];
        const bool sel = (cur_hex == sw);
        const Hsla chk_fg = (sw == 0x06B6D4 || sw == 0x10B981 || sw == 0xF59E0B) ? hex(0x111318) : white();
        auto ring = div().id("sys_accent_dot", static_cast<std::uint64_t>(i))
                        .flex().items_center().justify_center().w(px(36.0f)).h(px(36.0f)).rounded(px(18.0f))
                        .border_1().border_color(sel ? hex(sw) : hsla(0.0f, 0.0f, 0.0f, 0.0f))
                        .on_click([&ctx, sw](const ClickEvent&, Window&, App&) { if (ctx.set_accent) ctx.set_accent(sw); });
        auto dot = div().flex().items_center().justify_center().w(px(28.0f)).h(px(28.0f)).rounded(px(14.0f)).bg(hex(sw));
        if (sel) dot.child(ui::render_icon(ui::UiIcon::Check, chk_fg, 13.5f));
        ring.child(std::move(dot));
        dots.child(std::move(ring));
    }
    acc_card.child(std::move(dots));
    auto acc_foot = div().flex().flex_row().items_center().justify_between().w_full().pt(px(2.0f));
    acc_foot.child(text(std::string{tr("当前配色", "Selected")} + " · " + std::string{accent_name(cur_hex)})
                       .size(px(12.0f)).color(p.text_secondary));
    acc_foot.child(w::pill_button("sys_reset_acc", 0, tr("恢复默认", "Reset"), p.subtle, p.text_secondary, p.card_border,
                                  [&ctx]() { if (ctx.set_accent) ctx.set_accent(kDefaultAccentHex); }, std::nullopt, 28.0f));
    acc_card.child(std::move(acc_foot));
    inner.child(std::move(acc_card));

    // 3. Keep-Alive & Updates
    inner.child(w::section_title(tr("后台保活与更新", "Keep-Alive & Updates"), p));
    inner.child(build_update_card(vm, cbs, ctx));

    auto sys_card = w::card_box(p, 14.0f, 2.0f, 16.0f);
    sys_card.child(w::setting_row(
        "sys_battery", 0, tr("后台防杀保活", "Battery Keep-Alive"),
        tr("忽略电池优化以防止断连", "Ignore battery optimization for VPN"),
        p, w::status_badge(ctx.battery_exempt ? tr("已豁免", "Exempt") : tr("未豁免", "Restricted"),
                           ctx.battery_exempt ? p.success_bg : p.warn_bg,
                           ctx.battery_exempt ? p.success : p.warn,
                           ctx.battery_exempt ? p.success_border : p.warning_border),
        [&ctx]() { if (ctx.host.ui_action) ctx.host.ui_action("battery", 0); }, false));
    sys_card.child(w::setting_row(
        "sys_onboarding", 1, tr("重新查看引导", "Reopen Onboarding"),
        tr("语言、订阅导入与保护偏好", "Language, import & protection setup"),
        p, into_any_element(ui::render_icon(ui::UiIcon::ChevronRight, p.muted, 15.0f)),
        [&ctx]() { ctx.onboarding_step = 0; ctx.navigate_subpage(SubPage::Welcome); }, true));
    inner.child(std::move(sys_card));

    body.child(std::move(inner));
    root.child(std::move(body));
    return into_any_element(std::move(root));
}

} // namespace cclash::android::views
