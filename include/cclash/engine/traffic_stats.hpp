#pragma once

#include <array>
#include <cstdint>
#include <expected>
#include <filesystem>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

class TrafficStatsEngine {
public:
    TrafficStatsEngine() = default;

    // Differential connection accounting (safe across repeated cumulative WS snapshots).
    void ingest_connections(const domain::ConnectionsSnapshot& snap, int64_t now_unix);

    // Bounded JSON persistence (top 100 entries per dimension per day, 30-day rolling retention).
    [[nodiscard]] std::expected<void, std::string> load(const std::filesystem::path& path);
    [[nodiscard]] std::expected<void, std::string> save_if_dirty(const std::filesystem::path& path);

    // Clears accumulated session & daily history and deletes the persisted file while preserving
    // active connection baselines so currently open connections never re-credit pre-clear bytes.
    void clear(const std::filesystem::path& path);

    [[nodiscard]] bool is_dirty() const noexcept;

    [[nodiscard]] domain::StatsSnapshot build_snapshot(
        domain::StatsTimeRange time_range,
        domain::StatsTrafficScope scope,
        domain::StatsDimension dimension,
        domain::StatsSortBy sort_by,
        std::string_view search_query,
        int64_t now_unix,
        bool zh) const;

private:
    struct SeenConn {
        uint64_t last_up = 0;
        uint64_t last_down = 0;
        uint64_t seen_gen = 0;
    };

    struct TrendSlot {
        uint64_t proxy_bytes = 0;
        uint64_t direct_bytes = 0;
    };

    struct DimEntry {
        uint64_t proxy_down = 0;
        uint64_t proxy_up = 0;
        uint64_t direct_down = 0;
        uint64_t direct_up = 0;
        uint64_t connections = 0;
        std::string primary_route;
        uint64_t primary_route_bytes = 0;
    };

    using DimMap = ankerl::unordered_dense::map<std::string, DimEntry>;

    struct Totals {
        uint64_t proxy_down = 0;
        uint64_t proxy_up = 0;
        uint64_t direct_down = 0;
        uint64_t direct_up = 0;
        uint64_t connections = 0;
    };

    struct SessionBucket {
        int64_t latest_slot_idx = 0;
        std::array<TrendSlot, 12> slots{};
        Totals totals{};
        DimMap apps;
        DimMap domains;
        DimMap ips;
        DimMap nodes;
    };

    struct DayBucket {
        std::array<TrendSlot, 24> hourly{};
        Totals totals{};
        DimMap apps;
        DimMap domains;
        DimMap ips;
        DimMap nodes;
    };

    void prune_old_days_locked(int64_t now_unix);

    mutable std::mutex mu_;
    uint64_t gen_ = 0;
    bool dirty_ = false;
    ankerl::unordered_dense::map<std::string, SeenConn> active_seen_;
    SessionBucket session_;
    ankerl::unordered_dense::map<std::string, DayBucket> days_;
};

} // namespace cclash::engine
