#include "cclash/engine/control_ops.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <iostream>
#include <vector>

#include "cclash/domain/rules.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/runtime_config.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::engine {

namespace {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::infra;
using V = infra::json::Value;

std::expected<std::pair<KernelRpcClient, KernelRuntimeState>, std::string> connect_live_client() {
    const auto dir = default_data_dir();
    auto rt = load_runtime_state(dir);
    if (!rt || !rt->running || rt->controller_addr.empty()) {
        return std::unexpected("cclash kernel is not running");
    }
    auto client = KernelRpcClient::create(rt->controller_addr, rt->secret);
    if (!client) return std::unexpected(client.error());
    return std::make_pair(std::move(*client), std::move(*rt));
}

std::expected<void, std::string> save_control_settings(
    const std::filesystem::path& dir, const AppSettings& settings, const std::optional<KernelRuntimeState>& target) {
    if (!target) return save_settings(dir, settings);
    if (load_runtime_state(dir) != target) return std::unexpected("The active core changed during the command");
    auto next = *target;
    next.mode = settings.mode;
    next.tun_enabled = settings.tun_enabled;
    next.system_proxy_enabled = SystemProxyController::owns_port(next.mixed_port);
    return save_settings(dir, settings, next);
}

// Post while holding RuntimeLock, before making any live change. The desktop
// will observe either the committed revision or the interrupted operation once
// this writer releases the lock, including when Windows abandons the mutex.
std::expected<void, std::string> notify_owner() {
    if (!try_forward_to_running({"__CCLASH_REFRESH_RUNTIME__"})) {
        return std::unexpected("Could not contact the desktop session");
    }
    return {};
}

std::expected<void, std::string> apply_control_config(
    const std::filesystem::path& dir, const AppSettings& settings,
    const std::expected<RuntimeBundle, std::string>& bundle, auto commit, bool require_running = false) {
    if (!bundle) return std::unexpected(bundle.error());
    const auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    const auto& rt = local->runtime;
    if (rt && rt->running) {
        if (rt->service_owned) {
            auto valid = validate_service_profile(bundle->primary_yaml, settings.yaml_override);
            if (!valid) return valid;
        }
        if (rt->mixed_port != settings.mixed_port) return std::unexpected("The mixed proxy port has changed");
        auto client = KernelRpcClient::create(rt->controller_addr, rt->secret);
        if (!client) return std::unexpected(client.error());
        const auto yaml = synthesize_runtime_yaml(
            bundle->primary_yaml, settings, rt->controller_addr, rt->secret,
            bundle->extra_sources, bundle->primary_health_unusable);
        if (auto queued = notify_owner(); !queued) return queued;
        if (local->pending) return std::unexpected("The previous command needs reconciliation");
        return reload_runtime_config(runtime_config_path(dir, rt->service_owned), yaml, settings,
                                     *client, [&] { return commit(rt); }, dir);
    } else if (require_running) {
        return std::unexpected("cclash kernel is not running");
    } else if (auto saved = commit(rt); !saved) {
        return saved;
    }
    (void)try_forward_to_running({"__CCLASH_REFRESH_RUNTIME__"});
    return {};
}

std::expected<void, std::string> apply_control_settings(
    const std::filesystem::path& dir, const AppSettings& settings, bool require_running = false) {
    return apply_control_config(dir, settings, load_runtime_bundle(dir, settings),
        [&](const auto& rt) { return save_control_settings(dir, settings, rt); }, require_running);
}

V dispatch_mcp_tool(const V& params) {
    const std::string name = params.at_or_null("name").as_string();
    const auto& args = params.at_or_null("arguments");

    auto outcome = [&]() -> std::expected<V, std::string> {
        if (name == "get_status") return get_status();
        if (name == "set_mode") return set_mode(args.at_or_null("mode").as_string());
        if (name == "set_system_proxy") return set_system_proxy(args.at_or_null("enabled").as_bool(false));
        if (name == "set_tun") return set_tun(args.at_or_null("enabled").as_bool(false));
        if (name == "list_groups") return list_groups();
        if (name == "list_nodes") {
            const auto* g = args.find("group");
            return list_nodes((g && g->is_string()) ? std::optional<std::string_view>(*g->try_string()) : std::nullopt);
        }
        if (name == "select_node") {
            return select_node(args.at_or_null("group").as_string(), args.at_or_null("node").as_string());
        }
        if (name == "test_latency") return test_latency(args.at_or_null("target").as_string());
        if (name == "list_profiles") return list_profiles();
        if (name == "update_profiles") {
            const auto* id = args.find("id");
            return update_profiles((id && id->is_string()) ? std::optional<std::string_view>(*id->try_string()) : std::nullopt);
        }
        if (name == "add_rule") {
            return add_rule(args.at_or_null("rule_type").as_string(),
                            args.at_or_null("payload").as_string(),
                            args.at_or_null("policy").as_string());
        }
        if (name == "set_rule_pack") {
            const auto* pol = args.find("policy_override");
            return set_rule_pack(
                args.at_or_null("id").as_string(),
                args.at_or_null("mode").as_string(),
                (pol && pol->is_string()) ? std::optional<std::string_view>(*pol->try_string()) : std::nullopt);
        }
        if (name == "set_tun_scope") {
            const auto* act = args.find("action");
            const auto* ent = args.find("entry");
            return set_tun_scope(
                args.at_or_null("mode").as_string(),
                (act && act->is_string()) ? std::optional<std::string_view>(*act->try_string()) : std::nullopt,
                (ent && ent->is_string()) ? std::optional<std::string_view>(*ent->try_string()) : std::nullopt);
        }
        if (name == "list_connections") return list_connections();
        if (name == "probe_exit_ip") return probe_exit_ip_json();
        if (name == "diagnose_network") return diagnose_network();
        if (name == "repair_proxy") return repair_proxy();
        return std::unexpected(std::format("Unknown tool: {}", name));
    }();

    if (outcome) {
        return V::object({
            {"content", V::array({
                V::object({{"type", "text"}, {"text", outcome->dump(2)}}),
            })},
            {"isError", false},
        });
    }
    return V::object({
        {"content", V::array({
            V::object({{"type", "text"}, {"text", outcome.error()}}),
        })},
        {"isError", true},
    });
}

} // namespace

std::expected<V, std::string> get_status() {
    const auto dir = default_data_dir();
    const auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    const auto& settings = local->settings;
    const auto& rt = local->runtime;
    const auto win_proxy = get_live_system_proxy();
    if (!win_proxy) return std::unexpected(win_proxy.error());
    auto mixed_port = settings.mixed_port;
    bool running = false;
    V version(nullptr);
    V current_node(nullptr);
    V current_delay(nullptr);
    ProxyMode mode = settings.mode;
    bool tun_enabled = false;

    if (rt && rt->running) {
        if (auto client = KernelRpcClient::create(rt->controller_addr, rt->secret)) {
            if (auto v = client->get_version()) {
                running = true;
                version = *v;
                const auto cfg = client->get_configs_summary();
                if (!cfg) return std::unexpected(cfg.error());
                mixed_port = cfg->mixed_port;
                mode = cfg->mode;
                tun_enabled = cfg->tun_enabled;
                if (auto px = client->get_proxies()) {
                    const ProxyGroup* primary = nullptr;
                    for (const auto& g : px->groups) {
                        if (!g.hidden && g.group_type.is_selectable()) {
                            primary = &g;
                            break;
                        }
                    }
                    if (!primary) {
                        for (const auto& g : px->groups) {
                            if (!g.hidden) {
                                primary = &g;
                                break;
                            }
                        }
                    }
                    if (primary && !primary->now.empty()) {
                        current_node = primary->now;
                        if (const auto it = px->nodes.find(primary->now); it != px->nodes.end() && it->second.delay_ms) {
                            current_delay = static_cast<uint64_t>(*it->second.delay_ms);
                        }
                    }
                }
            }
        }
    }

    const bool sys_proxy_on = win_proxy->enabled && is_loopback_proxy_server(win_proxy->server, mixed_port);
    V rule_packs = V::array();
    for (const auto& p : normalize_rule_pack_configs(settings.rule_packs)) {
        rule_packs.push_back(infra::json::to_json(p));
    }

    return V::object({
        {"running", running},
        {"version", std::move(version)},
        {"mode", to_api_str(mode)},
        {"system_proxy", sys_proxy_on},
        {"win_proxy_server", win_proxy->enabled ? V(win_proxy->server) : V(nullptr)},
        {"tun_enabled", tun_enabled},
        {"tun_scope_mode", to_api_str(settings.tun_scope_mode)},
        {"tun_scope_count", static_cast<uint64_t>(settings.tun_scope_entries.size())},
        {"rule_packs", std::move(rule_packs)},
        {"custom_rules_enabled", settings.custom_rules_enabled},
        {"builtin_rules_enabled", settings.builtin_rules_enabled},
        {"subscription_rules_enabled", settings.subscription_rules_enabled},
        {"localize_terms", settings.localize_terms},
        {"multi_sub_fusion", settings.multi_sub_fusion_enabled},
        {"sticky_guard_mode", to_api_str(settings.sticky_guard_mode)},
        {"region_lock_scope", to_api_str(settings.region_lock_scope)},
        {"region_lock_switch", to_api_str(settings.region_lock_switch)},
        {"region_lock_exhausted", to_api_str(settings.region_lock_exhausted)},
        {"sticky_target_region", settings.sticky_target_region},
        {"primary_locked_region", settings.primary_locked_region},
        {"preflight_canary", settings.preflight_canary_enabled},
        {"auto_update_subscriptions", settings.auto_update_subscriptions},
        {"subscription_update_interval_hours", static_cast<uint64_t>(settings.subscription_update_interval_hours)},
        {"auto_failover_backup", settings.auto_failover_backup},
        {"webdav_enabled", settings.webdav.enabled},
        {"mixed_port", static_cast<uint64_t>(mixed_port)},
        {"active_profile_id", settings.active_profile_id ? V(*settings.active_profile_id) : V(nullptr)},
        {"current_node", std::move(current_node)},
        {"current_delay_ms", std::move(current_delay)},
    });
}

std::expected<V, std::string> set_mode(std::string_view raw) {
    const std::string lc = to_lower_ascii(trim_sv(raw));
    ProxyMode mode = ProxyMode::Rule;
    if (lc == "rule") mode = ProxyMode::Rule;
    else if (lc == "global") mode = ProxyMode::Global;
    else if (lc == "direct") mode = ProxyMode::Direct;
    else return std::unexpected(std::format("Invalid mode '{}' (expected rule, global, or direct)", lc));

    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    auto& settings = local->settings;
    settings.mode = mode;
    if (auto saved = apply_control_settings(dir, settings); !saved) return std::unexpected(saved.error());
    return V::object({{"ok", true}, {"mode", to_api_str(mode)}});
}

std::expected<V, std::string> set_system_proxy(bool enable) {
    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    auto& settings = local->settings;
    const auto& target = local->runtime;
    const auto port = target ? target->mixed_port : settings.mixed_port;
    SystemProxyController ctrl;
    if (target) {
        if (auto queued = notify_owner(); !queued) return std::unexpected(queued.error());
    }
    if (enable) {
        if (!target || !target->running) return std::unexpected("cclash kernel is not running");
        auto client = KernelRpcClient::create(target->controller_addr, target->secret);
        if (!client) return std::unexpected(client.error());
        auto config = client->get_configs_summary();
        if (!config) return std::unexpected(config.error());
        if (config->mixed_port != port || !wait_for_local_port(port, std::chrono::seconds(3))) {
            return std::unexpected("The configured cclash proxy port is not ready");
        }
    }
    if (local->pending) return std::unexpected("The previous command needs reconciliation");
    const bool owned = SystemProxyController::owns_port(port);
    const bool changing = target && owned != enable;
    if (changing) {
        const auto intent = enable ? ControlUpdate::AcquireProxy : ControlUpdate::ReleaseProxy;
        if (auto begun = begin_control_update(dir, intent); !begun) return std::unexpected(begun.error());
    }
    auto applied = enable ? ctrl.enable(port, target->system_proxy_bypass) : ctrl.disable_and_restore_for_port(port);
    if (!applied) {
        if (changing) {
            if (auto cleared = clear_control_update(dir); !cleared) return std::unexpected(cleared.error());
        }
        return std::unexpected(applied.error());
    }
    if (owned) ctrl.disarm();
    settings.system_proxy_enabled = enable;
    if (auto saved = save_control_settings(dir, settings, target); !saved) return std::unexpected(saved.error());
    ctrl.disarm();
    if (!target) (void)try_forward_to_running({"__CCLASH_REFRESH_RUNTIME__"});
    return V::object({
        {"ok", true},
        {"system_proxy", enable},
        {"mixed_port", static_cast<uint64_t>(port)},
    });
}

std::expected<V, std::string> set_tun(bool enable) {
    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    auto& settings = local->settings;
    settings.tun_enabled = enable;
    if (auto saved = apply_control_settings(dir, settings, true); !saved) return std::unexpected(saved.error());
    return V::object({{"ok", true}, {"tun_enabled", enable}});
}

std::expected<V, std::string> list_groups() {
    auto live = connect_live_client();
    if (!live) return std::unexpected(live.error());
    auto px = live->first.get_proxies();
    if (!px) return std::unexpected(px.error());

    V groups = V::array();
    for (const auto& g : px->groups) {
        if (g.hidden) continue;
        V delay(nullptr);
        if (const auto it = px->nodes.find(g.now); it != px->nodes.end() && it->second.delay_ms) {
            delay = static_cast<uint64_t>(*it->second.delay_ms);
        }
        groups.push_back(V::object({
            {"name", g.name},
            {"type", g.group_type.as_display_str()},
            {"selectable", g.group_type.is_selectable()},
            {"now", g.now},
            {"delay_ms", std::move(delay)},
            {"node_count", static_cast<uint64_t>(g.all.size())},
        }));
    }
    return V::object({{"groups", std::move(groups)}});
}

std::expected<V, std::string> list_nodes(std::optional<std::string_view> group_opt) {
    auto live = connect_live_client();
    if (!live) return std::unexpected(live.error());
    auto px = live->first.get_proxies();
    if (!px) return std::unexpected(px.error());

    const ProxyGroup* grp = nullptr;
    if (group_opt) {
        for (const auto& g : px->groups) {
            if (g.name == *group_opt) {
                grp = &g;
                break;
            }
        }
        if (!grp) return std::unexpected(std::format("Group not found: {}", *group_opt));
    } else {
        for (const auto& g : px->groups) {
            if (!g.hidden && g.group_type.is_selectable()) {
                grp = &g;
                break;
            }
        }
        if (!grp) {
            for (const auto& g : px->groups) {
                if (!g.hidden) {
                    grp = &g;
                    break;
                }
            }
        }
        if (!grp) return std::unexpected("No proxy groups available");
    }

    V nodes = V::array();
    for (const auto& name : grp->all) {
        const auto it = px->nodes.find(name);
        nodes.push_back(V::object({
            {"name", name},
            {"active", name == grp->now},
            {"type", it != px->nodes.end() ? it->second.node_type : std::string()},
            {"udp", it != px->nodes.end() && it->second.udp},
            {"delay_ms", (it != px->nodes.end() && it->second.delay_ms)
                             ? V(static_cast<uint64_t>(*it->second.delay_ms))
                             : V(nullptr)},
        }));
    }
    return V::object({
        {"group", grp->name},
        {"now", grp->now},
        {"nodes", std::move(nodes)},
    });
}

std::expected<V, std::string> select_node(std::string_view group, std::string_view node) {
    if (trim_sv(group).empty() || trim_sv(node).empty()) {
        return std::unexpected("group and node must not be empty");
    }
    auto live = connect_live_client();
    if (!live) return std::unexpected(live.error());
    if (auto res = live->first.select_proxy(group, node); !res) return std::unexpected(res.error());
    return V::object({
        {"ok", true},
        {"group", std::string(group)},
        {"node", std::string(node)},
    });
}

std::expected<V, std::string> test_latency(std::string_view target) {
    const auto dir = default_data_dir();
    const auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    const auto& settings = local->settings;
    auto live = connect_live_client();
    if (!live) return std::unexpected(live.error());
    auto px = live->first.get_proxies();
    if (!px) return std::unexpected(px.error());

    const bool is_group = std::any_of(px->groups.begin(), px->groups.end(), [&](const ProxyGroup& g) {
        return g.name == target;
    });
    if (is_group) {
        auto map = live->first.test_group_delay(target, settings.latency_test_url, settings.latency_timeout_ms);
        if (!map) return std::unexpected(map.error());
        V delays = V::object();
        for (const auto& [k, v] : *map) {
            delays[k] = static_cast<uint64_t>(v);
        }
        return V::object({
            {"group", std::string(target)},
            {"delays_ms", std::move(delays)},
        });
    }
    auto ms = live->first.test_node_delay(target, settings.latency_test_url, settings.latency_timeout_ms);
    if (!ms) return std::unexpected(ms.error());
    return V::object({
        {"node", std::string(target)},
        {"delay_ms", static_cast<uint64_t>(*ms)},
    });
}

std::expected<V, std::string> list_profiles() {
    const auto dir = default_data_dir();
    const auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    const auto& settings = local->settings;

    V items = V::array();
    for (const auto& p : local->profiles) {
        V ui(nullptr);
        if (p.userinfo) {
            ui = V::object({
                {"used_bytes", p.userinfo->used_bytes()},
                {"total_bytes", p.userinfo->total},
                {"expire_unix", p.userinfo->expire_unix ? V(*p.userinfo->expire_unix) : V(nullptr)},
            });
        }
        items.push_back(V::object({
            {"id", p.id},
            {"name", p.name},
            {"active", settings.active_profile_id && *settings.active_profile_id == p.id},
            {"is_remote", p.url.has_value()},
            {"node_count", static_cast<uint64_t>(p.node_count)},
            {"updated_at_unix", p.updated_at_unix},
            {"userinfo", std::move(ui)},
        }));
    }
    return V::object({{"profiles", std::move(items)}});
}

std::expected<V, std::string> update_profiles(std::optional<std::string_view> id_opt) {
    const auto dir = default_data_dir();
    const auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    const auto& settings = local->settings;

    V updated = V::array();
    V errors = V::array();
    std::vector<std::pair<ProfileEntry, ProfileDraft>> drafts;
    for (const auto& source : local->profiles) {
        if (id_opt && source.id != *id_opt) continue;
        if (!source.url) {
            if (id_opt) return std::unexpected("Local profile has no remote subscription URL");
            continue;
        }
        auto draft = fetch_remote_profile(*source.url, dir, settings.core_path, settings, source.userinfo);
        if (draft) drafts.emplace_back(source, std::move(*draft));
        else errors.push_back(std::format("{}: {}", source.id, draft.error()));
    }
    if (id_opt && drafts.empty() && errors.size() == 0) {
        return std::unexpected(std::format("Profile not found: {}", *id_opt));
    }
    if (!drafts.empty()) {
        auto lock = RuntimeLock::acquire();
        if (!lock) return std::unexpected(lock.error());
        auto current = load_local_state(dir);
        if (!current) return std::unexpected(current.error());
        auto change = ProfileStore(dir).snapshot(current->settings);
        if (!change) return std::unexpected(change.error());
        const auto previous = change->profiles;
        for (auto& [source, draft] : drafts) {
            if (!change->replace(source, std::move(draft))) {
                return std::unexpected(std::format("Profile changed during refresh: {}", source.id));
            }
            updated.push_back(source.name);
        }
        ProfilePublication publication(dir, *change, previous);
        if (auto staged = publication.stage(); !staged) return std::unexpected(staged.error());
        auto result = apply_control_config(dir, change->settings, make_runtime_bundle(*change),
            [&](const auto& runtime) {
                return publication.publish(false, runtime ? SessionUpdate{*runtime} : SessionUpdate{});
            });
        if (!result) return std::unexpected(result.error());
    }
    return V::object({
        {"updated", std::move(updated)},
        {"errors", std::move(errors)},
    });
}

std::expected<V, std::string> use_profile(std::string_view id) {
    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    if (std::ranges::find(local->profiles, id, &ProfileEntry::id) == local->profiles.end()) {
        return std::unexpected(std::format("Profile not found: {}", id));
    }
    auto& settings = local->settings;
    settings.active_profile_id = std::string(id);
    if (auto saved = apply_control_settings(dir, settings); !saved) return std::unexpected(saved.error());
    return V::object({{"ok", true}, {"active_profile_id", std::string(id)}});
}

std::expected<V, std::string> list_rules() {
    const auto dir = default_data_dir();
    const auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    const auto& settings = local->settings;
    V custom = V::array();
    for (size_t i = 0; i < settings.custom_rules.size(); ++i) {
        const auto& r = settings.custom_rules[i];
        custom.push_back(V::object({
            {"index", static_cast<uint64_t>(i)},
            {"type", r.rule_type},
            {"payload", r.payload},
            {"policy", r.policy},
            {"enabled", r.enabled},
        }));
    }
    size_t active_count = 0;
    if (auto live = connect_live_client()) {
        if (auto rules = live->first.get_rules()) {
            active_count = rules->size();
        }
    }
    V rule_packs = V::array();
    for (const auto& p : normalize_rule_pack_configs(settings.rule_packs)) {
        rule_packs.push_back(infra::json::to_json(p));
    }
    return V::object({
        {"rule_packs", std::move(rule_packs)},
        {"tun_scope_mode", to_api_str(settings.tun_scope_mode)},
        {"tun_scope_count", static_cast<uint64_t>(settings.tun_scope_entries.size())},
        {"priority_rules", std::move(custom)},
        {"active_rule_count", static_cast<uint64_t>(active_count)},
    });
}

std::expected<V, std::string> add_rule(
    std::string_view rule_type,
    std::string_view payload,
    std::string_view policy) {
    const std::string rt = to_upper_ascii(trim_sv(rule_type));
    const std::string pay = trim_copy(payload);
    const std::string pol = trim_copy(policy);
    if (rt.empty() || pay.empty() || pol.empty()) {
        return std::unexpected("rule_type, payload, and policy must not be empty");
    }
    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    auto& settings = local->settings;
    std::erase_if(settings.custom_rules, [&](const CustomRule& r) {
        return iequals(r.rule_type, rt) && iequals(r.payload, pay);
    });
    CustomRule rule{rt, pay, pol, true};
    std::string line = rule.to_clash_rule_line();
    settings.custom_rules.insert(settings.custom_rules.begin(), std::move(rule));
    if (auto saved = apply_control_settings(dir, settings); !saved) return std::unexpected(saved.error());
    return V::object({{"ok", true}, {"rule", std::move(line)}});
}

std::expected<V, std::string> delete_rule(size_t idx) {
    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    auto& settings = local->settings;
    if (idx >= settings.custom_rules.size()) {
        return std::unexpected(std::format("Rule index out of range: {}", idx));
    }
    std::string removed = settings.custom_rules[idx].to_clash_rule_line();
    settings.custom_rules.erase(settings.custom_rules.begin() + static_cast<ptrdiff_t>(idx));
    if (auto saved = apply_control_settings(dir, settings); !saved) return std::unexpected(saved.error());
    return V::object({{"ok", true}, {"removed", std::move(removed)}});
}

std::expected<V, std::string> set_rule_pack(
    std::string_view pack_id,
    std::string_view mode_str,
    std::optional<std::string_view> policy_override) {
    std::string id = to_lower_ascii(trim_sv(pack_id));
    if (!find_builtin_rule_pack(id)) {
        return std::unexpected(std::format(
            "Unknown built-in rule pack id '{}' (run `cclash-cli rules --json` for all 28 pack IDs)", id));
    }

    const std::string mlc = to_lower_ascii(trim_sv(mode_str));
    RulePackMode mode = RulePackMode::Off;
    if (mlc == "off") mode = RulePackMode::Off;
    else if (mlc == "direct") mode = RulePackMode::Direct;
    else if (mlc == "proxy") mode = RulePackMode::Proxy;
    else return std::unexpected(std::format("Invalid rule pack mode '{}' (expected off, direct, or proxy)", mlc));

    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    auto& settings = local->settings;
    settings.rule_packs = normalize_rule_pack_configs(settings.rule_packs);

    std::string final_override;
    for (auto& p : settings.rule_packs) {
        if (p.id == id) {
            p.mode = mode;
            if (policy_override) {
                std::string ov = trim_copy(*policy_override);
                if (iequals(ov, "auto")) ov.clear();
                p.policy_override = std::move(ov);
            }
            final_override = p.policy_override;
            break;
        }
    }
    if (auto saved = apply_control_settings(dir, settings); !saved) return std::unexpected(saved.error());
    return V::object({
        {"ok", true},
        {"id", std::move(id)},
        {"mode", to_api_str(mode)},
        {"policy_override", std::move(final_override)},
    });
}

std::expected<V, std::string> set_tun_scope(
    std::string_view mode_str,
    std::optional<std::string_view> action,
    std::optional<std::string_view> entry) {
    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    auto& settings = local->settings;

    const std::string mlc = to_lower_ascii(trim_sv(mode_str));
    if (!mlc.empty()) {
        if (mlc == "global") settings.tun_scope_mode = TunScopeMode::Global;
        else if (mlc == "whitelist") settings.tun_scope_mode = TunScopeMode::Whitelist;
        else if (mlc == "blacklist") settings.tun_scope_mode = TunScopeMode::Blacklist;
        else return std::unexpected(std::format("Invalid TUN scope mode '{}' (expected global, whitelist, or blacklist)", mlc));
    }

    if (action) {
        const std::string alc = to_lower_ascii(trim_sv(*action));
        if (alc == "add") {
            if (!entry || trim_sv(*entry).empty()) {
                return std::unexpected("Action 'add' requires an entry (process name or IP/CIDR)");
            }
            auto parsed = parse_tun_scope_entry(*entry);
            if (!parsed) return std::unexpected(parsed.error());
            const bool exists = std::any_of(settings.tun_scope_entries.begin(), settings.tun_scope_entries.end(),
                                            [&](const TunScopeEntry& e) {
                                                return e.kind == parsed->kind && iequals(e.value, parsed->value);
                                            });
            if (!exists) {
                settings.tun_scope_entries.push_back(std::move(*parsed));
            }
        } else if (alc == "remove") {
            if (!entry || trim_sv(*entry).empty()) {
                return std::unexpected("Action 'remove' requires an entry");
            }
            const std::string target = trim_copy(*entry);
            const auto parsed = parse_tun_scope_entry(target);
            std::erase_if(settings.tun_scope_entries, [&](const TunScopeEntry& e) {
                if (iequals(e.value, target)) return true;
                if (parsed && e.kind == parsed->kind && iequals(e.value, parsed->value)) return true;
                return false;
            });
        } else if (alc == "clear") {
            settings.tun_scope_entries.clear();
        } else if (!alc.empty()) {
            return std::unexpected(std::format("Unknown tun-scope action '{}' (expected add, remove, or clear)", alc));
        }
    }

    if (auto saved = apply_control_settings(dir, settings); !saved) return std::unexpected(saved.error());

    V entries_json = V::array();
    for (const auto& e : settings.tun_scope_entries) {
        entries_json.push_back(infra::json::to_json(e));
    }
    return V::object({
        {"ok", true},
        {"tun_scope_mode", to_api_str(settings.tun_scope_mode)},
        {"tun_scope_count", static_cast<uint64_t>(settings.tun_scope_entries.size())},
        {"entries", std::move(entries_json)},
    });
}

std::expected<V, std::string> list_connections() {
    auto live = connect_live_client();
    if (!live) return std::unexpected(live.error());
    auto snap = live->first.get_connections();
    if (!snap) return std::unexpected(snap.error());

    V items = V::array();
    for (const auto& c : snap->connections) {
        V chains = V::array();
        for (const auto& ch : c.chains) chains.push_back(ch);
        items.push_back(V::object({
            {"id", c.id},
            {"process", c.process},
            {"host", c.host},
            {"destination_ip", c.destination_ip},
            {"port", c.destination_port},
            {"network", c.network},
            {"rule", c.rule},
            {"rule_payload", c.rule_payload},
            {"chains", std::move(chains)},
            {"upload", c.upload},
            {"download", c.download},
        }));
    }
    return V::object({
        {"count", static_cast<uint64_t>(snap->connections.size())},
        {"upload_total", snap->upload_total},
        {"download_total", snap->download_total},
        {"connections", std::move(items)},
    });
}

std::expected<V, std::string> close_all_connections() {
    auto live = connect_live_client();
    if (!live) return std::unexpected(live.error());
    if (auto res = live->first.close_all_connections(); !res) return std::unexpected(res.error());
    return V::object({{"ok", true}});
}

std::expected<V, std::string> probe_exit_ip_json() {
    const auto local = load_local_state(default_data_dir());
    if (!local) return std::unexpected(local.error());
    const auto& settings = local->settings;
    auto info = probe_exit_ip(settings.mixed_port);
    if (!info) return std::unexpected(info.error());
    return V::object({
        {"ip", info->ip},
        {"country_code", info->country_code},
        {"country", info->country},
        {"city", info->city},
        {"isp", info->isp},
        {"latency_ms", static_cast<uint64_t>(info->latency_ms)},
    });
}

std::expected<V, std::string> diagnose_network() {
    const auto dir = default_data_dir();
    const auto local = load_local_state(dir);
    if (!local) return std::unexpected(local.error());
    const auto& settings = local->settings;
    const auto& rt = local->runtime;
    ProfileStore store(dir);
    const auto& profiles = local->profiles;

    DiagnosisInput input;
    input.settings = settings;
    if (settings.active_profile_id) {
        for (const auto& p : profiles) {
            if (p.id == *settings.active_profile_id) {
                input.active_profile = p;
                input.profile_yaml_path = store.profile_yaml_path(p.file_name);
                break;
            }
        }
    }
    if (rt && rt->running && !rt->controller_addr.empty()) {
        input.controller_addr = rt->controller_addr;
        input.controller_secret = rt->secret;
    }
    const auto report = run_network_diagnosis(input);
    return infra::json::to_json(report);
}

std::expected<V, std::string> repair_proxy() {
    auto lock = RuntimeLock::acquire();
    if (!lock) return std::unexpected(lock.error());
    const auto dir = default_data_dir();
    const auto rt = load_runtime_state(dir);
    const auto cleared = clear_stale_loopback_proxy(rt ? rt->mixed_port : load_settings(dir).mixed_port);
    if (!cleared) return std::unexpected(cleared.error());
    if (rt && !wait_for_local_port(rt->mixed_port, std::chrono::milliseconds(250))) {
        auto client = KernelRpcClient::create(rt->controller_addr, rt->secret);
        if ((!client || !client->get_version()) && load_runtime_state(dir) == rt) {
            if (auto removed = clear_runtime_state(dir); !removed) return std::unexpected(removed.error());
        }
    }
    return V::object({{"ok", true}, {"cleared_stale_proxy", *cleared}});
}

std::expected<V, std::string> quit_gui() {
    const bool sent = try_forward_to_running({"__CCLASH_QUIT__"});
    return V::object({{"ok", true}, {"signaled", sent}});
}

V mcp_tool_definitions() {
    auto empty_schema = []() {
        return V::object({{"type", "object"}, {"properties", V::object()}});
    };
    auto strict_empty_schema = []() {
        return V::object({{"type", "object"}, {"properties", V::object()}, {"additionalProperties", false}});
    };
    V pack_ids_enum = V::array();
    for (const auto& meta : builtin_rule_packs()) {
        pack_ids_enum.push_back(std::string(meta.id));
    }
    return V::array({
        V::object({
            {"name", "get_status"},
            {"description", "Get cclash runtime status: kernel running state, version, routing mode, system proxy, TUN, mixed port, active profile, current node and latency."},
            {"inputSchema", strict_empty_schema()},
        }),
        V::object({
            {"name", "set_mode"},
            {"description", "Switch cclash routing mode."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({
                    {"mode", V::object({{"type", "string"}, {"enum", V::array({"rule", "global", "direct"})}})},
                })},
                {"required", V::array({"mode"})},
            })},
        }),
        V::object({
            {"name", "set_system_proxy"},
            {"description", "Enable or safely disable the Windows WinINet system proxy pointing to cclash's local mixed port."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({{"enabled", V::object({{"type", "boolean"}})}})},
                {"required", V::array({"enabled"})},
            })},
        }),
        V::object({
            {"name", "set_tun"},
            {"description", "Enable or disable cclash TUN virtual network interface mode (requires elevation or installed TUN service)."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({{"enabled", V::object({{"type", "boolean"}})}})},
                {"required", V::array({"enabled"})},
            })},
        }),
        V::object({
            {"name", "list_groups"},
            {"description", "List visible proxy policy groups and each group's currently selected node and latency."},
            {"inputSchema", empty_schema()},
        }),
        V::object({
            {"name", "list_nodes"},
            {"description", "List proxy nodes in a policy group (defaults to the primary selectable group) with protocol and latency."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({{"group", V::object({{"type", "string"}})}})},
            })},
        }),
        V::object({
            {"name", "select_node"},
            {"description", "Select an active proxy node inside a Selector policy group."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({
                    {"group", V::object({{"type", "string"}})},
                    {"node", V::object({{"type", "string"}})},
                })},
                {"required", V::array({"group", "node"})},
            })},
        }),
        V::object({
            {"name", "test_latency"},
            {"description", "Run a latency delay test for a policy group name or a single proxy node name."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({{"target", V::object({{"type", "string"}})}})},
                {"required", V::array({"target"})},
            })},
        }),
        V::object({
            {"name", "list_profiles"},
            {"description", "List all stored remote subscriptions and local YAML profiles with node counts and quota usage."},
            {"inputSchema", empty_schema()},
        }),
        V::object({
            {"name", "update_profiles"},
            {"description", "Refresh one remote subscription by ID, or all remote subscriptions when omitted."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({{"id", V::object({{"type", "string"}})}})},
            })},
        }),
        V::object({
            {"name", "add_rule"},
            {"description", "Prepend a high-priority custom routing rule (e.g. DOMAIN-SUFFIX, PROCESS-NAME, IP-CIDR, GEOSITE) and hot-reload the running kernel."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({
                    {"rule_type", V::object({{"type", "string"}, {"enum", V::array({"DOMAIN-SUFFIX", "DOMAIN", "DOMAIN-KEYWORD", "PROCESS-NAME", "IP-CIDR", "GEOSITE", "GEOIP"})}})},
                    {"payload", V::object({{"type", "string"}})},
                    {"policy", V::object({{"type", "string"}})},
                })},
                {"required", V::array({"rule_type", "payload", "policy"})},
            })},
        }),
        V::object({
            {"name", "set_rule_pack"},
            {"description", "Configure any of the 28 atomic built-in GeoSite/GeoIP rule packs to off, direct, or proxy with optional policy override, and hot-reload."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({
                    {"id", V::object({{"type", "string"}, {"enum", std::move(pack_ids_enum)}})},
                    {"mode", V::object({{"type", "string"}, {"enum", V::array({"off", "direct", "proxy"})}})},
                    {"policy_override", V::object({{"type", "string"}})},
                })},
                {"required", V::array({"id", "mode"})},
            })},
        }),
        V::object({
            {"name", "set_tun_scope"},
            {"description", "Configure TUN interception scope (global, whitelist, blacklist) and optionally add/remove/clear process or IP/CIDR entries, then hot-reload."},
            {"inputSchema", V::object({
                {"type", "object"},
                {"properties", V::object({
                    {"mode", V::object({{"type", "string"}, {"enum", V::array({"global", "whitelist", "blacklist"})}})},
                    {"action", V::object({{"type", "string"}, {"enum", V::array({"add", "remove", "clear"})}})},
                    {"entry", V::object({{"type", "string"}})},
                })},
                {"required", V::array({"mode"})},
            })},
        }),
        V::object({
            {"name", "list_connections"},
            {"description", "List active proxied/direct connections with process name, destination, matched rule, node chain, and traffic totals."},
            {"inputSchema", empty_schema()},
        }),
        V::object({
            {"name", "probe_exit_ip"},
            {"description", "Probe the real outbound IP address, city/country, ISP, and RTT routed through cclash's mixed port."},
            {"inputSchema", empty_schema()},
        }),
        V::object({
            {"name", "diagnose_network"},
            {"description", "Run an on-demand layered network diagnosis across local settings, direct network, and proxy/subscription nodes."},
            {"inputSchema", strict_empty_schema()},
        }),
        V::object({
            {"name", "repair_proxy"},
            {"description", "Emergency recovery: clear any stale Windows WinINet proxy pointing to cclash's dead loopback port while leaving third-party proxies untouched."},
            {"inputSchema", empty_schema()},
        }),
    });
}

std::optional<V> handle_mcp_request(const V& req) {
    const auto* id_ptr = req.find("id");
    const std::string method = req.at_or_null("method").as_string();
    const auto& params = req.at_or_null("params");

    if (!id_ptr) return std::nullopt;
    if (method.starts_with("notifications/")) return std::nullopt;

    V id = *id_ptr;
    if (method == "initialize") {
        return V::object({
            {"jsonrpc", "2.0"},
            {"id", std::move(id)},
            {"result", V::object({
                {"protocolVersion", std::string(kMcpProtocolVersion)},
                {"capabilities", V::object({{"tools", V::object()}})},
                {"serverInfo", V::object({
                    {"name", "cclash"},
                    {"version", std::string(kAppVersion)},
                })},
            })},
        });
    }
    if (method == "ping") {
        return V::object({
            {"jsonrpc", "2.0"},
            {"id", std::move(id)},
            {"result", V::object()},
        });
    }
    if (method == "tools/list") {
        return V::object({
            {"jsonrpc", "2.0"},
            {"id", std::move(id)},
            {"result", V::object({{"tools", mcp_tool_definitions()}})},
        });
    }
    if (method == "tools/call") {
        return V::object({
            {"jsonrpc", "2.0"},
            {"id", std::move(id)},
            {"result", dispatch_mcp_tool(params)},
        });
    }
    return V::object({
        {"jsonrpc", "2.0"},
        {"id", std::move(id)},
        {"error", V::object({{"code", -32601}, {"message", std::format("Method not found: {}", method)}})},
    });
}

std::expected<void, std::string> run_mcp_stdio_server() {
    std::string line;
    while (std::getline(std::cin, line)) {
        const std::string trimmed = trim_copy(line);
        if (trimmed.empty()) continue;
        auto parsed = infra::json::parse(trimmed);
        if (!parsed) {
            const auto resp = V::object({
                {"jsonrpc", "2.0"},
                {"id", nullptr},
                {"error", V::object({{"code", -32700}, {"message", std::format("Parse error: {}", parsed.error())}})},
            });
            std::cout << resp.dump() << "\n" << std::flush;
            continue;
        }
        if (auto resp = handle_mcp_request(*parsed)) {
            std::cout << resp->dump() << "\n" << std::flush;
        }
    }
    return {};
}

} // namespace cclash::engine
