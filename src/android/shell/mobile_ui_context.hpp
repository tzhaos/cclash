#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "cclash/ui/workbench_state.hpp"
#include "host/android_host_actions.hpp"
#include "host/app_icon_cache.hpp"
#include "shell/mobile_router.hpp"

// Note: included after `import cgui; import cgui.kit; import cclash.ui.common;`.

namespace cclash::android {

struct MobileUiContext {
    ui::UiPalette palette;
    MobileRouter& router;
    AppIconCache& icons;
    AndroidHostActions& host;
    const ui::WorkbenchCallbacks& callbacks;
    cgui::Window* window = nullptr;

    float viewport_w = 360.0f;
    float viewport_h = 760.0f;
    float safe_top = 0.0f;
    float safe_bottom = 0.0f;
    float density = 1.0f;
    float overscroll_y_dp = 0.0f;

    std::string connected_duration_text{};
    std::string last_toast_message{};
    bool last_toast_visible = false;
    std::uint64_t toast_transition_key = 0;

    std::uint32_t accent_hex = 0;
    bool battery_exempt = false;

    int active_diag_segment = 0; // 0 = Link, 1 = Websites, 2 = Logs
    int active_rules_stage = 1;  // 0 = Custom, 1 = Builtin, 2 = Subscription
    int rules_sub_page_idx = 0;
    bool rules_detail_mode = false;
    int onboarding_step = 0;

    std::function<void()> request_render;
    std::function<void(std::string_view id, std::string_view title, std::string_view hint, std::string_view initial)>
        open_prompt;
    std::function<void(std::uint32_t hex)> set_accent;
    std::function<void(domain::AppearanceMode)> set_appearance;
    std::function<void(std::string_view id, std::string_view value)> apply_prompt_result;
    std::function<void(std::string_view url)> on_deep_link_url;

    [[nodiscard]] ui::UiTab workbench_tab() const noexcept {
        using ui::UiTab;
        switch (router.current_subpage()) {
        case SubPage::None:
            if (router.active_tab == MainTab::Home) return UiTab::Overview;
            if (router.active_tab == MainTab::Nodes) return UiTab::Nodes;
            return UiTab::Settings;
        case SubPage::Profiles: return UiTab::Profiles;
        case SubPage::Rules: return UiTab::Rules;
        case SubPage::Dns: return UiTab::Dns;
        case SubPage::Sync: return UiTab::Sync;
        case SubPage::Connections: return UiTab::Connections;
        case SubPage::Stats: return UiTab::Stats;
        case SubPage::DiagnosticsLogs: return active_diag_segment == 2 ? UiTab::Logs : UiTab::Diagnostics;
        default: return UiTab::Settings;
        }
    }

    void update_route(ui::UiTab previous) {
        const auto current = workbench_tab();
        if (current != previous) callbacks.on_select_tab(current);
        request_render();
    }

    void navigate_subpage(SubPage page) {
        const auto previous = workbench_tab();
        router.push_subpage(page);
        update_route(previous);
    }

    void replace_subpage(SubPage page) {
        const auto previous = workbench_tab();
        router.replace_subpage(page);
        update_route(previous);
    }

    bool navigate_back() {
        const auto previous = workbench_tab();
        if (!router.pop_back()) return false;
        update_route(previous);
        return true;
    }

    void navigate_tab(MainTab tab, SubPage page = SubPage::None) {
        const auto previous = workbench_tab();
        router.select_tab(tab);
        if (page != SubPage::None) router.push_subpage(page);
        update_route(previous);
    }
};

} // namespace cclash::android
