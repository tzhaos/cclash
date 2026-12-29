#include "cclash/engine/kernel_engine.hpp"

#include <algorithm>
#include <utility>

#include "cclash/engine/kernel_supervisor.hpp"

namespace cclash::engine {

KernelEngine::KernelEngine() : supervisor_(std::make_unique<KernelSupervisor>()) {}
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
    std::lock_guard lock(state_mu_);
    if (externally_attached_) return cached_running_info_.has_value();
    if (supervisor_ && supervisor_->is_running()) return true;
    cached_running_info_.reset();
    mixed_port_ = 0;
    return false;
}

std::uint16_t KernelEngine::active_mixed_port() const noexcept {
    std::lock_guard lock(state_mu_);
    return mixed_port_;
}

std::expected<void, std::string> KernelEngine::test_config(
    const std::filesystem::path& data_dir,
    const std::filesystem::path& yaml_path) {
    auto core = discover_existing_core(data_dir);
    if (!core) return std::unexpected("Cannot validate configuration: mihomo.exe was not found or is invalid");
    return KernelSupervisor::test_config(core->path, data_dir, yaml_path);
}

std::expected<domain::KernelRunningInfo, std::string> KernelEngine::start(const KernelStartRequest& req) {
    std::lock_guard lock(state_mu_);
    auto core_exe = req.core_exe;
    std::error_code ec;
    if (!core_exe || core_exe->empty() || !std::filesystem::is_regular_file(*core_exe, ec)) {
        auto core = discover_existing_core(req.data_dir, req.settings.core_path);
        if (!core) return std::unexpected("Cannot start Mihomo: check the configured path or install resources/core/mihomo.exe");
        core_exe = core->path;
    }

    auto started = supervisor_->start(*core_exe, req.data_dir, req.profile_yaml, req.settings,
                                      req.extra_sources, req.primary_health_unusable);
    externally_attached_ = false;
    if (!started) {
        cached_running_info_.reset();
        mixed_port_ = 0;
        return std::unexpected(started.error());
    }
    cached_running_info_ = *started;
    mixed_port_ = req.settings.mixed_port;
    return started;
}

std::expected<void, std::string> KernelEngine::reload(const std::filesystem::path& runtime_yaml_path) {
    auto api = create_rpc_client();
    return api ? api->reload_config(runtime_yaml_path) : std::unexpected(api.error());
}

void KernelEngine::stop() {
    std::lock_guard lock(state_mu_);
    if (supervisor_) supervisor_->stop();
    cached_running_info_.reset();
    externally_attached_ = false;
    mixed_port_ = 0;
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
    // Mihomo omits unsuccessful members from the delay map. Keep the starting
    // membership so they still receive a completion even if the group changes.
    std::vector<std::string> members;
    if (on_node_done) {
        auto snapshot = api->get_proxies();
        if (!snapshot) return std::unexpected(snapshot.error());
        auto it = std::ranges::find(snapshot->groups, group, &domain::ProxyGroup::name);
        if (it == snapshot->groups.end()) return std::unexpected("Proxy group not found");
        members = std::move(it->all);
    }
    auto res = api->test_group_delay(group, test_url, timeout_ms);
    if (res) {
        for (const auto& name : members) {
            auto it = res->find(name);
            on_node_done(name, it == res->end() ? std::nullopt : std::optional{it->second});
        }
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
