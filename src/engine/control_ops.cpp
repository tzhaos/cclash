#include "cclash/engine/control_ops.hpp"

#include <algorithm>
#include <format>
#include <iostream>
#include <vector>

#include "cbase/os.hpp"
#include "cclash/domain/rules.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/diagnostics.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/profile_manager.hpp"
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

std::expected<void, std::string> reload_active_if_running() {
    const auto dir = default_data_dir();
    auto live = connect_live_client();
    if (!live) return std::unexpected(live.error());
    auto& [client, rt] = *live;
    const auto settings = load_settings(dir);
    ProfileStore store(dir);
    std::string base_yaml = generate_minimal_fallback_yaml();
    if (settings.active_profile_id) {
        if (auto y = store.read_yaml(*settings.active_profile_id)) {
            base_yaml = std::move(*y);
        }
    }
    const std::string runtime_yaml = synthesize_runtime_yaml(base_yaml, settings, rt.controller_addr, rt.secret);
    const auto runtime_path = dir / "runtime.yaml";
    if (auto wr = cbase::write_text_file_atomic(runtime_path, runtime_yaml); !wr) {
        return std::unexpected(wr.error());
    }
    return client.reload_config(runtime_path);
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
    const auto settings = load_settings(dir);
    const auto rt = load_runtime_state(dir);
    const auto win_proxy = get_live_system_proxy();
    const bool sys_proxy_on = win_proxy.enabled && is_loopback_proxy_server(win_proxy.server, settings.mixed_port);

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
                if (auto cfg = client->get_configs_summary()) {
                    mode = cfg->mode;
                    tun_enabled = cfg->tun_enabled;
                }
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

    V rule_packs = V::array();
    for (const auto& p : normalize_rule_pack_configs(settings.rule_packs)) {
        rule_packs.push_back(infra::json::to_json(p));
    }

    return V::object({
        {"running", running},
        {"version", std::move(version)},
        {"mode", to_api_str(mode)},
        {"system_proxy", sys_proxy_on},
        {"win_proxy_server", win_proxy.enabled ? V(win_proxy.server) : V(nullptr)},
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
        {"mixed_port", static_cast<uint64_t>(settings.mixed_port)},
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

    const auto dir = default_data_dir();
    if (auto live = connect_live_client()) {
        if (auto p = live->first.patch_mode(mode); !p) return std::unexpected(p.error());
        live->second.mode = mode;
        (void)save_runtime_state(dir, live->second);
    }
    auto settings = load_settings(dir);
    settings.mode = mode;
    (void)save_settings(dir, settings);
    return V::object({{"ok", true}, {"mode", to_api_str(mode)}});
}

std::expected<V, std::string> set_system_proxy(bool enable) {
    const auto dir = default_data_dir();
    auto settings = load_settings(dir);
    if (enable) {
        auto live = connect_live_client();
        if (!live) return std::unexpected(live.error());
        if (auto v = live->first.get_version(); !v) return std::unexpected(v.error());
        SystemProxyController ctrl;
        if (auto e = ctrl.enable(settings.mixed_port, settings.system_proxy_bypass); !e) {
            return std::unexpected(e.error());
        }
        ctrl.disarm();
    } else {
        if (auto c = clear_stale_loopback_proxy(settings.mixed_port); !c) {
            return std::unexpected(c.error());
        }
    }
    settings.system_proxy_enabled = enable;
    (void)save_settings(dir, settings);
    if (auto rt = load_runtime_state(dir)) {
        rt->system_proxy_enabled = enable;
        (void)save_runtime_state(dir, *rt);
    }
    return V::object({
        {"ok", true},
        {"system_proxy", enable},
        {"mixed_port", static_cast<uint64_t>(settings.mixed_port)},
    });
}

std::expected<V, std::string> set_tun(bool enable) {
    const auto dir = default_data_dir();
    auto settings = load_settings(dir);
    auto live = connect_live_client();
    if (!live) return std::unexpected(live.error());
    if (auto p = live->first.patch_tun(enable, settings.tun_stack); !p) {
        return std::unexpected(p.error());
    }
    settings.tun_enabled = enable;
    (void)save_settings(dir, settings);
    live->second.tun_enabled = enable;
    (void)save_runtime_state(dir, live->second);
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
    const auto settings = load_settings(dir);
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
    const auto settings = load_settings(dir);
    ProfileStore store(dir);
    auto list = store.list();
    if (!list) return std::unexpected(list.error());

    V items = V::array();
    for (const auto& p : *list) {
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
    const auto settings = load_settings(dir);
    ProfileStore store(dir);
    auto list = store.list();
    if (!list) return std::unexpected(list.error());

    std::vector<std::string> targets;
    if (id_opt) {
        targets.emplace_back(*id_opt);
    } else {
        for (const auto& p : *list) {
            if (p.url) targets.push_back(p.id);
        }
    }

    V updated = V::array();
    V errors = V::array();
    for (const auto& id : targets) {
        auto res = update_remote_profile(store, id, std::nullopt, settings);
        if (res) updated.push_back(res->name);
        else errors.push_back(std::format("{}: {}", id, res.error()));
    }
    (void)reload_active_if_running();
    return V::object({
        {"updated", std::move(updated)},
        {"errors", std::move(errors)},
    });
}

std::expected<V, std::string> use_profile(std::string_view id) {
    const auto dir = default_data_dir();
    ProfileStore store(dir);
    auto list = store.list();
    if (!list) return std::unexpected(list.error());
    const bool found = std::any_of(list->begin(), list->end(), [&](const ProfileEntry& p) { return p.id == id; });
    if (!found) return std::unexpected(std::format("Profile not found: {}", id));

    auto settings = load_settings(dir);
    settings.active_profile_id = std::string(id);
    if (auto sv = save_settings(dir, settings); !sv) return std::unexpected(sv.error());
    (void)reload_active_if_running();
    return V::object({{"ok", true}, {"active_profile_id", std::string(id)}});
}

std::expected<V, std::string> list_rules() {
    const auto dir = default_data_dir();
    const auto settings = load_settings(dir);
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
    const auto dir = default_data_dir();
    auto settings = load_settings(dir);
    std::erase_if(settings.custom_rules, [&](const CustomRule& r) {
        return iequals(r.rule_type, rt) && iequals(r.payload, pay);
    });
    CustomRule rule{rt, pay, pol, true};
    std::string line = rule.to_clash_rule_line();
    settings.custom_rules.insert(settings.custom_rules.begin(), std::move(rule));
    if (auto sv = save_settings(dir, settings); !sv) return std::unexpected(sv.error());
    (void)reload_active_if_running();
    return V::object({{"ok", true}, {"rule", std::move(line)}});
}

std::expected<V, std::string> delete_rule(size_t idx) {
    const auto dir = default_data_dir();
    auto settings = load_settings(dir);
    if (idx >= settings.custom_rules.size()) {
        return std::unexpected(std::format("Rule index out of range: {}", idx));
    }
    std::string removed = settings.custom_rules[idx].to_clash_rule_line();
    settings.custom_rules.erase(settings.custom_rules.begin() + static_cast<ptrdiff_t>(idx));
    if (auto sv = save_settings(dir, settings); !sv) return std::unexpected(sv.error());
    (void)reload_active_if_running();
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

    const auto dir = default_data_dir();
    auto settings = load_settings(dir);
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
    if (auto sv = save_settings(dir, settings); !sv) return std::unexpected(sv.error());
    (void)reload_active_if_running();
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
    const auto dir = default_data_dir();
    auto settings = load_settings(dir);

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

    if (auto sv = save_settings(dir, settings); !sv) return std::unexpected(sv.error());
    (void)reload_active_if_running();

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
    const auto settings = load_settings(default_data_dir());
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
    const auto settings = load_settings(dir);
    const auto rt = load_runtime_state(dir);
    ProfileStore store(dir);
    const auto profiles = store.list().value_or(std::vector<ProfileEntry>{});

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
    const auto dir = default_data_dir();
    const auto settings = load_settings(dir);
    auto c1 = clear_stale_loopback_proxy(settings.mixed_port);
    if (!c1) return std::unexpected(c1.error());
    bool cleared = *c1;
    if (settings.mixed_port != 7897) {
        if (auto c2 = clear_stale_loopback_proxy(7897); c2 && *c2) {
            cleared = true;
        }
    }
    if (!connect_live_client()) {
        (void)clear_runtime_state(dir);
    }
    return V::object({{"ok", true}, {"cleared_stale_proxy", cleared}});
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
