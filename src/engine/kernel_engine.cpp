#include "cclash/engine/kernel_engine.hpp"

#include <charconv>
#include <format>
#include <utility>

#include "cbase/os.hpp"
#include "cclash/engine/kernel_supervisor.hpp"

namespace cclash::engine {

namespace {

constexpr cproxy::ProxyMode to_cc_mode(domain::ProxyMode mode) noexcept {
    if (mode == domain::ProxyMode::Global) return cproxy::ProxyMode::Global;
    if (mode == domain::ProxyMode::Direct) return cproxy::ProxyMode::Direct;
    return cproxy::ProxyMode::Rule;
}

domain::ProxyGroupType to_domain_group_type(cproxy::GroupType type) {
    switch (type) {
        case cproxy::GroupType::Selector:    return {domain::ProxyGroupTypeKind::Selector, {}};
        case cproxy::GroupType::UrlTest:     return {domain::ProxyGroupTypeKind::UrlTest, {}};
        case cproxy::GroupType::Fallback:    return {domain::ProxyGroupTypeKind::Fallback, {}};
        case cproxy::GroupType::LoadBalance: return {domain::ProxyGroupTypeKind::LoadBalance, {}};
    }
    return {domain::ProxyGroupTypeKind::Other, "Other"};
}

const char* protocol_to_clash_str(cproxy::ProtocolKind k) noexcept {
    switch (k) {
        case cproxy::ProtocolKind::Direct:      return "Direct";
        case cproxy::ProtocolKind::Reject:      return "Reject";
        case cproxy::ProtocolKind::Socks5:      return "Socks5";
        case cproxy::ProtocolKind::Http:        return "Http";
        case cproxy::ProtocolKind::Shadowsocks: return "Shadowsocks";
        case cproxy::ProtocolKind::Trojan:      return "Trojan";
        case cproxy::ProtocolKind::Vmess:       return "Vmess";
        case cproxy::ProtocolKind::Vless:       return "Vless";
        case cproxy::ProtocolKind::Hysteria2:   return "Hysteria2";
        case cproxy::ProtocolKind::Tuic:        return "Tuic";
        case cproxy::ProtocolKind::WireGuard:   return "WireGuard";
        case cproxy::ProtocolKind::AnyTls:      return "AnyTLS";
        case cproxy::ProtocolKind::Unknown:     return "Unknown";
    }
    return "Unknown";
}

const char* rule_type_to_clash_str(cproxy::RuleType t) noexcept {
    static constexpr const char* kNames[] = {
        "DOMAIN", "DOMAIN-SUFFIX", "DOMAIN-KEYWORD", "IP-CIDR", "IP-CIDR6",
        "GEOIP", "GEOSITE", "SRC-IP-CIDR", "DST-PORT", "PROCESS-NAME", "MATCH",
        "IN-TYPE", "AND", "OR", "NOT",
    };
    const auto idx = static_cast<std::size_t>(t);
    return idx < std::size(kNames) ? kNames[idx] : "MATCH";
}

void load_geodata_with_fallback(cproxy::ProxyKernel& k, const std::filesystem::path& data_dir) {
    std::error_code ec;
    if (!data_dir.empty()) {
        ensure_bundled_geodata_seeded({}, data_dir);
        if (std::filesystem::is_regular_file(data_dir / "geoip.metadb", ec) ||
            std::filesystem::is_regular_file(data_dir / "geosite.dat", ec) ||
            std::filesystem::is_regular_file(data_dir / "country.mmdb", ec)) {
            if (k.load_geodata(data_dir).has_value()) return;
        }
    }
    for (const auto& cand : bundled_core_candidates()) {
        const auto dir = std::filesystem::is_directory(cand, ec) ? cand : cand.parent_path();
        if (!dir.empty() && std::filesystem::is_directory(dir, ec) && k.load_geodata(dir).has_value()) return;
    }
}

} // namespace

KernelEngine::KernelEngine(cproxy::HostHooks hooks) : kernel_(std::move(hooks)) {}
KernelEngine::~KernelEngine() { stop(); }

std::string_view KernelEngine::engine_name() const noexcept { return cproxy::ProxyKernel::version(); }

bool KernelEngine::is_running() {
    std::lock_guard lock(state_mu_);
    return running_ || externally_attached_;
}

const std::optional<domain::KernelRunningInfo>& KernelEngine::running_info() const noexcept {
    return cached_running_info_;
}

std::uint16_t KernelEngine::active_mixed_port() const noexcept {
    std::lock_guard lock(state_mu_);
    return mixed_port_;
}

std::expected<KernelRpcClient, std::string> KernelEngine::create_rpc_client() const {
    std::string addr, secret;
    {
        std::lock_guard lock(state_mu_);
        if (!cached_running_info_ || cached_running_info_->controller_addr.empty())
            return std::unexpected(std::string("cproxy is not running"));
        addr = cached_running_info_->controller_addr;
        secret = cached_running_info_->secret;
    }
    return KernelRpcClient::create(addr, std::move(secret));
}

std::expected<void, std::string> KernelEngine::test_config(
    const std::filesystem::path&, const std::filesystem::path& yaml_path) {
    auto yaml = cbase::read_text_file(yaml_path);
    if (!yaml) return std::unexpected(std::format("Read config YAML failed: {}", yaml.error()));
    auto parsed = cproxy::ProxyKernel::test_config(*yaml);
    return parsed ? std::expected<void, std::string>{} : std::unexpected(std::move(parsed.error()));
}

std::expected<domain::KernelRunningInfo, std::string> KernelEngine::start(const KernelStartRequest& request) {
    stop();
    const std::string secret = generate_controller_secret();
    const std::string runtime_yaml = synthesize_runtime_yaml(
        request.profile_yaml, request.settings, "127.0.0.1:0", secret,
        request.extra_sources, request.primary_health_unusable);
    std::filesystem::path runtime_yaml_path;
    if (!request.data_dir.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(request.data_dir, ec);
        if (ec) return std::unexpected(std::format("Create data dir failed: {}", ec.message()));
        runtime_yaml_path = request.data_dir / "runtime.yaml";
        if (auto wr = cbase::write_text_file_atomic(runtime_yaml_path, runtime_yaml); !wr)
            return std::unexpected(std::format("Write runtime.yaml failed: {}", wr.error()));
    }
    load_geodata_with_fallback(kernel_, request.data_dir);
    auto plan = cproxy::ProxyKernel::test_config(runtime_yaml);
    if (!plan) return std::unexpected(std::move(plan.error()));
    if (auto s = kernel_.start(runtime_yaml); !s) return std::unexpected(std::move(s.error()));
    if (auto dp = kernel_.start_data_plane(true, 0); !dp) { kernel_.stop(); return std::unexpected(std::move(dp.error())); }
    if (auto ctrl = kernel_.start_controller("127.0.0.1:0", secret); !ctrl) { kernel_.stop(); return std::unexpected(std::move(ctrl.error())); }

    bool tun_ok = false;
    if (request.settings.tun_enabled) {
        if (auto dev = cproxy::WintunDevice::open()) {
            if (kernel_.attach_tun_device(*dev).has_value()) { tun_ok = true; kernel_.set_tun_enabled(true); }
        } else {
            kernel_.emit_log(cproxy::LogLevel::Warning, "Wintun unavailable: " + dev.error());
        }
    }
    domain::KernelRunningInfo info{
        std::string(cproxy::ProxyKernel::version()), kernel_.bound_controller_addr(), secret, 0, runtime_yaml_path};
    const std::uint16_t bound_mixed = kernel_.bound_mixed_port();
    std::lock_guard lock(state_mu_);
    active_plan_ = std::make_shared<const cproxy::KernelPlan>(std::move(*plan));
    mixed_port_ = bound_mixed ? bound_mixed : request.settings.mixed_port;
    cached_running_info_ = info;
    running_ = true; externally_attached_ = false; tun_attached_ = tun_ok;
    return info;
}

std::expected<void, std::string> KernelEngine::reload(const std::filesystem::path& runtime_yaml_path) {
    bool ext = false;
    {
        std::lock_guard lock(state_mu_);
        ext = externally_attached_;
        if (!running_ && !ext) return std::unexpected(std::string("cproxy is not running"));
    }
    if (ext) {
        auto api = create_rpc_client();
        return api ? api->reload_config(runtime_yaml_path) : std::unexpected(api.error());
    }
    auto yaml = cbase::read_text_file(runtime_yaml_path);
    if (!yaml) return std::unexpected(std::format("Read reload YAML failed: {}", yaml.error()));
    auto parsed = cproxy::ProxyKernel::test_config(*yaml);
    if (!parsed) return std::unexpected(std::move(parsed.error()));
    if (auto rel = kernel_.reload(*yaml); !rel) return std::unexpected(std::move(rel.error()));
    std::lock_guard lock(state_mu_);
    active_plan_ = std::make_shared<const cproxy::KernelPlan>(std::move(*parsed));
    if (active_plan_->mixed_port > 0) mixed_port_ = active_plan_->mixed_port;
    if (cached_running_info_) cached_running_info_->runtime_yaml_path = runtime_yaml_path;
    return {};
}

void KernelEngine::stop() {
    kernel_.stop();
    std::lock_guard lock(state_mu_);
    running_ = externally_attached_ = tun_attached_ = false;
    mixed_port_ = 0;
    active_plan_.reset();
    cached_running_info_.reset();
}

std::expected<void, std::string> KernelEngine::set_mode(domain::ProxyMode mode) {
    bool ext = false;
    { std::lock_guard lock(state_mu_); ext = externally_attached_; }
    if (ext) { auto api = create_rpc_client(); return api ? api->patch_mode(mode) : std::unexpected(api.error()); }
    if (!kernel_.set_mode(to_cc_mode(mode))) return std::unexpected(std::string("cproxy is not running"));
    return {};
}

std::expected<void, std::string> KernelEngine::set_tun(bool enabled, domain::TunStack stack) {
    bool ext = false, attached = false;
    {
        std::lock_guard lock(state_mu_);
        ext = externally_attached_;
        if (!running_ && !ext) return std::unexpected(std::string("cproxy is not running"));
        attached = tun_attached_;
    }
    if (ext) { auto api = create_rpc_client(); return api ? api->patch_tun(enabled, stack) : std::unexpected(api.error()); }
    if (enabled) {
        if (!attached) {
            auto dev = cproxy::WintunDevice::open();
            if (!dev) return std::unexpected(std::format("TUN unavailable: {}", dev.error()));
            if (auto r = kernel_.attach_tun_device(*dev); !r) return std::unexpected(std::move(r.error()));
            std::lock_guard lock(state_mu_);
            tun_attached_ = true;
        }
        kernel_.set_tun_enabled(true);
    } else {
        kernel_.detach_tun();
        kernel_.set_tun_enabled(false);
        std::lock_guard lock(state_mu_);
        tun_attached_ = false;
    }
    return {};
}

std::expected<void, std::string> KernelEngine::select_proxy(std::string_view group, std::string_view node) {
    bool ext = false;
    { std::lock_guard lock(state_mu_); ext = externally_attached_; }
    if (ext) { auto api = create_rpc_client(); return api ? api->select_proxy(group, node) : std::unexpected(api.error()); }
    if (!kernel_.select_proxy(group, node)) {
        return std::unexpected(std::format("select_proxy failed for group='{}', node='{}'", group, node));
    }
    return {};
}

std::expected<void, std::string> KernelEngine::clear_fixed_proxy(std::string_view group) {
    bool ext = false;
    { std::lock_guard lock(state_mu_); ext = externally_attached_; }
    if (ext) { auto api = create_rpc_client(); return api ? api->clear_fixed_proxy(group) : std::unexpected(api.error()); }
    if (!kernel_.clear_fixed_proxy(group)) {
        return std::unexpected(std::format("clear_fixed_proxy failed for group='{}'", group));
    }
    return {};
}

bool KernelEngine::promote_auto_selection(std::string_view group, std::string_view node) {
    bool ext = false;
    {
        std::lock_guard lock(state_mu_);
        ext = externally_attached_;
        if (!running_ || ext) return false;
    }
    return kernel_.promote_auto_selection(group, node);
}

std::expected<uint32_t, std::string> KernelEngine::test_node_delay(
    std::string_view node, std::string_view test_url, uint32_t timeout_ms) {
    bool ext = false;
    { std::lock_guard lock(state_mu_); ext = externally_attached_; if (!running_ && !ext) return std::unexpected(std::string("cproxy is not running")); }
    if (ext) { auto api = create_rpc_client(); return api ? api->test_node_delay(node, test_url, timeout_ms) : std::unexpected(api.error()); }
    return kernel_.test_node_delay(node, test_url, timeout_ms);
}

std::expected<ankerl::unordered_dense::map<std::string, uint32_t>, std::string>
KernelEngine::test_group_delay(
    std::string_view group,
    std::string_view test_url,
    uint32_t timeout_ms,
    DelayProgressCallback on_node_done) {
    bool ext = false;
    { std::lock_guard lock(state_mu_); ext = externally_attached_; if (!running_ && !ext) return std::unexpected(std::string("cproxy is not running")); }
    if (ext) {
        auto api = create_rpc_client();
        if (!api) return std::unexpected(api.error());
        auto res = api->test_group_delay(group, test_url, timeout_ms);
        if (res && on_node_done) {
            for (const auto& [name, ms] : *res) on_node_done(name, ms);
        }
        return res;
    }
    auto res = kernel_.test_group_delay(group, test_url, timeout_ms, std::move(on_node_done));
    if (!res) return std::unexpected(std::move(res.error()));
    ankerl::unordered_dense::map<std::string, uint32_t> delays;
    delays.reserve(res->size());
    for (auto& [name, ms] : *res) delays.emplace(std::move(name), ms);
    return delays;
}

std::expected<domain::ProxiesSnapshot, std::string> KernelEngine::query_proxies() {
    std::shared_ptr<const cproxy::KernelPlan> plan;
    bool ext = false;
    {
        std::lock_guard lock(state_mu_);
        ext = externally_attached_;
        if (!ext && (!running_ || !active_plan_)) return std::unexpected(std::string("cproxy is not running"));
        plan = active_plan_;
    }
    if (ext) { auto api = create_rpc_client(); return api ? api->get_proxies() : std::unexpected(api.error()); }
    const auto live_groups = kernel_.query_groups();
    domain::ProxiesSnapshot snap;
    snap.groups.reserve(live_groups.size());
    snap.nodes.reserve(plan->proxies.size() + live_groups.size() + 2);
    snap.nodes.insert_or_assign("DIRECT", domain::ProxyNode{"DIRECT", "Direct", true, std::nullopt});
    snap.nodes.insert_or_assign("REJECT", domain::ProxyNode{"REJECT", "Reject", true, std::nullopt});
    for (const auto& p : plan->proxies) {
        snap.nodes.insert_or_assign(
            p.name, domain::ProxyNode{p.name, protocol_to_clash_str(p.protocol), p.udp, kernel_.cached_node_delay(p.name)});
    }
    for (const auto& g : live_groups) {
        domain::ProxyGroup dg{g.name, to_domain_group_type(g.type), g.selected, g.proxies, g.hidden || g.name.starts_with("__cclash_"), g.fixed};
        snap.nodes.insert_or_assign(
            dg.name, domain::ProxyNode{dg.name, dg.group_type.as_display_str(), true, kernel_.cached_node_delay(dg.name)});
        snap.groups.push_back(std::move(dg));
    }
    return snap;
}

std::expected<std::vector<domain::RuleItem>, std::string> KernelEngine::query_rules() {
    std::shared_ptr<const cproxy::KernelPlan> plan;
    bool ext = false;
    {
        std::lock_guard lock(state_mu_);
        ext = externally_attached_;
        if (!ext && (!running_ || !active_plan_)) return std::unexpected(std::string("cproxy is not running"));
        plan = active_plan_;
    }
    if (ext) { auto api = create_rpc_client(); return api ? api->get_rules() : std::unexpected(api.error()); }
    std::vector<domain::RuleItem> out;
    out.reserve(plan->rules.size());
    for (const auto& r : plan->rules) out.push_back(domain::RuleItem{rule_type_to_clash_str(r.type), r.value, r.target});
    return out;
}

std::expected<domain::ConnectionsSnapshot, std::string> KernelEngine::query_connections() {
    bool ext = false;
    { std::lock_guard lock(state_mu_); ext = externally_attached_; if (!running_ && !ext) return std::unexpected(std::string("cproxy is not running")); }
    if (ext) { auto api = create_rpc_client(); return api ? api->get_connections() : std::unexpected(api.error()); }
    const auto totals = kernel_.traffic_totals();
    const auto live = kernel_.query_connections();
    domain::ConnectionsSnapshot snap;
    snap.upload_total = totals.upload_total;
    snap.download_total = totals.download_total;
    snap.connections.reserve(live.size());
    for (const auto& c : live) {
        domain::ActiveConnection item;
        item.id = std::to_string(c.id);
        item.process = c.process_name; item.host = c.host;
        item.destination_ip = c.dst_ip; item.destination_port = std::to_string(c.dst_port);
        item.network = (c.network == cproxy::Network::Udp) ? "udp" : "tcp";
        item.conn_type = c.conn_type;
        item.rule = c.rule_text; item.rule_payload = c.action_target;
        if (!c.resolved_node.empty()) item.chains.push_back(c.resolved_node);
        if (!c.action_target.empty() && c.action_target != c.resolved_node) item.chains.push_back(c.action_target);
        item.upload = c.upload_bytes; item.download = c.download_bytes;
        item.start = std::to_string(c.start_epoch_ms);
        snap.connections.push_back(std::move(item));
    }
    return snap;
}

std::expected<void, std::string> KernelEngine::close_connection(std::string_view id) {
    bool ext = false;
    { std::lock_guard lock(state_mu_); ext = externally_attached_; if (!running_ && !ext) return std::unexpected(std::string("cproxy is not running")); }
    if (ext) { auto api = create_rpc_client(); return api ? api->close_connection(id) : std::unexpected(api.error()); }
    std::uint64_t num_id = 0;
    const auto [ptr, ec] = std::from_chars(id.data(), id.data() + id.size(), num_id);
    if (ec != std::errc{} || ptr != id.data() + id.size()) return std::unexpected(std::format("Invalid connection id '{}'", id));
    if (!kernel_.close_connection(num_id)) return std::unexpected(std::format("Connection '{}' not found", id));
    return {};
}

std::expected<void, std::string> KernelEngine::close_all_connections() {
    bool ext = false;
    { std::lock_guard lock(state_mu_); ext = externally_attached_; if (!running_ && !ext) return std::unexpected(std::string("cproxy is not running")); }
    if (ext) { auto api = create_rpc_client(); return api ? api->close_all_connections() : std::unexpected(api.error()); }
    kernel_.close_all_connections();
    return {};
}

void KernelEngine::attach_running_info(domain::KernelRunningInfo info) {
    std::lock_guard lock(state_mu_); cached_running_info_ = std::move(info); externally_attached_ = true;
}
void KernelEngine::clear_running_info() {
    std::lock_guard lock(state_mu_); cached_running_info_.reset(); externally_attached_ = false;
}

} // namespace cclash::engine
