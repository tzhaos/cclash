import cclash.core;
import std;
#include "kernel_regression_helpers.hpp"

namespace kernel_regression {

struct YamlParityCase {
    std::string name;
    std::string yaml;
    bool expect_valid = true;
};

namespace {
using namespace cclash::domain;
using namespace cclash::engine;

constexpr std::string_view kAirportBase = R"yaml(
proxies:
  - {name: "HK-01", type: ss, server: 1.1.1.1, port: 443, cipher: aes-256-gcm, password: "p1", udp: true}
  - {name: "US-01", type: trojan, server: 2.2.2.2, port: 443, password: "p2", sni: "us.example.com", udp: true}
  - {name: "JP-01", type: vless, server: 3.3.3.3, port: 443, uuid: "11111111-2222-3333-4444-555555555555", tls: true}
proxy-groups:
  - name: "Proxy"
    type: select
    proxies: ["HK-01", "US-01", "JP-01", "DIRECT"]
rules:
  - DOMAIN-SUFFIX,example.org,Proxy
  - MATCH,Proxy
)yaml";

constexpr std::string_view kBackupAirport = R"yaml(
proxies:
  - {name: "SG-BK-01", type: ss, server: 4.4.4.4, port: 443, cipher: aes-256-gcm, password: "bk"}
proxy-groups:
  - name: "Backup"
    type: select
    proxies: ["SG-BK-01"]
rules:
  - MATCH,Backup
)yaml";
} // namespace

std::string build_gate1_fused_yaml() {
    AppSettings s;
    s.builtin_rules_enabled = true;
    s.custom_rules_enabled = true;
    s.subscription_rules_enabled = true;
    s.rule_packs = default_rule_pack_configs();
    for (auto& p : s.rule_packs) {
        if (p.mode == RulePackMode::Off) p.mode = RulePackMode::Direct;
    }
    s.multi_sub_fusion_enabled = true;
    s.auto_failover_backup = true;
    s.region_lock_scope = RegionLockScope::CurrentSubscription;
    s.region_lock_switch = RegionLockSwitchMode::FailoverOnly;
    s.region_lock_exhausted = RegionLockExhaustedPolicy::StrictBlock;
    s.sticky_target_region = "US";
    s.custom_rules = {
        {"DOMAIN", "exact.blocked.test", "REJECT", true},
        {"DOMAIN-KEYWORD", "intranet-kw", "DIRECT", true},
        {"DST-PORT", "5353", "DIRECT", true},
        {"SRC-IP-CIDR", "10.99.0.0/16", "DIRECT", true},
        {"IP-CIDR", "203.0.113.0/24", "Proxy", true},
        {"IP-CIDR6", "2001:db8:cafe::/48", "Proxy", true},
    };
    std::vector<SubscriptionSource> extras = {{
        "bk1", "BackupSub", SubscriptionFusionRole::Backup, std::string(kBackupAirport), false}};
    return synthesize_runtime_yaml(kAirportBase, s, "127.0.0.1:0", "k4b", extras);
}

std::vector<YamlParityCase> build_gate1_yaml_cases(const std::string& fused_yaml) {
    return {
        {"01_ss_aead", R"yaml(
mode: rule
mixed-port: 0
proxies:
  - {name: "SS-GCM", type: ss, server: 1.1.1.1, port: 443, cipher: aes-256-gcm, password: "secret", udp: true}
  - {name: "SS-CHACHA", type: ss, server: 1.1.1.2, port: 8443, cipher: chacha20-ietf-poly1305, password: "secret", udp: true}
proxy-groups:
  - {name: "Proxy", type: select, proxies: ["SS-GCM", "SS-CHACHA", "DIRECT"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"02_ss2022", R"yaml(
mode: rule
proxies:
  - {name: "SS22-128", type: ss, server: 1.1.1.3, port: 443, cipher: 2022-blake3-aes-128-gcm, password: "AAAAAAAAAAAAAAAAAAAAAA==", udp: true}
  - {name: "SS22-256", type: ss, server: 1.1.1.4, port: 443, cipher: 2022-blake3-aes-256-gcm, password: "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=", udp: true}
proxy-groups:
  - {name: "Proxy", type: url-test, url: "https://www.gstatic.com/generate_204", interval: 300, proxies: ["SS22-128", "SS22-256"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"03_trojan_tls_ws", R"yaml(
mode: rule
proxies:
  - {name: "TR-TLS", type: trojan, server: tr.example.com, port: 443, password: "pw", sni: tr.example.com, udp: true, alpn: [h2, http/1.1]}
  - {name: "TR-WS", type: trojan, server: tr2.example.com, port: 443, password: "pw", network: ws, ws-opts: {path: "/ws", headers: {Host: "tr2.example.com"}}}
proxy-groups:
  - {name: "Proxy", type: select, proxies: ["TR-TLS", "TR-WS"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"04_vmess_aead_ws", R"yaml(
mode: rule
proxies:
  - {name: "VM-TCP", type: vmess, server: vm.example.com, port: 443, uuid: "11111111-2222-3333-4444-555555555555", alterId: 0, cipher: auto, tls: true}
  - {name: "VM-WS", type: vmess, server: vm2.example.com, port: 443, uuid: "11111111-2222-3333-4444-555555555555", alterId: 0, cipher: aes-128-gcm, tls: true, network: ws, ws-opts: {path: "/vm"}}
proxy-groups:
  - {name: "Proxy", type: fallback, url: "https://www.gstatic.com/generate_204", interval: 180, proxies: ["VM-TCP", "VM-WS"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"05_vless_vision", R"yaml(
mode: rule
proxies:
  - {name: "VL-VIS", type: vless, server: vl.example.com, port: 443, uuid: "11111111-2222-3333-4444-555555555555", tls: true, udp: true, flow: xtls-rprx-vision, servername: vl.example.com, client-fingerprint: chrome}
proxy-groups:
  - {name: "Proxy", type: select, proxies: ["VL-VIS"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"06_vless_reality", R"yaml(
mode: rule
proxies:
  - {name: "VL-REAL", type: vless, server: 1.2.3.4, port: 443, uuid: "11111111-2222-3333-4444-555555555555", tls: true, udp: true, flow: xtls-rprx-vision, servername: www.microsoft.com, client-fingerprint: chrome, reality-opts: {public-key: "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA", short-id: "1a2b3c4d"}}
proxy-groups:
  - {name: "Proxy", type: select, proxies: ["VL-REAL"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"07_hysteria2_brutal", R"yaml(
mode: rule
proxies:
  - {name: "HY2-1", type: hysteria2, server: hy.example.com, port: 8443, password: "pw", up: "50 Mbps", down: "200 Mbps", sni: hy.example.com, alpn: [h3]}
proxy-groups:
  - {name: "Proxy", type: select, proxies: ["HY2-1"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"08_hysteria2_salamander", R"yaml(
mode: rule
proxies:
  - {name: "HY2-SAL", type: hysteria2, server: hy2.example.com, port: 8443, password: "pw", obfs: salamander, obfs-password: "sal-key-99", sni: hy2.example.com, skip-cert-verify: true}
proxy-groups:
  - {name: "Proxy", type: select, proxies: ["HY2-SAL"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"09_tuic_v5", R"yaml(
mode: rule
proxies:
  - {name: "TUIC-5", type: tuic, server: tuic.example.com, port: 8443, uuid: "11111111-2222-3333-4444-555555555555", password: "tpw", congestion-controller: bbr, sni: tuic.example.com, alpn: [h3]}
proxy-groups:
  - {name: "Proxy", type: select, proxies: ["TUIC-5"]}
rules:
  - MATCH,Proxy
)yaml", true},
        {"10_multi_sub_fused_28packs_strictblock", fused_yaml, true},
        {"11_malformed_syntax", "proxies: [unclosed\n", false},
        {"12_malformed_unknown_target",
         "proxies: []\nproxy-groups:\n  - {name: Proxy, type: select, proxies: [DIRECT]}\nrules:\n  - MATCH,GhostGroup\n",
         false},
    };
}

} // namespace kernel_regression
