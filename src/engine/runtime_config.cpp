#include "cclash/engine/runtime_config.hpp"

#include <algorithm>
#include <chrono>
#include <format>
#include <span>
#include <utility>

#include "cbase/os.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/engine/kernel_rpc_client.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::engine {

domain::TunScopeMode AndroidTunScope::mode_for(const domain::KernelSettings& settings) noexcept {
    if (settings.tun_scope_mode == domain::TunScopeMode::Whitelist &&
        std::ranges::contains(settings.tun_scope_entries, domain::TunScopeEntryKind::Cidr, &domain::TunScopeEntry::kind)) {
        return domain::TunScopeMode::Global;
    }
    return settings.tun_scope_mode;
}

AndroidTunScope android_tun_scope(const domain::KernelSettings& settings) {
    AndroidTunScope scope{AndroidTunScope::mode_for(settings), {}};
    if (scope.mode == domain::TunScopeMode::Global) return scope;
    for (const auto& entry : settings.tun_scope_entries) {
        if (entry.kind != domain::TunScopeEntryKind::Process) continue;
        if (!scope.packages.empty()) scope.packages += ',';
        scope.packages += entry.value;
    }
    return scope;
}

KernelConfigSummary KernelConfigSummary::from_settings(const domain::KernelSettings& settings) noexcept {
    return {
        .mode = settings.mode,
        .mixed_port = settings.mixed_port,
        .allow_lan = settings.allow_lan,
        .tun_enabled = settings.tun_enabled,
        .socks_port = settings.socks_port_enabled ? settings.socks_port : uint16_t{0},
        .http_port = settings.http_port_enabled ? settings.http_port : uint16_t{0},
        .log_level = settings.core_log_level,
        .tcp_concurrent = settings.tcp_concurrent,
        .find_process_mode = settings.find_process_mode,
        .tun_stack = settings.tun_stack,
        .tun_strict_route = settings.tun_strict_route,
        .tun_mtu = std::clamp<uint16_t>(settings.tun_mtu, 1280, 9000),
    };
}

bool KernelConfigSummary::matches_core(
    const domain::KernelSettings& settings, domain::TargetPlatform platform) const noexcept {
    auto expected = from_settings(settings);
    if (platform == domain::TargetPlatform::Android) {
        // VpnService owns the live interface outside the REST listener graph.
        expected.tun_enabled = tun_enabled;
        expected.tun_stack = tun_stack;
        expected.tun_strict_route = tun_strict_route;
        expected.tun_mtu = tun_mtu;
    }
    return *this == expected;
}

bool KernelConfigSummary::listeners_ready(std::chrono::milliseconds timeout) const {
    return std::ranges::all_of(ports(), [timeout](uint16_t port) {
        return !port || infra::wait_for_local_port(port, timeout);
    });
}

namespace {

template<typename Read>
std::expected<RuntimeBundle, std::string> collect(
    const domain::AppSettings& settings, std::span<const domain::ProfileEntry> profiles, Read read) {
    // VpnService filters applications only. Address exceptions are enforced by
    // Mihomo's rules, which Global mode bypasses entirely.
    if (domain::default_target_platform() == domain::TargetPlatform::Android &&
        settings.tun_scope_mode != domain::TunScopeMode::Global) {
        const auto includes = [&](domain::TunScopeEntryKind kind) {
            return std::ranges::contains(settings.tun_scope_entries, kind, &domain::TunScopeEntry::kind);
        };
        if (includes(domain::TunScopeEntryKind::Cidr)) {
            if (settings.mode == domain::ProxyMode::Global) {
                return std::unexpected(std::string(i18n::tr(
                    "全局代理会忽略 IP 网段范围，请切换到规则模式",
                    "Global mode ignores IP ranges. Switch to Rule mode.")));
            }
            if (settings.mode == domain::ProxyMode::Rule && settings.tun_scope_mode == domain::TunScopeMode::Whitelist &&
                settings.find_process_mode == domain::FindProcessMode::Off && includes(domain::TunScopeEntryKind::Process)) {
                return std::unexpected(std::string(i18n::tr(
                    "同时按应用和 IP 网段代理时，请开启进程匹配",
                    "Enable process matching to select both apps and IP ranges.")));
            }
        }
    }
    RuntimeBundle result;
    if (!settings.active_profile_id) result.primary_yaml = generate_minimal_fallback_yaml();
    for (std::size_t i = 0; i < profiles.size(); ++i) {
        const auto& profile = profiles[i];
        const bool primary = settings.active_profile_id == profile.id;
        if (!primary && (!settings.multi_sub_fusion_enabled ||
                         profile.fusion_role == domain::SubscriptionFusionRole::Excluded)) continue;
        auto yaml = read(i);
        if (!yaml) return std::unexpected(yaml.error());
        if (yaml->empty()) return std::unexpected(std::format("Empty profile: {}", profile.name));
        if (primary) {
            result.primary_yaml = std::move(*yaml);
            result.primary_health_unusable = settings.multi_sub_fusion_enabled && profile.health.is_unusable();
            if (!settings.multi_sub_fusion_enabled) break;
        } else {
            result.extra_sources.push_back({profile.id, profile.name, profile.fusion_role, std::move(*yaml),
                                            profile.health.is_unusable()});
        }
    }
    if (result.primary_yaml.empty()) return std::unexpected("Active profile not found");
    return result;
}

// A TUN toggle can also alter generated DNS and rules. Prove the rest of
// the synthesized configuration is unchanged instead of guessing from UI fields.
ControlUpdate classify(std::string_view previous, const KernelConfigSummary& before,
                       std::string_view yaml, const KernelConfigSummary& target) {
    const auto old_header = before.yaml_header();
    const auto new_header = target.yaml_header();
    if (previous.starts_with(old_header) && yaml.starts_with(new_header) &&
        previous.substr(old_header.size()) == yaml.substr(new_header.size())) {
        return ControlUpdate::KernelPatch;
    }
    return ControlUpdate::Kernel;
}

infra::json::Value config_patch(const KernelConfigSummary& from, const KernelConfigSummary& to) {
    using infra::json::Value;
    auto patch = Value::object();
    if (from.mode != to.mode) patch["mode"] = domain::to_api_str(to.mode);
    if (from.log_level != to.log_level) patch["log-level"] = domain::to_api_str(to.log_level);
    if (from.tcp_concurrent != to.tcp_concurrent) patch["tcp-concurrent"] = to.tcp_concurrent;
    if (from.find_process_mode != to.find_process_mode) {
        patch["find-process-mode"] = domain::to_api_str(to.find_process_mode);
    }
    if (from.mixed_port != to.mixed_port) patch["mixed-port"] = to.mixed_port;
    if (from.socks_port != to.socks_port) patch["socks-port"] = to.socks_port;
    if (from.http_port != to.http_port) patch["port"] = to.http_port;
    if (from.allow_lan != to.allow_lan) {
        patch["allow-lan"] = to.allow_lan;
        patch["bind-address"] = to.bind_address();
    }
    if (from.tun_enabled != to.tun_enabled || from.tun_stack != to.tun_stack ||
        from.tun_strict_route != to.tun_strict_route || from.tun_mtu != to.tun_mtu) {
        // Mihomo defaults enable to false whenever the tun object is present.
        patch["tun"] = Value::object({
            {"enable", to.tun_enabled}, {"stack", domain::to_api_str(to.tun_stack)},
            {"strict-route", to.tun_strict_route}, {"mtu", to.tun_mtu},
        });
    }
    return patch;
}

std::expected<void, std::string> check_listeners(const KernelConfigSummary& live) {
    if (!live.listeners_ready(std::chrono::seconds(3))) {
        return std::unexpected(std::string(i18n::tr("代理端口未就绪", "Proxy listeners are not ready")));
    }
    return {};
}

std::expected<void, std::string> apply_kernel_change(
    ControlUpdate change, const KernelRpcClient& client, const std::filesystem::path& path,
    const KernelConfigSummary& from, const KernelConfigSummary& to) {
    if (change == ControlUpdate::KernelPatch && from == to) return check_listeners(from);
    auto result = change == ControlUpdate::KernelPatch
        ? client.patch_configs(config_patch(from, to)) : client.reload_config(path);
    if (!result) return result;
    const auto live = client.get_configs_summary();
    if (!live) return std::unexpected(live.error());
    if (*live != to) {
        return std::unexpected(std::string(i18n::tr("内核未应用请求的配置", "The core did not apply the configuration")));
    }
    return check_listeners(*live);
}

} // namespace

std::filesystem::path runtime_config_path(const std::filesystem::path& data_dir, bool service_owned) {
    // Each concurrently running Mihomo process needs its own cache.db as well as its own YAML.
    return (service_owned ? data_dir / "service" : data_dir) / "runtime.yaml";
}

std::expected<RuntimeBundle, std::string> load_runtime_bundle(
    const std::filesystem::path& data_dir, const domain::AppSettings& settings) {
    const auto lock = ProfileStore::lock();
    const ProfileStore store(data_dir);
    const auto entries = store.list();
    if (!entries) return std::unexpected(entries.error());
    return collect(settings, *entries, [&](std::size_t i) {
        return cbase::read_text_file(store.profile_yaml_path((*entries)[i].file_name));
    });
}

std::expected<RuntimeBundle, std::string> make_runtime_bundle(const ProfileChange& change) {
    if (change.profiles.size() != change.yaml.size()) return std::unexpected("Incomplete profile change");
    return collect(change.settings, change.profiles, [&](std::size_t i) -> std::expected<std::string, std::string> {
        return change.yaml[i];
    });
}

std::expected<void, std::string> reload_runtime_config(
    const std::filesystem::path& path, std::string_view yaml, const domain::KernelSettings& next,
    const KernelRpcClient& client, const std::function<std::expected<void, std::string>()>& commit,
    const std::filesystem::path& control_dir) {
    using i18n::tr;
    const auto before = client.get_configs_summary();
    if (!before) return std::unexpected(before.error());
    const auto target = KernelConfigSummary::from_settings(next);
    for (auto port : target.ports()) {
        if (port && !std::ranges::contains(before->ports(), port) &&
            infra::wait_for_local_port(port, std::chrono::milliseconds(60))) {
            return std::unexpected(std::format("{} {}", tr("端口已被占用", "Port already in use"), port));
        }
    }

    // Keep this controller's own file. A previous process has a different secret.
    const auto previous = cbase::read_text_file(path);
    if (!previous) return std::unexpected(previous.error());
    if (*previous == yaml && *before == target) {
        if (auto checked = check_listeners(*before); !checked) return checked;
        return commit();
    }
    const auto change = classify(*previous, *before, yaml, target);
    if (!control_dir.empty()) {
        if (auto begun = begin_control_update(control_dir, change); !begun) return begun;
    }
    const auto reverted = [&](std::string error) {
        if (!control_dir.empty()) {
            if (auto cleared = clear_control_update(control_dir); !cleared) error += " · " + cleared.error();
        }
        return std::unexpected(std::move(error));
    };
    if (auto saved = cbase::write_text_file_atomic(path, yaml); !saved) return reverted(saved.error());
    auto applied = apply_kernel_change(change, client, path, *before, target);
    if (applied) applied = commit();
    if (applied) return {};

    auto restored = cbase::write_text_file_atomic(path, *previous);
    if (restored) restored = apply_kernel_change(change, client, path, target, *before);
    if (restored) return reverted(applied.error());
    return std::unexpected(std::format("{} · {} · {}", applied.error(),
        tr("无法确认原配置已恢复", "Could not confirm configuration recovery"), restored.error()));
}

std::expected<void, std::string> recover_runtime_config(
    const std::filesystem::path& path, std::string_view yaml, const domain::KernelSettings& settings,
    const KernelRpcClient& client, ControlUpdate operation) {
    const auto live = client.get_configs_summary();
    if (!live) return std::unexpected(live.error());
    const auto target = KernelConfigSummary::from_settings(settings);
    // A crash during rollback may have restored the file but left different
    // rules/providers running. Only a recorded PATCH is observable via GET.
    if (auto written = cbase::write_text_file_atomic(path, yaml); !written) return written;
    return apply_kernel_change(operation, client, path, *live, target);
}

} // namespace cclash::engine
