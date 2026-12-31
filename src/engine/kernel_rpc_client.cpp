#include "cclash/engine/kernel_rpc_client.hpp"

#include <algorithm>
#include <cctype>
#include <format>

#include "cbase/os.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/infra/net.hpp"

namespace cclash::engine {

namespace {

bool is_loopback_base_url(std::string_view base_url) noexcept {
    std::string_view rest = base_url;
    if (rest.starts_with("http://")) rest.remove_prefix(7);
    else if (rest.starts_with("https://")) rest.remove_prefix(8);
    else return false;

    const auto slash = rest.find('/');
    const std::string_view host_port = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
    std::string_view host;
    if (!host_port.empty() && host_port.front() == '[') {
        const auto close = host_port.find(']');
        host = (close == std::string_view::npos) ? std::string_view{} : host_port.substr(1, close - 1);
    } else {
        const auto colon = host_port.find(':');
        host = (colon == std::string_view::npos) ? host_port : host_port.substr(0, colon);
    }
    return host == "127.0.0.1" || domain::iequals(host, "localhost") || host == "::1";
}

} // namespace

std::string percent_encode_path_segment(std::string_view input) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(input.size() + 8);
    for (unsigned char b : input) {
        if (std::isalnum(b) || b == '-' || b == '.' || b == '_' || b == '~') {
            out.push_back(static_cast<char>(b));
        } else {
            out.push_back('%');
            out.push_back(kHex[(b >> 4) & 0xF]);
            out.push_back(kHex[b & 0xF]);
        }
    }
    return out;
}

std::string percent_encode_query_value(std::string_view input) {
    return percent_encode_path_segment(input);
}

KernelRpcClient::KernelRpcClient(std::string base_url, std::string secret)
    : base_url_(std::move(base_url)), secret_(std::move(secret)) {}

std::expected<KernelRpcClient, std::string> KernelRpcClient::create(
    std::string_view controller_addr,
    std::string secret) {
    controller_addr = domain::trim_sv(controller_addr);
    while (!controller_addr.empty() && controller_addr.back() == '/') {
        controller_addr.remove_suffix(1);
    }
    std::string base_url;
    if (controller_addr.starts_with("http://") || controller_addr.starts_with("https://")) {
        base_url = std::string(controller_addr);
    } else {
        base_url = std::format("http://{}", controller_addr);
    }
    if (!is_loopback_base_url(base_url)) {
        return std::unexpected(std::format("Refused non-loopback Clash controller URL: {}", base_url));
    }
    return KernelRpcClient(std::move(base_url), std::move(secret));
}

std::expected<std::string, std::string> KernelRpcClient::get_raw_body(
    std::string_view path_and_query,
    std::optional<uint32_t> timeout_ms) const {
    infra::HttpRequest req;
    req.method = "GET";
    req.url = std::format("{}{}", base_url_, path_and_query);
    req.proxy_kind = infra::HttpProxyKind::BypassProxy;
    req.max_redirects = 0;
    req.timeout_ms = timeout_ms.value_or(10000u);
    if (!secret_.empty()) {
        req.headers.emplace_back("Authorization", std::format("Bearer {}", secret_));
    }

    auto resp = infra::http_request(req);
    if (!resp) {
        return std::unexpected(std::format("GET {}: {}", path_and_query, resp.error().message));
    }
    if (resp->status_code < 200 || resp->status_code >= 300) {
        return std::unexpected(std::format("GET {}: HTTP {}", path_and_query, resp->status_code));
    }
    return std::move(resp->body);
}

std::expected<infra::json::Value, std::string> KernelRpcClient::get_json(
    std::string_view path_and_query,
    std::optional<uint32_t> timeout_ms) const {
    auto body = get_raw_body(path_and_query, timeout_ms);
    if (!body) return std::unexpected(body.error());
    auto parsed = infra::json::parse(*body);
    if (!parsed) {
        return std::unexpected(std::format("Parse {}: {}", path_and_query, parsed.error()));
    }
    return parsed;
}

std::expected<void, std::string> KernelRpcClient::send_json_no_body(
    std::string_view method,
    std::string_view path_and_query,
    const infra::json::Value& payload) const {
    infra::HttpRequest req;
    req.method = std::string(method);
    req.url = std::format("{}{}", base_url_, path_and_query);
    req.proxy_kind = infra::HttpProxyKind::BypassProxy;
    req.max_redirects = 0;
    req.timeout_ms = 10000;
    req.body = payload.dump();
    req.headers.emplace_back("Content-Type", "application/json");
    if (!secret_.empty()) {
        req.headers.emplace_back("Authorization", std::format("Bearer {}", secret_));
    }

    auto resp = infra::http_request(req);
    if (!resp) {
        return std::unexpected(std::format("{} {}: {}", method, path_and_query, resp.error().message));
    }
    if (resp->status_code < 200 || resp->status_code >= 300) {
        return std::unexpected(std::format("{} {}: HTTP {}", method, path_and_query, resp->status_code));
    }
    return {};
}

std::expected<void, std::string> KernelRpcClient::delete_req(std::string_view path_and_query) const {
    infra::HttpRequest req;
    req.method = "DELETE";
    req.url = std::format("{}{}", base_url_, path_and_query);
    req.proxy_kind = infra::HttpProxyKind::BypassProxy;
    req.max_redirects = 0;
    req.timeout_ms = 10000;
    if (!secret_.empty()) {
        req.headers.emplace_back("Authorization", std::format("Bearer {}", secret_));
    }

    auto resp = infra::http_request(req);
    if (!resp) {
        return std::unexpected(std::format("DELETE {}: {}", path_and_query, resp.error().message));
    }
    if (resp->status_code < 200 || resp->status_code >= 300) {
        return std::unexpected(std::format("DELETE {}: HTTP {}", path_and_query, resp->status_code));
    }
    return {};
}

std::expected<std::string, std::string> KernelRpcClient::get_version() const {
    // Keep readiness polls shorter than the supervisor and shadow startup budgets.
    auto val = get_json("/version", 500u);
    if (!val) return std::unexpected(val.error());
    auto version = val->at_or_null("version").as_string();
    if (version.empty()) return std::unexpected("Missing Mihomo version");
    return version;
}

std::expected<KernelConfigSummary, std::string> KernelRpcClient::get_configs_summary(
    std::optional<uint32_t> timeout_ms) const {
    auto val = get_json("/configs", timeout_ms);
    if (!val) return std::unexpected(val.error());
    const auto& mode = val->at_or_null("mode");
    const auto& lan = val->at_or_null("allow-lan");
    const auto& tun = val->at_or_null("tun");
    const auto& enabled = tun.at_or_null("enable");
    const auto mtu = tun.at_or_null("mtu").as_u64();
    const auto port = val->at_or_null("mixed-port").as_u64(65536);
    const auto socks = val->at_or_null("socks-port").as_u64();
    const auto http = val->at_or_null("port").as_u64();
    if (!mode.is_string() || !lan.is_bool() || !enabled.is_bool() || port > 65535 || socks > 65535 ||
        http > 65535 || mtu > 65535) {
        return std::unexpected("Incomplete Mihomo configuration response");
    }
    return KernelConfigSummary{
        .mode = domain::parse_proxy_mode(mode.as_string()),
        .mixed_port = static_cast<uint16_t>(port),
        .allow_lan = lan.as_bool(),
        .tun_enabled = enabled.as_bool(),
        .socks_port = static_cast<uint16_t>(socks),
        .http_port = static_cast<uint16_t>(http),
        .log_level = domain::parse_log_level(val->at_or_null("log-level").as_string()),
        .tcp_concurrent = val->at_or_null("tcp-concurrent").as_bool(),
        .find_process_mode = domain::parse_find_process_mode(val->at_or_null("find-process-mode").as_string()),
        .tun_stack = domain::parse_tun_stack(tun.at_or_null("stack").as_string()),
        .tun_strict_route = tun.at_or_null("strict-route").as_bool(),
        .tun_mtu = static_cast<uint16_t>(mtu),
    };
}

std::expected<void, std::string> KernelRpcClient::patch_mode(domain::ProxyMode mode) const {
    auto changed = patch_configs(infra::json::Value::object({{"mode", domain::to_api_str(mode)}}));
    if (!changed) return changed;
    const auto current = get_configs_summary();
    if (!current) return std::unexpected(current.error());
    if (current->mode != mode) return std::unexpected("Mihomo did not apply the requested mode");
    return {};
}

std::expected<void, std::string> KernelRpcClient::patch_tun(bool enabled, domain::TunStack stack) const {
    using V = infra::json::Value;
    return patch_configs(V::object({
        {"tun", V::object({
            {"enable", enabled},
            {"stack", domain::to_api_str(stack)},
            {"auto-route", true},
            {"auto-detect-interface", true},
            {"dns-hijack", V::array({"any:53", "tcp://any:53"})},
        })},
    }));
}

std::expected<void, std::string> KernelRpcClient::apply_tun(bool enabled, domain::TunStack stack) const {
    if (auto changed = patch_tun(enabled, stack); !changed) return changed;
    const auto current = get_configs_summary();
    if (!current) return std::unexpected(current.error());
    if (current->tun_enabled != enabled) return std::unexpected("Mihomo did not apply the requested TUN state");
    return {};
}

std::expected<void, std::string> KernelRpcClient::patch_configs(const infra::json::Value& body) const {
    return send_json_no_body("PATCH", "/configs", body);
}

std::expected<void, std::string> KernelRpcClient::reload_config(
    const std::filesystem::path& runtime_path) const {
    const std::string path_str = cbase::path_to_utf8(runtime_path);
    return send_json_no_body("PUT", "/configs?force=true", infra::json::Value::object({{"path", path_str}}));
}

std::expected<domain::ProxiesSnapshot, std::string> KernelRpcClient::get_proxies() const {
    auto body = get_raw_body("/proxies");
    if (!body) return std::unexpected(body.error());
    return infra::json::parse_proxies_json(*body);
}

std::expected<void, std::string> KernelRpcClient::select_proxy(
    std::string_view group,
    std::string_view node) const {
    const std::string path = std::format("/proxies/{}", percent_encode_path_segment(group));
    return send_json_no_body("PUT", path, infra::json::Value::object({{"name", std::string(node)}}));
}

std::expected<void, std::string> KernelRpcClient::clear_fixed_proxy(
    std::string_view group) const {
    const std::string path = std::format("/proxies/{}", percent_encode_path_segment(group));
    return delete_req(path);
}

std::expected<uint32_t, std::string> KernelRpcClient::test_node_delay(
    std::string_view node,
    std::string_view test_url,
    uint32_t timeout_ms) const {
    auto valid = domain::validate_latency_test_url(test_url);
    if (!valid) return std::unexpected(valid.error());
    timeout_ms = std::clamp<uint32_t>(timeout_ms, 500u, 32767u);
    const std::string expected = domain::expected_status_for_delay_url(*valid);
    const std::string path = std::format(
        "/proxies/{}/delay?url={}&timeout={}&expected={}",
        percent_encode_path_segment(node),
        percent_encode_query_value(*valid),
        timeout_ms,
        percent_encode_query_value(expected));
    auto val = get_json(path, timeout_ms + 2500u);
    if (!val) return std::unexpected(val.error());
    const auto* d = val->find("delay");
    if (!d || !d->is_number()) {
        return std::unexpected("Missing delay field in response");
    }
    return static_cast<uint32_t>(d->as_u64(0));
}

std::expected<ankerl::unordered_dense::map<std::string, uint32_t>, std::string>
KernelRpcClient::test_group_delay(
    std::string_view group,
    std::string_view test_url,
    uint32_t timeout_ms) const {
    auto valid = domain::validate_latency_test_url(test_url);
    if (!valid) return std::unexpected(valid.error());
    timeout_ms = std::clamp<uint32_t>(timeout_ms, 500u, 32767u);
    const std::string expected = domain::expected_status_for_delay_url(*valid);
    const std::string path = std::format(
        "/group/{}/delay?url={}&timeout={}&expected={}&keep-fixed=true",
        percent_encode_path_segment(group),
        percent_encode_query_value(*valid),
        timeout_ms,
        percent_encode_query_value(expected));
    auto body = get_raw_body(path, timeout_ms + 5500u);
    if (!body) return std::unexpected(body.error());
    return infra::json::parse_group_delay_json(*body);
}

std::expected<std::vector<domain::RuleItem>, std::string> KernelRpcClient::get_rules() const {
    auto body = get_raw_body("/rules");
    if (!body) return std::unexpected(body.error());
    return infra::json::parse_rules_json(*body);
}

std::expected<domain::ConnectionsSnapshot, std::string> KernelRpcClient::get_connections(
    std::optional<uint32_t> timeout_ms) const {
    auto body = get_raw_body("/connections", timeout_ms);
    if (!body) return std::unexpected(body.error());
    return infra::json::parse_connections_json(*body);
}

std::expected<void, std::string> KernelRpcClient::close_connection(std::string_view id) const {
    return delete_req(std::format("/connections/{}", percent_encode_path_segment(id)));
}

std::expected<void, std::string> KernelRpcClient::close_all_connections() const {
    return delete_req("/connections");
}

} // namespace cclash::engine
