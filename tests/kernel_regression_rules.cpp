import cclash.core;
import std;
#include "kernel_regression_helpers.hpp"

namespace kernel_regression {

struct YamlParityCase {
    std::string name;
    std::string yaml;
    bool expect_valid = true;
};

struct Gate1Result {
    int total_rule_vectors = 0;
    int rule_divergences = 0;
    int builtin_packs_covered = 0;
    int total_yaml_cases = 0;
    int yaml_parity_matches = 0;
    bool passed = false;
};

std::string build_gate1_fused_yaml();
std::vector<YamlParityCase> build_gate1_yaml_cases(const std::string& fused_yaml);

namespace {
using namespace cclash::domain;
using namespace cclash::engine;

std::string sample_ip_from_cidr(std::string_view cidr) {
    const auto slash = cidr.find('/');
    const std::string base(slash == std::string_view::npos ? cidr : cidr.substr(0, slash));
    if (base.contains(':')) return base.ends_with("::") ? base + "1" : base;
    const auto dot = base.rfind('.');
    if (dot != std::string::npos && base.ends_with(".0")) return base.substr(0, dot + 1) + "1";
    return base;
}

std::string oracle_resolve_target(const cproxy::KernelPlan& plan,
                                  const std::map<std::string, std::string>& selected,
                                  const std::string& target, int depth = 0) {
    if (depth > 16) return "REJECT";
    if (target == "DIRECT" || target == "REJECT") return target;
    if (auto it = selected.find(target); it != selected.end())
        return oracle_resolve_target(plan, selected, it->second, depth + 1);
    for (const auto& p : plan.proxies) if (p.name == target) return p.name;
    return "REJECT";
}

bool ascii_ieq(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (std::size_t i = 0; i < a.size(); ++i) {
        char ca = a[i], cb = b[i];
        if (ca >= 'A' && ca <= 'Z') ca = static_cast<char>(ca + 32);
        if (cb >= 'A' && cb <= 'Z') cb = static_cast<char>(cb + 32);
        if (ca != cb) return false;
    }
    return true;
}

std::string lower_str(std::string_view s) {
    std::string out(s);
    for (char& c : out) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return out;
}

bool match_cidr_v4(std::string_view ip_s, std::string_view cidr_s) {
    const auto slash = cidr_s.find('/');
    if (slash == std::string_view::npos) return false;
    in_addr ip{}, net{};
    const std::string ips(ip_s), nets(cidr_s.substr(0, slash));
    if (inet_pton(AF_INET, ips.c_str(), &ip) != 1 || inet_pton(AF_INET, nets.c_str(), &net) != 1)
        return false;
    const int bits = std::stoi(std::string(cidr_s.substr(slash + 1)));
    const std::uint32_t mask = bits == 0 ? 0u : (~0u << (32 - bits));
    return (ntohl(ip.s_addr) & mask) == (ntohl(net.s_addr) & mask);
}

bool match_cidr_v6(std::string_view ip_s, std::string_view cidr_s) {
    const auto slash = cidr_s.find('/');
    if (slash == std::string_view::npos) return false;
    in6_addr ip{}, net{};
    const std::string ips(ip_s), nets(cidr_s.substr(0, slash));
    if (inet_pton(AF_INET6, ips.c_str(), &ip) != 1 || inet_pton(AF_INET6, nets.c_str(), &net) != 1)
        return false;
    int bits = std::stoi(std::string(cidr_s.substr(slash + 1)));
    for (int i = 0; i < 16 && bits > 0; ++i) {
        const int take = std::min(bits, 8);
        const std::uint8_t mask = static_cast<std::uint8_t>(0xFFu << (8 - take));
        if ((ip.s6_addr[i] & mask) != (net.s6_addr[i] & mask)) return false;
        bits -= take;
    }
    return true;
}

std::string oracle_route(const cproxy::KernelPlan& plan, cproxy::ProxyMode mode,
                         const std::map<std::string, std::string>& selected,
                         const cproxy::ConnectionTuple& c,
                         const cproxy::GeoIPDatabase& geoip,
                         const cproxy::GeoSiteDatabase& geosite) {
    if (mode == cproxy::ProxyMode::Direct) return "DIRECT";
    if (mode == cproxy::ProxyMode::Global) {
        if (selected.contains("GLOBAL")) return oracle_resolve_target(plan, selected, "GLOBAL");
        if (!plan.groups.empty()) return oracle_resolve_target(plan, selected, plan.groups.front().name);
        return "DIRECT";
    }
    std::string host = lower_str(c.host);
    while (!host.empty() && host.back() == '.') host.pop_back();
    for (const auto& r : plan.rules) {
        bool hit = false;
        using enum cproxy::RuleType;
        switch (r.type) {
        case Domain: hit = !host.empty() && host == lower_str(r.value); break;
        case DomainSuffix: {
            const auto suf = lower_str(r.value);
            hit = !host.empty() && (host == suf ||
                (host.size() > suf.size() && host.ends_with(suf) &&
                 host[host.size() - suf.size() - 1] == '.'));
            break;
        }
        case DomainKeyword: hit = !host.empty() && host.contains(lower_str(r.value)); break;
        case IpCidr: hit = !c.dst_ip.empty() && match_cidr_v4(c.dst_ip, r.value); break;
        case IpCidr6: hit = !c.dst_ip.empty() && match_cidr_v6(c.dst_ip, r.value); break;
        case SrcIpCidr:
            hit = !c.src_ip.empty() && (r.value.contains(':') ? match_cidr_v6(c.src_ip, r.value)
                                                              : match_cidr_v4(c.src_ip, r.value));
            break;
        case DstPort: hit = c.dst_port != 0 && std::to_string(c.dst_port) == r.value; break;
        case ProcessName: hit = !c.process_name.empty() && ascii_ieq(c.process_name, r.value); break;
        case GeoSite: hit = !host.empty() && geosite.matches(host, r.value); break;
        case GeoIP: hit = !c.dst_ip.empty() && geoip.matches(c.dst_ip, r.value); break;
        case Match: hit = true; break;
        case InType: case And: case Or: case Not: hit = false; break;
        }
        if (hit) return oracle_resolve_target(plan, selected, r.target);
    }
    return "DIRECT";
}
} // namespace

Gate1Result run_gate1_config_and_rule_parity() {
    Gate1Result res;
    const auto geoip_path = find_core_asset("geoip.metadb");
    const auto geosite_path = find_core_asset("geosite.dat");
    const auto geo_dir = geoip_path.parent_path();

    auto geoip = cproxy::GeoIPDatabase::load(geoip_path);
    auto geosite = cproxy::GeoSiteDatabase::load(geosite_path);
    if (!geoip || !geosite) throw std::runtime_error("Failed to load real GeoDB for Gate 1");

    const std::string fused_yaml = build_gate1_fused_yaml();
    const auto yaml_cases = build_gate1_yaml_cases(fused_yaml);

    res.total_yaml_cases = static_cast<int>(yaml_cases.size());
    for (const auto& yc : yaml_cases) {
        const auto c_res = cproxy::ProxyKernel::test_config(yc.yaml);
        if (c_res.has_value() != yc.expect_valid) {
            throw std::runtime_error(std::format(
                "Gate1 YAML '{}' mismatch: expect={} cproxy={}({})",
                yc.name, yc.expect_valid, c_res.has_value(), c_res ? "ok" : c_res.error()));
        }
        ++res.yaml_parity_matches;
    }

    cproxy::ProxyKernel kernel;
    if (auto ok = kernel.load_geodata(geo_dir); !ok)
        throw std::runtime_error("load_geodata failed: " + ok.error());
    if (auto ok = kernel.start(fused_yaml); !ok)
        throw std::runtime_error("kernel.start(fused_yaml) failed: " + ok.error());
    auto plan = kernel.active_plan();
    if (!plan) throw std::runtime_error("active_plan null");

    std::map<std::string, std::string> selected;
    for (const auto& g : kernel.query_groups()) selected[g.name] = g.selected;

    std::vector<cproxy::ConnectionTuple> vectors;
    vectors.reserve(300);

    const auto packs = builtin_rule_packs();
    res.builtin_packs_covered = static_cast<int>(packs.size());
    for (const auto& meta : packs) {
        for (const auto& e : builtin_pack_entries(meta.id)) {
            cproxy::ConnectionTuple t;
            t.dst_port = 443;
            if (e.rule_type == "DOMAIN") t.host = std::string(e.payload);
            else if (e.rule_type == "DOMAIN-SUFFIX") t.host = "sub." + std::string(e.payload);
            else if (e.rule_type == "PROCESS-NAME") { t.process_name = std::string(e.payload); t.host = "proc-probe.invalid"; }
            else if (e.rule_type == "IP-CIDR" || e.rule_type == "IP-CIDR6") t.dst_ip = sample_ip_from_cidr(e.payload);
            else if (e.rule_type == "GEOSITE") {
                if (e.payload == "openai") t.host = "api.openai.com";
                else if (e.payload == "github") t.host = "github.com";
                else if (e.payload == "google") t.host = "www.google.com";
                else if (e.payload == "youtube") t.host = "www.youtube.com";
                else if (e.payload == "bilibili") t.host = "www.bilibili.com";
                else if (e.payload == "cnki") t.host = "www.cnki.net";
                else if (e.payload == "tencent") t.host = "www.qq.com";
                else if (e.payload == "private") t.host = "localhost";
                else continue;
            } else if (e.rule_type == "GEOIP") {
                if (e.payload == "private") t.dst_ip = "192.168.1.5";
                else if (e.payload == "cn") t.dst_ip = "223.5.5.5";
                else if (e.payload == "google") t.dst_ip = "8.8.8.8";
                else continue;
            } else continue;
            vectors.push_back(std::move(t));
        }
    }

    auto push_h = [&](std::string h, std::uint16_t dp = 443) {
        cproxy::ConnectionTuple t; t.host = std::move(h); t.dst_port = dp; vectors.push_back(std::move(t));
    };
    push_h("exact.blocked.test");
    push_h("EXACT.BLOCKED.TEST.");
    push_h("app.intranet-kw.corp.net");
    push_h("not-blocked-exact.test");
    push_h("mdns.query.test", 5353);
    { cproxy::ConnectionTuple t; t.src_ip = "10.99.42.7"; t.host = "src-cidr.test"; t.dst_port = 80; vectors.push_back(t); }
    { cproxy::ConnectionTuple t; t.dst_ip = "203.0.113.77"; t.dst_port = 443; vectors.push_back(t); }
    { cproxy::ConnectionTuple t; t.dst_ip = "2001:db8:cafe::42"; t.dst_port = 443; vectors.push_back(t); }
    { cproxy::ConnectionTuple t; t.dst_ip = "223.5.5.5"; t.dst_port = 443; vectors.push_back(t); }
    { cproxy::ConnectionTuple t; t.dst_ip = "8.8.8.8"; t.dst_port = 53; vectors.push_back(t); }
    { cproxy::ConnectionTuple t; t.dst_ip = "192.168.50.10"; t.dst_port = 80; vectors.push_back(t); }
    for (int i = 0; i < 40; ++i)
        push_h(std::format("random-match-{}.unlisted-domain.example", i), static_cast<std::uint16_t>(1000 + i));

    auto verify_mode = [&](cproxy::ProxyMode m) {
        if (!kernel.set_mode(m)) throw std::runtime_error("set_mode failed");
        for (std::size_t i = 0; i < vectors.size(); ++i) {
            const auto v = kernel.route(vectors[i]);
            const auto exp = oracle_route(*plan, m, selected, vectors[i], *geoip, *geosite);
            ++res.total_rule_vectors;
            if (v.resolved_node != exp) ++res.rule_divergences;
        }
    };

    verify_mode(cproxy::ProxyMode::Rule);
    verify_mode(cproxy::ProxyMode::Global);
    verify_mode(cproxy::ProxyMode::Direct);

    kernel.stop();
    res.passed = (res.total_rule_vectors >= 500 && res.rule_divergences == 0 &&
                  res.builtin_packs_covered >= 28 &&
                  res.yaml_parity_matches == res.total_yaml_cases && res.total_yaml_cases == 12);
    return res;
}

} // namespace kernel_regression
