#include "cclash/engine/traffic_stats.hpp"

#include <yyjson.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <format>
#include <memory>
#include <utility>
#include <vector>

#include "cclash/domain/text.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::engine {

namespace {

constexpr std::size_t kMaxPersistedPerDim = 100u;
constexpr std::size_t kMaxDisplayedRows = 50u;
constexpr int kRetentionDays = 30;

int64_t current_unix_secs_fallback() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::tm to_local_tm(int64_t unix_secs) noexcept {
    const std::time_t tt = static_cast<std::time_t>(unix_secs > 0 ? unix_secs : 0);
    return infra::local_time_safe(tt);
}

std::string format_day_key(int64_t unix_secs) {
    const std::tm lt = to_local_tm(unix_secs);
    return std::format("{:04}-{:02}-{:02}", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
}

std::string format_mm_dd(int64_t unix_secs) {
    const std::tm lt = to_local_tm(unix_secs);
    return std::format("{:02}-{:02}", lt.tm_mon + 1, lt.tm_mday);
}

std::string format_with_commas(uint64_t v) {
    std::string raw = std::to_string(v);
    if (raw.size() <= 3) return raw;
    std::string out;
    out.reserve(raw.size() + raw.size() / 3);
    const std::size_t first = raw.size() % 3;
    if (first > 0) {
        out.append(raw.data(), first);
    }
    for (std::size_t i = first; i < raw.size(); i += 3) {
        if (!out.empty()) out.push_back(',');
        out.append(raw.data() + i, 3);
    }
    return out;
}

bool is_non_proxy_chain_entry(std::string_view s) noexcept {
    const auto t = domain::trim_sv(s);
    return t.empty() || domain::iequals(t, "DIRECT") || domain::iequals(t, "REJECT") ||
           domain::iequals(t, "PASS");
}

bool is_ip_literal(std::string_view raw) {
    std::string_view s = domain::trim_sv(raw);
    if (s.size() >= 2 && s.front() == '[' && s.back() == ']') {
        s = s.substr(1, s.size() - 2);
    }
    std::array<uint8_t, 4> v4{};
    if (domain::parse_ipv4(s, v4)) return true;
    std::array<uint8_t, 16> v6{};
    if (domain::parse_ipv6(s, v6)) return true;
    return false;
}

std::string normalize_process_name(std::string_view raw) {
    std::string_view sv = domain::trim_sv(raw);
    if (sv.empty()) return {};
    if (const auto sep = sv.find_last_of("\\/"); sep != std::string_view::npos) {
        sv = sv.substr(sep + 1);
    }
    return domain::to_lower_ascii(domain::trim_sv(sv));
}

std::string normalize_domain_host(std::string_view raw) {
    std::string_view sv = domain::trim_sv(raw);
    if (sv.empty()) return {};
    if (sv.front() == '[') {
        const auto close = sv.find(']');
        if (close != std::string_view::npos) {
            sv = sv.substr(1, close - 1);
        }
    } else {
        const auto colon = sv.rfind(':');
        if (colon != std::string_view::npos && sv.find(':') == colon) {
            sv = sv.substr(0, colon);
        }
    }
    while (!sv.empty() && sv.back() == '.') sv.remove_suffix(1);
    if (sv.empty() || is_ip_literal(sv)) return {};
    return domain::to_lower_ascii(sv);
}

std::string normalize_dest_ip(std::string_view raw) {
    std::string_view sv = domain::trim_sv(raw);
    if (sv.size() >= 2 && sv.front() == '[' && sv.back() == ']') {
        sv = sv.substr(1, sv.size() - 2);
    }
    return std::string(sv);
}

uint64_t yy_get_u64(yyjson_val* v) noexcept {
    if (!v) return 0;
    if (yyjson_is_uint(v)) return yyjson_get_uint(v);
    if (yyjson_is_sint(v)) {
        const int64_t s = yyjson_get_sint(v);
        return s > 0 ? static_cast<uint64_t>(s) : 0;
    }
    return 0;
}

std::string yy_get_str(yyjson_val* v) {
    if (!v || !yyjson_is_str(v)) return {};
    const char* s = yyjson_get_str(v);
    return s ? std::string(s, yyjson_get_len(v)) : std::string{};
}

} // namespace

void TrafficStatsEngine::prune_old_days_locked(int64_t now_unix) {
    const int64_t eff_now = (now_unix > 0) ? now_unix : current_unix_secs_fallback();
    const int64_t cutoff_unix = eff_now - static_cast<int64_t>(kRetentionDays - 1) * 86400LL;
    const std::string cutoff_key = format_day_key(cutoff_unix);

    std::vector<std::string> stale;
    for (const auto& [k, _] : days_) {
        if (k < cutoff_key) {
            stale.push_back(k);
        }
    }
    for (const auto& k : stale) {
        days_.erase(k);
    }
}

void TrafficStatsEngine::ingest_connections(const domain::ConnectionsSnapshot& snap, int64_t now_unix) {
    std::lock_guard lk(mu_);
    const int64_t eff_now = (now_unix > 0) ? now_unix : current_unix_secs_fallback();
    ++gen_;

    const std::tm lt = to_local_tm(eff_now);
    const std::string day_key = std::format("{:04}-{:02}-{:02}", lt.tm_year + 1900, lt.tm_mon + 1, lt.tm_mday);
    const std::size_t hour_idx = static_cast<std::size_t>(std::clamp(lt.tm_hour, 0, 23));

    const int64_t slot_idx = eff_now / 300LL;
    if (session_.latest_slot_idx == 0) {
        session_.latest_slot_idx = slot_idx;
    } else if (slot_idx > session_.latest_slot_idx) {
        const int64_t shift = slot_idx - session_.latest_slot_idx;
        if (shift >= 12) {
            session_.slots.fill(TrendSlot{});
        } else {
            const std::size_t s = static_cast<std::size_t>(shift);
            for (std::size_t i = 0; i + s < 12; ++i) {
                session_.slots[i] = session_.slots[i + s];
            }
            for (std::size_t i = 12 - s; i < 12; ++i) {
                session_.slots[i] = TrendSlot{};
            }
        }
        session_.latest_slot_idx = slot_idx;
    }

    auto credit_dim = [](DimMap& map,
                         const std::string& key,
                         bool is_proxy,
                         uint64_t d_down,
                         uint64_t d_up,
                         uint64_t d_conn,
                         std::string_view route_label) {
        if (key.empty()) return;
        auto& e = map[key];
        if (is_proxy) {
            e.proxy_down += d_down;
            e.proxy_up += d_up;
        } else {
            e.direct_down += d_down;
            e.direct_up += d_up;
        }
        e.connections += d_conn;
        const uint64_t delta_bytes = d_down + d_up;
        if (!route_label.empty() &&
            (e.primary_route.empty() || delta_bytes >= e.primary_route_bytes)) {
            e.primary_route.assign(route_label);
            e.primary_route_bytes = std::max(e.primary_route_bytes, delta_bytes);
        }
    };

    DayBucket* day_ptr = nullptr;
    bool mutated = false;

    for (const auto& conn : snap.connections) {
        if (conn.id.empty()) continue;

        uint64_t d_up = 0;
        uint64_t d_down = 0;
        uint64_t d_conn = 0;

        if (auto it = active_seen_.find(conn.id); it != active_seen_.end()) {
            d_up = (conn.upload >= it->second.last_up) ? (conn.upload - it->second.last_up) : conn.upload;
            d_down = (conn.download >= it->second.last_down) ? (conn.download - it->second.last_down) : conn.download;
            it->second.last_up = conn.upload;
            it->second.last_down = conn.download;
            it->second.seen_gen = gen_;
        } else {
            d_up = conn.upload;
            d_down = conn.download;
            d_conn = 1;
            active_seen_.emplace(conn.id, SeenConn{conn.upload, conn.download, gen_});
        }

        if (d_up == 0 && d_down == 0 && d_conn == 0) continue;

        bool is_proxy = false;
        for (const auto& c : conn.chains) {
            if (!is_non_proxy_chain_entry(c)) {
                is_proxy = true;
                break;
            }
        }

        std::string exit_node = conn.chains.empty()
                                    ? std::string("DIRECT")
                                    : domain::trim_copy(conn.chains.front());
        if (exit_node.empty()) exit_node = "DIRECT";

        std::string route_display = "DIRECT";
        if (is_proxy) {
            const auto san = domain::sanitize_display_name(exit_node);
            route_display = san.display_name.empty() ? exit_node : san.display_name;
        }

        const std::string proc_key = normalize_process_name(conn.process);
        const std::string dom_key = normalize_domain_host(conn.host);
        const std::string ip_key = normalize_dest_ip(conn.destination_ip);

        // 1. Session bucket
        if (slot_idx <= session_.latest_slot_idx && (session_.latest_slot_idx - slot_idx) < 12) {
            const std::size_t idx = 11u - static_cast<std::size_t>(session_.latest_slot_idx - slot_idx);
            if (is_proxy) session_.slots[idx].proxy_bytes += (d_down + d_up);
            else session_.slots[idx].direct_bytes += (d_down + d_up);
        }
        if (is_proxy) {
            session_.totals.proxy_down += d_down;
            session_.totals.proxy_up += d_up;
        } else {
            session_.totals.direct_down += d_down;
            session_.totals.direct_up += d_up;
        }
        session_.totals.connections += d_conn;
        credit_dim(session_.apps, proc_key, is_proxy, d_down, d_up, d_conn, route_display);
        credit_dim(session_.domains, dom_key, is_proxy, d_down, d_up, d_conn, route_display);
        credit_dim(session_.ips, ip_key, is_proxy, d_down, d_up, d_conn, route_display);
        credit_dim(session_.nodes, exit_node, is_proxy, d_down, d_up, d_conn, route_display);

        // 2. Daily bucket
        if (!day_ptr) day_ptr = &days_[day_key];
        if (is_proxy) {
            day_ptr->hourly[hour_idx].proxy_bytes += (d_down + d_up);
            day_ptr->totals.proxy_down += d_down;
            day_ptr->totals.proxy_up += d_up;
        } else {
            day_ptr->hourly[hour_idx].direct_bytes += (d_down + d_up);
            day_ptr->totals.direct_down += d_down;
            day_ptr->totals.direct_up += d_up;
        }
        day_ptr->totals.connections += d_conn;
        credit_dim(day_ptr->apps, proc_key, is_proxy, d_down, d_up, d_conn, route_display);
        credit_dim(day_ptr->domains, dom_key, is_proxy, d_down, d_up, d_conn, route_display);
        credit_dim(day_ptr->ips, ip_key, is_proxy, d_down, d_up, d_conn, route_display);
        credit_dim(day_ptr->nodes, exit_node, is_proxy, d_down, d_up, d_conn, route_display);

        mutated = true;
    }

    // Prune closed connections cleanly without re-allocating active_seen_
    for (auto it = active_seen_.begin(); it != active_seen_.end();) {
        if (it->second.seen_gen != gen_) {
            it = active_seen_.erase(it);
        } else {
            ++it;
        }
    }

    prune_old_days_locked(eff_now);
    if (mutated) {
        dirty_ = true;
    }
}

std::expected<void, std::string> TrafficStatsEngine::load(const std::filesystem::path& path) {
    std::error_code ec;
    if (!std::filesystem::exists(path, ec)) {
        return {};
    }
    auto raw = infra::read_text_file(path);
    if (!raw) return std::unexpected(raw.error());

    yyjson_read_err err{};
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
        yyjson_read_opts(const_cast<char*>(raw->data()), raw->size(), 0, nullptr, &err), &yyjson_doc_free);
    if (!doc) {
        return std::unexpected(std::format("Parse traffic_stats.json: {}", err.msg ? err.msg : "invalid JSON"));
    }
    yyjson_val* root = yyjson_doc_get_root(doc.get());
    if (!root || !yyjson_is_obj(root)) {
        return std::unexpected("traffic_stats.json root is not an object");
    }

    auto read_dim = [](yyjson_val* arr, DimMap& dst) {
        if (!arr || !yyjson_is_arr(arr)) return;
        std::size_t i = 0;
        std::size_t max = 0;
        yyjson_val* item = nullptr;
        yyjson_arr_foreach(arr, i, max, item) {
            if (!yyjson_is_obj(item)) continue;
            std::string k = yy_get_str(yyjson_obj_get(item, "k"));
            if (k.empty()) continue;
            DimEntry e;
            e.proxy_down = yy_get_u64(yyjson_obj_get(item, "pd"));
            e.proxy_up = yy_get_u64(yyjson_obj_get(item, "pu"));
            e.direct_down = yy_get_u64(yyjson_obj_get(item, "dd"));
            e.direct_up = yy_get_u64(yyjson_obj_get(item, "du"));
            e.connections = yy_get_u64(yyjson_obj_get(item, "c"));
            e.primary_route = yy_get_str(yyjson_obj_get(item, "r"));
            e.primary_route_bytes = e.proxy_down + e.proxy_up + e.direct_down + e.direct_up;
            dst.insert_or_assign(std::move(k), std::move(e));
        }
    };

    ankerl::unordered_dense::map<std::string, DayBucket> loaded_days;
    if (yyjson_val* days_obj = yyjson_obj_get(root, "days"); days_obj && yyjson_is_obj(days_obj)) {
        std::size_t idx = 0;
        std::size_t max = 0;
        yyjson_val* k = nullptr;
        yyjson_val* val = nullptr;
        yyjson_obj_foreach(days_obj, idx, max, k, val) {
            if (!yyjson_is_obj(val)) continue;
            std::string day_key = yy_get_str(k);
            if (day_key.size() != 10) continue;

            DayBucket b;
            if (yyjson_val* hr = yyjson_obj_get(val, "hourly"); hr && yyjson_is_arr(hr)) {
                std::size_t hi = 0;
                std::size_t hmax = 0;
                yyjson_val* hitem = nullptr;
                yyjson_arr_foreach(hr, hi, hmax, hitem) {
                    if (hi >= 24) break;
                    if (yyjson_is_arr(hitem)) {
                        b.hourly[hi].proxy_bytes = yy_get_u64(yyjson_arr_get(hitem, 0));
                        b.hourly[hi].direct_bytes = yy_get_u64(yyjson_arr_get(hitem, 1));
                    }
                }
            }
            if (yyjson_val* tot = yyjson_obj_get(val, "tot"); tot && yyjson_is_arr(tot)) {
                b.totals.proxy_down = yy_get_u64(yyjson_arr_get(tot, 0));
                b.totals.proxy_up = yy_get_u64(yyjson_arr_get(tot, 1));
                b.totals.direct_down = yy_get_u64(yyjson_arr_get(tot, 2));
                b.totals.direct_up = yy_get_u64(yyjson_arr_get(tot, 3));
                b.totals.connections = yy_get_u64(yyjson_arr_get(tot, 4));
            }
            read_dim(yyjson_obj_get(val, "apps"), b.apps);
            read_dim(yyjson_obj_get(val, "domains"), b.domains);
            read_dim(yyjson_obj_get(val, "ips"), b.ips);
            read_dim(yyjson_obj_get(val, "nodes"), b.nodes);
            loaded_days.insert_or_assign(std::move(day_key), std::move(b));
        }
    }

    std::lock_guard lk(mu_);
    days_ = std::move(loaded_days);
    prune_old_days_locked(current_unix_secs_fallback());
    dirty_ = false;
    return {};
}

std::expected<void, std::string> TrafficStatsEngine::save_if_dirty(const std::filesystem::path& path) {
    std::string serialized;
    {
        std::lock_guard lk(mu_);
        if (!dirty_) return {};

        std::unique_ptr<yyjson_mut_doc, decltype(&yyjson_mut_doc_free)> doc(
            yyjson_mut_doc_new(nullptr), &yyjson_mut_doc_free);
        if (!doc) return std::unexpected("Failed allocating yyjson mut doc");
        yyjson_mut_val* root = yyjson_mut_obj(doc.get());
        yyjson_mut_doc_set_root(doc.get(), root);
        yyjson_mut_obj_add_uint(doc.get(), root, "version", 1);

        yyjson_mut_val* days_obj = yyjson_mut_obj(doc.get());
        yyjson_mut_obj_add_val(doc.get(), root, "days", days_obj);

        auto write_dim = [&](yyjson_mut_val* parent, const char* key, const DimMap& map) {
            std::vector<const DimMap::value_type*> sorted;
            sorted.reserve(map.size());
            for (const auto& kv : map) sorted.push_back(&kv);
            std::sort(sorted.begin(), sorted.end(), [](const auto* a, const auto* b) {
                const uint64_t ta = a->second.proxy_down + a->second.proxy_up + a->second.direct_down + a->second.direct_up;
                const uint64_t tb = b->second.proxy_down + b->second.proxy_up + b->second.direct_down + b->second.direct_up;
                if (ta != tb) return ta > tb;
                return a->first < b->first;
            });
            if (sorted.size() > kMaxPersistedPerDim) sorted.resize(kMaxPersistedPerDim);

            yyjson_mut_val* arr = yyjson_mut_arr(doc.get());
            for (const auto* kv : sorted) {
                yyjson_mut_val* obj = yyjson_mut_obj(doc.get());
                yyjson_mut_obj_add_strncpy(doc.get(), obj, "k", kv->first.data(), kv->first.size());
                yyjson_mut_obj_add_uint(doc.get(), obj, "pd", kv->second.proxy_down);
                yyjson_mut_obj_add_uint(doc.get(), obj, "pu", kv->second.proxy_up);
                yyjson_mut_obj_add_uint(doc.get(), obj, "dd", kv->second.direct_down);
                yyjson_mut_obj_add_uint(doc.get(), obj, "du", kv->second.direct_up);
                yyjson_mut_obj_add_uint(doc.get(), obj, "c", kv->second.connections);
                if (!kv->second.primary_route.empty()) {
                    yyjson_mut_obj_add_strncpy(
                        doc.get(), obj, "r", kv->second.primary_route.data(), kv->second.primary_route.size());
                }
                yyjson_mut_arr_append(arr, obj);
            }
            yyjson_mut_obj_add_val(doc.get(), parent, key, arr);
        };

        std::vector<std::string> day_keys;
        day_keys.reserve(days_.size());
        for (const auto& [dk, _] : days_) day_keys.push_back(dk);
        std::sort(day_keys.begin(), day_keys.end());

        for (const auto& dk : day_keys) {
            const auto& b = days_.at(dk);
            yyjson_mut_val* dobj = yyjson_mut_obj(doc.get());

            yyjson_mut_val* hr_arr = yyjson_mut_arr(doc.get());
            for (std::size_t h = 0; h < 24; ++h) {
                yyjson_mut_val* pair_arr = yyjson_mut_arr(doc.get());
                yyjson_mut_arr_add_uint(doc.get(), pair_arr, b.hourly[h].proxy_bytes);
                yyjson_mut_arr_add_uint(doc.get(), pair_arr, b.hourly[h].direct_bytes);
                yyjson_mut_arr_append(hr_arr, pair_arr);
            }
            yyjson_mut_obj_add_val(doc.get(), dobj, "hourly", hr_arr);

            yyjson_mut_val* tot_arr = yyjson_mut_arr(doc.get());
            yyjson_mut_arr_add_uint(doc.get(), tot_arr, b.totals.proxy_down);
            yyjson_mut_arr_add_uint(doc.get(), tot_arr, b.totals.proxy_up);
            yyjson_mut_arr_add_uint(doc.get(), tot_arr, b.totals.direct_down);
            yyjson_mut_arr_add_uint(doc.get(), tot_arr, b.totals.direct_up);
            yyjson_mut_arr_add_uint(doc.get(), tot_arr, b.totals.connections);
            yyjson_mut_obj_add_val(doc.get(), dobj, "tot", tot_arr);

            write_dim(dobj, "apps", b.apps);
            write_dim(dobj, "domains", b.domains);
            write_dim(dobj, "ips", b.ips);
            write_dim(dobj, "nodes", b.nodes);

            yyjson_mut_val* mk = yyjson_mut_strncpy(doc.get(), dk.data(), dk.size());
            yyjson_mut_obj_add(days_obj, mk, dobj);
        }

        size_t len = 0;
        yyjson_write_err werr{};
        char* str = yyjson_mut_write_opts(doc.get(), YYJSON_WRITE_NOFLAG, nullptr, &len, &werr);
        if (!str) {
            return std::unexpected("Failed serializing traffic_stats.json");
        }
        serialized.assign(str, len);
        std::free(str);
    }

    if (auto wr = infra::write_atomic_string(path, serialized); !wr) {
        return std::unexpected(wr.error());
    }
    {
        std::lock_guard lk(mu_);
        dirty_ = false;
    }
    return {};
}

void TrafficStatsEngine::clear(const std::filesystem::path& path) {
    {
        std::lock_guard lk(mu_);
        session_ = SessionBucket{};
        days_.clear();
        dirty_ = false;
        // Intentionally preserve active_seen_ baselines!
    }
    if (!path.empty()) {
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
}

bool TrafficStatsEngine::is_dirty() const noexcept {
    std::lock_guard lk(mu_);
    return dirty_;
}

domain::StatsSnapshot TrafficStatsEngine::build_snapshot(
    domain::StatsTimeRange time_range,
    domain::StatsTrafficScope scope,
    domain::StatsDimension dimension,
    domain::StatsSortBy sort_by,
    std::string_view search_query,
    int64_t now_unix,
    bool zh) const {
    using namespace domain;
    std::lock_guard lk(mu_);

    const int64_t eff_now = (now_unix > 0) ? now_unix : current_unix_secs_fallback();

    StatsSnapshot out;
    out.time_range = time_range;
    out.scope = scope;
    out.dimension = dimension;
    out.sort_by = sort_by;
    out.search_query = std::string(search_query);

    Totals totals{};
    DimMap merged_dim;

    auto merge_dim_map = [&](const DimMap& src) {
        for (const auto& [k, v] : src) {
            auto& dst = merged_dim[k];
            dst.proxy_down += v.proxy_down;
            dst.proxy_up += v.proxy_up;
            dst.direct_down += v.direct_down;
            dst.direct_up += v.direct_up;
            dst.connections += v.connections;
            const uint64_t v_bytes = v.proxy_down + v.proxy_up + v.direct_down + v.direct_up;
            if (!v.primary_route.empty() &&
                (dst.primary_route.empty() || v_bytes >= dst.primary_route_bytes)) {
                dst.primary_route = v.primary_route;
                dst.primary_route_bytes = std::max(dst.primary_route_bytes, v_bytes);
            }
        }
    };

    auto pick_dim = [&](const auto& bucket) -> const DimMap& {
        switch (dimension) {
            case StatsDimension::App:    return bucket.apps;
            case StatsDimension::Domain: return bucket.domains;
            case StatsDimension::DestinationIp: return bucket.ips;
            case StatsDimension::Node:   return bucket.nodes;
        }
        return bucket.apps;
    };

    std::array<TrendSlot, 12> raw_bars{};
    std::array<std::string, 12> bar_labels{};
    std::array<bool, 12> bar_show_label{};
    uint64_t peak_rate_bytes = 0;
    const char* peak_unit = "/h";

    auto scope_bytes = [&](const TrendSlot& s) noexcept -> TrendSlot {
        TrendSlot r = s;
        if (scope == StatsTrafficScope::ProxyOnly) r.direct_bytes = 0;
        else if (scope == StatsTrafficScope::DirectOnly) r.proxy_bytes = 0;
        return r;
    };

    if (time_range == StatsTimeRange::Session) {
        totals = session_.totals;
        merge_dim_map(pick_dim(session_));
        peak_unit = "/5m";
        for (std::size_t i = 0; i < 12; ++i) {
            raw_bars[i] = scope_bytes(session_.slots[i]);
            peak_rate_bytes = std::max(peak_rate_bytes, raw_bars[i].proxy_bytes + raw_bars[i].direct_bytes);
        }
        bar_labels[0] = "-55m"; bar_show_label[0] = true;
        bar_labels[3] = "-40m"; bar_show_label[3] = true;
        bar_labels[6] = "-25m"; bar_show_label[6] = true;
        bar_labels[9] = "-10m"; bar_show_label[9] = true;
        bar_labels[11] = zh ? "现在" : "Now"; bar_show_label[11] = true;
    } else if (time_range == StatsTimeRange::Today) {
        const std::string today_key = format_day_key(eff_now);
        if (auto it = days_.find(today_key); it != days_.end()) {
            const auto& b = it->second;
            totals = b.totals;
            merge_dim_map(pick_dim(b));
            for (std::size_t h = 0; h < 24; ++h) {
                const auto sc = scope_bytes(b.hourly[h]);
                peak_rate_bytes = std::max(peak_rate_bytes, sc.proxy_bytes + sc.direct_bytes);
                raw_bars[h / 2].proxy_bytes += sc.proxy_bytes;
                raw_bars[h / 2].direct_bytes += sc.direct_bytes;
            }
        }
        bar_labels[0] = "00:00"; bar_show_label[0] = true;
        bar_labels[3] = "06:00"; bar_show_label[3] = true;
        bar_labels[6] = "12:00"; bar_show_label[6] = true;
        bar_labels[9] = "18:00"; bar_show_label[9] = true;
        bar_labels[11] = zh ? "现在" : "Now"; bar_show_label[11] = true;
    } else {
        const int num_days = (time_range == StatsTimeRange::Last7Days) ? 7 : 30;
        std::vector<int64_t> day_ts;
        day_ts.reserve(static_cast<std::size_t>(num_days));
        for (int offset = num_days - 1; offset >= 0; --offset) {
            day_ts.push_back(eff_now - static_cast<int64_t>(offset) * 86400LL);
        }

        // Accumulate totals, dimension map, peak hour rate, and map hours into 12 equal bins
        const int total_hours = num_days * 24;
        for (int d = 0; d < num_days; ++d) {
            const std::string dk = format_day_key(day_ts[static_cast<std::size_t>(d)]);
            if (auto it = days_.find(dk); it != days_.end()) {
                const auto& b = it->second;
                totals.proxy_down += b.totals.proxy_down;
                totals.proxy_up += b.totals.proxy_up;
                totals.direct_down += b.totals.direct_down;
                totals.direct_up += b.totals.direct_up;
                totals.connections += b.totals.connections;
                merge_dim_map(pick_dim(b));
                for (int h = 0; h < 24; ++h) {
                    const auto sc = scope_bytes(b.hourly[static_cast<std::size_t>(h)]);
                    peak_rate_bytes = std::max(peak_rate_bytes, sc.proxy_bytes + sc.direct_bytes);
                    const int global_h = d * 24 + h;
                    const std::size_t bin = std::min<std::size_t>(
                        11u, static_cast<std::size_t>((global_h * 12) / total_hours));
                    raw_bars[bin].proxy_bytes += sc.proxy_bytes;
                    raw_bars[bin].direct_bytes += sc.direct_bytes;
                }
            }
        }

        auto label_for_bin = [&](std::size_t bin) -> std::string {
            const std::size_t day_idx = std::min<std::size_t>(
                day_ts.size() - 1u, (bin * day_ts.size()) / 12u);
            return format_mm_dd(day_ts[day_idx]);
        };
        bar_labels[0] = label_for_bin(0); bar_show_label[0] = true;
        bar_labels[3] = label_for_bin(3); bar_show_label[3] = true;
        bar_labels[6] = label_for_bin(6); bar_show_label[6] = true;
        bar_labels[9] = label_for_bin(9); bar_show_label[9] = true;
        bar_labels[11] = zh ? "今日" : "Today"; bar_show_label[11] = true;
    }

    // Overall split (always reflects time_range's proxy vs direct split)
    const uint64_t proxy_total = totals.proxy_down + totals.proxy_up;
    const uint64_t direct_total = totals.direct_down + totals.direct_up;
    const uint64_t all_total = proxy_total + direct_total;

    out.proxy_bytes_text = format_bytes(proxy_total);
    out.direct_bytes_text = format_bytes(direct_total);
    if (all_total > 0) {
        out.proxy_fraction = static_cast<float>(
            std::clamp(static_cast<double>(proxy_total) / static_cast<double>(all_total), 0.0, 1.0));
        const int proxy_pct = static_cast<int>(std::lround(out.proxy_fraction * 100.0f));
        const int direct_pct = 100 - proxy_pct;
        out.proxy_pct_text = std::format("{}%", proxy_pct);
        out.direct_pct_text = std::format("{}%", direct_pct);
    } else {
        out.proxy_fraction = 0.0f;
        out.proxy_pct_text = "0%";
        out.direct_pct_text = "0%";
    }

    // Headline numbers respect scope
    uint64_t scoped_down = totals.proxy_down + totals.direct_down;
    uint64_t scoped_up = totals.proxy_up + totals.direct_up;
    if (scope == StatsTrafficScope::ProxyOnly) {
        scoped_down = totals.proxy_down;
        scoped_up = totals.proxy_up;
    } else if (scope == StatsTrafficScope::DirectOnly) {
        scoped_down = totals.direct_down;
        scoped_up = totals.direct_up;
    }
    const uint64_t scoped_total = scoped_down + scoped_up;
    out.total_bytes_text = format_bytes(scoped_total);
    out.down_bytes_text = format_bytes(scoped_down);
    out.up_bytes_text = format_bytes(scoped_up);

    out.total_connections_text =
        zh ? std::format("{} 次连接", format_with_commas(totals.connections))
           : std::format("{} conns", format_with_commas(totals.connections));
    out.peak_rate_text =
        zh ? std::format("峰值 {}{}", format_bytes(peak_rate_bytes), peak_unit)
           : std::format("Peak {}{}", format_bytes(peak_rate_bytes), peak_unit);

    // Trend bars normalized against max bar
    uint64_t max_bar = 1;
    for (const auto& rb : raw_bars) {
        max_bar = std::max(max_bar, rb.proxy_bytes + rb.direct_bytes);
    }
    out.trend_bars.reserve(12);
    for (std::size_t i = 0; i < 12; ++i) {
        StatsTrendBar tb;
        tb.label = std::move(bar_labels[i]);
        tb.show_label = bar_show_label[i];
        const uint64_t sum = raw_bars[i].proxy_bytes + raw_bars[i].direct_bytes;
        if (sum > 0) {
            tb.proxy_fraction = static_cast<float>(static_cast<double>(raw_bars[i].proxy_bytes) / static_cast<double>(max_bar));
            tb.direct_fraction = static_cast<float>(static_cast<double>(raw_bars[i].direct_bytes) / static_cast<double>(max_bar));
        }
        out.trend_bars.push_back(std::move(tb));
    }

    // Build filtered + sorted leaderboard rows
    struct RowCand {
        std::string target;
        const DimEntry* entry = nullptr;
        uint64_t eff_proxy = 0;
        uint64_t eff_direct = 0;
        uint64_t eff_down = 0;
        uint64_t eff_up = 0;
        uint64_t eff_total = 0;
        uint64_t connections = 0;
    };

    const std::string_view q = trim_sv(search_query);
    std::vector<RowCand> cands;
    cands.reserve(merged_dim.size());
    uint64_t dim_scoped_sum = 0;

    for (const auto& [key, e] : merged_dim) {
        const uint64_t p_tot = e.proxy_down + e.proxy_up;
        const uint64_t d_tot = e.direct_down + e.direct_up;

        uint64_t ep = p_tot;
        uint64_t ed = d_tot;
        uint64_t down = e.proxy_down + e.direct_down;
        uint64_t up = e.proxy_up + e.direct_up;
        if (scope == StatsTrafficScope::ProxyOnly) {
            ed = 0;
            down = e.proxy_down;
            up = e.proxy_up;
            if (ep == 0) continue;
        } else if (scope == StatsTrafficScope::DirectOnly) {
            ep = 0;
            down = e.direct_down;
            up = e.direct_up;
            if (ed == 0) continue;
        }
        const uint64_t tot = ep + ed;
        dim_scoped_sum += tot;

        if (!q.empty() && !icontains(key, q) && !icontains(e.primary_route, q)) {
            continue;
        }
        cands.push_back(RowCand{key, &e, ep, ed, down, up, tot, e.connections});
    }

    std::sort(cands.begin(), cands.end(), [&](const RowCand& a, const RowCand& b) {
        switch (sort_by) {
            case StatsSortBy::TotalDesc:
                if (a.eff_total != b.eff_total) return a.eff_total > b.eff_total;
                break;
            case StatsSortBy::DownloadDesc:
                if (a.eff_down != b.eff_down) return a.eff_down > b.eff_down;
                break;
            case StatsSortBy::UploadDesc:
                if (a.eff_up != b.eff_up) return a.eff_up > b.eff_up;
                break;
            case StatsSortBy::ConnectionsDesc:
                if (a.connections != b.connections) return a.connections > b.connections;
                break;
        }
        if (a.eff_total != b.eff_total) return a.eff_total > b.eff_total;
        return a.target < b.target;
    });

    if (cands.size() > kMaxDisplayedRows) {
        cands.resize(kMaxDisplayedRows);
    }

    uint64_t max_row_total = 1;
    for (const auto& c : cands) {
        max_row_total = std::max(max_row_total, c.eff_total);
    }
    const uint64_t share_denom = std::max<uint64_t>(1, dim_scoped_sum);

    out.rows.reserve(cands.size());
    for (std::size_t i = 0; i < cands.size(); ++i) {
        const auto& c = cands[i];
        StatsRow r;
        r.rank = static_cast<uint32_t>(i + 1u);
        r.target = (dimension == StatsDimension::Node)
                       ? (sanitize_display_name(c.target).display_name.empty()
                              ? c.target
                              : sanitize_display_name(c.target).display_name)
                       : c.target;
        r.dimension = dimension;

        if (c.eff_proxy > 0 && c.eff_direct > 0) {
            r.route_kind = StatsRouteKind::Mixed;
            const int p_pct = static_cast<int>(std::lround(
                100.0 * static_cast<double>(c.eff_proxy) / static_cast<double>(c.eff_total)));
            const int d_pct = 100 - p_pct;
            r.sublabel = zh ? std::format("{} 连接 · 代理 {}% / 直连 {}%",
                                          format_with_commas(c.connections), p_pct, d_pct)
                            : std::format("{} conns · Proxy {}% / Direct {}%",
                                          format_with_commas(c.connections), p_pct, d_pct);
        } else if (c.eff_proxy > 0) {
            r.route_kind = StatsRouteKind::Proxy;
            if (dimension == StatsDimension::Node) {
                r.sublabel = zh ? std::format("{} 连接 · 代理节点", format_with_commas(c.connections))
                                : std::format("{} conns · Proxy Node", format_with_commas(c.connections));
            } else if (!c.entry->primary_route.empty() && !iequals(c.entry->primary_route, "DIRECT")) {
                r.sublabel = zh ? std::format("{} 连接 · 主要经 {}", format_with_commas(c.connections), c.entry->primary_route)
                                : std::format("{} conns · via {}", format_with_commas(c.connections), c.entry->primary_route);
            } else {
                r.sublabel = zh ? std::format("{} 连接 · 代理", format_with_commas(c.connections))
                                : std::format("{} conns · Proxy", format_with_commas(c.connections));
            }
        } else {
            r.route_kind = StatsRouteKind::Direct;
            r.sublabel = zh ? std::format("{} 连接 · 直连规则", format_with_commas(c.connections))
                            : std::format("{} conns · Direct", format_with_commas(c.connections));
        }

        if (c.eff_total > 0) {
            r.proxy_bar_frac = static_cast<float>(
                static_cast<double>(c.eff_proxy) / static_cast<double>(max_row_total));
            r.direct_bar_frac = static_cast<float>(
                static_cast<double>(c.eff_direct) / static_cast<double>(max_row_total));
        }
        const double share_pct =
            100.0 * static_cast<double>(c.eff_total) / static_cast<double>(share_denom);
        r.share_pct_text = std::format("{:.1f}%", share_pct);
        r.total_text = format_bytes(c.eff_total);
        r.detail_traffic_text = std::format("↓ {}  ↑ {}", format_bytes(c.eff_down), format_bytes(c.eff_up));
        out.rows.push_back(std::move(r));
    }

    return out;
}

} // namespace cclash::engine
