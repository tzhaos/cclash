#pragma once

#include <algorithm>
#include <span>
#include <string_view>
#include <vector>

#include "cclash/domain/text.hpp"
#include "cclash/ui/workbench_state.hpp"

namespace cclash::ui {

[[nodiscard]] constexpr domain::SortMode next_sort_mode(domain::SortMode current) noexcept {
    using enum domain::SortMode;
    if (current == Default) return Latency;
    if (current == Latency) return Name;
    return Default;
}

[[nodiscard]] inline bool matches_node_filter(
    const UiNodeCard& node, const WorkbenchState& vm, std::string_view query) {
    if (vm.hide_timeout_nodes && node.delay_ms < 0) return false;
    if (!vm.region_filter.empty() && !domain::iequals(node.region_code, vm.region_filter)) return false;
    return query.empty() || domain::icontains(node.display_name, query) ||
           domain::icontains(node.name, query) || domain::icontains(node.protocol, query) ||
           domain::icontains(node.region_code, query);
}

// The cards stay in their group. Only reorder references for the current render.
[[nodiscard]] inline std::vector<const UiNodeCard*> visible_nodes(
    std::span<const UiNodeCard> nodes, const WorkbenchState& vm, std::string_view search) {
    const auto query = domain::trim_sv(search);
    std::vector<const UiNodeCard*> visible;
    visible.reserve(nodes.size());
    for (const auto& node : nodes) {
        if (matches_node_filter(node, vm, query)) visible.push_back(&node);
    }
    if (vm.sort_mode == domain::SortMode::Latency) {
        // Positive measurements first, then untested nodes, then timeouts.
        std::ranges::stable_sort(visible, {}, [](const UiNodeCard* node) {
            const auto ms = node->delay_ms;
            return std::pair{ms > 0 ? 0 : ms == 0 ? 1 : 2, ms};
        });
    } else if (vm.sort_mode == domain::SortMode::Name) {
        std::ranges::stable_sort(visible, {}, &UiNodeCard::display_name);
    }
    return visible;
}

} // namespace cclash::ui
