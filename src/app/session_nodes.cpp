#include "session_impl.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/ui/node_list.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

void SessionController::Impl::cancel_latency_locked() {
    latency_stop.request_stop();
    latency_stop = std::stop_source{};
    vm.testing_nodes.clear();
    vm.speedtest_running = false;
    vm.speedtest_total = 0;
    vm.speedtest_completed = 0;
}

std::string SessionController::Impl::delay_cache_key_locked(std::string_view node_name) const {
    const std::string_view pid = settings.active_profile_id
                                     ? std::string_view{*settings.active_profile_id}
                                     : std::string_view{};
    std::string key;
    key.reserve(pid.size() + 1u + node_name.size());
    key.append(pid);
    key.push_back('\x1f');
    key.append(node_name);
    return key;
}

void SessionController::Impl::prune_delay_cache_locked(std::chrono::steady_clock::time_point now) {
    for (auto it = node_delay_cache.begin(); it != node_delay_cache.end(); ) {
        if (now - it->second.updated_at > kNodeDelayCacheTtl) {
            it = node_delay_cache.erase(it);
        } else {
            ++it;
        }
    }
}

void SessionController::Impl::record_node_delay_locked(
    std::string_view node_name,
    std::optional<std::uint32_t> delay_ms,
    std::chrono::steady_clock::time_point now) {
    if (node_name.empty() || node_name == "REJECT" || node_name == "REJECT-DROP") return;
    const std::uint32_t stored = delay_ms ? *delay_ms : 0u;
    node_delay_cache.insert_or_assign(delay_cache_key_locked(node_name), CachedNodeDelay{stored, now});
}

void SessionController::Impl::apply_cached_delays_locked(ProxiesSnapshot& snap) {
    const auto now = std::chrono::steady_clock::now();
    prune_delay_cache_locked(now);
    for (auto& [name, node] : snap.nodes) {
        const std::string key = delay_cache_key_locked(name);
        if (node.delay_ms.has_value() && *node.delay_ms > 0u) {
            node_delay_cache.insert_or_assign(key, CachedNodeDelay{*node.delay_ms, now});
        } else if (!node.delay_ms.has_value()) {
            if (auto it = node_delay_cache.find(key); it != node_delay_cache.end()) {
                node.delay_ms = it->second.delay_ms;
            }
        }
    }
}

void SessionController::Impl::rebuild_groups_locked() {
    project_groups(vm, proxies_snap, settings, active_profile_yaml_cache);
}

void SessionController::Impl::refresh_proxies_async(bool apply_primary_region_lock) {
    std::uint64_t revision;
    bool enforce;
    {
        std::lock_guard lk(mu);
        if (!vm.core_running) return;
        revision = routing_revision;
        enforce = apply_primary_region_lock && settings.region_lock_scope != RegionLockScope::Off &&
                  !settings.primary_locked_region.empty();
    }
    auto refresh = [this, alive_tok = alive, enforce, revision] {
        if (!alive_tok->load()) return;
        auto fetched = kernel.query_proxies();
        {
            std::lock_guard lk(mu);
            if (revision != routing_revision) return;
        }
        if (!fetched) {
            show_toast(fetched.error(), true);
            return;
        }
        if (enforce) {
            constexpr std::string_view lock_name = "__cclash_primary_lock__";
            for (const auto& group : fetched->groups) {
                if (group.hidden || group.group_type.kind != ProxyGroupTypeKind::Selector ||
                    std::ranges::find(group.all, lock_name) == group.all.end()) continue;
                if (group.now == lock_name) break;
                if (auto selected = kernel.select_proxy(group.name, lock_name); !selected) {
                    show_toast(selected.error(), true);
                } else if (auto updated = kernel.query_proxies()) {
                    fetched = std::move(updated);
                }
                break;
            }
        }

        std::string heal_group;
        {
            std::lock_guard lk(mu);
            if (revision != routing_revision) return;
            proxies_snap = std::move(*fetched);
            apply_cached_delays_locked(proxies_snap);
            rebuild_groups_locked();
            if (!options.isolated && !options.capture_png.has_value() && !vm.speedtest_running) {
                for (const auto& g : proxies_snap.groups) {
                    const bool is_auto = (g.group_type.kind == ProxyGroupTypeKind::Fallback ||
                                          g.group_type.kind == ProxyGroupTypeKind::UrlTest);
                    if (g.name == "固定地区" && is_auto && g.fixed.empty() && g.all.size() > 1u) {
                        const auto it = proxies_snap.nodes.find(g.now);
                        const bool now_known_live =
                            (it != proxies_snap.nodes.end() && it->second.delay_ms.has_value() &&
                             *it->second.delay_ms > 0u);
                        if (!now_known_live) {
                            heal_group = g.name;
                        }
                        break;
                    }
                }
            }
        }
        schedule_ui_sync();
        if (!heal_group.empty()) {
            auto_heal_fixed_region_async(std::move(heal_group), revision);
        }
    };
    if (enforce) core_tasks.post(std::move(refresh));
    else pool.post(std::move(refresh));
}

void SessionController::Impl::auto_heal_fixed_region_async(std::string group_name, std::uint64_t revision) {
    if (fixed_region_healing.exchange(true, std::memory_order_acq_rel)) return;
    pool.post([this, alive_tok = alive, group_name = std::move(group_name), revision]() {
        struct HealGuard {
            std::atomic<bool>& flag;
            ~HealGuard() { flag.store(false, std::memory_order_release); }
        } guard{fixed_region_healing};
        if (!alive_tok->load(std::memory_order_acquire) ||
            shutting_down.load(std::memory_order_acquire) ||
            !kernel.is_running()) {
            return;
        }
        std::string url;
        std::uint32_t timeout = 3000u;
        {
            std::lock_guard lk(mu);
            url = settings.latency_test_url;
            timeout = std::min<std::uint32_t>(settings.latency_timeout_ms, 3000u);
        }
        auto res = kernel.test_group_delay(group_name, url, timeout);
        if (!res || !alive_tok->load()) return;
        if (auto fresh = kernel.query_proxies()) {
            std::lock_guard lk(mu);
            if (revision != routing_revision || vm.speedtest_running) return;
            for (const auto& [name, ms] : *res) {
                record_node_delay_locked(name, ms);
            }
            proxies_snap = std::move(*fresh);
            apply_cached_delays_locked(proxies_snap);
            rebuild_groups_locked();
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::refresh_exit_ip_async() {
    std::uint16_t port;
    std::uint64_t revision;
    {
        std::lock_guard lk(mu);
        if (!vm.core_running || !vm.mixed_port || vm.refreshing_exit_ip) return;
        vm.refreshing_exit_ip = true;
        revision = routing_revision;
        port = vm.mixed_port;
    }
    schedule_ui_sync();
    pool.post([this, alive_tok = alive, port, revision] {
        if (!alive_tok->load()) return;
        const auto result = probe_exit_ip(port);
        const auto label = result ? result->compact_label() : std::string(tr("检测失败", "Probe failed"));
        {
            std::lock_guard lk(mu);
            if (routing_revision != revision) return;
            vm.refreshing_exit_ip = false;
            vm.exit_ip_text = label;
        }
        show_toast(std::format("{} · {}", tr("出口 IP", "Exit IP"), label), !result, 5000);
    });
}

void SessionController::Impl::select_node(const std::string& group, const std::string& node) {
    core_tasks.post([this, alive_tok = alive, group, node] {
        if (!alive_tok->load() || !kernel.is_running()) return;
        std::vector<std::string> old_ids;
        {
            std::lock_guard lk(mu);
            const auto selected = std::ranges::find(proxies_snap.groups, group, &ProxyGroup::name);
            if (selected == proxies_snap.groups.end()) return;
            const auto& previous = selected->now;
            if (selected->fixed == node ||
                (selected->group_type.kind == ProxyGroupTypeKind::Selector && previous == node)) return;
            if (settings.auto_close_old_connections && previous != node && last_connections_snap) {
                // Only close IDs observed on the old route before the selection changed.
                for (const auto& conn : last_connections_snap->connections) {
                    if (std::ranges::find(conn.chains, group) != conn.chains.end() &&
                        std::ranges::find(conn.chains, previous) != conn.chains.end()) {
                        old_ids.push_back(conn.id);
                    }
                }
            }
        }
        if (auto result = kernel.select_proxy(group, node); !result) {
            show_toast(result.error(), true);
            return;
        }
        {
            std::lock_guard lk(mu);
            invalidate_route_locked();
        }
        if (!old_ids.empty()) {
            const auto info = kernel.running_info();
            if (!info) return;
            // A late cleanup must never address the next kernel instance.
            pool.post([this, alive_tok, info = *info, ids = std::move(old_ids)] {
                const auto client = KernelRpcClient::create(info.controller_addr, info.secret);
                if (!client) return;
                for (const auto& id : ids) {
                    if (!alive_tok->load() || kernel.running_info() != info) return;
                    if (auto result = client->close_connection(id); !result) {
                        show_toast(result.error(), true);
                        return;
                    }
                }
            });
        }
        auto snap = kernel.query_proxies();
        if (!snap) {
            show_toast(snap.error(), true);
            return;
        }
        {
            std::lock_guard lk(mu);
            proxies_snap = std::move(*snap);
            apply_cached_delays_locked(proxies_snap);
            rebuild_groups_locked();
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::store_latency_locked(const std::string& name, std::uint32_t ms) {
    record_node_delay_locked(name, ms);
    if (auto it = proxies_snap.nodes.find(name); it != proxies_snap.nodes.end()) {
        it->second.delay_ms = ms;
    }
    vm.testing_nodes.erase(name);
}

void SessionController::Impl::measure_node_async(std::string node) {
    std::stop_token stop;
    std::string url;
    std::uint32_t timeout;
    {
        std::lock_guard lk(mu);
        if (node.empty() || !vm.core_running || vm.speedtest_running ||
            !vm.testing_nodes.insert(node).second) return;
        stop = latency_stop.get_token();
        url = settings.latency_test_url;
        timeout = std::min(settings.latency_timeout_ms, 3500u);
    }
    schedule_ui_sync();
    pool.post([this, stop, node = std::move(node), url = std::move(url), timeout] {
        if (stop.stop_requested()) return;
        const auto result = kernel.test_node_delay(node, url, timeout);
        {
            std::lock_guard lk(mu);
            if (stop.stop_requested()) return;
            store_latency_locked(node, result.value_or(0u));
            rebuild_groups_locked();
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::measure_batch_async(LatencyScope scope) {
    LatencyBatch batch;
    std::stop_token stop;
    {
        std::lock_guard lk(mu);
        if (!vm.core_running) return;
        batch = collect_latency_targets(scope, vm, proxies_snap, settings);
        if (batch.targets.empty()) return;
        cancel_latency_locked();
        stop = latency_stop.get_token();
        vm.testing_nodes.reserve(batch.targets.size());
        vm.testing_nodes.insert(batch.targets.begin(), batch.targets.end());
        vm.speedtest_total = static_cast<std::uint32_t>(batch.targets.size());
        vm.speedtest_running = true;
    }
    schedule_ui_sync();
    pool.post([this, stop, batch = std::move(batch)] {
        if (stop.stop_requested()) return;
        auto next_update = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
        const auto result = measure_latency(kernel, batch, stop,
            [&](const std::string& name, std::uint32_t ms) {
                {
                    std::lock_guard lk(mu);
                    if (stop.stop_requested()) return;
                    store_latency_locked(name, ms);
                    ++vm.speedtest_completed;
                    const auto now = std::chrono::steady_clock::now();
                    if (now < next_update) return;
                    next_update = now + std::chrono::milliseconds(100);
                    rebuild_groups_locked();
                }
                schedule_ui_sync();
            });
        if (stop.stop_requested()) return;
        {
            std::lock_guard lk(mu);
            if (stop.stop_requested()) return;
            vm.speedtest_running = false;
            if (result) {
                rebuild_groups_locked();
            } else {
                vm.testing_nodes.clear();
                vm.speedtest_total = 0;
            }
        }
        schedule_ui_sync();
        if (!result) show_toast(result.error(), true);
        else refresh_proxies_async();
    });
}

void SessionController::Impl::bind_nodes(WorkbenchCallbacks& cbs) {
    cbs.on_select_group = [this](std::string group) {
        {
            std::lock_guard lk(mu);
            vm.selected_group = std::move(group);
            rebuild_groups_locked();
        }
        schedule_ui_sync();
    };

    cbs.on_select_node = [this](std::string group, std::string node) { select_node(group, node); };

    cbs.on_clear_fixed_node = [this](std::string group) {
        core_tasks.post([this, alive_tok = alive, group = std::move(group)]() {
            if (!alive_tok->load(std::memory_order_acquire) || !kernel.is_running()) return;
            if (auto r = kernel.clear_fixed_proxy(group); !r) {
                show_toast(r.error(), true);
                return;
            }
            {
                std::lock_guard lk(mu);
                invalidate_route_locked();
            }
            if (auto snap = kernel.query_proxies()) {
                std::lock_guard lk(mu);
                proxies_snap = std::move(*snap);
                apply_cached_delays_locked(proxies_snap);
                rebuild_groups_locked();
            }
            schedule_ui_sync();
            show_toast(std::string(tr("已恢复自动选优", "Auto selection restored")), false);
        });
    };

    cbs.on_set_region_filter = [this](std::string rc) {
        {
            std::lock_guard lk(mu);
            vm.region_filter = std::move(rc);
        }
        schedule_ui_sync();
    };

    cbs.on_set_sort_mode = [this](SortMode mode) {
        {
            std::lock_guard lk(mu);
            vm.sort_mode = mode;
        }
        schedule_ui_sync();
    };

    cbs.on_toggle_hide_timeout = [this](bool hide) {
        {
            std::lock_guard lk(mu);
            settings.hide_unavailable_nodes = hide;
            vm.hide_timeout_nodes = hide;
            vm.settings.hide_timeout_nodes = hide;
            persist_settings_locked(false);
        }
        schedule_ui_sync();
    };

    cbs.on_test_single_node = [this](std::string node) { measure_node_async(std::move(node)); };
    cbs.on_test_active_view = [this]() { measure_batch_async(LatencyScope::Visible); };
    cbs.on_test_all_groups = [this]() { measure_batch_async(LatencyScope::AllGroups); };

    cbs.on_nodes_search_changed = [this](std::string q) {
        {
            std::lock_guard lk(mu);
            vm.nodes_search = std::move(q);
        }
        schedule_ui_sync();
    };
}

} // namespace cclash::app
