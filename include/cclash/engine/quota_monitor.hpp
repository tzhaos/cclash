#pragma once

#include <chrono>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string>
#include <string_view>

#include "cclash/domain/types.hpp"

namespace cclash::engine {

// Pure authoritative evaluator (zero single-PC local traffic guessing).
// Evaluates official Subscription-Userinfo headers + fallback fake info-node hints.
[[nodiscard]] domain::ProfileHealthStatus evaluate_profile_health(
    const std::optional<domain::SubscriptionUserInfo>& info,
    std::string_view yaml_body_if_any,
    int64_t now_unix);

// Fallback expiry date extractor from YAML info-node names (e.g. "套餐到期：2027-01-20", "Expire: 2027/01/20").
// Returns local end-of-day (23:59:59) Unix timestamp, ignoring lines explicitly marking permanent plans.
[[nodiscard]] std::optional<int64_t> extract_expiry_unix_from_yaml_nodes(std::string_view yaml_body);

struct RemoteQuotaRefreshResult {
    std::optional<domain::SubscriptionUserInfo> userinfo;
    domain::ProfileHealthStatus health;
    bool http_auth_rejected = false;
    bool host_offline = false;
};

// Lightweight authoritative remote quota & URL liveness check (never restarts Mihomo):
// - Dual-path transport (BypassProxy + optional NamedProxy) handles both mainland-blocked and proxy-blocked panels.
// - Distinguishes Exhausted / Expired (quota/time dead) vs UrlInvalid (401/403/404/410, HTML page, or DNS/TLS fail while host online)
//   vs host_offline (preserves cached health when PC Wi-Fi is disconnected).
[[nodiscard]] std::expected<RemoteQuotaRefreshResult, std::string> refresh_profile_quota_authoritative(
    const domain::ProfileEntry& entry,
    std::optional<uint16_t> local_proxy_port,
    uint32_t timeout_ms = 3500);

// Adaptive polling cadence: 15 min when any non-excluded remote profile has <15% or <5 GiB left or <72h to expiry; else 60 min.
[[nodiscard]] std::chrono::minutes recommended_quota_poll_interval(
    std::span<const domain::ProfileEntry> profiles,
    int64_t now_unix) noexcept;

// Selects the best healthy failover profile != current_active_id.
// Prefers healthy Backup profiles first (Healthy > Warning), then healthy non-Excluded profiles.
// Never selects Exhausted, Expired, UrlInvalid, or Excluded profiles.
[[nodiscard]] std::optional<std::string> select_healthy_backup_profile_id(
    std::span<const domain::ProfileEntry> profiles,
    std::string_view current_active_id) noexcept;

} // namespace cclash::engine
