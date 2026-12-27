#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

#include <ankerl/unordered_dense.h>

#include "cclash/ui/workbench_state.hpp"
#include "host/android_host_actions.hpp"

import cgui;
import cgui.kit;
import cclash.ui.common;

#include "host/app_icon_cache.hpp"

namespace cclash::android {

namespace {

constexpr std::uint64_t kAppIconAtlasTag = 0x41505049434F4E31ull;

[[nodiscard]] std::uint64_t fnv1a_64(std::string_view sv) noexcept {
    std::uint64_t h = 14695981039346656037ull;
    for (char c : sv) {
        h ^= static_cast<std::uint8_t>(c);
        h *= 1099511628211ull;
    }
    return h;
}

} // namespace

const CachedAppBadge& AppIconCache::resolve(std::string_view package_name, int size_px) {
    if (package_name.empty()) {
        return empty_badge_;
    }

    const int clamped_px = std::clamp(size_px, 24, 128);
    const std::string key{package_name};
    if (const auto it = cache_.find(key); it != cache_.end()) {
        return it->second;
    }

    CachedAppBadge entry;
    entry.package_name = key;
    const std::uint64_t pkg_hash = fnv1a_64(package_name);
    entry.atlas_key = cgui::AtlasKey{
        kAppIconAtlasTag,
        pkg_hash ^ (static_cast<std::uint64_t>(static_cast<std::uint32_t>(clamped_px)) << 48)};

    if (resolver_) {
        if (auto badge = resolver_(package_name, clamped_px)) {
            entry.label = std::move(badge->label);
            entry.bgra = std::move(badge->bgra);
            entry.width = badge->width;
            entry.height = badge->height;
        }
    }

    auto [it, _] = cache_.emplace(key, std::move(entry));
    return it->second;
}

cgui::AnyElement AppIconCache::make_icon_element(
    std::string_view package_name,
    float dp_size,
    const ui::UiPalette& p) {
    using namespace cgui;
    const float safe_dp = std::clamp(dp_size, 18.0f, 96.0f);
    const int req_px = std::clamp(static_cast<int>(std::lround(safe_dp * 2.5f)), 48, 128);
    const CachedAppBadge& badge = resolve(package_name, req_px);
    const float radius = std::clamp(safe_dp * 0.24f, 5.0f, 12.0f);

    if (badge.has_image()) {
        return into_any_element(
            ImageElement{
                badge.atlas_key,
                Size<DevicePixels>{DevicePixels{badge.width}, DevicePixels{badge.height}},
                badge.bgra}
                .w(px(safe_dp))
                .h(px(safe_dp))
                .rounded(px(radius))
                .flex_shrink_0());
    }

    return into_any_element(
        div()
            .flex()
            .items_center()
            .justify_center()
            .w(px(safe_dp))
            .h(px(safe_dp))
            .rounded(px(radius))
            .bg(p.subtle)
            .border_1()
            .border_color(p.card_border)
            .flex_shrink_0()
            .child(ui::render_icon(ui::UiIcon::Apps, p.text_secondary, std::max(12.0f, safe_dp * 0.54f))));
}

} // namespace cclash::android
