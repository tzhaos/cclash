#pragma once

#include <cstdint>
#include <expected>
#include <functional>
#include <stop_token>
#include <string>
#include <vector>

#include "cclash/engine/kernel_engine.hpp"
#include "cclash/ui/workbench_state.hpp"

namespace cclash::app {

enum class LatencyScope { Visible, AllGroups };

struct LatencyBatch {
    std::vector<std::string> targets;
    std::string whole_group;
    std::string url;
    std::uint32_t timeout_ms;
};

[[nodiscard]] LatencyBatch collect_latency_targets(
    LatencyScope scope,
    const ui::WorkbenchState& vm,
    const domain::ProxiesSnapshot& proxies,
    const domain::AppSettings& settings);

[[nodiscard]] std::expected<void, std::string> measure_latency(
    engine::KernelEngine& kernel,
    const LatencyBatch& batch,
    std::stop_token stop,
    const std::function<void(const std::string&, std::uint32_t)>& record);

} // namespace cclash::app
