#include "session_runtime.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <format>
#include <mutex>
#include <utility>

#include "cbase/os.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::app {

using domain::AppSettings;
using engine::KernelConfigSummary;
using engine::KernelRpcClient;
using engine::RuntimeBundle;
using i18n::tr;

namespace {

// PATCH only the listeners. A full reload here would rebuild providers and
// routes while neither process is listening on the user's fixed ports.
std::expected<void, std::string> bind_listeners(
    const KernelRpcClient& client, const KernelConfigSummary& config) {
    auto result = client.patch_configs(infra::json::Value::object({
        {"mixed-port", config.mixed_port}, {"socks-port", config.socks_port}, {"port", config.http_port},
        {"allow-lan", config.allow_lan}, {"bind-address", config.bind_address()},
    }));
    if (!result) return result;
    const auto observed = client.get_configs_summary();
    if (!observed) return std::unexpected(observed.error());
    if (*observed != config || !observed->listeners_ready(std::chrono::seconds(1))) {
        return std::unexpected(std::string(tr("内核未能绑定代理端口", "The core could not bind the proxy ports")));
    }
    return {};
}

std::expected<void, std::string> release_listeners(const KernelRpcClient& client) {
    return client.patch_configs(infra::json::Value::object({
        {"mixed-port", 0}, {"socks-port", 0}, {"port", 0}}));
}

bool overlap(const KernelConfigSummary& original, const KernelConfigSummary& next) {
    return std::ranges::any_of(next.ports(), [&](auto port) {
        return port && std::ranges::contains(original.ports(), port);
    });
}

// Restore the old listener and its proxy as a single responsibility. A failed
// port handoff must not leave WinINet pointing at the candidate we just stopped.
std::expected<void, std::string> restore_listeners(
    PlatformHost& host, const KernelRpcClient& original, const KernelConfigSummary& config,
    std::uint16_t proxy_port, std::string_view bypass) {
    auto restored = bind_listeners(original, config);
    if (!host.is_system_proxy_active(proxy_port)) return restored;
    // A secondary listener can fail independently of the mixed proxy.
    bool mixed_ready = restored.has_value();
    if (!mixed_ready) {
        const auto live = original.get_configs_summary();
        mixed_ready = live && live->mixed_port == config.mixed_port &&
                      host.wait_for_local_port(config.mixed_port, std::chrono::seconds(1));
    }
    if (mixed_ready && proxy_port != config.mixed_port) {
        auto moved = host.reassert_system_proxy(proxy_port, config.mixed_port, bypass);
        if (!moved) {
            restored = std::unexpected(moved.error());
            mixed_ready = false;
        }
    }
    if (!mixed_ready) {
        if (auto released = host.disable_system_proxy(proxy_port); !released) {
            restored.error() += " · " + released.error();
        }
    }
    return restored;
}

std::expected<KernelRpcClient, std::string> controller(const engine::KernelEngine& kernel) {
    const auto info = kernel.running_info();
    if (!info) return std::unexpected(std::string(tr("内核未运行", "The core is not running")));
    return KernelRpcClient::create(info->controller_addr, info->secret);
}

std::string draining_message() {
    return std::string(tr("原内核仍有连接，暂不能切回普通模式",
                          "The original core still has connections. Cannot switch back yet."));
}

std::string busy_service_message() {
    return std::string(tr("服务仍有连接，暂不能卸载",
                          "The service still has connections. Cannot uninstall yet."));
}

// A UDP association belongs to its original listener. The elevated service
// also cannot outlive its own uninstall to finish existing transfers.
std::expected<void, std::string> check_handover(const KernelRpcClient& source, bool removing_service) {
    const auto live = source.get_connections(1500u);
    if (!live) return std::unexpected(live.error());
    if (removing_service && !live->connections.empty()) return std::unexpected(busy_service_message());
    if (std::ranges::any_of(live->connections, [](const auto& connection) {
            return domain::iequals(connection.network, "udp");
        })) {
        return std::unexpected(std::string(tr("有 UDP 连接正在使用代理，已保留原内核",
                                              "Active UDP sessions are using the proxy. Kept the current core.")));
    }
    return {};
}

} // namespace

bool SessionRuntime::exited() {
    if (!service_) return !kernel.is_running();
    const auto info = kernel.running_info();
    return !info || host_.service_core_exited(info->pid);
}

void SessionRuntime::detach() {
    kernel.clear_running_info();
    service_ = false;
}

std::expected<void, std::string> SessionRuntime::launch(
    const std::filesystem::path& dir, const std::optional<std::filesystem::path>& exe,
    const AppSettings& next, const RuntimeBundle& bundle, bool force_reconnect) {
    if (isolated_ && host_.supports_tun_service() && next.tun_enabled) {
        return std::unexpected("TUN is disabled in isolated mode");
    }
    if (host_.supports_tun_service() && !isolated_ && !host_.is_elevated() &&
        (next.tun_enabled || (!next.core_path && host_.is_tun_service_running() && host_.probe_tun_service_ipc() &&
                              engine::validate_service_profile(bundle.primary_yaml, next.yaml_override)))) {
        return launch_service(dir, exe, next, bundle);
    }

    if (draining_local_) return std::unexpected(draining_message());
    auto started = kernel.start({dir, bundle.primary_yaml, next, bundle.extra_sources,
                                 bundle.primary_health_unusable, exe, force_reconnect});
    if (!started) return std::unexpected(started.error());
    service_ = false;
    return {};
}

std::expected<void, std::string> SessionRuntime::launch_service(
    const std::filesystem::path& dir, const std::optional<std::filesystem::path>& exe,
    const AppSettings& next, const RuntimeBundle& bundle) {
    auto started = host_.start_core_via_tun_service(
        exe.value_or(std::filesystem::path{}), dir, bundle.primary_yaml, next,
        bundle.extra_sources, bundle.primary_health_unusable);
    if (!started) return std::unexpected(started.error());
    kernel.attach_running_info(std::move(*started));
    service_ = true;
    return {};
}

void SessionRuntime::swap_running(SessionRuntime& other) {
    kernel.swap_running(other.kernel);
    std::swap(service_, other.service_);
}

std::expected<std::unique_ptr<SessionRuntime>, std::string> SessionRuntime::transfer(
    const std::filesystem::path& dir, const std::optional<std::filesystem::path>& exe,
    const AppSettings& before, const AppSettings& next, const RuntimeBundle& bundle) {
    if (isolated_) return std::unexpected("Service handover is disabled in isolated mode");
    if (draining_local_) return std::unexpected(draining_message());
    auto source = controller(kernel);
    if (!source) return std::unexpected(source.error());
    const auto current = source->get_configs_summary();
    if (!current) return std::unexpected(current.error());
    if (*current != KernelConfigSummary::from_settings(before)) {
        return std::unexpected(std::string(tr("内核运行配置已变更", "The running configuration changed")));
    }
    const auto target = KernelConfigSummary::from_settings(next);
    for (const auto port : target.ports()) {
        if (port && !std::ranges::contains(current->ports(), port) &&
            host_.wait_for_local_port(port, std::chrono::milliseconds(60))) {
            return std::unexpected(std::format("{} {}", tr("端口已被占用", "Port already in use"), port));
        }
    }
    auto port = engine::allocate_free_loopback_port();
    if (!port) return std::unexpected(port.error());
    auto staging = next;
    staging.mixed_port = *port;
    staging.tun_enabled = false;
    staging.allow_lan = false;
    staging.socks_port_enabled = staging.http_port_enabled = false;
    auto candidate = std::make_unique<SessionRuntime>(host_, false);
    if (service_) {
        auto started = candidate->kernel.start({dir, bundle.primary_yaml, staging, bundle.extra_sources,
                                                bundle.primary_health_unusable, exe});
        if (!started) return std::unexpected(started.error());
    } else {
        auto started = candidate->launch_service(dir, exe, staging, bundle);
        if (!started) return std::unexpected(started.error());
    }

    // Keep the original controller, YAML and WinINet snapshot until the new
    // process has both acknowledged its final ports and survived persistence.
    const auto info = candidate->kernel.running_info();
    enum class Phase { Preparing, Releasing, Binding };
    auto phase = Phase::Preparing;
    auto proxy_port = before.mixed_port;
    const auto abort = [&](std::string error)
        -> std::expected<std::unique_ptr<SessionRuntime>, std::string> {
        // During release the candidate only has its private listener. Restore
        // the source immediately instead of waiting for service IPC to stop it.
        const auto restore = [&] {
            auto restored = restore_listeners(host_, *source, *current, proxy_port, before.system_proxy_bypass);
            if (!restored) error += " · " + restored.error();
        };
        if (phase == Phase::Releasing) restore();
        if (auto stopped = candidate->stop(); !stopped) error += " · " + stopped.error();
        if (phase == Phase::Binding) restore();
        return std::unexpected(std::move(error));
    };
    if (!info) return abort("The replacement core exited");
    auto destination = KernelRpcClient::create(info->controller_addr, info->secret);
    if (!destination) return abort(destination.error());
    if (next.tun_enabled) {
        // Enabling TUN already changes system routes. A busy datagram
        // listener must veto that step, not just the later port handoff.
        if (auto allowed = check_handover(*source, false); !allowed) return abort(allowed.error());
        auto enabled = staging;
        enabled.tun_enabled = true;
        if (auto ready = candidate->reload(staging, enabled, bundle); !ready) return abort(ready.error());
    }
    const auto yaml = engine::synthesize_runtime_yaml(bundle.primary_yaml, next, info->controller_addr,
        info->secret, bundle.extra_sources, bundle.primary_health_unusable);
    if (auto saved = cbase::write_text_file_atomic(info->runtime_yaml_path, yaml); !saved) {
        return abort(saved.error());
    }
    const bool shared_ports = overlap(*current, target);
    const auto activate = [&]() -> std::expected<void, std::string> {
        if (auto bound = bind_listeners(*destination, target); !bound) return bound;
        if (proxy_port != next.mixed_port && host_.is_system_proxy_active(proxy_port)) {
            auto moved = host_.reassert_system_proxy(proxy_port, next.mixed_port, next.system_proxy_bypass);
            if (!moved) return moved;
            proxy_port = next.mixed_port;
        }
        return {};
    };

    if (auto allowed = check_handover(*source, service_); !allowed) return abort(allowed.error());
    if (!shared_ports) {
        if (auto active = activate(); !active) return abort(active.error());
    }
    phase = Phase::Releasing;
    if (auto freed = release_listeners(*source); !freed) return abort(freed.error());
#ifdef _WIN32
    if (service_) {
        // The accept queue is closed. Include clients that arrived while
        // /connections was being read as well as idle HTTP keep-alives.
        const auto original = kernel.running_info();
        if (!original) return abort("Service exited during handover");
        const auto clients = infra::has_proxy_clients(original->pid, current->ports());
        if (!clients) return abort(clients.error());
        if (*clients) return abort(busy_service_message());
    }
#endif
    if (shared_ports) {
        phase = Phase::Binding;
        if (auto active = activate(); !active) return abort(active.error());
    }
    swap_running(*candidate);
    return candidate;
}

std::expected<void, std::string> SessionRuntime::undo_transfer(
    std::unique_ptr<SessionRuntime> previous, const AppSettings& before, const AppSettings& next) {
    const auto source = controller(previous->kernel);
    const auto original = KernelConfigSummary::from_settings(before);
    const auto failed = [&](std::string error) -> std::expected<void, std::string> {
        // The promoted owner could not be released. Keep it managed and do
        // not let loss of its acknowledgement kill established local TCP.
        if (auto retired = retire(std::move(previous), before); !retired) error += " · " + retired.error();
        return std::unexpected(std::move(error));
    };
    if (!source) return failed(source.error());
    if (previous->exited()) return failed("The original core exited during handover");
    const bool shared_ports = overlap(original, KernelConfigSummary::from_settings(next));
    if (!shared_ports) {
        auto restored = restore_listeners(host_, *source, original, next.mixed_port, before.system_proxy_bypass);
        if (!restored) return failed(restored.error());
    }
    if (exited()) {
        detach();
    } else if (service_) {
        if (auto stopped = stop(); !stopped) return failed(stopped.error());
    } else {
        const auto destination = controller(kernel);
        if (!destination) return failed(destination.error());
        if (auto freed = release_listeners(*destination); !freed) return failed(freed.error());
    }
    swap_running(*previous);
    std::expected<void, std::string> restored;
    if (shared_ports) {
        restored = restore_listeners(host_, *source, original, next.mixed_port, before.system_proxy_bypass);
    }
    if (auto retired = retire(std::move(previous), next); !retired) return retired;
    return restored;
}

std::expected<void, std::string> SessionRuntime::retire(
    std::unique_ptr<SessionRuntime> previous, const AppSettings& before) {
    if (previous->service_) return previous->stop();
#ifdef _WIN32
    const auto info = previous->kernel.running_info();
    if (!info) return {};
    const auto ports = KernelConfigSummary::from_settings(before).ports();
    draining_local_ = true;
    drain_worker_ = std::jthread([this, old = std::move(previous), ports, pid = info->pid]
                                 (std::stop_token token) mutable {
        std::mutex mutex;
        std::condition_variable_any wake;
        std::unique_lock lock(mutex);
        const auto client = controller(old->kernel);
        while (!token.stop_requested() && old->kernel.is_running()) {
            // A missing observation does not prove the last connection closed.
            const auto active = infra::has_proxy_clients(pid, ports);
            if (active && !*active && client) {
                // An earlier port change may have left routed streams on
                // listeners outside this transfer's final port set.
                const auto live = client->get_connections(750u);
                if (live && live->connections.empty()) break;
            }
            wake.wait_for(lock, token, std::chrono::seconds(5), [] { return false; });
        }
        old.reset();
        draining_local_ = false;
    });
#endif
    return {};
}

std::expected<void, std::string> SessionRuntime::release(const AppSettings& current, bool restore_proxy) {
    const auto owned = restore_proxy ? infra::SystemProxyController::owned_port() : std::uint16_t{0};
    if (restore_proxy) {
        // An interrupted port change can leave our lease pointing at either listener.
        if (auto result = set_proxy(false, owned ? owned : current.mixed_port, current.system_proxy_bypass);
            !result) return result;
    }
    auto stopped = stop();
    if (!stopped && owned && !exited()) {
        if (auto resumed = set_proxy(true, owned, current.system_proxy_bypass); !resumed) {
            stopped.error() += " · " + resumed.error();
        }
    }
    return stopped;
}

std::expected<void, std::string> SessionRuntime::stop() {
    drain_worker_ = {};
    if (!service_) return kernel.stop();
    const auto info = kernel.running_info();
    if (info) {
        if (auto result = host_.stop_core_via_tun_service(info->pid); !result) return result;
    }
    detach();
    return {};
}

std::expected<void, std::string> SessionRuntime::set_proxy(
    bool enabled, std::uint16_t port, std::string_view bypass) {
    if (isolated_ || !host_.supports_system_proxy()) {
        return std::unexpected(std::string(tr("当前环境不能修改系统代理", "System proxy changes are unavailable")));
    }
    if (!enabled) return host_.disable_system_proxy(port);
    const auto config = kernel.current_config();
    if (!config) return std::unexpected(config.error());
    if (config->mixed_port != port || !host_.wait_for_local_port(port, std::chrono::seconds(3))) {
        return std::unexpected(std::string(tr("内核代理端口尚未就绪", "Core proxy port is not ready")));
    }
    return host_.enable_system_proxy(port, bypass);
}

std::expected<void, std::string> SessionRuntime::reload(
    const AppSettings& before, const AppSettings& next, const RuntimeBundle& bundle,
    const std::filesystem::path& control_dir) {
    if (service_) {
        auto valid = engine::validate_service_profile(bundle.primary_yaml, next.yaml_override);
        if (!valid) return valid;
    }
    const auto info = kernel.running_info();
    if (!info) return std::unexpected(std::string(tr("内核未运行", "The core is not running")));
    const auto yaml = engine::synthesize_runtime_yaml(
        bundle.primary_yaml, next, info->controller_addr, info->secret,
        bundle.extra_sources, bundle.primary_health_unusable, host_.target_platform());
    const auto& path = info->runtime_yaml_path;
    auto client = engine::KernelRpcClient::create(info->controller_addr, info->secret);
    if (!client) return std::unexpected(client.error());
    return engine::reload_runtime_config(path, yaml, next, *client, [&]() -> std::expected<void, std::string> {
        if (!isolated_ && before.mixed_port != next.mixed_port && host_.is_system_proxy_active(before.mixed_port)) {
            return host_.reassert_system_proxy(before.mixed_port, next.mixed_port, next.system_proxy_bypass);
        }
        return {};
    }, control_dir);
}

} // namespace cclash::app
