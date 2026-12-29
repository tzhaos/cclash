#include "state_projector.hpp"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <format>
#include <memory>
#include <mutex>
#include <utility>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/rules.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/quota_monitor.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/os.hpp"

namespace cclash::app {

namespace {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::ui;
using cclash::i18n::is_zh;
using cclash::i18n::tr;

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::tm local_tm_from_time_t(std::time_t tt) noexcept {
    return infra::local_time_safe(tt);
}

std::uint64_t fnv1a_64_sv(std::string_view sv) noexcept {
    std::uint64_t h = 14695981039346656037ull;
    for (const unsigned char b : sv) {
        h ^= b;
        h *= 1099511628211ull;
    }
    return h;
}

std::shared_ptr<const std::vector<UiRuleRow>> cached_subscription_rules(
    std::string_view profile_id,
    std::string_view yaml_body,
    bool loc_zh) {
    static const auto kEmpty = std::make_shared<const std::vector<UiRuleRow>>();
    if (yaml_body.empty()) return kEmpty;

    static std::mutex g_mu;
    static std::string g_id;
    static std::size_t g_size = 0;
    static std::uint64_t g_hash = 0;
    static bool g_loc = false;
    static std::shared_ptr<const std::vector<UiRuleRow>> g_rows;

    const std::uint64_t h = fnv1a_64_sv(yaml_body);
    {
        std::lock_guard lk(g_mu);
        if (g_rows && g_id == profile_id && g_size == yaml_body.size() && g_hash == h && g_loc == loc_zh) {
            return g_rows;
        }
    }

    const auto native_rules = extract_subscription_native_rules(yaml_body);
    auto built = std::make_shared<std::vector<UiRuleRow>>();
    built->reserve(native_rules.size());
    for (std::size_t i = 0; i < native_rules.size(); ++i) {
        const auto& nr = native_rules[i];
        built->push_back(UiRuleRow{
            static_cast<std::uint32_t>(i + 1),
            nr.rule_type,
            std::string(display_rule_type(nr.rule_type, loc_zh)),
            nr.payload,
            display_rule_payload(nr.rule_type, nr.payload, loc_zh),
            nr.proxy,
            display_policy_name(nr.proxy, loc_zh),
        });
    }
    std::shared_ptr<const std::vector<UiRuleRow>> result = std::move(built);
    {
        std::lock_guard lk(g_mu);
        g_id.assign(profile_id);
        g_size = yaml_body.size();
        g_hash = h;
        g_loc = loc_zh;
        g_rows = result;
    }
    return result;
}

std::string normalize_region_upper(std::string_view raw) {
    std::string s = trim_copy(raw);
    for (char& ch : s) {
        if (ch >= 'a' && ch <= 'z') ch = static_cast<char>(ch - 'a' + 'A');
    }
    if (s == "UK") return "GB";
    return s;
}

const KernelRunningInfo* running_info_of(const KernelLifecycle& st) noexcept {
    if (const auto* r = std::get_if<kernel_state::Running>(&st)) {
        return &r->info;
    }
    return nullptr;
}

std::string format_snapshot_time_text(int64_t unix_ts, bool zh) {
    if (unix_ts <= 0) return zh ? "刚刚" : "just now";
    const int64_t now = current_unix_secs();
    const int64_t diff = std::max<int64_t>(0, now - unix_ts);
    if (!zh) return format_relative_time(unix_ts, now);
    if (diff < 60) return "刚刚";
    if (diff < 3600) return std::format("{} 分钟前", diff / 60);
    if (diff < 86400) return std::format("{} 小时前", diff / 3600);
    return std::format("{} 天前", diff / 86400);
}

std::string format_expiry_date_text(int64_t expire_unix, int64_t now_unix, bool zh) {
    if (expire_unix <= 0) return {};
    const std::tm local_tm = local_tm_from_time_t(static_cast<std::time_t>(expire_unix));
    const std::string date_str = std::format(
        "{:04}-{:02}-{:02}", local_tm.tm_year + 1900, local_tm.tm_mon + 1, local_tm.tm_mday);
    if (expire_unix <= now_unix) {
        return zh ? std::format("已于 {} 到期", date_str)
                  : std::format("Expired {}", date_str);
    }
    const int64_t days_left = std::max<int64_t>(1, (expire_unix - now_unix + 86399) / 86400);
    return zh ? std::format("{} 天后于 {} 到期", days_left, date_str)
              : std::format("Expires {} · {}d left", date_str, days_left);
}

UiDnsUpstreamRow build_dns_row(
    const DnsUpstreamEntry& entry,
    bool probing_all,
    const ankerl::unordered_dense::map<std::string, DnsProbeResult>* cache) {
    UiDnsUpstreamRow row;
    row.id = entry.id;
    row.name = entry.name;
    if (!is_zh() && entry.builtin) {
        if (entry.id == "alidns") row.name = "AliDNS";
        else if (entry.id == "dnspod") row.name = "Tencent DNSPod";
        else if (entry.id == "volc") row.name = "Volcengine";
        else if (entry.id == "ali_udp") row.name = "AliDNS Public";
        else if (entry.id == "114_udp") row.name = "114DNS";
    }
    row.address = entry.address;
    row.protocol_tag = entry.protocol_tag;
    row.enabled = entry.enabled;
    row.builtin = entry.builtin;
    row.probing = probing_all;
    if (cache) {
        if (auto it = cache->find(entry.id); it != cache->end()) {
            row.polluted = it->second.polluted;
            if (it->second.reachable) {
                row.delay_ms = static_cast<std::int32_t>(std::max<uint32_t>(1u, it->second.latency_ms));
            } else {
                row.delay_ms = -1;
            }
        }
    }
    return row;
}

} // namespace

bool is_light_preset_name(std::string_view name) noexcept {
    return iequals(name, "fluent light") || iequals(name, "one light") ||
           iequals(name, "catppuccin latte") || iequals(name, "solarized light");
}

std::string resolve_preset_for_darkness(std::string_view current_preset, bool want_dark) {
    if (current_preset.empty() || iequals(current_preset, "fluent") ||
        iequals(current_preset, "fluent light") || iequals(current_preset, "fluent dark")) {
        return want_dark ? "Fluent Dark" : "Fluent Light";
    }
    if (iequals(current_preset, "one dark") || iequals(current_preset, "one light")) {
        return want_dark ? "One Dark" : "One Light";
    }
    if (iequals(current_preset, "catppuccin mocha") || iequals(current_preset, "catppuccin latte")) {
        return want_dark ? "Catppuccin Mocha" : "Catppuccin Latte";
    }
    if (want_dark && is_light_preset_name(current_preset)) {
        return "Fluent Dark";
    }
    if (!want_dark && !is_light_preset_name(current_preset)) {
        return "Fluent Light";
    }
    return std::string(current_preset);
}

std::string format_kernel_version(std::string_view ver) {
    if (ver.empty()) return "Mihomo v1.19.36";
    if (ver.starts_with('v')) return std::format("Mihomo {}", ver);
    return std::string(ver);
}

std::string format_hms_now() {
    const auto now = std::chrono::system_clock::now();
    const std::tm local_tm = local_tm_from_time_t(std::chrono::system_clock::to_time_t(now));
    return std::format("{:02}:{:02}:{:02}", local_tm.tm_hour, local_tm.tm_min, local_tm.tm_sec);
}

std::string format_relative_zh_en(int64_t unix_ts) {
    if (unix_ts <= 0) return std::string(tr("刚刚", "just now"));
    const int64_t now = current_unix_secs();
    const int64_t diff = std::max<int64_t>(0, now - unix_ts);
    if (!is_zh()) return format_relative_time(unix_ts, now);
    if (diff < 60) return "刚刚更新";
    if (diff < 3600) return std::format("{} 分钟前更新", diff / 60);
    if (diff < 86400) return std::format("{} 小时前更新", diff / 3600);
    return std::format("{} 天前更新", diff / 86400);
}

std::string format_profile_health_badge(
    const ProfileEntry& entry,
    bool zh,
    int64_t now_unix) {
    switch (entry.health.kind) {
        case ProfileHealthKind::Exhausted:
            return zh ? "流量已用尽" : "Exhausted";
        case ProfileHealthKind::Expired:
            return zh ? "已到期" : "Expired";
        case ProfileHealthKind::UrlInvalid:
            return zh ? "地址失效" : "URL Invalid";
        case ProfileHealthKind::Warning:
        case ProfileHealthKind::Healthy:
            break;
    }

    if (entry.userinfo) {
        if (entry.userinfo->expire_unix && *entry.userinfo->expire_unix > now_unix) {
            const int64_t secs_left = *entry.userinfo->expire_unix - now_unix;
            const int64_t days_left = (secs_left + 86399) / 86400;
            if (days_left <= 7) {
                return zh ? std::format("{} 天后到期", days_left)
                          : std::format("{}d left", days_left);
            }
        }
        if (entry.userinfo->total > 0) {
            const uint64_t used = entry.userinfo->used_bytes();
            const uint64_t rem = (entry.userinfo->total > used) ? (entry.userinfo->total - used) : 0ULL;
            const double rem_gb = static_cast<double>(rem) / (1024.0 * 1024.0 * 1024.0);
            return zh ? std::format("余 {:.1f} GB", rem_gb)
                      : std::format("{:.1f} GB left", rem_gb);
        }
    }

    if (entry.health.kind == ProfileHealthKind::Warning) {
        const std::string& h = zh ? entry.health.headline_zh : entry.health.headline_en;
        if (!h.empty()) return h;
        return zh ? "余量预警" : "Low Quota";
    }
    return {};
}

std::string format_webdav_status_text(const WebDavConfig& cfg, bool zh) {
    if (!cfg.enabled || trim_sv(cfg.url).empty()) {
        return zh ? "未配置" : "Not Set";
    }
    if (cfg.last_synced_unix > 0) {
        return zh ? "WebDAV · 已连接" : "WebDAV · Connected";
    }
    return zh ? "WebDAV · 已配置" : "WebDAV · Configured";
}

UiCheckStatus to_ui_check_status(CheckStatus st) noexcept {
    switch (st) {
        case CheckStatus::Pass:    return UiCheckStatus::Ok;
        case CheckStatus::Warning:    return UiCheckStatus::Warning;
        case CheckStatus::Fail:    return UiCheckStatus::Error;
        case CheckStatus::Skipped: return UiCheckStatus::Pending;
    }
    return UiCheckStatus::Pending;
}

std::string diag_check_label(std::string_view id, std::string_view title_key) {
    if (id == "core" || id == "core_process" || id == "mixed_port") {
        return std::string(tr("内核与端口", "Core & Port"));
    }
    if (id == "system_proxy") return std::string(tr("系统代理", "System Proxy"));
    if (id == "tun_device") return "TUN";
    if (id == "proxy_mode") return std::string(tr("代理模式", "Proxy Mode"));
    if (id == "clock_skew") return std::string(tr("系统时钟", "System Clock"));
    if (id == "subscription" || id == "active_profile") {
        return std::string(tr("当前订阅", "Active Profile"));
    }
    if (id == "dns" || id == "dns_resolve") {
        return std::string(tr("DNS 解析", "DNS Resolution"));
    }
    if (id == "captive_portal") return std::string(tr("门户认证", "Captive Portal"));
    if (id == "direct_https") return std::string(tr("直连外网", "Direct Internet"));
    if (id == "port_contrast") return std::string(tr("节点端口连通", "Node TCP Reachability"));
    if (id == "current_node") return std::string(tr("当前节点", "Current Node"));
    if (id == "sample_nodes") return std::string(tr("备选抽样", "Sample Nodes"));
    return std::string(title_key);
}

std::string diag_summary_headline(const DiagnosisReport& report) {
    if (!report.summary_detail.empty()) return report.summary_detail;
    switch (report.category) {
        case DiagnosisCategory::Healthy:
            return std::string(tr("网络与代理链路状态正常", "Network and proxy chain are healthy"));
        case DiagnosisCategory::LocalConfig:
            return std::string(tr("检测到本机代理或内核配置异常", "Local proxy or core configuration issue detected"));
        case DiagnosisCategory::LocalNetwork:
            return std::string(tr("当前网络环境存在连通性或 DNS 异常", "Current network connectivity or DNS issue detected"));
        case DiagnosisCategory::SubscriptionService:
            return std::string(tr("当前订阅或出口节点不可用", "Active subscription or exit node is unreachable"));
        case DiagnosisCategory::HighLatency:
            return std::string(tr("当前链路可用但延迟偏高", "Connection works with elevated latency"));
        case DiagnosisCategory::Inconclusive:
            return std::string(tr("诊断完成，请检查详细结果", "Diagnosis completed — inspect details"));
    }
    return std::string(tr("诊断完成", "Diagnosis complete"));
}

std::string repair_button_label(const RepairAction& act) {
    switch (act.kind) {
        case RepairActionKind::StartCore:
            return std::string(tr("启动内核", "Start Core"));
        case RepairActionKind::RepairSystemProxy:
            return std::string(tr("修复系统代理", "Repair System Proxy"));
        case RepairActionKind::SwitchModeRule:
            return std::string(tr("切回规则模式", "Switch to Rule Mode"));
        case RepairActionKind::SwitchFastestNode: {
            auto sn = sanitize_display_name(act.node);
            return std::format("{}{} ({} ms)", tr("切换至 ", "Switch to "), sn.display_name, act.delay_ms);
        }
        case RepairActionKind::UpdateActiveSubscription:
            return std::string(tr("更新当前订阅", "Update Subscription"));
        case RepairActionKind::DisableProxyTemporarily:
            return std::string(tr("临时关闭代理", "Disable Proxy"));
    }
    return std::string(tr("一键修复", "Fix"));
}

void project_diagnosis_report(UiDiagnosticState& diag, const DiagnosisReport& report) {
    diag.running = false;
    diag.elapsed_ms = report.elapsed_ms;
    diag.headline = diag_summary_headline(report);
    diag.overall_status = (report.category == DiagnosisCategory::Healthy)
                              ? UiCheckStatus::Ok
                              : (report.category == DiagnosisCategory::HighLatency
                                     ? UiCheckStatus::Warning
                                     : UiCheckStatus::Error);

    diag.hops = {
        {std::string(tr("本机配置", "Local Config")), "", UiCheckStatus::Ok},
        {std::string(tr("当前网络", "Network")), "", UiCheckStatus::Ok},
        {std::string(tr("代理节点", "Proxy Nodes")), "", UiCheckStatus::Ok},
    };
    diag.groups = {
        {std::string(tr("本机配置", "Local Config")), "", false, {}},
        {std::string(tr("当前网络", "Network")), "", false, {}},
        {std::string(tr("代理节点", "Proxy Nodes")), "", false, {}},
    };

    for (const auto& chk : report.checks) {
        std::size_t gidx = 0;
        if (chk.layer == "network") gidx = 1;
        else if (chk.layer == "subscription") gidx = 2;

        UiDiagnosticCheck u;
        u.label = diag_check_label(chk.id, chk.title_key);
        u.detail = chk.detail;
        u.detail_mono = (chk.id == "core" || chk.id == "core_process" || chk.id == "mixed_port" ||
                         chk.id == "clock_skew" || chk.id == "dns" || chk.id == "dns_resolve" ||
                         chk.id == "direct_https");
        u.status = to_ui_check_status(chk.status);
        if (chk.status == CheckStatus::Fail) {
            u.badge_text = (chk.id == "current_node" && !chk.latency_ms)
                               ? std::string(tr("超时", "Timeout"))
                               : std::string(tr("异常", "Fail"));
        } else if (chk.status == CheckStatus::Warning) {
            u.badge_text = chk.latency_ms ? std::format("{} ms", *chk.latency_ms)
                                          : std::string(tr("警告", "Warn"));
        } else if (chk.status == CheckStatus::Skipped) {
            u.badge_text = "--";
        } else {
            u.badge_text = chk.latency_ms ? std::format("{} ms", *chk.latency_ms)
                                          : std::string(tr("正常", "OK"));
        }
        if (chk.id == "current_node") {
            u.region_code = classify_region(chk.detail);
        }
        diag.groups[gidx].checks.push_back(std::move(u));
    }

    for (std::size_t gi = 0; gi < 3; ++gi) {
        auto& grp = diag.groups[gi];
        const std::size_t total = grp.checks.size();
        std::size_t ok_cnt = 0;
        std::size_t err_cnt = 0;
        std::size_t warn_cnt = 0;
        for (const auto& ck : grp.checks) {
            if (ck.status == UiCheckStatus::Ok) ++ok_cnt;
            else if (ck.status == UiCheckStatus::Error) ++err_cnt;
            else if (ck.status == UiCheckStatus::Warning) ++warn_cnt;
        }
        grp.is_error = (err_cnt > 0);
        if (err_cnt > 0) {
            grp.summary = std::format("{} {}", err_cnt, tr("异常", "issue"));
            diag.hops[gi].status = UiCheckStatus::Error;
            diag.hops[gi].summary = grp.summary;
        } else if (warn_cnt > 0) {
            grp.summary = std::format("{} {}", warn_cnt, tr("警告", "warn"));
            diag.hops[gi].status = UiCheckStatus::Warning;
            diag.hops[gi].summary = grp.summary;
        } else {
            grp.summary = std::format("{}/{} {}", ok_cnt, total, tr("正常", "OK"));
            diag.hops[gi].status = UiCheckStatus::Ok;
            diag.hops[gi].summary = std::format("{}/{}", ok_cnt, total);
        }
    }

    diag.repairs.clear();
    for (std::size_t i = 0; i < report.repairs.size(); ++i) {
        diag.repairs.push_back(UiRepairButton{
            std::to_string(i),
            repair_button_label(report.repairs[i]),
            i == 0,
        });
    }
}

void project_rule_packs_and_tun_scope(
    WorkbenchState& vm,
    const AppSettings& settings,
    std::string_view active_profile_yaml) {
    const auto normalized = normalize_rule_pack_configs(settings.rule_packs);

    std::vector<std::string> avail_groups;
    avail_groups.reserve(vm.groups.size());
    for (const auto& g : vm.groups) {
        avail_groups.push_back(g.name);
    }
    if (avail_groups.empty() && !active_profile_yaml.empty()) {
        avail_groups = extract_yaml_proxy_groups(active_profile_yaml);
    }

    const bool zh = is_zh();
    const bool loc_zh = settings.localize_terms && zh;
    const auto metas = builtin_rule_packs();
    vm.rule_packs.clear();
    vm.rule_packs.reserve(metas.size());

    for (std::size_t i = 0; i < metas.size(); ++i) {
        const auto& meta = metas[i];
        const auto& cfg = normalized[i];
        UiRulePackCard card;
        card.id = std::string(meta.id);
        card.category = meta.category;
        card.title = std::string(zh ? meta.title_zh : meta.title_en);
        card.subtitle = std::string(zh ? meta.subtitle_zh : meta.subtitle_en);
        card.search_keywords = std::string(meta.search_keywords);
        auto [d1, d2] = format_builtin_pack_detail_lines(meta.id, cfg.mode, loc_zh);
        card.detail_line_1 = std::move(d1);
        card.detail_line_2 = std::move(d2);
        card.mode = cfg.mode;
        card.policy_override = cfg.policy_override;
        card.resolved_policy = resolve_rule_pack_target_policy(
            cfg.id, cfg.mode, cfg.policy_override, avail_groups);
        card.display_policy = display_policy_name(card.resolved_policy, loc_zh);
        vm.rule_packs.push_back(std::move(card));
    }

    vm.tun_scope_mode = settings.tun_scope_mode;
    vm.settings.tun_scope_mode = settings.tun_scope_mode;
    vm.settings.tun_scope_count = static_cast<std::uint32_t>(settings.tun_scope_entries.size());
    vm.tun_scope_entries = settings.tun_scope_entries;
}

void project_dns_page(
    WorkbenchState& vm,
    const DnsConfig& dns,
    const ankerl::unordered_dense::map<std::string, DnsProbeResult>* probe_cache) {
    const bool probing_all = vm.dns_page.probing_all;
    vm.dns_page.takeover_enabled = dns.takeover_enabled;
    vm.dns_page.enhanced_mode = dns.enhanced_mode;
    vm.dns_page.respect_rules = dns.respect_rules;
    vm.dns_page.strategy = dns.strategy;
    vm.dns_page.fake_ip_filter = dns.fake_ip_filter;

    vm.dns_page.domestic.clear();
    vm.dns_page.domestic.reserve(dns.domestic_upstreams.size());
    for (const auto& entry : dns.domestic_upstreams) {
        vm.dns_page.domestic.push_back(build_dns_row(entry, probing_all, probe_cache));
    }

    vm.dns_page.overseas.clear();
    vm.dns_page.overseas.reserve(dns.overseas_upstreams.size());
    for (const auto& entry : dns.overseas_upstreams) {
        vm.dns_page.overseas.push_back(build_dns_row(entry, probing_all, probe_cache));
    }
}

void project_sync_page(
    WorkbenchState& vm,
    const WebDavConfig& webdav,
    std::span<const SyncSnapshotEntry> snapshots) {
    const bool zh = is_zh();
    vm.sync_page.configured = webdav.enabled && !trim_sv(webdav.url).empty();
    vm.sync_page.connected = vm.sync_page.configured && (webdav.last_synced_unix > 0);
    vm.sync_page.url_display = webdav.url;
    vm.sync_page.scheduled_sync = webdav.scheduled_sync;
    vm.sync_page.sync_interval_hours = webdav.sync_interval_hours;
    vm.sync_page.sync_on_change = webdav.auto_sync;
    vm.sync_page.sync_profiles = webdav.sync_profiles;
    vm.sync_page.sync_rules = webdav.sync_rules;
    vm.sync_page.sync_dns = webdav.sync_dns;
    vm.sync_page.sync_local_settings = webdav.sync_local_settings;

    vm.sync_page.snapshots.clear();
    vm.sync_page.snapshots.reserve(snapshots.size());
    for (const auto& s : snapshots) {
        vm.sync_page.snapshots.push_back(UiSyncSnapshotItem{
            s.id,
            s.title,
            s.is_cloud,
            s.is_latest,
            s.summary,
            format_snapshot_time_text(s.created_at_unix, zh),
        });
    }
}

void project_static_state(WorkbenchState& vm, const StaticProjectionInput& in) {
    const auto& s = in.settings;
    const bool zh = is_zh();
    const bool loc_zh = s.localize_terms && zh;
    const int64_t now_unix = current_unix_secs();

    vm.system_lang_is_zh = cclash::i18n::system_language_is_zh();
    vm.sidebar_mode = s.sidebar_mode;
    vm.has_profiles = !in.profiles.empty();
    vm.onboarding_active = !s.onboarding_completed;
    vm.onboarding_step = std::min<std::uint8_t>(in.onboarding_step, 2u);
    vm.onboarding_imported_name = std::string(in.onboarding_imported_name);

    vm.proxy_mode = s.mode;
    vm.mixed_port = s.mixed_port;
    vm.hide_timeout_nodes = s.hide_unavailable_nodes;
    vm.profiles_grid_view = s.profiles_grid_view;
    vm.multi_sub_enabled = s.multi_sub_fusion_enabled;

    vm.custom_rules_enabled = s.custom_rules_enabled;
    vm.builtin_rules_enabled = s.builtin_rules_enabled;
    vm.subscription_rules_enabled = s.subscription_rules_enabled;
    vm.builtin_view_mode = s.builtin_view_mode;
    vm.builtin_detail_level = s.builtin_detail_level;

    vm.profiles.clear();
    vm.profiles.reserve(in.profiles.size());
    vm.active_profile_id.clear();
    vm.active_profile_url.clear();
    vm.active_profile_name = "-";
    vm.active_profile_health = ProfileHealthStatus{};
    vm.active_profile_quota_fraction = 0.0f;
    vm.active_profile_quota_text = "--";
    vm.active_profile_expiry_text.clear();

    for (const auto& p : in.profiles) {
        UiProfileItem item;
        item.id = p.id;
        item.name = p.name;
        item.url = p.url.value_or("");
        item.is_local = !p.url.has_value() || p.url->empty();
        item.active = (s.active_profile_id && *s.active_profile_id == p.id);
        item.node_count = static_cast<std::uint32_t>(p.node_count);
        std::string expiry_text;
        if (p.userinfo && p.userinfo->expire_unix && *p.userinfo->expire_unix > 0) {
            expiry_text = format_expiry_date_text(*p.userinfo->expire_unix, now_unix, zh);
        }
        item.updated_text = std::format(
            "{} {} · {}", p.node_count, tr("节点", "nodes"), format_relative_zh_en(p.updated_at_unix));
        if (!expiry_text.empty()) {
            item.updated_text += " · " + expiry_text;
        }
        if (p.userinfo && p.userinfo->total > 0) {
            item.quota_fraction = p.userinfo->used_fraction();
            item.quota_text = format_quota(p.userinfo->used_bytes(), p.userinfo->total);
        } else {
            item.quota_fraction = -1.0f;
        }
        item.fusion_role = p.fusion_role;
        item.health = p.health;
        item.health_badge_text = format_profile_health_badge(p, zh, now_unix);

        if (item.active) {
            vm.active_profile_id = item.id;
            vm.active_profile_url = item.url;
            vm.active_profile_name = item.name;
            vm.active_profile_health = item.health;
            vm.active_profile_quota_fraction = std::max(0.0f, item.quota_fraction);
            vm.active_profile_quota_text = item.quota_text.empty() ? "--" : item.quota_text;
            vm.active_profile_expiry_text = expiry_text;
        }
        vm.profiles.push_back(std::move(item));
    }

    if (vm.active_profile_id.empty() && !vm.profiles.empty()) {
        auto& front = vm.profiles.front();
        front.active = true;
        vm.active_profile_id = front.id;
        vm.active_profile_url = front.url;
        vm.active_profile_name = front.name;
        vm.active_profile_health = front.health;
        vm.active_profile_quota_fraction = std::max(0.0f, front.quota_fraction);
        vm.active_profile_quota_text = front.quota_text.empty() ? "--" : front.quota_text;
        if (!in.profiles.empty() && in.profiles.front().userinfo &&
            in.profiles.front().userinfo->expire_unix && *in.profiles.front().userinfo->expire_unix > 0) {
            vm.active_profile_expiry_text =
                format_expiry_date_text(*in.profiles.front().userinfo->expire_unix, now_unix, zh);
        }
    }

    vm.has_healthy_backup =
        select_healthy_backup_profile_id(in.profiles, vm.active_profile_id).has_value();

    vm.custom_rules.clear();
    vm.custom_rules.reserve(s.custom_rules.size());
    for (std::size_t i = 0; i < s.custom_rules.size(); ++i) {
        const auto& r = s.custom_rules[i];
        vm.custom_rules.push_back(UiCustomRuleRow{
            std::to_string(i),
            r.rule_type,
            std::string(display_rule_type(r.rule_type, loc_zh)),
            r.payload,
            display_rule_payload(r.rule_type, r.payload, loc_zh),
            r.policy,
            display_policy_name(r.policy, loc_zh),
            r.enabled,
        });
    }

    vm.subscription_rules = cached_subscription_rules(vm.active_profile_id, in.active_profile_yaml, loc_zh);

    if (s.region_lock_scope == RegionLockScope::CrossSubscription && s.multi_sub_fusion_enabled) {
        std::uint32_t cnt = 0;
        for (const auto& p : in.profiles) {
            if (p.fusion_role != SubscriptionFusionRole::Excluded) ++cnt;
        }
        vm.region_lock_sub_count = std::max<std::uint32_t>(1u, cnt);
    } else {
        vm.region_lock_sub_count = 1u;
    }

    project_rule_packs_and_tun_scope(vm, s, in.active_profile_yaml);
    project_dns_page(vm, s.dns, in.dns_probe_cache);
    project_sync_page(vm, s.webdav, in.sync_snapshots);

    // 1. Appearance
    vm.settings.theme_preset = std::string(in.effective_theme_preset);
    vm.settings.appearance_mode = s.appearance_mode;
    vm.settings.language = s.language;
    vm.settings.localize_terms = s.localize_terms;

    // 2. General
    vm.settings.auto_start = s.autostart;
    vm.settings.silent_start = s.silent_start;
    vm.settings.close_to_tray = s.close_to_tray;
    vm.settings.register_clash_scheme = s.register_clash_scheme;

    // 3. System Proxy
    vm.settings.system_proxy_guard = s.system_proxy_guard;
    vm.settings.system_proxy_bypass = s.system_proxy_bypass;

    // 4. Ports
    vm.settings.mixed_port = s.mixed_port;
    vm.settings.socks_port_enabled = s.socks_port_enabled;
    vm.settings.socks_port = s.socks_port;
    vm.settings.http_port_enabled = s.http_port_enabled;
    vm.settings.http_port = s.http_port;
    vm.settings.allow_lan = s.allow_lan;

    // 5. Transport
    vm.settings.ipv6_enabled = s.ipv6_enabled;
    vm.settings.tcp_concurrent = s.tcp_concurrent;
    vm.settings.sniffer_enabled = s.sniffer_enabled;
    vm.settings.find_process_mode = s.find_process_mode;
    vm.settings.global_client_fingerprint = s.global_client_fingerprint;
    vm.settings.unified_delay = s.unified_delay;
    vm.settings.test_url = s.latency_test_url;

    // 6. TUN
    vm.settings.tun_stack = s.tun_stack;
    vm.settings.tun_strict_route = s.tun_strict_route;
    vm.settings.tun_mtu = s.tun_mtu;
    vm.settings.tun_scope_mode = s.tun_scope_mode;
    vm.settings.tun_scope_count = static_cast<std::uint32_t>(s.tun_scope_entries.size());
    vm.settings.service_installed = in.service_installed;

    // 7. Subscriptions
    vm.settings.auto_update_subscriptions = s.auto_update_subscriptions;
    vm.settings.subscription_update_interval_hours = s.subscription_update_interval_hours;
    vm.settings.auto_failover_backup = s.auto_failover_backup;

    // 8. Routing Guards & Multi-Level Region Lock
    vm.settings.preflight_canary_enabled = s.preflight_canary_enabled;
    vm.settings.sticky_guard_mode = s.sticky_guard_mode;
    vm.settings.region_lock_scope = s.region_lock_scope;
    vm.settings.region_lock_switch = s.region_lock_switch;
    vm.settings.region_lock_exhausted = s.region_lock_exhausted;
    vm.settings.sticky_target_region = s.sticky_target_region;
    vm.settings.primary_locked_region = s.primary_locked_region;
    vm.settings.disconnect_on_switch = s.auto_close_old_connections;
    vm.settings.hide_timeout_nodes = s.hide_unavailable_nodes;

    // 9. Updates
    vm.settings.auto_check_app_update = s.auto_check_app_update;
    vm.settings.app_update_interval_hours = s.app_update_interval_hours;
    vm.settings.auto_update_geodata = s.auto_update_geodata;
    vm.settings.geodata_update_interval_hours = s.geodata_update_interval_hours;

    // 10. Kernel
    vm.settings.core_log_level = s.core_log_level;

    // WebDAV summary fields
    vm.settings.webdav_configured = s.webdav.enabled && !trim_sv(s.webdav.url).empty();
    vm.settings.webdav_connected = vm.settings.webdav_configured && (s.webdav.last_synced_unix > 0);
    vm.settings.webdav_auto_sync = s.webdav.auto_sync;
    vm.settings.webdav_status_text = format_webdav_status_text(s.webdav, zh);
    vm.settings.webdav_url = s.webdav.url;
    vm.settings.webdav_username = s.webdav.username;

    vm.settings.app_version = std::format("cclash v{}", engine::kAppVersion);
    vm.settings.update_state = in.update_lifecycle;
    if (in.last_update_info) {
        vm.settings.last_update_info = *in.last_update_info;
    }
    if (const auto* info = running_info_of(in.kernel_state); info && !info->version.empty()) {
        vm.kernel_version = info->version;
        vm.settings.kernel_version = format_kernel_version(info->version);
        vm.last_kernel_error.clear();
    } else if (const auto* fault = std::get_if<kernel_state::Fault>(&in.kernel_state)) {
        vm.kernel_version = std::string(tr("内核启动失败", "Core start failed"));
        if (!fault->message.empty()) {
            vm.last_kernel_error = fault->message;
        }
    } else {
        vm.kernel_version = std::string(tr("内核未启动", "Kernel Stopped"));
    }
    vm.settings.global_yaml_override = s.yaml_override;

    if (vm.download_speed.empty() || !vm.core_running) {
        vm.download_speed = "0 B/s";
        vm.upload_speed = "0 B/s";
        vm.sparkline_peak_label = "1 KB/s";
        vm.total_traffic = "0 B";
        vm.active_connections_count = 0;
    }
    if (vm.exit_node_name.empty() || vm.exit_node_name == "未选择" || vm.exit_node_name == "None") {
        vm.exit_region_code = "--";
        vm.exit_node_name = std::string(tr("未选择", "None"));
        vm.exit_delay_ms = 0;
    }
    if (vm.exit_ip_text.empty()) {
        vm.exit_ip_text = "--";
    }
}

void project_groups(
    WorkbenchState& vm,
    const ProxiesSnapshot& snap,
    const AppSettings& settings,
    std::string_view active_profile_yaml) {
    const bool zh = is_zh();

    ankerl::unordered_dense::set<std::string> backup_nodes;
    std::string primary_lock_now;
    for (const auto& g : snap.groups) {
        if (g.name == "__cclash_backup_pool") {
            for (const auto& m : g.all) backup_nodes.insert(m);
        } else if (g.name == "__cclash_primary_lock__") {
            primary_lock_now = g.now;
        }
    }

    vm.groups.clear();
    for (const auto& g : snap.groups) {
        if (g.hidden || g.name.starts_with("__cclash_") || g.name == "固定地区") continue;
        UiGroupItem ug;
        ug.name = g.name;
        ug.display_name = display_group_name(g.name, zh);
        if (zh) ug.display_name = normalize_china_display_name(ug.display_name);
        ug.type = g.group_type.as_display_str();
        ug.is_managed = (g.name == "跨订阅自动" || g.name == "跨订阅容灾");
        ug.is_auto = (g.group_type.kind == ProxyGroupTypeKind::UrlTest ||
                      g.group_type.kind == ProxyGroupTypeKind::Fallback ||
                      g.group_type.kind == ProxyGroupTypeKind::LoadBalance);
        ug.fixed_node = g.fixed;

        const std::string resolved_now =
            (g.now == "__cclash_primary_lock__" && !primary_lock_now.empty()) ? primary_lock_now : g.now;
        const auto now_san = sanitize_display_name(resolved_now);
        ug.now_node = normalize_china_display_name(now_san.display_name.empty() ? resolved_now : now_san.display_name);
        ug.now_region_code = now_san.region_badge.empty() ? classify_region(resolved_now) : now_san.region_badge;

        // Resolve delay through nested groups so group cards/rails reflect the active leaf node
        // and accurately map 0u -> -1 (timeout) instead of losing it to "--".
        std::string cur_delay_key = resolved_now;
        for (std::size_t depth = 0; depth <= snap.groups.size(); ++depth) {
            if (auto it = snap.nodes.find(cur_delay_key); it != snap.nodes.end() && it->second.delay_ms.has_value()) {
                ug.now_delay_ms = (*it->second.delay_ms == 0u)
                                      ? -1
                                      : static_cast<std::int32_t>(*it->second.delay_ms);
                break;
            }
            const auto git = std::find_if(snap.groups.begin(), snap.groups.end(), [&](const ProxyGroup& sub) {
                return sub.name == cur_delay_key;
            });
            if (git == snap.groups.end() || git->now.empty() || git->now == cur_delay_key) break;
            cur_delay_key = git->now;
        }

        ug.nodes.reserve(g.all.size());
        for (const auto& member : g.all) {
            if (member == "__cclash_primary_lock__" || member.starts_with("__cclash_")) continue;
            UiNodeCard card;
            card.name = member;
            const auto sn = sanitize_display_name(member);
            card.display_name = normalize_china_display_name(sn.display_name.empty() ? member : sn.display_name);
            card.region_code = sn.region_badge.empty() ? classify_region(member) : sn.region_badge;
            card.selected = (member == resolved_now);
            card.is_backup_sub = backup_nodes.contains(member);
            if (auto it = snap.nodes.find(member); it != snap.nodes.end()) {
                card.udp = it->second.udp;
                card.protocol = it->second.node_type + (it->second.udp ? " · UDP" : "");
                if (it->second.delay_ms.has_value()) {
                    card.delay_ms = (*it->second.delay_ms == 0)
                                        ? -1
                                        : static_cast<std::int32_t>(*it->second.delay_ms);
                }
            } else {
                card.protocol = "Direct";
            }
            ug.nodes.push_back(std::move(card));
        }
        vm.groups.push_back(std::move(ug));
    }

    {
        ankerl::unordered_dense::set<std::string> seen_real_nodes;
        std::vector<std::string> reg_order;
        ankerl::unordered_dense::map<std::string, std::size_t> reg_counts;
        for (const auto& g : vm.groups) {
            if (g.is_managed) continue;
            for (const auto& n : g.nodes) {
                if (n.region_code.empty()) continue;
                if (settings.region_lock_scope == RegionLockScope::CurrentSubscription && n.is_backup_sub) continue;
                if (!seen_real_nodes.insert(n.name).second) continue;
                const std::string rc = normalize_region_upper(n.region_code);
                if (rc.empty() || rc == "CN" || rc == "RU") continue;
                auto [it, inserted] = reg_counts.try_emplace(rc, 0u);
                if (inserted) reg_order.push_back(rc);
                ++it->second;
            }
        }
        vm.sticky_regions.clear();
        vm.sticky_regions.reserve(reg_order.size());
        for (const auto& rc : reg_order) {
            vm.sticky_regions.emplace_back(rc, reg_counts[rc]);
        }
        std::stable_sort(vm.sticky_regions.begin(), vm.sticky_regions.end(),
                         [](const auto& a, const auto& b) { return a.second > b.second; });
    }

    const bool sel_ok = std::any_of(vm.groups.begin(), vm.groups.end(), [&](const UiGroupItem& g) {
        return g.name == vm.selected_group;
    });
    if (!sel_ok && !vm.groups.empty()) {
        vm.selected_group = vm.groups.front().name;
        for (const auto& g : vm.groups) {
            if (!g.is_auto) {
                vm.selected_group = g.name;
                break;
            }
        }
    }

    const UiGroupItem* primary = nullptr;
    for (const auto& g : vm.groups) {
        if (g.name == vm.selected_group) {
            primary = &g;
            break;
        }
    }
    if (!primary && !vm.groups.empty()) primary = &vm.groups.front();
    if (primary) {
        vm.exit_region_code = primary->now_region_code.empty() ? "--" : primary->now_region_code;
        vm.exit_node_name = primary->now_node.empty() ? "-" : primary->now_node;
        vm.exit_delay_ms = primary->now_delay_ms;
    } else {
        vm.selected_group.clear();
        vm.exit_region_code = "--";
        vm.exit_node_name = "-";
        vm.exit_delay_ms = 0;
    }

    project_rule_packs_and_tun_scope(vm, settings, active_profile_yaml);
}

std::vector<UiConnectionRow> project_connections(
    const ConnectionsSnapshot& snap,
    bool localize_zh) {
    std::vector<UiConnectionRow> rows;
    rows.reserve(snap.connections.size());
    for (const auto& c : snap.connections) {
        UiConnectionRow row;
        row.id = c.id;
        row.process = c.process.empty() ? "-" : c.process;
        const std::string& h = c.host.empty() ? c.destination_ip : c.host;
        row.host = c.destination_port.empty() ? h : std::format("{}:{}", h, c.destination_port);

        row.raw_rule_text = c.rule_payload.empty() ? c.rule : std::format("{} · {}", c.rule, c.rule_payload);
        const std::string_view disp_type = display_rule_type(c.rule, localize_zh);
        const std::string disp_payload = display_rule_payload(c.rule, c.rule_payload, localize_zh);
        row.rule_text = disp_payload.empty()
                            ? std::string(disp_type)
                            : std::format("{} · {}", disp_type, disp_payload);

        const std::string final_proxy = c.chains.empty() ? "DIRECT" : c.chains.front();
        if (iequals(final_proxy, "DIRECT") || iequals(final_proxy, "REJECT") || iequals(final_proxy, "REJECT-DROP")) {
            row.is_direct = iequals(final_proxy, "DIRECT");
            row.exit_node = display_policy_name(final_proxy, localize_zh);
            row.region_code.clear();
        } else {
            const auto sn = sanitize_display_name(final_proxy);
            row.exit_node = normalize_china_display_name(sn.display_name.empty() ? final_proxy : sn.display_name);
            row.region_code = sn.region_badge.empty() ? classify_region(final_proxy) : sn.region_badge;
            row.is_direct = false;
        }
        row.traffic_text = format_bytes(c.upload + c.download);
        std::string meta;
        auto append_part = [&](std::string_view part) {
            if (part.empty()) return;
            if (!meta.empty()) meta += " · ";
            meta += part;
        };
        append_part(c.conn_type);
        if (!c.destination_ip.empty()) {
            const std::string ip_port = c.destination_port.empty()
                                            ? c.destination_ip
                                            : std::format("{}:{}", c.destination_ip, c.destination_port);
            append_part(ip_port);
        }
        append_part(c.network);
        append_part(std::format("↑ {} ↓ {}", format_bytes(c.upload), format_bytes(c.download)));
        row.inspector_meta = std::move(meta);
        rows.push_back(std::move(row));
    }
    return rows;
}

HostTrayTelemetry build_tray_telemetry(
    const WorkbenchState& vm,
    const AppSettings& settings,
    std::uint64_t download_bps,
    std::uint64_t upload_bps) {
    HostTrayTelemetry snap;
    if (!vm.core_running) {
        snap.mode = domain::TrayMode::Idle;
    } else if (vm.system_proxy && vm.tun_enabled) {
        snap.mode = domain::TrayMode::Dual;
    } else if (vm.tun_enabled) {
        snap.mode = domain::TrayMode::Tun;
    } else if (vm.system_proxy) {
        snap.mode = domain::TrayMode::SystemProxy;
    } else {
        snap.mode = domain::TrayMode::Idle;
    }
    snap.proxy_mode = settings.mode;
    snap.core_running = vm.core_running;
    snap.system_proxy = vm.system_proxy;
    snap.tun_enabled = vm.tun_enabled;
    snap.is_zh = is_zh();
    snap.active_group = vm.selected_group;
    snap.active_node = vm.exit_node_name;
    snap.download_bps = download_bps;
    snap.upload_bps = upload_bps;
    snap.active_connections = vm.active_connections_count;
    snap.tooltip = std::format(
        "cclash :{}{}",
        settings.mixed_port,
        vm.core_running ? std::format(" · {}", vm.exit_node_name)
                        : std::string(is_zh() ? " · 已停止" : " · Stopped"));

    for (const auto& g : vm.groups) {
        if (g.name == vm.selected_group || snap.quick_nodes.empty()) {
            for (const auto& n : g.nodes) {
                if (snap.quick_nodes.size() >= 15) break;
                std::string lbl;
                if (!n.region_code.empty()) lbl += std::format("[{}] ", n.region_code);
                lbl += n.display_name;
                if (n.delay_ms > 0) lbl += std::format(" ({} ms)", n.delay_ms);
                snap.quick_nodes.push_back(HostTrayQuickNode{g.name, n.name, std::move(lbl), n.selected});
            }
            if (g.name == vm.selected_group) break;
        }
    }
    return snap;
}

} // namespace cclash::app
