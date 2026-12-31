#include "cclash/engine/yaml_engine.hpp"

#include <yaml-cpp/yaml.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <format>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/rules.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/runtime_config.hpp"
#include "cclash/infra/json.hpp"

namespace cclash::engine {

namespace {

constexpr std::array<std::string_view, 22> kControlledTopKeys = {
    "port",
    "socks-port",
    "redir-port",
    "tproxy-port",
    "mixed-port",
    "allow-lan",
    "bind-address",
    "mode",
    "log-level",
    "ipv6",
    "tcp-concurrent",
    "find-process-mode",
    "global-client-fingerprint",
    "unified-delay",
    "sniffer",
    "external-controller",
    "external-controller-tls",
    "secret",
    "tun",
    "interface-name",
    "routing-mark",
    "ebpf",
};

constexpr std::array<std::string_view, 16> kLanMeshFakeIpFilters = {
    "+.lan",
    "+.local",
    "+.internal",
    "+.corp",
    "+.intra",
    "+.home.arpa",
    "+.ts.net",
    "+.msftconnecttest.com",
    "+.msftncsi.com",
    "time.windows.com",
    "+.stun.*.*",
    "+.uuyc.163.com",
    "+.uu.163.com",
    "+.gameviewer.cn",
    "+.gameviewer.163.com",
    "+.turn.*.*",
};

constexpr std::string_view kStickyGroupName = "固定地区";
constexpr std::string_view kCrossFailoverName = "跨订阅自动";
constexpr std::string_view kPrimaryPoolName = "__cclash_primary_pool";
constexpr std::string_view kBackupPoolName = "__cclash_backup_pool";
constexpr std::string_view kPrimaryLockGroupName = "__cclash_primary_lock__";

bool is_controlled_top_key(std::string_view key) noexcept {
    for (auto k : kControlledTopKeys) {
        if (domain::iequals(key, k)) return true;
    }
    return false;
}

bool looks_like_auto_group_name(std::string_view name) noexcept {
    return domain::icontains(name, "auto") ||
           domain::icontains(name, "url-test") ||
           domain::icontains(name, "urltest") ||
           domain::icontains(name, "fallback") ||
           name.find("自动") != std::string_view::npos ||
           name.find("故障转移") != std::string_view::npos ||
           name.find("负载均衡") != std::string_view::npos ||
           name.find("容灾") != std::string_view::npos ||
           name.starts_with("__cclash_");
}

YAML::Node materialize_yaml_node(const YAML::Node& node, int depth = 0) {
    if (!node || node.IsNull() || depth > 32) {
        return YAML::Node(YAML::NodeType::Null);
    }
    if (node.IsScalar()) {
        return YAML::Clone(node);
    }
    if (node.IsSequence()) {
        YAML::Node seq(YAML::NodeType::Sequence);
        for (const auto& elem : node) {
            seq.push_back(materialize_yaml_node(elem, depth + 1));
        }
        return seq;
    }
    if (node.IsMap()) {
        YAML::Node merged(YAML::NodeType::Map);
        auto merge_from = [&](const YAML::Node& src) {
            if (!src || !src.IsMap()) return;
            YAML::Node resolved_src = materialize_yaml_node(src, depth + 1);
            if (!resolved_src.IsMap()) return;
            for (const auto& kv : resolved_src) {
                const std::string key = kv.first.Scalar();
                if (!merged[key]) {
                    merged[key] = kv.second;
                }
            }
        };

        YAML::Node merge_val;
        for (const auto& kv : node) {
            if (kv.first.IsScalar() && kv.first.Scalar() == "<<") {
                merge_val = kv.second;
                continue;
            }
            const std::string key = kv.first.Scalar();
            merged[key] = materialize_yaml_node(kv.second, depth + 1);
        }

        if (merge_val) {
            if (merge_val.IsMap()) {
                merge_from(merge_val);
            } else if (merge_val.IsSequence()) {
                for (const auto& m : merge_val) {
                    merge_from(m);
                }
            }
        }
        return merged;
    }
    return YAML::Clone(node);
}

YAML::Node find_map_ci(const YAML::Node& map, std::string_view key) {
    if (!map || !map.IsMap()) return YAML::Node();
    if (YAML::Node exact = map[std::string(key)]; exact && exact.IsDefined()) {
        return exact;
    }
    for (const auto& kv : map) {
        if (kv.first.IsScalar() && domain::iequals(kv.first.Scalar(), key)) {
            return kv.second;
        }
    }
    return YAML::Node();
}

void remove_map_ci(YAML::Node& map, std::string_view key) {
    if (!map || !map.IsMap()) return;
    std::vector<std::string> to_remove;
    for (const auto& kv : map) {
        if (kv.first.IsScalar() && domain::iequals(kv.first.Scalar(), key)) {
            to_remove.push_back(kv.first.Scalar());
        }
    }
    for (const auto& k : to_remove) {
        map.remove(k);
    }
}

std::string node_scalar_str(const YAML::Node& n) {
    if (!n || !n.IsScalar()) return {};
    return domain::trim_copy(n.Scalar());
}

uint16_t node_port_u16(const YAML::Node& n) noexcept {
    if (!n || !n.IsScalar()) return 0;
    const std::string_view sv = domain::trim_sv(n.Scalar());
    uint16_t p = 0;
    const auto [ptr, ec] = std::from_chars(sv.data(), sv.data() + sv.size(), p);
    return (ec == std::errc() && ptr == sv.data() + sv.size()) ? p : 0;
}

bool is_unrunnable_proxy_node(const YAML::Node& proxy) {
    if (!proxy || !proxy.IsMap()) return true;
    const std::string name = node_scalar_str(find_map_ci(proxy, "name"));
    if (name.empty()) return true;
    const std::string ptype = domain::to_lower_ascii(node_scalar_str(find_map_ci(proxy, "type")));
    if (ptype == "direct" || ptype == "reject") return false;
    const std::string server = node_scalar_str(find_map_ci(proxy, "server"));
    const uint16_t port = node_port_u16(find_map_ci(proxy, "port"));
    const bool has_hy2_ports = (ptype == "hysteria2" || ptype == "hy2") &&
                               !node_scalar_str(find_map_ci(proxy, "ports")).empty();
    if (server.empty()) return true;
    if (port == 0 && !has_hy2_ports) return true;
    return false;
}

bool is_junk_proxy_node(const YAML::Node& proxy) {
    if (!proxy || !proxy.IsMap()) return true;
    const std::string name = node_scalar_str(find_map_ci(proxy, "name"));
    if (name.empty()) return true;
    if (domain::is_junk_info_node_name(name)) return true;
    const std::string ptype = domain::to_lower_ascii(node_scalar_str(find_map_ci(proxy, "type")));
    if (ptype == "direct" || ptype == "reject") return false;
    const std::string server = node_scalar_str(find_map_ci(proxy, "server"));
    const uint16_t port = node_port_u16(find_map_ci(proxy, "port"));
    const bool has_hy2_ports = (ptype == "hysteria2" || ptype == "hy2") &&
                               !node_scalar_str(find_map_ci(proxy, "ports")).empty();
    if (server.empty() || (port <= 1 && !has_hy2_ports)) return true;
    if (domain::is_loopback_host(server) ||
        domain::iequals(server, "baidu.com") ||
        domain::iequals(server, "www.baidu.com")) {
        return true;
    }
    return false;
}

bool is_reserved_builtin_name(std::string_view name) noexcept {
    return name == "DIRECT" || name == "REJECT" || name == "REJECT-DROP" || name == "PASS";
}

bool is_truthy_yaml_scalar(const YAML::Node& n) {
    if (!n || !n.IsScalar()) return false;
    const std::string s = domain::to_lower_ascii(domain::trim_sv(n.Scalar()));
    return s == "true" || s == "1" || s == "yes";
}

std::optional<std::string> sanitize_subscription_rule_line(
    std::string_view raw,
    const ankerl::unordered_dense::set<std::string>& valid_targets,
    std::string_view fallback_target) {
    const std::string_view trimmed = domain::trim_sv(raw);
    if (trimmed.empty()) return std::nullopt;

    std::vector<std::string> parts;
    int depth = 0;
    size_t start = 0;
    for (size_t i = 0; i < trimmed.size(); ++i) {
        const char c = trimmed[i];
        if (c == '(') ++depth;
        else if (c == ')' && depth > 0) --depth;
        else if (c == ',' && depth == 0) {
            parts.push_back(domain::trim_copy(trimmed.substr(start, i - start)));
            start = i + 1;
        }
    }
    parts.push_back(domain::trim_copy(trimmed.substr(start)));
    if (parts.size() < 2) {
        return std::string(trimmed);
    }

    const std::string rtype_lower = domain::to_lower_ascii(parts[0]);
    const bool allows_no_resolve =
        (rtype_lower == "ip-cidr" || rtype_lower == "ip-cidr6" || rtype_lower == "geoip" ||
         rtype_lower == "src-ip-cidr" || rtype_lower == "ip-asn" || rtype_lower == "src-ip-asn" ||
         rtype_lower == "src-geoip" || rtype_lower == "rule-set");

    if (!allows_no_resolve && parts.size() >= 3 && domain::iequals(parts.back(), "no-resolve")) {
        parts.pop_back();
    }

    size_t target_idx = std::string::npos;
    if (rtype_lower == "match") {
        if (parts.size() >= 2) target_idx = 1;
    } else if (parts.size() == 3) {
        target_idx = 2;
    } else if (parts.size() == 4 && domain::iequals(parts[3], "no-resolve")) {
        target_idx = 2;
    }

    if (target_idx != std::string::npos && target_idx < parts.size()) {
        std::string& tgt = parts[target_idx];
        if (domain::iequals(tgt, "DIRECT")) tgt = "DIRECT";
        else if (domain::iequals(tgt, "REJECT")) tgt = "REJECT";
        else if (domain::iequals(tgt, "REJECT-DROP")) tgt = "REJECT-DROP";
        else if (domain::iequals(tgt, "PASS")) tgt = "PASS";
        else if (domain::iequals(tgt, "COMPATIBLE")) tgt = "COMPATIBLE";
        else if (domain::iequals(tgt, "GLOBAL")) tgt = "GLOBAL";

        if (!valid_targets.contains(tgt)) {
            tgt = fallback_target.empty() ? std::string("DIRECT") : std::string(fallback_target);
        }
    }

    std::string rebuilt;
    rebuilt.reserve(trimmed.size() + 16);
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i > 0) rebuilt.push_back(',');
        rebuilt.append(parts[i]);
    }
    return rebuilt;
}

bool is_pure_ip_nameserver(std::string_view raw) {
    std::string_view sv = domain::trim_sv(raw);
    if (sv.empty() || sv.find("://") != std::string_view::npos) return false;
    if (const auto hash = sv.find('#'); hash != std::string_view::npos) {
        sv = domain::trim_sv(sv.substr(0, hash));
    }
    std::string_view host = sv;
    if (!sv.empty() && sv.front() == '[') {
        const auto close = sv.find(']');
        if (close == std::string_view::npos) return false;
        host = sv.substr(1, close - 1);
    } else {
        const auto first_colon = sv.find(':');
        const auto last_colon = sv.rfind(':');
        if (first_colon != std::string_view::npos && first_colon == last_colon) {
            host = sv.substr(0, first_colon);
        }
    }
    std::array<uint8_t, 4> v4{};
    if (domain::parse_ipv4(host, v4)) return true;
    std::array<uint8_t, 16> v6{};
    return domain::parse_ipv6(host, v6);
}

std::optional<uint8_t> hex_val(char c) noexcept {
    if (c >= '0' && c <= '9') return static_cast<uint8_t>(c - '0');
    if (c >= 'a' && c <= 'f') return static_cast<uint8_t>(c - 'a' + 10);
    if (c >= 'A' && c <= 'F') return static_cast<uint8_t>(c - 'A' + 10);
    return std::nullopt;
}

std::optional<std::string> base64_decode_flexible(std::string_view input) {
    static constexpr auto make_table = []() {
        std::array<int8_t, 256> t{};
        t.fill(-1);
        for (int i = 0; i < 26; ++i) {
            t[static_cast<size_t>('A' + i)] = static_cast<int8_t>(i);
            t[static_cast<size_t>('a' + i)] = static_cast<int8_t>(26 + i);
        }
        for (int i = 0; i < 10; ++i) {
            t[static_cast<size_t>('0' + i)] = static_cast<int8_t>(52 + i);
        }
        t[static_cast<size_t>('+')] = 62;
        t[static_cast<size_t>('-')] = 62;
        t[static_cast<size_t>('/')] = 63;
        t[static_cast<size_t>('_')] = 63;
        return t;
    };
    static constexpr auto kDec = make_table();

    std::string out;
    out.reserve((input.size() * 3) / 4);
    uint32_t acc = 0;
    int bits = 0;
    for (unsigned char ch : input) {
        if (domain::is_ascii_space(static_cast<char>(ch)) || ch == '=') continue;
        const int8_t v = kDec[ch];
        if (v < 0) return std::nullopt;
        acc = (acc << 6) | static_cast<uint32_t>(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<char>((acc >> bits) & 0xFFU));
        }
    }
    return out;
}

std::string url_decode_query_val(std::string_view raw) {
    std::string plus_fixed;
    plus_fixed.reserve(raw.size() + 4);
    for (char c : raw) {
        if (c == '+') plus_fixed.append("%20");
        else plus_fixed.push_back(c);
    }
    return percent_decode_utf8(plus_fixed);
}

ankerl::unordered_dense::map<std::string, std::string> parse_query_params(std::string_view query) {
    ankerl::unordered_dense::map<std::string, std::string> out;
    size_t pos = 0;
    while (pos <= query.size()) {
        const size_t amp = query.find('&', pos);
        const std::string_view pair =
            (amp == std::string_view::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
        if (const auto eq = pair.find('='); eq != std::string_view::npos) {
            std::string k = domain::to_lower_ascii(domain::trim_sv(pair.substr(0, eq)));
            std::string v = url_decode_query_val(pair.substr(eq + 1));
            if (!k.empty()) out.insert_or_assign(std::move(k), std::move(v));
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }
    return out;
}

bool split_host_port(std::string_view hp, std::string& host_out, uint16_t& port_out) {
    hp = domain::trim_sv(hp);
    if (hp.empty()) return false;
    std::string_view host_sv;
    std::string_view port_sv;
    if (hp.front() == '[') {
        const auto rb = hp.find(']');
        if (rb == std::string_view::npos || rb + 2 >= hp.size() || hp[rb + 1] != ':') return false;
        host_sv = hp.substr(1, rb - 1);
        port_sv = hp.substr(rb + 2);
    } else {
        const auto colon = hp.rfind(':');
        if (colon == std::string_view::npos) return false;
        host_sv = hp.substr(0, colon);
        port_sv = hp.substr(colon + 1);
    }
    if (host_sv.empty() || port_sv.empty()) return false;
    uint16_t p = 0;
    const auto [ptr, ec] = std::from_chars(port_sv.data(), port_sv.data() + port_sv.size(), p);
    if (ec != std::errc() || ptr != port_sv.data() + port_sv.size() || p == 0) return false;
    host_out = std::string(host_sv);
    port_out = p;
    return true;
}

bool param_truthy(const ankerl::unordered_dense::map<std::string, std::string>& q, std::string_view key) {
    const auto it = q.find(std::string(key));
    if (it == q.end()) return false;
    return it->second == "1" || domain::iequals(it->second, "true") || domain::iequals(it->second, "yes");
}

std::string param_get(
    const ankerl::unordered_dense::map<std::string, std::string>& q,
    std::string_view k1,
    std::string_view k2 = {}) {
    if (const auto it = q.find(std::string(k1)); it != q.end() && !it->second.empty()) return it->second;
    if (!k2.empty()) {
        if (const auto it = q.find(std::string(k2)); it != q.end() && !it->second.empty()) return it->second;
    }
    return {};
}

bool is_supported_uri_scheme(std::string_view line) noexcept {
    constexpr std::array<std::string_view, 8> kSchemes = {
        "vless://", "trojan://", "ss://", "vmess://",
        "hysteria2://", "hy2://", "tuic://", "socks5://",
    };
    for (auto sc : kSchemes) {
        if (domain::istarts_with(line, sc)) return true;
    }
    return false;
}

void attach_transport_opts(
    YAML::Node& node,
    const std::string& net,
    const ankerl::unordered_dense::map<std::string, std::string>& q) {
    if (net == "ws") {
        node["network"] = "ws";
        YAML::Node ws(YAML::NodeType::Map);
        const std::string path = param_get(q, "path");
        ws["path"] = path.empty() ? "/" : path;
        if (const std::string host = param_get(q, "host"); !host.empty()) {
            YAML::Node hdrs(YAML::NodeType::Map);
            hdrs["Host"] = host;
            ws["headers"] = hdrs;
        }
        node["ws-opts"] = ws;
    } else if (net == "grpc") {
        node["network"] = "grpc";
        YAML::Node grpc(YAML::NodeType::Map);
        if (const std::string sn = param_get(q, "servicename", "serviceName"); !sn.empty()) {
            grpc["grpc-service-name"] = sn;
        }
        node["grpc-opts"] = grpc;
    } else if (net == "h2") {
        node["network"] = "h2";
        YAML::Node h2(YAML::NodeType::Map);
        if (const std::string path = param_get(q, "path"); !path.empty()) h2["path"] = path;
        if (const std::string host = param_get(q, "host"); !host.empty()) {
            YAML::Node hs(YAML::NodeType::Sequence);
            hs.push_back(host);
            h2["host"] = hs;
        }
        node["h2-opts"] = h2;
    }
}

std::optional<YAML::Node> parse_single_proxy_uri(std::string_view raw_line, size_t fallback_idx) {
    const std::string_view line = domain::trim_sv(raw_line);
    if (!is_supported_uri_scheme(line)) return std::nullopt;

    auto extract_parts = [](std::string_view body,
                            std::string_view& main_part,
                            std::string_view& query_part,
                            std::string& name_out) {
        if (const auto hash = body.find('#'); hash != std::string_view::npos) {
            name_out = domain::trim_copy(url_decode_query_val(body.substr(hash + 1)));
            body = body.substr(0, hash);
        }
        if (const auto qpos = body.find('?'); qpos != std::string_view::npos) {
            query_part = body.substr(qpos + 1);
            body = body.substr(0, qpos);
        }
        while (!body.empty() && body.back() == '/') body.remove_suffix(1);
        main_part = body;
    };

    // 1. vmess://<base64-json>
    if (domain::istarts_with(line, "vmess://")) {
        auto decoded = base64_decode_flexible(line.substr(8));
        if (!decoded) return std::nullopt;
        auto parsed = infra::json::parse(*decoded);
        if (!parsed || !parsed->is_object()) return std::nullopt;
        const std::string server = domain::trim_copy(parsed->at_or_null("add").as_string());
        const std::string uuid = domain::trim_copy(parsed->at_or_null("id").as_string());
        uint16_t port = 0;
        if (const auto* pv = parsed->find("port")) {
            if (pv->is_number()) {
                port = static_cast<uint16_t>(pv->as_u64(0));
            } else if (pv->is_string()) {
                const std::string ps = domain::trim_copy(pv->as_string());
                const auto [ptr, ec] = std::from_chars(ps.data(), ps.data() + ps.size(), port);
                if (ec != std::errc() || ptr != ps.data() + ps.size()) port = 0;
            }
        }
        if (server.empty() || uuid.empty() || port == 0) return std::nullopt;
        int alter_id = 0;
        if (const auto* av = parsed->find("aid")) {
            if (av->is_number()) alter_id = static_cast<int>(av->as_i64(0));
            else if (av->is_string()) {
                const std::string as = domain::trim_copy(av->as_string());
                (void)std::from_chars(as.data(), as.data() + as.size(), alter_id);
            }
        }
        std::string name = domain::trim_copy(parsed->at_or_null("ps").as_string());
        if (name.empty()) name = std::format("VMess-{}", fallback_idx);
        const std::string cipher = domain::trim_copy(parsed->at_or_null("scy").as_string("auto"));
        const std::string net = domain::to_lower_ascii(domain::trim_sv(parsed->at_or_null("net").as_string("tcp")));
        const std::string tls_str = domain::to_lower_ascii(domain::trim_sv(parsed->at_or_null("tls").as_string()));
        const std::string sni = domain::trim_copy(parsed->at_or_null("sni").as_string());
        const std::string host = domain::trim_copy(parsed->at_or_null("host").as_string());
        const std::string path = domain::trim_copy(parsed->at_or_null("path").as_string());

        YAML::Node n(YAML::NodeType::Map);
        n["name"] = name;
        n["type"] = "vmess";
        n["server"] = server;
        n["port"] = static_cast<int>(port);
        n["uuid"] = uuid;
        n["alterId"] = alter_id;
        n["cipher"] = cipher.empty() ? "auto" : cipher;
        n["udp"] = true;
        if (tls_str == "tls") {
            n["tls"] = true;
            if (!sni.empty()) n["servername"] = sni;
            else if (!host.empty()) n["servername"] = host;
        }
        if (net == "ws") {
            n["network"] = "ws";
            YAML::Node ws(YAML::NodeType::Map);
            ws["path"] = path.empty() ? "/" : path;
            if (!host.empty()) {
                YAML::Node hdrs(YAML::NodeType::Map);
                hdrs["Host"] = host;
                ws["headers"] = hdrs;
            }
            n["ws-opts"] = ws;
        } else if (net == "grpc") {
            n["network"] = "grpc";
            YAML::Node grpc(YAML::NodeType::Map);
            if (!path.empty()) grpc["grpc-service-name"] = path;
            n["grpc-opts"] = grpc;
        }
        return n;
    }

    // 2. ss:// (SIP002 or legacy)
    if (domain::istarts_with(line, "ss://")) {
        std::string_view main_part;
        std::string_view query_part;
        std::string name;
        extract_parts(line.substr(5), main_part, query_part, name);

        std::string userinfo;
        std::string server;
        uint16_t port = 0;

        if (const auto at = main_part.rfind('@'); at != std::string_view::npos) {
            const std::string_view left = main_part.substr(0, at);
            const std::string_view right = main_part.substr(at + 1);
            if (!split_host_port(right, server, port)) return std::nullopt;
            if (left.find(':') != std::string_view::npos) {
                userinfo = percent_decode_utf8(left);
            } else if (auto dec = base64_decode_flexible(left)) {
                userinfo = std::move(*dec);
            } else {
                return std::nullopt;
            }
        } else {
            auto dec = base64_decode_flexible(main_part);
            if (!dec) return std::nullopt;
            const auto at2 = dec->rfind('@');
            if (at2 == std::string::npos) return std::nullopt;
            userinfo = dec->substr(0, at2);
            if (!split_host_port(std::string_view(*dec).substr(at2 + 1), server, port)) return std::nullopt;
        }

        const auto colon = userinfo.find(':');
        if (colon == std::string::npos) return std::nullopt;
        const std::string method = domain::trim_copy(std::string_view(userinfo).substr(0, colon));
        const std::string password = userinfo.substr(colon + 1);
        if (method.empty() || password.empty()) return std::nullopt;
        if (name.empty()) name = std::format("SS-{}", fallback_idx);

        YAML::Node n(YAML::NodeType::Map);
        n["name"] = name;
        n["type"] = "ss";
        n["server"] = server;
        n["port"] = static_cast<int>(port);
        n["cipher"] = method;
        n["password"] = password;
        n["udp"] = true;
        return n;
    }

    // 3. vless://uuid@host:port?params#name
    if (domain::istarts_with(line, "vless://")) {
        std::string_view main_part;
        std::string_view query_part;
        std::string name;
        extract_parts(line.substr(8), main_part, query_part, name);
        const auto at = main_part.rfind('@');
        if (at == std::string_view::npos) return std::nullopt;
        const std::string uuid = domain::trim_copy(percent_decode_utf8(main_part.substr(0, at)));
        std::string server;
        uint16_t port = 0;
        if (uuid.empty() || !split_host_port(main_part.substr(at + 1), server, port)) return std::nullopt;
        if (name.empty()) name = std::format("VLESS-{}", fallback_idx);

        const auto q = parse_query_params(query_part);
        const std::string security = domain::to_lower_ascii(param_get(q, "security"));
        const std::string net = domain::to_lower_ascii(param_get(q, "type", "network"));

        YAML::Node n(YAML::NodeType::Map);
        n["name"] = name;
        n["type"] = "vless";
        n["server"] = server;
        n["port"] = static_cast<int>(port);
        n["uuid"] = uuid;
        n["udp"] = true;
        if (security == "tls" || security == "reality") {
            n["tls"] = true;
        }
        if (const std::string sni = param_get(q, "sni", "servername"); !sni.empty()) {
            n["servername"] = sni;
        }
        if (const std::string fp = param_get(q, "fp", "client-fingerprint"); !fp.empty()) {
            n["client-fingerprint"] = fp;
        }
        if (const std::string flow = param_get(q, "flow"); !flow.empty()) {
            n["flow"] = flow;
        }
        if (security == "reality") {
            YAML::Node ro(YAML::NodeType::Map);
            if (const std::string pbk = param_get(q, "pbk", "public-key"); !pbk.empty()) ro["public-key"] = pbk;
            if (const std::string sid = param_get(q, "sid", "short-id"); !sid.empty()) ro["short-id"] = sid;
            if (ro.size() > 0) n["reality-opts"] = ro;
        }
        if (param_truthy(q, "allowinsecure") || param_truthy(q, "insecure") || param_truthy(q, "skip-cert-verify")) {
            n["skip-cert-verify"] = true;
        }
        attach_transport_opts(n, net, q);
        return n;
    }

    // 4. trojan://password@host:port?params#name
    if (domain::istarts_with(line, "trojan://")) {
        std::string_view main_part;
        std::string_view query_part;
        std::string name;
        extract_parts(line.substr(9), main_part, query_part, name);
        const auto at = main_part.rfind('@');
        if (at == std::string_view::npos) return std::nullopt;
        const std::string password = percent_decode_utf8(main_part.substr(0, at));
        std::string server;
        uint16_t port = 0;
        if (password.empty() || !split_host_port(main_part.substr(at + 1), server, port)) return std::nullopt;
        if (name.empty()) name = std::format("Trojan-{}", fallback_idx);

        const auto q = parse_query_params(query_part);
        YAML::Node n(YAML::NodeType::Map);
        n["name"] = name;
        n["type"] = "trojan";
        n["server"] = server;
        n["port"] = static_cast<int>(port);
        n["password"] = password;
        n["udp"] = true;
        if (const std::string sni = param_get(q, "sni", "peer"); !sni.empty()) {
            n["sni"] = sni;
        }
        if (param_truthy(q, "allowinsecure") || param_truthy(q, "insecure") || param_truthy(q, "skip-cert-verify")) {
            n["skip-cert-verify"] = true;
        }
        const std::string net = domain::to_lower_ascii(param_get(q, "type", "network"));
        attach_transport_opts(n, net, q);
        return n;
    }

    // 5. hysteria2:// or hy2://password@host:port?params#name
    if (domain::istarts_with(line, "hysteria2://") || domain::istarts_with(line, "hy2://")) {
        const size_t prefix_len = domain::istarts_with(line, "hysteria2://") ? 12 : 6;
        std::string_view main_part;
        std::string_view query_part;
        std::string name;
        extract_parts(line.substr(prefix_len), main_part, query_part, name);
        const auto at = main_part.rfind('@');
        if (at == std::string_view::npos) return std::nullopt;
        const std::string password = percent_decode_utf8(main_part.substr(0, at));
        std::string server;
        uint16_t port = 0;
        if (password.empty() || !split_host_port(main_part.substr(at + 1), server, port)) return std::nullopt;
        if (name.empty()) name = std::format("Hysteria2-{}", fallback_idx);

        const auto q = parse_query_params(query_part);
        YAML::Node n(YAML::NodeType::Map);
        n["name"] = name;
        n["type"] = "hysteria2";
        n["server"] = server;
        n["port"] = static_cast<int>(port);
        n["password"] = password;
        if (const std::string sni = param_get(q, "sni"); !sni.empty()) n["sni"] = sni;
        if (param_truthy(q, "insecure") || param_truthy(q, "allowinsecure") || param_truthy(q, "skip-cert-verify")) {
            n["skip-cert-verify"] = true;
        }
        if (const std::string obfs = param_get(q, "obfs"); !obfs.empty() && !domain::iequals(obfs, "none")) {
            n["obfs"] = obfs;
            if (const std::string opw = param_get(q, "obfs-password"); !opw.empty()) {
                n["obfs-password"] = opw;
            }
        }
        return n;
    }

    // 6. tuic://uuid:password@host:port?params#name
    if (domain::istarts_with(line, "tuic://")) {
        std::string_view main_part;
        std::string_view query_part;
        std::string name;
        extract_parts(line.substr(7), main_part, query_part, name);
        const auto at = main_part.rfind('@');
        if (at == std::string_view::npos) return std::nullopt;
        const std::string userinfo = percent_decode_utf8(main_part.substr(0, at));
        const auto colon = userinfo.find(':');
        if (colon == std::string::npos) return std::nullopt;
        const std::string uuid = userinfo.substr(0, colon);
        const std::string password = userinfo.substr(colon + 1);
        std::string server;
        uint16_t port = 0;
        if (uuid.empty() || !split_host_port(main_part.substr(at + 1), server, port)) return std::nullopt;
        if (name.empty()) name = std::format("TUIC-{}", fallback_idx);

        const auto q = parse_query_params(query_part);
        YAML::Node n(YAML::NodeType::Map);
        n["name"] = name;
        n["type"] = "tuic";
        n["server"] = server;
        n["port"] = static_cast<int>(port);
        n["uuid"] = uuid;
        n["password"] = password;
        if (const std::string sni = param_get(q, "sni"); !sni.empty()) n["sni"] = sni;
        if (const std::string cc = param_get(q, "congestion_control", "congestion-controller"); !cc.empty()) {
            n["congestion-controller"] = cc;
        }
        if (const std::string urm = param_get(q, "udp_relay_mode", "udp-relay-mode"); !urm.empty()) {
            n["udp-relay-mode"] = urm;
        }
        if (const std::string alpn = param_get(q, "alpn"); !alpn.empty()) {
            YAML::Node seq(YAML::NodeType::Sequence);
            size_t pos = 0;
            while (pos <= alpn.size()) {
                const size_t comma = alpn.find(',', pos);
                const std::string_view tok = domain::trim_sv(
                    (comma == std::string::npos) ? std::string_view(alpn).substr(pos)
                                                 : std::string_view(alpn).substr(pos, comma - pos));
                if (!tok.empty()) seq.push_back(std::string(tok));
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
            if (seq.size() > 0) n["alpn"] = seq;
        }
        if (param_truthy(q, "allow_insecure") || param_truthy(q, "insecure") || param_truthy(q, "allowinsecure")) {
            n["skip-cert-verify"] = true;
        }
        return n;
    }

    // 7. socks5://[user:pass@]host:port#name
    if (domain::istarts_with(line, "socks5://")) {
        std::string_view main_part;
        std::string_view query_part;
        std::string name;
        extract_parts(line.substr(9), main_part, query_part, name);
        std::string user;
        std::string pass;
        std::string_view hp = main_part;
        if (const auto at = main_part.rfind('@'); at != std::string_view::npos) {
            const std::string auth = percent_decode_utf8(main_part.substr(0, at));
            if (const auto c = auth.find(':'); c != std::string::npos) {
                user = auth.substr(0, c);
                pass = auth.substr(c + 1);
            }
            hp = main_part.substr(at + 1);
        }
        std::string server;
        uint16_t port = 0;
        if (!split_host_port(hp, server, port)) return std::nullopt;
        if (name.empty()) name = std::format("SOCKS5-{}", fallback_idx);

        YAML::Node n(YAML::NodeType::Map);
        n["name"] = name;
        n["type"] = "socks5";
        n["server"] = server;
        n["port"] = static_cast<int>(port);
        if (!user.empty()) n["username"] = user;
        if (!pass.empty()) n["password"] = pass;
        n["udp"] = true;
        return n;
    }

    return std::nullopt;
}

std::string strip_yaml_extension(std::string_view name) {
    if (domain::iends_with(name, ".yaml") && name.size() > 5) {
        return domain::trim_copy(name.substr(0, name.size() - 5));
    }
    if (domain::iends_with(name, ".yml") && name.size() > 4) {
        return domain::trim_copy(name.substr(0, name.size() - 4));
    }
    return domain::trim_copy(name);
}

std::optional<std::string> parse_content_disposition_filename(std::string_view header) {
    {
        size_t pos = 0;
        while (pos <= header.size()) {
            const size_t semi = header.find(';', pos);
            const std::string_view part = domain::trim_sv(
                (semi == std::string_view::npos) ? header.substr(pos) : header.substr(pos, semi - pos));
            if (domain::istarts_with(part, "filename*=")) {
                std::string_view rest = part.substr(10);
                if (const auto qq = rest.find("''"); qq != std::string_view::npos) {
                    rest = rest.substr(qq + 2);
                }
                while (!rest.empty() && rest.front() == '"') rest.remove_prefix(1);
                while (!rest.empty() && rest.back() == '"') rest.remove_suffix(1);
                std::string decoded = domain::trim_copy(percent_decode_utf8(domain::trim_sv(rest)));
                if (!decoded.empty()) return decoded;
            }
            if (semi == std::string_view::npos) break;
            pos = semi + 1;
        }
    }
    {
        size_t pos = 0;
        while (pos <= header.size()) {
            const size_t semi = header.find(';', pos);
            const std::string_view part = domain::trim_sv(
                (semi == std::string_view::npos) ? header.substr(pos) : header.substr(pos, semi - pos));
            if (domain::istarts_with(part, "filename=")) {
                std::string_view rest = domain::trim_sv(part.substr(9));
                while (!rest.empty() && rest.front() == '"') rest.remove_prefix(1);
                while (!rest.empty() && rest.back() == '"') rest.remove_suffix(1);
                rest = domain::trim_sv(rest);
                if (!rest.empty()) return std::string(rest);
            }
            if (semi == std::string_view::npos) break;
            pos = semi + 1;
        }
    }
    return std::nullopt;
}

std::string yaml_escape_double_quoted(std::string_view raw) {
    std::string out;
    out.reserve(raw.size() + 8);
    for (char c : raw) {
        if (c == '\\') out.append("\\\\");
        else if (c == '"') out.append("\\\"");
        else out.push_back(c);
    }
    return out;
}

YAML::Node load_yaml_root(std::string_view raw) {
    const std::string_view clean = domain::strip_utf8_bom(raw);
    if (domain::trim_sv(clean).empty()) {
        return YAML::Node(YAML::NodeType::Map);
    }
    YAML::Node loaded = YAML::Load(std::string(clean));
    if (!loaded || !loaded.IsMap()) {
        return YAML::Node(YAML::NodeType::Map);
    }
    return materialize_yaml_node(loaded);
}

std::vector<std::string> extract_proxy_groups_from_root(const YAML::Node& root) {
    std::vector<std::string> groups;
    const YAML::Node pg = find_map_ci(root, "proxy-groups");
    if (!pg || !pg.IsSequence()) return groups;
    groups.reserve(pg.size());
    for (const auto& item : pg) {
        if (!item.IsMap()) continue;
        std::string name = node_scalar_str(find_map_ci(item, "name"));
        if (!name.empty() && std::find(groups.begin(), groups.end(), name) == groups.end()) {
            groups.push_back(std::move(name));
        }
    }
    return groups;
}

std::string primary_selectable_group(std::span<const std::string> available_groups) {
    for (const auto& g : available_groups) {
        if (!looks_like_auto_group_name(g) && g != kStickyGroupName) return g;
    }
    return available_groups.empty() ? "DIRECT" : available_groups.front();
}

std::vector<std::string> parse_allowed_region_codes(std::string_view raw) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos < raw.size()) {
        while (pos < raw.size() && (raw[pos] == ',' || raw[pos] == ';' || domain::is_ascii_space(raw[pos]))) {
            ++pos;
        }
        size_t end = pos;
        while (end < raw.size() && raw[end] != ',' && raw[end] != ';' && !domain::is_ascii_space(raw[end])) {
            ++end;
        }
        if (end > pos) {
            std::string code = domain::to_upper_ascii(raw.substr(pos, end - pos));
            if (code == "GB") code = "UK";
            if (std::find(out.begin(), out.end(), code) == out.end()) {
                out.push_back(std::move(code));
            }
        }
        pos = end;
    }
    return out;
}

std::string short_sub_prefix(std::string_view name) {
    const std::string_view t = domain::trim_sv(name);
    if (t.empty()) return "Sub";
    return domain::truncate_utf8(t, 18);
}

void ensure_unique_seq_push(YAML::Node& seq, const std::string& val) {
    for (const auto& elem : seq) {
        if (elem.IsScalar() && elem.Scalar() == val) return;
    }
    seq.push_back(val);
}

void sanitize_dns_block(YAML::Node& root, bool tun_enabled, bool lan_mesh_enabled) {
    YAML::Node dns = find_map_ci(root, "dns");
    if (!dns || !dns.IsMap()) {
        if (!tun_enabled) return;
        YAML::Node safe_dns(YAML::NodeType::Map);
        safe_dns["enable"] = true;
        safe_dns["ipv6"] = false;
        safe_dns["enhanced-mode"] = "fake-ip";
        safe_dns["fake-ip-range"] = "198.18.0.1/16";
        YAML::Node def_ns(YAML::NodeType::Sequence);
        def_ns.push_back("223.5.5.5");
        def_ns.push_back("119.29.29.29");
        safe_dns["default-nameserver"] = def_ns;
        YAML::Node proxy_ns(YAML::NodeType::Sequence);
        proxy_ns.push_back("223.5.5.5");
        proxy_ns.push_back("119.29.29.29");
        proxy_ns.push_back("https://doh.pub/dns-query");
        safe_dns["proxy-server-nameserver"] = proxy_ns;
        YAML::Node ns(YAML::NodeType::Sequence);
        ns.push_back("https://dns.alidns.com/dns-query");
        ns.push_back("https://doh.pub/dns-query");
        safe_dns["nameserver"] = ns;
        remove_map_ci(root, "dns");
        root["dns"] = safe_dns;
        dns = root["dns"];
    }

    // 1. Ensure default-nameserver contains ONLY pure IPv4/IPv6 literals + 223.5.5.5 & 119.29.29.29
    YAML::Node clean_def(YAML::NodeType::Sequence);
    if (const YAML::Node existing_def = find_map_ci(dns, "default-nameserver");
        existing_def && existing_def.IsSequence()) {
        for (const auto& elem : existing_def) {
            if (!elem.IsScalar()) continue;
            const std::string s = domain::trim_copy(elem.Scalar());
            if (is_pure_ip_nameserver(s)) {
                ensure_unique_seq_push(clean_def, s);
            }
        }
    }
    ensure_unique_seq_push(clean_def, "223.5.5.5");
    ensure_unique_seq_push(clean_def, "119.29.29.29");
    remove_map_ci(dns, "default-nameserver");
    dns["default-nameserver"] = clean_def;

    // 2. Always ensure proxy-server-nameserver is non-empty to prevent DNS bootstrap deadlocks
    const YAML::Node existing_pns = find_map_ci(dns, "proxy-server-nameserver");
    if (!existing_pns || !existing_pns.IsSequence() || existing_pns.size() == 0) {
        YAML::Node pns(YAML::NodeType::Sequence);
        pns.push_back("223.5.5.5");
        pns.push_back("119.29.29.29");
        pns.push_back("https://doh.pub/dns-query");
        pns.push_back("https://dns.alidns.com/dns-query");
        remove_map_ci(dns, "proxy-server-nameserver");
        dns["proxy-server-nameserver"] = pns;
    }

    // 3. Merge lan_mesh fake-ip-filter entries when fake-ip mode is active or default
    const std::string emode = node_scalar_str(find_map_ci(dns, "enhanced-mode"));
    if (lan_mesh_enabled && (emode.empty() || domain::iequals(emode, "fake-ip"))) {
        YAML::Node fip(YAML::NodeType::Sequence);
        if (const YAML::Node existing_fip = find_map_ci(dns, "fake-ip-filter");
            existing_fip && existing_fip.IsSequence()) {
            for (const auto& elem : existing_fip) {
                if (elem.IsScalar()) {
                    ensure_unique_seq_push(fip, elem.Scalar());
                }
            }
        }
        for (const auto entry : kLanMeshFakeIpFilters) {
            ensure_unique_seq_push(fip, std::string(entry));
        }
        remove_map_ci(dns, "fake-ip-filter");
        dns["fake-ip-filter"] = fip;
    }
}

} // namespace

std::string generate_minimal_fallback_yaml() {
    return "proxies: []\n"
           "proxy-groups:\n"
           "  - name: PROXY\n"
           "    type: select\n"
           "    proxies:\n"
           "      - DIRECT\n"
           "      - REJECT\n"
           "rules:\n"
           "  - MATCH,PROXY\n";
}

std::optional<std::string> try_convert_uri_subscription_to_yaml(std::string_view raw) {
    const std::string_view trimmed = domain::trim_sv(domain::strip_utf8_bom(raw));
    if (trimmed.empty()) return std::nullopt;
    const std::string_view head = trimmed.substr(0, std::min<size_t>(256, trimmed.size()));
    if (domain::istarts_with(head, "<!doctype html") || domain::istarts_with(head, "<html")) {
        return std::nullopt;
    }

    // Quickly bail out if this already looks like a Clash YAML config
    if (trimmed.find("proxies:") != std::string_view::npos ||
        trimmed.find("proxy-groups:") != std::string_view::npos) {
        return std::nullopt;
    }

    std::string decoded_buf;
    std::string_view text = trimmed;

    // If first non-empty line is not a supported URI scheme, try Base64 decoding
    auto first_line = trimmed.substr(0, trimmed.find('\n'));
    if (!first_line.empty() && first_line.back() == '\r') first_line.remove_suffix(1);
    if (!is_supported_uri_scheme(domain::trim_sv(first_line))) {
        auto dec = base64_decode_flexible(trimmed);
        if (!dec || dec->empty()) return std::nullopt;
        decoded_buf = std::move(*dec);
        text = decoded_buf;
    }

    YAML::Node proxies(YAML::NodeType::Sequence);
    ankerl::unordered_dense::set<std::string> used_names;
    std::vector<std::string> all_names;

    size_t pos = 0;
    size_t idx = 1;
    while (pos <= text.size()) {
        const size_t nl = text.find('\n', pos);
        std::string_view line =
            (nl == std::string_view::npos) ? text.substr(pos) : text.substr(pos, nl - pos);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        line = domain::trim_sv(line);
        if (!line.empty()) {
            if (auto node = parse_single_proxy_uri(line, idx)) {
                std::string base_name = node_scalar_str((*node)["name"]);
                std::string unique_name = base_name;
                int suffix = 2;
                while (!used_names.insert(unique_name).second) {
                    unique_name = std::format("{} {}", base_name, suffix++);
                }
                (*node)["name"] = unique_name;
                proxies.push_back(*node);
                all_names.push_back(std::move(unique_name));
                ++idx;
            }
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }

    if (all_names.empty()) return std::nullopt;

    auto make_group = [&](const char* name, const char* type, const std::vector<std::string>& members, bool with_url = false) {
        YAML::Node g(YAML::NodeType::Map);
        g["name"] = name;
        g["type"] = type;
        YAML::Node seq(YAML::NodeType::Sequence);
        for (const auto& m : members) seq.push_back(m);
        g["proxies"] = seq;
        if (with_url) {
            g["url"] = "https://www.gstatic.com/generate_204";
            g["interval"] = 300;
            g["tolerance"] = 120;
        }
        return g;
    };

    std::vector<std::string> select_members;
    select_members.reserve(all_names.size() + 2);
    select_members.emplace_back("自动最快");
    select_members.insert(select_members.end(), all_names.begin(), all_names.end());
    select_members.emplace_back("DIRECT");

    std::vector<std::string> topic_members;
    topic_members.reserve(all_names.size() + 3);
    topic_members.emplace_back("节点选择");
    topic_members.emplace_back("自动最快");
    topic_members.insert(topic_members.end(), all_names.begin(), all_names.end());
    topic_members.emplace_back("DIRECT");

    YAML::Node groups(YAML::NodeType::Sequence);
    groups.push_back(make_group("节点选择", "select", select_members));
    groups.push_back(make_group("自动最快", "url-test", all_names, true));
    groups.push_back(make_group("AI 服务", "select", topic_members));
    groups.push_back(make_group("流媒体", "select", topic_members));
    groups.push_back(make_group("GitHub", "select", topic_members));
    groups.push_back(make_group("电报消息", "select", topic_members));
    groups.push_back(make_group("游戏专线", "select", topic_members));

    YAML::Node rules(YAML::NodeType::Sequence);
    rules.push_back("MATCH,节点选择");

    YAML::Node root(YAML::NodeType::Map);
    root["proxies"] = proxies;
    root["proxy-groups"] = groups;
    root["rules"] = rules;

    YAML::Emitter emitter;
    emitter.SetIndent(2);
    emitter.SetMapFormat(YAML::Block);
    emitter.SetSeqFormat(YAML::Block);
    emitter << root;
    std::string out(emitter.c_str(), emitter.size());
    if (!out.empty() && out.back() != '\n') out.push_back('\n');
    return out;
}

std::expected<void, std::string> validate_clash_yaml(std::string_view raw) {
    const std::string_view trimmed = domain::trim_sv(domain::strip_utf8_bom(raw));
    if (trimmed.empty()) {
        return std::unexpected("Profile YAML is empty");
    }
    const std::string_view head = trimmed.substr(0, std::min<size_t>(256, trimmed.size()));
    if (domain::istarts_with(head, "<!doctype html") ||
        domain::istarts_with(head, "<html") ||
        domain::icontains(head, "<head>") ||
        domain::icontains(head, "<body>")) {
        return std::unexpected("Subscription returned an HTML page instead of a Clash YAML config");
    }
    try {
        const YAML::Node root = YAML::Load(std::string(trimmed));
        if (!root || !root.IsMap()) {
            return std::unexpected("Content does not appear to be a valid Clash YAML mapping");
        }
        return {};
    } catch (const YAML::Exception& ex) {
        return std::unexpected(std::format("Invalid Clash YAML: {}", ex.what()));
    }
}

std::expected<void, std::string> validate_service_profile(
    std::string_view profile, std::string_view overrides) {
    // The privileged process has a private home. Local providers belong to the
    // ordinary core. An imported profile must not open additional control or proxy endpoints.
    try {
        for (auto source : {profile, overrides}) {
            if (source.empty()) continue;
            const auto root = load_yaml_root(source);
            for (auto key : {"external-controller-pipe", "external-controller-unix", "external-ui",
                             "listeners", "tunnels", "ss-config", "vmess-config", "tuic-server"}) {
                if (!find_map_ci(root, key).IsNull()) {
                    return std::unexpected(std::format("The TUN service does not accept {}", key));
                }
            }
            for (auto key : {"proxy-providers", "rule-providers"}) {
                const auto providers = find_map_ci(root, key);
                if (!providers.IsMap()) continue;
                for (const auto& entry : providers) {
                    if (domain::iequals(node_scalar_str(find_map_ci(entry.second, "type")), "file")) {
                        return std::unexpected("Local file providers require the ordinary core");
                    }
                }
            }
        }
    } catch (const YAML::Exception& error) {
        return std::unexpected(error.what());
    }
    return {};
}

size_t count_yaml_proxies(std::string_view yaml) {
    try {
        const YAML::Node root = load_yaml_root(yaml);
        const YAML::Node proxies = find_map_ci(root, "proxies");
        if (proxies && proxies.IsSequence()) {
            return proxies.size();
        }
    } catch (const YAML::Exception&) {
    }
    return 0;
}

std::vector<std::string> extract_yaml_proxy_groups(std::string_view profile_yaml) {
    try {
        const YAML::Node root = load_yaml_root(profile_yaml);
        return extract_proxy_groups_from_root(root);
    } catch (const YAML::Exception&) {
        return {};
    }
}

std::vector<domain::ParsedNodeEndpoint> extract_yaml_node_endpoints(std::string_view profile_yaml) {
    std::vector<domain::ParsedNodeEndpoint> out;
    try {
        const YAML::Node root = load_yaml_root(profile_yaml);
        const YAML::Node proxies = find_map_ci(root, "proxies");
        if (!proxies || !proxies.IsSequence()) return out;
        out.reserve(proxies.size());
        for (const auto& item : proxies) {
            if (!item.IsMap()) continue;
            domain::ParsedNodeEndpoint ep;
            ep.name = node_scalar_str(find_map_ci(item, "name"));
            ep.server = node_scalar_str(find_map_ci(item, "server"));
            ep.node_type = node_scalar_str(find_map_ci(item, "type"));
            ep.port = node_port_u16(find_map_ci(item, "port"));
            if (!ep.name.empty() && !ep.server.empty() && ep.port > 0) {
                out.push_back(std::move(ep));
            }
        }
    } catch (const YAML::Exception&) {
    }
    return out;
}

std::vector<domain::RuleItem> extract_subscription_native_rules(std::string_view profile_yaml) {
    std::vector<domain::RuleItem> out;
    try {
        const YAML::Node root = load_yaml_root(profile_yaml);
        const YAML::Node rules = find_map_ci(root, "rules");
        if (!rules || !rules.IsSequence()) return out;
        out.reserve(rules.size());
        for (const auto& elem : rules) {
            if (!elem.IsScalar()) continue;
            const std::string_view line = domain::trim_sv(elem.Scalar());
            if (line.empty()) continue;

            // Split top-level commas (respecting nested parentheses in AND/OR/NOT logical rules)
            std::vector<std::string_view> parts;
            int depth = 0;
            size_t start = 0;
            for (size_t i = 0; i < line.size(); ++i) {
                const char c = line[i];
                if (c == '(') ++depth;
                else if (c == ')' && depth > 0) --depth;
                else if (c == ',' && depth == 0) {
                    parts.push_back(domain::trim_sv(line.substr(start, i - start)));
                    start = i + 1;
                }
            }
            parts.push_back(domain::trim_sv(line.substr(start)));
            if (parts.empty()) continue;

            domain::RuleItem item;
            item.rule_type = std::string(parts[0]);
            if (domain::iequals(parts[0], "MATCH")) {
                item.payload = {};
                item.proxy = (parts.size() >= 2) ? std::string(parts[1]) : std::string();
            } else if (parts.size() >= 3) {
                item.payload = std::string(parts[1]);
                item.proxy = std::string(parts[2]);
            } else if (parts.size() == 2) {
                item.payload = {};
                item.proxy = std::string(parts[1]);
            }
            out.push_back(std::move(item));
        }
    } catch (const YAML::Exception&) {
    }
    return out;
}

std::string resolve_rule_pack_target_policy(
    std::string_view pack_id,
    domain::RulePackMode mode,
    std::string_view policy_override,
    std::span<const std::string> available_groups) {
    if (mode == domain::RulePackMode::Off) return {};
    if (mode == domain::RulePackMode::Direct) return "DIRECT";

    const std::string ov = domain::trim_copy(policy_override);
    if (!ov.empty()) {
        if (ov == "DIRECT" || ov == "REJECT") return ov;
        for (const auto& g : available_groups) {
            if (g == ov) return ov;
        }
    }

    if (available_groups.empty()) return "DIRECT";

    auto match_any = [&](std::initializer_list<std::string_view> needles) -> std::optional<std::string> {
        for (std::string_view needle : needles) {
            for (const auto& g : available_groups) {
                if (domain::icontains(g, needle)) return g;
            }
        }
        return std::nullopt;
    };

    // AI CLI defaults to 固定地区 when present (sticky IP anti-ban protection)
    if (pack_id == "ai_cli") {
        for (const auto& g : available_groups) {
            if (g == kStickyGroupName) return g;
        }
        if (auto m = match_any({"ai", "openai", "claude", "gpt", "gemini"})) return *m;
    } else if (pack_id == "scholar_global") {
        if (auto m = match_any({"学术", "scholar", "research", "ai"})) return *m;
    } else if (pack_id == "github" || pack_id == "containers" || pack_id == "dev_tools") {
        if (auto m = match_any({"github", "git", "开发", "dev"})) return *m;
    } else if (pack_id == "telegram") {
        if (auto m = match_any({"telegram", "电报", "tg"})) return *m;
    } else if (pack_id == "discord_social") {
        if (auto m = match_any({"社交", "discord", "social", "telegram"})) return *m;
    } else if (pack_id == "google") {
        if (auto m = match_any({"google", "谷歌", "youtube"})) return *m;
    } else if (pack_id == "streaming") {
        if (auto m = match_any({"流媒体", "media", "stream", "youtube", "netflix"})) return *m;
    } else if (pack_id == "steam" || pack_id == "game_dl" || pack_id == "wegame" || pack_id == "game_booster") {
        if (auto m = match_any({"steam", "游戏", "game"})) return *m;
    } else if (pack_id == "microsoft" || pack_id == "ms_cdn" || pack_id == "onedrive") {
        if (auto m = match_any({"微软", "microsoft", "onedrive"})) return *m;
    } else if (pack_id == "apple") {
        if (auto m = match_any({"苹果", "apple"})) return *m;
    }

    return primary_selectable_group(available_groups);
}

std::string KernelConfigSummary::yaml_header() const {
    std::string out = "# Generated by cclash\n";
    out += std::format("mixed-port: {}\n", mixed_port);
    if (socks_port) out += std::format("socks-port: {}\n", socks_port);
    if (http_port) out += std::format("port: {}\n", http_port);
    out += std::format("allow-lan: {}\nbind-address: \"{}\"\n", allow_lan, bind_address());
    out += std::format("mode: {}\nlog-level: {}\n", domain::to_api_str(mode), domain::to_api_str(log_level));
    out += std::format("tcp-concurrent: {}\nfind-process-mode: {}\n", tcp_concurrent, domain::to_api_str(find_process_mode));
    out += std::format("tun:\n  enable: {}\n  stack: {}\n", tun_enabled, domain::to_api_str(tun_stack));
    out += std::format("  strict-route: {}\n  mtu: {}\n", tun_strict_route, tun_mtu);
    return out;
}

std::string synthesize_runtime_yaml(
    std::string_view profile_yaml,
    const domain::AppSettings& settings,
    std::string_view controller_addr,
    std::string_view secret,
    std::span<const SubscriptionSource> extra_sources,
    bool primary_health_unusable,
    domain::TargetPlatform platform) {
    YAML::Node root(YAML::NodeType::Map);
    try {
        root = load_yaml_root(profile_yaml);
    } catch (const YAML::Exception&) {
        root = load_yaml_root(generate_minimal_fallback_yaml());
    }

    // 1. Strip controlled & OS-hostile top-level keys from base profile AST
    for (const auto key : kControlledTopKeys) {
        remove_map_ci(root, key);
    }

    // 1.5. Smart DNS synthesis from settings.dns when takeover is enabled
    if (settings.dns.takeover_enabled) {
        YAML::Node smart_dns(YAML::NodeType::Map);
        smart_dns["enable"] = true;
        smart_dns["ipv6"] = settings.ipv6_enabled;
        smart_dns["enhanced-mode"] = domain::to_api_str(settings.dns.enhanced_mode);
        smart_dns["fake-ip-range"] = "198.18.0.1/16";
        smart_dns["respect-rules"] = settings.dns.respect_rules;

        YAML::Node fip(YAML::NodeType::Sequence);
        for (const auto& entry : settings.dns.fake_ip_filter) {
            const std::string clean = domain::trim_copy(entry);
            if (!clean.empty()) ensure_unique_seq_push(fip, clean);
        }
        if (fip.size() > 0) {
            smart_dns["fake-ip-filter"] = fip;
        }

        YAML::Node def_ns(YAML::NodeType::Sequence);
        def_ns.push_back("223.5.5.5");
        def_ns.push_back("119.29.29.29");
        smart_dns["default-nameserver"] = def_ns;

        YAML::Node dom_ns(YAML::NodeType::Sequence);
        for (const auto& u : settings.dns.domestic_upstreams) {
            if (!u.enabled) continue;
            const std::string addr = domain::trim_copy(u.address);
            if (!addr.empty()) ensure_unique_seq_push(dom_ns, addr);
        }
        if (dom_ns.size() == 0) {
            dom_ns.push_back("https://dns.alidns.com/dns-query");
        }
        smart_dns["nameserver"] = dom_ns;

        YAML::Node proxy_ns(YAML::NodeType::Sequence);
        for (const auto& elem : dom_ns) {
            if (elem.IsScalar()) ensure_unique_seq_push(proxy_ns, elem.Scalar());
        }
        ensure_unique_seq_push(proxy_ns, "223.5.5.5");
        ensure_unique_seq_push(proxy_ns, "119.29.29.29");
        smart_dns["proxy-server-nameserver"] = proxy_ns;

        YAML::Node fb_ns(YAML::NodeType::Sequence);
        for (const auto& u : settings.dns.overseas_upstreams) {
            if (!u.enabled) continue;
            const std::string addr = domain::trim_copy(u.address);
            if (!addr.empty()) ensure_unique_seq_push(fb_ns, addr);
        }
        if (fb_ns.size() > 0) {
            smart_dns["fallback"] = fb_ns;
        }

        const YAML::Node existing_dns = find_map_ci(root, "dns");
        if (existing_dns && existing_dns.IsMap()) {
            const YAML::Node existing_nsp = find_map_ci(existing_dns, "nameserver-policy");
            if (existing_nsp && existing_nsp.IsMap() && existing_nsp.size() > 0) {
                smart_dns["nameserver-policy"] = YAML::Clone(existing_nsp);
            }
        }

        remove_map_ci(root, "dns");
        root["dns"] = smart_dns;
    }

    // 2. Parse & merge non-controlled top-level keys from settings.yaml_override
    if (!domain::trim_sv(domain::strip_utf8_bom(settings.yaml_override)).empty()) {
        try {
            YAML::Node ov = load_yaml_root(settings.yaml_override);
            if (ov && ov.IsMap()) {
                for (const auto& kv : ov) {
                    if (!kv.first.IsScalar()) continue;
                    const std::string key = kv.first.Scalar();
                    if (is_controlled_top_key(key)) continue;
                    remove_map_ci(root, key);
                    root[key] = kv.second;
                }
            }
        } catch (const YAML::Exception&) {
        }
    }

    // 3. Normalized 28 atomic rule packs & LAN/Mesh flags (gated by Stage 2 builtin_rules_enabled)
    const auto normalized_packs = domain::normalize_rule_pack_configs(settings.rule_packs);
    domain::RulePackMode lan_private_mode = domain::RulePackMode::Off;
    domain::RulePackMode mesh_vpn_mode = domain::RulePackMode::Off;
    if (settings.builtin_rules_enabled) {
        for (const auto& p : normalized_packs) {
            if (p.id == "lan_private") lan_private_mode = p.mode;
            else if (p.id == "mesh_vpn") mesh_vpn_mode = p.mode;
        }
    }
    const bool lan_or_mesh_enabled =
        (lan_private_mode != domain::RulePackMode::Off || mesh_vpn_mode != domain::RulePackMode::Off);
    const bool lan_private_direct = (lan_private_mode == domain::RulePackMode::Direct);
    const bool mesh_vpn_direct = (mesh_vpn_mode == domain::RulePackMode::Direct);

    // 4. Defensive DNS Bootstrap Deadlock Breaker + LAN/Mesh fake-ip-filter injection
    sanitize_dns_block(root, settings.tun_enabled, lan_or_mesh_enabled);

    // 5. Inspect primary proxies & proxy-groups: strip unrunnable nodes, deduplicate names,
    //    avoid proxy/group collisions, and quarantine junk info-nodes
    YAML::Node raw_groups = find_map_ci(root, "proxy-groups");
    YAML::Node clean_groups(YAML::NodeType::Sequence);
    ankerl::unordered_dense::set<std::string> used_global_names{
        "DIRECT", "REJECT", "REJECT-DROP", "PASS"
    };
    ankerl::unordered_dense::set<std::string> existing_group_names;
    if (raw_groups && raw_groups.IsSequence()) {
        for (const auto& g : raw_groups) {
            if (!g.IsMap()) continue;
            const std::string gname = node_scalar_str(find_map_ci(g, "name"));
            if (gname.empty() || is_reserved_builtin_name(gname)) continue;
            if (!existing_group_names.insert(gname).second) continue;
            used_global_names.insert(gname);
            clean_groups.push_back(YAML::Clone(g));
        }
    }

    YAML::Node raw_proxies = find_map_ci(root, "proxies");
    YAML::Node clean_proxies(YAML::NodeType::Sequence);
    ankerl::unordered_dense::set<std::string> pruned_names;
    ankerl::unordered_dense::set<std::string> junk_names;
    ankerl::unordered_dense::set<std::string> existing_proxy_names;
    std::vector<std::string> primary_real_nodes;
    std::vector<std::string> backup_real_nodes;

    if (raw_proxies && raw_proxies.IsSequence()) {
        for (const auto& p : raw_proxies) {
            if (!p.IsMap()) continue;
            const std::string name = node_scalar_str(find_map_ci(p, "name"));
            if (name.empty()) continue;
            if (is_unrunnable_proxy_node(p)) {
                pruned_names.insert(name);
                junk_names.insert(name);
                continue;
            }
            std::string unique_name = name;
            int dup_idx = 2;
            while (!used_global_names.insert(unique_name).second) {
                unique_name = std::format("{} #{}", name, dup_idx++);
            }
            existing_proxy_names.insert(unique_name);
            YAML::Node cloned = YAML::Clone(p);
            if (unique_name != name) {
                remove_map_ci(cloned, "name");
                cloned["name"] = unique_name;
            }
            clean_proxies.push_back(cloned);
            if (is_junk_proxy_node(cloned)) {
                junk_names.insert(unique_name);
            } else {
                primary_real_nodes.push_back(unique_name);
            }
        }
    }
    remove_map_ci(root, "proxies");
    root["proxies"] = clean_proxies;
    YAML::Node proxies = root["proxies"];

    remove_map_ci(root, "proxy-groups");
    root["proxy-groups"] = clean_groups;
    YAML::Node proxy_groups = root["proxy-groups"];

    // Remove quarantined junk info-nodes from auto-selection groups (url-test / fallback / load-balance)
    if (!junk_names.empty()) {
        for (size_t i = 0; i < proxy_groups.size(); ++i) {
            YAML::Node grp = proxy_groups[i];
            if (!grp.IsMap()) continue;
            const std::string gtype = domain::to_lower_ascii(node_scalar_str(find_map_ci(grp, "type")));
            if (gtype != "url-test" && gtype != "fallback" && gtype != "load-balance") continue;
            const YAML::Node members = find_map_ci(grp, "proxies");
            if (!members || !members.IsSequence()) continue;
            YAML::Node filtered(YAML::NodeType::Sequence);
            for (const auto& m : members) {
                if (!m.IsScalar()) continue;
                const std::string mn = domain::trim_copy(m.Scalar());
                if (!junk_names.contains(mn) && !pruned_names.contains(mn)) {
                    filtered.push_back(mn);
                }
            }
            if (filtered.size() == 0) {
                filtered.push_back("DIRECT");
            }
            remove_map_ci(grp, "proxies");
            grp["proxies"] = filtered;
        }
    }

    // 6. Multi-Subscription Fusion with health_unusable automatic demotion
    //    (Backup profiles are strictly excluded unless settings.auto_failover_backup == true!)
    auto is_source_allowed = [&](const SubscriptionSource& s) noexcept {
        if (s.role == domain::SubscriptionFusionRole::Excluded) return false;
        if (s.role == domain::SubscriptionFusionRole::Backup && !settings.auto_failover_backup) return false;
        return !domain::trim_sv(s.yaml_content).empty();
    };
    const bool has_healthy_extra = std::any_of(
        extra_sources.begin(), extra_sources.end(),
        [&](const SubscriptionSource& s) {
            return is_source_allowed(s) && !s.health_unusable;
        });
    const bool primary_is_healthy = !primary_health_unusable && !primary_real_nodes.empty();
    const bool demote_primary_nodes =
        settings.multi_sub_fusion_enabled && primary_health_unusable && has_healthy_extra;
    if (demote_primary_nodes) {
        primary_real_nodes.clear();
    }

    if (settings.multi_sub_fusion_enabled && !extra_sources.empty()) {
        const bool skip_unusable_extras = primary_is_healthy || has_healthy_extra;
        for (const auto& src : extra_sources) {
            if (!is_source_allowed(src)) {
                continue;
            }
            if (src.health_unusable && skip_unusable_extras) {
                continue;
            }
            try {
                const YAML::Node src_root = load_yaml_root(src.yaml_content);
                if (const YAML::Node src_dns = find_map_ci(src_root, "dns");
                    src_dns && src_dns.IsMap()) {
                    if (const YAML::Node src_nsp = find_map_ci(src_dns, "nameserver-policy");
                        src_nsp && src_nsp.IsMap() && src_nsp.size() > 0) {
                        YAML::Node root_dns = find_map_ci(root, "dns");
                        if (!root_dns || !root_dns.IsMap()) {
                            remove_map_ci(root, "dns");
                            root["dns"] = YAML::Node(YAML::NodeType::Map);
                            root_dns = root["dns"];
                        }
                        YAML::Node root_nsp = find_map_ci(root_dns, "nameserver-policy");
                        if (!root_nsp || !root_nsp.IsMap()) {
                            remove_map_ci(root_dns, "nameserver-policy");
                            root_dns["nameserver-policy"] = YAML::Node(YAML::NodeType::Map);
                            root_nsp = root_dns["nameserver-policy"];
                        }
                        for (const auto& kv : src_nsp) {
                            if (!kv.first.IsScalar()) continue;
                            const std::string key = kv.first.Scalar();
                            const YAML::Node existing = find_map_ci(root_nsp, key);
                            if (!existing || existing.IsNull()) {
                                root_nsp[key] = YAML::Clone(kv.second);
                            }
                        }
                    }
                }
                const YAML::Node src_proxies = find_map_ci(src_root, "proxies");
                if (!src_proxies || !src_proxies.IsSequence()) continue;
                const std::string pfx = short_sub_prefix(src.name);
                for (const auto& sp : src_proxies) {
                    if (!sp.IsMap() || is_unrunnable_proxy_node(sp) || is_junk_proxy_node(sp)) continue;
                    YAML::Node cloned = YAML::Clone(sp);
                    const std::string orig_name = node_scalar_str(find_map_ci(cloned, "name"));
                    std::string base_merged = std::format("[{}] {}", pfx, orig_name);
                    std::string unique_name = base_merged;
                    int dup_idx = 2;
                    while (!used_global_names.insert(unique_name).second) {
                        unique_name = std::format("{} #{}", base_merged, dup_idx++);
                    }
                    existing_proxy_names.insert(unique_name);
                    remove_map_ci(cloned, "name");
                    cloned["name"] = unique_name;
                    proxies.push_back(cloned);
                    if (src.role == domain::SubscriptionFusionRole::Backup) {
                        backup_real_nodes.push_back(unique_name);
                    } else {
                        primary_real_nodes.push_back(unique_name);
                    }
                }
            } catch (const YAML::Exception&) {
            }
        }
    }

    std::vector<std::string> all_real_nodes;
    all_real_nodes.reserve(primary_real_nodes.size() + backup_real_nodes.size());
    all_real_nodes.insert(all_real_nodes.end(), primary_real_nodes.begin(), primary_real_nodes.end());
    all_real_nodes.insert(all_real_nodes.end(), backup_real_nodes.begin(), backup_real_nodes.end());

    const auto valid_delay_url = domain::validate_latency_test_url(settings.latency_test_url);
    const std::string delay_url = valid_delay_url ? *valid_delay_url : "https://www.gstatic.com/generate_204";
    const uint32_t tolerance_ms = std::clamp<uint32_t>(settings.smart_switch_tolerance_ms, 50, 500);

    // 6.5. Synthesize default `节点选择` & `自动最快` when subscription omits `proxy-groups`
    if (proxy_groups.size() == 0 && !all_real_nodes.empty()) {
        std::string auto_name = "自动最快";
        int auto_idx = 2;
        while (!used_global_names.insert(auto_name).second) {
            auto_name = std::format("自动最快 #{}", auto_idx++);
        }
        std::string sel_name = "节点选择";
        int sel_idx = 2;
        while (!used_global_names.insert(sel_name).second) {
            sel_name = std::format("节点选择 #{}", sel_idx++);
        }

        YAML::Node sel_grp(YAML::NodeType::Map);
        sel_grp["name"] = sel_name;
        sel_grp["type"] = "select";
        YAML::Node sel_seq(YAML::NodeType::Sequence);
        sel_seq.push_back(auto_name);
        for (const auto& n : all_real_nodes) sel_seq.push_back(n);
        sel_seq.push_back("DIRECT");
        sel_grp["proxies"] = sel_seq;

        YAML::Node auto_grp(YAML::NodeType::Map);
        auto_grp["name"] = auto_name;
        auto_grp["type"] = "url-test";
        YAML::Node auto_seq(YAML::NodeType::Sequence);
        for (const auto& n : all_real_nodes) auto_seq.push_back(n);
        auto_grp["proxies"] = auto_seq;
        auto_grp["url"] = delay_url;
        auto_grp["interval"] = 300;
        auto_grp["tolerance"] = static_cast<int>(tolerance_ms);
        auto_grp["lazy"] = true;

        proxy_groups.push_back(sel_grp);
        proxy_groups.push_back(auto_grp);
    }

    auto has_group = [&](std::string_view name) {
        for (const auto& g : proxy_groups) {
            if (g.IsMap() && node_scalar_str(find_map_ci(g, "name")) == name) return true;
        }
        return false;
    };

    // 7. Synthesize Multi-Sub Failover Pool (`跨订阅自动` ONLY in multi-sub fusion; NO single-sub `智能容灾`)
    std::string synthesized_failover_name;
    if (settings.multi_sub_fusion_enabled && !primary_real_nodes.empty() && !backup_real_nodes.empty()) {
        synthesized_failover_name = std::string(kCrossFailoverName);
        if (!has_group(kPrimaryPoolName)) {
            YAML::Node pool(YAML::NodeType::Map);
            pool["name"] = std::string(kPrimaryPoolName);
            pool["type"] = "url-test";
            pool["hidden"] = true;
            YAML::Node seq(YAML::NodeType::Sequence);
            for (const auto& n : primary_real_nodes) seq.push_back(n);
            pool["proxies"] = seq;
            pool["url"] = delay_url;
            pool["interval"] = 300;
            pool["tolerance"] = static_cast<int>(tolerance_ms);
            pool["max-failed-times"] = 3;
            pool["lazy"] = true;
            proxy_groups.push_back(pool);
        }
        if (!has_group(kBackupPoolName)) {
            YAML::Node pool(YAML::NodeType::Map);
            pool["name"] = std::string(kBackupPoolName);
            pool["type"] = "url-test";
            pool["hidden"] = true;
            YAML::Node seq(YAML::NodeType::Sequence);
            for (const auto& n : backup_real_nodes) seq.push_back(n);
            pool["proxies"] = seq;
            pool["url"] = delay_url;
            pool["interval"] = 300;
            pool["tolerance"] = static_cast<int>(tolerance_ms);
            pool["max-failed-times"] = 3;
            pool["lazy"] = true;
            proxy_groups.push_back(pool);
        }
        if (!has_group(kCrossFailoverName)) {
            YAML::Node fb(YAML::NodeType::Map);
            fb["name"] = std::string(kCrossFailoverName);
            fb["type"] = "fallback";
            YAML::Node seq(YAML::NodeType::Sequence);
            seq.push_back(std::string(kPrimaryPoolName));
            seq.push_back(std::string(kBackupPoolName));
            fb["proxies"] = seq;
            fb["url"] = delay_url;
            fb["interval"] = 180;
            fb["max-failed-times"] = 3;
            fb["lazy"] = true;
            proxy_groups.push_back(fb);
        }
    }

    auto prepend_to_primary_select = [&](std::string_view member_name) {
        if (member_name.empty()) return;
        for (size_t i = 0; i < proxy_groups.size(); ++i) {
            YAML::Node grp = proxy_groups[i];
            if (!grp.IsMap()) continue;
            const std::string gtype = domain::to_lower_ascii(node_scalar_str(find_map_ci(grp, "type")));
            const std::string gname = node_scalar_str(find_map_ci(grp, "name"));
            if (gtype != "select" || gname == kStickyGroupName || gname == "GLOBAL" || gname.starts_with("__cclash_")) {
                continue;
            }
            const YAML::Node existing = find_map_ci(grp, "proxies");
            if (!existing || !existing.IsSequence()) continue;
            bool already = false;
            for (const auto& m : existing) {
                if (m.IsScalar() && m.Scalar() == member_name) {
                    already = true;
                    break;
                }
            }
            if (!already) {
                YAML::Node updated(YAML::NodeType::Sequence);
                updated.push_back(std::string(member_name));
                for (const auto& m : existing) updated.push_back(m);
                remove_map_ci(grp, "proxies");
                grp["proxies"] = updated;
            }
            break;
        }
    };

    prepend_to_primary_select(synthesized_failover_name);

    // 8. Multi-Level Fixed Region Lock:
    //    - Entry 1: Managed `固定地区` group (CurrentSub vs CrossSub, FailoverOnly vs AutoFastest, StrictBlock vs FallbackOther)
    //    - Entry 2: Hidden `__cclash_primary_lock__` prepended into primary selector when `primary_locked_region` is set
    auto normalize_region_key = [](std::string_view raw) -> std::string {
        std::string s = domain::trim_copy(raw);
        for (char& ch : s) {
            if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
        }
        if (s == "UK") return "GB";
        return s;
    };

    auto effective_scope = settings.region_lock_scope;
    if (effective_scope != domain::RegionLockScope::Off &&
        !all_real_nodes.empty()) {
        std::vector<std::string> candidate_nodes;
        if (effective_scope == domain::RegionLockScope::CrossSubscription) {
            candidate_nodes.reserve(primary_real_nodes.size() + backup_real_nodes.size());
            candidate_nodes.insert(candidate_nodes.end(), primary_real_nodes.begin(), primary_real_nodes.end());
            candidate_nodes.insert(candidate_nodes.end(), backup_real_nodes.begin(), backup_real_nodes.end());
        } else {
            candidate_nodes = primary_real_nodes.empty() ? all_real_nodes : primary_real_nodes;
        }

        auto collect_region_nodes = [&](std::string_view target_reg_norm) {
            std::vector<std::string> matched;
            for (const auto& n : candidate_nodes) {
                const std::string nr = normalize_region_key(domain::classify_region(n));
                if (!nr.empty() && nr == target_reg_norm) {
                    matched.push_back(n);
                }
            }
            return matched;
        };

        auto build_region_lock_group = [&](std::string_view group_name,
                                           bool hidden,
                                           std::string_view target_reg_norm,
                                           const std::vector<std::string>& matched_nodes) {
            YAML::Node sg(YAML::NodeType::Map);
            sg["name"] = std::string(group_name);
            if (hidden) sg["hidden"] = true;
            YAML::Node seq(YAML::NodeType::Sequence);
            for (const auto& n : matched_nodes) seq.push_back(n);
            if (settings.region_lock_exhausted == domain::RegionLockExhaustedPolicy::StrictBlock) {
                seq.push_back("REJECT");
            } else {
                for (const auto& n : candidate_nodes) {
                    const std::string nr = normalize_region_key(domain::classify_region(n));
                    if (nr == target_reg_norm) continue;
                    if (nr == "CN" || nr == "RU") continue;
                    seq.push_back(n);
                }
                if (seq.size() == 0) {
                    seq.push_back("DIRECT");
                }
            }
            sg["proxies"] = seq;
            if (settings.region_lock_switch == domain::RegionLockSwitchMode::AutoFastest) {
                sg["type"] = "url-test";
                sg["tolerance"] = static_cast<int>(tolerance_ms);
            } else {
                sg["type"] = "fallback";
            }
            sg["url"] = delay_url;
            sg["interval"] = 300;
            sg["max-failed-times"] = 3;
            sg["lazy"] = true;
            return sg;
        };

        // Entry 1: `固定地区`
        if (!has_group(kStickyGroupName)) {
            std::string target_reg;
            std::vector<std::string> matched;

            if (!domain::trim_sv(settings.sticky_target_region).empty()) {
                const std::string want = normalize_region_key(settings.sticky_target_region);
                auto m = collect_region_nodes(want);
                if (!m.empty()) {
                    target_reg = want;
                    matched = std::move(m);
                }
            }
            if (matched.empty()) {
                const auto allowed = parse_allowed_region_codes(settings.sticky_allowed_regions);
                for (const auto& reg : allowed) {
                    const std::string r = normalize_region_key(reg);
                    if (r == "CN" || r == "RU") continue;
                    auto m = collect_region_nodes(r);
                    if (!m.empty()) {
                        target_reg = r;
                        matched = std::move(m);
                        break;
                    }
                }
            }
            if (matched.empty()) {
                for (const auto& n : candidate_nodes) {
                    const std::string r = normalize_region_key(domain::classify_region(n));
                    if (!r.empty() && r != "CN" && r != "RU") {
                        target_reg = r;
                        matched = collect_region_nodes(r);
                        break;
                    }
                }
            }
            if (matched.empty() && !candidate_nodes.empty()) {
                const std::string r = normalize_region_key(domain::classify_region(candidate_nodes.front()));
                if (!r.empty()) {
                    target_reg = r;
                    matched = collect_region_nodes(r);
                } else {
                    matched = candidate_nodes;
                }
            }

            proxy_groups.push_back(build_region_lock_group(kStickyGroupName, false, target_reg, matched));
        }

        // Entry 2: Quick Region Lock on Primary Selector (`__cclash_primary_lock__`)
        if (!domain::trim_sv(settings.primary_locked_region).empty() && !has_group(kPrimaryLockGroupName)) {
            const std::string want = normalize_region_key(settings.primary_locked_region);
            auto matched = collect_region_nodes(want);
            if (!matched.empty()) {
                proxy_groups.push_back(build_region_lock_group(kPrimaryLockGroupName, true, want, matched));
                prepend_to_primary_select(kPrimaryLockGroupName);
            }
        }
    }

    // 8.5. Prune dangling proxy-group members against valid target set
    ankerl::unordered_dense::set<std::string> valid_targets{
        "DIRECT", "REJECT", "REJECT-DROP", "PASS", "COMPATIBLE", "GLOBAL"
    };
    for (const auto& p : proxies) {
        if (!p.IsMap()) continue;
        const std::string n = node_scalar_str(find_map_ci(p, "name"));
        if (!n.empty()) valid_targets.insert(n);
    }
    for (const auto& g : proxy_groups) {
        if (!g.IsMap()) continue;
        const std::string n = node_scalar_str(find_map_ci(g, "name"));
        if (!n.empty()) valid_targets.insert(n);
    }

    for (size_t i = 0; i < proxy_groups.size(); ++i) {
        YAML::Node grp = proxy_groups[i];
        if (!grp.IsMap()) continue;
        const std::string gname = node_scalar_str(find_map_ci(grp, "name"));
        const YAML::Node use_node = find_map_ci(grp, "use");
        const bool has_use = (use_node && ((use_node.IsSequence() && use_node.size() > 0) ||
                                           (use_node.IsScalar() && !domain::trim_sv(use_node.Scalar()).empty())));
        const bool has_include_all = is_truthy_yaml_scalar(find_map_ci(grp, "include-all")) ||
                                     is_truthy_yaml_scalar(find_map_ci(grp, "include-all-proxies")) ||
                                     is_truthy_yaml_scalar(find_map_ci(grp, "include-all-providers"));
        if (has_use || has_include_all) continue;

        const YAML::Node members = find_map_ci(grp, "proxies");
        YAML::Node filtered(YAML::NodeType::Sequence);
        ankerl::unordered_dense::set<std::string> seen_members;
        if (members && members.IsSequence()) {
            for (const auto& m : members) {
                if (!m.IsScalar()) continue;
                std::string mn = domain::trim_copy(m.Scalar());
                if (mn.empty() || mn == gname) continue;
                if (valid_targets.contains(mn) && seen_members.insert(mn).second) {
                    filtered.push_back(mn);
                }
            }
        }
        if (filtered.size() == 0) {
            filtered.push_back("DIRECT");
        }
        remove_map_ci(grp, "proxies");
        grp["proxies"] = filtered;
    }

    // 9. Resolve available proxy groups AFTER override & fusion/sticky group synthesis
    const std::vector<std::string> available_groups = extract_proxy_groups_from_root(root);
    const std::string fallback_primary_group = primary_selectable_group(available_groups);
    const std::string rule_fallback_target =
        (!fallback_primary_group.empty() && valid_targets.contains(fallback_primary_group))
            ? fallback_primary_group
            : std::string("DIRECT");

    // 10. 3-Stage Rule Pipeline:
    //     (0) TUN Scope Gate -> (Stage 1) Custom Rules -> (Stage 2) 28 Built-in Atomic Rule Packs
    //     -> (Stage 3) Subscription Native Rules (or Clean Baseline Tail when disabled)
    std::vector<std::string> injected_rules;

    // Android's VpnService already selects the packages entering the tunnel.
    // A mixed allowlist needs app OR CIDR, so only that case delegates both
    // predicates to Mihomo. A second package filter would turn OR into AND.
    const bool android = platform == domain::TargetPlatform::Android;
    const bool android_cidr_allowlist = android && settings.tun_scope_mode == domain::TunScopeMode::Whitelist &&
        AndroidTunScope::mode_for(settings) == domain::TunScopeMode::Global;
    if (settings.tun_scope_mode != domain::TunScopeMode::Global) {
        std::vector<std::string> clauses;
        clauses.reserve(settings.tun_scope_entries.size());
        for (const auto& entry : settings.tun_scope_entries) {
            const std::string_view val = domain::trim_sv(entry.value);
            if (val.empty()) continue;
            if (entry.kind == domain::TunScopeEntryKind::Process) {
                if (android && !android_cidr_allowlist) continue;
                clauses.push_back(std::format("(PROCESS-NAME,{})", val));
            } else {
                const char* rtype = (val.find(':') != std::string_view::npos) ? "IP-CIDR6" : "IP-CIDR";
                clauses.push_back(std::format("({},{},no-resolve)", rtype, val));
            }
        }

        auto join_or = [&]() -> std::string {
            std::string expr = "(OR,(";
            for (size_t i = 0; i < clauses.size(); ++i) {
                if (i > 0) expr.push_back(',');
                expr.append(clauses[i]);
            }
            expr.append("))");
            return expr;
        };

        if (settings.tun_scope_mode == domain::TunScopeMode::Blacklist) {
            if (clauses.size() == 1) {
                injected_rules.push_back(std::format("AND,((IN-TYPE,TUN),{}),DIRECT", clauses[0]));
            } else if (clauses.size() >= 2) {
                injected_rules.push_back(std::format("AND,((IN-TYPE,TUN),{}),DIRECT", join_or()));
            }
        } else if (settings.tun_scope_mode == domain::TunScopeMode::Whitelist && (!android || android_cidr_allowlist)) {
            if (clauses.empty()) {
                injected_rules.emplace_back("IN-TYPE,TUN,DIRECT");
            } else if (clauses.size() == 1) {
                injected_rules.push_back(std::format("AND,((IN-TYPE,TUN),(NOT,({}))),DIRECT", clauses[0]));
            } else {
                injected_rules.push_back(std::format("AND,((IN-TYPE,TUN),(NOT,({}))),DIRECT", join_or()));
            }
        }
    }

    // (Stage 1) Enabled Custom Priority Rules with Dangling Policy Auto-Remap
    if (settings.custom_rules_enabled) {
        for (const auto& r : settings.custom_rules) {
            if (!r.enabled || domain::trim_sv(r.payload).empty() || domain::trim_sv(r.policy).empty()) continue;
            domain::CustomRule effective = r;
            const std::string pol = domain::trim_copy(r.policy);
            if (pol != "DIRECT" && pol != "REJECT" && pol != "REJECT-DROP" && pol != "PASS") {
                const bool exists =
                    std::find(available_groups.begin(), available_groups.end(), pol) != available_groups.end();
                if (!exists) {
                    effective.policy = fallback_primary_group;
                }
            }
            injected_rules.push_back(effective.to_clash_rule_line());
        }
    }

    // (Stage 2) 28 Built-in Atomic Rule Packs in strict Tier 2 -> Tier 6 synthesis_order
    if (settings.builtin_rules_enabled) {
        const bool any_proxy_pack = std::any_of(
            normalized_packs.begin(), normalized_packs.end(),
            [](const domain::RulePackConfig& p) { return p.mode == domain::RulePackMode::Proxy; });
        if (any_proxy_pack && !lan_private_direct) {
            injected_rules.emplace_back("GEOSITE,private,DIRECT");
            injected_rules.emplace_back("GEOIP,private,DIRECT,no-resolve");
        }

        struct OrderedPack {
            uint8_t order;
            const domain::RulePackConfig* cfg;
        };
        std::vector<OrderedPack> ordered;
        ordered.reserve(normalized_packs.size());
        for (const auto& pack : normalized_packs) {
            if (pack.mode == domain::RulePackMode::Off) continue;
            const auto* meta = domain::find_builtin_rule_pack(pack.id);
            ordered.push_back(OrderedPack{meta ? meta->synthesis_order : static_cast<uint8_t>(255), &pack});
        }
        std::stable_sort(ordered.begin(), ordered.end(), [](const OrderedPack& a, const OrderedPack& b) {
            return a.order < b.order;
        });

        for (const auto& item : ordered) {
            const auto& pack = *item.cfg;
            const std::string pol = resolve_rule_pack_target_policy(
                pack.id, pack.mode, pack.policy_override, available_groups);
            auto lines = domain::emit_builtin_pack_clash_lines(pack.id, pack.mode, pol, platform);
            injected_rules.insert(
                injected_rules.end(),
                std::make_move_iterator(lines.begin()),
                std::make_move_iterator(lines.end()));
        }
    }

    // (Stage 3) Subscription Native Rules OR Clean Baseline Tail (strips rule-providers when disabled)
    YAML::Node combined_rules(YAML::NodeType::Sequence);
    for (const auto& rl : injected_rules) {
        combined_rules.push_back(rl);
    }
    if (settings.subscription_rules_enabled) {
        const YAML::Node existing_rules = find_map_ci(root, "rules");
        if (existing_rules && existing_rules.IsSequence()) {
            for (const auto& elem : existing_rules) {
                if (!elem.IsScalar()) continue;
                if (auto sanitized = sanitize_subscription_rule_line(
                        elem.Scalar(), valid_targets, rule_fallback_target)) {
                    combined_rules.push_back(*sanitized);
                }
            }
        }
    } else {
        remove_map_ci(root, "rule-providers");
        combined_rules.push_back("GEOSITE,private,DIRECT");
        combined_rules.push_back("GEOIP,private,DIRECT,no-resolve");
        combined_rules.push_back("GEOSITE,cn,DIRECT");
        combined_rules.push_back("GEOIP,cn,DIRECT,no-resolve");
        combined_rules.push_back(std::format("MATCH,{}", fallback_primary_group));
    }
    if (combined_rules.size() == 0) {
        combined_rules.push_back(std::format("MATCH,{}", fallback_primary_group));
    }
    remove_map_ci(root, "rules");
    root["rules"] = combined_rules;

    // 12. Emit deterministic controlled header + yaml-cpp serialized AST body
    std::vector<std::string> tun_cidrs;
    bool all_entries_are_cidr = !settings.tun_scope_entries.empty();
    for (const auto& e : settings.tun_scope_entries) {
        const std::string_view val = domain::trim_sv(e.value);
        if (val.empty()) continue;
        if (e.kind == domain::TunScopeEntryKind::Cidr) {
            tun_cidrs.emplace_back(val);
        } else {
            all_entries_are_cidr = false;
        }
    }

    const bool emit_whitelist_route_addr =
        (settings.tun_scope_mode == domain::TunScopeMode::Whitelist && all_entries_are_cidr && !tun_cidrs.empty());

    std::vector<std::string> route_exclude_cidrs;
    if (settings.tun_scope_mode == domain::TunScopeMode::Blacklist) {
        route_exclude_cidrs = tun_cidrs;
    }
    if (mesh_vpn_direct && !emit_whitelist_route_addr) {
        for (const char* tailscale_cidr : {"100.64.0.0/10", "fd7a:115c:a1e0::/48"}) {
            if (std::find(route_exclude_cidrs.begin(), route_exclude_cidrs.end(), tailscale_cidr) ==
                route_exclude_cidrs.end()) {
                route_exclude_cidrs.emplace_back(tailscale_cidr);
            }
        }
    }

    auto out = KernelConfigSummary::from_settings(settings).yaml_header();
    out.reserve(profile_yaml.size() + settings.yaml_override.size() + 2560);
    out += "  auto-route: true\n";
    out += "  auto-detect-interface: true\n";
    out += "  dns-hijack:\n";
    out += "    - any:53\n";
    out += "    - tcp://any:53\n";
    if (emit_whitelist_route_addr) {
        out += "  route-address:\n";
        for (const auto& cidr : tun_cidrs) {
            out += std::format("    - {}\n", cidr);
        }
    } else if (!route_exclude_cidrs.empty()) {
        out += "  route-exclude-address:\n";
        for (const auto& cidr : route_exclude_cidrs) {
            out += std::format("    - {}\n", cidr);
        }
    }
    out += std::format("ipv6: {}\n", settings.ipv6_enabled ? "true" : "false");
    // Mihomo removed the top-level fingerprint field. An explicit default
    // applies only to inline TLS nodes without their own transport choice.
    const auto& fingerprint = settings.global_client_fingerprint;
    if (fingerprint != "none" && !fingerprint.empty()) {
        for (auto node : proxies) {
            if (!node.IsMap() || !find_map_ci(node, "client-fingerprint").IsNull()) continue;
            const auto type = domain::to_lower_ascii(node_scalar_str(find_map_ci(node, "type")));
            if (type == "trojan" || ((type == "vless" || type == "vmess") &&
                                     domain::iequals(node_scalar_str(find_map_ci(node, "tls")), "true"))) {
                node["client-fingerprint"] = fingerprint;
            }
        }
    }
    out += std::format("unified-delay: {}\n", settings.unified_delay ? "true" : "false");
    out += std::format("external-controller: \"{}\"\n", yaml_escape_double_quoted(controller_addr));
    out += std::format("secret: \"{}\"\n", yaml_escape_double_quoted(secret));
    if (settings.sniffer_enabled) {
        out += "sniffer:\n";
        out += "  enable: true\n";
        out += "  force-dns-mapping: true\n";
        out += "  parse-pure-ip: true\n";
        out += "  sniff:\n";
        out += "    HTTP:\n";
        out += "      ports: [80, 8080-8880]\n";
        out += "      override-destination: true\n";
        out += "    TLS:\n";
        out += "      ports: [443, 8443]\n";
        out += "    QUIC:\n";
        out += "      ports: [443, 8443]\n";
    }
    out += "\n";

    if (root && root.IsMap() && root.size() > 0) {
        YAML::Emitter emitter;
        emitter.SetIndent(2);
        emitter.SetMapFormat(YAML::Block);
        emitter.SetSeqFormat(YAML::Block);
        emitter << root;
        out.append(emitter.c_str(), emitter.size());
        if (!out.empty() && out.back() != '\n') {
            out.push_back('\n');
        }
    }
    return out;
}

std::string percent_decode_utf8(std::string_view input) {
    std::string out;
    out.reserve(input.size());
    for (size_t i = 0; i < input.size();) {
        if (input[i] == '%' && i + 2 < input.size()) {
            const auto hi = hex_val(input[i + 1]);
            const auto lo = hex_val(input[i + 2]);
            if (hi && lo) {
                out.push_back(static_cast<char>((*hi << 4) | *lo));
                i += 3;
                continue;
            }
        }
        out.push_back(input[i]);
        ++i;
    }
    return out;
}

std::optional<std::pair<std::optional<std::string>, std::string>> parse_clash_deep_link(
    std::string_view raw) {
    const std::string_view trimmed = domain::trim_sv(raw);
    if (!domain::istarts_with(trimmed, "clash://") && !domain::istarts_with(trimmed, "mihomo://")) {
        return std::nullopt;
    }
    const auto qpos = trimmed.find('?');
    if (qpos == std::string_view::npos) return std::nullopt;
    const std::string_view query = trimmed.substr(qpos + 1);

    std::optional<std::string> url;
    std::optional<std::string> name;

    size_t pos = 0;
    while (pos <= query.size()) {
        const size_t amp = query.find('&', pos);
        const std::string_view pair =
            (amp == std::string_view::npos) ? query.substr(pos) : query.substr(pos, amp - pos);
        if (const auto eq = pair.find('='); eq != std::string_view::npos) {
            const std::string_view key = domain::trim_sv(pair.substr(0, eq));
            const std::string_view raw_val = pair.substr(eq + 1);
            std::string val = domain::trim_copy(url_decode_query_val(raw_val));
            if (!val.empty()) {
                if (domain::iequals(key, "url")) url = std::move(val);
                else if (domain::iequals(key, "name")) name = std::move(val);
            }
        }
        if (amp == std::string_view::npos) break;
        pos = amp + 1;
    }

    if (!url) return std::nullopt;
    if (!url->starts_with("http://") && !url->starts_with("https://")) {
        return std::nullopt;
    }
    return std::make_pair(std::move(name), std::move(*url));
}

std::string extract_profile_name(
    std::optional<std::string_view> content_disposition,
    std::string_view url) {
    if (content_disposition) {
        if (auto parsed = parse_content_disposition_filename(*content_disposition)) {
            std::string stripped = strip_yaml_extension(*parsed);
            if (!stripped.empty()) return stripped;
        }
    }
    std::string_view trimmed = domain::trim_sv(url);
    if (domain::istarts_with(trimmed, "https://")) trimmed.remove_prefix(8);
    else if (domain::istarts_with(trimmed, "http://")) trimmed.remove_prefix(7);
    const auto slash = trimmed.find('/');
    const std::string_view host_part =
        (slash == std::string_view::npos) ? trimmed : trimmed.substr(0, slash);
    const auto colon = host_part.find(':');
    const std::string_view host_only =
        domain::trim_sv((colon == std::string_view::npos) ? host_part : host_part.substr(0, colon));
    if (!host_only.empty()) return std::string(host_only);
    return "Subscription";
}

} // namespace cclash::engine
