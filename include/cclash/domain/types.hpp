#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/text.hpp"

namespace cclash::domain {

// Canonical strong enums shared across domain, infra, engine, ui, and app layers.
enum class TargetPlatform : std::uint8_t {
    Windows = 0,
    Android = 1,
};

[[nodiscard]] constexpr TargetPlatform default_target_platform() noexcept {
#ifdef __ANDROID__
    return TargetPlatform::Android;
#else
    return TargetPlatform::Windows;
#endif
}

enum class TrayMode : std::uint8_t {
    Idle = 0,
    SystemProxy = 1,
    Tun = 2,
    Dual = 3,
};

enum class ElevationStatus : std::uint8_t {
    Ok = 0,
    Canceled = 1,
    Failed = 2,
};

enum class ProxyMode : std::uint8_t {
    Rule = 0,
    Global = 1,
    Direct = 2,
};

enum class TunScopeMode : std::uint8_t {
    Global = 0,
    Whitelist = 1,
    Blacklist = 2,
};

inline constexpr std::array<std::string_view, 7> kClientFingerprints{
    "none", "chrome", "firefox", "safari", "ios", "edge", "random",
};

enum class TunStack : std::uint8_t {
    Mixed = 0,
    System = 1,
    GVisor = 2,
};

enum class RulePackMode : std::uint8_t {
    Off = 0,
    Direct = 1,
    Proxy = 2,
};

enum class RulePackCategory : std::uint8_t {
    All = 0,
    Lan = 1,
    Office = 2,
    System = 3,
    Game = 4,
    Scholar = 5,
    Dev = 6,
    Ai = 7,
    Comm = 8,
    Media = 9,
    Download = 10,
};

enum class BuiltinViewMode : std::uint8_t {
    Cards = 0,
    List = 1,
};

enum class BuiltinDetailLevel : std::uint8_t {
    Compact = 0,
    Detailed = 1,
};

enum class ProfileHealthKind : std::uint8_t {
    Healthy = 0,
    Warning = 1,
    Exhausted = 2,
    Expired = 3,
    UrlInvalid = 4,
};

enum class SubscriptionFusionRole : std::uint8_t {
    Primary = 0,
    Backup = 1,
    Excluded = 2,
};

enum class StickyGuardMode : std::uint8_t {
    Off = 0,
    SameRegionFallback = 1,
    StrictPin = 2,
};

enum class Language : std::uint8_t {
    System = 0,
    ZhCn = 1,
    EnUs = 2,
};

enum class AppearanceMode : std::uint8_t {
    System = 0,
    Light = 1,
    Dark = 2,
};

enum class SidebarMode : std::uint8_t {
    Expanded = 0,
    Rail = 1,
};

enum class FindProcessMode : std::uint8_t {
    Strict = 0,
    Always = 1,
    Off = 2,
};

enum class DnsEnhancedMode : std::uint8_t {
    FakeIp = 0,
    RedirHost = 1,
};

enum class DnsRoutingStrategy : std::uint8_t {
    SmartConcurrent = 0,
    FastestSingle = 1,
    Manual = 2,
};

enum class SortMode : std::uint8_t {
    Default = 0,
    Latency = 1,
    Name = 2,
};

enum class RulesTab : std::uint8_t {
    Custom = 0,
    Builtin = 1,
    Subscription = 2,
};

enum class LogLevel : std::uint8_t {
    Debug = 0,
    Info = 1,
    Warning = 2,
    Error = 3,
};

enum class CheckStatus : std::uint8_t {
    Pass = 0,
    Warning = 1,
    Fail = 2,
    Skipped = 3,
};

enum class TunServiceStatus : std::uint8_t {
    NotInstalled = 0,
    Stopped = 1,
    Running = 2,
};

enum class TunScopeEntryKind : std::uint8_t {
    Process = 0,
    Cidr = 1,
};

enum class ProxyGroupTypeKind : std::uint8_t {
    Selector = 0,
    UrlTest = 1,
    Fallback = 2,
    LoadBalance = 3,
    Other = 4,
};

enum class DiagnosisCategory : std::uint8_t {
    Healthy = 0,
    LocalConfig = 1,
    LocalNetwork = 2,
    SubscriptionService = 3,
    HighLatency = 4,
    Inconclusive = 5,
};

enum class DiagnosisConfidence : std::uint8_t {
    High = 0,
    Medium = 1,
    Low = 2,
};

enum class RepairActionKind : std::uint8_t {
    StartCore = 0,
    RepairSystemProxy = 1,
    SwitchModeRule = 2,
    SwitchFastestNode = 3,
    UpdateActiveSubscription = 4,
    DisableProxyTemporarily = 5,
};

enum class RegionLockScope : std::uint8_t {
    Off = 0,
    CurrentSubscription = 1,
    CrossSubscription = 2,
};

enum class RegionLockSwitchMode : std::uint8_t {
    FailoverOnly = 0,
    AutoFastest = 1,
};

enum class RegionLockExhaustedPolicy : std::uint8_t {
    StrictBlock = 0,
    FallbackOther = 1,
};

enum class StatsTimeRange : std::uint8_t {
    Session = 0,
    Today = 1,
    Last7Days = 2,
    Last30Days = 3,
};

enum class StatsTrafficScope : std::uint8_t {
    All = 0,
    ProxyOnly = 1,
    DirectOnly = 2,
};

enum class StatsDimension : std::uint8_t {
    App = 0,
    Domain = 1,
    DestinationIp = 2,
    Node = 3,
};

enum class StatsSortBy : std::uint8_t {
    TotalDesc = 0,
    DownloadDesc = 1,
    UploadDesc = 2,
    ConnectionsDesc = 3,
};

enum class StatsRouteKind : std::uint8_t {
    Proxy = 0,
    Direct = 1,
    Mixed = 2,
};

enum class DiagnosticsTab : std::uint8_t {
    Link = 0,
    Websites = 1,
};

enum class WebsiteCategory : std::uint8_t {
    All = 0,
    Domestic = 1,
    Ai = 2,
    Dev = 3,
    Media = 4,
    Social = 5,
    Gaming = 6,
    Academic = 7,
};

enum class WebsiteViewMode : std::uint8_t {
    Cards = 0,
    List = 1,
};

[[nodiscard]] constexpr const char* website_category_label(WebsiteCategory cat, bool zh) noexcept {
    switch (cat) {
        case WebsiteCategory::All:      return zh ? "全部" : "All";
        case WebsiteCategory::Domestic: return zh ? "国内" : "Domestic";
        case WebsiteCategory::Ai:       return "AI";
        case WebsiteCategory::Dev:      return zh ? "开发" : "Dev";
        case WebsiteCategory::Media:    return zh ? "影音" : "Media";
        case WebsiteCategory::Social:   return zh ? "社媒" : "Social";
        case WebsiteCategory::Gaming:   return zh ? "游戏" : "Gaming";
        case WebsiteCategory::Academic: return zh ? "学术" : "Academic";
    }
    return zh ? "全部" : "All";
}

enum class WebsiteProbeStatus : std::uint8_t {
    Untested = 0,
    Probing = 1,
    Reachable = 2,
    GeoRestricted = 3,
    Timeout = 4,
};

// Constexpr canonical string conversions (100% compatible with persisted JSON & Mihomo API)
[[nodiscard]] constexpr const char* to_api_str(ProxyMode mode) noexcept {
    switch (mode) {
        case ProxyMode::Rule: return "rule";
        case ProxyMode::Global: return "global";
        case ProxyMode::Direct: return "direct";
    }
    return "rule";
}

[[nodiscard]] constexpr ProxyMode parse_proxy_mode(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "global")) return ProxyMode::Global;
    if (iequals(s, "direct")) return ProxyMode::Direct;
    return ProxyMode::Rule;
}

[[nodiscard]] constexpr const char* to_api_str(TunScopeMode mode) noexcept {
    switch (mode) {
        case TunScopeMode::Global: return "global";
        case TunScopeMode::Whitelist: return "whitelist";
        case TunScopeMode::Blacklist: return "blacklist";
    }
    return "global";
}

[[nodiscard]] constexpr TunScopeMode parse_tun_scope_mode(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "whitelist")) return TunScopeMode::Whitelist;
    if (iequals(s, "blacklist")) return TunScopeMode::Blacklist;
    return TunScopeMode::Global;
}

[[nodiscard]] constexpr const char* to_api_str(TunStack stack) noexcept {
    switch (stack) {
        case TunStack::Mixed: return "mixed";
        case TunStack::System: return "system";
        case TunStack::GVisor: return "gvisor";
    }
    return "mixed";
}

[[nodiscard]] constexpr TunStack parse_tun_stack(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "system")) return TunStack::System;
    if (iequals(s, "gvisor")) return TunStack::GVisor;
    return TunStack::Mixed;
}

[[nodiscard]] constexpr const char* to_api_str(RulePackMode mode) noexcept {
    switch (mode) {
        case RulePackMode::Off: return "off";
        case RulePackMode::Direct: return "direct";
        case RulePackMode::Proxy: return "proxy";
    }
    return "off";
}

[[nodiscard]] constexpr RulePackMode parse_rule_pack_mode(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "direct")) return RulePackMode::Direct;
    if (iequals(s, "proxy")) return RulePackMode::Proxy;
    return RulePackMode::Off;
}

[[nodiscard]] constexpr const char* to_api_str(RulePackCategory cat) noexcept {
    switch (cat) {
        case RulePackCategory::All: return "all";
        case RulePackCategory::Lan: return "lan";
        case RulePackCategory::Office: return "office";
        case RulePackCategory::System: return "system";
        case RulePackCategory::Game: return "game";
        case RulePackCategory::Scholar: return "scholar";
        case RulePackCategory::Dev: return "dev";
        case RulePackCategory::Ai: return "ai";
        case RulePackCategory::Comm: return "comm";
        case RulePackCategory::Media: return "media";
        case RulePackCategory::Download: return "download";
    }
    return "all";
}

[[nodiscard]] constexpr const char* category_label(RulePackCategory cat, bool zh) noexcept {
    switch (cat) {
        case RulePackCategory::All: return zh ? "全部" : "All";
        case RulePackCategory::Lan: return zh ? "内网" : "LAN";
        case RulePackCategory::Office: return zh ? "办公" : "Office";
        case RulePackCategory::System: return zh ? "系统" : "System";
        case RulePackCategory::Game: return zh ? "游戏" : "Game";
        case RulePackCategory::Scholar: return zh ? "学术" : "Scholar";
        case RulePackCategory::Dev: return zh ? "开发" : "Dev";
        case RulePackCategory::Ai: return zh ? "AI" : "AI";
        case RulePackCategory::Comm: return zh ? "通讯" : "Social";
        case RulePackCategory::Media: return zh ? "影音" : "Media";
        case RulePackCategory::Download: return zh ? "下载" : "Download";
    }
    return zh ? "全部" : "All";
}

[[nodiscard]] constexpr const char* to_api_str(BuiltinViewMode mode) noexcept {
    return mode == BuiltinViewMode::List ? "list" : "cards";
}

[[nodiscard]] constexpr BuiltinViewMode parse_builtin_view_mode(std::string_view raw) noexcept {
    return iequals(trim_sv(raw), "list") ? BuiltinViewMode::List : BuiltinViewMode::Cards;
}

[[nodiscard]] constexpr const char* to_api_str(BuiltinDetailLevel level) noexcept {
    return level == BuiltinDetailLevel::Detailed ? "detailed" : "compact";
}

[[nodiscard]] constexpr BuiltinDetailLevel parse_builtin_detail_level(std::string_view raw) noexcept {
    return iequals(trim_sv(raw), "detailed") ? BuiltinDetailLevel::Detailed : BuiltinDetailLevel::Compact;
}

[[nodiscard]] constexpr const char* to_api_str(ProfileHealthKind kind) noexcept {
    switch (kind) {
        case ProfileHealthKind::Healthy: return "healthy";
        case ProfileHealthKind::Warning: return "warning";
        case ProfileHealthKind::Exhausted: return "exhausted";
        case ProfileHealthKind::Expired: return "expired";
        case ProfileHealthKind::UrlInvalid: return "url_invalid";
    }
    return "healthy";
}

[[nodiscard]] constexpr ProfileHealthKind parse_profile_health_kind(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "warning")) return ProfileHealthKind::Warning;
    if (iequals(s, "exhausted")) return ProfileHealthKind::Exhausted;
    if (iequals(s, "expired")) return ProfileHealthKind::Expired;
    if (iequals(s, "url_invalid")) return ProfileHealthKind::UrlInvalid;
    return ProfileHealthKind::Healthy;
}

[[nodiscard]] constexpr const char* to_api_str(SubscriptionFusionRole role) noexcept {
    switch (role) {
        case SubscriptionFusionRole::Primary: return "primary";
        case SubscriptionFusionRole::Backup: return "backup";
        case SubscriptionFusionRole::Excluded: return "excluded";
    }
    return "primary";
}

[[nodiscard]] constexpr SubscriptionFusionRole parse_subscription_fusion_role(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "backup")) return SubscriptionFusionRole::Backup;
    if (iequals(s, "excluded")) return SubscriptionFusionRole::Excluded;
    return SubscriptionFusionRole::Primary;
}

[[nodiscard]] constexpr const char* to_api_str(StickyGuardMode mode) noexcept {
    switch (mode) {
        case StickyGuardMode::Off: return "off";
        case StickyGuardMode::SameRegionFallback: return "same_region";
        case StickyGuardMode::StrictPin: return "strict_pin";
    }
    return "same_region";
}

[[nodiscard]] constexpr StickyGuardMode parse_sticky_guard_mode(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "off")) return StickyGuardMode::Off;
    if (iequals(s, "strict_pin") || iequals(s, "strict")) return StickyGuardMode::StrictPin;
    return StickyGuardMode::SameRegionFallback;
}

[[nodiscard]] constexpr const char* to_api_str(RegionLockScope scope) noexcept {
    switch (scope) {
        case RegionLockScope::Off: return "off";
        case RegionLockScope::CurrentSubscription: return "current_sub";
        case RegionLockScope::CrossSubscription: return "cross_sub";
    }
    return "current_sub";
}

[[nodiscard]] constexpr RegionLockScope parse_region_lock_scope(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "off")) return RegionLockScope::Off;
    if (iequals(s, "cross_sub") || iequals(s, "cross")) return RegionLockScope::CrossSubscription;
    return RegionLockScope::CurrentSubscription;
}

[[nodiscard]] constexpr const char* to_api_str(RegionLockSwitchMode mode) noexcept {
    switch (mode) {
        case RegionLockSwitchMode::FailoverOnly: return "failover";
        case RegionLockSwitchMode::AutoFastest: return "auto_fastest";
    }
    return "failover";
}

[[nodiscard]] constexpr RegionLockSwitchMode parse_region_lock_switch(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "auto_fastest") || iequals(s, "auto")) return RegionLockSwitchMode::AutoFastest;
    return RegionLockSwitchMode::FailoverOnly;
}

[[nodiscard]] constexpr const char* to_api_str(RegionLockExhaustedPolicy policy) noexcept {
    switch (policy) {
        case RegionLockExhaustedPolicy::StrictBlock: return "strict_block";
        case RegionLockExhaustedPolicy::FallbackOther: return "fallback_other";
    }
    return "strict_block";
}

[[nodiscard]] constexpr RegionLockExhaustedPolicy parse_region_lock_exhausted(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "fallback_other") || iequals(s, "fallback")) return RegionLockExhaustedPolicy::FallbackOther;
    return RegionLockExhaustedPolicy::StrictBlock;
}

[[nodiscard]] constexpr const char* to_api_str(Language lang) noexcept {
    switch (lang) {
        case Language::System: return "system";
        case Language::ZhCn: return "zh-CN";
        case Language::EnUs: return "en-US";
    }
    return "system";
}

[[nodiscard]] constexpr Language parse_language(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "zh-CN") || iequals(s, "zh") || iequals(s, "zh_CN")) return Language::ZhCn;
    if (iequals(s, "en-US") || iequals(s, "en") || iequals(s, "en_US")) return Language::EnUs;
    return Language::System;
}

[[nodiscard]] constexpr const char* to_api_str(AppearanceMode mode) noexcept {
    switch (mode) {
        case AppearanceMode::System: return "system";
        case AppearanceMode::Light: return "light";
        case AppearanceMode::Dark: return "dark";
    }
    return "system";
}

[[nodiscard]] constexpr AppearanceMode parse_appearance_mode(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "light")) return AppearanceMode::Light;
    if (iequals(s, "dark")) return AppearanceMode::Dark;
    return AppearanceMode::System;
}

[[nodiscard]] constexpr SidebarMode parse_sidebar_mode(std::uint64_t raw) noexcept {
    return raw == 1 ? SidebarMode::Rail : SidebarMode::Expanded;
}

[[nodiscard]] constexpr const char* to_api_str(FindProcessMode mode) noexcept {
    switch (mode) {
        case FindProcessMode::Strict: return "strict";
        case FindProcessMode::Always: return "always";
        case FindProcessMode::Off: return "off";
    }
    return "strict";
}

[[nodiscard]] constexpr FindProcessMode parse_find_process_mode(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "always")) return FindProcessMode::Always;
    if (iequals(s, "off")) return FindProcessMode::Off;
    return FindProcessMode::Strict;
}

[[nodiscard]] constexpr const char* to_api_str(DnsEnhancedMode mode) noexcept {
    return mode == DnsEnhancedMode::RedirHost ? "redir-host" : "fake-ip";
}

[[nodiscard]] constexpr DnsEnhancedMode parse_dns_enhanced_mode(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "redir-host") || iequals(s, "redir_host")) return DnsEnhancedMode::RedirHost;
    return DnsEnhancedMode::FakeIp;
}

[[nodiscard]] constexpr const char* to_api_str(DnsRoutingStrategy strategy) noexcept {
    switch (strategy) {
        case DnsRoutingStrategy::SmartConcurrent: return "smart";
        case DnsRoutingStrategy::FastestSingle: return "fastest";
        case DnsRoutingStrategy::Manual: return "manual";
    }
    return "smart";
}

[[nodiscard]] constexpr DnsRoutingStrategy parse_dns_routing_strategy(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "fastest")) return DnsRoutingStrategy::FastestSingle;
    if (iequals(s, "manual")) return DnsRoutingStrategy::Manual;
    return DnsRoutingStrategy::SmartConcurrent;
}

[[nodiscard]] constexpr const char* to_api_str(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Debug: return "debug";
        case LogLevel::Info: return "info";
        case LogLevel::Warning: return "warning";
        case LogLevel::Error: return "error";
    }
    return "info";
}

[[nodiscard]] constexpr const char* to_api_str(TunScopeEntryKind kind) noexcept {
    switch (kind) {
        case TunScopeEntryKind::Process: return "process";
        case TunScopeEntryKind::Cidr: return "cidr";
    }
    return "process";
}

[[nodiscard]] constexpr TunScopeEntryKind parse_tun_scope_entry_kind(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "cidr") || iequals(s, "ip") || iequals(s, "ip-cidr")) return TunScopeEntryKind::Cidr;
    return TunScopeEntryKind::Process;
}

[[nodiscard]] constexpr LogLevel parse_log_level(std::string_view raw) noexcept {
    const auto s = trim_sv(raw);
    if (iequals(s, "debug")) return LogLevel::Debug;
    if (iequals(s, "warning") || iequals(s, "warn")) return LogLevel::Warning;
    if (iequals(s, "error") || iequals(s, "err")) return LogLevel::Error;
    return LogLevel::Info;
}

[[nodiscard]] constexpr const char* log_level_label(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Debug: return "DEBUG";
        case LogLevel::Info: return "INFO";
        case LogLevel::Warning: return "WARN";
        case LogLevel::Error: return "ERROR";
    }
    return "INFO";
}

[[nodiscard]] constexpr const char* to_api_str(CheckStatus status) noexcept {
    switch (status) {
        case CheckStatus::Pass: return "pass";
        case CheckStatus::Warning: return "warn";
        case CheckStatus::Fail: return "fail";
        case CheckStatus::Skipped: return "skipped";
    }
    return "skipped";
}

[[nodiscard]] constexpr const char* to_api_str(DiagnosisCategory category) noexcept {
    switch (category) {
        case DiagnosisCategory::Healthy: return "healthy";
        case DiagnosisCategory::LocalConfig: return "local_config";
        case DiagnosisCategory::LocalNetwork: return "local_network";
        case DiagnosisCategory::SubscriptionService: return "subscription_service";
        case DiagnosisCategory::HighLatency: return "high_latency";
        case DiagnosisCategory::Inconclusive: return "inconclusive";
    }
    return "inconclusive";
}

[[nodiscard]] constexpr const char* label_key(DiagnosisCategory category) noexcept {
    switch (category) {
        case DiagnosisCategory::Healthy: return "Healthy";
        case DiagnosisCategory::LocalConfig: return "Local Settings";
        case DiagnosisCategory::LocalNetwork: return "Current Network";
        case DiagnosisCategory::SubscriptionService: return "Subscription / Node";
        case DiagnosisCategory::HighLatency: return "High Latency";
        case DiagnosisCategory::Inconclusive: return "Inconclusive";
    }
    return "Inconclusive";
}

[[nodiscard]] constexpr const char* to_api_str(DiagnosisConfidence confidence) noexcept {
    switch (confidence) {
        case DiagnosisConfidence::High: return "high";
        case DiagnosisConfidence::Medium: return "medium";
        case DiagnosisConfidence::Low: return "low";
    }
    return "low";
}

[[nodiscard]] constexpr const char* label_key(DiagnosisConfidence confidence) noexcept {
    switch (confidence) {
        case DiagnosisConfidence::High: return "High Confidence";
        case DiagnosisConfidence::Medium: return "Medium Confidence";
        case DiagnosisConfidence::Low: return "Low Confidence";
    }
    return "Low Confidence";
}

// Rule value types (helpers & validation declared in domain/rules.hpp, defined in src/domain/rules.cpp)
struct CustomRule {
    std::string rule_type;
    std::string payload;
    std::string policy;
    bool enabled = true;

    [[nodiscard]] std::string to_clash_rule_line() const;
    [[nodiscard]] bool operator==(const CustomRule&) const = default;
};

struct RulePackConfig {
    std::string id;
    RulePackMode mode = RulePackMode::Off;
    std::string policy_override;

    [[nodiscard]] bool operator==(const RulePackConfig&) const = default;
};

struct TunScopeEntry {
    TunScopeEntryKind kind = TunScopeEntryKind::Process;
    std::string value;
    std::string note;

    [[nodiscard]] bool operator==(const TunScopeEntry&) const = default;
};

struct DnsUpstreamEntry {
    std::string id;
    std::string name;
    std::string address;
    std::string protocol_tag; // "DoH" | "DoT" | "UDP"
    bool is_domestic = true;
    bool enabled = true;
    bool builtin = true;

    [[nodiscard]] bool operator==(const DnsUpstreamEntry&) const = default;
};

[[nodiscard]] std::vector<DnsUpstreamEntry> default_domestic_dns_upstreams();
[[nodiscard]] std::vector<DnsUpstreamEntry> default_overseas_dns_upstreams();
[[nodiscard]] std::vector<std::string> default_fake_ip_filters();

struct DnsConfig {
    bool takeover_enabled = true;
    DnsEnhancedMode enhanced_mode = DnsEnhancedMode::FakeIp;
    bool respect_rules = true;
    DnsRoutingStrategy strategy = DnsRoutingStrategy::SmartConcurrent;
    std::vector<DnsUpstreamEntry> domestic_upstreams = default_domestic_dns_upstreams();
    std::vector<DnsUpstreamEntry> overseas_upstreams = default_overseas_dns_upstreams();
    std::vector<std::string> fake_ip_filter = default_fake_ip_filters();

    [[nodiscard]] bool operator==(const DnsConfig&) const = default;
};

struct WebDavConfig {
    bool enabled = false;
    bool auto_sync = false;
    std::string url;
    std::string username;
    std::string password_encrypted; // DPAPI-encrypted Base64 on disk; NEVER exported into sync ZIP!
    std::int64_t last_synced_unix = 0;
    std::string last_synced_sha256;
    std::string last_synced_etag;
    std::string last_local_sha256;
    bool scheduled_sync = false;
    std::uint32_t sync_interval_hours = 6;
    bool sync_profiles = true;
    bool sync_rules = true;
    bool sync_dns = true;
    bool sync_local_settings = false;

    [[nodiscard]] bool operator==(const WebDavConfig&) const = default;
};

struct SubscriptionSource {
    std::string id;
    std::string name;
    SubscriptionFusionRole role = SubscriptionFusionRole::Primary;
    std::string yaml_content;
    bool health_unusable = false;

    [[nodiscard]] bool operator==(const SubscriptionSource&) const = default;
};

struct ProfileHealthStatus {
    ProfileHealthKind kind = ProfileHealthKind::Healthy;
    std::string headline_zh;
    std::string headline_en;
    std::int64_t checked_at_unix = 0;

    [[nodiscard]] bool is_quota_or_time_dead() const noexcept {
        return kind == ProfileHealthKind::Exhausted || kind == ProfileHealthKind::Expired;
    }

    [[nodiscard]] bool is_url_dead() const noexcept {
        return kind == ProfileHealthKind::UrlInvalid;
    }

    [[nodiscard]] bool is_unusable() const noexcept {
        return is_quota_or_time_dead();
    }

    [[nodiscard]] bool operator==(const ProfileHealthStatus&) const = default;
};

[[nodiscard]] std::string default_windows_proxy_bypass();
[[nodiscard]] std::vector<RulePackConfig> default_rule_pack_configs();

// Settings that change the generated configuration or the system tunnel.
struct KernelSettings {
    std::uint16_t mixed_port = 7897;
    bool allow_lan = false;
    ProxyMode mode = ProxyMode::Rule;
    bool tun_enabled = false;
    TunStack tun_stack = TunStack::Mixed;
    bool socks_port_enabled = false;
    std::uint16_t socks_port = 7898;
    bool http_port_enabled = false;
    std::uint16_t http_port = 7899;
    bool ipv6_enabled = false;
    bool tcp_concurrent = true;
    bool sniffer_enabled = true;
    FindProcessMode find_process_mode = FindProcessMode::Strict;
    std::string global_client_fingerprint = "none";
    bool tun_strict_route = true;
    std::uint16_t tun_mtu = 9000;
    std::string latency_test_url = "https://www.gstatic.com/generate_204";
    bool unified_delay = true;
    std::optional<std::string> active_profile_id;
    std::vector<CustomRule> custom_rules;
    std::vector<RulePackConfig> rule_packs = default_rule_pack_configs();
    TunScopeMode tun_scope_mode = TunScopeMode::Global;
    std::vector<TunScopeEntry> tun_scope_entries;
    std::string yaml_override;
    bool multi_sub_fusion_enabled = false;
    StickyGuardMode sticky_guard_mode = StickyGuardMode::SameRegionFallback;
    RegionLockScope region_lock_scope = RegionLockScope::CurrentSubscription;
    RegionLockSwitchMode region_lock_switch = RegionLockSwitchMode::FailoverOnly;
    RegionLockExhaustedPolicy region_lock_exhausted = RegionLockExhaustedPolicy::StrictBlock;
    std::string sticky_target_region;
    std::string primary_locked_region;
    std::string sticky_allowed_regions = "US,JP,SG,TW,KR,DE,GB";
    std::uint32_t smart_switch_tolerance_ms = 120;
    bool auto_failover_backup = false;
    LogLevel core_log_level = LogLevel::Info;
    DnsConfig dns;
    bool custom_rules_enabled = true;
    bool builtin_rules_enabled = true;
    bool subscription_rules_enabled = true;

    [[nodiscard]] bool operator==(const KernelSettings&) const = default;
};

struct AppSettings : KernelSettings {
    bool system_proxy_enabled = false;
    bool system_proxy_guard = true;
    std::string system_proxy_bypass = default_windows_proxy_bypass();
    std::uint32_t latency_timeout_ms = 5000;
    std::optional<std::filesystem::path> core_path;
    bool auto_start_core = true;
    bool close_to_tray = true;
    bool autostart = false;
    bool silent_start = false;
    Language language = Language::System;
    AppearanceMode appearance_mode = AppearanceMode::System;
    std::string theme_preset = "Fluent";
    SidebarMode sidebar_mode = SidebarMode::Expanded;
    bool auto_close_old_connections = false;
    bool hide_unavailable_nodes = false;
    bool register_clash_scheme = false;
    bool preflight_canary_enabled = true;
    bool auto_update_subscriptions = false;
    std::uint32_t subscription_update_interval_hours = 24;
    bool auto_check_app_update = true;
    std::uint32_t app_update_interval_hours = 24;
    std::int64_t last_update_check_unix = 0;
    std::string update_etag;
    std::string skipped_update_version;
    bool auto_update_geodata = false;
    std::uint32_t geodata_update_interval_hours = 72;
    bool localize_terms = true;
    BuiltinViewMode builtin_view_mode = BuiltinViewMode::Cards;
    BuiltinDetailLevel builtin_detail_level = BuiltinDetailLevel::Compact;
    bool onboarding_completed = false;
    WebDavConfig webdav;

    [[nodiscard]] bool operator==(const AppSettings&) const = default;
};

struct SubscriptionUserInfo {
    std::uint64_t upload = 0;
    std::uint64_t download = 0;
    std::uint64_t total = 0;
    std::optional<std::int64_t> expire_unix;

    [[nodiscard]] constexpr std::uint64_t used_bytes() const noexcept {
        if (std::numeric_limits<std::uint64_t>::max() - upload < download) {
            return std::numeric_limits<std::uint64_t>::max();
        }
        return upload + download;
    }

    [[nodiscard]] constexpr float used_fraction() const noexcept {
        if (total == 0) return 0.0f;
        const double frac = static_cast<double>(used_bytes()) / static_cast<double>(total);
        return static_cast<float>(std::clamp(frac, 0.0, 1.0));
    }

    [[nodiscard]] bool operator==(const SubscriptionUserInfo&) const = default;
};

struct ProfileEntry {
    std::string id;
    std::string name;
    std::optional<std::string> url;
    std::string file_name;
    std::int64_t updated_at_unix = 0;
    std::uint32_t update_interval_hours = 24;
    std::optional<SubscriptionUserInfo> userinfo;
    std::size_t node_count = 0;
    SubscriptionFusionRole fusion_role = SubscriptionFusionRole::Primary;
    ProfileHealthStatus health;
    std::optional<std::string> remote_error;

    [[nodiscard]] bool operator==(const ProfileEntry&) const = default;
};

struct ProxyGroupType {
    ProxyGroupTypeKind kind = ProxyGroupTypeKind::Other;
    std::string other_name;

    [[nodiscard]] static ProxyGroupType from_api_str(std::string_view raw) {
        const auto t = trim_sv(raw);
        if (t == "Selector") return ProxyGroupType{ProxyGroupTypeKind::Selector, {}};
        if (t == "URLTest") return ProxyGroupType{ProxyGroupTypeKind::UrlTest, {}};
        if (t == "Fallback") return ProxyGroupType{ProxyGroupTypeKind::Fallback, {}};
        if (t == "LoadBalance") return ProxyGroupType{ProxyGroupTypeKind::LoadBalance, {}};
        return ProxyGroupType{ProxyGroupTypeKind::Other, std::string(t)};
    }

    [[nodiscard]] std::string as_display_str() const {
        switch (kind) {
            case ProxyGroupTypeKind::Selector: return "Selector";
            case ProxyGroupTypeKind::UrlTest: return "URLTest";
            case ProxyGroupTypeKind::Fallback: return "Fallback";
            case ProxyGroupTypeKind::LoadBalance: return "LoadBalance";
            case ProxyGroupTypeKind::Other: return other_name;
        }
        return "Other";
    }

    [[nodiscard]] constexpr bool is_selectable() const noexcept {
        return kind == ProxyGroupTypeKind::Selector;
    }
    [[nodiscard]] constexpr bool is_pinnable() const noexcept {
        return kind == ProxyGroupTypeKind::Selector ||
               kind == ProxyGroupTypeKind::UrlTest ||
               kind == ProxyGroupTypeKind::Fallback;
    }
    [[nodiscard]] bool operator==(const ProxyGroupType&) const = default;
};

struct ProxyGroup {
    std::string name;
    ProxyGroupType group_type;
    std::string now;
    std::vector<std::string> all;
    bool hidden = false;
    std::string fixed;

    [[nodiscard]] bool operator==(const ProxyGroup&) const = default;
};

struct ProxyNode {
    std::string name;
    std::string node_type;
    bool udp = false;
    std::optional<std::uint32_t> delay_ms;

    [[nodiscard]] bool operator==(const ProxyNode&) const = default;
};

struct ProxiesSnapshot {
    std::vector<ProxyGroup> groups;
    ankerl::unordered_dense::map<std::string, ProxyNode> nodes;

    [[nodiscard]] bool operator==(const ProxiesSnapshot&) const = default;
};

struct ActiveConnection {
    std::string id;
    std::string process;
    std::string host;
    std::string destination_ip;
    std::string destination_port;
    std::string network;
    std::string conn_type;
    std::string rule;
    std::string rule_payload;
    std::vector<std::string> chains;
    std::uint64_t upload = 0;
    std::uint64_t download = 0;
    std::string start;

    [[nodiscard]] bool operator==(const ActiveConnection&) const = default;
};

struct ConnectionsSnapshot {
    std::uint64_t download_total = 0;
    std::uint64_t upload_total = 0;
    std::vector<ActiveConnection> connections;

    [[nodiscard]] bool operator==(const ConnectionsSnapshot&) const = default;
};

struct RuleItem {
    std::string rule_type;
    std::string payload;
    std::string proxy;

    [[nodiscard]] bool operator==(const RuleItem&) const = default;
};

struct LogEntry {
    LogLevel level = LogLevel::Info;
    std::string payload;
    std::int64_t timestamp_secs = 0;

    [[nodiscard]] bool operator==(const LogEntry&) const = default;
};

struct TrafficTick {
    std::uint64_t upload_bps = 0;
    std::uint64_t download_bps = 0;

    [[nodiscard]] bool operator==(const TrafficTick&) const = default;
};

struct KernelRunningInfo {
    std::string version;
    std::string controller_addr;
    std::string secret;
    std::uint32_t pid = 0;
    std::filesystem::path runtime_yaml_path;

    [[nodiscard]] bool operator==(const KernelRunningInfo&) const = default;
};

namespace kernel_state {
struct Stopped {
    [[nodiscard]] bool operator==(const Stopped&) const = default;
};
struct Starting {
    [[nodiscard]] bool operator==(const Starting&) const = default;
};
struct Running {
    KernelRunningInfo info;
    [[nodiscard]] bool operator==(const Running&) const = default;
};
struct Fault {
    std::string message;
    [[nodiscard]] bool operator==(const Fault&) const = default;
};
} // namespace kernel_state

using KernelLifecycle = std::variant<
    kernel_state::Stopped,
    kernel_state::Starting,
    kernel_state::Running,
    kernel_state::Fault>;

struct ReleaseUpdateInfo {
    std::string version;
    std::string tag_name;
    std::string html_url;
    std::string notes;
    std::string asset_name;
    std::string download_url;
    std::uint64_t asset_size = 0;
    std::optional<std::string> checksums_url;

    [[nodiscard]] bool operator==(const ReleaseUpdateInfo&) const = default;
};

struct UpdateCheckResult {
    bool available = false;
    bool not_modified = false;
    std::string current_version;
    std::string latest_version;
    std::string etag;
    std::optional<ReleaseUpdateInfo> update;

    [[nodiscard]] bool operator==(const UpdateCheckResult&) const = default;
};

namespace update_state {
struct Idle {
    [[nodiscard]] bool operator==(const Idle&) const = default;
};
struct Checking {
    [[nodiscard]] bool operator==(const Checking&) const = default;
};
struct UpToDate {
    std::string version;
    [[nodiscard]] bool operator==(const UpToDate&) const = default;
};
struct Available {
    ReleaseUpdateInfo info;
    [[nodiscard]] bool operator==(const Available&) const = default;
};
struct Downloading {
    ReleaseUpdateInfo info;
    std::uint64_t downloaded = 0;
    std::uint64_t total = 0;
    std::uint64_t speed_bps = 0;
    std::uint32_t eta_seconds = 0;
    [[nodiscard]] bool operator==(const Downloading&) const = default;
};
struct Ready {
    ReleaseUpdateInfo info;
    std::filesystem::path installer_path;
    [[nodiscard]] bool operator==(const Ready&) const = default;
};
struct Failed {
    std::string message;
    [[nodiscard]] bool operator==(const Failed&) const = default;
};
} // namespace update_state

using UpdateLifecycle = std::variant<
    update_state::Idle,
    update_state::Checking,
    update_state::UpToDate,
    update_state::Available,
    update_state::Downloading,
    update_state::Ready,
    update_state::Failed>;

struct ExitIpInfo {
    std::string ip;
    std::string country_code;
    std::string country;
    std::string city;
    std::string isp;
    std::uint32_t latency_ms = 0;

    [[nodiscard]] std::string compact_label() const;
    [[nodiscard]] bool operator==(const ExitIpInfo&) const = default;
};

struct RepairAction {
    RepairActionKind kind = RepairActionKind::StartCore;
    std::string group;
    std::string node;
    std::uint32_t delay_ms = 0;
    std::string profile_id;

    static RepairAction start_core() { return RepairAction{RepairActionKind::StartCore, {}, {}, 0, {}}; }
    static RepairAction repair_system_proxy() { return RepairAction{RepairActionKind::RepairSystemProxy, {}, {}, 0, {}}; }
    static RepairAction switch_mode_rule() { return RepairAction{RepairActionKind::SwitchModeRule, {}, {}, 0, {}}; }
    static RepairAction switch_fastest_node(std::string g, std::string n, std::uint32_t ms) {
        return RepairAction{RepairActionKind::SwitchFastestNode, std::move(g), std::move(n), ms, {}};
    }
    static RepairAction update_active_subscription(std::string id) {
        return RepairAction{RepairActionKind::UpdateActiveSubscription, {}, {}, 0, std::move(id)};
    }
    static RepairAction disable_proxy_temporarily() {
        return RepairAction{RepairActionKind::DisableProxyTemporarily, {}, {}, 0, {}};
    }
    [[nodiscard]] bool operator==(const RepairAction&) const = default;
};

struct DiagnosisCheck {
    std::string id;
    std::string layer;
    std::string title_key;
    CheckStatus status = CheckStatus::Skipped;
    std::optional<std::uint32_t> latency_ms;
    std::string detail;

    [[nodiscard]] bool operator==(const DiagnosisCheck&) const = default;
};

struct DiagnosisReport {
    DiagnosisCategory category = DiagnosisCategory::Inconclusive;
    DiagnosisConfidence confidence = DiagnosisConfidence::Low;
    std::string summary_key;
    std::string summary_detail;
    std::vector<DiagnosisCheck> checks;
    std::vector<std::string> suggestions;
    std::vector<std::string> hypotheses;
    std::vector<RepairAction> repairs;
    std::uint32_t elapsed_ms = 0;

    [[nodiscard]] bool operator==(const DiagnosisReport&) const = default;
};

struct KernelRuntimeState {
    bool running = false;
    std::string controller_addr;
    std::string secret;
    ProxyMode mode = ProxyMode::Rule;
    bool system_proxy_enabled = false;
    bool tun_enabled = false;
    std::uint16_t mixed_port = 7897;
    std::string system_proxy_bypass = default_windows_proxy_bypass();
    bool service_owned = false;

    [[nodiscard]] bool operator==(const KernelRuntimeState&) const = default;
};

struct SanitizedName {
    std::string display_name;
    std::string region_badge;

    [[nodiscard]] bool operator==(const SanitizedName&) const = default;
};

struct ParsedNodeEndpoint {
    std::string name;
    std::string server;
    std::uint16_t port = 0;
    std::string node_type;

    [[nodiscard]] bool operator==(const ParsedNodeEndpoint&) const = default;
};

struct StatsTrendBar {
    std::string label;
    float proxy_fraction = 0.0f;
    float direct_fraction = 0.0f;
    bool show_label = false;

    [[nodiscard]] bool operator==(const StatsTrendBar&) const = default;
};

struct StatsRow {
    std::uint32_t rank = 1;
    std::string target;
    std::string sublabel;
    StatsRouteKind route_kind = StatsRouteKind::Proxy;
    float proxy_bar_frac = 0.0f;
    float direct_bar_frac = 0.0f;
    std::string share_pct_text;
    std::string total_text;
    std::string detail_traffic_text;
    StatsDimension dimension = StatsDimension::App;

    [[nodiscard]] bool operator==(const StatsRow&) const = default;
};

struct StatsSnapshot {
    StatsTimeRange time_range = StatsTimeRange::Today;
    StatsTrafficScope scope = StatsTrafficScope::All;
    StatsDimension dimension = StatsDimension::App;
    StatsSortBy sort_by = StatsSortBy::TotalDesc;
    std::string search_query;

    std::string total_bytes_text = "0 B";
    std::string down_bytes_text = "0 B";
    std::string up_bytes_text = "0 B";
    std::string proxy_bytes_text = "0 B";
    std::string direct_bytes_text = "0 B";
    std::string proxy_pct_text = "0%";
    std::string direct_pct_text = "0%";
    float proxy_fraction = 0.0f;
    std::string total_connections_text;
    std::string peak_rate_text;
    std::vector<StatsTrendBar> trend_bars;
    std::vector<StatsRow> rows;

    [[nodiscard]] bool operator==(const StatsSnapshot&) const = default;
};

struct WebsiteProbeTarget {
    std::string id;
    std::string name_zh;
    std::string name_en;
    std::string host;
    std::string probe_url;
    WebsiteCategory category = WebsiteCategory::Domestic;
    bool overseas = false;
    bool geo_sensitive = false;

    [[nodiscard]] bool operator==(const WebsiteProbeTarget&) const = default;
};

struct WebsiteProbeResult {
    std::string id;
    WebsiteProbeStatus status = WebsiteProbeStatus::Untested;
    std::uint32_t latency_ms = 0;
    std::uint16_t http_status = 0;

    [[nodiscard]] bool operator==(const WebsiteProbeResult&) const = default;
};

} // namespace cclash::domain
