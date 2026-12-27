#include "cclash/domain/terms.hpp"

#include <array>
#include <format>
#include <utility>

#include "cclash/domain/text.hpp"

namespace cclash::domain {

namespace {

struct TermPair {
    std::string_view raw;
    std::string_view zh;
};

constexpr std::array<TermPair, 20> kRuleTypes = {{
    {"DOMAIN-SUFFIX", "域名后缀"},
    {"DOMAIN", "完整域名"},
    {"DOMAIN-KEYWORD", "域名关键词"},
    {"DOMAIN-REGEX", "域名正则"},
    {"PROCESS-NAME", "应用进程"},
    {"PROCESS-PATH", "程序路径"},
    {"IP-CIDR", "IP 网段"},
    {"IP-CIDR6", "IPv6 网段"},
    {"SRC-IP-CIDR", "源 IP 网段"},
    {"DST-PORT", "目标端口"},
    {"SRC-PORT", "源端口"},
    {"IN-TYPE", "入口类型"},
    {"IN-PORT", "入口端口"},
    {"GEOSITE", "站点分类"},
    {"GEOIP", "IP 归属地"},
    {"RULE-SET", "规则集"},
    {"AND", "组合匹配"},
    {"OR", "任一匹配"},
    {"NOT", "排除匹配"},
    {"MATCH", "默认兜底"},
}};

constexpr std::array<TermPair, 12> kPolicyNames = {{
    {"DIRECT", "直连"},
    {"REJECT", "拦截"},
    {"REJECT-DROP", "静默丢弃"},
    {"PASS", "跳过"},
    {"PROXY", "默认代理"},
    {"AUTO", "自动测速"},
    {"URL-TEST", "自动测速"},
    {"URLTEST", "自动测速"},
    {"FALLBACK", "故障转移"},
    {"LOAD-BALANCE", "负载均衡"},
    {"LOADBALANCE", "负载均衡"},
    {"FINAL", "兜底分流"},
}};

constexpr std::array<TermPair, 12> kGeoTags = {{
    {"cn", "中国大陆"},
    {"private", "局域私网"},
    {"gfw", "海外受限"},
    {"geolocation-!cn", "海外站点"},
    {"geolocation-cn", "国内站点"},
    {"category-ads-all", "广告追踪"},
    {"category-ads", "广告追踪"},
    {"win-update", "系统更新"},
    {"category-game-platforms-download", "游戏平台下载"},
    {"category-scholar-cn", "国内学术"},
    {"category-scholar-!cn", "海外学术"},
    {"category-ai-!cn", "国际 AI 站点"},
}};

constexpr std::array<TermPair, 18> kGroupNamesEn = {{
    {"节点选择", "Proxy"},
    {"自动最快", "Auto Best"},
    {"自动选择", "Auto Select"},
    {"故障转移", "Fallback"},
    {"固定地区", "Sticky Region"},
    {"跨订阅自动", "Multi-Sub Auto"},
    {"跨订阅容灾", "Multi-Sub Failover"},
    {"智能容灾", "Smart Fallback"},
    {"AI 服务", "AI"},
    {"流媒体", "Streaming"},
    {"国际媒体", "Streaming"},
    {"电报消息", "Telegram"},
    {"学术节点", "Scholar"},
    {"游戏专线", "Gaming"},
    {"兜底策略", "Final"},
    {"漏网之鱼", "Final"},
    {"全球直连", "Direct"},
    {"广告拦截", "Ad Block"},
}};

} // namespace

std::string_view display_rule_type(std::string_view raw_type, bool localize_zh) noexcept {
    const std::string_view trimmed = trim_sv(raw_type);
    if (!localize_zh || trimmed.empty()) return trimmed;
    for (const auto& [raw, zh] : kRuleTypes) {
        if (iequals(trimmed, raw)) return zh;
    }
    return trimmed;
}

std::string display_policy_name(std::string_view raw_policy, bool localize_zh) {
    const std::string_view trimmed = trim_sv(raw_policy);
    if (!localize_zh || trimmed.empty()) return std::string(trimmed);
    for (const auto& [raw, zh] : kPolicyNames) {
        if (iequals(trimmed, raw)) return std::string(zh);
    }
    if (iequals(trimmed, "Others")) return "兜底分流";
    return std::string(trimmed);
}

std::string display_rule_payload(
    std::string_view raw_type,
    std::string_view raw_payload,
    bool localize_zh) {
    const std::string_view rtype = trim_sv(raw_type);
    const std::string_view payload = trim_sv(raw_payload);
    if (iequals(rtype, "MATCH") && payload.empty()) {
        return localize_zh ? "默认全局" : "All";
    }
    if (!localize_zh || payload.empty()) {
        return std::string(payload);
    }
    if (iequals(rtype, "GEOSITE") || iequals(rtype, "GEOIP")) {
        for (const auto& [tag, zh] : kGeoTags) {
            if (iequals(payload, tag)) return std::string(zh);
        }
        if (iends_with(payload, "@cn") && payload.size() > 3) {
            return std::format("{} 中国区", payload.substr(0, payload.size() - 3));
        }
    }
    return std::string(payload);
}

std::string display_group_name(std::string_view raw_group, bool is_zh_ui) {
    const std::string_view trimmed = trim_sv(raw_group);
    if (is_zh_ui || trimmed.empty()) {
        return std::string(trimmed);
    }
    for (const auto& [zh_name, en_name] : kGroupNamesEn) {
        if (trimmed == zh_name) {
            return std::string(en_name);
        }
    }
    return std::string(trimmed);
}

bool matches_bilingual_term(
    std::string_view raw_val,
    std::string_view localized_val,
    std::string_view query) noexcept {
    const std::string_view q = trim_sv(query);
    if (q.empty()) return true;
    return icontains(raw_val, q) || icontains(localized_val, q);
}

} // namespace cclash::domain
