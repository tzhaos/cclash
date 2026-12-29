module;

#include <cstdint>
#include <string>
#include <string_view>

#include "cclash/ui/workbench_state.hpp"

export module cclash.ui.common;

import std;
import cgui;
import cgui.kit;

export namespace cclash::ui {

enum class UiIcon : std::uint8_t {
    SidebarToggle, Overview, Nodes, Profiles, Connections, Stats, Rules, Dns, Logs, Diagnostics, Sync, Settings,
    Sun, Moon, Bolt, Refresh, ChevronRight, ChevronLeft, ChevronDown, ChevronUp, NavBack, NavForward,
    Search, SortUp, EyeOff, Plus, MoreH, Grip, ListView, GridView, Folder, Close, Pause, Play,
    CheckCircle, AlertCircle, Copy, ShieldBlock, ShieldCheck, Globe, Direct,
    WinMin, WinMax, WinClose, ArrowRightLong, ArrowRightSm, Check,
    EditPen, ExportBox, ImportFolder, CloudPull, CloudPush, RestoreHistory,
    UpdateArrow, Restart, ArrowRight,
    // Mobile / cross-platform icons
    Power, QrCode, Link, Trash, Apps, Bell, Tile, Battery, Palette,
    GroupFallback, GroupResidential, GroupIplc, GroupStreaming, GroupGaming, GroupAi, GroupSocial,
    GroupDev, GroupScholar, GroupMicrosoft, GroupApple, GroupGoogle, GroupFinal, Lock, Command, PhoneTransfer,
};

struct UiPalette {
    bool is_dark = false;
    cgui::Hsla sidebar{}, titlebar{}, canvas{}, card{}, card_border{}, bezel{}, divider{}, subtle{}, nav_active{};
    cgui::Hsla text{}, text_secondary{}, muted{}, accent{}, accent_soft{}, accent_border{}, on_accent{};
    cgui::Hsla success{}, success_bg{}, success_border{}, warn{}, warn_bg{}, warning_border{}, danger{}, danger_bg{}, danger_border{};
    cgui::Hsla upload{}, switch_off{}, knob{}, backdrop{};
    std::string font_ui = "Segoe UI Variable Text";
    std::string font_mono = "Consolas";
};

[[nodiscard]] UiIcon resolve_group_icon(std::string_view group_name, std::string_view group_type) noexcept;
[[nodiscard]] std::string_view icon_svg(UiIcon ic) noexcept;
[[nodiscard]] std::string_view flag_svg(std::string_view code) noexcept;
[[nodiscard]] cgui::SvgDocumentElement render_icon(UiIcon ic, cgui::Hsla color, float size_px);
[[nodiscard]] cgui::AnyElement brand_badge(cgui::Hsla accent_bg, cgui::Hsla on_accent, float size_px = 36.0f);
[[nodiscard]] cgui::AnyElement site_brand_badge(
    const UiWebsiteProbeCard& card,
    const UiPalette& p,
    float size_px = 24.0f);
[[nodiscard]] UiPalette make_palette(const cgui::kit::Theme& t) noexcept;
[[nodiscard]] UiPalette make_palette_for_mode(bool is_dark, std::uint32_t accent_hex = 0) noexcept;

} // namespace cclash::ui
