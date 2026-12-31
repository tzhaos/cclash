#include "session_impl.hpp"

#include <algorithm>
#include <array>
#include <charconv>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

namespace {

std::string strip_host_port_and_brackets(std::string_view raw) {
    std::string_view s = trim_sv(raw);
    if (s.empty()) return {};
    if (const auto scheme = s.find("://"); scheme != std::string_view::npos) {
        s.remove_prefix(scheme + 3u);
    }
    if (const auto path = s.find_first_of("/?#"); path != std::string_view::npos) {
        s = s.substr(0, path);
    }
    if (const auto at = s.rfind('@'); at != std::string_view::npos) {
        s.remove_prefix(at + 1u);
    }
    if (!s.empty() && s.front() == '[') {
        if (const auto rb = s.find(']'); rb != std::string_view::npos) {
            s = s.substr(1u, rb - 1u);
        }
    } else if (const auto first_colon = s.find(':');
               first_colon != std::string_view::npos && first_colon == s.rfind(':')) {
        const std::string_view port_part = s.substr(first_colon + 1u);
        const bool all_digits = !port_part.empty() &&
                                std::all_of(port_part.begin(), port_part.end(), [](char c) {
                                    return c >= '0' && c <= '9';
                                });
        if (all_digits) {
            s = s.substr(0, first_colon);
        }
    }
    while (!s.empty() && s.back() == '.') s.remove_suffix(1u);
    return trim_copy(s);
}

} // namespace

void SessionController::Impl::add_direct_rule(std::string type, std::string target) {
    if (target.empty() || target == "-") return;
    core_tasks.post([this, type = std::move(type), target = std::move(target)] {
        if (!apply_edit([&](KernelSettings& next) {
            std::erase_if(next.custom_rules, [&](const CustomRule& rule) {
                return iequals(rule.rule_type, type) && iequals(rule.payload, target);
            });
            next.custom_rules.insert(next.custom_rules.begin(), CustomRule{type, target, "DIRECT", true});
        })) return;
        bool enabled;
        {
            std::lock_guard lk(mu);
            enabled = settings.custom_rules_enabled;
        }
        if (!enabled) show_toast(std::string(tr("规则已保存，自定义规则未开启", "Rule saved. Custom rules are off")));
    });
}

void SessionController::Impl::bind_rules(WorkbenchCallbacks& cbs) {
    cbs.on_set_rules_tab = [this](RulesTab t) {
        {
            std::lock_guard lk(mu);
            vm.rules_tab = t;
        }
        schedule_ui_sync();
    };

    auto stage = [this](bool KernelSettings::*field) {
        return [this, field](bool enabled) {
            edit_config([field, enabled](KernelSettings& next) { next.*field = enabled; });
        };
    };
    cbs.on_toggle_custom_rules_stage = stage(&KernelSettings::custom_rules_enabled);
    cbs.on_toggle_builtin_rules_stage = stage(&KernelSettings::builtin_rules_enabled);
    cbs.on_toggle_subscription_rules_stage = stage(&KernelSettings::subscription_rules_enabled);

    cbs.on_set_builtin_category = [this](RulePackCategory cat) {
        {
            std::lock_guard lk(mu);
            vm.builtin_category = cat;
        }
        schedule_ui_sync();
    };

    cbs.on_set_builtin_view_mode = [this](BuiltinViewMode mode) {
        {
            std::lock_guard lk(mu);
            settings.builtin_view_mode = mode;
            vm.builtin_view_mode = mode;
            persist_settings_locked(false);
        }
        schedule_ui_sync();
    };

    cbs.on_set_builtin_detail_level = [this](BuiltinDetailLevel level) {
        {
            std::lock_guard lk(mu);
            settings.builtin_detail_level = level;
            vm.builtin_detail_level = level;
            persist_settings_locked(false);
        }
        schedule_ui_sync();
    };

    cbs.on_reset_builtin_rules = [this] {
        edit_config([](KernelSettings& next) { next.rule_packs = default_rule_pack_configs(); });
    };

    cbs.on_rules_search_changed = [this](std::string q) {
        {
            std::lock_guard lk(mu);
            vm.rules_search = std::move(q);
        }
        schedule_ui_sync();
    };

    cbs.on_set_rule_pack_mode = [this](std::string id, RulePackMode mode) {
        edit_config([id = std::move(id), mode](KernelSettings& next) {
            next.rule_packs = normalize_rule_pack_configs(next.rule_packs);
            for (auto& pack : next.rule_packs) if (pack.id == id) pack.mode = mode;
        });
    };
    cbs.on_set_rule_pack_policy = [this](std::string id, std::string policy) {
        edit_config([id = std::move(id), policy = std::move(policy)](KernelSettings& next) {
            next.rule_packs = normalize_rule_pack_configs(next.rule_packs);
            for (auto& pack : next.rule_packs) if (pack.id == id) pack.policy_override = policy;
        });
    };

    // The view uses row offsets. Bind the observed rule as well so that a queued
    // edit cannot delete or overwrite the row that moved into the same offset.
    auto edit_row = [this](std::string_view id, auto edit) {
        std::size_t index = 0;
        const auto [end, error] = std::from_chars(id.data(), id.data() + id.size(), index);
        if (error != std::errc{} || end != id.data() + id.size()) return;
        CustomRule observed;
        {
            std::lock_guard lk(mu);
            if (index >= settings.custom_rules.size()) return;
            observed = settings.custom_rules[index];
        }
        edit_config([index, observed = std::move(observed), edit = std::move(edit)](KernelSettings& next) {
            auto& rules = next.custom_rules;
            if (index < rules.size() && rules[index] == observed) edit(rules, index);
        });
    };
    cbs.on_save_custom_rule = [this, edit_row](UiCustomRuleRow row) {
        if (trim_sv(row.payload).empty()) return;
        CustomRule rule{std::move(row.rule_type), std::move(row.payload), std::move(row.policy), row.enabled};
        if (row.id.empty()) {
            edit_config([rule = std::move(rule)](KernelSettings& next) {
                next.custom_rules.insert(next.custom_rules.begin(), rule);
            });
        } else {
            edit_row(row.id, [rule = std::move(rule)](auto& rules, std::size_t index) { rules[index] = rule; });
        }
    };
    cbs.on_toggle_custom_rule = [edit_row](std::string id, bool enabled) {
        edit_row(id, [enabled](auto& rules, std::size_t index) { rules[index].enabled = enabled; });
    };
    cbs.on_reorder_custom_rule = [edit_row](std::string id, int delta) {
        edit_row(id, [delta](auto& rules, std::size_t index) {
            const auto target = static_cast<std::ptrdiff_t>(index) + delta;
            if (target >= 0 && static_cast<std::size_t>(target) < rules.size()) {
                std::swap(rules[index], rules[static_cast<std::size_t>(target)]);
            }
        });
    };
    cbs.on_delete_custom_rule = [edit_row](std::string id) {
        edit_row(id, [](auto& rules, std::size_t index) {
            rules.erase(rules.begin() + static_cast<std::ptrdiff_t>(index));
        });
    };
}

void SessionController::Impl::close_connections_async(std::optional<std::string> id) {
    core_tasks.post([this, alive_tok = alive, id = std::move(id)] {
        if (!alive_tok->load()) return;
        const auto result = id ? kernel.close_connection(*id) : kernel.close_all_connections();
        if (!result) {
            show_toast(result.error(), true);
            return;
        }
        {
            std::lock_guard lk(mu);
            if (!id || vm.selected_connection_id == *id) vm.selected_connection_id.clear();
            const auto closed = [&](const auto& row) { return !id || row.id == *id; };
            std::erase_if(vm.connections, closed);
            if (last_connections_snap) std::erase_if(last_connections_snap->connections, closed);
            if (!id) vm.active_connections_count = 0;
            else if (!vm.connections_paused) vm.active_connections_count = static_cast<std::uint32_t>(vm.connections.size());
        }
        schedule_ui_sync();
    });
}

void SessionController::Impl::bind_connections(WorkbenchCallbacks& cbs) {
    cbs.on_connections_search_changed = [this](std::string q) {
        {
            std::lock_guard lk(mu);
            vm.connections_search = std::move(q);
        }
        schedule_ui_sync();
    };

    cbs.on_toggle_connections_paused = [this](bool paused) {
        {
            std::lock_guard lk(mu);
            vm.connections_paused = paused;
        }
        schedule_ui_sync();
    };

    cbs.on_close_all_connections = [this] { close_connections_async(std::nullopt); };

    cbs.on_select_connection = [this](std::string id) {
        {
            std::lock_guard lk(mu);
            vm.selected_connection_id = std::move(id);
        }
        schedule_ui_sync();
    };

    cbs.on_close_connection = [this](std::string id) {
        if (!id.empty()) close_connections_async(std::move(id));
    };

    cbs.on_direct_app_from_connection = [this](std::string proc) {
        add_direct_rule("PROCESS-NAME", trim_copy(proc));
    };

    cbs.on_direct_domain_from_connection = [this](std::string host) {
        const auto target = strip_host_port_and_brackets(host);
        std::array<std::uint8_t, 4> ipv4{};
        std::array<std::uint8_t, 16> ipv6{};
        if (parse_ipv4(target, ipv4)) add_direct_rule("IP-CIDR", target + "/32");
        else if (parse_ipv6(target, ipv6)) add_direct_rule("IP-CIDR6", target + "/128");
        else add_direct_rule("DOMAIN", target);
    };

    cbs.on_start_lan_qr_transfer = [this]() {
        start_lan_qr_transfer_async();
    };

    cbs.on_import_lan_qr_zip_bytes = [this](std::vector<std::uint8_t> zip_bytes) {
        import_lan_qr_zip_bytes_async(std::move(zip_bytes));
    };

    cbs.on_quick_add_rule = [this](std::string rtype, std::string payload, std::string policy) {
        if (rtype == "DOMAIN-SUFFIX") payload = extract_root_domain(payload);
        {
            std::lock_guard lk(mu);
            if (policy == "PROXY" && !vm.selected_group.empty()) policy = vm.selected_group;
        }
        edit_config([rule = CustomRule{std::move(rtype), std::move(payload), std::move(policy), true}]
                    (KernelSettings& next) {
            next.custom_rules.insert(next.custom_rules.begin(), rule);
        });
    };
}

} // namespace cclash::app
