#include "subscription_monitors.hpp"
#include "app_time.hpp"

#include <algorithm>
#include <format>
#include <utility>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/quota_monitor.hpp"

namespace cclash::app {

SubscriptionMonitors::~SubscriptionMonitors() {
    stop();
}

void SubscriptionMonitors::start(MonitorHostHooks hooks) {
    stop();
    {
        std::lock_guard lk(mu_);
        hooks_ = std::move(hooks);
        running_ = true;
        stop_requested_ = false;
        startup_pending_ = true;
        resume_pending_ = false;
        scheduled_refresh_pending_ = false;
        scheduled_sync_pending_ = false;
        failure_probe_at_.reset();
        webdav_push_at_.reset();
        const auto now = std::chrono::steady_clock::now();
        startup_update_check_at_ = now + std::chrono::seconds(15);
        last_quota_sweep_ = now;
        last_sub_refresh_check_ = now;
        last_scheduled_webdav_attempt_ = std::chrono::steady_clock::time_point{};
        last_geodata_update_ = now;
        last_app_update_check_ = std::chrono::steady_clock::time_point{};
        last_proxy_guard_check_ = now;
    }
    worker_ = std::jthread([this]() { worker_loop(); });
}

void SubscriptionMonitors::stop() {
    {
        std::lock_guard lk(mu_);
        if (!running_) return;
        stop_requested_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable()) {
        worker_.join();
    }
    std::lock_guard lk(mu_);
    running_ = false;
    stop_requested_ = false;
}

void SubscriptionMonitors::notify_system_resume() {
    {
        std::lock_guard lk(mu_);
        if (!running_) return;
        resume_pending_ = true;
    }
    cv_.notify_all();
}

void SubscriptionMonitors::notify_scheduled_jobs(bool refresh, bool sync) {
    {
        std::lock_guard lk(mu_);
        if (!running_) return;
        scheduled_refresh_pending_ |= refresh;
        scheduled_sync_pending_ |= sync;
    }
    cv_.notify_one();
}

void SubscriptionMonitors::notify_proxy_failure() {
    {
        std::lock_guard lk(mu_);
        if (!running_) return;
        const auto now = std::chrono::steady_clock::now();
        if (last_failure_probe_ != std::chrono::steady_clock::time_point{} &&
            now - last_failure_probe_ < std::chrono::seconds(60)) {
            return;
        }
        if (!failure_probe_at_) {
            failure_probe_at_ = now + std::chrono::seconds(3);
        }
    }
    cv_.notify_all();
}

void SubscriptionMonitors::notify_config_mutated() {
    {
        std::lock_guard lk(mu_);
        if (!running_) return;
        webdav_push_at_ = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    }
    cv_.notify_all();
}

void SubscriptionMonitors::reset_failover_history() {
    std::lock_guard lk(mu_);
    attempted_failover_ids_.clear();
    alerted_dead_ids_.clear();
}

void SubscriptionMonitors::worker_loop() {
    while (true) {
        bool do_startup = false;
        bool do_resume = false;
        bool do_startup_update_check = false;
        bool do_failure_probe = false;
        bool do_webdav_push = false;
        bool do_periodic_quota = false;
        bool do_periodic_refresh = false;
        bool do_scheduled_refresh = false;
        bool do_scheduled_sync = false;
        bool do_proxy_guard = false;

        {
            std::unique_lock lk(mu_);
            if (stop_requested_) break;

            auto next_wake = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            if (startup_update_check_at_ && *startup_update_check_at_ < next_wake) {
                next_wake = *startup_update_check_at_;
            }
            if (failure_probe_at_ && *failure_probe_at_ < next_wake) {
                next_wake = *failure_probe_at_;
            }
            if (webdav_push_at_ && *webdav_push_at_ < next_wake) {
                next_wake = *webdav_push_at_;
            }

            // A new deadline can be earlier than next_wake. Recompute it on every notification.
            if (!startup_pending_ && !resume_pending_ && !scheduled_refresh_pending_ && !scheduled_sync_pending_) {
                cv_.wait_until(lk, next_wake);
            }
            if (stop_requested_) break;
            do_scheduled_refresh = scheduled_refresh_pending_;
            scheduled_refresh_pending_ = false;
            do_scheduled_sync = scheduled_sync_pending_;
            scheduled_sync_pending_ = false;

            const auto now = std::chrono::steady_clock::now();
            if (startup_pending_) {
                startup_pending_ = false;
                do_startup = true;
            }
            if (resume_pending_) {
                resume_pending_ = false;
                do_resume = true;
            }
            if (startup_update_check_at_ && now >= *startup_update_check_at_) {
                startup_update_check_at_.reset();
                do_startup_update_check = true;
            }
            if (failure_probe_at_ && now >= *failure_probe_at_) {
                failure_probe_at_.reset();
                last_failure_probe_ = now;
                do_failure_probe = true;
            }
            if (webdav_push_at_ && now >= *webdav_push_at_) {
                webdav_push_at_.reset();
                do_webdav_push = true;
            }

            if (now - last_quota_sweep_ >= std::chrono::minutes(15)) {
                do_periodic_quota = true;
            }
            if (now - last_sub_refresh_check_ >= std::chrono::minutes(5)) {
                last_sub_refresh_check_ = now;
                do_periodic_refresh = true;
            }
            if (now - last_proxy_guard_check_ >= std::chrono::seconds(25)) {
                last_proxy_guard_check_ = now;
                do_proxy_guard = true;
            }
        }

        if (do_proxy_guard || do_resume) run_system_proxy_guard();
        if (do_startup || do_resume) {
            run_quota_health_sweep(false);
            if (hooks_.on_webdav) hooks_.on_webdav(WebDavOperation::Check);
        } else if (do_failure_probe) {
            run_quota_health_sweep(true);
        } else if (do_periodic_quota) {
            MonitorSnapshot snap = hooks_.get_snapshot ? hooks_.get_snapshot() : MonitorSnapshot{};
            if (!snap.isolated) {
                const auto cadence = engine::recommended_quota_poll_interval(snap.profiles, current_unix_secs());
                bool due = false;
                {
                    std::lock_guard lk(mu_);
                    due = (std::chrono::steady_clock::now() - last_quota_sweep_ >= cadence);
                }
                if (due) {
                    run_quota_health_sweep(false);
                }
            }
        }

        if (do_startup_update_check) {
            run_scheduled_app_update_check();
        }
        if (do_scheduled_refresh || do_periodic_refresh) run_scheduled_subscription_refresh();
        if (do_periodic_refresh) {
            run_scheduled_geodata_update();
            run_scheduled_app_update_check();
        }
        if (do_periodic_refresh || do_scheduled_sync) run_scheduled_webdav_sync();
        if (do_webdav_push && hooks_.on_webdav) hooks_.on_webdav(WebDavOperation::Push);
    }
}

void SubscriptionMonitors::run_quota_health_sweep(bool active_only) {
    if (!hooks_.get_snapshot) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    if (snap.isolated || snap.profiles.empty()) return;

    if (!active_only) {
        std::lock_guard lk(mu_);
        last_quota_sweep_ = std::chrono::steady_clock::now();
    }

    const std::optional<uint16_t> proxy_port =
        (snap.core_running && snap.active_port > 0)
            ? std::optional<uint16_t>(snap.active_port)
            : std::nullopt;
    const std::string active_id = snap.settings.active_profile_id.value_or("");

    std::vector<engine::ProfileHealthUpdate> updates;
    for (std::size_t i = 0; i < snap.profiles.size(); ++i) {
        const auto& p = snap.profiles[i];
        {
            std::lock_guard lk(mu_);
            if (stop_requested_) return;
        }
        if (!p.url || domain::trim_sv(*p.url).empty()) continue;
        if (active_only && p.id != active_id) continue;

        auto res = engine::refresh_profile_quota_authoritative(p, proxy_port);
        if (!res || res->host_offline) continue;

        std::optional<std::string> remote_err;
        if (res->health.kind == domain::ProfileHealthKind::UrlInvalid) {
            remote_err = res->health.headline_en.empty() ? "Subscription URL invalid" : res->health.headline_en;
        }
        updates.push_back({i, std::move(snap.profiles[i]), std::move(res->userinfo), std::move(res->health), std::move(remote_err)});
    }
    if (!updates.empty() && hooks_.on_health_sweep) hooks_.on_health_sweep(active_id, std::move(updates));
}

std::optional<std::string> SubscriptionMonitors::select_backup(
    const MonitorSnapshot& snap, const engine::ProfileHealthUpdate& active) {
    if (!snap.core_running || !snap.settings.auto_failover_backup || !active.health.is_unusable()) return std::nullopt;
    auto candidate = engine::select_healthy_backup_profile_id(snap.profiles, active.source.id);
    std::lock_guard lk(mu_);
    if (candidate && attempted_failover_ids_.contains(*candidate)) return std::nullopt;
    return candidate;
}

void SubscriptionMonitors::report_health(
    const engine::ProfileHealthUpdate& active, const std::optional<std::string>& backup) {
    const auto& active_health = active.health;
    if (!active_health.is_unusable() && !active_health.is_url_dead()) return;
    const auto& active_id = active.source.id;
    const auto& active_name = active.source.name;
    const bool zh = i18n::is_zh();
    const std::string headline =
        zh ? (active_health.headline_zh.empty() ? "当前订阅不可用" : active_health.headline_zh)
           : (active_health.headline_en.empty() ? "Active subscription unavailable" : active_health.headline_en);

    {
        std::lock_guard lk(mu_);
        if (backup) {
            attempted_failover_ids_.insert(active_id);
            attempted_failover_ids_.insert(*backup);
        } else {
            const auto key = std::format("{}:{}", active_id, static_cast<int>(active_health.kind));
            if (!alerted_dead_ids_.insert(key).second) return;
        }
    }
    if (backup) {
        hooks_.on_notify_tray_alert(zh ? "自动切换备用订阅" : "Automatic Backup Failover",
            std::format("{} ({})", active_name, headline), false);
    } else {
        hooks_.on_notify_tray_alert(std::format("{} · {}", headline, active_name),
            zh ? "请在概览页切换订阅或更新订阅地址"
               : "Switch subscriptions or update the subscription URL in Overview.", true);
    }
}

void SubscriptionMonitors::run_scheduled_subscription_refresh() {
    if (!hooks_.get_snapshot || !hooks_.on_scheduled_refresh) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    // Strictly default-OFF: only refresh when user explicitly enabled auto_update_subscriptions!
    if (snap.isolated || !snap.settings.auto_update_subscriptions) return;

    const int64_t now = current_unix_secs();
    const uint32_t hours = std::clamp(snap.settings.subscription_update_interval_hours, 1u, 720u);
    const int64_t interval_secs = static_cast<int64_t>(hours) * 3600LL;

    std::vector<std::string> ids;
    for (const auto& p : snap.profiles) {
        if (!p.url || domain::trim_sv(*p.url).empty()) continue;
        if (p.fusion_role == domain::SubscriptionFusionRole::Excluded) continue;
        if (p.updated_at_unix > 0 && (now - p.updated_at_unix) < interval_secs) continue;

        ids.push_back(p.id);
    }
    if (!ids.empty()) hooks_.on_scheduled_refresh(std::move(ids));
}

void SubscriptionMonitors::run_scheduled_webdav_sync() {
    if (!hooks_.get_snapshot) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    if (snap.isolated || !snap.settings.webdav.enabled || !snap.settings.webdav.scheduled_sync) return;
    if (domain::trim_sv(snap.settings.webdav.url).empty()) return;

    const auto now_steady = std::chrono::steady_clock::now();
    {
        std::lock_guard lk(mu_);
        if (last_scheduled_webdav_attempt_ != std::chrono::steady_clock::time_point{} &&
            now_steady - last_scheduled_webdav_attempt_ < std::chrono::minutes(15)) {
            return;
        }
    }

    const int64_t now_unix = current_unix_secs();
    const uint32_t hours = std::clamp(snap.settings.webdav.sync_interval_hours, 1u, 720u);
    const int64_t interval_secs = static_cast<int64_t>(hours) * 3600LL;
    if (snap.settings.webdav.last_synced_unix > 0 &&
        (now_unix - snap.settings.webdav.last_synced_unix) < interval_secs) {
        return;
    }

    {
        std::lock_guard lk(mu_);
        last_scheduled_webdav_attempt_ = now_steady;
    }
    if (hooks_.on_webdav) hooks_.on_webdav(WebDavOperation::Scheduled);
}

void SubscriptionMonitors::run_scheduled_geodata_update() {
    if (!hooks_.get_snapshot || !hooks_.on_scheduled_geodata_update) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    if (snap.isolated || !snap.settings.auto_update_geodata || !snap.core_running) return;

    const uint32_t hours = std::clamp(snap.settings.geodata_update_interval_hours, 1u, 720u);
    const auto now = std::chrono::steady_clock::now();
    bool due = false;
    {
        std::lock_guard lk(mu_);
        if (now - last_geodata_update_ >= std::chrono::hours(hours)) {
            last_geodata_update_ = now;
            due = true;
        }
    }
    if (due) {
        hooks_.on_scheduled_geodata_update();
    }
}

void SubscriptionMonitors::run_scheduled_app_update_check() {
    if (!hooks_.get_snapshot || !hooks_.on_scheduled_app_update_check) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    if (snap.isolated || !snap.settings.auto_check_app_update) return;

    const auto now_steady = std::chrono::steady_clock::now();
    {
        std::lock_guard lk(mu_);
        if (last_app_update_check_ != std::chrono::steady_clock::time_point{} &&
            now_steady - last_app_update_check_ < std::chrono::minutes(15)) {
            return;
        }
    }

    const int64_t now_unix = current_unix_secs();
    const uint32_t hours = std::clamp(snap.settings.app_update_interval_hours, 1u, 720u);
    const int64_t interval_secs = static_cast<int64_t>(hours) * 3600LL;
    if (snap.settings.last_update_check_unix > 0 &&
        (now_unix - snap.settings.last_update_check_unix) < interval_secs) {
        return;
    }

    {
        std::lock_guard lk(mu_);
        last_app_update_check_ = now_steady;
    }
    hooks_.on_scheduled_app_update_check();
}

void SubscriptionMonitors::run_system_proxy_guard() {
    if (!hooks_.get_snapshot || !hooks_.on_reassert_system_proxy || !hooks_.is_system_proxy_drifted) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    if (snap.isolated || !snap.core_running || !snap.system_proxy_active ||
        !snap.settings.system_proxy_enabled || !snap.settings.system_proxy_guard) {
        return;
    }
    if (hooks_.is_system_proxy_drifted(snap.active_port)) {
        hooks_.on_reassert_system_proxy();
    }
}

} // namespace cclash::app
