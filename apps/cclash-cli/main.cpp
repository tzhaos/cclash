#include <CLI/CLI.hpp>

#include <format>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/os.hpp"

namespace {

using V = cclash::infra::json::Value;

void print_human(std::string_view cmd, const V& val) {
    if (cmd == "status") {
        std::cout << std::format(
            "running={} version={} mode={} proxy={} tun={} port={} node={}\n",
            val.at_or_null("running").as_bool() ? "true" : "false",
            val.at_or_null("version").as_string("-"),
            val.at_or_null("mode").as_string("-"),
            val.at_or_null("system_proxy").as_bool() ? "true" : "false",
            val.at_or_null("tun_enabled").as_bool() ? "true" : "false",
            val.at_or_null("mixed_port").as_u64(7897),
            val.at_or_null("current_node").as_string("-"));
        return;
    }
    if (cmd == "groups") {
        if (const auto* arr = val.at_or_null("groups").try_array()) {
            for (const auto& g : *arr) {
                const std::string delay = g.at_or_null("delay_ms").is_number()
                                              ? std::format("{} ms", g.at_or_null("delay_ms").as_u64())
                                              : "-";
                std::cout << std::left << std::setw(20) << g.at_or_null("name").as_string()
                          << " -> " << std::setw(30) << g.at_or_null("now").as_string("-")
                          << " " << delay << "\n";
            }
        }
        return;
    }
    if (cmd == "nodes") {
        if (const auto* arr = val.at_or_null("nodes").try_array()) {
            for (const auto& n : *arr) {
                const char mark = n.at_or_null("active").as_bool() ? '*' : ' ';
                const std::string delay = n.at_or_null("delay_ms").is_number()
                                              ? std::format("{} ms", n.at_or_null("delay_ms").as_u64())
                                              : "-";
                std::cout << mark << " " << std::left << std::setw(36) << n.at_or_null("name").as_string()
                          << " " << std::setw(10) << n.at_or_null("type").as_string()
                          << " " << delay << "\n";
            }
        }
        return;
    }
    if (cmd == "diagnose") {
        std::cout << std::format(
            "[{} / {}] {} ({} ms)\n",
            val.at_or_null("category").as_string("unknown"),
            val.at_or_null("confidence").as_string("unknown"),
            val.at_or_null("summary_key").as_string(),
            val.at_or_null("elapsed_ms").as_u64(0));
        const std::string detail = val.at_or_null("summary_detail").as_string();
        if (!detail.empty()) std::cout << "  " << detail << "\n";
        if (const auto* checks = val.at_or_null("checks").try_array()) {
            for (const auto& c : *checks) {
                const std::string ms = c.at_or_null("latency_ms").is_number()
                                           ? std::format(" ({} ms)", c.at_or_null("latency_ms").as_u64())
                                           : "";
                std::cout << "  [" << std::left << std::setw(7) << c.at_or_null("status").as_string("?") << "] "
                          << c.at_or_null("title_key").as_string() << ": "
                          << c.at_or_null("detail").as_string() << ms << "\n";
            }
        }
        if (const auto* hyps = val.at_or_null("hypotheses").try_array(); hyps && !hyps->empty()) {
            std::cout << "Possible causes:\n";
            for (const auto& h : *hyps) std::cout << "  * " << h.as_string() << "\n";
        }
        if (const auto* sugs = val.at_or_null("suggestions").try_array(); sugs && !sugs->empty()) {
            std::cout << "Suggestions:\n";
            for (const auto& s : *sugs) std::cout << "  * " << s.as_string() << "\n";
        }
        return;
    }
    std::cout << val.dump(2) << "\n";
}

int emit_result(std::string_view cmd, bool json_mode, const std::expected<V, std::string>& res) {
    if (res) {
        if (json_mode) {
            std::cout << res->dump(2) << "\n";
        } else {
            print_human(cmd, *res);
        }
        return 0;
    }
    if (json_mode) {
        std::cerr << V::object({{"error", res.error()}}).dump() << "\n";
    } else {
        std::cerr << "error: " << res.error() << "\n";
    }
    return 1;
}

} // namespace

int main(int argc, char** argv) {
    CLI::App app{std::format("cclash-cli {} — CLI & MCP server for cclash", cclash::engine::kAppVersion), "cclash-cli"};
    app.set_help_all_flag();

    bool json_mode = false;
    app.add_flag("--json", json_mode, "Emit machine-readable JSON output");

    int exit_code = 0;
    bool handled = false;

    auto add_cmd = [&](const std::string& name, const std::string& desc) -> CLI::App* {
        CLI::App* sub = app.add_subcommand(name, desc);
        sub->fallthrough(true);
        return sub;
    };

    // status
    auto* cmd_status = add_cmd("status", "Show kernel, mode, proxy, TUN, port & active node");
    cmd_status->callback([&]() {
        handled = true;
        exit_code = emit_result("status", json_mode, cclash::engine::get_status());
    });

    // mode [rule|global|direct]
    std::string mode_arg;
    auto* cmd_mode = add_cmd("mode", "Get or switch routing mode (rule|global|direct)");
    cmd_mode->add_option("mode", mode_arg, "Routing mode: rule, global, or direct");
    cmd_mode->callback([&]() {
        handled = true;
        if (mode_arg.empty()) {
            auto st = cclash::engine::get_status();
            if (!st) {
                exit_code = emit_result("mode", json_mode, std::unexpected(st.error()));
            } else {
                exit_code = emit_result("mode", json_mode, V::object({{"mode", st->at_or_null("mode")}}));
            }
            return;
        }
        exit_code = emit_result("mode", json_mode, cclash::engine::set_mode(mode_arg));
    });

    // proxy [on|off|status]
    std::string proxy_sub = "status";
    auto* cmd_proxy = add_cmd("proxy", "Toggle Windows WinINet system proxy safely");
    cmd_proxy->add_option("action", proxy_sub, "on, off, or status");
    cmd_proxy->callback([&]() {
        handled = true;
        if (proxy_sub == "on" || proxy_sub == "enable" || proxy_sub == "true") {
            exit_code = emit_result("proxy", json_mode, cclash::engine::set_system_proxy(true));
        } else if (proxy_sub == "off" || proxy_sub == "disable" || proxy_sub == "false") {
            exit_code = emit_result("proxy", json_mode, cclash::engine::set_system_proxy(false));
        } else if (proxy_sub == "status") {
            auto st = cclash::engine::get_status();
            if (!st) {
                exit_code = emit_result("proxy", json_mode, std::unexpected(st.error()));
            } else {
                exit_code = emit_result("proxy", json_mode, V::object({
                    {"system_proxy", st->at_or_null("system_proxy")},
                    {"mixed_port", st->at_or_null("mixed_port")},
                }));
            }
        } else {
            exit_code = emit_result("proxy", json_mode, std::unexpected(
                std::format("Usage: cclash-cli proxy <on|off|status> (got '{}')", proxy_sub)));
        }
    });

    // tun [on|off|status]
    std::string tun_sub = "status";
    auto* cmd_tun = add_cmd("tun", "Toggle TUN virtual NIC mode");
    cmd_tun->add_option("action", tun_sub, "on, off, or status");
    cmd_tun->callback([&]() {
        handled = true;
        if (tun_sub == "on" || tun_sub == "enable" || tun_sub == "true") {
            exit_code = emit_result("tun", json_mode, cclash::engine::set_tun(true));
        } else if (tun_sub == "off" || tun_sub == "disable" || tun_sub == "false") {
            exit_code = emit_result("tun", json_mode, cclash::engine::set_tun(false));
        } else if (tun_sub == "status") {
            auto st = cclash::engine::get_status();
            if (!st) {
                exit_code = emit_result("tun", json_mode, std::unexpected(st.error()));
            } else {
                exit_code = emit_result("tun", json_mode, V::object({{"tun_enabled", st->at_or_null("tun_enabled")}}));
            }
        } else {
            exit_code = emit_result("tun", json_mode, std::unexpected(
                std::format("Usage: cclash-cli tun <on|off|status> (got '{}')", tun_sub)));
        }
    });

    // groups
    auto* cmd_groups = add_cmd("groups", "List proxy policy groups");
    cmd_groups->callback([&]() {
        handled = true;
        exit_code = emit_result("groups", json_mode, cclash::engine::list_groups());
    });

    // nodes [group]
    std::string nodes_group;
    auto* cmd_nodes = add_cmd("nodes", "List nodes in a policy group");
    cmd_nodes->add_option("group", nodes_group, "Optional policy group name");
    cmd_nodes->callback([&]() {
        handled = true;
        const auto opt = nodes_group.empty() ? std::nullopt : std::optional<std::string_view>(nodes_group);
        exit_code = emit_result("nodes", json_mode, cclash::engine::list_nodes(opt));
    });

    // select <group> <node>
    std::string sel_group;
    std::string sel_node;
    auto* cmd_select = add_cmd("select", "Switch active node in a group");
    cmd_select->add_option("group", sel_group, "Policy group")->required();
    cmd_select->add_option("node", sel_node, "Target proxy node")->required();
    cmd_select->callback([&]() {
        handled = true;
        exit_code = emit_result("select", json_mode, cclash::engine::select_node(sel_group, sel_node));
    });

    // test <group-or-node>
    std::string test_target;
    auto* cmd_test = add_cmd("test", "Test latency for a group or node");
    cmd_test->add_option("target", test_target, "Policy group or proxy node name")->required();
    cmd_test->callback([&]() {
        handled = true;
        exit_code = emit_result("test", json_mode, cclash::engine::test_latency(test_target));
    });

    // profiles [list|update [id]|use <id>]
    std::vector<std::string> profile_args;
    auto* cmd_profiles = add_cmd("profiles", "Manage remote subscriptions & local YAML profiles");
    cmd_profiles->add_option("args", profile_args, "list | update [id] | use <id>");
    cmd_profiles->callback([&]() {
        handled = true;
        const std::string_view sub = profile_args.empty() ? std::string_view("list") : std::string_view(profile_args[0]);
        if (sub == "list") {
            exit_code = emit_result("profiles", json_mode, cclash::engine::list_profiles());
        } else if (sub == "update") {
            std::optional<std::string_view> id;
            if (profile_args.size() >= 2 && profile_args[1] != "all") id = profile_args[1];
            exit_code = emit_result("profiles", json_mode, cclash::engine::update_profiles(id));
        } else if (sub == "use") {
            if (profile_args.size() < 2) {
                exit_code = emit_result("profiles", json_mode, std::unexpected("Usage: cclash-cli profiles use <id>"));
            } else {
                exit_code = emit_result("profiles", json_mode, cclash::engine::use_profile(profile_args[1]));
            }
        } else {
            exit_code = emit_result("profiles", json_mode, std::unexpected(
                std::format("Unknown profiles subcommand: {}", sub)));
        }
    });

    // rules [list|add <type> <payload> <policy>|delete <index>]
    std::vector<std::string> rule_args;
    auto* cmd_rules = add_cmd("rules", "List, add, or delete priority routing rules");
    cmd_rules->add_option("args", rule_args, "list | add <type> <payload> <policy> | delete <index>");
    cmd_rules->callback([&]() {
        handled = true;
        const std::string_view sub = rule_args.empty() ? std::string_view("list") : std::string_view(rule_args[0]);
        if (sub == "list") {
            exit_code = emit_result("rules", json_mode, cclash::engine::list_rules());
        } else if (sub == "add") {
            if (rule_args.size() < 4) {
                exit_code = emit_result("rules", json_mode, std::unexpected("Usage: cclash-cli rules add <type> <payload> <policy>"));
            } else {
                exit_code = emit_result("rules", json_mode, cclash::engine::add_rule(rule_args[1], rule_args[2], rule_args[3]));
            }
        } else if (sub == "delete") {
            if (rule_args.size() < 2) {
                exit_code = emit_result("rules", json_mode, std::unexpected("Usage: cclash-cli rules delete <index>"));
            } else {
                try {
                    const size_t idx = std::stoull(rule_args[1]);
                    exit_code = emit_result("rules", json_mode, cclash::engine::delete_rule(idx));
                } catch (...) {
                    exit_code = emit_result("rules", json_mode, std::unexpected("Usage: cclash-cli rules delete <index>"));
                }
            }
        } else {
            exit_code = emit_result("rules", json_mode, std::unexpected(
                std::format("Unknown rules subcommand: {}", sub)));
        }
    });

    // rule-pack <id> <off|direct|proxy> [policy]
    std::string rp_id;
    std::string rp_mode;
    std::string rp_policy;
    auto* cmd_rule_pack = add_cmd("rule-pack", "Configure built-in rule pack mode & optional policy");
    cmd_rule_pack->add_option("id", rp_id, "Built-in rule pack id (28 atomic packs: lan_private, mesh_vpn, tencent, cn_collab, cn_finance, ms_cdn, microsoft, onedrive, apple, game_dl, steam, wegame, game_booster, scholar_cn, scholar_pub, scholar_global, github, containers, dev_tools, ai_cli, ai_cn, google, telegram, discord_social, cn_media, streaming, cn_netdisk, bt_pt)")->required();
    cmd_rule_pack->add_option("mode", rp_mode, "Mode (off|direct|proxy)")->required();
    cmd_rule_pack->add_option("policy", rp_policy, "Optional policy group override");
    cmd_rule_pack->callback([&]() {
        handled = true;
        const auto pol = rp_policy.empty() ? std::nullopt : std::optional<std::string_view>(rp_policy);
        exit_code = emit_result("rule-pack", json_mode, cclash::engine::set_rule_pack(rp_id, rp_mode, pol));
    });

    // tun-scope [global|whitelist|blacklist] [add|remove|clear] [entry]
    std::vector<std::string> ts_args;
    auto* cmd_tun_scope = add_cmd("tun-scope", "Configure TUN scope mode and process/CIDR entries");
    cmd_tun_scope->add_option("args", ts_args, "[global|whitelist|blacklist] [add|remove|clear] [entry]");
    cmd_tun_scope->callback([&]() {
        handled = true;
        if (ts_args.empty()) {
            exit_code = emit_result("tun-scope", json_mode, cclash::engine::set_tun_scope("", std::nullopt, std::nullopt));
            return;
        }
        const std::string a0 = cclash::domain::to_lower_ascii(ts_args[0]);
        if (a0 == "add" || a0 == "remove" || a0 == "clear") {
            const auto ent = (ts_args.size() >= 2) ? std::optional<std::string_view>(ts_args[1]) : std::nullopt;
            exit_code = emit_result("tun-scope", json_mode, cclash::engine::set_tun_scope("", ts_args[0], ent));
            return;
        }
        const auto act = (ts_args.size() >= 2) ? std::optional<std::string_view>(ts_args[1]) : std::nullopt;
        const auto ent = (ts_args.size() >= 3) ? std::optional<std::string_view>(ts_args[2]) : std::nullopt;
        exit_code = emit_result("tun-scope", json_mode, cclash::engine::set_tun_scope(ts_args[0], act, ent));
    });

    // connections [close-all]
    std::string conn_arg;
    auto* cmd_conns = add_cmd("connections", "List or close active connections");
    cmd_conns->add_option("action", conn_arg, "Optional 'close-all'");
    cmd_conns->callback([&]() {
        handled = true;
        if (conn_arg == "close-all") {
            exit_code = emit_result("connections", json_mode, cclash::engine::close_all_connections());
        } else {
            exit_code = emit_result("connections", json_mode, cclash::engine::list_connections());
        }
    });

    // env [powershell|bash|cmd]
    std::string env_shell = "powershell";
    auto* cmd_env = add_cmd("env", "Print proxy export command");
    cmd_env->add_option("shell", env_shell, "powershell, bash, or cmd");
    cmd_env->callback([&]() {
        handled = true;
        const uint16_t port = cclash::engine::load_settings(cclash::infra::default_data_dir()).mixed_port;
        const std::string sh_lc = cclash::domain::to_lower_ascii(env_shell);
        std::string cmd;
        if (sh_lc == "bash" || sh_lc == "sh" || sh_lc == "zsh") {
            cmd = std::format(
                "export http_proxy=http://127.0.0.1:{} https_proxy=http://127.0.0.1:{} all_proxy=socks5://127.0.0.1:{}",
                port, port, port);
        } else if (sh_lc == "cmd") {
            cmd = std::format(
                "set http_proxy=http://127.0.0.1:{} & set https_proxy=http://127.0.0.1:{}",
                port, port);
        } else {
            cmd = std::format(
                "$env:http_proxy=\"http://127.0.0.1:{}\"; $env:https_proxy=\"http://127.0.0.1:{}\"; $env:all_proxy=\"socks5://127.0.0.1:{}\"",
                port, port, port);
        }
        if (json_mode) {
            std::cout << V::object({
                {"shell", env_shell},
                {"port", static_cast<uint64_t>(port)},
                {"command", cmd},
            }).dump(2) << "\n";
        } else {
            std::cout << cmd << "\n";
        }
        exit_code = 0;
    });

    // exit-ip / diagnose / repair-proxy / quit / mcp / help
    add_cmd("exit-ip", "Probe real outbound IP & geolocation")->callback([&]() {
        handled = true;
        exit_code = emit_result("exit-ip", json_mode, cclash::engine::probe_exit_ip_json());
    });
    add_cmd("diagnose", "Run layered network analysis")->callback([&]() {
        handled = true;
        exit_code = emit_result("diagnose", json_mode, cclash::engine::diagnose_network());
    });
    add_cmd("repair-proxy", "Clear any stale loopback Windows system proxy")->callback([&]() {
        handled = true;
        exit_code = emit_result("repair-proxy", json_mode, cclash::engine::repair_proxy());
    });
    add_cmd("quit", "Cleanly exit the running cclash GUI")->callback([&]() {
        handled = true;
        exit_code = emit_result("quit", json_mode, cclash::engine::quit_gui());
    });
    add_cmd("mcp", "Start MCP JSON-RPC 2.0 server over stdio")->callback([&]() {
        handled = true;
        if (auto r = cclash::engine::run_mcp_stdio_server(); !r) {
            std::cerr << r.error() << "\n";
            exit_code = 1;
        }
    });
    add_cmd("help", "Show usage help")->callback([&]() {
        handled = true;
        std::cout << app.help();
        exit_code = 0;
    });

    if (argc <= 1) {
        std::cout << app.help();
        return 0;
    }

    try {
        app.parse(argc, argv);
    } catch (const CLI::ParseError& e) {
        if (e.get_exit_code() == 0) {
            return app.exit(e);
        }
        if (json_mode) {
            std::cerr << V::object({{"error", e.what()}}).dump() << "\n";
        } else {
            return app.exit(e);
        }
        return 1;
    }

    if (!handled) {
        std::cout << app.help();
    }
    return exit_code;
}
