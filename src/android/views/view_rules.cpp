#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <initializer_list>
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
using cclash::i18n::is_zh;
using cclash::i18n::tr;

constexpr int kSubRulesPerPage = 50;

int& sub_rules_page_state(const std::string& q) {
    static std::string last_q;
    static int page = 0;
    if (last_q != q) { last_q = q; page = 0; }
    return page;
}

AnyElement make_policy_badge(std::string_view raw, std::string_view disp, bool enabled, const ui::UiPalette& p) {
    Hsla bg = p.accent_soft, fg = p.accent, bd = p.accent_border;
    if (domain::iequals(raw, "DIRECT")) { bg = p.success_bg; fg = p.success; bd = p.success_border; }
    else if (domain::iequals(raw, "REJECT") || domain::iequals(raw, "REJECT-DROP")) {
        bg = p.danger_bg; fg = p.danger; bd = p.danger_border;
    }
    if (!enabled) { bg = p.subtle; fg = p.muted; bd = p.card_border; }
    return ui_widgets::status_badge(disp.empty() ? raw : disp, bg, fg, bd);
}

AnyElement make_search_pill(
    std::string_view id, const std::string& q, const ui::UiPalette& p,
    const std::function<void(std::string_view, std::string_view, std::string_view, std::string_view)>& open_p,
    const std::function<void(std::string)>& on_clear) {
    auto pill = div().id(id).flex().flex_row().items_center().justify_between()
                    .flex_1().min_w_0().h(px(34.0f)).px(px(12.0f)).gap(px(8.0f))
                    .rounded(px(17.0f)).bg(p.card).border_1().border_color(p.card_border)
                    .on_click([open_p, q](const ClickEvent&, Window&, App&) {
                        if (open_p) open_p("rule_search", tr("搜索..."), tr("搜索..."), q);
                    });
    auto l = div().flex().flex_row().items_center().gap(px(7.0f)).flex_1().min_w_0();
    l.child(ui::render_icon(ui::UiIcon::Search, p.muted, 14.0f));
    l.child(text(q.empty() ? std::string{tr("搜索...")} : q)
                .size(px(12.0f)).color(q.empty() ? p.muted : p.text).ellipsis());
    pill.child(std::move(l));
    if (!q.empty()) {
        auto clr = div().id(std::string{id} + "_clr").flex().items_center().justify_center()
                       .w(px(22.0f)).h(px(22.0f)).rounded(px(11.0f)).bg(p.subtle).flex_shrink_0()
                       .on_click([on_clear](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           if (on_clear) on_clear({});
                       });
        clr.child(ui::render_icon(ui::UiIcon::Close, p.text_secondary, 11.0f));
        pill.child(std::move(clr));
    }
    return into_any_element(std::move(pill));
}

AnyElement make_pack_mode_switch(
    std::size_t idx, const std::string& id, domain::RulePackMode mode, const ui::UiPalette& p,
    const std::function<void(std::string, domain::RulePackMode)>& on_set) {
    const std::array<std::pair<domain::RulePackMode, std::string_view>, 3> opts{{
        {domain::RulePackMode::Off, tr("关")},
        {domain::RulePackMode::Direct, tr("直连")},
        {domain::RulePackMode::Proxy, tr("代理")},
    }};
    auto bar = div().flex().flex_row().items_center().h(px(28.0f)).p(px(2.0f)).gap(px(2.0f))
                   .rounded(px(8.0f)).bg(p.subtle).border_1().border_color(p.card_border).flex_shrink_0();
    for (std::size_t j = 0; j < opts.size(); ++j) {
        const auto m = opts[j].first;
        const bool act = (mode == m);
        Hsla bg = hsla(0.0f, 0.0f, 0.0f, 0.0f), fg = p.text_secondary;
        if (act) {
            bg = (m == domain::RulePackMode::Off) ? p.card : (m == domain::RulePackMode::Direct ? p.success : p.accent);
            fg = (m == domain::RulePackMode::Off) ? p.text : p.on_accent;
        }
        auto seg = div().id("rp_mode", static_cast<std::uint64_t>(idx * 4u + j))
                       .flex().items_center().justify_center().h_full().px(px(8.0f)).rounded(px(6.0f)).bg(bg)
                       .on_click([id, m, on_set](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           if (on_set) on_set(id, m);
                       });
        seg.child(text(opts[j].second).size(px(10.5f))
                      .weight(act ? FontWeight::Bold : FontWeight::Medium).color(fg).no_wrap());
        bar.child(std::move(seg));
    }
    return into_any_element(std::move(bar));
}

bool matches_any(std::string_view q, std::initializer_list<std::string_view> fields) noexcept {
    if (q.empty()) return true;
    for (const auto f : fields) {
        if (domain::icontains(f, q)) return true;
    }
    return false;
}

AnyElement make_icon_btn(
    std::string_view id, std::uint64_t key, ui::UiIcon ic, Hsla fg, const ui::UiPalette& p, std::function<void()> fn) {
    auto b = div().id(id, key).flex().items_center().justify_center().w(px(28.0f)).h(px(28.0f)).rounded(px(8.0f)).bg(p.subtle)
                 .on_click([cb = std::move(fn)](const ClickEvent& ev, Window&, App&) { ev.stop_propagation(); if (cb) cb(); });
    b.child(ui::render_icon(ic, fg, 13.5f));
    return into_any_element(std::move(b));
}

AnyElement build_custom_stage(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx, ScrollHandle& scroll) {
    const auto& p = ctx.palette;
    auto open_new = [router = &ctx.router, req = ctx.request_render]() { router->open_sheet(CustomRuleEditSheet{}); if (req) req(); };
    auto top = div().flex().flex_row().items_center().gap(px(8.0f)).w_full()
                   .px(px(14.0f)).py(px(8.0f)).border_b_1().border_color(p.divider).flex_shrink_0();
    top.child(make_search_pill("rules_custom_srch", vm.rules_search, p, ctx.open_prompt, cbs.on_rules_search_changed));
    top.child(ui_widgets::pill_button("rules_add_custom", 0, tr("新建规则"), p.accent, p.on_accent, p.accent, open_new, ui::UiIcon::Plus, 34.0f));

    auto list = div().id("rules_custom_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false).px(px(14.0f)).py(px(10.0f)).gap(px(8.0f));
    std::size_t shown = 0;
    for (std::size_t i = 0; i < vm.custom_rules.size(); ++i) {
        const auto& r = vm.custom_rules[i];
        if (!matches_any(vm.rules_search, {r.rule_type, r.display_rule_type, r.payload, r.display_payload, r.policy, r.display_policy})) continue;
        ++shown;
        auto card = ui_widgets::card_box(p, 12.0f, 10.0f, 13.0f).id("crule_card", static_cast<std::uint64_t>(i));
        card.gap(px(8.0f));
        auto r1 = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
        auto r1l = div().flex().flex_row().items_center().gap(px(7.0f)).flex_1().min_w_0();
        r1l.child(ui_widgets::status_badge(r.display_rule_type.empty() ? r.rule_type : r.display_rule_type, p.subtle, p.text_secondary, p.card_border));
        r1l.child(text(r.display_payload.empty() ? r.payload : r.display_payload)
                      .size(px(13.0f)).weight(FontWeight::SemiBold).color(r.enabled ? p.text : p.muted).ellipsis());
        r1.child(std::move(r1l));
        r1.child(ui_widgets::switch_toggle("crule_sw", static_cast<std::uint64_t>(i), r.enabled, p,
                                           [id = r.id, next = !r.enabled, cb = cbs.on_toggle_custom_rule]() { if (cb) cb(id, next); }));
        card.child(std::move(r1));
        auto r2 = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full();
        r2.child(make_policy_badge(r.policy, r.display_policy, r.enabled, p));
        auto acts = div().flex().flex_row().items_center().gap(px(6.0f)).flex_shrink_0();
        acts.child(make_icon_btn("crule_edit", i, ui::UiIcon::EditPen, p.text_secondary, p, [router = &ctx.router, req = ctx.request_render, r]() {
            router->open_sheet(CustomRuleEditSheet{r.id, r.rule_type, r.payload, r.policy, r.enabled, false}); if (req) req();
        }));
        acts.child(make_icon_btn("crule_up", i, ui::UiIcon::ChevronUp, p.text_secondary, p, [id = r.id, cb = cbs.on_reorder_custom_rule]() { if (cb) cb(id, -1); }));
        acts.child(make_icon_btn("crule_dn", i, ui::UiIcon::ChevronDown, p.text_secondary, p, [id = r.id, cb = cbs.on_reorder_custom_rule]() { if (cb) cb(id, +1); }));
        acts.child(make_icon_btn("crule_del", i, ui::UiIcon::Trash, p.danger, p, [id = r.id, cb = cbs.on_delete_custom_rule]() { if (cb) cb(id); }));
        r2.child(std::move(acts));
        card.child(std::move(r2));
        list.child(into_any_element(std::move(card)));
    }
    if (shown == 0) {
        auto btn = ui_widgets::pill_button("rules_empty_add", 0, tr("新建规则"), p.accent, p.on_accent, p.accent, open_new, ui::UiIcon::Plus, 34.0f);
        list.child(ui_widgets::empty_state_card(
            ui::UiIcon::Rules, tr("自定义规则"), tr("添加最高优先级的自定义分流规则", "Add highest-priority custom routing rules"), p, std::move(btn)));
    }
    auto wrap = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden();
    wrap.child(std::move(top));
    wrap.child(std::move(list));
    return into_any_element(std::move(wrap));
}

AnyElement build_builtin_stage(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx, ScrollHandle& scroll) {
    const auto& p = ctx.palette;
    const bool detailed = (vm.builtin_detail_level == domain::BuiltinDetailLevel::Detailed);
    auto top = div().flex().flex_col().w_full().px(px(14.0f)).py(px(8.0f)).gap(px(8.0f)).border_b_1().border_color(p.divider).flex_shrink_0();
    auto row1 = div().flex().flex_row().items_center().gap(px(7.0f)).w_full();
    row1.child(make_search_pill("rules_builtin_srch", vm.rules_search, p, ctx.open_prompt, cbs.on_rules_search_changed));
    row1.child(ui_widgets::pill_button(
        "rules_detail_btn", 0, detailed ? tr("详细") : tr("简略"),
        detailed ? p.accent_soft : p.card, detailed ? p.accent : p.text_secondary, detailed ? p.accent_border : p.card_border,
        [detailed, cb = cbs.on_set_builtin_detail_level]() {
            if (cb) cb(detailed ? domain::BuiltinDetailLevel::Compact : domain::BuiltinDetailLevel::Detailed);
        }, std::nullopt, 34.0f));
    row1.child(ui_widgets::pill_button("rules_reset_btn", 0, tr("重置"), p.card, p.text_secondary, p.card_border,
                                       [cb = cbs.on_reset_builtin_rules]() { if (cb) cb(); }, std::nullopt, 34.0f));
    top.child(std::move(row1));

    constexpr std::array<domain::RulePackCategory, 11> kCats{{
        domain::RulePackCategory::All, domain::RulePackCategory::Lan, domain::RulePackCategory::Office,
        domain::RulePackCategory::Game, domain::RulePackCategory::Scholar, domain::RulePackCategory::Ai,
        domain::RulePackCategory::System, domain::RulePackCategory::Dev, domain::RulePackCategory::Comm,
        domain::RulePackCategory::Media, domain::RulePackCategory::Download,
    }};
    auto cat_strip = div().id("rules_cat_strip").flex().flex_row().flex_wrap().items_center().gap(px(6.0f)).w_full();
    for (std::size_t i = 0; i < kCats.size(); ++i) {
        cat_strip.child(ui_widgets::chip_pill("rules_cat", static_cast<std::uint64_t>(i), domain::category_label(kCats[i], is_zh()),
                                              vm.builtin_category == kCats[i], p, [cat = kCats[i], cb = cbs.on_set_builtin_category]() { if (cb) cb(cat); }));
    }
    top.child(std::move(cat_strip));

    auto list = div().id("rules_builtin_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false).px(px(14.0f)).py(px(10.0f)).gap(px(8.0f));
    std::size_t shown = 0;
    for (std::size_t i = 0; i < vm.rule_packs.size(); ++i) {
        const auto& pk = vm.rule_packs[i];
        if (vm.builtin_category != domain::RulePackCategory::All && pk.category != vm.builtin_category) continue;
        if (!matches_any(vm.rules_search, {pk.title, pk.subtitle, pk.search_keywords, pk.detail_line_1, pk.detail_line_2})) continue;
        ++shown;
        auto card = ui_widgets::card_box(p, 12.0f, 10.0f, 13.0f).id("rpack_card", static_cast<std::uint64_t>(i));
        card.gap(px(7.0f));
        auto r1 = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
        auto txt = div().flex().flex_col().flex_1().min_w_0().gap(px(2.0f));
        txt.child(text(pk.title).size(px(13.0f)).weight(FontWeight::Bold).color(p.text).ellipsis());
        if (!pk.subtitle.empty()) txt.child(text(pk.subtitle).size(px(11.0f)).color(p.text_secondary).ellipsis());
        r1.child(std::move(txt));
        r1.child(make_pack_mode_switch(i, pk.id, pk.mode, p, cbs.on_set_rule_pack_mode));
        card.child(std::move(r1));

        const bool off = (pk.mode == domain::RulePackMode::Off);
        auto r2 = div().flex().flex_row().items_center().justify_between().gap(px(8.0f)).w_full();
        r2.child(text(tr("目标策略")).size(px(11.0f)).color(p.muted).no_wrap());
        const std::string pol = pk.display_policy.empty() ? pk.resolved_policy : pk.display_policy;
        auto pol_btn = div().id("rpack_pol", static_cast<std::uint64_t>(i)).flex().flex_row().items_center().gap(px(4.0f))
                           .h(px(24.0f)).px(px(9.0f)).rounded(px(12.0f)).bg(off ? p.subtle : p.accent_soft)
                           .border_1().border_color(off ? p.card_border : p.accent_border)
                           .on_click([router = &ctx.router, req = ctx.request_render, id = pk.id, ttl = pk.title, cur = pk.resolved_policy](
                                         const ClickEvent&, Window&, App&) {
                               router->open_sheet(RulePolicySheet{id, ttl, cur}); if (req) req();
                           });
        pol_btn.child(text(pol.empty() ? std::string{tr("未启用")} : pol).size(px(10.5f)).weight(FontWeight::SemiBold)
                          .color(off ? p.muted : p.accent).ellipsis());
        pol_btn.child(ui::render_icon(ui::UiIcon::ChevronDown, p.text_secondary, 11.0f));
        r2.child(std::move(pol_btn));
        card.child(std::move(r2));
        if (detailed && (!pk.detail_line_1.empty() || !pk.detail_line_2.empty())) {
            auto det = div().flex().flex_col().w_full().px(px(9.0f)).py(px(7.0f)).gap(px(3.0f)).rounded(px(8.0f)).bg(p.subtle);
            if (!pk.detail_line_1.empty()) det.child(text(pk.detail_line_1).size(px(10.5f)).color(p.text_secondary).ellipsis());
            if (!pk.detail_line_2.empty()) det.child(text(pk.detail_line_2).size(px(10.5f)).color(p.muted).ellipsis());
            card.child(std::move(det));
        }
        list.child(into_any_element(std::move(card)));
    }
    if (shown == 0) {
        list.child(ui_widgets::empty_state_card(
            ui::UiIcon::Search, tr("暂无匹配规则", "No Matching Rules"), tr("尝试切换分类或清除搜索词", "Try another category or clear search"), p));
    }
    auto wrap = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden();
    wrap.child(std::move(top));
    wrap.child(std::move(list));
    return into_any_element(std::move(wrap));
}

AnyElement build_subscription_stage(
    const ui::WorkbenchState& vm, const ui::WorkbenchCallbacks& cbs, MobileUiContext& ctx, ScrollHandle& scroll) {
    const auto& p = ctx.palette;
    std::vector<const ui::UiRuleRow*> matched;
    if (vm.subscription_rules) {
        matched.reserve(vm.subscription_rules->size());
        for (const auto& r : *vm.subscription_rules) {
            if (matches_any(vm.rules_search, {r.rule_type, r.display_rule_type, r.payload, r.display_payload, r.policy, r.display_policy})) {
                matched.push_back(&r);
            }
        }
    }
    const int total = static_cast<int>(matched.size());
    const int total_pages = std::max(1, (total + kSubRulesPerPage - 1) / kSubRulesPerPage);
    int& page_idx = sub_rules_page_state(vm.rules_search);
    page_idx = std::clamp(page_idx, 0, total_pages - 1);
    const int start_i = page_idx * kSubRulesPerPage;
    const int end_i = std::min(total, start_i + kSubRulesPerPage);

    auto top = div().flex().flex_row().items_center().gap(px(8.0f)).w_full()
                   .px(px(14.0f)).py(px(8.0f)).border_b_1().border_color(p.divider).flex_shrink_0();
    top.child(make_search_pill("rules_sub_srch", vm.rules_search, p, ctx.open_prompt, cbs.on_rules_search_changed));
    top.child(ui_widgets::status_badge(std::to_string(total), p.subtle, p.text_secondary, p.card_border));

    auto list = div().id("rules_sub_scroll").flex().flex_col().flex_1().w_full().min_w_0()
                    .overflow_y_scroll().track_scroll(scroll).show_scrollbar(false).px(px(14.0f)).py(px(10.0f)).gap(px(6.0f));
    if (matched.empty()) {
        list.child(ui_widgets::empty_state_card(
            ui::UiIcon::Rules, tr("订阅规则"), tr("当前订阅未包含匹配的分流规则", "No matching subscription rules found"), p));
    } else {
        for (int idx = start_i; idx < end_i; ++idx) {
            const auto& r = *matched[static_cast<std::size_t>(idx)];
            auto card = ui_widgets::card_box(p, 11.0f, 9.0f, 11.0f).id("srule_row", static_cast<std::uint64_t>(idx));
            card.gap(px(5.0f));
            auto r1 = div().flex().flex_row().items_center().justify_between().gap(px(6.0f)).w_full();
            auto r1l = div().flex().flex_row().items_center().gap(px(6.0f)).flex_1().min_w_0();
            r1l.child(text("#" + std::to_string(r.index > 0 ? r.index : static_cast<std::uint32_t>(idx + 1))).size(px(10.5f)).color(p.muted).no_wrap());
            r1l.child(ui_widgets::status_badge(r.display_rule_type.empty() ? r.rule_type : r.display_rule_type, p.subtle, p.text_secondary, p.card_border));
            r1.child(std::move(r1l));
            r1.child(make_policy_badge(r.policy, r.display_policy, vm.subscription_rules_enabled, p));
            card.child(std::move(r1));
            const std::string& pl = r.display_payload.empty() ? r.payload : r.display_payload;
            card.child(text(pl.empty() ? std::string{"*"} : pl).size(px(12.0f)).color(p.text).ellipsis());
            list.child(into_any_element(std::move(card)));
        }
        if (total_pages > 1) {
            auto pager = div().flex().flex_row().items_center().justify_between().w_full().pt(px(6.0f)).pb(px(4.0f));
            auto step_pg = [router = &ctx.router, req = ctx.request_render, q = vm.rules_search, total_pages](int d) {
                int& cur = sub_rules_page_state(q);
                cur = std::clamp(cur + d, 0, total_pages - 1);
                router->reset_scroll(MobileRouter::route_key_for_tab(MainTab::Rules));
                if (req) req();
            };
            pager.child(ui_widgets::pill_button("srule_prev", 0, tr("上一页", "Prev"), p.card, page_idx > 0 ? p.text : p.muted, p.card_border,
                                                [step_pg, ok = (page_idx > 0)]() { if (ok) step_pg(-1); }, ui::UiIcon::ChevronLeft, 32.0f));
            pager.child(text(std::to_string(page_idx + 1) + " / " + std::to_string(total_pages) +
                             " (" + std::to_string(start_i + 1) + "-" + std::to_string(end_i) + ")")
                            .size(px(11.5f)).weight(FontWeight::SemiBold).color(p.text_secondary).no_wrap());
            pager.child(ui_widgets::pill_button("srule_next", 0, tr("下一页", "Next"), p.card, page_idx + 1 < total_pages ? p.text : p.muted, p.card_border,
                                                [step_pg, ok = (page_idx + 1 < total_pages)]() { if (ok) step_pg(+1); }, ui::UiIcon::ChevronRight, 32.0f));
            list.child(std::move(pager));
        }
    }
    auto wrap = div().flex().flex_col().flex_1().w_full().min_w_0().overflow_hidden();
    wrap.child(std::move(top));
    wrap.child(std::move(list));
    return into_any_element(std::move(wrap));
}

} // namespace

AnyElement render_rules_tab(
    const ui::WorkbenchState& vm,
    const ui::WorkbenchCallbacks& cbs,
    MobileUiContext& ctx) {
    const auto& p = ctx.palette;
    ctx.active_rules_stage = static_cast<int>(vm.rules_tab);
    ctx.rules_detail_mode = (vm.builtin_detail_level == domain::BuiltinDetailLevel::Detailed);
    auto& scroll = ctx.router.scroll_for(MobileRouter::route_key_for_tab(MainTab::Rules));

    const std::size_t hdr_cnt =
        (vm.rules_tab == domain::RulesTab::Custom)
            ? vm.custom_rules.size()
            : ((vm.rules_tab == domain::RulesTab::Builtin)
                   ? vm.rule_packs.size()
                   : (vm.subscription_rules ? vm.subscription_rules->size() : 0u));
    auto header = ui_widgets::tab_header(
        tr("规则"), p, ctx.safe_top, ui_widgets::status_badge(std::to_string(hdr_cnt), p.subtle, p.text_secondary, p.card_border), true);

    AnyElement stage_body =
        (vm.rules_tab == domain::RulesTab::Custom)
            ? build_custom_stage(vm, cbs, ctx, scroll)
            : ((vm.rules_tab == domain::RulesTab::Builtin)
                   ? build_builtin_stage(vm, cbs, ctx, scroll)
                   : build_subscription_stage(vm, cbs, ctx, scroll));

    struct StageSpec { domain::RulesTab tab; std::string_view label; bool enabled; std::function<void(bool)> toggle; };
    const std::array<StageSpec, 3> stages{{
        {domain::RulesTab::Custom, tr("自定义", "Custom"), vm.custom_rules_enabled, cbs.on_toggle_custom_rules_stage},
        {domain::RulesTab::Builtin, tr("内置", "Built-in"), vm.builtin_rules_enabled, cbs.on_toggle_builtin_rules_stage},
        {domain::RulesTab::Subscription, tr("订阅", "Sub"), vm.subscription_rules_enabled, cbs.on_toggle_subscription_rules_stage},
    }};
    auto dock = div().flex().flex_row().items_center().gap(px(6.0f)).w_full()
                    .px(px(12.0f)).py(px(8.0f)).bg(p.titlebar).border_t_1().border_color(p.divider).flex_shrink_0();
    for (std::size_t i = 0; i < stages.size(); ++i) {
        const auto& st = stages[i];
        const bool act = (vm.rules_tab == st.tab);
        auto pill = div().id("rules_stage_pill", static_cast<std::uint64_t>(i))
                        .flex().flex_row().flex_1().items_center().justify_center().gap(px(6.0f))
                        .h(px(36.0f)).px(px(8.0f)).rounded(px(11.0f))
                        .bg(act ? p.accent_soft : p.subtle).border_1().border_color(act ? p.accent_border : p.card_border)
                        .on_click([tab = st.tab, cb = cbs.on_set_rules_tab, router = &ctx.router](
                                      const ClickEvent&, Window&, App&) {
                            router->reset_scroll(MobileRouter::route_key_for_tab(MainTab::Rules));
                            if (cb) cb(tab);
                        });
        auto dot = div().id("rules_stage_tog", static_cast<std::uint64_t>(i))
                       .flex().items_center().justify_center().w(px(18.0f)).h(px(18.0f))
                       .rounded(px(9.0f)).bg(st.enabled ? p.success_bg : p.card).flex_shrink_0()
                       .on_click([next = !st.enabled, cb = st.toggle](const ClickEvent& ev, Window&, App&) {
                           ev.stop_propagation();
                           if (cb) cb(next);
                       });
        dot.child(div().w(px(8.0f)).h(px(8.0f)).rounded_full().bg(st.enabled ? p.success : p.muted));
        pill.child(std::move(dot));
        pill.child(text(st.label).size(px(12.0f)).weight(act ? FontWeight::Bold : FontWeight::Medium)
                       .color(act ? p.accent : (st.enabled ? p.text : p.muted)).no_wrap());
        dock.child(std::move(pill));
    }

    auto page = div().flex().flex_col().size_full().overflow_hidden();
    page.child(std::move(header));
    page.child(std::move(stage_body));
    page.child(std::move(dock));
    return into_any_element(std::move(page));
}

} // namespace cclash::android::views
