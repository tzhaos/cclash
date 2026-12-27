#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <string_view>

#include "cclash/domain/types.hpp"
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

    float viewport_w = 360.0f;
    float viewport_h = 760.0f;
    float safe_top = 0.0f;
    float safe_bottom = 0.0f;
    float density = 1.0f;

    std::uint32_t accent_hex = 0;
    int update_download_percent = -1;
    bool battery_exempt = false;
    bool sort_nodes_by_delay = true;
    bool hide_timeout_nodes = false;

    int active_diag_segment = 0; // 0 = Link, 1 = Websites, 2 = Logs
    int active_rules_stage = 1;  // 0 = Custom, 1 = Builtin, 2 = Subscription
    int rules_sub_page_idx = 0;
    bool rules_detail_mode = false;
    bool logs_paused = false;
    int logs_filter = -1;        // -1 = All, 0 = Debug, 1 = Info, 2 = Warn, 3 = Error
    bool conns_paused = false;
    std::string selected_conn_id;
    int onboarding_step = 0;

    std::function<void()> request_render;
    std::function<void(std::string_view id, std::string_view title, std::string_view hint, std::string_view initial)>
        open_prompt;
    std::function<void(std::uint32_t hex)> set_accent;
    std::function<void(domain::AppearanceMode)> set_appearance;
    std::function<void(std::string_view id, std::string_view value)> apply_prompt_result;
    std::function<void(std::string_view url)> on_deep_link_url;

    // Navigation helpers that keep Kotlin page-visibility monitors synchronized.
    void sync_page_monitors(SubPage prev, SubPage next) {
        if (!host.ui_action) return;
        if (prev == SubPage::Connections && next != SubPage::Connections) {
            host.ui_action("connections", 0);
        } else if (prev != SubPage::Connections && next == SubPage::Connections) {
            host.ui_action("connections", 1);
        }
        if (prev == SubPage::SystemIntegration && next != SubPage::SystemIntegration) {
            host.ui_action("updates", 0);
        } else if (prev != SubPage::SystemIntegration && next == SubPage::SystemIntegration) {
            host.ui_action("updates", 1);
        }
    }

    void navigate_subpage(SubPage page) {
        const SubPage prev = router.current_subpage();
        router.push_subpage(page);
        sync_page_monitors(prev, router.current_subpage());
        if (request_render) request_render();
    }

    void navigate_back() {
        const SubPage prev = router.current_subpage();
        (void)router.pop_back();
        sync_page_monitors(prev, router.current_subpage());
        if (request_render) request_render();
    }

    void navigate_tab(MainTab tab) {
        const SubPage prev = router.current_subpage();
        router.select_tab(tab);
        sync_page_monitors(prev, SubPage::None);
        if (request_render) request_render();
    }
};

} // namespace cclash::android
