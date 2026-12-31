#include "cclash/engine/kernel_engine.hpp"

#include <algorithm>
#include <utility>

#include "cbase/os.hpp"
#include "cclash/domain/text.hpp"

namespace cclash::engine {

std::string_view KernelEngine::engine_name() const noexcept { return "Mihomo v1.19.36"; }

const std::optional<domain::KernelRunningInfo>& KernelEngine::running_info_locked() const noexcept {
#ifdef _WIN32
    if (!attached_info_) return supervisor_.running_info();
#endif
    return attached_info_;
}

std::optional<domain::KernelRunningInfo> KernelEngine::running_info() const {
    std::lock_guard lock(state_mu_);
    return running_info_locked();
}

std::expected<KernelRpcClient, std::string> KernelEngine::create_rpc_client() const {
    std::lock_guard lock(state_mu_);
    const auto& info = running_info_locked();
    if (!info || info->controller_addr.empty()) {
        return std::unexpected("Mihomo is not running");
    }
    return KernelRpcClient::create(info->controller_addr, info->secret);
}

bool KernelEngine::is_running() {
    std::lock_guard lock(state_mu_);
#ifdef _WIN32
    return attached_info_.has_value() || supervisor_.is_running();
#else
    return attached_info_.has_value();
#endif
}

#ifdef _WIN32
std::expected<domain::KernelRunningInfo, std::string> KernelEngine::start(const KernelStartRequest& req) {
    std::lock_guard lock(state_mu_);
    auto core_exe = req.core_exe;
    std::error_code ec;
    if (!core_exe || core_exe->empty() || !std::filesystem::is_regular_file(*core_exe, ec)) {
        auto core = discover_existing_core(req.data_dir, req.settings.core_path);
        if (!core) return std::unexpected("Cannot start Mihomo: check the configured path or install resources/core/mihomo.exe");
        core_exe = core->path;
    }

    attached_info_.reset();
    return supervisor_.start(*core_exe, req.data_dir, req.profile_yaml, req.settings,
                             req.extra_sources, req.primary_health_unusable);
}

std::expected<void, std::string> KernelEngine::stop() {
    std::lock_guard lock(state_mu_);
    supervisor_.stop();
    attached_info_.reset();
    return {};
}
#endif

std::expected<void, std::string> KernelEngine::reload(const std::filesystem::path& runtime_yaml_path) {
    auto api = create_rpc_client();
    return api ? api->reload_config(runtime_yaml_path) : std::unexpected(api.error());
}

std::expected<KernelConfigSummary, std::string> KernelEngine::current_config() const {
    auto api = create_rpc_client();
    if (!api) return std::unexpected(api.error());
    return api->get_configs_summary();
}

std::expected<void, std::string> KernelEngine::set_mode(domain::ProxyMode mode) {
    auto api = create_rpc_client();
    return api ? api->patch_mode(mode) : std::unexpected(api.error());
}

std::expected<void, std::string> KernelEngine::set_tun(bool enabled, domain::TunStack stack) {
    auto api = create_rpc_client();
    return api ? api->apply_tun(enabled, stack) : std::unexpected(api.error());
}

std::expected<void, std::string> KernelEngine::select_proxy(std::string_view group, std::string_view node) {
    auto api = create_rpc_client();
    return api ? api->select_proxy(group, node) : std::unexpected(api.error());
}

std::expected<void, std::string> KernelEngine::clear_fixed_proxy(std::string_view group) {
    auto api = create_rpc_client();
    return api ? api->clear_fixed_proxy(group) : std::unexpected(api.error());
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
    attached_info_ = std::move(info);
}

void KernelEngine::clear_running_info() {
    std::lock_guard lock(state_mu_);
    attached_info_.reset();
}

void KernelEngine::swap_running(KernelEngine& other) {
    std::scoped_lock lock(state_mu_, other.state_mu_);
#ifdef _WIN32
    std::swap(supervisor_, other.supervisor_);
#endif
    attached_info_.swap(other.attached_info_);
}

std::filesystem::path last_known_good_yaml_path(const std::filesystem::path& data_dir) {
    return data_dir / "last_known_good.yaml";
}

std::expected<void, std::string> save_last_known_good_yaml(
    const std::filesystem::path& data_dir, std::string_view runtime_yaml) {
    return cbase::write_text_file_atomic(last_known_good_yaml_path(data_dir), runtime_yaml);
}

std::optional<std::string> load_last_known_good_yaml(const std::filesystem::path& data_dir) {
    auto raw = cbase::read_text_file(last_known_good_yaml_path(data_dir));
    if (!raw || domain::trim_sv(*raw).empty()) return std::nullopt;
    return std::move(*raw);
}

} // namespace cclash::engine
