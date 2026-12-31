#include "session_impl.hpp"
#include "app_time.hpp"

#include <algorithm>
#include <format>

#include "cclash/domain/i18n.hpp"
#include "cclash/domain/terms.hpp"
#include "cclash/domain/text.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/infra/net.hpp"
#include "cclash/infra/os.hpp"
#include "state_projector.hpp"

namespace cclash::app {

using namespace cclash::domain;
using namespace cclash::engine;
using namespace cclash::i18n;
using namespace cclash::infra;
using namespace cclash::ui;

void SessionController::Impl::stop_ws_streams() {
    if (ws_cancel) {
        ws_cancel->store(true, std::memory_order_release);
    }
    ws_traffic = std::jthread{};
    ws_connections = std::jthread{};
    ws_logs = std::jthread{};
    ws_cancel.reset();
}

void SessionController::Impl::check_core_after_stream_loss(std::shared_ptr<std::atomic<bool>> cancel) {
    if (host->target_platform() != TargetPlatform::Windows) return;
    core_tasks.post([this, alive_tok = alive, cancel = std::move(cancel)] {
        if (!alive_tok->load() || cancel->load()) return;
        auto runtime_lock = RuntimeLock::acquire();
        if (!runtime_lock || !runtime.exited()) return;
        runtime.detach();
        report_core_failure(std::string(tr("内核意外退出", "The core stopped unexpectedly")));
    });
}

void SessionController::Impl::start_ws_streams(const KernelRunningInfo& info) {
    stop_ws_streams();
    LogLevel log_level = LogLevel::Info;
    {
        std::lock_guard lk(mu);
        log_level = settings.core_log_level;
    }
    auto cancel = std::make_shared<std::atomic<bool>>(false);
    ws_cancel = cancel;

    ws_traffic = std::jthread([this, alive_tok = alive, cancel, addr = info.controller_addr, secret = info.secret]() {
        WsStreamConfig cfg{addr, "/traffic", secret};
        auto last_ui = std::chrono::steady_clock::now() - std::chrono::seconds(2);
        while (!cancel->load(std::memory_order_acquire) && alive_tok->load(std::memory_order_acquire)) {
            (void)stream_ws_text_frames(cfg, *cancel, [&](std::string_view frame) {
                if (cancel->load(std::memory_order_acquire)) return;
                auto tick = json::parse_traffic_json(frame);
                if (!tick) return;
                const auto now = std::chrono::steady_clock::now();
                {
                    std::lock_guard lk(mu);
                    last_down_bps = tick->download_bps;
                    last_up_bps = tick->upload_bps;
                    vm.download_speed = format_speed(tick->download_bps);
                    vm.upload_speed = format_speed(tick->upload_bps);
                    traffic_ring.push(UiTrafficPoint{
                        static_cast<double>(tick->download_bps),
                        static_cast<double>(tick->upload_bps),
                    });
                    double peak = 1024.0;
                    for (std::size_t i = 0; i < traffic_ring.size(); ++i) {
                        const auto& pt = traffic_ring[i];
                        peak = std::max({peak, pt.download_bps, pt.upload_bps});
                    }
                    vm.sparkline_peak_label = format_speed(static_cast<uint64_t>(peak));
                }
                if (now - last_ui >= std::chrono::milliseconds(500)) {
                    last_ui = now;
                    schedule_ui_sync();
                }
            });
            if (cancel->load(std::memory_order_acquire)) break;
            check_core_after_stream_loss(cancel);
            for (int i = 0; i < 10 && !cancel->load(std::memory_order_acquire); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });

    ws_connections = std::jthread([this, alive_tok = alive, cancel, addr = info.controller_addr, secret = info.secret]() {
        WsStreamConfig cfg{addr, "/connections", secret};
        auto last_ui = std::chrono::steady_clock::now() - std::chrono::seconds(2);
        auto last_stats_ui = last_ui;
        auto last_stats_save = std::chrono::steady_clock::now();
        while (!cancel->load(std::memory_order_acquire) && alive_tok->load(std::memory_order_acquire)) {
            (void)stream_ws_text_frames(cfg, *cancel, [&](std::string_view frame) {
                if (cancel->load(std::memory_order_acquire)) return;
                const auto now = std::chrono::steady_clock::now();
                if (now - last_ui < std::chrono::milliseconds(850)) return;
                auto snap = json::parse_connections_json(frame);
                if (!snap) return;
                last_ui = now;

                // Always ingest into TrafficStatsEngine even when Connections list is paused!
                const int64_t now_unix = current_unix_secs();
                traffic_stats.ingest_connections(*snap, now_unix);
                if (!options.isolated && now - last_stats_save >= std::chrono::seconds(60)) {
                    last_stats_save = now;
                    std::filesystem::path stats_path;
                    {
                        std::lock_guard lk(mu);
                        stats_path = data_dir / "traffic_stats.json";
                    }
                    (void)traffic_stats.save_if_dirty(stats_path);
                }

                {
                    std::lock_guard lk(mu);
                    vm.active_connections_count = static_cast<std::uint32_t>(snap->connections.size());
                    vm.total_traffic = format_bytes(snap->download_total + snap->upload_total);
                    if (vm.active_tab == UiTab::Stats && now - last_stats_ui >= std::chrono::seconds(1)) {
                        last_stats_ui = now;
                        refresh_stats_vm_locked();
                    }
                    if (!vm.connections_paused) {
                        const bool loc_zh = settings.localize_terms && is_zh();
                        vm.connections = project_connections(*snap, loc_zh);
                        last_connections_snap = std::move(*snap);
                    }
                }
                schedule_ui_sync();
            });
            if (cancel->load(std::memory_order_acquire)) break;
            for (int i = 0; i < 10 && !cancel->load(std::memory_order_acquire); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });

    const std::string log_path = std::format("/logs?level={}", to_api_str(log_level));
    ws_logs = std::jthread([this, alive_tok = alive, cancel, addr = info.controller_addr, secret = info.secret, log_path]() {
        WsStreamConfig cfg{addr, log_path, secret};
        auto last_ui = std::chrono::steady_clock::now() - std::chrono::seconds(2);
        while (!cancel->load(std::memory_order_acquire) && alive_tok->load(std::memory_order_acquire)) {
            (void)stream_ws_text_frames(cfg, *cancel, [&](std::string_view frame) {
                if (cancel->load(std::memory_order_acquire)) return;
                auto entry = json::parse_log_json(frame);
                if (!entry || entry->payload.empty()) return;

                if (entry->level >= LogLevel::Warning &&
                    (icontains(entry->payload, "dial") || icontains(entry->payload, "EOF") ||
                     icontains(entry->payload, "timeout") || icontains(entry->payload, "refused"))) {
                    if (consecutive_proxy_failures.fetch_add(1, std::memory_order_relaxed) + 1 >= 3) {
                        consecutive_proxy_failures.store(0, std::memory_order_relaxed);
                        monitors.notify_proxy_failure();
                    }
                } else if (entry->level == LogLevel::Info) {
                    consecutive_proxy_failures.store(0, std::memory_order_relaxed);
                }

                const auto now = std::chrono::steady_clock::now();
                {
                    std::lock_guard lk(mu);
                    if (!vm.logs_paused) {
                        logs_ring.push(UiLogRow{format_hms_now(), entry->level, std::move(entry->payload)});
                    }
                }
                if (now - last_ui >= std::chrono::milliseconds(300)) {
                    last_ui = now;
                    schedule_ui_sync();
                }
            });
            if (cancel->load(std::memory_order_acquire)) break;
            for (int i = 0; i < 10 && !cancel->load(std::memory_order_acquire); ++i) {
                std::this_thread::sleep_for(std::chrono::milliseconds(100));
            }
        }
    });
}

} // namespace cclash::app
