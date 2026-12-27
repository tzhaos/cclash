#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>

#include "shell/mobile_router.hpp"

// Note: included after `import cgui; import cgui.kit; import cclash.ui.common;`.

namespace cclash::android::ui_widgets {

[[nodiscard]] cgui::AnyElement tab_header(
    std::string_view title,
    const ui::UiPalette& p,
    float safe_top,
    std::optional<cgui::AnyElement> trailing = std::nullopt,
    bool show_brand = false);

[[nodiscard]] cgui::AnyElement subpage_header(
    std::string_view title,
    const ui::UiPalette& p,
    float safe_top,
    std::function<void()> on_back,
    std::optional<cgui::AnyElement> trailing = std::nullopt);

[[nodiscard]] cgui::AnyElement bottom_nav_bar(
    MainTab active,
    const ui::UiPalette& p,
    float safe_bottom,
    std::function<void(MainTab)> on_select);

[[nodiscard]] cgui::Div card_box(
    const ui::UiPalette& p,
    float pad_x = 14.0f,
    float pad_y = 12.0f,
    float radius = 14.0f);

[[nodiscard]] cgui::AnyElement section_title(
    std::string_view title,
    const ui::UiPalette& p,
    std::string_view trailing = {});

[[nodiscard]] cgui::AnyElement switch_toggle(
    std::string_view id,
    std::uint64_t key,
    bool checked,
    const ui::UiPalette& p,
    std::function<void()> on_toggle);

[[nodiscard]] cgui::AnyElement pill_button(
    std::string_view id,
    std::uint64_t key,
    std::string_view label,
    cgui::Hsla bg,
    cgui::Hsla fg,
    cgui::Hsla border,
    std::function<void()> on_click,
    std::optional<ui::UiIcon> icon = std::nullopt,
    float height_dp = 34.0f);

[[nodiscard]] cgui::AnyElement status_badge(
    std::string_view label,
    cgui::Hsla bg,
    cgui::Hsla fg,
    cgui::Hsla border);

[[nodiscard]] cgui::AnyElement chip_pill(
    std::string_view id,
    std::uint64_t key,
    std::string_view label,
    bool active,
    const ui::UiPalette& p,
    std::function<void()> on_click);

[[nodiscard]] cgui::AnyElement empty_state_card(
    ui::UiIcon icon,
    std::string_view title,
    std::string_view subtitle,
    const ui::UiPalette& p,
    std::optional<cgui::AnyElement> action = std::nullopt);

[[nodiscard]] cgui::AnyElement setting_row(
    std::string_view id,
    std::uint64_t key,
    std::string_view title,
    std::string_view subtitle,
    const ui::UiPalette& p,
    cgui::AnyElement trailing,
    std::function<void()> on_click = {},
    bool top_divider = true);

[[nodiscard]] cgui::AnyElement bottom_sheet_backdrop(
    std::string_view id,
    const ui::UiPalette& p,
    float safe_bottom,
    cgui::ScrollHandle& scroll,
    std::function<void()> on_dismiss,
    cgui::Div sheet_content);

[[nodiscard]] std::string format_bytes_rate(std::uint64_t bps);
[[nodiscard]] std::string format_bytes_total(std::uint64_t bytes);

} // namespace cclash::android::ui_widgets
