#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <Windows.h>
#include <shellapi.h>

#include <CLI/CLI.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <format>
#include <functional>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include "caffe/app_identity.hpp"
#include "caffe/install.hpp"
#include "caffe/os.hpp"
#include "cclash/domain/types.hpp"
#include "cclash/engine/control_ops.hpp"
#include "cclash/engine/profile_manager.hpp"
#include "cclash/infra/win_os.hpp"
#include "cclash/ui/i18n.hpp"

import cgui;
import cgui.kit;

namespace {

constexpr std::string_view kCatBodySvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20"><path d="M5.8 15.6 C5.9 11.6 6.6 6.8 7.6 3.4 C7.77 3.07 7.98 3.05 8.25 3.35 C8.72 3.95 9.10 4.65 9.4 5.45 C10.47 5.05 11.53 5.05 12.6 5.45 C12.90 4.65 13.28 3.95 13.75 3.35 C14.02 3.05 14.23 3.07 14.4 3.4 C15.4 6.8 16.1 11.6 16.2 15.6 C16.2 16.27 15.83 16.6 15.1 16.6 L6.9 16.6 C6.17 16.6 5.8 16.27 5.8 15.6 Z" fill="#FFFFFF"/><path d="M6.2 15.6 C3.4 15.6 2.6 13.5 3.4 11.9 C3.8 11.1 4.6 10.9 5.0 11.1" fill="none" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round"/></svg>)svg";
constexpr std::string_view kCatFaceSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 20 20"><circle cx="8.6" cy="8.6" r="1.0" fill="#FFFFFF"/><circle cx="13.4" cy="8.6" r="1.0" fill="#FFFFFF"/><path d="M9.5 11.2 C9.95 12.05 10.6 12.0 11.0 10.95 C11.4 12.0 12.05 12.05 12.5 11.2" fill="none" stroke="#FFFFFF" stroke-width="0.85" stroke-linecap="round" stroke-linejoin="round"/></svg>)svg";
constexpr std::string_view kCheckSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.85" stroke-linecap="round" stroke-linejoin="round"><path d="M3.2 8.4 L6.5 11.6 L12.8 4.8"/></svg>)svg";
constexpr std::string_view kMoonSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><path d="M8.4 2.2 A3.95 3.95 0 0 0 13.8 7.6 A5.6 5.6 0 1 1 8.4 2.2 Z" fill="#FFFFFF" fill-opacity="0.14" stroke="none"/><path d="M8.4 2.2 A3.95 3.95 0 0 0 13.8 7.6 A5.6 5.6 0 1 1 8.4 2.2 Z"/></svg>)svg";
constexpr std::string_view kSunSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.35" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="3.4" fill="#FFFFFF" fill-opacity="0.14" stroke="none"/><circle cx="8" cy="8" r="3.4"/><path d="M8 1.55 V2.85 M8 13.15 V14.45 M1.55 8 H2.85 M13.15 8 H14.45 M3.44 3.44 L4.36 4.36 M11.64 11.64 L12.56 12.56 M12.56 3.44 L11.64 4.36 M4.36 11.64 L3.44 12.56"/></svg>)svg";
constexpr std::string_view kWinMinSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round"><path d="M3 8 H13"/></svg>)svg";
constexpr std::string_view kWinCloseSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.25" stroke-linecap="round"><path d="M3.5 3.5 L12.5 12.5 M12.5 3.5 L3.5 12.5"/></svg>)svg";
constexpr std::string_view kAlertSvg =
    R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 16 16" fill="none" stroke="#FFFFFF" stroke-width="1.5" stroke-linecap="round" stroke-linejoin="round"><circle cx="8" cy="8" r="6"/><path d="M8 4.8 V8.6 M8 10.9 V11.3"/></svg>)svg";

caffe::AppIdentity make_cclash_identity() {
    caffe::AppIdentity id;
    id.app_id = "cclash";
    id.display_name = "cclash";
    id.publisher = "ArtCraft";
    id.version = std::string(cclash::ops::CCLASH_VERSION);
    id.main_exe_name = "cclash.exe";
    id.setup_exe_name = "cclash-setup.exe";
    id.description = "cclash — Native C++23 Mihomo Proxy Client";
    id.portable_marker = "portable.txt";
    id.overlay_magic = caffe::AppIdentity::make_magic("CCSETUP2");
    return id;
}

std::vector<std::string> default_companion_files() {
    return {
        "cclash-cli.exe",
        "resources/core/mihomo.exe",
        "resources/core/geoip.metadb",
        "resources/core/geosite.dat",
        "resources/core/country.mmdb",
        "resources/core/geoip.dat",
    };
}

int run_pack_setup(
    const caffe::AppIdentity& id,
    const std::filesystem::path& stub_path,
    const std::filesystem::path& zip_path,
    const std::filesystem::path& out_path) {
    auto stub_res = caffe::read_binary_file(stub_path);
    if (!stub_res) {
        std::cerr << stub_res.error() << "\n";
        return 1;
    }
    auto zip_res = caffe::read_binary_file(zip_path);
    if (!zip_res) {
        std::cerr << zip_res.error() << "\n";
        return 1;
    }
    auto packed = caffe::pack_pe_overlay(*stub_res, *zip_res, id.overlay_magic);
    if (!packed) {
        std::cerr << packed.error() << "\n";
        return 1;
    }
    if (auto wr = caffe::write_atomic_bytes(out_path, *packed); !wr) {
        std::cerr << "Failed to write packed setup executable: " << wr.error() << "\n";
        return 1;
    }
    return 0;
}

void stop_running_cclash() {
    (void)caffe::try_forward_to_running_instance(
        caffe::default_single_instance_pipe("cclash"), {"__CCLASH_QUIT__"});
    (void)caffe::wait_for_process_exit("cclash.exe", std::chrono::seconds(5));
}

void run_cclash_pre_uninstall_cleanup() {
    stop_running_cclash();
    (void)cclash::infra::client_service_stop_core();
    if (caffe::is_process_elevated() &&
        cclash::infra::query_tun_service_status() != cclash::domain::TunServiceStatus::NotInstalled) {
        (void)cclash::infra::stop_and_uninstall_tun_service();
    }
    const auto data_dir = cclash::infra::default_data_dir();
    const auto st = cclash::engine::load_settings(data_dir);
    (void)cclash::infra::clear_stale_loopback_proxy(st.mixed_port);
    if (st.mixed_port != 7897) {
        (void)cclash::infra::clear_stale_loopback_proxy(7897);
    }
    (void)cclash::engine::clear_runtime_state(data_dir);
    (void)caffe::set_autostart_enabled("cclash", false, {});
    (void)caffe::set_uri_scheme_registered("clash", "cclash URL", false, {});
    (void)caffe::set_uri_scheme_registered("mihomo", "cclash Mihomo URL", false, {});
}

uint64_t detect_required_mb(const caffe::AppIdentity& identity) {
    const auto self_exe = caffe::current_executable_path();
    if (!self_exe.empty()) {
        if (auto bytes = caffe::read_binary_file(self_exe)) {
            const uint64_t uncomp =
                caffe::estimate_overlay_uncompressed_bytes(*bytes, identity.overlay_magic);
            if (uncomp > 0) {
                return std::max<uint64_t>(1, (uncomp + (1024ULL * 1024ULL - 1ULL)) / (1024ULL * 1024ULL));
            }
        }
    }
    return 84ULL;
}

bool detect_windows_dark_theme() {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(
            HKEY_CURRENT_USER,
            L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
            0,
            KEY_READ,
            &hk) == ERROR_SUCCESS) {
        DWORD val = 1;
        DWORD sz = sizeof(val);
        const LONG rc = RegQueryValueExW(
            hk, L"AppsUseLightTheme", nullptr, nullptr, reinterpret_cast<LPBYTE>(&val), &sz);
        RegCloseKey(hk);
        if (rc == ERROR_SUCCESS) {
            return val == 0;
        }
    }
    return cgui::kit::detect_system_theme_mode() == cgui::kit::ThemeMode::Dark;
}

std::string quote_cli_arg(std::string_view s) {
    std::string out;
    out.reserve(s.size() + 4);
    out.push_back('"');
    for (char c : s) {
        if (c == '"') out.append("\\\"");
        else out.push_back(c);
    }
    if (!s.empty() && s.back() == '\\') {
        out.push_back('\\');
    }
    out.push_back('"');
    return out;
}

// ============================================================================
// Native cgui Setup Palette & View (CCL-23 1:1 Fidelity)
// ============================================================================

struct SetupPalette {
    bool is_dark = false;
    cgui::Hsla titlebar{}, canvas{}, card{}, card_b{}, div{}, subtle{}, nav_active{};
    cgui::Hsla text{}, sec{}, muted{}, accent{}, accent_soft{}, accent_b{}, on_accent{};
    cgui::Hsla ok{}, ok_bg{}, ok_b{}, danger{}, danger_bg{}, danger_b{};
    std::string font_ui = "Segoe UI Variable Text";
    std::string font_mono = "Consolas";
};

SetupPalette make_setup_palette(const cgui::kit::Theme& t) noexcept {
    using cgui::hex;
    SetupPalette p;
    p.is_dark = t.is_dark;
    if (t.is_dark) {
        p.titlebar = hex(0x111318);
        p.canvas = hex(0x14171E);
        p.card = hex(0x1A1E27);
        p.card_b = hex(0x282E3B);
        p.div = hex(0x222733);
        p.subtle = hex(0x232834);
        p.nav_active = hex(0x2A3140);
        p.text = hex(0xF1F3F7);
        p.sec = hex(0x9AA1B0);
        p.muted = hex(0x697080);
        p.accent = hex(0x3B82F6);
        p.accent_soft = hex(0x192742);
        p.accent_b = hex(0x28457A);
        p.on_accent = hex(0xFFFFFF);
        p.ok = hex(0x4ADE80);
        p.ok_bg = hex(0x132A1E);
        p.ok_b = hex(0x1F4F35);
        p.danger = hex(0xF87171);
        p.danger_bg = hex(0x2E171A);
        p.danger_b = hex(0x5E282E);
    } else {
        p.titlebar = hex(0xF5F6F8);
        p.canvas = hex(0xFAFBFD);
        p.card = hex(0xFFFFFF);
        p.card_b = hex(0xE4E7EC);
        p.div = hex(0xECEEF2);
        p.subtle = hex(0xEEF0F4);
        p.nav_active = hex(0xE6E9EF);
        p.text = hex(0x181A1F);
        p.sec = hex(0x5A606D);
        p.muted = hex(0x8C93A0);
        p.accent = hex(0x2563EB);
        p.accent_soft = hex(0xEFF5FF);
        p.accent_b = hex(0xBFDBFE);
        p.on_accent = hex(0xFFFFFF);
        p.ok = hex(0x16A34A);
        p.ok_bg = hex(0xECFDF3);
        p.ok_b = hex(0xBBF7D0);
        p.danger = hex(0xDC2626);
        p.danger_bg = hex(0xFEF2F2);
        p.danger_b = hex(0xFECACA);
    }
    return p;
}

cgui::AnyElement setup_brand_badge(cgui::Hsla accent_bg, cgui::Hsla on_accent, float size_px) {
    using namespace cgui;
    const float radius = std::clamp(size_px * 0.27f, 5.5f, 12.0f);
    return into_any_element(
        div()
            .relative()
            .w(px(size_px))
            .h(px(size_px))
            .flex_shrink_0()
            .rounded(px(radius))
            .bg(accent_bg)
            .child(svg_icon_doc(kCatBodySvg)
                       .absolute()
                       .left_0()
                       .top_0()
                       .w(px(size_px))
                       .h(px(size_px))
                       .text_color(on_accent))
            .child(svg_icon_doc(kCatFaceSvg)
                       .absolute()
                       .left_0()
                       .top_0()
                       .w(px(size_px))
                       .h(px(size_px))
                       .text_color(accent_bg)));
}

enum class SetupStage : std::uint8_t {
    Configure = 0,
    Installing,
    Completed,
    UninstallConfirm,
    Uninstalling,
    UninstallCompleted,
};

struct SetupState {
    caffe::AppIdentity identity;
    std::filesystem::path source_dir_override;
    SetupStage stage = SetupStage::Configure;
    bool create_desktop_shortcut = true;
    bool create_start_menu_shortcut = true;
    bool launch_after_finish = true;
    uint64_t required_mb = 84;
    std::string initial_install_dir;
    std::string installed_dir;
    std::string error_text;
    float progress = 0.0f;
    std::string progress_stage = "verify";

    cgui::Entity<cgui::kit::InputState> dir_input{};
    bool input_initialized = false;

    std::mutex mu;
    std::jthread worker;
    HWND hwnd = nullptr;
};

class SetupWindowView {
public:
    explicit SetupWindowView(std::shared_ptr<SetupState> st) : state_(std::move(st)) {}

    cgui::AnyElement render(cgui::Window& window, cgui::Context<SetupWindowView>& cx) {
        return render_impl(*state_, window, cx.app());
    }

    static cgui::AnyElement render_impl(SetupState& st, cgui::Window&, cgui::App& app) {
        using namespace cgui;
        using namespace cgui::kit;
        using cclash::ui::is_zh;
        using cclash::ui::tr;

        if (!st.input_initialized) {
            st.input_initialized = true;
            st.dir_input = app.new_entity<InputState>([val = st.initial_install_dir](Context<InputState>&) {
                InputState s;
                s.set_value(val);
                return s;
            });
        }

        const auto& t = cgui::kit::theme(app);
        const SetupPalette p = make_setup_palette(t);

        SetupStage stage{};
        float progress = 0.0f;
        std::string progress_stage;
        std::string installed_dir;
        std::string error_text;
        {
            std::lock_guard lock(st.mu);
            stage = st.stage;
            progress = st.progress;
            progress_stage = st.progress_stage;
            installed_dir = st.installed_dir;
            error_text = st.error_text;
        }

        const bool is_uninst_flow =
            (stage == SetupStage::UninstallConfirm || stage == SetupStage::Uninstalling ||
             stage == SetupStage::UninstallCompleted);
        const std::string_view win_title =
            is_uninst_flow ? tr("卸载 cclash", "Uninstall cclash") : tr("cclash 安装", "cclash Setup");

        auto make_checkbox = [&](std::string_view id, std::string_view label, bool checked,
                                 std::function<void()> on_toggle) {
            return div()
                .id(id)
                .flex()
                .flex_row()
                .items_center()
                .gap(px(8.0f))
                .cursor_pointer()
                .on_click([fn = std::move(on_toggle)](const ClickEvent&, Window& w, App&) {
                    if (fn) fn();
                    w.refresh();
                })
                .child(div()
                           .flex()
                           .items_center()
                           .justify_center()
                           .w(px(18.0f))
                           .h(px(18.0f))
                           .flex_shrink_0()
                           .rounded(px(4.5f))
                           .bg(checked ? p.accent : p.card)
                           .border_1()
                           .border_color(checked ? p.accent : p.card_b)
                           .when(checked, [&](auto& d) {
                               d.child(svg_icon_doc(kCheckSvg).w(px(11.5f)).h(px(11.5f)).text_color(p.on_accent));
                           }))
                .child(text(label).size(px(12.5f)).color(p.text).no_wrap());
        };

        // 1) 36px Custom Titlebar (CCL-23)
        auto titlebar =
            div()
                .flex()
                .flex_row()
                .items_center()
                .justify_between()
                .w_full()
                .h(px(36.0f))
                .flex_shrink_0()
                .bg(p.titlebar)
                .border_b_1()
                .border_color(p.div)
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .pl(px(14.0f))
                           .gap(px(8.0f))
                           .child(setup_brand_badge(p.accent, p.on_accent, 20.0f))
                           .child(text(win_title).size(px(13.0f)).weight(FontWeight::Bold).color(p.text).no_wrap()))
                .child(div().flex_1().h_full())
                .child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .h_full()
                           .child(div()
                                      .id("setup-theme-toggle")
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .w(px(28.0f))
                                      .h(px(26.0f))
                                      .mr(px(6.0f))
                                      .rounded(px(6.0f))
                                      .cursor_pointer()
                                      .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                      .on_click([](const ClickEvent&, Window& w, App& a) {
                                          const bool cur_dark = cgui::kit::theme(a).is_dark;
                                          cgui::kit::set_theme(
                                              a, cur_dark ? ThemePreset::FluentLight : ThemePreset::FluentDark);
                                          if (void* nh = w.platform_window().native_handle()) {
                                              cgui::ui::gui_bridge::sync_win32_dwm_chrome(nh, !cur_dark);
                                          }
                                          w.refresh();
                                      })
                                      .child(svg_icon_doc(p.is_dark ? kSunSvg : kMoonSvg)
                                                 .w(px(16.0f))
                                                 .h(px(16.0f))
                                                 .text_color(p.sec)))
                           .child(div()
                                      .id("setup-win-min")
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .w(px(46.0f))
                                      .h_full()
                                      .cursor_pointer()
                                      .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                                      .on_click([](const ClickEvent&, Window& w, App&) { w.minimize(); })
                                      .child(svg_icon_doc(kWinMinSvg).w(px(16.0f)).h(px(16.0f)).text_color(p.sec)))
                           .child(div()
                                      .id("setup-win-close")
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .w(px(46.0f))
                                      .h_full()
                                      .cursor_pointer()
                                      .hover([bg = p.danger, fg = p.on_accent](auto& s) { s.bg(bg).text_color(fg); })
                                      .on_click([&st](const ClickEvent&, Window& w, App&) {
                                          std::lock_guard lock(st.mu);
                                          if (st.stage == SetupStage::Installing ||
                                              st.stage == SetupStage::Uninstalling) {
                                              return;
                                          }
                                          w.close();
                                      })
                                      .child(svg_icon_doc(kWinCloseSvg).w(px(16.0f)).h(px(16.0f)).text_color(p.sec))));

        auto body = div()
                        .flex()
                        .flex_col()
                        .flex_1()
                        .min_h(px(0.0f))
                        .w_full()
                        .px(px(28.0f))
                        .pt(px(20.0f))
                        .pb(px(12.0f))
                        .bg(p.card);

        auto footer = div()
                          .flex()
                          .flex_row()
                          .items_center()
                          .justify_end()
                          .w_full()
                          .h(px(62.0f))
                          .px(px(28.0f))
                          .gap(px(10.0f))
                          .flex_shrink_0()
                          .bg(p.card)
                          .border_t_1()
                          .border_color(p.div);

        if (stage == SetupStage::Configure) {
            const std::string ver_sub = is_zh()
                                            ? std::format("v{} · 包含内置 Mihomo 内核", st.identity.version)
                                            : std::format("v{} · Bundled Mihomo Core", st.identity.version);
            const std::string space_lbl = is_zh()
                                              ? std::format("所需空间 {} MB", st.required_mb)
                                              : std::format("Required {} MB", st.required_mb);

            // Hero row (y=56 in CCL-23)
            body.child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(14.0f))
                           .child(setup_brand_badge(p.accent, p.on_accent, 44.0f))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .gap(px(3.0f))
                                      .child(text("cclash").size(px(18.0f)).weight(FontWeight::Bold).color(p.text).no_wrap())
                                      .child(text(ver_sub).size(px(12.0f)).color(p.sec).no_wrap())));

            // Install location header + path row (px=28, inner w=464)
            body.child(div()
                           .flex()
                           .flex_col()
                           .w_full()
                           .pt(px(18.0f))
                           .gap(px(6.0f))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .justify_between()
                                      .w_full()
                                      .child(text(tr("安装位置", "Install Location"))
                                                 .size(px(12.0f))
                                                 .weight(FontWeight::SemiBold)
                                                 .color(p.sec)
                                                 .no_wrap())
                                      .child(text(space_lbl)
                                                 .size(px(11.5f))
                                                 .color(p.muted)
                                                 .no_wrap()))
                           .child(div()
                                      .flex()
                                      .flex_row()
                                      .items_center()
                                      .w_full()
                                      .gap(px(8.0f))
                                      .child(div()
                                                 .flex_1()
                                                 .min_w(px(0.0f))
                                                 .child(TextInput{"setup-install-dir", st.dir_input}
                                                            .small()
                                                            .h(px(34.0f))))
                                      .child(div()
                                                 .id("setup-btn-browse")
                                                 .flex()
                                                 .items_center()
                                                 .justify_center()
                                                 .w(px(76.0f))
                                                 .h(px(34.0f))
                                                 .flex_shrink_0()
                                                 .rounded(px(7.0f))
                                                 .bg(p.subtle)
                                                 .border_1()
                                                 .border_color(p.card_b)
                                                 .cursor_pointer()
                                                 .hover([hv = p.nav_active](auto& s) { s.bg(hv); })
                                                 .on_click([ent = st.dir_input](const ClickEvent&, Window& w, App& a) {
                                                     PathPromptOptions po;
                                                     po.title = std::string{tr("选择安装位置", "Choose Install Folder")};
                                                     po.files = false;
                                                     po.directories = true;
                                                     po.multiple = false;
                                                     auto picked = w.prompt_for_paths(po);
                                                     if (!picked.empty() && ent.valid()) {
                                                         ent.update(a, [&](InputState& s, Context<InputState>& cx) {
                                                             s.set_value(picked.front());
                                                             cx.notify();
                                                         });
                                                         w.refresh();
                                                     }
                                                 })
                                                 .child(text(tr("浏览...", "Browse..."))
                                                            .size(px(12.0f))
                                                            .weight(FontWeight::Medium)
                                                            .color(p.text)
                                                            .no_wrap()))));

            // Options checkboxes row
            body.child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .pt(px(16.0f))
                           .gap(px(24.0f))
                           .child(make_checkbox(
                               "setup-chk-desktop",
                               tr("桌面快捷方式", "Desktop shortcut"),
                               st.create_desktop_shortcut,
                               [&st]() { st.create_desktop_shortcut = !st.create_desktop_shortcut; }))
                           .child(make_checkbox(
                               "setup-chk-startmenu",
                               tr("开始菜单快捷方式", "Start Menu shortcut"),
                               st.create_start_menu_shortcut,
                               [&st]() { st.create_start_menu_shortcut = !st.create_start_menu_shortcut; })));

            if (!error_text.empty()) {
                body.child(div()
                               .pt(px(8.0f))
                               .child(text(error_text).size(px(11.5f)).color(p.danger).ellipsis()));
            }

            // Footer: [取消] + [立即安装]
            footer
                .child(div()
                           .id("setup-btn-cancel")
                           .flex()
                           .items_center()
                           .justify_center()
                           .w(px(76.0f))
                           .h(px(34.0f))
                           .rounded(px(8.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(p.card_b)
                           .cursor_pointer()
                           .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                           .on_click([](const ClickEvent&, Window& w, App&) { w.close(); })
                           .child(text(tr("取消", "Cancel")).size(px(12.5f)).weight(FontWeight::Medium).color(p.sec).no_wrap()))
                .child(div()
                           .id("setup-btn-install")
                           .flex()
                           .items_center()
                           .justify_center()
                           .w(px(108.0f))
                           .h(px(34.0f))
                           .rounded(px(8.0f))
                           .bg(p.accent)
                           .cursor_pointer()
                           .on_click([&st](const ClickEvent&, Window& w, App& a) {
                               start_install_worker(st, w, a);
                           })
                           .child(text(tr("立即安装", "Install"))
                                      .size(px(12.5f))
                                      .weight(FontWeight::SemiBold)
                                      .color(p.on_accent)
                                      .no_wrap()));
        } else if (stage == SetupStage::Installing) {
            std::string_view stage_text = tr("正在校验并部署文件...", "Verifying and extracting files...");
            if (progress_stage == "extract") {
                stage_text = tr("正在部署 cclash、cclash-cli 与 Mihomo 内核...",
                                "Extracting cclash, cclash-cli, and bundled Mihomo core...");
            } else if (progress_stage == "shortcuts") {
                stage_text = tr("正在创建快捷方式与卸载注册...", "Creating shortcuts and registering app...");
            }

            body.child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(14.0f))
                           .child(setup_brand_badge(p.accent, p.on_accent, 44.0f))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .gap(px(3.0f))
                                      .flex_1()
                                      .min_w(px(0.0f))
                                      .child(text(tr("正在安装 cclash", "Installing cclash"))
                                                 .size(px(17.0f))
                                                 .weight(FontWeight::Bold)
                                                 .color(p.text)
                                                 .no_wrap())
                                      .child(text(installed_dir)
                                                 .size(px(11.5f))
                                                 .color(p.muted)
                                                 .ellipsis())));

            const float clamped_p = std::clamp(progress, 0.05f, 1.0f);
            body.child(div()
                           .flex()
                           .flex_col()
                           .w_full()
                           .pt(px(28.0f))
                           .gap(px(10.0f))
                           .child(div()
                                      .w_full()
                                      .h(px(6.0f))
                                      .rounded(px(3.0f))
                                      .bg(p.subtle)
                                      .overflow_hidden()
                                      .child(div()
                                                 .h_full()
                                                 .w(pct(clamped_p * 100.0f))
                                                 .rounded(px(3.0f))
                                                 .bg(p.accent)))
                           .child(text(stage_text).size(px(12.0f)).color(p.sec).no_wrap()));

            footer.child(div()
                             .flex()
                             .items_center()
                             .justify_center()
                             .w(px(108.0f))
                             .h(px(34.0f))
                             .rounded(px(8.0f))
                             .bg(p.subtle)
                             .border_1()
                             .border_color(p.card_b)
                             .child(text(tr("安装中...", "Installing..."))
                                        .size(px(12.5f))
                                        .weight(FontWeight::Medium)
                                        .color(p.muted)
                                        .no_wrap()));
        } else if (stage == SetupStage::Completed) {
            body.child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(14.0f))
                           .child(div()
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .w(px(44.0f))
                                      .h(px(44.0f))
                                      .flex_shrink_0()
                                      .rounded(px(12.0f))
                                      .bg(p.ok_bg)
                                      .border_1()
                                      .border_color(p.ok_b)
                                      .child(svg_icon_doc(kCheckSvg).w(px(22.0f)).h(px(22.0f)).text_color(p.ok)))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .gap(px(3.0f))
                                      .flex_1()
                                      .min_w(px(0.0f))
                                      .child(text(tr("安装完成", "Installation Complete"))
                                                 .size(px(17.0f))
                                                 .weight(FontWeight::Bold)
                                                 .color(p.text)
                                                 .no_wrap())
                                      .child(text(installed_dir.empty() ? st.initial_install_dir : installed_dir)
                                                 .size(px(11.5f))
                                                 .color(p.muted)
                                                 .ellipsis())));

            body.child(div()
                           .flex()
                           .flex_col()
                           .w_full()
                           .pt(px(26.0f))
                           .gap(px(10.0f))
                           .child(div().w_full().h(px(6.0f)).rounded(px(3.0f)).bg(p.ok))
                           .child(text(tr("已部署 cclash、cclash-cli 与 Mihomo 内核",
                                          "Deployed cclash, cclash-cli, and Mihomo core"))
                                      .size(px(12.0f))
                                      .color(p.sec)
                                      .no_wrap()));

            body.child(div()
                           .pt(px(20.0f))
                           .child(make_checkbox(
                               "setup-chk-launch",
                               tr("立即启动 cclash", "Launch cclash now"),
                               st.launch_after_finish,
                               [&st]() { st.launch_after_finish = !st.launch_after_finish; })));

            footer.child(div()
                             .id("setup-btn-finish")
                             .flex()
                             .items_center()
                             .justify_center()
                             .w(px(108.0f))
                             .h(px(34.0f))
                             .rounded(px(8.0f))
                             .bg(p.accent)
                             .cursor_pointer()
                             .on_click([&st](const ClickEvent&, Window& w, App&) {
                                 if (st.launch_after_finish) {
                                     std::string dir_str;
                                     {
                                         std::lock_guard lock(st.mu);
                                         dir_str = st.installed_dir;
                                     }
                                     if (!dir_str.empty()) {
                                         const auto exe =
                                             std::filesystem::path(caffe::utf8_to_wide(dir_str)) / L"cclash.exe";
                                         (void)caffe::launch_detached_process(exe);
                                     }
                                 }
                                 w.close();
                             })
                             .child(text(tr("完成", "Finish"))
                                        .size(px(12.5f))
                                        .weight(FontWeight::SemiBold)
                                        .color(p.on_accent)
                                        .no_wrap()));
        } else if (stage == SetupStage::UninstallConfirm) {
            body.child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(14.0f))
                           .child(div()
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .w(px(44.0f))
                                      .h(px(44.0f))
                                      .flex_shrink_0()
                                      .rounded(px(12.0f))
                                      .bg(p.danger_bg)
                                      .border_1()
                                      .border_color(p.danger_b)
                                      .child(svg_icon_doc(kAlertSvg).w(px(22.0f)).h(px(22.0f)).text_color(p.danger)))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .gap(px(3.0f))
                                      .flex_1()
                                      .min_w(px(0.0f))
                                      .child(text(tr("确认卸载 cclash", "Uninstall cclash"))
                                                 .size(px(17.0f))
                                                 .weight(FontWeight::Bold)
                                                 .color(p.text)
                                                 .no_wrap())
                                      .child(text(st.initial_install_dir)
                                                 .size(px(11.5f))
                                                 .color(p.muted)
                                                 .ellipsis())));

            body.child(div()
                           .pt(px(20.0f))
                           .child(text(tr("将停止代理服务、清理系统代理设置与快捷方式，并移除程序文件。",
                                          "Stops proxy services, restores system proxy, removes shortcuts and app files."))
                                      .size(px(12.5f))
                                      .color(p.sec)));

            if (!error_text.empty()) {
                body.child(div().pt(px(10.0f)).child(text(error_text).size(px(11.5f)).color(p.danger).ellipsis()));
            }

            footer
                .child(div()
                           .id("setup-uninst-cancel")
                           .flex()
                           .items_center()
                           .justify_center()
                           .w(px(76.0f))
                           .h(px(34.0f))
                           .rounded(px(8.0f))
                           .bg(p.card)
                           .border_1()
                           .border_color(p.card_b)
                           .cursor_pointer()
                           .hover([hv = p.subtle](auto& s) { s.bg(hv); })
                           .on_click([](const ClickEvent&, Window& w, App&) { w.close(); })
                           .child(text(tr("取消", "Cancel")).size(px(12.5f)).weight(FontWeight::Medium).color(p.sec).no_wrap()))
                .child(div()
                           .id("setup-uninst-confirm")
                           .flex()
                           .items_center()
                           .justify_center()
                           .w(px(108.0f))
                           .h(px(34.0f))
                           .rounded(px(8.0f))
                           .bg(p.danger)
                           .cursor_pointer()
                           .on_click([&st](const ClickEvent&, Window& w, App& a) {
                               start_uninstall_worker(st, w, a);
                           })
                           .child(text(tr("立即卸载", "Uninstall"))
                                      .size(px(12.5f))
                                      .weight(FontWeight::SemiBold)
                                      .color(p.on_accent)
                                      .no_wrap()));
        } else if (stage == SetupStage::Uninstalling) {
            body.child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(14.0f))
                           .child(setup_brand_badge(p.accent, p.on_accent, 44.0f))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .gap(px(3.0f))
                                      .child(text(tr("正在卸载 cclash...", "Uninstalling cclash..."))
                                                 .size(px(17.0f))
                                                 .weight(FontWeight::Bold)
                                                 .color(p.text)
                                                 .no_wrap())
                                      .child(text(tr("正在清理代理与程序文件", "Cleaning up proxy and files"))
                                                 .size(px(12.0f))
                                                 .color(p.sec)
                                                 .no_wrap())));
            footer.child(div()
                             .flex()
                             .items_center()
                             .justify_center()
                             .w(px(108.0f))
                             .h(px(34.0f))
                             .rounded(px(8.0f))
                             .bg(p.subtle)
                             .border_1()
                             .border_color(p.card_b)
                             .child(text(tr("卸载中...", "Removing...")).size(px(12.5f)).color(p.muted).no_wrap()));
        } else {
            body.child(div()
                           .flex()
                           .flex_row()
                           .items_center()
                           .gap(px(14.0f))
                           .child(div()
                                      .flex()
                                      .items_center()
                                      .justify_center()
                                      .w(px(44.0f))
                                      .h(px(44.0f))
                                      .flex_shrink_0()
                                      .rounded(px(12.0f))
                                      .bg(p.ok_bg)
                                      .border_1()
                                      .border_color(p.ok_b)
                                      .child(svg_icon_doc(kCheckSvg).w(px(22.0f)).h(px(22.0f)).text_color(p.ok)))
                           .child(div()
                                      .flex()
                                      .flex_col()
                                      .gap(px(3.0f))
                                      .child(text(tr("已卸载 cclash", "cclash Uninstalled"))
                                                 .size(px(17.0f))
                                                 .weight(FontWeight::Bold)
                                                 .color(p.text)
                                                 .no_wrap())
                                      .child(text(tr("所有快捷方式与程序文件均已清理",
                                                     "Shortcuts and program files have been removed"))
                                                 .size(px(12.0f))
                                                 .color(p.sec)
                                                 .no_wrap())));
            footer.child(div()
                             .id("setup-uninst-done")
                             .flex()
                             .items_center()
                             .justify_center()
                             .w(px(108.0f))
                             .h(px(34.0f))
                             .rounded(px(8.0f))
                             .bg(p.accent)
                             .cursor_pointer()
                             .on_click([](const ClickEvent&, Window& w, App&) { w.close(); })
                             .child(text(tr("完成", "Finish"))
                                        .size(px(12.5f))
                                        .weight(FontWeight::SemiBold)
                                        .color(p.on_accent)
                                        .no_wrap()));
        }

        return into_any_element(
            div()
                .id("cclash-setup-root")
                .flex()
                .flex_col()
                .size_full()
                .bg(p.card)
                .border_1()
                .border_color(p.card_b)
                .text_color(p.text)
                .child(std::move(titlebar))
                .child(std::move(body))
                .child(std::move(footer)));
    }

private:
    static void wake_ui(SetupState& st, cgui::Window* win_ptr, cgui::App& app) {
        HWND h = nullptr;
        {
            std::lock_guard lock(st.mu);
            h = st.hwnd;
        }
        app.platform().post_to_foreground([win_ptr]() {
            if (win_ptr) win_ptr->refresh();
        });
        if (h) {
            PostMessageW(h, WM_NULL, 0, 0);
        }
    }

    static void start_install_worker(SetupState& st, cgui::Window& window, cgui::App& app) {
        std::string raw_dir = st.dir_input.valid() ? st.dir_input.read(app).value() : st.initial_install_dir;
        while (!raw_dir.empty() && (raw_dir.front() == ' ' || raw_dir.front() == '"')) raw_dir.erase(raw_dir.begin());
        while (!raw_dir.empty() && (raw_dir.back() == ' ' || raw_dir.back() == '"')) raw_dir.pop_back();
        if (raw_dir.empty()) {
            std::lock_guard lock(st.mu);
            st.error_text = std::string{cclash::ui::tr("请输入有效的安装路径", "Please enter a valid install folder")};
            window.refresh();
            return;
        }

        const bool want_desktop = st.create_desktop_shortcut;
        const bool want_start_menu = st.create_start_menu_shortcut;
        const auto target_path = std::filesystem::path(caffe::utf8_to_wide(raw_dir));
        const auto identity = st.identity;
        const auto src_override = st.source_dir_override;
        cgui::Window* win_ptr = &window;
        HWND parent_hwnd = static_cast<HWND>(window.platform_window().native_handle());

        {
            std::lock_guard lock(st.mu);
            st.hwnd = parent_hwnd;
            st.stage = SetupStage::Installing;
            st.installed_dir = raw_dir;
            st.error_text.clear();
            st.progress = 0.08f;
            st.progress_stage = "verify";
        }
        window.refresh();

        st.worker = std::jthread([&st, &app, win_ptr, parent_hwnd, identity, src_override, target_path,
                                  raw_dir, want_desktop, want_start_menu]() {
            if (!caffe::is_process_elevated() && caffe::directory_requires_elevation(target_path)) {
                std::string args = "--silent --no-launch --install-dir " + quote_cli_arg(raw_dir);
                if (!src_override.empty()) {
                    args += " --source-dir " + quote_cli_arg(caffe::wide_to_utf8(src_override.wstring()));
                }
                if (want_desktop) args += " --desktop-shortcut";
                if (!want_start_menu) args += " --no-start-menu";
                auto r = caffe::run_elevated_executable_wait(
                    caffe::current_executable_path(), args, parent_hwnd);
                {
                    std::lock_guard lock(st.mu);
                    if (!r) {
                        st.stage = SetupStage::Configure;
                        st.error_text = r.error();
                    } else if (*r != 0) {
                        st.stage = SetupStage::Configure;
                        st.error_text = std::format("Elevated installer exited with code {}", *r);
                    } else {
                        st.progress = 1.0f;
                        st.progress_stage = "done";
                        st.stage = SetupStage::Completed;
                    }
                }
                wake_ui(st, win_ptr, app);
                return;
            }

            caffe::InstallOptions opts;
            opts.target_dir_override = target_path;
            opts.source_dir_override = src_override;
            opts.create_start_menu_shortcut = want_start_menu;
            opts.create_desktop_shortcut = want_desktop;
            opts.launch_after_install = false;
            opts.interactive_uninstall_args = "--uninstall";
            opts.companion_files = default_companion_files();
            opts.on_progress = [&](float frac, std::string_view stage_sv) {
                {
                    std::lock_guard lock(st.mu);
                    st.progress = frac;
                    st.progress_stage = std::string(stage_sv);
                }
                wake_ui(st, win_ptr, app);
            };

            caffe::InstallHooks hooks;
            hooks.pre_install = &stop_running_cclash;

            auto res = caffe::run_overlay_install(identity, opts, hooks);
            {
                std::lock_guard lock(st.mu);
                if (!res) {
                    st.stage = SetupStage::Configure;
                    st.error_text = res.error();
                } else {
                    st.installed_dir = caffe::wide_to_utf8(res->wstring());
                    st.progress = 1.0f;
                    st.progress_stage = "done";
                    st.stage = SetupStage::Completed;
                }
            }
            wake_ui(st, win_ptr, app);
        });
    }

    static void start_uninstall_worker(SetupState& st, cgui::Window& window, cgui::App& app) {
        const auto identity = st.identity;
        const auto target_path = std::filesystem::path(caffe::utf8_to_wide(st.initial_install_dir));
        cgui::Window* win_ptr = &window;
        HWND parent_hwnd = static_cast<HWND>(window.platform_window().native_handle());
        {
            std::lock_guard lock(st.mu);
            st.hwnd = parent_hwnd;
            st.stage = SetupStage::Uninstalling;
            st.error_text.clear();
        }
        window.refresh();

        st.worker = std::jthread([&st, &app, win_ptr, identity, target_path]() {
            caffe::InstallOptions opts;
            opts.target_dir_override = target_path;
            caffe::InstallHooks hooks;
            hooks.pre_uninstall = &run_cclash_pre_uninstall_cleanup;
            auto res = caffe::run_uninstall(identity, opts, hooks);
            {
                std::lock_guard lock(st.mu);
                if (!res) {
                    st.stage = SetupStage::UninstallConfirm;
                    st.error_text = res.error();
                } else {
                    st.stage = SetupStage::UninstallCompleted;
                }
            }
            wake_ui(st, win_ptr, app);
        });
    }

    std::shared_ptr<SetupState> state_;
};

int run_capture_setup_pngs(
    const caffe::AppIdentity& identity,
    const std::filesystem::path& out_dir_or_prefix) {
    using namespace cgui;
    using namespace cgui::kit;

    cclash::ui::set_ui_lang(cclash::domain::Language::ZhCn);

    std::error_code ec;
    std::filesystem::path out_dir = out_dir_or_prefix;
    if (out_dir.extension() == L".png") {
        out_dir = out_dir.parent_path();
    }
    if (!out_dir.empty()) {
        std::filesystem::create_directories(out_dir, ec);
    }

    App app;
    cgui::kit::init(app);
    cgui::kit::set_theme(app, ThemePreset::FluentLight);

    const uint64_t req_mb = detect_required_mb(identity);
    const std::string def_dir = caffe::wide_to_utf8(caffe::default_user_install_dir(identity).wstring());

    auto capture_one = [&](const char* filename, SetupStage stg) -> bool {
        WindowOptions opts;
        opts.title = "cclash Setup";
        opts.size = size(px(520.0f), px(336.0f));
        opts.ui_scale = 2.0f;
        opts.renderer = RendererBackend::Cpu;
        auto win = cgui::ui::create_headless_window(app, opts);
        if (!win) return false;

        auto state = std::make_shared<SetupState>();
        state->identity = identity;
        state->stage = stg;
        state->required_mb = req_mb;
        state->initial_install_dir = def_dir;
        state->installed_dir = def_dir;
        state->create_desktop_shortcut = true;
        state->create_start_menu_shortcut = true;
        state->launch_after_finish = true;

        win->set_root_render([state, &app](Window& w) -> AnyElement {
            return SetupWindowView::render_impl(*state, w, app);
        });
        win->draw_frame();
        return cgui::ui::save_frame_png(*win, out_dir / filename);
    };

    const bool ok1 = capture_one("setup_01_configure_light.png", SetupStage::Configure);
    const bool ok2 = capture_one("setup_02_complete_light.png", SetupStage::Completed);
    return (ok1 && ok2) ? 0 : 1;
}

int run_interactive_setup_gui(
    const caffe::AppIdentity& identity,
    const std::filesystem::path& install_dir_override,
    const std::filesystem::path& source_dir_override,
    bool uninstall_mode) {
    using namespace cgui;
    using namespace cgui::kit;

    cclash::ui::set_ui_lang(
        cclash::infra::is_system_ui_language_zh()
            ? cclash::domain::Language::ZhCn
            : cclash::domain::Language::EnUs);

    auto state = std::make_shared<SetupState>();
    state->identity = identity;
    state->source_dir_override = source_dir_override;
    state->required_mb = detect_required_mb(identity);
    state->stage = uninstall_mode ? SetupStage::UninstallConfirm : SetupStage::Configure;

    std::filesystem::path init_dir = install_dir_override;
    if (init_dir.empty()) {
        if (auto existing = caffe::read_arp_install_location(identity.app_id)) {
            init_dir = std::move(*existing);
        } else {
            init_dir = caffe::default_user_install_dir(identity);
        }
    }
    state->initial_install_dir = caffe::wide_to_utf8(init_dir.wstring());

    App app;
    cgui::kit::init(app);
    const bool start_dark = detect_windows_dark_theme();
    cgui::kit::set_theme(app, start_dark ? ThemePreset::FluentDark : ThemePreset::FluentLight);

    WindowOptions win_opts;
    win_opts.title = uninstall_mode ? "Uninstall cclash" : "cclash Setup";
    win_opts.size = size(px(520.0f), px(336.0f));
    win_opts.min_size = size(px(520.0f), px(336.0f));
    win_opts.borderless = true;
    win_opts.resizable = false;
    win_opts.visible = true;
    win_opts.center = true;
    win_opts.icon_resource_id = 1;
    win_opts.window_class_name = "cclash_setup_window";
    win_opts.app_user_model_id = "cclash.setup";
    win_opts.renderer = RendererBackend::Automatic;

    auto handle = app.open_window<SetupWindowView>(
        win_opts,
        [state](Window&, Context<SetupWindowView>&) {
            return SetupWindowView{state};
        });

    Window* win_ptr = handle.get(app);
    if (!win_ptr) return 1;

    if (void* nh = win_ptr->platform_window().native_handle()) {
        cgui::ui::gui_bridge::sync_win32_dwm_chrome(nh, start_dark);
        std::lock_guard lock(state->mu);
        state->hwnd = static_cast<HWND>(nh);
    }

    win_ptr->set_on_hit_test([win_ptr](Point<Pixels> pt) -> HitTestArea {
        if (pt.y.value < 36.0f && !win_ptr->is_client_interactive_at(pt)) {
            return HitTestArea::Caption;
        }
        return HitTestArea::Client;
    });

    app.run();
    return 0;
}

} // namespace

int main(int, char**) {
    std::vector<std::string> utf8_args;
    {
        int wargc = 0;
        if (LPWSTR* wargv = CommandLineToArgvW(GetCommandLineW(), &wargc)) {
            utf8_args.reserve(static_cast<std::size_t>(wargc));
            for (int i = 0; i < wargc; ++i) {
                utf8_args.push_back(caffe::wide_to_utf8(wargv[i]));
            }
            LocalFree(wargv);
        }
    }
    std::vector<const char*> argv_ptrs;
    argv_ptrs.reserve(utf8_args.size() + 1u);
    if (utf8_args.empty()) {
        argv_ptrs.push_back("cclash-setup.exe");
    } else {
        for (const auto& s : utf8_args) {
            argv_ptrs.push_back(s.c_str());
        }
    }

    const auto identity = make_cclash_identity();
    CLI::App app{std::format("cclash-setup {} — Installer & Updater for cclash", cclash::ops::CCLASH_VERSION),
                 "cclash-setup"};

    bool auto_update = false;
    bool silent = false;
    bool uninstall = false;
    bool uninstall_quiet = false;
    bool no_launch = false;
    bool sandbox_test = false;
    bool desktop_shortcut = false;
    bool no_start_menu = false;
    std::vector<std::string> pack_args;
    std::string source_dir_str;
    std::string install_dir_str;
    std::string capture_png_dir_str;

    app.add_flag("--auto-update", auto_update, "Run in unattended auto-update mode");
    app.add_flag("--silent", silent, "Run unattended installation without GUI");
    app.add_flag("--uninstall", uninstall, "Uninstall cclash");
    app.add_flag("--uninstall-quiet", uninstall_quiet, "Quietly uninstall cclash");
    app.add_flag("--no-launch", no_launch, "Do not launch cclash after installing");
    app.add_flag("--sandbox-test", sandbox_test, "Verify embedded overlay extraction in isolated temp sandbox");
    app.add_flag("--desktop-shortcut", desktop_shortcut, "Create Desktop shortcut in silent mode");
    app.add_flag("--no-start-menu", no_start_menu, "Skip Start Menu shortcut in silent mode");
    app.add_option("--source-dir", source_dir_str, "Explicit source directory containing binaries");
    app.add_option("--install-dir", install_dir_str, "Target installation directory");
    app.add_option("--pack-setup", pack_args, "Pack <stub.exe> <payload.zip> <out_setup.exe>")->expected(3);
    app.add_option("--capture-setup-png", capture_png_dir_str, "Render @2x headless setup states to PNG dir");

    try {
        app.parse(static_cast<int>(argv_ptrs.size()), argv_ptrs.data());
    } catch (const CLI::ParseError& e) {
        return app.exit(e);
    }

    if (pack_args.size() == 3) {
        return run_pack_setup(
            identity,
            std::filesystem::path(caffe::utf8_to_wide(pack_args[0])),
            std::filesystem::path(caffe::utf8_to_wide(pack_args[1])),
            std::filesystem::path(caffe::utf8_to_wide(pack_args[2])));
    }

    if (!capture_png_dir_str.empty()) {
        return run_capture_setup_pngs(
            identity, std::filesystem::path(caffe::utf8_to_wide(capture_png_dir_str)));
    }

    if (sandbox_test && install_dir_str.empty()) {
        static constexpr std::array<std::string_view, 5> kRequiredFiles = {
            "cclash.exe",
            "cclash-cli.exe",
            "resources/core/mihomo.exe",
            "resources/core/geosite.dat",
            "resources/core/geoip.metadb",
        };
        auto r = caffe::run_overlay_sandbox_self_test(identity, kRequiredFiles);
        if (!r) {
            std::cerr << r.error() << "\n";
            return 1;
        }
        return 0;
    }

    const std::filesystem::path install_dir_path =
        install_dir_str.empty() ? std::filesystem::path{} : std::filesystem::path(caffe::utf8_to_wide(install_dir_str));
    const std::filesystem::path source_dir_path =
        source_dir_str.empty() ? std::filesystem::path{} : std::filesystem::path(caffe::utf8_to_wide(source_dir_str));

    // Headless quiet uninstall
    if (uninstall_quiet) {
        caffe::InstallOptions opts;
        opts.target_dir_override = install_dir_path;
        caffe::InstallHooks hooks;
        hooks.pre_uninstall = &run_cclash_pre_uninstall_cleanup;
        if (auto r = caffe::run_uninstall(identity, opts, hooks); !r) {
            std::cerr << r.error() << "\n";
            return 1;
        }
        return 0;
    }

    // Headless unattended install (--auto-update / --silent / --sandbox-test with explicit install-dir)
    if (auto_update || silent || sandbox_test) {
        caffe::InstallOptions opts;
        opts.target_dir_override = install_dir_path;
        opts.source_dir_override = source_dir_path;
        opts.sandbox_mode = sandbox_test;
        opts.create_start_menu_shortcut = !no_start_menu;
        opts.create_desktop_shortcut = desktop_shortcut;
        opts.launch_after_install = !no_launch && !sandbox_test;
        opts.interactive_uninstall_args = "--uninstall";
        opts.companion_files = default_companion_files();

        caffe::InstallHooks hooks;
        if (!sandbox_test) {
            hooks.pre_install = &stop_running_cclash;
        }
        auto installed = caffe::run_overlay_install(identity, opts, hooks);
        if (!installed) {
            std::cerr << installed.error() << "\n";
            return 1;
        }
        return 0;
    }

    // Default interactive native cgui installer (or interactive --uninstall GUI)
    return run_interactive_setup_gui(identity, install_dir_path, source_dir_path, uninstall);
}
