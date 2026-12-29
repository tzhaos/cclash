module;

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "host/android_host_actions.hpp"

export module cclash.android;

import std;
import cgui;
import cgui.kit;
import cbase;
import cclash.core;
import cclash.ui.common;

export namespace cclash::android {

using ::cclash::android::AndroidAppBadge;
using ::cclash::android::AndroidHostActions;

extern "C++" {

class AndroidAppController {
public:
    AndroidAppController();
    ~AndroidAppController();

    AndroidAppController(const AndroidAppController&) = delete;
    AndroidAppController& operator=(const AndroidAppController&) = delete;

    void initialize(
        std::string data_dir,
        std::string device_name,
        bool system_is_zh,
        bool system_dark,
        AndroidHostActions actions);
    void shutdown();

    void on_surface_created(
        void* native_window,
        std::int32_t width_px,
        std::int32_t height_px,
        float density,
        float safe_top_dp,
        float safe_bottom_dp);
    void on_surface_changed(
        void* native_window,
        std::int32_t width_px,
        std::int32_t height_px,
        float density,
        float safe_top_dp,
        float safe_bottom_dp);
    void on_surface_destroyed();
    void on_insets_changed(float safe_top_dp, float safe_bottom_dp, float ime_bottom_dp);

    void on_vsync();
    void on_timer_fired();
    void on_touch(
        std::int32_t pointer_id,
        std::int32_t action_int,
        float x_px,
        float y_px,
        std::int64_t event_ms);
    [[nodiscard]] bool on_back_pressed();
    void on_system_dark_changed(bool is_dark);

    void set_mobile_preferences(int accent, bool sort_by_delay, bool hide_timeout, bool battery_exempt);
    void refresh_connections();
    void on_update_progress(int percent);

    void on_vpn_state_changed(
        bool running,
        std::string controller_addr,
        std::string secret,
        std::string core_version);
    void on_vpn_log(std::string level_str, std::string message);
    void on_traffic_tick(
        std::uint64_t upload_bps,
        std::uint64_t download_bps,
        std::uint64_t total_dl,
        std::uint64_t total_ul,
        std::uint32_t conn_count);
    void on_per_app_result(int mode_int, std::string packages_json);
    void on_text_prompt_result(std::string prompt_id, std::string value);
    void on_local_yaml_imported(std::string name, std::string yaml_content);
    void on_backup_zip_picked(std::string zip_path);
    void on_lan_qr_zip_received(std::vector<std::uint8_t> zip_bytes);
    void on_background_tick(std::int32_t task_mask);
    void on_deep_link(std::string url);
    void select_tab(int tab_index);

    [[nodiscard]] std::string renderer_backend_name() const;
    [[nodiscard]] std::string active_node_display_name() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // extern "C++"

} // namespace cclash::android
