#pragma once

#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <functional>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include <ankerl/unordered_dense.h>

#include "cclash/domain/types.hpp"
#include "cclash/engine/profile_manager.hpp"

namespace cclash::app {

enum class WebDavOperation { Push, Pull, Check, Scheduled };

struct MonitorSnapshot {
    std::filesystem::path data_dir;
    std::optional<std::filesystem::path> core_exe;
    domain::AppSettings settings;
    std::vector<domain::ProfileEntry> profiles;
    bool core_running = false;
    bool isolated = false;
    bool system_proxy_active = false;
    std::uint16_t active_port = 0;
};

struct ProfileActivation {
    std::string id;
    std::string alert_title;
    std::string alert_message;
};

struct MonitorHostHooks {
    std::function<MonitorSnapshot()> get_snapshot;
    std::function<void(std::string, std::vector<engine::ProfileHealthUpdate>)> on_health_sweep;
    std::function<void(std::string title, std::string message, bool is_error)>
        on_notify_tray_alert;
    std::function<void(std::vector<std::string> ids)> on_scheduled_refresh;
    std::function<void(WebDavOperation)> on_webdav;
    std::function<void()> on_scheduled_geodata_update;
    std::function<void()> on_scheduled_app_update_check;
    std::function<bool(uint16_t mixed_port)> is_system_proxy_drifted;
    std::function<void()> on_reassert_system_proxy;
};

class SubscriptionMonitors {
public:
    SubscriptionMonitors() = default;
    ~SubscriptionMonitors();

    SubscriptionMonitors(const SubscriptionMonitors&) = delete;
    SubscriptionMonitors& operator=(const SubscriptionMonitors&) = delete;

    void start(MonitorHostHooks hooks);
    void stop();

    void notify_system_resume();
    void notify_proxy_failure();
    void notify_scheduled_jobs(bool refresh, bool sync);
    void notify_config_mutated();
    void reset_failover_history();
    std::optional<std::string> select_backup(const MonitorSnapshot& snap, const engine::ProfileHealthUpdate& active);
    void report_health(const engine::ProfileHealthUpdate& active, const std::optional<std::string>& backup);

private:
    void worker_loop();
    void run_quota_health_sweep(bool active_only);
    void run_scheduled_subscription_refresh();
    void run_scheduled_webdav_sync();
    void run_scheduled_geodata_update();
    void run_scheduled_app_update_check();
    void run_system_proxy_guard();

    MonitorHostHooks hooks_;
    std::mutex mu_;
    std::condition_variable cv_;
    bool running_ = false;
    bool stop_requested_ = false;

    bool startup_pending_ = false;
    bool resume_pending_ = false;
    bool scheduled_refresh_pending_ = false;
    bool scheduled_sync_pending_ = false;
    std::optional<std::chrono::steady_clock::time_point> startup_update_check_at_;
    std::optional<std::chrono::steady_clock::time_point> failure_probe_at_;
    std::optional<std::chrono::steady_clock::time_point> webdav_push_at_;
    std::chrono::steady_clock::time_point last_quota_sweep_{};
    std::chrono::steady_clock::time_point last_failure_probe_{};
    std::chrono::steady_clock::time_point last_sub_refresh_check_{};
    std::chrono::steady_clock::time_point last_scheduled_webdav_attempt_{};
    std::chrono::steady_clock::time_point last_geodata_update_{};
    std::chrono::steady_clock::time_point last_app_update_check_{};
    std::chrono::steady_clock::time_point last_proxy_guard_check_{};

    ankerl::unordered_dense::set<std::string> attempted_failover_ids_;
    ankerl::unordered_dense::set<std::string> alerted_dead_ids_;

    std::jthread worker_;
};

} // namespace cclash::app
