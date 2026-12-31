#include "node_latency.hpp"

#include <algorithm>
#include <atomic>
#include <string_view>
#include <thread>

#include <ankerl/unordered_dense.h>

#include "cclash/ui/node_list.hpp"

namespace cclash::app {

LatencyBatch collect_latency_targets(
    LatencyScope scope,
    const ui::WorkbenchState& vm,
    const domain::ProxiesSnapshot& proxies,
    const domain::AppSettings& settings) {
    LatencyBatch batch{{}, {}, settings.latency_test_url, std::min(settings.latency_timeout_ms, 3500u)};
    ankerl::unordered_dense::set<std::string_view> seen;
    if (scope == LatencyScope::AllGroups) {
        for (const auto& group : proxies.groups) seen.insert(group.name);
    }
    const auto query = domain::trim_sv(vm.nodes_search);
    for (const auto& group : vm.groups) {
        if (scope == LatencyScope::Visible && group.name != vm.selected_group) continue;
        for (const auto& node : group.nodes) {
            if (node.name == "REJECT" || node.name == "REJECT-DROP") continue;
            if (scope == LatencyScope::Visible) {
                if (!ui::matches_node_filter(node, vm, query)) continue;
            } else if (node.name == "DIRECT") {
                continue;
            }
            if (seen.insert(node.name).second) batch.targets.push_back(node.name);
        }
        if (scope == LatencyScope::Visible) {
            if (query.empty() && vm.region_filter.empty() && !vm.hide_timeout_nodes) {
                batch.whole_group = group.name;
            }
            break;
        }
    }
    return batch;
}

std::expected<void, std::string> measure_latency(
    engine::KernelEngine& kernel,
    const LatencyBatch& batch,
    std::stop_token stop,
    const std::function<void(const std::string&, std::uint32_t)>& record) {
    if (!batch.whole_group.empty()) {
        auto result = kernel.test_group_delay(batch.whole_group, batch.url, batch.timeout_ms);
        if (!result) return std::unexpected(result.error());
        for (const auto& name : batch.targets) {
            const auto it = result->find(name);
            record(name, it == result->end() ? 0u : it->second);
        }
        return {};
    }

    std::atomic_size_t next{0};
    const auto count = std::min<std::size_t>(16, batch.targets.size());
    std::vector<std::jthread> workers;
    workers.reserve(count);
    for (std::size_t i = 0; i < count; ++i) {
        workers.emplace_back([&] {
            while (!stop.stop_requested()) {
                const auto index = next.fetch_add(1, std::memory_order_relaxed);
                if (index >= batch.targets.size()) break;
                const auto& name = batch.targets[index];
                const auto result = kernel.test_node_delay(name, batch.url, batch.timeout_ms);
                record(name, result.value_or(0u));
            }
        });
    }
    return {};
}

} // namespace cclash::app
