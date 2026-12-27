#include "cclash/engine/quota_monitor.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <format>
#include <string>

#include "cclash/domain/text.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/net.hpp"

namespace cclash::engine {

namespace {

constexpr uint64_t kThreeGiB = 3ULL * 1024ULL * 1024ULL * 1024ULL;
constexpr uint64_t kFiveGiB = 5ULL * 1024ULL * 1024ULL * 1024ULL;
constexpr int64_t kThreeDaysSecs = 3LL * 86400LL;
constexpr std::string_view kQuotaUserAgent = "clash.meta/1.19 (cclash)";
constexpr size_t kMaxQuotaGetBytes = 2 * 1024 * 1024;

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

bool looks_like_html_page(std::string_view body) noexcept {
    const std::string_view trimmed = domain::trim_sv(domain::strip_utf8_bom(body));
    const std::string_view head = trimmed.substr(0, std::min<size_t>(512, trimmed.size()));
    return domain::istarts_with(head, "<!doctype html") ||
           domain::istarts_with(head, "<html") ||
           domain::icontains(head, "<head>") ||
           domain::icontains(head, "<body>");
}

bool body_explicitly_mentions_expired(std::string_view body) noexcept {
    const std::string_view head = body.substr(0, std::min<size_t>(2048, body.size()));
    return domain::icontains(head, "expired") ||
           head.find("到期") != std::string_view::npos ||
           head.find("已过期") != std::string_view::npos;
}

std::optional<domain::ProfileHealthStatus> parse_quota_hint_from_yaml_nodes(
    std::string_view yaml_body,
    int64_t now_unix) {
    if (domain::trim_sv(yaml_body).empty()) return std::nullopt;

    auto check_name = [&](std::string_view name) -> std::optional<domain::ProfileHealthStatus> {
        if (name.find("流量已用尽") != std::string_view::npos ||
            name.find("剩余流量：0") != std::string_view::npos ||
            name.find("剩余流量: 0") != std::string_view::npos ||
            name.find("剩余流量:0") != std::string_view::npos ||
            domain::icontains(name, "remaining: 0") ||
            domain::icontains(name, "remaining:0") ||
            domain::icontains(name, "traffic: 0")) {
            return domain::ProfileHealthStatus{
                domain::ProfileHealthKind::Exhausted,
                "流量已用尽",
                "Quota Exhausted",
                now_unix,
            };
        }
        if (name.find("已到期") != std::string_view::npos ||
            name.find("已过期") != std::string_view::npos ||
            name.find("套餐已过期") != std::string_view::npos ||
            domain::icontains(name, "subscription expired") ||
            domain::icontains(name, "plan expired")) {
            return domain::ProfileHealthStatus{
                domain::ProfileHealthKind::Expired,
                "订阅已到期",
                "Subscription Expired",
                now_unix,
            };
        }
        return std::nullopt;
    };

    // Fast AST endpoint scan first
    for (const auto& ep : extract_yaml_node_endpoints(yaml_body)) {
        if (auto h = check_name(ep.name)) return h;
    }
    // Also scan raw lines for junk info-nodes whose port may be 0 or omitted
    size_t pos = 0;
    while (pos < yaml_body.size()) {
        const size_t nl = yaml_body.find('\n', pos);
        const std::string_view line =
            (nl == std::string_view::npos) ? yaml_body.substr(pos) : yaml_body.substr(pos, nl - pos);
        if (line.find("name:") != std::string_view::npos) {
            if (auto h = check_name(line)) return h;
        }
        if (nl == std::string_view::npos) break;
        pos = nl + 1;
    }
    return std::nullopt;
}

bool is_loopback_url_local(std::string_view url) noexcept {
    std::string_view rest = domain::trim_sv(url);
    if (domain::istarts_with(rest, "http://")) rest.remove_prefix(7);
    else if (domain::istarts_with(rest, "https://")) rest.remove_prefix(8);
    else return false;
    const auto slash = rest.find('/');
    const std::string_view hp = (slash == std::string_view::npos) ? rest : rest.substr(0, slash);
    const auto colon = hp.rfind(':');
    const std::string_view host = (colon == std::string_view::npos) ? hp : hp.substr(0, colon);
    return host == "127.0.0.1" || domain::iequals(host, "localhost");
}

bool probe_host_online_direct(uint32_t timeout_ms = 1200) {
    infra::HttpRequest req;
    req.method = "GET";
    req.url = "http://connect.rom.miui.com/generate_204";
    req.proxy_kind = infra::HttpProxyKind::BypassProxy;
    req.timeout_ms = timeout_ms;
    req.max_redirects = 0;
    req.max_response_bytes = 4096;
    auto resp = infra::http_request(req);
    return resp && resp->status_code >= 200 && resp->status_code < 400;
}

std::expected<infra::HttpResponse, infra::HttpError> send_dual_path(
    std::string_view method,
    std::string_view url,
    std::optional<uint16_t> local_proxy_port,
    uint32_t timeout_ms,
    size_t max_bytes) {
    auto attempt = [&](infra::HttpProxyKind kind, std::string host_port) {
        infra::HttpRequest req;
        req.method = std::string(method);
        req.url = std::string(url);
        req.proxy_kind = kind;
        req.proxy_host_port = std::move(host_port);
        req.timeout_ms = timeout_ms;
        req.max_redirects = 5;
        req.max_response_bytes = max_bytes;
        req.headers.emplace_back("User-Agent", std::string(kQuotaUserAgent));
        return infra::http_request(req);
    };

    // Always try direct first (works for domestic panels & loopback tests without relying on proxy)
    auto direct = attempt(infra::HttpProxyKind::BypassProxy, {});
    if (direct) return direct;

    // Fallback to local proxy when available and URL is non-loopback (handles GFW-blocked panels)
    if (local_proxy_port && *local_proxy_port > 0 && !is_loopback_url_local(url)) {
        auto proxied = attempt(infra::HttpProxyKind::NamedProxy, std::format("127.0.0.1:{}", *local_proxy_port));
        if (proxied) return proxied;
    }
    return direct;
}

std::string format_remaining_gb_zh(uint64_t remaining_bytes) {
    const double gb = static_cast<double>(remaining_bytes) / (1024.0 * 1024.0 * 1024.0);
    if (gb >= 1.0) return std::format("余 {:.1f} GB", gb);
    const double mb = static_cast<double>(remaining_bytes) / (1024.0 * 1024.0);
    return std::format("余 {:.0f} MB", mb);
}

std::string format_remaining_gb_en(uint64_t remaining_bytes) {
    const double gb = static_cast<double>(remaining_bytes) / (1024.0 * 1024.0 * 1024.0);
    if (gb >= 1.0) return std::format("{:.1f} GB left", gb);
    const double mb = static_cast<double>(remaining_bytes) / (1024.0 * 1024.0);
    return std::format("{:.0f} MB left", mb);
}

} // namespace

domain::ProfileHealthStatus evaluate_profile_health(
    const std::optional<domain::SubscriptionUserInfo>& info,
    std::string_view yaml_body_if_any,
    int64_t now_unix) {
    domain::ProfileHealthStatus st;
    st.kind = domain::ProfileHealthKind::Healthy;
    st.checked_at_unix = now_unix;

    if (info) {
        // 1. Expiry check (hard death)
        if (info->expire_unix && *info->expire_unix > 0 && now_unix >= *info->expire_unix) {
            st.kind = domain::ProfileHealthKind::Expired;
            st.headline_zh = "订阅已到期";
            st.headline_en = "Subscription Expired";
            return st;
        }
        // 2. Quota exhaustion check (hard death)
        if (info->total > 0 && info->used_bytes() >= info->total) {
            st.kind = domain::ProfileHealthKind::Exhausted;
            st.headline_zh = "流量已用尽";
            st.headline_en = "Quota Exhausted";
            return st;
        }
        // 3. Low-quota warning (< 3 GiB or >= 90% used)
        if (info->total > 0) {
            const uint64_t rem = info->total - info->used_bytes();
            if (rem < kThreeGiB || info->used_fraction() >= 0.90f) {
                st.kind = domain::ProfileHealthKind::Warning;
                st.headline_zh = format_remaining_gb_zh(rem);
                st.headline_en = format_remaining_gb_en(rem);
                return st;
            }
        }
        // 4. Expiring-soon warning (< 72h)
        if (info->expire_unix && *info->expire_unix > now_unix &&
            (*info->expire_unix - now_unix) < kThreeDaysSecs) {
            const int64_t rem_secs = *info->expire_unix - now_unix;
            const int64_t days = std::max<int64_t>(1, (rem_secs + 86399) / 86400);
            st.kind = domain::ProfileHealthKind::Warning;
            st.headline_zh = std::format("{} 天后到期", days);
            st.headline_en = std::format("Expires in {}d", days);
            return st;
        }
    }

    // 5. Fallback fake info-node scanner (handles panels without Subscription-Userinfo headers)
    if (auto hint = parse_quota_hint_from_yaml_nodes(yaml_body_if_any, now_unix)) {
        return *hint;
    }

    if (info && info->total > 0) {
        const uint64_t rem = info->total - info->used_bytes();
        st.headline_zh = format_remaining_gb_zh(rem);
        st.headline_en = format_remaining_gb_en(rem);
    }
    return st;
}

std::expected<RemoteQuotaRefreshResult, std::string> refresh_profile_quota_authoritative(
    const domain::ProfileEntry& entry,
    std::optional<uint16_t> local_proxy_port,
    uint32_t timeout_ms) {
    if (!entry.url || domain::trim_sv(*entry.url).empty()) {
        return std::unexpected("Profile has no remote subscription URL");
    }

    const int64_t now_unix = current_unix_secs();
    const std::string_view url = domain::trim_sv(*entry.url);

    auto classify_http_rejection = [&](const infra::HttpResponse& resp) -> RemoteQuotaRefreshResult {
        RemoteQuotaRefreshResult out;
        out.userinfo = entry.userinfo;
        out.http_auth_rejected = (resp.status_code == 401 || resp.status_code == 403 || resp.status_code == 410);
        if (body_explicitly_mentions_expired(resp.body)) {
            out.health = domain::ProfileHealthStatus{
                domain::ProfileHealthKind::Expired,
                "订阅已到期",
                "Subscription Expired",
                now_unix,
            };
        } else {
            out.health = domain::ProfileHealthStatus{
                domain::ProfileHealthKind::UrlInvalid,
                "地址失效",
                "Invalid URL",
                now_unix,
            };
        }
        return out;
    };

    // 1. Lightweight HEAD probe (< 300 bytes)
    auto head = send_dual_path("HEAD", url, local_proxy_port, timeout_ms, 8192);
    if (head) {
        if (head->status_code == 404) {
            return classify_http_rejection(*head);
        }
        // Note: HTTP HEAD responses carry no body; for 401/403/410, fall through to GET so we can
        // inspect the error body to distinguish "expired/到期" (Expired) vs invalid token (UrlInvalid).
        if (head->status_code >= 200 && head->status_code < 300) {
            if (auto hdr = head->get_header("subscription-userinfo")) {
                if (auto parsed = domain::parse_subscription_userinfo(*hdr)) {
                    RemoteQuotaRefreshResult res;
                    res.userinfo = *parsed;
                    res.health = evaluate_profile_health(res.userinfo, {}, now_unix);
                    return res;
                }
            }
        }
    }

    // 2. Fallback GET probe (for 405 Method Not Allowed or panels that omit Subscription-Userinfo on HEAD)
    auto get = send_dual_path("GET", url, local_proxy_port, timeout_ms, kMaxQuotaGetBytes);
    if (!get) {
        // Distinguish host offline (Wi-Fi disconnected) vs unreachable/dead subscription URL while host online
        RemoteQuotaRefreshResult res;
        res.userinfo = entry.userinfo;
        const bool is_local_test = is_loopback_url_local(url);
        if (!is_local_test && !probe_host_online_direct(1200)) {
            res.host_offline = true;
            res.health = entry.health; // Preserve cached health when laptop is offline
            return res;
        }
        res.health = domain::ProfileHealthStatus{
            domain::ProfileHealthKind::UrlInvalid,
            "地址无法访问",
            "URL Unreachable",
            now_unix,
        };
        return res;
    }

    if (get->status_code == 401 || get->status_code == 403 ||
        get->status_code == 404 || get->status_code == 410) {
        return classify_http_rejection(*get);
    }

    if (get->status_code < 200 || get->status_code >= 300) {
        RemoteQuotaRefreshResult res;
        res.userinfo = entry.userinfo;
        res.health = domain::ProfileHealthStatus{
            domain::ProfileHealthKind::UrlInvalid,
            std::format("地址异常 ({})", get->status_code),
            std::format("HTTP {}", get->status_code),
            now_unix,
        };
        return res;
    }

    // Check for parked domain / login HTML page / non-YAML garbage
    std::string effective_yaml = get->body;
    if (looks_like_html_page(effective_yaml)) {
        RemoteQuotaRefreshResult res;
        res.userinfo = entry.userinfo;
        res.health = domain::ProfileHealthStatus{
            domain::ProfileHealthKind::UrlInvalid,
            "地址失效",
            "Invalid URL",
            now_unix,
        };
        return res;
    }

    if (auto converted = try_convert_uri_subscription_to_yaml(effective_yaml)) {
        effective_yaml = std::move(*converted);
    } else if (!validate_clash_yaml(effective_yaml)) {
        RemoteQuotaRefreshResult res;
        res.userinfo = entry.userinfo;
        res.health = domain::ProfileHealthStatus{
            domain::ProfileHealthKind::UrlInvalid,
            "地址失效",
            "Invalid URL",
            now_unix,
        };
        return res;
    }

    RemoteQuotaRefreshResult res;
    if (auto hdr = get->get_header("subscription-userinfo")) {
        res.userinfo = domain::parse_subscription_userinfo(*hdr);
    }
    if (!res.userinfo) {
        res.userinfo = entry.userinfo;
    }
    res.health = evaluate_profile_health(res.userinfo, effective_yaml, now_unix);
    return res;
}

std::chrono::minutes recommended_quota_poll_interval(
    std::span<const domain::ProfileEntry> profiles,
    int64_t now_unix) noexcept {
    for (const auto& p : profiles) {
        if (!p.url || p.fusion_role == domain::SubFusionRole::Excluded) continue;
        if (p.health.kind == domain::ProfileHealthKind::Warning) {
            return std::chrono::minutes(15);
        }
        if (p.userinfo) {
            if (p.userinfo->total > 0) {
                const uint64_t used = p.userinfo->used_bytes();
                const uint64_t rem = (used < p.userinfo->total) ? (p.userinfo->total - used) : 0;
                if (rem < kFiveGiB || p.userinfo->used_fraction() >= 0.85f) {
                    return std::chrono::minutes(15);
                }
            }
            if (p.userinfo->expire_unix && *p.userinfo->expire_unix > now_unix &&
                (*p.userinfo->expire_unix - now_unix) < kThreeDaysSecs) {
                return std::chrono::minutes(15);
            }
        }
    }
    return std::chrono::minutes(60);
}

std::optional<std::string> select_healthy_backup_profile_id(
    std::span<const domain::ProfileEntry> profiles,
    std::string_view current_active_id) noexcept {
    auto is_usable = [&](const domain::ProfileEntry& p) noexcept {
        return !p.id.empty() &&
               p.id != current_active_id &&
               p.fusion_role != domain::SubFusionRole::Excluded &&
               !p.health.is_quota_or_time_dead() &&
               !p.health.is_url_dead();
    };

    // Pass 1: Healthy Backup
    for (const auto& p : profiles) {
        if (is_usable(p) && p.fusion_role == domain::SubFusionRole::Backup &&
            p.health.kind == domain::ProfileHealthKind::Healthy) {
            return p.id;
        }
    }
    // Pass 2: Warning Backup
    for (const auto& p : profiles) {
        if (is_usable(p) && p.fusion_role == domain::SubFusionRole::Backup) {
            return p.id;
        }
    }
    // Pass 3: Healthy Primary (other non-Excluded)
    for (const auto& p : profiles) {
        if (is_usable(p) && p.health.kind == domain::ProfileHealthKind::Healthy) {
            return p.id;
        }
    }
    // Pass 4: Warning Primary (other non-Excluded)
    for (const auto& p : profiles) {
        if (is_usable(p)) {
            return p.id;
        }
    }
    return std::nullopt;
}

} // namespace cclash::engine
