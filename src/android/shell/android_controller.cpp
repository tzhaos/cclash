#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#if __has_include(<moodycamel/concurrentqueue.h>)
#include <moodycamel/concurrentqueue.h>
#elif __has_include(<concurrentqueue/moodycamel/concurrentqueue.h>)
#include <concurrentqueue/moodycamel/concurrentqueue.h>
#else
#include <concurrentqueue.h>
#endif

#include "cbase/os.hpp"
#include "cclash/app/session_controller.hpp"
#include "cclash/domain/i18n.hpp"
#include "cclash/engine/yaml_engine.hpp"
#include "cclash/infra/json.hpp"
#include "cclash/ui/workbench_state.hpp"
#include "host/android_host_actions.hpp"
#include "host/android_platform_host.hpp"

import std;
import cgui;
import cgui.kit;
import cbase;
import cclash.core;
import cclash.ui.common;
import cclash.android;

#include "host/app_icon_cache.hpp"
#include "shell/fling_scroller.hpp"
#include "shell/mobile_router.hpp"
#include "shell/mobile_ui_context.hpp"
#include "shell/prompt_dispatcher.hpp"
#include "views/views_registry.hpp"

namespace cclash::android {

namespace {

using namespace cgui;
using namespace cclash::domain;

void request_vsync() {
    if (const auto hooks = get_host_embedder_hooks(); hooks.request_vsync_frame) {
        hooks.request_vsync_frame();
    }
}

std::string format_hms(std::chrono::seconds elapsed) {
    const auto total = std::max<std::int64_t>(0, elapsed.count());
    const auto hrs = total / 3600;
    const auto mins = (total % 3600) / 60;
    const auto secs = total % 60;
    char buf[32]{};
    std::snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld",
                  static_cast<long long>(hrs),
                  static_cast<long long>(mins),
                  static_cast<long long>(secs));
    return std::string{buf};
}

} // namespace

struct AndroidAppController::Impl {
    AndroidHostActions host_actions;
    AppIconCache icon_cache;
    MobileRouter router;
    FlingScroller scroller;

    std::unique_ptr<app::SessionController> session;
    ui::WorkbenchState latest_vm;
    ui::WorkbenchCallbacks cbs;

    // Click handlers retain references to this context for the lifetime of the window.
    MobileUiContext ctx{
        .palette = {},
        .router = router,
        .icons = icon_cache,
        .host = host_actions,
        .window = nullptr,
        .viewport_w = 360.0f,
        .viewport_h = 760.0f,
        .safe_top = 0.0f,
        .safe_bottom = 0.0f,
        .density = 1.0f,
        .overscroll_y_dp = 0.0f,
        .connected_duration_text = {},
        .last_toast_message = {},
        .last_toast_visible = false,
        .toast_transition_key = 0,
        .accent_hex = 0,
        .update_download_percent = -1,
        .battery_exempt = false,
        .sort_nodes_by_delay = true,
        .hide_timeout_nodes = false,
        .active_diag_segment = 0,
        .active_rules_stage = 1,
        .rules_sub_page_idx = 0,
        .rules_detail_mode = false,
        .logs_paused = false,
        .logs_filter = -1,
        .conns_paused = false,
        .selected_conn_id = {},
        .onboarding_step = 0,
        .request_render = [this]() { refresh_ui(); },
        .open_prompt = [this](std::string_view id, std::string_view title, std::string_view hint, std::string_view init) {
            if (const auto* pa = std::get_if<ProfileActionsSheet>(&router.active_sheet)) {
                pending_profile_action_id = pa->profile_id;
            }
            if (host_actions.open_text_prompt) host_actions.open_text_prompt(id, title, hint, init);
        },
        .set_accent = [this](std::uint32_t hex_val) {
            ctx.accent_hex = hex_val;
            if (host_actions.ui_action) host_actions.ui_action("accent", static_cast<int>(hex_val));
            refresh_ui();
        },
        .set_appearance = [this](AppearanceMode mode) {
            if (cbs.on_select_appearance_mode) cbs.on_select_appearance_mode(mode);
            sync_host_theme(true);
            refresh_ui();
        },
        .apply_prompt_result = [this](std::string_view id, std::string_view value) { handle_prompt(id, value); },
        .on_deep_link_url = [this](std::string_view url) {
            if (auto parsed = engine::parse_clash_deep_link(url)) {
                router.open_sheet(ImportProfileSheet{std::move(parsed->second), parsed->first.value_or(std::string{})});
                refresh_ui();
            } else if (session) {
                session->on_deep_link(url);
            }
        },
    };

    std::unique_ptr<App> app_runtime;
    WindowHandle<void> window_handle{};
    ViewportMetrics metrics{};

    std::shared_ptr<std::atomic<bool>> alive = std::make_shared<std::atomic<bool>>(true);
    moodycamel::ConcurrentQueue<std::function<void()>> ui_queue;
    std::function<void()> pending_timer_fn;

    bool system_dark = false, last_notified_dark = false, surface_ready = false;
    bool was_core_running = false;
    std::chrono::steady_clock::time_point vpn_connected_since{};
    std::uint64_t duration_timer_gen = 0;
    std::string pending_profile_action_id;

    Window* window() noexcept {
        return (app_runtime && window_handle.valid()) ? window_handle.get(*app_runtime) : nullptr;
    }

    const Window* window() const noexcept {
        return (app_runtime && window_handle.valid()) ? app_runtime->find_window(window_handle.window_id()) : nullptr;
    }

    void post_ui(std::function<void()> fn) {
        if (!fn || !alive->load(std::memory_order_acquire)) return;
        ui_queue.enqueue(std::move(fn));
        request_vsync();
    }

    void drain_ui_queue() {
        std::function<void()> task;
        while (ui_queue.try_dequeue(task)) {
            if (task) task();
        }
    }

    void refresh_ui() { if (Window* w = window()) w->refresh(); }

    void schedule_duration_tick(std::uint64_t gen) {
        Window* w = window();
        if (!w || !latest_vm.core_running || gen != duration_timer_gen) return;
        auto alive_flag = alive;
        w->schedule_at(
            w->current_frame_time() + std::chrono::seconds{1},
            [this, alive_flag, gen]() {
                if (!alive_flag->load(std::memory_order_acquire)) return;
                if (!latest_vm.core_running || gen != duration_timer_gen) return;
                if (surface_ready && router.current_subpage() == SubPage::None && router.active_tab == MainTab::Home) {
                    refresh_ui();
                }
                schedule_duration_tick(gen);
            });
    }

    void update_connection_timer_state(bool running) {
        if (running && !was_core_running) {
            was_core_running = true;
            vpn_connected_since = std::chrono::steady_clock::now();
            ++duration_timer_gen;
            schedule_duration_tick(duration_timer_gen);
        } else if (!running && was_core_running) {
            was_core_running = false;
            vpn_connected_since = {};
            ++duration_timer_gen;
            ctx.connected_duration_text.clear();
        }
    }

    [[nodiscard]] bool is_dark_active() const noexcept {
        if (latest_vm.settings.appearance_mode == AppearanceMode::Light) return false;
        if (latest_vm.settings.appearance_mode == AppearanceMode::Dark) return true;
        return system_dark;
    }

    void sync_host_theme(bool force = false) {
        const bool dark = is_dark_active();
        if (!force && dark == last_notified_dark) return;
        last_notified_dark = dark;
        if (host_actions.notify_theme_changed) host_actions.notify_theme_changed(dark);
    }

    void sync_page_monitors(SubPage prev, SubPage next) {
        ctx.sync_page_monitors(prev, next);
    }

    void attach_surface(void* nw, std::int32_t w_px, std::int32_t h_px, float dpr, float top, float bot, bool try_vulkan) {
        Window* w = window();
        if (!w || !nw) return;
        metrics.physical_size = {DevicePixels{std::max(1, w_px)}, DevicePixels{std::max(1, h_px)}};
        metrics.device_pixel_ratio = std::clamp(dpr, 0.75f, 6.0f);
        metrics.safe_area = {px(top), px(0.0f), px(bot), px(0.0f)};
        w->platform_window().set_native_surface(nw, metrics);
        if (try_vulkan) (void)w->set_renderer_backend(RendererBackend::Vulkan);
        surface_ready = true;
        w->refresh();
        w->draw_frame();
    }

    void handle_prompt(std::string_view id, std::string_view value) {
        apply_mobile_prompt_result(
            id, value, latest_vm, cbs, router, host_actions,
            ctx.selected_conn_id, ctx.rules_sub_page_idx, pending_profile_action_id);
        refresh_ui();
    }

    AnyElement render_root(Window& win) {
        const float dpr = std::max(0.75f, metrics.device_pixel_ratio);
        ctx.window = &win;
        ctx.palette = ui::make_palette_for_mode(is_dark_active(), ctx.accent_hex);
        ctx.viewport_w = std::max(320.0f, static_cast<float>(metrics.physical_size.width.value) / dpr);
        ctx.viewport_h = std::max(480.0f, static_cast<float>(metrics.physical_size.height.value) / dpr);
        ctx.safe_top = metrics.safe_area.top.value;
        ctx.safe_bottom = metrics.safe_area.bottom.value;
        ctx.density = dpr;
        ctx.overscroll_y_dp = scroller.overscroll_y_dp();

        if (latest_vm.core_running) {
            if (vpn_connected_since == std::chrono::steady_clock::time_point{}) {
                vpn_connected_since = std::chrono::steady_clock::now();
            }
            const auto elapsed = std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::steady_clock::now() - vpn_connected_since);
            ctx.connected_duration_text = format_hms(elapsed);
        } else {
            ctx.connected_duration_text.clear();
        }

        if (latest_vm.toast.visible && !latest_vm.toast.message.empty()) {
            if (!ctx.last_toast_visible || ctx.last_toast_message != latest_vm.toast.message) {
                ++ctx.toast_transition_key;
                ctx.last_toast_message = latest_vm.toast.message;
            }
            ctx.last_toast_visible = true;
        } else {
            ctx.last_toast_visible = false;
        }

        return views::render_mobile_root(latest_vm, cbs, ctx);
    }
};

AndroidAppController::AndroidAppController() : impl_(std::make_unique<Impl>()) {}
AndroidAppController::~AndroidAppController() { shutdown(); }

void AndroidAppController::initialize(
    std::string data_dir, std::string /*device_name*/, bool system_is_zh, bool system_dark, AndroidHostActions actions) {
    auto& d = *impl_;
    d.system_dark = system_dark;
    d.host_actions = std::move(actions);
    d.icon_cache.set_resolver(d.host_actions.resolve_app_badge);
    i18n::set_system_language_zh(system_is_zh);

    auto platform_host = make_android_platform_host(cbase::path_from_utf8(data_dir), system_is_zh, d.host_actions);

    app::UiBridge bridge;
    bridge.post_to_ui = [&d](std::function<void()> fn) { d.post_ui(std::move(fn)); };
    bridge.apply_vm = [&d](const ui::WorkbenchState& vm) {
        d.latest_vm = vm;
        i18n::set_ui_lang(vm.settings.language);
        d.ctx.onboarding_step = static_cast<int>(vm.onboarding_step);
        d.ctx.logs_paused = vm.logs_paused;
        d.ctx.conns_paused = vm.connections_paused;
        d.ctx.hide_timeout_nodes = vm.hide_timeout_nodes;
        d.update_connection_timer_state(vm.core_running);
        d.sync_host_theme();
        d.refresh_ui();
    };
    bridge.apply_theme = [&d](std::string_view, AppearanceMode) { d.sync_host_theme(true); d.refresh_ui(); };
    bridge.is_system_dark = [&d]() { return d.system_dark; };
    bridge.set_clipboard_text = [&d](std::string_view text) {
        if (d.host_actions.copy_to_clipboard) d.host_actions.copy_to_clipboard(text);
    };
    bridge.open_file_dialog = [&d](std::string_view, std::string_view, std::string_view) -> std::vector<std::string> {
        if (d.host_actions.open_file_picker) d.host_actions.open_file_picker();
        return {};
    };
    bridge.schedule_ui_timer = [&d](std::uint32_t delay_ms, std::function<void()> fn) {
        if (Window* w = d.window()) {
            w->schedule_at(w->current_frame_time() + std::chrono::milliseconds{delay_ms}, std::move(fn));
            return;
        }
        d.pending_timer_fn = std::move(fn);
        if (const auto hooks = get_host_embedder_hooks(); hooks.schedule_timer) hooks.schedule_timer(delay_ms);
    };

    d.session = std::make_unique<app::SessionController>(app::LaunchOptions{}, std::move(bridge), std::move(platform_host));
    d.latest_vm = d.session->initial_vm();
    d.cbs = d.session->make_callbacks();
    d.session->start(nullptr);

    d.app_runtime = std::make_unique<App>();
    WindowOptions opts;
    opts.title = "cclash";
    opts.size = size(px(360.0f), px(760.0f));
    opts.renderer = RendererBackend::Cpu;
    d.window_handle = d.app_runtime->open_window(opts, [&d](Window& win) -> AnyElement { return d.render_root(win); });
    d.update_connection_timer_state(d.latest_vm.core_running);
    d.sync_host_theme(true);
}

void AndroidAppController::shutdown() {
    if (!impl_) return;
    auto& d = *impl_;
    d.alive->store(false, std::memory_order_release);
    ++d.duration_timer_gen;
    d.scroller.reset_all();
    d.surface_ready = false;
    d.ctx.window = nullptr;
    if (d.session) { d.session->shutdown(); d.session.reset(); }
    if (Window* w = d.window()) {
        (void)w->set_renderer_backend(RendererBackend::Cpu);
        w->platform_window().set_native_surface(nullptr, d.metrics);
    }
    d.window_handle = {};
    d.app_runtime.reset();
    d.icon_cache.clear();
}

void AndroidAppController::on_surface_created(void* nw, std::int32_t w, std::int32_t h, float dpr, float t, float b) {
    impl_->attach_surface(nw, w, h, dpr, t, b, true);
}
void AndroidAppController::on_surface_changed(void* nw, std::int32_t w, std::int32_t h, float dpr, float t, float b) {
    impl_->attach_surface(nw, w, h, dpr, t, b, false);
}
void AndroidAppController::on_surface_destroyed() {
    auto& d = *impl_;
    d.scroller.reset_all();
    d.surface_ready = false;
    if (Window* w = d.window()) {
        (void)w->set_renderer_backend(RendererBackend::Cpu);
        w->platform_window().set_native_surface(nullptr, d.metrics);
    }
}
void AndroidAppController::on_insets_changed(float top, float bot, float ime) {
    auto& d = *impl_;
    const float next_top = std::max(0.0f, top);
    const float next_bot = std::max(0.0f, std::max(bot, ime));
    if (std::abs(next_top - d.metrics.safe_area.top.value) < 0.25f &&
        std::abs(next_bot - d.metrics.safe_area.bottom.value) < 0.25f) {
        return;
    }
    d.metrics.safe_area = {px(next_top), px(0.0f), px(next_bot), px(0.0f)};
    if (Window* w = d.window()) {
        w->platform_window().set_native_surface(w->platform_window().native_handle(), d.metrics);
        w->refresh();
    }
}
void AndroidAppController::on_vsync() {
    auto& d = *impl_;
    d.drain_ui_queue();
    Window* w = d.window();
    if (!w || !d.surface_ready) return;
    w->platform_window().on_vsync_frame();
    if (d.scroller.tick_vsync(d.router.active_scroll(), d.metrics.device_pixel_ratio)) w->refresh();
    if (d.scroller.is_animating()) request_vsync();
    if (w->is_dirty()) w->draw_frame();
}
void AndroidAppController::on_timer_fired() {
    auto& d = *impl_;
    d.drain_ui_queue();
    if (Window* w = d.window()) {
        w->platform_window().on_timer_fired();
    }
    if (auto fn = std::exchange(d.pending_timer_fn, nullptr)) {
        fn();
        if (Window* w = d.window(); w && d.surface_ready) w->refresh();
    }
}
void AndroidAppController::on_touch(std::int32_t pid, std::int32_t act, float x, float y, std::int64_t ms) {
    auto& d = *impl_;
    Window* w = d.window();
    if (!w) return;
    d.scroller.on_touch(*w, d.router.active_scroll(), pid, act, x, y, ms, d.surface_ready, request_vsync);
    if (d.surface_ready && w->is_dirty()) w->draw_frame();
}
bool AndroidAppController::on_back_pressed() {
    auto& d = *impl_;
    d.scroller.cancel();
    if (d.scroller.is_touch_active()) on_touch(d.scroller.active_pointer(), 3, 0.0f, 0.0f, 0);
    const SubPage prev = d.router.current_subpage();
    const bool handled = d.router.pop_back();
    if (handled) { d.sync_page_monitors(prev, d.router.current_subpage()); d.refresh_ui(); }
    return handled;
}
void AndroidAppController::on_system_dark_changed(bool is_dark) {
    auto& d = *impl_;
    if (d.system_dark == is_dark) return;
    d.system_dark = is_dark;
    if (d.session) d.session->on_system_dark_changed(is_dark);
    d.sync_host_theme(true);
    d.refresh_ui();
}
void AndroidAppController::set_mobile_preferences(int accent, bool sort_by_delay, bool hide_timeout, bool battery_exempt) {
    auto& d = *impl_;
    d.ctx.accent_hex = static_cast<std::uint32_t>(accent);
    d.ctx.sort_nodes_by_delay = sort_by_delay;
    d.ctx.hide_timeout_nodes = hide_timeout;
    d.ctx.battery_exempt = battery_exempt;
    d.refresh_ui();
}
void AndroidAppController::refresh_connections() {
    auto& d = *impl_;
    if (d.surface_ready && d.router.current_subpage() == SubPage::Connections &&
        !d.ctx.conns_paused && !d.scroller.is_touch_active() && !d.scroller.is_animating()) d.refresh_ui();
}
void AndroidAppController::on_update_progress(int percent) {
    auto& d = *impl_;
    if (d.ctx.update_download_percent == percent) return;
    d.ctx.update_download_percent = percent;
    const SubPage sp = d.router.current_subpage();
    if (sp == SubPage::SystemIntegration || sp == SubPage::Appearance) d.refresh_ui();
}

void AndroidAppController::on_vpn_state_changed(bool run, std::string ctrl, std::string sec, std::string ver) {
    if (impl_->session) impl_->session->on_android_vpn_state_changed(run, ctrl, sec, ver);
}
void AndroidAppController::on_vpn_log(std::string lvl, std::string msg) {
    if (impl_->session) impl_->session->on_android_vpn_log(lvl, msg);
}
void AndroidAppController::on_traffic_tick(std::uint64_t, std::uint64_t, std::uint64_t, std::uint64_t, std::uint32_t) {
    impl_->refresh_ui();
}

void AndroidAppController::on_per_app_result(int mode_int, std::string packages_json) {
    if (!impl_->session) return;
    const TunScopeMode mode = mode_int == 1 ? TunScopeMode::Whitelist : (mode_int == 2 ? TunScopeMode::Blacklist : TunScopeMode::Global);
    std::vector<std::string> pkgs;
    if (auto parsed = infra::json::parse(packages_json)) {
        if (const auto* arr = parsed->try_array()) {
            pkgs.reserve(arr->size());
            for (const auto& item : *arr) {
                if (item.is_string() && !item.as_string().empty()) pkgs.push_back(item.as_string());
            }
        }
    }
    impl_->session->on_per_app_result(mode, std::move(pkgs));
}

void AndroidAppController::on_text_prompt_result(std::string id, std::string val) { impl_->handle_prompt(id, val); }
void AndroidAppController::on_local_yaml_imported(std::string name, std::string yaml) {
    if (impl_->session) impl_->session->on_local_yaml_imported(name, yaml);
    impl_->router.close_sheet();
    impl_->refresh_ui();
}
void AndroidAppController::on_backup_zip_picked(std::string zip) {
    if (impl_->session && !zip.empty()) impl_->session->on_backup_zip_picked(cbase::path_from_utf8(zip));
}
void AndroidAppController::on_lan_qr_zip_received(std::vector<std::uint8_t> zip_bytes) {
    auto& d = *impl_;
    if (zip_bytes.empty()) return;
    if (d.cbs.on_import_lan_qr_zip_bytes) {
        d.cbs.on_import_lan_qr_zip_bytes(std::move(zip_bytes));
        d.router.close_sheet();
        d.refresh_ui();
    }
}
void AndroidAppController::on_background_tick(std::int32_t mask) {
    if (impl_->session) impl_->session->on_background_tick(mask);
}
void AndroidAppController::on_deep_link(std::string url) {
    auto& d = *impl_;
    if (auto parsed = engine::parse_clash_deep_link(url)) {
        const SubPage prev = d.router.current_subpage();
        d.router.select_tab(MainTab::Home);
        d.sync_page_monitors(prev, SubPage::None);
        d.router.open_sheet(ImportProfileSheet{std::move(parsed->second), parsed->first.value_or(std::string{})});
        d.refresh_ui();
        return;
    }
    if (d.session) d.session->on_deep_link(url);
}
void AndroidAppController::select_tab(int tab_index) {
    auto& d = *impl_;
    const SubPage prev = d.router.current_subpage();
    if (tab_index == 3) {
        d.router.select_tab(MainTab::Settings);
        d.router.push_subpage(SubPage::Rules);
        d.sync_page_monitors(prev, SubPage::Rules);
    } else {
        d.router.select_tab(static_cast<MainTab>(std::clamp(tab_index, 0, 2)));
        d.sync_page_monitors(prev, SubPage::None);
    }
    d.refresh_ui();
}
std::string AndroidAppController::renderer_backend_name() const {
    if (const Window* w = impl_->window()) {
        if (w->renderer_backend() == RendererBackend::Vulkan) return "Vulkan";
        if (w->renderer_backend() == RendererBackend::Cpu) return "Cpu";
        return "Other";
    }
    return "None";
}
std::string AndroidAppController::active_node_display_name() const { return impl_->latest_vm.exit_node_name; }

} // namespace cclash::android
