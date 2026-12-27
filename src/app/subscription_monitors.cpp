#include "subscription_monitors.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/engine/quota_monitor.hpp"

namespace cclash::app {

namespace {

int64_t current_unix_secs() noexcept {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace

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
        bool do_proxy_guard = false;

        {
            std::unique_lock lk(mu_);
            if (stop_requested_) break;

            auto next_wake = std::chrono::steady_clock::now() + std::chrono::seconds(30);
            if (startup_pending_ || resume_pending_) {
                next_wake = std::chrono::steady_clock::now() + std::chrono::milliseconds(800);
            }
            if (startup_update_check_at_ && *startup_update_check_at_ < next_wake) {
                next_wake = *startup_update_check_at_;
            }
            if (failure_probe_at_ && *failure_probe_at_ < next_wake) {
                next_wake = *failure_probe_at_;
            }
            if (webdav_push_at_ && *webdav_push_at_ < next_wake) {
                next_wake = *webdav_push_at_;
            }

            cv_.wait_until(lk, next_wake, [&]() {
                return stop_requested_ || startup_pending_ || resume_pending_ ||
                       (startup_update_check_at_ && std::chrono::steady_clock::now() >= *startup_update_check_at_) ||
                       (failure_probe_at_ && std::chrono::steady_clock::now() >= *failure_probe_at_) ||
                       (webdav_push_at_ && std::chrono::steady_clock::now() >= *webdav_push_at_);
            });
            if (stop_requested_) break;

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

        if (do_startup || do_resume) {
            run_quota_health_sweep(false);
            run_webdav_remote_check();
            if (do_resume) {
                run_system_proxy_guard();
            }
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
        if (do_proxy_guard) {
            run_system_proxy_guard();
        }
        if (do_periodic_refresh) {
            run_scheduled_subscription_refresh();
            run_scheduled_webdav_sync();
            run_scheduled_geodata_update();
            run_scheduled_app_update_check();
        }
        if (do_webdav_push) {
            run_webdav_debounced_push();
        }
    }
}

void SubscriptionMonitors::run_quota_health_sweep(bool active_only) {
    if (!hooks_.get_snapshot) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    if (snap.isolated || snap.profiles.empty()) return;

    {
        std::lock_guard lk(mu_);
        last_quota_sweep_ = std::chrono::steady_clock::now();
    }

    const std::optional<uint16_t> proxy_port =
        (snap.core_running && snap.settings.mixed_port > 0)
            ? std::optional<uint16_t>(snap.settings.mixed_port)
            : std::nullopt;
    const std::string active_id = snap.settings.active_profile_id.value_or("");

    std::vector<domain::ProfileEntry> updated_profiles = snap.profiles;
    bool active_became_unusable = false;
    domain::ProfileHealthStatus active_health{};
    std::string active_name;

    for (auto& p : updated_profiles) {
        {
            std::lock_guard lk(mu_);
            if (stop_requested_) return;
        }
        if (!p.url || domain::trim_sv(*p.url).empty()) continue;
        if (active_only && p.id != active_id) continue;

        auto res = engine::refresh_profile_quota_authoritative(p, proxy_port);
        if (!res || res->host_offline) continue;

        p.health = res->health;
        if (res->userinfo) p.userinfo = res->userinfo;
        std::optional<std::string> remote_err;
        if (res->health.kind == domain::ProfileHealthKind::UrlInvalid) {
            remote_err = res->health.headline_en.empty() ? "Subscription URL invalid" : res->health.headline_en;
        }
        p.remote_error = remote_err;

        if (hooks_.on_profile_health_updated) {
            hooks_.on_profile_health_updated(p.id, res->userinfo, res->health, remote_err);
        }

        if (p.id == active_id && (p.health.is_unusable() || p.health.is_url_dead())) {
            active_became_unusable = true;
            active_health = p.health;
            active_name = p.name;
        }
    }

    if (!active_became_unusable) return;

    const bool zh = i18n::is_zh();
    const std::string headline =
        zh ? (active_health.headline_zh.empty() ? "当前订阅不可用" : active_health.headline_zh)
           : (active_health.headline_en.empty() ? "Active subscription unavailable" : active_health.headline_en);

    // Default-OFF automatic backup failover!
    if (snap.settings.auto_failover_backup && active_health.is_unusable()) {
        auto candidate = engine::select_healthy_backup_profile_id(updated_profiles, active_id);
        if (candidate) {
            bool already_tried = false;
            {
                std::lock_guard lk(mu_);
                already_tried = attempted_failover_ids_.contains(*candidate);
                if (!already_tried) {
                    attempted_failover_ids_.insert(active_id);
                    attempted_failover_ids_.insert(*candidate);
                }
            }
            if (!already_tried && hooks_.on_trigger_auto_failover) {
                hooks_.on_trigger_auto_failover(
                    *candidate,
                    zh ? "自动切换备用订阅" : "Automatic Backup Failover",
                    std::format("{} ({})", active_name, headline));
                return;
            }
        }
    }

    // When auto_failover_backup == false (default) or no healthy backup: alert once via tray + Overview banner
    bool should_alert = false;
    {
        std::lock_guard lk(mu_);
        const std::string key = std::format("{}:{}", active_id, static_cast<int>(active_health.kind));
        should_alert = alerted_dead_ids_.insert(key).second;
    }
    if (should_alert && hooks_.on_notify_tray_alert) {
        hooks_.on_notify_tray_alert(
            std::format("{} · {}", headline, active_name),
            zh ? "请打开 cclash 概览页手动切换备用订阅或更换订阅地址"
               : "Open cclash Overview to switch to a backup or update the subscription URL",
            true);
    }
}

void SubscriptionMonitors::run_scheduled_subscription_refresh() {
    if (!hooks_.get_snapshot || !hooks_.on_scheduled_refresh_profile) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    // Strictly default-OFF: only refresh when user explicitly enabled auto_update_subscriptions!
    if (snap.isolated || !snap.settings.auto_update_subscriptions) return;

    const int64_t now = current_unix_secs();
    const uint32_t hours = std::clamp(snap.settings.subscription_update_interval_hours, 1u, 720u);
    const int64_t interval_secs = static_cast<int64_t>(hours) * 3600LL;

    for (const auto& p : snap.profiles) {
        {
            std::lock_guard lk(mu_);
            if (stop_requested_) return;
        }
        if (!p.url || domain::trim_sv(*p.url).empty()) continue;
        if (p.fusion_role == domain::SubscriptionFusionRole::Excluded) continue;
        if (p.updated_at_unix > 0 && (now - p.updated_at_unix) < interval_secs) continue;

        hooks_.on_scheduled_refresh_profile(p.id);
    }
}

void SubscriptionMonitors::run_webdav_remote_check() {
    if (!hooks_.get_snapshot || !hooks_.on_webdav_auto_pulled) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    if (snap.isolated || !snap.settings.webdav.enabled || !snap.settings.webdav.auto_sync) return;
    if (domain::trim_sv(snap.settings.webdav.url).empty()) return;

    const std::optional<uint16_t> proxy_port =
        (snap.core_running && snap.settings.mixed_port > 0)
            ? std::optional<uint16_t>(snap.settings.mixed_port)
            : std::nullopt;

    auto peek = engine::webdav_peek_remote_meta(snap.settings.webdav, proxy_port);
    if (!peek || !peek->has_value()) return;

    const auto& remote = **peek;
    const bool remote_newer =
        remote.updated_at_unix > snap.settings.webdav.last_synced_unix &&
        !domain::iequals(remote.bundle_sha256, snap.settings.webdav.last_synced_sha256);
    if (!remote_newer) return;

    auto pulled = engine::webdav_pull(snap.data_dir, snap.settings, snap.core_exe, proxy_port);
    if (pulled) {
        hooks_.on_webdav_auto_pulled(std::move(*pulled));
    }
}

void SubscriptionMonitors::run_webdav_debounced_push() {
    if (!hooks_.get_snapshot || !hooks_.on_webdav_auto_pushed) return;
    MonitorSnapshot snap = hooks_.get_snapshot();
    if (snap.isolated || !snap.settings.webdav.enabled || !snap.settings.webdav.auto_sync) return;
    if (domain::trim_sv(snap.settings.webdav.url).empty()) return;

    const std::optional<uint16_t> proxy_port =
        (snap.core_running && snap.settings.mixed_port > 0)
            ? std::optional<uint16_t>(snap.settings.mixed_port)
            : std::nullopt;

    auto pushed = engine::webdav_push(snap.data_dir, snap.settings, proxy_port);
    if (pushed) {
        hooks_.on_webdav_auto_pushed(std::move(*pushed));
    }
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

    const std::optional<uint16_t> proxy_port =
        (snap.core_running && snap.settings.mixed_port > 0)
            ? std::optional<uint16_t>(snap.settings.mixed_port)
            : std::nullopt;

    if (auto peek = engine::webdav_peek_remote_meta(snap.settings.webdav, proxy_port); peek && peek->has_value()) {
        const auto& remote = **peek;
        const bool remote_newer =
            remote.updated_at_unix > snap.settings.webdav.last_synced_unix &&
            !domain::iequals(remote.bundle_sha256, snap.settings.webdav.last_synced_sha256);
        if (remote_newer && hooks_.on_webdav_auto_pulled) {
            if (auto pulled = engine::webdav_pull(snap.data_dir, snap.settings, snap.core_exe, proxy_port)) {
                hooks_.on_webdav_auto_pulled(std::move(*pulled));
            }
            return;
        }
    }

    if (hooks_.on_webdav_auto_pushed) {
        if (auto pushed = engine::webdav_push(snap.data_dir, snap.settings, proxy_port)) {
            hooks_.on_webdav_auto_pushed(std::move(*pushed));
        }
    }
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
    if (hooks_.is_system_proxy_drifted(snap.settings.mixed_port)) {
        hooks_.on_reassert_system_proxy();
    }
}

} // namespace cclash::app
