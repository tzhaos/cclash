#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <variant>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/types.hpp"

// Note: included after `import cgui;`.

namespace cclash::android {

enum class MainTab : std::uint8_t {
    Home = 0,
    Overview = Home,
    Nodes = 1,
    Settings = 2,
};

enum class SubPage : std::uint8_t {
    None = 0,
    Profiles,
    Rules,
    Appearance,
    Dns,
    Sync,
    Connections,
    Stats,
    DiagnosticsLogs,
    SystemIntegration,
    AdvancedNetwork,
    Welcome,
};

struct NoSheet {};

struct ImportProfileSheet {
    std::string url;
    std::string name;
};

struct NodesFilterSheet {
    std::string search;
    std::string region;
    domain::SortMode sort_mode = domain::SortMode::Latency;
    bool hide_timeout = false;
    std::string locked_region;
    bool lock_region_enabled = false;
    bool strict_block = true;
};

struct ConnectionActionsSheet {
    std::string conn_id;
    std::string process;
    std::string app_label;
    std::string host;
};

struct RegionLockSheet {
    std::string selected_region;
    int switch_mode = 0;       // 0 = FailoverOnly, 1 = AutoFastest
    int exhausted_policy = 0;  // 0 = StrictBlock, 1 = FallbackOther
    bool sort_by_delay = true;
    bool hide_timeout = false;
};

struct ProfileActionsSheet {
    std::string profile_id;
};

struct RulePolicySheet {
    std::string pack_id;
    std::string pack_title;
    std::string current_policy;
};

struct StatsActionSheet {
    domain::StatsRow row;
};

struct CustomRuleEditSheet {
    std::string editing_id;
    std::string rule_type = "DOMAIN-SUFFIX";
    std::string payload;
    std::string policy = "PROXY";
    bool enabled = true;
    bool is_new = true;
};

using ActiveSheet = std::variant<
    NoSheet,
    ImportProfileSheet,
    NodesFilterSheet,
    ConnectionActionsSheet,
    RegionLockSheet,
    ProfileActionsSheet,
    RulePolicySheet,
    StatsActionSheet,
    CustomRuleEditSheet>;

class MobileRouter {
public:
    static constexpr std::uint16_t kSheetRouteKey = 200;

    MainTab active_tab = MainTab::Home;
    std::vector<SubPage> subpage_stack;
    ActiveSheet active_sheet = NoSheet{};
    ankerl::unordered_dense::map<std::uint16_t, cgui::ScrollHandle> scroll_offsets;

    // Motion choreography state (Tracks #1, #2, #3)
    int prev_tab_index = 0;
    int tab_slide_dir = 1; // -1 or +1
    std::uint64_t tab_transition_key = 1;
    std::uint64_t subpage_transition_key = 1;
    bool subpage_entering = true;
    std::uint64_t sheet_transition_key = 1;
    float sheet_drag_offset_y = 0.0f;

    [[nodiscard]] SubPage current_subpage() const noexcept {
        return subpage_stack.empty() ? SubPage::None : subpage_stack.back();
    }

    [[nodiscard]] bool has_sheet() const noexcept {
        return !std::holds_alternative<NoSheet>(active_sheet);
    }

    [[nodiscard]] static constexpr std::uint16_t route_key_for_tab(MainTab tab) noexcept {
        return static_cast<std::uint16_t>(tab);
    }

    [[nodiscard]] static constexpr std::uint16_t route_key_for_subpage(SubPage page) noexcept {
        return static_cast<std::uint16_t>(100u + static_cast<std::uint8_t>(page));
    }

    [[nodiscard]] std::uint16_t active_route_key() const noexcept {
        if (has_sheet()) return kSheetRouteKey;
        if (const SubPage sp = current_subpage(); sp != SubPage::None) {
            return route_key_for_subpage(sp);
        }
        return route_key_for_tab(active_tab);
    }

    [[nodiscard]] cgui::ScrollHandle& scroll_for(std::uint16_t key) {
        return scroll_offsets[key];
    }

    [[nodiscard]] cgui::ScrollHandle& active_scroll() {
        return scroll_for(active_route_key());
    }

    void reset_scroll(std::uint16_t key) {
        scroll_for(key).set_offset({});
    }

    void reset_active_scroll() {
        active_scroll().set_offset({});
    }

    void select_tab(MainTab tab) {
        active_sheet = NoSheet{};
        sheet_drag_offset_y = 0.0f;
        subpage_stack.clear();
        if (tab != active_tab) {
            const int cur = static_cast<int>(active_tab);
            const int nxt = static_cast<int>(tab);
            prev_tab_index = cur;
            tab_slide_dir = (nxt >= cur) ? 1 : -1;
            ++tab_transition_key;
        }
        active_tab = tab;
    }

    void push_subpage(SubPage page) {
        if (page == SubPage::None) return;
        active_sheet = NoSheet{};
        sheet_drag_offset_y = 0.0f;
        if (current_subpage() == page) return;
        subpage_stack.push_back(page);
        subpage_entering = true;
        ++subpage_transition_key;
        reset_scroll(route_key_for_subpage(page));
    }

    void replace_subpage(SubPage page) {
        active_sheet = NoSheet{};
        sheet_drag_offset_y = 0.0f;
        if (!subpage_stack.empty()) {
            subpage_stack.pop_back();
        }
        if (page != SubPage::None) {
            subpage_stack.push_back(page);
            subpage_entering = true;
            ++subpage_transition_key;
            reset_scroll(route_key_for_subpage(page));
        }
    }

    void open_sheet(ActiveSheet sheet) {
        active_sheet = std::move(sheet);
        sheet_drag_offset_y = 0.0f;
        ++sheet_transition_key;
        reset_scroll(kSheetRouteKey);
    }

    void close_sheet() {
        active_sheet = NoSheet{};
        sheet_drag_offset_y = 0.0f;
    }

    // Returns true if navigation handled the back press, false if caller should exit/background.
    bool pop_back() {
        if (has_sheet()) {
            active_sheet = NoSheet{};
            sheet_drag_offset_y = 0.0f;
            return true;
        }
        if (!subpage_stack.empty()) {
            subpage_stack.pop_back();
            subpage_entering = false;
            ++subpage_transition_key;
            return true;
        }
        if (active_tab != MainTab::Home) {
            prev_tab_index = static_cast<int>(active_tab);
            tab_slide_dir = -1;
            ++tab_transition_key;
            active_tab = MainTab::Home;
            return true;
        }
        return false;
    }
};

} // namespace cclash::android
