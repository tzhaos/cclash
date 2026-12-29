#include "cclash/engine/kernel_engine.hpp"

#include <format>
#include <utility>

#include "cbase/os.hpp"
#include "cclash/engine/kernel_supervisor.hpp"

namespace cclash::engine {

KernelEngine::KernelEngine() = default;
KernelEngine::~KernelEngine() = default;

std::string_view KernelEngine::engine_name() const noexcept { return "Mihomo v1.19.36"; }

const std::optional<domain::KernelRunningInfo>& KernelEngine::running_info() const noexcept {
    return cached_running_info_;
}

std::expected<KernelRpcClient, std::string> KernelEngine::create_rpc_client() const {
    std::string addr;
    std::string secret;
    {
        std::lock_guard lock(state_mu_);
        if (!cached_running_info_ || cached_running_info_->controller_addr.empty()) {
            return std::unexpected(std::string("Mihomo is not running"));
        }
        addr = cached_running_info_->controller_addr;
        secret = cached_running_info_->secret;
    }
    return KernelRpcClient::create(addr, std::move(secret));
}

bool KernelEngine::is_running() {
    const auto hooks = get_android_vpn_kernel_hooks();
    std::lock_guard lock(state_mu_);
    if (externally_attached_) return cached_running_info_.has_value();
    if (hooks.is_running) {
        const bool alive = hooks.is_running();
        if (!alive) cached_running_info_.reset();
        return alive;
    }
    return cached_running_info_.has_value();
}

std::expected<void, std::string> KernelEngine::test_config(
    const std::filesystem::path& data_dir,
    const std::filesystem::path& yaml_path) {
    const auto hooks = get_android_vpn_kernel_hooks();
    if (hooks.test_config) return hooks.test_config(data_dir, yaml_path);
    auto text = cbase::read_text_file(yaml_path);
    if (!text) return std::unexpected(text.error());
    return validate_clash_yaml(*text);
}

std::expected<domain::KernelRunningInfo, std::string> KernelEngine::start(const KernelStartRequest& request) {
    const auto hooks = get_android_vpn_kernel_hooks();
    if (!hooks.start_vpn) return std::unexpected("AndroidVpnKernelHooks::start_vpn is not registered");
    auto ctrl_port = allocate_free_loopback_port();
    if (!ctrl_port) return std::unexpected(ctrl_port.error());
    const std::string ctrl_addr = std::format("127.0.0.1:{}", *ctrl_port);
    const std::string secret = generate_controller_secret();
    const std::string runtime_yaml = synthesize_runtime_yaml(
        request.profile_yaml, request.settings, ctrl_addr, secret,
        request.extra_sources, request.primary_health_unusable, domain::TargetPlatform::Android);
    const auto runtime_path = request.data_dir / "runtime.yaml";
    if (auto wr = cbase::write_text_file_atomic(runtime_path, runtime_yaml); !wr) return std::unexpected(wr.error());
    auto started = hooks.start_vpn(request.data_dir, runtime_path, ctrl_addr, secret, request.settings);
    if (!started) return std::unexpected(started.error());
    (void)save_last_known_good_yaml(request.data_dir, runtime_yaml);
    {
        std::lock_guard lock(state_mu_);
        cached_running_info_ = *started;
        externally_attached_ = false;
    }
    return *started;
}

std::expected<void, std::string> KernelEngine::reload(const std::filesystem::path& runtime_yaml_path) {
    if (const auto hooks = get_android_vpn_kernel_hooks(); hooks.reload_vpn) {
        return hooks.reload_vpn(runtime_yaml_path);
    }
    auto api = create_rpc_client();
    return api ? api->reload_config(runtime_yaml_path) : std::unexpected(api.error());
}

void KernelEngine::stop() {
    {
        std::lock_guard lock(state_mu_);
        externally_attached_ = false;
        cached_running_info_.reset();
    }
    if (const auto hooks = get_android_vpn_kernel_hooks(); hooks.stop_vpn) hooks.stop_vpn();
}

std::expected<void, std::string> KernelEngine::set_mode(domain::ProxyMode mode) {
    auto api = create_rpc_client();
    return api ? api->patch_mode(mode) : std::unexpected(api.error());
}

std::expected<void, std::string> KernelEngine::set_tun(bool enabled, domain::TunStack stack) {
    auto api = create_rpc_client();
    return api ? api->patch_tun(enabled, stack) : std::unexpected(api.error());
}

std::expected<void, std::string> KernelEngine::select_proxy(std::string_view group, std::string_view node) {
    auto api = create_rpc_client();
    return api ? api->select_proxy(group, node) : std::unexpected(api.error());
}

std::expected<void, std::string> KernelEngine::clear_fixed_proxy(std::string_view group) {
    auto api = create_rpc_client();
    return api ? api->clear_fixed_proxy(group) : std::unexpected(api.error());
}

bool KernelEngine::promote_auto_selection(std::string_view, std::string_view) {
    return false;
}

std::expected<uint32_t, std::string> KernelEngine::test_node_delay(
    std::string_view node, std::string_view test_url, uint32_t timeout_ms) {
    auto api = create_rpc_client();
    return api ? api->test_node_delay(node, test_url, timeout_ms) : std::unexpected(api.error());
}

std::expected<ankerl::unordered_dense::map<std::string, uint32_t>, std::string>
KernelEngine::test_group_delay(
    std::string_view group,
    std::string_view test_url,
    uint32_t timeout_ms,
    DelayProgressCallback on_node_done) {
    auto api = create_rpc_client();
    if (!api) return std::unexpected(api.error());
    auto res = api->test_group_delay(group, test_url, timeout_ms);
    if (res && on_node_done) {
        for (const auto& [name, ms] : *res) on_node_done(name, ms);
    }
    return res;
}

std::expected<domain::ProxiesSnapshot, std::string> KernelEngine::query_proxies() {
    auto api = create_rpc_client();
    return api ? api->get_proxies() : std::unexpected(api.error());
}

std::expected<std::vector<domain::RuleItem>, std::string> KernelEngine::query_rules() {
    auto api = create_rpc_client();
    return api ? api->get_rules() : std::unexpected(api.error());
}

std::expected<domain::ConnectionsSnapshot, std::string> KernelEngine::query_connections() {
    auto api = create_rpc_client();
    return api ? api->get_connections() : std::unexpected(api.error());
}

std::expected<void, std::string> KernelEngine::close_connection(std::string_view id) {
    auto api = create_rpc_client();
    return api ? api->close_connection(id) : std::unexpected(api.error());
}

std::expected<void, std::string> KernelEngine::close_all_connections() {
    auto api = create_rpc_client();
    return api ? api->close_all_connections() : std::unexpected(api.error());
}

void KernelEngine::attach_running_info(domain::KernelRunningInfo info) {
    std::lock_guard lock(state_mu_);
    cached_running_info_ = std::move(info);
    externally_attached_ = true;
}

void KernelEngine::clear_running_info() {
    std::lock_guard lock(state_mu_);
    cached_running_info_.reset();
    externally_attached_ = false;
}

} // namespace cclash::engine
