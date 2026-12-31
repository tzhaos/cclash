#pragma once

#include <atomic>
#include <expected>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <thread>

#include "cclash/app/platform_host.hpp"
#include "cclash/engine/kernel_engine.hpp"
#include "cclash/engine/runtime_config.hpp"

namespace cclash::app {

// Lifecycle and listener changes belong to the session executor. Background
// readers use KernelEngine's synchronized RPC snapshots.
class SessionRuntime {
public:
    explicit SessionRuntime(PlatformHost& host, bool isolated) : host_(host), isolated_(isolated) {}

    engine::KernelEngine kernel;
    [[nodiscard]] bool service_owned() const noexcept { return service_; }
    [[nodiscard]] bool exited();
    void detach();

    std::expected<void, std::string> launch(
        const std::filesystem::path& dir, const std::optional<std::filesystem::path>& exe,
        const domain::AppSettings& next, const engine::RuntimeBundle& bundle, bool force_reconnect = false);
    std::expected<void, std::string> release(const domain::AppSettings& current, bool restore_proxy);
    std::expected<std::unique_ptr<SessionRuntime>, std::string> transfer(
        const std::filesystem::path& dir, const std::optional<std::filesystem::path>& exe,
        const domain::AppSettings& before, const domain::AppSettings& next,
        const engine::RuntimeBundle& bundle);
    std::expected<void, std::string> undo_transfer(
        std::unique_ptr<SessionRuntime> previous, const domain::AppSettings& before, const domain::AppSettings& next);
    std::expected<void, std::string> retire(
        std::unique_ptr<SessionRuntime> previous, const domain::AppSettings& before);
    std::expected<void, std::string> reload(
        const domain::AppSettings& before, const domain::AppSettings& next,
        const engine::RuntimeBundle& bundle, const std::filesystem::path& control_dir = {});
    std::expected<void, std::string> set_proxy(
        bool enabled, std::uint16_t port, std::string_view bypass);

private:
    std::expected<void, std::string> launch_service(
        const std::filesystem::path& dir, const std::optional<std::filesystem::path>& exe,
        const domain::AppSettings& next, const engine::RuntimeBundle& bundle);
    void swap_running(SessionRuntime& other);
    std::expected<void, std::string> stop();
    PlatformHost& host_;
    const bool isolated_;
    bool service_ = false;
    std::atomic<bool> draining_local_{false};
    std::jthread drain_worker_;
};

} // namespace cclash::app
