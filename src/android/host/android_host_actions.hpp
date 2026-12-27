#pragma once

#include <cstdint>
#include <expected>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "cclash/domain/types.hpp"

namespace cclash::android {

struct AndroidAppBadge {
    std::string label;
    std::vector<std::uint8_t> bgra;
    int width = 0;
    int height = 0;
};

struct AndroidHostActions {
    std::function<std::expected<domain::KernelRunningInfo, std::string>(
        const std::filesystem::path& data_dir,
        const std::filesystem::path& runtime_yaml_path,
        std::string_view controller_addr,
        std::string_view secret,
        const domain::AppSettings& settings)>
        start_vpn;
    std::function<void()> stop_vpn;
    std::function<std::expected<void, std::string>(const std::filesystem::path& runtime_yaml_path)> reload_vpn;
    std::function<bool()> is_vpn_running;
    std::function<void(
        std::uint64_t download_bps,
        std::uint64_t upload_bps,
        std::uint32_t conn_count,
        std::string_view active_node)>
        update_vpn_notification;
    std::function<void(int mode, std::string_view packages_json)> open_per_app_picker;
    std::function<void(
        std::string_view prompt_id,
        std::string_view title,
        std::string_view hint,
        std::string_view initial)>
        open_text_prompt;
    std::function<void()> open_file_picker;
    std::function<void(std::string_view suggested_name, std::string_view temp_file_path)> export_file_saf;
    std::function<void()> open_backup_zip_picker;
    std::function<void(std::string_view apk_path)> install_apk;
    std::function<void(
        std::int32_t sub_hours,
        std::int32_t sync_hours,
        std::int32_t geo_hours,
        bool auto_start)>
        schedule_background_jobs;
    std::function<void(std::string_view text)> copy_to_clipboard;
    std::function<std::string()> get_clipboard_text;
    std::function<std::string()> get_device_abi;
    std::function<std::optional<AndroidAppBadge>(std::string_view package_name, int size_px)> resolve_app_badge;
    std::function<void(std::string_view action, int value)> ui_action;
    std::function<void(bool is_dark)> notify_theme_changed;
    std::function<void(std::string_view message)> show_toast;
};

} // namespace cclash::android
